/*
 * The About and license windows. The license text is LICENSE.TXT, built into
 * each program that uses this file, so it cannot get separated from it.
 */
#include <windows.h>
#include "about.h"
#include "aboutrc.h"

/* The program showing the window, needed to find its resources */
static HINSTANCE About_Instance;

/* Copy the built-in license text into the window */
static void Load_License_Text(HWND dialog)
{
    HRSRC found;
    HGLOBAL loaded;

    found = FindResource(About_Instance, "LICENSE_TEXT", RT_RCDATA);
    if (found == NULL)
        return;
    loaded = LoadResource(About_Instance, found);
    if (loaded == NULL)
        return;
    SetDlgItemText(dialog, ID_LICENSE_TEXT, (LPCSTR)LockResource(loaded));
    UnlockResource(loaded);
    FreeResource(loaded);
}

BOOL __export __loadds FAR PASCAL License_Dialog_Proc(HWND dialog,
                                                      UINT message,
                                                      WPARAM wparam,
                                                      LPARAM lparam)
{
    if (message == WM_INITDIALOG) {
        Load_License_Text(dialog);
        /* Otherwise the text gets the focus and shows up all selected */
        SetFocus(GetDlgItem(dialog, IDOK));
        return FALSE;
    }
    if (message == WM_COMMAND && (wparam == IDOK || wparam == IDCANCEL)) {
        EndDialog(dialog, TRUE);
        return TRUE;
    }
    return FALSE;
}

void Show_License(HINSTANCE instance, HWND owner)
{
    About_Instance = instance;
    DialogBox(instance, "LICENSE", owner, (DLGPROC)License_Dialog_Proc);
}

BOOL __export __loadds FAR PASCAL About_Dialog_Proc(HWND dialog, UINT message,
                                                    WPARAM wparam,
                                                    LPARAM lparam)
{
    if (message == WM_INITDIALOG)
        return TRUE;
    if (message != WM_COMMAND)
        return FALSE;
    if (wparam == ID_LICENSE_DETAILS) {
        Show_License(About_Instance, dialog);
        return TRUE;
    }
    if (wparam == IDOK || wparam == IDCANCEL) {
        EndDialog(dialog, TRUE);
        return TRUE;
    }
    return FALSE;
}

void Show_About(HINSTANCE instance, HWND owner)
{
    About_Instance = instance;
    DialogBox(instance, "ABOUT", owner, (DLGPROC)About_Dialog_Proc);
}
