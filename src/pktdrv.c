/*
 * Access to a DOS packet driver from 16-bit Windows (386 or later).
 *
 * Windows runs us in protected mode, but the packet driver is a real mode
 * program. We call it through DPMI (INT 31h), and it calls us back through
 * a DPMI real mode callback (see pktrecv.asm).
 */
#include <i86.h>
#include <string.h>
#include "pktdrv.h"

#define DPMI_INTERRUPT           0x31

/* DPMI services */
#define DPMI_SEGMENT_TO_SELECTOR     0x0002
#define DPMI_GET_REAL_MODE_VECTOR    0x0200
#define DPMI_SIMULATE_REAL_MODE_INT  0x0300
#define DPMI_ALLOCATE_CALLBACK       0x0303
#define DPMI_FREE_CALLBACK           0x0304

/* Packet driver functions (passed in AH) */
#define PACKET_ACCESS_TYPE   2
#define PACKET_RELEASE_TYPE  3
#define PACKET_SEND          4
#define PACKET_GET_ADDRESS   6

#define ETHERNET_CLASS       1
#define ANY_INTERFACE_TYPE   0xFFFF
#define CARRY_FLAG           0x0001

/* "PKT DRVR" starts 3 bytes into the handler and is 8 bytes long */
#define SIGNATURE_OFFSET     3
#define SIGNATURE_LENGTH     8

#define SLOT_COUNT           8       /* must match pktrecv.asm */
#define SLOT_SIZE            1536    /* must match pktrecv.asm */

/* The two kinds of packet TCP/IP needs: IP and ARP */
#define ETHERNET_TYPE_COUNT  2
static const BYTE Ethernet_Types[ETHERNET_TYPE_COUNT][2] =
    { { 0x08, 0x00 }, { 0x08, 0x06 } };

/* Register block that DPMI uses to talk to real mode code (50 bytes) */
typedef struct {
    DWORD edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    WORD  flags, es, ds, fs, gs, ip, cs, sp, ss;
} REAL_MODE_REGISTERS;

/*
 * Memory both sides can see: below 1MB for the driver, and never moved by
 * Windows. The layout up to refused_count must match pktrecv.asm.
 */
typedef struct {
    REAL_MODE_REGISTERS callback_registers;  /* filled by DPMI on callback */
    WORD write_slot;
    WORD shared_segment;
    WORD buffers_offset;
    volatile WORD slot_length[SLOT_COUNT];   /* 0 means the slot is free */
    WORD notify_window;                      /* told about new packets */
    volatile WORD notify_pending;            /* a message is on its way */
    volatile WORD refused_count;             /* packets turned away */
    BYTE ethernet_types[ETHERNET_TYPE_COUNT][2];
    BYTE mac_address[MAC_ADDRESS_LENGTH];
    BYTE send_frame[MAXIMUM_FRAME];
    BYTE receive_buffers[SLOT_COUNT][SLOT_SIZE];
} SHARED_DOS_MEMORY;

/* In pktrecv.asm */
extern void __far __cdecl Receive_Callback(void);

static SHARED_DOS_MEMORY far *Shared;
static WORD Shared_Selector;
static WORD Code_Selector;
static WORD Callback_Segment, Callback_Offset;
static WORD Packet_Handles[ETHERNET_TYPE_COUNT];
static int  Open_Handle_Count;
static WORD Read_Slot;
static BOOL Driver_Is_Open;     /* TRUE while there is something to close */
static BYTE Driver_Interrupt;   /* software interrupt of the packet driver */
static char Not_Found_Message[64];

/* Returns TRUE if a packet driver signature is present on the interrupt */
static BOOL Packet_Driver_Is_Present(void)
{
    union REGS registers;
    WORD handler_segment, handler_offset, handler_selector;
    char far *handler_code;

    /* Ask DPMI where the real mode interrupt vector points (CX:DX) */
    registers.w.ax = DPMI_GET_REAL_MODE_VECTOR;
    registers.h.bl = Driver_Interrupt;
    int86(DPMI_INTERRUPT, &registers, &registers);
    handler_segment = registers.w.cx;
    handler_offset  = registers.w.dx;
    if (handler_segment == 0 && handler_offset == 0)
        return FALSE;
    /* Reading past the end of the segment would crash us */
    if (handler_offset > 0xFFFF - (SIGNATURE_OFFSET + SIGNATURE_LENGTH))
        return FALSE;

    /* Get a protected mode selector so we can read that real mode segment */
    registers.w.ax = DPMI_SEGMENT_TO_SELECTOR;
    registers.w.bx = handler_segment;
    int86(DPMI_INTERRUPT, &registers, &registers);
    if (registers.w.cflag)
        return FALSE;
    handler_selector = registers.w.ax;

    /* Every packet driver has "PKT DRVR" 3 bytes into its handler */
    handler_code = (char far *)MK_FP(handler_selector, handler_offset);
    return _fmemcmp(handler_code + SIGNATURE_OFFSET, "PKT DRVR",
                    SIGNATURE_LENGTH) == 0;
}

/* Set Driver_Interrupt to the lowest interrupt that has a packet driver */
static BOOL Find_Packet_Driver(void)
{
    for (Driver_Interrupt = LOWEST_DRIVER_INTERRUPT;
         Driver_Interrupt <= HIGHEST_DRIVER_INTERRUPT; Driver_Interrupt++) {
        if (Packet_Driver_Is_Present())
            return TRUE;
    }
    return FALSE;
}

BYTE Packet_Driver_Interrupt(void)
{
    return Driver_Interrupt;
}

/*
 * Run the packet driver interrupt in real mode. Returns TRUE on success;
 * the driver reports failure by setting the carry flag.
 */
static BOOL Call_Packet_Driver(REAL_MODE_REGISTERS *real_registers)
{
    union REGS registers;
    struct SREGS segment_registers;
    REAL_MODE_REGISTERS far *real_registers_pointer = real_registers;

    /* SS:SP of zero tells DPMI to supply a real mode stack for us */
    real_registers->ss = 0;
    real_registers->sp = 0;

    segread(&segment_registers);
    segment_registers.es = FP_SEG(real_registers_pointer);
    registers.w.di = FP_OFF(real_registers_pointer);
    registers.w.ax = DPMI_SIMULATE_REAL_MODE_INT;
    registers.w.bx = Driver_Interrupt;
    registers.w.cx = 0;                     /* copy nothing from our stack */
    int86x(DPMI_INTERRUPT, &registers, &registers, &segment_registers);

    if (registers.w.cflag)                  /* DPMI itself failed */
        return FALSE;
    return (real_registers->flags & CARRY_FLAG) == 0;
}

/* Ask DPMI for a real mode address that, when called, runs Receive_Callback */
static BOOL Allocate_Receive_Callback(void)
{
    union REGS registers;
    struct SREGS segment_registers;
    void (__far __cdecl *callback_routine)(void) = Receive_Callback;

    segread(&segment_registers);
    segment_registers.ds = FP_SEG(callback_routine);        /* DS:SI = code */
    registers.w.si = FP_OFF(callback_routine);
    segment_registers.es = FP_SEG(&Shared->callback_registers);  /* ES:DI */
    registers.w.di = FP_OFF(&Shared->callback_registers);
    registers.w.ax = DPMI_ALLOCATE_CALLBACK;
    int86x(DPMI_INTERRUPT, &registers, &registers, &segment_registers);

    Callback_Segment = registers.w.cx;
    Callback_Offset  = registers.w.dx;
    return registers.w.cflag == 0;
}

static void Free_Receive_Callback(void)
{
    union REGS registers;

    registers.w.ax = DPMI_FREE_CALLBACK;
    registers.w.cx = Callback_Segment;
    registers.w.dx = Callback_Offset;
    int86(DPMI_INTERRUPT, &registers, &registers);
}

/* Ask for one Ethernet type, delivered to our callback */
static BOOL Open_Ethernet_Type(int type_number)
{
    REAL_MODE_REGISTERS real_registers;

    memset(&real_registers, 0, sizeof(real_registers));
    real_registers.eax = (PACKET_ACCESS_TYPE << 8) | ETHERNET_CLASS;
    real_registers.ebx = ANY_INTERFACE_TYPE;
    real_registers.edx = 0;                              /* first card */
    real_registers.ds  = Shared->shared_segment;         /* DS:SI = type */
    real_registers.esi = FIELDOFFSET(SHARED_DOS_MEMORY, ethernet_types)
                         + type_number * 2;
    real_registers.ecx = 2;
    real_registers.es  = Callback_Segment;               /* ES:DI = receiver */
    real_registers.edi = Callback_Offset;
    if (!Call_Packet_Driver(&real_registers))
        return FALSE;

    Packet_Handles[type_number] = (WORD)real_registers.eax;
    return TRUE;
}

static BOOL Read_Mac_Address(void)
{
    REAL_MODE_REGISTERS real_registers;

    memset(&real_registers, 0, sizeof(real_registers));
    real_registers.eax = PACKET_GET_ADDRESS << 8;
    real_registers.ebx = Packet_Handles[0];
    real_registers.es  = Shared->shared_segment;
    real_registers.edi = FIELDOFFSET(SHARED_DOS_MEMORY, mac_address);
    real_registers.ecx = MAC_ADDRESS_LENGTH;
    return Call_Packet_Driver(&real_registers);
}

const char *Packet_Driver_Open(BYTE interrupt_number, BYTE far *mac_address)
{
    DWORD dos_allocation;
    int type_number;

    if (interrupt_number == FIND_DRIVER_INTERRUPT) {
        if (!Find_Packet_Driver()) {
            wsprintf(Not_Found_Message,
                     "No packet driver found on interrupts 0x%02X to 0x%02X.",
                     LOWEST_DRIVER_INTERRUPT, HIGHEST_DRIVER_INTERRUPT);
            return Not_Found_Message;
        }
    } else {
        Driver_Interrupt = interrupt_number;
        if (!Packet_Driver_Is_Present()) {
            wsprintf(Not_Found_Message,
                     "No packet driver found on interrupt 0x%02X.",
                     (unsigned int)interrupt_number);
            return Not_Found_Message;
        }
    }

    /* High word is the real mode segment, low word our selector */
    dos_allocation = GlobalDosAlloc(sizeof(SHARED_DOS_MEMORY));
    if (dos_allocation == 0)
        return "Could not allocate DOS memory.";
    Shared_Selector = LOWORD(dos_allocation);
    Shared = (SHARED_DOS_MEMORY far *)MK_FP(Shared_Selector, 0);
    _fmemset(Shared, 0, sizeof(SHARED_DOS_MEMORY));
    Shared->shared_segment = HIWORD(dos_allocation);
    Shared->buffers_offset = FIELDOFFSET(SHARED_DOS_MEMORY, receive_buffers);
    _fmemcpy(Shared->ethernet_types, Ethernet_Types, sizeof(Ethernet_Types));
    Read_Slot = 0;
    Open_Handle_Count = 0;

    /*
     * The callback runs at interrupt time, so its code must stay put and
     * must not be swapped out to disk.
     */
    Code_Selector = FP_SEG((void __far *)Receive_Callback);
    GlobalFix((HGLOBAL)Code_Selector);
    GlobalPageLock((HGLOBAL)Code_Selector);

    if (!Allocate_Receive_Callback()) {
        GlobalPageUnlock((HGLOBAL)Code_Selector);
        GlobalUnfix((HGLOBAL)Code_Selector);
        GlobalDosFree(Shared_Selector);
        return "DPMI could not allocate a callback.";
    }
    Driver_Is_Open = TRUE;

    for (type_number = 0; type_number < ETHERNET_TYPE_COUNT; type_number++) {
        if (!Open_Ethernet_Type(type_number)) {
            Packet_Driver_Close();
            return "Packet driver refused us. Is Trumpet still running?";
        }
        Open_Handle_Count++;
    }

    if (!Read_Mac_Address()) {
        Packet_Driver_Close();
        return "Could not read the MAC address.";
    }
    _fmemcpy(mac_address, Shared->mac_address, MAC_ADDRESS_LENGTH);
    return NULL;
}

BOOL Packet_Driver_Close(void)
{
    REAL_MODE_REGISTERS real_registers;

    if (!Driver_Is_Open)
        return TRUE;

    while (Open_Handle_Count > 0) {
        memset(&real_registers, 0, sizeof(real_registers));
        real_registers.eax = PACKET_RELEASE_TYPE << 8;
        real_registers.ebx = Packet_Handles[Open_Handle_Count - 1];
        /*
         * If the driver keeps a handle it may still call us, so the
         * callback and its memory must be left in place.
         */
        if (!Call_Packet_Driver(&real_registers))
            return FALSE;
        Open_Handle_Count--;
    }

    Free_Receive_Callback();
    GlobalPageUnlock((HGLOBAL)Code_Selector);
    GlobalUnfix((HGLOBAL)Code_Selector);
    GlobalDosFree(Shared_Selector);
    Driver_Is_Open = FALSE;
    return TRUE;
}

BYTE far *Packet_Driver_Send_Area(void)
{
    return Shared->send_frame;
}

BOOL Packet_Driver_Send(WORD length)
{
    REAL_MODE_REGISTERS real_registers;

    /* Pad short frames with zeros up to the Ethernet minimum */
    if (length < MINIMUM_FRAME) {
        _fmemset(Shared->send_frame + length, 0, MINIMUM_FRAME - length);
        length = MINIMUM_FRAME;
    }

    memset(&real_registers, 0, sizeof(real_registers));
    real_registers.eax = PACKET_SEND << 8;
    real_registers.ds  = Shared->shared_segment;         /* DS:SI = frame */
    real_registers.esi = FIELDOFFSET(SHARED_DOS_MEMORY, send_frame);
    real_registers.ecx = length;
    return Call_Packet_Driver(&real_registers);
}

BYTE far *Packet_Driver_Next_Frame(WORD *length)
{
    *length = Shared->slot_length[Read_Slot];
    if (*length == 0)
        return NULL;
    return Shared->receive_buffers[Read_Slot];
}

void Packet_Driver_Done_With_Frame(void)
{
    /* Setting the length to 0 hands the slot back to the callback */
    Shared->slot_length[Read_Slot] = 0;
    Read_Slot = (Read_Slot + 1) % SLOT_COUNT;
}

void Packet_Driver_Set_Notify_Window(HWND window)
{
    Shared->notify_pending = 0;
    Shared->notify_window = (WORD)window;
}

WORD Packet_Driver_Refused_Count(void)
{
    return Shared->refused_count;
}

void Packet_Driver_Message_Handled(void)
{
    Shared->notify_pending = 0;
}
