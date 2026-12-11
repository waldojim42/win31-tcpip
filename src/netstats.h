/*
 * The one function WINSOCK.DLL offers beyond standard Winsock: numbers for
 * the network monitor. The monitor finds it by its ordinal at run time.
 */
#ifndef NETSTATS_H
#define NETSTATS_H

#include <windows.h>

/* Well clear of the ordinals the Winsock standard uses */
#define STATISTICS_ORDINAL  1000

typedef struct {
    BOOL using_dhcp;
    BOOL has_address;           /* FALSE if DHCP has lost our address */
    BYTE ip_address[4];         /* all addresses are in network order */
    BYTE gateway[4];
    BYTE dns_server[4];
    DWORD bytes_received;       /* whole Ethernet frames, since the */
    DWORD bytes_sent;           /* network was started */
    int open_connections;
    int maximum_connections;
    BYTE packet_driver_interrupt;   /* the one in use */
} NETWORK_STATISTICS;

/* Returns FALSE if the network is not running */
typedef BOOL (FAR PASCAL *GET_STATISTICS_FUNCTION)(NETWORK_STATISTICS FAR *);

#endif
