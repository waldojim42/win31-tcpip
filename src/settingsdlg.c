/*
 * The network monitor's settings window. It reads and writes the WINSOCK.INI
 * beside the loaded WINSOCK.DLL, and only saves values the DLL will accept
 * (the rules match settings.c).
 */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "netmonrc.h"
#include "settingsdlg.h"
#include "pktdrv.h"

#define TITLE              "Network Settings"
#define SETTINGS_FILE_NAME "WINSOCK.INI"
#define PATH_SIZE          144
#define VALUE_SIZE         32
#define HOST_NAME_SIZE     64       /* up to 63 characters */
#define MESSAGE_SIZE       300
#define ADDRESS_COUNT      4

/* The four typed addresses: their boxes, labels and names in the file */
static const int Address_Boxes[ADDRESS_COUNT] =
    { ID_IP_ADDRESS, ID_SUBNET_MASK, ID_GATEWAY, ID_DNS_SERVER };
static const int Address_Labels[ADDRESS_COUNT] =
    { ID_IP_LABEL, ID_MASK_LABEL, ID_GATEWAY_LABEL, ID_DNS_LABEL };
static const char *Address_Names[ADDRESS_COUNT] =
    { "IPAddress", "SubnetMask", "Gateway", "DNSServer" };

static char Settings_Path[PATH_SIZE];

/* The settings file lives in the same folder as the DLL */
static BOOL Find_Settings_File(void)
{
    HMODULE winsock = GetModuleHandle("WINSOCK");
    char *last_backslash;

    if (winsock == NULL ||
        GetModuleFileName((HINSTANCE)winsock, Settings_Path, PATH_SIZE) == 0)
        return FALSE;
    last_backslash = strrchr(Settings_Path, '\\');
    if (last_backslash == NULL ||
        (last_backslash - Settings_Path) + 1 + sizeof(SETTINGS_FILE_NAME)
            > PATH_SIZE)
        return FALSE;
    strcpy(last_backslash + 1, SETTINGS_FILE_NAME);
    return TRUE;
}

/* Put one value from the file into a box */
static void Load_Box(HWND dialog, int box, const char *section,
                     const char *name)
{
    char value[HOST_NAME_SIZE];

    GetPrivateProfileString(section, name, "", value, sizeof(value),
                            Settings_Path);
    SetDlgItemText(dialog, box, value);
}

/* The typed addresses are grayed out while DHCP is chosen */
static void Enable_Address_Boxes(HWND dialog)
{
    BOOL typed = IsDlgButtonChecked(dialog, ID_USE_TYPED) != 0;
    int index;

    for (index = 0; index < ADDRESS_COUNT; index++) {
        EnableWindow(GetDlgItem(dialog, Address_Boxes[index]), typed);
        EnableWindow(GetDlgItem(dialog, Address_Labels[index]), typed);
    }
}

/* The interrupt box is only used when not searching for the driver */
static void Enable_Interrupt_Box(HWND dialog)
{
    EnableWindow(GetDlgItem(dialog, ID_INTERRUPT),
                 IsDlgButtonChecked(dialog, ID_USE_INTERRUPT) != 0);
}

/* "auto" selects searching; anything else goes in the interrupt box */
static void Load_Interrupt(HWND dialog)
{
    char value[VALUE_SIZE];
    BOOL automatic;

    GetPrivateProfileString("PacketDriver", "Interrupt", "", value,
                            sizeof(value), Settings_Path);
    automatic = lstrcmpi(value, "auto") == 0;
    CheckRadioButton(dialog, ID_FIND_DRIVER, ID_USE_INTERRUPT,
                     automatic ? ID_FIND_DRIVER : ID_USE_INTERRUPT);
    SetDlgItemText(dialog, ID_INTERRUPT, automatic ? "" : value);
    Enable_Interrupt_Box(dialog);
}

static void Load_Settings(HWND dialog)
{
    char value[VALUE_SIZE];
    int index;

    GetPrivateProfileString("Network", "UseDHCP", "", value, sizeof(value),
                            Settings_Path);
    CheckRadioButton(dialog, ID_USE_DHCP, ID_USE_TYPED,
                     lstrcmpi(value, "yes") == 0 ? ID_USE_DHCP
                                                 : ID_USE_TYPED);
    for (index = 0; index < ADDRESS_COUNT; index++)
        Load_Box(dialog, Address_Boxes[index], "Network",
                 Address_Names[index]);
    Load_Box(dialog, ID_HOST_NAME, "Network", "HostName");
    Load_Interrupt(dialog);

    SendDlgItemMessage(dialog, ID_HOST_NAME, EM_LIMITTEXT,
                       HOST_NAME_SIZE - 1, 0);
    for (index = 0; index < ADDRESS_COUNT; index++)
        SendDlgItemMessage(dialog, Address_Boxes[index], EM_LIMITTEXT,
                           VALUE_SIZE - 1, 0);
    SendDlgItemMessage(dialog, ID_INTERRUPT, EM_LIMITTEXT, VALUE_SIZE - 1, 0);
    Enable_Address_Boxes(dialog);
}

/* Exactly four numbers from 0 to 255, separated by dots */
static BOOL Is_Valid_Address(const char *text)
{
    unsigned int number;
    int part_number;
    int digit_count;

    for (part_number = 0; part_number < 4; part_number++) {
        number = 0;
        for (digit_count = 0; *text >= '0' && *text <= '9'; digit_count++) {
            if (digit_count == 3)
                return FALSE;
            number = number * 10 + (*text++ - '0');
        }
        if (digit_count == 0 || number > 255)
            return FALSE;
        if (part_number < 3 && *text++ != '.')
            return FALSE;
    }
    return *text == '\0';
}

/* Hexadecimal (0x60) or decimal (96), within the allowed range */
static BOOL Is_Valid_Interrupt(const char *text)
{
    char *end_of_number;
    unsigned long number = strtoul(text, &end_of_number, 0);

    return text[0] != '\0' && *end_of_number == '\0' &&
           number >= LOWEST_DRIVER_INTERRUPT &&
           number <= HIGHEST_DRIVER_INTERRUPT;
}

/* Tell the user what is wrong and put the cursor there */
static void Complain(HWND dialog, int box, const char *message)
{
    MessageBox(dialog, message, TITLE, MB_OK | MB_ICONEXCLAMATION);
    SetFocus(GetDlgItem(dialog, box));
}

/* Check every value that is going to be used. FALSE if one is wrong. */
static BOOL Check_Settings(HWND dialog)
{
    char value[VALUE_SIZE];
    char message[MESSAGE_SIZE];
    int index;

    if (IsDlgButtonChecked(dialog, ID_USE_TYPED)) {
        for (index = 0; index < ADDRESS_COUNT; index++) {
            GetDlgItemText(dialog, Address_Boxes[index], value, sizeof(value));
            if (!Is_Valid_Address(value)) {
                wsprintf(message, "%s must be an address such as "
                         "192.168.1.10.", (LPSTR)Address_Names[index]);
                Complain(dialog, Address_Boxes[index], message);
                return FALSE;
            }
        }
    }
    if (IsDlgButtonChecked(dialog, ID_USE_INTERRUPT)) {
        GetDlgItemText(dialog, ID_INTERRUPT, value, sizeof(value));
        if (!Is_Valid_Interrupt(value)) {
            Complain(dialog, ID_INTERRUPT, "The packet driver interrupt must "
                     "be from 0x60 to 0x80.");
            return FALSE;
        }
    }
    return TRUE;
}

/* Write one box to the file */
static BOOL Save_Box(HWND dialog, int box, const char *section,
                     const char *name)
{
    char value[HOST_NAME_SIZE];

    GetDlgItemText(dialog, box, value, sizeof(value));
    return WritePrivateProfileString(section, name, value, Settings_Path);
}

static BOOL Save_Settings(HWND dialog)
{
    BOOL saved;
    int index;

    saved = WritePrivateProfileString(
        "Network", "UseDHCP",
        IsDlgButtonChecked(dialog, ID_USE_DHCP) ? "yes" : "no",
        Settings_Path);
    for (index = 0; index < ADDRESS_COUNT; index++)
        saved = saved && Save_Box(dialog, Address_Boxes[index], "Network",
                                  Address_Names[index]);
    saved = saved &&
            Save_Box(dialog, ID_HOST_NAME, "Network", "HostName");
    if (IsDlgButtonChecked(dialog, ID_FIND_DRIVER))
        saved = saved && WritePrivateProfileString("PacketDriver",
                             "Interrupt", "auto", Settings_Path);
    else
        saved = saved && Save_Box(dialog, ID_INTERRUPT, "PacketDriver",
                                  "Interrupt");
    /* Make Windows write the file out now */
    WritePrivateProfileString(NULL, NULL, NULL, Settings_Path);
    return saved;
}

BOOL __export __loadds FAR PASCAL Settings_Dialog_Proc(HWND dialog,
                                                       UINT message,
                                                       WPARAM wparam,
                                                       LPARAM lparam)
{
    if (message == WM_INITDIALOG) {
        Load_Settings(dialog);
        return TRUE;
    }
    if (message != WM_COMMAND)
        return FALSE;

    switch (wparam) {
    case ID_USE_DHCP:
    case ID_USE_TYPED:
        Enable_Address_Boxes(dialog);
        return TRUE;
    case ID_FIND_DRIVER:
    case ID_USE_INTERRUPT:
        Enable_Interrupt_Box(dialog);
        return TRUE;
    case IDOK:
        if (!Check_Settings(dialog))
            return TRUE;            /* stay open so it can be fixed */
        if (!Save_Settings(dialog)) {
            MessageBox(dialog, "The settings could not be saved.", TITLE,
                       MB_OK | MB_ICONSTOP);
            return TRUE;
        }
        EndDialog(dialog, TRUE);
        return TRUE;
    case IDCANCEL:
        EndDialog(dialog, FALSE);
        return TRUE;
    }
    return FALSE;
}

void Edit_Settings(HINSTANCE instance, HWND owner)
{
    if (!Find_Settings_File()) {
        MessageBox(owner, "Could not work out where " SETTINGS_FILE_NAME
                   " is.", TITLE, MB_OK | MB_ICONSTOP);
        return;
    }
    if (DialogBox(instance, "SETTINGS", owner,
                  (DLGPROC)Settings_Dialog_Proc) != TRUE)
        return;                     /* cancelled */

    if (MessageBox(owner, "Settings saved. They take effect when Windows "
                   "restarts.\n\nRestart Windows now?", TITLE,
                   MB_YESNO | MB_ICONQUESTION) == IDYES)
        ExitWindows(EW_RESTARTWINDOWS, 0);
}
