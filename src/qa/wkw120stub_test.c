/* Host tests of the native WDM loader stubs over fake systems (design
 * record 0050, step 6, for the AVStream bindings). The Windows 2000 stub (design
 * record 0039, section 8; design record 0042, sections 4.1 and 4.5): the Safe
 * Mode rule, the option read, the supplement's private interfaces in order and
 * a failed initialization ending DriverEntry with nothing mapped, the resolver
 * order, a refused bind naming the import, the target's DriverEntry failure
 * freeing the mapping, the unload wrap, two driver objects' state apart and a
 * reload mapping afresh. The 98-family build adds the VXDLDR bridge API,
 * confirmed absence versus indeterminate detection, and detector lifetimes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <assert.h>
#include "../w120/wkw120stub.c"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#ifdef WK_AVS_QEMU_WPP
static DEVICE_OBJECT wmiDevice;
static int wmiCalls;

static NTSTATUS __stdcall fakeWmiRegister(PDEVICE_OBJECT device, ULONG action)
{
    CHECK(device == &wmiDevice && action == 1);
    ++wmiCalls;
    return STATUS_UNSUCCESSFUL;
}
#endif

/* ------------------------------------------------------------------ */
/* The fake systems                                                    */
/* ------------------------------------------------------------------ */

static int allocations;
static PUCHAR imageBuffer;

PVOID ExAllocatePoolWithTag(ULONG type, size_t n, ULONG tag)
{
    PVOID p;
    (void)type; (void)tag;
    p = calloc(1, n);
    if (p) ++allocations;
    return p;
}
VOID ExFreePool(PVOID p)
{
    if (p == imageBuffer) imageBuffer = NULL;
    --allocations;
    free(p);
}

/* The registry's WdmApproximate (design record 0042, section 4.1), read by
 * ZwOpenKey and ZwQueryValueKey: its type, data length and first four bytes,
 * and whether the key and the value are present. */
static ULONG optType = REG_DWORD;
static ULONG optDataLength = 4;
static UCHAR optData[4] = { 1, 0, 0, 0 };
static int optPresent = 1;
static int optKeyPresent = 1;

#ifndef WKW120_9X
/* Use the real import-directory reader with the real resolver chain. Keep
 * the public binder names free for the lifecycle tests' fake binder. */
#define WkPbBind gateBind
#define WkPbImageSize gateImageSize
#include "../kernel/pebind.c"
#undef WkPbImageSize
#undef WkPbBind

/* Match the data export of the Windows 2000 kernel. */
ULONG InitSafeBootMode;
unsigned long HalDispatchTable[] = { 2 };
unsigned char KdDebuggerEnabled;
signed char KeNumberProcessors = 2;
void *MmHighestUserAddress = (void *)0x7ffeffffUL;
void *MmSystemRangeStart = (void *)0x80000000UL;
unsigned long MmUserProbeAddress = 0x7fff0000UL;
unsigned char NlsMbOemCodePageTag;

#include "../w120/wkw120stubdata.c"

/* The supplement's private exports, recording the order they are called. */
static PVOID setLookupArg;
static ULONG setOptionsArg;
static int setLookupSeq, setOptionsSeq, initSeq, seq;
static NTSTATUS initStatus = STATUS_SUCCESS;
static int supplementFrozen;            /* the supplement's setting: 0 not yet, 1 off, 2 on */
NTSTATUS WkW120Initialize(void)
{
    initSeq = ++seq;
    if (!supplementFrozen && initStatus == STATUS_SUCCESS) supplementFrozen = setOptionsArg ? 2 : 1;
    return initStatus;
}
VOID WkW120SetSystemLookup(PVOID routine) { setLookupArg = routine; setLookupSeq = ++seq; }
VOID WkW120SetOptions(ULONG options) { setOptionsArg = options; setOptionsSeq = ++seq; }

/* The supplement's lookup as the stub reaches it through its override
 * table: an option name answered only with the option in force in the
 * supplement, which froze the setting at its first initialization. */
static PVOID supplementLookup(PUNICODE_STRING u)
{
    static const WCHAR cm[] = L"CmRegisterCallback";
    static const WCHAR version[] = L"RtlGetVersion";
    static const WCHAR verify[] = L"RtlVerifyVersionInfo";
    static const WCHAR process[] = L"PsGetCurrentProcess";
    static const WCHAR thread[] = L"PsGetCurrentThread";
    static const WCHAR volume[] = L"IoVolumeDeviceToDosName";
    size_t n = u->Length / sizeof(WCHAR);
    if (n == (sizeof(cm) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, cm, n))
        return supplementFrozen == 2 ? (PVOID)0x9101 : NULL;
    if (n == (sizeof(version) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, version, n))
        return supplementFrozen == 2 ? (PVOID)0x9102 : NULL;
    if (n == (sizeof(verify) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, verify, n))
        return supplementFrozen == 2 ? (PVOID)0x9103 : NULL;
    if (n == (sizeof(process) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, process, n))
        return (PVOID)0x9104;
    if (n == (sizeof(thread) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, thread, n))
        return (PVOID)0x9105;
    if (n == (sizeof(volume) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, volume, n))
        return (PVOID)0x9106;
    return NULL;
}

/* The generated tables, cut to the names the checks name. */
const WKPB_ENTRY Wk120Overrides[] = {
    { "IoIsWdmVersionAvailable", (PVOID)0x8001 },
    { "IoStartPacket", (PVOID)0x8002 },
    { "MmGetSystemRoutineAddress", (PVOID)supplementLookup },
    { 0, 0 }
};
const unsigned long Wk120OverrideCount = 3;
const WKPB_ENTRY Wk120Supplement[] = {
    { "ExVerifySuite", (PVOID)0x9001 },
    { "RtlHashUnicodeString", (PVOID)0x9002 },
    { 0, 0 }
};
const unsigned long Wk120SupplementCount = 2;
const WKPB_ENTRY Wk120Option[] = {
    { "CmRegisterCallback", (PVOID)0x9101 },
    { "MmAdvanceMdl", (PVOID)0x9110 },
    { 0, 0 }
};
const unsigned long Wk120OptionCount = 2;

static void step3SingleImport(const char *name, unsigned opted, unsigned long address)
{
    WKPB_RESOLVER r[5];
    WKPB_RESULT result = {0};
    unsigned char image[512] = {0};
    HEADERS headers = {0};
    unsigned count = Wk120Resolvers(r, opted);
    headers.ImageSize = sizeof(image);
    headers.Dirs = 2;
    wr32(image + 96 + 8, 0x100);
    wr32(image + 96 + 12, 40);
    wr32(image + 0x100, 0x140);
    wr32(image + 0x10c, 0x160);
    wr32(image + 0x110, 0x150);
    wr32(image + 0x140, 0x180);
    strcpy((char *)image + 0x160, "ntoskrnl.exe");
    strcpy((char *)image + 0x182, name);
    if (address) {
        CHECK(bindImports(image, &headers, r, count, &result) == WKPB_OK);
        CHECK(rd32(image + 0x150) == address);
    } else {
        CHECK(bindImports(image, &headers, r, count, &result) == WKPB_UNRESOLVED);
        CHECK(!strcmp(result.Module, "ntoskrnl.exe") && !strcmp(result.Name, name));
        CHECK(rd32(image + 0x150) == 0);
    }
}

static void step3StaticGate(void)
{
    unsigned opted;
    for (opted = 0; opted <= 1; ++opted) {
        step3SingleImport("MmAdvanceMdl", opted, opted ? 0x9110 : 0);
        step3SingleImport("RtlHashUnicodeString", opted, 0x9002);
        step3SingleImport("DbgPrint", opted, 0x1300);
        step3SingleImport("KeRegisterBugCheckReasonCallback", opted, 0);
        step3SingleImport("KeDeregisterBugCheckReasonCallback", opted, 0);
        step3SingleImport("CmRegisterCallback", opted, opted ? 0x9101 : 0);
    }
}

#ifdef WKW120_AVS
const WKPB_ENTRY Wk120SystemKs[] = {
    { "KsInitializeDriver", (PVOID)0x1101 },
    { "KsGenerateEvent", (PVOID)0x1102 },
};
const unsigned long Wk120SystemKsCount = 2;
#endif
#endif /* !WKW120_9X */

#ifdef WKW120_AVS
PVOID WkW120AvsAddress(const char *name)
{
    if (!strcmp(name, "KsInitializeDriver")) return (PVOID)0x2201;
    if (!strcmp(name, "KsGenerateEvent")) return (PVOID)0x2202;
    if (!strcmp(name, "KsGetParent")) return (PVOID)0x2203;
    return NULL;
}
#endif

#ifndef WKW120_9X
/* The system's lookup as 2000 has it: a name it lacks that sorts before
 * hal.dll's first name, ExAcquireFastMutex, faults in its search. */
static int systemLookups, systemFaults, missingSlotArbiter;
static const WCHAR *const xpMemoryNames[] = {
    L"MmAllocateContiguousMemory", L"MmAllocateNonCachedMemory",
    L"MmFreeContiguousMemory", L"MmFreeNonCachedMemory",
    L"MmGetPhysicalAddress", L"MmIsAddressValid",
    L"MmIsNonPagedSystemAddressValid", L"MmLockPagableSectionByHandle",
    L"MmMapUserAddressesToPage", L"MmMapVideoDisplay",
    L"MmMapViewInSessionSpace", L"MmMapViewInSystemSpace",
    L"MmSecureVirtualMemory", L"MmUnmapVideoDisplay",
    L"MmUnmapViewInSessionSpace", L"MmUnmapViewInSystemSpace",
    L"MmUnsecureVirtualMemory"
};
#define XP_MEMORY_NAMES (sizeof(xpMemoryNames) / sizeof(xpMemoryNames[0]))
static UCHAR xpMemoryAddresses[XP_MEMORY_NAMES];
static int missingMemoryMapping;

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING u)
{
    static const WCHAR ioCreateDevice[] = L"IoCreateDevice";
    static const WCHAR dbgPrint[] = L"DbgPrint";
    static const WCHAR cacheAllocate[] = L"MmAllocateContiguousMemorySpecifyCache";
    static const WCHAR cacheFree[] = L"MmFreeContiguousMemorySpecifyCache";
    static const WCHAR busWrite[] = L"HalSetBusData";
    static const WCHAR slotArbiter[] = L"HalAssignSlotResources";
    static const WCHAR first[] = L"ExAcquireFastMutex";
    size_t n = u->Length / sizeof(WCHAR), i;
    ++systemLookups;
    if (n == (sizeof(ioCreateDevice) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, ioCreateDevice, n))
        return (PVOID)0x1234;
    if (n == (sizeof(dbgPrint) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, dbgPrint, n))
        return (PVOID)0x1300;
    if (n == sizeof(cacheAllocate) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, cacheAllocate, n))
        return (PVOID)0x1400;
    if (n == sizeof(cacheFree) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, cacheFree, n))
        return (PVOID)0x1500;
    if (n == sizeof(busWrite) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, busWrite, n))
        return (PVOID)0x1600;
    if (n == sizeof(slotArbiter) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, slotArbiter, n))
        return missingSlotArbiter ? NULL : (PVOID)0x1700;
    for (i = 0; i < XP_MEMORY_NAMES; ++i) {
        const WCHAR *name = xpMemoryNames[i];
        if (n == wcslen(name) && !wcsncmp(u->Buffer, name, n))
            return missingMemoryMapping && !wcscmp(name, L"MmMapViewInSessionSpace") ?
                NULL : &xpMemoryAddresses[i];
    }
#ifdef WK_AVS_QEMU_WPP
    if (n == 24 && !wcsncmp(u->Buffer, L"IoWMIRegistrationControl", n))
        return (PVOID)fakeWmiRegister;
#endif
    for (i = 0; i < n && first[i] && u->Buffer[i] == first[i]; ++i)
        ;
    if (i < n ? first[i] && u->Buffer[i] < first[i] : first[i] != 0) {
        ++systemFaults;
        return (PVOID)0xDEAD;
    }
    return NULL;
}
#endif

#ifdef WKW120_9X
static int activeLeases, indeterminateKs, unloadLeases;
static int addTraces, startTraces, surpriseTraces, removeTraces, removeCallbacks, removeReturns;

static int WK_CDECL resolve9x(const char *module, const char *name, unsigned long *leases, void **out)
{
    unsigned slot;
#ifdef WK_AVS_QEMU_WPP
    if (!strcmp(module, "NTOSKRNL.EXE") && !strcmp(name, "IoWMIRegistrationControl")) {
        *out = (PVOID)fakeWmiRegister;
        return 1;
    }
#endif
    CHECK(!strcmp(module, "KS.SYS"));
    *out = NULL;
    if (!strcmp(name, "KsInitializeDriver")) slot = 0;
    else if (!strcmp(name, "KsGenerateEvent")) slot = 1;
    else if (!strcmp(name, "KsGetParent")) return indeterminateKs ? -1 : 0;
    else return -1;

    if (!leases[slot]) {
        leases[slot] = slot + 1;
        ++activeLeases;
    }
    *out = slot == 0 ? (PVOID)0x1101 : (PVOID)0x1102;
    return 1;
}

static void WK_CDECL release9x(unsigned long *leases)
{
    unsigned i;
    for (i = 0; i < WK_AVS_9X_LEASES; ++i) {
        if (leases[i]) --activeLeases;
        leases[i] = 0;
    }
}

static void WK_CDECL log9x(const char *line)
{
    if (!strcmp(line, "WKW120: native AddDevice entered\r\n")) ++addTraces;
    if (!strcmp(line, "WKW120: native START dispatch entered\r\n")) ++startTraces;
    if (!strcmp(line, "WKW120: native SURPRISE_REMOVAL dispatch entered\r\n")) ++surpriseTraces;
    if (!strcmp(line, "WKW120: native REMOVE_DEVICE dispatch entered\r\n")) ++removeTraces;
    if (!strcmp(line, "WKW120: native KS Remove callback entered\r\n")) ++removeCallbacks;
    if (!strcmp(line, "WKW120: native KS Remove callback returned\r\n")) ++removeReturns;
}

const WK_AVS_9X_API *WK_CDECL WkAvs9xApi(unsigned abi)
{
    static const WK_AVS_9X_API api = { resolve9x, release9x, WkW120AvsAddress, log9x };
    CHECK(abi == WK_AVS_9X_ABI);
    return abi == WK_AVS_9X_ABI ? &api : NULL;
}
#endif

static char lastDbg[256];
static int dbgCalls;
ULONG DbgPrint(const char *fmt, ...)
{
    va_list ap;
    ++dbgCalls;
    va_start(ap, fmt);
    vsnprintf(lastDbg, sizeof(lastDbg), fmt, ap);
    va_end(ap);
    return 0;
}

static WCHAR imageName[] = L"adopted.sys";
static unsigned char fileBytes[0x200];
static ULONG fileSize = sizeof(fileBytes);
static int registryOpened;

static int uHas(PUNICODE_STRING u, const WCHAR *needle)
{
    size_t n = u->Length / sizeof(WCHAR), m = wcslen(needle), i, j;
    if (n < m) return 0;
    for (i = 0; i + m <= n; ++i) {
        for (j = 0; j < m; ++j)
            if (u->Buffer[i + j] != needle[j]) break;
        if (j == m) return 1;
    }
    return 0;
}

NTSTATUS ZwOpenKey(PHANDLE key, ULONG access, POBJECT_ATTRIBUTES oa)
{
    (void)access;
    if (oa->ObjectName && uHas(oa->ObjectName, L"WdmKit")) {
        if (!optKeyPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
    } else {
        ++registryOpened;
    }
    *key = (HANDLE)0x1;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, ULONG cls, PVOID info, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *k = info;
    (void)key;
    if (cls != KeyValuePartialInformation) return STATUS_UNSUCCESSFUL;
    if (uHas(value, L"WdmApproximate")) {
        if (!optPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        k->TitleIndex = 0;
        k->Type = optType;
        k->DataLength = optDataLength;
        memcpy(k->Data, optData, optDataLength < 4 ? optDataLength : 4);
        *result = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + (optDataLength < 4 ? optDataLength : 4);
        return STATUS_SUCCESS;
    }
    {
        ULONG dataLen = (ULONG)(wcslen(imageName) + 1) * (ULONG)sizeof(WCHAR);
        if (bytes < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + dataLen) return STATUS_UNSUCCESSFUL;
        k->TitleIndex = 0;
        k->Type = REG_SZ;
        k->DataLength = dataLen;
        memcpy(k->Data, imageName, dataLen);
        *result = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + dataLen;
        return STATUS_SUCCESS;
    }
}
NTSTATUS ZwCreateFile(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK io,
    PLARGE_INTEGER sz, ULONG attrs, ULONG share, ULONG disp, ULONG create, PVOID ea, ULONG opts)
{
    (void)access; (void)oa; (void)sz; (void)attrs; (void)share; (void)disp; (void)create; (void)ea; (void)opts;
    *handle = (HANDLE)0x2;
    io->Status = STATUS_SUCCESS;
    io->Information = 0;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryInformationFile(HANDLE h, PIO_STATUS_BLOCK io, PVOID info, ULONG bytes, ULONG cls)
{
    FILE_STANDARD_INFORMATION *f = info;
    (void)h; (void)io; (void)bytes;
    if (cls != FileStandardInformation) return STATUS_UNSUCCESSFUL;
    f->EndOfFile.LowPart = fileSize;
    f->EndOfFile.HighPart = 0;
    return STATUS_SUCCESS;
}
NTSTATUS ZwReadFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK io, PVOID buffer,
    ULONG bytes, PLARGE_INTEGER off, PULONG key)
{
    ULONG n = bytes < fileSize ? bytes : fileSize;
    (void)h; (void)ev; (void)apc; (void)ctx; (void)off; (void)key;
    memcpy(buffer, fileBytes, n);
    io->Status = STATUS_SUCCESS;
    io->Information = n;
    return STATUS_SUCCESS;
}
NTSTATUS ZwClose(HANDLE h) { (void)h; return STATUS_SUCCESS; }
VOID RtlInitUnicodeString(PUNICODE_STRING u, PCWSTR s)
{
    size_t n = wcslen(s);
    u->Buffer = (PWSTR)s;
    u->Length = (USHORT)(n * sizeof(WCHAR));
    u->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
}

/* The binder, cut to what DriverEntry needs: the image size and the entry
 * RVA, which the test names through Wk120TestEntryRva so that the stub's
 * entry hook calls the fake target below rather than code in the buffer. */
static NTSTATUS targetStatus = STATUS_SUCCESS;
static int targetCalls;
static VOID (*targetUnload)(PDRIVER_OBJECT);
static int targetUnloadCalls;
#ifdef WKW120_9X
static DRIVER_EXTENSION nativeExtension;
static PDRIVER_ADD_DEVICE targetAdd;
static PDRIVER_DISPATCH targetPnp;
#endif
static int bindResult = WKPB_OK;
static char bindModule[64], bindName[128];
static unsigned bindOrdinal;

NTSTATUS Wk120TestEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    (void)path;
    ++targetCalls;
    if (targetUnload) d->DriverUnload = targetUnload;
#ifdef WKW120_9X
    if (targetAdd) {
        nativeExtension.AddDevice = targetAdd;
        d->DriverExtension = &nativeExtension;
    }
    d->MajorFunction[IRP_MJ_PNP] = targetPnp;
#endif
    return targetStatus;
}
static VOID targetUnloadFn(PDRIVER_OBJECT d)
{
#ifdef WKW120_9X
    WK120_STATE *state = Wk120Get(d);
    CHECK(state && state->image);
    unloadLeases = activeLeases;
#else
    (void)d;
#endif
    ++targetUnloadCalls;
}

static void fixtureCopyCut(char *to, size_t room, const char *from)
{
    size_t i = 0;
    if (from)
        for (; from[i] && i + 1 < room; ++i) to[i] = from[i];
    to[i] = 0;
}

unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize)
{
    (void)file;
    return fileSize ? 0x1000 : 0;
}
#ifndef WKW120_9X
static unsigned bindCount;
static int bindOption;                  /* the option table given to the binder */
#endif
#ifdef WKW120_AVS
static const char *bindKsNames[4];
static PVOID boundKs[4];
static int avsBinds;
#endif
int WkPbBind(const unsigned char *file, unsigned long fileSize, unsigned char *image,
    unsigned long imageSize, unsigned long imageBase, const WKPB_RESOLVER *resolvers, unsigned count,
    WKPB_RESULT *result)
{
    (void)file; (void)fileSize; (void)imageSize; (void)imageBase;
#ifdef WKW120_AVS
    const WKPB_RESOLVER *ks = &resolvers[--count];
    unsigned i;
#endif
#ifdef WKW120_9X
    CHECK(count == 0 && ks->Callback != NULL);
#else
    bindCount = count;
    bindOption = count == 4 && resolvers[3].Table == Wk120Option;
#endif
    imageBuffer = image;
    result->Status = bindResult;
    result->ImageSize = 0x1000;
    result->EntryRva = Wk120TestEntryRva;
    result->Module[0] = result->Name[0] = 0;
    result->Ordinal = 0;
    if (bindResult == WKPB_UNRESOLVED) {
        fixtureCopyCut(result->Module, sizeof(result->Module), bindModule);
        fixtureCopyCut(result->Name, sizeof(result->Name), bindName);
        result->Ordinal = bindOrdinal;
    }
#ifdef WKW120_AVS
    ++avsBinds;
    memset(boundKs, 0, sizeof(boundKs));
    for (i = 0; i < sizeof(bindKsNames) / sizeof(bindKsNames[0]) && bindKsNames[i]; ++i) {
        const char *name = bindKsNames[i];
        if (ks->Callback) boundKs[i] = ks->Callback(ks->Context, "KS.SYS", name, 0);
        else {
            unsigned long j;
            CHECK(!strcmp(ks->Module, "ks.sys"));
            for (j = 0; j < ks->Count; ++j)
                if (!strcmp(ks->Table[j].Name, name)) boundKs[i] = ks->Table[j].Address;
        }
        if (!boundKs[i]) {
            fixtureCopyCut(result->Module, sizeof(result->Module), "KS.SYS");
            fixtureCopyCut(result->Name, sizeof(result->Name), name);
            return result->Status = WKPB_UNRESOLVED;
        }
    }
#endif
    return bindResult;
}

/* The driver object extensions, one state per (driver object, id); a second
 * allocation for one id answers the real collision, and a destroyed driver
 * object's extensions are freed. */
#define EXT_SLOTS 8
static PDRIVER_OBJECT extObjects[EXT_SLOTS];
static void *extIds[EXT_SLOTS];
static void *extState[EXT_SLOTS];
static int extCount;
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT d, PVOID id, ULONG size, PVOID *out)
{
    int i;
    for (i = 0; i < extCount; ++i)
        if (extObjects[i] == d && extIds[i] == id)
            return STATUS_OBJECT_NAME_COLLISION;
    if (extCount >= EXT_SLOTS) return STATUS_INSUFFICIENT_RESOURCES;
    extObjects[extCount] = d;
    extIds[extCount] = id;
    extState[extCount] = calloc(1, size);
    ++extCount;
    *out = extState[extCount - 1];
    return STATUS_SUCCESS;
}
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT d, PVOID id)
{
    int i;
    for (i = 0; i < extCount; ++i)
        if (extObjects[i] == d && extIds[i] == id) return extState[i];
    return NULL;
}
static void clearExtensions(void)
{
    int i;
    for (i = 0; i < extCount; ++i) free(extState[i]);
    extCount = 0;
}
static void destroyDriverObject(PDRIVER_OBJECT d)
{
    int i, j = 0;
    for (i = 0; i < extCount; ++i) {
        if (extObjects[i] == d) {
            free(extState[i]);
        } else {
            extObjects[j] = extObjects[i];
            extIds[j] = extIds[i];
            extState[j] = extState[i];
            ++j;
        }
    }
    extCount = j;
}

/* ------------------------------------------------------------------ */
/* The checks                                                          */
/* ------------------------------------------------------------------ */

#ifndef WKW120_9X
static void resolverCases(void)
{
    WKPB_RESOLVER r[5];
    unsigned n;
    unsigned opted;

    puts("native_xp_memory_addresses_and_held_mapping_in_both_modes");
    for (opted = 0; opted <= 1; ++opted) {
        size_t i;
        Wk120Resolvers(r, opted);
        for (i = 0; i < XP_MEMORY_NAMES; ++i) {
            char name[80];
            size_t length = wcstombs(name, xpMemoryNames[i], sizeof(name));
            CHECK(length < sizeof(name));
            if (length >= sizeof(name)) continue;
            CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", name, 0) == &xpMemoryAddresses[i]);
            CHECK(r[1].Callback(r[1].Context, "hal.dll", name, 0) == &xpMemoryAddresses[i]);
        }
        missingMemoryMapping = 1;
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "MmMapViewInSessionSpace", 0) == NULL);
        missingMemoryMapping = 0;
    }

    puts("specify_cache_native_pair_with_option_off_and_on");
    for (opted = 0; opted <= 1; ++opted) {
        Wk120Resolvers(r, opted);
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe",
                            "MmAllocateContiguousMemorySpecifyCache", 0) == (PVOID)0x1400);
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe",
                            "MmFreeContiguousMemorySpecifyCache", 0) == (PVOID)0x1500);
    }

    puts("native_hal_write_and_slot_arbiter_in_both_modes");
    for (opted = 0; opted <= 1; ++opted) {
        Wk120Resolvers(r, opted);
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalSetBusData", 0) == (PVOID)0x1600);
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalAssignSlotResources", 0) == (PVOID)0x1700);
        missingSlotArbiter = 1;
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalAssignSlotResources", 0) == NULL);
        missingSlotArbiter = 0;
    }

    puts("resolver_order_override_system_supplement_and_none_refused");
    n = Wk120Resolvers(r, 1);
    CHECK(n == 4);
    CHECK(r[3].Module && !strcmp(r[3].Module, "ntoskrnl.exe") && r[3].Table == Wk120Option && r[3].Count == Wk120OptionCount);
    supplementFrozen = 2;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlVerifyVersionInfo", 0) == (PVOID)0x9103);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "RtlVerifyVersionInfo", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == (PVOID)0x9102);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "RtlGetVersion", 0) == NULL);
    supplementFrozen = 1;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == NULL);
    /* Without the option the option names are no resolver's. */
    n = Wk120Resolvers(r, 0);
    CHECK(n == 3);
    supplementFrozen = 2;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlVerifyVersionInfo", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "PsGetCurrentProcess", 0) == (PVOID)0x9104);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "PsGetCurrentThread", 0) == (PVOID)0x9105);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "PsGetCurrentProcess", 0) == NULL);
    supplementFrozen = 0;
    CHECK(r[0].Module && !strcmp(r[0].Module, "ntoskrnl.exe") && r[0].Table == Wk120Overrides && r[0].Count == Wk120OverrideCount);
    CHECK(r[1].Callback == kernelAddress && !r[1].Table && !r[1].Module);
    CHECK(r[2].Module && !strcmp(r[2].Module, "ntoskrnl.exe") && r[2].Table == Wk120Supplement && r[2].Count == Wk120SupplementCount);
    /* An override name answered by the supplement though the system has it. */
    CHECK(!strcmp(Wk120Overrides[1].Name, "IoStartPacket") && Wk120Overrides[1].Address == (PVOID)0x8002);
    /* A supplement name absent from the system. */
    CHECK(!strcmp(Wk120Supplement[0].Name, "ExVerifySuite") && Wk120Supplement[0].Address == (PVOID)0x9001);
    /* A system name, and a none name answering NULL. */
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "IoCreateDevice", 0) == (PVOID)0x1234);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "NoneName", 0) == NULL);
    CHECK(kernelAddress(NULL, "other.dll", "IoCreateDevice", 0) == NULL);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "IoVolumeDeviceToDosName", 0) == (PVOID)0x9106);
    CHECK(kernelAddress(r, "ntoskrnl.exe", "IoVolumeDeviceToDosName", 0) == (PVOID)0x9106);
    CHECK(kernelAddress(r, "hal.dll", "IoVolumeDeviceToDosName", 0) == NULL);
    {
        const char *const held[] = {
            "HalExamineMBR", "IoCreateDisk", "IoReadDiskSignature", "IoReadPartitionTableEx",
            "IoSetPartitionInformationEx", "IoSetSystemPartition", "IoVerifyPartitionTable",
            "IoWritePartitionTableEx", "DbgPrintEx", "vDbgPrintEx"
        };
        unsigned i;
        int before = allocations;
        for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
            CHECK(kernelAddress(NULL, "ntoskrnl.exe", held[i], 0) == NULL);
            CHECK(kernelAddress(r, "ntoskrnl.exe", held[i], 0) == NULL);
        }
        CHECK(allocations == before);
    }
    {
        int before = systemLookups;
        PVOID *highest = kernelAddress(NULL, "ntoskrnl.exe", "MmHighestUserAddress", 0);
        unsigned long *probe = kernelAddress(NULL, "ntoskrnl.exe", "MmUserProbeAddress", 0);
        signed char *processors = kernelAddress(NULL, "ntoskrnl.exe", "KeNumberProcessors", 0);
        unsigned char *debugger = kernelAddress(NULL, "ntoskrnl.exe", "KdDebuggerEnabled", 0);
        unsigned char *oem = kernelAddress(NULL, "ntoskrnl.exe", "NlsMbOemCodePageTag", 0);
        CHECK(highest == &MmHighestUserAddress && *highest == (PVOID)0x7ffeffffUL);
        CHECK(probe == &MmUserProbeAddress && *probe == 0x7fff0000UL);
        CHECK(processors == &KeNumberProcessors && *processors == 2);
        CHECK(debugger == &KdDebuggerEnabled && oem == &NlsMbOemCodePageTag);
        KdDebuggerEnabled = NlsMbOemCodePageTag = 1;
        CHECK(*debugger == 1 && *oem == 1);
        KdDebuggerEnabled = NlsMbOemCodePageTag = 0;
        CHECK(kernelAddress(NULL, "ntoskrnl.exe", "MmSystemRangeStart", 0) == &MmSystemRangeStart);
        CHECK(kernelAddress(NULL, "ntoskrnl.exe", "HalDispatchTable", 0) == HalDispatchTable);
        CHECK(kernelAddress(NULL, "hal.dll", "MmUserProbeAddress", 0) == NULL);
        CHECK(kernelAddress(r, "hal.dll", "MmUserProbeAddress", 0) == NULL && systemLookups == before);
    }
    /* Below hal.dll's first name, only a name every 2000 catalog has is
     * asked: CmRegisterCallback answers NULL without asking the system. */
    systemLookups = systemFaults = 0;
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "CmRegisterCallback", 0) == NULL && systemLookups == 0);
    CHECK(kernelAddress(NULL, "hal.dll", "AbsentName", 0) == NULL && systemLookups == 0);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "DbgPrint", 0) == (PVOID)0x1300 && systemLookups == 1);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "ExAcquireFastMutex", 0) == NULL && systemLookups == 2);
    CHECK(systemFaults == 0);
}
#endif

static DRIVER_OBJECT object;
static UNICODE_STRING path;

static void fresh(void)
{
    memset(&object, 0, sizeof(object));
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\Services\\adopted");
    imageBuffer = NULL;
    targetStatus = STATUS_SUCCESS;
    targetCalls = 0;
    targetUnload = NULL;
    targetUnloadCalls = 0;
    bindResult = WKPB_OK;
    bindModule[0] = bindName[0] = 0;
    bindOrdinal = 0;
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
    indeterminateKs = unloadLeases = 0;
    addTraces = startTraces = surpriseTraces = removeTraces = 0;
    removeCallbacks = removeReturns = 0;
    targetAdd = NULL;
    targetPnp = NULL;
#else
    setLookupArg = NULL;
    setOptionsArg = 99;
    setLookupSeq = setOptionsSeq = initSeq = 0;
    seq = 0;
    initStatus = STATUS_SUCCESS;
    optType = REG_DWORD;
    optDataLength = 4;
    optData[0] = 1; optData[1] = optData[2] = optData[3] = 0;
    optPresent = 1;
    optKeyPresent = 1;
    InitSafeBootMode = 0;
    supplementFrozen = 0;
#endif
    dbgCalls = 0;
    lastDbg[0] = 0;
    registryOpened = 0;
    Wk120TestEntryRva = 0x1000;
#ifdef WKW120_AVS
    avsBinds = 0;
    memset(bindKsNames, 0, sizeof(bindKsNames));
#endif
    clearExtensions();
}

#ifndef WKW120_9X
static void dropMapping(void)
{
    CHECK(imageBuffer != NULL);
    ExFreePool(imageBuffer);
    CHECK(imageBuffer == NULL);
}

static void optionAndSafeModeCases(void)
{
    ULONG mode;
    int before = allocations;
    puts("option_read_and_safe_mode_turn_it_off");
    fresh();
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(setOptionsArg == 1 && targetCalls == 1);
    CHECK(bindCount == 4 && bindOption);  /* the option names bound with it */
    CHECK(setLookupSeq && setLookupSeq < setOptionsSeq && setOptionsSeq < initSeq);
    CHECK(setLookupArg == (PVOID)MmGetSystemRoutineAddress);
    CHECK(object.DriverUnload == NULL && imageBuffer != NULL && !targetUnloadCalls);
    dropMapping();
    /* A REG_DWORD 0 off. */
    fresh(); optData[0] = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    CHECK(bindCount == 3 && !bindOption);
    dropMapping();
    /* A REG_DWORD 2 off. */
    fresh(); optData[0] = 2;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* A REG_SZ off. */
    fresh(); optType = REG_SZ; optDataLength = 4;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* A REG_BINARY of four bytes off, though its bytes read 1. */
    fresh(); optType = REG_BINARY; optDataLength = 4;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* An absent value off. */
    fresh(); optPresent = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* An absent key off. */
    fresh(); optKeyPresent = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* Safe Mode turns the option off whatever the setting. */
    for (mode = 1; mode <= 3; ++mode) {
        fresh(); InitSafeBootMode = mode;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
        CHECK(bindCount == 3 && !bindOption);
        dropMapping();
    }
    CHECK(allocations == before);
}

static void initializeFailureCases(void)
{
    int before = allocations;
    puts("initialize_failure_ends_driver_entry_with_nothing_mapped");
    fresh();
    initStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
    CHECK(registryOpened == 0 && allocations == before && imageBuffer == NULL);
    CHECK(setLookupSeq && setLookupSeq < setOptionsSeq && setOptionsSeq < initSeq);
}
#endif

static void bindRefusedCases(void)
{
    int before = allocations;
    puts("a_name_no_resolver_answers_is_refused_naming_it");
    fresh();
    bindResult = WKPB_UNRESOLVED;
    strcpy(bindModule, "ntoskrnl.exe");
    strcpy(bindName, "NoneName");
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(strstr(lastDbg, "NoneName") != NULL && strstr(lastDbg, "ntoskrnl.exe") != NULL);
    CHECK(allocations == before && imageBuffer == NULL);
}

static void targetFailureCases(void)
{
    int before = allocations;
    puts("target_driver_entry_failure_frees_the_mapping");
    fresh();
    targetStatus = STATUS_UNSUCCESSFUL;
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
#endif
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
#endif
    CHECK(allocations == before && imageBuffer == NULL);
    CHECK(object.DriverUnload == NULL);
}

static void unloadCases(void)
{
    int before = allocations;
    puts("unload_wrap_calls_the_target_then_frees_the_mapping");
    fresh();
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverUnload != NULL && object.DriverUnload != targetUnloadFn);
    CHECK(imageBuffer != NULL && targetUnloadCalls == 0);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && imageBuffer == NULL);
    /* A NULL unload stays NULL and the mapping is kept. */
    fresh();
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverUnload == NULL && imageBuffer != NULL);
    CHECK(allocations != before);       /* the mapping is still held */
    ExFreePool(imageBuffer); imageBuffer = NULL;
    CHECK(allocations == before);
}

static void twoDriverObjectsCases(void)
{
    DRIVER_OBJECT other;
    int before = allocations;
    puts("two_driver_objects_keep_their_state_apart");
    fresh();
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
#endif
    targetUnload = targetUnloadFn;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS);
    /* Both share the stub's unload; each keeps its own extension and mapping. */
    CHECK(object.DriverUnload != NULL && other.DriverUnload == object.DriverUnload);
    CHECK(IoGetDriverObjectExtension(&object, &Wk120ExtensionId) !=
          IoGetDriverObjectExtension(&other, &Wk120ExtensionId));
    CHECK(allocations == before + 2);
#ifdef WKW120_9X
    CHECK(activeLeases == 2);
#endif
    /* Unloading one leaves the other's mapping in place. */
    other.DriverUnload(&other);
    CHECK(allocations == before + 1);
#ifdef WKW120_9X
    CHECK(activeLeases == 1);
#endif
    object.DriverUnload(&object);
    CHECK(allocations == before);
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
#endif
}

#ifndef WKW120_9X
/* Two adopted drivers sharing one supplement: the second binds by the
 * setting the supplement froze at the first's load, whatever the registry
 * says by then, both ways. */
static void frozenOptionCases(void)
{
    DRIVER_OBJECT other;
    puts("a_later_load_binds_by_the_supplements_frozen_option");
    fresh();                                /* the option on at the first load */
    targetUnload = targetUnloadFn;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && supplementFrozen == 2 && bindOption);
    optData[0] = 0;                         /* turned off before the second */
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    CHECK(bindCount == 4 && bindOption);    /* still in force: bound */
    other.DriverUnload(&other);
    object.DriverUnload(&object);
    destroyDriverObject(&other);
    destroyDriverObject(&object);
    fresh();                                /* the option off at the first load */
    targetUnload = targetUnloadFn;
    optData[0] = 0;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && supplementFrozen == 1 && !bindOption);
    optData[0] = 1;                         /* turned on before the second */
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS && setOptionsArg == 1);
    CHECK(bindCount == 3 && !bindOption);   /* not in force: not bound */
    other.DriverUnload(&other);
    object.DriverUnload(&object);
    destroyDriverObject(&other);
    destroyDriverObject(&object);
}
#endif

static void reloadCases(void)
{
    puts("a_later_start_maps_afresh");
    fresh();
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    object.DriverUnload(&object);
    destroyDriverObject(&object);        /* the system destroys the driver object */
    targetCalls = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(targetCalls == 1 && imageBuffer != NULL);
    object.DriverUnload(&object);
    CHECK(imageBuffer == NULL);
}

#ifdef WKW120_AVS
static void avsGroupCases(void)
{
    puts("a complete native KS group stays native, a partial one binds privately or refuses");
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
    CHECK(boundKs[0] == (PVOID)Wk120FixtureInitialize && Wk120NativeInitialize == (WK120_KS_INITIALIZE)0x1101);
#else
    CHECK(boundKs[0] == (PVOID)0x1101);
#endif
    CHECK(boundKs[1] == (PVOID)0x1102);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);
#ifdef WKW120_9X
    CHECK(unloadLeases == 2 && activeLeases == 0);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    bindKsNames[2] = "KsGetParent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 2 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == (PVOID)0x2202 && boundKs[2] == (PVOID)0x2203);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);
#ifdef WKW120_9X
    CHECK(unloadLeases == 2 && activeLeases == 0);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    bindKsNames[2] = "KsUnknown";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 2);
    CHECK(!targetCalls && !imageBuffer && strstr(lastDbg, "KsUnknown"));

    fresh();
    bindKsNames[0] = "KsGetParent";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 2);
    CHECK(!targetCalls && !imageBuffer && strstr(lastDbg, "KsInitializeDriver"));

    fresh();
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    indeterminateKs = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && activeLeases == 0 && strstr(lastDbg, "KsGetParent"));
#else
    bindKsNames[0] = "KsGetParent";
    InitSafeBootMode = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !bindOption);
#endif

    fresh();
    bindResult = WKPB_UNRESOLVED;
    strcpy(bindModule, "ks.sys");
    bindOrdinal = 12;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer);
}
#endif

#ifdef WKW120_9X
static DEVICE_OBJECT nativeDevice = { &object };
static IRP nativeIrp;

static NTSTATUS fakeNativeAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    CHECK(driver == &object && pdo == &nativeDevice && addTraces == 1);
    return STATUS_UNSUCCESSFUL;
}

static NTSTATUS fakeNativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &nativeDevice && irp == &nativeIrp && startTraces == 1);
    if (irp->MinorFunction == IRP_MN_SURPRISE_REMOVAL) CHECK(surpriseTraces == 1 && removeTraces == 0);
    if (irp->MinorFunction == IRP_MN_REMOVE_DEVICE) CHECK(surpriseTraces == 1 && removeTraces == 1);
    return irp->MinorFunction == IRP_MN_START_DEVICE ? 0x103 : STATUS_UNSUCCESSFUL;
}

#ifdef WK_AVS_QEMU_KS_START
static int ksLockCalls;
static int caller, otherCaller;
static PVOID currentThread = &caller;
static KSDEVICE nativeKsDevice, otherKsDevice;
static const KSDEVICE_DESCRIPTOR *nativeDescriptor;

static PVOID NTAPI fakeCurrentThread(VOID) { return currentThread; }
static VOID NTAPI fakeInitializeLock(PKSPIN_LOCK lock) { *lock = 0; }

static KIRQL FASTCALL fakeAcquireLock(PKSPIN_LOCK lock)
{
    CHECK(!*lock);
    *lock = 1;
    return 0;
}

static VOID FASTCALL fakeReleaseLock(PKSPIN_LOCK lock, KIRQL old)
{
    CHECK(*lock && !old);
    *lock = 0;
}

static PVOID WK_CDECL fakeStartOps(const char *name)
{
    static const WK_AVS_START_OPS ops = {
        fakeCurrentThread, fakeInitializeLock, fakeAcquireLock, fakeReleaseLock
    };
    return !strcmp(name, "WkAvsFixtureStartOps") ? (PVOID)&ops : NULL;
}

static VOID __stdcall fakeKsLock(PKSDEVICE device)
{
    CHECK(device == &nativeKsDevice || device == &otherKsDevice);
    ++ksLockCalls;
}

static NTSTATUS NTAPI fakeKsInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING registry,
                                      const KSDEVICE_DESCRIPTOR *descriptor)
{
    CHECK(driver == &object && registry == &path);
    nativeDescriptor = descriptor;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI fakeKsStart(PKSDEVICE device, PIRP irp,
                                 PCM_RESOURCE_LIST translated, PCM_RESOURCE_LIST untranslated)
{
    CHECK(device == &nativeKsDevice && irp == &nativeIrp);
    CHECK(translated == &object && untranslated == &nativeDevice);
    Wk120TraceAcquire(device);
    Wk120TraceAcquire(&otherKsDevice);
    Wk120TraceRelease(&otherKsDevice);
    currentThread = &otherCaller;
    Wk120TraceAcquire(device);
    Wk120TraceRelease(device);
    currentThread = &caller;
    Wk120TraceRelease(device);
    return STATUS_UNSUCCESSFUL;
}

static int targetRemoves;

static VOID NTAPI fakeKsRemove(PKSDEVICE device, PIRP irp)
{
    CHECK(device == &nativeKsDevice && irp == &nativeIrp);
    CHECK(irp->MinorFunction == IRP_MN_REMOVE_DEVICE && removeCallbacks == 1 && !removeReturns);
    ++targetRemoves;
}

static NTSTATUS fakeKsRemovePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &nativeDevice && irp == &nativeIrp);
    CHECK(irp->MinorFunction == IRP_MN_REMOVE_DEVICE && !surpriseTraces && removeTraces == 1);
    nativeDescriptor->Dispatch->Remove(&nativeKsDevice, irp);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI fakeKsQuery(PKSDEVICE device, PIRP irp)
{
    (void)device;
    (void)irp;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS __stdcall fakeKsFactory(PDEVICE_OBJECT device, const VOID *descriptor,
    PWSTR reference, PVOID security, ULONG flags, WK120_KS_FACTORY_POWER sleep,
    WK120_KS_FACTORY_POWER wake, PVOID *factory)
{
    CHECK(device == &nativeDevice && descriptor == &nativeIrp && reference == imageName);
    CHECK(security == &object && flags == 9 && !sleep && !wake);
    *factory = device;
    return STATUS_UNSUCCESSFUL;
}

static void nativeKsTraceCases(void)
{
    KSDEVICE_DISPATCH dispatch = { .Start = fakeKsStart, .Remove = fakeKsRemove };
    KSDEVICE_DESCRIPTOR descriptor = { .Dispatch = &dispatch };
    WK_AVS_9X_API provider = { .PrivateKs = fakeStartOps, .Log = log9x };
    size_t legacyBytes = offsetof(KSDEVICE_DISPATCH, QueryInterface);
    void *legacyDispatch = malloc(legacyBytes);
    WK120_STATE *state;
    WK120_KS_DEVICE_LOCK lock;
    WK120_KS_INITIALIZE initialize;
    WK120_KS_FACTORY create;
    PVOID factory = NULL;
    fresh();
    state = Wk120Alloc(&object);
    CHECK(state);
    state->api = &provider;
    nativeKsDevice.FunctionalDeviceObject = &nativeDevice;
    otherKsDevice.FunctionalDeviceObject = &nativeDevice;
    ksLockCalls = 0;
    lock = (WK120_KS_DEVICE_LOCK)Wk120NativeKsAddress("KS.SYS", "KsAcquireDevice", (PVOID)fakeKsLock);
    CHECK(lock == Wk120TraceAcquire);
    lock(&nativeKsDevice);
    lock = (WK120_KS_DEVICE_LOCK)Wk120NativeKsAddress("KS.SYS", "KsReleaseDevice", (PVOID)fakeKsLock);
    CHECK(lock == Wk120TraceRelease);
    lock(&nativeKsDevice);
    CHECK(ksLockCalls == 2);
    initialize = (WK120_KS_INITIALIZE)Wk120NativeKsAddress("KS.SYS", "KsInitializeDriver", (PVOID)fakeKsInitialize);
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS);
    CHECK(nativeDescriptor != &descriptor && nativeDescriptor->Dispatch != &dispatch);
    CHECK(nativeDescriptor->Dispatch->Start == Wk120FixtureStart && dispatch.Start == fakeKsStart);
    CHECK(nativeDescriptor->Dispatch->Remove == Wk120FixtureRemove && dispatch.Remove == fakeKsRemove);
    CHECK(nativeDescriptor->Dispatch->Start(&nativeKsDevice, &nativeIrp, &object, &nativeDevice) == STATUS_UNSUCCESSFUL);
    CHECK(ksLockCalls == 6 && !Wk120Get(&object)->starts);
    Wk120TraceAcquire(&nativeKsDevice);
    Wk120TraceRelease(&nativeKsDevice);
    CHECK(ksLockCalls == 8);
    object.MajorFunction[IRP_MJ_PNP] = fakeKsRemovePnp;
    Wk120TraceNativePnp(&object, state);
    targetRemoves = removeTraces = removeCallbacks = removeReturns = 0;
    nativeIrp.MinorFunction = IRP_MN_REMOVE_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_SUCCESS);
    CHECK(removeTraces == 1 && removeCallbacks == 1 && removeReturns == 1 && targetRemoves == 1);
    if (legacyDispatch) {
        memcpy(legacyDispatch, &dispatch, legacyBytes);
        descriptor.Dispatch = legacyDispatch;
        Wk120Get(&object)->dispatch.QueryInterface = fakeKsQuery;
        CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS &&
              !nativeDescriptor->Dispatch->QueryInterface);
        free(legacyDispatch);
        descriptor.Dispatch = &dispatch;
    } else CHECK(legacyDispatch);
    descriptor.Version = KSDEVICE_DESCRIPTOR_VERSION_2;
    dispatch.QueryInterface = fakeKsQuery;
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS && nativeDescriptor != &descriptor);
    CHECK(nativeDescriptor->Version == KSDEVICE_DESCRIPTOR_VERSION_2);
    CHECK(nativeDescriptor->Dispatch->Start == Wk120FixtureStart);
    CHECK(nativeDescriptor->Dispatch->Remove == Wk120FixtureRemove);
    CHECK(nativeDescriptor->Dispatch->QueryInterface == fakeKsQuery);
    descriptor.Version++;
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS && nativeDescriptor == &descriptor);
    create = (WK120_KS_FACTORY)Wk120NativeKsAddress("KS.SYS", "KsCreateFilterFactory", (PVOID)fakeKsFactory);
    CHECK(create == Wk120TraceFactory);
    CHECK(create(&nativeDevice, &nativeIrp, imageName, &object, 9, NULL, NULL, &factory) == STATUS_UNSUCCESSFUL);
    CHECK(factory == &nativeDevice);
    CHECK(Wk120NativeKsAddress("hal.dll", "KsAcquireDevice", (PVOID)fakeKsLock) == (PVOID)fakeKsLock);
    CHECK(!Wk120NativeKsAddress("KS.SYS", "KsReleaseDevice", NULL));
    clearExtensions();
}
#endif

static void nativePnpCases(void)
{
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    targetAdd = fakeNativeAdd;
    targetPnp = fakeNativePnp;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverExtension->AddDevice == Wk120NativeAddDevice);
    CHECK(object.DriverExtension->AddDevice(&object, &nativeDevice) == STATUS_UNSUCCESSFUL);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == Wk120NativePnp);
    nativeIrp.MinorFunction = IRP_MN_START_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == 0x103);
    nativeIrp.MinorFunction = 1;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    CHECK(surpriseTraces == 0 && removeTraces == 0);
    nativeIrp.MinorFunction = IRP_MN_SURPRISE_REMOVAL;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    nativeIrp.MinorFunction = IRP_MN_REMOVE_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    CHECK(addTraces == 1 && startTraces == 1 && surpriseTraces == 1 && removeTraces == 1);
    object.DriverUnload(&object);

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    targetAdd = fakeNativeAdd;
    targetPnp = fakeNativePnp;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverExtension->AddDevice == fakeNativeAdd);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == fakeNativePnp);
    object.DriverUnload(&object);
}
#endif

#ifdef WK_AVS_QEMU_WPP
static void fixtureWmiCases(void)
{
    WK120_WMI_REGISTER reg;
#ifdef WKW120_9X
    WK120_STATE state = {0};
    WK120_AVS_BIND bind = {0};
    state.api = WkAvs9xApi(WK_AVS_9X_ABI);
    bind.State = &state;
    reg = (WK120_WMI_REGISTER)native9x(&bind, "NTOSKRNL.EXE", "IoWMIRegistrationControl", 0);
#else
    reg = (WK120_WMI_REGISTER)kernelAddress(NULL, "NTOSKRNL.EXE", "IoWMIRegistrationControl", 0);
#endif
    CHECK(reg == Wk120FixtureWmiRegister);
    if (reg != Wk120FixtureWmiRegister) return;
    CHECK(reg(NULL, WK_WMI_FLAG_CALLBACK | 1) == STATUS_NOT_SUPPORTED);
    CHECK(reg(NULL, WK_WMI_FLAG_CALLBACK | 2) == STATUS_NOT_SUPPORTED);
    CHECK(wmiCalls == 0);
    CHECK(reg(&wmiDevice, 1) == STATUS_UNSUCCESSFUL);
    CHECK(wmiCalls == 1);
    CHECK(!Wk120FixtureWmiAddress("NTOSKRNL.EXE", "IoWMIRegistrationControl", NULL));
    CHECK(Wk120FixtureWmiAddress("hal.dll", "IoWMIRegistrationControl", (PVOID)fakeWmiRegister) ==
          (PVOID)fakeWmiRegister);
}
#endif

int main(void)
{
#if defined(WKW120_9X)
    const char *suite = "avstream_stub9x_test";
#elif defined(WKW120_AVS)
    const char *suite = "avstream_stub_test";
#else
    const char *suite = "wkw120stub_test";
#endif

#ifndef WKW120_9X
    resolverCases();
    step3StaticGate();
    optionAndSafeModeCases();
    initializeFailureCases();
#endif
#ifdef WK_AVS_QEMU_WPP
    fixtureWmiCases();
#endif
    bindRefusedCases();
    targetFailureCases();
    unloadCases();
    twoDriverObjectsCases();
#ifndef WKW120_9X
    frozenOptionCases();
#endif
    reloadCases();
#ifdef WKW120_AVS
    avsGroupCases();
#endif
#ifdef WKW120_9X
    nativePnpCases();
#ifdef WK_AVS_QEMU_KS_START
    nativeKsTraceCases();
#endif
    CHECK(activeLeases == 0);
#endif
    CHECK(allocations == 0);
    if (failures) { printf("%s: %d checks, %d failures\n", suite, checks, failures); return 1; }
    printf("%s: %d checks passed\n", suite, checks);
    return 0;
}
