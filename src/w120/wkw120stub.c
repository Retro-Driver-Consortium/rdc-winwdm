/* Native WDM loader stubs (design records 0039, 0041, 0042 and 0050).
 * WKW120L uses the kernel and HAL, WKW120U adds USBD, and WKW120A adds KS.
 * WKW1209 is the 98-family VXDLDR probe. Each stub maps the adopted image,
 * binds its imports and passes its own driver object and path to the
 * target's DriverEntry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKW120_TEST
#include "../qa/wkw120stub_host.h"
#else
#include <ntddk.h>
#endif
#include "../include/wkvercap.h"
#include "../kernel/pebind.h"
#include "../kernel/wkw120ask.h"
#include "../kernel/ks_avstream_trace.h"

#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
#include "../kernel/ks_avstream_device.h"
typedef struct WK120_START_SCOPE {
    struct WK120_START_SCOPE *Next;
    PKSDEVICE Device;
    PVOID Thread;
    ULONG Borrows;
} WK120_START_SCOPE;
#endif

#define WK120_TAG 0x30326b77UL

#ifdef WKW120_9X
#include "../kernel/wkavs9x.h"
__declspec(dllimport) const WK_AVS_9X_API *WK_CDECL WkAvs9xApi(unsigned abi);
#else
/* The Windows 2000 RTM export is the Safe Mode word itself. The kernel
 * writes 1, 2 or 3 directly to the slot at the export RVA. dllimport
 * supplies the IAT indirection (0042, section 4.5). */
extern __declspec(dllimport) ULONG InitSafeBootMode;

/* The supplement's private exports (design record 0042, section 4.9),
 * imported undecorated from its import library: declared __cdecl so that the
 * import takes the undecorated name, and called with their stdcall convention
 * through the casts. */
__declspec(dllimport) NTSTATUS __cdecl WkW120Initialize(void);
__declspec(dllimport) VOID __cdecl WkW120SetSystemLookup(PVOID);
__declspec(dllimport) VOID __cdecl WkW120SetOptions(ULONG);

/* The generated tables (wkw120stubsys.c). */
extern const WKPB_ENTRY Wk120Overrides[], Wk120Supplement[], Wk120Option[];
extern const unsigned long Wk120OverrideCount, Wk120SupplementCount, Wk120OptionCount;
#ifdef WKW120_USBD
extern const WKPB_ENTRY Wk120SystemUsbd[];
extern const unsigned long Wk120SystemUsbdCount;
#endif

#ifdef WKW120_AVS
extern const WKPB_ENTRY Wk120SystemKs[];
extern const unsigned long Wk120SystemKsCount;
__declspec(dllimport) PVOID __cdecl WkW120AvsAddress(const char *);
#endif

#endif /* WKW120_9X */

#define WK120_RESOLVERS 6

#if defined(WKW120_9X) && (defined(WK_AVS_QEMU_TRACE) || defined(WKW120_TEST))
#define WK120_TRACE_NATIVE_PNP
#endif

/* The per-driver state, in a driver object extension of the stub's, so that
 * two adopted services keep their mapping and their unload apart. */
static UCHAR Wk120ExtensionId;
typedef struct WK120_STATE {
    PUCHAR image;
    VOID (*systemUnload)(PDRIVER_OBJECT);
#ifdef WKW120_9X
    const WK_AVS_9X_API *api;
    unsigned long leases[WK_AVS_9X_LEASES];
    int nativeKs;
#endif
#ifdef WK120_TRACE_NATIVE_PNP
    PDRIVER_ADD_DEVICE nativeAddDevice;
    PDRIVER_DISPATCH nativePnp;
#endif
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
    const WK_AVS_START_OPS *startOps;
    KSPIN_LOCK startLock;
    WK120_START_SCOPE *starts;
    PFNKSDEVICEPNPSTART targetStart;
    PFNKSDEVICEIRPVOID targetRemove;
    KSDEVICE_DESCRIPTOR descriptor;
    KSDEVICE_DISPATCH dispatch;
#endif
} WK120_STATE;

static VOID zero(PVOID p, unsigned long n)
{ PUCHAR q = p; while (n--) *q++ = 0; }
static VOID copy(PVOID d, const VOID *s, unsigned long n)
{ PUCHAR q = d; const UCHAR *p = s; while (n--) *q++ = *p++; }
static int equal(const char *a, const char *b, int fold)
{
    unsigned x, y;
    do {
        x = (unsigned char)*a++; y = (unsigned char)*b++;
        if (fold) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; }
        if (x != y) return 0;
    } while (x);
    return 1;
}

#ifdef WK_AVS_QEMU_WPP
/* The XP DDK's wppconfig/rev1/km-init.tpl registers a six-argument
 * callback with this flag. The Windows 2000 RTM kernel calls it with
 * four arguments (avstream-native-rig.md). Keep this control local to
 * the adopted fixture and pass ordinary device registration through. */
#define WK_WMI_FLAG_CALLBACK 0x80000000UL
typedef NTSTATUS (__stdcall *WK120_WMI_REGISTER)(PDEVICE_OBJECT, ULONG);
static WK120_WMI_REGISTER Wk120SystemWmiRegister;

static NTSTATUS __stdcall Wk120FixtureWmiRegister(PDEVICE_OBJECT object, ULONG action)
{
    if (action & WK_WMI_FLAG_CALLBACK) {
        WkAvsTraceValue("WKW120: fixture refused WPP registration action=0x", action);
        return STATUS_NOT_SUPPORTED;
    }
    return Wk120SystemWmiRegister(object, action);
}

static PVOID Wk120FixtureWmiAddress(const char *module, const char *name, PVOID address)
{
    if (address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IoWMIRegistrationControl", 0)) {
        /* The resolved routine is in the resident kernel, shared by all
         * adopted images. Publish it before returning the fixture entry. */
        Wk120SystemWmiRegister = (WK120_WMI_REGISTER)address;
        return (PVOID)Wk120FixtureWmiRegister;
    }
    return address;
}
#endif

static WK120_STATE *Wk120Alloc(PDRIVER_OBJECT d)
{
    WK120_STATE *state;
    if (!NT_SUCCESS(IoAllocateDriverObjectExtension(d, &Wk120ExtensionId,
                                                   sizeof(*state), (PVOID *)&state)))
        return NULL;
    zero(state, sizeof(*state));
    return state;
}

static WK120_STATE *Wk120Get(PDRIVER_OBJECT d)
{
    return (WK120_STATE *)IoGetDriverObjectExtension(d, &Wk120ExtensionId);
}

#ifdef WK120_TRACE_NATIVE_PNP
/* Observe the adopted driver's WDM dispatch boundary without opening
 * native KS objects or touching an IRP after handing it to native KS. */
static NTSTATUS Wk120NativeAddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    WK120_STATE *state = Wk120Get(driver);
    NTSTATUS status;
    state->api->Log("WKW120: native AddDevice entered\r\n");
    status = state->nativeAddDevice(driver, pdo);
    WkAvsTraceValue("WKW120: native AddDevice NTSTATUS=0x", status);
    return status;
}

static NTSTATUS Wk120NativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    WK120_STATE *state = Wk120Get(device->DriverObject);
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;
    if (minor == IRP_MN_START_DEVICE) state->api->Log("WKW120: native START dispatch entered\r\n");
    if (minor == IRP_MN_SURPRISE_REMOVAL) state->api->Log("WKW120: native SURPRISE_REMOVAL dispatch entered\r\n");
    if (minor == IRP_MN_REMOVE_DEVICE) state->api->Log("WKW120: native REMOVE_DEVICE dispatch entered\r\n");
    status = state->nativePnp(device, irp);
    if (minor == IRP_MN_START_DEVICE) WkAvsTraceValue("WKW120: native START dispatch NTSTATUS=0x", status);
    if (minor == IRP_MN_SURPRISE_REMOVAL)
        WkAvsTraceValue("WKW120: native SURPRISE_REMOVAL dispatch NTSTATUS=0x", status);
    if (minor == IRP_MN_REMOVE_DEVICE)
        WkAvsTraceValue("WKW120: native REMOVE_DEVICE dispatch NTSTATUS=0x", status);
    return status;
}

static VOID Wk120TraceNativePnp(PDRIVER_OBJECT driver, WK120_STATE *state)
{
    if (driver->DriverExtension && driver->DriverExtension->AddDevice) {
        state->nativeAddDevice = driver->DriverExtension->AddDevice;
        driver->DriverExtension->AddDevice = Wk120NativeAddDevice;
    }
    if (driver->MajorFunction[IRP_MJ_PNP]) {
        state->nativePnp = driver->MajorFunction[IRP_MJ_PNP];
        driver->MajorFunction[IRP_MJ_PNP] = Wk120NativePnp;
    }
}
#endif

#ifndef WKW120_9X
/* The option of design record 0042, section 4.1: REG_DWORD WdmApproximate
 * under the kit's settings key, 1 opts in, any other type, size or value off
 * (wkvercap.h WkVerCapOptIn). Read by ZwOpenKey and ZwQueryValueKey into a
 * buffer of the header plus four bytes, so that a value larger than four
 * bytes overflows the buffer and is off; the real Type and DataLength are
 * the value's, its four bytes the value only when the length is four. */
static ULONG WkW120Option(VOID)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    HANDLE key = NULL;
    ULONG buffer[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 4 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    ULONG returned, value = 0;
    unsigned notes = 0;
    NTSTATUS status;
    int found;

    RtlInitUnicodeString(&name,
        L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) return 0;
    RtlInitUnicodeString(&name, L"WdmApproximate");
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &returned);
    ZwClose(key);
    /* Found when the query succeeded or the value overflowed the four bytes:
     * either way the header's Type and DataLength are the value's. */
    found = NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW;
    if (found && info->DataLength == 4)
        value = *(ULONG *)info->Data;
    return WkVerCapOptIn(found, found ? info->Type : 0, found ? info->DataLength : 0, value, &notes) ? 1 : 0;
}

#endif

/* Only a filename is accepted: adoption cannot redirect this privileged
 * load outside the documented system drivers folder. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size)
{
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
    WCHAR filename[300];
    FILE_STANDARD_INFORMATION info;
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    if (!path || !path->Buffer || !path->Length) return STATUS_DRIVER_UNABLE_TO_LOAD;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&service, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"WkW120Image");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) || v->Type != REG_SZ ||
        v->DataLength < 4 || v->DataLength > 512 || (v->DataLength & 1) ||
        v->DataLength > returned - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)) goto done;
    n = v->DataLength / sizeof(WCHAR);
    if (((PWSTR)v->Data)[n - 1] != 0) goto done;
    for (i = 0; i < n - 1; ++i) {
        WCHAR c = ((PWSTR)v->Data)[i];
        if (!c || c == '\\' || c == '/' || c == ':' || c == '.') {
            /* A dot belongs in a filename extension, but never as a path
             * component. Separators have already been excluded. */
            if (c != '.' || i == 0 || ((PWSTR)v->Data)[i - 1] == '.') goto done;
        }
    }
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copy(filename, prefix, i * sizeof(WCHAR)); copy(filename + i, v->Data, v->DataLength);
    RtlInitUnicodeString(&name, filename);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) goto done;
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (info.EndOfFile.HighPart || !info.EndOfFile.LowPart) goto done;
    *size = info.EndOfFile.LowPart;
    *file = ExAllocatePoolWithTag(NonPagedPool, *size, WK120_TAG);
    if (!*file) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
done:
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKW120: file/registry failure NTSTATUS=0x%08lx\n", status);
        WkAvsTraceValue("WKW120: file/registry failure NTSTATUS=0x", status);
    }
    if (handle) ZwClose(handle);
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    return status;
}

#ifndef WKW120_9X
static PVOID Wk120SupplementRoutine(PUNICODE_STRING name)
{
    unsigned long i;
    for (i = 0; i < Wk120OverrideCount; ++i)
        if (equal(Wk120Overrides[i].Name, "MmGetSystemRoutineAddress", 0)) {
            PVOID (__stdcall *lookup)(PUNICODE_STRING) =
                (PVOID (__stdcall *)(PUNICODE_STRING))Wk120Overrides[i].Address;
            return lookup(name);
        }
    return NULL;
}

/* The system's names. A name the system's lookup could fault on is not
 * asked (kernel/wkw120ask.h): it answers NULL, and the next resolver or the
 * refusal follows. */
#include "../kernel/wdxpdata.h"

PVOID Wk120NativeData(const char *name, int (*same)(const char *, const char *));

static int sameDataName(const char *a, const char *b) { return equal(a, b, 0); }

static PVOID kernelAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WCHAR wide[128]; UNICODE_STRING u; unsigned i;
    PVOID address;
    (void)ordinal;
    if (!name || (!equal(module, "ntoskrnl.exe", 1) && !equal(module, "hal.dll", 1))) return NULL;
    if (WkXpDataSize(name, sameDataName))
        return equal(module, "ntoskrnl.exe", 1) ? Wk120NativeData(name, sameDataName) : NULL;
    for (i = 0; name[i]; ++i) { if (i == 127) return NULL; wide[i] = (WCHAR)(unsigned char)name[i]; }
    wide[i] = 0; u.Buffer = wide; u.Length = (USHORT)(i * sizeof(WCHAR)); u.MaximumLength = u.Length + sizeof(WCHAR);
    if (equal(name, "ExfInterlockedCompareExchange64", 0) || equal(name, "VerSetConditionMask", 0) ||
        equal(name, "PsGetCurrentProcess", 0) || equal(name, "PsGetCurrentThread", 0))
        return equal(module, "ntoskrnl.exe", 1) ? Wk120SupplementRoutine(&u) : NULL;
    if (!WkW120MayAsk(name, i, 1)) return NULL;
    address = MmGetSystemRoutineAddress(&u);
    if (!address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IoVolumeDeviceToDosName", 0))
        return Wk120SupplementRoutine(&u);
    if (!address && context && equal(module, "ntoskrnl.exe", 1) &&
        (equal(name, "RtlGetVersion", 0) || equal(name, "RtlVerifyVersionInfo", 0)))
        address = Wk120SupplementRoutine(&u);
#ifdef WK_AVS_QEMU_UHCI
    if (address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IofCallDriver", 0)) {
        PVOID shim = ((PVOID (__stdcall *)(const char *))WkW120AvsAddress)("WkAvsUhciCall");
        if (shim) return shim;
    }
#endif
#ifdef WK_AVS_QEMU_WPP
    address = Wk120FixtureWmiAddress(module, name, address);
#endif
    return address;
}

/* The resolver order of design record 0039, section 3.4: the override table
 * (the supplement's forms, whatever the system has), the system's names, the
 * supplement's 2000 names, with the option its option names, and, in the
 * usbd build, usbd.sys. */
unsigned Wk120Resolvers(WKPB_RESOLVER *resolvers, ULONG opted)
{
    unsigned count = 0;
    zero(resolvers, 5 * sizeof(*resolvers));
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Overrides;
    resolvers[count++].Count = Wk120OverrideCount;
    /* A non-NULL context enables the scoped version fallback. */
    resolvers[count].Context = opted ? resolvers : NULL;
    resolvers[count++].Callback = kernelAddress;
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Supplement;
    resolvers[count++].Count = Wk120SupplementCount;
    /* The option names, only with the option in force for this load (design
     * record 0042, section 4.3): otherwise an import of one is refused, as
     * by default. */
    if (opted) {
        resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Option;
        resolvers[count++].Count = Wk120OptionCount;
    }
#ifdef WKW120_USBD
    resolvers[count].Module = "usbd.sys"; resolvers[count].Table = Wk120SystemUsbd;
    resolvers[count++].Count = Wk120SystemUsbdCount;
#endif
    return count;
}

/* Whether the option is in force in the supplement: the setting it froze at
 * its initialization, which a later load's reading does not change (design
 * record 0042, section 4.1); another stub, or this one's earlier load, may
 * have initialized it. Read through the supplement's own lookup, which
 * answers an option name only with the option in force (section 4.3), so
 * that the static bind and a lookup at run time agree. */
static ULONG Wk120OptionInForce(VOID)
{
    WCHAR wide[128]; UNICODE_STRING u; unsigned long i;
    const char *name;
    if (!Wk120OptionCount) return 0;
    name = Wk120Option[0].Name;
    for (i = 0; name[i]; ++i) { if (i == 127) return 0; wide[i] = (WCHAR)(unsigned char)name[i]; }
    wide[i] = 0; u.Buffer = wide; u.Length = (USHORT)(i * sizeof(WCHAR)); u.MaximumLength = u.Length + sizeof(WCHAR);
    return Wk120SupplementRoutine(&u) ? 1 : 0;
}

#endif /* WKW120_9X */

#ifdef WKW120_AVS
typedef struct {
    int SawInitializer;
#ifdef WKW120_9X
    WK120_STATE *State;
    int Indeterminate;
#endif
} WK120_AVS_BIND;

#ifdef WKW120_9X
#ifdef WK_AVS_QEMU_KS_START
/* Native Me KS holds its non-recursive device mutex while it calls Start.
 * Borrow that hold for the fixture's matching Acquire/Release calls.
 * The copied dispatch is supplied only to the adopted driver. */
typedef VOID (NTAPI *WK120_KS_DEVICE_LOCK)(PKSDEVICE);
typedef NTSTATUS (NTAPI *WK120_KS_INITIALIZE)(PDRIVER_OBJECT, PUNICODE_STRING, const KSDEVICE_DESCRIPTOR *);
typedef VOID (__stdcall *WK120_KS_FACTORY_POWER)(PVOID, ULONG);
typedef NTSTATUS (__stdcall *WK120_KS_FACTORY)(PDEVICE_OBJECT, const VOID *, PWSTR,
    PVOID, ULONG, WK120_KS_FACTORY_POWER, WK120_KS_FACTORY_POWER, PVOID *);
static WK120_KS_INITIALIZE Wk120NativeInitialize;
static WK120_KS_DEVICE_LOCK Wk120NativeAcquire, Wk120NativeRelease;
static WK120_KS_FACTORY Wk120NativeFactory;

static NTSTATUS NTAPI Wk120FixtureStart(PKSDEVICE device, PIRP irp,
                                     PCM_RESOURCE_LIST translated, PCM_RESOURCE_LIST untranslated)
{
    WK120_STATE *state = Wk120Get(device->FunctionalDeviceObject->DriverObject);
    WK120_START_SCOPE scope, **link;
    KIRQL old;
    NTSTATUS status;
    scope.Device = device;
    scope.Thread = state->startOps->CurrentThread();
    scope.Borrows = 0;
    old = state->startOps->AcquireLock(&state->startLock);
    scope.Next = state->starts;
    state->starts = &scope;
    state->startOps->ReleaseLock(&state->startLock, old);
    WkAvsTrace("WKW120: native KS Start callback entered\r\n");
    status = state->targetStart(device, irp, translated, untranslated);
    old = state->startOps->AcquireLock(&state->startLock);
    for (link = &state->starts; *link != &scope; link = &(*link)->Next) { }
    *link = scope.Next;
    state->startOps->ReleaseLock(&state->startLock, old);
    if (scope.Borrows) WkAvsTrace("WKW120: fixture KS Start returned with unpaired borrows\r\n");
    WkAvsTraceValue("WKW120: native KS Start callback NTSTATUS=0x", status);
    return status;
}

static VOID NTAPI Wk120FixtureRemove(PKSDEVICE device, PIRP irp)
{
    WK120_STATE *state = Wk120Get(device->FunctionalDeviceObject->DriverObject);
    state->api->Log("WKW120: native KS Remove callback entered\r\n");
    state->targetRemove(device, irp);
    state->api->Log("WKW120: native KS Remove callback returned\r\n");
}

static NTSTATUS NTAPI Wk120FixtureInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING path,
                                          const KSDEVICE_DESCRIPTOR *descriptor)
{
    WK120_STATE *state = Wk120Get(driver);
    if (state && descriptor && (!descriptor->Version || descriptor->Version == KSDEVICE_DESCRIPTOR_VERSION ||
        descriptor->Version == KSDEVICE_DESCRIPTOR_VERSION_2) && descriptor->Dispatch) {
        copy(&state->descriptor, descriptor, sizeof(state->descriptor));
        /* XP DDK ks.h adds QueryInterface at version 0x100. */
        zero(&state->dispatch, sizeof(state->dispatch));
        copy(&state->dispatch, descriptor->Dispatch, descriptor->Version ?
             sizeof(state->dispatch) : FIELD_OFFSET(KSDEVICE_DISPATCH, QueryInterface));
        if (state->dispatch.Start && Wk120NativeAcquire && Wk120NativeRelease) {
            const WK_AVS_START_OPS *ops = state->api->PrivateKs("WkAvsFixtureStartOps");
            if (!ops) return STATUS_NOT_SUPPORTED;
            ops->InitializeLock(&state->startLock);
            state->startOps = ops;
            state->targetStart = state->dispatch.Start;
            state->dispatch.Start = Wk120FixtureStart;
        }
        if (state->dispatch.Remove) {
            state->targetRemove = state->dispatch.Remove;
            state->dispatch.Remove = Wk120FixtureRemove;
        }
        state->descriptor.Dispatch = &state->dispatch;
        descriptor = &state->descriptor;
    }
    return Wk120NativeInitialize(driver, path, descriptor);
}

static BOOLEAN Wk120BorrowStartMutex(PKSDEVICE device, BOOLEAN acquire)
{
    WK120_STATE *state = Wk120Get(device->FunctionalDeviceObject->DriverObject);
    PVOID thread;
    WK120_START_SCOPE *scope;
    BOOLEAN borrowed = FALSE;
    KIRQL old;
    if (!state || !state->startOps) return FALSE;
    thread = state->startOps->CurrentThread();
    old = state->startOps->AcquireLock(&state->startLock);
    for (scope = state->starts; scope; scope = scope->Next) {
        if (scope->Device != device || scope->Thread != thread) continue;
        if (acquire) {
            ++scope->Borrows;
            borrowed = TRUE;
        } else if (scope->Borrows) {
            --scope->Borrows;
            borrowed = TRUE;
        }
        break;
    }
    state->startOps->ReleaseLock(&state->startLock, old);
    return borrowed;
}

static VOID NTAPI Wk120TraceAcquire(PKSDEVICE device)
{
    WkAvsTrace("WKW120: native KsAcquireDevice entered\r\n");
    if (Wk120BorrowStartMutex(device, TRUE))
        WkAvsTrace("WKW120: fixture borrowed native KS Start mutex\r\n");
    else Wk120NativeAcquire(device);
    WkAvsTrace("WKW120: native KsAcquireDevice returned\r\n");
}

static VOID NTAPI Wk120TraceRelease(PKSDEVICE device)
{
    WkAvsTrace("WKW120: native KsReleaseDevice entered\r\n");
    if (!Wk120BorrowStartMutex(device, FALSE)) Wk120NativeRelease(device);
    WkAvsTrace("WKW120: native KsReleaseDevice returned\r\n");
}

static NTSTATUS __stdcall Wk120TraceFactory(PDEVICE_OBJECT device, const VOID *descriptor,
    PWSTR reference, PVOID security, ULONG flags, WK120_KS_FACTORY_POWER sleep,
    WK120_KS_FACTORY_POWER wake, PVOID *factory)
{
    NTSTATUS status;
    WkAvsTrace("WKW120: native KsCreateFilterFactory entered\r\n");
    status = Wk120NativeFactory(device, descriptor, reference, security, flags, sleep, wake, factory);
    WkAvsTraceValue("WKW120: native KsCreateFilterFactory NTSTATUS=0x", status);
    return status;
}

static PVOID Wk120NativeKsAddress(const char *module, const char *name, PVOID address)
{
    if (!address || !equal(module, "ks.sys", 1)) return address;
    if (equal(name, "KsInitializeDriver", 0)) {
        Wk120NativeInitialize = (WK120_KS_INITIALIZE)address;
        return (PVOID)Wk120FixtureInitialize;
    }
    if (equal(name, "KsAcquireDevice", 0)) {
        Wk120NativeAcquire = (WK120_KS_DEVICE_LOCK)address;
        return (PVOID)Wk120TraceAcquire;
    }
    if (equal(name, "KsReleaseDevice", 0)) {
        Wk120NativeRelease = (WK120_KS_DEVICE_LOCK)address;
        return (PVOID)Wk120TraceRelease;
    }
    if (equal(name, "KsCreateFilterFactory", 0)) {
        Wk120NativeFactory = (WK120_KS_FACTORY)address;
        return (PVOID)Wk120TraceFactory;
    }
    return address;
}
#endif

static PVOID native9x(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK120_AVS_BIND *bind = context;
    PVOID address = NULL;
    (void)ordinal;
    if (name && bind->State->api->Resolve(module, name, bind->State->leases, &address) < 0)
        bind->Indeterminate = 1;
#ifdef WK_AVS_QEMU_KS_START
    address = Wk120NativeKsAddress(module, name, address);
#endif
#ifdef WK_AVS_QEMU_UHCI
    if (address && equal(module, "ntoskrnl.exe", 1) && equal(name, "IofCallDriver", 0)) {
        PVOID shim = bind->State->api->PrivateKs("WkAvsUhciCall");
        if (shim) return shim;
    }
#endif
#ifdef WK_AVS_QEMU_WPP
    address = Wk120FixtureWmiAddress(module, name, address);
#endif
    return address;
}
#endif

static PVOID privateKs(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK120_AVS_BIND *bind = context;
    PVOID address;
    (void)ordinal;
    if (!name) return NULL;
    if (!equal(module, "ks.sys", 1)) {
#ifdef WKW120_9X
        return native9x(context, module, name, ordinal);
#else
        return NULL;
#endif
    }
#ifdef WKW120_9X
    address = bind->State->api->PrivateKs(name);
#else
    address = ((PVOID (__stdcall *)(const char *))WkW120AvsAddress)(name);
#endif
    if (address && equal(name, "KsInitializeDriver", 0)) bind->SawInitializer = 1;
    return address;
}

static int bindAvs(PUCHAR file, ULONG fileSize, PUCHAR image, ULONG imageSize,
                   WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result, WK120_STATE *state)
{
    WKPB_RESOLVER *ks = &resolvers[count];
    WK120_AVS_BIND bind;
    int ret;
    zero(&bind, sizeof(bind));
#ifdef WKW120_9X
    bind.State = state;
    ks->Callback = native9x;
    ks->Context = &bind;
#else
    (void)state;
    ks->Module = "ks.sys";
    ks->Table = Wk120SystemKs;
    ks->Count = Wk120SystemKsCount;
#endif
    ret = WkPbBind(file, fileSize, image, imageSize, (ULONG_PTR)image, resolvers, count + 1, result);
    if (ret == WKPB_OK) {
#ifdef WKW120_9X
        state->nativeKs = 1;
#endif
#ifdef WKW120_9X
        state->api->Log("WKW120: native KS group bound\r\n");
#else
        WkAvsTrace("WKW120: native KS group bound\r\n");
#endif
        return ret;
    }
    if (ret != WKPB_UNRESOLVED || !equal(result->Module, "ks.sys", 1) ||
        !result->Name[0]) return ret;
#ifdef WKW120_9X
    if (bind.Indeterminate) return ret;
#else
    if (InitSafeBootMode) return ret;
#endif

    /* Rebuild every IAT slot from the original image. Native addresses
     * from the first bind cannot survive in the adopted KS group. */
    bind.SawInitializer = 0;
    ks->Callback = privateKs;
    ks->Context = &bind;
    ret = WkPbBind(file, fileSize, image, imageSize, (ULONG_PTR)image, resolvers, count + 1, result);
    if (ret == WKPB_OK && !bind.SawInitializer) {
        copy(result->Module, "ks.sys", sizeof("ks.sys"));
        copy(result->Name, "KsInitializeDriver", sizeof("KsInitializeDriver"));
        ret = result->Status = WKPB_UNRESOLVED;
    }
    if (ret == WKPB_OK) {
#ifdef WKW120_9X
        state->api->Log("WKW120: private AVStream group bound\r\n");
#else
        DbgPrint("WKW120: private AVStream group bound\n");
        WkAvsTrace("WKW120: private AVStream group bound\r\n");
#endif
    }
    return ret;
}
#endif

static int validEntry(ULONG rva, ULONG bytes) { return rva != 0 && rva < bytes; }

#ifdef WKW120_TEST
/* The host test's entry (design record 0039, section 8): the fake binder
 * cannot place real code in the mapped image, so the test names its target
 * entry through this sentinel RVA; a real in-image RVA still runs validEntry
 * and the call. Wk120TestEntry is the test's. */
NTSTATUS Wk120TestEntry(PDRIVER_OBJECT d, PUNICODE_STRING path);
static ULONG Wk120TestEntryRva;
#endif

static VOID freeMapping(WK120_STATE *state)
{
    if (state->image) { ExFreePool(state->image); state->image = NULL; }
#ifdef WKW120_9X
    state->api->Release(state->leases);
#endif
}

/* The stub's unload: the target's cleanup first, then the mapping. */
static VOID Wk120Unload(PDRIVER_OBJECT d)
{
    WK120_STATE *state = Wk120Get(d);
    if (state->systemUnload) state->systemUnload(d);
    freeMapping(state);
#ifdef WKW120_9X
    state->api->Log("WKW120: target unloaded and mapping released\r\n");
#endif
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    WK120_STATE *state;
    PUCHAR file = NULL;
    ULONG fileSize = 0, imageBytes = 0;
#ifndef WKW120_9X
    ULONG opted = 0;
#endif
    NTSTATUS status;
    WKPB_RESULT result;
    WKPB_RESOLVER resolvers[WK120_RESOLVERS];
    unsigned count;

    WkAvsTrace("WKW120: AVStream stub DriverEntry\r\n");
    state = Wk120Alloc(d);
    if (!state) return STATUS_INSUFFICIENT_RESOURCES;

#ifdef WKW120_9X
    state->api = WkAvs9xApi(WK_AVS_9X_ABI);
    if (!state->api) return STATUS_DRIVER_UNABLE_TO_LOAD;
    state->api->Log("WKW120: AVStream probe DriverEntry\r\n");
#else
    /* The Safe Mode rule: the option is off whatever the setting (design
     * record 0042, section 4.5). */
    if (InitSafeBootMode) opted = 0;
    else opted = WkW120Option();

    /* The supplement's private interfaces, before its initialization; a
     * failure is the answer, nothing mapped. */
    ((VOID (__stdcall *)(PVOID))WkW120SetSystemLookup)((PVOID)MmGetSystemRoutineAddress);
    ((VOID (__stdcall *)(ULONG))WkW120SetOptions)(opted);
    status = ((NTSTATUS (__stdcall *)(void))WkW120Initialize)();
    WkAvsTraceValue("WKW120: supplement initialization NTSTATUS=0x", status);
    if (!NT_SUCCESS(status)) return status;
#endif

    status = readImage(path, &file, &fileSize);
    zero(&result, sizeof(result));
    if (!NT_SUCCESS(status)) goto failed;
    WkAvsTrace("WKW120: target image read\r\n");
    imageBytes = WkPbImageSize(file, fileSize);
    if (!imageBytes) goto failed;
    state->image = ExAllocatePoolWithTag(NonPagedPool, imageBytes, WK120_TAG);
    if (!state->image) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    zero(resolvers, sizeof(resolvers));
#ifdef WKW120_9X
    count = 0;
#else
    count = Wk120Resolvers(resolvers, !InitSafeBootMode && Wk120OptionInForce());
#endif
#ifdef WKW120_AVS
    if (bindAvs(file, fileSize, state->image, imageBytes, resolvers, count, &result, state) != WKPB_OK) goto failed;
#else
    if (WkPbBind(file, fileSize, state->image, imageBytes, (ULONG_PTR)state->image,
                 resolvers, count, &result) != WKPB_OK) goto failed;
#endif
    ExFreePool(file); file = NULL;
    WkAvsTraceValue("WKW120: target image base=0x", (ULONG_PTR)state->image);
    WkAvsTrace("WKW120: calling AVStream target DriverEntry\r\n");

#ifdef WKW120_TEST
    if (result.EntryRva == Wk120TestEntryRva)
        status = Wk120TestEntry(d, path);
    else {
        if (!validEntry(result.EntryRva, imageBytes)) goto failed;
        status = ((NTSTATUS (*)(PDRIVER_OBJECT, PUNICODE_STRING))(state->image + result.EntryRva))(d, path);
    }
#else
    if (!validEntry(result.EntryRva, imageBytes)) goto failed;
    status = ((NTSTATUS (*)(PDRIVER_OBJECT, PUNICODE_STRING))(state->image + result.EntryRva))(d, path);
#endif
    WkAvsTraceValue("WKW120: AVStream target DriverEntry NTSTATUS=0x", status);
    if (!NT_SUCCESS(status)) { freeMapping(state); return status; }
#ifdef WKW120_9X
    state->api->Log("WKW120: AVStream target DriverEntry completed\r\n");
#endif
#ifdef WK120_TRACE_NATIVE_PNP
    if (state->nativeKs) Wk120TraceNativePnp(d, state);
#endif
#ifdef WKW120_9X
    if (state->nativeKs) {
        typedef NTSTATUS (NTAPI *INSTALL_FILTER)(PDRIVER_OBJECT);
        INSTALL_FILTER install = (INSTALL_FILTER)state->api->PrivateKs("WkAvsInstallNativeFilter");
        if (!install || !NT_SUCCESS(install(d)))
            state->api->Log("WKW120: native KS read filter unavailable\r\n");
    }
#endif

    /* A NULL unload stays NULL and the mapping is kept. */
    if (d->DriverUnload && d->DriverUnload != Wk120Unload) {
        state->systemUnload = d->DriverUnload;
        d->DriverUnload = Wk120Unload;
    }
    return status;

failed:
    DbgPrint("WKW120: load refused module=%s name=%s ordinal=%u status=%d\n",
             result.Module, result.Name, result.Ordinal, result.Status);
    WkAvsTraceValue("WKW120: load refused binder status=0x", result.Status);
    if (result.Module[0]) {
        WkAvsTrace(result.Module);
        WkAvsTrace("!");
        WkAvsTrace(result.Name);
        WkAvsTrace("\r\n");
    }
#ifdef WKW120_9X
    state->api->Log("WKW120: AVStream probe load refused\r\n");
    if (result.Module[0]) {
        state->api->Log(result.Module);
        state->api->Log("!");
        state->api->Log(result.Name);
        state->api->Log("\r\n");
    }
#endif
    if (file) ExFreePool(file);
    freeMapping(state);
    return STATUS_DRIVER_UNABLE_TO_LOAD;
}
