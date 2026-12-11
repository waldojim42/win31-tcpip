/*
 * SERVTEST - check the calls for incoming connections by connecting to
 * ourselves, then check a reverse lookup. Uses only standard Winsock calls.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>

#define WINSOCK_VERSION_1_1  0x0101
#define TEST_PORT            2000
#define TIMEOUT_SECONDS      10
#define ACCEPT_MESSAGE       (WM_USER + 1)
/* A public address whose name is well known */
#define KNOWN_ADDRESS        "8.8.8.8"
#define KNOWN_NAME           "dns.google"

static int Checks_Run;
static int Checks_Failed;
static char Report[500];
static char Reverse_Name[128] = "(none)";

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

/* Wait until the socket can be read (or written) */
static BOOL Wait_Until_Ready(SOCKET connection, BOOL for_writing)
{
    fd_set set;
    struct timeval timeout;

    FD_ZERO(&set);
    FD_SET(connection, &set);
    timeout.tv_sec = TIMEOUT_SECONDS;
    timeout.tv_usec = 0;
    return select(0, for_writing ? NULL : &set, for_writing ? &set : NULL,
                  NULL, &timeout) == 1;
}

/* Wait for the FD_ACCEPT message */
static BOOL Wait_For_Accept_Message(HWND window, SOCKET listener)
{
    MSG message;
    DWORD start_time = GetTickCount();

    while (GetTickCount() - start_time < TIMEOUT_SECONDS * 1000UL) {
        if (!PeekMessage(&message, NULL, 0, 0, PM_REMOVE))
            continue;
        if (message.hwnd == window && message.message == ACCEPT_MESSAGE)
            return (SOCKET)message.wParam == listener &&
                   LOWORD(message.lParam) == FD_ACCEPT;
        DispatchMessage(&message);
    }
    return FALSE;
}

/* Send some text one way and see that it arrives */
static BOOL Text_Gets_Through(SOCKET from, SOCKET to, const char *text)
{
    char buffer[20];
    int length = lstrlen(text);

    return send(from, text, length, 0) == length &&
           Wait_Until_Ready(to, FALSE) &&
           recv(to, buffer, sizeof(buffer), 0) == length &&
           _fmemcmp(buffer, text, length) == 0;
}

static void Test_Incoming(HINSTANCE instance)
{
    SOCKET listener, second, caller, accepted;
    struct sockaddr_in local, ours, from;
    struct hostent FAR *host;
    char host_name[64];
    char buffer[20];
    u_long nonblocking = 1;
    int from_length = sizeof(from);
    HWND window;

    /* Find our own address the way programs usually do */
    gethostname(host_name, sizeof(host_name));
    host = gethostbyname(host_name);
    Check(host != NULL, "find our own address");
    if (host == NULL)
        return;
    memset(&ours, 0, sizeof(ours));
    ours.sin_family = AF_INET;
    ours.sin_port = htons(TEST_PORT);
    _fmemcpy(&ours.sin_addr, host->h_addr_list[0], host->h_length);

    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_port = htons(TEST_PORT);
    local.sin_addr.s_addr = INADDR_ANY;

    listener = socket(AF_INET, SOCK_STREAM, 0);
    Check(bind(listener, (struct sockaddr FAR *)&local, sizeof(local)) == 0,
          "bind");
    second = socket(AF_INET, SOCK_STREAM, 0);
    Check(bind(second, (struct sockaddr FAR *)&local, sizeof(local))
              == SOCKET_ERROR && WSAGetLastError() == WSAEADDRINUSE,
          "bind to a port in use is refused");
    closesocket(second);
    Check(listen(listener, 1) == 0, "listen");

    /* A plain window is enough to receive the message */
    window = CreateWindow("STATIC", "", WS_OVERLAPPED, 0, 0, 0, 0,
                          NULL, NULL, instance, NULL);
    Check(WSAAsyncSelect(listener, window, ACCEPT_MESSAGE, FD_ACCEPT) == 0,
          "WSAAsyncSelect for FD_ACCEPT");
    Check(accept(listener, NULL, NULL) == INVALID_SOCKET &&
          WSAGetLastError() == WSAEWOULDBLOCK, "accept with nobody waiting");

    caller = socket(AF_INET, SOCK_STREAM, 0);
    ioctlsocket(caller, FIONBIO, &nonblocking);
    connect(caller, (struct sockaddr FAR *)&ours, sizeof(ours));
    Check(Wait_For_Accept_Message(window, listener), "FD_ACCEPT arrived");

    accepted = accept(listener, (struct sockaddr FAR *)&from, &from_length);
    Check(accepted != INVALID_SOCKET, "accept");
    Check(from.sin_addr.s_addr == ours.sin_addr.s_addr && from.sin_port != 0,
          "accept reports who called");
    /* Stop messages for the new socket, which inherited the request */
    WSAAsyncSelect(accepted, window, 0, 0);
    Check(Wait_Until_Ready(caller, TRUE), "caller is connected");

    Check(Text_Gets_Through(caller, accepted, "ping"), "caller to listener");
    Check(Text_Gets_Through(accepted, caller, "pong"), "listener to caller");

    closesocket(accepted);
    Check(Wait_Until_Ready(caller, FALSE) &&
          recv(caller, buffer, sizeof(buffer), 0) == 0,
          "caller sees the close");
    closesocket(caller);
    Check(closesocket(listener) == 0, "close the listener");
    DestroyWindow(window);
}

static void Test_Reverse_Lookup(void)
{
    struct hostent FAR *host;
    unsigned long address = inet_addr(KNOWN_ADDRESS);

    host = gethostbyaddr((char FAR *)&address, sizeof(address), AF_INET);
    Check(host != NULL, "gethostbyaddr");
    if (host != NULL) {
        lstrcpyn(Reverse_Name, host->h_name, sizeof(Reverse_Name));
        Check(lstrcmpi(Reverse_Name, KNOWN_NAME) == 0, "name is " KNOWN_NAME);
    }
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char summary[250];
    char message[800];

    if (WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) != 0) {
        MessageBox(NULL, "WSAStartup failed.", "SERVTEST", MB_OK);
        return 1;
    }

    Test_Incoming(Instance);
    Test_Reverse_Lookup();
    WSACleanup();

    wsprintf(summary, "%d of %d checks passed.\n\n%s is %s",
             Checks_Run - Checks_Failed, Checks_Run, (LPSTR)KNOWN_ADDRESS,
             (LPSTR)Reverse_Name);
    wsprintf(message, "%s\n\n%s\n%s", (LPSTR)winsock_data.szDescription,
             (LPSTR)summary, (LPSTR)Report);
    MessageBox(NULL, message, "SERVTEST", MB_OK);
    return 0;
}
