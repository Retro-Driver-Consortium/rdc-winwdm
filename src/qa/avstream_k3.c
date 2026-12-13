/* Guest probe for the KS rebind, linked into the WKKSK3 build of the
 * synthetic AVStream source (qa/avstream_mini.c with WK_KS_K3).
 *
 * The image imports every name of the rebind import list (qa/avstream_rebind_names.h:
 * the 31 ks.sys names the 98 family's staged bind probes, the five legacy
 * helpers among them) besides KsInitializeDriver. Loaded through the WDM 1.20
 * stub (WKW1209.SYS on 98 FE, 98 SE and Me; WKW120A.SYS adopted on Windows
 * 2000), its DriverEntry reads its own import table and reports, before
 * KsInitializeDriver:
 *   WKKSK3: import bound <name> PASS|FAIL   every rebind name has a non-NULL slot
 *   WKKSK3: imports ks.sys read <n> PASS|FAIL  ks.sys slots read (the 31,
 *                                           KsInitializeDriver and the source's own)
 *   WKKSK3: KsGetNodeIdFromIrp node 7 PASS|FAIL
 *   WKKSK3: KsGetNodeIdFromIrp filter node PASS|FAIL
 *   WKKSK3: RESULT PASS|FAIL (<n> failure(s))
 * Expected values are XP SP3's: there the native ks.sys binds all 36 names
 * and KsGetNodeIdFromIrp returns the KSP_NODE's NodeId for a topology
 * property request and KSFILTER_NODE (0xFFFFFFFF) otherwise. On the 98
 * family and 2000 the stub's own line says which group bound ("native KS
 * group bound" or "private AVStream group bound"); the inventory
 * (docs/testing/avstream-surface/ks-coverage.csv) lacks at least one name on
 * each, so the private group is expected on all four.
 * Every line goes to the QEMU debug port (0xE9) only.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include "../kernel/wkcc.h"
#include <ks.h>
#include "../kernel/ks_avstream.h"
#include "../kernel/wkpe.h"
#include "avstream_rebind_names.h"
#include "avstream_k3.h"

VOID NTAPI KsCompletePendingRequest(PIRP irp);

static ULONG failures;
static ULONG nodeSlot;           /* KsGetNodeIdFromIrp's import slot */

/* The port is written by the instruction, not by DbgPrint or the HAL's
 * WRITE_PORT_UCHAR: behind the stub on the 98 family a non-KS import must
 * be one of the private group's names (the camera demand set of record
 * 0050), and neither is. */
static VOID out(const char *text)
{
    const char *p;
    for (p = text; *p; ++p) WkCcOutByte(0xE9, (unsigned char)*p);
}

static VOID report(const char *what, const char *name, int pass)
{
    char line[128];
    ULONG n = 0;
    const char *p;
    if (!pass) ++failures;
    for (p = "WKKSK3: "; *p; ++p) line[n++] = *p;
    for (p = what; *p && n < 60; ++p) line[n++] = *p;
    for (p = name; *p && n < 110; ++p) line[n++] = *p;
    for (p = pass ? " PASS\r\n" : " FAIL\r\n"; *p; ++p) line[n++] = *p;
    line[n] = 0;
    out(line);
}

static VOID number(char *at, ULONG value)
{
    char digits[12];
    int i = 0;
    do { digits[i++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (i) *at++ = digits[--i];
    *at = 0;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int sameFolded(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

/* Keep every rebind name in the import table; never called. */
PVOID WkK3References(ULONG which)
{
    switch (which) {
    case 0: return (PVOID)KsCreatePin;
    case 1: return (PVOID)KsValidateConnectRequest;
    case 2: return (PVOID)KsPinDataIntersection;
    case 3: return (PVOID)KsPinPropertyHandler;
    case 4: return (PVOID)KsTopologyPropertyHandler;
    case 5: return (PVOID)KsFilterFactorySetDeviceClassesState;
    case 6: return (PVOID)KsFilterFactoryUpdateCacheData;
    case 7: return (PVOID)KsFreeObjectCreateItemsByContext;
    case 8: return (PVOID)KsFilterAddTopologyConnections;
    case 9: return (PVOID)KsFilterCreatePinFactory;
    case 10: return (PVOID)KsFilterGetChildPinCount;
    case 11: return (PVOID)KsPinGetConnectedPinDeviceObject;
    case 12: return (PVOID)KsPinGetConnectedPinFileObject;
    case 13: return (PVOID)KsPinGetConnectedPinInterface;
    case 14: return (PVOID)KsRemoveItemFromObjectBag;
    case 15: return (PVOID)KsGetNodeIdFromIrp;
    case 16: return (PVOID)KsAddEvent;
    case 17: return (PVOID)KsGenerateEvents;
    case 18: return (PVOID)KsFilterAcquireProcessingMutex;
    case 19: return (PVOID)KsFilterAttemptProcessing;
    case 20: return (PVOID)KsFilterReleaseProcessingMutex;
    case 21: return (PVOID)KsPinAttemptProcessing;
    case 22: return (PVOID)KsPinGetAndGate;
    case 23: return (PVOID)KsPinRegisterIrpCompletionCallback;
    case 24: return (PVOID)KsProcessPinUpdate;
    case 25: return (PVOID)KsStreamPointerAdvanceOffsets;
    case 26: return (PVOID)KsStreamPointerGetIrp;
    case 27: return (PVOID)KsStreamPointerSetStatusCode;
    case 28: return (PVOID)KsCompletePendingRequest;
    case 29: return (PVOID)KsPinGetTrailingEdgeStreamPointer;
    case 30: return (PVOID)KsStreamPointerLock;
    default: return NULL;
    }
}

/* The image this code runs in: the stub maps it privately, so the driver
 * object names the stub, not this image. Walk back to its headers. */
static PUCHAR ownImage(VOID)
{
    PUCHAR p = (PUCHAR)((ULONG_PTR)WkK3References & ~(ULONG_PTR)0xFFF);
    ULONG pages;
    for (pages = 0; pages < 256; ++pages, p -= 0x1000) {
        const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)p;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 && dos->e_lfanew < 0x1000 &&
            ((const IMAGE_NT_HEADERS *)(p + dos->e_lfanew))->Signature == IMAGE_NT_SIGNATURE)
            return p;
    }
    return NULL;
}

static VOID importChecks(VOID)
{
    PUCHAR base = ownImage();
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_DATA_DIRECTORY *dir;
    const IMAGE_IMPORT_DESCRIPTOR *d;
    ULONG found[AVS_REBIND_COUNT], i, read = 0;
    char line[64];
    for (i = 0; i < AVS_REBIND_COUNT; ++i) found[i] = 0;
    report("own image headers", "", base != NULL);
    if (!base) return;
    nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (d = (const IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); dir->VirtualAddress && d->Name; ++d) {
        const ULONG *lookup = (const ULONG *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        const ULONG *iat = (const ULONG *)(base + d->FirstThunk);
        if (!sameFolded((const char *)(base + d->Name), "ks.sys")) continue;
        for (; *lookup; ++lookup, ++iat) {
            const char *name;
            ++read;
            if (*lookup & IMAGE_ORDINAL_FLAG32) continue;
            name = (const char *)(base + *lookup + 2);
            for (i = 0; i < AVS_REBIND_COUNT; ++i)
                if (same(name, avsRebindNames[i])) found[i] = *iat;
        }
    }
    for (i = 0; i < AVS_REBIND_COUNT; ++i) {
        report("import bound ", avsRebindNames[i], found[i] != 0);
        if (same(avsRebindNames[i], "KsGetNodeIdFromIrp")) nodeSlot = found[i];
    }
    {
        const char *p = "imports ks.sys read ";
        ULONG n = 0;
        while (*p) line[n++] = *p++;
        number(line + n, read);
        report(line, "", read >= AVS_REBIND_COUNT + 1);
    }
}

static VOID nodeChecks(VOID)
{
    PIRP irp = IoAllocateIrp(1, FALSE);
    PIO_STACK_LOCATION s;
    KSP_NODE node;
    ULONG id;
    report("IRP for KsGetNodeIdFromIrp", "", irp != NULL);
    if (!irp) return;
    IoSetNextIrpStackLocation(irp);
    s = IoGetCurrentIrpStackLocation(irp);
    RtlZeroMemory(&node, sizeof(node));
    s->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_PROPERTY;
    s->Parameters.DeviceIoControl.InputBufferLength = sizeof(node);
    s->Parameters.DeviceIoControl.Type3InputBuffer = &node;
    node.Property.Flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_TOPOLOGY;
    node.NodeId = 7;
    id = KsGetNodeIdFromIrp(irp);
    report("KsGetNodeIdFromIrp node 7", "", id == 7);
    node.Property.Flags = KSPROPERTY_TYPE_GET;
    id = KsGetNodeIdFromIrp(irp);
    report("KsGetNodeIdFromIrp filter node", "", id == KSFILTER_NODE);
    IoFreeIrp(irp);
}

VOID WkK3Entry(VOID)
{
    char line[48];
    const char *p;
    ULONG n = 0;
    importChecks();
    /* An unbound slot is already a failure; do not call through it. */
    if (nodeSlot) nodeChecks();
    else report("KsGetNodeIdFromIrp not called: its slot is unbound", "", 0);
    for (p = failures ? "RESULT FAIL (" : "RESULT PASS ("; *p; ++p) line[n++] = *p;
    number(line + n, failures);
    while (line[n]) ++n;
    for (p = " failure(s))"; *p; ++p) line[n++] = *p;
    line[n] = 0;
    {
        char text[64];
        ULONG i = 0;
        for (p = "WKKSK3: "; *p; ++p) text[i++] = *p;
        for (p = line; *p; ++p) text[i++] = *p;
        text[i++] = '\r';
        text[i++] = '\n';
        text[i] = 0;
        out(text);
    }
}
