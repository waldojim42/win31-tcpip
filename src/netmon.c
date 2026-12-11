/*
 * NETMON - the network monitor. It starts with Windows and keeps the network
 * running for as long as it is open, which also means the shared parts of
 * WINSOCK.DLL belong to a program that stays around. Closing it lets go.
 *
 * Windows starts it as an icon; the icon's label shows the download speed.
 * The Settings button edits WINSOCK.INI, and About shows who made this and
 * the licenses. If the network cannot be started the
 * monitor stays open, saying so, so that the settings can be fixed.
 */
#include <windows.h>
#include <winsock.h>
#include <string.h>
#include "netstats.h"
#include "netmonrc.h"
#include "settingsdlg.h"
#include "about.h"

#define WINSOCK_VERSION_1_1  0x0101
#define WINDOW_CLASS_NAME    "LwipNetworkMonitor"
#define WINDOW_TITLE         "Network Monitor"
#define UPDATE_TIMER_ID      1
#define UPDATE_MS            1000
#define LINE_COUNT           11
#define LINE_WIDTH           36      /* characters */
#define BUTTON_WIDTH         14      /* characters */
#define BUTTON_GAP           2       /* characters between the buttons */
#define BYTES_PER_KB         1024UL
#define BYTES_PER_MB         1048576UL

static GET_STATISTICS_FUNCTION Get_Statistics;
static char Lines[LINE_COUNT][LINE_WIDTH + 1];
static char Icon_Label[32];
static DWORD Previous_Received, Previous_Sent, Previous_Time;
static unsigned long Receive_Rate, Send_Rate;      /* KB per second */
static BOOL Network_Is_Started;
static HINSTANCE Program_Instance;

/* Let go of the network, whether we are being closed or Windows is exiting */
static void Stop_Network(void)
{
    if (Network_Is_Started) {
        Network_Is_Started = FALSE;
        WSACleanup();
    }
}

static void Format_Address(char *text, const BYTE *address)
{
    wsprintf(text, "%u.%u.%u.%u", address[0], address[1], address[2],
             address[3]);
}

/* "118 KB", or "4.2 MB" once it is a megabyte or more */
static void Format_Total(char *text, DWORD bytes)
{
    if (bytes < BYTES_PER_MB)
        wsprintf(text, "%lu KB", bytes / BYTES_PER_KB);
    else
        wsprintf(text, "%lu.%lu MB", bytes / BYTES_PER_MB,
                 bytes % BYTES_PER_MB * 10 / BYTES_PER_MB);
}

/* Set one line of the display, padded so it covers what was there before */
static void Set_Line(int line_number, const char *label, const char *value)
{
    wsprintf(Lines[line_number], "%-18s%-18s", (LPSTR)label, (LPSTR)value);
}

/* Show a new title, which doubles as the label under the icon */
static void Set_Title(HWND window, const char *icon_label)
{
    char label[32];

    lstrcpy(label, IsIconic(window) ? icon_label : WINDOW_TITLE);
    if (lstrcmp(label, Icon_Label) != 0) {      /* avoid needless flicker */
        lstrcpy(Icon_Label, label);
        SetWindowText(window, label);
    }
    if (!IsIconic(window))
        InvalidateRect(window, NULL, FALSE);
}

/* Fetch the latest numbers and rebuild the text */
static void Update(HWND window)
{
    NETWORK_STATISTICS statistics;
    DWORD now = GetTickCount();
    DWORD elapsed_ms = now - Previous_Time;
    char text[32];
    char label[32];

    if (!Network_Is_Started) {
        Set_Line(0, "Status:", "Not connected");
        Set_Title(window, "Not connected");
        return;
    }
    if (!Get_Statistics(&statistics))
        return;

    if (elapsed_ms > 0) {
        Receive_Rate = (statistics.bytes_received - Previous_Received)
                       / BYTES_PER_KB * 1000UL / elapsed_ms;
        Send_Rate = (statistics.bytes_sent - Previous_Sent)
                    / BYTES_PER_KB * 1000UL / elapsed_ms;
    }
    Previous_Received = statistics.bytes_received;
    Previous_Sent = statistics.bytes_sent;
    Previous_Time = now;

    if (!statistics.has_address)
        Set_Line(0, "Status:", "Waiting for DHCP");
    else
        Set_Line(0, "Status:", statistics.using_dhcp ? "Connected (DHCP)"
                                                     : "Connected (manual)");
    Format_Address(text, statistics.ip_address);
    Set_Line(1, "IP address:", text);
    Format_Address(text, statistics.gateway);
    Set_Line(2, "Gateway:", text);
    Format_Address(text, statistics.dns_server);
    Set_Line(3, "DNS server:", text);
    wsprintf(text, "0x%02X",
             (unsigned int)statistics.packet_driver_interrupt);
    Set_Line(4, "Packet driver:", text);
    Set_Line(5, "", "");
    wsprintf(text, "%lu KB/s", Receive_Rate);
    Set_Line(6, "Receiving:", text);
    wsprintf(text, "%lu KB/s", Send_Rate);
    Set_Line(7, "Sending:", text);
    Format_Total(text, statistics.bytes_received);
    Set_Line(8, "Total received:", text);
    Format_Total(text, statistics.bytes_sent);
    Set_Line(9, "Total sent:", text);
    wsprintf(text, "%d of %d", statistics.open_connections,
             statistics.maximum_connections);
    Set_Line(10, "Open connections:", text);

    wsprintf(label, "%lu KB/s", Receive_Rate);
    Set_Title(window, label);
}

static void Paint(HWND window)
{
    PAINTSTRUCT paint;
    TEXTMETRIC metrics;
    HDC context = BeginPaint(window, &paint);
    int line_number;

    /* A fixed-width font keeps the columns lined up */
    SelectObject(context, GetStockObject(SYSTEM_FIXED_FONT));
    GetTextMetrics(context, &metrics);
    for (line_number = 0; line_number < LINE_COUNT; line_number++) {
        TextOut(context, metrics.tmAveCharWidth,
                metrics.tmHeight / 2 + line_number * metrics.tmHeight,
                Lines[line_number], lstrlen(Lines[line_number]));
    }
    EndPaint(window, &paint);
}

LRESULT __export __loadds FAR PASCAL Window_Proc(HWND window, UINT message,
                                                 WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_COMMAND:
        if (wparam == ID_SETTINGS_BUTTON)
            Edit_Settings(Program_Instance, window);
        else if (wparam == ID_ABOUT_BUTTON)
            Show_About(Program_Instance, window);
        return 0;
    case WM_TIMER:
        Update(window);
        return 0;
    case WM_PAINT:
        if (IsIconic(window))
            break;              /* Windows draws the icon */
        Paint(window);
        return 0;
    case WM_ENDSESSION:         /* Windows is closing: no WM_DESTROY comes */
        if (wparam)
            Stop_Network();
        return 0;
    case WM_DESTROY:
        KillTimer(window, UPDATE_TIMER_ID);
        Stop_Network();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(window, message, wparam, lparam);
}

/* Put one button below the text, "column" characters from the left */
static void Create_Button(HWND window, HINSTANCE instance, const char *label,
                          int id, int column, const TEXTMETRIC *metrics)
{
    CreateWindow("button", label, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                 column * metrics->tmAveCharWidth,
                 (LINE_COUNT + 1) * metrics->tmHeight,
                 BUTTON_WIDTH * metrics->tmAveCharWidth,
                 metrics->tmHeight * 3 / 2,
                 window, (HMENU)id, instance, NULL);
}

/* Create a window just big enough for the text and the buttons under it */
static HWND Create_Monitor_Window(HINSTANCE instance)
{
    WNDCLASS window_class;
    TEXTMETRIC metrics;
    RECT area;
    HDC screen;
    HWND window;
    int first_column;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = (WNDPROC)Window_Proc;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    window_class.hCursor = LoadCursor(NULL, IDC_ARROW);
    window_class.hbrBackground = GetStockObject(WHITE_BRUSH);
    window_class.lpszClassName = WINDOW_CLASS_NAME;
    if (!RegisterClass(&window_class))
        return NULL;

    screen = GetDC(NULL);
    SelectObject(screen, GetStockObject(SYSTEM_FIXED_FONT));
    GetTextMetrics(screen, &metrics);
    ReleaseDC(NULL, screen);
    area.left = 0;
    area.top = 0;
    area.right = (LINE_WIDTH + 2) * metrics.tmAveCharWidth;
    /* One blank line around the text, then room for the buttons */
    area.bottom = (LINE_COUNT + 3) * metrics.tmHeight;
    AdjustWindowRect(&area, style, FALSE);

    window = CreateWindow(WINDOW_CLASS_NAME, WINDOW_TITLE, style,
                          CW_USEDEFAULT, CW_USEDEFAULT,
                          area.right - area.left, area.bottom - area.top,
                          NULL, NULL, instance, NULL);
    if (window != NULL) {
        /* The pair is centered below the last line of text */
        first_column = (LINE_WIDTH + 2 - 2 * BUTTON_WIDTH - BUTTON_GAP) / 2;
        Create_Button(window, instance, "Settings...", ID_SETTINGS_BUTTON,
                      first_column, &metrics);
        Create_Button(window, instance, "About...", ID_ABOUT_BUTTON,
                      first_column + BUTTON_WIDTH + BUTTON_GAP, &metrics);
    }
    return window;
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    WSADATA winsock_data;
    HWND window;
    MSG message;

    /* If we are already running, just show that one */
    window = FindWindow(WINDOW_CLASS_NAME, NULL);
    if (window != NULL) {
        ShowWindow(window, SW_RESTORE);
        return 0;
    }

    Get_Statistics = (GET_STATISTICS_FUNCTION)GetProcAddress(
        GetModuleHandle("WINSOCK"), MAKEINTRESOURCE(STATISTICS_ORDINAL));
    if (Get_Statistics == NULL) {
        MessageBox(NULL, "This monitor only works with our WINSOCK.DLL, and "
                   "a different one is loaded.", WINDOW_TITLE,
                   MB_OK | MB_ICONSTOP);
        return 1;
    }

    /*
     * If this fails, WINSOCK.DLL has already told the user why. We carry on,
     * so the Settings button is there to put it right.
     */
    Network_Is_Started =
        WSAStartup(WINSOCK_VERSION_1_1, &winsock_data) == 0;

    Program_Instance = Instance;
    window = Create_Monitor_Window(Instance);
    if (window == NULL || !SetTimer(window, UPDATE_TIMER_ID, UPDATE_MS, NULL)) {
        Stop_Network();
        return 1;
    }
    Previous_Time = GetTickCount();
    ShowWindow(window, Show_Command);   /* an icon when Windows starts us */
    Update(window);

    while (GetMessage(&message, NULL, 0, 0)) {
        TranslateMessage(&message);
        DispatchMessage(&message);
    }
    return 0;
}
