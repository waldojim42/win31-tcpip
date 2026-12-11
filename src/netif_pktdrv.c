/* Connects lwIP to the packet driver */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "lwip/init.h"
#include "lwip/dns.h"
#include "lwip/dhcp.h"
#include "lwip/pbuf.h"
#include "lwip/etharp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "pktdrv.h"
#include "netif_pktdrv.h"
#include "settings.h"
#include "debuglog.h"

#define ETHERNET_PAYLOAD_SIZE  1500

static struct netif Network_Interface;
static BYTE Our_Mac_Address[MAC_ADDRESS_LENGTH];
static BOOL Lwip_Is_Initialized;
static BOOL Using_Dhcp;
static struct dhcp Dhcp_State;          /* lwIP's DHCP bookkeeping */
static DWORD Bytes_Received;            /* counted for the network monitor */
static DWORD Bytes_Sent;
static WORD Refused_Already_Logged;     /* of the driver's refused packets */
static char Configured_Host_Name[HOST_NAME_SETTING_SIZE];

/* lwIP asks the time in milliseconds to run its timers */
u32_t sys_now(void)
{
    return GetTickCount();
}

/* rand() gives only 15 bits, so combine three calls to fill 32 */
unsigned long Lwip_Random(void)
{
    return ((unsigned long)rand() << 30) ^ ((unsigned long)rand() << 15)
           ^ (unsigned long)rand();
}

/*
 * lwIP found something impossible; there is no safe way to carry on. Let go
 * of the packet driver first, or it would keep calling a program that is gone.
 */
void Lwip_Assert_Failed(const char *description)
{
    Packet_Driver_Close();
    FatalAppExit(0, description);
}

/* lwIP calls this to transmit one Ethernet frame */
static err_t Send_Frame(struct netif *network_interface, struct pbuf *packet)
{
    if (packet->tot_len > MAXIMUM_FRAME)
        return ERR_IF;

    /* The frame may be in several pieces; gather them into the send area */
    pbuf_copy_partial(packet, Packet_Driver_Send_Area(), packet->tot_len, 0);
    Bytes_Sent += packet->tot_len;
    return Packet_Driver_Send(packet->tot_len) ? ERR_OK : ERR_IF;
}

/* lwIP calls this once, from netif_add, to describe the interface */
static err_t Setup_Interface(struct netif *network_interface)
{
    network_interface->name[0] = 'e';
    network_interface->name[1] = 'n';
    network_interface->hwaddr_len = MAC_ADDRESS_LENGTH;
    SMEMCPY(network_interface->hwaddr, Our_Mac_Address, MAC_ADDRESS_LENGTH);
    network_interface->mtu = ETHERNET_PAYLOAD_SIZE;
    network_interface->flags =
        NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    network_interface->output = etharp_output;       /* IP packets, via ARP */
    network_interface->linkoutput = Send_Frame;      /* finished frames */
    return ERR_OK;
}

const char *Network_Start(HINSTANCE module)
{
    NETWORK_SETTINGS settings;
    const char *error;

    error = Settings_Load(module, &settings);
    if (error != NULL)
        return error;

    /* Seed the random numbers differently on each run */
    srand((unsigned int)GetTickCount());

    /*
     * Start lwIP first, so its startup checks run before we touch the card.
     * It must only be done once, even if the network is stopped and started
     * again while the DLL stays loaded.
     */
    if (!Lwip_Is_Initialized) {
        lwip_init();
        Lwip_Is_Initialized = TRUE;
    }

    error = Packet_Driver_Open(settings.packet_driver_interrupt,
                               Our_Mac_Address);
    if (error != NULL)
        return error;

    if (netif_add(&Network_Interface, &settings.ip_address,
                  &settings.subnet_mask, &settings.gateway, NULL,
                  Setup_Interface, ethernet_input) == NULL) {
        Packet_Driver_Close();
        return "lwIP could not add the network interface.";
    }
    netif_set_default(&Network_Interface);
    netif_set_up(&Network_Interface);
    netif_set_link_up(&Network_Interface);
    strcpy(Configured_Host_Name, settings.host_name);
    Bytes_Received = 0;
    Bytes_Sent = 0;
    Refused_Already_Logged = 0;

    /* This also clears any name server left over from last time */
    dns_setserver(0, &settings.dns_server);

    Using_Dhcp = settings.use_dhcp;
    if (Using_Dhcp) {
        dhcp_set_struct(&Network_Interface, &Dhcp_State);
        if (dhcp_start(&Network_Interface) != ERR_OK) {
            Network_Stop();
            return "Could not start DHCP.";
        }
    }
    return NULL;
}

BOOL Network_Has_Address(void)
{
    return !Using_Dhcp || dhcp_supplied_address(&Network_Interface);
}

void Network_Poll(void)
{
    BYTE far *frame;
    WORD length;
    struct pbuf *packet;
    WORD refused;

    refused = Packet_Driver_Refused_Count();
    if (refused != Refused_Already_Logged) {
        Debug_Count(DEBUG_DROPPED_SLOTS_FULL,
                    (WORD)(refused - Refused_Already_Logged));
        Refused_Already_Logged = refused;
    }

    Packet_Driver_Message_Handled();
    while ((frame = Packet_Driver_Next_Frame(&length)) != NULL) {
        Bytes_Received += length;
        /* Copy into an lwIP buffer. If none is free the packet is dropped. */
        packet = pbuf_alloc(PBUF_RAW, length, PBUF_POOL);
        if (packet != NULL)
            pbuf_take(packet, frame, length);
        else
            Debug_Count(DEBUG_DROPPED_NO_BUFFER, 1);
        Packet_Driver_Done_With_Frame();

        /* lwIP takes ownership of the buffer unless it reports an error */
        if (packet != NULL &&
            Network_Interface.input(packet, &Network_Interface) != ERR_OK)
            pbuf_free(packet);
    }
    netif_poll(&Network_Interface);     /* packets we sent to ourselves */
    sys_check_timeouts();
}

void Network_Set_Notify_Window(HWND window)
{
    Packet_Driver_Set_Notify_Window(window);
}

void Network_Get_Address(BYTE far *address)
{
    /* lwIP stores addresses in network byte order already */
    _fmemcpy(address, netif_ip4_addr(&Network_Interface), 4);
}

const char *Network_Host_Name(void)
{
    return Configured_Host_Name;
}

void Network_Get_Statistics(NETWORK_STATISTICS far *statistics)
{
    statistics->using_dhcp = Using_Dhcp;
    statistics->has_address = Network_Has_Address();
    Network_Get_Address(statistics->ip_address);
    _fmemcpy(statistics->gateway, netif_ip4_gw(&Network_Interface), 4);
    _fmemcpy(statistics->dns_server, dns_getserver(0), 4);
    statistics->bytes_received = Bytes_Received;
    statistics->bytes_sent = Bytes_Sent;
    statistics->packet_driver_interrupt = Packet_Driver_Interrupt();
}

BOOL Network_Stop(void)
{
    if (Using_Dhcp) {
        /* Tell the server we have finished with the address */
        /*
         * Don't call dhcp_cleanup: dhcp_start forgets that Dhcp_State is our
         * memory, so cleanup would try to free it and crash.
         */
        dhcp_release_and_stop(&Network_Interface);
        Using_Dhcp = FALSE;
    }
    netif_remove(&Network_Interface);
    return Packet_Driver_Close();
}
