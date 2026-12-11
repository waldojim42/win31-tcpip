/*
 * Things that belong to one program (Windows calls them tasks): how many
 * times it has called WSAStartup, its blocking hook, whether it is waiting in
 * a call, and the sockets it must not leave behind.
 */
#include "winsock_internal.h"
#include "debuglog.h"

#define MAXIMUM_TASKS  16

typedef BOOL (FAR PASCAL *BLOCKING_HOOK)(void);

typedef struct {
    HTASK task;                 /* 0 if this record is free */
    int startup_count;          /* its WSAStartup calls not yet undone */
    FARPROC blocking_hook;      /* NULL to use ours */
    BOOL is_blocking;           /* it is waiting inside one of our calls */
    BOOL cancel_requested;      /* from WSACancelBlockingCall */
    BOOL quit_seen;             /* WM_QUIT arrived while waiting */
    DWORD wait_start_time;      /* when that wait began, for the log */
} TASK_RECORD;

static TASK_RECORD Tasks[MAXIMUM_TASKS];
/* WM_QUIT during WSAStartup, before the program has a record */
static BOOL Quit_While_Starting;

static TASK_RECORD *Find_Task(HTASK task)
{
    int index;

    for (index = 0; index < MAXIMUM_TASKS; index++) {
        if (Tasks[index].task == task)
            return &Tasks[index];
    }
    return NULL;
}

/* Count a WSAStartup by the current program. FALSE if there is no room. */
BOOL Register_Task(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());

    if (record == NULL) {
        record = Find_Task(0);          /* a free one */
        if (record == NULL)
            return FALSE;
        record->task = GetCurrentTask();
        record->startup_count = 0;
        record->blocking_hook = NULL;
        record->is_blocking = FALSE;
        record->cancel_requested = FALSE;
        record->quit_seen = FALSE;
    }
    record->startup_count++;
    return TRUE;
}

/* Close whatever a program left open */
static void Release_Resources(HTASK task)
{
    int number;

    Cancel_Async_Lookups(task);
    for (number = 0; number < MAXIMUM_CONNECTIONS; number++) {
        if (Sockets[number].is_open && Sockets[number].owner == task)
            Close_One_Socket(number);
    }
}

/*
 * Count a WSACleanup by the current program; its last one closes its sockets.
 * FALSE if this program never called WSAStartup.
 */
BOOL Unregister_Task(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());

    if (record == NULL)
        return FALSE;
    if (--record->startup_count == 0) {
        Release_Resources(record->task);
        record->task = 0;
    }
    return TRUE;
}

/*
 * Clean up after programs that ended without calling WSACleanup. Returns TRUE
 * if there were any.
 */
BOOL Reap_Dead_Tasks(void)
{
    BOOL found = FALSE;
    int index;

    for (index = 0; index < MAXIMUM_TASKS; index++) {
        if (Tasks[index].task != 0 && !IsTask(Tasks[index].task)) {
            Release_Resources(Tasks[index].task);
            Startup_Count -= Tasks[index].startup_count;
            Tasks[index].task = 0;
            found = TRUE;
        }
    }
    return found;
}

/*
 * Whether the current program is waiting inside one of our calls. Each program
 * has its own answer: one waiting must not stop the others using the network.
 */
BOOL Is_Blocking(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());

    return record != NULL && record->is_blocking;
}

void Begin_Blocking(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());

    if (record == NULL)
        return;
    record->is_blocking = TRUE;
    record->wait_start_time = GetTickCount();
}

void End_Blocking(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());

    if (record == NULL)
        return;
    record->is_blocking = FALSE;
    Debug_Count(DEBUG_WAITS, 1);
    Debug_Count(DEBUG_WAIT_MS, GetTickCount() - record->wait_start_time);
}

/* Handle one waiting message. Returns TRUE if there was one. */
BOOL __loadds PASCAL FAR Default_Blocking_Hook(void)
{
    MSG message;
    TASK_RECORD *record;

    if (!PeekMessage(&message, NULL, 0, 0, PM_REMOVE))
        return FALSE;
    if (message.message == WM_QUIT) {
        /* Put it back for the program's own message loop to find */
        PostQuitMessage(message.wParam);
        record = Find_Task(GetCurrentTask());
        if (record != NULL)
            record->quit_seen = TRUE;
        else
            Quit_While_Starting = TRUE;
        return FALSE;
    }
    TranslateMessage(&message);
    DispatchMessage(&message);
    return TRUE;
}

/*
 * Windows 3.1 only switches between programs when the running one asks for
 * messages, so while we wait we must keep handling them, using the program's
 * own blocking hook if it set one. Returns FALSE if the wait should end
 * because the call was cancelled or the program told to quit.
 */
BOOL Keep_Windows_Running(void)
{
    TASK_RECORD *record = Find_Task(GetCurrentTask());
    BLOCKING_HOOK hook = Default_Blocking_Hook;
    BOOL stop;

    if (record != NULL && record->blocking_hook != NULL)
        hook = (BLOCKING_HOOK)record->blocking_hook;
    Debug_Count(DEBUG_TURNS_GIVEN, 1);
    while (hook() && !(record != NULL && record->cancel_requested))
        ;
    if (record != NULL) {
        stop = record->cancel_requested || record->quit_seen;
        record->cancel_requested = FALSE;
        record->quit_seen = FALSE;
    } else {
        stop = Quit_While_Starting;
        Quit_While_Starting = FALSE;
    }
    return !stop;
}

FARPROC __loadds PASCAL FAR WSASetBlockingHook(FARPROC new_hook)
{
    TASK_RECORD *record;
    FARPROC previous;

    if (!Check_Can_Call())
        return NULL;
    record = Find_Task(GetCurrentTask());
    if (record == NULL) {
        Last_Error = WSANOTINITIALISED;
        return NULL;
    }
    previous = record->blocking_hook != NULL
                   ? record->blocking_hook : (FARPROC)Default_Blocking_Hook;
    record->blocking_hook = new_hook;
    Debug_Note("a program set its own blocking hook");
    return previous;
}

int __loadds PASCAL FAR WSAUnhookBlockingHook(void)
{
    TASK_RECORD *record;

    if (!Check_Can_Call())
        return SOCKET_ERROR;
    record = Find_Task(GetCurrentTask());
    if (record == NULL) {
        Last_Error = WSANOTINITIALISED;
        return SOCKET_ERROR;
    }
    record->blocking_hook = NULL;
    return 0;
}

int __loadds PASCAL FAR WSACancelBlockingCall(void)
{
    if (!Is_Blocking()) {
        Last_Error = WSAEINVAL;
        return SOCKET_ERROR;
    }
    Find_Task(GetCurrentTask())->cancel_requested = TRUE;
    Debug_Note("a program cancelled a blocking call");
    return 0;
}

BOOL __loadds PASCAL FAR WSAIsBlocking(void)
{
    Debug_Count(DEBUG_IS_BLOCKING, 1);
    return Is_Blocking();
}
