/*
 * SETUP - install our TCP/IP into Windows 3.1. Run it from the disk holding
 * the files. It copies them into the Windows SYSTEM folder, adds the network
 * monitor to the load= line of WIN.INI so it starts with Windows, and gives
 * it an icon in Program Manager so it can be opened again.
 */
#include <windows.h>
#include <ddeml.h>
#include <string.h>
#include "about.h"
#include "aboutrc.h"

#define TITLE         "TCP/IP Setup"
#define PATH_SIZE     144
#define MESSAGE_SIZE  400
#define LOAD_SIZE     512           /* the load= line of WIN.INI */
#define COPY_SIZE     4096
#define COMMAND_SIZE  200
#define DDE_TIMEOUT_MS  10000

#define GROUP_NAME    "Network"             /* in Program Manager */
#define ICON_NAME     "Network Monitor"

#define DLL_NAME       "WINSOCK.DLL"
#define MONITOR_NAME   "NETMON.EXE"
#define SETTINGS_NAME  "WINSOCK.INI"
#define SAVED_DLL_NAME "WINSOCK.OLD"

static char Source_Folder[PATH_SIZE];      /* where SETUP.EXE is */
static char System_Folder[PATH_SIZE];
static char Windows_Folder[PATH_SIZE];
static char Copy_Buffer[COPY_SIZE];
static HINSTANCE Program_Instance;

static void Tell_User(const char *message)
{
    MessageBox(NULL, message, TITLE, MB_OK | MB_ICONINFORMATION);
}

static void Report_Problem(const char *message)
{
    MessageBox(NULL, message, TITLE, MB_OK | MB_ICONSTOP);
}

static BOOL Ask_User(const char *question)
{
    return MessageBox(NULL, question, TITLE, MB_YESNO | MB_ICONQUESTION)
           == IDYES;
}

/* Join a folder and a file name, adding a backslash if one is needed */
static void Make_Path(char *path, const char *folder, const char *file_name)
{
    int length;

    lstrcpy(path, folder);
    length = lstrlen(path);
    if (length > 0 && path[length - 1] != '\\')
        lstrcat(path, "\\");
    lstrcat(path, file_name);
}

static BOOL File_Exists(const char *folder, const char *file_name)
{
    char path[PATH_SIZE];
    OFSTRUCT file_information;

    Make_Path(path, folder, file_name);
    return OpenFile(path, &file_information, OF_EXIST) != HFILE_ERROR;
}

static BOOL Copy_File_Contents(HFILE source, HFILE target)
{
    UINT count;

    while ((count = _lread(source, Copy_Buffer, COPY_SIZE)) > 0) {
        if (count == (UINT)HFILE_ERROR ||
            _lwrite(target, Copy_Buffer, count) != count)
            return FALSE;       /* read error, or the disk is full */
    }
    return TRUE;
}

/* Copy a file, telling the user if it does not work */
static BOOL Copy_One_File(const char *from_folder, const char *from_name,
                          const char *to_folder, const char *to_name)
{
    char from_path[PATH_SIZE];
    char to_path[PATH_SIZE];
    char message[MESSAGE_SIZE];
    HFILE source, target;
    BOOL copied = FALSE;

    Make_Path(from_path, from_folder, from_name);
    Make_Path(to_path, to_folder, to_name);
    source = _lopen(from_path, READ);
    if (source != HFILE_ERROR) {
        target = _lcreat(to_path, 0);
        if (target != HFILE_ERROR) {
            copied = Copy_File_Contents(source, target);
            if (_lclose(target) == HFILE_ERROR)
                copied = FALSE;
        }
        _lclose(source);
    }
    if (!copied) {
        wsprintf(message, "Could not copy\n%s\nto\n%s", (LPSTR)from_path,
                 (LPSTR)to_path);
        Report_Problem(message);
    }
    return copied;
}

/* Make sure everything we need is there before changing anything */
static BOOL Check_Before_Installing(void)
{
    char message[MESSAGE_SIZE];

    if (!File_Exists(Source_Folder, DLL_NAME) ||
        !File_Exists(Source_Folder, MONITOR_NAME) ||
        !File_Exists(Source_Folder, SETTINGS_NAME)) {
        Report_Problem(DLL_NAME ", " MONITOR_NAME " and " SETTINGS_NAME
                       " must be in the same folder as SETUP.");
        return FALSE;
    }
    /* A DLL that is in use cannot safely be replaced */
    if (GetModuleHandle("WINSOCK") != NULL) {
        Report_Problem("The network is in use.\n\nClose all network programs, "
                       "including the Network Monitor and Trumpet, then run "
                       "SETUP again.");
        return FALSE;
    }
    /* Windows looks in its own folder before SYSTEM */
    if (File_Exists(Windows_Folder, DLL_NAME)) {
        wsprintf(message, "There is a " DLL_NAME " in %s, which Windows would "
                 "use instead of ours.\n\nRename or move it, then run SETUP "
                 "again.", (LPSTR)Windows_Folder);
        Report_Problem(message);
        return FALSE;
    }
    return TRUE;
}

/*
 * If there is already a WINSOCK.DLL, ask before replacing it, and keep the
 * first one we ever replace as WINSOCK.OLD.
 */
static BOOL Deal_With_Existing_Dll(void)
{
    char message[MESSAGE_SIZE];

    if (!File_Exists(System_Folder, DLL_NAME))
        return TRUE;
    if (File_Exists(System_Folder, SAVED_DLL_NAME)) {
        wsprintf(message, "%s already has a " DLL_NAME ". Replace it?\n\n"
                 "The saved copy, " SAVED_DLL_NAME ", will be left as it is.",
                 (LPSTR)System_Folder);
        return Ask_User(message);
    }
    wsprintf(message, "%s already has a " DLL_NAME ". Replace it?\n\n"
             "It will be saved as " SAVED_DLL_NAME ".", (LPSTR)System_Folder);
    return Ask_User(message) &&
           Copy_One_File(System_Folder, DLL_NAME,
                         System_Folder, SAVED_DLL_NAME);
}

/* Add the monitor to load= in WIN.INI, keeping whatever is already there */
static BOOL Start_Monitor_With_Windows(void)
{
    static char load_line[LOAD_SIZE];
    static char upper_case_line[LOAD_SIZE];
    char monitor_path[PATH_SIZE];
    int length;

    length = GetProfileString("windows", "load", "", load_line, LOAD_SIZE);
    lstrcpy(upper_case_line, load_line);
    AnsiUpper(upper_case_line);
    if (strstr(upper_case_line, MONITOR_NAME) != NULL)
        return TRUE;                    /* already there */

    Make_Path(monitor_path, System_Folder, MONITOR_NAME);
    if (length + 1 + lstrlen(monitor_path) >= LOAD_SIZE - 1)
        return FALSE;                   /* no room without cutting it off */
    if (length > 0)
        lstrcat(load_line, " ");
    lstrcat(load_line, monitor_path);
    return WriteProfileString("windows", "load", load_line);
}

/* We only send commands, so there is nothing to answer */
HDDEDATA __export __loadds FAR PASCAL Dde_Callback(
    UINT type, UINT format, HCONV conversation, HSZ first, HSZ second,
    HDDEDATA data, DWORD first_number, DWORD second_number)
{
    return NULL;
}

/* Send one command to Program Manager */
static BOOL Tell_Program_Manager(DWORD dde, HCONV conversation,
                                 const char *command)
{
    DWORD result;

    return DdeClientTransaction((void FAR *)command, lstrlen(command) + 1,
                                conversation, 0, 0, XTYP_EXECUTE,
                                DDE_TIMEOUT_MS, &result) != 0;
}

/* Put the monitor's icon in our program group, making the group if needed */
static BOOL Add_Monitor_Icon(void)
{
    char monitor_path[PATH_SIZE];
    char command[COMMAND_SIZE];
    DWORD dde = 0;
    HSZ program_manager;
    HCONV conversation;
    BOOL added = FALSE;

    if (DdeInitialize(&dde, (PFNCALLBACK)Dde_Callback, APPCMD_CLIENTONLY, 0)
            != DMLERR_NO_ERROR)
        return FALSE;
    program_manager = DdeCreateStringHandle(dde, "PROGMAN", CP_WINANSI);
    conversation = DdeConnect(dde, program_manager, program_manager, NULL);
    if (conversation != 0) {
        /* This opens the group if it already exists */
        if (Tell_Program_Manager(dde, conversation,
                                 "[CreateGroup(" GROUP_NAME ")]")) {
            /* Remove any earlier icon, so there is never a second one */
            Tell_Program_Manager(dde, conversation,
                                 "[DeleteItem(" ICON_NAME ")]");
            Make_Path(monitor_path, System_Folder, MONITOR_NAME);
            wsprintf(command, "[AddItem(%s," ICON_NAME ")]",
                     (LPSTR)monitor_path);
            added = Tell_Program_Manager(dde, conversation, command);
        }
        DdeDisconnect(conversation);
    }
    DdeFreeStringHandle(dde, program_manager);
    DdeUninitialize(dde);
    return added;
}

BOOL __export __loadds FAR PASCAL Welcome_Dialog_Proc(HWND dialog,
                                                      UINT message,
                                                      WPARAM wparam,
                                                      LPARAM lparam)
{
    if (message == WM_INITDIALOG) {
        SetDlgItemText(dialog, ID_INSTALL_FOLDER, System_Folder);
        return TRUE;
    }
    if (message != WM_COMMAND)
        return FALSE;
    if (wparam == ID_LICENSE_DETAILS) {
        Show_License(Program_Instance, dialog);
        return TRUE;
    }
    if (wparam == IDOK || wparam == IDCANCEL) {
        EndDialog(dialog, wparam == IDOK);     /* TRUE means carry on */
        return TRUE;
    }
    return FALSE;
}

static void Install(void)
{
    BOOL keep_settings;
    char message[MESSAGE_SIZE];

    if (!Check_Before_Installing())
        return;
    if (DialogBox(Program_Instance, "WELCOME", NULL,
                  (DLGPROC)Welcome_Dialog_Proc) != TRUE ||
        !Deal_With_Existing_Dll())
        return;

    if (!Copy_One_File(Source_Folder, DLL_NAME, System_Folder, DLL_NAME) ||
        !Copy_One_File(Source_Folder, MONITOR_NAME,
                       System_Folder, MONITOR_NAME))
        return;

    /* Never overwrite settings the user may have changed */
    keep_settings = File_Exists(System_Folder, SETTINGS_NAME);
    if (!keep_settings &&
        !Copy_One_File(Source_Folder, SETTINGS_NAME,
                       System_Folder, SETTINGS_NAME))
        return;

    if (!Start_Monitor_With_Windows()) {
        Report_Problem("The files were copied, but WIN.INI could not be "
                       "changed.\n\nAdd " MONITOR_NAME " to its load= line "
                       "by hand.");
        return;
    }
    if (!Add_Monitor_Icon())
        Report_Problem("Could not make an icon in Program Manager. To open "
                       "the monitor, run " MONITOR_NAME " from the SYSTEM "
                       "folder.");
    wsprintf(message, "TCP/IP is installed.%s\n\nRestart Windows to start "
             "the network.",
             (LPSTR)(keep_settings
                     ? "\n\nYour existing " SETTINGS_NAME " was kept." : ""));
    Tell_User(message);
}

int PASCAL WinMain(HINSTANCE Instance, HINSTANCE Previous_Instance,
                   LPSTR Command_Line, int Show_Command)
{
    char *last_backslash;

    Program_Instance = Instance;
    GetModuleFileName(Instance, Source_Folder, PATH_SIZE);
    last_backslash = strrchr(Source_Folder, '\\');
    if (last_backslash != NULL)
        last_backslash[1] = '\0';
    GetSystemDirectory(System_Folder, PATH_SIZE);
    GetWindowsDirectory(Windows_Folder, PATH_SIZE);

    Install();
    return 0;
}
