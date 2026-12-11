/* Connects lwIP to the packet driver */
#ifndef NETIF_PKTDRV_H
#define NETIF_PKTDRV_H

#include <windows.h>
#include "netstats.h"

/*
 * Read WINSOCK.INI from the module's folder, open the packet driver and
 * bring up an lwIP network interface. Returns NULL on success, otherwise a
 * description of what went wrong.
 */
const char *Network_Start(HINSTANCE module);

/*
 * FALSE while we are still waiting for a DHCP server to give us an address.
 * Keep calling Network_Poll until it is TRUE.
 */
BOOL Network_Has_Address(void);

/* Hand received packets to lwIP and run its timers. Call this often. */
void Network_Poll(void);

/* Have the packet driver post a message to this window; NULL stops it */
void Network_Set_Notify_Window(HWND window);

/* Copy our IP address (4 bytes, network order) into "address" */
void Network_Get_Address(BYTE far *address);

/* The HostName setting, or an empty string if the user did not set one */
const char *Network_Host_Name(void);

/* Fill in everything except the connection counts */
void Network_Get_Statistics(NETWORK_STATISTICS far *statistics);

/* Close the packet driver. Returns FALSE if the machine needs a reboot. */
BOOL Network_Stop(void);

#endif
