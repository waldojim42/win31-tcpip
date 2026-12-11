; Receive callback for the packet driver, with a queue of buffers.
;
; The packet driver (real mode) calls an address that DPMI gave us, and DPMI
; switches to protected mode and runs this routine. This happens at interrupt
; time, so it does as little as possible and calls nothing in Windows.
;
; The driver calls twice for each packet:
;   AX = 0: "a packet of CX bytes arrived, where should I put it?"
;           We answer in ES:DI, or 0:0 to refuse it.
;   AX = 1: "I have finished copying it."
;
; DPMI enters with:
;   DS:SI = the real mode stack
;   ES:DI = a copy of the real mode registers, which is also the start of
;           our shared memory block, so our variables follow it
;
; If a window has been given to us, we also post it a message so the packet
; gets handled right away, even when no program is waiting on the network.
;
; The buffers are used in a circle. A slot whose length is 0 is free. This
; routine fills slots in order and pktdrv.c empties them in the same order.

; BUILD_386 is set by the build script for the 386 version
%ifdef BUILD_386
        cpu 386
%else
        cpu 286
%endif
        bits 16

; Offsets inside the DPMI real mode register block
REG_EDI         equ 0
REG_ECX         equ 24
REG_EAX         equ 28
REG_ES          equ 34
REG_IP          equ 42
REG_CS          equ 44
REG_SP          equ 46

; Our variables. These must match SHARED_DOS_MEMORY in pktdrv.c
WRITE_SLOT      equ 50          ; next slot to fill
SHARED_SEGMENT  equ 52          ; real mode segment of the shared block
BUFFERS_OFFSET  equ 54          ; where the first buffer is in the block
SLOT_LENGTH     equ 56          ; one word per slot
NOTIFY_WINDOW   equ 72          ; window to tell about packets, or 0
NOTIFY_PENDING  equ 74          ; 1 while a message is waiting to be handled
REFUSED_COUNT   equ 76          ; packets we have had to turn away

NOTIFY_MESSAGE  equ 0400h       ; WM_USER; must match pktdrv.h

SLOT_COUNT      equ 8           ; must be a power of two
SLOT_SIZE       equ 1536        ; bytes per buffer
MAXIMUM_FRAME   equ 1514        ; largest Ethernet frame

; Windows lets PostMessage be called at interrupt time
extern POSTMESSAGE

segment _TEXT public class=CODE use16

global _Receive_Callback

_Receive_Callback:
        cld

        ; The driver made a far call. Do the "far return" for it by copying
        ; the return address off the real mode stack into the registers
        ; DPMI will resume with.
        mov     ax, [si]
        mov     [es:di + REG_IP], ax
        mov     ax, [si + 2]
        mov     [es:di + REG_CS], ax
        add     word [es:di + REG_SP], 4

        ; BX = position of the current slot's length in the table
        mov     bx, [es:di + WRITE_SLOT]
        shl     bx, 1

        cmp     word [es:di + REG_EAX], 0
        jne     .copy_finished

        ; First call: offer the slot's buffer if it is free and big enough
        cmp     word [es:di + bx + SLOT_LENGTH], 0
        jne     .refuse_packet
        cmp     word [es:di + REG_ECX], MAXIMUM_FRAME
        ja      .refuse_packet

        imul    ax, [es:di + WRITE_SLOT], SLOT_SIZE
        add     ax, [es:di + BUFFERS_OFFSET]
        mov     [es:di + REG_EDI], ax
        mov     word [es:di + REG_EDI + 2], 0
        mov     ax, [es:di + SHARED_SEGMENT]
        mov     [es:di + REG_ES], ax
        iret

.refuse_packet:
        inc     word [es:di + REFUSED_COUNT]
        mov     word [es:di + REG_ES], 0
        mov     word [es:di + REG_EDI], 0
        mov     word [es:di + REG_EDI + 2], 0
        iret

.copy_finished:
        ; Second call: storing the length marks the slot as full
        mov     ax, [es:di + REG_ECX]
        mov     [es:di + bx + SLOT_LENGTH], ax

        ; Move on to the next slot, wrapping around at the end
        mov     ax, [es:di + WRITE_SLOT]
        inc     ax
        and     ax, SLOT_COUNT - 1
        mov     [es:di + WRITE_SLOT], ax

        ; Post one message, unless one is already on its way
        cmp     word [es:di + NOTIFY_WINDOW], 0
        je      .done
        cmp     word [es:di + NOTIFY_PENDING], 0
        jne     .done
        mov     word [es:di + NOTIFY_PENDING], 1

        ; DPMI needs ES:DI back unchanged when we return
        push    es
        push    di
        push    word [es:di + NOTIFY_WINDOW]    ; window
        push    word NOTIFY_MESSAGE             ; message
        push    word 0                          ; wParam
%ifdef BUILD_386
        push    dword 0                         ; lParam
%else
        push    word 0                          ; lParam, in two halves
        push    word 0
%endif
        call    (seg POSTMESSAGE):POSTMESSAGE
        pop     di
        pop     es
.done:
        iret
