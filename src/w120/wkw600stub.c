/* Native WDM 6.00 adoption on XP, Server 2003 and Vista (record 0088).
 * WKS600L uses the kernel and HAL. WKS600U also imports USBD.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKS600_TEST
#include "../qa/wks600stub_host.h"
#else
#include <ntddk.h>
#endif
#include "../include/wkvercap.h"
#include "../include/wkvercap_registry.h"
#include "wkstubreg.h"
#include "../kernel/pebind.h"
#include "../kernel/wdmrtl.h"
#include "../kernel/wdxpdata.h"
#include "../kernel/wdxpversion.h"
#include "../kernel/wkw120ask.h"
#ifndef WKS600_TEST
#include "wkwdfmod.h"
#endif
#ifdef WK_PE64
/* XP x64 and Server 2003 x64: an adopted image with a version 2 unwind record runs inside a carrier
 * the system loads, with a translated version 1 table, so that the system's function table covers it;
 * every other image stays in pool (design record 0127, section 4.1). Vista x64 keeps the pool: a carrier written at run
 * time is unsigned and refused there. */
#define WKS600_CARRIER 1
#include "../kernel/wkunwv1.h"
#include "../kernel/wkcarload.h"
#endif

#define WKS600_TAG 0x30366b77UL

#ifdef WKS600_TRACE
/* A test build says what it does on QEMU's debug console (port 0xE9), as the probes
 * do, so that a refusal can be read where no kernel debugger is attached. The
 * release images are built without it. */
#include "../kernel/wkcc.h"
static VOID traceText(const char *text)
{
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
}

static VOID traceValue(const char *label, ULONG_PTR value)
{
    char digits[2 * sizeof(ULONG_PTR) + 1];
    unsigned n = 0;
    ULONG_PTR rest = value;
    do { digits[n++] = "0123456789abcdef"[rest & 15]; rest >>= 4; } while (rest);
    traceText(label);
    traceText("0x");
    while (n) WkCcOutByte(0xe9, (UCHAR)digits[--n]);
    WkCcOutByte(0xe9, '\n');
}
#else
#define traceText(text) ((VOID)0)
#define traceValue(label, value) ((VOID)0)
#endif

#ifndef WKS600_TEST
/* Windows XP and later export it; the 2000 DDK does not declare it. */
NTKERNELAPI VOID NTAPI ExFreePoolWithTag(PVOID address, ULONG tag);
#endif

#ifdef WKS600_CARRIER
/* The carrier's console lines: port 0xE9 in a test build, none in the release (its DbgPrint lines
 * stay). */
#ifdef WKS600_TEST
VOID Wks600TestText(const char *text);
NTSTATUS Wks600TestReferenceDriver(PUNICODE_STRING name, PDRIVER_OBJECT *object);
PVOID Wks600TestLookupFunction(ULONG64 pc, PULONG64 base);
#define carText(text) Wks600TestText(text)
/* The WDK's ExFreePool is ExFreePoolWithTag with no tag. */
#define ExFreePool(p) ExFreePoolWithTag((p), 0)
#define WKCAR_REFERENCE_DRIVER(name, object) Wks600TestReferenceDriver((name), (object))
#define WKCAR_LOOKUP_FUNCTION(pc, base) Wks600TestLookupFunction((pc), (base))
#else
#define carText(text) traceText(text)
#endif

static VOID carHex(const char *text, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    char out[9];
    int i;
    for (i = 0; i < 8; ++i) out[i] = digits[(value >> (28 - 4 * i)) & 15];
    out[8] = 0;
    carText(text);
    carText(out);
    (void)text;
    (void)out;
}

#define WKCAR_PREFIX "WKS600: "
#define WKCAR_TEXT(text) carText(text)
#define WKCAR_HEX(text, value) carHex((text), (value))
#define WKCAR_TAG WKS600_TAG
#include "../kernel/wkcarload.c"
#endif

typedef NTSTATUS (NTAPI *WK600_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
typedef VOID (NTAPI *WK600_UNLOAD)(PDRIVER_OBJECT);

/* The 6.00 tables of kernel/wdm600.c, built with src/w120/wk600nt.c. */
extern const WK_RTL_EXPORT Wk600Exports[], Wk600VersionExports[];
VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name));
/* The NT backend's forms for names a native kernel exports but whose portable
 * wrapper assumes one processor or a 9x object layout (wk600nt.c). */
PVOID Wk600NtLookupSupplement(const char *name);
PVOID Wk600LookupWorkItemOverride(const char *name);
BOOLEAN Wk600NtReady(VOID);
PVOID Wk600NativeData(const char *name, int (*same)(const char *, const char *));
/* The portable work items' lock and the image holds (kernel/wdm600.h). */
ULONG Wk600WorkLock(VOID);
VOID Wk600WorkUnlock(ULONG token);
/* The release answers the driver object whose reference the hold took; the
 * worker entry (wk600nt.c) drops it after the stub's last instruction. */
VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry);
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID);

#ifdef WKS600_USBD
extern const WKPB_ENTRY Wk600SystemUsbd[];
extern const unsigned long Wk600SystemUsbdCount;
#endif

#ifdef WKS600_TEST
NTSTATUS NTAPI Wk600TestEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);
#endif

static UCHAR Wk600ExtensionId;
/* The 6.00 images, from before their binding through a failed DriverEntry or
 * their unload and the last of their queued work items: the backend's lookup
 * cache (thread references) is let go with the last. The system maps the
 * stub's file once, so the count is shared by every service. The guard
 * serializes the count with the cache's setup and teardown. */
static LONG Wk600BackendGuard;
static ULONG Wk600BackendUsers;
typedef struct WK600_STATE {
    PUCHAR Image;
    WK600_UNLOAD Unload;
    /* A 6.00 image is listed, under Wk600WorkLock, while portable work items
     * may hold it: Holds counts those queued or running whose routine lies in
     * it, and the last frees it once Unloading is set. */
    struct WK600_STATE *Next;
    PDRIVER_OBJECT Driver;          /* referenced by each hold: the state is its extension */
    ULONG Size;
    LONG Holds;
    BOOLEAN Listed, Unloading, Backend;
    WK_STUB_REGISTRY Registry;
#ifdef WKS600_CARRIER
    BOOLEAN InCarrier;              /* Image is the carrier's: unloaded, never freed */
    WK_CARRIER Carrier;
    PUCHAR Headers;                 /* the image's own headers: the carrier's are at Image */
    ULONG HeaderSize;
#endif
} WK600_STATE;
static WK600_STATE *Wk600Images;

static VOID copyBytes(PVOID dest, const VOID *source, ULONG bytes)
{
    PUCHAR d = dest;
    const UCHAR *s = source;
    while (bytes--) *d++ = *s++;
}

static int sameName(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static unsigned lowerAscii(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int sameModule(const char *a, const char *b)
{
    unsigned x, y;
    do {
        x = lowerAscii((unsigned char)*a++);
        y = lowerAscii((unsigned char)*b++);
        if (x != y) return 0;
    } while (x);
    return 1;
}

static unsigned readLevel(VOID)
{
    ULONG type, bytes, value;
    unsigned notes;
    int found = WkVerCapReadApproximate(&type, &bytes, &value);
    unsigned level = WkVerCapOptInLevel(found, type, bytes, value, &notes);

    if (notes) DbgPrint("WKS600: WdmApproximate not understood, ignored\n");
    return level == 0x600 ? 0x600 : 0x120;
}

/* The service may name one file under System32\Drivers (record 0039). */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size,
                          PWSTR savedName, PULONG savedBytes)
{
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    UNICODE_STRING name;
    FILE_STANDARD_INFORMATION info;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + WK_STUB_NAME_BYTES + sizeof(ULONG) - 1) /
                sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
    WCHAR filename[300];
    NTSTATUS status;

    if (!path || !path->Buffer || !path->Length) return STATUS_DRIVER_UNABLE_TO_LOAD;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&service, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"WkW120Image");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation,
                             value, sizeof(value), &returned);
    if (!NT_SUCCESS(status)) goto done;

    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) ||
        returned > sizeof(value) || v->Type != REG_SZ ||
        v->DataLength < 4 || v->DataLength > WK_STUB_NAME_BYTES || (v->DataLength & 1) ||
        v->DataLength > returned - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data))
        goto done;
    n = v->DataLength / sizeof(WCHAR);
    if (((PWSTR)v->Data)[n - 1] != 0) goto done;
    for (i = 0; i < n - 1; ++i) {
        WCHAR c = ((PWSTR)v->Data)[i];
        if (!c || c == '\\' || c == '/' || c == ':' ||
            (c == '.' && (!i || ((PWSTR)v->Data)[i - 1] == '.')))
            goto done;
    }

    *savedBytes = v->DataLength;
    copyBytes(savedName, v->Data, *savedBytes);
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copyBytes(filename, prefix, i * sizeof(WCHAR));
    copyBytes(filename + i, v->Data, v->DataLength);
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
    *file = ExAllocatePoolWithTag(NonPagedPool, *size, WKS600_TAG);
    if (!*file) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto done;
    }
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
done:
    if (handle) ZwClose(handle);
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    return status;
}

/* The backend passes ANSI names. The system searches the kernel and HAL
 * together, so both import modules use the same lookup gate. */
static PVOID NTAPI systemAddress(const char *name)
{
    WCHAR wide[128];
    UNICODE_STRING u;
    unsigned i;

    for (i = 0; name[i]; ++i) {
        if (i == 127) return NULL;
        wide[i] = (WCHAR)(unsigned char)name[i];
    }
    if (!WkW120MayAsk(name, i, 1)) return NULL;
    wide[i] = 0;
    u.Buffer = wide;
    u.Length = (USHORT)(i * sizeof(WCHAR));
    u.MaximumLength = (USHORT)(u.Length + sizeof(WCHAR));
    return MmGetSystemRoutineAddress(&u);
}

static PVOID tableAddress(const WK_RTL_EXPORT *entry, const char *name)
{
    for (; entry->Name; ++entry)
        if (sameName(entry->Name, name)) return entry->Address;
    return NULL;
}

static BOOLEAN NTAPI ioIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    return (BOOLEAN)WkXpWdmVersionAvailable(0x600, major, minor);
}

static PVOID versionAddress600(const char *name)
{
    PVOID address;

    if (sameName(name, "IoIsWdmVersionAvailable")) return (PVOID)ioIsWdmVersionAvailable;
    address = tableAddress(Wk600VersionExports, name);
    if (!address && (sameName(name, "RtlIsNtDdiVersionAvailable") ||
                     sameName(name, "RtlIsServicePackVersionInstalled")))
        address = tableAddress(Wk600Exports, name);
    return address;
}

static int workItemName(const char *name)
{
    return sameName(name, "IoAllocateWorkItem") || sameName(name, "IoQueueWorkItem") ||
        sameName(name, "IoFreeWorkItem") ||
        sameName(name, "IoSizeofWorkItem") || sameName(name, "IoInitializeWorkItem") ||
        sameName(name, "IoUninitializeWorkItem") || sameName(name, "IoQueueWorkItemEx") ||
        sameName(name, "IoTryQueueWorkItem");
}

#ifndef WKS600_TEST
typedef struct {
    unsigned Level;
    WK_WDF_BIND Wdf;
} WK600_BIND;
#endif

static PVOID kernelAddress(PVOID context, const char *module, const char *name, unsigned ordinal);

/* The level-only probe asks for optional version routines at run time. The
 * work-item family gets the answer of a static import, so that an item has
 * one layout whichever way the adopted driver found its routines. */
static PVOID NTAPI Wk600GetRoutine600(PUNICODE_STRING query)
{
    char name[40];
    unsigned i, count;
    PVOID address;
#ifdef WKS600_TEST
    unsigned level = 0x600;
#else
    WK600_BIND level;

    level.Level = 0x600;
    level.Wdf.IsKmdf = level.Wdf.IsLoader = 0;
#endif

    if (!query || !query->Buffer || query->Length % sizeof(WCHAR)) return NULL;
    count = query->Length / sizeof(WCHAR);
    if (count < sizeof(name)) {
        for (i = 0; i < count; ++i) {
            WCHAR ch = query->Buffer[i];
            if (!ch || ch > 0x7f) return NULL;
            name[i] = (char)ch;
        }
        name[count] = 0;
        address = versionAddress600(name);
        if (address) return address;
        address = Wk600LookupWorkItemOverride(name);
        if (address) return address;
        if (workItemName(name)) return kernelAddress(&level, "ntoskrnl.exe", name, 0);
    }
    return WkW120MayAsk(query->Buffer, count, sizeof(WCHAR)) ? MmGetSystemRoutineAddress(query) : NULL;
}

static PVOID missingAddress(const char *name)
{
    PVOID address = Wk600NtLookupSupplement(name);
    if (!address) address = tableAddress(Wk600Exports, name);
#ifndef WKS600_TEST
    if (!address && sameName(name, "DbgPrintEx")) {
        /* The 2000 lookup guard does not list DbgPrintEx, which XP, Server
         * 2003 and Vista export (their catalogs) with the debug filter of
         * the system; this image imports ExFreePoolWithTag, so it never runs
         * on 2000, where the name is absent. The system's routine first. */
        static const WCHAR text[] = L"DbgPrintEx";
        UNICODE_STRING u;
        u.Buffer = (PWSTR)text;
        u.Length = sizeof(text) - sizeof(WCHAR);
        u.MaximumLength = sizeof(text);
        address = MmGetSystemRoutineAddress(&u);
        if (!address) address = (PVOID)WkWdfDbgPrintEx;
    }
#endif
    return address;
}

#ifndef WKS600_TEST
/* A KMDF image's run-time lookup: the 6.00 image's own answers first, then the
 * names the system lacks (record 0099). */
static PVOID NTAPI kmdfRoutineAddress(PUNICODE_STRING name)
{
    return WkWdfRoutineAddress(name, Wk600GetRoutine600, missingAddress);
}
#endif

static PVOID kernelAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
#ifdef WKS600_TEST
    const unsigned *level = context;
#else
    const WK600_BIND *bind = context;
    const unsigned *level = &bind->Level;
#endif
    int kernel;
    PVOID address;

    (void)ordinal;
    if (!name) return NULL;
    kernel = sameModule(module, "ntoskrnl.exe");
    if (!kernel && !sameModule(module, "hal.dll")) return NULL;

    if (kernel && *level == 0x600) {
#ifndef WKS600_TEST
        if (bind->Wdf.IsKmdf && sameName(name, "MmGetSystemRoutineAddress"))
            return (PVOID)kmdfRoutineAddress;
#endif
        if (sameName(name, "MmGetSystemRoutineAddress")) return (PVOID)Wk600GetRoutine600;
        address = versionAddress600(name);
        if (address) {
            traceText("WKS600: version table: ");
            traceText(name);
            traceValue(" at ", (ULONG_PTR)address);
            return address;
        }
    }
    if (WkXpDataSize(name, sameName)) {
        address = kernel ? Wk600NativeData(name, sameName) : NULL;
        if (address) return address;
        return NULL;   /* a data name the table does not hold is never asked of the lookup */
    }

    if (kernel && *level == 0x600) {
        address = Wk600LookupWorkItemOverride(name);
        if (address) return address;
    }
    address = systemAddress(name);
    if (address || *level != 0x600) return address;
    return missingAddress(name);
}

static VOID lockBackend(VOID)
{
    LARGE_INTEGER delay;

    delay.QuadPart = -10000;
    while (InterlockedCompareExchange(&Wk600BackendGuard, 1, 0))
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static BOOLEAN acquireBackend(VOID)
{
    BOOLEAN ready = TRUE;

    lockBackend();
    if (!Wk600BackendUsers) {
        Wk600NtSetLookup(systemAddress);
        ready = Wk600NtReady();
        if (!ready) Wk600NtSetLookup(NULL);
    }
    if (ready) ++Wk600BackendUsers;
    InterlockedExchange(&Wk600BackendGuard, 0);
    return ready;
}

static VOID releaseBackend(VOID)
{
    lockBackend();
    if (!--Wk600BackendUsers) Wk600NtSetLookup(NULL);
    InterlockedExchange(&Wk600BackendGuard, 0);
}

static VOID unlistImage(WK600_STATE *state)
{
    WK600_STATE **link;

    for (link = &Wk600Images; *link; link = &(*link)->Next)
        if (*link == state) {
            *link = state->Next;
            break;
        }
    state->Next = NULL;
    state->Listed = FALSE;
}

/* The release after the last routine runs on a system worker thread at
 * PASSIVE_LEVEL. The stub's own image is still mapped then: the hold's
 * reference on the adopted driver object keeps it until the worker entry
 * drops that reference from the kernel's code. */
static VOID freeImage(WK600_STATE *state)
{
#ifdef WKS600_CARRIER
    if (state->InCarrier) {
        /* No code of the image runs any more: the carrier goes with its key and file. */
        state->InCarrier = FALSE;
        (void)WkCarUnload(&state->Carrier);
        if (state->Headers) ExFreePoolWithTag(state->Headers, WKS600_TAG);
        state->Headers = NULL;
    } else
#endif
    ExFreePoolWithTag(state->Image, WKS600_TAG);
    state->Image = NULL;
    if (state->Backend) {
        state->Backend = FALSE;
        releaseBackend();
    }
}

/* Called under Wk600WorkLock as a portable item is queued: the adopted image
 * the routine lies in, or, for a routine outside them all, the first image
 * listed, whose driver object keeps this stub mapped for the worker entry
 * that runs here; NULL, and the item refused, when none is listed. */
static PVOID holdImage(PVOID routine)
{
    WK600_STATE *state;

    for (state = Wk600Images; state; state = state->Next)
        if ((PUCHAR)routine >= state->Image && (ULONG_PTR)((PUCHAR)routine - state->Image) < state->Size)
            break;
    if (!state) state = Wk600Images;
    if (!state) return NULL;
    /* An item queued against another driver's device keeps only that
     * device: the driver reference keeps this extension and the stub. */
    ObReferenceObject(state->Driver);
    ++state->Holds;
    return state;
}

/* Called with no lock held after the item's routine has returned. The
 * driver reference holdImage took is the worker's to drop, last and from
 * the kernel's code (wk600nt.c, Wk600NtWorkEntry): it may be the last
 * reference, whose drop unloads this stub. */
static PVOID releaseImage(PVOID hold)
{
    WK600_STATE *state = hold;
    PDRIVER_OBJECT driver = state->Driver;
    ULONG token = Wk600WorkLock();
    BOOLEAN last = !--state->Holds && state->Unloading;

    if (last) unlistImage(state);
    Wk600WorkUnlock(token);
    if (last) {
        traceText("WKS600: last hold released after the unload\n");
        freeImage(state);
    }
    return driver;
}

/* After the target's unload or its failed DriverEntry: the image goes now,
 * or with the last work item still queued or running in it. */
static VOID retireImage(WK600_STATE *state)
{
    BOOLEAN drained = TRUE;
    ULONG token;

    if (state->Listed) {
        token = Wk600WorkLock();
        state->Unloading = TRUE;
        drained = !state->Holds;
        if (drained) unlistImage(state);
        Wk600WorkUnlock(token);
    }
    if (drained) freeImage(state);
}

static VOID NTAPI unloadTarget(PDRIVER_OBJECT driver)
{
    WK600_STATE *state = IoGetDriverObjectExtension(driver, &Wk600ExtensionId);

    state->Unload(driver);
    WkStubRestoreImage(&state->Registry, "WKS600");
    state->Unload = NULL;
    retireImage(state);
}

#ifdef WKS600_CARRIER
/* RtlGetVersion answers 5.2: XP x64 or Server 2003 x64, which load an unsigned carrier
 * (record 0127, section 4.1). The version is asked, the unwinder not probed: a probe of the
 * 5.2 unwinder over a version 2 record is what hangs. */
static BOOLEAN carrierSystem(VOID)
{
    RTL_OSVERSIONINFOW version;
    version.dwOSVersionInfoSize = sizeof(version);
    return (BOOLEAN)(NT_SUCCESS(RtlGetVersion(&version)) && version.dwMajorVersion == 5 &&
                     version.dwMinorVersion == 2);
}

/* One image's way into its carrier: the translated table, the pool buffer it is bound in. */
typedef struct {
    WK_CARRIER *Carrier;
    WKUNW_PLAN Unwind;
    PUCHAR Work, Table, Scratch;
    PUCHAR Headers;                 /* a copy of the image's headers, which the carrier's replace at its base */
    ULONG HeaderSize;
    BOOLEAN CopiedIn;
} CARRIER_MAP;

static VOID freeTagged(PUCHAR *buffer)
{
    if (*buffer) ExFreePoolWithTag(*buffer, WKS600_TAG);
    *buffer = NULL;
}

/* Whether the image goes into a carrier: on NT 5.2, when its exception directory has a version 2
 * record, the only unwind data the 5.2 unwinder cannot read in place (record 0127, section 4.1).
 * Every other image keeps the pool mapping and record 0088's checks in the binder, as before the
 * carrier came in; so does a table WkUnwCount cannot read, which the binder then refuses.
 * map->Unwind keeps the count. */
static BOOLEAN carrierNeeded(CARRIER_MAP *map, const UCHAR *file, ULONG fileSize)
{
    return (BOOLEAN)(carrierSystem() && WkUnwCount(file, fileSize, &map->Unwind) == WKUNW_OK &&
                     map->Unwind.Translate);
}

/* Record 0121, section 3, steps 1 to 3: the table translated (record 0127, section 4.2), the
 * carrier written and loaded, a pool buffer for the bind. */
static NTSTATUS carrierOpen(CARRIER_MAP *map, PUNICODE_STRING path, const UCHAR *file, ULONG fileSize,
                            ULONG imageSize)
{
    WK_CARRIER *c = map->Carrier;
    int unwind;
    NTSTATUS status;

    map->Work = ExAllocatePoolWithTag(PagedPool, map->Unwind.WorkSize, WKS600_TAG);
    if (!map->Work) return STATUS_INSUFFICIENT_RESOURCES;
    unwind = WkUnwPlan(file, fileSize, &map->Unwind, map->Work);
    carHex(WKCAR_PREFIX "unwind table status=", (ULONG)unwind);
    carHex(" translated=", (ULONG)map->Unwind.Translate);
    carHex(" entries=", map->Unwind.Entries);
    carHex(" size=", map->Unwind.OutSize);
    carText("\n");
    if (unwind != WKUNW_OK) {
        DbgPrint("WKS600: unwind table refused status=%d\n", unwind);
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    status = WkCarLoad(c, path, file, fileSize, map->Unwind.OutSize, map->Unwind.DirectorySize, 1);
    if (!NT_SUCCESS(status)) return status;
    if (imageSize != c->Plan.VendorImageSize) return STATUS_DRIVER_UNABLE_TO_LOAD;
    map->Table = ExAllocatePoolWithTag(PagedPool, map->Unwind.OutSize, WKS600_TAG);
    if (!map->Table) return STATUS_INSUFFICIENT_RESOURCES;
    unwind = WkUnwBuild(file, fileSize, &map->Unwind, map->Work, c->Plan.UnwRva, map->Table, map->Unwind.OutSize);
    if (unwind != WKUNW_OK) {
        carHex(WKCAR_PREFIX "unwind table build refused status=", (ULONG)unwind);
        carText("\n");
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    map->Scratch = ExAllocatePoolWithTag(PagedPool, imageSize, WKS600_TAG);
    return map->Scratch ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

/* Steps 4 to 7: the bound image checked where the system reads it, with the table in pool (record
 * 0127, section 4.3), copied in, the table written into WKUNW, checked again in the carrier, and
 * the system's function table asked. */
static BOOLEAN carrierPlace(CARRIER_MAP *map, ULONG imageSize, ULONG entryRva)
{
    WK_CARRIER *c = map->Carrier;
    int check = WkN6CarrierCheckCodeTable(c->Base, c->Plan.ImageSize, map->Scratch, map->Table, &c->Plan, entryRva);

    if (check == WKN6C_OK) {
        copyBytes(c->Base + c->Plan.CopyStart, map->Scratch + c->Plan.CopyStart, imageSize - c->Plan.CopyStart);
        copyBytes(c->Base + c->Plan.UnwRva, map->Table, map->Unwind.OutSize);
        map->CopiedIn = TRUE;
        check = WkN6CarrierCheckCode(c->Base, c->Plan.ImageSize, c->Base, &c->Plan, entryRva);
    }
    if (check != WKN6C_OK) {
        DbgPrint("WKS600: carrier code check refused status=%d\n", check);
        carHex(WKCAR_PREFIX "carrier code check refused status=", (ULONG)check);
        carText("\n");
        return FALSE;
    }
    if (!WkCarUnwindFound(c)) return FALSE;
    /* Its own headers, for the export lookups of a framework loader (wkwdfmod.c): the binder
     * checked them, SizeOfHeaders inside the image; no more than the bytes below the copy. */
    {
        const UCHAR *pe = map->Scratch + (map->Scratch[0x3c] | (ULONG)map->Scratch[0x3d] << 8 |
                                          (ULONG)map->Scratch[0x3e] << 16 | (ULONG)map->Scratch[0x3f] << 24);
        ULONG size = pe[24 + 60] | (ULONG)pe[24 + 61] << 8 | (ULONG)pe[24 + 62] << 16 | (ULONG)pe[24 + 63] << 24;
        if (size > c->Plan.CopyStart) size = c->Plan.CopyStart;
        map->Headers = ExAllocatePoolWithTag(NonPagedPool, size, WKS600_TAG);
        if (!map->Headers) return FALSE;
        copyBytes(map->Headers, map->Scratch, size);
        map->HeaderSize = size;
    }
    map->CopiedIn = FALSE;          /* from here the image's code may run: its table stays */
    return TRUE;
}

/* The pool buffers go; with unload, the carrier too, its table cleared first when it was copied in
 * and refused: an empty table is what the system registered at the load. */
static VOID carrierClose(CARRIER_MAP *map, BOOLEAN unload)
{
    WK_CARRIER *c = map->Carrier;
    freeTagged(&map->Work);
    freeTagged(&map->Table);
    freeTagged(&map->Scratch);
    if (!unload || !c) return;
    freeTagged(&map->Headers);
    if (map->CopiedIn && c->Base && c->Plan.ExceptionSize) {
        ULONG at;
        for (at = 0; at < c->Plan.ExceptionSize; ++at) c->Base[c->Plan.ExceptionRva + at] = 0;
    }
    map->CopiedIn = FALSE;
    if (c->Base) (void)WkCarUnload(c);
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    PVOID extension;
    WK600_STATE *state;
    PUCHAR file = NULL, image = NULL;
    ULONG fileSize = 0, token, savedBytes = 0;
    WCHAR savedName[WK_STUB_NAME_BYTES / sizeof(WCHAR)];
    BOOLEAN backend = FALSE;
    unsigned long imageSize;
    unsigned level = readLevel();
    NTSTATUS status;
    WKPB_RESULT result;
    PUCHAR target;                  /* where the image is bound: the pool image, or the carrier's buffer */
    unsigned flags = 0;
#ifdef WKS600_CARRIER
    WK_CARRIER *carrier = NULL;     /* this routine's until the state takes it */
    CARRIER_MAP map;
#endif
#ifndef WKS600_TEST
    WK600_BIND bind = {0};
    WK_WDF_LOADER *loader = NULL;
#endif
    WKPB_RESOLVER resolvers[] = {
#ifdef WKS600_TEST
        { NULL, NULL, 0, kernelAddress, &level },
#else
        { NULL, NULL, 0, kernelAddress, &bind },
#endif
#ifdef WKS600_USBD
        { "usbd.sys", Wk600SystemUsbd, 0, NULL, NULL },
#endif
#ifndef WKS600_TEST
        { NULL, NULL, 0, WkWdfResolve, &bind.Wdf },
        { NULL, NULL, 0, WkWdfModuleResolve, &bind.Wdf },
#endif
    };
    WK600_ENTRY entry;

#ifdef WKS600_USBD
    resolvers[1].Count = Wk600SystemUsbdCount;
#endif
    {   /* the binder may fail before it fills the names */
        PUCHAR zero = (PUCHAR)&result;
        ULONG at;
        for (at = 0; at < sizeof(result); ++at) zero[at] = 0;
    }
    traceValue("WKS600: DriverEntry level ", level);
    status = readImage(path, &file, &fileSize, savedName, &savedBytes);
    traceValue("WKS600: image read, status ", (ULONG_PTR)status);
    if (!NT_SUCCESS(status)) goto done;

    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    imageSize = WkPbImageSize(file, fileSize);
    traceValue("WKS600: image size ", imageSize);
    if (!imageSize) goto done;
#ifdef WKS600_CARRIER
    map.Carrier = NULL;
    map.Work = map.Table = map.Scratch = map.Headers = NULL;
    map.HeaderSize = 0;
    map.CopiedIn = FALSE;
    if (carrierNeeded(&map, file, fileSize)) {
        ULONG at;
        carrier = ExAllocatePoolWithTag(NonPagedPool, sizeof(*carrier), WKS600_TAG);
        if (!carrier) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        for (at = 0; at < sizeof(*carrier); ++at) ((PUCHAR)carrier)[at] = 0;
        map.Carrier = carrier;
        status = carrierOpen(&map, path, file, fileSize, imageSize);
        if (!NT_SUCCESS(status)) goto done;
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        /* Bound at the carrier's base; the system finds its handlers there (record 0121). */
        target = map.Scratch;
        flags = WKPB_SYSTEM_UNWIND;
    } else
#endif
    {
        image = ExAllocatePoolWithTag(NonPagedPool, imageSize, WKS600_TAG);
        if (!image) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        target = image;
    }
    if (level == 0x600) {
        if (!acquireBackend()) {
            traceText("WKS600: a routine the backend needs did not resolve\n");
            goto done;
        }
        backend = TRUE;
        Wk600SetImageHolds(holdImage, releaseImage, Wk600NtWorkEntry());
    }
#ifdef WKS600_CARRIER
    if (carrier) image = carrier->Base;     /* the address the image runs at; never freed here */
#endif
#ifdef WKS600_TEST
    if (WkPbBindEx(file, fileSize, target, imageSize, (WKPB_ADDR)(ULONG_PTR)image,
                   resolvers, sizeof(resolvers) / sizeof(resolvers[0]), flags, &result) != WKPB_OK) {
#else
    bind.Level = level;
#ifdef WK_WDF_NATIVE_ROUTE
    bind.Wdf.MicrosoftLibrary = WkWdfMicrosoftLibrary(path);
#endif
    if (WkPbBindPreparedEx(file, fileSize, target, imageSize, (WKPB_ADDR)(ULONG_PTR)image,
                           resolvers, sizeof(resolvers) / sizeof(resolvers[0]), flags, &result,
                           WkWdfPrepare, &bind.Wdf) != WKPB_OK) {
#endif
        DbgPrint("WKS600: load refused module=%s name=%s ordinal=%u status=%d\n",
                 result.Module, result.Name, result.Ordinal, result.Status);
        traceText("WKS600: refused import ");
        traceText(result.Module);
        traceText("!");
        traceText(result.Name);
        traceValue(" binder status ", (ULONG_PTR)result.Status);
#if !defined(WKS600_TEST) && defined(WK_WDF_NATIVE_ROUTE)
        {
            NTSTATUS wdfStatus = NT_SUCCESS(bind.Wdf.RouteStatus) ?
                                 bind.Wdf.ExportStatus : bind.Wdf.RouteStatus;
            if (!NT_SUCCESS(wdfStatus)) {
                status = wdfStatus;
                DbgPrint("WKS600: DriverEntry KMDF failure: 0x%08lx\n", (ULONG)status);
                traceValue("WKS600: KMDF import refused status ", (ULONG_PTR)status);
            }
        }
#endif
        goto done;
    }
    if (!result.EntryRva || result.EntryRva >= imageSize) goto done;
#ifdef WKS600_CARRIER
    if (carrier) {
        if (!carrierPlace(&map, imageSize, result.EntryRva)) goto done;
        carrierClose(&map, FALSE);
    }
#endif

    ExFreePoolWithTag(file, WKS600_TAG);
    file = NULL;
    status = IoAllocateDriverObjectExtension(driver, &Wk600ExtensionId,
                                              sizeof(*state), &extension);
    if (!NT_SUCCESS(status)) goto done;
    state = extension;
    if (!WkStubSavePath(&state->Registry, path)) {
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        goto done;
    }
    copyBytes(state->Registry.Name, savedName, savedBytes);
#ifndef WKS600_TEST
    /* The loader's DllInitialize runs on the image while it is still this
     * routine's to free (record 0099). */
    if (bind.Wdf.IsLoader) {
#ifdef WKS600_CARRIER
        if (carrier)
            status = WkWdfInitializeHeaders(driver, path, image, map.Headers, map.HeaderSize, imageSize, &loader);
        else
#endif
        status = WkWdfInitialize(driver, path, image, imageSize, &loader);
        if (!NT_SUCCESS(status)) goto done;
    }
#endif
    state->Image = image;
    state->Unload = NULL;
    state->Next = NULL;
    state->Size = imageSize;
    state->Holds = 0;
    state->Listed = state->Unloading = FALSE;
    state->Backend = backend;
    backend = FALSE;
    image = NULL;
#ifdef WKS600_CARRIER
    state->InCarrier = FALSE;
    state->Headers = NULL;
    state->HeaderSize = 0;
    if (carrier) {
        state->InCarrier = TRUE;
        state->Carrier = *carrier;
        state->Headers = map.Headers;
        state->HeaderSize = map.HeaderSize;
        map.Headers = NULL;
        ExFreePoolWithTag(carrier, WKS600_TAG);
        carrier = NULL;
    }
#endif
    if (state->Backend) {
        token = Wk600WorkLock();
        state->Driver = driver;
        state->Next = Wk600Images;
        Wk600Images = state;
        state->Listed = TRUE;
        Wk600WorkUnlock(token);
    }

    entry = (WK600_ENTRY)(ULONG_PTR)(state->Image + result.EntryRva);
#ifdef WKS600_TEST
    entry = Wk600TestEntry;
#endif
    traceText("WKS600: calling the adopted image's DriverEntry\n");
    status = entry(driver, path);
    traceValue("WKS600: adopted DriverEntry status ", (ULONG_PTR)status);
    if (!NT_SUCCESS(status)) {
#ifndef WKS600_TEST
#ifdef WK_WDF_NATIVE_ROUTE
        if (bind.Wdf.Pair == WK_WDF_OWN) WkWdfLogDecision(L"ClientDriverEntry", status);
#endif
        if (bind.Wdf.IsKmdf)
            DbgPrint("WKS600: KMDF image entry refused: 0x%08lx\n", (ULONG)status);
        if (loader) WkWdfAbort(loader);
#endif
        retireImage(state);
        goto done;
    }

#ifndef WKS600_TEST
    if (loader) WkWdfPublish(driver, loader);
#endif

    /* A target without an unload routine keeps its mapping for its lifetime
     * and is never counted out, so the backend's lookup stays for it. */
    if (driver->DriverUnload) {
        state->Unload = driver->DriverUnload;
        driver->DriverUnload = unloadTarget;
    }
done:
    traceValue("WKS600: DriverEntry ends, status ", (ULONG_PTR)status);
    if (file) ExFreePoolWithTag(file, WKS600_TAG);
#ifdef WKS600_CARRIER
    if (carrier) {
        /* Nothing of the image is kept: its carrier goes. */
        image = NULL;
        carrierClose(&map, TRUE);
        ExFreePoolWithTag(carrier, WKS600_TAG);
    }
#endif
    if (image) ExFreePoolWithTag(image, WKS600_TAG);
    if (backend) releaseBackend();
    return status;
}
