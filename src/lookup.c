/* Host name lookups using lwIP's DNS client */
#include <string.h>
#include "lwip/dns.h"
#include "lookup.h"

typedef struct {
    BOOL in_use;
    int state;
    ip_addr_t found_address;
    /*
     * Each lookup gets a new ticket. If an answer arrives for a lookup that
     * was given up on, no slot has its ticket and it is ignored.
     */
    unsigned long ticket;
} LOOKUP;

static LOOKUP Lookups[MAXIMUM_LOOKUPS];
static unsigned long Last_Ticket;

/* lwIP calls this with the answer, or with NULL if the lookup failed */
static void Handle_Answer(const char *name, const ip_addr_t *address,
                          void *argument)
{
    int number;

    for (number = 0; number < MAXIMUM_LOOKUPS; number++) {
        if (!Lookups[number].in_use ||
            Lookups[number].ticket != (unsigned long)argument)
            continue;
        if (address != NULL) {
            Lookups[number].found_address = *address;
            Lookups[number].state = LOOKUP_FOUND;
        } else {
            Lookups[number].state = LOOKUP_FAILED;
        }
    }
}

int Lookup_Start(const char far *name)
{
    LOOKUP *lookup;
    err_t result;
    int number;

    for (number = 0; number < MAXIMUM_LOOKUPS; number++) {
        lookup = &Lookups[number];
        if (lookup->in_use)
            continue;

        lookup->in_use = TRUE;
        lookup->state = LOOKUP_PENDING;
        lookup->ticket = ++Last_Ticket;
        result = dns_gethostbyname(name, &lookup->found_address,
                                   Handle_Answer, (void *)lookup->ticket);
        if (result == ERR_OK)           /* lwIP already knew the answer */
            lookup->state = LOOKUP_FOUND;
        else if (result != ERR_INPROGRESS) {
            lookup->in_use = FALSE;
            return -1;
        }
        return number;
    }
    return -1;
}

int Lookup_Check(int number, BYTE far *address)
{
    /* lwIP stores addresses in network byte order already */
    if (Lookups[number].state == LOOKUP_FOUND)
        memcpy(address, &Lookups[number].found_address, IP_ADDRESS_BYTES);
    return Lookups[number].state;
}

void Lookup_Release(int number)
{
    Lookups[number].in_use = FALSE;
}

BOOL Lookup_Parse_Address(const char far *text, BYTE far *address)
{
    ip4_addr_t parsed;

    if (!ip4addr_aton(text, &parsed))
        return FALSE;
    memcpy(address, &parsed, IP_ADDRESS_BYTES);
    return TRUE;
}
