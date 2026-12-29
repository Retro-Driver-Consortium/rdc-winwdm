/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "probe.h"
#include "wkcc.h"
#include "wdxpversion.h"

static ULONG failures;

#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
static ULONG (__cdecl *debugPrint)(PCSTR, ...);
#endif

static VOID line(const char *text)
{
    const char *p;
    for (p = text; *p; ++p) WkCcOutByte(0xe9, (UCHAR)*p);
    WkCcOutByte(0xe9, '\n');
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
    if (debugPrint) debugPrint("%s\r\n", text);
#endif
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    *out = 0;
    return out;
}

static char *decimal(char *out, ULONG number)
{
    char digits[10];
    unsigned i = 0;
    do {
        digits[i++] = (char)('0' + number % 10);
        number /= 10;
    } while (number);
    while (i) *out++ = digits[--i];
    *out = 0;
    return out;
}

VOID WkProbeLevel(const char *key, ULONG number)
{
    char text[80];
    decimal(append(append(append(text, "WKW69T LEVEL "), key), "="), number);
    line(text);
}

VOID WkProbeDetail(const char *check, const char *key, ULONG value)
{
    char text[128];
    char *out = append(append(append(text, "WKW69T DETAIL "), check), " ");
    decimal(append(append(out, key), "="), value);
    line(text);
}

VOID WkProbeCheck(const char *name, BOOLEAN ok)
{
    char text[96];
    append(append(append(text, "WKW69T "), name), ok ? " ok" : " FAIL");
    if (!ok) ++failures;
    line(text);
}

#if !defined(WK_BASELINE_ONLY) && !defined(WK_RELOAD_ONLY)
static BOOLEAN sp1Text(const WCHAR *text, ULONG count)
{
    static const WCHAR sp[] = L"Service Pack 1";
    ULONG i;
    if (!text || count < 14) return FALSE;
    for (i = 0; i < 14; ++i)
        if (text[i] != sp[i]) return FALSE;
    return TRUE;
}
#endif

#if !defined(WK_BASELINE_ONLY) && defined(WK_LEVEL_ONLY)
static PVOID findRoutine(PWSTR name, USHORT length)
{
    UNICODE_STRING query;
    query.Buffer = name;
    query.Length = length;
    query.MaximumLength = (USHORT)(length + sizeof(WCHAR));
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&query);
}
#endif

#if (defined(WK_LEVEL_ONLY) || defined(WK_BASELINE_ONLY)) && !defined(WK_RELOAD_ONLY)
typedef struct {
    KEVENT Done;
    ULONG Runs;
} LEGACY_WORK;

static VOID NTAPI countLegacyWork(PVOID context)
{
    LEGACY_WORK *work = (LEGACY_WORK *)context;
    ++work->Runs;
    signalEvent(&work->Done);
}
#endif

#ifdef WK_BASELINE_ONLY
static VOID baselineChecks(VOID)
{
    WORK_QUEUE_ITEM item;
    LEGACY_WORK work;
    PHYSICAL_ADDRESS bios;
    volatile UCHAR *rom;
    UCHAR first[8];
    ULONG i;
    BOOLEAN stable;

    work.Runs = 0;
    initEvent(&work.Done);
    ExInitializeWorkItem(&item, countLegacyWork, &work);
    CALL(ExQueueWorkItem, VOID (NTAPI *)(PWORK_QUEUE_ITEM, WORK_QUEUE_TYPE))(&item, DelayedWorkQueue);
    CHECK(ExQueueWorkItem, waitEvent(&work.Done) && work.Runs == 1);

    bios.QuadPart = 0xf0000;
    rom = CALL(MmMapIoSpace, PVOID (NTAPI *)(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE))
        (bios, 4096, MmNonCached);
    stable = rom != NULL;
    if (rom) {
        for (i = 0; i < sizeof(first); ++i) first[i] = rom[i];
        for (i = 0; i < sizeof(first); ++i)
            if (first[i] != rom[i]) stable = FALSE;
        CALL(MmUnmapIoSpace, VOID (NTAPI *)(PVOID, SIZE_T))((PVOID)rom, 4096);
    }
    CHECK(MmMapIoSpace, rom != NULL);
    CHECK(BiosRomStable, stable);
}
#endif

#if defined(WK_LEVEL_ONLY) && !defined(WK_RELOAD_ONLY)
static VOID NTAPI countDeviceWork(PDEVICE_OBJECT device, PVOID context)
{
    (void)device;
    countLegacyWork(context);
}

static VOID levelWorkChecks(PDRIVER_OBJECT driver)
{
    static WCHAR allocateName[] = L"IoAllocateWorkItem";
    static WCHAR queueName[] = L"IoQueueWorkItem";
    static WCHAR freeName[] = L"IoFreeWorkItem";
    ALLOCATE_WORK allocate = (ALLOCATE_WORK)findRoutine(allocateName, sizeof(allocateName) - sizeof(WCHAR));
    QUEUE_WORK queue = (QUEUE_WORK)findRoutine(queueName, sizeof(queueName) - sizeof(WCHAR));
    FREE_WORK freeItem = (FREE_WORK)findRoutine(freeName, sizeof(freeName) - sizeof(WCHAR));
    BOOLEAN found = allocate && queue && freeItem;
    PDEVICE_OBJECT device = NULL;
    LEGACY_WORK work;
    BOOLEAN ran = FALSE;

    WkProbeLevel("legacy_allocate_found", allocate != NULL);
    WkProbeLevel("legacy_queue_found", queue != NULL);
    WkProbeLevel("legacy_free_found", freeItem != NULL);
    work.Runs = 0;
    if (found && CALL(IoCreateDevice, CREATE_DEVICE)
            (driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device) == STATUS_SUCCESS) {
        PIO_WORKITEM item = allocate(device);
        if (item) {
            initEvent(&work.Done);
            queue(item, countDeviceWork, DelayedWorkQueue, &work);
            ran = waitEvent(&work.Done) && work.Runs == 1;
            freeItem(item);
        }
        CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
    }
    WkProbeLevel("legacy_work_runs", work.Runs);
    CHECK(LegacyWorkItem, !found || ran);
}
#endif

#ifdef WK_RELOAD_ONLY
/* WKW69R: the reload of an image still held (record 0083, section 3.3).
 * The rig gives two root devnodes the same image. The first load queues a
 * work item whose callback waits 10 s, deletes its device and fails, so
 * that only the supplement's hold keeps the image after NTKERN.VXD's free.
 * The second devnode's load of the same file must then fail before
 * DriverEntry runs: entries stays 1 in the held image, which the callback
 * reads before it ends with the DONE line. */
static ULONG entries;
static FREE_WORK reloadFree;

static VOID NTAPI reloadWork(PDEVICE_OBJECT device, PVOID context)
{
    LARGE_INTEGER delay;
    char done[48];
    (void)device;
    delay.QuadPart = -100000000;
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (KernelMode, FALSE, &delay);
    WkProbeLevel("reload_entries_seen", entries);
    CHECK(ReloadRefused, entries == 1);
    reloadFree((PIO_WORKITEM)context);
    decimal(append(done, "WKW69T DONE failures="), failures);
    line(done);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    static WCHAR allocateName[] = L"IoAllocateWorkItem";
    static WCHAR queueName[] = L"IoQueueWorkItem";
    static WCHAR freeName[] = L"IoFreeWorkItem";
    ALLOCATE_WORK allocate = (ALLOCATE_WORK)findRoutine(allocateName, sizeof(allocateName) - sizeof(WCHAR));
    QUEUE_WORK queue = (QUEUE_WORK)findRoutine(queueName, sizeof(queueName) - sizeof(WCHAR));
    PDEVICE_OBJECT device = NULL;
    PIO_WORKITEM item = NULL;
    char done[48];

    (void)path;
    reloadFree = (FREE_WORK)findRoutine(freeName, sizeof(freeName) - sizeof(WCHAR));
    WkProbeLevel("reload_entry", ++entries);
    if (entries != 1) {
        /* The old image entered again: the load was not refused. */
        CHECK(ReloadRefused, FALSE);
    } else if (!allocate || !queue || !reloadFree) {
        CHECK(ReloadRoutines, FALSE);
    } else {
        if (CALL(IoCreateDevice, CREATE_DEVICE)
                (driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device) == STATUS_SUCCESS) {
            item = allocate(device);
            if (item) queue(item, reloadWork, DelayedWorkQueue, item);
            CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
        }
        WkProbeLevel("reload_queued", item != NULL);
        if (item) return STATUS_UNSUCCESSFUL;   /* the callback prints the DONE line */
        CHECK(ReloadQueued, FALSE);
    }
    decimal(append(done, "WKW69T DONE failures="), failures);
    line(done);
    return STATUS_UNSUCCESSFUL;
}
#else
#ifdef _WIN64
/* An x64 image reaches its own data RIP-relatively and may have no base relocation at all; the
 * adopting stub's binder places an image at any address and takes only one with a relocation
 * directory (pebind.c). This pointer to the entry is the probe's one absolute address. */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);
static NTSTATUS (NTAPI *volatile WkProbeAnchor)(PDRIVER_OBJECT, PUNICODE_STRING) = DriverEntry;
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    typedef BOOLEAN (NTAPI *WDM_QUERY)(UCHAR, UCHAR);
    WDM_QUERY wdm = CALL(IoIsWdmVersionAvailable, WDM_QUERY);
    BOOLEAN v600 = wdm(6, 0), v601 = wdm(6, 1);
    BOOLEAN v100 = wdm(1, 0), v110 = wdm(1, 0x10), v120 = wdm(1, 0x20);
    char done[48];
#ifndef WK_BASELINE_ONLY
    typedef NTSTATUS (NTAPI *GET_VERSION)(WK_XP_VERSION *);
    typedef BOOLEAN (NTAPI *PS_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *VERIFY)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
#ifdef WK_LEVEL_ONLY
    /* These option-gated names must not prevent DriverEntry from running at
     * the default level, where the work-item lookup is the probe. */
    static WCHAR rtlName[] = L"RtlGetVersion";
    static WCHAR psName[] = L"PsGetVersion";
    static WCHAR verifyName[] = L"RtlVerifyVersionInfo";
    static WCHAR ntName[] = L"PsIsThreadTerminating";
    GET_VERSION getVersion = (GET_VERSION)findRoutine(rtlName, sizeof(rtlName) - sizeof(WCHAR));
    PS_VERSION psVersion = (PS_VERSION)findRoutine(psName, sizeof(psName) - sizeof(WCHAR));
    VERIFY verify = (VERIFY)findRoutine(verifyName, sizeof(verifyName) - sizeof(WCHAR));
    BOOLEAN versionRoutines = getVersion && psVersion && verify;
    static WCHAR ntddiName[] = L"RtlIsNtDdiVersionAvailable";
    static WCHAR spName[] = L"RtlIsServicePackVersionInstalled";
    NTDDI_QUERY ntddi = (NTDDI_QUERY)findRoutine(ntddiName, sizeof(ntddiName) - sizeof(WCHAR));
    NTDDI_QUERY servicePack = (NTDDI_QUERY)findRoutine(spName, sizeof(spName) - sizeof(WCHAR));
#else
    GET_VERSION getVersion = CALL(RtlGetVersion, GET_VERSION);
    PS_VERSION psVersion = CALL(PsGetVersion, PS_VERSION);
    VERIFY verify = CALL(RtlVerifyVersionInfo, VERIFY);
    const BOOLEAN versionRoutines = TRUE;
    NTDDI_QUERY ntddi = CALL(RtlIsNtDdiVersionAvailable, NTDDI_QUERY);
    NTDDI_QUERY servicePack = CALL(RtlIsServicePackVersionInstalled, NTDDI_QUERY);
#endif
    WK_XP_VERSION_EX ver;
    ULONG major = 0, minor = 0, build = 0;
    UNICODE_STRING csd = { 0, 0, NULL };
    /* On the 98 family either tier keeps native WDM reporting. The judge
     * checks this tuple against the requested system and option. */
    BOOLEAN nativeLevel = !v600 && !v110 && !v120;
    BOOLEAN win7, win8, sp1, sp2, rtlText, psText, native6;
    NTSTATUS verifyStatus;
#ifdef WK_LEVEL_ONLY
    BOOLEAN native5, native2000;
#else
    const BOOLEAN native5 = FALSE;
    BOOLEAN vistaSp, win7Sp;
#endif
    NTSTATUS status;
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
    UNICODE_STRING debugName;
    BOOLEAN debuggerAbsent;
#endif

    ver.Basic.Size = sizeof(ver);
    win7 = ntddi && ntddi(0x06010000);
    win8 = ntddi && ntddi(0x06020000);
    status = versionRoutines ? getVersion(&ver.Basic) : STATUS_NOT_SUPPORTED;
    if (versionRoutines) (void)psVersion(&major, &minor, &build, &csd);
    sp1 = servicePack && servicePack(0x06010100);
    sp2 = servicePack && servicePack(0x06010200);
    native6 = v600 && !win7 && NT_SUCCESS(status) && ver.Basic.Major == 6 && !ver.Basic.Minor;
#ifdef WK_LEVEL_ONLY
    /* WKW120 can report an NT 5.x version on 9x, but its lookup never
     * supplies PsIsThreadTerminating. */
    native5 = !v600 && findRoutine(ntName, sizeof(ntName) - sizeof(WCHAR)) != NULL;
    native2000 = native5 && !v120;
#else
    vistaSp = servicePack(0x06000000);
    win7Sp = servicePack(0x06010000);
#endif
    rtlText = NT_SUCCESS(status) && sp1Text(ver.Basic.Csd, 128) && !ver.Basic.Csd[14];
    psText = sp1Text(csd.Buffer, csd.Length / sizeof(WCHAR)) && csd.Length == 28;
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
    debugName.Buffer = L"DbgPrint";
    debugName.Length = 8 * sizeof(WCHAR);
    debugName.MaximumLength = 9 * sizeof(WCHAR);
    debuggerAbsent = CALL(KdRefreshDebuggerNotPresent, QUERY)();
    if (!debuggerAbsent)
        debugPrint = (ULONG (__cdecl *)(PCSTR, ...))CALL(MmGetSystemRoutineAddress,
            PVOID (NTAPI *)(PUNICODE_STRING))(&debugName);
#endif
#endif
#ifdef _WIN64
    (void)WkProbeAnchor;
#endif
    (void)path;
#if defined(WK_BASELINE_ONLY)
    WkProbeLevel("probe", 0);
#elif defined(WK_LEVEL_ONLY)
    WkProbeLevel("probe", 1);
#else
    WkProbeLevel("probe", 2);
#endif
    WkProbeLevel("wdm60", v600);
    WkProbeLevel("wdm61", v601);
    WkProbeLevel("wdm100", v100);
    WkProbeLevel("wdm110", v110);
    WkProbeLevel("wdm120", v120);
#ifdef WK_BASELINE_ONLY
    CHECK(IoIsWdmVersionAvailable, v100 && !v601 && (!v600 || (v110 && v120)));
    (void)driver;
    baselineChecks();
#else
    WkProbeLevel("win7", win7);
    WkProbeLevel("win8", win8);
    WkProbeLevel("win7_sp1", sp1);
    WkProbeLevel("win7_sp2", sp2);
    if (versionRoutines) {
        WkProbeLevel("ps_major", major);
        WkProbeLevel("ps_minor", minor);
        WkProbeLevel("ps_build", build);
        WkProbeLevel("ps_csd_sp1", psText);
    }
    if (NT_SUCCESS(status)) {
        WkProbeLevel("rtl_major", ver.Basic.Major);
        WkProbeLevel("rtl_minor", ver.Basic.Minor);
        WkProbeLevel("rtl_build", ver.Basic.Build);
        WkProbeLevel("rtl_platform", ver.Basic.Platform);
        WkProbeLevel("rtl_sp_major", ver.ServicePackMajor);
        WkProbeLevel("rtl_sp_minor", ver.ServicePackMinor);
        WkProbeLevel("rtl_product", ver.ProductType);
        WkProbeLevel("rtl_csd_sp1", rtlText);
    }
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
    CHECK(IoIsWdmVersionAvailable, v100 && !v601 && (nativeLevel || (v600 && v110 && v120)));
#else
    CHECK(IoIsWdmVersionAvailable, v100 && !v601 && (!v600 || (v110 && v120)));
#endif
    CHECK(RtlIsNtDdiVersionAvailable, !win8 &&
          (native6 ? (ntddi && ntddi(0x06000000)) :
           (win7 == v600 || nativeLevel) && (!win7 || ntddi(0x06010100))));
#ifdef WK_LEVEL_ONLY
    CHECK(RtlIsServicePackVersionInstalled, sp1 == win7 && !sp2);
#else
    WkProbeLevel("vista_sp0", vistaSp);
    WkProbeLevel("win7_sp0", win7Sp);
    CHECK(RtlIsServicePackVersionInstalled, native6 ? (!sp1 && !sp2) :
          (!vistaSp && win7Sp && sp1 && !sp2));
#endif
#ifdef WK_LEVEL_ONLY
    WkProbeLevel("version_routines_found", versionRoutines);
    WkProbeLevel("rtl_get_found", getVersion != NULL);
    WkProbeLevel("ps_get_found", psVersion != NULL);
    WkProbeLevel("rtl_verify_found", verify != NULL);
    /* The w2k-sp3 and w2k-sp4 ntoskrnl.exp catalogs list only PsGetVersion
     * of these three routines, and the 98 family supplement publishes it
     * alone without the option, with the installed version. */
    CHECK(VersionRoutineAvailability, native2000 ? !getVersion && psVersion && !verify :
          versionRoutines || (!v120 && !v600 && !getVersion && !verify));
    if (psVersion && !versionRoutines) {
        (void)psVersion(&major, &minor, &build, NULL);
        WkProbeLevel("ps_major", major);
        WkProbeLevel("ps_minor", minor);
        WkProbeLevel("ps_build", build);
        /* The installed version of Windows 98 First or Second Edition or Me. */
        CHECK(PsGetVersion, native2000 ? major == 5 && minor == 0 && build == 2195 :
              major == 4 && ((minor == 10 && (build == 1998 || build == 2222)) ||
                             (minor == 90 && build == 3000)));
    }
#endif
#ifdef WK_VERSION_STATIC
    {
        static WCHAR wdmName[] = L"IoIsWdmVersionAvailable";
        WDM_QUERY lookupWdm = (WDM_QUERY)findRoutine(wdmName, sizeof(wdmName) - sizeof(WCHAR));
        WK_XP_VERSION_EX direct;
        ULONG directMajor, directMinor, directBuild;
        NTSTATUS directStatus;
        BOOLEAN v105 = wdm(1, 5);
        WkProbeLevel("wdm105", v105);
        CHECK(NativeWdmLookup, lookupWdm && lookupWdm(1, 0) == v100 &&
              lookupWdm(1, 5) == v105 && lookupWdm(1, 0x10) == v110 &&
              lookupWdm(1, 0x20) == v120 && lookupWdm(6, 0) == v600 &&
              lookupWdm(6, 1) == v601);
        direct.Basic.Size = sizeof(direct);
        directStatus = CALL(RtlGetVersion, GET_VERSION)(&direct.Basic);
        (void)CALL(PsGetVersion, PS_VERSION)(&directMajor, &directMinor, &directBuild, NULL);
        WkProbeLevel("direct_ps_major", directMajor);
        WkProbeLevel("direct_ps_minor", directMinor);
        WkProbeLevel("direct_ps_build", directBuild);
        if (NT_SUCCESS(directStatus)) {
            WkProbeLevel("direct_rtl_major", direct.Basic.Major);
            WkProbeLevel("direct_rtl_minor", direct.Basic.Minor);
            WkProbeLevel("direct_rtl_build", direct.Basic.Build);
            WkProbeLevel("direct_rtl_platform", direct.Basic.Platform);
        }
        CHECK(DirectPsGetVersion, versionRoutines && directMajor == major &&
              directMinor == minor && directBuild == build);
        CHECK(DirectRtlGetVersion, NT_SUCCESS(directStatus) && NT_SUCCESS(status) &&
              direct.Basic.Major == ver.Basic.Major && direct.Basic.Minor == ver.Basic.Minor &&
              direct.Basic.Build == ver.Basic.Build && direct.Basic.Platform == ver.Basic.Platform &&
              direct.ServicePackMajor == ver.ServicePackMajor &&
              direct.ServicePackMinor == ver.ServicePackMinor);
        CHECK(DirectRtlVerifyVersionInfo, NT_SUCCESS(directStatus) &&
              CALL(RtlVerifyVersionInfo, VERIFY)(&direct, 0xbf, 0x00209249UL) == STATUS_SUCCESS);
        if (NT_SUCCESS(directStatus)) {
            ++direct.Basic.Major;
            CHECK(VerifyRejectsNewerMajor, verify &&
                  verify(&direct, 0x02, 0x08) == STATUS_REVISION_MISMATCH &&
                  CALL(RtlVerifyVersionInfo, VERIFY)(&direct, 0x02, 0x08) == STATUS_REVISION_MISMATCH);
        }
    }
#endif
    if (versionRoutines) {
        /* The NT 5.x arm reads the rig's bases: 2000 Professional and XP (product type 1),
         * XP x64 (1) and Server 2003 standalone (3). A domain controller (2) or 2000 Server
         * would fail here; no reading uses one. */
        CHECK(RtlGetVersion, NT_SUCCESS(status) && ver.Basic.Platform == 2 && !ver.ServicePackMinor &&
            (native6 ? ver.ProductType == 1 && ver.Basic.Major == 6 && ver.Basic.Minor == 0 &&
                       ((ver.Basic.Build == 6000 && !ver.ServicePackMajor) || (ver.Basic.Build == 6001 && ver.ServicePackMajor == 1) ||
                        (ver.Basic.Build == 6002 && ver.ServicePackMajor == 2)) :
             native5 ? ver.Basic.Major == 5 &&
                       (ver.Basic.Minor == 2 && ver.Basic.Build == 3790 ?
                        ver.ProductType == 3 || (sizeof(PVOID) == 8 && ver.ProductType == 1) :
                        sizeof(PVOID) == 4 && ver.ProductType == 1 &&
                        ((ver.Basic.Minor == 0 && ver.Basic.Build == 2195) ||
                         (ver.Basic.Minor == 1 && ver.Basic.Build == 2600))) :
             ver.ProductType == 1 && ver.ServicePackMajor == win7 &&
            (win7 ? ver.Basic.Major == 6 && ver.Basic.Minor == 1 && ver.Basic.Build == 7601 && rtlText :
             ver.Basic.Major == 5 &&
             (((v120 || nativeLevel) && ver.Basic.Minor == 1 && ver.Basic.Build == 2600) ||
              (!v120 && ver.Basic.Minor == 0 && ver.Basic.Build == 2195)))));
        CHECK(PsGetVersion, NT_SUCCESS(status) && major == ver.Basic.Major && minor == ver.Basic.Minor &&
            build == ver.Basic.Build && (native6 || native5 || psText == win7));
        verifyStatus = NT_SUCCESS(status) ? verify(&ver, 0xbf, 0x00209249UL) : status;
        if (native6 || native5) WkProbeLevel("verify_status", (ULONG)verifyStatus);
        if ((native6 || native5) && NT_SUCCESS(status)) {
            /* NT 5.x and Vista can answer revision mismatch for the whole record they just gave.
             * Compare fields separately using VER_EQUAL as documented for RtlVerifyVersionInfo. */
            static const struct { ULONG types; ULONG low; const char *name; } plan[] = {
                { 0x01, 0x00000001UL, "verify_minor" }, { 0x02, 0x00000008UL, "verify_major" },
                { 0x04, 0x00000040UL, "verify_build" }, { 0x08, 0x00000200UL, "verify_platform" },
                { 0x10, 0x00001000UL, "verify_sp_minor" }, { 0x20, 0x00008000UL, "verify_sp_major" },
                { 0x80, 0x00200000UL, "verify_product" }, { 0x03, 0x00000009UL, "verify_major_minor" } };
            ULONG at;
            verifyStatus = STATUS_SUCCESS;
            for (at = 0; at < sizeof(plan) / sizeof(plan[0]); ++at) {
                NTSTATUS one = verify(&ver, plan[at].types, plan[at].low);
                WkProbeLevel(plan[at].name, (ULONG)one);
                /* Vista's own answers (guest reading, SP2): a record equal to its own system is accepted for the major
                 * version, the minor version, the service pack major version and the major with the minor, and
                 * answered STATUS_REVISION_MISMATCH (0xC0000059) for the build, platform, service pack minor and product
                 * type alone. Only major, service pack major and major with minor are judged; the others are levels. */
                if (one && !verifyStatus && (plan[at].types == 0x02 || plan[at].types == 0x20 || plan[at].types == 0x03))
                    verifyStatus = one;
            }
        }
        CHECK(RtlVerifyVersionInfo, verifyStatus == STATUS_SUCCESS);
    }
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
    CHECK(KdRefreshDebuggerNotPresent, debuggerAbsent == TRUE || debuggerAbsent == FALSE);
    WkProbeServices(driver);
#else
    levelWorkChecks(driver);
#endif
#endif
    decimal(append(done, "WKW69T DONE failures="), failures);
    line(done);
    /* These probes have no AddDevice path or persistent state. */
    return STATUS_UNSUCCESSFUL;
}
#endif
