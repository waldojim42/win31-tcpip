/*
 * SPEEDTST - time a download from tools/speed_server.py running on the Mac.
 * Uses only standard Winsock calls, so any WINSOCK.DLL can be measured.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>

#define WINSOCK_VERSION_1_1  0x0101
#define SERVER_ADDRESS       "10.0.2.2"     /* the Mac, as the VM sees it */
#define SERVER_PORT          8765           /* must match speed_server.py */
#define DOWNLOAD_BYTES       1048576UL      /* must match speed_server.py */

static const char Http_Request[] =
    "GET /speedtest HTTP/1.0\r\n"
    "\r\n";

static char Receive_Buffer[4096];

/* Report which call failed and why */
static void Describe_Failure(char *message, const char *call_name)
{
    wsprintf(message, "%s failed with error %d.\n\n"
             "Is the speed server running on the Mac?",
             (LPSTR)call_name, WSAGetLastError());
}

/* Download everything, timing it from the request to the last byte */
static void Time_Download(SOCKET connection, char *message)
{
    int request_length = sizeof(Http_Request) - 1;
    unsigned long total_bytes = 0;
    unsigned long milliseconds;
    unsigned long bytes_per_second;
    DWORD start_time = GetTickCount();
    int received;

    if (send(connection, Http_Request, request_length, 0) != request_length) {
        Describe_Failure(message, "send");
        return;
    }
    /* recv returns 0 when the server has closed the connection */
    while ((received = recv(connection, Receive_Buffer,
                            sizeof(Receive_Buffer), 0)) > 0)
        total_bytes += received;
    milliseconds = GetTickCount() - start_time;

    if (received == SOCKET_ERROR) {
        Describe_Failure(message, "recv");
        return;
    }
    /* The headers come too, so a complete download is a little over 1MB */
    if (total_bytes < DOWNLOAD_BYTES) {
        wsprintf(message, "Incomplete: only %lu bytes arrived.", total_bytes);
        return;
    }
    if (milliseconds == 0)
        milliseconds = 1;
    bytes_per_second = total_bytes * 1000UL / milliseconds;
    wsprintf(message, "%lu bytes in %lu.%lu seconds\n\n%lu KB per second",
             total_bytes, milliseconds / 1000, milliseconds % 1000 / 100,
             bytes_per_second / 1024);
}

static void Run_Test(char *message)
{
    struct sockaddr_in server;
    SOCKET connection;

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons(SERVER_PORT);
    server.sin_addr.s_addr = inet_addr(SERVER_ADDRESS);

    connection = socket(AF_INET, SOCK_STREAM, 0);
    if (connection == INVALID_SOCKET) {
        Describe_Failure(message, "socket");
        return;
    }
    if (connect(connection, (struct sockaddr FAR *)&server, sizeof(server))
            == SOCKET_ERROR)
        Describe_Failure(message, "connect");
    else
        Time_Download(connection, message);
    closesocket(connection);
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char message[200];
    char report[400];

    if (WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) != 0) {
        MessageBox(NULL, "WSAStartup failed.", "SPEEDTST", MB_OK);
        return 1;
    }
    Run_Test(message);
    WSACleanup();

    /* Say whose DLL was measured */
    wsprintf(report, "%s\n\n%s", (LPSTR)winsock_data.szDescription,
             (LPSTR)message);
    MessageBox(NULL, report, "SPEEDTST", MB_OK);
    return 0;
}
