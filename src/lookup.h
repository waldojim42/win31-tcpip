/* Host name lookups. Uses lwIP, but exposes no lwIP types to the caller. */
#ifndef LOOKUP_H
#define LOOKUP_H

#include <windows.h>

#define LOOKUP_PENDING  0    /* still waiting for the name server */
#define LOOKUP_FOUND    1
#define LOOKUP_FAILED   2

#define IP_ADDRESS_BYTES  4

#define MAXIMUM_LOOKUPS   5    /* 4 asynchronous plus 1 blocking */

/*
 * Begin looking up a name (or a dotted address such as "10.0.2.2").
 * Returns a lookup number, or -1 if the lookup could not be started.
 */
int Lookup_Start(const char far *name);

/*
 * Returns one of the LOOKUP_ values. When it is LOOKUP_FOUND, the address
 * is copied into "address" in network byte order.
 */
int Lookup_Check(int number, BYTE far *address);

/* Finished with a lookup (or giving up on it); frees its number */
void Lookup_Release(int number);

/*
 * Convert a dotted address such as "10.0.2.2" (the shorter and hexadecimal
 * forms are accepted too). Returns FALSE if the text is not an address.
 */
BOOL Lookup_Parse_Address(const char far *text, BYTE far *address);

#endif
