/* TCP connections using lwIP's callback API */
#include <string.h>
#include "lwip/tcp.h"
#include "tcpconn.h"
#include "debuglog.h"

/* Largest piece handed to lwIP at once, so it fits in lwIP's small heap */
#define LARGEST_SEND_PIECE  512

typedef struct {
    BOOL in_use;
    int state;
    BOOL peer_closed;
    BOOL discard_received;      /* receiving has been shut down */
    BOOL send_shut;             /* we have said we are finished sending */
    int waiting_for;            /* listener's number + 1 until accepted */
    struct tcp_pcb *pcb;        /* lwIP's connection; NULL once it is gone */
    struct pbuf *received;      /* data the program has not read yet */
} CONNECTION;

static CONNECTION Connections[MAXIMUM_CONNECTIONS];

/* Stop lwIP calling us about this connection; it carries on by itself */
static void Detach(CONNECTION *connection)
{
    tcp_arg(connection->pcb, NULL);
    tcp_recv(connection->pcb, NULL);
    tcp_err(connection->pcb, NULL);
}

/* lwIP calls this when data arrives; data == NULL means the peer closed */
static err_t Handle_Data(void *argument, struct tcp_pcb *pcb,
                         struct pbuf *data, err_t error)
{
    CONNECTION *connection = (CONNECTION *)argument;

    if (data == NULL) {
        connection->peer_closed = TRUE;
        /*
         * If we had also finished sending, lwIP will free the connection
         * later without telling us, so let go of it now.
         */
        if (connection->send_shut && connection->pcb != NULL) {
            Detach(connection);
            connection->pcb = NULL;
        }
        return ERR_OK;
    }
    if (connection->discard_received) {
        tcp_recved(pcb, data->tot_len);
        pbuf_free(data);
        return ERR_OK;
    }
    /*
     * Keep the data until the program reads it. We only tell lwIP it has
     * been used at that point, which stops the sender from overrunning us.
     */
    if (connection->received == NULL)
        connection->received = data;
    else
        pbuf_cat(connection->received, data);
    return ERR_OK;
}

static err_t Handle_Connected(void *argument, struct tcp_pcb *pcb,
                              err_t error)
{
    ((CONNECTION *)argument)->state = CONNECTION_ESTABLISHED;
    return ERR_OK;
}

/* lwIP calls this when it has freed a connection on its own */
static void Handle_Error(void *argument, err_t error)
{
    CONNECTION *connection = (CONNECTION *)argument;
    char note[80];

    connection->pcb = NULL;
    if (error == ERR_CLSD)      /* both ends finished normally */
        return;
    wsprintf(note, "connection %d failed: %s (lwIP error %d)",
             (int)(connection - Connections) + 1,
             (LPSTR)(error == ERR_RST ? "reset by the other end"
                                      : "we gave up on it"),
             (int)error);
    Debug_Note(note);
    if (connection->state != CONNECTION_CONNECTING)
        connection->state = CONNECTION_RESET;
    else if (error == ERR_ABRT) /* lwIP gave up waiting */
        connection->state = CONNECTION_TIMED_OUT;
    else
        connection->state = CONNECTION_REFUSED;
}

/* Returns an unused connection number, or -1 */
static int Find_Free_Connection(void)
{
    int number;

    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        if (!Connections[number].in_use)
            return number;
    }
    return -1;
}

/* Take over a connection number for an lwIP connection */
static void Set_Up_Connection(int number, struct tcp_pcb *pcb, int state)
{
    CONNECTION *connection = &Connections[number];

    memset(connection, 0, sizeof(*connection));
    connection->in_use = TRUE;
    connection->state = state;
    connection->pcb = pcb;
    tcp_arg(pcb, connection);
    tcp_recv(pcb, Handle_Data);
    tcp_err(pcb, Handle_Error);
}

int Connection_Open(void)
{
    int number = Find_Free_Connection();
    struct tcp_pcb *pcb;

    if (number < 0)
        return -1;
    pcb = tcp_new();
    if (pcb == NULL)
        return -1;
    Set_Up_Connection(number, pcb, CONNECTION_NEW);
    return number;
}

int Connection_Reserve(void)
{
    int number = Find_Free_Connection();

    if (number < 0)
        return -1;
    memset(&Connections[number], 0, sizeof(Connections[number]));
    Connections[number].in_use = TRUE;
    Connections[number].state = CONNECTION_DATAGRAM;
    return number;
}

/*
 * lwIP calls this when someone connects to a listening connection. It gets a
 * number straight away, so that nothing it sends is lost before accept.
 */
static err_t Handle_Incoming(void *argument, struct tcp_pcb *new_pcb,
                             err_t error)
{
    int listener = (int)((CONNECTION *)argument - Connections);
    int number;

    if (error != ERR_OK || new_pcb == NULL)
        return ERR_VAL;
    number = Find_Free_Connection();
    if (number < 0) {               /* no room: turn them away */
        tcp_abort(new_pcb);
        return ERR_ABRT;
    }
    Set_Up_Connection(number, new_pcb, CONNECTION_ESTABLISHED);
    Connections[number].waiting_for = listener + 1;
    return ERR_OK;
}

int Connection_Bind(int number, const BYTE far *address, WORD port)
{
    CONNECTION *connection = &Connections[number];
    ip_addr_t local;
    err_t result;

    if (connection->state != CONNECTION_NEW || connection->pcb == NULL ||
        connection->pcb->local_port != 0)
        return BIND_INVALID;
    memcpy(&local, address, sizeof(local));
    result = tcp_bind(connection->pcb, &local, port);
    if (result == ERR_OK)
        return BIND_OK;
    return result == ERR_USE ? BIND_IN_USE : BIND_INVALID;
}

BOOL Connection_Listen(int number)
{
    CONNECTION *connection = &Connections[number];
    struct tcp_pcb *listening_pcb;

    if (connection->state == CONNECTION_LISTENING)
        return TRUE;
    if (connection->state != CONNECTION_NEW || connection->pcb == NULL ||
        connection->pcb->local_port == 0)
        return FALSE;

    /* lwIP swaps in a smaller kind of pcb, and frees the old one */
    listening_pcb = tcp_listen(connection->pcb);
    if (listening_pcb == NULL)
        return FALSE;
    connection->pcb = listening_pcb;
    connection->state = CONNECTION_LISTENING;
    tcp_arg(listening_pcb, connection);
    tcp_accept(listening_pcb, Handle_Incoming);
    return TRUE;
}

/* The first connection waiting on this listener, or -1 */
static int Find_Waiting(int listener)
{
    int number;

    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        if (Connections[number].in_use &&
            Connections[number].waiting_for == listener + 1)
            return number;
    }
    return -1;
}

BOOL Connection_Accept_Waiting(int listener)
{
    return Find_Waiting(listener) >= 0;
}

int Connection_Accept(int listener)
{
    int number = Find_Waiting(listener);

    if (number >= 0)
        Connections[number].waiting_for = 0;
    return number;
}

BOOL Connection_Start(int number, const BYTE far *address, WORD port)
{
    CONNECTION *connection = &Connections[number];
    ip_addr_t target;

    if (connection->pcb == NULL)
        return FALSE;
    /* lwIP stores addresses in network byte order, as we received it */
    memcpy(&target, address, sizeof(target));
    connection->state = CONNECTION_CONNECTING;
    if (tcp_connect(connection->pcb, &target, port, Handle_Connected)
            != ERR_OK) {
        connection->state = CONNECTION_REFUSED;
        return FALSE;
    }
    return TRUE;
}

int Connection_State(int number)
{
    return Connections[number].state;
}

int Connection_Send(int number, const char far *data, int length)
{
    CONNECTION *connection = &Connections[number];
    u16_t piece;

    if (connection->pcb == NULL)
        return 0;

    /* Send no more than lwIP has room for */
    piece = tcp_sndbuf(connection->pcb);
    if (piece > LARGEST_SEND_PIECE)
        piece = LARGEST_SEND_PIECE;
    if (piece > (u16_t)length)
        piece = (u16_t)length;

    if (piece == 0 ||
        tcp_write(connection->pcb, data, piece, TCP_WRITE_FLAG_COPY) != ERR_OK)
        return 0;
    tcp_output(connection->pcb);
    return piece;
}

int Connection_Receive(int number, char far *buffer, int length, BOOL peek)
{
    CONNECTION *connection = &Connections[number];
    u16_t copied;

    if (connection->received == NULL)
        return 0;

    copied = pbuf_copy_partial(connection->received, buffer, (u16_t)length, 0);
    if (peek)
        return copied;
    connection->received = pbuf_free_header(connection->received, copied);

    /* Now the sender may send this much more */
    if (connection->pcb != NULL)
        tcp_recved(connection->pcb, copied);
    return copied;
}

BOOL Connection_Peer_Closed(int number)
{
    return Connections[number].peer_closed;
}

BOOL Connection_Get_Address(int number, BOOL peer, BYTE far *address,
                            WORD far *port)
{
    struct tcp_pcb *pcb = Connections[number].pcb;

    /* A listening connection has no other end */
    if (pcb == NULL || (peer && Connections[number].state
                                    == CONNECTION_LISTENING))
        return FALSE;
    if ((peer ? pcb->remote_port : pcb->local_port) == 0)
        return FALSE;
    memcpy(address, peer ? &pcb->remote_ip : &pcb->local_ip, 4);
    *port = peer ? pcb->remote_port : pcb->local_port;
    return TRUE;
}

WORD Connection_Available(int number)
{
    struct pbuf *received = Connections[number].received;

    return received == NULL ? 0 : received->tot_len;
}

BOOL Connection_Writable(int number)
{
    struct tcp_pcb *pcb = Connections[number].pcb;

    return pcb != NULL && tcp_sndbuf(pcb) >= LARGEST_SEND_PIECE;
}

void Connection_Set_Options(int number, BOOL no_delay, BOOL keep_alive,
                            BOOL reuse_address)
{
    struct tcp_pcb *pcb = Connections[number].pcb;

    if (pcb == NULL)
        return;
    if (reuse_address)
        ip_set_option(pcb, SOF_REUSEADDR);
    else
        ip_reset_option(pcb, SOF_REUSEADDR);
    /* A listening pcb has no room for the other two */
    if (Connections[number].state == CONNECTION_LISTENING)
        return;
    if (no_delay)
        tcp_nagle_disable(pcb);
    else
        tcp_nagle_enable(pcb);
    if (keep_alive)
        ip_set_option(pcb, SOF_KEEPALIVE);
    else
        ip_reset_option(pcb, SOF_KEEPALIVE);
}

void Connection_Shutdown_Receive(int number)
{
    CONNECTION *connection = &Connections[number];

    connection->discard_received = TRUE;
    if (connection->received != NULL) {
        if (connection->pcb != NULL)
            tcp_recved(connection->pcb, connection->received->tot_len);
        pbuf_free(connection->received);
        connection->received = NULL;
    }
}

BOOL Connection_Shutdown_Send(int number)
{
    CONNECTION *connection = &Connections[number];

    if (connection->pcb == NULL || tcp_shutdown(connection->pcb, 0, 1) != ERR_OK)
        return FALSE;
    connection->send_shut = TRUE;
    return TRUE;
}

void Connection_Abort(int number)
{
    CONNECTION *connection = &Connections[number];

    if (connection->pcb != NULL &&
        connection->state != CONNECTION_LISTENING) {
        Detach(connection);
        tcp_abort(connection->pcb);
        connection->pcb = NULL;
    }
    Connection_Close(number);       /* frees everything else */
}

void Connection_Close(int number)
{
    CONNECTION *connection = &Connections[number];
    int waiting;

    if (connection->state == CONNECTION_LISTENING) {
        /* Drop anyone who connected but was never accepted */
        while ((waiting = Find_Waiting(number)) >= 0)
            Connection_Abort(waiting);
        tcp_close(connection->pcb);
        connection->pcb = NULL;
    }
    if (connection->pcb != NULL) {
        /* lwIP finishes closing on its own, so stop it calling us */
        Detach(connection);
        if (tcp_close(connection->pcb) != ERR_OK)
            tcp_abort(connection->pcb);
        connection->pcb = NULL;
    }
    if (connection->received != NULL) {
        pbuf_free(connection->received);
        connection->received = NULL;
    }
    connection->in_use = FALSE;
}
