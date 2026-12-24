/* shim.h - the declarations gui/install.c takes from kit.h, wkrt.h and the
 * Windows and DOS headers, for the host test qa/install_rollback_test.c.
 * The test reads this file before install.c, so the two guards below keep
 * that program's own headers from being read and the test needs no SDK,
 * Watcom header or run time.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_INSTALL_HOST_SHIM_H
#define WK_INSTALL_HOST_SHIM_H

#include <stddef.h>
#include <stdarg.h>
#include <string.h>

/* The guards of kit.h and rt/wkrt.h: their bodies are skipped in the test. */
int WkApproximateChoice(int install, unsigned choice);
#define WDM_KIT_GUI_H
#define WKRT_H


typedef int BOOL;
/* Win16's window and instance handles are 16 bits, as the SDK's are; the
 * Win32 branch keeps pointers. */
#ifdef WK_INSTALL_TEST_WIN32
typedef void *HWND;
typedef void *HINSTANCE;
#else
typedef unsigned short HWND;
typedef unsigned short HINSTANCE;
/* The Win16 headers pass this NULL to the integer handles; the host
 * compiler rejects a void pointer there, so the test uses 0. */
#undef NULL
#define NULL 0
#endif
typedef void *HANDLE;
typedef unsigned int UINT;
typedef unsigned int WPARAM;
typedef long LPARAM;
typedef long LRESULT;
typedef unsigned int DWORD;
BOOL WkClearSetupChoice(void);
typedef char *LPSTR;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define MB_ICONEXCLAMATION 0x30
#define MB_OK 0
#define PATH_CAP 260
#ifdef WK_INSTALL_TRACE
void WkInstallTrace(const char *step,const char *detail,DWORD status);
#define WK_TRACE(step,detail,status) WkInstallTrace(step,detail,status)
#else
#define WK_TRACE(step,detail,status) ((void)0)
#endif
#define KIT_TITLE "RDC WinWDM"

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_VOLID  0x08
#define _A_SUBDIR 0x10
#define _A_ARCH   0x20

#define WF_ENHANCED 0x0001
#define GWW_HINSTANCE (-6)
#define SW_SHOW 5
#define SW_HIDE 0
#define MOVEFILE_DELAY_UNTIL_REBOOT 0x00000004UL
#define MOVEFILE_REPLACE_EXISTING 0x00000001UL

/* Only the members install.c reads are given. */
struct find_t {
    void *handle;
    unsigned want, attrib;
    char name[260];
};
typedef struct {
    DWORD cb, dwFlags;
    unsigned short wShowWindow;
} STARTUPINFOA;
typedef struct {
    HANDLE hThread;
    HANDLE hProcess;
} PROCESS_INFORMATION;

typedef struct {
    unsigned version;
    const char *label, *stem;
} WK_TARGET_OPTION;
#define WK_TARGET_COUNT 1
extern const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT];

/* The run time's streams and directory functions, by the names it gives. */
typedef struct WkFile FILE;
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);
size_t fread(void *data, size_t size, size_t count, FILE *f);
size_t fwrite(const void *data, size_t size, size_t count, FILE *f);
int ferror(FILE *f);
int remove(const char *path);
int access(const char *path, int mode);
int mkdir(const char *path);
int rmdir(const char *path);
int chdir(const char *path);
unsigned _dos_getfileattr(const char *path, unsigned *attrib);
unsigned _dos_findfirst(const char *pattern, unsigned attrib, struct find_t *item);
unsigned _dos_findnext(struct find_t *item);
unsigned _dos_findclose(struct find_t *item);
int vsprintf(char *out, const char *format, va_list a);

/* The Windows names install.c calls. */
UINT GetWindowsDirectory(char *dir, UINT cap);
UINT GetSystemDirectory(char *dir, UINT cap);
DWORD GetVersion(void);
DWORD GetModuleFileName(HINSTANCE app, char *file, DWORD cap);
int MessageBox(HWND w, const char *text, const char *title, UINT type);
int wsprintf(char *out, const char *format, ...);
DWORD GetWinFlags(void);
unsigned short GetWindowWord(HWND w, int index);
DWORD GetTempPathA(DWORD cap, char *dir);
UINT GetTempFileNameA(const char *dir, const char *prefix, UINT unique, char *name);
UINT GetTempFileName(const char *dir, const char *prefix, UINT unique, char *name);
BOOL CreateProcessA(char *app, char *command, void *pa, void *ta, BOOL inherit,
                    DWORD flags, void *env, void *cwd, STARTUPINFOA *start,
                    PROCESS_INFORMATION *child);
BOOL CloseHandle(HANDLE h);
/* Setup creates its WDM level marker without overwriting an existing one. */
#define WINAPI
#define GENERIC_READ 0x80000000UL
#define FILE_SHARE_READ 1UL
#define OPEN_EXISTING 3UL
#define GENERIC_WRITE 0x40000000UL
#define CREATE_NEW 1UL
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *security, DWORD disposition,
                   DWORD flags, HANDLE templ);
BOOL ReadFile(HANDLE h,void *data,DWORD size,DWORD *read,void *overlapped);
HANDLE GetModuleHandleA(const char *name);
BOOL WriteFile(HANDLE h, const void *data, DWORD size, DWORD *written, void *overlapped);
DWORD GetLastError(void);
BOOL MoveFileExA(char *from, char *to, DWORD flags);
UINT WinExec(const char *command, UINT show);
int lstrcmpi(const char *a, const char *b);
int stricmp(const char *a, const char *b);

/* The registry and process-wait names install.c calls (the
 * values are the test's own, enough to compile; the fakes ignore them). */
typedef void *HKEY;
typedef long LONG;
typedef unsigned char BYTE;
typedef LONG (*FARPROC)(HANDLE,void *,void *,DWORD,DWORD);
FARPROC GetProcAddress(HANDLE module,const char *name);
typedef struct { DWORD lo, hi; } FILETIME;
#define HKEY_LOCAL_MACHINE ((HKEY)0x80000002UL)
#define KEY_READ 0x20019UL
#define KEY_ENUMERATE_SUB_KEYS 0x0008UL
#define DELETE 0x00010000UL
#define ERROR_SUCCESS 0L
#define ERROR_PATH_NOT_FOUND 3L
#define ERROR_INVALID_DATA 13L
#define ERROR_MORE_DATA 234L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_NO_MORE_ITEMS 259L
#define ERROR_ACCESS_DENIED 5L
#define REG_SZ 1UL
#define REG_EXPAND_SZ 2UL
#define REG_DWORD 4UL
#define KEY_QUERY_VALUE 1UL
#define KEY_SET_VALUE 2UL
#define INFINITE 0xFFFFFFFFUL
#define STARTF_USESHOWWINDOW 1UL
#define WAIT_OBJECT_0 0UL
#define WAIT_ABANDONED 0x80UL
#define WAIT_FAILED 0xFFFFFFFFUL
#define ERROR_MORE_DATA 234L
LONG RegOpenKeyExA(HKEY root, const char *key, DWORD reserved, DWORD access, HKEY *out);
LONG RegEnumKeyExA(HKEY h, DWORD index, char *name, DWORD *n, DWORD *res, DWORD *cls,
                   DWORD *sub, FILETIME *t);
LONG RegDeleteKeyA(HKEY root, const char *key);
LONG RegCreateKeyA(HKEY root, const char *key, HKEY *out);
LONG RegSetValueExA(HKEY h, const char *name, DWORD reserved, DWORD type,
                    const BYTE *data, DWORD size);
LONG RegCloseKey(HKEY h);
LONG RegFlushKey(HKEY h);
LONG RegQueryValueExA(HKEY h, const char *name, DWORD *reserved, DWORD *type, BYTE *data, DWORD *size);
typedef unsigned short WCHAR;
LONG RegQueryValueExW(HKEY h, const WCHAR *name, DWORD *reserved, DWORD *type, BYTE *data, DWORD *size);
LONG RegSetValueExW(HKEY h, const WCHAR *name, DWORD reserved, DWORD type, const BYTE *data, DWORD size);
LONG RegDeleteValueA(HKEY h, const char *name);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
HANDLE CreateMutexA(void *security, BOOL owned, const char *name);
BOOL ReleaseMutex(HANDLE h);
BOOL GetExitCodeProcess(HANDLE h, DWORD *code);

/* The driver and Program Manager registration install.c calls. */
BOOL WkGroup(HWND w, const char *dir, BOOL install);
BOOL WkService(const char *path, BOOL install);
BOOL WkEditVxd(const char *path, BOOL install);

#endif
