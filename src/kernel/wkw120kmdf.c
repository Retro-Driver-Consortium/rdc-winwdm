/* The native WDM side of WKW120.VXD's KMDF bridge (0084, section 3.2).
 * Included by wkw120.c so the private bridge and the shared KMDF forms
 * remain in WKW120.SYS without adding a boot import or a public export.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stddef.h>
#include "../include/wkwdfldr.h"
#include "wkw120cold.h"
#include "wkmoduleinfo.h"

static WKW120_KMDF_BRIDGE *volatile wkW120KmdfBridge;
static WKW120_KMDF_ENTRY_TRACE volatile wkKmdfTrace;

typedef NTSTATUS (NTAPI *WK_KMDF_ANSI_TO_UNICODE)(PUNICODE_STRING, PANSI_STRING, BOOLEAN);
typedef ULONG (NTAPI *WK_KMDF_ANSI_UNICODE_SIZE)(PANSI_STRING);

typedef struct {
    DRIVER_OBJECT Driver;
    DRIVER_EXTENSION Extension;
    UNICODE_STRING RegistryPath;
    WCHAR RegistryBuffer[sizeof(WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE)];
    WCHAR Name[sizeof("\\Driver\\WkWdf01000")];
    int DeleteIssued;
} WK_W120_KMDF_DRIVER;

#define WK_KMDF_POINTER_BIAS 0x40000000UL
#define WK_KMDF_OBJECT_SIGNATURE 0x53535353UL
#define WK_KMDF_UNLOAD_INVOKED 1UL /* DRVO_UNLOAD_INVOKED */

/* The 98-family NTKERN header (record 0084; SE ObCreateObject at 0x28a03).
 * IoCreateDevice references its driver (FE/SE/Me 0x24574/0x24784/0x26d0d).
 * ObfReferenceObject (0x10203/0x1087f/0x121c5) and ObfDereferenceObject
 * (0x10299/0x10909/0x1224f) use the check at 0x10180/0x107fc/0x1213f.
 * Objects without the signature go to VWIN32. NTKERN reads Type only at
 * zero, which the bias prevents. */
typedef struct {
    volatile ULONG PointerCount;
    ULONG HandleCount;
    ULONG Type;       /* x86 pointer */
    ULONG OffsetsAndFlags;
    ULONG CreateInfo; /* x86 pointer */
    ULONG Signature;
    WK_W120_KMDF_DRIVER Object;
} WK_W120_KMDF_BLOCK;

typedef char WK_KMDF_HEADER_SIZE_CHECK[
    offsetof(WK_W120_KMDF_BLOCK, Object) == 0x18 ? 1 : -1];

static void wkKmdfUnicode(PUNICODE_STRING string, WCHAR *buffer, const char *ascii)
{
    WCHAR *p = buffer;
    while (*ascii) *p++ = (WCHAR)(unsigned char)*ascii++;
    *p = 0;
    string->Buffer = buffer;
    string->Length = (USHORT)((p - buffer) * sizeof(WCHAR));
    string->MaximumLength = (USHORT)(string->Length + sizeof(WCHAR));
}

static long NTAPI wkKmdfStop(void *driver)
{
    WK_W120_KMDF_BLOCK *block = driver;
    WK_W120_KMDF_DRIVER *object = &block->Object;
    if (!object->DeleteIssued) {
        PDRIVER_UNLOAD unload = object->Driver.DriverUnload;
        object->DeleteIssued = 1;
        if (unload) {
            unload(&object->Driver);
        } else {
            PDEVICE_OBJECT device = object->Driver.DeviceObject;
            while (device) {
                PDEVICE_OBJECT next = device->NextDevice;
                IoDeleteDevice(device);
                device = next;
            }
        }
    }
    /* Keep the block while deletion is pending or a reference is held. */
    if (object->Driver.DeviceObject || block->PointerCount != WK_KMDF_POINTER_BIAS)
        return STATUS_UNSUCCESSFUL;
    wkKmdfTrace = NULL;
    ExFreePool(block);
    return STATUS_SUCCESS;
}

static long NTAPI wkKmdfStart(void *entry, const WKW120_KMDF_IMAGE *image,
                              int kind, void **out, WKW120_KMDF_ENTRY_TRACE trace)
{
    typedef NTSTATUS (NTAPI *ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
    WK_W120_KMDF_BLOCK *block;
    WK_W120_KMDF_DRIVER *object;
    NTSTATUS status;
    int framework = kind & WKW120_KMDF_START_FRAMEWORK;
    int own = kind & WKW120_KMDF_START_OWN;
    *out = NULL;
    if ((ULONG_PTR)entry < image->EntryRva) return WKW120_KMDF_BAD_IMAGE;
    block = ExAllocatePoolWithTag(NonPagedPool, sizeof(*block), WK_W120_TAG);
    if (!block) return STATUS_INSUFFICIENT_RESOURCES;
    (void)memset(block, 0, sizeof(*block));
    block->PointerCount = WK_KMDF_POINTER_BIAS;
    block->Signature = WK_KMDF_OBJECT_SIGNATURE;
    object = &block->Object;
    /* Windows 2000 DDK wdm.h supplies both layouts. VXDLDR owns the image;
     * there is no NT loader entry to put in DriverSection. */
    object->Driver.Type = 4;             /* IO_TYPE_DRIVER, ntddk.h */
    object->Driver.Size = sizeof(object->Driver);
    /* Prevent NTKERN from queuing its unload after the last device (0083). */
    object->Driver.Flags |= WK_KMDF_UNLOAD_INVOKED;
    object->Driver.DriverStart = (PVOID)((ULONG_PTR)entry - image->EntryRva);
    object->Driver.DriverSize = image->Size;
    object->Driver.DriverExtension = &object->Extension;
    object->Extension.DriverObject = &object->Driver;
#ifndef WKW120_TEST_HOOKS
    object->Driver.DriverInit = (ENTRY)entry;
#endif
    wkKmdfUnicode(&object->Driver.DriverName, object->Name, framework ?
        (own ? "\\Driver\\WkWdf01000" : "\\Driver\\Wdf01000") :
        (own ? "\\Driver\\WkWdfLdr" : "\\Driver\\WdfLdr"));
    wkKmdfUnicode(&object->RegistryPath, object->RegistryBuffer, framework ?
        (own ? WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE :
               WKW120_KMDF_REGISTRY WKW120_KMDF_SERVICE) :
        (own ? WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\WkWdfLdr" :
               WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\WdfLdr"));
    /* Use the VxD log because NTKERN's DbgPrint is absent from the 98-family guest log (0084). */
    wkKmdfTrace = trace;
    trace(framework, 1, 0, (unsigned long)block->PointerCount,
          (unsigned long)object->Driver.Flags);
    status = ((ENTRY)entry)(&object->Driver, &object->RegistryPath);
    trace(framework, 0, status, (unsigned long)block->PointerCount,
          (unsigned long)object->Driver.Flags);
    if (!NT_SUCCESS(status)) object->Driver.DriverUnload = NULL;
    *out = block;
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

static NTSTATUS wkKmdfServiceCall(PUNICODE_STRING name, int unload)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    const char *service;
    unsigned i, chars;
    int own;
    if (!bridge || !name || !name->Buffer || name->Length > name->MaximumLength ||
        name->Length % sizeof(WCHAR)) return STATUS_NOT_SUPPORTED;
    own = (bridge->Level & WKW120_KMDF_OWN_ACCEPTED) != 0;
    service = own ? WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE :
                    WKW120_KMDF_REGISTRY WKW120_KMDF_SERVICE;
    chars = name->Length / sizeof(WCHAR);
    for (i = 0; i < chars && service[i]; ++i) {
        unsigned a = name->Buffer[i], b = (unsigned char)service[i];
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) break;
    }
    if (i != chars || service[i]) {
        if (own && KeGetCurrentIrql() == PASSIVE_LEVEL)
            return (NTSTATUS)bridge->Service(WKW120_KMDF_REJECT_SERVICE);
        return STATUS_NOT_SUPPORTED;
    }
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    return (NTSTATUS)bridge->Service(unload);
}

static NTSTATUS NTAPI wkKmdfZwLoadDriver(PUNICODE_STRING name) { return wkKmdfServiceCall(name, 0); }
static NTSTATUS NTAPI wkKmdfZwUnloadDriver(PUNICODE_STRING name) { return wkKmdfServiceCall(name, 1); }

/* ZwQueryValueKey's required length includes the variable part. The
 * fixed sizes come from wdm.h's offsets of the trailing Name or Data. */
static NTSTATUS NTAPI wkKmdfQueryValue(HANDLE key, PUNICODE_STRING name,
    KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG size, PULONG returned)
{
    union {
        KEY_VALUE_BASIC_INFORMATION Basic;
        KEY_VALUE_FULL_INFORMATION Full;
        KEY_VALUE_PARTIAL_INFORMATION Partial;
    } scratch;
    ULONG header, needed = 0, nativeLength = 0;
    NTSTATUS status, nativeStatus = STATUS_SUCCESS;

    switch (kind) {
    case KeyValueBasicInformation:
        header = offsetof(KEY_VALUE_BASIC_INFORMATION, Name);
        break;
    case KeyValueFullInformation:
        header = offsetof(KEY_VALUE_FULL_INFORMATION, Name);
        break;
    case KeyValuePartialInformation:
        header = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);
        break;
    default:
        return ZwQueryValueKey(key, name, kind, buffer, size, returned);
    }
    if (!returned) return ZwQueryValueKey(key, name, kind, buffer, size, returned);

    if (size < header) {
        WKW120_KMDF_BRIDGE *bridge = NULL;
        if (!size) {
            bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
            if (!bridge || !WK_LOAD(&bridge->Count) || !bridge->QueryValueTrace) bridge = NULL;
        }
        /* Read the original zero-length answer for the guest trace. The
         * sizing retry must leave a short caller buffer untouched. */
        if (bridge) nativeStatus = ZwQueryValueKey(key, name, kind, buffer, size, &nativeLength);
        status = ZwQueryValueKey(key, name, kind, &scratch, header, &needed);
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) {
            *returned = needed;
            status = STATUS_BUFFER_TOO_SMALL;
        }
        if (bridge) bridge->QueryValueTrace(nativeStatus, nativeLength, status);
        return status;
    }

    status = ZwQueryValueKey(key, name, kind, buffer, size, returned);
    if (buffer && (status == STATUS_BUFFER_TOO_SMALL || NT_SUCCESS(status)) && *returned > size) {
        ULONG capacity;
        /* NTKERN can decline to write even the header. Fetch the whole
         * result and copy the part NT would have written to this buffer. */
        needed = *returned;
        do {
            PVOID full;
            capacity = needed;
            full = ExAllocatePoolWithTag(PagedPool, capacity, WK_W120_TAG);
            if (!full) return STATUS_INSUFFICIENT_RESOURCES;
            /* Preserve caller bytes where the native query leaves padding. */
            (void)memcpy(full, buffer, size);
            status = ZwQueryValueKey(key, name, kind, full, capacity, &needed);
            if ((NT_SUCCESS(status) && needed <= capacity) || status == STATUS_BUFFER_OVERFLOW) {
                (void)memcpy(buffer, full, needed < size ? needed : size);
                if (needed > size) status = STATUS_BUFFER_OVERFLOW;
            }
            ExFreePool(full);
            if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL)
                *returned = needed;
        } while ((status == STATUS_BUFFER_TOO_SMALL || NT_SUCCESS(status)) && needed > capacity);
    }
    return status;
}

/* Windows 2000 DDK ntddk.h gives the stdcall signatures. NTKERN has
 * one DPC target. VXDLDR's native section handle starts with the mapped
 * section's address (0084, section 3.3). Reuse its counted lock so its
 * MmUnlockPagableImageSection releases the same pages. */
static VOID NTAPI wkKmdfSetTargetProcessorDpc(PKDPC dpc, CCHAR number)
{
    (void)dpc;
    (void)number;
}

static VOID NTAPI wkKmdfLockSectionByHandle(PVOID section)
{
    typedef PVOID (NTAPI *LOCK_SECTION)(PVOID address);
    LOCK_SECTION lock;
    if (!section) return;
    lock = (LOCK_SECTION)Wk600LookupBase("MmLockPagableDataSection");
    if (lock) (void)lock(*(PVOID const *)section);
}

typedef VOID (NTAPI *WK_KMDF_RELEASE_LOCK)(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);

static VOID NTAPI wkKmdfReleaseRemoveLockAndWait(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    WK_KMDF_RELEASE_LOCK release = bridge ? (WK_KMDF_RELEASE_LOCK)bridge->NativeRemoveLockRelease : NULL;

    if (!release) return;
    /* NTKERN tracks the caller's tag for the extended size. The initial
     * reference has no tag. Drop it through the common-block path so that
     * NTKERN signals the synchronization event on either final release. */
    lock->Common.Removed = TRUE;
    release(lock, tag, size);
    release(lock, NULL, 0x18);
    if (KeGetCurrentIrql() == PASSIVE_LEVEL)
        (void)KeWaitForSingleObject(&lock->Common.RemoveEvent, Executive, KernelMode, FALSE, NULL);
    else
        DbgPrint("WKW120: KMDF remove lock released above PASSIVE_LEVEL without waiting\n");
}

/* XP stops with 0xCA (2, PDO, 0, 0) for an invalid PDO. FE clears the
 * devnode at DeviceObjectExtension+8 when CONFIGMG removes it while the
 * PDO lives on (FE 0x1A859, store at 0x1A880), so a zero devnode is not
 * proof of an invalid PDO here. FE has no CONFIGMG eject transaction (0084). */
static VOID NTAPI wkKmdfRequestDeviceEject(PDEVICE_OBJECT pdo)
{
    WKW120_KMDF_ENTRY_TRACE trace;
    if (!pdo || !pdo->DeviceObjectExtension) {
        KeBugCheckEx(0xCA, 2, (ULONG_PTR)pdo, 0, 0);
        return;
    }
    trace = wkKmdfTrace;
    if (trace) trace(0, 2, 0, 0, 0);
    else DbgPrint("WKW120: KMDF IoRequestDeviceEject: no eject on this system\n");
}

#include "wkw120kmdfusb.c"

/* As on Windows 95 (record 0123), the verifier gets an empty capture:
 * VMM has no unwind data and an image may omit frame pointers. */
static USHORT NTAPI wkKmdfCaptureStackBackTrace(ULONG skip, ULONG count, PVOID *frames, PULONG hash)
{
    (void)skip;
    (void)count;
    (void)frames;
    if (hash) *hash = 0;
    return 0;
}

static void *NTAPI wkKmdfAddress(const char *name)
{
    /* Bound only into wdf01000.sys, while WKW120.VXD loads it. */
    if (WkW120StrEq(name, "IofCallDriver")) return (PVOID)wkKmdfCallDriver;
    if (WkW120StrEq(name, "ZwLoadDriver")) return (PVOID)wkKmdfZwLoadDriver;
    if (WkW120StrEq(name, "ZwUnloadDriver")) return (PVOID)wkKmdfZwUnloadDriver;
    if (WkW120StrEq(name, "ZwQueryValueKey")) return (PVOID)wkKmdfQueryValue;
    if (WkW120StrEq(name, "IoRequestDeviceEject")) return (PVOID)wkKmdfRequestDeviceEject;
    if (WkW120StrEq(name, "KeSetTargetProcessorDpc")) return (PVOID)wkKmdfSetTargetProcessorDpc;
    if (WkW120StrEq(name, "MmLockPagableSectionByHandle")) return (PVOID)wkKmdfLockSectionByHandle;
    if (WkW120StrEq(name, "IoReleaseRemoveLockAndWaitEx")) {
        WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
        return bridge && bridge->NativeRemoveLockRelease ? (PVOID)wkKmdfReleaseRemoveLockAndWait : NULL;
    }
    if (WkW120StrEq(name, "RtlCaptureStackBackTrace")) return (PVOID)wkKmdfCaptureStackBackTrace;
    return WkKmdfLookup(TRUE, name, WkW120StrEq);
}

static int NTAPI wkKmdfAtPassive(void)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL;
}

typedef NTSTATUS (NTAPI *WK_KMDF_HOST_QUERY)(void *);

static long NTAPI wkKmdfInstallHost(void *query, WKW120_KMDF_HOST_LOAD load)
{
    static const GUID id = WK_WDFLDR_HOST_GUID_INIT;
    WK_WDFLDR_HOST_INTERFACE host;
    host.InterfaceType = &id;
    host.InterfaceSize = sizeof(host);
    host.Host.LoadImage = load;
    host.Host.UnloadImage = NULL;
    return ((WK_KMDF_HOST_QUERY)query)(&host);
}

static long NTAPI wkKmdfCheckHost(void *query, void *token, WKW120_KMDF_HOST_LOAD load)
{
    static const GUID id = WK_WDFLDR_HOST_CHECK_GUID_INIT;
    WK_WDFLDR_HOST_CHECK check;
    check.InterfaceType = &id;
    check.InterfaceSize = sizeof(check);
    check.Token = token;
    check.LoadImage = load;
    return ((WK_KMDF_HOST_QUERY)query)(&check);
}

static void *WK_CDECL wkKmdfColdAllocate(void *context, unsigned long bytes)
{
    (void)context;
    if (!bytes || bytes > WK_COLD_LIMIT || !wkKmdfAtPassive()) return NULL;
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
}

static void WK_CDECL wkKmdfColdFree(void *context, void *allocation)
{
    (void)context;
    if (allocation) ExFreePool(allocation);
}

static void *NTAPI wkKmdfCurrentThread(void)
{
    return KeGetCurrentThread();
}

static void NTAPI wkKmdfYield(void)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -100000;               /* 10 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static void WkW120KmdfConnect(WKW120_KMDF_BRIDGE *bridge)
{
    static const WKW120_KMDF_API api = {
        wkKmdfAddress, wkKmdfAtPassive, wkKmdfStart, wkKmdfStop,
        wkKmdfCurrentThread, wkKmdfYield, wkKmdfInstallHost, wkKmdfCheckHost,
        wkKmdfColdAllocate, wkKmdfColdFree
    };
    const BOOLEAN *debugger;
    if (!bridge->Service || WkW120SystemLookup || WkW120ReadState() != WK_W120_DONE) return;
    debugger = Wk600LookupBase("KdDebuggerNotPresent");
    if (debugger) WkKmdfDebuggerEnabled = !*debugger;
    if (bridge->Level & WKW120_KMDF_OWN_OFFER)
        bridge->Level = (bridge->Level & ~WKW120_KMDF_OWN_OFFER) | WKW120_KMDF_OWN_ACCEPTED;
    if (bridge->Level & WKW120_KMDF_ENTRY_OFFER) {
        if (!bridge->AdoptedEntry) return;
        bridge->Level = (bridge->Level & ~WKW120_KMDF_ENTRY_OFFER) | WKW120_KMDF_ENTRY_ACCEPTED;
    }
    bridge->Api = &api;
    (void)WK_XCHG_PTR(&wkW120KmdfBridge, bridge);
}

long NTAPI WkW120KmdfAdoptedEntryV1(void *stub, const WKW120_KMDF_VENDOR *vendor,
                                    void *driver, void *path)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    if (!vendor || !vendor->Invoke || !vendor->Entry) return STATUS_INVALID_PARAMETER;
    if (bridge && (bridge->Level & WKW120_KMDF_ENTRY_ACCEPTED)) {
        if (!wkKmdfAtPassive() || !bridge->AdoptedEntry) return STATUS_INVALID_DEVICE_STATE;
        return bridge->AdoptedEntry(stub, vendor, driver, path);
    }
    return vendor->Invoke(vendor->Entry, driver, path);
}

static PVOID WkW120KmdfRegistered(PCUNICODE_STRING name)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    long i, count = bridge ? WK_LOAD(&bridge->Count) : 0;
    /* Keep the FE static fallback out of runtime lookups (0084). */
    if (WkW120NameIs(name, "IoRequestDeviceEject")) return NULL;
    for (i = 0; i < count; ++i)
        if (WkW120NameIs(name, bridge->Names[i])) return bridge->Addresses[i];
    return NULL;
}

ULONG WkKmdfSelectedLevel(VOID)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    return bridge ? (ULONG)(bridge->Level & ~(WKW120_KMDF_OWN_ACCEPTED | WKW120_KMDF_ENTRY_OFFER | WKW120_KMDF_ENTRY_ACCEPTED)) : 0;
}

NTSTATUS NTAPI WkKmdfRegisterLastChanceShutdown(PDEVICE_OBJECT device)
{
    /* NTKERN owns shutdown registration and device deletion. Its VMM exit
     * handlers supply no later passive WDM dispatch phase, and its native
     * unregister routine cannot remove entries from a second list here. */
    (void)device;
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI WkKmdfQuerySystemInformation(ULONG infoClass, PVOID buffer, ULONG size, PULONG returned)
{
    WKW120_KMDF_BRIDGE *bridge = WkW120ReadPtr((void *volatile *)&wkW120KmdfBridge);
    unsigned long length = 0;
    long status = STATUS_NOT_SUPPORTED;
    if (infoClass == WK_SYSTEM_MODULE_INFORMATION) {
        if (bridge && bridge->QueryModules) status = bridge->QueryModules(buffer, size, &length);
        else status = WkModuleInformationBuffer(buffer, size, 0, &length);
    }
    if (returned) *returned = (ULONG)length;
    return (NTSTATUS)status;
}

WCHAR NTAPI WkKmdfAnsiCharToUnicodeChar(PUCHAR *source)
{
    ANSI_STRING from;
    UNICODE_STRING to;
    UCHAR bytes[3] = { 0, 0x41, 0 };
    WCHAR buffer[2];
    WK_KMDF_ANSI_TO_UNICODE convert;
    WK_KMDF_ANSI_UNICODE_SIZE unicodeSize;

    bytes[0] = *(*source)++;
    /* NTKERN reaches the pageable IFSMgr converter, even for sizing. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return bytes[0];

    convert = (WK_KMDF_ANSI_TO_UNICODE)Wk600LookupBase("RtlAnsiStringToUnicodeString");
    unicodeSize = (WK_KMDF_ANSI_UNICODE_SIZE)Wk600LookupBase("RtlxAnsiStringToUnicodeSize");
    if (!convert || !unicodeSize) return bytes[0];

    /* NTKERN counts output bytes including a terminating WCHAR. Probe
     * with 0x41, a valid trail byte even in code page 949, so an SBCS
     * character at the end of a buffer never reads the caller's next byte. */
    from.Buffer = (PCHAR)bytes;
    from.Length = from.MaximumLength = 2;
    if (unicodeSize(&from) == 2 * sizeof(WCHAR)) {
        bytes[1] = *(*source)++;
    } else {
        from.Length = from.MaximumLength = 1;
    }
    to.Buffer = buffer;
    to.MaximumLength = sizeof(buffer);
    if (NT_SUCCESS(convert(&to, &from, FALSE)) && to.Length == sizeof(WCHAR)) {
        /* NTKERN drops IFSMgr's loss flag. IFSMgr uses U+FFFD or an
         * underscore from a code other than single-byte 0x5f for loss. */
        if (buffer[0] == 0xfffd || (buffer[0] == '_' &&
                (from.Length == 2 || bytes[0] != '_'))) return ' ';
        return buffer[0];
    }
    return bytes[0];
}

PVOID WkKmdfAllocateSecurityDescriptor(ULONG pool, ULONG size)
{
    return ExAllocatePoolWithTag(pool, size, WK_W120_TAG);
}

NTSTATUS WkKmdfCaptureUserSecurityDescriptor(PVOID input, ULONG pool, PVOID *output)
{
    (void)input; (void)pool;
    *output = NULL;
    return STATUS_NOT_SUPPORTED;
}

#include "wdmkmdf.c"
