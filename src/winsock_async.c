/*
 * The asynchronous calls: instead of making the program wait, we post a
 * Windows message to it when something happens.
 */
#include "winsock_internal.h"
#include <string.h>
#include "netif_pktdrv.h"
#include "reverse.h"
#include "debuglog.h"

#define MAXIMUM_ASYNC_LOOKUPS  4
#define ASYNC_LOOKUP_TIMEOUT_MS  30000

typedef struct {
    BOOL in_use;
    HTASK owner;                /* the program that asked */
    BOOL by_address;            /* finding a name rather than an address */
    BYTE address[IP_ADDRESS_BYTES];     /* the one given, if by_address */
    HANDLE handle;              /* identifies the request to the program */
    HWND window;
    UINT message;
    char FAR *buffer;           /* the program's buffer for the answer */
    int buffer_length;
    int lookup_number;          /* -1 if no network lookup is needed */
    DWORD start_time;
    char name[HOST_NAME_SIZE];
} ASYNC_LOOKUP;

static ASYNC_LOOKUP Async_Lookups[MAXIMUM_ASYNC_LOOKUPS];
static WORD Last_Handle;

/* The layout we build in the program's buffer */
typedef struct {
    struct hostent entry;
    char FAR *alias_list[1];            /* no aliases: just NULL */
    char FAR *address_list[2];          /* one address, then NULL */
    BYTE address[IP_ADDRESS_BYTES];
    char name[1];                       /* really as long as the name */
} HOST_ANSWER;

/* Post one event to a socket's window, and don't post it again for now */
static BOOL Post_Event(int number, long event, int error)
{
    SOCKET_RECORD *record = &Sockets[number];

    if (!PostMessage(record->event_window, record->event_message,
                     (WPARAM)(number + 1),
                     WSAMAKESELECTREPLY(event, error)))
        return FALSE;           /* queue full: we will try again later */
    Debug_Count(event == FD_READ ? DEBUG_READ_EVENTS : DEBUG_OTHER_EVENTS, 1);
    record->armed_events &= ~event;
    return TRUE;
}

/* Post any socket events that have become due */
void Post_Socket_Events(void)
{
    SOCKET_RECORD *record;
    int number;
    int state;
    int error;

    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        record = &Sockets[number];
        if (!record->is_open)
            continue;
        state = Connection_State(number);

        if (record->is_datagram) {
            if ((record->armed_events & FD_WRITE) && !record->send_shut)
                Post_Event(number, FD_WRITE, 0);
            if ((record->armed_events & FD_READ) && !record->receive_shut &&
                Datagram_Waiting(number))
                Post_Event(number, FD_READ, 0);
            continue;
        }

        if (record->connect_pending && state != CONNECTION_CONNECTING) {
            error = 0;
            if (state == CONNECTION_REFUSED)
                error = WSAECONNREFUSED;
            else if (state == CONNECTION_TIMED_OUT)
                error = WSAETIMEDOUT;
            record->pending_error = error;
            if ((record->armed_events & FD_CONNECT) &&
                !Post_Event(number, FD_CONNECT, error))
                continue;
            record->connect_pending = FALSE;
        }

        if ((record->armed_events & FD_WRITE) && !record->send_shut &&
            state == CONNECTION_ESTABLISHED && Connection_Writable(number))
            Post_Event(number, FD_WRITE, 0);

        if ((record->armed_events & FD_READ) && !record->receive_shut &&
            Connection_Available(number) > 0)
            Post_Event(number, FD_READ, 0);

        if ((record->armed_events & FD_ACCEPT) &&
            state == CONNECTION_LISTENING && Connection_Accept_Waiting(number))
            Post_Event(number, FD_ACCEPT, 0);

        if (record->armed_events & FD_CLOSE) {
            if (state == CONNECTION_RESET)
                Post_Event(number, FD_CLOSE, WSAECONNRESET);
            else if (Connection_Peer_Closed(number))
                Post_Event(number, FD_CLOSE, 0);
        }
    }
}

int __loadds PASCAL FAR WSAAsyncSelect(SOCKET socket_handle, HWND window,
                                       u_int message, long events)
{
    SOCKET_RECORD *record;
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (events != 0 && !IsWindow(window)) {
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    }
    record = &Sockets[number];
    record->nonblocking = TRUE;         /* the standard says this happens */
    record->event_window = window;
    record->event_message = message;
    record->wanted_events = events;
    record->armed_events = events;
    Post_Socket_Events();               /* something may be due already */
    return 0;
}

HANDLE Next_Async_Handle(void)
{
    if (++Last_Handle == 0)             /* 0 means failure, so skip it */
        Last_Handle = 1;
    return (HANDLE)Last_Handle;
}

/* Stop any network activity for a request and free it */
static void Release_Request(ASYNC_LOOKUP *request)
{
    if (request->lookup_number >= 0) {
        if (request->by_address)
            Reverse_Stop();
        else
            Lookup_Release(request->lookup_number);
    }
    request->in_use = FALSE;
}

/* Fill the program's buffer and tell it the lookup is over */
static void Finish_Async_Lookup(ASYNC_LOOKUP *request, const BYTE *address,
                                int error)
{
    HOST_ANSWER FAR *answer = (HOST_ANSWER FAR *)request->buffer;
    int needed = 0;

    if (error == 0) {
        needed = sizeof(HOST_ANSWER) + strlen(request->name);
        if (needed > request->buffer_length) {
            error = WSAENOBUFS;         /* "needed" tells the right size */
        } else {
            _fmemcpy(answer->address, address, IP_ADDRESS_BYTES);
            lstrcpy(answer->name, request->name);
            answer->alias_list[0] = NULL;
            answer->address_list[0] = (char FAR *)answer->address;
            answer->address_list[1] = NULL;
            answer->entry.h_name = answer->name;
            answer->entry.h_aliases = answer->alias_list;
            answer->entry.h_addrtype = AF_INET;
            answer->entry.h_length = IP_ADDRESS_BYTES;
            answer->entry.h_addr_list = answer->address_list;
        }
    }
    if (!PostMessage(request->window, request->message,
                     (WPARAM)request->handle,
                     WSAMAKEASYNCREPLY(needed, error)))
        return;                 /* queue full: we will try again later */

    Release_Request(request);
}

/* See whether any lookups have finished or taken too long */
void Check_Async_Lookups(void)
{
    ASYNC_LOOKUP *request;
    BYTE address[IP_ADDRESS_BYTES];
    int index;
    int state;

    for (index = 0; index < MAXIMUM_ASYNC_LOOKUPS; index++) {
        request = &Async_Lookups[index];
        if (!request->in_use)
            continue;

        if (request->by_address) {
            _fmemcpy(address, request->address, IP_ADDRESS_BYTES);
            state = request->lookup_number < 0
                        ? LOOKUP_FOUND
                        : Reverse_Check(request->name, HOST_NAME_SIZE);
        } else if (request->lookup_number < 0) {
            Network_Get_Address(address);
            state = LOOKUP_FOUND;
        } else {
            state = Lookup_Check(request->lookup_number, address);
        }

        if (state == LOOKUP_FOUND)
            Finish_Async_Lookup(request, address, 0);
        else if (state == LOOKUP_FAILED)
            Finish_Async_Lookup(request, NULL, WSAHOST_NOT_FOUND);
        else if (GetTickCount() - request->start_time
                     >= ASYNC_LOOKUP_TIMEOUT_MS)
            Finish_Async_Lookup(request, NULL, WSATRY_AGAIN);
    }
}

/* Forget a program's lookups without telling it; 0 forgets everyone's */
void Cancel_Async_Lookups(HTASK task)
{
    int index;

    for (index = 0; index < MAXIMUM_ASYNC_LOOKUPS; index++) {
        if (Async_Lookups[index].in_use &&
            (task == 0 || Async_Lookups[index].owner == task))
            Release_Request(&Async_Lookups[index]);
    }
}

int __loadds PASCAL FAR WSACancelAsyncRequest(HANDLE handle)
{
    int index;

    if (!Check_Can_Call())
        return SOCKET_ERROR;
    for (index = 0; index < MAXIMUM_ASYNC_LOOKUPS; index++) {
        if (Async_Lookups[index].in_use &&
            Async_Lookups[index].handle == handle) {
            Release_Request(&Async_Lookups[index]);
            return 0;
        }
    }
    Last_Error = WSAEINVAL;             /* unknown, or already finished */
    return SOCKET_ERROR;
}

/* A free request slot, or NULL after setting the error */
static ASYNC_LOOKUP *Find_Free_Request(void)
{
    int index;

    for (index = 0; index < MAXIMUM_ASYNC_LOOKUPS; index++) {
        if (!Async_Lookups[index].in_use)
            return &Async_Lookups[index];
    }
    Last_Error = WSAEWOULDBLOCK;        /* too many at once */
    return NULL;
}

/* Fill in the rest of a request and set it going */
static HANDLE Start_Request(ASYNC_LOOKUP *request, HWND window, u_int message,
                            char FAR *buffer, int buffer_length)
{
    HANDLE handle = Next_Async_Handle();

    request->handle = handle;
    request->owner = GetCurrentTask();
    request->window = window;
    request->message = message;
    request->buffer = buffer;
    request->buffer_length = buffer_length;
    request->start_time = GetTickCount();
    request->in_use = TRUE;

    Check_Async_Lookups();              /* the answer may be known already */
    return handle;
}

HANDLE __loadds PASCAL FAR WSAAsyncGetHostByName(HWND window, u_int message,
                                                 const char FAR *name,
                                                 char FAR *buffer,
                                                 int buffer_length)
{
    ASYNC_LOOKUP *request;

    if (!Check_Can_Call())
        return 0;
    if (name == NULL || buffer == NULL || lstrlen(name) >= HOST_NAME_SIZE) {
        Last_Error = WSAEFAULT;
        return 0;
    }
    request = Find_Free_Request();
    if (request == NULL)
        return 0;

    request->by_address = FALSE;
    lstrcpy(request->name, name);
    if (Is_Own_Host_Name(name)) {
        request->lookup_number = -1;
    } else {
        request->lookup_number = Lookup_Start(request->name);
        if (request->lookup_number < 0) {
            Last_Error = WSANO_RECOVERY;
            return 0;
        }
    }
    return Start_Request(request, window, message, buffer, buffer_length);
}

HANDLE __loadds PASCAL FAR WSAAsyncGetHostByAddr(HWND window, u_int message,
                                                 const char FAR *address,
                                                 int length, int type,
                                                 char FAR *buffer,
                                                 int buffer_length)
{
    ASYNC_LOOKUP *request;
    BYTE our_address[IP_ADDRESS_BYTES];

    if (!Check_Can_Call())
        return 0;
    if (address == NULL || buffer == NULL || length != IP_ADDRESS_BYTES) {
        Last_Error = WSAEFAULT;
        return 0;
    }
    if (type != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return 0;
    }
    request = Find_Free_Request();
    if (request == NULL)
        return 0;

    request->by_address = TRUE;
    _fmemcpy(request->address, address, IP_ADDRESS_BYTES);
    Network_Get_Address(our_address);
    if (_fmemcmp(request->address, our_address, IP_ADDRESS_BYTES) == 0) {
        gethostname(request->name, HOST_NAME_SIZE);
        request->lookup_number = -1;
    } else {
        if (!Reverse_Start(request->address)) {
            Last_Error = WSAEWOULDBLOCK;    /* only one at a time */
            return 0;
        }
        request->lookup_number = 0;         /* just means "using the network" */
    }
    return Start_Request(request, window, message, buffer, buffer_length);
}
