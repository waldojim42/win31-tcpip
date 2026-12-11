/*
 * Looking up services ("ftp" is port 21) and protocols ("tcp" is number 6).
 * These come from tables built in here, so nothing goes over the network.
 */
#include "winsock_internal.h"
#include <string.h>

typedef struct {
    const char *name;
    const char *alias;          /* another name for it, or NULL */
    WORD port;
    const char *protocol;
} SERVICE;

/* The well known services of the period */
static const SERVICE Services[] = {
    { "echo",     NULL,     7,   "tcp" },
    { "echo",     NULL,     7,   "udp" },
    { "discard",  NULL,     9,   "tcp" },
    { "discard",  NULL,     9,   "udp" },
    { "daytime",  NULL,     13,  "tcp" },
    { "daytime",  NULL,     13,  "udp" },
    { "ftp-data", NULL,     20,  "tcp" },
    { "ftp",      NULL,     21,  "tcp" },
    { "telnet",   NULL,     23,  "tcp" },
    { "smtp",     "mail",   25,  "tcp" },
    { "time",     NULL,     37,  "tcp" },
    { "time",     NULL,     37,  "udp" },
    { "whois",    NULL,     43,  "tcp" },
    { "domain",   NULL,     53,  "tcp" },
    { "domain",   NULL,     53,  "udp" },
    { "tftp",     NULL,     69,  "udp" },
    { "gopher",   NULL,     70,  "tcp" },
    { "finger",   NULL,     79,  "tcp" },
    { "http",     "www",    80,  "tcp" },
    { "pop3",     NULL,     110, "tcp" },
    { "nntp",     NULL,     119, "tcp" },
    { "ntp",      NULL,     123, "udp" },
    { "imap",     NULL,     143, "tcp" },
    { "snmp",     NULL,     161, "udp" },
    { "irc",      NULL,     194, "tcp" },
    { "ldap",     NULL,     389, "tcp" },
    { "https",    NULL,     443, "tcp" }
};
#define SERVICE_COUNT  (sizeof(Services) / sizeof(Services[0]))

typedef struct {
    const char *name;
    int number;
} PROTOCOL;

static const PROTOCOL Protocols[] = {
    { "ip", 0 }, { "icmp", 1 }, { "tcp", 6 }, { "udp", 17 }
};
#define PROTOCOL_COUNT  (sizeof(Protocols) / sizeof(Protocols[0]))

/* "protocol" NULL matches any */
static const SERVICE *Find_Service_By_Name(const char FAR *name,
                                           const char FAR *protocol)
{
    int index;

    for (index = 0; index < SERVICE_COUNT; index++) {
        if ((lstrcmpi(name, Services[index].name) == 0 ||
             (Services[index].alias != NULL &&
              lstrcmpi(name, Services[index].alias) == 0)) &&
            (protocol == NULL ||
             lstrcmpi(protocol, Services[index].protocol) == 0))
            return &Services[index];
    }
    return NULL;
}

/* "port" is in network order, as the standard has it */
static const SERVICE *Find_Service_By_Port(int port,
                                           const char FAR *protocol)
{
    int index;

    for (index = 0; index < SERVICE_COUNT; index++) {
        if (Services[index].port == ntohs((u_short)port) &&
            (protocol == NULL ||
             lstrcmpi(protocol, Services[index].protocol) == 0))
            return &Services[index];
    }
    return NULL;
}

static const PROTOCOL *Find_Protocol_By_Name(const char FAR *name)
{
    int index;

    for (index = 0; index < PROTOCOL_COUNT; index++) {
        if (lstrcmpi(name, Protocols[index].name) == 0)
            return &Protocols[index];
    }
    return NULL;
}

static const PROTOCOL *Find_Protocol_By_Number(int number)
{
    int index;

    for (index = 0; index < PROTOCOL_COUNT; index++) {
        if (Protocols[index].number == number)
            return &Protocols[index];
    }
    return NULL;
}

/* The answers, as laid out in memory with the lists they point to */
typedef struct {
    struct servent entry;
    char FAR *aliases[2];
    char strings[32];           /* name, alias and protocol */
} SERVICE_ANSWER;

typedef struct {
    struct protoent entry;
    char FAR *aliases[1];
    char strings[8];            /* name */
} PROTOCOL_ANSWER;

static void Fill_Service(SERVICE_ANSWER FAR *answer, const SERVICE *service)
{
    char FAR *next = answer->strings;

    lstrcpy(next, service->name);
    answer->entry.s_name = next;
    next += lstrlen(next) + 1;
    answer->aliases[0] = NULL;
    answer->aliases[1] = NULL;
    if (service->alias != NULL) {
        lstrcpy(next, service->alias);
        answer->aliases[0] = next;
        next += lstrlen(next) + 1;
    }
    lstrcpy(next, service->protocol);
    answer->entry.s_proto = next;
    answer->entry.s_aliases = answer->aliases;
    answer->entry.s_port = htons(service->port);
}

static void Fill_Protocol(PROTOCOL_ANSWER FAR *answer,
                          const PROTOCOL *protocol)
{
    lstrcpy(answer->strings, protocol->name);
    answer->aliases[0] = NULL;
    answer->entry.p_name = answer->strings;
    answer->entry.p_aliases = answer->aliases;
    answer->entry.p_proto = (short)protocol->number;
}

/* Hand back a service in our own memory, overwritten by the next call */
static struct servent FAR *Return_Service(const SERVICE *service)
{
    static SERVICE_ANSWER answer;

    if (service == NULL) {
        Last_Error = WSANO_DATA;
        return NULL;
    }
    Fill_Service(&answer, service);
    return &answer.entry;
}

static struct protoent FAR *Return_Protocol(const PROTOCOL *protocol)
{
    static PROTOCOL_ANSWER answer;

    if (protocol == NULL) {
        Last_Error = WSANO_DATA;
        return NULL;
    }
    Fill_Protocol(&answer, protocol);
    return &answer.entry;
}

struct servent FAR * __loadds PASCAL FAR getservbyname(
    const char FAR *name, const char FAR *protocol)
{
    if (!Check_Can_Call() || name == NULL)
        return NULL;
    return Return_Service(Find_Service_By_Name(name, protocol));
}

struct servent FAR * __loadds PASCAL FAR getservbyport(
    int port, const char FAR *protocol)
{
    if (!Check_Can_Call())
        return NULL;
    return Return_Service(Find_Service_By_Port(port, protocol));
}

struct protoent FAR * __loadds PASCAL FAR getprotobyname(const char FAR *name)
{
    if (!Check_Can_Call() || name == NULL)
        return NULL;
    return Return_Protocol(Find_Protocol_By_Name(name));
}

struct protoent FAR * __loadds PASCAL FAR getprotobynumber(int number)
{
    if (!Check_Can_Call())
        return NULL;
    return Return_Protocol(Find_Protocol_By_Number(number));
}

/* The asynchronous forms know the answer at once, and post it */
static HANDLE Post_Answer(HWND window, UINT message, int needed, int error)
{
    HANDLE handle = Next_Async_Handle();

    if (!PostMessage(window, message, (WPARAM)handle,
                     WSAMAKEASYNCREPLY(needed, error))) {
        Last_Error = WSAEWOULDBLOCK;
        return 0;
    }
    return handle;
}

static HANDLE Post_Service(HWND window, UINT message, const SERVICE *service,
                           char FAR *buffer, int buffer_length)
{
    int error = 0;
    int needed = sizeof(SERVICE_ANSWER);

    if (service == NULL) {
        error = WSANO_DATA;
        needed = 0;
    } else if (buffer == NULL || buffer_length < needed) {
        error = WSAENOBUFS;
    } else {
        Fill_Service((SERVICE_ANSWER FAR *)buffer, service);
    }
    return Post_Answer(window, message, needed, error);
}

static HANDLE Post_Protocol(HWND window, UINT message,
                            const PROTOCOL *protocol, char FAR *buffer,
                            int buffer_length)
{
    int error = 0;
    int needed = sizeof(PROTOCOL_ANSWER);

    if (protocol == NULL) {
        error = WSANO_DATA;
        needed = 0;
    } else if (buffer == NULL || buffer_length < needed) {
        error = WSAENOBUFS;
    } else {
        Fill_Protocol((PROTOCOL_ANSWER FAR *)buffer, protocol);
    }
    return Post_Answer(window, message, needed, error);
}

HANDLE __loadds PASCAL FAR WSAAsyncGetServByName(
    HWND window, u_int message, const char FAR *name,
    const char FAR *protocol, char FAR *buffer, int buffer_length)
{
    if (!Check_Can_Call() || name == NULL)
        return 0;
    return Post_Service(window, message, Find_Service_By_Name(name, protocol),
                        buffer, buffer_length);
}

HANDLE __loadds PASCAL FAR WSAAsyncGetServByPort(
    HWND window, u_int message, int port, const char FAR *protocol,
    char FAR *buffer, int buffer_length)
{
    if (!Check_Can_Call())
        return 0;
    return Post_Service(window, message, Find_Service_By_Port(port, protocol),
                        buffer, buffer_length);
}

HANDLE __loadds PASCAL FAR WSAAsyncGetProtoByName(
    HWND window, u_int message, const char FAR *name, char FAR *buffer,
    int buffer_length)
{
    if (!Check_Can_Call() || name == NULL)
        return 0;
    return Post_Protocol(window, message, Find_Protocol_By_Name(name),
                         buffer, buffer_length);
}

HANDLE __loadds PASCAL FAR WSAAsyncGetProtoByNumber(
    HWND window, u_int message, int number, char FAR *buffer,
    int buffer_length)
{
    if (!Check_Can_Call())
        return 0;
    return Post_Protocol(window, message, Find_Protocol_By_Number(number),
                         buffer, buffer_length);
}
