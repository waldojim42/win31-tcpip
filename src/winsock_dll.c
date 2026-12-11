/*
 * WINSOCK.DLL - Windows Sockets 1.1 for 16-bit Windows, built on lwIP and a
 * DOS packet driver.
 *
 * It provides the Winsock 1.1 functions for TCP and UDP. The network runs while at least one program has called WSAStartup without a
 * matching WSACleanup.
 *
 * This file has the basic calls, winsock_async.c the ones that report through
 * Windows messages, winsock_control.c has select and the socket options,
 * winsock_server.c the calls for incoming connections, winsock_datagram.c
 * those for UDP, winsock_database.c the service and protocol tables, and
 * winsock_tasks.c keeps track of which program owns what.
 *
 * Files that include winsock.h must not include lwIP headers: some of their
 * names collide.
 */
#include "winsock_internal.h"
#include <string.h>
#include "netif_pktdrv.h"
#include "pktdrv.h"
#include "reverse.h"
#include "debuglog.h"

#define WINSOCK_VERSION_1_1  0x0101    /* low byte major, high byte minor */
#define LOOKUP_TIMEOUT_MS    30000
#define DHCP_TIMEOUT_MS      30000
#define CONNECT_TIMEOUT_MS   30000
#define CLOSE_WAIT_MS        1000     /* to finish closing before shutdown */
#define BACKGROUND_TIMER_ID  1
#define BACKGROUND_TIMER_MS  250      /* how often lwIP's timers get a turn */
#define WINDOW_CLASS_NAME    "LwipWinsockBackground"

static HINSTANCE Dll_Instance;

/* Shared with the other files; described in winsock_internal.h */
SOCKET_RECORD Sockets[MAXIMUM_CONNECTIONS];
int Startup_Count;
int Last_Error;

/* Hidden window that keeps the network running between calls */
static HWND Background_Window;
static BOOL Window_Class_Registered;
static BOOL Network_Is_Starting;       /* TRUE while waiting for DHCP */

static void Stop_Background_Networking(void);
static BOOL Shut_Down_Network(void);

/* The answer gethostbyname hands back; overwritten by each lookup */
static struct hostent Host_Entry;
static char Host_Name[HOST_NAME_SIZE];
static BYTE Host_Address[IP_ADDRESS_BYTES];
static char FAR *Host_Address_List[2];     /* one address, then NULL */
static char FAR *Host_Alias_List[1];       /* no aliases: just NULL */

/* Windows calls this when the DLL is first loaded */
BOOL FAR PASCAL LibMain(HINSTANCE instance, WORD data_segment,
                        WORD heap_size, LPSTR command_line)
{
    Dll_Instance = instance;
    return TRUE;
}

/*
 * Windows calls this just before unloading the DLL. If a program exited
 * without cleaning up, let go of the packet driver now.
 */
int __loadds FAR PASCAL WEP(int exit_type)
{
    if (Startup_Count > 0) {
        Stop_Background_Networking();
        Network_Stop();
        Startup_Count = 0;
    }
    return 1;
}

/* Handle network traffic, then tell programs about anything that happened */
void Run_Network(void)
{
    Network_Poll();
    Check_Async_Lookups();
    Post_Socket_Events();
}

/*
 * Handle traffic when a packet arrives, and on a timer so that lwIP can
 * resend lost data even when nothing is arriving.
 */
LRESULT __loadds FAR PASCAL Background_Window_Proc(HWND window, UINT message,
                                                   WPARAM wparam,
                                                   LPARAM lparam)
{
    if (message == PACKET_ARRIVED_MESSAGE || message == WM_TIMER) {
        if (message == WM_TIMER)
            Debug_Count(DEBUG_TIMER_TICKS, 1);
        Run_Network();
        return 0;
    }
    return DefWindowProc(window, message, wparam, lparam);
}

static BOOL Start_Background_Networking(void)
{
    WNDCLASS window_class;

    if (!Window_Class_Registered) {
        _fmemset(&window_class, 0, sizeof(window_class));
        window_class.lpfnWndProc = (WNDPROC)Background_Window_Proc;
        window_class.hInstance = Dll_Instance;
        window_class.lpszClassName = WINDOW_CLASS_NAME;
        if (!RegisterClass(&window_class))
            return FALSE;
        Window_Class_Registered = TRUE;
    }

    /* Never shown; it exists only to receive messages */
    Background_Window = CreateWindow(WINDOW_CLASS_NAME, "", WS_OVERLAPPED,
                                     0, 0, 0, 0, NULL, NULL,
                                     Dll_Instance, NULL);
    if (Background_Window == NULL)
        return FALSE;
    if (!SetTimer(Background_Window, BACKGROUND_TIMER_ID,
                  BACKGROUND_TIMER_MS, NULL)) {
        DestroyWindow(Background_Window);
        Background_Window = NULL;
        return FALSE;
    }
    Network_Set_Notify_Window(Background_Window);
    return TRUE;
}

static void Stop_Background_Networking(void)
{
    Network_Set_Notify_Window(NULL);
    /* The window is already gone if the program that created it has exited */
    if (Background_Window != NULL && IsWindow(Background_Window)) {
        KillTimer(Background_Window, BACKGROUND_TIMER_ID);
        DestroyWindow(Background_Window);
    }
    Background_Window = NULL;
}

static void Show_Startup_Error(const char *description)
{
    MessageBox(NULL, description, "WINSOCK.DLL", MB_OK | MB_ICONSTOP);
}

/*
 * Wait until we have an IP address; immediate unless we are using DHCP.
 * Returns 0, or a Winsock error code after telling the user what happened.
 */
static int Wait_For_Address(void)
{
    DWORD start_time = GetTickCount();

    while (!Network_Has_Address()) {
        if (GetTickCount() - start_time >= DHCP_TIMEOUT_MS) {
            Show_Startup_Error("DHCP failed: no DHCP server gave us an "
                               "address within 30 seconds.\n\n"
                               "The network has not been started.");
            return WSASYSNOTREADY;
        }
        Network_Poll();
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return 0;
}

/* Bring the network up for the first program. Returns 0 or an error code. */
static int Start_Network(void)
{
    const char *description;
    int error;

    Debug_Log_Start(Dll_Instance);
    description = Network_Start(Dll_Instance);
    if (description != NULL) {
        Show_Startup_Error(description);
        return WSASYSNOTREADY;
    }
    error = Wait_For_Address();
    if (error == 0 && !Start_Background_Networking())
        error = WSASYSNOTREADY;
    if (error != 0)
        Network_Stop();
    return error;
}

int __loadds PASCAL FAR WSAStartup(WORD version_requested, LPWSADATA data)
{
    int error;

    if (data == NULL)
        return WSAEFAULT;

    /* We speak 1.1 only, so a program asking for something older is refused */
    if (LOBYTE(version_requested) < 1 ||
        (LOBYTE(version_requested) == 1 && HIBYTE(version_requested) < 1))
        return WSAVERNOTSUPPORTED;

    /* Tidy up after any program that ended without saying goodbye */
    if (Reap_Dead_Tasks() && Startup_Count == 0)
        Shut_Down_Network();

    if (Startup_Count == 0) {
        /* Windows keeps running while we wait, so we could be called again */
        if (Network_Is_Starting)
            return WSAEINPROGRESS;
        Network_Is_Starting = TRUE;
        error = Start_Network();
        Network_Is_Starting = FALSE;
        if (error != 0)
            return error;
    }
    if (!Register_Task())
        return WSAEPROCLIM;             /* too many programs at once */
    Startup_Count++;
    Debug_Note("a program started using the network");

    _fmemset(data, 0, sizeof(WSADATA));
    data->wVersion = WINSOCK_VERSION_1_1;
    data->wHighVersion = WINSOCK_VERSION_1_1;
    lstrcpy(data->szDescription, "lwIP Winsock for Windows 3.1");
    lstrcpy(data->szSystemStatus, "Running");
    data->iMaxSockets = MAXIMUM_CONNECTIONS;
    return 0;
}

/* Close a socket and free its number */
void Close_One_Socket(int number)
{
    if (Sockets[number].is_datagram)
        Datagram_Close(number);
    /* Linger on with a time of zero asks for an immediate reset */
    if (Sockets[number].linger_option.l_onoff &&
        Sockets[number].linger_option.l_linger == 0)
        Connection_Abort(number);
    else
        Connection_Close(number);
    Sockets[number].is_open = FALSE;
}

/*
 * Close anything left open, then keep the network going briefly so the other
 * ends hear that we have closed.
 */
static void Close_All_Sockets(void)
{
    DWORD start_time;
    int number;

    Cancel_Async_Lookups(0);
    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        if (Sockets[number].is_open)
            Close_One_Socket(number);
    }
    start_time = GetTickCount();
    while (GetTickCount() - start_time < CLOSE_WAIT_MS) {
        Network_Poll();
        Yield();
    }
}

/* The last program has finished. FALSE if the packet driver kept hold. */
static BOOL Shut_Down_Network(void)
{
    Close_All_Sockets();
    Stop_Background_Networking();
    Debug_Log_Stop();
    if (Network_Stop())
        return TRUE;
    MessageBox(NULL, "Could not release the packet driver. Please reboot.",
               "WINSOCK.DLL", MB_OK | MB_ICONSTOP);
    return FALSE;
}

int __loadds PASCAL FAR WSACleanup(void)
{
    if (Startup_Count == 0) {
        Last_Error = WSANOTINITIALISED;
        return SOCKET_ERROR;
    }
    if (Is_Blocking()) {
        Last_Error = WSAEINPROGRESS;
        return SOCKET_ERROR;
    }
    /* This closes the program's sockets if it is its last WSACleanup */
    if (!Unregister_Task()) {
        Last_Error = WSANOTINITIALISED;
        return SOCKET_ERROR;
    }
    Startup_Count--;
    Debug_Note("a program finished using the network");
    if (Startup_Count == 0 && !Shut_Down_Network()) {
        Last_Error = WSAENETDOWN;
        return SOCKET_ERROR;
    }
    return 0;
}

int __loadds PASCAL FAR WSAGetLastError(void)
{
    return Last_Error;
}

/* TRUE if this is the HostName setting from WINSOCK.INI */
BOOL Is_Own_Host_Name(const char FAR *name)
{
    return Network_Host_Name()[0] != '\0' &&
           lstrcmpi(name, Network_Host_Name()) == 0;
}

/* Wait for a lookup to finish. Returns 0 or a Winsock error code. */
static int Wait_For_Lookup(int lookup_number, BYTE *address)
{
    DWORD start_time = GetTickCount();
    int state;

    while (GetTickCount() - start_time < LOOKUP_TIMEOUT_MS) {
        Run_Network();
        state = Lookup_Check(lookup_number, address);
        if (state == LOOKUP_FOUND)
            return 0;
        if (state == LOOKUP_FAILED)
            return WSAHOST_NOT_FOUND;
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return WSATRY_AGAIN;
}

/* TRUE if a call may go ahead now; otherwise the error is set */
BOOL Check_Can_Call(void)
{
    if (Startup_Count == 0) {
        Last_Error = WSANOTINITIALISED;
        return FALSE;
    }
    /* A message handled while waiting could call us again; refuse that */
    if (Is_Blocking()) {
        Last_Error = WSAEINPROGRESS;
        return FALSE;
    }
    return TRUE;
}

/*
 * Package a name and address the way programs expect them. The result is
 * shared by all programs, so it is only filled in just before returning it:
 * another program may have done a lookup while we were waiting for ours.
 */
static struct hostent FAR *Fill_Host_Entry(const char *name,
                                           const BYTE *address)
{
    lstrcpy(Host_Name, name);
    _fmemcpy(Host_Address, address, IP_ADDRESS_BYTES);
    Host_Address_List[0] = (char FAR *)Host_Address;
    Host_Address_List[1] = NULL;
    Host_Alias_List[0] = NULL;
    Host_Entry.h_name = Host_Name;
    Host_Entry.h_aliases = Host_Alias_List;
    Host_Entry.h_addrtype = AF_INET;
    Host_Entry.h_length = IP_ADDRESS_BYTES;
    Host_Entry.h_addr_list = Host_Address_List;
    return &Host_Entry;
}

struct hostent FAR * __loadds PASCAL FAR gethostbyname(const char FAR *name)
{
    char wanted_name[HOST_NAME_SIZE];
    BYTE address[IP_ADDRESS_BYTES];
    int lookup_number;
    int error;

    if (!Check_Can_Call())
        return NULL;
    if (name == NULL || lstrlen(name) >= HOST_NAME_SIZE) {
        Last_Error = WSAEFAULT;
        return NULL;
    }
    lstrcpy(wanted_name, name);

    /* The name server does not know our own host name, so answer that here */
    if (Is_Own_Host_Name(wanted_name)) {
        Network_Get_Address(address);
    } else {
        lookup_number = Lookup_Start(wanted_name);
        if (lookup_number < 0) {
            Last_Error = WSANO_RECOVERY;
            return NULL;
        }
        Begin_Blocking();
        error = Wait_For_Lookup(lookup_number, address);
        End_Blocking();
        Lookup_Release(lookup_number);
        if (error != 0) {
            Last_Error = error;
            return NULL;
        }
    }

    return Fill_Host_Entry(wanted_name, address);
}

/* Wait for a reverse lookup. Returns 0 or a Winsock error code. */
static int Wait_For_Reverse_Lookup(char *name)
{
    DWORD start_time = GetTickCount();
    int state;

    while (GetTickCount() - start_time < LOOKUP_TIMEOUT_MS) {
        Run_Network();
        state = Reverse_Check(name, HOST_NAME_SIZE);
        if (state == LOOKUP_FOUND)
            return 0;
        if (state == LOOKUP_FAILED)
            return WSAHOST_NOT_FOUND;
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return WSATRY_AGAIN;
}

struct hostent FAR * __loadds PASCAL FAR gethostbyaddr(const char FAR *address,
                                                       int length, int type)
{
    char found_name[HOST_NAME_SIZE];
    BYTE wanted_address[IP_ADDRESS_BYTES];
    BYTE our_address[IP_ADDRESS_BYTES];
    int error;

    if (!Check_Can_Call())
        return NULL;
    if (address == NULL || length != IP_ADDRESS_BYTES) {
        Last_Error = WSAEFAULT;
        return NULL;
    }
    if (type != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return NULL;
    }
    _fmemcpy(wanted_address, address, IP_ADDRESS_BYTES);

    /* We know our own name without asking */
    Network_Get_Address(our_address);
    if (_fmemcmp(wanted_address, our_address, IP_ADDRESS_BYTES) == 0) {
        gethostname(found_name, HOST_NAME_SIZE);
        return Fill_Host_Entry(found_name, wanted_address);
    }

    if (!Reverse_Start(wanted_address)) {
        Last_Error = WSANO_RECOVERY;
        return NULL;
    }
    Begin_Blocking();
    error = Wait_For_Reverse_Lookup(found_name);
    End_Blocking();
    Reverse_Stop();
    if (error != 0) {
        Last_Error = error;
        return NULL;
    }
    return Fill_Host_Entry(found_name, wanted_address);
}

/*
 * Checks shared by the socket calls. Returns the connection number, or -1
 * after setting the error.
 */
int Check_Socket(SOCKET socket_handle)
{
    if (Startup_Count == 0) {
        Last_Error = WSANOTINITIALISED;
    } else if (Is_Blocking()) {
        Last_Error = WSAEINPROGRESS;
    } else if (socket_handle < 1 || socket_handle > MAXIMUM_CONNECTIONS ||
               !Sockets[socket_handle - 1].is_open) {
        Last_Error = WSAENOTSOCK;
    } else {
        return (int)socket_handle - 1;
    }
    return -1;
}

/* Get a number for a new socket. Returns -1 if all are in use. */
static int Open_Socket_Number(BOOL is_datagram)
{
    int number;

    if (!is_datagram)
        return Connection_Open();
    number = Connection_Reserve();
    if (number >= 0 && !Datagram_Open(number)) {
        Connection_Close(number);
        return -1;
    }
    return number;
}

SOCKET __loadds PASCAL FAR socket(int address_family, int type, int protocol)
{
    BOOL is_datagram = type == SOCK_DGRAM;
    int number;

    if (!Check_Can_Call())
        return INVALID_SOCKET;
    if (address_family != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return INVALID_SOCKET;
    }
    if (type != SOCK_STREAM && type != SOCK_DGRAM) {
        Last_Error = WSAESOCKTNOSUPPORT;
        return INVALID_SOCKET;
    }
    if (protocol != 0 &&
        protocol != (is_datagram ? IPPROTO_UDP : IPPROTO_TCP)) {
        Last_Error = WSAEPROTONOSUPPORT;
        return INVALID_SOCKET;
    }

    number = Open_Socket_Number(is_datagram);
    /* A program that ended without cleaning up may be holding some */
    if (number < 0 && Reap_Dead_Tasks())
        number = Open_Socket_Number(is_datagram);
    if (number < 0) {
        Last_Error = WSAEMFILE;
        return INVALID_SOCKET;
    }
    _fmemset(&Sockets[number], 0, sizeof(SOCKET_RECORD));
    Sockets[number].is_open = TRUE;
    Sockets[number].owner = GetCurrentTask();
    Sockets[number].is_datagram = is_datagram;
    return (SOCKET)(number + 1);
}

int __loadds PASCAL FAR closesocket(SOCKET socket_handle)
{
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    Close_One_Socket(number);
    return 0;
}

/* Wait for a connection attempt to end. Returns 0 or a Winsock error code. */
static int Wait_For_Connection(int number)
{
    DWORD start_time = GetTickCount();

    while (GetTickCount() - start_time < CONNECT_TIMEOUT_MS) {
        Run_Network();
        if (Connection_State(number) == CONNECTION_ESTABLISHED)
            return 0;
        if (Connection_State(number) == CONNECTION_TIMED_OUT)
            return WSAETIMEDOUT;
        if (Connection_State(number) != CONNECTION_CONNECTING)
            return WSAECONNREFUSED;
        if (!Keep_Windows_Running())
            return WSAEINTR;
    }
    return WSAETIMEDOUT;
}

int __loadds PASCAL FAR connect(SOCKET socket_handle,
                                const struct sockaddr FAR *name,
                                int name_length)
{
    const struct sockaddr_in FAR *target;
    const BYTE FAR *port_bytes;
    WORD port;
    int number;
    int error;

    number = Check_Socket(socket_handle);
    if (number < 0)
        return SOCKET_ERROR;
    if (Sockets[number].is_datagram)
        return Connect_Datagram(number, name, name_length);
    if (name == NULL || name_length < sizeof(struct sockaddr_in)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    target = (const struct sockaddr_in FAR *)name;
    if (target->sin_family != AF_INET) {
        Last_Error = WSAEAFNOSUPPORT;
        return SOCKET_ERROR;
    }
    /* Some programs call connect again to ask how the first one is going */
    switch (Connection_State(number)) {
    case CONNECTION_NEW:
        break;
    case CONNECTION_CONNECTING:
        Last_Error = WSAEALREADY;
        return SOCKET_ERROR;
    case CONNECTION_REFUSED:
        Last_Error = WSAECONNREFUSED;
        return SOCKET_ERROR;
    case CONNECTION_TIMED_OUT:
        Last_Error = WSAETIMEDOUT;
        return SOCKET_ERROR;
    case CONNECTION_LISTENING:
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    default:
        Last_Error = WSAEISCONN;
        return SOCKET_ERROR;
    }

    /* The port arrives high byte first (network order) */
    port_bytes = (const BYTE FAR *)&target->sin_port;
    port = (WORD)((port_bytes[0] << 8) | port_bytes[1]);

    if (!Connection_Start(number, (const BYTE FAR *)&target->sin_addr, port)) {
        Last_Error = WSAENETUNREACH;
        return SOCKET_ERROR;
    }
    if (Sockets[number].nonblocking) {
        /* The program will hear the result through FD_CONNECT or select */
        Sockets[number].connect_pending = TRUE;
        Last_Error = WSAEWOULDBLOCK;
        return SOCKET_ERROR;
    }
    Begin_Blocking();
    error = Wait_For_Connection(number);
    End_Blocking();
    if (error != 0) {
        Last_Error = error;
        return SOCKET_ERROR;
    }
    return 0;
}

/*
 * Take as much as there is room for right now. If we could not take it all,
 * FD_WRITE will say when there is room again.
 */
static int Send_Without_Waiting(int number, const char FAR *buffer, int length)
{
    int sent = 0;
    int piece;

    if (Connection_State(number) == CONNECTION_RESET) {
        Last_Error = WSAECONNRESET;
        return SOCKET_ERROR;
    }
    if (Connection_State(number) != CONNECTION_ESTABLISHED) {
        Last_Error = WSAENOTCONN;
        return SOCKET_ERROR;
    }
    while (sent < length) {
        piece = Connection_Send(number, buffer + sent, length - sent);
        if (piece == 0)
            break;
        sent += piece;
    }
    Debug_Count(DEBUG_BYTES_SENT, sent);
    if (sent == 0 && length > 0)
        Debug_Count(DEBUG_SEND_NOTHING, 1);
    if (sent < length)
        Sockets[number].armed_events |=
            Sockets[number].wanted_events & FD_WRITE;
    if (sent == 0 && length > 0) {
        Last_Error = WSAEWOULDBLOCK;
        return SOCKET_ERROR;
    }
    return sent;
}

/* A blocking send does not return until all the data has been accepted */
int __loadds PASCAL FAR send(SOCKET socket_handle, const char FAR *buffer,
                             int length, int flags)
{
    int number;
    int sent = 0;
    int error = 0;

    number = Check_Socket(socket_handle);
    if (number < 0)
        return SOCKET_ERROR;
    Debug_Count(DEBUG_SEND, 1);
    if (flags != 0) {
        Last_Error = WSAEOPNOTSUPP;
        return SOCKET_ERROR;
    }
    if (buffer == NULL || length < 0) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (Sockets[number].send_shut) {
        Last_Error = WSAESHUTDOWN;
        return SOCKET_ERROR;
    }
    if (Sockets[number].is_datagram)
        return Send_Datagram(number, buffer, length, NULL, 0);
    if (Sockets[number].nonblocking)
        return Send_Without_Waiting(number, buffer, length);

    Begin_Blocking();
    while (sent < length && error == 0) {
        if (Connection_State(number) == CONNECTION_RESET) {
            error = WSAECONNRESET;
        } else if (Connection_State(number) != CONNECTION_ESTABLISHED) {
            error = WSAENOTCONN;
        } else {
            sent += Connection_Send(number, buffer + sent, length - sent);
            Run_Network();
            if (!Keep_Windows_Running())
                error = WSAEINTR;
        }
    }
    End_Blocking();
    Debug_Count(DEBUG_BYTES_SENT, sent);

    if (error != 0) {
        Last_Error = error;
        return SOCKET_ERROR;
    }
    return sent;
}

/* Return whatever has arrived, or say that there is nothing yet */
static int Receive_Without_Waiting(int number, char FAR *buffer, int length,
                                   BOOL peek)
{
    int received = Connection_Receive(number, buffer, length, peek);

    /* Reading allows another FD_READ, at once if data is still waiting */
    Sockets[number].armed_events |= Sockets[number].wanted_events & FD_READ;
    Post_Socket_Events();

    Debug_Count(DEBUG_BYTES_RECEIVED, received);
    if (received > 0 || Connection_Peer_Closed(number))
        return received;
    Debug_Count(DEBUG_RECV_NOTHING, 1);
    if (Connection_State(number) == CONNECTION_RESET)
        Last_Error = WSAECONNRESET;
    else if (Connection_State(number) != CONNECTION_ESTABLISHED)
        Last_Error = WSAENOTCONN;
    else
        Last_Error = WSAEWOULDBLOCK;
    return SOCKET_ERROR;
}

/*
 * A blocking recv waits until there is some data. It returns 0 once the
 * other end has closed and everything it sent has been read.
 */
int __loadds PASCAL FAR recv(SOCKET socket_handle, char FAR *buffer,
                             int length, int flags)
{
    int number;
    int received = 0;
    int error = 0;
    BOOL peek;

    number = Check_Socket(socket_handle);
    if (number < 0)
        return SOCKET_ERROR;
    Debug_Count(DEBUG_RECV, 1);
    if ((flags & ~MSG_PEEK) != 0) {
        Last_Error = WSAEOPNOTSUPP;
        return SOCKET_ERROR;
    }
    peek = (flags & MSG_PEEK) != 0;
    if (buffer == NULL || length <= 0) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (Sockets[number].receive_shut) {
        Last_Error = WSAESHUTDOWN;
        return SOCKET_ERROR;
    }
    if (Sockets[number].is_datagram)
        return Receive_Datagram(number, buffer, length, flags, NULL, NULL);
    if (Sockets[number].nonblocking)
        return Receive_Without_Waiting(number, buffer, length, peek);

    Begin_Blocking();
    for (;;) {
        Run_Network();
        received = Connection_Receive(number, buffer, length, peek);
        if (received > 0 || Connection_Peer_Closed(number))
            break;
        if (Connection_State(number) == CONNECTION_RESET) {
            error = WSAECONNRESET;
            break;
        }
        if (Connection_State(number) != CONNECTION_ESTABLISHED) {
            error = WSAENOTCONN;
            break;
        }
        if (!Keep_Windows_Running()) {
            error = WSAEINTR;
            break;
        }
    }
    End_Blocking();

    if (error != 0) {
        Last_Error = error;
        return SOCKET_ERROR;
    }
    Debug_Count(DEBUG_BYTES_RECEIVED, received);
    return received;
}

/* Swap the two bytes of a number into network order */
u_short __loadds PASCAL FAR htons(u_short host_value)
{
    return (u_short)((host_value << 8) | (host_value >> 8));
}

void __loadds PASCAL FAR WSASetLastError(int error)
{
    Last_Error = error;
}

/* Swap all four bytes of a number */
static u_long Swap_Long(u_long value)
{
    return (value << 24) | ((value & 0x0000FF00UL) << 8) |
           ((value & 0x00FF0000UL) >> 8) | (value >> 24);
}

u_long __loadds PASCAL FAR htonl(u_long host_value)
{
    return Swap_Long(host_value);
}

u_long __loadds PASCAL FAR ntohl(u_long network_value)
{
    return Swap_Long(network_value);
}

u_short __loadds PASCAL FAR ntohs(u_short network_value)
{
    return (u_short)((network_value << 8) | (network_value >> 8));
}

unsigned long __loadds PASCAL FAR inet_addr(const char FAR *text)
{
    unsigned long address;

    if (text == NULL || !Lookup_Parse_Address(text, (BYTE FAR *)&address))
        return INADDR_NONE;
    return address;
}

char FAR * __loadds PASCAL FAR inet_ntoa(struct in_addr address)
{
    static char text[16];              /* "255.255.255.255" */
    BYTE FAR *bytes = (BYTE FAR *)&address;

    wsprintf(text, "%u.%u.%u.%u", bytes[0], bytes[1], bytes[2], bytes[3]);
    return text;
}

/*
 * Windows 3.1 has no host name of its own. We give the HostName setting from
 * WINSOCK.INI, or our IP address as text if there is none. gethostbyname
 * answers for either one with our address.
 */
int __loadds PASCAL FAR gethostname(char FAR *name, int name_length)
{
    struct in_addr our_address;
    char FAR *text;

    if (Startup_Count == 0) {
        Last_Error = WSANOTINITIALISED;
        return SOCKET_ERROR;
    }
    if (Network_Host_Name()[0] != '\0') {
        text = (char FAR *)Network_Host_Name();
    } else {
        Network_Get_Address((BYTE FAR *)&our_address);
        text = inet_ntoa(our_address);
    }
    if (name == NULL || name_length <= lstrlen(text)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    lstrcpy(name, text);
    return 0;
}

/* Shared by getsockname and getpeername */
static int Report_Address(SOCKET socket_handle, BOOL peer,
                          struct sockaddr FAR *name, int FAR *name_length)
{
    BYTE address[IP_ADDRESS_BYTES];
    WORD port;
    BOOL known;
    int number = Check_Socket(socket_handle);

    if (number < 0)
        return SOCKET_ERROR;
    if (name == NULL || name_length == NULL ||
        *name_length < sizeof(struct sockaddr_in)) {
        Last_Error = WSAEFAULT;
        return SOCKET_ERROR;
    }
    if (Sockets[number].is_datagram)
        known = Datagram_Get_Address(number, peer, address, &port);
    else
        known = Connection_Get_Address(number, peer, address, &port);
    if (!known) {
        Last_Error = peer ? WSAENOTCONN : WSAEINVAL;
        return SOCKET_ERROR;
    }
    Write_Socket_Address(name, name_length, address, port);
    return 0;
}

int __loadds PASCAL FAR getsockname(SOCKET socket_handle,
                                    struct sockaddr FAR *name,
                                    int FAR *name_length)
{
    return Report_Address(socket_handle, FALSE, name, name_length);
}

int __loadds PASCAL FAR getpeername(SOCKET socket_handle,
                                    struct sockaddr FAR *name,
                                    int FAR *name_length)
{
    return Report_Address(socket_handle, TRUE, name, name_length);
}

/* Behind the FD_ISSET macro: is this socket in the set? */
int __loadds PASCAL FAR __WSAFDIsSet(SOCKET socket_handle, fd_set FAR *set)
{
    unsigned int position;

    for (position = 0; position < set->fd_count; position++) {
        if (set->fd_array[position] == socket_handle)
            return 1;
    }
    return 0;
}

/* Not part of Winsock: numbers for the network monitor (see netstats.h) */
BOOL __loadds PASCAL FAR LwipGetStatistics(NETWORK_STATISTICS FAR *statistics)
{
    int number;

    if (Startup_Count == 0 || statistics == NULL)
        return FALSE;
    /* The monitor asks every second, which makes this a good moment */
    Reap_Dead_Tasks();
    Network_Get_Statistics(statistics);
    statistics->open_connections = 0;
    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        if (Sockets[number].is_open)
            statistics->open_connections++;
    }
    statistics->maximum_connections = MAXIMUM_CONNECTIONS;
    return TRUE;
}
