/* sendto, recvfrom, and what the other calls do on a UDP socket */
#include "winsock_internal.h"
#include <string.h>

/* Take apart an address given by the program. FALSE sets the error. */
BOOL Read_Socket_Address(const struct sockaddr FAR *name, int name_length,
                         BYTE FAR *address, WORD FAR *port)
{
    const struct sockaddr_in FAR *source =
        (const struct sockaddr_in FAR *)name;

    if (name == NULL || name_length < sizeof(struct sockaddr_in)) {
        Last_Error = WSAEFAULT;
        return FALSE;
    }
    if (source->sin_family != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return FALSE;
    }
    _fmemcpy(address, &source->sin_addr, IP_ADDRESS_BYTES);
    *port = ntohs(source->sin_port);
    return TRUE;
}

/* Put an address together for the program. The caller has checked room. */
void Write_Socket_Address(struct sockaddr FAR *name, int FAR *name_length,
                          const BYTE FAR *address, WORD port)
{
    struct sockaddr_in FAR *result = (struct sockaddr_in FAR *)name;

    _fmemset(result, 0, sizeof(struct sockaddr_in));
    result->sin_family = AF_INET;
    result->sin_port = htons(port);
    _fmemcpy(&result->sin_addr, address, IP_ADDRESS_BYTES);
    *name_length = sizeof(struct sockaddr_in);
}

/* connect on a UDP socket just remembers who we are talking to */
int Connect_Datagram(int number, const struct sockaddr FAR *name,
                     int name_length)
{
    BYTE address[IP_ADDRESS_BYTES];
    WORD port;

    if (!Read_Socket_Address(name, name_length, address, &port))
        return SOCKET_ERROR;
    if (!Datagram_Connect(number, address, port)) {
        Last_Error = WSAENETUNREACH;
        return SOCKET_ERROR;
    }
    return 0;
}

/* "address" NULL means send to the connected peer */
int Send_Datagram(int number, const char FAR *buffer, int length,
                  const BYTE FAR *address, WORD port)
{
    static const BYTE broadcast_address[IP_ADDRESS_BYTES] =
        { 255, 255, 255, 255 };

    if (length > MAXIMUM_DATAGRAM) {
        Last_Error = WSAEMSGSIZE;
    } else if (address == NULL && !Datagram_Is_Connected(number)) {
        Last_Error = WSAENOTCONN;
    } else if (address != NULL && !Sockets[number].broadcast &&
               _fmemcmp(address, broadcast_address, IP_ADDRESS_BYTES) == 0) {
        Last_Error = WSAEACCES;     /* needs the SO_BROADCAST option first */
    } else if (!Datagram_Send(number, buffer, length, address, port)) {
        Last_Error = WSAENOBUFS;
    } else {
        return length;
    }
    return SOCKET_ERROR;
}

/* Wait for a datagram to arrive. Returns 0 or a Winsock error code. */
static int Wait_For_Datagram(int number)
{
    while (!Datagram_Waiting(number)) {
        Run_Network();
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return 0;
}

/* "from" may be NULL if the program does not care who sent it */
int Receive_Datagram(int number, char FAR *buffer, int length, int flags,
                     struct sockaddr FAR *from, int FAR *from_length)
{
    BYTE address[IP_ADDRESS_BYTES];
    WORD port;
    BOOL truncated;
    int received;
    int error;

    if (!Datagram_Is_Bound(number)) {
        Last_Error = WSAEINVAL;     /* nothing could ever arrive */
        return SOCKET_ERROR;
    }
    /* Reading allows another FD_READ */
    Sockets[number].armed_events |= Sockets[number].wanted_events & FD_READ;

    if (!Datagram_Waiting(number)) {
        if (Sockets[number].nonblocking) {
            Last_Error = WSAEWOULDBLOCK;
            return SOCKET_ERROR;
        }
        Begin_Blocking();
        error = Wait_For_Datagram(number);
        End_Blocking();
        if (error != 0) {
            Last_Error = error;
            return SOCKET_ERROR;
        }
    }
    received = Datagram_Receive(number, buffer, length, address, &port,
                                (flags & MSG_PEEK) != 0, &truncated);
    Post_Socket_Events();           /* another may be waiting */
    if (from != NULL)
        Write_Socket_Address(from, from_length, address, port);
    if (truncated) {
        Last_Error = WSAEMSGSIZE;   /* the rest of it is lost */
        return SOCKET_ERROR;
    }
    return received;
}

int __loadds PASCAL FAR sendto(SOCKET socket_handle, const char FAR *buffer,
                               int length, int flags,
                               const struct sockaddr FAR *to, int to_length)
{
    BYTE address[IP_ADDRESS_BYTES];
    WORD port;
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    /* On a TCP socket the address means nothing: it is just send */
    if (!Sockets[number].is_datagram)
        return send(socket_handle, buffer, length, flags);

    if (flags != 0) {
        Last_Error = WSAEOPNOTSUPP;
        return SOCKET_ERROR;
    }
    if (buffer == NULL || length < 0) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (Sockets[number].send_shut) {
        Last_Error = WSAESHUTDOWN;
        return SOCKET_ERROR;
    }
    if (to == NULL)
        return Send_Datagram(number, buffer, length, NULL, 0);
    if (!Read_Socket_Address(to, to_length, address, &port))
        return SOCKET_ERROR;
    return Send_Datagram(number, buffer, length, address, port);
}

int __loadds PASCAL FAR recvfrom(SOCKET socket_handle, char FAR *buffer,
                                 int length, int flags,
                                 struct sockaddr FAR *from,
                                 int FAR *from_length)
{
    int number = Check_Socket(socket_handle);
    int received;

    if (number < 0)
        return SOCKET_ERROR;
    if (from != NULL && (from_length == NULL ||
                         *from_length < sizeof(struct sockaddr_in))) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (!Sockets[number].is_datagram) {
        received = recv(socket_handle, buffer, length, flags);
        if (received != SOCKET_ERROR && from != NULL)
            getpeername(socket_handle, from, from_length);
        return received;
    }
    if ((flags & ~MSG_PEEK) != 0) {
        Last_Error = WSAEOPNOTSUPP;
        return SOCKET_ERROR;
    }
    if (buffer == NULL || length < 0) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (Sockets[number].receive_shut) {
        Last_Error = WSAESHUTDOWN;
        return SOCKET_ERROR;
    }
    return Receive_Datagram(number, buffer, length, flags, from, from_length);
}
