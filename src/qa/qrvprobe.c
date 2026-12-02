/* WKQRV.SYS, a hosted probe that compares the host's RtlQueryRegistryValues
 * while no registry callback is registered (the system's own routine: the
 * reference) with the host's shared table walk while one is registered, over
 * the battery of qrv_vectors.h (design record 0066).
 *
 * DriverEntry runs phase N (no callback), registers a pass-through callback
 * with CmRegisterCallback, runs phase W, unregisters it, then compares the two
 * phases line by line. Every line goes to the debug console (port E9h, as
 * scsi_registration.c does) so that a long log cannot overflow the host's
 * ring: "qrv N|<line>" and "qrv W|<line>", then
 *
 *   qrv DIFF <index>: N: <line> | W: <line>      (at most 200)
 *   qrv result vectors=<n> diffs=<n> harness=<hex status>
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"
#include "qrv_vectors.h"

/* The registry callback names are the XP DDK's (ntddk.h, 2000 has none): the
 * host binds them under its registry override. */
NTSYSAPI NTSTATUS NTAPI CmRegisterCallback(PVOID function, PVOID context, PLARGE_INTEGER cookie);
NTSYSAPI NTSTATUS NTAPI CmUnRegisterCallback(LARGE_INTEGER cookie);

#define QRV_LOG_BYTES (192 * 1024)
#define QRV_MAX_DIFFS 200

typedef struct {
    char *Text;           /* lines, each ended by a zero byte */
    ULONG Used, Lines;
    BOOLEAN Full;
} QRV_LOG;

static NTSTATUS caught;   /* the exception code of the last guarded query */

static VOID out(PCSTR text)
{
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
    WkCcOutByte(0xe9, '\n');
}

static VOID emit(QRV_LOG *log, PCSTR phase, PCSTR line)
{
    char text[QRV_LINE + 16];
    ULONG n = 0, length = 0;
    while (phase[n]) { text[n] = phase[n]; ++n; }
    text[n++] = '|';
    while (line[length] && n < sizeof(text) - 1) text[n++] = line[length++];
    text[n] = 0;
    out(text);
    length = 0;
    while (line[length]) ++length;
    if (log->Used + length + 1 > QRV_LOG_BYTES) { log->Full = TRUE; return; }
    RtlCopyMemory(log->Text + log->Used, line, length + 1);
    log->Used += length + 1;
    ++log->Lines;
}

static VOID sinkN(PVOID context, ULONG id, PCSTR line) { (void)id; emit(context, "qrv N", line); }
static VOID sinkW(PVOID context, ULONG id, PCSTR line) { (void)id; emit(context, "qrv W", line); }

static NTSTATUS opCreate(PCWSTR path, PHANDLE key, PULONG disposition)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return ZwCreateKey(key, KEY_ALL_ACCESS, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, disposition);
}

static NTSTATUS opOpen(PCWSTR path, PHANDLE key)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return ZwOpenKey(key, KEY_READ, &attributes);
}

static NTSTATUS opSet(HANDLE key, PCWSTR value, ULONG type, const VOID *data, ULONG bytes)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, value);
    return ZwSetValueKey(key, &name, 0, type, (PVOID)data, bytes);
}

static NTSTATUS opEnumerate(HANDLE key, ULONG index, KEY_VALUE_BASIC_INFORMATION *info, ULONG bytes)
{
    ULONG result;
    return ZwEnumerateValueKey(key, index, KeyValueBasicInformation, info, bytes, &result);
}

static NTSTATUS opDelete(HANDLE key) { return ZwDeleteKey(key); }
static NTSTATUS opClose(HANDLE key) { return ZwClose(key); }
static VOID opFree(PVOID block) { ExFreePool(block); }

/* A fault inside the routine under test is data, not a crash of the probe. */
static NTSTATUS opQuery(ULONG relative, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment)
{
    NTSTATUS status = STATUS_SUCCESS;
    caught = STATUS_SUCCESS;
    __try {
        status = RtlQueryRegistryValues(relative, path, table, context, environment);
    } __except (caught = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        status = STATUS_SUCCESS;
    }
    return status;
}

static NTSTATUS opException(VOID) { NTSTATUS status = caught; caught = STATUS_SUCCESS; return status; }

#ifdef WK_QRV_SAFE
/* The vectors on which the system's routine faults: NT 4.0 reports the fault
 * as an exception, NT 3.51 stops (STOP 0x50) on the first reached. */
static BOOLEAN opSkip(ULONG id)
{
    static const UCHAR faulting[] = { 50, 51, 52, 53, 56, 74, 75, 76, 77, 82, 83, 120, 121, 122, 126, 127, 128, 129 };
    ULONG i;
    for (i = 0; i < sizeof(faulting); ++i) if (faulting[i] == id) return TRUE;
    return FALSE;
}
#define QRV_SKIP opSkip
#else
#define QRV_SKIP NULL
#endif

static const QRV_OPS ops = { opQuery, NULL, opCreate, opOpen, opSet, opEnumerate, opDelete, opClose,
    opFree, opException, QRV_SKIP };

/* Registered only so that the host's registry names see a watcher. */
static NTSTATUS NTAPI watcher(PVOID context, PVOID argument1, PVOID argument2)
{
    (void)context; (void)argument1; (void)argument2;
    return STATUS_SUCCESS;
}

static PCSTR lineAt(const QRV_LOG *log, ULONG index)
{
    ULONG at = 0;
    while (index--) { while (log->Text[at]) ++at; ++at; }
    return log->Text + at;
}

static BOOLEAN same(PCSTR a, PCSTR b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static NTSTATUS phase(QRV_LOG *log, BOOLEAN reference, QRV_WORK *work, ULONG *completed)
{
    QRV_OPS copy = ops;
    copy.Sink = reference ? sinkN : sinkW;
    return qrvRun(&copy, log, work, completed);
}

static ULONG put(char *text, ULONG at, ULONG limit, PCSTR piece)
{
    while (*piece && at < limit) text[at++] = *piece++;
    return at;
}

static ULONG putNumber(char *text, ULONG at, ULONG limit, ULONG value)
{
    char digits[12];
    ULONG n = 0;
    do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (n && at < limit) text[at++] = digits[--n];
    return at;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    QRV_LOG logs[2];
    QRV_WORK *work;
    LARGE_INTEGER cookie;
    NTSTATUS harness = STATUS_SUCCESS, status;
    ULONG completedN = 0, completedW = 0, diffs = 0, index, count;
    BOOLEAN registered = FALSE;
    char text[2 * QRV_LINE + 64];
    (void)driver; (void)path;

    RtlZeroMemory(logs, sizeof(logs));
    work = ExAllocatePool(NonPagedPool, sizeof(*work));
    logs[0].Text = ExAllocatePool(NonPagedPool, QRV_LOG_BYTES);
    logs[1].Text = ExAllocatePool(NonPagedPool, QRV_LOG_BYTES);
    if (!work || !logs[0].Text || !logs[1].Text) {
        harness = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }
    out("qrv start");
    harness = phase(&logs[0], TRUE, work, &completedN);
    status = CmRegisterCallback((PVOID)watcher, NULL, &cookie);
    if (!NT_SUCCESS(status)) {
        out("qrv CmRegisterCallback failed");
        if (NT_SUCCESS(harness)) harness = status;
        goto done;
    }
    registered = TRUE;
    status = phase(&logs[1], FALSE, work, &completedW);
    if (NT_SUCCESS(harness)) harness = status;
    CmUnRegisterCallback(cookie);
    registered = FALSE;

    count = logs[0].Lines > logs[1].Lines ? logs[0].Lines : logs[1].Lines;
    for (index = 0; index < count && diffs < QRV_MAX_DIFFS; ++index) {
        PCSTR n = index < logs[0].Lines ? lineAt(&logs[0], index) : "<none>";
        PCSTR w = index < logs[1].Lines ? lineAt(&logs[1], index) : "<none>";
        if (same(n, w)) continue;
        ++diffs;
        {
            ULONG at = putNumber(text, put(text, 0, sizeof(text) - 1, "qrv DIFF "), sizeof(text) - 1, index);
            at = put(text, at, sizeof(text) - 1, ": N: ");
            at = put(text, at, sizeof(text) / 2, n);
            at = put(text, at, sizeof(text) - 1, " | W: ");
            at = put(text, at, sizeof(text) - 1, w);
            text[at] = 0;
        }
        out(text);
    }
    if (logs[0].Full || logs[1].Full) harness = STATUS_BUFFER_OVERFLOW;
    DbgPrint("qrv result vectors=%u completedN=%u completedW=%u linesN=%u linesW=%u diffs=%u harness=%08x\n",
        QRV_VECTOR_COUNT, completedN, completedW, logs[0].Lines, logs[1].Lines, diffs, (ULONG)harness);
done:
    if (registered) CmUnRegisterCallback(cookie);
    if (!NT_SUCCESS(harness)) DbgPrint("qrv harness status %08x\n", (ULONG)harness);
    if (logs[0].Text) ExFreePool(logs[0].Text);
    if (logs[1].Text) ExFreePool(logs[1].Text);
    if (work) ExFreePool(work);
    /* No device and no unload: the host unloads the image on its failure. */
    return STATUS_UNSUCCESSFUL;
}
