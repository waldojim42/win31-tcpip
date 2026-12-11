/* The About and license windows, used by SETUP and the network monitor */
#ifndef ABOUT_H
#define ABOUT_H

#include <windows.h>

/* A short "who made this" window, with a button for the license details */
void Show_About(HINSTANCE instance, HWND owner);

/* The full license text, ours and the third party ones */
void Show_License(HINSTANCE instance, HWND owner);

#endif
