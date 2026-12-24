/* The VMM lifecycle model supplies PnP, timed I/O and scheduler calls.
 * Capture their output and object diagnostics through the production ring.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define main pnplife_main
#ifdef WK_QA_LOG_PORT
#include "vxd_host.h"
VOID modelDebug(PCSTR text);
#endif
#define WkPlatDebug modelDebug
#define WkLoaderMap modelLoaderMap
#include "vmm_pnplife_test.c"
#undef WkLoaderMap
#undef WkPlatDebug
#undef main
#include "wklog.h"

#ifndef WK_CM_TRACE
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
#endif

static const char serial[] = "SERIAL12345";
static const char mac[] = "001122334455";
static const ULONG_PTR imageBase = 0xC1234567UL;

/* The points round the calls into hosted drivers (record 0198), as vxd_pnp.c
 * and vxd_hio.c ask for them. */
volatile int WkHangActive = 1;
static char called[16384];
static int callDepth, callWrong, pumpServes;
VOID WkHangCallBeginOn(PCSTR request, ULONG stack, PCSTR name)
{
    char line[160];
    snprintf(line, sizeof(line), "<%s %lu %s\n", request, (unsigned long)stack, name ? name : "-");
    if (strlen(called) + strlen(line) < sizeof(called)) strcat(called, line);
    ++callDepth;
}
VOID WkHangCallEndOn(PCSTR request, ULONG stack, PCSTR name, NTSTATUS status)
{
    char line[160];
    (void)status;
    snprintf(line, sizeof(line), "<%s %lu %s\n", request, (unsigned long)stack, name ? name : "-");
    if (!strstr(called, line)) ++callWrong;
    line[0] = '>';
    if (strlen(called) + strlen(line) < sizeof(called)) strcat(called, line);
    --callDepth;
}
static BOOLEAN pumpServe(VOID)
{
    ++pumpServes;
    if (WkSchedInPass() || !WkSchedPumpHere()) ++callWrong;
    return TRUE;
}
static int pairInOrder(const char *begin, const char *end)
{
    const char *at = strstr(called, begin);
    return at && strstr(at, end) != NULL;
}

static int nestAfterAppend;

#ifdef WK_QA_LOG_PORT
static char port[65536];
static size_t portBytes;
VOID WkPlatDebugPort(PCSTR text)
{
    size_t bytes;
    if (!text) return;
    bytes = strlen(text);
    CHECK(bytes < sizeof(port) - portBytes);
    if (bytes < sizeof(port) - portBytes) {
        memcpy(port + portBytes, text, bytes + 1);
        portBytes += bytes;
    }
}

VOID WkPlatDebugPair(PCSTR portText, PCSTR ringText)
{
    if (ringText) {
        modelDebug(ringText);
        WkLogWrite(ringText);
    }
    WkPlatDebugPort(portText);
}

static void clearPort(void)
{
    portBytes = 0;
    port[0] = 0;
}
#endif

VOID WkPlatDebug(PCSTR text)
{
#ifdef WK_QA_LOG_PORT
    WkPlatDebugPair(text, text);
#else
    modelDebug(text);
    WkLogWrite(text);
#endif
}

static NTSTATUS NTAPI privacyPnp(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    if (ext(device)->Kind == CHILD_PDO && stack->MinorFunction == IRP_MN_QUERY_ID) {
        if (stack->Parameters.QueryId.IdType == BusQueryInstanceID)
            return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy(serial, 0));
        if (stack->Parameters.QueryId.IdType == BusQueryHardwareIDs)
            return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy("MODEL\\CHILD\\SERIAL12345", 1));
    }
    return modelPnp(device, irp);
}

static NTSTATUS NTAPI privacyEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NTSTATUS status = modelEntry(driver, path);
    if (NT_SUCCESS(status)) driver->MajorFunction[IRP_MJ_PNP] = privacyPnp;
    return status;
}

NTSTATUS WkLoaderMap(const char *path, const UCHAR *file, ULONG size, PUCHAR *base, PULONG handle, PULONG imageSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context)
{
    NTSTATUS status = modelLoaderMap(path, file, size, base, handle, imageSize, entry, imports, missing, note, context);
    *base = (PUCHAR)imageBase;
    *entry = (PVOID)privacyEntry;
    return status;
}

static char ring[WK_LOG_RING_BYTES + 1], saved[WK_LOG_RING_BYTES + 80];
static unsigned long savedLen;
static unsigned long milliseconds(void) { return clockMs; }
static unsigned long disableLogIrq(void) { return WkPlatDisable(); }
static void restoreLogIrq(unsigned long token)
{
    WkPlatRestore(token);
    if (nestAfterAppend) {
        nestAfterAppend = 0;
        CHECK(physicalIf == WK_PLAT_INTERRUPT_FLAG);
        WkLogWrite("NESTED\r\n");
    }
}
static int deleteFile(const char *path) { (void)path; return 1; }
static int renameFile(const char *path, const char *to) { (void)path; (void)to; return 1; }
static int createFile(const char *path, unsigned long *handle)
{
    (void)path;
    *handle = 1;
    savedLen = 0;
    return 1;
}
static int writeFile(unsigned long handle, const void *data, unsigned long bytes, unsigned long *written)
{
    if (handle != 1 || bytes > sizeof(saved) - savedLen - 1) return 0;
    memcpy(saved + savedLen, data, bytes);
    *written = bytes;
    savedLen += bytes;
    saved[savedLen] = 0;
    return 1;
}
static int closeFile(unsigned long handle) { return handle == 1; }
static int missingFile(const char *path) { (void)path; return WK_LOG_FILE_MISSING; }

static int containsFolded(const char *text, const char *word)
{
    size_t bytes = strlen(word);
    for (; *text; ++text)
        if (!strncasecmp(text, word, bytes)) return 1;
    return 0;
}

static void checkPrivate(const char *text)
{
    char pointer[2 * sizeof(PVOID) + 1];
    snprintf(pointer, sizeof(pointer), "%0*lX", (int)(2 * sizeof(PVOID)), (unsigned long)(ULONG_PTR)fA[0]);
    CHECK(strstr(text, serial) == NULL);
    CHECK(strstr(text, "PCI\\VEN_1234&DEV_0001") == NULL);
    CHECK(strstr(text, "MODEL\\CHILD") == NULL);
    CHECK(strstr(text, MEDIA_TEST_ID) == NULL);
    CHECK(strstr(text, "MEDIA\\") == NULL);
    CHECK(strstr(text, "Create_DevNode 0, devnode ") == NULL);
    CHECK(strstr(text, "config callback enter devnode ") == NULL);
    CHECK(strstr(text, "config callback leave devnode ") == NULL);
    CHECK(strstr(text, mac) == NULL);
    CHECK(strstr(text, "00:11:22:33:44:55") == NULL);
    CHECK(!containsFolded(text, "C1234567"));
    if (fA[0]) CHECK(!containsFolded(text, pointer));
    CHECK(strstr(text, "C:\\WINDOWS\\") == NULL);
}

static void checkOutput(void)
{
    static const WK_LOG_FILE_OPS ops = { deleteFile, renameFile, createFile, writeFile, closeFile,
                                         missingFile };
    unsigned long total, got;
    got = WkLogRead(0, ring, sizeof(ring) - 1, &total);
    ring[got] = 0;
    CHECK(got && got == total);
    CHECK(WkLogSave("C:\\WINDOWS\\", &ops));
    /* A wrapped ring saves a loss notice ahead of the retained bytes. */
    CHECK(savedLen >= got && !strcmp(ring, saved + savedLen - got));
    checkPrivate(ring);
    checkPrivate(saved);
}

static PVOID objectExport(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkObjectExports; e->Name; ++e)
        if (!strcmp(e->Name, name)) return e->Address;
    return NULL;
}

static void checkObjectDiagnostics(void)
{
    typedef VOID (NTAPI *ASSERT_FN)(PVOID, PVOID, ULONG, PCHAR);
    typedef VOID (NTAPI *BUG_FN)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR);
    typedef BOOLEAN (NTAPI *HARD_ERROR_FN)(NTSTATUS, PUNICODE_STRING, PVOID);
    typedef ULONG (WK_CDECL *DBG_PRINT_FN)(PCSTR, ...);
    static char macText[] = "00:11:22:33:44:55";
    UNICODE_STRING message;
    ASSERT_FN assertFn = (ASSERT_FN)objectExport("RtlAssert");
    BUG_FN bugFn = (BUG_FN)objectExport("KeBugCheckEx");
    HARD_ERROR_FN hardError = (HARD_ERROR_FN)objectExport("IoRaiseInformationalHardError");
    DBG_PRINT_FN dbgPrint = (DBG_PRINT_FN)objectExport("DbgPrint");

    CHECK(assertFn && bugFn && hardError && dbgPrint);
    if (!assertFn || !bugFn || !hardError || !dbgPrint) return;
    message.Buffer = wideCopy(macText, 0);
    message.Length = (USHORT)(strlen(macText) * sizeof(WCHAR));
    message.MaximumLength = message.Length + sizeof(WCHAR);

    WkLogClear();
#ifdef WK_QA_LOG_PORT
    clearPort();
#endif
    assertFn((PVOID)serial, "C:\\WINDOWS\\driver.c", 42, macText);
    bugFn(0x1e, 0, imageBase, 0, imageBase);
    CHECK(!hardError((NTSTATUS)0xc0000001, &message, NULL));
    dbgPrint("hosted driver diagnostic %s\r\n", serial);
    checkOutput();
    CHECK(strstr(ring, "assertion failed at line 42\r\n"));
    CHECK(strstr(ring, "KeBugCheckEx 0000001E\r\n"));
    CHECK(strstr(ring, "hard error C0000001, text bytes 34\r\n"));
    CHECK(!strstr(ring, "hosted driver diagnostic"));
#ifdef WK_QA_LOG_PORT
    CHECK(!strcmp(port,
        "WINWDM: assertion failed: SERIAL12345 at C:\\WINDOWS\\driver.c:42 00:11:22:33:44:55\r\n"
        "WINWDM: KeBugCheckEx 0000001E 00000000 C1234567 00000000 C1234567\r\n"
        "WINWDM: hard error C0000001 00:11:22:33:44:55\r\n"
        "hosted driver diagnostic SERIAL12345\r\n"));
#endif
    /* Record 0178: above DISPATCH_LEVEL the assertion skips the stamped ring. */
    WkLogClear();
#ifdef WK_QA_LOG_PORT
    clearPort();
#endif
    {
        KIRQL saved = WkIrql;
        WkIrql = DISPATCH_LEVEL + 1;
        assertFn((PVOID)serial, "C:\\WINDOWS\\driver.c", 43, NULL);
        WkIrql = saved;
        dbgPrint("after the interrupt-time assertion\r\n");
    }
    {
        unsigned long total;
        unsigned long got = WkLogRead(0, ring, sizeof(ring) - 1, &total);
        ring[got] = 0;
        CHECK(!strstr(ring, "assertion failed at line 43"));
    }
    /* At DISPATCH_LEVEL, a hosted DPC, the assertion keeps the ring. */
    WkLogClear();
    {
        KIRQL saved = WkIrql;
        unsigned long total, got;
        WkIrql = DISPATCH_LEVEL;
        assertFn((PVOID)serial, "C:\\WINDOWS\\driver.c", 44, NULL);
        WkIrql = saved;
        got = WkLogRead(0, ring, sizeof(ring) - 1, &total);
        ring[got] = 0;
        CHECK(strstr(ring, "assertion failed at line 44") != NULL);
    }
#ifdef WK_QA_LOG_PORT
    CHECK(strstr(port, "WINWDM: assertion failed at line 43\r\n") != NULL &&
          strstr(port, "driver.c:43") != NULL);
#endif
    WkPoolFree(message.Buffer);
}

/* The native platform and SEH entries cannot run in this model. Check
 * the receiving sink for each diagnostic at its call site. */
static void checkNativeLogRoute(const char *path, const char *format, const char *sink)
{
    FILE *file = fopen(path, "r");
    char line[512];
    int found = 0, routed = 0;

    CHECK(file != NULL);
    if (!file) return;
    while (fgets(line, sizeof(line), file)) {
        const char *call;
        const char *scan = line;
        if (!found) {
            scan = strstr(line, format);
            if (!scan) continue;
            scan += strlen(format);
            found = 1;
        }
        call = strstr(scan, "WkPlatDebug");
        if (call) {
            routed = !strncmp(call, sink, strlen(sink));
            break;
        }
        if (strchr(line, '}')) break;
    }
    fclose(file);
    if (!routed) printf("%s: unexpected sink for %s\n", path, format);
    CHECK(found && routed);
}

static void checkNativeLogRoutes(void)
{
    static const char portOnly[] = "WkPlatDebugPort(line)";
    static const char ringOnly[] = "WkPlatDebugPair(NULL, line)";
    checkNativeLogRoute("kernel/vxd_plat.c", "access %lx, chain %s", ringOnly);
    checkNativeLogRoute("kernel/vxd_plat.c", "base %lx, limit %lx", portOnly);
    checkNativeLogRoute("kernel/vxd_plat.c", "WINWDM's code %lu bytes", ringOnly);
    checkNativeLogRoute("kernel/vxd_plat.c", "WINWDM's code %lx-%lx", portOnly);
    checkNativeLogRoute("kernel/vxd_sehx.c", "at %s+%lx error %lx", ringOnly);
    checkNativeLogRoute("kernel/vxd_sehx.c", "frame EIP %lx", portOnly);
    checkNativeLogRoute("kernel/vxd_sehx.c", "(%lu bytes) no handler took", ringOnly);
    checkNativeLogRoute("kernel/vxd_sehx.c", "no handler took: eax", portOnly);
    checkNativeLogRoute("kernel/vxd_sehx.c", "fault stack +%lx", portOnly);
    checkNativeLogRoute("kernel/vxd_plat31.c", "Entry line was not taken\\r\\n", "WkPlatDebugPort(value)");
    checkNativeLogRoute("kernel/vxd_plat31.c", "WkPlatDebugPort(\" \");", "WkPlatDebugPort(subkey ? subkey : \"\")");
}

static void checkTickGate(void)
{
    volatile LONG done = 1;

    WkLogClear();
#ifdef WK_QA_LOG_PORT
    clearPort();
#endif
    CHECK(WkLogGetTrace() == 7);
    CHECK(WkSchedRunUntilIdle(&done, 100));
    checkOutput();
    CHECK(strstr(ring, "WkSchedRunUntil idle done evidence ") != NULL);
#ifdef WK_QA_LOG_PORT
#ifdef WK_CM_TRACE
    CHECK(strstr(port, "WkSchedRunUntil idle done evidence ") != NULL);
#else
    CHECK(!strstr(port, "WkSchedRunUntil idle done evidence "));
#endif
    clearPort();
#endif
    WkLogSetTrace(0);
    WkLogClear();
    CHECK(WkSchedRunUntilIdle(&done, 100));
    {
        unsigned long total;
        CHECK(WkLogRead(0, ring, sizeof(ring), &total) == 0 && total == 0);
    }
#ifdef WK_QA_LOG_PORT
#ifdef WK_CM_TRACE
    CHECK(strstr(port, "WkSchedRunUntil idle done evidence ") != NULL);
#else
    CHECK(!strstr(port, "WkSchedRunUntil idle done evidence "));
#endif
#endif
}

/* A long PnP body keeps the old port limit and one complete ring record.
 * Simulate an interrupt writer at the first post-append interrupt restore. */
static void checkTraceLineWhole(void)
{
    static const char prefix[] = "WINWDM PnP: ";
    char input[400], expected[512];
    ULONG oldIf = physicalIf;

    WkLogClear();
#ifdef WK_QA_LOG_PORT
    clearPort();
#endif
    memset(input, 'x', sizeof(input) - 1);
    input[sizeof(input) - 1] = 0;
    physicalIf = WK_PLAT_INTERRUPT_FLAG;
    nestAfterAppend = 1;
    WkCmTraceLog("%s", input);
    CHECK(!nestAfterAppend && physicalIf == WK_PLAT_INTERRUPT_FLAG);
    nestAfterAppend = 0;
    physicalIf = oldIf;
    checkOutput();
    snprintf(expected, sizeof(expected), "[%08lx] %s%.*s\r\n[%08lx] NESTED\r\n",
        (unsigned long)clockMs, prefix, (int)(WK_LOG_MAX_LINE - 3 - strlen(prefix)), input,
        (unsigned long)clockMs);
    CHECK(!strcmp(ring, expected));
#ifdef WK_QA_LOG_PORT
    snprintf(expected, sizeof(expected), "%s%.255s\r\n", prefix, input);
    CHECK(!strcmp(port, expected));
#endif
}

static void checkMediaDiagnostics(void)
{
    mediaCases();
    checkOutput();
    CHECK(strstr(ring, "stage before create ready\r\n") != NULL);
    CHECK(strstr(ring, ": publish child\r\n") != NULL);
#ifdef WK_QA_LOG_PORT
    CHECK(strstr(port, "WINWDM PnP: MEDIA WDMKIT\\WINMM\\00000001: stage before create ready, key MEDIA\\0001\r\n"));
    CHECK(strstr(port, " parent ") && strstr(port, " key MEDIA\\"));
#endif
}

int main(void)
{
    static const WK_LOG_ENV env = { milliseconds, disableLogIrq, restoreLogIrq };
    WK_DEVNODE serialRoot;
    PDEVICE_OBJECT serialFdo[3];
    const char *line;
    unsigned long send, timed, timer;
    char match[80];

    signal(SIGALRM, watchdog);
    alarm(30);
    WkLogInit(&env);
    WkLogSetTrace(7);
    WkSchedInitialize();
    WkPnpInitialize();
    WkPnpInitComplete();
    drain();
    inChild(checkMediaDiagnostics, "MEDIA port and ring privacy");
    WkSchedLogServe = pumpServe;
    startController(&serialRoot, serialFdo, 0);
    CHECK(pumpServes > 0 && !WkSchedPumpHere());   /* runSync's loop, left again */
    CHECK(callDepth == 0 && callWrong == 0);
    CHECK(pairInOrder("<DriverEntry 0 model.sys\n", ">DriverEntry 0 model.sys\n"));
    CHECK(pairInOrder("<AddDevice 1 model.sys\n", ">AddDevice 1 model.sys\n"));
    CHECK(pairInOrder("<START_DEVICE 1 -\n", ">START_DEVICE 1 -\n"));
    CHECK(pairInOrder("<SET_POWER 1 -\n", ">SET_POWER 1 -\n"));
    CHECK(!strstr(called, serial));
    called[0] = 0;
    CHECK(childOf(serialRoot) && strstr(dn(childOf(serialRoot))->Id, serial) != NULL);
    checkOutput();
    CHECK(strstr(ring, "loading model.sys") != NULL);
    CHECK(strstr(ring, "4096 bytes, 12 imports") != NULL);
    CHECK(strstr(ring, "child stack 2 of stack 1") != NULL);
    CHECK(strstr(ring, "config callback enter stack 1 ") != NULL);
#ifdef WK_QA_LOG_PORT
    CHECK(strstr(port, "WINWDM PnP: loading C:\\WINDOWS\\SYSTEM32\\DRIVERS\\model.sys\r\n"));
    {
        char line[144];
        snprintf(line, sizeof(line),
            "WINWDM PnP: model.sys: map status 00000000, 4096 bytes at %0*lX, 12 imports, 0 missing\r\n",
            (int)(2 * sizeof(void *)), 0xC1234567UL);
        CHECK(strstr(port, line) != NULL);
    }
    CHECK(strstr(port, "WINWDM PnP: MODEL\\CHILD\\AFFE4387&SERIAL12345: Create_DevNode 0, devnode 2\r\n"));
    CHECK(strstr(port, "WINWDM PnP: MODEL\\CHILD\\AFFE4387&SERIAL12345: START_DEVICE 00000000\r\n"));
    CHECK(strstr(port, "WINWDM PnP: child MODEL\\CHILD\\AFFE4387&SERIAL12345 of PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_07&FUNC_00: hardware ids MODEL\\CHILD\\SERIAL12345\r\n"));
#ifdef WK_CM_TRACE
    CHECK(strstr(port, "WINWDM PnP: config callback enter devnode 1 "));
#else
    CHECK(!strstr(port, "config callback enter"));
#endif
    clearPort();
#endif


    /* The hang log off: no point asked for, no loop of its own. */
    WkHangActive = 0;
    WkSchedLogServe = NULL;
    called[0] = 0;
    pumpServes = 0;
    startController(&sA, fA, 0);
    CHECK(!called[0] && !pumpServes);
    WkHangActive = 1;
    WkSchedLogServe = pumpServe;
    WkLogClear();
    WkLogSetTrace(7);
    shutdownMajorLateCase();
    CHECK(strstr(called, "<IRP_MJ_SHUTDOWN 0 ") && strstr(called, ">IRP_MJ_SHUTDOWN 0 ") && callWrong == 0);
    checkOutput();
    line = strstr(ring, "WkIoShutdown send start request ");
    if (line && sscanf(line, "WkIoShutdown send start request %lu", &send) == 1 && send) {
        snprintf(match, sizeof(match), "WkIoShutdown send end request %lu ", send);
        CHECK(strstr(line, match) != NULL);
        snprintf(match, sizeof(match), "timedTo timeout return request %lu ", send);
        CHECK(strstr(line, match) != NULL);
    } else CHECK(0);
    line = strstr(ring, "timedTo wait request ");
    if (line && sscanf(line, "timedTo wait request %lu", &timed) == 1 && timed) {
        snprintf(match, sizeof(match), "timedTo wake request %lu ", timed);
        CHECK(strstr(line, match) != NULL);
    } else CHECK(0);
    line = strstr(ring, "waitObjects arm timer ");
    if (line && sscanf(line, "waitObjects arm timer %lu", &timer) == 1 && timer) {
        snprintf(match, sizeof(match), "expireTimers wait timer %lu ", timer);
        CHECK(strstr(line, match) != NULL);
    } else CHECK(0);

    checkTickGate();
    checkObjectDiagnostics();
    checkNativeLogRoutes();
    checkTraceLineWhole();

    printf("wklog_privacy_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
