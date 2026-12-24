/* The declarations gui/vendor.c and include/wkhiveflush.h use, for
 * qa/vendor_commit_test.c, which implements the calls.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef VENDOR_FAKE_WINDOWS_H
#define VENDOR_FAKE_WINDOWS_H
#include <stddef.h>
#include <string.h>

#define WINAPI
#define PASCAL
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short USHORT;
typedef unsigned int UINT;
typedef unsigned int ULONG;
typedef unsigned int DWORD;
typedef int LONG;
typedef void *PVOID, *HANDLE, *HKEY, *HWND, *HMODULE, *SC_HANDLE;
typedef ULONG *PULONG;
typedef UINT WPARAM;
typedef LONG LPARAM, LRESULT;
typedef void (*FARPROC)(void);

#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_DATA 13
#define ERROR_INVALID_DRIVE 15
#define ERROR_WRITE_FAULT 29
#define ERROR_NOT_SUPPORTED 50
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_INVALID_NAME 123
#define ERROR_FILENAME_EXCED_RANGE 206
#define ERROR_MORE_DATA 234
#define ERROR_INVALID_SERVICE_CONTROL 1052
#define ERROR_SERVICE_REQUEST_TIMEOUT 1053
#define ERROR_SERVICE_ALREADY_RUNNING 1056
#define ERROR_SERVICE_DOES_NOT_EXIST 1060
#define ERROR_SERVICE_CANNOT_ACCEPT_CTRL 1061
#define ERROR_SERVICE_NOT_ACTIVE 1062
#define ERROR_SERVICE_MARKED_FOR_DELETE 1072
#define ERROR_SERVICE_EXISTS 1073
#define HKEY_LOCAL_MACHINE ((HKEY)1)
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_SZ 1
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define LPTR 0x40
#define MB_OK 0
#define MB_ICONINFORMATION 0x40
#define MB_ICONEXCLAMATION 0x30
#define FORMAT_MESSAGE_FROM_SYSTEM 0x1000
#define FORMAT_MESSAGE_IGNORE_INSERTS 0x200

DWORD GetVersion(void);
DWORD GetLastError(void);
DWORD GetTickCount(void);
void Sleep(DWORD ms);
UINT GetWindowsDirectoryA(char *path, UINT size);
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *security, DWORD how, DWORD flags, HANDLE model);
#define CreateFile CreateFileA
BOOL CloseHandle(HANDLE h);
HMODULE GetModuleHandleA(const char *name);
FARPROC GetProcAddress(HMODULE module, const char *name);
DWORD GetFullPathNameA(const char *path, DWORD size, char *full, char **file);
DWORD GetFileAttributesA(const char *path);
void *LocalAlloc(UINT flags, size_t bytes);
void *LocalFree(void *memory);
int lstrcmpiA(const char *a, const char *b);
int strnicmp(const char *a, const char *b, size_t n);
int wsprintfA(char *out, const char *format, ...);
#define wsprintf wsprintfA
LONG RegOpenKeyExA(HKEY root, const char *path, DWORD options, DWORD access, HKEY *key);
LONG RegSetValueExA(HKEY key, const char *name, DWORD reserved, DWORD type, const BYTE *data, DWORD bytes);
LONG RegQueryValueExA(HKEY key, const char *name, DWORD *reserved, DWORD *type, BYTE *data, DWORD *bytes);
LONG RegFlushKey(HKEY key);
LONG RegCloseKey(HKEY key);
BOOL DeviceIoControl(HANDLE h, DWORD code, void *in, DWORD inBytes, void *out, DWORD outBytes, DWORD *got, void *overlapped);
int MessageBoxA(HWND owner, const char *text, const char *title, UINT flags);
#define MessageBox MessageBoxA
DWORD FormatMessageA(DWORD flags, const void *source, DWORD id, DWORD language, char *out, DWORD size, void *args);
#endif
