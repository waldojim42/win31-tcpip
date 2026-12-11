/* The calls for accepting incoming connections: bind, listen and accept */
#include "winsock_internal.h"
#include <string.h>
#include "netif_pktdrv.h"

int __loadds PASCAL FAR bind(SOCKET socket_handle,
                             const struct sockaddr FAR *name, int name_length)
{
    const struct sockaddr_in FAR *local;
    BYTE our_address[IP_ADDRESS_BYTES];
    int number = Check_Socket(socket_handle);
    int result;

    if (number < 0)
        return SOCKET_ERROR;
    if (name == NULL || name_length < sizeof(struct sockaddr_in)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    local = (const struct sockaddr_in FAR *)name;
    if (local->sin_family != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return SOCKET_ERROR;
    }
    /* The address must be "any" or our own */
    Network_Get_Address(our_address);
    if (local->sin_addr.s_addr != INADDR_ANY &&
        _fmemcmp(&local->sin_addr, our_address, IP_ADDRESS_BYTES) != 0) {
        Last_Error = WSAEADDRNOTAVAIL;
        return SOCKET_ERROR;
    }
    if (Sockets[number].is_datagram)
        result = Datagram_Bind(number, (const BYTE FAR *)&local->sin_addr,
                               ntohs(local->sin_port));
    else
        result = Connection_Bind(number, (const BYTE FAR *)&local->sin_addr,
                                 ntohs(local->sin_port));
    if (result == BIND_OK)
        return 0;
    Last_Error = result == BIND_IN_USE ? WSAEADDRINUSE : WSAEINVAL;
    return SOCKET_ERROR;
}

/* The backlog is not used: waiting connections are limited by free sockets */
int __loadds PASCAL FAR listen(SOCKET socket_handle, int backlog)
{
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (Sockets[number].is_datagram) {
        Last_Error = WSAEOPNOTSUPP;
        return SOCKET_ERROR;
    }
    if (!Connection_Listen(number)) {
        Last_Error = WSAEINVAL;         /* usually: bind was not called */
        return SOCKET_ERROR;
    }
    return 0;
}

/* Wait for someone to connect. Returns 0 or a Winsock error code. */
static int Wait_For_Caller(int number)
{
    while (!Connection_Accept_Waiting(number)) {
        Run_Network();
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return 0;
}

SOCKET __loadds PASCAL FAR accept(SOCKET socket_handle,
                                  struct sockaddr FAR *address,
                                  int FAR *address_length)
{
    int listener = Check_Socket(socket_handle);
    int number;
    int error = 0;
    SOCKET accepted;

    if (listener < 0)
        return INVALID_SOCKET;
    if (Sockets[listener].is_datagram) {
        Last_Error = WSAEOPNOTSUPP;
        return INVALID_SOCKET;
    }
    if (Connection_State(listener) != CONNECTION_LISTENING) {
        Last_Error = WSAEINVAL;
        return INVALID_SOCKET;
    }
    if (address != NULL && (address_length == NULL ||
                            *address_length < sizeof(struct sockaddr_in))) {
        Last_Error = WSAEFAULT;
        return INVALID_SOCKET;
    }

    /* Calling accept allows another FD_ACCEPT */
    Sockets[listener].armed_events |=
        Sockets[listener].wanted_events & FD_ACCEPT;

    if (!Connection_Accept_Waiting(listener)) {
        if (Sockets[listener].nonblocking) {
            Last_Error = WSAEWOULDBLOCK;
            return INVALID_SOCKET;
        }
        Begin_Blocking();
        error = Wait_For_Caller(listener);
        End_Blocking();
        if (error != 0) {
            Last_Error = error;
            return INVALID_SOCKET;
        }
    }

    number = Connection_Accept(listener);
    accepted = (SOCKET)(number + 1);

    /* The new socket behaves like the listening one, as the standard says */
    Sockets[number] = Sockets[listener];
    Sockets[number].owner = GetCurrentTask();
    Sockets[number].armed_events = Sockets[number].wanted_events;
    Sockets[number].pending_error = 0;

    if (address != NULL)
        getpeername(accepted, address, address_length);
    Post_Socket_Events();       /* data or another caller may be waiting */
    return accepted;
}
