/*
 * Reverse lookups: find the name that goes with an IP address. lwIP cannot do
 * this itself, so we ask the name server directly. One lookup at a time:
 * Reverse_Start fails while another has not been stopped.
 */
#ifndef REVERSE_H
#define REVERSE_H

#include <windows.h>
#include "lookup.h"

/* "address" is 4 bytes in network order. FALSE if it could not be started. */
BOOL Reverse_Start(const BYTE far *address);

/*
 * Returns one of the LOOKUP_ values, asking again if no reply has come. When
 * it is LOOKUP_FOUND the name is copied into "name".
 */
int Reverse_Check(char far *name, int name_size);

/* Must be called when finished, whatever the result */
void Reverse_Stop(void);

#endif
