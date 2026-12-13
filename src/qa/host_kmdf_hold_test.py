# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Run WDMHOST's registry admission logic against the NT event and IRP stubs."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile


STUBS = r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "hcontrol.h"

typedef int NTSTATUS, KIRQL, BOOLEAN, KEVENT;
typedef uint32_t ULONG, *PULONG;
typedef uint32_t ACCESS_MASK;
typedef uint16_t USHORT;
typedef uint8_t UCHAR;
typedef void *PKTHREAD, *PVOID, *PSECURITY_DESCRIPTOR;
typedef struct { long long QuadPart; } LARGE_INTEGER;
typedef struct { void *FsContext; } FILE_OBJECT, *PFILE_OBJECT;
typedef struct { int SubjectSecurityContext; } TEST_ACCESS_STATE;
typedef struct { TEST_ACCESS_STATE *AccessState; } TEST_SECURITY, *PIO_SECURITY_CONTEXT;
typedef struct { ACCESS_MASK Read, Write, Execute, All; } GENERIC_MAPPING;
typedef struct { UCHAR Revision, Reserved; USHORT Size, Count, Reserved2; } ACL;
typedef struct {
    PFILE_OBJECT FileObject;
    union {
        struct { ULONG InputBufferLength, OutputBufferLength; } DeviceIoControl;
        struct { PIO_SECURITY_CONTEXT SecurityContext; } Create;
    } Parameters;
} TEST_STACK, *PIO_STACK_LOCATION;
typedef struct {
    int RequestorMode;
    struct { void *SystemBuffer; } AssociatedIrp;
} TEST_IRP, *PIRP;

enum {
    STATUS_SUCCESS, STATUS_INVALID_PARAMETER, STATUS_INVALID_DEVICE_STATE,
    STATUS_ACCESS_DENIED, STATUS_DEVICE_BUSY, STATUS_FILE_CLOSED, STATUS_TIMEOUT
};
#define __try if (1)
#define __finally if (1)
#define WK_S64C(n) n##LL
#define FALSE 0
#define TRUE 1
#define IO_NO_INCREMENT 0
#define PASSIVE_LEVEL 0
#define Executive 0
#define KernelMode 0
#define UserMode 1
#define SECURITY_DESCRIPTOR_REVISION 1
#define ACL_REVISION 2
#define ACCESS_ALLOWED_ACE_TYPE 0
#define FILE_WRITE_DATA 2
#define FILE_GENERIC_READ 1
#define FILE_GENERIC_WRITE 2
#define FILE_GENERIC_EXECUTE 4
#define FILE_ALL_ACCESS 7
#define FIELD_OFFSET(t, field) offsetof(t, field)

static int thread, irql, WhGlobalLock, pnpHeld, wakes, signals, waits;
static void (*duringWait)(void);
static PKTHREAD KeGetCurrentThread(void) { return &thread; }
static KIRQL KeGetCurrentIrql(void) { return irql; }
static BOOLEAN WhPnpHeldByMe(void) { return pnpHeld; }

static USHORT read16(const UCHAR *bytes)
{
    return (USHORT)(bytes[0] | (bytes[1] << 8));
}

static ULONG read32(const UCHAR *bytes)
{
    return read16(bytes) | ((ULONG)read16(bytes + 2) << 16);
}

static BOOLEAN SeAccessCheck(void *descriptor, int *subject, BOOLEAN locked,
                             ACCESS_MASK desired, ACCESS_MASK previouslyGranted, void *privileges,
                             GENERIC_MAPPING *mapping, int mode, ACCESS_MASK *granted, NTSTATUS *status)
{
    const UCHAR *sd = descriptor;
    uint32_t dacl;

    (void)mapping;
    assert(!locked && !previouslyGranted && !privileges && mode == UserMode && desired == FILE_WRITE_DATA);
    assert(sd[0] == 1 && sd[2] == 4 && sd[3] == 0x80);
    assert(read32(sd + 4) == 72 && sd[72 + 8] == 18 && read32(sd + 12) == 0);
    assert(read32(sd + 8) == 84 && sd[84 + 12] == 32 && sd[84 + 13] == 2);
    dacl = read32(sd + 16);
    assert(dacl == 20 && sd[dacl] == ACL_REVISION);
    assert(read16(sd + dacl + 2) == 52 && read16(sd + dacl + 4) == 2);
    assert(sd[dacl + 8] == ACCESS_ALLOWED_ACE_TYPE && read16(sd + dacl + 10) == 20);
    assert(read32(sd + dacl + 12) == FILE_WRITE_DATA);
    assert(sd[dacl + 24] == 18);
    assert(sd[dacl + 28] == ACCESS_ALLOWED_ACE_TYPE && read16(sd + dacl + 30) == 24);
    assert(read32(sd + dacl + 32) == FILE_WRITE_DATA);
    assert(sd[dacl + 44] == 32 && sd[dacl + 48] == 32 && sd[dacl + 49] == 2);
    *granted = *subject ? desired : 0;
    *status = *subject ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    return *subject != 0;
}

static void KeAcquireSpinLock(int *lock, KIRQL *old)
{
    assert(!*lock);
    *lock = 1;
    *old = irql;
    irql = 2;
}

static void KeReleaseSpinLock(int *lock, KIRQL old)
{
    assert(*lock);
    *lock = 0;
    irql = old;
}

static void KeSetEvent(KEVENT *event, int increment, BOOLEAN wait)
{
    assert(!WhGlobalLock && !*event && !increment && !wait);
    *event = 1;
    ++signals;
}

static NTSTATUS KeWaitForSingleObject(KEVENT *event, int reason, int mode, BOOLEAN alertable,
                                      LARGE_INTEGER *wait)
{
    assert(!WhGlobalLock && reason == Executive && mode == KernelMode && !alertable);
    assert(wait->QuadPart == -50000000LL);
    ++waits;
    if (duringWait) duringWait();
    if (!*event) return STATUS_TIMEOUT;
    *event = 0;
    return STATUS_SUCCESS;
}

static void wakeReloads(void) { assert(!WhGlobalLock && signals == wakes + 1); ++wakes; }
"""


FIXTURE = r"""
static FILE_OBJECT first, second, closing, ordinary;

static void create(PFILE_OBJECT file, int privileged)
{
    TEST_ACCESS_STATE access = {privileged};
    TEST_SECURITY security = {&access};
    TEST_IRP irp = {UserMode, {NULL}};
    TEST_STACK stack;

    stack.FileObject = file;
    stack.Parameters.Create.SecurityContext = &security;
    kmdfRegistryCreate(&irp, &stack);
}

static NTSTATUS request(PFILE_OBJECT file, ULONG operation, int mode, ULONG in, ULONG out)
{
    TEST_IRP irp = {mode, {&operation}};
    TEST_STACK stack = {file, {{in, out}}};

    return kmdfRegistryControl(&irp, &stack);
}

static void finishedLoad(void)
{
    hostNewOwner = NULL;
    kmdfRegistryWakeLoader();
}

static void closeDuringWait(void)
{
    assert(kmdfRegistryRelease(&closing, TRUE) == STATUS_SUCCESS);
}

int main(void)
{
    ULONG width = sizeof(ULONG);

    create(&first, 1);
    create(&second, 1);
    create(&closing, 1);
    ordinary.FsContext = &ordinary;
    create(&ordinary, 0);
    assert(first.FsContext == &kmdfRegistryFile);
    assert(ordinary.FsContext == &ordinary);
    assert(request(&ordinary, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_ACCESS_DENIED);
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, KernelMode, width, 0) == STATUS_ACCESS_DENIED);
    irql = 1;
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_ACCESS_DENIED);
    irql = PASSIVE_LEVEL;
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, 0, 0) == STATUS_INVALID_PARAMETER);
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, width) == STATUS_INVALID_PARAMETER);
    assert(request(&first, 42, UserMode, width, 0) == STATUS_INVALID_PARAMETER);
    pnpHeld = 1;
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_DEVICE_BUSY);
    pnpHeld = 0;
    hostNewOwner = KeGetCurrentThread();
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_DEVICE_BUSY);
    assert(waits == 0);

    /* The loader never signals during this wait. */
    hostNewOwner = &second;
    assert(!duringWait && !hostNewLock);
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_DEVICE_BUSY);
    assert(!kmdfRegistryFile);
    assert(!hostNewLock && !signals && !wakes);
    assert(hostNewOwner == &second && waits == 1);

    /* A different thread owns startup/loading; admission waits for it. */
    duringWait = finishedLoad;
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_SUCCESS);
    duringWait = NULL;
    assert(!hostNewLock && !hostNewOwner && kmdfRegistryFile == &first && signals == 1);
    assert(request(&second, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_DEVICE_BUSY);
    assert(request(&second, WH_KMDF_REGISTRY_RELEASE, UserMode, width, 0) == STATUS_INVALID_DEVICE_STATE);
    assert(kmdfRegistryRelease(&second, TRUE) == STATUS_SUCCESS);
    assert(!hostNewLock && kmdfRegistryFile == &first && signals == 1);
    assert(request(&first, WH_KMDF_REGISTRY_RELEASE, UserMode, width, 0) == STATUS_SUCCESS);
    assert(hostNewLock && !kmdfRegistryFile && wakes == 2);
    assert(request(&first, WH_KMDF_REGISTRY_RELEASE, UserMode, width, 0) == STATUS_INVALID_DEVICE_STATE);
    assert(request(&first, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_SUCCESS);
    assert(kmdfRegistryRelease(&first, TRUE) == STATUS_SUCCESS);
    assert(kmdfRegistryRelease(&first, TRUE) == STATUS_SUCCESS);
    assert(hostNewLock && !kmdfRegistryFile && wakes == 3);

    duringWait = closeDuringWait;
    assert(request(&closing, WH_KMDF_REGISTRY_ACQUIRE, UserMode, width, 0) == STATUS_FILE_CLOSED);
    duringWait = NULL;
    assert(hostNewLock && !hostNewOwner && !kmdfRegistryFile && wakes == 4 && waits == 5);
    puts("PASS: WDMHOST KMDF authorization, loader wait, timeout, file ownership, release and cleanup");
    return 0;
}
"""


def main():
    host = Path(__file__).resolve().parents[1] / "host"
    source = (host / "hmain.c").read_text(encoding="ascii")
    admission = "".join(
        next(line for line in source.splitlines(keepends=True) if line.startswith(declaration))
        for declaration in ("static KEVENT hostNewLock;", "static PKTHREAD hostNewOwner;")
    )
    start = source.index("static PFILE_OBJECT kmdfRegistryFile;")
    end = source.index("typedef NTSTATUS (NTAPI *WH_DRIVER_SERVICE)", start)
    if ("case WH_IOCTL_KMDF_REGISTRY: status = kmdfRegistryControl(irp, s);" not in source
            or "kmdfRegistryCreate(irp, s);" not in source
            or "status = kmdfRegistryRelease(s->FileObject, TRUE);" not in source):
        print("FAIL: WDMHOST control dispatch must route registry admission and file cleanup")
        return 1
    with tempfile.TemporaryDirectory() as folder:
        program = Path(folder) / "hold"
        unit = program.with_suffix(".c")
        unit.write_text(STUBS + admission + source[start:end] + FIXTURE, encoding="ascii")
        command = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(command + ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                  "-I", str(host), str(unit), "-o", str(program)], check=True)
        return subprocess.run([str(program)], check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
