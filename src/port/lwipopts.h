/* lwIP settings for 16-bit Windows 3.1 */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                 1    /* no operating system threads */
#define SYS_LIGHTWEIGHT_PROT   0    /* lwIP is never called at interrupt time */
#define LWIP_SOCKET            0    /* we use the callback API only */
#define LWIP_NETCONN           0
#define LWIP_IPV6              0
#define LWIP_RAW               1    /* needed to send pings */
#define LWIP_DNS               1    /* look up host names */
#define LWIP_DHCP              1    /* get our addresses automatically */
#define MEM_ALIGNMENT          2    /* 16-bit words */
#define LWIP_NETIF_LOOPBACK    1    /* we can connect to our own address */
#define SO_REUSE               1    /* make the SO_REUSEADDR option work */

/*
 * Room for 16 sockets. The UDP count has 3 extra for DNS, DHCP and reverse
 * lookups. The buffers are raised from lwIP's very small defaults to match.
 */
#define MEMP_NUM_TCP_PCB       16
#define MEMP_NUM_UDP_PCB       19
#define MEMP_NUM_TCP_SEG       32
/*
 * Buffers for received packets. Each connection can hold 4 while the program
 * has not read them, so too few lets a handful of connections use them all.
 * They live in the DLL's data segment, which cannot exceed 64KB.
 */
#define PBUF_POOL_SIZE         40
#define MEM_SIZE               6144 /* heap, mostly for data being sent */

#endif
