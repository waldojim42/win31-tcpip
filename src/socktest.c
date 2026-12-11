/*
 * SOCKTEST - load WINSOCK.DLL, start it, show what it says about itself, look
 * up a host name and shut it down. Uses only standard Winsock calls.
 */
#include <windows.h>
#include <winsock.h>

#define WINSOCK_VERSION_1_1  0x0101
#define HOST_NAME            "frogfind.com"

/* Add the result of looking up HOST_NAME to the message */
static void Test_Lookup(char *message)
{
    struct hostent FAR *host;
    unsigned char FAR *address;
    char line[80];

    host = gethostbyname(HOST_NAME);
    if (host == NULL) {
        wsprintf(line, "\n\nLookup failed with error %d.", WSAGetLastError());
    } else {
        address = (unsigned char FAR *)host->h_addr_list[0];
        wsprintf(line, "\n\n%s is at %u.%u.%u.%u", (LPSTR)HOST_NAME,
                 address[0], address[1], address[2], address[3]);
    }
    lstrcat(message, line);
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char message[300];
    int error;

    error = WSAStartup(WINSOCK_VERSION_1_1, &winsock_data);
    if (error != 0) {
        wsprintf(message, "WSAStartup failed with error %d.", error);
    } else {
        wsprintf(message, "WSAStartup worked.\n\n%s\nStatus: %s",
                 (LPSTR)winsock_data.szDescription,
                 (LPSTR)winsock_data.szSystemStatus);
        Test_Lookup(message);
        if (WSACleanup() != 0)
            lstrcat(message, "\n\nBut WSACleanup failed.");
        else
            lstrcat(message, "\n\nWSACleanup worked.");
    }
    MessageBox(NULL, message, "SOCKTEST", MB_OK);
    return 0;
}
