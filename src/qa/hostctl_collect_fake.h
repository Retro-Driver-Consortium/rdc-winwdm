/* Host declarations for the collector's fake Win32 sources.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HOSTCTL_COLLECT_FAKE_H
#define HOSTCTL_COLLECT_FAKE_H

#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#define WINAPI
#define VOID void
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define MAX_PATH 260
typedef ULONG DWORD, UINT, REGSAM;
typedef int BOOL;
typedef int32_t LONG;
typedef unsigned char BYTE;
typedef void *PVOID, *HANDLE, *HKEY, *HWND, *HMODULE, *SC_HANDLE;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef intptr_t LPARAM, LRESULT;
typedef uintptr_t WPARAM, DWORD_PTR;
typedef struct {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    char szCSDVersion[128];
} OSVERSIONINFOA, *LPOSVERSIONINFOA;
typedef struct { unsigned wProcessorArchitecture; } SYSTEM_INFO, *LPSYSTEM_INFO;
typedef struct { DWORD dwCurrentState; } SERVICE_STATUS, *LPSERVICE_STATUS;
typedef struct {
    DWORD dwFileAttributes, nFileSizeLow, nFileSizeHigh, dwVolumeSerialNumber, nFileIndexLow, nFileIndexHigh;
    struct { DWORD dwLowDateTime, dwHighDateTime; } ftLastWriteTime;
} BY_HANDLE_FILE_INFORMATION;

#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define HKEY_LOCAL_MACHINE ((HKEY)(intptr_t)-2)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define KEY_READ 0x20019
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_ATTRIBUTE_DIRECTORY 16
#define FILE_ATTRIBUTE_NORMAL 128
#define OPEN_EXISTING 3
#define CREATE_NEW 1
#define FILE_TYPE_DISK 1
#define FILE_BEGIN 0
#define SC_MANAGER_CONNECT 1
#define SERVICE_QUERY_STATUS 4
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define NO_ERROR 0
#define ERROR_SUCCESS 0
#define ERROR_INVALID_FUNCTION 1
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_INVALID_DATA 13
#define ERROR_ACCESS_DENIED 5
#define ERROR_GEN_FAILURE 31
#define ERROR_NOT_SUPPORTED 50
#define ERROR_DEV_NOT_EXIST 55
#define ERROR_FILE_EXISTS 80
#define ERROR_INVALID_NAME 123
#define ERROR_BUSY 170
#define ERROR_ALREADY_EXISTS 183
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define ERROR_SERVICE_DOES_NOT_EXIST 1060
#define VER_PLATFORM_WIN32_NT 2
#define VER_PLATFORM_WIN32_WINDOWS 1
#define LOWORD(n) ((n) & 65535)
#define HIWORD(n) ((n) >> 16)
#define LOBYTE(n) ((n) & 255)
#define HIBYTE(n) ((n) >> 8)
#define WM_GETTEXT 13
#define SMTO_ABORTIFHUNG 2
#define SMTO_BLOCK 1

static DWORD GetLastError(void);
static void SetLastError(DWORD error);
static DWORD GetVersion(void);
static HMODULE GetModuleHandleA(LPCSTR name);
static HMODULE LoadLibraryA(LPCSTR name);
static BOOL FreeLibrary(HMODULE module);
static void *GetProcAddress(HMODULE module, LPCSTR name);
static UINT GetWindowsDirectoryA(LPSTR out, UINT capacity);
static UINT GetSystemDirectoryA(LPSTR out, UINT capacity);
static DWORD GetTickCount(void);
static DWORD GetFullPathNameA(LPCSTR path, DWORD capacity, LPSTR out, char **leaf);
static DWORD GetFileAttributesA(LPCSTR path);
static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, void *security,
                          DWORD action, DWORD attributes, HANDLE templateFile);
static DWORD SetFilePointer(HANDLE file, LONG position, LONG *high, DWORD mode);
static BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *out);
static BOOL ReadFile(HANDLE file, void *out, DWORD bytes, DWORD *got, void *overlapped);
static BOOL WriteFile(HANDLE file, const void *text, DWORD bytes, DWORD *got, void *overlapped);
static BOOL CloseHandle(HANDLE file);
static BOOL MoveFileA(LPCSTR from, LPCSTR to);
static BOOL DeleteFileA(LPCSTR path);
static BOOL DeviceIoControl(HANDLE file, DWORD code, void *input, DWORD inputBytes,
                            void *output, DWORD capacity, DWORD *got, void *overlapped);
static LONG RegOpenKeyExA(HKEY base, LPCSTR name, DWORD options, REGSAM access, HKEY *key);
static LONG RegQueryValueExA(HKEY key, LPCSTR name, DWORD *reserved, DWORD *type,
                             BYTE *data, DWORD *bytes);
static LONG RegEnumKeyA(HKEY key, DWORD index, LPSTR name, DWORD capacity);
static LONG RegCloseKey(HKEY key);
static SC_HANDLE OpenSCManagerA(LPCSTR server, LPCSTR database, DWORD access);
static SC_HANDLE OpenServiceA(SC_HANDLE manager, LPCSTR name, DWORD access);
static BOOL CloseServiceHandle(SC_HANDLE service);
static DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR name, LPCSTR fallback,
                                      LPSTR out, DWORD capacity, LPCSTR path);
static BOOL pipeRequest(const char *command, char *reply, DWORD capacity, DWORD *bytes);

#endif
