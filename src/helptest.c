/*
 * HELPTEST - check the small Winsock helper functions. Each check compares a
 * result with the known right answer; the report lists any that are wrong.
 * Uses only standard Winsock calls.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>

#define WINSOCK_VERSION_1_1  0x0101
#define HOST_NAME            "frogfind.com"
#define HTTP_PORT            80

static int Checks_Run;
static int Checks_Failed;
static char Report[600];

static void Check(BOOL passed, const char *description)
{
    Checks_Run++;
    if (!passed) {
        Checks_Failed++;
        if (lstrlen(Report) < sizeof(Report) - 60) {
            lstrcat(Report, "\nFAILED: ");
            lstrcat(Report, description);
        }
    }
}

/* Conversions that need no network traffic */
static void Check_Conversions(void)
{
    struct in_addr address;

    Check(htons(0x1234) == 0x3412, "htons");
    Check(ntohs(0x3412) == 0x1234, "ntohs");
    Check(htonl(0x12345678UL) == 0x78563412UL, "htonl");
    Check(ntohl(0x78563412UL) == 0x12345678UL, "ntohl");

    /* 10.0.2.15 in network order, read as a little-endian number */
    Check(inet_addr("10.0.2.15") == 0x0F02000AUL, "inet_addr");
    Check(inet_addr("banana") == INADDR_NONE, "inet_addr rejects text");

    address.s_addr = 0x0F02000AUL;
    Check(lstrcmp(inet_ntoa(address), "10.0.2.15") == 0, "inet_ntoa");

    WSASetLastError(1234);
    Check(WSAGetLastError() == 1234, "WSASetLastError");
}

/* The host name depends on WINSOCK.INI, so it is shown rather than assumed */
static char Reported_Host_Name[64];

/* Whatever the name is, looking it up must give our own address */
/* This machine's address, as found by looking up its own name */
static unsigned long Our_Address;

static void Check_Host_Name(void)
{
    struct hostent FAR *host = NULL;

    Check(gethostname(Reported_Host_Name, sizeof(Reported_Host_Name)) == 0,
          "gethostname");
    host = gethostbyname(Reported_Host_Name);
    if (host != NULL)
        Our_Address = *(unsigned long FAR *)host->h_addr_list[0];
    Check(Our_Address != 0, "looking up our own host name");
}

static void Check_Descriptor_Sets(void)
{
    fd_set set;

    FD_ZERO(&set);
    FD_SET(3, &set);
    Check(FD_ISSET(3, &set), "FD_ISSET finds a member");
    Check(!FD_ISSET(4, &set), "FD_ISSET rejects a non-member");
}

/* Connect somewhere, then ask for the address of each end */
static void Check_Connection_Addresses(void)
{
    struct hostent FAR *host;
    struct sockaddr_in server, other_end, our_end;
    int length;
    SOCKET connection;

    host = gethostbyname(HOST_NAME);
    Check(host != NULL, "gethostbyname");
    if (host == NULL)
        return;

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons(HTTP_PORT);
    _fmemcpy(&server.sin_addr, host->h_addr_list[0], host->h_length);

    connection = socket(AF_INET, SOCK_STREAM, 0);
    Check(connection != INVALID_SOCKET, "socket");
    if (connection == INVALID_SOCKET)
        return;

    length = sizeof(other_end);
    Check(getpeername(connection, (struct sockaddr FAR *)&other_end, &length)
          == SOCKET_ERROR, "getpeername before connecting is an error");

    Check(connect(connection, (struct sockaddr FAR *)&server, sizeof(server))
          == 0, "connect");

    length = sizeof(other_end);
    Check(getpeername(connection, (struct sockaddr FAR *)&other_end, &length)
          == 0 &&
          other_end.sin_port == htons(HTTP_PORT) &&
          other_end.sin_addr.s_addr == server.sin_addr.s_addr, "getpeername");

    length = sizeof(our_end);
    Check(getsockname(connection, (struct sockaddr FAR *)&our_end, &length)
          == 0 &&
          our_end.sin_addr.s_addr == Our_Address &&
          our_end.sin_port != 0, "getsockname");

    closesocket(connection);
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char summary[80];
    char message[700];

    if (WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) != 0) {
        MessageBox(NULL, "WSAStartup failed.", "HELPTEST", MB_OK);
        return 1;
    }

    Check_Conversions();
    Check_Host_Name();
    Check_Descriptor_Sets();
    Check_Connection_Addresses();
    WSACleanup();

    wsprintf(summary, "%d of %d checks passed.",
             Checks_Run - Checks_Failed, Checks_Run);
    wsprintf(message, "%s\n\nHost name: %s\n%s", (LPSTR)summary,
             (LPSTR)Reported_Host_Name, (LPSTR)Report);
    MessageBox(NULL, message, "HELPTEST", MB_OK);
    return 0;
}
