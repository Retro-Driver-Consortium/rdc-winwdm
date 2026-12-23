"""The driver host's side of idle detection: its thread, clock and rundown
(host/hwdm.c) over the shared routines (kernel/wdmpower.c), and the binding
of the two names on each NT release (host/hexport.c, host/hkernel.c), with
altered copies (design record 0185, sections 1.3, 1.6 and 1.7).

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
BASE = r"""
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <ntddk.h>
#include "hpure.h"
#include "wdmsvc.h"
#ifndef STATUS_PROCEDURE_NOT_FOUND
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xc000007aL)
#endif
#ifndef THREAD_ALL_ACCESS
#define THREAD_ALL_ACCESS 0x1f03ff
#endif
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
#define E(name, routine) { name, (PVOID)routine }
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER, gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t change = PTHREAD_COND_INITIALIZER;
static int signalled, threads, ended, joined, noThread, noObject, closes, logged;
static volatile int requests;
static ULONG ticksNow;
static pthread_t made;
VOID NTAPI KeBugCheckEx(ULONG a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d, ULONG_PTR e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; abort(); }
KIRQL WkSvcLock(VOID) { pthread_mutex_lock(&lock); return 0; }
VOID WkSvcUnlock(KIRQL old) { (void)old; pthread_mutex_unlock(&lock); }
PVOID WkSvcAllocate(ULONG bytes) { return calloc(1, bytes); }
VOID WkSvcFree(PVOID p) { free(p); }
ULONG WkSvcIncrement(volatile ULONG *cell) { return ++*cell; }
BOOLEAN WkSvcDeviceRefused(PDEVICE_OBJECT d) { (void)d; return FALSE; }
DEVICE_POWER_STATE WkSvcDevicePowerState(PDEVICE_OBJECT d) { (void)d; return PowerDeviceD0; }
NTSTATUS WkSvcRequestPower(PDEVICE_OBJECT d, DEVICE_POWER_STATE s) { (void)d; CHECK(s == PowerDeviceD3); ++requests; return STATUS_PENDING; }
static void WhLog(const char *format, ...) { (void)format; ++logged; }
#define KeInitializeEvent initEvent
#define KeSetEvent setEvent
#define KeWaitForSingleObject waitEvent
#define KeQueryTickCount queryTicks
#define KeQueryTimeIncrement() 100144
static void initEvent(PKEVENT e, int type, BOOLEAN state) { (void)e; CHECK(type == SynchronizationEvent); signalled = state; }
static void setEvent(PKEVENT e, int boost, BOOLEAN wait)
{
    (void)e; (void)boost; (void)wait;
    pthread_mutex_lock(&gate);
    signalled = 1;
    pthread_cond_broadcast(&change);
    pthread_mutex_unlock(&gate);
}
/* A hundredth of the time asked for passes; the tick count tells all of it. */
static NTSTATUS waitEvent(PKEVENT e, int why, int mode, BOOLEAN alert, PLARGE_INTEGER due)
{
    (void)e; (void)why; (void)mode; (void)alert;
    pthread_mutex_lock(&gate);
    if (!due) while (!signalled) pthread_cond_wait(&change, &gate);
    else if (!signalled) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += (long)(-due->QuadPart);
        until.tv_sec += until.tv_nsec / 1000000000;
        until.tv_nsec %= 1000000000;
        pthread_cond_timedwait(&change, &gate, &until);
        ticksNow += (ULONG)(-due->QuadPart / 100144 + 1);
    }
    signalled = 0;
    pthread_mutex_unlock(&gate);
    return STATUS_SUCCESS;
}
static void queryTicks(PLARGE_INTEGER t) { t->QuadPart = ticksNow; }
#define PsTerminateSystemThread(s) do { ++ended; return; } while (0)
typedef VOID (NTAPI *ROUTINE)(PVOID);
static void *begin(void *routine) { ((ROUTINE)routine)(NULL); return NULL; }
typedef NTSTATUS (NTAPI *CREATE_THREAD)(PHANDLE, ULONG, PVOID, HANDLE, PVOID, ROUTINE, PVOID);
static NTSTATUS NTAPI createThread(PHANDLE handle, ULONG access, PVOID a, HANDLE b, PVOID c, ROUTINE routine, PVOID context)
{
    (void)access; (void)a; (void)b; (void)c; (void)context;
    if (noThread) return STATUS_INSUFFICIENT_RESOURCES;
    CHECK(!pthread_create(&made, NULL, begin, (void *)routine));
    ++threads;
    *handle = (HANDLE)4;
    return STATUS_SUCCESS;
}
static int noRoutine;
static PVOID WhSystemRoutine(const char *name) { CHECK(!strcmp(name, "PsCreateSystemThread")); return noRoutine ? NULL : (PVOID)createThread; }
static long ownReference(void *context, void *handle, void **object)
{ (void)context; CHECK(handle == (HANDLE)4); if (noObject) return STATUS_INSUFFICIENT_RESOURCES; *object = &made; return 0; }
static void join(void) { CHECK(!pthread_join(made, NULL)); ++joined; }
static void ownWaitObject(void *context, void *object) { (void)context; CHECK(object == &made); join(); }
static void ownWaitHandle(void *context, void *handle) { (void)context; CHECK(handle == (HANDLE)4); join(); }
static void ownClose(void *context, void *handle) { (void)context; (void)handle; ++closes; }
static int WhNtVersion;
static VOID NTAPI poSetDeviceBusy(PULONG idle);
#include "hidle_under_test.h"

static int nativeIdle, nativeOther;
static PVOID real(const char *module, const char *name)
{
    CHECK(!strcmp(module, "ntoskrnl.exe"));
    if (WhNtVersion >= 0x0351 && !strcmp(name, "PoRegisterDeviceForIdleDetection")) return &nativeIdle;
    return !strcmp(name, "PoQueryPowerSequence") ? &nativeOther : NULL;
}
static PVOID nt3IrpOverride(const char *name) { (void)name; return NULL; }
static PVOID bind(const char *name)
{
    PVOID p;
BINDING
    return NULL;
}

int main(void)
{
    static const int versions[] = { 0x0310, 0x0350, 0x0351, 0x0400, 0x0500 };
    static DEVICE_OBJECT device;
    PULONG cell;
    unsigned i;
    alarm(30);
    for (i = 0; i < 5; ++i) {
        PVOID idleName, busy;
        WhNtVersion = versions[i];
        idleName = bind("PoRegisterDeviceForIdleDetection");
        busy = bind("PoSetDeviceBusy");
        /* NT 3.51's own export takes two arguments and is not the routine. */
        CHECK(idleName == (WhNtVersion < 0x0400 ? (PVOID)WkPoRegisterDeviceForIdleDetection : (PVOID)&nativeIdle));
        CHECK(busy == (WhNtVersion < 0x0400 ? (PVOID)poSetDeviceBusy : NULL));
        CHECK(bind("PoQueryPowerSequence") == &nativeOther);
    }
    /* No thread: no detection, and nothing to end. */
    noRoutine = 1;
    WkSvcIdleStart();
    noRoutine = 0;
    noThread = 1;
    WkSvcIdleStart();
    CHECK(logged == 2 && !WkPoRegisterDeviceForIdleDetection(&device, 1, 1, PowerDeviceD3));
    WhIdleEnd();
    CHECK(!threads && !joined);
    /* One whose object cannot be referenced is ended at once by its handle. */
    noThread = 0;
    noObject = 1;
    WkSvcIdleStart();
    CHECK(threads == 1 && joined == 1 && ended == 1 && !WkPoRegisterDeviceForIdleDetection(&device, 1, 1, PowerDeviceD3));
    noObject = 0;
    /* It runs, over a tick count that wraps, and is joined once. */
    ticksNow = 0xffffff80u;
    WkSvcIdleStart();
    CHECK(threads == 2 && joined == 1);
    cell = WkPoRegisterDeviceForIdleDetection(&device, 1, 3, PowerDeviceD3);
    CHECK(cell);
    for (i = 0; i < 2000 && !requests; ++i) usleep(1000);
    CHECK(requests == 1 && *cell == 3);
    WhIdleEnd();
    CHECK(joined == 2 && ended == 2);
    WhIdleEnd();
    CHECK(joined == 2 && !WkPoRegisterDeviceForIdleDetection(&device, 1, 1, PowerDeviceD3));
    /* The clock is in milliseconds. */
    {
        ULONG from = WkSvcIdleClock(), passed;
        for (i = 0; i < 1000; ++i) { ++ticksNow; passed = WkSvcIdleClock() - from; }
        CHECK(passed >= 10014 && passed <= 10015);
    }
    printf("hidle_test: the host's idle thread, its rundown and the bindings of five releases passed\n");
    return 0;
}
"""
CASES = (
    ("NT 3.51's own export bound", "        if (WhNtVersion < 0x0400 && (p = lookup(WhNt3PowerOverride, name))) return p;\n",
     "        (void)WhNt3PowerOverride; (void)lookup;\n", "idleName =="),
    ("the thread not told to end", "    (void)context;\n    WkPoIdleClose();", "    (void)context;", ""),
    ("detection left open without a thread", "    } else WkPoIdleClose();", "    }", "logged == 2"),
    ("a clock that loses the parts of a millisecond", "    rest = (ULONG)(passed % 10000);", "    rest = 0;", "passed >= 10014"),
)


def span(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


def main():
    hwdm = (SRC / "host/hwdm.c").read_text(encoding="ascii")
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    export = (SRC / "host/hexport.c").read_text(encoding="ascii")
    main_c = (SRC / "host/hmain.c").read_text(encoding="ascii")
    # The thread is made last in the start, ended first when the start fails,
    # and ended before the shutdown's power pass.
    start = span(hwdm, "NTSTATUS WhWdmInit(VOID)", "\n}\n")
    assert start.rstrip().endswith("WkSvcIdleStart();\n    return STATUS_SUCCESS;")
    assert span(hwdm, "VOID WhWdmExit(VOID)", "\n}\n").index("WhIdleEnd();") < \
        span(hwdm, "VOID WhWdmExit(VOID)", "\n}\n").index("probeExit();")
    early = span(main_c, "static NTSTATUS shutdownEarly(PVOID unused)\n{", "\n}\n")
    assert early.index("WhIdleEnd();") < early.index("WhShutdownNonStorage();")
    code = span(hwdm, "static KEVENT idleEvent;", "static ULONG runtimeAt;")
    code += re.search(r"^static VOID NTAPI poSetDeviceBusy\([^\n]*$", kernel, re.M)[0] + "\n"
    code += span(kernel, "const WH_EXPORT WhNt3PowerOverride[] = {", "/* Always used")
    code += re.search(r"^static PVOID lookup\(.*?^\}", export, re.M | re.S)[0] + "\n"
    binding = span(export, "        if ((p = nt3IrpOverride(name))) return p;\n", "        /* PsCreateSystemThread is an exception")
    binding += '        if ((p = real("ntoskrnl.exe", name))) return p;\n'
    assert export.index("if ((p = nt3IrpOverride(name)))") < export.index('p = real("ntoskrnl.exe", name, usbdTable)')
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="hidle-") as temporary:
        temporary = Path(temporary)
        binary = temporary / "hidle_test"

        def run(text, resolver):
            (temporary / "hidle_under_test.h").write_text(text, encoding="ascii")
            (temporary / "hidle_test.c").write_text(BASE.replace("BINDING", resolver), encoding="ascii")
            subprocess.run([*cc, "-DWK_HOST_TEST", "-DWK_HOST", "-DWK_PO_IDLE", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-O2", "-pthread", "-I", str(temporary), "-Ikernel", "-Iinclude", "-Ihost", "-Iqa/vmm_wdm_host",
                            str(temporary / "hidle_test.c"), "kernel/wdmpower.c", "-o", str(binary)],
                           cwd=SRC, check=True, timeout=120)
            try:
                return subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            except subprocess.TimeoutExpired:
                return subprocess.CompletedProcess([], 2, "", "")

        result = run(code, binding)
        print(result.stdout, end="")
        assert result.returncode == 0, result
        for name, before, after, diagnostic in CASES:
            assert (code + binding).count(before) == 1, name
            result = run(code.replace(before, after), binding.replace(before, after))
            assert result.returncode == (1 if diagnostic else 2) and diagnostic in result.stdout, (name, result)
    print("hidle_test: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    main()
