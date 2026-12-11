/* Access to a DOS packet driver from 16-bit Windows (286 or later) */
#ifndef PKTDRV_H
#define PKTDRV_H

#include <windows.h>

#define MAC_ADDRESS_LENGTH   6
#define MAXIMUM_FRAME        1514    /* largest Ethernet frame */
#define MINIMUM_FRAME        60      /* shorter frames must be padded */

/* The packet driver specification allows interrupts in this range */
#define LOWEST_DRIVER_INTERRUPT   0x60
#define HIGHEST_DRIVER_INTERRUPT  0x80

/* Pass this instead of an interrupt number to search for the driver */
#define FIND_DRIVER_INTERRUPT     0

/* Message posted to the notify window when a packet arrives (pktrecv.asm) */
#define PACKET_ARRIVED_MESSAGE  WM_USER

/*
 * Connect to the packet driver on the given software interrupt and start
 * receiving IP and ARP packets. With FIND_DRIVER_INTERRUPT, the lowest
 * interrupt that has a packet driver is used.
 * Fills in the card's MAC address. Returns NULL on success, otherwise a
 * description of what went wrong.
 */
const char *Packet_Driver_Open(BYTE interrupt_number, BYTE far *mac_address);

/* The software interrupt of the driver we opened */
BYTE Packet_Driver_Interrupt(void);

/*
 * Disconnect. Returns FALSE if the driver would not let go, in which case
 * the machine should be rebooted.
 */
BOOL Packet_Driver_Close(void);

/* Put an outgoing frame (up to MAXIMUM_FRAME bytes) here, then call Send */
BYTE far *Packet_Driver_Send_Area(void);
BOOL Packet_Driver_Send(WORD length);

/*
 * Returns the oldest received frame and its length, or NULL if none is
 * waiting. Call Packet_Driver_Done_With_Frame when finished with it.
 */
BYTE far *Packet_Driver_Next_Frame(WORD *length);
void Packet_Driver_Done_With_Frame(void);

/*
 * Post PACKET_ARRIVED_MESSAGE to this window when packets arrive; NULL turns
 * it off. Call Packet_Driver_Message_Handled before reading frames so that
 * packets arriving later post a new message.
 */
void Packet_Driver_Set_Notify_Window(HWND window);
void Packet_Driver_Message_Handled(void);

/*
 * How many packets have been turned away because every slot was full (or the
 * packet was too big). Counts up from the open, wrapping after 65535.
 */
WORD Packet_Driver_Refused_Count(void);

#endif
