/* Reverse lookups: a DNS "PTR" query sent over UDP */
#include <string.h>
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/sys.h"
#include "reverse.h"

#define DNS_PORT            53
#define DNS_MESSAGE_SIZE    512     /* the most a DNS reply over UDP can be */
#define DNS_HEADER_SIZE     12
#define DNS_QUERY_SIZE      64
#define DNS_NAME_SIZE       256
#define DNS_TYPE_PTR        12
#define DNS_CLASS_INTERNET  1
#define DNS_RECORD_HEADER   10      /* type, class, time to live, length */
#define MAXIMUM_NAME_JUMPS  8       /* stops a bad reply looping forever */
#define ASK_AGAIN_MS        2000

static struct udp_pcb *Reverse_Pcb;
static int Reverse_State;
static BYTE Query[DNS_QUERY_SIZE];
static WORD Query_Length;
static BYTE Reply[DNS_MESSAGE_SIZE];
static char Found_Name[DNS_NAME_SIZE];
static u32_t Time_Asked;

/* DNS numbers are sent high byte first */
static WORD Read_Word(const BYTE *bytes)
{
    return (WORD)((bytes[0] << 8) | bytes[1]);
}

/* Return the position just after the name that starts at "position" */
static WORD Skip_Name(const BYTE *message, WORD length, WORD position)
{
    BYTE label_length;

    while (position < length) {
        label_length = message[position];
        if (label_length == 0)
            return position + 1;
        if ((label_length & 0xC0) == 0xC0)      /* pointer: 2 bytes, ends it */
            return position + 2;
        position += label_length + 1;
    }
    return length;
}

/*
 * Turn the name at "position" into ordinary dotted text. The reply comes off
 * the network, so every length is checked before it is used.
 */
static BOOL Read_Name(const BYTE *message, WORD length, WORD position,
                      char *name, WORD name_size)
{
    WORD written = 0;
    BYTE label_length;
    int jumps = 0;

    while (position < length) {
        label_length = message[position];
        if (label_length == 0) {
            name[written] = '\0';
            return written > 0;
        }
        if ((label_length & 0xC0) == 0xC0) {    /* continues elsewhere */
            if (position + 1 >= length || ++jumps > MAXIMUM_NAME_JUMPS)
                return FALSE;
            position = (WORD)(((label_length & 0x3F) << 8) |
                              message[position + 1]);
            continue;
        }
        /* Room is needed for a dot and the final zero as well */
        if ((label_length & 0xC0) != 0 ||
            position + 1 + label_length > length ||
            written + label_length + 2 > name_size)
            return FALSE;
        if (written > 0)
            name[written++] = '.';
        memcpy(name + written, message + position + 1, label_length);
        written += label_length;
        position += label_length + 1;
    }
    return FALSE;
}

/* Find the first name in the reply's answers */
static int Read_Reply(const BYTE *message, WORD length)
{
    WORD question_count, answer_count;
    WORD position = DNS_HEADER_SIZE;
    WORD type, data_length;

    if ((message[3] & 0x0F) != 0)       /* the server reports an error */
        return LOOKUP_FAILED;
    question_count = Read_Word(message + 4);
    answer_count = Read_Word(message + 6);

    while (question_count-- > 0 && position < length)
        position = Skip_Name(message, length, position) + 4;

    while (answer_count-- > 0 && position < length) {
        position = Skip_Name(message, length, position);
        if (position + DNS_RECORD_HEADER > length)
            break;
        type = Read_Word(message + position);
        data_length = Read_Word(message + position + 8);
        position += DNS_RECORD_HEADER;
        if (data_length > length - position)
            break;
        if (type == DNS_TYPE_PTR &&
            Read_Name(message, length, position, Found_Name, DNS_NAME_SIZE))
            return LOOKUP_FOUND;
        position += data_length;
    }
    return LOOKUP_FAILED;
}

/* lwIP calls this when a packet arrives from the name server */
static void Handle_Reply(void *argument, struct udp_pcb *pcb,
                         struct pbuf *packet, const ip_addr_t *address,
                         u16_t port)
{
    WORD length = pbuf_copy_partial(packet, Reply, DNS_MESSAGE_SIZE, 0);

    pbuf_free(packet);
    /* It must be a reply, carrying the same number as our question */
    if (Reverse_State == LOOKUP_PENDING && length >= DNS_HEADER_SIZE &&
        Reply[0] == Query[0] && Reply[1] == Query[1] && (Reply[2] & 0x80))
        Reverse_State = Read_Reply(Reply, length);
}

static void Send_Query(void)
{
    struct pbuf *packet = pbuf_alloc(PBUF_TRANSPORT, Query_Length, PBUF_RAM);

    Time_Asked = sys_now();
    if (packet == NULL)
        return;                 /* we will try again shortly */
    pbuf_take(packet, Query, Query_Length);
    udp_send(Reverse_Pcb, packet);
    pbuf_free(packet);
}

/* Add one piece of a name: a length byte, then the characters */
static void Add_Label(const char *label)
{
    BYTE label_length = (BYTE)strlen(label);

    Query[Query_Length++] = label_length;
    memcpy(Query + Query_Length, label, label_length);
    Query_Length += label_length;
}

BOOL Reverse_Start(const BYTE far *address)
{
    char number_text[4];
    WORD query_id = (WORD)LWIP_RAND();
    int index;

    if (Reverse_Pcb != NULL)            /* one is already under way */
        return FALSE;
    Reverse_Pcb = udp_new();
    if (Reverse_Pcb == NULL)
        return FALSE;
    if (udp_connect(Reverse_Pcb, dns_getserver(0), DNS_PORT) != ERR_OK) {
        Reverse_Stop();
        return FALSE;
    }
    udp_recv(Reverse_Pcb, Handle_Reply, NULL);

    /* Header: our number, "please recurse", and one question */
    memset(Query, 0, sizeof(Query));
    Query[0] = (BYTE)(query_id >> 8);
    Query[1] = (BYTE)query_id;
    Query[2] = 0x01;
    Query[5] = 1;
    Query_Length = DNS_HEADER_SIZE;

    /* 1.2.3.4 is asked about as "4.3.2.1.in-addr.arpa" */
    for (index = IP_ADDRESS_BYTES - 1; index >= 0; index--) {
        wsprintf(number_text, "%u", (unsigned int)address[index]);
        Add_Label(number_text);
    }
    Add_Label("in-addr");
    Add_Label("arpa");
    Query[Query_Length++] = 0;
    Query[Query_Length++] = 0;
    Query[Query_Length++] = DNS_TYPE_PTR;
    Query[Query_Length++] = 0;
    Query[Query_Length++] = DNS_CLASS_INTERNET;

    Reverse_State = LOOKUP_PENDING;
    Send_Query();
    return TRUE;
}

int Reverse_Check(char far *name, int name_size)
{
    if (Reverse_State == LOOKUP_PENDING &&
        sys_now() - Time_Asked >= ASK_AGAIN_MS)
        Send_Query();
    if (Reverse_State == LOOKUP_FOUND)
        lstrcpyn(name, Found_Name, name_size);
    return Reverse_State;
}

void Reverse_Stop(void)
{
    if (Reverse_Pcb != NULL) {
        udp_remove(Reverse_Pcb);
        Reverse_Pcb = NULL;
    }
}
