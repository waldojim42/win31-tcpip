/* select, and the calls that change how a socket behaves */
#include "winsock_internal.h"
#include "debuglog.h"

/* Which question select is asking about a socket */
#define SET_READABLE   0
#define SET_WRITABLE   1
#define SET_EXCEPTION  2
#define SET_COUNT      3

static BOOL Socket_Is_Ready(int number, int question)
{
    int state = Connection_State(number);

    if (Sockets[number].is_datagram) {
        if (question == SET_READABLE)
            return Datagram_Waiting(number);
        return question == SET_WRITABLE;    /* UDP can always send */
    }
    if (question == SET_READABLE && state == CONNECTION_LISTENING)
        return Connection_Accept_Waiting(number);
    if (question == SET_READABLE)       /* recv would not have to wait */
        return Connection_Available(number) > 0 ||
               Connection_Peer_Closed(number) || state == CONNECTION_RESET;
    if (question == SET_WRITABLE)       /* send would not have to wait */
        return state == CONNECTION_ESTABLISHED && Connection_Writable(number);
    /* An exception means a connection attempt failed */
    return state == CONNECTION_REFUSED || state == CONNECTION_TIMED_OUT;
}

static int Count_Ready(fd_set FAR *sets[SET_COUNT])
{
    unsigned int position;
    int question;
    int count = 0;

    for (question = 0; question < SET_COUNT; question++) {
        if (sets[question] == NULL)
            continue;
        for (position = 0; position < sets[question]->fd_count; position++) {
            if (Socket_Is_Ready((int)sets[question]->fd_array[position] - 1,
                                question))
                count++;
        }
    }
    return count;
}

/* Remove the sockets that are not ready, which is how select answers */
static void Keep_Only_Ready(fd_set FAR *sets[SET_COUNT])
{
    unsigned int position;
    unsigned int kept;
    int question;
    SOCKET socket_handle;

    for (question = 0; question < SET_COUNT; question++) {
        if (sets[question] == NULL)
            continue;
        kept = 0;
        for (position = 0; position < sets[question]->fd_count; position++) {
            socket_handle = sets[question]->fd_array[position];
            if (Socket_Is_Ready((int)socket_handle - 1, question))
                sets[question]->fd_array[kept++] = socket_handle;
        }
        sets[question]->fd_count = kept;
    }
}

int __loadds PASCAL FAR select(int unused_count, fd_set FAR *read_set,
                               fd_set FAR *write_set,
                               fd_set FAR *exception_set,
                               const struct timeval FAR *timeout)
{
    fd_set FAR *sets[SET_COUNT];
    unsigned int position;
    unsigned int socket_count = 0;
    DWORD start_time;
    DWORD timeout_ms = 0;
    int question;
    int ready;
    int error = 0;

    if (!Check_Can_Call())
        return SOCKET_ERROR;

    sets[SET_READABLE] = read_set;
    sets[SET_WRITABLE] = write_set;
    sets[SET_EXCEPTION] = exception_set;
    for (question = 0; question < SET_COUNT; question++) {
        if (sets[question] == NULL)
            continue;
        for (position = 0; position < sets[question]->fd_count; position++) {
            if (Check_Socket(sets[question]->fd_array[position]) < 0)
                return SOCKET_ERROR;
            socket_count++;
        }
    }
    if (socket_count == 0) {
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    }
    if (timeout != NULL)
        timeout_ms = timeout->tv_sec * 1000UL + timeout->tv_usec / 1000;

    Debug_Count(DEBUG_SELECT, 1);

    /* A NULL timeout means wait for as long as it takes */
    start_time = GetTickCount();
    Begin_Blocking();
    for (;;) {
        Run_Network();
        ready = Count_Ready(sets);
        if (ready > 0 ||
            (timeout != NULL && GetTickCount() - start_time >= timeout_ms))
            break;
        if (!Keep_Windows_Running()) {
            error = WSAEINTR;
            break;
        }
    }
    End_Blocking();

    if (error != 0) {
        Last_Error = error;
        return SOCKET_ERROR;
    }
    if (ready == 0)
        Debug_Count(DEBUG_SELECT_NOTHING, 1);
    Keep_Only_Ready(sets);
    return ready;
}

int __loadds PASCAL FAR ioctlsocket(SOCKET socket_handle, long command,
                                    u_long FAR *argument)
{
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    Debug_Count(DEBUG_IOCTL, 1);
    if (argument == NULL) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }

    if (command == FIONBIO) {
        /* A socket using WSAAsyncSelect has to stay non-blocking */
        if (*argument == 0 && Sockets[number].wanted_events != 0) {
            Last_Error = WSAEINVAL;
            return SOCKET_ERROR;
        }
        Sockets[number].nonblocking = *argument != 0;
    } else if (command == FIONREAD) {
        *argument = Sockets[number].is_datagram ? Datagram_Next_Size(number)
                                              : Connection_Available(number);
    } else if (command == SIOCATMARK) {
        *argument = TRUE;       /* there is never urgent data waiting */
    } else {
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    }
    return 0;
}

/* The on/off options, which are all stored the same way */
static BOOL *Find_Switch_Option(SOCKET_RECORD *record, int level, int option)
{
    if (level == IPPROTO_TCP && option == TCP_NODELAY)
        return &record->no_delay;
    if (level == SOL_SOCKET && option == SO_KEEPALIVE)
        return &record->keep_alive;
    if (level == SOL_SOCKET && option == SO_REUSEADDR)
        return &record->reuse_address;
    if (level == SOL_SOCKET && option == SO_BROADCAST)
        return &record->broadcast;
    return NULL;
}

int __loadds PASCAL FAR setsockopt(SOCKET socket_handle, int level,
                                   int option, const char FAR *value,
                                   int value_length)
{
    SOCKET_RECORD *record;
    BOOL *switch_option;
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (value == NULL || value_length < sizeof(int)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    record = &Sockets[number];
    switch_option = Find_Switch_Option(record, level, option);

    if (switch_option != NULL) {
        *switch_option = *(const int FAR *)value != 0;
        if (record->is_datagram)
            Datagram_Set_Options(number, record->reuse_address,
                                 record->broadcast);
        else
            Connection_Set_Options(number, record->no_delay,
                                   record->keep_alive, record->reuse_address);
    } else if (level == SOL_SOCKET && option == SO_LINGER) {
        if (value_length < sizeof(struct linger)) {
            Last_Error = WSAEFAULT;
            return SOCKET_ERROR;
        }
        record->linger_option = *(const struct linger FAR *)value;
    } else if (level == SOL_SOCKET && option == (int)SO_DONTLINGER) {
        record->linger_option.l_onoff = *(const int FAR *)value == 0;
    } else {
        Last_Error = WSAENOPROTOOPT;
        return SOCKET_ERROR;
    }
    return 0;
}

int __loadds PASCAL FAR getsockopt(SOCKET socket_handle, int level,
                                   int option, char FAR *value,
                                   int FAR *value_length)
{
    SOCKET_RECORD *record;
    BOOL *switch_option;
    int result;
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (value == NULL || value_length == NULL ||
        *value_length < sizeof(int)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    record = &Sockets[number];
    switch_option = Find_Switch_Option(record, level, option);

    if (level == SOL_SOCKET && option == SO_LINGER) {
        if (*value_length < sizeof(struct linger)) {
            Last_Error = WSAEFAULT;
            return SOCKET_ERROR;
        }
        *(struct linger FAR *)value = record->linger_option;
        *value_length = sizeof(struct linger);
        return 0;
    }

    if (switch_option != NULL) {
        result = *switch_option;
    } else if (level == SOL_SOCKET && option == (int)SO_DONTLINGER) {
        result = !record->linger_option.l_onoff;
    } else if (level == SOL_SOCKET && option == SO_TYPE) {
        result = record->is_datagram ? SOCK_DGRAM : SOCK_STREAM;
    } else if (level == SOL_SOCKET && option == SO_ERROR) {
        result = record->pending_error;
        record->pending_error = 0;          /* reading it clears it */
    } else {
        Last_Error = WSAENOPROTOOPT;
        return SOCKET_ERROR;
    }
    *(int FAR *)value = result;
    *value_length = sizeof(int);
    return 0;
}

/* "how" is 0 to stop receiving, 1 to stop sending, 2 for both */
int __loadds PASCAL FAR shutdown(SOCKET socket_handle, int how)
{
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (how < 0 || how > 2) {
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    }
    if (Sockets[number].is_datagram) {      /* nothing to tell anyone */
        if (how != 1)
            Sockets[number].receive_shut = TRUE;
        if (how != 0)
            Sockets[number].send_shut = TRUE;
        return 0;
    }
    if (Connection_State(number) != CONNECTION_ESTABLISHED) {
        Last_Error = WSAENOTCONN;
        return SOCKET_ERROR;
    }
    if (how != 1) {
        Sockets[number].receive_shut = TRUE;
        Connection_Shutdown_Receive(number);
    }
    if (how != 0 && !Sockets[number].send_shut) {
        if (!Connection_Shutdown_Send(number)) {
            Last_Error = WSAENOBUFS;
            return SOCKET_ERROR;
        }
        Sockets[number].send_shut = TRUE;
    }
    return 0;
}
