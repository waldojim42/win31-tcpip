/*
 * Optional logging, for finding out how a program uses WINSOCK.DLL. It is
 * switched on with Log=yes in the [Debug] section of WINSOCK.INI, and writes
 * WINSOCK.LOG beside the DLL. Rather than a line for every call, which would
 * slow down the very thing being measured, it counts and writes the totals
 * about once a second.
 */
#ifndef DEBUGLOG_H
#define DEBUGLOG_H

#include <windows.h>

/* The things that are counted */
#define DEBUG_SELECT            0
#define DEBUG_SELECT_NOTHING    1   /* select found no socket ready */
#define DEBUG_RECV              2
#define DEBUG_RECV_NOTHING      3   /* recv had nothing to give */
#define DEBUG_BYTES_RECEIVED    4
#define DEBUG_SEND              5
#define DEBUG_SEND_NOTHING      6   /* send had no room */
#define DEBUG_BYTES_SENT        7
#define DEBUG_IOCTL             8
#define DEBUG_IS_BLOCKING       9
#define DEBUG_READ_EVENTS      10   /* FD_READ messages posted */
#define DEBUG_OTHER_EVENTS     11
#define DEBUG_WAITS            12   /* blocking calls that finished */
#define DEBUG_WAIT_MS          13   /* time spent in them */
#define DEBUG_TURNS_GIVEN      14   /* times we let Windows run while waiting */
#define DEBUG_TIMER_TICKS      15   /* our timer; about 4 a second if free */
#define DEBUG_DROPPED_NO_BUFFER  16 /* packets lost: no lwIP buffer free */
#define DEBUG_DROPPED_SLOTS_FULL 17 /* packets lost before we could look */
#define DEBUG_COUNTER_COUNT    18

/* Read the setting and, if logging is on, start a new log */
void Debug_Log_Start(HINSTANCE module);

/* Write out whatever has been counted and stop */
void Debug_Log_Stop(void);

/* Add to a counter. Does nothing when logging is off. */
void Debug_Count(int counter, unsigned long amount);

/* Write one line straight away, for things that happen rarely */
void Debug_Note(const char *text);

#endif
