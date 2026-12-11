/*
 * FETCHTEST - fetch a web page using only standard Winsock 1.1 calls. It
 * knows nothing about our DLL, so it should behave the same with any
 * WINSOCK.DLL, including Trumpet's.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>

#define WINSOCK_VERSION_1_1  0x0101
#define HOST_NAME            "frogfind.com"
#define HTTP_PORT            80
#define STATUS_LINE_SIZE     80

static const char Http_Request[] =
    "GET / HTTP/1.0\r\n"
    "Host: " HOST_NAME "\r\n"
    "Connection: close\r\n"
    "\r\n";

/* Report which call failed and why */
static void Describe_Failure(char *message, const char *call_name)
{
    wsprintf(message, "%s failed with error %d.", (LPSTR)call_name,
             WSAGetLastError());
}

/* Read the whole reply, keeping its first line and counting the bytes */
static void Read_Reply(SOCKET connection, char *message, DWORD start_time)
{
    static char buffer[512];
    char status_line[STATUS_LINE_SIZE];
    int status_length = 0;
    BOOL status_complete = FALSE;
    unsigned long total_bytes = 0;
    int received;
    int position;

    /* recv returns 0 when the server has closed the connection */
    while ((received = recv(connection, buffer, sizeof(buffer), 0)) > 0) {
        for (position = 0; position < received && !status_complete;
             position++) {
            if (buffer[position] == '\r' || buffer[position] == '\n' ||
                status_length == STATUS_LINE_SIZE - 1)
                status_complete = TRUE;
            else
                status_line[status_length++] = buffer[position];
        }
        total_bytes += received;
    }
    status_line[status_length] = '\0';

    if (received == SOCKET_ERROR)
        Describe_Failure(message, "recv");
    else
        wsprintf(message, "%s\n\nReceived %lu bytes in %lu ms.",
                 (LPSTR)status_line, total_bytes, GetTickCount() - start_time);
}

static void Fetch_Page(char *message)
{
    struct hostent FAR *host;
    struct sockaddr_in server;
    SOCKET connection;
    DWORD start_time;
    int request_length = sizeof(Http_Request) - 1;  /* without the final 0 */

    host = gethostbyname(HOST_NAME);
    if (host == NULL) {
        Describe_Failure(message, "gethostbyname");
        return;
    }

    memset(&server, 0, sizeof(server));
    server.sin_family = AF_INET;
    server.sin_port = htons(HTTP_PORT);
    _fmemcpy(&server.sin_addr, host->h_addr_list[0], host->h_length);

    connection = socket(AF_INET, SOCK_STREAM, 0);
    if (connection == INVALID_SOCKET) {
        Describe_Failure(message, "socket");
        return;
    }

    start_time = GetTickCount();
    if (connect(connection, (struct sockaddr FAR *)&server, sizeof(server))
            == SOCKET_ERROR)
        Describe_Failure(message, "connect");
    else if (send(connection, Http_Request, request_length, 0)
            != request_length)
        Describe_Failure(message, "send");
    else
        Read_Reply(connection, message, start_time);

    closesocket(connection);
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    char message[300];
    char report[500];
    int error;

    error = WSAStartup(WINSOCK_VERSION_1_1, &winsock_data);
    if (error != 0) {
        wsprintf(message, "WSAStartup failed with error %d.", error);
        MessageBox(NULL, message, "FETCHTEST", MB_OK);
        return 1;
    }

    Fetch_Page(message);
    WSACleanup();

    /* Say whose DLL did the work */
    wsprintf(report, "%s\n\n%s", (LPSTR)winsock_data.szDescription,
             (LPSTR)message);
    MessageBox(NULL, report, "FETCHTEST", MB_OK);
    return 0;
}
