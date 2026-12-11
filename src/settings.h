/* Network settings, read from WINSOCK.INI */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <windows.h>
#include "lwip/ip4_addr.h"

#define HOST_NAME_SETTING_SIZE  64    /* up to 63 characters */

typedef struct {
    BOOL use_dhcp;               /* if TRUE the four addresses are not set */
    ip4_addr_t ip_address;
    ip4_addr_t subnet_mask;
    ip4_addr_t gateway;
    ip4_addr_t dns_server;
    BYTE packet_driver_interrupt;  /* FIND_DRIVER_INTERRUPT for "auto" */
    char host_name[HOST_NAME_SETTING_SIZE];   /* empty if not set */
} NETWORK_SETTINGS;

/*
 * Read WINSOCK.INI from the folder holding the given program or DLL.
 * Returns NULL on success, otherwise a message naming the bad setting.
 * All settings must be present and valid, with two exceptions: HostName and
 * UseDHCP are optional, and the four addresses are not read when UseDHCP=yes.
 */
const char *Settings_Load(HINSTANCE module, NETWORK_SETTINGS *settings);

#endif
