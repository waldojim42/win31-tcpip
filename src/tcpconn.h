/*
 * TCP connections, numbered 0 to MAXIMUM_CONNECTIONS - 1. Uses lwIP, but
 * exposes no lwIP types to the caller. None of these functions wait: the
 * caller keeps the network polled and checks again.
 */
#ifndef TCPCONN_H
#define TCPCONN_H

#include <windows.h>

#define MAXIMUM_CONNECTIONS  16    /* must match lwipopts.h */

/* States returned by Connection_State */
#define CONNECTION_NEW          0  /* opened, connect not yet called */
#define CONNECTION_CONNECTING   1
#define CONNECTION_ESTABLISHED  2  /* also after the other end closes */
#define CONNECTION_REFUSED      3  /* connect failed */
#define CONNECTION_RESET        4  /* an established connection broke */
#define CONNECTION_TIMED_OUT    5  /* nobody answered the connect */
#define CONNECTION_LISTENING    6  /* waiting for others to connect to us */
#define CONNECTION_DATAGRAM     7  /* the number is used by a UDP socket */

/* Results of Connection_Bind */
#define BIND_OK       0
#define BIND_IN_USE   1     /* something else has that port */
#define BIND_INVALID  2     /* already bound or connected */

/* Returns a connection number, or -1 if none is free */
int Connection_Open(void);

/* Set a number aside for a UDP socket (see udpconn.h); -1 if none is free */
int Connection_Reserve(void);

/* "address" is 4 bytes in network order; "port" is an ordinary number */
BOOL Connection_Start(int number, const BYTE far *address, WORD port);

int Connection_State(int number);

/* Queue data to be sent. Returns how many bytes were accepted, maybe 0. */
int Connection_Send(int number, const char far *data, int length);

/*
 * Copy out received data. Returns how many bytes, 0 if none is waiting. With
 * "peek" the data stays to be read again.
 */
int Connection_Receive(int number, char far *buffer, int length, BOOL peek);

/* TRUE once the other end has finished sending */
BOOL Connection_Peer_Closed(int number);

/*
 * Get one end of a connection: ours, or the other end's if "peer" is TRUE.
 * The address is 4 bytes in network order; the port is an ordinary number.
 * Returns FALSE if that end is not known yet.
 */
BOOL Connection_Get_Address(int number, BOOL peer, BYTE far *address,
                            WORD far *port);

/* How many received bytes are waiting to be read */
WORD Connection_Available(int number);

/* TRUE if there is room to send more */
BOOL Connection_Writable(int number);

void Connection_Set_Options(int number, BOOL no_delay, BOOL keep_alive,
                            BOOL reuse_address);

/* Throw away anything received, now and from now on */
void Connection_Shutdown_Receive(int number);

/* Tell the other end we have finished sending. FALSE if it cannot be done. */
BOOL Connection_Shutdown_Send(int number);

/*
 * Choose the local address (4 bytes, all zero for any) and port (0 to have
 * one picked). Returns one of the BIND_ values.
 */
int Connection_Bind(int number, const BYTE far *address, WORD port);

/* Start accepting connections on a bound connection */
BOOL Connection_Listen(int number);

/* TRUE if someone has connected and is waiting to be accepted */
BOOL Connection_Accept_Waiting(int listener);

/* Returns the number of a waiting connection, or -1 if there is none */
int Connection_Accept(int listener);

void Connection_Close(int number);

/* Close at once, discarding unsent data (the other end sees a reset) */
void Connection_Abort(int number);

#endif
