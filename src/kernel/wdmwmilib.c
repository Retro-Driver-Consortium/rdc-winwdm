/* WMILIB.SYS's three routines for the systems that have no such file
 * (design record 0213), written from the Windows 2000 DDK's headers and the
 * WDK's documentation of the routines and of the WMI minor codes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdmwmilib.h"

/* A driver's pool block freed and its IRP completed as the driver's own call
 * would be, by the routines that hosted drivers import and not by those the
 * image's own files link to: the VMM image's, and on NT 3.x the driver host's
 * (WhNt3IrpOverride in host/hwdm.c), which keeps a record of the IRP. */
#ifdef WK_VMM
VOID WkHostedPoolFree(PVOID address);
VOID FASTCALL WvIofCompleteRequest(PIRP irp, CCHAR boost);
#define freePool(p) WkHostedPoolFree(p)
#define complete(irp, boost) WvIofCompleteRequest(irp, boost)
#else
extern ULONG WhNtVersion;               /* host/host.h */
VOID NTAPI WhNt3CompleteRequest(PIRP irp, CCHAR boost);     /* host/hirp.h */
#define freePool(p) ExFreePool(p)
static VOID complete(PIRP irp, CCHAR boost)
{
    if (WhNtVersion < 0x0400) WhNt3CompleteRequest(irp, boost);
    else IoCompleteRequest(irp, boost);
}
#endif

/* IRP_MJ_SYSTEM_CONTROL's minor codes. */
#define MN_QUERY_ALL_DATA 0
#define MN_QUERY_SINGLE_INSTANCE 1
#define MN_CHANGE_SINGLE_INSTANCE 2
#define MN_CHANGE_SINGLE_ITEM 3
#define MN_ENABLE_EVENTS 4
#define MN_DISABLE_EVENTS 5
#define MN_ENABLE_COLLECTION 6
#define MN_DISABLE_COLLECTION 7
#define MN_REGINFO 8
#define MN_EXECUTE_METHOD 9

#define GUID_NOT_FOUND ((NTSTATUS)0xc0000295L)
#define INSTANCE_NOT_FOUND ((NTSTATUS)0xc0000296L)
#define READ_ONLY ((NTSTATUS)0xc00002c6L)
#define TOO_SMALL ((NTSTATUS)0xc0000023L)
#define NOT_SUPPORTED_REQUEST ((NTSTATUS)0xc0000010L)
#define BAD_REQUEST ((NTSTATUS)0xc000000dL)    /* STATUS_INVALID_PARAMETER */

#define FLAG_FIXED_INSTANCE_SIZE 0x10UL
#define FLAG_TOO_SMALL 0x20UL
#define FLAG_STATIC_INSTANCE_NAMES 0x80UL
#define REG_INSTANCE_BASENAME 0x8UL
#define REG_INSTANCE_PDO 0x20UL

/* The offsets of the WNODE structures (wmistr.h), x86. */
#define NODE_SIZE 0                 /* WNODE_HEADER.BufferSize */
#define NODE_FLAGS 44
#define ALL_BLOCK_OFFSET 48
#define ALL_COUNT 52
#define ALL_TABLE 60                /* {offset, length} for each instance */
#define ONE_INDEX 52
#define ONE_BLOCK_OFFSET 56
#define ONE_BLOCK_SIZE 60
#define ITEM_ID 56
#define ITEM_BLOCK_OFFSET 60
#define ITEM_SIZE 64
#define METHOD_ID 56
#define METHOD_BLOCK_OFFSET 60
#define METHOD_BLOCK_SIZE 64
#define TOO_SMALL_NEEDED 48
#define TOO_SMALL_BYTES 56
/* What each request holds before its data. */
#define ONE_BYTES 64
#define ITEM_BYTES 68
#define METHOD_BYTES 68
#define REG_HEADER 20               /* WMIREGINFOW before its GUIDs */
#define REG_GUID 28                 /* WMIREGGUIDW */

#define FIELD(buffer, offset) (*(ULONG *)((PUCHAR)(buffer) + (offset)))

/* Parameters.WMI, the four words of Parameters.Others. */
#define PROVIDER(stack) ((PDEVICE_OBJECT)(stack)->Parameters.Others.Argument1)
#define DATA_PATH(stack) ((const UCHAR *)(stack)->Parameters.Others.Argument2)
#define BYTES(stack) ((ULONG)(ULONG_PTR)(stack)->Parameters.Others.Argument3)
#define BUFFER(stack) ((PUCHAR)(stack)->Parameters.Others.Argument4)

static VOID copy(PVOID to, const VOID *from, ULONG bytes)
{
    PUCHAR t = to;
    const UCHAR *f = from;
    while (bytes--) *t++ = *f++;
}

static ULONG align8(ULONG value) { return (value + 7) & ~7UL; }

/* The data a request names lies inside its buffer. */
static BOOLEAN inside(ULONG offset, ULONG bytes, ULONG size) { return offset <= size && bytes <= size - offset; }

/* Data a request supplies: past the request's own fields, and in its buffer. */
static BOOLEAN given(ULONG offset, ULONG bytes, ULONG fields, ULONG size)
{
    return offset >= fields && inside(offset, bytes, size);
}

static NTSTATUS answer(PIRP irp, NTSTATUS status, ULONG information, ULONG *disposition)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    *disposition = WK_WMI_IRP_NOT_COMPLETED;
    return status;
}

/* A counted string as WMI keeps it: the bytes, then the characters. */
static ULONG countedBytes(const UNICODE_STRING *s) { return 2 + (s ? s->Length : 0); }

static ULONG putCounted(PUCHAR at, const UNICODE_STRING *s)
{
    USHORT length = s ? s->Length : 0;
    copy(at, &length, 2);
    if (length) copy(at + 2, s->Buffer, length);
    return 2 + length;
}

static NTSTATUS registration(WK_WMILIB_CONTEXT *context, PDEVICE_OBJECT device, PIRP irp, PUCHAR buffer, ULONG size,
    ULONG *disposition)
{
    UNICODE_STRING name = { 0, 0, NULL }, mof = { 0, 0, NULL };
    PUNICODE_STRING path = NULL;
    PDEVICE_OBJECT pdo = NULL;
    ULONG flags = 0, needed, at, i;
    NTSTATUS status = context->QueryWmiRegInfo(device, &flags, &name, &path, &mof, &pdo);
    if (!NT_SUCCESS(status)) {
        if (name.Buffer) freePool(name.Buffer);
        return answer(irp, status, 0, disposition);
    }
    needed = REG_HEADER + context->GuidCount * REG_GUID;
    needed += countedBytes(path) + countedBytes(&mof);
    if (!(flags & REG_INSTANCE_PDO)) needed += countedBytes(&name);
    if (needed > size) {
        /* The size wanted, for the next request. */
        if (size >= sizeof(ULONG)) FIELD(buffer, 0) = needed;
        status = answer(irp, TOO_SMALL, size >= sizeof(ULONG) ? sizeof(ULONG) : 0, disposition);
    } else {
        for (i = 0; i < needed; ++i) buffer[i] = 0;
        FIELD(buffer, 0) = needed;
        FIELD(buffer, 16) = context->GuidCount;
        at = REG_HEADER + context->GuidCount * REG_GUID;
        FIELD(buffer, 8) = at;
        at += putCounted(buffer + at, path);
        FIELD(buffer, 12) = at;
        at += putCounted(buffer + at, &mof);
        for (i = 0; i < context->GuidCount; ++i) {
            PUCHAR entry = buffer + REG_HEADER + i * REG_GUID;
            ULONG guidFlags = context->GuidList[i].Flags | flags;
            copy(entry, context->GuidList[i].Guid, 16);
            if (!(flags & REG_INSTANCE_PDO)) guidFlags |= REG_INSTANCE_BASENAME;
            FIELD(entry, 16) = guidFlags;
            FIELD(entry, 20) = context->GuidList[i].InstanceCount;
            FIELD(entry, 24) = flags & REG_INSTANCE_PDO ? (ULONG)(ULONG_PTR)pdo : at;
        }
        if (!(flags & REG_INSTANCE_PDO)) putCounted(buffer + at, &name);
        status = answer(irp, STATUS_SUCCESS, needed, disposition);
    }
    /* "The caller will call ExFreePool with the buffer returned." */
    if (name.Buffer) freePool(name.Buffer);
    return status;
}

NTSTATUS NTAPI WkWmiSystemControl(WK_WMILIB_CONTEXT *context, PDEVICE_OBJECT device, PIRP irp, ULONG *disposition)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = stack->MinorFunction;
    PUCHAR buffer = BUFFER(stack), block;
    ULONG size = BYTES(stack), index, instance, offset, avail;

    if (minor > MN_EXECUTE_METHOD) {
        *disposition = WK_WMI_IRP_NOT_WMI;
        return STATUS_SUCCESS;
    }
    if (PROVIDER(stack) != device) {
        *disposition = WK_WMI_IRP_FORWARD;
        return STATUS_SUCCESS;
    }
    if (minor == MN_REGINFO) return registration(context, device, irp, buffer, size, disposition);

    for (index = 0; index < context->GuidCount; ++index) {
        const UCHAR *a = (const UCHAR *)context->GuidList[index].Guid, *b = DATA_PATH(stack);
        ULONG i;
        for (i = 0; i < 16 && a[i] == b[i]; ++i) {}
        if (i == 16) break;
    }
    if (index == context->GuidCount) return answer(irp, GUID_NOT_FOUND, 0, disposition);

    if (minor >= MN_ENABLE_EVENTS && minor <= MN_DISABLE_COLLECTION) {
        if (!context->WmiFunctionControl) return answer(irp, STATUS_SUCCESS, 0, disposition);
        *disposition = WK_WMI_IRP_PROCESSED;
        return context->WmiFunctionControl(device, irp, index, minor >= MN_ENABLE_COLLECTION,
            (BOOLEAN)(minor == MN_ENABLE_EVENTS || minor == MN_ENABLE_COLLECTION));
    }

    if (minor == MN_QUERY_ALL_DATA) {
        ULONG count = context->GuidList[index].InstanceCount;
        /* A table too large for any buffer reaches past every one. */
        offset = count > ((ULONG)~0UL - ALL_TABLE - 7) / 8 ? (ULONG)~7UL : align8(ALL_TABLE + count * 8);
        /* Kept for WkWmiCompleteRequest wherever a size answer fits. */
        if (size >= TOO_SMALL_BYTES) {
            FIELD(buffer, ALL_BLOCK_OFFSET) = offset;
            FIELD(buffer, ALL_COUNT) = count;
        }
        *disposition = WK_WMI_IRP_PROCESSED;
        if (size < offset) return context->QueryWmiDataBlock(device, irp, index, 0, count, NULL, 0, NULL);
        /* The driver's lengths go into the table's second half, which
         * WkWmiCompleteRequest spreads into {offset, length} pairs. */
        return context->QueryWmiDataBlock(device, irp, index, 0, count,
            (PULONG)(buffer + ALL_TABLE) + count, size - offset, buffer + offset);
    }

    if (size < (minor == MN_CHANGE_SINGLE_ITEM ? (ULONG)ITEM_BYTES :
                minor == MN_EXECUTE_METHOD ? (ULONG)METHOD_BYTES : (ULONG)ONE_BYTES))
        return answer(irp, BAD_REQUEST, 0, disposition);
    /* An instance named by text has no index here: this routine knows no
     * names, and Windows' own answers the same. */
    if (!(FIELD(buffer, NODE_FLAGS) & FLAG_STATIC_INSTANCE_NAMES))
        return answer(irp, INSTANCE_NOT_FOUND, 0, disposition);
    instance = FIELD(buffer, ONE_INDEX);
    if (instance >= context->GuidList[index].InstanceCount) return answer(irp, INSTANCE_NOT_FOUND, 0, disposition);

    if (minor == MN_QUERY_SINGLE_INSTANCE) {
        offset = FIELD(buffer, ONE_BLOCK_OFFSET);
        /* At the buffer's end there is no room; elsewhere outside it, or inside
         * the fields, it is no place. */
        if (offset < ONE_BYTES || offset > size) return answer(irp, BAD_REQUEST, 0, disposition);
        avail = size - offset;
        *disposition = WK_WMI_IRP_PROCESSED;
        return context->QueryWmiDataBlock(device, irp, index, instance, 1,
            avail ? (PULONG)(buffer + ONE_BLOCK_SIZE) : NULL, avail, avail ? buffer + offset : NULL);
    }
    if (minor == MN_CHANGE_SINGLE_INSTANCE) {
        if (!context->SetWmiDataBlock) return answer(irp, READ_ONLY, 0, disposition);
        if (!given(FIELD(buffer, ONE_BLOCK_OFFSET), FIELD(buffer, ONE_BLOCK_SIZE), ONE_BYTES, size))
            return answer(irp, BAD_REQUEST, 0, disposition);
        block = buffer + FIELD(buffer, ONE_BLOCK_OFFSET);
        *disposition = WK_WMI_IRP_PROCESSED;
        return context->SetWmiDataBlock(device, irp, index, instance, FIELD(buffer, ONE_BLOCK_SIZE), block);
    }
    if (minor == MN_CHANGE_SINGLE_ITEM) {
        if (!context->SetWmiDataItem) return answer(irp, READ_ONLY, 0, disposition);
        if (!given(FIELD(buffer, ITEM_BLOCK_OFFSET), FIELD(buffer, ITEM_SIZE), ITEM_BYTES, size))
            return answer(irp, BAD_REQUEST, 0, disposition);
        block = buffer + FIELD(buffer, ITEM_BLOCK_OFFSET);
        *disposition = WK_WMI_IRP_PROCESSED;
        return context->SetWmiDataItem(device, irp, index, instance, FIELD(buffer, ITEM_ID),
            FIELD(buffer, ITEM_SIZE), block);
    }
    if (!context->ExecuteWmiMethod) return answer(irp, NOT_SUPPORTED_REQUEST, 0, disposition);
    offset = FIELD(buffer, METHOD_BLOCK_OFFSET);
    if (!given(offset, FIELD(buffer, METHOD_BLOCK_SIZE), METHOD_BYTES, size)) return answer(irp, BAD_REQUEST, 0, disposition);
    *disposition = WK_WMI_IRP_PROCESSED;
    return context->ExecuteWmiMethod(device, irp, index, instance, FIELD(buffer, METHOD_ID),
        FIELD(buffer, METHOD_BLOCK_SIZE), size - offset, buffer + offset);
}

NTSTATUS NTAPI WkWmiCompleteRequest(PDEVICE_OBJECT device, PIRP irp, NTSTATUS status, ULONG used, CCHAR boost)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = stack->MinorFunction;
    PUCHAR buffer = BUFFER(stack);
    ULONG size = BYTES(stack), offset = 0, information = 0;
    BOOLEAN returnsData = minor == MN_QUERY_ALL_DATA || minor == MN_QUERY_SINGLE_INSTANCE || minor == MN_EXECUTE_METHOD;
    (void)device;

    if (returnsData) {
        offset = minor == MN_QUERY_ALL_DATA ? (size >= TOO_SMALL_BYTES ? FIELD(buffer, ALL_BLOCK_OFFSET) : 0) :
            minor == MN_QUERY_SINGLE_INSTANCE ? (size >= ONE_BYTES ? FIELD(buffer, ONE_BLOCK_OFFSET) : 0) :
            (size >= METHOD_BYTES ? FIELD(buffer, METHOD_BLOCK_OFFSET) : 0);
        /* Nothing is written past the buffer: not its fields, and no more
         * data than it holds is reported as returned. */
        if (NT_SUCCESS(status) && (size < (minor == MN_QUERY_ALL_DATA ? (ULONG)ALL_TABLE :
                minor == MN_EXECUTE_METHOD ? (ULONG)METHOD_BYTES : (ULONG)ONE_BYTES) || !inside(offset, used, size)))
            status = TOO_SMALL;
        /* Each instance's data lies in what the driver says it wrote. */
        if (NT_SUCCESS(status) && minor == MN_QUERY_ALL_DATA) {
            ULONG count = FIELD(buffer, ALL_COUNT), i, at = offset;
            const ULONG *length = (const ULONG *)(buffer + ALL_TABLE) + count;
            if (offset < ALL_TABLE || count > (offset - ALL_TABLE) / 8) status = BAD_REQUEST;
            else for (i = 0; i < count; ++i) {
                if (!inside(at, length[i], offset + used)) { status = BAD_REQUEST; break; }
                at = align8(at + length[i]);
            }
        }
    }
    if (returnsData && status == TOO_SMALL) {
        if (size >= TOO_SMALL_BYTES) {
            /* Its layout is WNODE_TOO_SMALL's now, and no other's. */
            FIELD(buffer, NODE_FLAGS) = FLAG_TOO_SMALL;
            FIELD(buffer, TOO_SMALL_NEEDED) = used > (ULONG)~0UL - offset ? (ULONG)~0UL : offset + used;
            FIELD(buffer, NODE_SIZE) = TOO_SMALL_BYTES;
            status = STATUS_SUCCESS;
            information = TOO_SMALL_BYTES;
        }
    } else if (returnsData && NT_SUCCESS(status)) {
        if (minor == MN_QUERY_ALL_DATA) {
            ULONG count = FIELD(buffer, ALL_COUNT), i, at = offset;
            const ULONG *length = (const ULONG *)(buffer + ALL_TABLE) + count;
            for (i = 0; i < count; ++i) {
                ULONG n = length[i];
                FIELD(buffer, ALL_TABLE + i * 8) = at;
                FIELD(buffer, ALL_TABLE + i * 8 + 4) = n;
                at = align8(at + n);
            }
            /* The table is there, not one fixed size. */
            FIELD(buffer, NODE_FLAGS) &= ~FLAG_FIXED_INSTANCE_SIZE;
        } else
            FIELD(buffer, minor == MN_QUERY_SINGLE_INSTANCE ? ONE_BLOCK_SIZE : METHOD_BLOCK_SIZE) = used;
        information = offset + used;
        FIELD(buffer, NODE_SIZE) = information;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    complete(irp, boost);
    return status;
}

/* No consumer asks on these systems: the event is discarded, and its data,
 * which the routine takes over, freed. */
NTSTATUS NTAPI WkWmiFireEvent(PDEVICE_OBJECT device, const GUID *guid, ULONG instance, ULONG bytes, PVOID data)
{
    (void)device; (void)guid; (void)instance; (void)bytes;
    if (data) freePool(data);
    return STATUS_SUCCESS;
}

static int sameName(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

void *NTAPI WkWmiLookup(const char *name)
{
    if (sameName(name, "WmiSystemControl")) return (void *)WkWmiSystemControl;
    if (sameName(name, "WmiCompleteRequest")) return (void *)WkWmiCompleteRequest;
    if (sameName(name, "WmiFireEvent")) return (void *)WkWmiFireEvent;
    return 0;
}
