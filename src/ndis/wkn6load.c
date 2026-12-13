/* WKN6.SYS per-miniport loader for XP and Server 2003 (design record 0089).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6sys.h"
#ifdef WKN6_XP_TABLE
#include "wkn6xp2.h"
#endif

#if defined(_WIN64) && !defined(WK_PE64)
#error The x64 loader reads PE32+ images: build it and pebind.c with WK_PE64 (record 0088, section 4.1).
#elif defined(_X86_) && defined(WK_PE64)
#error The x86 loader reads PE32 images: build it without WK_PE64.
#endif

/* x64: the vendor image runs inside a carrier the system loads, so that the
 * system's function table covers it (design record 0121). */
#if defined(_WIN64) || defined(WKN6_LOAD_CARRIER)
#define WKN6_USE_CARRIER 1
#include "wkn6carrier.h"
#ifndef WKN6_LOOKUP_FUNCTION
#define WKN6_LOOKUP_FUNCTION(pc, base) ((PVOID)RtlLookupFunctionEntry((pc), (base), NULL))
#endif
#ifndef WKN6_REFERENCE_DRIVER
#define WKN6_REFERENCE_DRIVER(name, object) ObReferenceObjectByName((name), OBJ_CASE_INSENSITIVE, NULL, 0, \
    *IoDriverObjectType, KernelMode, NULL, (PVOID *)(object))
#endif
#if defined(_WIN64) && !defined(WKN6_TEST)
/* Exported by the x64 kernels (scripts/imports/systems/w2k3-x64); WDK 7.1 declares it for user mode only. */
NTSYSAPI PVOID NTAPI RtlLookupFunctionEntry(ULONG64 controlPc, PULONG64 imageBase, PVOID historyTable);
/* Exported by the x64 kernels (scripts/imports/systems/w2k3-x64); declared in no WDK 7.1 kernel header.
 * The form is ReactOS's declaration (sdk/include/ndk/obfuncs.h). */
NTKERNELAPI NTSTATUS ObReferenceObjectByName(PUNICODE_STRING name, ULONG attributes, PACCESS_STATE access,
    ACCESS_MASK desired, POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID parse, PVOID *object);
extern POBJECT_TYPE *IoDriverObjectType;
C_ASSERT(FIELD_OFFSET(DRIVER_OBJECT, DriverUnload) == WKN6C_UNLOAD_SLOT);
#endif
#endif

/* The 6.00 supplement as the kernel resolver's second source (record 0121, section 4). */
#ifdef WKN6_W600
PVOID WkN6W600Lookup(const char *name);
VOID WkN6W600Release(void);
#endif

#ifdef WKN6_OWN_KMDF
#include "../kmdf/wkwdfclient.h"
#ifdef WKN6_TRACE
PVOID WkN6TraceOwnWdf(const char *name, PVOID address);
#endif
#else
extern const WKPB_ENTRY WkN6SystemWdf[];
extern const unsigned long WkN6SystemWdfCount;
void WkN6SetSystemWdfImage(const unsigned char *base, ULONG size);
#endif
#if defined(WKN6_XP_TABLE) || defined(WKN6_CNG)
/* The eight cng.sys names (record 0116's binder table, kernel/wkcngtab.c, built into the XP and 2000
 * images): no system below Vista has cng.sys, so an image importing it binds here (record 0122,
 * section 5.1, step 1). */
extern const WKPB_ENTRY WkCngExports[];
extern const unsigned long WkCngExportCount;
#endif

/* XP's MmGetSystemRoutineAddress only searches the kernel and HAL.
 * SystemModuleInformation (0x0B) supplies NDIS's mapped image instead.
 * Layout: RTL_PROCESS_MODULES and RTL_PROCESS_MODULE_INFORMATION,
 * https://www.geoffchappell.com/studies/windows/km/ntoskrnl/inc/api/ntldr/rtl_process_module_information.htm
 */
enum { LoadModuleInformation = 11 };
typedef struct {
    PVOID Section, MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    CHAR FullPathName[256];
} LOAD_MODULE;
typedef struct {
    ULONG Count;
    LOAD_MODULE Modules[1];
} LOAD_MODULES;

NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG informationClass, PVOID buffer,
    ULONG length, PULONG returned);
#include "../kernel/wkmodquery.h"

#define LOAD_TAG 0x4c364e57UL

typedef NTSTATUS (NTAPI *VENDOR_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
#ifndef WKN6_CALL_ENTRY
#define WKN6_CALL_ENTRY(address, object, path) ((VENDOR_ENTRY)(address))(object, path)
#endif

static PUCHAR image;
static PDEVICE_OBJECT workDevice;
static PDRIVER_UNLOAD chainedUnload;
static int unloadReferenced;
static PDRIVER_OBJECT loaderObject;
static PDRIVER_DISPATCH savedDispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
static int haveSaved;   /* the system's own dispatch entries from before the vendor's entry, saved on every load */
#ifdef WKN6_XP_TABLE
static int nativeStopped;   /* the native withdrawal is complete: only a work item keeps the images */
#endif

/* The rig captures the debug console separately from DbgPrint. */
static void routeText(const char *text)
{
    if (!text) text = "(none)";
    while (*text) WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xe9, (UCHAR)*text++);
}

static void routeHex(const char *text, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int bit;

    routeText(text);
    for (bit = 28; bit >= 0; bit -= 4)
        WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xe9, (UCHAR)digits[(value >> bit) & 15]);
}

void WkN6SysDebugLine(const char *text)
{
    routeText(text);
}

#ifdef WKN6_TRACE
void WkN6SysTrace(const char *text)
{
    routeText(text);
}

void WkN6SysTraceValue(const char *label, ULONG value)
{
    routeHex(label, value);
}
#endif

static int loadModuleIs(const char *name, const char *expected)
{
    if (!name || !expected) return 0;
    while (*name && *expected) {
        char ch = *name++;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + ('a' - 'A'));
        if (ch != *expected++) return 0;
    }
    return *name == *expected;
}

typedef struct {
    const unsigned char *Base, *UsbdBase;
    ULONG Size, UsbdSize;
#ifndef WKN6_OWN_KMDF
    const unsigned char *WdfBase;
    ULONG WdfSize;
#endif
    int Queried, UsbdTold;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    const unsigned char *KernelBase, *HalBase;
    ULONG KernelSize, HalSize;
#endif
} NATIVE_NDIS;

#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
/* The running kernel and HAL are the modules that hold routines this image imports from them: the boot line
 * can load either under another file name (/KERNEL=, /HAL=), so the file names are the fallback only. */
#ifndef WKN6_KERNEL_PROBE
#define WKN6_KERNEL_PROBE ((const unsigned char *)IoCreateDevice)
#endif
#ifndef WKN6_HAL_PROBE
#define WKN6_HAL_PROBE ((const unsigned char *)KfRaiseIrql)
#endif
static void findNdis(NATIVE_NDIS *ndis);
/* The probes are the import table's addresses (the DDKs declare both routines dllimport); a module that holds
 * this image's own code is never taken, so an import thunk could not make the stub its own kernel.
 * A probe redirected into another module does not identify the exporter. */
static int moduleExportsProbe(const LOAD_MODULE *module, const char *name, const unsigned char *address)
{
    ULONG_PTR base = (ULONG_PTR)module->ImageBase, at = (ULONG_PTR)address, self = (ULONG_PTR)findNdis;
    if (!base || !at || !module->ImageSize) return 0;
    if (self >= base && self - base < module->ImageSize) return 0;
    return at >= base && at - base < module->ImageSize &&
        WkPbFindExportMapped(module->ImageBase, module->ImageSize, name) == address;
}
#endif

static void findNdis(NATIVE_NDIS *ndis)
{
    ULONG returned, i;
    const ULONG header = FIELD_OFFSET(LOAD_MODULES, Modules);
    LOAD_MODULES *list;
    NTSTATUS status;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    int kernelHeld = 0, halHeld = 0;
#endif
    ndis->Queried = 1;
    /* Sized with a buffer that holds the count: Windows 2000 gives no size to a query with none (issue 0009). */
    list = WkModQueryList(ZwQuerySystemInformation, header, LOAD_TAG, &returned, &status);
    if (!list) return;
    if (returned >= header && list->Count <= (returned - header) / sizeof(LOAD_MODULE)) {
        for (i = 0; i < list->Count; ++i) {
            const LOAD_MODULE *module = &list->Modules[i];
            unsigned offset = module->OffsetToFileName;
            if (offset <= sizeof(module->FullPathName) - sizeof("ndis.sys") &&
                module->FullPathName[offset + sizeof("ndis.sys") - 1] == 0 &&
                loadModuleIs(module->FullPathName + offset, "ndis.sys")) {
                /* The route already imports NDIS and holds it loaded. */
                ndis->Base = module->ImageBase;
                ndis->Size = module->ImageSize;
#ifndef WKN6_OWN_KMDF
            } else if (offset <= sizeof(module->FullPathName) - sizeof("wdfldr.sys") &&
                loadModuleIs(module->FullPathName + offset, "wdfldr.sys")) {
                ndis->WdfBase = module->ImageBase;
                ndis->WdfSize = module->ImageSize;
#endif
            } else if (!ndis->UsbdBase && offset <= sizeof(module->FullPathName) - sizeof("usbd.sys") &&
                loadModuleIs(module->FullPathName + offset, "usbd.sys")) {
                /* The first module of that name, in the list's order, as the system's own loader binds an
                 * import by name (record 0089, section 3b): not a later USBD.SYS loaded from another path. */
                ndis->UsbdBase = module->ImageBase;
                ndis->UsbdSize = module->ImageSize;
            }
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
            if (!kernelHeld && moduleExportsProbe(module, "IoCreateDevice", WKN6_KERNEL_PROBE)) {
                ndis->KernelBase = module->ImageBase;
                ndis->KernelSize = module->ImageSize;
                kernelHeld = 1;
            } else if (!halHeld && moduleExportsProbe(module, "KfRaiseIrql", WKN6_HAL_PROBE)) {
                ndis->HalBase = module->ImageBase;
                ndis->HalSize = module->ImageSize;
                halHeld = 1;
            }
            /* The file names, if no module holds the probes: Setup installs the chosen kernel as ntoskrnl.exe
             * or, for PAE (the XP SP2 and later default with no-execute), ntkrnlpa.exe, and the chosen HAL as
             * hal.dll; the multiprocessor file names are accepted too. */
            if (!kernelHeld && offset <= sizeof(module->FullPathName) - sizeof("ntoskrnl.exe") &&
                (loadModuleIs(module->FullPathName + offset, "ntoskrnl.exe") ||
                 loadModuleIs(module->FullPathName + offset, "ntkrnlpa.exe") ||
                 loadModuleIs(module->FullPathName + offset, "ntkrnlmp.exe") ||
                 loadModuleIs(module->FullPathName + offset, "ntkrpamp.exe"))) {
                ndis->KernelBase = module->ImageBase;
                ndis->KernelSize = module->ImageSize;
            }
            if (!halHeld && offset <= sizeof(module->FullPathName) - sizeof("hal.dll") &&
                loadModuleIs(module->FullPathName + offset, "hal.dll")) {
                ndis->HalBase = module->ImageBase;
                ndis->HalSize = module->ImageSize;
            }
#endif
        }
    }
    ExFreePool(list);
}

static PVOID resolveNdis(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    NATIVE_NDIS *ndis = context;
    (void)ordinal;
    if (!name || !loadModuleIs(module, "ndis.sys")) return NULL;
    if (!ndis->Queried) findNdis(ndis);
    return ndis->Base ? (PVOID)WkPbFindExportMapped(ndis->Base, ndis->Size, name) : NULL;
}

#ifdef WKN6_OWN_KMDF
typedef struct {
    int Tried;
    WK_WDFH_V1 Owner;
} OWN_WDF;

static PVOID resolveOwnWdf(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    OWN_WDF *wdf = context;
    PVOID address = NULL;
    NTSTATUS status;

    if (!name || ordinal || !loadModuleIs(module, "wdfldr.sys")) return NULL;
    /* DriverEntry binds at PASSIVE_LEVEL. The boot owner retains the loader. */
    if (!wdf->Tried) {
        int pair = WK_WDF_INVALID;
        wdf->Tried = 1;
        status = WkWdfChoosePair(&pair, &wdf->Owner);
        if (!NT_SUCCESS(status) || pair != WK_WDF_OWN || !wdf->Owner.ResolveWdfLdrExport) {
            wdf->Owner.ResolveWdfLdrExport = NULL;
            if (pair == WK_WDF_OFF)
                routeText("WKN6: own KMDF refused: boot route off\n");
            else if (NT_SUCCESS(status) && pair == WK_WDF_MICROSOFT)
                routeText("WKN6: own KMDF refused: Microsoft boot pair (configured or owner unavailable)\n");
            else {
                routeHex(pair == WK_WDF_INVALID ?
                    "WKN6: own KMDF refused: boot capture status=" :
                    "WKN6: own KMDF refused: owner election status=", (ULONG)status);
                routeText("\n");
            }
        }
    }
    if (!wdf->Owner.ResolveWdfLdrExport) return NULL;
    status = wdf->Owner.ResolveWdfLdrExport(name, &address);
    if (!NT_SUCCESS(status) || !address) {
        routeText("WKN6: own KMDF export refused: ");
        routeText(name);
        routeHex(" status=", (ULONG)status);
        routeText("\n");
        return NULL;
    }
#ifdef WKN6_TRACE
    return WkN6TraceOwnWdf(name, address);
#else
    return address;
#endif
}
#endif

/* WKN6.SYS's own routines for Windows 7's four usbd.sys names (wkn6usbd.c). */
PVOID WkN6UsbdOwn(const char *name);

/* usbd.sys names bind to the running system's own USBD.SYS, read from its mapped export table (record 0089,
 * section 3b): Windows 2000, XP and Server 2003, x86 and x64, carry it, and the hub driver a USB device sits
 * on imports it, so it is loaded before the device's driver starts and stays while the device does. Of the
 * names that USBD.SYS does not export, Windows 7's four (USBD_ValidateConfigurationDescriptor,
 * USBD_GetRegistryKeyValue, USBD_GetPdoRegistryParameter, USBD_QueryBusTime) are answered by WKN6.SYS's own
 * routines, as Windows 7's usbd.sys answers them; any other name, an ordinal, or a USBD.SYS not loaded is left
 * unresolved and the image refused. */
static PVOID resolveUsbd(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    NATIVE_NDIS *ndis = context;
    PVOID routine;
    (void)ordinal;
    if (!loadModuleIs(module, "usbd.sys")) return NULL;
    if (!ndis->Queried) findNdis(ndis);
    if (!ndis->UsbdBase) {
        if (!ndis->UsbdTold) routeText("WKN6: usbd.sys is not loaded\n");
        ndis->UsbdTold = 1;
        return NULL;
    }
    if (!name) return NULL;
    routine = (PVOID)WkPbFindExportMapped(ndis->UsbdBase, ndis->UsbdSize, name);
    return routine ? routine : WkN6UsbdOwn(name);
}

#ifdef WKN6_XP_TABLE
/* The running kernel and HAL, as the lookup above found them, for the WDM 6.00 name table (wkn6xp2.c):
 * on 2000 it asks them for the names it builds on and for the data cells it hands out; on XP for a name
 * the guard does not let it ask MmGetSystemRoutineAddress (one the 2000 catalogs lack, such as DbgPrintEx),
 * read from the export table itself, which cannot fault. Both images stay loaded while the service runs. */
static const unsigned char *tableKernel, *tableHal;
static ULONG tableKernelSize, tableHalSize;

PVOID WkN6NativeKernelName(const char *name)
{
    PVOID address = NULL;
    if (!name) return NULL;
    if (tableKernel) address = (PVOID)WkPbFindExportMapped(tableKernel, tableKernelSize, name);
    if (!address && tableHal) address = (PVOID)WkPbFindExportMapped(tableHal, tableHalSize, name);
    return address;
}
#endif

#ifdef WKN6_XP_TABLE
static int sameText(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
#endif

static PVOID resolveKernel(PVOID context, const char *module, const char *name, unsigned ordinal)
{
#ifdef WKN6_NDIS50
    NATIVE_NDIS *ndis = context;
    const unsigned char *base;
    ULONG size;
    PVOID address;
    int hal = loadModuleIs(module, "hal.dll");
    (void)ordinal;
    if (!name || (!hal && !loadModuleIs(module, "ntoskrnl.exe"))) return NULL;
    if (!ndis->Queried) findNdis(ndis);
#ifdef WKN6_XP_TABLE
    tableKernel = ndis->KernelBase;
    tableKernelSize = ndis->KernelSize;
    tableHal = ndis->HalBase;
    tableHalSize = ndis->HalSize;
    /* The table keeps one work-item layout and handles the XP-only WMI
     * callback registration flag before consulting the native exports. */
    if (sameText(name, "MmGetSystemRoutineAddress")) return WkN6TableReady() ? (PVOID)WkN6TableGetRoutine : NULL;
    address = WkN6TableOverride(name);
    if (address) return address;
#endif
    base = hal ? ndis->HalBase : ndis->KernelBase;
    size = hal ? ndis->HalSize : ndis->KernelSize;
    address = base ? (PVOID)WkPbFindExportMapped(base, size, name) : NULL;
#ifdef WKN6_KERNEL_LOOKUP
    /* Define WKN6_KERNEL_LOOKUP(module, name) to consult a WDM name table
     * after the named native module misses. */
    if (!address) address = WKN6_KERNEL_LOOKUP(module, name);
#endif
    return address;
#else
    ANSI_STRING ansi;
    UNICODE_STRING wide;
    PVOID address;
    (void)context; (void)ordinal;
    /* MmGetSystemRoutineAddress searches the kernel and the HAL whatever module is named: an import of
     * another module (a WDF name the table missed, a usbd.sys name the system's USBD.SYS lacks, a Vista NDIS
     * contract the selected resolver rejected) must reach recordUnresolved, not bind to a kernel name. */
    if (!name || (!loadModuleIs(module, "ntoskrnl.exe") && !loadModuleIs(module, "hal.dll"))) return NULL;
#ifdef WKN6_XP_TABLE
    /* One resolver for the kernel and the HAL: the module is checked above, and the table (wkn6xp2.c)
     * applies the system's own guard (WkW120MayAsk) before it asks MmGetSystemRoutineAddress, which can
     * fault on a name an older XP service pack or Server 2003 RTM does not hold. */
    (void)ansi; (void)wide; (void)address;
    if (context) {
        NATIVE_NDIS *ndis = context;
        if (!ndis->Queried) findNdis(ndis);
        tableKernel = ndis->KernelBase;
        tableKernelSize = ndis->KernelSize;
        tableHal = ndis->HalBase;
        tableHalSize = ndis->HalSize;
    }
    /* The image's own run-time lookup is the table's too, so a name it asks for at run time comes from the same
     * family as the one it was bound to (a native IoAllocateWorkItem next to the table's IoQueueWorkItemEx would
     * mix two layouts). */
    if (sameText(name, "MmGetSystemRoutineAddress")) return WkN6TableReady() ? (PVOID)WkN6TableGetRoutine : NULL;
    return WKN6_KERNEL_LOOKUP(module, name);
#else
    RtlInitAnsiString(&ansi, name);
    if (!NT_SUCCESS(RtlAnsiStringToUnicodeString(&wide, &ansi, TRUE))) return NULL;
    address = MmGetSystemRoutineAddress(&wide);
    RtlFreeUnicodeString(&wide);
#ifdef WKN6_W600
    /* A native export wins; the supplement answers only a kernel name the system lacks. */
    if (!address && loadModuleIs(module, "ntoskrnl.exe")) address = WkN6W600Lookup(name);
#endif
    return address;
#endif
#endif
}

typedef struct {
    ULONG Count;
    WKPB_RESULT First;
} BIND_MISSES;

static void copyImportName(char *dest, SIZE_T size, const char *name)
{
    SIZE_T i = 0;

    if (name) {
        for (; i + 1 < size && name[i]; ++i) dest[i] = name[i];
    }
    dest[i] = 0;
}

static void unresolvedImport(void)
{
}

static PVOID recordUnresolved(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    BIND_MISSES *misses = context;
    char moduleText[64], nameText[128];

    /* The binder's strings live in the image being bound, which its own
     * thunk writes can overlap: print only bounded copies. */
    copyImportName(moduleText, sizeof(moduleText), module);
    copyImportName(nameText, sizeof(nameText), name ? name : "(none)");
    if (!misses->Count) {
        copyImportName(misses->First.Module, sizeof(misses->First.Module), module);
        copyImportName(misses->First.Name, sizeof(misses->First.Name), name);
        misses->First.Ordinal = ordinal;
    }
    if (misses->Count != 0xFFFFFFFFUL) ++misses->Count;
    DbgPrint("WKN6: unresolved module=%s name=%s ordinal=%08x\n", moduleText, nameText, ordinal);
    routeText("WKN6: unresolved module=");
    routeText(moduleText);
    routeText(" name=");
    routeText(nameText);
    routeHex(" ordinal=", ordinal);
    routeText("\n");

    /* Let the binder visit the remaining imports. DriverEntry refuses
     * the image before it can use any placeholder address. */
    return (PVOID)unresolvedImport;
}

static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size)
{
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    const KEY_VALUE_PARTIAL_INFORMATION *v = (const KEY_VALUE_PARTIAL_INFORMATION *)value;
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    const WCHAR *setting;
    ULONG returned, i, n;
    WCHAR filename[sizeof(prefix) / sizeof(WCHAR) + 256];
    FILE_STANDARD_INFORMATION info;

    if (!path || !path->Buffer || !path->Length) return STATUS_DRIVER_UNABLE_TO_LOAD;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&service, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"WkNdis6Image");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned > sizeof(value) || returned < header || v->Type != REG_SZ ||
        v->DataLength < 2 * sizeof(WCHAR) || v->DataLength > 512 ||
        v->DataLength % sizeof(WCHAR) || v->DataLength > returned - header) goto done;
    setting = (const WCHAR *)v->Data;
    n = v->DataLength / sizeof(WCHAR);
    if (setting[n - 1] != 0) goto done;
    for (i = 0; i < n - 1; ++i) {
        WCHAR ch = setting[i];
        if (!ch || ch == '\\' || ch == '/' || ch == ':' ||
            (ch == '.' && (!i || setting[i - 1] == '.'))) goto done;
    }
    RtlCopyMemory(filename, prefix, sizeof(prefix) - sizeof(WCHAR));
    RtlCopyMemory(filename + sizeof(prefix) / sizeof(WCHAR) - 1, setting, v->DataLength);
    RtlInitUnicodeString(&name, filename);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) goto done;
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) goto done;
    if (info.EndOfFile.QuadPart <= 0 || info.EndOfFile.QuadPart > (LONGLONG)0xFFFFFFFFUL) {
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        goto done;
    }
    *size = (ULONG)info.EndOfFile.QuadPart;
    *file = ExAllocatePoolWithTag(PagedPool, *size, LOAD_TAG);
    if (!*file) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
done:
    if (handle) ZwClose(handle);
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    return status;
}

#ifdef WKN6_USE_CARRIER
/* The carrier of record 0121, section 3, through the life cycle shared with the x64 adopted-driver
 * stubs (record 0127, section 4.1). Its file, its volatile service key and its driver object are
 * named from the route's own service. */
#define WKCAR_PREFIX "WKN6: "
#define WKCAR_TEXT(text) routeText(text)
#define WKCAR_HEX(text, value) routeHex((text), (value))
#define WKCAR_TAG LOAD_TAG
#define WKCAR_REFERENCE_DRIVER(name, object) WKN6_REFERENCE_DRIVER((name), (object))
#define WKCAR_LOOKUP_FUNCTION(pc, base) WKN6_LOOKUP_FUNCTION((pc), (base))
#include "../kernel/wkcarload.h"
#include "../kernel/wkcarload.c"
static WK_CARRIER routeCarrier;
#define carrierBase (routeCarrier.Base)
#define carrierPlan (routeCarrier.Plan)
#endif

static void releaseImage(void)
{
#ifdef WKN6_USE_CARRIER
    if (carrierBase) {
        image = NULL;
        WkCarUnload(&routeCarrier);
        return;
    }
#endif
    if (image) {
        ExFreePool(image);
        image = NULL;
    }
}

static NTSTATUS NTAPI keptAddDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT physical);

static int stopLoader(int failedEntry)
{
#ifndef WKN6_XP_TABLE
    (void)failedEntry;
#endif
    /* Stop is also the final withdrawal check. Both objects must stay
     * live while the native provider can still reach the vendor image. */
    if (!WkN6SysStop()) {
        DbgPrint("WKN6: native withdrawal pending\n");
        routeText("WKN6: native withdrawal pending\n");
        return 0;
    }
    if (haveSaved) {
        /* The native withdrawal gave the vendor's entries back (wkn6sys.c, sysCompleteWithdraw): they point into the
         * image, which is freed now or, with a work item pending, kept until a later unload or the restart, so the
         * system's own go in first, and no device is added meanwhile, whether the vendor's entry failed or not. */
        unsigned at;
        for (at = 0; at <= IRP_MJ_MAXIMUM_FUNCTION; ++at) loaderObject->MajorFunction[at] = savedDispatch[at];
        loaderObject->DriverExtension->AddDevice = keptAddDevice;
    }
#ifdef WKN6_XP_TABLE
    nativeStopped = 1;
    /* The vendor image is halted and the native NDIS is done with it. A work item it queued through the
     * table's work-item family keeps both images while it is queued or running: with one pending the images
     * stay, as for a native withdrawal pending (the driver stays referenced until the system restarts). */
    if (!WkN6TableRetire((BOOLEAN)(failedEntry != 0))) {
        DbgPrint("WKN6: work item pending\n");
        routeText("WKN6: work item pending\n");
        return 0;
    }
#endif
    WkN6SysSetRetiredEntries(NULL, NULL);   /* the route list is empty: no withdrawal is left to use them */
    releaseImage();
#ifdef WKN6_W600
    WkN6W600Release();
#endif
    IoDeleteDevice(workDevice);
    workDevice = NULL;
#ifdef WKN6_XP_TABLE
    WkN6TableDetach();
#endif
    return 1;
}

/* After a failed vendor entry kept loaded, no device may be added: the vendor's state is gone. */
static NTSTATUS NTAPI keptAddDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT physical)
{
    (void)object;
    (void)physical;
    return STATUS_UNSUCCESSFUL;
}

static VOID NTAPI unload(PDRIVER_OBJECT object)
{
    PDRIVER_UNLOAD next = chainedUnload;
    chainedUnload = NULL;
    if (next) next(object);
    if (stopLoader(0)) {
        object->DriverUnload = NULL;
        if (unloadReferenced) {
            unloadReferenced = 0;
            ObDereferenceObject(object);
        }
        return;
    }
    /* Windows unmaps the image once its driver object has no references, whatever this
     * routine reports. The native NDIS still holds pointers into it, so one reference is
     * kept for good (once): the image stays mapped until the system restarts. */
    if (!unloadReferenced) {
        unloadReferenced = 1;
        ObReferenceObject(object);
    }
    object->DriverUnload = unload;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    PUCHAR file = NULL;
    ULONG fileSize = 0, imageSize;
    NTSTATUS status;
    const char **names = NULL;
    unsigned count, i;
    int bound;
    WKPB_RESULT result;
    BIND_MISSES misses = { 0 };
    NATIVE_NDIS ndis = { 0 };
#ifdef WKN6_OWN_KMDF
    OWN_WDF wdf = { 0 };
#endif
    WKPB_RESOLVER native, resolvers[6];
    unsigned resolverCount;
    PDRIVER_DISPATCH originalDispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_ADD_DEVICE originalAdd = object->DriverExtension->AddDevice;
    PDRIVER_UNLOAD originalUnload = object->DriverUnload;
#ifdef WKN6_USE_CARRIER
    PUCHAR scratch = NULL;
    int copiedIn = 0;
#endif

    {
        PUCHAR zero = (PUCHAR)&result;
        ULONG at;
        for (at = 0; at < sizeof(result); ++at) zero[at] = 0;
    }
    routeText("WKN6: entry\n");
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) originalDispatch[i] = savedDispatch[i] = object->MajorFunction[i];
    haveSaved = 1;
    loaderObject = object;
    status = IoCreateDevice(object, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &workDevice);
    if (!NT_SUCCESS(status)) return status;
    status = (NTSTATUS)WkN6SysStart(workDevice);
    if (!NT_SUCCESS(status)) {
        /* Nothing of the route exists yet, its lock included (wkn6sys.c, WkN6SysStart): the work device is all
         * there is to undo, and the stop, which takes that lock, is not run. */
        IoDeleteDevice(workDevice);
        workDevice = NULL;
        return status;
    }
    WkN6SysSetRetiredEntries(savedDispatch, keptAddDevice);
    workDevice->Flags &= ~DO_DEVICE_INITIALIZING;
    WkN6SysReadSetup();
    status = readImage(path, &file, &fileSize);
    routeHex("WKN6: image read status=", (ULONG)status);
    routeText("\n");
    if (!NT_SUCCESS(status)) goto failed;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    /* 0 also for an image of the other PE format than the build's (WK_PE64). */
    imageSize = WkPbImageSize(file, fileSize);
    if (!imageSize) goto failed;
    if (WkPbImportNames(file, fileSize, "ndis.sys", NULL, 0, &count) != WKPB_OK) goto failed;
    if (count) {
        SIZE_T bytes = (SIZE_T)count * sizeof(*names);
        if (bytes / sizeof(*names) != count) goto failed;
        names = ExAllocatePoolWithTag(PagedPool, bytes, LOAD_TAG);
        if (!names) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
        if (WkPbImportNames(file, fileSize, "ndis.sys", names, count, &count) != WKPB_OK) goto failed;
    }
    native.Module = NULL;
    native.Table = NULL;
    native.Count = 0;
    native.Callback = resolveNdis;
    native.Context = &ndis;
    if (!WkN6SysSelectResolver(names, count, &native, &resolvers[0])) resolvers[0] = native;
#ifdef WKN6_OWN_KMDF
    resolvers[1].Module = NULL;
    resolvers[1].Table = NULL;
    resolvers[1].Count = 0;
    resolvers[1].Callback = resolveOwnWdf;
    resolvers[1].Context = &wdf;
#else
    resolvers[1].Module = "wdfldr.sys";
    resolvers[1].Table = WkN6SystemWdf;
    resolvers[1].Count = WkN6SystemWdfCount;
    resolvers[1].Callback = NULL;
    resolvers[1].Context = NULL;
#endif
    resolverCount = 2;
    /* The system's own USBD.SYS for usbd.sys, ahead of the kernel and HAL callback (record 0089, section 3b). */
    resolvers[resolverCount].Module = NULL;
    resolvers[resolverCount].Table = NULL;
    resolvers[resolverCount].Count = 0;
    resolvers[resolverCount].Callback = resolveUsbd;
    resolvers[resolverCount].Context = &ndis;
    ++resolverCount;
    resolvers[resolverCount].Module = NULL;
    resolvers[resolverCount].Table = NULL;
    resolvers[resolverCount].Count = 0;
    resolvers[resolverCount].Callback = resolveKernel;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    resolvers[resolverCount].Context = &ndis;
#else
    resolvers[resolverCount].Context = NULL;
#endif
    ++resolverCount;
#if defined(WKN6_XP_TABLE) || defined(WKN6_CNG)
    /* Route C's Native Wi-Fi build supplies only the named CNG exports (record 0122). */
    resolvers[resolverCount].Module = "cng.sys";
    resolvers[resolverCount].Table = WkCngExports;
    resolvers[resolverCount].Count = WkCngExportCount;
    resolvers[resolverCount].Callback = NULL;
    resolvers[resolverCount].Context = NULL;
    ++resolverCount;
#endif
    resolvers[resolverCount].Module = NULL;
    resolvers[resolverCount].Table = NULL;
    resolvers[resolverCount].Count = 0;
    resolvers[resolverCount].Callback = recordUnresolved;
    resolvers[resolverCount].Context = &misses;
    ++resolverCount;

#ifdef WKN6_USE_CARRIER
    /* The image is bound in pool, relocated to the carrier's base, and then
     * copied into the carrier (record 0121, section 3, steps 1 to 5). */
    status = WkCarLoad(&routeCarrier, path, file, fileSize, 0, 0, 1);
    if (!NT_SUCCESS(status)) goto failed;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (imageSize != carrierPlan.VendorImageSize) goto failed;
    scratch = ExAllocatePoolWithTag(PagedPool, imageSize, LOAD_TAG);
    if (!scratch) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    bound = WkPbBindEx(file, fileSize, scratch, imageSize, (WKPB_ADDR)(ULONG_PTR)carrierBase, resolvers, resolverCount,
        WKPB_SYSTEM_UNWIND, &result);   /* the unwind table is checked on the carrier, after the copy */
#else
    image = ExAllocatePoolWithTag(NonPagedPool, imageSize, LOAD_TAG);
    if (!image) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
#ifdef WKN6_XP_TABLE
    WkN6TableAttach(object);
#endif
    bound = WkPbBind(file, fileSize, image, imageSize, (WKPB_ADDR)(ULONG_PTR)image, resolvers, resolverCount, &result);
#endif
    if (misses.Count || bound != WKPB_OK || !result.EntryRva || result.EntryRva >= imageSize) {
        const WKPB_RESULT *failure = misses.Count ? &misses.First : &result;
        if (misses.Count) bound = WKPB_UNRESOLVED;
        DbgPrint("WKN6: bind refused module=%s name=%s ordinal=%u status=%d\n",
            failure->Module, failure->Name, failure->Ordinal, bound);
        routeText("WKN6: bind refused module=");
        routeText(failure->Module);
        routeText(" name=");
        routeText(failure->Name);
        routeHex(" ordinal=", failure->Ordinal);
        routeHex(" status=", (ULONG)bound);
        routeText("\n");
        if (misses.Count) {
            DbgPrint("WKN6: unresolved total=%08lx\n", (unsigned long)misses.Count);
            routeHex("WKN6: unresolved total=", misses.Count);
            routeText("\n");
        }
        goto failed;
    }
    if (names) { ExFreePool((PVOID)names); names = NULL; }
#ifdef WKN6_USE_CARRIER
    /* Read where the system reads it: the carrier's own headers, with the bound bytes before the
     * copy (a refused table never reaches the table the system registered), then the bytes copied in. */
    bound = WkN6CarrierCheckCode(carrierBase, carrierPlan.ImageSize, scratch, &carrierPlan, result.EntryRva);
    if (bound == WKN6C_OK) {
        RtlCopyMemory(carrierBase + carrierPlan.CopyStart, scratch + carrierPlan.CopyStart,
            imageSize - carrierPlan.CopyStart);
        bound = WkN6CarrierCheckCode(carrierBase, carrierPlan.ImageSize, carrierBase, &carrierPlan, result.EntryRva);
        copiedIn = 1;
    }
    ExFreePool(scratch);
    scratch = NULL;
    image = carrierBase;
    if (bound != WKN6C_OK) {
        DbgPrint("WKN6: carrier code check refused status=%d\n", bound);
        routeHex("WKN6: carrier code check refused status=", (ULONG)bound);
        routeText("\n");
        goto failed;
    }
    if (!WkCarUnwindFound(&routeCarrier)) goto failed;
    copiedIn = 0;           /* from here the vendor's code may run: its table stays */
#endif
#ifndef WKN6_OWN_KMDF
    if (!ndis.Queried &&
        WkPbImportNames(file, fileSize, "wdfldr.sys", NULL, 0, &count) == WKPB_OK && count)
        findNdis(&ndis);
    WkN6SetSystemWdfImage(ndis.WdfBase, ndis.WdfSize);
#endif
    ExFreePool(file);
    file = NULL;
    WkN6SysReadSetup();
    status = WKN6_CALL_ENTRY(image + result.EntryRva, object, path);
    routeHex("WKN6: image DriverEntry status=", (ULONG)status);
    routeText("\n");
    WkN6SysDriverEntryComplete(object, status);
    if (!NT_SUCCESS(status)) goto failed;
    chainedUnload = object->DriverUnload;
    object->DriverUnload = unload;
    return status;

failed:
#ifdef WKN6_USE_CARRIER
    if (scratch) ExFreePool(scratch);
    /* A table copied in and then refused, or not answered, is cleared before anything else: an
     * empty table is what the system registered at the load, whether or not the unload succeeds. */
    if (copiedIn && carrierBase && carrierPlan.ExceptionSize)
        RtlZeroMemory(carrierBase + carrierPlan.ExceptionRva, carrierPlan.ExceptionSize);
#endif
    if (names) ExFreePool((PVOID)names);
    if (file) ExFreePool(file);
    if (stopLoader(1)) {
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = originalDispatch[i];
        object->DriverExtension->AddDevice = originalAdd;
        object->DriverUnload = originalUnload;
        return status;
    }
    /* The native NDIS still holds pointers into this image and the vendor's, and Windows unmaps a
     * driver whose DriverEntry fails. The failure is therefore not reported: the driver stays
     * loaded, with no vendor unload to call (its entry failed), and the unload routine retries
     * the withdrawal. */
#ifdef WKN6_XP_TABLE
    /* Kept for a work item the entry queued, with the native side already withdrawn: the vendor's dispatch entries
     * go back to the system's now, so that nothing points into the vendor image when a later unload frees it. */
    if (nativeStopped)
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = originalDispatch[i];
#endif
    DbgPrint("WKN6: failed entry kept loaded until the native withdrawal completes\n");
    routeText("WKN6: failed entry kept loaded until the native withdrawal completes\n");
    chainedUnload = NULL;
    object->DriverExtension->AddDevice = keptAddDevice;
    object->DriverUnload = unload;
    return STATUS_SUCCESS;
}
