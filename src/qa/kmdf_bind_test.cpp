/*
 * kmdf_bind_test.cpp - host cases of the KMDF library's bind checks, run on
 * the library's own bind routines (build/kmdf_bind_lib.cpp, copied from the
 * imported source by qa/kmdf_bind_extract.py).
 *
 * Design record 0101, section 3, items 4 and 5, and section 12: a 1.9 client
 * (396 entries) and a 1.11 client (432) bound and their tables filled; a 1.13
 * client (438) refused by the minor check before any write; counts that are
 * not a released size refused; after each refusal the client's table and the
 * library's state unchanged; the count switch's other released sizes taken
 * through the copy routine alone; the CLIENT_INFO of commit d9c6040 (its size
 * and its registry path read for the client's verifier options).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "kmdf_bind_lib.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

/* The library's tables: every slot a distinct value, the verifier's apart. */
WDFVERSION WdfVersion, VfWdfVersion;
extern "C" {
WDF_LIBRARY_INFO WdfLibraryInfo = {
    sizeof(WDF_LIBRARY_INFO),
    WDF_LIBRARY_COMMISSION, WDF_LIBRARY_DECOMMISSION,
    WDF_LIBRARY_REGISTER_CLIENT, WDF_LIBRARY_UNREGISTER_CLIENT,
    { __WDF_MAJOR_VERSION, __WDF_MINOR_VERSION, __WDF_BUILD_NUMBER }
};
}
ULONG WdfLdrDbgPrintOn;
HANDLE Microsoft_Windows_DriverFrameworks_KernelMode_PerformanceHandle;
HOST_LIBRARY_GLOBALS FxLibraryGlobals;

static FX_DRIVER_GLOBALS Globals;
static unsigned Allocations, Events, Mismatches, Opens, Closes, Locks;
static unsigned Commissions, Decommissions, IfrStops, Unlocks;
HOST_OS_VERSION gOsVersion;
static unsigned ServiceCloses, ParametersCloses;
static NTSTATUS LastEventCode, LastEventStatus;
static ULONG RegistryOptions;
static BOOLEAN HaveOptions;
static const WCHAR *OpenedPaths[2];

void HostAssertFailed(const char *text, const char *file, int line)
{
    fprintf(stderr, "%s:%d: ASSERT failed: %s\n", file, line, text);
    exit(EXIT_FAILURE);
}

void DbgBreakPoint(void)
{
    CHECK(!"break-in reached on the host");
}

static size_t WideLength(const WCHAR *source)
{
    size_t length = 0;
    while (source[length]) ++length;
    return length;
}

void RtlInitUnicodeString(PUNICODE_STRING target, const WCHAR *source)
{
    size_t length = WideLength(source) * sizeof(WCHAR);

    target->Length = (USHORT)length;
    target->MaximumLength = (USHORT)(length + sizeof(WCHAR));
    target->Buffer = (PWCH)source;
}

NTSTATUS RtlStringCchPrintfW(PWSTR buffer, size_t count, const WCHAR *format, ...)
{
    char asciiFormat[80], result[80];
    va_list arguments;
    size_t i, length = WideLength(format);
    int written;

    CHECK(length < sizeof(asciiFormat));
    for (i = 0; i <= length; ++i) {
        CHECK(format[i] <= 0x7f);
        asciiFormat[i] = (char)format[i];
    }
    va_start(arguments, format);
    written = vsnprintf(result, sizeof(result), asciiFormat, arguments);
    va_end(arguments);
    if (written < 0 || (size_t)written >= count || (size_t)written >= sizeof(result))
        return STATUS_INVALID_PARAMETER;
    for (i = 0; i <= (size_t)written; ++i)
        buffer[i] = (WCHAR)result[i];
    return STATUS_SUCCESS;
}

VOID GetNameFromPath(PCUNICODE_STRING path, PUNICODE_STRING name)
{
    *name = *path;
}

VOID ReportDdiFunctionCountMismatch(PCUNICODE_STRING, ULONG, ULONG)
{
    ++Mismatches;
}

VOID LibraryLogEvent(PDRIVER_OBJECT, NTSTATUS code, NTSTATUS finalStatus, PWSTR insertion,
                     PVOID raw, USHORT rawLength)
{
    const ULONG *values = (const ULONG *)raw;

    CHECK(rawLength == 4 * sizeof(ULONG) && values[2] == __WDF_MAJOR_VERSION &&
          values[3] == __WDF_MINOR_VERSION);
    static const WCHAR suffix[] = L"Kmdf Lib. Version: 1.11";
    size_t length = WideLength(insertion), suffixLength = WideLength(suffix);

    CHECK(length >= suffixLength &&
          memcmp(insertion + length - suffixLength, suffix, sizeof(suffix)) == 0);
    ++Events;
    LastEventCode = code;
    LastEventStatus = finalStatus;
}

PWDF_DRIVER_GLOBALS FxAllocateDriverGlobals(VOID)
{
    CHECK(Allocations == 0);
    ++Allocations;
    memset(&Globals, 0, sizeof(Globals));
    return &Globals.Public;
}

PFX_DRIVER_GLOBALS GetFxDriverGlobals(PWDF_DRIVER_GLOBALS globals)
{
    CHECK(globals == &Globals.Public);
    return &Globals;
}

VOID LockVerifierSection(PFX_DRIVER_GLOBALS globals, PCUNICODE_STRING)
{
    CHECK(globals == &Globals);
    ++Locks;
}

VOID EventRegisterMicrosoft_Windows_DriverFrameworks_KernelMode_Performance(VOID)
{
}

static BOOLEAN Same(PCUNICODE_STRING name, const WCHAR *text)
{
    return name->Length == WideLength(text) * sizeof(WCHAR) &&
           memcmp(name->Buffer, text, name->Length) == 0;
}

static const WCHAR ServicePath[] =
    L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Client";
static int ServiceKey, ParametersKey;

NTSTATUS FxRegKey::_OpenKey(HANDLE root, PCUNICODE_STRING path, HANDLE *key, ACCESS_MASK access)
{
    CHECK(access == KEY_READ && Opens < 2);
    if (root == NULL) {
        CHECK(Same(path, ServicePath));
        *key = &ServiceKey;
    } else {
        CHECK(root == &ServiceKey && Same(path, L"Parameters\\Wdf"));
        *key = &ParametersKey;
    }
    OpenedPaths[Opens++] = path->Buffer;
    return STATUS_SUCCESS;
}

NTSTATUS FxRegKey::_QueryULong(HANDLE key, PCUNICODE_STRING name, PULONG value)
{
    CHECK(key == &ParametersKey && Same(name, L"EnhancedVerifierOptions"));
    if (!HaveOptions)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *value = RegistryOptions;
    return STATUS_SUCCESS;
}

VOID FxRegKey::_Close(HANDLE key)
{
    CHECK(key == &ServiceKey || key == &ParametersKey);
    ++Closes;
    if (key == &ServiceKey)
        ++ServiceCloses;
    else
        ++ParametersCloses;
}

/* Services beneath the extracted callbacks are supplied by the harness. */
NTSTATUS FxLibraryGlobalsCommission(void)
{
    CHECK(!Allocations);
    ++Commissions;
    return STATUS_SUCCESS;
}

VOID FxLibraryGlobalsDecommission(void)
{
    CHECK(!Allocations && !FxLibraryGlobals.InternalTracingInitialized);
    ++Decommissions;
}

VOID RegisterTelemetryProvider(void) {}
VOID UnregisterTelemetryProvider(void) {}
NTSTATUS FxTraceInitialize(void) { return STATUS_SUCCESS; }
VOID TraceUninitialize(void) { CHECK(FxLibraryGlobals.InternalTracingInitialized); }
PFN_RTL_GET_VERSION MmGetSystemRoutineAddress(PUNICODE_STRING) { return NULL; }
VOID GetTriageInfo(void) {}
VOID EventUnregisterMicrosoft_Windows_DriverFrameworks_KernelMode_Performance(void) {}

void HOST_DRIVER::DeleteObject() { CHECK(!"unexpected live driver object"); }
VOID FxDestroy(PFX_DRIVER_GLOBALS) { CHECK(!"unexpected driver destruction"); }
VOID FxIFRStop(PFX_DRIVER_GLOBALS globals) { CHECK(globals == &Globals); ++IfrStops; }
VOID UnlockVerifierSection(PFX_DRIVER_GLOBALS globals) { CHECK(globals == &Globals); ++Unlocks; }

VOID FxFreeDriverGlobals(PWDF_DRIVER_GLOBALS globals)
{
    CHECK(globals == &Globals.Public && Allocations == 1);
    --Allocations;
}

#define CLIENT_SLOTS 460
#define UNTOUCHED ((WDFFUNC)(uintptr_t)0xA5A5A5A5u)

static WDFFUNC Table[CLIENT_SLOTS];
static UNICODE_STRING Path;
static CLIENT_INFO Client;

static WDFFUNC LibraryEntry(ULONG index)
{
#if UINTPTR_MAX > UINT32_MAX
    /* A truncated copy must fail even when all the low bits match. */
    return (WDFFUNC)(uintptr_t)(UINT64_C(0xfffff80000010000) + index);
#else
    return (WDFFUNC)(uintptr_t)(0x10000u + index);
#endif
}

static void Reset(void)
{
    ULONG i;

    for (i = 0; i < CLIENT_SLOTS; ++i)
        Table[i] = UNTOUCHED;
    memset(&Globals, 0xCC, sizeof(Globals));
    Allocations = Events = Mismatches = Opens = Closes = Locks = 0;
    ServiceCloses = ParametersCloses = 0;
    LastEventCode = LastEventStatus = 0;
    HaveOptions = FALSE;
    RegistryOptions = 0;
    RtlInitUnicodeString(&Path, ServicePath);
    Client.Size = sizeof(CLIENT_INFO);
    Client.RegistryPath = &Path;
}

static WDF_BIND_INFO Bind(ULONG minor, ULONG count)
{
    WDF_BIND_INFO info;

    memset(&info, 0, sizeof(info));
    info.Size = sizeof(info);
    info.Component = (PWCHAR)L"KmdfLibrary";
    info.Version.Major = 1;
    info.Version.Minor = minor;
    info.Version.Build = 0;
    info.FuncCount = count;
    info.FuncTable = Table;
    return info;
}

static void CheckUntouched(ULONG from)
{
    ULONG i;

    for (i = from; i < CLIENT_SLOTS; ++i)
        CHECK(Table[i] == UNTOUCHED);
}

static void CheckCopied(const WDFVERSION *source, ULONG count)
{
    ULONG i;

    for (i = 0; i < count; ++i)
        CHECK(Table[i] == source->Functions.Entry[i]);
    CheckUntouched(count);
}

/* The loader's call: LibraryRegisterClient with *Context the CLIENT_INFO. */
static NTSTATUS Register(WDF_BIND_INFO *info, PWDF_DRIVER_GLOBALS *globals, PVOID *context)
{
    *globals = (PWDF_DRIVER_GLOBALS)(uintptr_t)0xDEAD;
    *context = &Client;
    return WDF_LIBRARY_REGISTER_CLIENT(info, globals, context);
}

static void TestLibraryTables(void)
{
    CHECK(WdfLibraryInfo.Version.Major == 1 && WdfLibraryInfo.Version.Minor == 11);
    CHECK(WdfVersion.FuncCount == 444 && WdfFunctionTableNumEntries == 444);
    CHECK(WdfFunctionTableNumEntries_V1_0 == 383 && WdfFunctionTableNumEntries_V1_1 == 386 &&
          WdfFunctionTableNumEntries_V1_5 == 387 && WdfFunctionTableNumEntries_V1_9 == 396 &&
          WdfFunctionTableNumEntries_V1_11 == 432 && WdfFunctionTableNumEntries_V1_13 == 438 &&
          WdfFunctionTableNumEntries_V1_15 == 444);
    /* The loader and the library share commit d9c6040's two-member form. */
    CHECK(sizeof(CLIENT_INFO) == offsetof(CLIENT_INFO, RegistryPath) + sizeof(PUNICODE_STRING));
    CHECK(offsetof(CLIENT_INFO, Size) == 0 && sizeof(((CLIENT_INFO *)0)->Size) == 4);
    CHECK(offsetof(CLIENT_INFO, RegistryPath) == sizeof(PVOID) &&
          sizeof(CLIENT_INFO) == 2 * sizeof(PVOID));
    if (sizeof(PVOID) == 8) {
        CHECK(sizeof(WDF_LIBRARY_INFO) == 56 && offsetof(WDF_LIBRARY_INFO, Version) == 40);
        CHECK(sizeof(WDFVERSION) == 8 + 444 * 8);
    }
    puts("kmdf_bind_test: library version 1.11, table of 444, released sizes and CLIENT_INFO form passed");
}

static void TestClientsBound(void)
{
    static const ULONG minors[] = { 9, 11 };
    static const ULONG counts[] = { 396, 432 };
    ULONG i;

    for (i = 0; i < 2; ++i) {
        WDF_BIND_INFO info = Bind(minors[i], counts[i]);
        PWDF_DRIVER_GLOBALS globals;
        PVOID context;

        Reset();
        CHECK(Register(&info, &globals, &context) == STATUS_SUCCESS);
        CheckCopied(&WdfVersion, counts[i]);
        CHECK(Allocations == 1 && globals == &Globals.Public);
        CHECK(context == &Globals && Globals.WdfBindInfo == &info);
        /* The CLIENT_INFO's path was read: the client's Parameters\Wdf key. */
        CHECK(Opens == 2 && Closes == 2 && OpenedPaths[0] == Path.Buffer);
        CHECK(ServiceCloses == 1 && ParametersCloses == 1);
        CHECK(Globals.FxEnhancedVerifierOptions == 0 && Events == 0 && Mismatches == 0);
    }
    puts("kmdf_bind_test: a 1.9 client (396) and a 1.11 client (432) bound, tables filled passed");
}

static void TestRefused(void)
{
    static const struct {
        ULONG Minor, Count;
        NTSTATUS Status;
        BOOLEAN Logged;
    } cases[] = {
        { 13, 438, STATUS_OBJECT_TYPE_MISMATCH, TRUE },  /* 1.13: minor above 11 */
        { 15, 444, STATUS_OBJECT_TYPE_MISMATCH, TRUE },
        { 9, 395, STATUS_INVALID_PARAMETER, FALSE },    /* no released size */
        { 9, 397, STATUS_INVALID_PARAMETER, FALSE },
        { 11, 433, STATUS_INVALID_PARAMETER, FALSE },
        { 11, 445, STATUS_INVALID_PARAMETER, FALSE },   /* above the library's table */
        { 11, 0x7fffffff, STATUS_INVALID_PARAMETER, FALSE }
    };
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(cases); ++i) {
        WDF_BIND_INFO info = Bind(cases[i].Minor, cases[i].Count);
        const WDF_BIND_INFO before = info;
        PWDF_DRIVER_GLOBALS globals;
        PVOID context;

        Reset();
        CHECK(Register(&info, &globals, &context) == cases[i].Status);
        CheckUntouched(0);
        CHECK(memcmp(&info, &before, sizeof(info)) == 0);
        CHECK(Allocations == 0 && Opens == 0 && context == NULL && Mismatches == 0);
        if (cases[i].Logged) {
            /* Refused before FxLibraryCommonRegisterClient: globals untouched. */
            CHECK(Events == 1 && LastEventCode == WDFVER_MINOR_VERSION_NOT_SUPPORTED);
            CHECK(LastEventStatus == STATUS_OBJECT_TYPE_MISMATCH);
            CHECK(globals == (PWDF_DRIVER_GLOBALS)(uintptr_t)0xDEAD);
        } else {
            CHECK(Events == 0 && globals == NULL);
        }
    }
    puts("kmdf_bind_test: 1.13 refused by the minor check, unreleased counts refused, "
         "tables and state untouched passed");
}

static void TestCountSwitch(void)
{
    static const ULONG copied[] = { 383, 386, 387, 396, 432, 438 };
    ULONG i;

    /* The count switch alone (below the minor check): every released size
     * up to 1.13 copied, 1.15's 444 given the library's table by pointer. */
    for (i = 0; i < RTL_NUMBER_OF(copied); ++i) {
        WDF_BIND_INFO info = Bind(11, copied[i]);
        PWDF_DRIVER_GLOBALS globals;

        Reset();
        CHECK(FxLibraryCommonRegisterClient(&info, &globals, &Client) == STATUS_SUCCESS);
        CheckCopied(&WdfVersion, copied[i]);
    }
    {
        WDF_BIND_INFO info = Bind(11, 444);
        PWDF_DRIVER_GLOBALS globals;

        Reset();
        CHECK(FxLibraryCommonRegisterClient(&info, &globals, &Client) == STATUS_SUCCESS);
        WDFFUNC *pointer;

        memcpy(&pointer, Table, sizeof(pointer));
        CHECK(pointer == (WDFFUNC *)&WdfVersion.Functions);
        CHECK(sizeof(pointer) == sizeof(Table[0]));
        CheckUntouched(1);
    }
    puts("kmdf_bind_test: the count switch's released sizes through the copy routine passed");
}

static void TestClientInfo(void)
{
    static const ULONG sizes[] = { 0, sizeof(CLIENT_INFO) + sizeof(PVOID) };
    WDF_BIND_INFO info;
    PWDF_DRIVER_GLOBALS globals;
    PVOID context;
    ULONG i;

    /* Options read from the client's own key change the table it gets. */
    info = Bind(9, 396);
    Reset();
    HaveOptions = TRUE;
    RegistryOptions = 1;
    CHECK(Register(&info, &globals, &context) == STATUS_SUCCESS);
    CHECK(Globals.FxEnhancedVerifierOptions == 1 && Locks == 1);
    CHECK(Opens == 2 && ServiceCloses == 1 && ParametersCloses == 1);
    CheckCopied(&VfWdfVersion, 396);

    /* A CLIENT_INFO of another size (the later three-member form) or with
     * no path is passed over: the bind succeeds without the client's settings. */
    for (i = 0; i < RTL_NUMBER_OF(sizes) + 2; ++i) {
        info = Bind(11, 432);
        Reset();
        HaveOptions = TRUE;
        RegistryOptions = 1;
        if (i < RTL_NUMBER_OF(sizes))
            Client.Size = sizes[i];
        else if (i == RTL_NUMBER_OF(sizes))
            Path.Length = 0;
        else
            Client.RegistryPath = NULL;
        CHECK(Register(&info, &globals, &context) == STATUS_SUCCESS);
        CHECK(Opens == 0 && Globals.FxEnhancedVerifierOptions == 0 && Locks == 0);
        CheckCopied(&WdfVersion, 432);
        CHECK(context == &Globals);
    }

    /* No CLIENT_INFO at all (ReactOS's loader passes none). */
    info = Bind(11, 432);
    Reset();
    globals = NULL;
    context = NULL;
    CHECK(WDF_LIBRARY_REGISTER_CLIENT(&info, &globals, &context) == STATUS_SUCCESS);
    CHECK(Opens == 0 && context == &Globals && globals == &Globals.Public);
    CheckCopied(&WdfVersion, 432);
    puts("kmdf_bind_test: CLIENT_INFO size, path and the client's verifier options passed");
}

extern "C" {
void WdfLdrTestStart(PWDF_LIBRARY_INFO library);
int WdfLdrTestStop(void);
NTSTATUS WdfVersionBind(PDRIVER_OBJECT driver, PUNICODE_STRING path, PWDF_BIND_INFO bind,
                        PWDF_DRIVER_GLOBALS *globals);
NTSTATUS WdfVersionUnbind(PUNICODE_STRING path, PWDF_BIND_INFO bind, PWDF_DRIVER_GLOBALS globals);
}

static void TestLoaderToLibrary(void)
{
    static const ULONG counts[] = { 396, 432 };
    static const ULONG minors[] = { 9, 11 };

    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
        WDF_BIND_INFO info = Bind(minors[i], counts[i]);
        PWDF_DRIVER_GLOBALS globals = NULL;

        Reset();
        WdfLdrTestStart(&WdfLibraryInfo);
        HaveOptions = TRUE;
        RegistryOptions = FxEnhancedVerifierFunctionTableHookMask;
        CHECK(WdfVersionBind(NULL, &Path, &info, &globals) == STATUS_SUCCESS);
        CHECK(info.Module && globals == &Globals.Public && Globals.WdfBindInfo == &info);
        CHECK(Allocations == 1 && Opens == 2 && Closes == 2 && Locks == 1);
        CHECK(Commissions == i + 1 && Decommissions == i && FxLibraryGlobals.InternalTracingInitialized);
        CheckCopied(&VfWdfVersion, counts[i]);
        CHECK(WdfVersionUnbind(&Path, &info, globals) == STATUS_SUCCESS);
        CHECK(!info.Module && !Allocations && IfrStops == i + 1 && Unlocks == i + 1);
        CHECK(Decommissions == i + 1 && !FxLibraryGlobals.InternalTracingInitialized);
        CHECK(!WdfLdrTestStop());
    }
    puts("kmdf_bind_test: production loader and extracted commission, bind, unbind and decommission passed");
}

int main(void)
{
    ULONG i;

    WdfVersion.Size = VfWdfVersion.Size = sizeof(WDFVERSION);
    WdfVersion.FuncCount = VfWdfVersion.FuncCount = sizeof(WDFFUNCTIONS) / sizeof(PVOID);
    for (i = 0; i < WdfFunctionTableNumEntries; ++i) {
        WdfVersion.Functions.Entry[i] = LibraryEntry(i);
        VfWdfVersion.Functions.Entry[i] = LibraryEntry(i + 0x1000);
    }
    TestLibraryTables();
    TestClientsBound();
    TestRefused();
    TestCountSwitch();
    TestClientInfo();
    TestLoaderToLibrary();
    return 0;
}
