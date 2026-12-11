/* Things shared between the source files that make up WINSOCK.DLL */
#ifndef WINSOCK_INTERNAL_H
#define WINSOCK_INTERNAL_H

#include <windows.h>
#include <winsock.h>
#include "lookup.h"
#include "tcpconn.h"
#include "udpconn.h"

#define HOST_NAME_SIZE  256

/* What we remember about each socket, beyond the connection itself */
typedef struct {
    BOOL is_open;
    HTASK owner;                /* the program that created it */
    BOOL is_datagram;           /* UDP rather than TCP */
    BOOL nonblocking;
    BOOL connect_pending;       /* a non-blocking connect has not finished */
    int pending_error;          /* reported by the SO_ERROR option */

    /* From WSAAsyncSelect */
    HWND event_window;
    UINT event_message;
    long wanted_events;         /* FD_ flags the program asked for */
    long armed_events;          /* the ones we may post right now */

    BOOL receive_shut;          /* from shutdown */
    BOOL send_shut;

    /* Options */
    BOOL no_delay;
    BOOL keep_alive;
    BOOL reuse_address;
    BOOL broadcast;
    struct linger linger_option;
} SOCKET_RECORD;

/* A SOCKET value is its connection number plus 1, so 0 is never used */
extern SOCKET_RECORD Sockets[MAXIMUM_CONNECTIONS];

extern int Startup_Count;       /* WSAStartup calls not yet undone */
extern int Last_Error;          /* what WSAGetLastError reports */

/* In winsock_dll.c */
BOOL Check_Can_Call(void);
int Check_Socket(SOCKET socket_handle);
void Run_Network(void);
BOOL Is_Own_Host_Name(const char FAR *name);
void Close_One_Socket(int number);

/* In winsock_tasks.c */
BOOL Register_Task(void);
BOOL Unregister_Task(void);
BOOL Reap_Dead_Tasks(void);
BOOL Keep_Windows_Running(void);
BOOL Is_Blocking(void);             /* is this program waiting in a call? */
void Begin_Blocking(void);
void End_Blocking(void);

/* In winsock_datagram.c */
BOOL Read_Socket_Address(const struct sockaddr FAR *name, int name_length,
                         BYTE FAR *address, WORD FAR *port);
void Write_Socket_Address(struct sockaddr FAR *name, int FAR *name_length,
                          const BYTE FAR *address, WORD port);
int Connect_Datagram(int number, const struct sockaddr FAR *name,
                     int name_length);
int Send_Datagram(int number, const char FAR *buffer, int length,
                  const BYTE FAR *address, WORD port);
int Receive_Datagram(int number, char FAR *buffer, int length, int flags,
                     struct sockaddr FAR *from, int FAR *from_length);

/* In winsock_async.c */
void Post_Socket_Events(void);
void Check_Async_Lookups(void);
void Cancel_Async_Lookups(HTASK task);      /* 0 for everyone's */
HANDLE Next_Async_Handle(void);

#endif
