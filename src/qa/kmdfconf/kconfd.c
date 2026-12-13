/*
 * kconfd.c: the guest tool of the KMDF conformance client (design record
 * 0101, section 12). Test code, not a driver or a program of the product.
 * Win32 console program, x86, MSVC 6.0.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 *   KCONFD install <inf> [hwid]  create the root device ROOT\RDCKCONF and
 *                            install the INF on it (devcon's install)
 *   KCONFD disable|enable    the device stopped and removed from the
 *                            system's use, or started again
 *   KCONFD remove            the device removed (DIF_REMOVE)
 *   KCONFD run1              the IOCTL groups; exits 1 when one is answered
 *                            wrongly (a group failed, an unknown code taken)
 *   KCONFD run2              the unload preparation: requests pending in
 *                            each queue kind, a timer, a work item and a DPC
 *                            armed; the tool then ends with the requests
 *                            still pending (the system cancels them at the
 *                            exit, before the device is removed)
 *   KCONFD svc <name>        a service's state
 *   KCONFD wait <seconds>    sleep
 *
 * Every line it prints starts with "KU " and holds no time or address.
 */

#define _WIN32_WINNT 0x0500
#include <windows.h>
#include <setupapi.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "kconf.h"

#ifndef INSTALLFLAG_FORCE
#define INSTALLFLAG_FORCE 0x00000001
#endif

typedef BOOL (WINAPI *PF_UPD)(HWND, LPCSTR, LPCSTR, DWORD, PBOOL);

static const GUID g_system = { 0x4D36E97D, 0xE325, 0x11CE, { 0xBF, 0xC1, 0x08, 0x00, 0x2B, 0xE1, 0x03, 0x18 } };

static int Install(const char *inf, const char *hwidArg)
{
    HDEVINFO set;
    SP_DEVINFO_DATA dd;
    char full[MAX_PATH];
    char hwid[64];
    char *fp;
    GUID cls;
    char cname[64];
    BOOL reboot = FALSE;
    HMODULE nd;
    PF_UPD upd;

    if (hwidArg == NULL || hwidArg[0] == 0 || strlen(hwidArg) > 40) {
        printf("KU install bad hardware id\n");
        return 1;
    }
    if (GetFullPathNameA(inf, sizeof(full), full, &fp) == 0) {
        printf("KU install bad inf path error=%lu\n", GetLastError());
        return 1;
    }
    if (!SetupDiGetINFClassA(full, &cls, cname, sizeof(cname), NULL)) {
        printf("KU install getinfclass error=%lu\n", GetLastError());
        return 1;
    }
    set = SetupDiCreateDeviceInfoList(&cls, NULL);
    if (set == INVALID_HANDLE_VALUE) {
        printf("KU install createlist error=%lu\n", GetLastError());
        return 1;
    }
    dd.cbSize = sizeof(dd);
    if (!SetupDiCreateDeviceInfoA(set, cname, &cls, NULL, NULL, DICD_GENERATE_ID, &dd)) {
        printf("KU install createinfo error=%lu\n", GetLastError());
        return 1;
    }
    memset(hwid, 0, sizeof(hwid));
    strcpy(hwid, hwidArg);
    if (!SetupDiSetDeviceRegistryPropertyA(set, &dd, SPDRP_HARDWAREID, (PBYTE)hwid, (DWORD)strlen(hwid) + 2)) {
        printf("KU install sethwid error=%lu\n", GetLastError());
        return 1;
    }
    if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, &dd)) {
        printf("KU install register error=%lu\n", GetLastError());
        return 1;
    }
    nd = LoadLibraryA("newdev.dll");
    upd = nd ? (PF_UPD)GetProcAddress(nd, "UpdateDriverForPlugAndPlayDevicesA") : NULL;
    if (upd == NULL) {
        printf("KU install no UpdateDriverForPlugAndPlayDevices\n");
        return 1;
    }
    if (!upd(NULL, hwidArg, full, INSTALLFLAG_FORCE, &reboot)) {
        DWORD err = GetLastError();

        printf("KU install update error=%lu\n", err);
        /* Vista: the framework's coinstaller replaces the in-box library and the call can run out of time (1460)
         * with the driver installed; the restart that follows finishes it */
        return err == ERROR_TIMEOUT ? 3 : 1;
    }
    printf("KU install ok reboot=%d\n", (int)reboot);
    return reboot ? 3 : 0;
}

static int FindDevice(HDEVINFO *set, SP_DEVINFO_DATA *dd, const char *hwidArg)
{
    DWORD i;
    char buf[256];

    *set = SetupDiGetClassDevsA(NULL, "ROOT", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (*set == INVALID_HANDLE_VALUE)
        return 0;
    for (i = 0;; i++) {
        dd->cbSize = sizeof(*dd);
        if (!SetupDiEnumDeviceInfo(*set, i, dd))
            break;
        memset(buf, 0, sizeof(buf));
        if (SetupDiGetDeviceRegistryPropertyA(*set, dd, SPDRP_HARDWAREID, NULL, (PBYTE)buf, sizeof(buf) - 2, NULL) &&
            _stricmp(buf, hwidArg) == 0)
            return 1;
    }
    return 0;
}

static int Change(DWORD scope, const char *hwidArg)
{
    HDEVINFO set;
    SP_DEVINFO_DATA dd;
    SP_PROPCHANGE_PARAMS pc;

    if (!FindDevice(&set, &dd, hwidArg)) {
        printf("KU change device-not-found\n");
        return 1;
    }
    memset(&pc, 0, sizeof(pc));
    pc.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    pc.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
    pc.StateChange = scope;
    pc.Scope = DICS_FLAG_GLOBAL;
    pc.HwProfile = 0;
    if (!SetupDiSetClassInstallParamsA(set, &dd, &pc.ClassInstallHeader, sizeof(pc)) ||
        !SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, set, &dd)) {
        printf("KU change %s error=%lu\n", scope == DICS_ENABLE ? "enable" : "disable", GetLastError());
        return 1;
    }
    printf("KU change %s ok\n", scope == DICS_ENABLE ? "enable" : "disable");
    return 0;
}

static int Remove(const char *hwidArg)
{
    HDEVINFO set;
    SP_DEVINFO_DATA dd;
    SP_REMOVEDEVICE_PARAMS rp;

    if (!FindDevice(&set, &dd, hwidArg)) {
        printf("KU remove device-not-found\n");
        return 1;
    }
    memset(&rp, 0, sizeof(rp));
    rp.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    rp.ClassInstallHeader.InstallFunction = DIF_REMOVE;
    rp.Scope = DI_REMOVEDEVICE_GLOBAL;
    rp.HwProfile = 0;
    if (!SetupDiSetClassInstallParamsA(set, &dd, &rp.ClassInstallHeader, sizeof(rp)) ||
        !SetupDiCallClassInstaller(DIF_REMOVE, set, &dd)) {
        printf("KU remove error=%lu\n", GetLastError());
        return 1;
    }
    printf("KU remove ok\n");
    return 0;
}

static int Svc(const char *name)
{
    SC_HANDLE m = OpenSCManagerA(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE s;
    SERVICE_STATUS ss;

    if (m == NULL) {
        printf("KU svc %s no-scm error=%lu\n", name, GetLastError());
        return 1;
    }
    s = OpenServiceA(m, name, SERVICE_QUERY_STATUS);
    if (s == NULL) {
        printf("KU svc %s absent error=%lu\n", name, GetLastError());
        return 0;
    }
    if (QueryServiceStatus(s, &ss))
        printf("KU svc %s state=%lu type=%lx\n", name, ss.dwCurrentState, ss.dwServiceType);
    else
        printf("KU svc %s query error=%lu\n", name, GetLastError());
    CloseServiceHandle(s);
    CloseServiceHandle(m);
    return 0;
}

/* ----------------------------------------------------------------- run -- */

/* the device may still be starting (the framework installing, the driver loading): try for up to 600 s */
static HANDLE Open(const char *path, DWORD flags)
{
    HANDLE h;
    int i;

    for (i = 0; i < 300; i++) {
        h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, flags, NULL);
        if (h != INVALID_HANDLE_VALUE)
            return h;
        Sleep(2000);
    }
    return h;
}

/* an overlapped operation that did not finish: cancelled, then waited for up to 30 s; when even the cancel does not
   finish, the operation still owns its OVERLAPPED and buffers on this stack, so the process ends at once (the system
   cancels its I/O at the exit) instead of returning over them */
static void Drain(HANDLE h, OVERLAPPED *ov, const char *tag)
{
    DWORD got = 0;

    CancelIo(h);
    if (WaitForSingleObject(ov->hEvent, 30000) != WAIT_OBJECT_0) {
        printf("KU ioctl %s cancel not-finished\n", tag);
        fflush(stdout);
        ExitProcess(4);
    }
    GetOverlappedResult(h, ov, &got, FALSE);
}

/* the answer of one IOCTL: done is 0 when it never completed (no event, a timeout: then it was drained) */
typedef struct {
    int done;
    BOOL ok;
    DWORD err, got;
    unsigned long out0;
} ANSWER;

/* one synchronous IOCTL through an overlapped handle */
static ANSWER Ioctl(HANDLE h, const char *tag, DWORD code, int inlen, int outlen)
{
    OVERLAPPED ov;
    ANSWER a;
    unsigned long inb[4] = { 0x11223344, 0, 0, 0 };
    unsigned long outb[4] = { 0, 0, 0, 0 };

    memset(&a, 0, sizeof(a));
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (ov.hEvent == NULL) {
        printf("KU ioctl %s event error=%lu\n", tag, GetLastError());
        return a;
    }
    a.ok = DeviceIoControl(h, code, inb, (DWORD)inlen, outb, (DWORD)outlen, &a.got, &ov);
    if (!a.ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, 120000) != WAIT_OBJECT_0) {
            printf("KU ioctl %s timeout\n", tag);
            Drain(h, &ov, tag);
            CloseHandle(ov.hEvent);
            return a;
        }
        a.ok = GetOverlappedResult(h, &ov, &a.got, FALSE);
    }
    if (!a.ok)
        a.err = GetLastError();
    a.done = 1;
    a.out0 = outb[0];
    printf("KU ioctl %s ok=%d error=%lu bytes=%lu out0=%lx\n", tag, (int)a.ok, a.err, a.got, a.out0);
    CloseHandle(ov.hEvent);
    return a;
}

/* the answers the client must give: a group succeeds with no data; the request group returns four bytes 0xA5A5A5A5;
   an unknown code is refused with STATUS_INVALID_DEVICE_REQUEST (ERROR_INVALID_FUNCTION). Each wrong answer counts. */
static int Must(HANDLE h, const char *tag, DWORD code)
{
    ANSWER a = Ioctl(h, tag, code, 0, 0);
    return !(a.done && a.ok && a.got == 0);
}

static int Refused(HANDLE h, const char *tag, DWORD code)
{
    ANSWER a = Ioctl(h, tag, code, 0, 0);
    return !(a.done && !a.ok && a.err == ERROR_INVALID_FUNCTION);
}

static int Run1(void)
{
    HANDLE h = Open(KC_USERPATH, FILE_FLAG_OVERLAPPED);
    HANDLE c;
    OVERLAPPED pend;
    DWORD got = 0;
    unsigned long inb[4] = { 1, 2, 3, 4 };
    unsigned long outb[4];
    int bad = 0, pending = 0;
    ANSWER r;

    if (h == INVALID_HANDLE_VALUE) {
        printf("KU open error=%lu\n", GetLastError());
        return 1;
    }
    printf("KU open ok\n");
    bad += Must(h, "fileobj", KC_IOCTL_FILEOBJ);
    r = Ioctl(h, "request", KC_IOCTL_REQUEST, 8, 8);
    bad += !(r.done && r.ok && r.got == 4 && r.out0 == 0xA5A5A5A5UL);
    bad += Must(h, "timer", KC_IOCTL_TIMER);
    bad += Must(h, "queue", KC_IOCTL_QUEUE);
    bad += Must(h, "target", KC_IOCTL_TARGET);
    bad += Must(h, "idle", KC_IOCTL_IDLE);
    bad += Refused(h, "unknown", KC_CODE(99));

    /* a request parked in the manual queue by one IOCTL, taken and completed by a second with four bytes 0x5A5A5A5A;
       a parked request that is not completed is cancelled and drained before its OVERLAPPED and buffers go */
    memset(&pend, 0, sizeof(pend));
    pend.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    memset(outb, 0, sizeof(outb));
    if (pend.hEvent == NULL) {
        printf("KU ioctl pend event error=%lu\n", GetLastError());
        bad++;
    } else {
        if (DeviceIoControl(h, KC_IOCTL_PEND, inb, 4, outb, 4, &got, &pend))
            printf("KU ioctl pend completed-at-once\n");
        else if (GetLastError() == ERROR_IO_PENDING)
            pending = 1;
        else
            printf("KU ioctl pend error=%lu\n", GetLastError());
        if (!pending)
            bad++;
        Sleep(1000);
        bad += Must(h, "take", KC_IOCTL_TAKE);
        if (pending) {
            if (WaitForSingleObject(pend.hEvent, 20000) == WAIT_OBJECT_0 && GetOverlappedResult(h, &pend, &got, FALSE)) {
                printf("KU ioctl pend completed bytes=%lu\n", got);
                if (got != 4 || outb[0] != 0x5A5A5A5AUL) {
                    printf("KU ioctl pend wrong-data out0=%lx\n", outb[0]);
                    bad++;
                }
            } else {
                printf("KU ioctl pend not-completed\n");
                Drain(h, &pend, "pend");
                bad++;
            }
        }
        CloseHandle(pend.hEvent);
    }

    c = Open(KC_CTLPATH, FILE_FLAG_OVERLAPPED);
    if (c == INVALID_HANDLE_VALUE) {
        printf("KU open control error=%lu\n", GetLastError());
        bad++;
    } else {
        bad += Must(c, "ctlping", KC_IOCTL_CTLPING);
        bad += Refused(c, "ctlunknown", KC_CODE(98));
        CloseHandle(c);
    }
    bad += Must(h, "check", KC_IOCTL_CHECK);
    CloseHandle(h);
    if (bad) {
        printf("KU run1 failed wrong-answers=%d\n", bad);
        return 1;
    }
    printf("KU run1 done\n");
    return 0;
}

/* run2's six requests: each its own OVERLAPPED, buffer and byte count, static so that they outlive the process's
   last instruction */
static OVERLAPPED g_ov[6];
static unsigned char g_buf[6][16];
static DWORD g_got[6];

/* one of run2's requests must be left pending: accepted with ERROR_IO_PENDING */
static int Pending(const char *tag, BOOL ok)
{
    DWORD err = ok ? 0 : GetLastError();

    if (ok) {
        printf("KU %s completed-at-once\n", tag);
        return 1;
    }
    if (err != ERROR_IO_PENDING) {
        printf("KU %s error=%lu\n", tag, err);
        return 1;
    }
    return 0;
}

/* The system cancels all six requests at process exit. EvtIoCanceledOnQueue runs only for the two IOCTLs
   forwarded to the manual queue. The held read gets its cancel routine. The framework cancels the queued
   second read and the two writes without a driver callback. */
static int Run2(void)
{
    HANDLE h = Open(KC_USERPATH, FILE_FLAG_OVERLAPPED);
    static const char *const tags[6] = { "read0", "read1", "write0", "write1", "pend0", "pend1" };
    int i, bad = 0, still = 0;

    if (h == INVALID_HANDLE_VALUE) {
        printf("KU open error=%lu\n", GetLastError());
        return 1;
    }
    for (i = 0; i < 6; i++) {
        g_ov[i].hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
        if (g_ov[i].hEvent == NULL) {
            printf("KU event error=%lu\n", GetLastError());
            return 1;
        }
    }
    /* two reads: the first is held by the driver (sequential queue), the second waits behind it */
    bad += Pending(tags[0], ReadFile(h, g_buf[0], 8, &g_got[0], &g_ov[0]));
    Sleep(500);
    bad += Pending(tags[1], ReadFile(h, g_buf[1], 8, &g_got[1], &g_ov[1]));
    /* two writes wait in the stopped parallel queue */
    bad += Pending(tags[2], WriteFile(h, g_buf[2], 8, &g_got[2], &g_ov[2]));
    bad += Pending(tags[3], WriteFile(h, g_buf[3], 8, &g_got[3], &g_ov[3]));
    /* two IOCTLs parked in the manual queue */
    bad += Pending(tags[4], DeviceIoControl(h, KC_IOCTL_PEND, g_buf[4], 8, g_buf[4], 8, &g_got[4], &g_ov[4]));
    bad += Pending(tags[5], DeviceIoControl(h, KC_IOCTL_PEND, g_buf[5], 8, g_buf[5], 8, &g_got[5], &g_ov[5]));
    Sleep(1000);
    bad += Must(h, "state", KC_IOCTL_STATE);
    bad += Must(h, "arm", KC_IOCTL_ARM);
    bad += Must(h, "check", KC_IOCTL_CHECK);
    printf("KU arm done\n");
    Sleep(1500);
    /* every one of the six must still be pending now */
    for (i = 0; i < 6; i++) {
        DWORD got = 0;
        if (!GetOverlappedResult(h, &g_ov[i], &got, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE)
            still++;
        else {
            printf("KU %s no-longer-pending\n", tags[i]);
            bad++;
        }
    }
    if (bad)
        printf("KU run2 failed wrong-answers=%d\n", bad);
    printf("KU run2 ending with %d requests pending\n", still);
    fflush(stdout);
    ExitProcess(bad ? 1 : 0);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && _stricmp(argv[1], "install") == 0)
        return Install(argv[2], argc >= 4 ? argv[3] : KC_HWID);
    if (argc >= 2 && _stricmp(argv[1], "disable") == 0)
        return Change(DICS_DISABLE, argc >= 3 ? argv[2] : KC_HWID);
    if (argc >= 2 && _stricmp(argv[1], "enable") == 0)
        return Change(DICS_ENABLE, argc >= 3 ? argv[2] : KC_HWID);
    if (argc >= 2 && _stricmp(argv[1], "remove") == 0)
        return Remove(argc >= 3 ? argv[2] : KC_HWID);
    if (argc >= 2 && _stricmp(argv[1], "run1") == 0)
        return Run1();
    if (argc >= 2 && _stricmp(argv[1], "run2") == 0)
        return Run2();
    if (argc >= 3 && _stricmp(argv[1], "svc") == 0)
        return Svc(argv[2]);
    if (argc >= 3 && _stricmp(argv[1], "wait") == 0) {
        Sleep((DWORD)atoi(argv[2]) * 1000UL);
        return 0;
    }
    printf("usage: KCONFD install <inf> [hwid] | disable | enable | remove [hwid] | run1 | run2 | svc <name> | wait <s>\n");
    return 2;
}
