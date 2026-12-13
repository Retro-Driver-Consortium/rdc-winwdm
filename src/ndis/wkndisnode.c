/* WKNDIS.SYS on Windows 95: the child device of each ready adapter (design
 * record 0030, section 3.8; question 266); see wkndisnode.h.
 *
 * The adapter's device is the miniport's, which the host drives (wkndis.c),
 * so the host answers its BusRelations: one child per ready adapter,
 * WKNDIS\ADAPTER\<12 hexadecimal digits of the permanent address>, a
 * device of the miniport's driver object whose IRPs the host's dispatch
 * hands here. WINWDM.386 reports such a child to CONFIGMG as a device node
 * of that id (kernel/vxd_pnp.c, newChild and enumHandler); the node keeps
 * its installation across arrivals of the same adapter, since its id is the
 * adapter's address. Nothing but WINWDM.386's own queries reaches a child:
 * its node's loader is NDIS.VXD, not WINWDM.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndisnode.h"

#define TAG 0x43444E57UL                 /* "WNDC" */
#define NODE_MAX (WKN_LIVE_MAX * 2)      /* a stopped adapter's old child may wait beside its new one */

typedef struct {
    PDEVICE_OBJECT Fdo;                  /* the adapter's device; 0 when the entry is free */
    PDEVICE_OBJECT Pdo;                  /* the child */
    BOOLEAN Present;                     /* reported in BusRelations */
    UCHAR Address[6];
} NODE;

static KSPIN_LOCK nodeLock;              /* zero: unlocked (wkndis.h) */
static NODE table[NODE_MAX];
static BOOLEAN wanted;

static const WCHAR deviceId[] = L"WKNDIS\\ADAPTER";
/* The device's description until its INF gives one: wording approval in roadmap question 566. */
static const WCHAR description[] = L"WINWDM network adapter";

VOID NTAPI WkNdisNodes(VOID)
{
    wanted = TRUE;
}

/* TRUE once WINWDM.386 asked for the nodes: on Windows 95 only. */
BOOLEAN WkNdisNodesWanted(VOID)
{
    return wanted;
}

static BOOLEAN sameAddress(const UCHAR *a, const UCHAR *b)
{
    unsigned i;
    for (i = 0; i < 6; ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

void WkNdisNodeReady(WKN_ADAPTER *a)
{
    KIRQL old;
    unsigned i, k;
    PDEVICE_OBJECT pdo;
    BOOLEAN have = FALSE;
    if (!wanted) return;
    KeAcquireSpinLock(&nodeLock, &old);
    for (i = 0; i < NODE_MAX; ++i) {
        NODE *n = &table[i];
        if (n->Fdo != a->Fdo || !n->Present) continue;
        if (sameAddress(n->Address, a->Address)) have = TRUE;
        else n->Present = FALSE;         /* restarted with another address: a new node */
    }
    KeReleaseSpinLock(&nodeLock, old);
    if (!have) {
        if (!NT_SUCCESS(IoCreateDevice(a->Fdo->DriverObject, sizeof(ULONG), NULL, FILE_DEVICE_NETWORK, 0, FALSE, &pdo))) {
            DbgPrint("wkndis: no device for the adapter's node\n");
            return;
        }
        if (!WkNdisTrackDevice(pdo)) {
            IoDeleteDevice(pdo);
            DbgPrint("wkndis: no record for the adapter's node\n");
            return;
        }
        KeAcquireSpinLock(&nodeLock, &old);
        for (i = 0; i < NODE_MAX && table[i].Fdo; ++i) ;
        if (i < NODE_MAX) {
            table[i].Fdo = a->Fdo;
            table[i].Pdo = pdo;
            table[i].Present = TRUE;
            for (k = 0; k < 6; ++k) table[i].Address[k] = a->Address[k];
        }
        KeReleaseSpinLock(&nodeLock, old);
        if (i == NODE_MAX) {
            WkNdisDeleteHostDevice(pdo);
            DbgPrint("wkndis: no room for the adapter's node\n");
            return;
        }
        pdo->Flags &= ~DO_DEVICE_INITIALIZING;
    }
    IoInvalidateDeviceRelations(a->Pdo, BusRelations);
}

void WkNdisNodeGone(WKN_ADAPTER *a)
{
    KIRQL old;
    unsigned i;
    KeAcquireSpinLock(&nodeLock, &old);
    for (i = 0; i < NODE_MAX; ++i) if (table[i].Fdo == a->Fdo) table[i].Present = FALSE;
    KeReleaseSpinLock(&nodeLock, old);
}

static ULONG presentOf(PDEVICE_OBJECT fdo)
{
    ULONG n = 0;
    unsigned i;
    for (i = 0; i < NODE_MAX; ++i) if (table[i].Fdo == fdo && table[i].Present) ++n;
    return n;
}

void WkNdisNodeRelations(WKN_ADAPTER *a, PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PDEVICE_RELATIONS before, list;
    ULONG count, room, i;
    KIRQL old;
    if (!wanted || sp->Parameters.QueryDeviceRelations.Type != BusRelations) return;
    /* What a driver above answered stays in the answer. */
    before = NT_SUCCESS(irp->IoStatus.Status) ? (PDEVICE_RELATIONS)irp->IoStatus.Information : NULL;
    count = before ? before->Count : 0;
    KeAcquireSpinLock(&nodeLock, &old);
    room = presentOf(a->Fdo);
    KeReleaseSpinLock(&nodeLock, old);
    list = ExAllocatePoolWithTag(PagedPool, sizeof(DEVICE_RELATIONS) + (count + room) * sizeof(PDEVICE_OBJECT), TAG);
    if (!list) {
        /* The answer left as it was: no child is taken away for want of pool. */
        DbgPrint("wkndis: no pool for the adapter's relations\n");
        return;
    }
    for (i = 0; i < count; ++i) list->Objects[i] = before->Objects[i];
    KeAcquireSpinLock(&nodeLock, &old);
    for (i = 0; i < NODE_MAX && room; ++i)
        if (table[i].Fdo == a->Fdo && table[i].Present) {
            ObReferenceObject(table[i].Pdo);  /* the relations' reference, the PnP manager's to drop */
            list->Objects[count++] = table[i].Pdo;
            --room;
        }
    KeReleaseSpinLock(&nodeLock, old);
    list->Count = count;
    if (before) ExFreePool(before);
    irp->IoStatus.Information = (ULONG_PTR)list;
    irp->IoStatus.Status = STATUS_SUCCESS;
}

void WkNdisNodeParentRemoved(WKN_ADAPTER *a)
{
    PDEVICE_OBJECT gone[NODE_MAX];
    unsigned i, n = 0;
    KIRQL old;
    KeAcquireSpinLock(&nodeLock, &old);
    for (i = 0; i < NODE_MAX; ++i)
        if (table[i].Fdo == a->Fdo) {
            gone[n++] = table[i].Pdo;
            table[i].Fdo = NULL;
            table[i].Pdo = NULL;
            table[i].Present = FALSE;
        }
    KeReleaseSpinLock(&nodeLock, old);
    for (i = 0; i < n; ++i) WkNdisDeleteHostDevice(gone[i]);
}

/* A copy of text with two terminating zeros, so that it reads as a string
 * and as a list of one, in pool the caller of the query frees. */
static PWSTR text(const WCHAR *s, ULONG chars)
{
    PWSTR out = ExAllocatePoolWithTag(PagedPool, (chars + 2) * sizeof(WCHAR), TAG);
    ULONG i;
    if (!out) return NULL;
    for (i = 0; i < chars; ++i) out[i] = s[i];
    out[chars] = 0;
    out[chars + 1] = 0;
    return out;
}

static PWSTR instanceId(const UCHAR address[6])
{
    static const char hex[] = "0123456789ABCDEF";
    WCHAR s[12];
    unsigned i;
    for (i = 0; i < 6; ++i) {
        s[2 * i] = (WCHAR)hex[address[i] >> 4];
        s[2 * i + 1] = (WCHAR)hex[address[i] & 15];
    }
    return text(s, 12);
}

static NTSTATUS answer(PIRP irp, PVOID information)
{
    if (!information) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Information = (ULONG_PTR)information;
    return STATUS_SUCCESS;
}

BOOLEAN WkNdisNodeDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS s = irp->IoStatus.Status;
    BOOLEAN present = FALSE, found = FALSE, drop = FALSE;
    UCHAR address[6];
    KIRQL old;
    unsigned i, k;
    KeAcquireSpinLock(&nodeLock, &old);
    for (i = 0; i < NODE_MAX; ++i)
        if (table[i].Fdo && table[i].Pdo == device) {
            found = TRUE;
            present = table[i].Present;
            for (k = 0; k < 6; ++k) address[k] = table[i].Address[k];
            /* Removed while no longer reported: it goes now (a child
             * still reported goes with the adapter's device). */
            if (sp->MajorFunction == IRP_MJ_PNP && sp->MinorFunction == IRP_MN_REMOVE_DEVICE && !present) {
                table[i].Fdo = NULL;
                table[i].Pdo = NULL;
                drop = TRUE;
            }
            break;
        }
    KeReleaseSpinLock(&nodeLock, old);
    if (!found) return FALSE;
    if (sp->MajorFunction == IRP_MJ_PNP) {
        switch (sp->MinorFunction) {
        case IRP_MN_QUERY_ID:
            switch (sp->Parameters.QueryId.IdType) {
            case BusQueryDeviceID:
                s = answer(irp, text(deviceId, sizeof(deviceId) / sizeof(WCHAR) - 1));
                break;
            case BusQueryHardwareIDs:
                s = answer(irp, text(deviceId, sizeof(deviceId) / sizeof(WCHAR) - 1));
                break;
            case BusQueryInstanceID:
                s = answer(irp, instanceId(address));
                break;
            default:
                break;
            }
            break;
        case IRP_MN_QUERY_DEVICE_TEXT:
            if (sp->Parameters.QueryDeviceText.DeviceTextType == DeviceTextDescription)
                s = answer(irp, text(description, sizeof(description) / sizeof(WCHAR) - 1));
            break;
        case IRP_MN_QUERY_DEVICE_RELATIONS:
            if (sp->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
                PDEVICE_RELATIONS list = ExAllocatePoolWithTag(PagedPool, sizeof(DEVICE_RELATIONS), TAG);
                if (list) {
                    ObReferenceObject(device);
                    list->Count = 1;
                    list->Objects[0] = device;
                }
                s = answer(irp, list);
            }
            break;
        case IRP_MN_START_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE: case IRP_MN_CANCEL_REMOVE_DEVICE:
        case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE: case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL: case IRP_MN_REMOVE_DEVICE: case IRP_MN_QUERY_CAPABILITIES:
            s = STATUS_SUCCESS;
            break;
        default:
            break;
        }
    } else if (sp->MajorFunction == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        if (sp->MinorFunction == IRP_MN_SET_POWER || sp->MinorFunction == IRP_MN_QUERY_POWER) s = STATUS_SUCCESS;
    } else if (sp->MajorFunction != IRP_MJ_SYSTEM_CONTROL) {
        s = STATUS_INVALID_DEVICE_REQUEST;
    }
    irp->IoStatus.Status = s;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    if (drop) WkNdisDeleteHostDevice(device);
    *result = s;
    return TRUE;
}
