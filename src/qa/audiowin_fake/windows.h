/* What gui/audiowin.c takes of the Win32 headers, for its host test
 * (qa/audiowin_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDIOWIN_FAKE_H
#define WK_AUDIOWIN_FAKE_H

#include <stdint.h>
#include <stdio.h>
#include <strings.h>

#define WINAPI
#define TRUE 1
#define FALSE 0
#define ERROR_SUCCESS 0
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INFINITE 0xffffffffU
#define WAIT_TIMEOUT 258
#define OPEN_EXISTING 3
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define HKEY_LOCAL_MACHINE ((HKEY)2)
#define STARTF_USESHOWWINDOW 1
#define SW_HIDE 0
#define SW_SHOW 5
#define WM_SIZE 5
#define BM_GETCHECK 0xf0
#define BM_SETCHECK 0xf1
#define WS_CHILD 0x40000000U
#define WS_VISIBLE 0x10000000U
#define WS_GROUP 0x20000U
#define WS_TABSTOP 0x10000U
#define BS_PUSHBUTTON 0
#define BS_AUTOCHECKBOX 3
#define BS_GROUPBOX 7
#define BS_AUTORADIOBUTTON 9
#define BS_PUSHLIKE 0x1000
#define RGB(r, g, b) ((COLORREF)((r) | (g) << 8 | (b) << 16))
#define lstrcmpiA strcasecmp
#define wsprintfA sprintf

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned UINT;
/* 64 bits here, as wkmixio.h and the driver's reply never pass through it. */
typedef unsigned long DWORD, *LPDWORD;
typedef long LONG;
typedef uint32_t COLORREF;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef void *HANDLE, *HWND, *HDC, *HMENU, *HINSTANCE, *HMODULE, *HFONT, *HKEY, *LPVOID;
typedef uintptr_t UINT_PTR, WPARAM;
typedef intptr_t LPARAM, LRESULT;
typedef void (*FARPROC)(void);
typedef void (*TIMERPROC)(HWND, UINT, UINT_PTR, DWORD);
typedef void *LPSECURITY_ATTRIBUTES;
typedef struct { DWORD cb, dwFlags; unsigned short wShowWindow; } STARTUPINFOA, *LPSTARTUPINFOA;
typedef struct { HANDLE hProcess, hThread; } PROCESS_INFORMATION, *LPPROCESS_INFORMATION;

HMODULE GetModuleHandleA(LPCSTR name);
FARPROC GetProcAddress(HMODULE module, LPCSTR name);
LONG RegOpenKeyExA(HKEY from, LPCSTR path, DWORD zero, DWORD rights, HKEY *key);
LONG RegQueryValueExA(HKEY key, LPCSTR name, LPDWORD zero, LPDWORD type, BYTE *data, LPDWORD bytes);
LONG RegCloseKey(HKEY key);
DWORD GetFileAttributesA(LPCSTR path);
HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD how, DWORD flags, HANDLE like);
BOOL DeviceIoControl(HANDLE file, DWORD code, LPVOID in, DWORD inBytes, LPVOID out, DWORD outBytes, LPDWORD got, LPVOID later);
BOOL CloseHandle(HANDLE handle);
DWORD GetTickCount(void);
BOOL PostMessageA(HWND window, UINT message, WPARAM wp, LPARAM lp);
HWND CreateWindowA(LPCSTR kind, LPCSTR text, DWORD style, int x, int y, int width, int height, HWND parent, HMENU id,
                   HINSTANCE instance, LPVOID context);
BOOL EnableWindow(HWND window, BOOL enabled);
BOOL SetWindowTextA(HWND window, LPCSTR text);
BOOL MoveWindow(HWND window, int x, int y, int width, int height, BOOL repaint);
BOOL ShowWindow(HWND window, int how);
HWND SetFocus(HWND window);
HWND GetFocus(void);

#endif
