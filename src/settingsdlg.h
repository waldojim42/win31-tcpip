/* The network monitor's settings window, which edits WINSOCK.INI */
#ifndef SETTINGSDLG_H
#define SETTINGSDLG_H

#include <windows.h>

/*
 * Let the user change the settings. If they save, offer to restart Windows,
 * which is when the changes take effect.
 */
void Edit_Settings(HINSTANCE instance, HWND owner);

#endif
