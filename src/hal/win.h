/* win.h - what the files of the Windows layer share */
#ifndef WIN_H
#define WIN_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "hal.h"

extern bool win_utf8;                       /* --utf8: text files hold UTF-8 instead of CP437 */
bool port_option(const WCHAR *arg);         /* --lpt1=... or --com1=...; false: neither */
#endif
