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
#ifndef WKW120_9X
#include "../include/wkvercap_registry.h"
#endif
#include "wkstubreg.h"
#include "../kernel/pebind.h"
#include "../kernel/wkw120ask.h"
#include "../kernel/ks_avstream_trace.h"

#ifdef WKW120_W600
#include "../kernel/wdmrtl.h"
#include "../kernel/wdxpversion.h"

extern const WK_RTL_EXPORT Wk600Exports[], Wk600VersionExports[];
VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name));
PVOID Wk600NtLookupSupplement(const char *name);
PVOID Wk600LookupWorkItemOverride(const char *name);
BOOLEAN Wk600NtReady(VOID);
/* The portable work items' lock and the image holds (kernel/wdm600.h). */
ULONG Wk600WorkLock(VOID);
VOID Wk600WorkUnlock(ULONG token);
/* The release answers the driver object whose reference the hold took; the
 * worker entry (wk600nt.c) drops it after the stub's last instruction. */
VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry);
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID);
#endif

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
#include "../kernel/wdxproute.h"
__declspec(dllimport) const void *WK_CDECL WkAvs9xApi(unsigned abi);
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

#if defined(WKW120_W600) && defined(WKW120_KMDF)
#define WK120_RESOLVERS 11
#elif defined(WKW120_W600)
#define WK120_RESOLVERS 7
#else
#define WK120_RESOLVERS 6
#endif

#ifdef WKW120_KMDF
#ifndef WKW120_W600
#error The KMDF binding of record 0099 sits on the WDM 6.00 tier.
#endif
#include "wkwdfmod.h"
#endif

#if defined(WKW120_9X) && defined(WK_AVS_QEMU_TRACE)
#define WK120_TRACE_NATIVE_PNP
#endif
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_TRACE)
#define WK120_PROBE_IMAGE
#endif
/* A qualification-only line of the native PnP and KS fixtures: in a guest
 * image through the trace routine, whose tag marks qualification output; in
 * the host test through the test's log, which counts these lines. */
#ifdef WKW120_TEST
#define Wk120QualLine(state, text) do { (state)->api->Log(text); } while (0)
#else
#define Wk120QualLine(state, text) do { (void)(state); WkAvsTrace(text); } while (0)
#endif

/* The per-driver state, in a driver object extension of the stub's, so that
 * two adopted services keep their mapping and their unload apart. */
static UCHAR Wk120ExtensionId;
typedef struct WK120_STATE {
    PUCHAR image;
    VOID (*systemUnload)(PDRIVER_OBJECT);
#ifdef WKW120_W600
    BOOLEAN backendHeld;
    /* A 6.00 image is listed, under Wk600WorkLock, while portable work items
     * may hold it: holds counts those queued or running whose routine lies
     * in it, and the last frees the mapping once unloading is set. */
    BOOLEAN listed, unloading;
    LONG holds;
    ULONG imageBytes;
    struct WK120_STATE *next;
    PDRIVER_OBJECT driver;          /* referenced by each hold: the state is its extension */
#endif
#ifdef WKW120_9X
    const WK_AVS_9X_API *api;
    unsigned abi;
    unsigned long leases[WK_AVS_9X_LEASES];
    int nativeKs;
#else
    WK_STUB_REGISTRY registry;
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

#if defined(WK_AVS_QEMU_WPP) || defined(WKW120_KMDF)
#define WK_WMI_FLAG_CALLBACK 0x80000000UL
#endif

#ifdef WK_AVS_QEMU_WPP
/* The XP DDK's wppconfig/rev1/km-init.tpl registers a six-argument
 * callback with this flag. The Windows 2000 RTM kernel calls it with
 * four arguments (avstream-native-rig.md). Keep this control local to
 * the adopted fixture and pass ordinary device registration through. */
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
    Wk120QualLine(state, "WKW120: native AddDevice entered\r\n");
    status = state->nativeAddDevice(driver, pdo);
    WkAvsTraceValue("WKW120: native AddDevice NTSTATUS=0x", status);
    return status;
}

static NTSTATUS Wk120NativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    WK120_STATE *state = Wk120Get(device->DriverObject);
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;
    if (minor == IRP_MN_START_DEVICE) Wk120QualLine(state, "WKW120: native START dispatch entered\r\n");
    if (minor == IRP_MN_SURPRISE_REMOVAL) Wk120QualLine(state, "WKW120: native SURPRISE_REMOVAL dispatch entered\r\n");
    if (minor == IRP_MN_REMOVE_DEVICE) Wk120QualLine(state, "WKW120: native REMOVE_DEVICE dispatch entered\r\n");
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
/* REG_DWORD WdmApproximate (design records 0042, section 4.1, 0088,
 * section 4.3, and 0099, question 820): under SYSTEM\CurrentControlSet\
 * Control\WdmKit, read at boot, then the kit's settings key under SOFTWARE
 * when the first has no key or no value (wkvercap_registry.h). A value of
 * another type or size is not understood and is off. */
static ULONG WkW120Option(VOID)
{
    ULONG type, bytes, value, level;
    unsigned notes;
    int found = WkVerCapReadApproximate(&type, &bytes, &value);
#ifdef WKW120_BOOLEAN_OPTIN
    level = WkVerCapOptIn(found, type, bytes, value, &notes) ? 0x120 : 0;
#else
    level = WkVerCapOptInLevel(found, type, bytes, value, &notes);
#endif
    if (notes) DbgPrint("WKW120: WdmApproximate not understood, ignored\n");
    return level;
}

#endif

#ifdef WKW120_9X
static VOID traceImageOpenFailure(const WK_AVS_9X_API *api, const char *message, NTSTATUS status)
{
#ifdef WK_AVS_QEMU_TRACE
    /* The trace routine may compile to nothing (the host's trace test). */
    (void)api;
    (void)message;
    (void)status;
    WkAvsTraceValue(message, status);
#else
    /* The 9x bridge can trace release builds as well. */
    static const char digits[] = "0123456789abcdef";
    char line[80], *p = line;
    int shift;
    while (*message) *p++ = *message++;
    for (shift = 28; shift >= 0; shift -= 4)
        *p++ = digits[((ULONG)status >> shift) & 15];
    *p++ = '\r';
    *p++ = '\n';
    *p = 0;
    api->Log(line);
#endif
}

static ULONG wideWindowsDirectory(const WK_AVS_9X_API *api, WCHAR *buffer, USHORT bytes)
{
    const char *directory;
    ANSI_STRING input;
    UNICODE_STRING output;
    NTSTATUS status;
    ULONG length = 0;

    if (!api->WindowsDirectory || !(directory = api->WindowsDirectory())) return 0;
    while (length <= WK_AVS_9X_CONFIG_DIRECTORY_MAX && directory[length]) ++length;
    if (!length || length > WK_AVS_9X_CONFIG_DIRECTORY_MAX) return 0;
    input.Buffer = (char *)directory;
    input.Length = (USHORT)length;
    input.MaximumLength = (USHORT)(length + 1);
    output.Buffer = buffer;
    output.Length = 0;
    output.MaximumLength = bytes;
    /* DDK RtlAnsiStringToUnicodeString uses the system ANSI code page.
     * The caller's buffer bounds the conversion and needs no allocation. */
    status = RtlAnsiStringToUnicodeString(&output, &input, FALSE);
    if (!NT_SUCCESS(status)) {
        traceImageOpenFailure(api, "WKW120: Windows directory conversion failed NTSTATUS=0x", status);
        return 0;
    }
    length = output.Length / sizeof(WCHAR);
    while (length && buffer[length - 1] == '\\') --length;
    return length;
}

/* The 98 first edition (record 0109, section 6): its ZwCreateFile stops the
 * system at the first open of the image (fatal exception 0E in VMM) or
 * answers STATUS_INVALID_PARAMETER, so on that build the image is read
 * through the VxD, which uses IFSMgr's ring-0 file I/O as VXDLDR does for
 * the supplement; so is a build the VxD cannot tell from FE (edition -1).
 * The choice follows the detected build, never a failure: no ZwCreateFile
 * is made and none is retried. name is the validated filename of length
 * characters. */
static NTSTATUS readImageThroughVxd(const WK120_STATE *state, int edition, PWSTR name, ULONG length,
                                    PUCHAR *file, PULONG size)
{
    const WK_AVS_9X_API *api = state->api;
    char ansi[WK_AVS_9X_IMAGE_NAME_MAX + 1];
    ANSI_STRING out;
    UNICODE_STRING in;
    unsigned long bytes = 0, read = 0;
    NTSTATUS status;
    long rc;

    api->Log(edition > 0 ? "WKW120: image read through the VxD (98 first edition)\r\n" :
             "WKW120: image read through the VxD (build not determined under VMM 4.10)\r\n");
    in.Buffer = name;
    in.Length = (USHORT)(length * sizeof(WCHAR));
    in.MaximumLength = in.Length;
    out.Buffer = ansi;
    out.Length = 0;
    out.MaximumLength = sizeof(ansi);
    /* The system's ANSI code page, as the VxD's folder bytes; a name that
     * does not fit with its terminator is refused. */
    status = RtlUnicodeStringToAnsiString(&out, &in, FALSE);
    if (!NT_SUCCESS(status) || out.Length >= sizeof(ansi)) {
        traceImageOpenFailure(api, "WKW120: image name conversion failed NTSTATUS=0x",
                              NT_SUCCESS(status) ? STATUS_BUFFER_OVERFLOW : status);
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    ansi[out.Length] = 0;
    rc = api->ReadDriverImage(ansi, NULL, 0, &bytes);
    if (!rc && !bytes) rc = WK_AVS_9X_READ_REFUSED;
    if (!rc) {
        *file = ExAllocatePoolWithTag(NonPagedPool, bytes, WK120_TAG);
        if (!*file) return STATUS_INSUFFICIENT_RESOURCES;
        rc = api->ReadDriverImage(ansi, *file, bytes, &read);
        if (!rc && read != bytes) rc = WK_AVS_9X_READ_CHANGED;
        if (rc) {
            ExFreePool(*file);
            *file = NULL;
        }
    }
    if (rc) {
        traceImageOpenFailure(api, "WKW120: image read through the VxD failed code=0x", (NTSTATUS)rc);
        /* IFSMgr's codes are the DOS errors: 2 file and 3 path not found. */
        return rc == 2 ? STATUS_OBJECT_NAME_NOT_FOUND :
               rc == 3 ? STATUS_OBJECT_PATH_NOT_FOUND : STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    *size = bytes;
    return STATUS_SUCCESS;
}

static void *WK_CDECL Wk120AllocImage(unsigned long bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK120_TAG);
}

static void WK_CDECL Wk120FreeImage(void *image)
{
    ExFreePool(image);
}

static PUCHAR Wk120ProbeImage(const WK_AVS_IMAGE_PROBE *probe, const WCHAR *leaf,
                             ULONG chars, PULONG size)
{
    char dosLeaf[256];
    unsigned long bytes;
    ULONG i;
    PUCHAR image;
    /* chars counts the value's NUL; the caller checked it is there. */
    if (!chars || chars > sizeof(dosLeaf) || leaf[chars - 1]) return NULL;
    for (i = 0; i < chars; ++i) {
        if (leaf[i] > 0x7f) {
            WkAvsTrace("WKW120: image reader requires an ASCII image name\r\n");
            return NULL;
        }
        dosLeaf[i] = (char)leaf[i];
    }
    image = probe->Read(dosLeaf, Wk120AllocImage, Wk120FreeImage, &bytes);
    if (image) *size = (ULONG)bytes;
    return image;
}
#endif

/* Only a filename is accepted: adoption cannot redirect this privileged
 * load outside the documented system drivers folder. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size, PWSTR savedName
#ifdef WKW120_9X
                          , WK120_STATE *state, NTSTATUS *openFailure
#endif
                          )
{
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + WK_STUB_NAME_BYTES + sizeof(ULONG) - 1) /
                sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
    WCHAR filename[300];
    FILE_STANDARD_INFORMATION info;
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
#ifdef WKW120_9X
    const WK_AVS_IMAGE_PROBE *probe;
    unsigned long initState;
    int edition;
#endif
    if (!path || !path->Buffer || !path->Length) return STATUS_DRIVER_UNABLE_TO_LOAD;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    WkAvsTrace("WKW120: image: service key\r\n");
    status = ZwOpenKey(&service, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    WkAvsTrace("WKW120: image: Parameters key\r\n");
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"WkW120Image");
    WkAvsTrace("WKW120: image: name value\r\n");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) || returned > sizeof(value) ||
        v->Type != REG_SZ || v->DataLength < 4 || v->DataLength > WK_STUB_NAME_BYTES ||
        (v->DataLength & 1) ||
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
#ifdef WKW120_9X
    /* The route order (record 0109, section 6): before KERNEL32INITED the
     * DOS route on every 98 edition; after it the VxD's read on the 98 first
     * edition (or a build the VxD cannot tell from it); else ZwCreateFile. */
    probe = state->api->PrivateKs(WK_AVS_9X_IMAGE_DOS);
    /* Without the bridge's init state, neither late file route is safe. */
    if (!probe) goto done;
    initState = probe->InitState();
    WkAvsTraceValue("WKW120: VMM init state=0x", initState);
    if (initState < WK_AVS_9X_KERNEL32_INITED) {
        /* DriverEntry runs synchronously at PASSIVE_LEVEL. IFSMgr and
         * ZwCreateFile can enter an uninitialized file system here. */
        WkAvsTrace("WKW120: image route DOS\r\n");
        *file = Wk120ProbeImage(probe, (const WCHAR *)v->Data, n, size);
        if (*file) status = STATUS_SUCCESS;
        goto done;
    }
    /* DriverEntry admits version 4 with its build answer alone. */
    edition = state->api->FirstEdition();
    if (edition != 0) {
        /* A bridge that answers the build but cannot read: refused, as
         * the system's open is the call that can stop FE. */
        status = state->api->ReadDriverImage ?
                 readImageThroughVxd(state, edition, (PWSTR)v->Data, n - 1, file, size) :
                 STATUS_DRIVER_UNABLE_TO_LOAD;
        if (!NT_SUCCESS(status)) *openFailure = status;
        goto done;
    }
#endif
    if (savedName) copy(savedName, v->Data, v->DataLength);
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copy(filename, prefix, i * sizeof(WCHAR)); copy(filename + i, v->Data, v->DataLength);
    RtlInitUnicodeString(&name, filename);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
#ifdef WK120_PROBE_IMAGE
    probe = state->api->PrivateKs(WK_AVS_9X_IMAGE_PROBE);
    if (probe && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        WkAvsTrace("WKW120: image route IFSMgr\r\n");
        *file = Wk120ProbeImage(probe, (const WCHAR *)v->Data, n, size);
    }
    if (*file) {
        WkAvsTrace("WKW120: image served by IFSMgr\r\n");
        status = STATUS_SUCCESS;
        goto done;
    }
    WkAvsTrace("WKW120: image route ZwCreateFile\r\n");
    WkAvsTraceValue("WKW120: ZwCreateFile UNICODE name bytes=0x", name.Length);
    for (i = 0; i < name.Length / sizeof(WCHAR); ++i)
        WkAvsTraceValue("WKW120: ZwCreateFile UTF-16 code unit=0x", name.Buffer[i]);
    if (probe) {
        WkAvsTraceValue("WKW120: ZwCreateFile VMM init state=0x", probe->InitState());
    } else WkAvsTrace("WKW120: ZwCreateFile VMM init state unavailable\r\n");
    WkAvsTraceValue("WKW120: ZwCreateFile IRQL=0x", KeGetCurrentIrql());
#endif
    WkAvsTrace("WKW120: image: open\r\n");
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
#ifdef WK120_PROBE_IMAGE
    WkAvsTraceValue("WKW120: image: ZwCreateFile returned NTSTATUS=0x", status);
#endif
#ifdef WKW120_9X
    if (!NT_SUCCESS(status)) {
        static const WCHAR drivers[] = L"\\SYSTEM32\\DRIVERS\\";
        static const struct {
            const WCHAR *root;
            const char *trace;
        } routes[] = {
            { L"\\DosDevices\\", "WKW120: image open via DosDevices failed NTSTATUS=0x" },
            { L"\\??\\", "WKW120: image open via ?? failed NTSTATUS=0x" }
        };
        WCHAR directory[WK_AVS_9X_CONFIG_DIRECTORY_MAX + 1];
        ULONG length = 0;
        handle = NULL;
        traceImageOpenFailure(state->api, "WKW120: image open via SystemRoot failed NTSTATUS=0x", status);
        if (state->abi >= WK_AVS_9X_ABI_V2)
            length = wideWindowsDirectory(state->api, directory, sizeof(directory));
        if (length) {
            for (i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
                const WCHAR *root = routes[i].root;
                WCHAR *p = filename;
                while (*root) *p++ = *root++;
                if ((ULONG)(p - filename) + length + sizeof(drivers) / sizeof(WCHAR) - 1 + n >
                    sizeof(filename) / sizeof(WCHAR)) {
                    state->api->Log("WKW120: drive path skipped: path too long\r\n");
                    continue;
                }
                copy(p, directory, length * sizeof(WCHAR));
                p += length;
                copy(p, drivers, sizeof(drivers) - sizeof(WCHAR));
                copy(p + sizeof(drivers) / sizeof(WCHAR) - 1, v->Data, v->DataLength);
                RtlInitUnicodeString(&name, filename);
                status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL,
                    FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
                    FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
                if (NT_SUCCESS(status)) break;
                handle = NULL;
                traceImageOpenFailure(state->api, routes[i].trace, status);
            }
        }
        if (!NT_SUCCESS(status)) *openFailure = status;
    }
#endif
    if (!NT_SUCCESS(status)) goto done;
    WkAvsTrace("WKW120: image: size\r\n");
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (info.EndOfFile.HighPart || !info.EndOfFile.LowPart) goto done;
    *size = info.EndOfFile.LowPart;
    *file = ExAllocatePoolWithTag(NonPagedPool, *size, WK120_TAG);
    if (!*file) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    WkAvsTraceValue("WKW120: image: read bytes=0x", *size);
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
#ifdef WK120_PROBE_IMAGE
    if (NT_SUCCESS(status)) WkAvsTrace("WKW120: image served by ZwCreateFile\r\n");
#endif
done:
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKW120: file/registry failure NTSTATUS=0x%08lx\n", status);
        WkAvsTraceValue("WKW120: qualification file/registry failure NTSTATUS=0x", status);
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

#ifdef WKW120_W600
static PVOID NTAPI Wk120BackendLookup(const char *name)
{
    WCHAR wide[128];
    UNICODE_STRING u;
    unsigned i;

    for (i = 0; name[i]; ++i) {
        if (i == 127) return NULL;
        wide[i] = (WCHAR)(unsigned char)name[i];
    }
    wide[i] = 0;
    RtlInitUnicodeString(&u, wide);
    /* The supplement applies WkW120MayAsk before consulting the kernel. */
    return Wk120SupplementRoutine(&u);
}

static LONG Wk120BackendGuard;
static ULONG Wk120BackendUsers;

static VOID Wk120LockBackend(VOID)
{
    LARGE_INTEGER delay;

    delay.QuadPart = -10000;
    while (InterlockedCompareExchange(&Wk120BackendGuard, 1, 0))
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static BOOLEAN Wk120AcquireBackend(VOID)
{
    BOOLEAN ready = TRUE;

    /* The cache belongs to all tier-6 images being loaded or running. */
    Wk120LockBackend();
    if (!Wk120BackendUsers) {
        Wk600NtSetLookup(Wk120BackendLookup);
        ready = Wk600NtReady();
        if (!ready) Wk600NtSetLookup(NULL);
    }
    if (ready) ++Wk120BackendUsers;
    InterlockedExchange(&Wk120BackendGuard, 0);
    return ready;
}

static VOID Wk120ReleaseBackend(VOID)
{
    Wk120LockBackend();
    if (!--Wk120BackendUsers) Wk600NtSetLookup(NULL);
    InterlockedExchange(&Wk120BackendGuard, 0);
}

static WK120_STATE *Wk120Images;
static VOID freeMapping(WK120_STATE *state);

/* Called under Wk600WorkLock. */
static VOID Wk120Unlist(WK120_STATE *state)
{
    WK120_STATE **link;
    for (link = &Wk120Images; *link; link = &(*link)->next)
        if (*link == state) {
            *link = state->next;
            break;
        }
    state->next = NULL;
    state->listed = FALSE;
}

/* Called under Wk600WorkLock as a portable item is queued: the adopted image
 * the routine lies in, or, for a routine outside them all, the first image
 * listed, whose driver object keeps this stub mapped for the worker entry
 * that runs here; NULL, and the item refused, when none is listed. */
static PVOID Wk120HoldImage(PVOID routine)
{
    WK120_STATE *state;
    for (state = Wk120Images; state; state = state->next)
        if ((PUCHAR)routine >= state->image &&
            (ULONG_PTR)((PUCHAR)routine - state->image) < state->imageBytes)
            break;
    if (!state) state = Wk120Images;
    if (!state) return NULL;
    /* An item queued against another driver's device keeps only that
     * device: the driver reference keeps this extension and the stub. */
    ObReferenceObject(state->driver);
    ++state->holds;
    return state;
}

/* Called with no lock held after the item's routine has returned, on a
 * system worker thread at PASSIVE_LEVEL. The stub's own image is still
 * mapped then: the driver reference Wk120HoldImage took keeps the driver
 * object, and so the stub. That reference is the worker's to drop, last
 * and from the kernel's code (wk600nt.c, Wk600NtWorkEntry): it may be the
 * last reference, whose drop unloads this stub. */
static PVOID Wk120ReleaseImage(PVOID hold)
{
    WK120_STATE *state = hold;
    PDRIVER_OBJECT driver = state->driver;
    ULONG token = Wk600WorkLock();
    BOOLEAN last = !--state->holds && state->unloading;
    if (last) Wk120Unlist(state);
    Wk600WorkUnlock(token);
    if (last) freeMapping(state);
    return driver;
}

static PVOID Wk120Find600(const WK_RTL_EXPORT *entry, const char *name)
{
    for (; entry->Name; ++entry)
        if (equal(name, entry->Name, 0)) return entry->Address;
    return NULL;
}

static BOOLEAN NTAPI Wk120IsWdm600(UCHAR major, UCHAR minor)
{
    return (BOOLEAN)WkXpWdmVersionAvailable(0x600, major, minor);
}

static PVOID NTAPI Wk120GetRoutine600(PUNICODE_STRING query);

static PVOID Wk120Version600(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    (void)context;
    (void)ordinal;
    if (!name || !equal(module, "ntoskrnl.exe", 1)) return NULL;
    if (equal(name, "IoIsWdmVersionAvailable", 0)) return (PVOID)Wk120IsWdm600;
    if (equal(name, "MmGetSystemRoutineAddress", 0)) return (PVOID)Wk120GetRoutine600;
    if (equal(name, "RtlIsNtDdiVersionAvailable", 0) || equal(name, "RtlIsServicePackVersionInstalled", 0))
        return Wk120Find600(Wk600Exports, name);
    return Wk120Find600(Wk600VersionExports, name);
}

unsigned Wk120Resolvers(WKPB_RESOLVER *resolvers, ULONG level);

/* The answer the 6.00 resolver order gives a static import of a kernel name. */
static PVOID Wk120Bound600(const char *name)
{
    WKPB_RESOLVER resolvers[WK120_RESOLVERS];
    unsigned count = Wk120Resolvers(resolvers, 0x600), r;
    unsigned long i;
    PVOID address;

    for (r = 0; r < count; ++r) {
        if (resolvers[r].Callback) {
            address = resolvers[r].Callback(resolvers[r].Context, "ntoskrnl.exe", name, 0);
            if (address) return address;
            continue;
        }
        if (!resolvers[r].Module || !equal(resolvers[r].Module, "ntoskrnl.exe", 1)) continue;
        for (i = 0; i < resolvers[r].Count; ++i)
            if (resolvers[r].Table[i].Name && equal(resolvers[r].Table[i].Name, name, 0))
                return resolvers[r].Table[i].Address;
    }
    return NULL;
}

/* The level-only probe asks for optional version routines at run time. The
 * work-item family gets the answer of a static import, so that an item has
 * one layout whichever way the adopted driver found its routines. */
static PVOID NTAPI Wk120GetRoutine600(PUNICODE_STRING query)
{
    char name[40];
    unsigned i, count;
    PVOID address;

    if (!query || !query->Buffer || query->Length % sizeof(WCHAR)) return NULL;
    count = query->Length / sizeof(WCHAR);
    if (count < sizeof(name)) {
        for (i = 0; i < count; ++i) {
            WCHAR ch = query->Buffer[i];
            if (!ch || ch > 0x7f) return NULL;
            name[i] = (char)ch;
        }
        name[count] = 0;
        address = Wk120Version600(NULL, "ntoskrnl.exe", name, 0);
        if (address) return address;
        address = Wk600LookupWorkItemOverride(name);
        if (address) return address;
        if (equal(name, "IoAllocateWorkItem", 0) || equal(name, "IoQueueWorkItem", 0) ||
            equal(name, "IoFreeWorkItem", 0) ||
            equal(name, "IoSizeofWorkItem", 0) || equal(name, "IoInitializeWorkItem", 0) ||
            equal(name, "IoUninitializeWorkItem", 0) || equal(name, "IoQueueWorkItemEx", 0) ||
            equal(name, "IoTryQueueWorkItem", 0) ||
            /* The 6.00 answer, the system's own first, as a static import gets
             * it, not the 1.20 one that reads IRQL alone. */
            equal(name, "KeAreApcsDisabled", 0))
            return Wk120Bound600(name);
    }
    return Wk120SupplementRoutine(query);
}

static PVOID Wk120Services600(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    PVOID address;
    (void)context;
    (void)ordinal;
    if (!name || !equal(module, "ntoskrnl.exe", 1)) return NULL;
    address = Wk600NtLookupSupplement(name);
    return address ? address : Wk120Find600(Wk600Exports, name);
}
#endif

#if defined(WKW120_KMDF) && defined(WKW120_W600)
/* KMDF at 6.00 on Windows 2000 (record 0099). The library's WPP start
 * registers with WMIREG_FLAG_CALLBACK, a flag of XP and later; Windows 2000
 * takes the argument as a device object. Leave the provider disabled, as
 * with no trace session, matching the WmiTraceMessage stubs. */
static NTSTATUS NTAPI W120_IoWMIRegistrationControl(PDEVICE_OBJECT object, ULONG action)
{
    if (action & WK_WMI_FLAG_CALLBACK) return STATUS_SUCCESS;
    return IoWMIRegistrationControl(object, action);
}

/* The names a KMDF image finds at run time beyond the system's and the
 * supplement's: the 6.00 table's, then DbgPrintEx, which 2000 lacks. */
static PVOID Wk120KmdfTier(const char *name)
{
    PVOID address = Wk600NtLookupSupplement(name);
    if (!address) address = Wk120Find600(Wk600Exports, name);
    if (!address && equal(name, "DbgPrintEx", 0)) address = (PVOID)WkWdfDbgPrintEx;
    return address;
}

static PVOID NTAPI Wk120KmdfRoutineAddress(PUNICODE_STRING name)
{
    static const WCHAR wmi[] = L"IoWMIRegistrationControl";
    unsigned i;
    /* This name needs the wrapper even when the kernel exports it. */
    if (name && name->Buffer && name->Length == sizeof(wmi) - sizeof(WCHAR)) {
        for (i = 0; i < sizeof(wmi) / sizeof(WCHAR) - 1; ++i)
            if (name->Buffer[i] != wmi[i]) break;
        if (i == sizeof(wmi) / sizeof(WCHAR) - 1)
            return (PVOID)W120_IoWMIRegistrationControl;
    }
    return WkWdfRoutineAddress(name, Wk120GetRoutine600, Wk120KmdfTier);
}

/* Ahead of the 6.00 version answers: the WMI wrapper, and a KMDF image's
 * run-time lookup. */
static PVOID Wk120KmdfOverride(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    const WK_WDF_BIND *bind = context;
    (void)ordinal;
    if (!name || !equal(module, "ntoskrnl.exe", 1)) return NULL;
    if (equal(name, "IoWMIRegistrationControl", 0))
        return (PVOID)W120_IoWMIRegistrationControl;
    if (bind->IsKmdf && equal(name, "MmGetSystemRoutineAddress", 0))
        return (PVOID)Wk120KmdfRoutineAddress;
    return NULL;
}

/* After the 6.00 services: DbgPrintEx. */
static PVOID Wk120KmdfServices(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    (void)context;
    (void)ordinal;
    if (!name || !equal(module, "ntoskrnl.exe", 1)) return NULL;
    return equal(name, "DbgPrintEx", 0) ? (PVOID)WkWdfDbgPrintEx : NULL;
}
#endif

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
#ifdef WKW120_W600
    if ((ULONG_PTR)context == 0x600 && equal(module, "ntoskrnl.exe", 1)) {
        address = Wk600LookupWorkItemOverride(name);
        if (address) return address;
    }
#endif
    if (!WkW120MayAsk(name, i, 1)) return NULL;
    address = MmGetSystemRoutineAddress(&u);
#ifdef WKW120_W600
    /* The 1.20 approximation observes IRQL alone. At 6.00 the fallback
     * must also observe this image's guarded regions. */
    if (!address && (ULONG_PTR)context == 0x600 && equal(module, "ntoskrnl.exe", 1) &&
        equal(name, "KeAreApcsDisabled", 0))
        return Wk120Find600(Wk600Exports, name);
#endif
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

/* Keep the bind order of record 0039, section 3.4, between the per-image
 * version answers and the fallback services of record 0088, section 4.3. */
unsigned Wk120Resolvers(WKPB_RESOLVER *resolvers, ULONG level)
{
    unsigned count = 0;
    zero(resolvers, WK120_RESOLVERS * sizeof(*resolvers));
#ifdef WKW120_W600
    if (level == 0x600) resolvers[count++].Callback = Wk120Version600;
#endif
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Overrides;
    resolvers[count++].Count = Wk120OverrideCount;
    /* A non-NULL context enables the scoped version fallback. */
    resolvers[count].Context = (PVOID)(ULONG_PTR)level;
    resolvers[count++].Callback = kernelAddress;
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Supplement;
    resolvers[count++].Count = Wk120SupplementCount;
    /* The option names, only with the option in force for this load (design
     * record 0042, section 4.3): otherwise an import of one is refused, as
     * by default. */
    if (level) {
        resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Option;
        resolvers[count++].Count = Wk120OptionCount;
    }
#ifdef WKW120_W600
    if (level == 0x600) resolvers[count++].Callback = Wk120Services600;
#endif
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
#ifdef WKW120_9X
    unsigned Family;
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
    Wk120QualLine(state, "WKW120: native KS Remove callback entered\r\n");
    state->targetRemove(device, irp);
    Wk120QualLine(state, "WKW120: native KS Remove callback returned\r\n");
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

typedef struct { unsigned Seen, Foreign; int Ordinal, SawKs; } WK120_FAMILY_SCAN;

static PVOID scanFamily(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK120_FAMILY_SCAN *scan = context;
    (void)ordinal;
    if (equal(module, "ks.sys", 1)) scan->SawKs = 1;
    if (!name) scan->Ordinal = 1;
    else if (equal(name, "MmGetSystemRoutineAddress", 0))
        scan->Foreign |= WK_XP_LOG_FAMILY | WK_XP_QUEUE_FAMILY;
    else if (equal(module, "ntoskrnl.exe", 1)) scan->Seen |= WkXpFamilyName(name);
    else scan->Foreign |= WkXpFamilyName(name);
    /* First pass validates the image and inventories names only. The next
     * bind remaps it from the file, so no placeholder reaches DriverEntry. */
    return (PVOID)1;
}

static PVOID native9x(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK120_AVS_BIND *bind = context;
    PVOID address = NULL;
    (void)ordinal;
    if (name && equal(module, "ntoskrnl.exe", 1) && (WkXpFamilyName(name) & bind->Family))
        return bind->State->api->PrivateKs(name);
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
    /* Internal bridge entry points and data are not KS image exports. */
    if (!(name[0] == 'K' && name[1] == 's') && !equal(name, "_KsEdit", 0))
        return NULL;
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
    int ret, tryNative = 1;
    zero(&bind, sizeof(bind));
#ifdef WKW120_9X
    {
        WK120_FAMILY_SCAN scan;
        zero(&scan, sizeof(scan));
        ks->Callback = scanFamily;
        ks->Context = &scan;
        ret = WkPbBind(file, fileSize, image, imageSize, (ULONG_PTR)image, ks, 1, result);
        if (ret != WKPB_OK) return ret;
        if (!WkXpFamilyPlan(scan.Seen, scan.Foreign, scan.Ordinal, &bind.Family)) {
            state->api->Log("WKW120: mixed StartIo or error log ownership refused\r\n");
            return result->Status = WKPB_UNRESOLVED;
        }
#ifndef WK_AVS_QEMU_KS_START
        /* The adopted driver's KS initializer and all queue consumers
         * must use the same provider. Me's complete native import set
         * does not give us ownership of its queue. */
        tryNative = !scan.SawKs;
#endif
    }
    bind.State = state;
    ks->Callback = native9x;
    ks->Context = &bind;
#else
    (void)state;
    ks->Module = "ks.sys";
    ks->Table = Wk120SystemKs;
    ks->Count = Wk120SystemKsCount;
#endif
    if (tryNative) {
        ret = WkPbBind(file, fileSize, image, imageSize, (ULONG_PTR)image, resolvers, count + 1, result);
        if (ret == WKPB_OK) {
#ifdef WKW120_9X
#ifdef WK_AVS_QEMU_KS_START
            state->nativeKs = 1;
            state->api->Log("WKW120: native KS group bound\r\n");
#endif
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
    }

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
#ifdef WKW120_W600
    if (state->listed) {
        ULONG token = Wk600WorkLock();
        Wk120Unlist(state);
        Wk600WorkUnlock(token);
    }
#endif
    if (state->image) { ExFreePool(state->image); state->image = NULL; }
#ifdef WKW120_W600
    if (state->backendHeld) {
        state->backendHeld = FALSE;
        Wk120ReleaseBackend();
    }
#endif
#ifdef WKW120_9X
    state->api->Release(state->leases);
#endif
}

/* After the target's unload or its failed DriverEntry: the mapping goes
 * now, or with the last work item still queued or running in it. */
static VOID Wk120Retire(WK120_STATE *state)
{
#ifdef WKW120_W600
    if (state->listed) {
        ULONG token = Wk600WorkLock();
        BOOLEAN drained;
        state->unloading = TRUE;
        drained = !state->holds;
        if (drained) Wk120Unlist(state);
        Wk600WorkUnlock(token);
        if (!drained) return;
    }
#endif
    freeMapping(state);
}

/* The stub's unload: the target's cleanup first, then the mapping. */
static VOID Wk120Unload(PDRIVER_OBJECT d)
{
    WK120_STATE *state = Wk120Get(d);
    if (state->systemUnload) state->systemUnload(d);
#ifndef WKW120_9X
    WkStubRestoreImage(&state->registry, "WKW120");
#endif
    Wk120Retire(state);
#ifdef WKW120_9X
    state->api->Log("WKW120: target unloaded and mapping released\r\n");
#endif
}

#if defined(WKW120_KMDF) && defined(WK_AVS_QEMU_TRACE)
static void traceService(PUNICODE_STRING path)
{
    char service[128];
    unsigned start, length, i;

    if (!path || !path->Buffer) return;
    start = length = path->Length / sizeof(WCHAR);
    while (start && path->Buffer[start - 1] != '\\') --start;
    for (i = 0; start + i < length && i < sizeof(service) - 1; ++i) {
        WCHAR c = path->Buffer[start + i];
        service[i] = c >= 0x20 && c <= 0x7e ? (char)c : '?';
    }
    service[i] = 0;
    WkAvsTrace("WKW120: service ");
    WkAvsTrace(service);
    WkAvsTrace("\r\n");
}
#endif

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    WK120_STATE *state;
    PUCHAR file = NULL;
    ULONG fileSize = 0, imageBytes = 0;
#ifdef WKW120_9X
    NTSTATUS openFailure = STATUS_SUCCESS;
#else
    ULONG level = 0;
#endif
    NTSTATUS status;
    WKPB_RESULT result;
    WKPB_RESOLVER resolvers[WK120_RESOLVERS];
    unsigned count;
#ifdef WKW120_KMDF
    WK_WDF_BIND wdf = {0};
    WK_WDF_LOADER *loader = NULL;
#endif

    WkAvsTrace("WKW120: AVStream stub DriverEntry\r\n");
#if defined(WKW120_KMDF) && defined(WK_AVS_QEMU_TRACE)
    traceService(path);
#endif
    state = Wk120Alloc(d);
    if (!state) return STATUS_INSUFFICIENT_RESOURCES;

#ifdef WKW120_9X
    /* Interface version 4 alone, with its build answer (record 0109,
     * section 6): an older bridge (3 the user lock, 2 the Windows folder,
     * 1 the resolver), or one that cannot say whether this is the 98 first
     * edition, cannot keep that system away from the ZwCreateFile open that
     * stops it, so the load is refused before any file call. The VxD and
     * the stub come from one build. */
    state->abi = WK_AVS_9X_ABI;
    state->api = WkAvs9xApi(WK_AVS_9X_ABI);
    if (!state->api || !state->api->FirstEdition) {
        /* Any older table starts with the version 1 members: it logs. */
        const WK_AVS_9X_API_V1 *any = (const void *)state->api;
        if (!any) any = WkAvs9xApi(WK_AVS_9X_ABI_V3);
        if (!any) any = WkAvs9xApi(WK_AVS_9X_ABI_V2);
        if (!any) any = WkAvs9xApi(WK_AVS_9X_ABI_V1);
        if (any && any->Log) any->Log("WKW120: AVStream bridge older than version 4; load refused\r\n");
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    state->api->Log("WKW120: AVStream probe DriverEntry\r\n");
#else
    /* The Safe Mode rule: the option is off whatever the setting (design
     * record 0042, section 4.5). */
    if (!InitSafeBootMode) level = WkW120Option();

    /* The supplement's private interfaces, before its initialization; a
     * failure is the answer, nothing mapped. */
    ((VOID (__stdcall *)(PVOID))WkW120SetSystemLookup)((PVOID)MmGetSystemRoutineAddress);
    ((VOID (__stdcall *)(ULONG))WkW120SetOptions)(level != 0);
    status = ((NTSTATUS (__stdcall *)(void))WkW120Initialize)();
    WkAvsTraceValue("WKW120: supplement initialization NTSTATUS=0x", status);
    if (!NT_SUCCESS(status)) return status;
#endif

    zero(&result, sizeof(result));
#ifdef WKW120_W600
    if (level == 0x600) {
        if (!Wk120OptionInForce() || !Wk120AcquireBackend()) {
            DbgPrint("WKW120: WDM 6.00 prerequisites unavailable\n");
            WkAvsTrace("WKW120: WDM 6.00 prerequisites unavailable\r\n");
            goto failed;
        }
        state->backendHeld = TRUE;
        Wk600SetImageHolds(Wk120HoldImage, Wk120ReleaseImage, Wk600NtWorkEntry());
    }
#endif
#ifdef WKW120_9X
    status = readImage(path, &file, &fileSize, NULL, state, &openFailure);
#else
    if (!WkStubSavePath(&state->registry, path)) goto failed;
    status = readImage(path, &file, &fileSize, state->registry.Name);
#endif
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
    if (level != 0x600)
        level = !InitSafeBootMode && Wk120OptionInForce() ? 0x120 : 0;
    count = Wk120Resolvers(resolvers, level);
#endif
#ifdef WKW120_KMDF
    if (level == 0x600) {
        unsigned r;
        for (r = count; r; --r) copy(&resolvers[r], &resolvers[r - 1], sizeof(*resolvers));
        zero(&resolvers[0], sizeof(*resolvers));
        resolvers[0].Callback = Wk120KmdfOverride;
        resolvers[0].Context = &wdf;
        ++count;
        resolvers[count++].Callback = Wk120KmdfServices;
    }
#ifdef WK_WDF_NATIVE_ROUTE
    wdf.MicrosoftLibrary = WkWdfMicrosoftLibrary(path);
#endif
    resolvers[count].Context = &wdf;
    resolvers[count++].Callback = WkWdfResolve;
    resolvers[count].Context = &wdf;
    resolvers[count++].Callback = WkWdfModuleResolve;
    if (WkPbBindPrepared(file, fileSize, state->image, imageBytes, (ULONG_PTR)state->image,
                         resolvers, count, &result, WkWdfPrepare, &wdf) != WKPB_OK) goto failed;
#elif defined(WKW120_AVS)
    if (bindAvs(file, fileSize, state->image, imageBytes, resolvers, count, &result, state) != WKPB_OK) goto failed;
#else
    if (WkPbBind(file, fileSize, state->image, imageBytes, (ULONG_PTR)state->image,
                 resolvers, count, &result) != WKPB_OK) goto failed;
#endif
#ifdef WKW120_KMDF
    /* The loader's DllInitialize runs before the image is listed for work
     * items, while a refusal still frees it here (record 0099). */
    if (!validEntry(result.EntryRva, imageBytes)) goto failed;
    if (wdf.IsLoader) {
        status = WkWdfInitialize(d, path, state->image, imageBytes, &loader);
        if (!NT_SUCCESS(status)) {
            ExFreePool(file);
            freeMapping(state);
            return status;
        }
    }
#endif
    ExFreePool(file); file = NULL;
#ifdef WKW120_W600
    if (state->backendHeld) {
        ULONG token = Wk600WorkLock();
        state->imageBytes = imageBytes;
        state->driver = d;
        state->next = Wk120Images;
        Wk120Images = state;
        state->listed = TRUE;
        Wk600WorkUnlock(token);
    }
#endif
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
    if (!NT_SUCCESS(status)) {
#ifdef WKW120_KMDF
#ifdef WK_WDF_NATIVE_ROUTE
        if (wdf.Pair == WK_WDF_OWN) WkWdfLogDecision(L"ClientDriverEntry", status);
#endif
        if (wdf.IsKmdf)
            DbgPrint("WKW120: KMDF image entry refused: 0x%08lx\n", (ULONG)status);
        if (loader) WkWdfAbort(loader);
#endif
        Wk120Retire(state);
        return status;
    }
#ifdef WKW120_KMDF
    if (loader) WkWdfPublish(d, loader);
#endif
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
        WkAvsTraceParts(result.Module, "!", result.Name);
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
#ifdef WKW120_9X
    if (!NT_SUCCESS(openFailure)) return openFailure;
#endif
#if defined(WKW120_KMDF) && defined(WK_WDF_NATIVE_ROUTE)
    status = NT_SUCCESS(wdf.RouteStatus) ? wdf.ExportStatus : wdf.RouteStatus;
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKW120: DriverEntry KMDF failure: 0x%08lx\n", (ULONG)status);
        return status;
    }
#endif
    return STATUS_DRIVER_UNABLE_TO_LOAD;
}
