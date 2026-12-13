/* Host test of WDFLDR.SYS, the own KMDF loader (design record 0101, section
 * 12): the production source over fake kernel routines, a fake registry and a
 * double of the library WDF01000.SYS that makes the checks the library makes
 * (every released table size, 395 and 433 refused, the minor, the copy of the
 * function table, the CLIENT_INFO read through *Context).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <stdatomic.h>
#include <time.h>
#include <errno.h>
#include "../kmdf/ldr/wdfldr.c"

/* ---- the fake kernel ---- */

static atomic_int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static int allocations, failAlloc;
static _Thread_local unsigned loaderDepth;
static _Thread_local UCHAR irql;
static pthread_mutex_t eventLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t eventChanged = PTHREAD_COND_INITIALIZER;
static int eventWaits, holdLoad, loadEntered, waitForTeardown, teardownEntered;
static int lateRegistration, registrationEntered;
static pthread_t registrationWorker;
static _Thread_local NTSTATUS failMutexWait, failEventWait, failWaitRelock;
static _Thread_local int earlyEventSuccess;
/* A refusal that persists, as the VMM's does while a scheduler pass runs:
 * refuseMutex refusals from the moment the callback named by refuseAfter is
 * entered on this thread. A loader that retried would consume all of them
 * and then go on; one that never retries consumes one. */
static _Thread_local int refuseMutex, refusedMutex;
static _Thread_local char threadTag;
static char refuseAfter;
#define PERSISTENT_REFUSALS 1000
/* Waits in the harness are bounded, so a loader that waits on itself fails a
 * check instead of hanging the suite. */
#define WAIT_SECONDS 3
static int providerReferences, providerOpens;
static NTSTATUS providerStatus;
static UNICODE_STRING providerName;

UCHAR KeGetCurrentIrql(void) { return irql; }
PVOID KeGetCurrentThread(void) { return &threadTag; }

/* With eventLock held: wait for eventChanged until the deadline; 0 on time out. */
static int waitChanged(const struct timespec *deadline)
{
    int rc = pthread_cond_timedwait(&eventChanged, &eventLock, deadline);
    CHECK(rc == 0 || rc == ETIMEDOUT);
    return rc != ETIMEDOUT;
}

static struct timespec deadlineIn(int seconds)
{
    struct timespec t;
    CHECK(clock_gettime(CLOCK_REALTIME, &t) == 0);
    t.tv_sec += seconds;
    return t;
}

VOID KeInitializeMutex(KMUTEX *m, ULONG level)
{
    pthread_mutexattr_t attr;

    (void)level;
    CHECK(pthread_mutexattr_init(&attr) == 0);
    CHECK(pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) == 0);
    CHECK(pthread_mutex_init(&m->Lock, &attr) == 0);
    CHECK(pthread_mutexattr_destroy(&attr) == 0);
    m->Depth = 0;
}

VOID KeInitializeEvent(KEVENT *event, int type, BOOLEAN state)
{
    CHECK(type == NotificationEvent);
    event->Signaled = state;
}

LONG KeSetEvent(KEVENT *event, int increment, BOOLEAN wait)
{
    LONG previous;

    (void)increment;
    CHECK(!wait);
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    previous = event->Signaled;
    event->Signaled = 1;
    CHECK(pthread_cond_broadcast(&eventChanged) == 0);
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
    return previous;
}

NTSTATUS KeWaitForSingleObject(PVOID o, int reason, int mode, BOOLEAN alertable, PVOID timeout)
{
    (void)reason;
    (void)mode;
    CHECK(!alertable && timeout == NULL && irql == PASSIVE_LEVEL);
    if (o == &gLock) {
        KMUTEX *mutex = o;
        NTSTATUS status = failMutexWait;

        if (refuseMutex > 0) {
            refuseMutex--;
            refusedMutex++;
            return STATUS_INVALID_PARAMETER;
        }
        failMutexWait = STATUS_SUCCESS;
        if (status != STATUS_SUCCESS) return status;
        CHECK(pthread_mutex_lock(&mutex->Lock) == 0);
        if (!mutex->Depth) mutex->Owner = pthread_self();
        CHECK(pthread_equal(mutex->Owner, pthread_self()));
        mutex->Depth++;
        loaderDepth++;
    } else {
        KEVENT *event = o;

        CHECK(loaderDepth == 0);
        CHECK(pthread_mutex_lock(&eventLock) == 0);
        eventWaits++;
        CHECK(pthread_cond_broadcast(&eventChanged) == 0);
        if (earlyEventSuccess || failEventWait != STATUS_SUCCESS) {
            NTSTATUS status = failEventWait;
            earlyEventSuccess = 0;
            failEventWait = STATUS_SUCCESS;
            if (failWaitRelock != STATUS_SUCCESS) {
                refuseMutex = PERSISTENT_REFUSALS;
                refusedMutex = 0;
            }
            failWaitRelock = STATUS_SUCCESS;
            CHECK(pthread_mutex_unlock(&eventLock) == 0);
            return status;
        }
        {
            struct timespec deadline = deadlineIn(WAIT_SECONDS);
            while (!event->Signaled) {
                if (!waitChanged(&deadline)) {
                    CHECK(!"an event wait did not end");
                    CHECK(pthread_mutex_unlock(&eventLock) == 0);
                    return (NTSTATUS)0x102;
                }
            }
        }
        CHECK(pthread_mutex_unlock(&eventLock) == 0);
    }
    return STATUS_SUCCESS;
}

LONG KeReleaseMutex(KMUTEX *m, BOOLEAN wait)
{
    CHECK(m->Depth && loaderDepth && pthread_equal(m->Owner, pthread_self()) && !wait);
    m->Depth--;
    loaderDepth--;
    CHECK(pthread_mutex_unlock(&m->Lock) == 0);
    return 0;
}

PVOID ExAllocatePoolWithTag(int type, size_t size, ULONG tag)
{
    void *p;

    (void)type;
    (void)tag;
    if (failAlloc && --failAlloc == 0) return NULL;
    p = calloc(1, size);
    if (p) allocations++;
    return p;
}

VOID ExFreePool(PVOID p) { allocations--; free(p); }
VOID RtlInitUnicodeString(PUNICODE_STRING d, const WCHAR *s)
{
    size_t n = 0;
    while (s[n]) n++;
    d->Buffer = (WCHAR *)s;
    d->Length = (USHORT)(n * 2);
    d->MaximumLength = (USHORT)(n * 2 + 2);
}

static char logbuf[8192];
static pthread_mutex_t logLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t regLock = PTHREAD_MUTEX_INITIALIZER;
ULONG DbgPrint(const char *fmt, ...)
{
    va_list ap;
    size_t n;
    CHECK(pthread_mutex_lock(&logLock) == 0);
    n = strlen(logbuf);
    va_start(ap, fmt);
    vsnprintf(logbuf + n, sizeof(logbuf) - n, fmt, ap);
    va_end(ap);
    CHECK(pthread_mutex_unlock(&logLock) == 0);
    return 0;
}

/* The fake registry: keys by path, one value each. */
typedef struct { char key[256]; char value[32]; ULONG type; WCHAR data[100]; ULONG dataLen; ULONG dword; } REGROW;
static REGROW reg[16];
static int regRows;
static char opened[64][256];
static int openedN;
static ULONG serviceKeyAttributes;
static NTSTATUS openError, queryError;

static void narrow(char *d, const UNICODE_STRING *s)
{
    size_t i, n = s->Length / 2;
    for (i = 0; i < n; i++) d[i] = (char)s->Buffer[i];
    d[n] = 0;
}
static int ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
    return *a == *b;
}
static void regString(const char *key, const char *value, const char *text)
{
    REGROW *r = &reg[regRows++];
    size_t i, n = strlen(text);
    strcpy(r->key, key); strcpy(r->value, value);
    r->type = REG_SZ;
    for (i = 0; i <= n; i++) r->data[i] = (WCHAR)text[i];
    r->dataLen = (ULONG)((n + 1) * 2);
}
static void regDword(const char *key, const char *value, ULONG v)
{
    REGROW *r = &reg[regRows++];
    strcpy(r->key, key); strcpy(r->value, value);
    r->type = REG_DWORD; r->dword = v; r->dataLen = 4;
}
NTSTATUS ZwOpenKey(PHANDLE h, ULONG access, OBJECT_ATTRIBUTES *oa)
{
    char path[256];
    int i;
    (void)access;
    narrow(path, oa->ObjectName);
    CHECK(loaderDepth == 0);
    CHECK(pthread_mutex_lock(&regLock) == 0);
    if (openedN < 64) strcpy(opened[openedN++], path);
    if (strstr(path, "\\Versions\\")) serviceKeyAttributes = oa->Attributes;
    CHECK(pthread_mutex_unlock(&regLock) == 0);
    if (openError && strstr(path, "\\Versions\\")) return openError;
    for (i = 0; i < regRows; i++)
        if (ieq(path, reg[i].key)) { *h = (HANDLE)(size_t)(i + 1); return 0; }
    *h = 0;
    return (NTSTATUS)0xC0000034L;
}
NTSTATUS ZwQueryValueKey(HANDLE h, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS c, PVOID info, ULONG len, PULONG out)
{
    char vn[64];
    int i;
    PKEY_VALUE_PARTIAL_INFORMATION p = info;
    (void)c;
    narrow(vn, name);
    if (queryError && ieq(vn, "Service")) return queryError;
    for (i = 0; i < regRows; i++) {
        REGROW *r = &reg[i];
        if ((size_t)h != (size_t)(i + 1) || !ieq(vn, r->value)) continue;
        *out = 12 + r->dataLen;
        if (len < *out) return STATUS_BUFFER_OVERFLOW;
        p->TitleIndex = 0; p->Type = r->type; p->DataLength = r->dataLen;
        if (r->type == REG_DWORD) memcpy(p->Data, &r->dword, 4);
        else memcpy(p->Data, r->data, r->dataLen);
        return 0;
    }
    return (NTSTATUS)0xC0000034L;
}
NTSTATUS ZwClose(HANDLE h) { (void)h; return 0; }

/* ---- the library and class doubles ---- */

#define KIT_ROOT "\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkWdf"
#define KIT_SERVICES "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\"

static WDF_LIBRARY_INFO libInfo;
static int commissions, decommissions, libRegisters, libUnregisters, loads, unloads, zwLoads;
static int libMinor = 11;
static CLIENT_INFO seenClient;
static int clientInfoSeen, clientInfoValid;
static ULONG verifierSeen = 0xffffffffUL;   /* what the library read from the client's own key */
static char verifierKey[256];
static PWDF_BIND_INFO lastBind;
static char globalsArea[16];
static char classGlobalsArea;
static NTSTATUS commissionStatus, decommissionStatus, registerStatus, unregisterStatus;
static NTSTATUS classInitStatus, classBindStatus;
static char calls[256];
static size_t callCount;
static pthread_mutex_t callbackLock = PTHREAD_MUTEX_INITIALIZER;

static void callback(char which)
{
    CHECK(loaderDepth == 0);
    if (refuseAfter && which == refuseAfter) {
        refuseAfter = 0;
        refuseMutex = PERSISTENT_REFUSALS;
        refusedMutex = 0;
    }
    CHECK(callCount + 1 < sizeof(calls));
    calls[callCount++] = which;
    calls[callCount] = 0;
}

static void holdRegistration(void)
{
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    if (lateRegistration) {
        registrationEntered = 1;
        CHECK(pthread_cond_broadcast(&eventChanged) == 0);
        while (lateRegistration)
            CHECK(pthread_cond_wait(&eventChanged, &eventLock) == 0);
    }
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
}

static NTSTATUS reenterStatus;
static WDF_BIND_INFO reenterBind;
static WDF_CLASS_BIND_INFO reenterClassBind;
static PWDF_COMPONENT_GLOBALS reenterGlobals;
static UNICODE_STRING clientPath;
static int reenterCommission, reenterInit;

static NTSTATUS libCommission(void)
{
    callback('C');
    commissions++;
    holdRegistration();
    if (reenterCommission) {
        PWDF_COMPONENT_GLOBALS g = NULL;
        reenterCommission = 0;
        reenterStatus = WdfVersionBind(NULL, &clientPath, &reenterBind, &g);
    }
    return commissionStatus;
}
/* A teardown callback that binds the retiring service on its own thread, or
 * a registration callback (commission, class initialization) that binds the
 * service being loaded, on the thread that registers. */
static int reenterLibrary, reenterClass;

static NTSTATUS libDecommission(void)
{
    callback('D');
    decommissions++;
    if (reenterLibrary) {
        PWDF_COMPONENT_GLOBALS g = NULL;
        reenterLibrary = 0;
        reenterStatus = WdfVersionBind(NULL, &clientPath, &reenterBind, &g);
    }
    return decommissionStatus;
}

/* WDF01000's checks (version.cpp and fxlibrarycommon.cpp of commit d9c6040),
 * by wdfbind.h: *Context is read and cleared, IsClientInfoValid() judges the
 * structure, and the client's own key (RegistryPath, Parameters and Wdf) is
 * opened for the enhanced verifier options, as GetEnhancedVerifierOptions
 * does: the library consumes what the loader passed. */
static NTSTATUS libRegisterClient(PWDF_BIND_INFO info, PWDF_COMPONENT_GLOBALS *globals, PVOID *context)
{
    PCLIENT_INFO ci = (PCLIENT_INFO)*context;
    int v;

    CHECK(pthread_mutex_lock(&callbackLock) == 0);
    callback('B');
    if (registerStatus) {
        libRegisters++;
        *globals = (PWDF_COMPONENT_GLOBALS)globalsArea;
        CHECK(pthread_mutex_unlock(&callbackLock) == 0);
        return registerStatus;
    }
    *context = NULL;
    libRegisters++;
    lastBind = info;
    clientInfoValid = (ci != NULL && ci->Size == sizeof(CLIENT_INFO) && ci->RegistryPath != NULL &&
                       ci->RegistryPath->Length != 0 && ci->RegistryPath->Buffer != NULL);
    if (ci) { seenClient = *ci; clientInfoSeen = 1; }
    verifierSeen = 0xffffffffUL;
    if (clientInfoValid) {
        char path[256];
        OBJECT_ATTRIBUTES oa;
        UNICODE_STRING key, vn;
        WCHAR kbuf[256];
        HANDLE h = NULL;
        size_t i, n;
        ULONG raw[8], len = 0;

        narrow(path, ci->RegistryPath);
        strcat(path, "\\Parameters\\Wdf");
        strcpy(verifierKey, path);
        n = strlen(path);
        for (i = 0; i <= n; i++) kbuf[i] = (WCHAR)path[i];
        key.Buffer = kbuf; key.Length = (USHORT)(n * 2); key.MaximumLength = (USHORT)(n * 2 + 2);
        InitializeObjectAttributes(&oa, &key, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NT_SUCCESS(ZwOpenKey(&h, KEY_QUERY_VALUE, &oa))) {
            RtlInitUnicodeString(&vn, L"EnhancedVerifierOptions");
            if (NT_SUCCESS(ZwQueryValueKey(h, &vn, KeyValuePartialInformation, raw, sizeof(raw), &len)))
                verifierSeen = ((PKEY_VALUE_PARTIAL_INFORMATION)raw)->DataLength == 4 ?
                               *(ULONG *)((PKEY_VALUE_PARTIAL_INFORMATION)raw)->Data : 0xfffffffeUL;
        }
    }
    v = WkbCheckBind(info->Version.Minor, info->FuncCount, (unsigned long)libMinor);
    CHECK(pthread_mutex_unlock(&callbackLock) == 0);
    if (v == WKB_MINOR_TOO_NEW) return STATUS_OBJECT_TYPE_MISMATCH;
    if (v != WKB_OK) return STATUS_INVALID_PARAMETER;
    {
        /* the copy of the function table: FuncCount pointers */
        ULONG bytes = (ULONG)WkbCopyBytes(info->FuncCount, sizeof(WDFFUNC));
        memset(info->FuncTable, 0x5a, bytes);
    }
    *globals = (PWDF_COMPONENT_GLOBALS)globalsArea;
    *context = globalsArea + 8;
    return 0;
}
static NTSTATUS libUnregisterClient(PWDF_BIND_INFO info, PWDF_COMPONENT_GLOBALS g)
{
    CHECK(info->Module != NULL && g == (PWDF_COMPONENT_GLOBALS)globalsArea);
    callback('U');
    libUnregisters++;
    return unregisterStatus;
}

static void initLibraryInfo(void)
{
    libInfo.Size = sizeof(libInfo);
    libInfo.LibraryCommission = libCommission;
    libInfo.LibraryDecommission = libDecommission;
    libInfo.LibraryRegisterClient = libRegisterClient;
    libInfo.LibraryUnregisterClient = libUnregisterClient;
    libInfo.Version.Major = 1; libInfo.Version.Minor = (ULONG)libMinor; libInfo.Version.Build = 0;
}

NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ULONG access,
                                 PFILE_OBJECT *file, PDEVICE_OBJECT *device)
{
    CHECK(!loaderDepth && name == &providerName && access == FILE_READ_ATTRIBUTES);
    providerOpens++;
    if (providerStatus != STATUS_SUCCESS) return providerStatus;
    providerReferences++;
    *file = (PFILE_OBJECT)&providerReferences;
    *device = (PDEVICE_OBJECT)&providerOpens;
    return STATUS_SUCCESS;
}

LONG ObDereferenceObject(PVOID object)
{
    CHECK(!loaderDepth && object == &providerReferences && providerReferences > 0);
    return --providerReferences;
}

static NTSTATUS libDriverEntry(PUNICODE_STRING service)
{
    initLibraryInfo();
    return WdfRegisterLibrary(&libInfo, service, providerName.Length ? &providerName : NULL);
}

static int classInits, classDeinits, classBinds, classUnbinds;
static WDF_CLASS_LIBRARY_INFO classInfo;
static int classRegisters = 1;          /* does the class service register itself */
static NTSTATUS NTAPI clsInit(VOID)
{
    callback('I');
    classInits++;
    holdRegistration();
    if (reenterInit) {
        reenterInit = 0;
        reenterStatus = WdfVersionBindClass(&reenterBind, reenterGlobals, &reenterClassBind);
    }
    return classInitStatus;
}
static VOID NTAPI clsDeinit(VOID)
{
    callback('E');
    classDeinits++;
    if (reenterClass) {
        reenterClass = 0;
        reenterStatus = WdfVersionBindClass(&reenterBind, reenterGlobals, &reenterClassBind);
    }
}
static NTSTATUS NTAPI clsBind(PWDF_CLASS_BIND_INFO b, PWDF_COMPONENT_GLOBALS *g)
{
    CHECK(pthread_mutex_lock(&callbackLock) == 0);
    CHECK(b->FunctionTable && b->FunctionTableCount == 1);
    CHECK(g != NULL && *g == (PWDF_COMPONENT_GLOBALS)globalsArea);
    callback('b');
    classBinds++;
    *g = (PWDF_COMPONENT_GLOBALS)&classGlobalsArea;
    CHECK(pthread_mutex_unlock(&callbackLock) == 0);
    return classBindStatus;
}
static VOID NTAPI clsUnbind(PWDF_CLASS_BIND_INFO b, PWDF_COMPONENT_GLOBALS *g)
{
    CHECK(b->ClassModule && *g == (PWDF_COMPONENT_GLOBALS)&classGlobalsArea);
    callback('u');
    classUnbinds++;
}
static void initClassInfo(void)
{
    classInfo.Size = sizeof(classInfo);
    classInfo.Version.Major = 1;
    classInfo.ClassLibraryInitialize = clsInit;
    classInfo.ClassLibraryDeinitialize = clsDeinit;
    classInfo.ClassLibraryBindClient = clsBind;
    classInfo.ClassLibraryUnbindClient = clsUnbind;
}

static NTSTATUS classDriverEntry(PUNICODE_STRING service)
{
    initClassInfo();
    return classRegisters ? WdfRegisterClassLibrary(&classInfo, service, NULL) : STATUS_SUCCESS;
}

#ifdef WDFLDR_SEAM
static PWDF_LIBRARY_INFO seamLibrary;
#endif

static int serviceExists = 1;
static int registerOnWorker, waitForBind;
/* NT gives a driver it loads its key with the control set's symbolic link
 * resolved, \REGISTRY\MACHINE\SYSTEM\ControlSet001\services\<name>; the
 * library registers with that path. */
static int controlSetPath;
/* A load that returns this status without starting the service. */
static NTSTATUS forcedLoadStatus;
static char lastService[256];
typedef struct {
    PUNICODE_STRING Service;
    NTSTATUS Status;
} START_SERVICE;

static START_SERVICE lateStart;

static void *startService(void *arg)
{
    START_SERVICE *start = arg;
    WCHAR resolved[160];
    UNICODE_STRING path;

    CHECK(loaderDepth == 0);
    if (controlSetPath) {
        static const char prefix[] = "\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\services\\";
        const char *leaf = strrchr(lastService, '\\') + 1;
        size_t i, n = strlen(prefix), m = strlen(leaf);

        for (i = 0; i < n; i++) resolved[i] = (WCHAR)prefix[i];
        for (i = 0; i < m; i++) resolved[n + i] = (WCHAR)tolower((unsigned char)leaf[i]);
        path.Buffer = resolved;
        path.Length = path.MaximumLength = (USHORT)((n + m) * 2);
        start->Service = &path;
    }
#ifdef WDFLDR_SEAM
    if (seamLibrary) {
        start->Status = WdfRegisterLibrary(seamLibrary, start->Service, NULL);
        return NULL;
    }
#endif
    if (strstr(lastService, "WkWdf01000") || strstr(lastService, "MyLib"))
        start->Status = libDriverEntry(start->Service);
    else if (strstr(lastService, "WkMyClass"))
        start->Status = classDriverEntry(start->Service);
    return NULL;
}

static NTSTATUS loadService(PUNICODE_STRING service)
{
    START_SERVICE start = { service, STATUS_SUCCESS };
    pthread_t worker;

    CHECK(loaderDepth == 0);
    narrow(lastService, service);
    if (!serviceExists) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (forcedLoadStatus != STATUS_SUCCESS) return forcedLoadStatus;
    if (waitForBind) {
        CHECK(pthread_mutex_lock(&eventLock) == 0);
        while (!eventWaits)
            CHECK(pthread_cond_wait(&eventChanged, &eventLock) == 0);
        CHECK(pthread_mutex_unlock(&eventLock) == 0);
    }
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    loadEntered = 1;
    CHECK(pthread_cond_broadcast(&eventChanged) == 0);
    while (holdLoad)
        CHECK(pthread_cond_wait(&eventChanged, &eventLock) == 0);
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
    if (lateRegistration) {
        lateStart = start;
        CHECK(pthread_create(&registrationWorker, NULL, startService, &lateStart) == 0);
        CHECK(pthread_mutex_lock(&eventLock) == 0);
        while (!registrationEntered)
            CHECK(pthread_cond_wait(&eventChanged, &eventLock) == 0);
        CHECK(pthread_mutex_unlock(&eventLock) == 0);
    } else if (registerOnWorker) {
        CHECK(pthread_create(&worker, NULL, startService, &start) == 0);
        CHECK(pthread_join(worker, NULL) == 0);
    } else {
        startService(&start);
    }
    return start.Status;
}

NTSTATUS ZwLoadDriver(PUNICODE_STRING service)
{
    zwLoads++;
    return loadService(service);
}

static NTSTATUS NTAPI hostLoad(PUNICODE_STRING service, PVOID *handle)
{
    NTSTATUS status;

    callback('L');
    loads++;
    status = loadService(service);
    if (NT_SUCCESS(status)) *handle = (PVOID)(size_t)loads;
    return status;
}

static VOID NTAPI hostUnload(PUNICODE_STRING service, PVOID handle)
{
    (void)service;
    CHECK(handle != NULL);
    callback('X');
    unloads++;
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    if (waitForTeardown) {
        struct timespec deadline = deadlineIn(WAIT_SECONDS);
        teardownEntered = 1;
        CHECK(pthread_cond_broadcast(&eventChanged) == 0);
        while (!eventWaits)
            if (!waitChanged(&deadline)) {
                CHECK(!"no bind waited for the teardown");
                break;
            }
        waitForTeardown = 0;
    }
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
}

/* ---- harness ---- */

static DRIVER_OBJECT drv;
static WDFFUNC table[500];
static WDF_BIND_INFO bind;

static void resetWorld(void)
{
    regRows = 0; openedN = 0; logbuf[0] = 0;
    commissions = decommissions = libRegisters = libUnregisters = loads = unloads = zwLoads = 0;
    classInits = classDeinits = classBinds = classUnbinds = 0;
    libMinor = 11; clientInfoSeen = 0; serviceExists = 1; classRegisters = 1;
    memset(&libInfo, 0, sizeof(libInfo));
    callCount = 0; calls[0] = 0; failAlloc = 0;
    eventWaits = 0; registerOnWorker = 0; waitForBind = 0;
    holdLoad = loadEntered = waitForTeardown = teardownEntered = 0;
    lateRegistration = registrationEntered = 0;
    providerOpens = providerReferences = 0; providerStatus = STATUS_SUCCESS;
    memset(&providerName, 0, sizeof(providerName));
    openError = queryError = STATUS_SUCCESS;
    commissionStatus = decommissionStatus = registerStatus = unregisterStatus = STATUS_SUCCESS;
    classInitStatus = classBindStatus = STATUS_SUCCESS;
    refuseAfter = 0; refuseMutex = refusedMutex = 0;
    reenterLibrary = reenterClass = reenterCommission = reenterInit = 0; reenterStatus = STATUS_SUCCESS;
    controlSetPath = 0; forcedLoadStatus = STATUS_SUCCESS;
}
static void startLoader(void)
{
    resetWorld();
    CHECK(DriverEntry(&drv, NULL) == 0);
}
/* Tests using a resident route simulate the end of the system here. There
 * must be no bound clients left, and the real loader has no unload entry. */
static void stopLoader(void)
{
    CHECK(drv.DriverUnload == NULL && IsListEmpty(&gClients));
    CHECK(!loaderDepth && !gLock.Depth);
    CHECK(WkLock() == STATUS_SUCCESS);
    while (!IsListEmpty(&gLibraries)) {
        PWK_LIBRARY lib = CONTAINING_RECORD(gLibraries.Flink, WK_LIBRARY, Link);

        CHECK(!lib->ClientCount && !lib->Image.Waiters && !lib->Image.Loading);
        while (!IsListEmpty(&lib->Classes)) {
            PWK_CLASS cls = CONTAINING_RECORD(lib->Classes.Flink, WK_CLASS, Link);
            CHECK(!cls->ClientCount && !cls->Image.Waiters && !cls->Image.Loading);
            WkDropClass(cls);
        }
        WkDropLibrary(lib);
    }
    WkUnlock();
    gReady = gHaveHost = FALSE;
    CHECK(pthread_mutex_destroy(&gLock.Lock) == 0);
    CHECK(allocations == 0);
}
static void newClient(ULONG minor, ULONG count)
{
    static const WCHAR comp[] = L"KmdfLibrary";
    static const WCHAR reg_[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\axdrv";
    memset(&bind, 0, sizeof(bind));
    bind.Size = sizeof(bind);
    bind.Component = (PWCHAR)comp;
    bind.Version.Major = 1; bind.Version.Minor = minor;
    bind.FuncCount = count;
    bind.FuncTable = table;
    RtlInitUnicodeString(&clientPath, reg_);
}
static int sawPath(const char *needle)
{
    int i;
    for (i = 0; i < openedN; i++) if (strstr(opened[i], needle)) return 1;
    return 0;
}

static void testTables(void)
{
    static const ULONG good[] = { 383, 386, 387, 396, 432 };
    static const ULONG bad[] = { 0, 1, 382, 384, 385, 388, 395, 397, 431, 433, 438, 444, 1000 };
    size_t i;
    PWDF_COMPONENT_GLOBALS g;

    startLoader();
    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        newClient(good[i] == 396 ? 9 : good[i] == 432 ? 11 : 5, good[i]);
        CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
        CHECK((void *)g == (void *)globalsArea);
        CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        newClient(11, bad[i]);
        CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_PARAMETER);
        CHECK(g == (PWDF_COMPONENT_GLOBALS)globalsArea);
        CHECK(bind.Module == NULL);
    }
    CHECK(WkbCheckBind(11, 395, 11) == WKB_BAD_COUNT);
    CHECK(WkbCheckBind(11, 433, 11) == WKB_BAD_COUNT);
    CHECK(WkbCheckBind(9, 396, 11) == WKB_OK);
    CHECK(WkbCheckBind(9, 432, 9) == WKB_BAD_COUNT);       /* a 1.9 library has 396 */
    CHECK(WkbCheckBind(11, 396, 13) == WKB_OK);            /* a library the file does not judge */
    CHECK(WkbCopyBytes(396, 4) == 1584 && WkbCopyBytes(432, 4) == 1728);
    /* the library double wrote exactly FuncCount pointers: 396 */
    memset(table, 0, sizeof(table));
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(((unsigned char *)table)[396 * sizeof(WDFFUNC) - 1] == 0x5a);
    CHECK(((unsigned char *)table)[396 * sizeof(WDFFUNC)] == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    memset(table, 0, sizeof(table));
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(((unsigned char *)table)[432 * sizeof(WDFFUNC) - 1] == 0x5a);
    CHECK(((unsigned char *)table)[432 * sizeof(WDFFUNC)] == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    stopLoader();
}

static void testMinorRefusal(void)
{
    PWDF_COMPONENT_GLOBALS g = (PWDF_COMPONENT_GLOBALS)globalsArea;
    ULONG minors[] = { 12, 13, 15, 17, 33 };
    size_t i;

    startLoader();
    for (i = 0; i < sizeof(minors) / sizeof(minors[0]); i++) {
        logbuf[0] = 0;
        newClient(minors[i], 444);
        CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_TYPE_MISMATCH);
        CHECK(g == (PWDF_COMPONENT_GLOBALS)globalsArea && bind.Module == NULL);
        CHECK(strstr(logbuf, "axdrv") != NULL);            /* names the client */
        CHECK(strstr(logbuf, "refused") != NULL);
    }
    CHECK(libRegisters == 0);        /* refused before the library was asked */
    /* the library itself refuses with the same status when reached */
    {
        PWDF_COMPONENT_GLOBALS gg = NULL;
        PVOID ctx = NULL;
        newClient(13, 432);
        CHECK(libRegisterClient(&bind, &gg, &ctx) == STATUS_OBJECT_TYPE_MISMATCH);
    }
    stopLoader();
}

static void testClientInfo(void)
{
    PWDF_COMPONENT_GLOBALS g;

    startLoader();
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(clientInfoSeen && clientInfoValid);
    CHECK(seenClient.Size == sizeof(CLIENT_INFO));
    CHECK(seenClient.RegistryPath == &clientPath);
    CHECK(verifierSeen == 0xffffffffUL);           /* no such key: none read */
    CHECK(bind.Module != NULL);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    /* the library consumes the context: it opens the client's Parameters key
     * by RegistryPath and reads the verifier options there (a loader that
     * passed NULL, as ReactOS's does, leaves the value unread) */
    regDword("\\Registry\\Machine\\System\\CurrentControlSet\\Services\\axdrv\\Parameters\\Wdf",
             "EnhancedVerifierOptions", 4);
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(verifierSeen == 4);
    CHECK(strstr(verifierKey, "Services\\axdrv\\Parameters\\Wdf") != NULL);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    /* the structure is exactly the d9c6040 form: a library of that release refuses any other size */
    CHECK(sizeof(CLIENT_INFO) == 2 * sizeof(void *));
    CHECK(libUnregisters == 2 && bind.Module == NULL);
    /* a second unbind is refused */
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_INVALID_PARAMETER);
    stopLoader();
}

static void testKitKeyOnly(void)
{
    PWDF_COMPONENT_GLOBALS g, g2;
    BOOLEAN dummy = TRUE;

    (void)dummy;
    /* default name, no key */
    startLoader();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(zwLoads == 1);
    CHECK(strstr(lastService, KIT_SERVICES "WkWdf01000") != NULL);
    CHECK(sawPath(KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1"));
    CHECK(!sawPath("\\Control\\Wdf\\"));
    CHECK(!sawPath("Services\\Wdf01000"));
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    stopLoader();

    /* the Service value of the kit's key names the library */
    startLoader();
    regString(KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1", "Service", "WkMyLib");
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(strstr(lastService, KIT_SERVICES "WkMyLib") != NULL);
    /* a second client reuses the loaded library */
    {
        WDF_BIND_INFO second = bind;
        second.Module = NULL;
        CHECK(WdfVersionBind(&drv, &clientPath, &second, &g2) == 0);
        CHECK(zwLoads == 1 && commissions == 1);
        CHECK(WdfVersionUnbind(&clientPath, &second, g2) == 0);
    }
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(!sawPath("\\Control\\Wdf\\"));
    stopLoader();

    /* Microsoft's key is never read, even when it holds a value */
    startLoader();
    regString("\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
              "Service", "Wdf01000");
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(strstr(lastService, "WkWdf01000") != NULL && strstr(lastService, "Services\\Wdf01000") == NULL);
    CHECK(!sawPath("\\Control\\Wdf\\"));
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    stopLoader();

    /* the diagnostics key is the kit's too */
    resetWorld();
    regDword(KIT_ROOT "\\Kmdf\\Diagnostics", "DbgPrintOn", 1);
    CHECK(DriverEntry(&drv, NULL) == 0);
    CHECK(sawPath(KIT_ROOT "\\Kmdf\\Diagnostics"));
    CHECK((gDiag & 1) != 0);
    stopLoader();
    startLoader();
    {
        UNICODE_STRING n;
        ULONG v = 7;
        regDword(KIT_ROOT "\\Kmdf\\Diagnostics", "DbgPrintOn", 5);
        RtlInitUnicodeString(&n, L"DbgPrintOn");
        CHECK(WdfLdrDiagnosticsValueByNameAsULONG(&n, &v) == 0 && v == 5);
        RtlInitUnicodeString(&n, L"Missing");
        CHECK(!NT_SUCCESS(WdfLdrDiagnosticsValueByNameAsULONG(&n, &v)) && v == 0);
        CHECK(WdfLdrDiagnosticsValueByNameAsULONG(NULL, &v) == STATUS_INVALID_PARAMETER);
    }
    stopLoader();
}

static NTSTATUS NTAPI anotherHostLoad(PUNICODE_STRING service, PVOID *handle)
{
    (void)service;
    (void)handle;
    return STATUS_NOT_SUPPORTED;
}

static void testPrivateHostCheck(void)
{
    WK_WDFLDR_HOST_INTERFACE host = { &GuidHost, sizeof(host), { hostLoad, NULL } };
    WK_WDFLDR_HOST_CHECK check = { &GuidHostCheck, sizeof(check), (PVOID)(size_t)1, hostLoad };
    PWDF_INTERFACE_HEADER request = (PWDF_INTERFACE_HEADER)&check;
    PWDF_COMPONENT_GLOBALS globals = NULL;

    CHECK(WdfLdrQueryInterface(request) == STATUS_INVALID_DEVICE_STATE);
    check.InterfaceSize = sizeof(check) - 1;
    CHECK(WdfLdrQueryInterface(request) == STATUS_INVALID_PARAMETER);
    check.InterfaceSize = sizeof(check);
    check.Token = NULL;
    CHECK(WdfLdrQueryInterface(request) == STATUS_INVALID_PARAMETER);
    check.Token = (PVOID)(size_t)1;
    check.LoadImage = NULL;
    CHECK(WdfLdrQueryInterface(request) == STATUS_INVALID_PARAMETER);
    check.LoadImage = hostLoad;
    startLoader();
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&host) == STATUS_SUCCESS);
    irql = PASSIVE_LEVEL + 1;
    CHECK(WdfLdrQueryInterface(request) == STATUS_INVALID_DEVICE_STATE);
    irql = PASSIVE_LEVEL;
    CHECK(WdfLdrQueryInterface(request) == STATUS_DRIVER_INTERNAL_ERROR);
    newClient(13, 444);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &globals) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(!globals && !zwLoads && loads == 1);
    CHECK(WdfLdrQueryInterface(request) == STATUS_SUCCESS);
    check.LoadImage = anotherHostLoad;
    CHECK(WdfLdrQueryInterface(request) == STATUS_DRIVER_INTERNAL_ERROR);
    check.LoadImage = hostLoad;
    check.Token = (PVOID)(size_t)2;
    CHECK(WdfLdrQueryInterface(request) == STATUS_DRIVER_INTERNAL_ERROR);
    stopLoader();

    startLoader();
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&host) == STATUS_SUCCESS);
    commissionStatus = STATUS_ACCESS_DENIED;
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &globals) == STATUS_ACCESS_DENIED);
    check.Token = (PVOID)(size_t)1;
    CHECK(WdfLdrQueryInterface(request) == STATUS_DRIVER_INTERNAL_ERROR);
    stopLoader();
}

static void testHostRoute(void)
{
    PWDF_COMPONENT_GLOBALS g;
    WK_WDFLDR_HOST_INTERFACE hi;

    /* a host table: no ZwLoadDriver; the library unloaded after its last client */
    startLoader();
    hi.InterfaceType = &GuidHost;
    hi.InterfaceSize = sizeof(hi);
    hi.Host.LoadImage = hostLoad;
    hi.Host.UnloadImage = hostUnload;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(loads == 1 && zwLoads == 0 && commissions == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(decommissions == 1 && unloads == 1);
    CHECK(IsListEmpty(&gLibraries));
    /* and the next client loads it again */
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(loads == 2 && commissions == 2);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    /* a refused client leaves nothing loaded */
    newClient(13, 444);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(IsListEmpty(&gLibraries) && unloads == loads);
    stopLoader();

    /* a host with no UnloadImage keeps the library registered */
    startLoader();
    hi.Host.UnloadImage = NULL;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(decommissions == 0 && !IsListEmpty(&gLibraries));
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(loads == 1 && commissions == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    stopLoader();

    /* the default route never unloads (no ZwUnloadDriver) */
    startLoader();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(decommissions == 0 && zwLoads == 1);
    stopLoader();

    /* a host table needs LoadImage and room */
    startLoader();
    hi.Host.LoadImage = NULL;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_INVALID_PARAMETER);
    hi.Host.LoadImage = hostLoad;
    hi.InterfaceSize = sizeof(hi) - 1;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_INVALID_PARAMETER);
    stopLoader();

    /* A missing service, then an image that loads without registering. */
    startLoader();
    hi.InterfaceSize = sizeof(hi);
    hi.Host.UnloadImage = hostUnload;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    serviceExists = 0;
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(IsListEmpty(&gLibraries) && loads == 1 && unloads == 0);
    serviceExists = 1;
    regString(KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1", "Service", "WkUnregisteredService");
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_DRIVER_INTERNAL_ERROR);
    CHECK(IsListEmpty(&gLibraries) && loads == 2 && unloads == 1);
    stopLoader();
}

static void testInterfaces(void)
{
    WDF_LOADER_INTERFACE li;
    WDF_LOADER_INTERFACE_DIAGNOSTIC di;
    WDF_LOADER_INTERFACE_CLASS_BIND ci;
    WDF_INTERFACE_HEADER bad;
    static const GUID unknown = { 1, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };

    startLoader();
    memset(&li, 0, sizeof(li));
    li.Header.InterfaceType = &GuidStandard; li.Header.InterfaceSize = sizeof(li);
    CHECK(WdfLdrQueryInterface(&li.Header) == 0);
    CHECK(li.RegisterLibrary == WdfRegisterLibrary && li.VersionBind == WdfVersionBind &&
          li.VersionUnbind == WdfVersionUnbind &&
          li.DiagnosticsValueByNameAsULONG == WdfLdrDiagnosticsValueByNameAsULONG);
    li.Header.InterfaceSize = sizeof(li) - 1;
    CHECK(WdfLdrQueryInterface(&li.Header) == STATUS_INVALID_PARAMETER);
    memset(&di, 0, sizeof(di));
    di.Header.InterfaceType = &GuidDiagnostic; di.Header.InterfaceSize = sizeof(di);
    CHECK(WdfLdrQueryInterface(&di.Header) == 0 && di.DiagnosticsValueByNameAsULONG);
    memset(&ci, 0, sizeof(ci));
    ci.Header.InterfaceType = &GuidClassBind; ci.Header.InterfaceSize = sizeof(ci);
    CHECK(WdfLdrQueryInterface(&ci.Header) == 0 && ci.ClassBind == WdfVersionBindClass &&
          ci.ClassUnbind == WdfVersionUnbindClass);
    bad.InterfaceType = &unknown; bad.InterfaceSize = 64;
    CHECK(WdfLdrQueryInterface(&bad) == STATUS_NOINTERFACE);
    bad.InterfaceType = NULL;
    CHECK(WdfLdrQueryInterface(&bad) == STATUS_INVALID_PARAMETER);
    CHECK(WdfLdrQueryInterface(NULL) == STATUS_INVALID_PARAMETER);
    stopLoader();
}

static NTSTATUS (NTAPI *const stubClassBind)(PWDF_BIND_INFO, PWDF_COMPONENT_GLOBALS,
                                             PWDF_CLASS_BIND_INFO) = WdfVersionBindClass;
static WDF_CLASS_BIND_INFO cbind;
static WDFFUNC classTable[1];
static void newClass(void)
{
    static const WCHAR name[] = L"MyClass";
    memset(&cbind, 0, sizeof(cbind));
    cbind.Size = sizeof(cbind);
    cbind.ClassName = (PWCHAR)name;
    cbind.Version.Major = 1; cbind.Version.Minor = 0;
    cbind.FunctionTable = classTable;
    cbind.FunctionTableCount = 1;
}

static void testClasses(void)
{
    PWDF_COMPONENT_GLOBALS g = NULL;
    WK_WDFLDR_HOST_INTERFACE hi;
    PWK_LIBRARY library;
    WDFFUNC frameworkEntry;

    /* A missing class has the same status as one that never registers. */
    startLoader();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    library = (PWK_LIBRARY)bind.Module;
    frameworkEntry = table[0];
    newClass();
    serviceExists = 0;
    cbind.FunctionTable = NULL;        /* the reference fixture has no table */
    cbind.FunctionTableCount = 0;
    CHECK(stubClassBind(&bind, g, &cbind) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(strstr(logbuf, "axdrv") && strstr(logbuf, "MyClass") && strstr(logbuf, "c0000034"));
    CHECK(bind.Module != NULL && libRegisters == 1 && !classBinds);
    CHECK(cbind.ClassModule == NULL && IsListEmpty(&((PWK_LIBRARY)bind.Module)->Classes));
    CHECK(strstr(lastService, "WkMyClass0101") != NULL);
    /* one that loads and does not register */
    serviceExists = 1; classRegisters = 0;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!cbind.ClassModule && libRegisters == 1 && !classBinds);
    CHECK(bind.Module == library && library->Info == &libInfo &&
          library->ClientCount == 1 && table[0] == frameworkEntry);
    CHECK(IsListEmpty(&((PWK_LIBRARY)bind.Module)->Classes));
    /* one that registers: bound, unbound, kept loaded (the default route) */
    classRegisters = 1;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INVALID_PARAMETER);
    CHECK(!classBinds && !cbind.ClassModule);
    newClass();
    cbind.Version.Minor++;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(!classBinds && !cbind.ClassModule);
    cbind.Version.Minor--;
    CHECK(WdfVersionBindClass(&bind, NULL, &cbind) == STATUS_INVALID_PARAMETER);
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == 0);
    CHECK(classInits == 1 && classBinds == 1 && cbind.ClassModule != NULL);
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INVALID_DEVICE_STATE);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(classUnbinds == 1 && cbind.ClassModule == NULL && classDeinits == 0);
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == 0);      /* found again, no second load */
    CHECK(classInits == 1 && classBinds == 2);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    stopLoader();

    /* through a host table with unload: the class and the library go */
    startLoader();
    hi.InterfaceType = &GuidHost; hi.InterfaceSize = sizeof(hi);
    hi.Host.LoadImage = hostLoad; hi.Host.UnloadImage = hostUnload;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    newClass();
    regString(KIT_ROOT "\\Kmdf\\MyClass\\Versions\\1\\1", "Service", "WkMyClassX");
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == 0);
    CHECK(strstr(lastService, "WkMyClassX") != NULL);
    CHECK(sawPath(KIT_ROOT "\\Kmdf\\MyClass\\Versions\\1\\1"));
    CHECK(loads == 2);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(classDeinits == 1 && unloads == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(unloads == 2 && decommissions == 1 && IsListEmpty(&gLibraries));
    stopLoader();

    /* a bind class from a client that is not bound is refused */
    startLoader();
    newClient(9, 396);
    newClass();
    CHECK(WdfVersionBindClass(&bind, NULL, &cbind) == STATUS_INVALID_PARAMETER);
    stopLoader();
}

static void testRegisterLibrary(void)
{
    PWDF_COMPONENT_GLOBALS g;
    UNICODE_STRING svc;
    WDF_LIBRARY_INFO li;
    WK_WDFLDR_HOST_INTERFACE hi = { &GuidHost, sizeof(hi), { hostLoad, NULL } };

    /* The amd64 owner installs the table and starts the private library
     * before giving any client a loader export. */
    startLoader();
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_SUCCESS);
    RtlInitUnicodeString(&svc, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdf01000");
    RtlInitUnicodeString(&providerName, L"\\Device\\KMDF0");
    CHECK(libDriverEntry(&svc) == STATUS_SUCCESS);
    CHECK(commissions == 1 && !IsListEmpty(&gLibraries));
    CHECK(providerOpens == 1 && providerReferences == 1);
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    CHECK(zwLoads == 0 && loads == 0);               /* found, not loaded */
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(decommissions == 0);                        /* not loaded by the loader: not unloaded */
    stopLoader();

    /* commission failure */
    startLoader();
    initLibraryInfo();
    li = libInfo;
    commissionStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfRegisterLibrary(&li, &svc, NULL) == STATUS_ACCESS_DENIED);
    CHECK(commissions == 1 && IsListEmpty(&gLibraries) && allocations == 0);
    commissionStatus = STATUS_SUCCESS;
    CHECK(WdfRegisterLibrary(&li, &svc, NULL) == STATUS_SUCCESS);
    CHECK(WdfRegisterLibrary(&libInfo, &svc, NULL) == STATUS_INVALID_DEVICE_STATE);
    {
        UNICODE_STRING identity;
        PWK_LIBRARY lib;

        CHECK(WkServiceIdentity(&svc, &identity));
        lib = WkFindLibrary(&identity);
        CHECK(commissions == 2 && lib && lib->Info == &li);
    }
    li = libInfo;
    li.Size = sizeof(li) - 1;
    CHECK(WdfRegisterLibrary(&li, &svc, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(WdfRegisterLibrary(NULL, &svc, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(WdfRegisterLibrary(&li, NULL, NULL) == STATUS_INVALID_PARAMETER);
    stopLoader();

    /* bad bind parameters */
    startLoader();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(WdfVersionBind(&drv, &clientPath, NULL, &g) == STATUS_INVALID_PARAMETER);
    bind.FuncTable = NULL;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_PARAMETER);
    newClient(9, 396);
    bind.Size = 8;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_PARAMETER);
    newClient(9, 396);
    bind.Component = (PWCHAR)L"";
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_PARAMETER);
    stopLoader();

    /* the lock is balanced after all of it */
    CHECK(gLock.Depth == 0);
}

static void testEdgeCases(void)
{
    PWDF_COMPONENT_GLOBALS g = NULL;
    WK_WDFLDR_HOST_INTERFACE hi;

    /* a client of another major is refused */
    startLoader();
    regString(KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\2", "Service", "WkMyLib");
    newClient(0, 396);
    bind.Version.Major = 2;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(bind.Module == NULL && libRegisters == 0);
    CHECK(strstr(logbuf, "client axdrv is KMDF major 2, this framework is 1: refused"));
    stopLoader();

    /* an image loaded by ZwLoadDriver is never handed to a host installed later */
    startLoader();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    hi.InterfaceType = &GuidHost; hi.InterfaceSize = sizeof(hi);
    hi.Host.LoadImage = hostLoad; hi.Host.UnloadImage = hostUnload;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(unloads == 0 && decommissions == 0);
    stopLoader();

    /* the library stays while a class is still bound to a client of it */
    startLoader();
    hi.InterfaceType = &GuidHost; hi.InterfaceSize = sizeof(hi);
    hi.Host.LoadImage = hostLoad; hi.Host.UnloadImage = hostUnload;
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == 0);
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == 0);
    newClass();
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(unloads == 0 && libUnregisters == 0 && bind.Module);
    CHECK(strstr(logbuf, "axdrv") != NULL);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfVersionUnbind(&clientPath, &bind, (PWDF_COMPONENT_GLOBALS)&classGlobalsArea) ==
          STATUS_INVALID_PARAMETER);
    WdfVersionUnbindClass(&bind, (PWDF_COMPONENT_GLOBALS)&classGlobalsArea, &cbind);
    CHECK(classUnbinds == 0 && cbind.ClassModule != NULL);
    {
        PVOID cookie = cbind.ClassModule;

        cbind.ClassModule = bind.Module;
        WdfVersionUnbindClass(&bind, g, &cbind);
        CHECK(classUnbinds == 0);
        cbind.ClassModule = cookie;
    }
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(classUnbinds == 1 && cbind.ClassModule == NULL && unloads == 1);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(classUnbinds == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == 0);
    CHECK(unloads == 2 && IsListEmpty(&gLibraries));
    CHECK(strcmp(calls, "LCBLIbuEXUDX") == 0);
    stopLoader();
}

static void installHost(void)
{
    WK_WDFLDR_HOST_INTERFACE hi = { &GuidHost, sizeof(hi), { hostLoad, hostUnload } };

    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_SUCCESS);
}

#ifdef WDFLDR_SEAM
void WdfLdrTestStart(PWDF_LIBRARY_INFO library)
{
    startLoader();
    installHost();
    seamLibrary = library;
}

int WdfLdrTestStop(void)
{
    CHECK(loads == 1 && unloads == 1 && IsListEmpty(&gLibraries));
    stopLoader();
    seamLibrary = NULL;
    return failures;
}
#endif

typedef struct {
    WDF_BIND_INFO Bind;
    WDFFUNC Table[432];
    PWDF_COMPONENT_GLOBALS Globals;
    NTSTATUS Status;
} THREAD_CLIENT;

static void *bindOnThread(void *arg)
{
    THREAD_CLIENT *client = arg;

    client->Status = WdfVersionBind(&drv, &clientPath, &client->Bind, &client->Globals);
    return NULL;
}

static void testConcurrentLoad(void)
{
    THREAD_CLIENT first, second;
    pthread_t a, b;
    int fail;

    for (fail = 0; fail < 2; fail++) {
        startLoader();
        installHost();
        newClient(11, 432);
        memset(&first, 0, sizeof(first));
        memset(&second, 0, sizeof(second));
        first.Bind = second.Bind = bind;
        first.Bind.FuncTable = first.Table;
        second.Bind.FuncTable = second.Table;
        first.Globals = second.Globals = (PWDF_COMPONENT_GLOBALS)&classGlobalsArea;
        registerOnWorker = waitForBind = 1;
        if (fail) commissionStatus = STATUS_ACCESS_DENIED;
        CHECK(pthread_create(&a, NULL, bindOnThread, &first) == 0);
        CHECK(pthread_create(&b, NULL, bindOnThread, &second) == 0);
        CHECK(pthread_join(a, NULL) == 0);
        CHECK(pthread_join(b, NULL) == 0);
        CHECK(loads == 1 && commissions == 1 && eventWaits == 1);
        if (fail) {
            CHECK(first.Status == STATUS_ACCESS_DENIED && second.Status == STATUS_ACCESS_DENIED);
            CHECK(!first.Bind.Module && !second.Bind.Module && !libRegisters);
            CHECK(first.Globals == (PWDF_COMPONENT_GLOBALS)&classGlobalsArea &&
                  second.Globals == first.Globals);
            CHECK(IsListEmpty(&gLibraries) && IsListEmpty(&gClients) && allocations == 0);
            commissionStatus = STATUS_SUCCESS;
            CHECK(WdfVersionBind(&drv, &clientPath, &first.Bind, &first.Globals) == STATUS_SUCCESS);
            CHECK(loads == 2 && commissions == 2);
        } else {
            CHECK(first.Status == STATUS_SUCCESS && second.Status == STATUS_SUCCESS);
            CHECK(first.Bind.Module && second.Bind.Module == first.Bind.Module);
            CHECK(first.Globals == (PWDF_COMPONENT_GLOBALS)globalsArea && second.Globals == first.Globals);
            CHECK(((PWK_LIBRARY)first.Bind.Module)->ClientCount == 2);
            CHECK(WdfVersionUnbind(&clientPath, &second.Bind, second.Globals) == STATUS_SUCCESS);
            CHECK(unloads == 0 && ((PWK_LIBRARY)first.Bind.Module)->ClientCount == 1);
        }
        CHECK(WdfVersionUnbind(&clientPath, &first.Bind, first.Globals) == STATUS_SUCCESS);
        CHECK(unloads == 1 && decommissions == 1 && IsListEmpty(&gLibraries));
        stopLoader();
    }
}

typedef struct {
    PWDF_BIND_INFO Bind;
    PWDF_COMPONENT_GLOBALS Globals;
    WDF_CLASS_BIND_INFO Class;
    NTSTATUS Status;
} THREAD_CLASS;

static void *bindClassOnThread(void *arg)
{
    THREAD_CLASS *client = arg;

    client->Status = WdfVersionBindClass(client->Bind, client->Globals, &client->Class);
    return NULL;
}

static void testConcurrentClassLoad(void)
{
    WDF_BIND_INFO other;
    THREAD_CLASS first, second;
    pthread_t a, b;

    startLoader();
    installHost();
    newClient(11, 432);
    other = bind;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &first.Globals) == STATUS_SUCCESS);
    CHECK(WdfVersionBind(&drv, &clientPath, &other, &second.Globals) == STATUS_SUCCESS);
    newClass();
    first.Bind = &bind;
    second.Bind = &other;
    first.Class = second.Class = cbind;
    registerOnWorker = waitForBind = 1;
    CHECK(pthread_create(&a, NULL, bindClassOnThread, &first) == 0);
    CHECK(pthread_create(&b, NULL, bindClassOnThread, &second) == 0);
    CHECK(pthread_join(a, NULL) == 0);
    CHECK(pthread_join(b, NULL) == 0);
    CHECK(first.Status == STATUS_SUCCESS && second.Status == STATUS_SUCCESS);
    CHECK(loads == 2 && classInits == 1 && eventWaits == 1 && classBinds == 2);
    CHECK(first.Class.ClassModule && second.Class.ClassModule == first.Class.ClassModule);
    CHECK(((PWK_CLASS)first.Class.ClassModule)->ClientCount == 2);
    WdfVersionUnbindClass(&bind, first.Globals, &first.Class);
    CHECK(!unloads && ((PWK_CLASS)second.Class.ClassModule)->ClientCount == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, first.Globals) == STATUS_SUCCESS);
    WdfVersionUnbindClass(&other, second.Globals, &second.Class);
    CHECK(unloads == 1 && classDeinits == 1);
    CHECK(WdfVersionUnbind(&clientPath, &other, second.Globals) == STATUS_SUCCESS);
    CHECK(unloads == 2 && IsListEmpty(&gLibraries));
    stopLoader();
}

static void waitForThread(int *ready)
{
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    while (!*ready)
        CHECK(pthread_cond_wait(&eventChanged, &eventLock) == 0);
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
}

static void testWaitFailures(void)
{
    THREAD_CLIENT first = {0};
    pthread_t worker;
    PWDF_COMPONENT_GLOBALS g = NULL;
    PWK_LIBRARY lib;

    startLoader();
    installHost();
    newClient(9, 396);
    failMutexWait = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_ACCESS_DENIED);
    CHECK(!g && !loads && IsListEmpty(&gClients));

    first.Bind = bind;
    first.Bind.FuncTable = first.Table;
    holdLoad = 1;
    CHECK(pthread_create(&worker, NULL, bindOnThread, &first) == 0);
    waitForThread(&loadEntered);
    failEventWait = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_ACCESS_DENIED);
    earlyEventSuccess = 1;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    failEventWait = (NTSTATUS)0x102; /* STATUS_TIMEOUT is not completion. */
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WkLock() == STATUS_SUCCESS);
    lib = CONTAINING_RECORD(gLibraries.Flink, WK_LIBRARY, Link);
    CHECK(lib->Image.Loading && !lib->Image.Waiters && !lib->Info);
    CHECK(!g && !bind.Module && !unloads);
    WkUnlock();

    CHECK(pthread_mutex_lock(&eventLock) == 0);
    holdLoad = 0;
    CHECK(pthread_cond_broadcast(&eventChanged) == 0);
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
    CHECK(pthread_join(worker, NULL) == 0);
    CHECK(first.Status == STATUS_SUCCESS && loads == 1 && commissions == 1);
    CHECK(WdfVersionUnbind(&clientPath, &first.Bind, first.Globals) == STATUS_SUCCESS);
    CHECK(IsListEmpty(&gLibraries) && IsListEmpty(&gClients));
    stopLoader();
}

static void *unbindOnThread(void *arg)
{
    THREAD_CLIENT *client = arg;

    client->Status = WdfVersionUnbind(&clientPath, &client->Bind, client->Globals);
    return NULL;
}

static void *unbindClassOnThread(void *arg)
{
    THREAD_CLASS *client = arg;

    WdfVersionUnbindClass(client->Bind, client->Globals, &client->Class);
    return NULL;
}

static void testConcurrentRetire(void)
{
    THREAD_CLIENT first = {0}, second = {0};
    pthread_t worker;

    startLoader();
    installHost();
    newClient(11, 432);
    first.Bind = second.Bind = bind;
    first.Bind.FuncTable = first.Table;
    second.Bind.FuncTable = second.Table;
    bindOnThread(&first);
    CHECK(first.Status == STATUS_SUCCESS);
    waitForTeardown = 1;
    CHECK(pthread_create(&worker, NULL, unbindOnThread, &first) == 0);
    waitForThread(&teardownEntered);
    bindOnThread(&second);
    CHECK(pthread_join(worker, NULL) == 0);
    CHECK(first.Status == STATUS_SUCCESS && second.Status == STATUS_SUCCESS);
    CHECK(eventWaits == 1 && loads == 2 && commissions == 2 && unloads == 1);
    CHECK(WdfVersionUnbind(&clientPath, &second.Bind, second.Globals) == STATUS_SUCCESS);
    CHECK(unloads == 2 && IsListEmpty(&gLibraries) && IsListEmpty(&gClients));
    stopLoader();
}

static void testConcurrentClassRetire(void)
{
    WDF_BIND_INFO other;
    THREAD_CLASS first, second;
    pthread_t worker;

    startLoader();
    installHost();
    newClient(11, 432);
    other = bind;
    first.Bind = &bind;
    second.Bind = &other;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &first.Globals) == STATUS_SUCCESS);
    CHECK(WdfVersionBind(&drv, &clientPath, &other, &second.Globals) == STATUS_SUCCESS);
    newClass();
    first.Class = second.Class = cbind;
    bindClassOnThread(&first);
    CHECK(first.Status == STATUS_SUCCESS);
    waitForTeardown = 1;
    CHECK(pthread_create(&worker, NULL, unbindClassOnThread, &first) == 0);
    waitForThread(&teardownEntered);
    bindClassOnThread(&second);
    CHECK(pthread_join(worker, NULL) == 0);
    CHECK(second.Status == STATUS_SUCCESS && !first.Class.ClassModule);
    CHECK(eventWaits == 1 && loads == 3 && classInits == 2 && unloads == 1);
    WdfVersionUnbindClass(&other, second.Globals, &second.Class);
    CHECK(classDeinits == 2 && IsListEmpty(&((PWK_LIBRARY)other.Module)->Classes));
    CHECK(WdfVersionUnbind(&clientPath, &bind, first.Globals) == STATUS_SUCCESS);
    CHECK(WdfVersionUnbind(&clientPath, &other, second.Globals) == STATUS_SUCCESS);
    CHECK(unloads == 3 && IsListEmpty(&gLibraries) && IsListEmpty(&gClients));
    stopLoader();
}

/* After an abandoned operation the records it reserved stay; the harness frees
 * them by hand to end the test. */
static void abandonWorld(void)
{
    refuseMutex = 0;
    CHECK(!loaderDepth && !gLock.Depth);
    CHECK(WkLock() == STATUS_SUCCESS);
    while (!IsListEmpty(&gClients)) {
        PLIST_ENTRY e = gClients.Flink;
        RemoveEntryList(e);
        ExFreePool(CONTAINING_RECORD(e, WK_CLIENT, Link));
    }
    while (!IsListEmpty(&gLibraries)) {
        PWK_LIBRARY lib = CONTAINING_RECORD(gLibraries.Flink, WK_LIBRARY, Link);
        while (!IsListEmpty(&lib->Classes)) {
            PWK_CLASS cls = CONTAINING_RECORD(lib->Classes.Flink, WK_CLASS, Link);
            while (!IsListEmpty(&cls->Clients)) {
                PLIST_ENTRY e = cls->Clients.Flink;
                RemoveEntryList(e);
                ExFreePool(CONTAINING_RECORD(e, WK_CLASS_CLIENT, Link));
            }
            RemoveEntryList(&cls->Link);
            ExFreePool(cls);
        }
        RemoveEntryList(&lib->Link);
        ExFreePool(lib);
    }
    WkUnlock();
    gReady = gHaveHost = FALSE;
    CHECK(pthread_mutex_destroy(&gLock.Lock) == 0);
    CHECK(allocations == 0);
}

static int workerRefused;

static void *unbindRefusedOnThread(void *arg)
{
    THREAD_CLIENT *client = arg;

    client->Status = WdfVersionUnbind(&clientPath, &client->Bind, client->Globals);
    workerRefused = refusedMutex;
    refuseMutex = 0;
    return NULL;
}

/* A mutex refusal that lasts until the caller returns (the VMM's, from
 * outside its threads during a pass) abandons the operation at once: one
 * refusal consumed, its records kept, its waiters woken and refused. */
static void testPersistentRefusal(void)
{
    THREAD_CLIENT first = {0}, second = {0};
    PWDF_COMPONENT_GLOBALS g = NULL;
    pthread_t worker;
    PWK_LIBRARY lib;

    /* after the library's register-client callback */
    startLoader();
    installHost();
    newClient(9, 396);
    refuseAfter = 'B';
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(refusedMutex == 1 && strstr(logbuf, "operation abandoned"));
    refuseMutex = 0;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(libRegisters == 1 && !unloads);
    abandonWorld();

    /* after a class unbind: VOID, so logged; the class stays bound */
    startLoader();
    installHost();
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    newClass();
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_SUCCESS);
    refuseAfter = 'u';
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(refusedMutex == 1 && strstr(logbuf, "class unbind of client axdrv abandoned"));
    CHECK(strstr(logbuf, "status 0xc0000184") != NULL);
    refuseMutex = 0;
    CHECK(classUnbinds == 1 && cbind.ClassModule && !classDeinits && !unloads);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_INVALID_DEVICE_STATE);
    abandonWorld();

    /* after the host's unload during the last client's teardown, with a bind
     * waiting: the waiter is woken and refused, nothing is loaded again */
    startLoader();
    installHost();
    newClient(11, 432);
    first.Bind = second.Bind = bind;
    first.Bind.FuncTable = first.Table;
    second.Bind.FuncTable = second.Table;
    bindOnThread(&first);
    CHECK(first.Status == STATUS_SUCCESS);
    waitForTeardown = 1;
    refuseAfter = 'X';
    workerRefused = 0;
    CHECK(pthread_create(&worker, NULL, unbindRefusedOnThread, &first) == 0);
    waitForThread(&teardownEntered);
    bindOnThread(&second);
    CHECK(pthread_join(worker, NULL) == 0);
    CHECK(workerRefused == 1 && first.Status == STATUS_INVALID_DEVICE_STATE);
    CHECK(second.Status == STATUS_INVALID_DEVICE_STATE && !second.Bind.Module);
    CHECK(eventWaits == 1 && loads == 1 && unloads == 1 && decommissions == 1);
    abandonWorld();

    /* a waiter's own reacquisition: it stays counted, the library stays */
    startLoader();
    installHost();
    newClient(9, 396);
    memset(&first, 0, sizeof(first));
    first.Bind = bind;
    first.Bind.FuncTable = first.Table;
    holdLoad = 1;
    CHECK(pthread_create(&worker, NULL, bindOnThread, &first) == 0);
    waitForThread(&loadEntered);
    failEventWait = STATUS_ACCESS_DENIED;
    failWaitRelock = STATUS_INVALID_PARAMETER;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(refusedMutex == 1);
    refuseMutex = 0;
    CHECK(WkLock() == STATUS_SUCCESS);
    lib = CONTAINING_RECORD(gLibraries.Flink, WK_LIBRARY, Link);
    CHECK(lib->Image.Waiters == 1);
    WkUnlock();
    CHECK(pthread_mutex_lock(&eventLock) == 0);
    holdLoad = 0;
    CHECK(pthread_cond_broadcast(&eventChanged) == 0);
    CHECK(pthread_mutex_unlock(&eventLock) == 0);
    CHECK(pthread_join(worker, NULL) == 0);
    CHECK(first.Status == STATUS_SUCCESS);
    CHECK(WdfVersionUnbind(&clientPath, &first.Bind, first.Globals) == STATUS_SUCCESS);
    CHECK(!unloads && !decommissions && !IsListEmpty(&gLibraries));
    abandonWorld();
}

/* A teardown callback binding its own retiring service on its own thread is
 * refused at once; it never waits for the event its thread sets. */
static void testTeardownReentry(void)
{
    static WDFFUNC other[432];
    PWDF_COMPONENT_GLOBALS g = NULL;

    startLoader();
    installHost();
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    reenterBind = bind;
    reenterBind.Module = NULL;
    reenterBind.FuncTable = other;
    reenterLibrary = 1;
    reenterStatus = STATUS_SUCCESS;
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(reenterStatus == STATUS_INVALID_DEVICE_STATE && !eventWaits);
    CHECK(strstr(logbuf, "re-entered the load or teardown of its own service"));
    CHECK(decommissions == 1 && unloads == 1 && IsListEmpty(&gLibraries) && IsListEmpty(&gClients));
    stopLoader();

    startLoader();
    installHost();
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    reenterBind = bind;
    reenterBind.Module = NULL;
    reenterBind.FuncTable = other;
    CHECK(WdfVersionBind(&drv, &clientPath, &reenterBind, &reenterGlobals) == STATUS_SUCCESS);
    newClass();
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_SUCCESS);
    reenterClassBind = cbind;
    reenterClassBind.ClassModule = NULL;
    reenterClass = 1;
    reenterStatus = STATUS_SUCCESS;
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(reenterStatus == STATUS_INVALID_DEVICE_STATE && !eventWaits && !reenterClassBind.ClassModule);
    CHECK(classDeinits == 1 && unloads == 1 && classBinds == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(WdfVersionUnbind(&clientPath, &reenterBind, reenterGlobals) == STATUS_SUCCESS);
    CHECK(unloads == 2 && IsListEmpty(&gLibraries));
    stopLoader();
}

/* Any status a route or the kernel returns is a status: none means "mutex
 * lost", and the loader keeps and releases its mutex as for any failure. */
static void testForeignLoadStatus(void)
{
    static const NTSTATUS odd[2] = { (NTSTATUS)0xE0000002L, (NTSTATUS)0xE0000001L };
    PWDF_COMPONENT_GLOBALS g = NULL;
    int i, hosted;

    for (hosted = 0; hosted < 2; hosted++)
        for (i = 0; i < 2; i++) {
            startLoader();
            if (hosted) installHost();
            newClient(9, 396);
            forcedLoadStatus = odd[i];
            CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == odd[i]);
            CHECK(!loaderDepth && !gLock.Depth && IsListEmpty(&gClients) && IsListEmpty(&gLibraries));
            forcedLoadStatus = STATUS_SUCCESS;
            CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
            CHECK(!loaderDepth && !gLock.Depth);
            newClass();
            forcedLoadStatus = odd[i];
            CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INSUFFICIENT_RESOURCES);
            CHECK(!loaderDepth && !gLock.Depth && !cbind.ClassModule);
            forcedLoadStatus = STATUS_SUCCESS;
            CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
            stopLoader();
        }
}

/* Commission and class initialization on a registration worker (a native
 * load's DriverEntry on a system thread) that bind the service being loaded
 * are refused at once: the load waits for that worker. */
static void testRegistrationReentry(void)
{
    static WDFFUNC other[432];
    PWDF_COMPONENT_GLOBALS g = NULL;

    startLoader();
    installHost();
    newClient(11, 432);
    reenterBind = bind;
    reenterBind.FuncTable = other;
    registerOnWorker = 1;
    reenterCommission = 1;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(reenterStatus == STATUS_INVALID_DEVICE_STATE && !eventWaits && !reenterBind.Module);
    CHECK(strstr(logbuf, "re-entered the load or teardown of its own service"));
    CHECK(loads == 1 && commissions == 1 && IsListEmpty(&gClients) == 0);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    stopLoader();

    startLoader();
    installHost();
    newClient(11, 432);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    reenterBind = bind;
    reenterBind.Module = NULL;
    reenterBind.FuncTable = other;
    CHECK(WdfVersionBind(&drv, &clientPath, &reenterBind, &reenterGlobals) == STATUS_SUCCESS);
    newClass();
    reenterClassBind = cbind;
    registerOnWorker = 1;
    reenterInit = 1;
    reenterStatus = STATUS_SUCCESS;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_SUCCESS);
    CHECK(reenterStatus == STATUS_INVALID_DEVICE_STATE && !eventWaits && !reenterClassBind.ClassModule);
    CHECK(classInits == 1 && classBinds == 1);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(WdfVersionUnbind(&clientPath, &reenterBind, reenterGlobals) == STATUS_SUCCESS);
    CHECK(IsListEmpty(&gLibraries));
    stopLoader();
}

/* The paths a service is registered by, the alphabet of a service name and
 * the type of the Service value. */
static void testServiceForms(void)
{
    static const char key[] = KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1";
    static const WCHAR *const badPaths[] = {
        L"\\Registry\\Machine\\System\\ControlSet01\\Services\\WkMyLib",
        L"\\Registry\\Machine\\System\\ControlSet0012\\Services\\WkMyLib",
        L"\\Registry\\Machine\\Software\\CurrentControlSet\\Services\\WkMyLib",
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wk\x00c4Lib",
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wk My",
        L"Wk\x00e9",
    };
    PWDF_COMPONENT_GLOBALS g = NULL;
    UNICODE_STRING service;
    size_t i;

    /* NT's resolved path, lower case: the registration meets its load */
    startLoader();
    newClient(9, 396);
    controlSetPath = 1;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(zwLoads == 1 && commissions == 1 && libRegisters == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    stopLoader();

    startLoader();
    initLibraryInfo();
    initClassInfo();
    for (i = 0; i < sizeof(badPaths) / sizeof(badPaths[0]); i++) {
        RtlInitUnicodeString(&service, badPaths[i]);
        CHECK(WdfRegisterLibrary(&libInfo, &service, NULL) == STATUS_INVALID_PARAMETER);
        CHECK(WdfRegisterClassLibrary(&classInfo, &service, NULL) == STATUS_INVALID_PARAMETER);
    }
    CHECK(!commissions && !classInits && IsListEmpty(&gLibraries));

    /* a Service value outside the alphabet, and one of type REG_EXPAND_SZ */
    newClient(9, 396);
    regString(key, "Service", "Wk\xc4Lib");
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_PARAMETER);
    CHECK(strstr(logbuf, "rejected Service value 'Wk?Lib'") && !zwLoads);
    regRows = 0;
    regString(key, "Service", "WkMyLib");
    reg[regRows - 1].type = REG_EXPAND_SZ;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(!zwLoads && !bind.Module && IsListEmpty(&gClients));
    stopLoader();
}

static void testServiceIdentity(void)
{
    static const char key[] = KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1";
    static const char *const bad[] = {
        "wDf01000", "WkNested\\WkMyLib", "Foreign", "WkBad/Name", "WkBad:Name", "...", ""
    };
    PWDF_COMPONENT_GLOBALS g = NULL;
    WDF_BIND_INFO other;
    UNICODE_STRING service;
    size_t i;

    startLoader();
    newClient(9, 396);
    regString(key, "Service", "WkMyLib");
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(zwLoads == 1 && commissions == 1 && libRegisters == 1);
    other = bind;
    other.Module = NULL;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        regRows = 0;
        logbuf[0] = 0;
        regString(key, "Service", bad[i]);
        CHECK(WdfVersionBind(&drv, &clientPath, &other, &g) == STATUS_INVALID_PARAMETER);
        CHECK(strstr(logbuf, "rejected Service value") && strstr(logbuf, bad[i]));
    }
    RtlInitUnicodeString(&service, WK_WDFLDR_SERVICES L"Nested\\WkMyLib");
    CHECK(WdfRegisterLibrary(&libInfo, &service, NULL) == STATUS_INVALID_PARAMETER);
    initClassInfo();
    RtlInitUnicodeString(&service, WK_WDFLDR_SERVICES L"Nested\\WkMyClass0101");
    CHECK(WdfRegisterClassLibrary(&classInfo, &service, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(zwLoads == 1 && commissions == 1 && libRegisters == 1);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    stopLoader();
}

static void testNativeReferences(void)
{
    PWDF_COMPONENT_GLOBALS g = NULL;
    UNICODE_STRING service;
    PWK_LIBRARY lib;

    startLoader();
    newClient(9, 396);
    RtlInitUnicodeString(&providerName, L"\\Device\\WkFramework");
    providerStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(zwLoads == 1 && providerOpens == 1 && !commissions && !providerReferences);
    CHECK(IsListEmpty(&gLibraries));
    providerStatus = STATUS_SUCCESS;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    lib = bind.Module;
    CHECK(zwLoads == 2 && commissions == 1 && providerReferences == 1);
    initClassInfo();
    RtlInitUnicodeString(&service, L"WkMyClass0101");
    CHECK(WdfRegisterClassLibrary(&classInfo, &service, &providerName) == STATUS_SUCCESS);
    CHECK(providerReferences == 2);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(providerReferences == 2 && !unloads);
    /* The harness simulates dropping the records, which is the first
     * point at which the service can be considered removable. */
    CHECK(WkLock() == STATUS_SUCCESS);
    WkDropClass(CONTAINING_RECORD(lib->Classes.Flink, WK_CLASS, Link));
    CHECK(providerReferences == 2);     /* released after the mutex */
    WkUnlock();
    CHECK(providerReferences == 1);
    CHECK(WkLock() == STATUS_SUCCESS);
    WkDropLibrary(lib);
    WkUnlock();
    CHECK(providerReferences == 0);
    providerStatus = STATUS_NOT_SUPPORTED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(zwLoads == 3 && commissions == 2 && providerOpens == 4 && !providerReferences);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    stopLoader();
}

static void testRegistrationOutlivesLoad(void)
{
    PWDF_COMPONENT_GLOBALS g = NULL;
    int classProvider;

    for (classProvider = 0; classProvider < 2; classProvider++) {
        startLoader();
        installHost();
        newClient(9, 396);
        if (classProvider) {
            CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
            newClass();
        }
        lateRegistration = 1;
        if (classProvider)
            CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INVALID_DEVICE_STATE);
        else
            CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
        CHECK(strstr(logbuf, "registration outlived the load"));
        CHECK(!unloads && !IsListEmpty(&gLibraries));
        CHECK(pthread_mutex_lock(&eventLock) == 0);
        lateRegistration = 0;
        CHECK(pthread_cond_broadcast(&eventChanged) == 0);
        CHECK(pthread_mutex_unlock(&eventLock) == 0);
        CHECK(pthread_join(registrationWorker, NULL) == 0);
        CHECK(lateStart.Status == STATUS_INVALID_DEVICE_STATE);
        if (classProvider) {
            CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INVALID_DEVICE_STATE);
            CHECK(!cbind.ClassModule && !classBinds);
            CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
        } else {
            CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
            CHECK(!bind.Module && !libRegisters);
        }
        CHECK(loads == 1 + classProvider && !unloads);
        stopLoader();
    }
}

static void testRegistryErrors(void)
{
    static const char key[] = KIT_ROOT "\\Kmdf\\KmdfLibrary\\Versions\\1";
    PWDF_COMPONENT_GLOBALS sentinel = (PWDF_COMPONENT_GLOBALS)&classGlobalsArea, g = sentinel;
    char longValue[100];

    startLoader();
    installHost();
    newClient(9, 396);

    openError = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_ACCESS_DENIED);
    openError = STATUS_OBJECT_PATH_NOT_FOUND;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(serviceKeyAttributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);

    openError = STATUS_SUCCESS;
    regDword(key, "OtherValue", 1);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    CHECK(strstr(lastService, KIT_SERVICES "WkWdf01000") != NULL);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);

    regRows = 0;
    regDword(key, "Service", 1);
    g = sentinel;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_TYPE_MISMATCH);
    queryError = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_ACCESS_DENIED);
    queryError = STATUS_OBJECT_PATH_NOT_FOUND;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_OBJECT_PATH_NOT_FOUND);
    queryError = STATUS_SUCCESS;
    regRows = 0;
    memset(longValue, 'a', sizeof(longValue) - 1);
    longValue[sizeof(longValue) - 1] = 0;
    regString(key, "Service", longValue);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_NAME_TOO_LONG);
    reg[0].dataLen = 1000;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_BUFFER_OVERFLOW);
    CHECK(g == sentinel && !bind.Module && loads == 2 && unloads == 2);
    CHECK(strstr(logbuf, "axdrv refused") != NULL);
    stopLoader();
}

static void testAllocationFailures(void)
{
    PWDF_COMPONENT_GLOBALS sentinel = (PWDF_COMPONENT_GLOBALS)&classGlobalsArea;
    PWDF_COMPONENT_GLOBALS g;
    UNICODE_STRING libService, classService;
    int i;

    startLoader();
    installHost();
    newClient(9, 396);
    memset(table, 0, sizeof(table));
    for (i = 1; i <= 2; i++) {
        failAlloc = i;
        g = sentinel;
        CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(!bind.Module && g == sentinel && !table[0] && !loads && !allocations);
        CHECK(IsListEmpty(&gClients) && IsListEmpty(&gLibraries));
    }
    RtlInitUnicodeString(&libService, WK_WDFLDR_SERVICES L"WkWdf01000");
    RtlInitUnicodeString(&classService, WK_WDFLDR_SERVICES L"WkMyClass0101");
    initLibraryInfo();
    failAlloc = 1;
    CHECK(WdfRegisterLibrary(&libInfo, &libService, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(IsListEmpty(&gLibraries) && commissions == 0 && !allocations);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);

    initClassInfo();
    failAlloc = 1;
    CHECK(WdfRegisterClassLibrary(&classInfo, &classService, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!classInits && allocations == 2);
    newClass();
    for (i = 1; i <= 2; i++) {
        failAlloc = i;
        CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(!cbind.ClassModule && !classBinds && allocations == 2);
        CHECK(IsListEmpty(&((PWK_LIBRARY)bind.Module)->Classes));
        CHECK(((PWK_LIBRARY)bind.Module)->ClientCount == 1);
    }
    CHECK(loads == 2 && unloads == 1 && classInits == 1 && classDeinits == 1);
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_SUCCESS);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(loads == 3 && unloads == 3 && IsListEmpty(&gLibraries));
    CHECK(strcmp(calls, "LCBLIEXLIbuEXUDX") == 0);
    stopLoader();
}

static void testCallbackFailures(void)
{
    PWDF_COMPONENT_GLOBALS sentinel = (PWDF_COMPONENT_GLOBALS)&classGlobalsArea, g = sentinel;
    WK_WDFLDR_HOST_INTERFACE hi = { &GuidHost, sizeof(hi), { hostLoad, NULL } };
    WDF_CLASS_LIBRARY_INFO duplicate;
    UNICODE_STRING service;

    startLoader();
    installHost();
    newClient(9, 396);
    memset(table, 0, sizeof(table));
    registerStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_ACCESS_DENIED);
    CHECK(!bind.Module && g == sentinel && !table[0] && IsListEmpty(&gLibraries) && !allocations);
    CHECK(strcmp(calls, "LCBDX") == 0);
    registerStatus = STATUS_SUCCESS;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);

    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_INVALID_DEVICE_STATE);
    installHost();                     /* same table is accepted with a mapping */
    newClass();
    classInitStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!cbind.ClassModule && !classBinds && !classDeinits);
    classInitStatus = STATUS_SUCCESS;
    classBindStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_ACCESS_DENIED);
    CHECK(!cbind.ClassModule && classBinds == 1 && classDeinits == 1);
    classBindStatus = STATUS_SUCCESS;
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_SUCCESS);

    RtlInitUnicodeString(&service, WK_WDFLDR_SERVICES L"WkMyClass0101");
    duplicate = classInfo;
    duplicate.Size = sizeof(duplicate) - 1;
    CHECK(WdfRegisterClassLibrary(&duplicate, &service, NULL) == STATUS_INVALID_PARAMETER);
    duplicate.Size = sizeof(duplicate);
    duplicate.ClassLibraryUnbindClient = NULL;
    CHECK(WdfRegisterClassLibrary(&duplicate, &service, NULL) == STATUS_INVALID_PARAMETER);
    duplicate = classInfo;
    CHECK(WdfRegisterClassLibrary(&duplicate, &service, NULL) == STATUS_INVALID_DEVICE_STATE);
    CHECK(((PWK_CLASS)cbind.ClassModule)->Info == &classInfo && classInits == 3);
    {
        WDF_BIND_INFO other = bind;
        PWDF_COMPONENT_GLOBALS otherGlobals;

        other.Module = NULL;
        CHECK(WdfVersionBind(&drv, &clientPath, &other, &otherGlobals) == STATUS_SUCCESS);
        WdfVersionUnbindClass(&other, otherGlobals, &cbind);
        CHECK(!classUnbinds && cbind.ClassModule);
        CHECK(WdfVersionUnbind(&clientPath, &other, otherGlobals) == STATUS_SUCCESS);
    }
    WdfVersionUnbindClass(&bind, g, &cbind);

    unregisterStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_ACCESS_DENIED);
    CHECK(bind.Module && ((PWK_LIBRARY)bind.Module)->ClientCount == 1 && allocations == 2);
    CHECK(libUnregisters == 2 && decommissions == 1 && unloads == 3);
    unregisterStatus = STATUS_SUCCESS;
    decommissionStatus = STATUS_ACCESS_DENIED;
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(!bind.Module && !IsListEmpty(&gLibraries) && decommissions == 2 && unloads == 3);
    g = sentinel;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(!bind.Module && g == sentinel && loads == 5 && allocations == 1);
    CHECK(strcmp(calls, "LCBDXLCBLILIbEXLIbBUuEXUUD") == 0);
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_INVALID_DEVICE_STATE);
    stopLoader();
}

static void testInitializer(void)
{
    PWDF_COMPONENT_GLOBALS g;
    WK_WDFLDR_HOST_INTERFACE hi = { &GuidHost, sizeof(hi), { hostLoad, hostUnload } };
    UNICODE_STRING name;
    ULONG value = 7;
    int n;

    resetWorld();
    irql = 1;
    CHECK(DllInitialize(NULL) == STATUS_INVALID_DEVICE_STATE && !gReady);
    irql = PASSIVE_LEVEL;
    CHECK(DllInitialize(NULL) == STATUS_SUCCESS && gReady);
    installHost();
    newClient(9, 396);
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_SUCCESS);
    n = openedN;
    CHECK(DriverEntry(&drv, NULL) == STATUS_SUCCESS);
    CHECK(DllInitialize(NULL) == STATUS_SUCCESS);
    CHECK(openedN == n && WkFindClient(&bind) && drv.DriverUnload == NULL);

    RtlInitUnicodeString(&name, L"DbgPrintOn");
    newClass();
    irql = 1;
    CHECK(WdfVersionBind(&drv, &clientPath, &bind, &g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfVersionBindClass(&bind, g, &cbind) == STATUS_INVALID_DEVICE_STATE);
    WdfVersionUnbindClass(&bind, g, &cbind);
    CHECK(WdfRegisterLibrary(&libInfo, &clientPath, NULL) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfRegisterClassLibrary(&classInfo, &clientPath, NULL) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfLdrQueryInterface((PWDF_INTERFACE_HEADER)&hi) == STATUS_INVALID_DEVICE_STATE);
    CHECK(WdfLdrDiagnosticsValueByNameAsULONG(&name, &value) == STATUS_INVALID_DEVICE_STATE && value == 7);
    irql = PASSIVE_LEVEL;

    CHECK(WdfVersionUnbind(&clientPath, &bind, g) == STATUS_SUCCESS);
    CHECK(IsListEmpty(&gLibraries) && openedN == n);
    stopLoader();

    startLoader();
    n = openedN;
    CHECK(DllInitialize(NULL) == STATUS_SUCCESS && gReady && openedN == n);
    stopLoader();
}

int main(void)
{
    CHECK(sizeof(WDFFUNC) == sizeof(void *));
#if defined(__x86_64__)
    /* the amd64 layouts (WDFLDR.SYS built by WDK 7.1's amd64 compiler): LP64 here
     * has the same sizes and offsets as Windows x64 for these structures */
    CHECK(sizeof(WDF_BIND_INFO) == 48 && offsetof(WDF_BIND_INFO, Component) == 8 &&
          offsetof(WDF_BIND_INFO, Version) == 16 && offsetof(WDF_BIND_INFO, FuncCount) == 28 &&
          offsetof(WDF_BIND_INFO, FuncTable) == 32 && offsetof(WDF_BIND_INFO, Module) == 40);
    CHECK(sizeof(CLIENT_INFO) == 16 && offsetof(CLIENT_INFO, RegistryPath) == 8);
    CHECK(sizeof(WDF_LIBRARY_INFO) == 56 && offsetof(WDF_LIBRARY_INFO, LibraryRegisterClient) == 24 &&
          offsetof(WDF_LIBRARY_INFO, Version) == 40);
    CHECK(sizeof(WDF_CLASS_BIND_INFO) == 80 && offsetof(WDF_CLASS_BIND_INFO, ClassModule) == 72);
    CHECK(sizeof(WDF_CLASS_LIBRARY_INFO) == 48);
#elif defined(__i386__)
    CHECK(sizeof(WDF_BIND_INFO) == 32 && sizeof(CLIENT_INFO) == 8 && sizeof(WDF_LIBRARY_INFO) == 32 &&
          sizeof(WDF_CLASS_BIND_INFO) == 44 && sizeof(WDF_CLASS_LIBRARY_INFO) == 32);
#endif
    testTables();
    testMinorRefusal();
    testClientInfo();
    testKitKeyOnly();
    testPrivateHostCheck();
    testHostRoute();
    testInterfaces();
    testClasses();
    testRegisterLibrary();
    testEdgeCases();
    testConcurrentLoad();
    testConcurrentClassLoad();
    testWaitFailures();
    testConcurrentRetire();
    testConcurrentClassRetire();
    testServiceIdentity();
    testNativeReferences();
    testRegistrationOutlivesLoad();
    testPersistentRefusal();
    testTeardownReentry();
    testForeignLoadStatus();
    testRegistrationReentry();
    testServiceForms();
    testRegistryErrors();
    testAllocationFailures();
    testCallbackFailures();
    testInitializer();
    printf("wdfldr_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
