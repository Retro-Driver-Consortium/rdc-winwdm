"""The driver host's own RtlRaiseException of NT 3.1 and 3.5: the dispatcher
as WDMHOST.SYS builds it (kernel/wkseh_disp.c, WK_HOST) under
qa/wkseh_disp_test.c, the start's check on a thread of the host's own, and
what the import is bound to on each release (host/hwdm.c, host/hexport.c),
with altered copies (design record 0185, section 3.4). The entry itself,
kernel/wkseh.asm's, runs in qa/sehw32.c on the build host (build_msvc.py,
selftest).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
MASK = "#ifdef WK_HOST\n#define WK_SEH_FLAGS_MASK 0x00060fd7U"
DISPATCH = (
    ("the mask of a later NT", "wkseh_disp.h", MASK, MASK.replace("00060fd7", "001e0fd7"), "NT 3.1's mask of the flags"),
    ("no bound above", "wkseh_disp.c", "if (c[ESP] > WkSehBase() - 0x20) WkSehInvalidContext", "if (0) WkSehInvalidContext",
     "reject an ESP at the stack's base"),
    ("the unwind answered as a nested raise", "wkseh_disp.c",
     "    if (((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWIND_FLAGS) return WK_SEH_CONTINUE_SEARCH;\n    *(void **)dispatcher = "
     "((WK_SEH_WRAP *)frame)->Establisher;\n    return WK_SEH_NESTED;",
     "    (void)record;\n    *(void **)dispatcher = ((WK_SEH_WRAP *)frame)->Establisher;\n    return WK_SEH_NESTED;",
     "an unwind passes the dispatcher's own registration"),
    ("dispatched whatever the start's check said", "wkseh_disp.c", "    if (!WkSehActive()) WkSehUnhandled(record);\n    if (WkSehDispatchContinue",
     "    if (WkSehDispatchContinue", "no chain to walk"),
    ("the dispatcher's own raises past the entry's checks", "wkseh_disp.c", "#define WK_SEH_RAISE_AGAIN WkHostRaiseException",
     "#define WK_SEH_RAISE_AGAIN WkRtlRaiseException", "that raise goes by the host's entry"),
)
# The start's check: its thread, run late, has ended before the start goes on,
# since a start that fails after it lets the image go.
START = r"""
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include "hpure.h"
#define VOID void
#define NTAPI
#define TRUE 1
#define FALSE 0
#define THREAD_ALL_ACCESS 0x1f03ff
#define STATUS_SUCCESS 0
#define NT_SUCCESS(s) ((s) >= 0)
typedef int BOOLEAN, NTSTATUS;
typedef unsigned int ULONG;
typedef void *PVOID, *HANDLE;
typedef VOID (*ROUTINE)(PVOID);
typedef NTSTATUS (*CREATE_THREAD)(HANDLE *, ULONG, PVOID, HANDLE, PVOID, ROUTINE, PVOID);
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)
static int WhNtVersion, made, joined, closes, noObject, noThread, follows[2];
static volatile int imageGone, ended;
static unsigned long WkSehHostReady;
static pthread_t thread_, starter;
static void WhLog(const char *format, const char *what) { (void)format; (void)what; }
static BOOLEAN raiseFollows(VOID) { return follows[!pthread_equal(pthread_self(), starter)]; }
#define PsTerminateSystemThread(s) do { ended = 1; return; } while (0)
static ROUTINE late;
/* The new thread is not run for a while. */
static void *begin(void *context) { usleep(50000); CHECK(!imageGone); late(context); return NULL; }
static NTSTATUS create(HANDLE *handle, ULONG access, PVOID a, HANDLE b, PVOID c, ROUTINE routine, PVOID context)
{
    (void)access; (void)a; (void)b; (void)c;
    if (noThread) return -1;
    late = routine;
    CHECK(!pthread_create(&thread_, NULL, begin, context));
    ++made;
    *handle = (HANDLE)4;
    return STATUS_SUCCESS;
}
static long ownReference(void *context, void *handle, void **object)
{ (void)context; CHECK(handle == (HANDLE)4); if (noObject) return -1; *object = &thread_; return 0; }
static void ownWaitObject(void *context, void *object) { (void)context; CHECK(object == &thread_); pthread_join(thread_, NULL); ++joined; }
static void ownWaitHandle(void *context, void *handle) { (void)context; CHECK(handle == (HANDLE)4); pthread_join(thread_, NULL); ++joined; }
static void ownClose(void *context, void *handle) { (void)context; CHECK(handle == (HANDLE)4); ++closes; }
ROUTINES
static unsigned long start(int version, int first, int second)
{
    WhNtVersion = version;
    follows[0] = first;
    follows[1] = second;
    WkSehHostReady = 0;
    ended = made = joined = closes = 0;
    raiseInit(create);
    /* The start fails after this: the image goes, and with it the routine. */
    imageGone = 1;
    usleep(100000);
    imageGone = 0;
    return WkSehHostReady;
}
int main(void)
{
    alarm(30);
    starter = pthread_self();
    CHECK(start(0x0310, 1, 1) && made == 1 && joined == 1 && ended && closes == 1);
    CHECK(start(0x0350, 1, 1) && joined == 1);
    CHECK(!start(0x0350, 1, 0) && joined == 1 && ended);        /* FS does not follow the second */
    CHECK(!start(0x0310, 0, 1) && !made);
    CHECK(!start(0x0351, 1, 1) && !made);
    noObject = 1;                       /* waited for by its handle */
    CHECK(start(0x0310, 1, 1) && joined == 1 && closes == 1);
    noObject = 0;
    noThread = 1;
    CHECK(!start(0x0310, 1, 1) && !joined);
    puts("host_raise_test: the start's check leaves no thread behind a start that fails");
    return 0;
}
"""
STARTS = (
    ("the start not waiting for its thread", "        WhOwnThreadEnd(&raiseThreadOps, &thread);\n", "", "!imageGone"),
    ("the second thread's answer not looked at", "        if (raiseThreadFollows) WkSehHostReady = 1;", "        WkSehHostReady = 1;",
     "!start(0x0350, 1, 0)"),
)
BIND = r"""
#include <stdio.h>
#include <string.h>
#define VOID void
#define __stdcall
typedef void *PVOID;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
static int WhNtVersion, native, entry, wrapper;
#define WkHostRaiseException (&entry)
__attribute__((unused)) static int sameImport(const char *a, const char *b) { return !strcmp(a, b); }
static PVOID real(const char *name) { return WhNtVersion >= 0x0400 && !strcmp(name, "RtlRaiseException") ? &native : NULL; }
static PVOID fallback(const char *name) { return !strcmp(name, "RtlRaiseException") ? &wrapper : NULL; }
ROUTINE
static PVOID bind(const char *name)
{
    PVOID p;
    if ((p = real(name))) return p;
LINE
    return fallback(name);
}
int main(void)
{
    static const struct { int Version; PVOID Want; } rows[] = {
        { 0x0310, &entry }, { 0x0350, &entry }, { 0x0351, &wrapper }, { 0x0400, &native } };
    unsigned i;
    for (i = 0; i < 4; ++i) {
        WhNtVersion = rows[i].Version;
        if (bind("RtlRaiseException") != rows[i].Want) { printf("NT %x: bound elsewhere\n", WhNtVersion); return 1; }
        if (bind("RtlUnwind")) { printf("NT %x: RtlUnwind is the kernel's\n", WhNtVersion); return 1; }
    }
    puts("host_raise_test: RtlRaiseException bound to the assembly's entry on NT 3.1 and 3.5 alone");
    return 0;
}
"""


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    names = ("wkseh.h", "wkseh_disp.h", "wkseh_disp.c")
    with tempfile.TemporaryDirectory(prefix="host-raise-") as temporary:
        temporary = Path(temporary)
        for folder in ("kernel", "qa"):
            (temporary / folder).mkdir()
        test = temporary / "qa/wkseh_disp_test.c"
        test.write_text((SRC / "qa/wkseh_disp_test.c").read_text(encoding="ascii"), encoding="ascii")
        binary = temporary / "test"

        def dispatcher(altered=None, before="", after=""):
            for name in names:
                text = (SRC / "kernel" / name).read_text(encoding="ascii")
                if name == altered:
                    assert text.count(before) == 1, before
                    text = text.replace(before, after)
                (temporary / "kernel" / name).write_text(text, encoding="ascii")
            subprocess.run([*cc, "-m32", "-DWK_HOST_TEST", "-DWK_HOST", "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                            "-I" + str(temporary / "kernel"), str(test), "-o", str(binary)], check=True, timeout=60)
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)

        result = dispatcher()
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for name, file, before, after, diagnostic in DISPATCH:
            result = dispatcher(file, before, after)
            assert result.returncode == 1 and diagnostic in result.stdout, (name, result)

        hwdm = (SRC / "host/hwdm.c").read_text(encoding="ascii")
        export = (SRC / "host/hexport.c").read_text(encoding="ascii")
        start = hwdm[hwdm.index("static BOOLEAN raiseThreadFollows;"):hwdm.index("/* The assembly's own entry, not a routine of C")]

        def started(text):
            (temporary / "start.c").write_text(START.replace("ROUTINES", text), encoding="ascii")
            subprocess.run([*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread", "-I" + str(SRC / "host"),
                            str(temporary / "start.c"), "-o", str(binary)], check=True, timeout=60)
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)

        result = started(start)
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for name, before, after, diagnostic in STARTS:
            assert start.count(before) == 1, name
            result = started(start.replace(before, after))
            assert result.returncode == 1 and diagnostic in result.stdout, (name, result)
        routine = re.search(r"^PVOID WhRaiseRoutine\(VOID\)\n\{.*?^\}", hwdm, re.M | re.S)[0]
        line = re.search(r'^        if \(sameImport\(name, "RtlRaiseException"\).*\n', export, re.M)[0]
        assert export.index('p = real("ntoskrnl.exe", name, usbdTable)') < export.index(line) < \
            export.index("p = lookup(WhKernelFallback5, name)")

        def bound(routine, line):
            (temporary / "bind.c").write_text(BIND.replace("ROUTINE", routine).replace("LINE", line), encoding="ascii")
            subprocess.run([*cc, "-std=c99", "-Wall", "-Werror", str(temporary / "bind.c"), "-o", str(binary)], check=True, timeout=60)
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)

        result = bound(routine, line)
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for altered in ((routine, ""), (routine.replace("(PVOID)WkHostRaiseException", "(PVOID)&wrapper"), line),
                        (routine.replace(" || WhNtVersion == 0x0350", ""), line), (routine.replace("0x0350", "0x0351"), line)):
            text, use = altered
            if not use:
                text += "\nPVOID (*unused)(VOID) = WhRaiseRoutine;\n"
            result = bound(text, use)
            assert result.returncode == 1 and "bound elsewhere" in result.stdout, result
    print("host_raise_test: %d altered copies caught" % (len(DISPATCH) + len(STARTS) + 4))


if __name__ == "__main__":
    main()
