/* The routines of wdmwmilib.c against what the documentation says of each
 * minor code (design record 0213).  Each request is also sent in a buffer of
 * exactly its size, which ends where the next page may not be touched.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _DEFAULT_SOURCE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "wdmwmilib.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define U32(b, o) (*(uint32_t *)((unsigned char *)(b) + (o)))

static int completions, frees;
static void completed(PIRP irp) { ++completions; ++irp->completed; }
static void freed(PVOID p) { if (p) { ++frees; free(p); } }
#ifdef WK_VMM
/* The VMM image: the routines its hosted drivers import, and not those its
 * own files link to. */
void WvIofCompleteRequest(PIRP irp, CCHAR boost) { (void)boost; completed(irp); }
void WkHostedPoolFree(PVOID p) { freed(p); }
void IoCompleteRequest(PIRP irp, CCHAR boost) { (void)irp; (void)boost; abort(); }
void ExFreePool(PVOID p) { (void)p; abort(); }
void WkPoolFree(PVOID p) { (void)p; abort(); }
#else
/* NT 3.x: the driver host's routine, which knows its IRPs, and not the
 * kernel's; the kernel's on NT 4.0. */
ULONG WhNtVersion = 0x0400;
void WhNt3CompleteRequest(PIRP irp, CCHAR boost) { (void)boost; if (WhNtVersion >= 0x0400) abort(); completed(irp); }
void IoCompleteRequest(PIRP irp, CCHAR boost) { (void)boost; if (WhNtVersion < 0x0400) abort(); completed(irp); }
void ExFreePool(PVOID p) { freed(p); }
#endif

static DEVICE_OBJECT device, other, pdo;
static const GUID one = { 1, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } }, two = { 12, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } },
    none = { 99, 0, 0, { 0 } };
static WK_WMI_GUIDREGINFO guids[] = { { &one, 1, 0 }, { &two, 3, 1 } };
static WK_WMILIB_CONTEXT context;

static struct { int calls; ULONG index, instance, count, id, in, avail; BOOLEAN enable; PUCHAR buffer; PULONG lengths; } seen;
static NTSTATUS finishWith;
static ULONG usedBytes;
static BOOLEAN refuseBlock;             /* the query answers with a size alone */

static NTSTATUS NTAPI queryBlock(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG count, PULONG lengths,
    ULONG avail, PUCHAR buffer)
{
    ULONG i, need = 0;
    ++seen.calls; seen.index = index; seen.instance = instance; seen.count = count; seen.avail = avail;
    seen.buffer = buffer; seen.lengths = lengths;
    if (refuseBlock) return WkWmiCompleteRequest(d, irp, (NTSTATUS)0xc0000023L, 16, 0);
    for (i = 0; i < count; ++i) need += i + 1 < count ? 16 : 5;      /* 5 bytes, 8-aligned between */
    if (!buffer || need > avail) return WkWmiCompleteRequest(d, irp, (NTSTATUS)0xc0000023L, need, 0);
    for (i = 0; i < count; ++i) { lengths[i] = 5 + (i + 1 < count ? 4 : 0); }
    return WkWmiCompleteRequest(d, irp, STATUS_SUCCESS, need, 0);
}
static NTSTATUS NTAPI setBlock(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG bytes, PUCHAR buffer)
{
    ++seen.calls; seen.index = index; seen.instance = instance; seen.in = bytes; seen.buffer = buffer;
    return WkWmiCompleteRequest(d, irp, finishWith, 0, 0);
}
static NTSTATUS NTAPI setItem(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG id, ULONG bytes,
    PUCHAR buffer)
{
    ++seen.calls; seen.index = index; seen.instance = instance; seen.id = id; seen.in = bytes; seen.buffer = buffer;
    return WkWmiCompleteRequest(d, irp, finishWith, 0, 0);
}
static NTSTATUS NTAPI method(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG id, ULONG in, ULONG avail,
    PUCHAR buffer)
{
    ++seen.calls; seen.index = index; seen.instance = instance; seen.id = id; seen.in = in; seen.avail = avail;
    seen.buffer = buffer;
    return WkWmiCompleteRequest(d, irp, finishWith, usedBytes, 0);
}
static NTSTATUS NTAPI control(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG function, BOOLEAN enable)
{
    ++seen.calls; seen.index = index; seen.id = function; seen.enable = enable;
    return WkWmiCompleteRequest(d, irp, finishWith, 0, 0);
}
static ULONG regFlags;
static NTSTATUS regStatus;
static WCHAR pathText[] = { 'P', 'a' };
static UNICODE_STRING registryPath = { 4, 4, pathText };
static NTSTATUS NTAPI regInfo(PDEVICE_OBJECT d, PULONG flags, PUNICODE_STRING name, PUNICODE_STRING *path,
    PUNICODE_STRING mof, PDEVICE_OBJECT *p)
{
    (void)d; (void)mof;
    *flags = regFlags;
    *path = &registryPath;
    if (regFlags & 0x20) *p = &pdo;
    else {
        name->Buffer = malloc(6);
        memcpy(name->Buffer, "N\0a\0m\0", 6);
        name->Length = name->MaximumLength = 6;
    }
    return regStatus;
}

static uint64_t storage[64];
#define BUF ((unsigned char *)storage)
static IRP irp;
static ULONG disposition;
static BOOLEAN namedByText;             /* the instance is named by text, not by its index */
static NTSTATUS send(UCHAR minor, PDEVICE_OBJECT provider, const void *path, ULONG bytes)
{
    memset(&irp, 0, sizeof(irp));
    memset(&seen, 0, sizeof(seen));
    irp.IoStatus.Status = (NTSTATUS)0xc00000bbL;
    irp.stack.MinorFunction = minor;
    irp.stack.Parameters.Others.Argument1 = provider;
    irp.stack.Parameters.Others.Argument2 = (PVOID)path;
    irp.stack.Parameters.Others.Argument3 = (PVOID)(uintptr_t)bytes;
    irp.stack.Parameters.Others.Argument4 = BUF;
    disposition = 77;
    if ((minor >= 1 && minor <= 3) || minor == 9) {
        U32(BUF, 44) |= 0x80;           /* WNODE_FLAG_STATIC_INSTANCE_NAMES */
        if (namedByText) U32(BUF, 44) &= ~0x80u;
    }
    return WkWmiSystemControl(&context, &device, &irp, &disposition);
}

/* Each request at every size, the buffer ending at a page that faults: with
 * what a request of that size holds, the answer is the one the same request
 * gets in a larger buffer with other bytes behind it, and these stay. The
 * buffer need not begin at a multiple of 4 for that: this is run on x86,
 * which reads and writes a ULONG anywhere. */
enum { EXACT = 200, BEHIND = 0xa5 };
static NTSTATUS sendAt(UCHAR minor, unsigned char *at, ULONG bytes)
{
    memset(&irp, 0, sizeof(irp));
    memset(&seen, 0, sizeof(seen));
    irp.stack.MinorFunction = minor;
    irp.stack.Parameters.Others.Argument1 = &device;
    irp.stack.Parameters.Others.Argument2 = (PVOID)&two;
    irp.stack.Parameters.Others.Argument3 = (PVOID)(uintptr_t)bytes;
    irp.stack.Parameters.Others.Argument4 = at;
    disposition = 77;
    return WkWmiSystemControl(&context, &device, &irp, &disposition);
}

static void exactSizes(void)
{
    long page = sysconf(_SC_PAGESIZE);
    unsigned char *map = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    unsigned char fields[EXACT], larger[EXACT + 64];
    ULONG minor, bytes, offset, i;
    if (map == MAP_FAILED || mprotect(map + page, page, PROT_NONE)) { CHECK(!"no guarded page"); return; }
    for (minor = 0; minor <= 9; ++minor)
        for (offset = 56; offset <= 80; offset += 4)
            for (bytes = 0; bytes <= EXACT; ++bytes) {
                unsigned char *at = map + page - bytes;
                NTSTATUS s, t;
                ULONG d, information, needed = 0;
                memset(fields, 0, sizeof(fields));
                U32(fields, 44) = 0x80;
                U32(fields, 52) = 1;
                if (minor == 1 || minor == 2) { U32(fields, 56) = offset; U32(fields, 60) = 3; }
                else { U32(fields, 56) = 7; U32(fields, 60) = offset; U32(fields, 64) = 3; }
                memcpy(at, fields, bytes);
                usedBytes = 3;
                s = sendAt((UCHAR)minor, at, bytes);
                d = disposition;
                information = (ULONG)irp.IoStatus.Information;
                CHECK(irp.completed == (d == WK_WMI_IRP_PROCESSED));
                CHECK(information <= bytes);
                memset(larger, BEHIND, sizeof(larger));
                memcpy(larger, fields, bytes);
                t = sendAt((UCHAR)minor, larger, bytes);
                CHECK(s == t && d == disposition && information == irp.IoStatus.Information);
                CHECK(!memcmp(at, larger, bytes));
                for (i = bytes; i < sizeof(larger) && larger[i] == BEHIND; ++i) {}
                CHECK(i == sizeof(larger));
                if (minor == 8) {
                    needed = regFlags & 0x20 ? 84 : 92;
                    CHECK(bytes >= needed ? s == STATUS_SUCCESS && information == needed :
                          s == (NTSTATUS)0xc0000023L && information == (bytes >= 4 ? 4u : 0u));
                }
                if (minor != 0 && minor != 1) continue;
                /* A query: whole, or the size that it takes in a WNODE of
                 * its own, which then does take it; nothing below that. */
                if (minor == 1 && offset < 64) { CHECK(s != STATUS_SUCCESS || !bytes); continue; }
                needed = minor == 0 ? 88 + 37 : offset + 5;
                if (minor == 1 && offset == bytes) CHECK(seen.calls == 1 && !seen.avail && !seen.buffer && !seen.lengths);
                if (bytes >= needed) CHECK(s == STATUS_SUCCESS && information == needed && U32(at, 0) == needed);
                else if (minor == 1 && bytes < (offset > 64 ? offset : 64)) CHECK(s == (NTSTATUS)0xc000000dL && !information);
                else if (bytes >= 56) CHECK(s == STATUS_SUCCESS && information == 56 && U32(at, 48) == needed && U32(at, 44) == 0x20);
                else CHECK(s == (NTSTATUS)0xc0000023L && !information);
            }
    munmap(map, 2 * page);
}

static void requests(void)
{
    ULONG minor;
    NTSTATUS s;
    context.GuidCount = 2;
    context.GuidList = guids;
    context.QueryWmiRegInfo = regInfo;
    context.QueryWmiDataBlock = queryBlock;

    /* Not a WMI minor code; another provider's request. */
    send(10, &device, &one, 256);
    CHECK(disposition == WK_WMI_IRP_NOT_WMI && !irp.completed && irp.IoStatus.Status == (NTSTATUS)0xc00000bbL);
    send(0, &other, &one, 256);
    CHECK(disposition == WK_WMI_IRP_FORWARD && !irp.completed && !seen.calls);

    /* A GUID the driver did not register; an instance it has not. */
    for (minor = 0; minor <= 9; ++minor) if (minor != 8) {
        s = send((UCHAR)minor, &device, &none, 256);
        CHECK(disposition == WK_WMI_IRP_NOT_COMPLETED && s == (NTSTATUS)0xc0000295L && irp.IoStatus.Status == s &&
              !irp.completed && !seen.calls);
    }
    U32(BUF, 52) = 3;
    for (minor = 1; minor <= 3; ++minor) {
        s = send((UCHAR)minor, &device, &two, 256);
        CHECK(disposition == WK_WMI_IRP_NOT_COMPLETED && s == (NTSTATUS)0xc0000296L && !seen.calls);
    }

    /* An instance named by text: none is found, and nothing is called. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = U32(BUF, 60) = 72;
    namedByText = 1;
    for (minor = 1; minor <= 9; ++minor) if (minor <= 3 || minor == 9) {
        s = send((UCHAR)minor, &device, &one, 256);
        CHECK(disposition == WK_WMI_IRP_NOT_COMPLETED && s == (NTSTATUS)0xc0000296L && !seen.calls && !irp.completed);
    }
    namedByText = 0;

    /* All data of three instances. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 44) = 0x11;
    s = send(0, &device, &two, 256);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && s == STATUS_SUCCESS && irp.completed == 1);
    CHECK(seen.index == 1 && seen.instance == 0 && seen.count == 3 && seen.buffer == BUF + 88 && seen.avail == 168);
    CHECK(U32(BUF, 48) == 88 && U32(BUF, 52) == 3);
    CHECK(U32(BUF, 60) == 88 && U32(BUF, 64) == 9 && U32(BUF, 68) == 104 && U32(BUF, 72) == 9 &&
          U32(BUF, 76) == 120 && U32(BUF, 80) == 5);
    CHECK(irp.IoStatus.Information == 88 + 37 && U32(BUF, 0) == 88 + 37);
    CHECK(U32(BUF, 44) == 1);          /* no fixed instance size: there is a table */
    /* No room for the data: the size needed, in a WNODE_TOO_SMALL. */
    memset(storage, 0, sizeof(storage));
    s = send(0, &device, &two, 64);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && s == STATUS_SUCCESS && !seen.buffer && !seen.lengths && !seen.avail);
    CHECK(U32(BUF, 44) == 0x20 && U32(BUF, 48) == 88 + 37 && irp.IoStatus.Information == 56);
    /* The smallest buffer that takes the answer, and the size it names serves. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 44) = 1;                  /* WNODE_FLAG_ALL_DATA, as a request carries it */
    s = send(0, &device, &two, 56);
    CHECK(s == STATUS_SUCCESS && U32(BUF, 44) == 0x20 && U32(BUF, 48) == 88 + 37);
    memset(storage, 0, sizeof(storage));
    s = send(0, &device, &two, 88 + 37);
    CHECK(s == STATUS_SUCCESS && irp.IoStatus.Information == 88 + 37 && !(U32(BUF, 44) & 0x20));
    /* A count whose table is larger than any buffer: no place is handed out. */
    memset(storage, 0, sizeof(storage));
    refuseBlock = 1;
    guids[1].InstanceCount = 0x20000000;
    s = send(0, &device, &two, 256);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && seen.calls == 1 && !seen.buffer && !seen.lengths && !seen.avail);
    CHECK(s == STATUS_SUCCESS && U32(BUF, 44) == 0x20 && U32(BUF, 48) == 0xffffffff);
    guids[1].InstanceCount = 3;
    refuseBlock = 0;
    /* No room even for that. */
    s = send(0, &device, &two, 40);
    CHECK(s == (NTSTATUS)0xc0000023L && !irp.IoStatus.Information && irp.completed == 1);

    /* One instance. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 52) = 2; U32(BUF, 56) = 72;
    s = send(1, &device, &two, 256);
    CHECK(s == STATUS_SUCCESS && disposition == WK_WMI_IRP_PROCESSED && seen.instance == 2 && seen.count == 1 &&
          seen.buffer == BUF + 72 && seen.avail == 184 && seen.lengths == (PULONG)(BUF + 60));
    CHECK(U32(BUF, 60) == 5 && U32(BUF, 0) == 77 && irp.IoStatus.Information == 77);

    /* Changes, without and with a callback. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 72; U32(BUF, 60) = 12;
    s = send(2, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc00002c6L && disposition == WK_WMI_IRP_NOT_COMPLETED && !irp.completed);
    s = send(3, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc00002c6L && disposition == WK_WMI_IRP_NOT_COMPLETED);
    context.SetWmiDataBlock = setBlock;
    context.SetWmiDataItem = setItem;
    finishWith = STATUS_SUCCESS;
    s = send(2, &device, &one, 256);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && seen.in == 12 && seen.buffer == BUF + 72 && irp.completed == 1 &&
          !irp.IoStatus.Information);
    U32(BUF, 56) = 7; U32(BUF, 60) = 80; U32(BUF, 64) = 4;
    s = send(3, &device, &one, 256);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && seen.id == 7 && seen.in == 4 && seen.buffer == BUF + 80);

    /* A method. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 9; U32(BUF, 60) = 72; U32(BUF, 64) = 3;
    s = send(9, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc0000010L && disposition == WK_WMI_IRP_NOT_COMPLETED);
    context.ExecuteWmiMethod = method;
    usedBytes = 6;
    s = send(9, &device, &one, 256);
    CHECK(disposition == WK_WMI_IRP_PROCESSED && seen.id == 9 && seen.in == 3 && seen.avail == 184);
    CHECK(U32(BUF, 64) == 6 && U32(BUF, 0) == 78 && irp.IoStatus.Information == 78);

    /* A request too short for its own fields, or naming data outside it,
     * reaches no callback. */
    for (minor = 1; minor <= 9; ++minor) if (minor <= 3 || minor == 9) {
        memset(storage, 0, sizeof(storage));
        s = send((UCHAR)minor, &device, &one, 56);
        CHECK(s == (NTSTATUS)0xc000000dL && disposition == WK_WMI_IRP_NOT_COMPLETED && !seen.calls);
    }
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 72; U32(BUF, 60) = 200;
    s = send(2, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    U32(BUF, 56) = 7; U32(BUF, 60) = 300; U32(BUF, 64) = 4;
    s = send(3, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    U32(BUF, 56) = 9; U32(BUF, 60) = 72; U32(BUF, 64) = 0xfffffff0UL;
    s = send(9, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    /* Data inside the request's own fields is no place for data. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 40; U32(BUF, 60) = 8;
    s = send(2, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    s = send(1, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    U32(BUF, 56) = 9; U32(BUF, 60) = 40; U32(BUF, 64) = 3;
    s = send(9, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 4096;
    s = send(1, &device, &one, 256);
    CHECK(s == (NTSTATUS)0xc000000dL && !seen.calls);
    /* A driver that reports more than the buffer holds. */
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 9; U32(BUF, 60) = 72; U32(BUF, 64) = 3;
    usedBytes = 4000;
    s = send(9, &device, &one, 256);
    CHECK(s == STATUS_SUCCESS && (U32(BUF, 44) & 0x20) && U32(BUF, 48) == 72 + 4000 && irp.IoStatus.Information == 56);
    memset(storage, 0, sizeof(storage));
    U32(BUF, 56) = 9; U32(BUF, 60) = 72; U32(BUF, 64) = 3;
    usedBytes = 0xfffffff0UL;
    s = send(9, &device, &one, 256);
    CHECK(U32(BUF, 48) == 0xffffffffUL);
    /* Success claimed where the request's own fields do not fit: no write. */
    memset(storage, 0, sizeof(storage));
    memset(&irp, 0, sizeof(irp));
    irp.stack.MinorFunction = 0;
    irp.stack.Parameters.Others.Argument3 = (PVOID)(uintptr_t)40;
    irp.stack.Parameters.Others.Argument4 = BUF;
    s = WkWmiCompleteRequest(&device, &irp, STATUS_SUCCESS, 0, 0);
    CHECK(s == (NTSTATUS)0xc0000023L && !irp.IoStatus.Information && !U32(BUF, 0));
    /* Instance lengths that point past what the driver says it wrote. */
    memset(storage, 0, sizeof(storage));
    memset(&irp, 0, sizeof(irp));
    irp.stack.MinorFunction = 0;
    irp.stack.Parameters.Others.Argument3 = (PVOID)(uintptr_t)256;
    irp.stack.Parameters.Others.Argument4 = BUF;
    U32(BUF, 48) = 72; U32(BUF, 52) = 1; U32(BUF, 64) = 500;
    s = WkWmiCompleteRequest(&device, &irp, STATUS_SUCCESS, 8, 0);
    CHECK(s == (NTSTATUS)0xc000000dL && !irp.IoStatus.Information);

    /* Enable and disable. */
    for (minor = 4; minor <= 7; ++minor) {
        s = send((UCHAR)minor, &device, &one, 64);
        CHECK(s == STATUS_SUCCESS && disposition == WK_WMI_IRP_NOT_COMPLETED && !irp.completed);
    }
    context.WmiFunctionControl = control;
    for (minor = 4; minor <= 7; ++minor) {
        send((UCHAR)minor, &device, &one, 64);
        CHECK(disposition == WK_WMI_IRP_PROCESSED && seen.calls == 1 && seen.id == (minor >= 6) &&
              seen.enable == !(minor & 1) && irp.completed == 1);
    }

    /* Registration, by a base name and by the PDO. */
    memset(storage, 0xee, sizeof(storage));
    regFlags = 0;
    frees = 0;
    s = send(8, &device, NULL, 256);
    CHECK(s == STATUS_SUCCESS && disposition == WK_WMI_IRP_NOT_COMPLETED && !irp.completed && frees == 1);
    CHECK(U32(BUF, 0) == 20 + 2 * 28 + 6 + 2 + 8 && irp.IoStatus.Information == U32(BUF, 0) && U32(BUF, 16) == 2);
    CHECK(U32(BUF, 8) == 76 && U32(BUF, 12) == 82 && !memcmp(BUF + 20, &one, 16) && !memcmp(BUF + 48, &two, 16));
    CHECK(U32(BUF, 36) == 8 && U32(BUF, 40) == 1 && U32(BUF, 44) == 84 && U32(BUF, 64) == 9 && U32(BUF, 68) == 3);
    CHECK(BUF[84] == 6 && BUF[86] == 'N');
    regFlags = 0x20;
    s = send(8, &device, NULL, 256);
    CHECK(U32(BUF, 36) == 0x20 && U32(BUF, 44) == (ULONG)(uintptr_t)&pdo && U32(BUF, 0) == 20 + 56 + 6 + 2);
    regFlags = 0;
    frees = 0;
    s = send(8, &device, NULL, 16);
    CHECK(s == (NTSTATUS)0xc0000023L && irp.IoStatus.Information == 4 && U32(BUF, 0) == 92 && frees == 1);
    regStatus = (NTSTATUS)0xc0000001L;
    frees = 0;
    s = send(8, &device, NULL, 256);
    CHECK(s == regStatus && disposition == WK_WMI_IRP_NOT_COMPLETED && frees == 1);

    /* The event's data is taken over. */
    frees = 0;
    CHECK(WkWmiFireEvent(&device, &one, 0, 4, malloc(4)) == STATUS_SUCCESS && frees == 1);
    CHECK(WkWmiLookup("WmiSystemControl") && WkWmiLookup("WmiCompleteRequest") && WkWmiLookup("WmiFireEvent") &&
          !WkWmiLookup("WmiOther"));

    regStatus = STATUS_SUCCESS;
    for (regFlags = 0; regFlags <= 0x20; regFlags += 0x20) exactSizes();
    /* The same without the driver's routines for a change, a method and an enable. */
    memset(&context.SetWmiDataBlock, 0, sizeof(context) - offsetof(WK_WMILIB_CONTEXT, SetWmiDataBlock));
    exactSizes();
    regFlags = 0;
    frees = 0;
}

int main(void)
{
    requests();
#ifndef WK_VMM
    WhNtVersion = 0x0351;
    requests();
#endif
    if (failures) { printf("FAIL: %d of %d WMILIB checks\n", failures, checks); return 1; }
    printf("PASS: %d WMILIB checks\n", checks);
    return 0;
}
