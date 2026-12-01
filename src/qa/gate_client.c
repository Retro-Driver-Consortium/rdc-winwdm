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
    printf("usage: GATETEST version | echo | control | fill | timer | hold | holdclose | threads | two | reuse | child | childhold |"
        " interfaces | nodes | remove (see gate_client.c)\n");
    return 2;
}
