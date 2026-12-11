/* UDP sockets using lwIP's callback API */
#include <string.h>
#include "lwip/udp.h"
#include "tcpconn.h"
#include "udpconn.h"

/* Datagrams held for each socket until read; more are dropped, as UDP may */
#define QUEUE_SIZE  4

typedef struct {
    struct pbuf *data;
    ip_addr_t address;          /* who sent it */
    WORD port;
} DATAGRAM;

typedef struct {
    struct udp_pcb *pcb;
    DATAGRAM queue[QUEUE_SIZE]; /* used as a circle */
    int first;
    int count;
} DATAGRAM_SOCKET;

static DATAGRAM_SOCKET Datagram_Sockets[MAXIMUM_CONNECTIONS];

/* lwIP calls this when a datagram arrives */
static void Handle_Datagram(void *argument, struct udp_pcb *pcb,
                            struct pbuf *data, const ip_addr_t *address,
                            u16_t port)
{
    DATAGRAM_SOCKET *socket = (DATAGRAM_SOCKET *)argument;
    DATAGRAM *slot;

    if (socket->count == QUEUE_SIZE) {
        pbuf_free(data);
        return;
    }
    slot = &socket->queue[(socket->first + socket->count) % QUEUE_SIZE];
    slot->data = data;
    slot->address = *address;
    slot->port = port;
    socket->count++;
}

BOOL Datagram_Open(int number)
{
    DATAGRAM_SOCKET *socket = &Datagram_Sockets[number];

    memset(socket, 0, sizeof(*socket));
    socket->pcb = udp_new();
    if (socket->pcb == NULL)
        return FALSE;
    udp_recv(socket->pcb, Handle_Datagram, socket);
    return TRUE;
}

/* Throw away the oldest waiting datagram */
static void Drop_First(DATAGRAM_SOCKET *socket)
{
    pbuf_free(socket->queue[socket->first].data);
    socket->first = (socket->first + 1) % QUEUE_SIZE;
    socket->count--;
}

void Datagram_Close(int number)
{
    DATAGRAM_SOCKET *socket = &Datagram_Sockets[number];

    while (socket->count > 0)
        Drop_First(socket);
    if (socket->pcb != NULL) {
        udp_remove(socket->pcb);
        socket->pcb = NULL;
    }
}

int Datagram_Bind(int number, const BYTE far *address, WORD port)
{
    struct udp_pcb *pcb = Datagram_Sockets[number].pcb;
    ip_addr_t local;
    err_t result;

    if (pcb->local_port != 0)
        return BIND_INVALID;
    memcpy(&local, address, sizeof(local));
    result = udp_bind(pcb, &local, port);
    if (result == ERR_OK)
        return BIND_OK;
    return result == ERR_USE ? BIND_IN_USE : BIND_INVALID;
}

BOOL Datagram_Connect(int number, const BYTE far *address, WORD port)
{
    struct udp_pcb *pcb = Datagram_Sockets[number].pcb;
    ip_addr_t peer;

    memcpy(&peer, address, sizeof(peer));
    if (ip4_addr_isany_val(peer) && port == 0) {
        udp_disconnect(pcb);
        return TRUE;
    }
    return udp_connect(pcb, &peer, port) == ERR_OK;
}

BOOL Datagram_Is_Bound(int number)
{
    return Datagram_Sockets[number].pcb->local_port != 0;
}

BOOL Datagram_Is_Connected(int number)
{
    return (Datagram_Sockets[number].pcb->flags & UDP_FLAGS_CONNECTED) != 0;
}

BOOL Datagram_Send(int number, const char far *data, int length,
                   const BYTE far *address, WORD port)
{
    struct udp_pcb *pcb = Datagram_Sockets[number].pcb;
    struct pbuf *packet;
    ip_addr_t target;
    err_t result;

    packet = pbuf_alloc(PBUF_TRANSPORT, (u16_t)length, PBUF_RAM);
    if (packet == NULL)
        return FALSE;
    pbuf_take(packet, data, (u16_t)length);
    if (address == NULL) {
        result = udp_send(pcb, packet);
    } else {
        memcpy(&target, address, sizeof(target));
        result = udp_sendto(pcb, packet, &target, port);
    }
    pbuf_free(packet);
    return result == ERR_OK;
}

BOOL Datagram_Waiting(int number)
{
    return Datagram_Sockets[number].count > 0;
}

WORD Datagram_Next_Size(int number)
{
    DATAGRAM_SOCKET *socket = &Datagram_Sockets[number];

    return socket->count > 0 ? socket->queue[socket->first].data->tot_len : 0;
}

int Datagram_Receive(int number, char far *buffer, int length,
                     BYTE far *address, WORD far *port, BOOL peek,
                     BOOL far *truncated)
{
    DATAGRAM_SOCKET *socket = &Datagram_Sockets[number];
    DATAGRAM *datagram = &socket->queue[socket->first];
    u16_t copied;

    copied = pbuf_copy_partial(datagram->data, buffer, (u16_t)length, 0);
    *truncated = copied < datagram->data->tot_len;
    memcpy(address, &datagram->address, 4);
    *port = datagram->port;
    if (!peek)
        Drop_First(socket);
    return copied;
}

BOOL Datagram_Get_Address(int number, BOOL peer, BYTE far *address,
                          WORD far *port)
{
    struct udp_pcb *pcb = Datagram_Sockets[number].pcb;

    if (peer ? !Datagram_Is_Connected(number) : pcb->local_port == 0)
        return FALSE;
    memcpy(address, peer ? &pcb->remote_ip : &pcb->local_ip, 4);
    *port = peer ? pcb->remote_port : pcb->local_port;
    return TRUE;
}

void Datagram_Set_Options(int number, BOOL reuse_address, BOOL broadcast)
{
    struct udp_pcb *pcb = Datagram_Sockets[number].pcb;

    if (reuse_address)
        ip_set_option(pcb, SOF_REUSEADDR);
    else
        ip_reset_option(pcb, SOF_REUSEADDR);
    if (broadcast)
        ip_set_option(pcb, SOF_BROADCAST);
    else
        ip_reset_option(pcb, SOF_BROADCAST);
}
