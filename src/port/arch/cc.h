/* Tells lwIP about the Open Watcom 16-bit compiler */
#ifndef ARCH_CC_H
#define ARCH_CC_H

#define BYTE_ORDER LITTLE_ENDIAN

/* Structure packing is switched on and off by arch/bpstruct.h and epstruct.h */
#define PACK_STRUCT_USE_INCLUDES

/*
 * lwIP's default casts pointers through ptrdiff_t, which is only 16 bits in
 * this compiler. That would throw away the segment half of a far pointer.
 */
#define LWIP_CONST_CAST(target_type, val) ((target_type)(val))

/* Random numbers, which make DNS replies harder to fake (netif_pktdrv.c) */
unsigned long Lwip_Random(void);
#define LWIP_RAND() Lwip_Random()

/* A failed internal check: show it and stop (defined in netif_pktdrv.c) */
void Lwip_Assert_Failed(const char *description);
#define LWIP_PLATFORM_ASSERT(description) Lwip_Assert_Failed(description)

#endif
