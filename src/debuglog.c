/* Optional logging; see debuglog.h */
#include <windows.h>
#include <string.h>
#include "debuglog.h"

#define SETTINGS_FILE_NAME  "WINSOCK.INI"
#define LOG_FILE_NAME       "WINSOCK.LOG"
#define PATH_SIZE           144
#define LINE_SIZE           400
#define PERIOD_MS           1000

static BOOL Logging;
static char Log_Path[PATH_SIZE];
static char Line[LINE_SIZE];
static unsigned long Counters[DEBUG_COUNTER_COUNT];
static DWORD Log_Start_Time;
static DWORD Period_Start_Time;

/* Add text to the end of the log. The file is closed again straight away, so
 * nothing is lost if Windows locks up later. */
static void Append(const char *text)
{
    HFILE file = _lopen(Log_Path, WRITE);

    if (file == HFILE_ERROR)
        return;
    _llseek(file, 0L, 2);               /* 2 means from the end */
    _lwrite(file, text, lstrlen(text));
    _lclose(file);
}

/* Seconds since the log started, as the whole part and tenths */
static void Format_Time(char *text, DWORD now)
{
    DWORD elapsed = now - Log_Start_Time;

    wsprintf(text, "%lu.%lu", elapsed / 1000, elapsed % 1000 / 100);
}

/* Write the totals since the last time, if anything happened, and reset */
static void Write_Totals(DWORD now)
{
    char time_text[16];

    Format_Time(time_text, now);
    wsprintf(Line, "%s (over %lu ms): select %lu (nothing %lu), "
             "recv %lu (nothing %lu, %lu bytes), "
             "send %lu (no room %lu, %lu bytes)\r\n",
             (LPSTR)time_text, now - Period_Start_Time,
             Counters[DEBUG_SELECT], Counters[DEBUG_SELECT_NOTHING],
             Counters[DEBUG_RECV], Counters[DEBUG_RECV_NOTHING],
             Counters[DEBUG_BYTES_RECEIVED], Counters[DEBUG_SEND],
             Counters[DEBUG_SEND_NOTHING], Counters[DEBUG_BYTES_SENT]);
    Append(Line);
    wsprintf(Line, "    ioctl %lu, isblocking %lu, FD_READ %lu, "
             "other events %lu, waits ended %lu (%lu ms), turns given %lu, "
             "timer ticks %lu, dropped: no buffer %lu, slots full %lu\r\n",
             Counters[DEBUG_IOCTL], Counters[DEBUG_IS_BLOCKING],
             Counters[DEBUG_READ_EVENTS], Counters[DEBUG_OTHER_EVENTS],
             Counters[DEBUG_WAITS], Counters[DEBUG_WAIT_MS],
             Counters[DEBUG_TURNS_GIVEN], Counters[DEBUG_TIMER_TICKS],
             Counters[DEBUG_DROPPED_NO_BUFFER],
             Counters[DEBUG_DROPPED_SLOTS_FULL]);
    Append(Line);
    memset(Counters, 0, sizeof(Counters));
    Period_Start_Time = now;
}

void Debug_Log_Start(HINSTANCE module)
{
    char settings_path[PATH_SIZE];
    char value[8];
    char *last_backslash;
    HFILE file;

    Logging = FALSE;
    if (GetModuleFileName(module, settings_path, PATH_SIZE) == 0)
        return;
    last_backslash = strrchr(settings_path, '\\');
    if (last_backslash == NULL ||
        (last_backslash - settings_path) + 1 + sizeof(SETTINGS_FILE_NAME)
            > PATH_SIZE)
        return;
    strcpy(last_backslash + 1, SETTINGS_FILE_NAME);
    GetPrivateProfileString("Debug", "Log", "no", value, sizeof(value),
                            settings_path);
    if (lstrcmpi(value, "yes") != 0)
        return;

    /* The log goes in the same folder; its name is the same length */
    lstrcpy(Log_Path, settings_path);
    strcpy(strrchr(Log_Path, '\\') + 1, LOG_FILE_NAME);
    file = _lcreat(Log_Path, 0);        /* empties any old log */
    if (file == HFILE_ERROR)
        return;
    _lclose(file);

    memset(Counters, 0, sizeof(Counters));
    Log_Start_Time = GetTickCount();
    Period_Start_Time = Log_Start_Time;
    Logging = TRUE;
    Debug_Note("network starting");
}

void Debug_Log_Stop(void)
{
    if (!Logging)
        return;
    Write_Totals(GetTickCount());
    Debug_Note("network stopped");
    Logging = FALSE;
}

void Debug_Count(int counter, unsigned long amount)
{
    DWORD now;

    if (!Logging)
        return;
    now = GetTickCount();
    if (now - Period_Start_Time >= PERIOD_MS)
        Write_Totals(now);
    Counters[counter] += amount;
}

void Debug_Note(const char *text)
{
    char time_text[16];

    if (!Logging)
        return;
    Format_Time(time_text, GetTickCount());
    wsprintf(Line, "%s: %s\r\n", (LPSTR)time_text, (LPSTR)text);
    Append(Line);
}
