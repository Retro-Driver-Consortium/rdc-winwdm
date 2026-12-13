/* wkwpapipe.c - the pipe client of the Wi-Fi windows on the NT family
 * (record 0036, section 3.7): one request to the service WKWPASVC.EXE and its
 * reply, the pipe's owner checked first. Moved out of wkwpa.c unchanged for
 * WKWPA.EXE and RDCWPA3.EXE (design record 0126, section 2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwpaui.h"
#include "wkwpapipe.h"

BOOL pipeRequest(const char *command, char *reply, DWORD capacity, DWORD *bytes)
{
    typedef BOOL (WINAPI *QuerySecurity)(HANDLE, SECURITY_INFORMATION,
                                        PSECURITY_DESCRIPTOR, DWORD, LPDWORD);
    typedef BOOL (WINAPI *QueryOwner)(PSECURITY_DESCRIPTOR, PSID *, LPBOOL);
    typedef BOOL (WINAPI *CompareSid)(PSID, PSID);
    typedef BOOL (WINAPI *WaitPipe)(LPCSTR, DWORD);
    typedef BOOL (WINAPI *SetPipeMode)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
    typedef BOOL (WINAPI *Transact)(HANDLE, LPVOID, DWORD, LPVOID, DWORD,
                                    LPDWORD, LPOVERLAPPED);
    HMODULE security = GetModuleHandleA("ADVAPI32.DLL");
    HMODULE kernel = GetModuleHandleA("KERNEL32.DLL");
    QuerySecurity query = (QuerySecurity)GetProcAddress(security, "GetKernelObjectSecurity");
    QueryOwner ownerOf = (QueryOwner)GetProcAddress(security, "GetSecurityDescriptorOwner");
    CompareSid equal = (CompareSid)GetProcAddress(security, "EqualSid");
    WaitPipe waitPipe = (WaitPipe)GetProcAddress(kernel, "WaitNamedPipeA");
    SetPipeMode setMode = (SetPipeMode)GetProcAddress(kernel, "SetNamedPipeHandleState");
    Transact transact = (Transact)GetProcAddress(kernel, "TransactNamedPipe");
    SID system = { SID_REVISION, 1, SECURITY_NT_AUTHORITY, { SECURITY_LOCAL_SYSTEM_RID } };
    DWORD descriptor[32], needed, elapsed, start, error, mode = PIPE_READMODE_MESSAGE;
    PSID owner = NULL;
    BOOL defaulted, ok = FALSE;
    HANDLE pipe;

    /* The NT 3.51 and 4.0 ADVAPI32 exports can read the NPFS object's
     * owner from the very handle used for I/O. Resolve the NT pipe calls
     * at run time so this executable also loads on Windows 9x. The local
     * pipe's ACL reserves instance creation for LocalSystem (record 0075).
     * Anonymous SQOS prevents a server impersonating us during the check. */
    if (!query || !ownerOf || !equal || !waitPipe || !setMode || !transact) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    start = GetTickCount();
    for (;;) {
        pipe = CreateFileA(WKUI_PIPE_NAME, WKUI_PIPE_CLIENT_ACCESS,
                           0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS,
                           NULL);
        if (pipe != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_PIPE_BUSY) return FALSE;
        elapsed = GetTickCount() - start;
        if (elapsed >= 3000) {
            SetLastError(ERROR_SEM_TIMEOUT);
            return FALSE;
        }
        if (!waitPipe(WKUI_PIPE_NAME, 3000 - elapsed)) return FALSE;
    }
    error = ERROR_ACCESS_DENIED;
    if (query(pipe, OWNER_SECURITY_INFORMATION, descriptor, sizeof(descriptor), &needed) &&
        ownerOf(descriptor, &owner, &defaulted) && owner && equal(owner, &system)) {
        ok = setMode(pipe, &mode, NULL, NULL) &&
             transact(pipe, (LPVOID)command, (DWORD)strlen(command), reply, capacity, bytes, NULL);
        error = ok ? NO_ERROR : GetLastError();
    }
    CloseHandle(pipe);
    SetLastError(error);
    return ok;
}
