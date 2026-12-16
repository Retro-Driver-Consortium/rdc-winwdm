/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NATIVE_WIN_FAKE_H
#define WK_NATIVE_WIN_FAKE_H

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define WINAPI
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_ATTRIBUTE_DIRECTORY 16
#define FILE_ATTRIBUTE_NORMAL 128
#define CREATE_NEW 1
#define OPEN_EXISTING 3
#define DETACHED_PROCESS 8
#define STARTF_USESHOWWINDOW 1
#define STARTF_USESTDHANDLES 0x100
#define SW_HIDE 0
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_NO_MORE_FILES 18
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_FILE_EXISTS 80
#define ERROR_ALREADY_EXISTS 183
#define LMEM_FIXED 0
#define TOKEN_QUERY 8
#define CB_GETCURSEL 0x0147
#define CB_GETLBTEXT 0x0148
#define CB_GETLBTEXTLEN 0x0149
#define CB_ERR (-1)
#define wsprintfA sprintf
#define lstrcmpiA strcasecmp

typedef uint32_t DWORD, *LPDWORD, UINT;
typedef int BOOL;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef void *HANDLE, *HMODULE, *LPVOID, *LPOVERLAPPED, *HWND, *HCURSOR;
typedef HANDLE *PHANDLE;
typedef void *HLOCAL, *PSID, *PSECURITY_DESCRIPTOR;
typedef enum { TokenUser = 1 } TOKEN_INFORMATION_CLASS;
typedef struct {
    struct { PSID Sid; DWORD Attributes; } User;
} TOKEN_USER;
typedef uintptr_t UINT_PTR, WPARAM;
typedef intptr_t LRESULT, LPARAM;
typedef void (*FARPROC)(void);
typedef void (*TIMERPROC)(HWND, UINT, UINT_PTR, DWORD);
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *LPFILETIME;
typedef struct {
    DWORD dwFileAttributes, nFileSizeHigh, nFileSizeLow;
    FILETIME ftCreationTime, ftLastWriteTime;
    char cFileName[260];
} WIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef struct {
    DWORD nLength;
    void *lpSecurityDescriptor;
    BOOL bInheritHandle;
} SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;
typedef struct {
    DWORD cb, dwFlags;
    unsigned short wShowWindow;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFOA, *LPSTARTUPINFOA;
typedef struct { HANDLE hProcess, hThread; } PROCESS_INFORMATION, *LPPROCESS_INFORMATION;

static DWORD GetLastError(void);
static HMODULE GetModuleHandleA(LPCSTR module);
static FARPROC GetProcAddress(HMODULE module, LPCSTR name);
static DWORD GetFileAttributesA(LPCSTR path);
static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                          DWORD action, DWORD attributes, HANDLE templateFile);
static BOOL CloseHandle(HANDLE file);
static BOOL EnableWindow(HWND window, BOOL enabled);
static void *LocalAlloc(UINT flags, size_t bytes);
static HLOCAL LocalFree(HLOCAL memory);

#endif
