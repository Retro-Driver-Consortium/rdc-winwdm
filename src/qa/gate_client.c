/* GATETEST.EXE - the client of the gateway's guest readings (design record
 * 0029, sections 3.9 and 5): sends WINWDM.386's gateway controls through
 * \\.\WDMKIT on Windows 95 and prints each answer and error.
 *   GATETEST version
 *   GATETEST echo <name> [text]           open, WKGATE_ECHO, close
 *   GATETEST control <name> <code> <hex input> <output bytes>
 *   GATETEST fill <name> <count> <bytes>  WKGATE_FILL (out-direct)
 *   GATETEST timer <name> <ms>            WKGATE_TIMER, the time it took
 *   GATETEST hold <name>                  WKGATE_HOLD, cancelled at 30 s
 *   GATETEST holdclose <name>             WKGATE_HOLD, its handle closed by a second thread after 2 s
 *   GATETEST threads <name>               two threads with a held control each
 *   GATETEST two <name> <name|interface>  two handles bound at once, each echoed
 *   GATETEST reuse <name>                 a handle closed and a new one opened and bound
 *   GATETEST child <name>                 a child process binds a handle and ends without closing
 *   GATETEST childhold <name>             a child process holds WKGATE_HOLD on a second thread and ends
 *                                         (ExitProcess) with the control still pending
 *   GATETEST interfaces <guid> [all]      the interfaces of a class
 *   GATETEST nodes                        the nodes stage 2 hosts
 *   GATETEST remove <device id>           a node removed safely
 *   GATETEST stream <name> read|write <frames> <bytes> [now|<ms>|hold] [past] [input] [bad]
 *                                         IOCTL_KS_READ_STREAM or _WRITE_STREAM with this program's own
 *                                         header array and frames (record 0029 section 3.12); prints
 *                                         STREAM PASS / STREAM FAIL lines
 *   GATETEST streamkernel <name>          a frame at a system address: refused by the gateway (87)
 *   GATETEST streamaccess <name>          a read on a handle opened for writing only: refused (5)
 *   GATETEST childstream <name>           a child process blocks in a held stream read and ends
 *                                         (ExitProcess from a second thread); then a read works again
 *   GATETEST streamexit <name>            the child side of childstream (started by it, not by hand)
 * The names are what follows \\.\ in a CreateFile on Windows 98.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wk_gate.h"

#define WKGATE_ECHO  ((0x22UL << 16) | (0x8C0UL << 2) | 0)
#define WKGATE_FILL  ((0x22UL << 16) | (0x8C1UL << 2) | 2)
#define WKGATE_TIMER ((0x22UL << 16) | (0x8C2UL << 2) | 0)
#define WKGATE_HOLD  ((0x22UL << 16) | (0x8C3UL << 2) | 0)
/* XP DDK inc/crt/ks.h: METHOD_NEITHER, read and write access */
#define KS_READ_STREAM  ((0x2FUL << 16) | (1UL << 14) | (0x005UL << 2) | 3)
#define KS_WRITE_STREAM ((0x2FUL << 16) | (2UL << 14) | (0x004UL << 2) | 3)

/* KSSTREAM_HEADER, x86 layout, 48 bytes (gate_drv.c has the same). */
typedef struct {
    DWORD Size, TypeSpecificFlags;
    LONGLONG PresentationTime;
    DWORD Numerator, Denominator;
    LONGLONG Duration;
    DWORD FrameExtent, DataUsed;
    void *Data;
    DWORD OptionsFlags;
} STREAM_HEADER;

#define REPORT_USER_MODE       0x01UL
#define REPORT_ARRAY_LOCKED    0x02UL
#define REPORT_FRAME_LOCKED    0x04UL
#define REPORT_OUTSIDE_ASKED   0x08UL
#define REPORT_OUTSIDE_REFUSED 0x10UL
#define REPORT_PENDED          0x20UL
#define REPORT_TAG             0x57470000UL
#define STREAM_MAX             16
#define STREAM_GAP             0x3000UL   /* two pages at least between frames, none of them locked */

static char self[MAX_PATH];

static HANDLE kit(void)
{
    HANDLE h = CreateFile("\\\\.\\WDMKIT", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) printf("WDMKIT not open, error %lu\n", GetLastError());
    return h;
}

/* \\.\WDMKIT opened and bound to name; INVALID_HANDLE_VALUE on failure. */
static HANDLE gateOpen(const char *name, DWORD access)
{
    struct { DWORD Access; char Name[WK_GATE_NAME_CHARS + 1]; } q;
    DWORD got = 0, n = (DWORD)strlen(name);
    HANDLE h = kit();
    if (h == INVALID_HANDLE_VALUE) return h;
    if (n > WK_GATE_NAME_CHARS) n = WK_GATE_NAME_CHARS;
    q.Access = access;
    memcpy(q.Name, name, n);
    q.Name[n] = 0;
    if (!DeviceIoControl(h, WK_GATE_OPEN, &q, sizeof(DWORD) + n + 1, NULL, 0, &got, NULL)) {
        printf("open %s: error %lu\n", name, GetLastError());
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    printf("open %s: bound (handle %08lx)\n", name, (DWORD)h);
    return h;
}

static BOOL gateInterface(char *name, DWORD capacity)
{
    const WK_GATE_INTERFACES_REQUEST request = {0x6c2e7a31, 0x4d0b, 0x4f57,
        {0x9a,0x3e,0x57,0x47,0x4b,0x47,0x41,0x54}, 0};
    HANDLE h = kit();
    DWORD got;
    BOOL ok;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = DeviceIoControl(h, WK_GATE_INTERFACES, (void *)&request, sizeof(request),
                         name, capacity, &got, NULL);
    CloseHandle(h);
    return ok && got > 2 && got <= capacity && name[0] && !name[got - 1];
}

static void gateClose(HANDLE h)
{
    DWORD got = 0;
    if (!DeviceIoControl(h, WK_GATE_CLOSE, NULL, 0, NULL, 0, &got, NULL))
        printf("close: WK_GATE_CLOSE error %lu\n", GetLastError());
    CloseHandle(h);
}

static int echo(HANDLE h, const char *text)
{
    char out[160];
    DWORD got = 0;
    memset(out, 0, sizeof(out));
    if (!DeviceIoControl(h, WKGATE_ECHO, (PVOID)text, (DWORD)strlen(text), out, sizeof(out) - 1, &got, NULL)) {
        printf("echo: error %lu\n", GetLastError());
        return 1;
    }
    printf("echo: %lu bytes: %s\n", got, out);
    return 0;
}

static DWORD WINAPI holdThread(LPVOID context)
{
    HANDLE h = context;
    DWORD got = 0, start = GetTickCount();
    char out[4];
    BOOL ok = DeviceIoControl(h, WKGATE_HOLD, NULL, 0, out, sizeof(out), &got, NULL);
    printf("hold on %08lx: %s, error %lu, after %lu ms\n", (DWORD)h, ok ? "completed" : "failed",
        ok ? 0 : GetLastError(), GetTickCount() - start);
    return 0;
}

static DWORD WINAPI closeLater(LPVOID context)
{
    Sleep(2000);
    printf("second thread: closing the handle\n");
    gateClose((HANDLE)context);
    return 0;
}

static void hex(const unsigned char *p, DWORD n)
{
    DWORD i;
    for (i = 0; i < n; ++i) printf("%02x", p[i]);
    printf("\n");
}

static int failures;

static void verdict(int pass, const char *what, DWORD value)
{
    printf("STREAM %s %s (%08lx)\n", pass ? "PASS" : "FAIL", what, value);
    if (!pass) ++failures;
}

/* when: 0 at once, -1 held, else ms. Each frame sits in its own pages with
 * unlocked pages between, the first at a page offset of 800h, so frames
 * cross page boundaries. */
static int streamRun(HANDLE h, BOOL read, DWORD count, DWORD bytes, LONGLONG when, BOOL past, BOOL input, BOOL bad,
                     DWORD *error)
{
    STREAM_HEADER headers[STREAM_MAX];
    DWORD stride = (bytes + STREAM_GAP + 0xFFF) & ~0xFFFUL, got = 0xFFFFFFFF, i, j, start, took, want;
    unsigned char *base;
    BOOL ok;
    void *frames[STREAM_MAX];
    if (!count || count > STREAM_MAX || !bytes || bytes > 0x100000UL) {
        printf("stream: FAIL frames 1 to %u of 1 to 1048576 bytes\n", STREAM_MAX);
        return 2;
    }
    base = VirtualAlloc(NULL, count * stride + 0x1000, MEM_COMMIT, PAGE_READWRITE);
    if (!base) {
        printf("stream: VirtualAlloc error %lu\n", GetLastError());
        return 2;
    }
    memset(base, '.', count * stride + 0x1000);   /* every page present, the unlocked ones too */
    memset(headers, 0, sizeof(headers));
    for (i = 0; i < count; ++i) {
        headers[i].Size = sizeof(STREAM_HEADER);
        headers[i].FrameExtent = bytes;
        headers[i].Data = frames[i] = base + 0x800 + i * stride;
        if (!read) {
            headers[i].DataUsed = bytes;
            memset(headers[i].Data, 'W', bytes);
            if (bad && i == count - 1) ((unsigned char *)headers[i].Data)[bytes / 2] = 'X';
        }
    }
    headers[0].Duration = when;
    if (past) headers[0].TypeSpecificFlags = 1;
    want = count * sizeof(STREAM_HEADER);
    start = GetTickCount();
    if (input) ok = DeviceIoControl(h, read ? KS_READ_STREAM : KS_WRITE_STREAM, headers, want, NULL, 0, &got, NULL);
    else ok = DeviceIoControl(h, read ? KS_READ_STREAM : KS_WRITE_STREAM, NULL, 0, headers, want, &got, NULL);
    took = GetTickCount() - start;
    *error = ok ? 0 : GetLastError();
    printf("stream %s %lu x %lu (%s, %s): %s, error %lu, %lu bytes, after %lu ms\n", read ? "read" : "write", count,
        bytes, input ? "input array" : "output array", when == 0 ? "now" : when == -1 ? "held" : "timed",
        ok ? "completed" : "failed", *error, got, took);
    if (ok && read) {
        for (i = 0; i < count; ++i) {
            DWORD same = 0;
            const unsigned char *d = frames[i];
            verdict(headers[i].Data == frames[i] && headers[i].Size == sizeof(STREAM_HEADER) &&
                    headers[i].FrameExtent == bytes, "header's own fields kept", (DWORD)headers[i].Data);
            for (j = 0; j < bytes; ++j) if (d[j] == (unsigned char)('a' + i)) ++same;
            printf("stream header %lu: DataUsed %lu, OptionsFlags %08lx, %lu of %lu bytes '%c', byte before %02x, after %02x\n",
                i, headers[i].DataUsed, headers[i].OptionsFlags, same, bytes, 'a' + (int)i, d[-1], d[bytes]);
            verdict(same == bytes && d[-1] == '.' && d[bytes] == '.', "frame written in place, nothing around it", same);
            verdict(headers[i].DataUsed == bytes, "DataUsed written back to the program's header", headers[i].DataUsed);
            want = REPORT_TAG | REPORT_USER_MODE | REPORT_ARRAY_LOCKED | REPORT_FRAME_LOCKED;
            verdict((headers[i].OptionsFlags & want) == want, "UserMode IRP, array and frame probed by the driver",
                headers[i].OptionsFlags);
            verdict(!(headers[i].OptionsFlags & REPORT_PENDED) == (when == 0), "pended as asked", headers[i].OptionsFlags);
        }
        if (past) verdict((headers[0].OptionsFlags & (REPORT_OUTSIDE_ASKED | REPORT_OUTSIDE_REFUSED)) ==
                          (REPORT_OUTSIDE_ASKED | REPORT_OUTSIDE_REFUSED),
                          "a probe past the locked frame refused", headers[0].OptionsFlags);
        verdict(got == count * sizeof(STREAM_HEADER), "count is the array's length", got);
    }
    if (when > 0 && when != -1) verdict(ok && took + 500 >= (DWORD)when, "timed read waited past the time", took);
    VirtualFree(base, 0, MEM_RELEASE);
    return ok ? 0 : 1;
}

static DWORD WINAPI exitLater(LPVOID context)
{
    (void)context;
    Sleep(3000);
    printf("child: second thread ending the process with the stream read held\n");
    fflush(stdout);
    ExitProcess(0);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE h, h2;
    DWORD got = 0, i;
    const char *what = argc > 1 ? argv[1] : "";
    GetModuleFileName(NULL, self, sizeof(self));
    if (!stricmp(what, "version")) {
        WK_GATE_INFO info;
        if ((h = kit()) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, WK_GATE_VERSION, NULL, 0, &info, sizeof(info), &got, NULL)) {
            printf("version: error %lu (no gateway)\n", GetLastError());
            return 1;
        }
        printf("version %lu, buffer %lu, requests %lu, handles %lu\n", info.Version, info.MaxBuffer, info.MaxRequests,
            info.MaxHandles);
        CloseHandle(h);
        return 0;
    }
    if (!stricmp(what, "echo") && argc > 2) {
        int r;
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        r = echo(h, argc > 3 ? argv[3] : "gate");
        gateClose(h);
        return r;
    }
    if (!stricmp(what, "control") && argc > 5) {
        unsigned char in[256], *out;
        DWORD code = strtoul(argv[3], NULL, 16), n = 0, outBytes = strtoul(argv[5], NULL, 0);
        const char *p = argv[4];
        while (p[0] && p[1] && n < sizeof(in)) {
            char two[3];
            two[0] = p[0]; two[1] = p[1]; two[2] = 0;
            in[n++] = (unsigned char)strtoul(two, NULL, 16);
            p += 2;
        }
        out = malloc(outBytes + 1);
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, code, in, n, out, outBytes, &got, NULL)) printf("control %08lx: error %lu\n", code, GetLastError());
        else {
            printf("control %08lx: %lu bytes: ", code, got);
            hex(out, got);
        }
        gateClose(h);
        return 0;
    }
    if (!stricmp(what, "fill") && argc > 4) {
        DWORD count = strtoul(argv[3], NULL, 0), bytes = strtoul(argv[4], NULL, 0);
        char *out = malloc(bytes + 1);
        memset(out, '.', bytes);
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, WKGATE_FILL, &count, sizeof(count), out, bytes, &got, NULL))
            printf("fill: error %lu\n", GetLastError());
        else {
            DWORD filled = 0;
            for (i = 0; i < bytes; ++i) if (out[i] == 'G') ++filled;
            printf("fill: %lu bytes answered, %lu bytes G, last byte %c\n", got, filled, bytes ? out[bytes - 1] : '-');
        }
        gateClose(h);
        return 0;
    }
    if (!stricmp(what, "timer") && argc > 3) {
        DWORD ms = strtoul(argv[3], NULL, 0), start;
        char out[4];
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        start = GetTickCount();
        if (!DeviceIoControl(h, WKGATE_TIMER, &ms, sizeof(ms), out, sizeof(out), &got, NULL))
            printf("timer: error %lu\n", GetLastError());
        else printf("timer: completed after %lu ms (asked %lu)\n", GetTickCount() - start, ms);
        gateClose(h);
        return 0;
    }
    if (!stricmp(what, "hold") && argc > 2) {
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        holdThread(h);
        gateClose(h);
        return 0;
    }
    if (!stricmp(what, "holdclose") && argc > 2) {
        DWORD id;
        HANDLE t;
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        t = CreateThread(NULL, 0, closeLater, h, 0, &id);
        holdThread(h);
        WaitForSingleObject(t, INFINITE);
        return 0;
    }
    if (!stricmp(what, "threads") && argc > 2) {
        DWORD id;
        HANDLE t[2];
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        if ((h2 = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        t[0] = CreateThread(NULL, 0, holdThread, h, 0, &id);
        t[1] = CreateThread(NULL, 0, holdThread, h2, 0, &id);
        WaitForMultipleObjects(2, t, TRUE, INFINITE);
        gateClose(h);
        gateClose(h2);
        return 0;
    }
    if (!stricmp(what, "two") && argc > 3) {
        char name[WK_GATE_NAME_CHARS + 2];
        int failed;
        const char *second = argv[3];
        if (!stricmp(second, "interface")) {
            if (!gateInterface(name, sizeof(name))) return 1;
            second = name;
        }
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        if ((h2 = gateOpen(second, 0)) == INVALID_HANDLE_VALUE) {
            gateClose(h);
            return 1;
        }
        failed = echo(h, "first");
        failed |= echo(h2, "second");
        failed |= echo(h, "first again");
        gateClose(h2);
        gateClose(h);
        return failed;
    }
    if (!stricmp(what, "reuse") && argc > 2) {
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        echo(h, "before");
        CloseHandle(h);                /* no WK_GATE_CLOSE: DIOC_CLOSEHANDLE alone */
        if ((h2 = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        printf("reuse: first %08lx, second %08lx, %s\n", (DWORD)h, (DWORD)h2, h == h2 ? "same number" : "another number");
        echo(h2, "after");
        gateClose(h2);
        return 0;
    }
    if (!stricmp(what, "bindexit") && argc > 2) {
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        echo(h, "child");
        printf("child: ending without closing\n");
        ExitProcess(0);
    }
    if (!stricmp(what, "holdexit") && argc > 2) {
        DWORD id;
        HANDLE worker;
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        if (echo(h, "child-before-hold")) return 1;
        worker = CreateThread(NULL, 0, holdThread, h, 0, &id);
        if (!worker || WaitForSingleObject(worker, 2000) != WAIT_TIMEOUT) {
            printf("child: held worker did not stay blocked\n");
            return 1;
        }
        /* The driver trace must independently prove the control was held. */
        printf("child: exiting with held worker\n");
        ExitProcess(0);
    }
    if ((!stricmp(what, "child") || !stricmp(what, "childhold")) && argc > 2) {
        char line[MAX_PATH + 400];
        STARTUPINFO si;
        PROCESS_INFORMATION pi;
        int held = !stricmp(what, "childhold");
        DWORD status = 1;
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        sprintf(line, "\"%s\" %s %s", self, held ? "holdexit" : "bindexit", argv[2]);
        if (!CreateProcess(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            printf("child: CreateProcess error %lu\n", GetLastError());
            return 1;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &status);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (status) {
            printf("child: exit error %lu\n", status);
            return 1;
        }
        printf("child: ended\n");
        if ((h = gateOpen(argv[2], 0)) == INVALID_HANDLE_VALUE) return 1;
        status = (DWORD)echo(h, held ? "parent-after-hold" : "parent");
        gateClose(h);
        return (int)status;
    }
    if (!stricmp(what, "interfaces") && argc > 2) {
        WK_GATE_INTERFACES_REQUEST q;
        static char list[8192];
        const char *g = argv[2], *s;
        char part[9];
        memset(&q, 0, sizeof(q));
        if (*g == '{') ++g;
        memcpy(part, g, 8); part[8] = 0; q.Data1 = strtoul(part, NULL, 16);
        memcpy(part, g + 9, 4); part[4] = 0; q.Data2 = (unsigned short)strtoul(part, NULL, 16);
        memcpy(part, g + 14, 4); part[4] = 0; q.Data3 = (unsigned short)strtoul(part, NULL, 16);
        for (i = 0; i < 8; ++i) {
            const char *b = g + (i < 2 ? 19 + 2 * i : 24 + 2 * (i - 2));
            part[0] = b[0]; part[1] = b[1]; part[2] = 0;
            q.Data4[i] = (unsigned char)strtoul(part, NULL, 16);
        }
        q.Flags = argc > 3 && !stricmp(argv[3], "all") ? WK_GATE_INCLUDE_NONACTIVE : 0;
        if ((h = kit()) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, WK_GATE_INTERFACES, &q, sizeof(q), list, sizeof(list), &got, NULL)) {
            printf("interfaces: error %lu, %lu bytes needed\n", GetLastError(), got);
            return 1;
        }
        for (s = list; *s; s += strlen(s) + 1) printf("interface: %s\n", s);
        printf("interfaces: %lu bytes\n", got);
        CloseHandle(h);
        return 0;
    }
    if (!stricmp(what, "nodes")) {
        static char buffer[65536];
        WK_GATE_NODES_REPLY *reply = (WK_GATE_NODES_REPLY *)buffer;
        WK_GATE_NODE *node = (WK_GATE_NODE *)(reply + 1);
        static const char *const states[] = { "not started", "started", "stopped", "failed" };
        if ((h = kit()) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, WK_GATE_NODES, NULL, 0, buffer, sizeof(buffer), &got, NULL)) {
            printf("nodes: error %lu\n", GetLastError());
            return 1;
        }
        for (i = 0; i < reply->Count; ++i) {
            printf("node: %s, %s%s, parent %s\n", node[i].DeviceId, node[i].State < 4 ? states[node[i].State] : "?",
                (node[i].Flags & WK_GATE_NODE_REMOVABLE) ? ", removable" : "", node[i].ParentId[0] ? node[i].ParentId : "-");
            /* the capability word where the gateway gives one (design record 0034) */
            if (node[i].Flags & WK_GATE_NODE_CAPS) printf("node: %s, caps %08lX\n", node[i].DeviceId, WK_GATE_NODE_DEVCAP(node[i].Flags));
        }
        printf("nodes: %lu\n", reply->Count);
        CloseHandle(h);
        return 0;
    }
    if (!stricmp(what, "remove") && argc > 2) {
        DWORD configRet = 0xFFFFFFFF;
        if ((h = kit()) == INVALID_HANDLE_VALUE) return 1;
        if (!DeviceIoControl(h, WK_GATE_REMOVE, argv[2], (DWORD)strlen(argv[2]) + 1, &configRet, sizeof(configRet), &got, NULL))
            printf("remove: error %lu, CONFIGRET %lx\n", GetLastError(), configRet);
        else printf("remove: done, CONFIGRET %lx\n", configRet);
        CloseHandle(h);
        return 0;
    }
    if (!stricmp(what, "stream") && argc > 5 && (!stricmp(argv[3], "read") || !stricmp(argv[3], "write"))) {
        BOOL read = !stricmp(argv[3], "read"), past = FALSE, input = FALSE, bad = FALSE;
        LONGLONG when = 0;
        DWORD error = 0;
        int r;
        for (i = 6; i < (DWORD)argc; ++i) {
            if (!stricmp(argv[i], "past")) past = TRUE;
            else if (!stricmp(argv[i], "input")) input = TRUE;
            else if (!stricmp(argv[i], "bad")) bad = TRUE;
            else if (!stricmp(argv[i], "hold")) when = -1;
            else if (!stricmp(argv[i], "now")) when = 0;
            else if (argv[i][0] >= '0' && argv[i][0] <= '9') when = strtoul(argv[i], NULL, 0);
            else {
                printf("STREAM FAIL unknown option %s\n", argv[i]);
                return 1;
            }
        }
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        r = streamRun(h, read, strtoul(argv[4], NULL, 0), strtoul(argv[5], NULL, 0), when, past, input, bad, &error);
        if (bad) verdict(r == 1 && (error == 31 || error == 23), "a write whose frame the driver finds wrong fails (STATUS_DATA_ERROR: 31 through the 95 gateway, 23 on NT)", error);
        else verdict(r == 0, read ? "stream read completed" : "stream write completed", error);
        gateClose(h);
        printf("STREAM RESULT %s (%d failure(s))\n", failures ? "FAIL" : "PASS", failures);
        return failures ? 1 : 0;
    }
    if (!stricmp(what, "streamkernel") && argc > 2) {
        STREAM_HEADER header;
        memset(&header, 0, sizeof(header));
        header.Size = sizeof(header);
        header.FrameExtent = 4096;
        header.Data = (void *)0xC0001000UL;
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        got = 0;
        if (DeviceIoControl(h, KS_READ_STREAM, NULL, 0, &header, sizeof(header), &got, NULL))
            verdict(FALSE, "a frame at a system address refused", 0);
        else verdict(GetLastError() == 87, "a frame at a system address refused (87)", GetLastError());
        gateClose(h);
        printf("STREAM RESULT %s (%d failure(s))\n", failures ? "FAIL" : "PASS", failures);
        return failures ? 1 : 0;
    }
    if (!stricmp(what, "streamaccess") && argc > 2) {
        DWORD error = 0;
        int r;
        if ((h = gateOpen(argv[2], GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        streamRun(h, TRUE, 1, 4096, 0, FALSE, FALSE, FALSE, &error);
        verdict(error == 5, "a read on a handle without read access refused (5)", error);
        error = 0;
        r = streamRun(h, FALSE, 1, 4096, 0, FALSE, FALSE, FALSE, &error);
        verdict(r == 0, "a write on it completes", error);
        gateClose(h);
        printf("STREAM RESULT %s (%d failure(s))\n", failures ? "FAIL" : "PASS", failures);
        return failures ? 1 : 0;
    }
    if (!stricmp(what, "streamexit") && argc > 2) {
        DWORD id, error = 0;
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        if (!CreateThread(NULL, 0, exitLater, NULL, 0, &id)) return 1;
        printf("child: stream read held\n");
        fflush(stdout);
        streamRun(h, TRUE, 2, 6000, -1, FALSE, FALSE, FALSE, &error);
        printf("child: FAIL the held stream read returned before the process ended (error %lu)\n", error);
        return 3;
    }
    if (!stricmp(what, "childstream") && argc > 2) {
        char line[MAX_PATH + 400];
        STARTUPINFO si;
        PROCESS_INFORMATION pi;
        DWORD status = 1, error = 0, start, waited;
        int r;
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        sprintf(line, "\"%s\" streamexit %s", self, argv[2]);
        start = GetTickCount();
        if (!CreateProcess(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            printf("child: CreateProcess error %lu\n", GetLastError());
            return 1;
        }
        waited = WaitForSingleObject(pi.hProcess, 60000);
        GetExitCodeProcess(pi.hProcess, &status);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        verdict(waited == WAIT_OBJECT_0, "the child ended within 60 s with its stream read held", GetTickCount() - start);
        verdict(status == 0, "the child ended by its second thread's ExitProcess", status);
        if ((h = gateOpen(argv[2], GENERIC_READ | GENERIC_WRITE)) == INVALID_HANDLE_VALUE) return 1;
        r = streamRun(h, TRUE, 2, 6000, 0, FALSE, FALSE, FALSE, &error);
        verdict(r == 0, "a stream read after the child's end", error);
        gateClose(h);
        printf("STREAM RESULT %s (%d failure(s))\n", failures ? "FAIL" : "PASS", failures);
        return failures ? 1 : 0;
    }
    printf("usage: GATETEST version | echo | control | fill | timer | hold | holdclose | threads | two | reuse | child | childhold |"
        " interfaces | nodes | remove | stream | streamkernel | streamaccess | childstream (see gate_client.c)\n");
    return 2;
}
