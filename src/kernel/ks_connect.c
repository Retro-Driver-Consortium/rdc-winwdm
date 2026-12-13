/* Counted NT file names carry the pin class, a separator and binary create data. */
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_QEMU_MAP98)
#include "ks_avstream_private.h"
#include "ks_avstream_trace.h"
#else
#define _KSDDK_
#include "nt_legacy.h"
#include <ks.h>
#include "wkw120_private.h"
#endif
#ifdef WK_AVS_NATIVE
/* The supplement already imports the kernel's byte comparison. */
#undef IsEqualGUID
#define IsEqualGUID(a, b) (RtlCompareMemory((a), (b), sizeof(GUID)) == sizeof(GUID))
#endif


static const WCHAR pinName[] = KSSTRING_Pin L"\\";
#define PIN_PREFIX_BYTES (sizeof(pinName) - sizeof(WCHAR))
/* MSVC 6.0 takes no designated initializer: there the first member of the
 * union, the structure of Set, Id and Flags, in order. */
#ifdef _MSC_VER
static const KSIDENTIFIER defaultInterface = {
    {{{0x1a8766a0,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}}, KSINTERFACE_STANDARD_STREAMING, 0}}
};
static const KSIDENTIFIER defaultMedium = {
    {{{0x4747b320,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}}, KSMEDIUM_STANDARD_DEVIO, 0}}
};
#else
static const KSIDENTIFIER defaultInterface = {
    .Set = {0x1a8766a0,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}},
    .Id = KSINTERFACE_STANDARD_STREAMING
};
static const KSIDENTIFIER defaultMedium = {
    .Set = {0x4747b320,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}},
    .Id = KSMEDIUM_STANDARD_DEVIO
};
#endif
static const GUID wildcard = {0};

/* KSDATAFORMAT.FormatSize excludes the quadword-aligned attribute list.
 * A create caller supplies its own format, while the receive side supplies
 * the actual length of the captured name. */
static NTSTATUS formatExtent(const KSDATAFORMAT *format, ULONG capacity, PULONG extent)
{
    ULONG size = format->FormatSize;
    KSMULTIPLE_ITEM list;
    const UCHAR *cursor;
    ULONG remaining, i;
    if (size < sizeof(*format) || size > capacity) return STATUS_INVALID_BUFFER_SIZE;
    *extent = size;
    if (!(format->Flags & KSDATAFORMAT_ATTRIBUTES)) return STATUS_SUCCESS;
    size = (size + 7) & ~7UL;
    if (size > capacity || capacity - size < sizeof(list)) return STATUS_INVALID_BUFFER_SIZE;
    cursor = (const UCHAR *)format + size;
    RtlCopyMemory(&list, cursor, sizeof(list));
    if (list.Size < sizeof(list) || list.Size > capacity - size) return STATUS_INVALID_BUFFER_SIZE;
    cursor += sizeof(list);
    remaining = list.Size - sizeof(list);
    for (i = 0; i < list.Count; ++i) {
        ULONG itemSize;
        if (remaining < sizeof(KSATTRIBUTE)) return STATUS_INVALID_BUFFER_SIZE;
        RtlCopyMemory(&itemSize, cursor, sizeof(itemSize));
        if (itemSize < sizeof(KSATTRIBUTE) || itemSize > remaining) return STATUS_INVALID_BUFFER_SIZE;
        itemSize = (itemSize + 7) & ~7UL;
        if (itemSize > remaining) return STATUS_INVALID_BUFFER_SIZE;
        cursor += itemSize;
        remaining -= itemSize;
    }
    if (remaining) return STATUS_INVALID_BUFFER_SIZE;
    *extent = size + list.Size;
    return STATUS_SUCCESS;
}

#if defined(WK_AVS_QEMU_MAP98) || (defined(WK_AVS_NATIVE) && !defined(WK_AVS_TEST))
#define AVS_POINTER_CONNECT
BOOLEAN WkAvsHasUserMapper(VOID);
#if defined(WK_AVS_QEMU_MAP98) || defined(WK_AVS_NATIVE)
BOOLEAN WkW120AvsUses9xMapper(VOID);
#endif

/* The 98 family's pointer form, through the qualification mapper, the
 * reserved mappings under the approximate option or the bridge's user
 * mapper (record 0050, section 4). */
static BOOLEAN pointerConnect(VOID)
{
#if defined(WK_AVS_QEMU_MAP98) || defined(WK_AVS_NATIVE)
    if (WkW120AvsUses9xMapper()) return TRUE;
#endif
    return WkAvsHasUserMapper();
}
#endif

NTSTATUS NTAPI KsCreatePin(HANDLE filter, PKSPIN_CONNECT connect, ACCESS_MASK access, PHANDLE result)
{
    const KSDATAFORMAT *format;
    const VOID *tail = connect;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    ULONG bytes, limit = 0xfffe - PIN_PREFIX_BYTES - sizeof(*connect);
    NTSTATUS status;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    if (!filter || !connect) return STATUS_INVALID_PARAMETER;
#ifdef AVS_POINTER_CONNECT
    if (pointerConnect()) {
        bytes = sizeof(connect);
        tail = &connect;
    } else
#endif
    {
        format = (const KSDATAFORMAT *)(connect + 1);
        if (format->FormatSize < sizeof(*format)) return STATUS_INVALID_BUFFER_SIZE;
        if (format->FormatSize > limit) return STATUS_NAME_TOO_LONG;
        status = formatExtent(format, limit, &bytes);
        if (!NT_SUCCESS(status)) return status;
        bytes += sizeof(*connect);
    }
    name.Length = name.MaximumLength = (USHORT)(PIN_PREFIX_BYTES + ((bytes + 1) & ~1UL));
    name.Buffer = ExAllocatePool(PagedPool, name.Length);
    if (!name.Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(name.Buffer, pinName, PIN_PREFIX_BYTES);
    RtlCopyMemory((PUCHAR)name.Buffer + PIN_PREFIX_BYTES, tail, bytes);
    if (bytes & 1) ((PUCHAR)name.Buffer)[name.Length - 1] = 0;
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, filter, NULL);
    status = ZwCreateFile(result, access, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0,
                          FILE_OPEN, 0, NULL, 0);
    ExFreePool(name.Buffer);
    return status;
}

static BOOLEAN supportsId(const KSIDENTIFIER *id, const KSIDENTIFIER *items, ULONG count,
                          const KSIDENTIFIER *fallback)
{
    ULONG i;
    if (!count) { items = fallback; count = 1; }
    if (!items || id->Flags) return FALSE;
    for (i = 0; i < count; ++i)
        if (id->Id == items[i].Id && IsEqualGUID(&id->Set, &items[i].Set)) return TRUE;
    return FALSE;
}

static NTSTATUS supportsFormat(const KSPIN_DESCRIPTOR *pin, const KSDATAFORMAT *format)
{
    ULONG i;
    if (format->Reserved || (pin->DataRangesCount && !pin->DataRanges)) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < pin->DataRangesCount; ++i) {
        const KSDATARANGE *range = pin->DataRanges[i];
        if (!range || range->FormatSize < sizeof(*range)) return STATUS_INVALID_PARAMETER;
        if (range->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) continue;
        if (IsEqualGUID(&range->MajorFormat, &wildcard)) return STATUS_SUCCESS;
        if (!IsEqualGUID(&range->MajorFormat, &format->MajorFormat)) continue;
        if (IsEqualGUID(&range->SubFormat, &wildcard)) return STATUS_SUCCESS;
        if (IsEqualGUID(&range->SubFormat, &format->SubFormat) &&
            (IsEqualGUID(&range->Specifier, &format->Specifier) ||
             IsEqualGUID(&range->Specifier, &wildcard))) return STATUS_SUCCESS;
    }
    return STATUS_NO_MATCH;
}

#ifdef AVS_POINTER_CONNECT
/* NTKERN can label a private-arena caller KernelMode. Its request still
 * runs on the calling thread (record 0050, section 4), so the alias mapper
 * can capture it. For shared and system addresses use a guarded direct
 * read when 98 SE KS.SYS would skip ProbeForRead (VA 0x18df8). */
static NTSTATUS read9xConnect(PVOID address, ULONG offset, ULONG size,
                              BOOLEAN useMapper, PVOID target)
{
    PVOID mapped, view;
    PMDL mdl;
    NTSTATUS status;
    if (!address || (ULONG_PTR)address > ~(ULONG_PTR)0 - offset - size)
        return STATUS_INVALID_USER_BUFFER;
    address = (PUCHAR)address + offset;
    if (useMapper) {
        status = WkAvsMap(address, size, UserMode, IoReadAccess, &mdl, &mapped, &view);
        if (!NT_SUCCESS(status)) return status;
        RtlCopyMemory(target, view, size);
        WkAvsUnmap(mdl, mapped);
        return STATUS_SUCCESS;
    }
#ifdef WK_AVS_TEST
    {
        NTSTATUS WkAvsTestCopyConnect(PVOID destination, const VOID *source, ULONG bytes);
        return WkAvsTestCopyConnect(target, address, size);
    }
#else
    __try {
        RtlCopyMemory(target, address, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return STATUS_SUCCESS;
#endif
}

static NTSTATUS capture9xConnect(const UCHAR *data, BOOLEAN probe,
                                 PKSPIN_CONNECT *result, PULONG bytes)
{
    struct { KSPIN_CONNECT Connect; KSDATAFORMAT Format; } prefix;
    KSMULTIPLE_ITEM list;
    PVOID address;
    PKSPIN_CONNECT copy;
    BOOLEAN useMapper;
    ULONG size;
    NTSTATUS status;

    RtlCopyMemory(&address, data, sizeof(address));
    if (probe && sizeof(ULONG_PTR) == 4 && (ULONG_PTR)address >= 0x80000000UL - AVS_MAX_BUFFER)
        return STATUS_INVALID_USER_BUFFER;
    useMapper = probe || (ULONG_PTR)address < 0x80000000UL;
    status = read9xConnect(address, 0, sizeof(prefix), useMapper, &prefix);
    if (!NT_SUCCESS(status)) return status;
    size = prefix.Format.FormatSize;
    if (size < sizeof(prefix.Format) || size > AVS_MAX_BUFFER - sizeof(prefix.Connect))
        return STATUS_INVALID_BUFFER_SIZE;
    *bytes = sizeof(prefix.Connect) + size;
    if (prefix.Format.Flags & KSDATAFORMAT_ATTRIBUTES) {
        *bytes = sizeof(prefix.Connect) + ((size + 7) & ~7UL);
        if (*bytes > AVS_MAX_BUFFER - sizeof(list)) return STATUS_INVALID_BUFFER_SIZE;
        status = read9xConnect(address, *bytes, sizeof(list), useMapper, &list);
        if (!NT_SUCCESS(status)) return status;
        if (list.Size < sizeof(list) || list.Size > AVS_MAX_BUFFER - *bytes)
            return STATUS_INVALID_BUFFER_SIZE;
        *bytes += list.Size;
    }
    copy = ExAllocatePool(NonPagedPool, *bytes);
    if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
    status = read9xConnect(address, 0, *bytes, useMapper, copy);
    if (NT_SUCCESS(status))
        *result = copy;
    else
        ExFreePool(copy);
    return status;
}
#endif

NTSTATUS NTAPI KsValidateConnectRequest(PIRP irp, ULONG count, const KSPIN_DESCRIPTOR *pins,
                                         PKSPIN_CONNECT *result)
{
    PIO_STACK_LOCATION stack;
    PFILE_OBJECT peer;
    UNICODE_STRING item, expected;
    const UCHAR *data;
    ULONG bytes, formatBytes;
    PKSPIN_CONNECT captured;
    PKSDATAFORMAT format;
    const KSPIN_DESCRIPTOR *pin;
    NTSTATUS status;
#ifdef AVS_POINTER_CONNECT
    BOOLEAN mapper, pointerForm;
    UCHAR forceAccess;
#endif
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    if (!irp || !pins || !count) return STATUS_INVALID_PARAMETER;
    stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->MajorFunction != IRP_MJ_CREATE || !stack->FileObject) return STATUS_INVALID_DEVICE_REQUEST;
    item = stack->FileObject->FileName;
    if (!item.Buffer || item.Length > item.MaximumLength || (item.Length & 1)) return STATUS_INVALID_BUFFER_SIZE;
    if (item.Length && item.Buffer[0] == L'\\') {
        ++item.Buffer;
        item.Length -= sizeof(WCHAR);
    }
    if (item.Length < PIN_PREFIX_BYTES) return STATUS_OBJECT_NAME_INVALID;
    bytes = item.Length - PIN_PREFIX_BYTES;
    item.Length = item.MaximumLength = PIN_PREFIX_BYTES;
    RtlInitUnicodeString(&expected, pinName);
    if (!RtlEqualUnicodeString(&item, &expected, TRUE)) return STATUS_OBJECT_NAME_INVALID;
    data = (const UCHAR *)item.Buffer + PIN_PREFIX_BYTES;
#ifdef AVS_POINTER_CONNECT
    mapper = pointerConnect();
    pointerForm = mapper && bytes == sizeof(PVOID);
    /* Windows 2000 DDK wdm.h: SL_FORCE_ACCESS_CHECK is bit 0 for CREATE.
     * 98 SE KS.SYS skips probing when that bit is set. */
    forceAccess = stack->Flags & 0x01;
    WkAvsTraceValue("AVStream: pin connect name bytes=0x", bytes);
    WkAvsTraceValue("AVStream: pin connect RequestorMode=0x", (ULONG)irp->RequestorMode);
    WkAvsTraceValue("AVStream: pin connect user mapper=0x", (ULONG)mapper);
    WkAvsTraceValue("AVStream: pin connect pointer form=0x", (ULONG)pointerForm);
    WkAvsTraceValue("AVStream: pin connect force access flag=0x", (ULONG)forceAccess);
    if (pointerForm) {
        status = capture9xConnect(data, (BOOLEAN)(irp->RequestorMode != KernelMode && !forceAccess),
                                  &captured, &bytes);
        WkAvsTraceValue("AVStream: 98-family pin connect capture NTSTATUS=0x", status);
        if (!NT_SUCCESS(status)) return status;
    } else
#endif
    {
        if (bytes < sizeof(*captured) + sizeof(*format)) {
#ifdef AVS_POINTER_CONNECT
            WkAvsTraceValue("AVStream: pin connect inline too short, bytes=0x", bytes);
#endif
            return STATUS_INVALID_BUFFER_SIZE;
        }
        /* The I/O manager captured the counted name. Its binary tail can
         * be only WCHAR-aligned. */
        captured = ExAllocatePool(NonPagedPool, bytes);
        if (!captured) return STATUS_INSUFFICIENT_RESOURCES;
        RtlCopyMemory(captured, data, bytes);
    }
    format = (PKSDATAFORMAT)(captured + 1);
    status = formatExtent(format, bytes - sizeof(*captured), &formatBytes);
    if (!NT_SUCCESS(status)) goto fail;
    status = STATUS_INVALID_PARAMETER;
    if (captured->PinId >= count) goto fail;
    pin = &pins[captured->PinId];
    status = STATUS_NO_MATCH;
    if (pin->Communication != KSPIN_COMMUNICATION_BOTH &&
        pin->Communication != (captured->PinToHandle ? KSPIN_COMMUNICATION_SOURCE : KSPIN_COMMUNICATION_SINK))
        goto fail;
    if (!supportsId(&captured->Interface, pin->Interfaces, pin->InterfacesCount, &defaultInterface) ||
        !supportsId(&captured->Medium, pin->Mediums, pin->MediumsCount, &defaultMedium)) goto fail;
    status = supportsFormat(pin, format);
    if (!NT_SUCCESS(status)) goto fail;
    if (captured->PinToHandle) {
        status = ObReferenceObjectByHandle(captured->PinToHandle, 0, AVS_TYPE_IMPORT(IoFileObjectType),
                                           irp->RequestorMode, (PVOID *)&peer, NULL);
        if (!NT_SUCCESS(status)) goto fail;
        ObDereferenceObject(peer);
    }
    *result = captured;
    return STATUS_SUCCESS;
fail:
    ExFreePool(captured);
    return status;
}
