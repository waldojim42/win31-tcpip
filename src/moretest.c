/*
 * MORETEST - check UDP, the service and protocol lookups, the remaining
 * asynchronous calls, blocking hooks, having many sockets, and that sockets
 * left open are freed by WSACleanup.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>
#include "netstats.h"

#define WINSOCK_VERSION_1_1  0x0101
#define TEST_PORT            2001
#define MANY_SOCKETS         10
#define TIMEOUT_SECONDS      10
#define ANSWER_MESSAGE       (WM_USER + 1)

static int Checks_Run;
static int Checks_Failed;
static char Report[500];
static char Answer_Buffer[MAXGETHOSTSTRUCT];
static BOOL Hook_Ran;
static BOOL Hook_Saw_Blocking;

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

static BOOL Wait_Until_Readable(SOCKET socket_handle, long seconds)
{
    fd_set set;
    struct timeval timeout;

    FD_ZERO(&set);
    FD_SET(socket_handle, &set);
    timeout.tv_sec = seconds;
    timeout.tv_usec = 0;
    return select(0, &set, NULL, NULL, &timeout) == 1;
}

/* Two UDP sockets on this machine talking to each other */
static void Test_Udp(unsigned long our_address)
{
    SOCKET receiver, sender;
    struct sockaddr_in local, target, from;
    char buffer[40];
    int from_length = sizeof(from);
    u_long nonblocking = 1;
    u_long waiting = 0;

    receiver = socket(AF_INET, SOCK_DGRAM, 0);
    sender = socket(AF_INET, SOCK_DGRAM, 0);
    Check(receiver != INVALID_SOCKET && sender != INVALID_SOCKET,
          "create UDP sockets");

    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_port = htons(TEST_PORT);
    Check(bind(receiver, (struct sockaddr FAR *)&local, sizeof(local)) == 0,
          "bind UDP");

    ioctlsocket(receiver, FIONBIO, &nonblocking);
    Check(recvfrom(receiver, buffer, sizeof(buffer), 0, NULL, NULL)
              == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK,
          "recvfrom with nothing waiting");

    target = local;
    target.sin_addr.s_addr = our_address;
    Check(sendto(sender, "hello", 5, 0, (struct sockaddr FAR *)&target,
                 sizeof(target)) == 5, "sendto");
    Check(Wait_Until_Readable(receiver, TIMEOUT_SECONDS), "datagram arrives");
    Check(ioctlsocket(receiver, FIONREAD, &waiting) == 0 && waiting == 5,
          "FIONREAD gives its size");
    Check(recvfrom(receiver, buffer, sizeof(buffer), MSG_PEEK, NULL, NULL)
              == 5, "MSG_PEEK looks without taking");
    Check(recvfrom(receiver, buffer, sizeof(buffer), 0,
                   (struct sockaddr FAR *)&from, &from_length) == 5 &&
          _fmemcmp(buffer, "hello", 5) == 0, "recvfrom");
    Check(from.sin_addr.s_addr == our_address && from.sin_port != 0,
          "recvfrom reports the sender");

    /* A connected UDP socket can use plain send and recv */
    Check(connect(sender, (struct sockaddr FAR *)&target, sizeof(target))
              == 0, "connect UDP");
    Check(send(sender, "again", 5, 0) == 5 &&
          Wait_Until_Readable(receiver, TIMEOUT_SECONDS) &&
          recv(receiver, buffer, sizeof(buffer), 0) == 5,
          "send and recv over UDP");
    closesocket(sender);
    closesocket(receiver);
}

static void Test_Tables(void)
{
    struct servent FAR *service;
    struct protoent FAR *protocol;

    service = getservbyname("ftp", "tcp");
    Check(service != NULL && service->s_port == htons(21), "getservbyname");
    service = getservbyport(htons(25), "tcp");
    Check(service != NULL && lstrcmpi(service->s_name, "smtp") == 0,
          "getservbyport");
    protocol = getprotobyname("tcp");
    Check(protocol != NULL && protocol->p_proto == 6, "getprotobyname");
    protocol = getprotobynumber(17);
    Check(protocol != NULL && lstrcmpi(protocol->p_name, "udp") == 0,
          "getprotobynumber");
}

/* Wait for the message that answers an asynchronous request */
static BOOL Wait_For_Answer(HWND window, HANDLE request)
{
    MSG message;
    DWORD start_time = GetTickCount();

    if (request == 0)
        return FALSE;
    while (GetTickCount() - start_time < TIMEOUT_SECONDS * 1000UL) {
        if (!PeekMessage(&message, NULL, 0, 0, PM_REMOVE))
            continue;
        if (message.hwnd == window && message.message == ANSWER_MESSAGE &&
            (HANDLE)message.wParam == request)
            return HIWORD(message.lParam) == 0;     /* no error */
        DispatchMessage(&message);
    }
    return FALSE;
}

static void Test_Async(HINSTANCE instance, unsigned long our_address)
{
    HWND window = CreateWindow("STATIC", "", WS_OVERLAPPED, 0, 0, 0, 0,
                               NULL, NULL, instance, NULL);
    HANDLE request;

    request = WSAAsyncGetServByName(window, ANSWER_MESSAGE, "ftp", "tcp",
                                    Answer_Buffer, sizeof(Answer_Buffer));
    Check(Wait_For_Answer(window, request) &&
          ((struct servent *)Answer_Buffer)->s_port == htons(21),
          "WSAAsyncGetServByName");
    request = WSAAsyncGetServByPort(window, ANSWER_MESSAGE, htons(80), "tcp",
                                    Answer_Buffer, sizeof(Answer_Buffer));
    Check(Wait_For_Answer(window, request), "WSAAsyncGetServByPort");
    request = WSAAsyncGetProtoByName(window, ANSWER_MESSAGE, "udp",
                                     Answer_Buffer, sizeof(Answer_Buffer));
    Check(Wait_For_Answer(window, request) &&
          ((struct protoent *)Answer_Buffer)->p_proto == 17,
          "WSAAsyncGetProtoByName");
    request = WSAAsyncGetProtoByNumber(window, ANSWER_MESSAGE, 6,
                                       Answer_Buffer, sizeof(Answer_Buffer));
    Check(Wait_For_Answer(window, request), "WSAAsyncGetProtoByNumber");
    request = WSAAsyncGetHostByAddr(window, ANSWER_MESSAGE,
                                    (char FAR *)&our_address, 4, PF_INET,
                                    Answer_Buffer, sizeof(Answer_Buffer));
    Check(Wait_For_Answer(window, request), "WSAAsyncGetHostByAddr");

    /* A name that is not cached, so there is still something to cancel */
    request = WSAAsyncGetHostByName(window, ANSWER_MESSAGE, "example.org",
                                    Answer_Buffer, sizeof(Answer_Buffer));
    Check(request != 0 && WSACancelAsyncRequest(request) == 0,
          "WSACancelAsyncRequest");
    DestroyWindow(window);
}

/* Our blocking hook gives up on the call straight away */
BOOL __export __loadds FAR PASCAL Test_Hook(void)
{
    Hook_Ran = TRUE;
    if (WSAIsBlocking()) {
        Hook_Saw_Blocking = TRUE;
        WSACancelBlockingCall();
    }
    return FALSE;
}

static void Test_Blocking_Hook(HINSTANCE instance)
{
    SOCKET idle = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in local;
    char buffer[10];
    FARPROC hook;

    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    bind(idle, (struct sockaddr FAR *)&local, sizeof(local));

    /* Gives our function the right data segment when others call it */
    hook = MakeProcInstance((FARPROC)Test_Hook, instance);
    Check(WSASetBlockingHook(hook) != NULL, "WSASetBlockingHook");
    /* Nothing will ever arrive, so only the cancel can end this */
    Check(recv(idle, buffer, sizeof(buffer), 0) == SOCKET_ERROR &&
          WSAGetLastError() == WSAEINTR, "WSACancelBlockingCall ends a wait");
    Check(Hook_Ran, "our hook was called");
    Check(Hook_Saw_Blocking, "WSAIsBlocking");
    Check(WSAUnhookBlockingHook() == 0, "WSAUnhookBlockingHook");
    FreeProcInstance(hook);
    closesocket(idle);
}

static void Test_Many_Sockets(void)
{
    SOCKET sockets[MANY_SOCKETS];
    int opened = 0;
    int index;

    for (index = 0; index < MANY_SOCKETS; index++) {
        sockets[index] = socket(AF_INET, SOCK_STREAM, 0);
        if (sockets[index] != INVALID_SOCKET)
            opened++;
    }
    Check(opened == MANY_SOCKETS, "open 10 sockets at once");
    for (index = 0; index < MANY_SOCKETS; index++)
        closesocket(sockets[index]);
}

/* How many sockets the DLL says are open, or -1 if it cannot say */
static int Open_Socket_Count(void)
{
    GET_STATISTICS_FUNCTION get_statistics;
    NETWORK_STATISTICS statistics;

    get_statistics = (GET_STATISTICS_FUNCTION)GetProcAddress(
        GetModuleHandle("WINSOCK"), MAKEINTRESOURCE(STATISTICS_ORDINAL));
    if (get_statistics == NULL || !get_statistics(&statistics))
        return -1;
    return statistics.open_connections;
}

/* Leave sockets open on purpose, as Netscape does */
static void Test_Cleanup_Frees_Sockets(void)
{
    WSADATA winsock_data;
    int before = Open_Socket_Count();

    socket(AF_INET, SOCK_STREAM, 0);
    socket(AF_INET, SOCK_STREAM, 0);
    socket(AF_INET, SOCK_DGRAM, 0);
    Check(Open_Socket_Count() == before + 3, "count includes our sockets");
    WSACleanup();
    Check(WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) == 0,
          "start again");
    Check(Open_Socket_Count() == before, "WSACleanup freed them");
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char summary[80];
    char message[700];
    char host_name[64];
    struct hostent FAR *host;
    unsigned long our_address = 0;

    if (WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) != 0) {
        MessageBox(NULL, "WSAStartup failed.", "MORETEST", MB_OK);
        return 1;
    }
    gethostname(host_name, sizeof(host_name));
    host = gethostbyname(host_name);
    Check(host != NULL, "find our own address");
    if (host != NULL)
        our_address = *(unsigned long FAR *)host->h_addr_list[0];

    Test_Udp(our_address);
    Test_Tables();
    Test_Async(Instance, our_address);
    Test_Blocking_Hook(Instance);
    Test_Many_Sockets();
    Test_Cleanup_Frees_Sockets();
    WSACleanup();

    wsprintf(summary, "%d of %d checks passed.",
             Checks_Run - Checks_Failed, Checks_Run);
    wsprintf(message, "%s\n%s", (LPSTR)summary, (LPSTR)Report);
    MessageBox(NULL, message, "MORETEST", MB_OK);
    return 0;
}
