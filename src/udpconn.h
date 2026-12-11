/*
 * UDP sockets, using the same numbers as TCP connections (a number is
 * reserved with Connection_Reserve first). Uses lwIP, but exposes no lwIP
 * types. Addresses are 4 bytes in network order; ports are ordinary numbers.
 * None of these functions wait.
 */
#ifndef UDPCONN_H
#define UDPCONN_H

#include <windows.h>

/* The most data that fits in one Ethernet frame */
#define MAXIMUM_DATAGRAM  1472

BOOL Datagram_Open(int number);
void Datagram_Close(int number);

/* Returns one of the BIND_ values from tcpconn.h */
int Datagram_Bind(int number, const BYTE far *address, WORD port);

/* Choose who we send to and receive from. All zero undoes it. */
BOOL Datagram_Connect(int number, const BYTE far *address, WORD port);

BOOL Datagram_Is_Bound(int number);
BOOL Datagram_Is_Connected(int number);

/* "address" NULL sends to the connected peer */
BOOL Datagram_Send(int number, const char far *data, int length,
                   const BYTE far *address, WORD port);

/* TRUE if a datagram is waiting to be read */
BOOL Datagram_Waiting(int number);

/* Size of the next datagram, 0 if there is none */
WORD Datagram_Next_Size(int number);

/*
 * Read the next datagram, which must be waiting. Returns the bytes copied and
 * says who sent it. "truncated" is set if it did not all fit. With "peek"
 * the datagram stays to be read again.
 */
int Datagram_Receive(int number, char far *buffer, int length,
                     BYTE far *address, WORD far *port, BOOL peek,
                     BOOL far *truncated);

/* Our address, or the connected peer's. FALSE if not known. */
BOOL Datagram_Get_Address(int number, BOOL peer, BYTE far *address,
                          WORD far *port);

void Datagram_Set_Options(int number, BOOL reuse_address, BOOL broadcast);

#endif
