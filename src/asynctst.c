/*
 * ASYNCTST - fetch a web page twice without ever blocking in connect, send or
 * recv: first driven by Windows messages (WSAAsyncSelect), then using select.
 * Uses only standard Winsock calls.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>

#define WINSOCK_VERSION_1_1  0x0101
#define HOST_NAME            "frogfind.com"
#define HTTP_PORT            80
#define TIMEOUT_SECONDS      30
#define TIMEOUT_TIMER_ID     1
#define WINDOW_CLASS_NAME    "AsyncTestWindow"

/* Messages we ask Winsock to send us */
#define LOOKUP_DONE_MESSAGE   (WM_USER + 1)
#define SOCKET_EVENT_MESSAGE  (WM_USER + 2)

static const char Http_Request[] =
    "GET / HTTP/1.0\r\n"
    "Host: " HOST_NAME "\r\n"
    "Connection: close\r\n"
    "\r\n";
#define REQUEST_LENGTH  ((int)sizeof(Http_Request) - 1)

static int Checks_Run;
static int Checks_Failed;
static char Report[500];

static HANDLE Lookup_Handle;
static char Lookup_Buffer[MAXGETHOSTSTRUCT];
static struct sockaddr_in Server;
static BOOL Have_Server_Address;
static SOCKET Async_Socket = INVALID_SOCKET;
static char Read_Buffer[512];
static unsigned long Async_Bytes;
static unsigned long Select_Bytes;
static long Events_Seen;            /* FD_ flags that have arrived */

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

/* ---- Part 1: everything arrives as a message ---- */

static void Finish_Part_One(HWND window)
{
    if (Async_Socket != INVALID_SOCKET) {
        closesocket(Async_Socket);
        Async_Socket = INVALID_SOCKET;
    }
    KillTimer(window, TIMEOUT_TIMER_ID);
    PostQuitMessage(0);
}

static void Handle_Lookup_Done(HWND window, WPARAM handle, LPARAM result)
{
    struct hostent *host = (struct hostent *)Lookup_Buffer;

    Check((HANDLE)handle == Lookup_Handle && HIWORD(result) == 0,
          "WSAAsyncGetHostByName");
    if (HIWORD(result) != 0) {
        Finish_Part_One(window);
        return;
    }
    memset(&Server, 0, sizeof(Server));
    Server.sin_family = AF_INET;
    Server.sin_port = htons(HTTP_PORT);
    _fmemcpy(&Server.sin_addr, host->h_addr_list[0], host->h_length);
    Have_Server_Address = TRUE;

    Async_Socket = socket(AF_INET, SOCK_STREAM, 0);
    Check(WSAAsyncSelect(Async_Socket, window, SOCKET_EVENT_MESSAGE,
                         FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE) == 0,
          "WSAAsyncSelect");
    Check(connect(Async_Socket, (struct sockaddr FAR *)&Server, sizeof(Server))
              == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK,
          "connect returns without waiting");
}

static void Handle_Socket_Event(HWND window, LPARAM information)
{
    WORD event = LOWORD(information);
    WORD error = HIWORD(information);
    BOOL first_time = (Events_Seen & event) == 0;
    int received;

    Events_Seen |= event;
    if (event == FD_CONNECT) {
        Check(error == 0, "FD_CONNECT without an error");
        if (error != 0)
            Finish_Part_One(window);
    } else if (event == FD_WRITE && first_time) {
        Check(send(Async_Socket, Http_Request, REQUEST_LENGTH, 0)
                  == REQUEST_LENGTH, "send after FD_WRITE");
    } else if (event == FD_READ) {
        received = recv(Async_Socket, Read_Buffer, sizeof(Read_Buffer), 0);
        if (received > 0) {
            if (Async_Bytes == 0)
                Check(_fmemcmp(Read_Buffer, "HTTP/", 5) == 0,
                      "reply starts with HTTP/");
            Async_Bytes += received;
        }
    } else if (event == FD_CLOSE) {
        /* Collect anything still waiting */
        while ((received = recv(Async_Socket, Read_Buffer,
                                sizeof(Read_Buffer), 0)) > 0)
            Async_Bytes += received;
        Finish_Part_One(window);
    }
}

LRESULT __export __loadds FAR PASCAL Window_Proc(HWND window, UINT message,
                                                 WPARAM wparam, LPARAM lparam)
{
    if (message == LOOKUP_DONE_MESSAGE) {
        Handle_Lookup_Done(window, wparam, lparam);
        return 0;
    }
    if (message == SOCKET_EVENT_MESSAGE) {
        /* Ignore messages still queued for a socket we have closed */
        if (Async_Socket != INVALID_SOCKET && (SOCKET)wparam == Async_Socket)
            Handle_Socket_Event(window, lparam);
        return 0;
    }
    if (message == WM_TIMER) {
        Check(FALSE, "timed out waiting for a message");
        Finish_Part_One(window);
        return 0;
    }
    return DefWindowProc(window, message, wparam, lparam);
}

static void Test_Messages(HINSTANCE instance)
{
    WNDCLASS window_class;
    HWND window;
    MSG message;

    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = (WNDPROC)Window_Proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = WINDOW_CLASS_NAME;
    RegisterClass(&window_class);
    window = CreateWindow(WINDOW_CLASS_NAME, "", WS_OVERLAPPED, 0, 0, 0, 0,
                          NULL, NULL, instance, NULL);
    SetTimer(window, TIMEOUT_TIMER_ID, TIMEOUT_SECONDS * 1000U, NULL);

    Lookup_Handle = WSAAsyncGetHostByName(window, LOOKUP_DONE_MESSAGE,
                                          HOST_NAME, Lookup_Buffer,
                                          sizeof(Lookup_Buffer));
    if (Lookup_Handle == 0) {
        Check(FALSE, "WSAAsyncGetHostByName would not start");
    } else {
        while (GetMessage(&message, NULL, 0, 0))
            DispatchMessage(&message);
        Check(Events_Seen & FD_CONNECT, "FD_CONNECT arrived");
        Check(Events_Seen & FD_WRITE, "FD_WRITE arrived");
        Check(Events_Seen & FD_READ, "FD_READ arrived");
        Check(Events_Seen & FD_CLOSE, "FD_CLOSE arrived");
    }
    DestroyWindow(window);
}

/* ---- Part 2: a non-blocking socket watched with select ---- */

/* Wait until the socket can be read (or written) */
static BOOL Wait_Until_Ready(SOCKET connection, BOOL for_writing, long seconds)
{
    fd_set set;
    struct timeval timeout;

    FD_ZERO(&set);
    FD_SET(connection, &set);
    timeout.tv_sec = seconds;
    timeout.tv_usec = 0;
    return select(0, for_writing ? NULL : &set, for_writing ? &set : NULL,
                  NULL, &timeout) == 1 && FD_ISSET(connection, &set);
}

static void Test_Options(SOCKET connection)
{
    int value = 1;
    int length = sizeof(value);
    struct linger linger_setting;

    Check(setsockopt(connection, IPPROTO_TCP, TCP_NODELAY, (char FAR *)&value,
                     sizeof(value)) == 0, "setsockopt TCP_NODELAY");
    value = 0;
    Check(getsockopt(connection, IPPROTO_TCP, TCP_NODELAY, (char FAR *)&value,
                     &length) == 0 && value != 0, "getsockopt TCP_NODELAY");

    linger_setting.l_onoff = 0;
    linger_setting.l_linger = 0;
    Check(setsockopt(connection, SOL_SOCKET, SO_LINGER,
                     (char FAR *)&linger_setting, sizeof(linger_setting)) == 0,
          "setsockopt SO_LINGER");

    value = 0;
    length = sizeof(value);
    Check(getsockopt(connection, SOL_SOCKET, SO_TYPE, (char FAR *)&value,
                     &length) == 0 && value == SOCK_STREAM,
          "getsockopt SO_TYPE");
}

static void Test_Select(void)
{
    SOCKET connection;
    u_long argument = 1;
    int received;

    connection = socket(AF_INET, SOCK_STREAM, 0);
    Check(ioctlsocket(connection, FIONBIO, &argument) == 0,
          "ioctlsocket FIONBIO");
    Test_Options(connection);

    Check(connect(connection, (struct sockaddr FAR *)&Server, sizeof(Server))
              == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK,
          "non-blocking connect");
    Check(Wait_Until_Ready(connection, TRUE, TIMEOUT_SECONDS),
          "select says connected");

    Check(recv(connection, Read_Buffer, sizeof(Read_Buffer), 0)
              == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK,
          "recv with nothing waiting");
    Check(!Wait_Until_Ready(connection, FALSE, 0),
          "select with nothing waiting");

    Check(send(connection, Http_Request, REQUEST_LENGTH, 0) == REQUEST_LENGTH,
          "send");
    Check(Wait_Until_Ready(connection, FALSE, TIMEOUT_SECONDS),
          "select says data arrived");
    argument = 0;
    Check(ioctlsocket(connection, FIONREAD, &argument) == 0 && argument > 0,
          "ioctlsocket FIONREAD");

    /* Read until the server closes, which recv reports as 0 */
    received = 1;
    while (received > 0 &&
           Wait_Until_Ready(connection, FALSE, TIMEOUT_SECONDS)) {
        received = recv(connection, Read_Buffer, sizeof(Read_Buffer), 0);
        if (received > 0)
            Select_Bytes += received;
    }
    Check(received == 0, "read to the end");

    Check(shutdown(connection, 1) == 0, "shutdown");
    Check(send(connection, Http_Request, REQUEST_LENGTH, 0) == SOCKET_ERROR &&
          WSAGetLastError() == WSAESHUTDOWN, "send after shutdown is refused");
    Check(closesocket(connection) == 0, "closesocket");
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char summary[200];
    char message[700];

    if (WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) != 0) {
        MessageBox(NULL, "WSAStartup failed.", "ASYNCTST", MB_OK);
        return 1;
    }

    Test_Messages(Instance);
    if (Have_Server_Address)
        Test_Select();
    WSACleanup();

    wsprintf(summary, "%d of %d checks passed.\n\n"
             "Message fetch: %lu bytes\nSelect fetch: %lu bytes",
             Checks_Run - Checks_Failed, Checks_Run,
             Async_Bytes, Select_Bytes);
    wsprintf(message, "%s\n\n%s\n%s", (LPSTR)winsock_data.szDescription,
             (LPSTR)summary, (LPSTR)Report);
    MessageBox(NULL, message, "ASYNCTST", MB_OK);
    return 0;
}
