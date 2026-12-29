/* Host test of the stage-2 Plug and Play manager's lifecycle
 * (src/kernel/vxd_pnp.c; design record 0004, sections 3.9 to 3.11), linked
 * with the real I/O manager, scheduler and objects: CONFIGMG is a stand-in
 * that keeps a devnode table and calls the handlers vxd_pnp.c registers, and
 * a model WDM bus driver answers the IRPs. CONFIGMG's calls are made from
 * outside any dispatch pass, as CONFIGMG makes them, so that the manager's
 * synchronous answers drive the passes themselves.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#include <ucontext.h>
#include "vxd_pnp.h"
#include "vxd_tree.h"
#include "wdm600.h"
#include "wdmnotify.h"
#include "wk_gate.h"
#include "wk_audio.h"
#include "wkaudpol.h"
#include "wdmcpu.h"
#include "../include/wkdevcap.h"

static ULONG wdmLevel = WK_WDM_IMPLEMENTED;
ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;
static char debugText[65536];

static int autoTick;                    /* each reading advances 1 ms: runSync's timeout can pass */
static ULONG spinLimit;                 /* past this clock a caller spins without end */
ULONG WkPlatMilliseconds(VOID)
{
    if (autoTick) ++clockMs;
    if (spinLimit && clockMs > spinLimit) {
        printf("FAIL a caller spins without end\n");
        exit(1);
    }
    return clockMs;
}
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
static int passesAsked;
VOID WkPlatRequestPass(VOID) { ++passesAsked; }
static ULONG timerDelay;
VOID WkPlatArmTimer(ULONG ms) { timerDelay = ms; }
static ULONG physicalIf;
static void (*interruptRestoreHook)(void);
static unsigned interruptLocks;
static unsigned haltAttempts, halts, refuseAttempt;
static int haltWithWork, haltWithIfClear;
static unsigned haltPasses[16];
static unsigned noAdvanceAttempt;
static unsigned passReturns, dpcPass;
static volatile LONG *idleDone;
static const unsigned char *idleClockSteps;
static unsigned idleStepCount, idleDpcPass;
static KDPC idleProbeDpc;
static int idleDpcQueued, idleDpcRan;


ULONG WkPlatDisable(VOID)
{
    ULONG token = physicalIf;
    physicalIf = 0;
    ++interruptLocks;
    return token;
}
VOID WkPlatRestore(ULONG token)
{
    void (*hook)(void) = interruptRestoreHook;
    interruptRestoreHook = NULL;
    physicalIf = token & WK_PLAT_INTERRUPT_FLAG;
    if (hook) hook();
}
#ifdef WK_CM_TRACE
ULONG WkPlatTickCount(BOOLEAN *armed)
{
    *armed = TRUE;                      /* An armed VMM callback can stay deferred. */
    return 0;
}
#endif

BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    if (idleDone && haltAttempts < sizeof(haltPasses) / sizeof(haltPasses[0]))
        haltPasses[haltAttempts] = passReturns;
    ++haltAttempts;
    if (!(token & WK_PLAT_INTERRUPT_FLAG) || physicalIf) ++haltWithIfClear;
    if (idleDpcQueued || (dpcPass && dpcPass == passReturns)) ++haltWithWork;
    if (haltAttempts == refuseAttempt) return FALSE;
    ++halts;
    *clockAdvanced = (BOOLEAN)(haltAttempts != noAdvanceAttempt);
    if (*clockAdvanced) clockMs += idleDone ? 1 : 30;
    return TRUE;
}
VOID WkPlatDebug(PCSTR text)
{
    size_t used = strlen(debugText);
    /* End the probe window at the resolver's log if no guard restored interrupts. */
    interruptRestoreHook = NULL;
    if (used + strlen(text) + 1 < sizeof(debugText)) strcat(debugText, text);
}
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }
BOOLEAN WkRegReadString(HANDLE handle, PCSTR name, PCHAR out, ULONG bytes)
{
    (void)handle; (void)name; (void)out; (void)bytes;
    return FALSE;
}

typedef struct {
    char Id[200];
    WK_CMCONFIGHANDLER Handler;
    unsigned long Ref;
    WK_CMENUMHANDLER Enumerator;
    WK_DEVNODE Parent;
    int Removed;
    char HardwareId[200], Description[64];
    unsigned long Status, Problem;
    const char *DevLoader[2];
    unsigned long DevLoaderType[2], DeviceVxDsType[2];
    int PremarkRegistry, LoaderReadFails, DeviceVxDsReadFails, StatusReadFails;
    int DriverRefReadFails, DriverRefUnwritten, RegisterFails, NoNtDriver;
    WK_CONFIGRET NtDriverError;
    int EnumeratorRefused, WithholdStartEnum;
    unsigned Registrations, DriverRefReads;
    unsigned long OtherDriverRef;
    char MediaLink[11];
    BOOLEAN MediaClass;
} DEVNODE_;

static DEVNODE_ *dn(WK_DEVNODE handle);
static int inAppy;
enum { CHILD_PROPS_READY = 1, CHILD_PROPS_HEALTHY, CHILD_PROPS_UNCONFIGURED,
    CHILD_PROPS_REMOVED, CHILD_PROPS_HOSTED, CHILD_PROPS_LOCAL,
    CHILD_PROPS_SHUTDOWN_QUEUE, CHILD_PROPS_SHUTDOWN_APPY, CHILD_PROPS_PRESERVE, CHILD_PROPS_OWNED,
    CHILD_PROPS_READ_FAILURE, CHILD_PROPS_WDMKIT, CHILD_PROPS_IOS, CHILD_PROPS_VXDS,
    CHILD_PROPS_REFUSED, CHILD_PROPS_DEFERRED, CHILD_PROPS_EXHAUSTED, CHILD_PROPS_SETUP_FAILED,
    CHILD_PROPS_DELETED, CHILD_PROPS_GONE, CHILD_PROPS_REUSED, CHILD_PROPS_PENDING_GONE,
    CHILD_PROPS_PENDING_REUSED, CHILD_PROPS_PENDING_BOUND,
    CHILD_PROPS_APPY_BOUND, CHILD_PROPS_APPY_READ_FAILURE, CHILD_PROPS_APPY_WDMKIT,
    CHILD_PROPS_SYNC_BUSY, CHILD_PROPS_WRITE_RETRY, CHILD_PROPS_SAME_ID, CHILD_PROPS_MEDIA_FIRST,
    CHILD_PROPS_OTHER_LOADER, CHILD_PROPS_NO_LOADER, CHILD_PROPS_DISABLED, CHILD_PROPS_98ME,
    CHILD_PROPS_PUBLISHING, CHILD_PROPS_WRITE_EXHAUSTED, CHILD_PROPS_UNLOCATABLE,
    CHILD_PROPS_PUBLICATION_READ_FAILURE, CHILD_PROPS_RETRY_BOUND, CHILD_PROPS_RETRY_NO_TEXT,
    CHILD_PROPS_NO_SOFTWARE_KEY };
static int childPropertyCase, childReadyCalls, childLiveText, childLiveCaps;
static DEVNODE_ *queriedChild;
static PIRP heldChildCaps;
static int refuseChildDescription;
static WK_DEVNODE unlocatableChild;
static WK_DEVNODE publishingParent;
static unsigned long cmVersion = 0x0400;
static ULONG cmServiceCount = 0x5B;
static unsigned problemCalls;
static WK_CONFIGRET problemResult;
static unsigned bindingOpens, bindingCloses;

unsigned long WkCmGetVersion(VOID) { return cmVersion; }

/* In ordinary lifecycle cases the class branch has no filters. */
static const char classPath[] = "System\\CurrentControlSet\\Services\\Class\\MODEL";
static const char *filterValues[4];
static unsigned filterBytes[4];
static int classOpens, classCloses;
static WK_CONFIGRET nodeKeyError;
static const char *enumDriver;
static ULONG enumDriverBytes, enumDriverType;
static int enumAttempts, enumOpens, enumQueries, enumCloses;
static LONG enumOpenError;
static int readyDuringLookup, resourceReads, emptyAllocation;
static void (*onWorkerEnumLookup)(void);
static WK_DEVNODE deferredNode;
static WK_CONFIGRET resourceError;
static ULONG replayMemory;
static unsigned allocatedIrqCount = 1;
static WK_FILE_WORKER_STATUS fileWorkerStatus = WK_FILE_WORKER_READY;

WK_FILE_WORKER_STATUS WkFileWorkerStatus(VOID) { return fileWorkerStatus; }
static BOOLEAN nativeBusy, busyAtHold;
BOOLEAN WkFileNativeBusy(VOID) { return nativeBusy; }
static ULONG busySince;
static BOOLEAN fileBusy;               /* one file request of the worker's since then */
BOOLEAN WkFileNativeHeld(VOID) { return nativeBusy && clockMs - busySince >= 1000; }
/* A STOP_DEVICE behind the file worker, which runs only while the caller
 * blocks: after workerTurns of its blocks the worker has answered. */
static int workerTurns, callerBlocks;
static BOOLEAN workerClosed;
static ULONG closedClock;
static int closeAt;                    /* Kernel32_Shutdown after this many blocks, 0: never */
static void workerAnswers(void);
static int callersWaiting, watchBusy, appyInWait;
static void deliverAppy(void);
static KDPC busyDpc;
/* The writer of the log that survives a hang (record 0198): the waiting
 * caller, from its first pass to whichever way out of the wait it takes. */
static int logServes;
static BOOLEAN logServe(VOID)
{
    CHECK(callersWaiting && WkSchedPumpHere() && !WkSchedInPass());
    ++logServes;
    return TRUE;
}
BOOLEAN WkFileCallerBegins(VOID) { CHECK(++callersWaiting < 3); return TRUE; }
VOID WkFileCallerEnds(BOOLEAN able) { CHECK(able && --callersWaiting >= 0); passesAsked = 0; }
BOOLEAN WkFileCallerWaiting(VOID) { return callersWaiting != 0; }
static BOOLEAN cannotYield;
BOOLEAN WkFileCallerYields(VOID) { return (BOOLEAN)(callersWaiting && !cannotYield); }
BOOLEAN WkFileBlockCaller(volatile LONG *done)
{
    CHECK(!WkSchedInPass() && callersWaiting && (!WkSchedLogServe || WkSchedPumpHere()));
    if (*done || !workerTurns) return FALSE;
    WkPnpSubmitNative();               /* an event of the wait */
    if (appyInWait) deliverAppy();
    if (nativeBusy && watchBusy) WvKeInsertQueueDpc(&busyDpc, NULL, NULL);
    if (++callerBlocks == closeAt) { workerClosed = TRUE; closedClock = clockMs; }
    clockMs += 5;
    if (!--workerTurns) workerAnswers();
    return TRUE;
}
/* Told to leave, the caller runs no pass any more: this DPC would count it. */
static KDPC leaveDpc;
static int passesAfterLeave;
static VOID NTAPI leaveRan(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    ++passesAfterLeave;
}
/* The same for a pass in the second that the worker's call is let run. */
static int passesWhileBusy;
static VOID NTAPI busyRan(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    if (nativeBusy) ++passesWhileBusy;
}
WK_FILE_LEAVE WkFileLeaveCaller(VOID)
{
    BOOLEAN closed = (BOOLEAN)(workerClosed && clockMs - closedClock >= 10000);
    if (!closed && !(nativeBusy && clockMs - busySince >= 10000) && !(fileBusy && clockMs - busySince >= 30000)) return WK_FILE_STAY;
    WvKeInsertQueueDpc(&leaveDpc, NULL, NULL);
    return closed ? WK_FILE_LEAVE_CLOSED : WK_FILE_LEAVE_LOCKED;
}
/* The worker's call of vxd_cm95.c's three registry services: made here, its
 * arguments and answers carried as the worker's are. */
BOOLEAN WkFileCallFromEvent(LONG (*routine)(PVOID), PVOID context, PLONG result)
{
    if (fileWorkerStatus != WK_FILE_WORKER_READY || !WkSchedInThread()) return FALSE;
    *result = routine(context);
    return TRUE;
}

static void setFileWorkerStatus(WK_FILE_WORKER_STATUS status)
{
    fileWorkerStatus = status;
    WkPnpFileWorkerChanged();
}
static WK_CONFIGRET driverReadError;
static int fullDeviceId, enumEntryCalls;
static LONG openError;    /* what opening the class key returns, when set */
static const char *nodeDriver;    /* a Driver value every devnode has, when set */
static ULONG filterType[4] = { 7, 7, 7, 7 };   /* REG_MULTI_SZ, as an INF's 0x00010000 writes it */

static LONG filterValue(unsigned index, void *buffer, unsigned long *length)
{
    if (!filterValues[index]) return WK_ERROR_FILE_NOT_FOUND;
    if (*length < filterBytes[index]) {
        *length = filterBytes[index];
        return WK_ERROR_MORE_DATA;
    }
    memcpy(buffer, filterValues[index], filterBytes[index]);
    *length = filterBytes[index];
    return WK_ERROR_SUCCESS;
}

/* Registry values written by the real MEDIA publication code. */
#define MEDIA_TEST_ROOT "Software\\WdmKit\\Winmm95"
#define MEDIA_TEST_JOURNAL MEDIA_TEST_ROOT "\\Presentations"
#define MEDIA_TEST_CLASS "System\\CurrentControlSet\\Services\\Class\\MEDIA\\"
#define MEDIA_TEST_ID "WDMKIT\\WINMM\\"
#define MEDIA_TEST_ENUM "Enum\\" MEDIA_TEST_ID
static BOOLEAN mediaTest, mediaSetupFail, mediaKeyVeto, mediaWithholdStart;
static unsigned mediaOwnerReadFails;  /* owner marker reads that fail with an I/O error */
static unsigned mediaEnumOwnerReadFails, mediaReservedReadFails;  /* the same, Enum owner and reservation */
static WK_DEVNODE mediaOpenStream, mediaDriverCallback;
static BOOLEAN mediaLoaderLoaded;
static unsigned mediaRegisters, mediaQueries, mediaKeyDeletes, mediaIdReads;
static PDEVICE_OBJECT mediaPdo;
static unsigned mediaDirections;
static struct {
    char Path[130];
    struct { char Name[32]; char Data[64]; ULONG Type, Bytes; } Values[16];
} mediaRegistry[48];

static BOOLEAN isMediaId(const char *id)
{
    return !strncmp(id, MEDIA_TEST_ID, sizeof(MEDIA_TEST_ID) - 1);
}

static LONG mediaRegOpen(WK_HKEY parent, PCSTR subkey, WK_HKEY *key, BOOLEAN create)
{
    char path[130];
    unsigned i, freeKey = 0;
    if (parent == WK_HKEY_LOCAL_MACHINE) snprintf(path, sizeof(path), "%s", subkey);
    else snprintf(path, sizeof(path), "%.80s\\%.48s", mediaRegistry[parent - 200].Path, subkey);
    for (i = 1; i < 48; ++i) {
        if (!strcmp(mediaRegistry[i].Path, path)) {
            *key = 200 + i;
            return WK_ERROR_SUCCESS;
        }
        if (!freeKey && !mediaRegistry[i].Path[0]) freeKey = i;
    }
    if (!create) return WK_ERROR_FILE_NOT_FOUND;
    CHECK(freeKey && (inAppy || parent == WK_HKEY_LOCAL_MACHINE));
    if (!freeKey) return WK_ERROR_GEN_FAILURE;
    strcpy(mediaRegistry[freeKey].Path, path);
    *key = 200 + freeKey;
    return WK_ERROR_SUCCESS;
}

static LONG mediaRegQuery(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    unsigned i, k = key - 200;
    if (mediaOwnerReadFails && !strcmp(name, "WkWinmm95Owner")) {
        --mediaOwnerReadFails;
        return WK_ERROR_GEN_FAILURE;
    }
    if (mediaEnumOwnerReadFails && !strcmp(name, "WkWinmm95Owner") &&
        !strncmp(mediaRegistry[k].Path, MEDIA_TEST_ENUM, sizeof(MEDIA_TEST_ENUM) - 1)) {
        --mediaEnumOwnerReadFails;
        return WK_ERROR_GEN_FAILURE;
    }
    if (mediaReservedReadFails && !strcmp(name, "WkWinmm95EnumReserved")) {
        --mediaReservedReadFails;
        return WK_ERROR_GEN_FAILURE;
    }
    for (i = 0; i < 16; ++i) {
        if (strcmp(mediaRegistry[k].Values[i].Name, name)) continue;
        *type = mediaRegistry[k].Values[i].Type;
        if (data && *bytes < mediaRegistry[k].Values[i].Bytes) return WK_ERROR_MORE_DATA;
        *bytes = mediaRegistry[k].Values[i].Bytes;
        if (data) memcpy(data, mediaRegistry[k].Values[i].Data, *bytes);
        return WK_ERROR_SUCCESS;
    }
    return WK_ERROR_FILE_NOT_FOUND;
}

#define INTERFACE_KEY_BASE 20000
static const char interfaceRoot[] = "System\\CurrentControlSet\\Services\\WinWdm\\Interfaces\\";
typedef struct {
    char Path[640], Link[517];
    ULONG Parameter;
    BOOLEAN HasParameter;
} INTERFACE_KEY_;
static INTERFACE_KEY_ interfaceKeys[256], *interfaceStore = interfaceKeys;

static LONG interfaceRegistry(PCSTR path, BOOLEAN create, WK_HKEY *handle)
{
    unsigned i;
    for (i = 0; i < sizeof(interfaceKeys) / sizeof(interfaceKeys[0]); ++i) {
        INTERFACE_KEY_ *key = &interfaceStore[i];
        if (!key->Path[0]) {
            if (!create) return WK_ERROR_FILE_NOT_FOUND;
            CHECK(strlen(path) < sizeof(key->Path));
            snprintf(key->Path, sizeof(key->Path), "%s", path);
        }
        if (!strcasecmp(path, key->Path)) {
            *handle = INTERFACE_KEY_BASE + i;
            return WK_ERROR_SUCCESS;
        }
    }
    CHECK(0);
    return WK_ERROR_GEN_FAILURE;
}

LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR name, WK_HKEY *key)
{
    if (parent == WK_HKEY_LOCAL_MACHINE && !strncmp(name, interfaceRoot, sizeof(interfaceRoot) - 1))
        return interfaceRegistry(name, TRUE, key);
    CHECK(mediaTest);
    return mediaRegOpen(parent, name, key, TRUE);
}

LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    unsigned i, k = key - 200, first = 16;
    if (key >= INTERFACE_KEY_BASE) {
        INTERFACE_KEY_ *record = &interfaceStore[key - INTERFACE_KEY_BASE];
        if (!strcmp(name, "Parameter")) {
            CHECK(type == 4 && bytes == sizeof(record->Parameter));
            memcpy(&record->Parameter, data, sizeof(record->Parameter));
            record->HasParameter = TRUE;
        } else {
            CHECK(!strcmp(name, "SymbolicLink") && type == 1 && !record->Link[0] && bytes <= sizeof(record->Link));
            memcpy(record->Link, data, bytes);
        }
        return WK_ERROR_SUCCESS;
    }
    for (i = 0; i < 16; ++i) {
        if (!strcmp(mediaRegistry[k].Values[i].Name, name)) break;
        if (first == 16 && !mediaRegistry[k].Values[i].Name[0]) first = i;
    }
    if (i == 16) i = first;
    CHECK(mediaTest && i < 16 && bytes < 64 && strlen(name) < 32);
    if (i == 16) return WK_ERROR_GEN_FAILURE;
    strcpy(mediaRegistry[k].Values[i].Name, name);
    memcpy(mediaRegistry[k].Values[i].Data, data, bytes);
    mediaRegistry[k].Values[i].Bytes = bytes;
    mediaRegistry[k].Values[i].Type = type;
    return WK_ERROR_SUCCESS;
}

LONG WkPlatRegFlushKey(WK_HKEY key) { CHECK(key > 200 && key < 248); return WK_ERROR_SUCCESS; }

LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name)
{
    unsigned i;
    for (i = 0; i < 16; ++i)
        if (!strcmp(mediaRegistry[key - 200].Values[i].Name, name)) {
            mediaRegistry[key - 200].Values[i].Name[0] = 0;
            return WK_ERROR_SUCCESS;
        }
    return WK_ERROR_FILE_NOT_FOUND;
}

LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG chars, PULONG type, PVOID data, PULONG bytes)
{
    unsigned i;
    for (i = 0; i < 16; ++i) {
        const char *found = mediaRegistry[key - 200].Values[i].Name;
        if (!*found) continue;
        if (index--) continue;
        if (*chars <= strlen(found)) return WK_ERROR_MORE_DATA;
        strcpy(name, found);
        *chars = strlen(found);
        return mediaRegQuery(key, name, type, data, bytes);
    }
    return WK_ERROR_NO_MORE_ITEMS;
}

LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    const char *path = mediaRegistry[key - 200].Path;
    size_t len = strlen(path);
    unsigned i;
    for (i = 1; i < 48; ++i) {
        const char *child = mediaRegistry[i].Path + len + 1;
        if (strncmp(mediaRegistry[i].Path, path, len) || mediaRegistry[i].Path[len] != '\\' ||
            strchr(child, '\\')) continue;
        if (index--) continue;
        if (strlen(child) >= chars) return WK_ERROR_MORE_DATA;
        strcpy(name, child);
        return WK_ERROR_SUCCESS;
    }
    return WK_ERROR_NO_MORE_ITEMS;
}

LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR path)
{
    unsigned i;
    size_t len = strlen(path);
    CHECK(mediaTest && inAppy && parent == WK_HKEY_LOCAL_MACHINE);
    if (mediaKeyVeto) return WK_ERROR_GEN_FAILURE;
    ++mediaKeyDeletes;
    for (i = 1; i < 48; ++i)
        if (!strncmp(mediaRegistry[i].Path, path, len) &&
            (!mediaRegistry[i].Path[len] || mediaRegistry[i].Path[len] == '\\'))
            memset(&mediaRegistry[i], 0, sizeof(mediaRegistry[i]));
    return WK_ERROR_SUCCESS;
}

VOID WkPnpAudioChanged(VOID);
ULONG WkPnpMediaCall(ULONG op, WK_AUDIO_REQUEST *r);
PDEVICE_OBJECT WkPnpMediaPin(const WK_AUDIO_REQUEST *r);
PDEVICE_OBJECT WkPnpMediaLevelPin(const WK_AUDIO_REQUEST *r);
const WK_AUDIO_POLICY *WkPnpAudioPolicy(VOID);
int WK_CDECL WkAudioPolicyControl(WK_DIOC *p);
VOID WkPnpAudioForgetPolicy(VOID);
/* A 486 with CPUID: family 4, and Best is used as it is set. */
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info) { memset(info, 0, sizeof(*info)); info->Signature = 0x480; }
BOOLEAN WkPlatCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write) { (void)bytes; return address && write; }
VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes) { (void)address; (void)bytes; }
WK_CONFIGRET __cdecl WkMediaConfig(unsigned long function, unsigned long sub,
                                  WK_DEVNODE child, unsigned long ref, unsigned long flags);

ULONG WkAudioInventory(PDEVICE_OBJECT pdo, ULONG direction, PVOID data, ULONG capacity, PULONG count)
{
    WK_AUDIO_PIN *pin = data;
    CHECK(WkSchedInPass() && !inAppy && capacity > 0);
    *count = 0;
    if (pdo == mediaPdo) {
        if (mediaDirections & (1U << direction)) {
            pin->Instance = 1;
            pin->Generation = 2;
            pin->Pin = direction;
            strcpy(pin->Name, "Hosted");
            *count = 1;
        }
    }
    return WK_AUDIO_OK;
}

BOOLEAN WkAudioHasStreams(ULONG devnode) { CHECK(!physicalIf); return devnode && devnode == mediaOpenStream; }

/* The software key CM_Get_DevNode_Key names for the model's devnodes, and
 * its WdmLevel (record 0123, section 3.5): present or not, its type and
 * value, and the registry's answers to its open and its query. */
#define LEVEL_KEY_HANDLE 125
static int levelKeyPresent, levelOpens, levelCloses, levelQueries;
static LONG levelOpenError, levelQueryError;
static ULONG levelType = 4, levelValue, levelBytes = 4;

LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR key, WK_HKEY *handle)
{
    unsigned long devnode, which;
    CHECK(parent == WK_HKEY_LOCAL_MACHINE);
    if (!strcmp(key, "System\\CurrentControlSet\\Services\\Class\\MODEL\\0000")) {
        ++levelOpens;
        if (levelOpenError) return levelOpenError;
        if (!levelKeyPresent) return WK_ERROR_FILE_NOT_FOUND;
        *handle = LEVEL_KEY_HANDLE;
        return WK_ERROR_SUCCESS;
    }
    if (!strncmp(key, MEDIA_TEST_ROOT, sizeof(MEDIA_TEST_ROOT) - 1) ||
        !strncmp(key, MEDIA_TEST_CLASS, sizeof(MEDIA_TEST_CLASS) - 1) ||
        !strncmp(key, MEDIA_TEST_ENUM, sizeof(MEDIA_TEST_ENUM) - 1))
        return mediaRegOpen(parent, key, handle, FALSE);
    if (fullDeviceId) {
        CHECK(!memcmp(key, "Enum\\", 5) && memchr(key, 0, 205) == key + 204);
        ++enumAttempts;
        return WK_ERROR_FILE_NOT_FOUND;
    }
    if (!strcmp(key, "Enum\\MODEL\\FILTERS\\19") ||
        !strncmp(key, "Enum\\MODEL\\WORKER\\", sizeof("Enum\\MODEL\\WORKER\\") - 1) ||
        (deferredNode && !strcmp(key, "Enum\\MODEL\\CHILD\\15B2263D&1"))) {
        ++enumAttempts;
        if (readyDuringLookup) {
            readyDuringLookup = 0;
            enumOpenError = WK_ERROR_SUCCESS;
            setFileWorkerStatus(WK_FILE_WORKER_READY);
            if (onWorkerEnumLookup) onWorkerEnumLookup();
            return WK_ERROR_LOCK_FAILED;
        }
        if (enumOpenError) return enumOpenError;
        *handle = 124;
        ++enumOpens;
        return WK_ERROR_SUCCESS;
    }
    if (sscanf(key, "Premark\\%lu\\%lu", &devnode, &which) == 2) {
        CHECK(dn(devnode) && which <= WK_CM_REGISTRY_SOFTWARE);
        *handle = 1000 + 2 * devnode + which;
        ++bindingOpens;
        return WK_ERROR_SUCCESS;
    }
    CHECK(!strcmp(key, classPath));
    if (openError) return openError;
    if (!filterValues[1] && !filterValues[3]) return WK_ERROR_FILE_NOT_FOUND;
    *handle = 123;
    ++classOpens;
    return WK_ERROR_SUCCESS;
}

LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    unsigned long length = *bytes;
    LONG result;
    if (key > 200 && key < 248) return mediaRegQuery(key, name, type, data, bytes);
    if (key >= INTERFACE_KEY_BASE) {
        INTERFACE_KEY_ *record = &interfaceStore[key - INTERFACE_KEY_BASE];
        if (!strcmp(name, "Parameter")) {
            if (!record->HasParameter) return WK_ERROR_FILE_NOT_FOUND;
            *type = 4;
            *bytes = sizeof(record->Parameter);
            memcpy(data, &record->Parameter, *bytes);
        } else {
            CHECK(!strcmp(name, "SymbolicLink"));
            if (!record->Link[0]) return WK_ERROR_FILE_NOT_FOUND;
            *type = 1;
            *bytes = strlen(record->Link) + 1;
            CHECK(*bytes <= length);
            memcpy(data, record->Link, *bytes);
        }
        return WK_ERROR_SUCCESS;
    }
    if (key == LEVEL_KEY_HANDLE) {
        ++levelQueries;
        CHECK(!strcmp(name, "WdmLevel") && length == sizeof(levelValue));
        if (levelQueryError) return levelQueryError;
        if (!levelBytes) return WK_ERROR_FILE_NOT_FOUND;
        if (levelBytes > length) return WK_ERROR_MORE_DATA;
        *type = levelType;
        *bytes = levelBytes;
        memcpy(data, &levelValue, levelBytes);
        return WK_ERROR_SUCCESS;
    }
    if (key == 124) {
        ++enumQueries;
        CHECK(!strcmp(name, "Driver"));
        if (!enumDriver) return WK_ERROR_FILE_NOT_FOUND;
        if (*bytes < enumDriverBytes) return WK_ERROR_MORE_DATA;
        memcpy(data, enumDriver, enumDriverBytes);
        *bytes = enumDriverBytes;
        *type = enumDriverType;
        return WK_ERROR_SUCCESS;
    }
    if (key >= 1000) {
        unsigned which = (key - 1000) % 2;
        DEVNODE_ *d = dn((key - 1000) / 2);
        const char *value;
        size_t size;
        CHECK(d && data && bytes && type);
        if (!d || !data || !bytes || !type) return 1;
        if (!strcmp(name, "DeviceVxDs")) {
            CHECK(*bytes == 1);
            if (d->DeviceVxDsReadFails) return 1;
            *type = d->DeviceVxDsType[which];
            if (!*type) return WK_ERROR_FILE_NOT_FOUND;
            value = *type == 3 ? "" : "FOREIGN.VXD";
        } else {
            CHECK(!strcmp(name, "DevLoader"));
            if (d->LoaderReadFails && which == WK_CM_REGISTRY_HARDWARE) return 1;
            value = d->DevLoader[which];
            *type = d->DevLoaderType[which] ? d->DevLoaderType[which] : 1;
        }
        if (!value) return WK_ERROR_FILE_NOT_FOUND;
        size = strlen(value) + 1;
        if (*bytes < size) return WK_ERROR_MORE_DATA;
        memcpy(data, value, size);
        *bytes = (ULONG)size;
        return WK_ERROR_SUCCESS;
    }
    CHECK(key == 123 && (!strcmp(name, "LowerFilters") || !strcmp(name, "UpperFilters")));
    result = filterValue(!strcmp(name, "LowerFilters") ? 1 : 3, data, &length);
    *type = filterType[!strcmp(name, "LowerFilters") ? 1 : 3];
    *bytes = length;
    return result;
}

LONG WkPlatRegCloseKey(WK_HKEY key)
{
    if (key > 200 && key < 248) return WK_ERROR_SUCCESS;
    if (key >= INTERFACE_KEY_BASE) return WK_ERROR_SUCCESS;
    if (key == LEVEL_KEY_HANDLE) {
        ++levelCloses;
        return WK_ERROR_SUCCESS;
    }
    if (key == 124) {
        ++enumCloses;
        return WK_ERROR_SUCCESS;
    }
    if (key >= 1000) {
        ++bindingCloses;
        return WK_ERROR_SUCCESS;
    }
    CHECK(key == 123);
    ++classCloses;
    return WK_ERROR_SUCCESS;
}

PDEVICE_OBJECT WkPnpAudioFilter(PDEVICE_OBJECT owner, ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *reference);
static PDEVICE_OBJECT audioRemoveProbe;
static unsigned audioRemovals;

VOID WkAudioRemove(PDEVICE_OBJECT pdo)
{
    WK_AUDIO_PIN pin;
    UNICODE_STRING reference;
    PDEVICE_OBJECT found;
    ULONG after = 0;
    if (pdo != audioRemoveProbe) return;
    ++audioRemovals;
    while ((found = WkPnpAudioFilter(pdo, after, &pin, &reference)) != NULL) {
        CHECK(found != pdo);
        WkObjectDereference(found);
        after = pin.Instance;
    }
}
/* vxd_plat31.c's: the VMM's version, Windows 95's unless a case sets it. */
static ULONG vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (bytes) {
        /* The host's own calls need more than the 16 KB a VxD thread gets. */
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
ULONG_PTR WkPlatCurrentThread(VOID) { return 1; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to)
{
    CONTEXT_ *caller = from;
    swapcontext(&caller->uc, &((CONTEXT_ *)to)->uc);
    if (idleDone && !caller->stack) {
        clockMs += idleClockSteps[passReturns++];
        if (passReturns == idleDpcPass)
            idleDpcQueued = WvKeInsertQueueDpc(&idleProbeDpc, NULL, NULL);
        if (passReturns == idleStepCount) *idleDone = 1;
    }
}

/* Allocation number poolFailAt from here fails, or every one with -1;
 * poolFails counts the failures. */
static int poolFailAt, poolFails, nullFrees, poolFailFrom;
static int starveAfterStateQuery;
static LONG busyAtRemove = -2;
static void (*onPoolAllocate)(void);
PVOID WkPoolAllocate(SIZE_T n)
{
    if (onPoolAllocate) {
        void (*hook)(void) = onPoolAllocate;
        onPoolAllocate = NULL;
        hook();
    }
    if (poolFailFrom > 0 && !--poolFailFrom) poolFailAt = -1;
    if (poolFailAt < 0 || (poolFailAt > 0 && !--poolFailAt)) { ++poolFails; return NULL; }
    ++blocksOut;
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } else ++nullFrees; }

PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    (void)address; (void)length; (void)secondary; (void)charge; (void)irp;
    return NULL;
}
VOID NTAPI WvIoFreeMdl(PMDL mdl) { (void)mdl; }
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { (void)mdl; }
VOID NTAPI wkMmUnlockPages(PMDL mdl) { (void)mdl; }
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write) { (void)mdl; (void)write; return FALSE; }
PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG registers)
{
    (void)pdo; (void)description; (void)registers;
    return NULL;
}

/* PCI configuration of the two model controllers: vendor 1234, device 0001. */
static UCHAR config[256];
static UCHAR contained[256];            /* by device number: bus mastering off and interrupts disabled written */
static BOOLEAN pciBridgeModel;
static UCHAR bridgeConfig[3][256], leafConfig[256];
static ULONG leafBus, expectedAddDeviceBus;
static BUS_INTERFACE_STANDARD *pciPathProbeInterface;
static ULONG pciPathProbeBus, pciPathProbeOffset;
static ULONG pciPathProbeRuns, pciPathProbeSet, pciPathProbeGet, pciZeroAccesses;
static UCHAR pciPathProbeValue;

static void probePciPathPublication(void)
{
    BUS_INTERFACE_STANDARD *bus = pciPathProbeInterface;
    UCHAR value = 0x5a;
    ++pciPathProbeRuns;
    pciPathProbeSet = bus->SetBusData(bus->Context, PCI_WHICHSPACE_CONFIG, &value, 0x40, sizeof(value));
    pciPathProbeGet = bus->GetBusData(bus->Context, PCI_WHICHSPACE_CONFIG, &pciPathProbeValue, 0x40,
        sizeof(pciPathProbeValue));
}

static UCHAR *pciConfig(ULONG bus, ULONG device, ULONG function)
{
    if (!pciBridgeModel) return config;
    if (function || device != (bus == 0 ? 8 : 0)) return NULL;
    if (bus < 3) return bridgeConfig[bus];
    return bus == leafBus ? leafConfig : NULL;
}

ULONG WkPciRead(ULONG bus, ULONG device, ULONG function, ULONG offset, PVOID buffer, ULONG length)
{
    UCHAR *space = pciConfig(bus, device, function);
    if (!bus && !device && !function) ++pciZeroAccesses;
    if (!space || offset >= 256) return 0;
    /* Arm after the resolver's last model read, immediately before publication. */
    if (pciPathProbeInterface && bus == pciPathProbeBus && !device && !function && offset == pciPathProbeOffset)
        interruptRestoreHook = probePciPathPublication;
    if (length > 256 - offset) length = 256 - offset;
    memcpy(buffer, space + offset, length);
    return length;
}
ULONG WkPciWrite(ULONG bus, ULONG device, ULONG function, ULONG offset, const VOID *buffer, ULONG length)
{
    UCHAR *space = pciConfig(bus, device, function);
    if (!bus && !device && !function) ++pciZeroAccesses;
    if (!space || offset >= 256) return 0;
    if (!pciBridgeModel && offset == 4 && length == 2) {
        USHORT command;
        memcpy(&command, buffer, 2);
        if ((command & 0x400) && !(command & 4)) contained[device & 255] = 1;
    }
    if (length > 256 - offset) length = 256 - offset;
    memcpy(space + offset, buffer, length);
    return length;
}

static char keyPath[600];
static ACCESS_MASK keyAccessSeen;
static WK_HKEY keyRootSeen;
/* What wdmnotify.c is given (vxd_wdm.c gives the VxD the same). */
PVOID WkSvcAllocate(ULONG bytes) { return WkPoolAllocate(bytes); }
VOID WkSvcFree(PVOID block) { WkPoolFree(block); }
KIRQL WkSvcLock(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }
VOID WkSvcUnlock(KIRQL old) { WvKfLowerIrql(old); }
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver) { WkObjectReference(driver); return TRUE; }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { WkObjectDereference(driver); }

NTSTATUS WkRegOpenAnsi(WK_HKEY root, PCSTR subkey, BOOLEAN create, ACCESS_MASK access, PHANDLE handle)
{
    static const char legacy[] = "System\\CurrentControlSet\\Control\\DeviceClasses\\";
    snprintf(keyPath, sizeof(keyPath), "%s", subkey);
    keyAccessSeen = access;
    keyRootSeen = root;
    *handle = NULL;
    if (!strncmp(subkey, interfaceRoot, sizeof(interfaceRoot) - 1)) {
        WK_HKEY native;
        if (interfaceRegistry(subkey, create, &native) == WK_ERROR_SUCCESS) {
            *handle = (HANDLE)(ULONG_PTR)native;
            return STATUS_SUCCESS;
        }
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (childPropertyCase && !strcmp(subkey, "ModelChildHardware")) {
        *handle = (HANDLE)(ULONG_PTR)1;
        return STATUS_SUCCESS;
    }
    if (!strncmp(subkey, legacy, sizeof(legacy) - 1)) return STATUS_OBJECT_NAME_NOT_FOUND;
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS WkRegReadInstanceString(WK_HKEY key, PCSTR name, ULONG bytes, PVOID data, PULONG result)
{
    (void)key; (void)name; (void)bytes; (void)data; (void)result;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

BOOLEAN WkUnicodeToAnsi(PCUNICODE_STRING source, PSTR target, ULONG bytes)
{
    ULONG i, n = source ? source->Length / 2 : 0;
    if (n + 1 > bytes) return FALSE;
    for (i = 0; i < n; ++i) {
        if (source->Buffer[i] > 0x7f) return FALSE;
        target[i] = (char)source->Buffer[i];
    }
    target[n] = 0;
    return TRUE;
}

/* ----------------------------------------------- files and the loader */

static int filesOpened;
static const char *driverFile = "model.sys", *allowExceptions;
static int allowReads, retryDriverAvailable;
static ULONG rawImageSize, rawImageRead;
static int rawImageCloses, failRawImageAllocation;
unsigned long WkFileOpen(const char *path)
{
    const char *tail = "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\model.sys";
    ++filesOpened;
    if (!strcmp(path, tail)) return 7;
    if (!strncmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\rawsize", 35)) return 11;
    if (retryDriverAvailable && !strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\retry.sys"))
        return 7;
    if (!strncmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\", 28) && strstr(path + 28, "filter.sys"))
        return 10;
    /* One more with no structured exceptions, not loaded before (step 8). */
    if (!strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\plain.sys")) return 7;
    /* The function driver of the own level's cases, loaded by nothing else. */
    if (!strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\level.sys")) return 7;
    /* The CNG pair's export driver as plain images, so that only the
     * refusal keeps them from being started (design record 0116). */
    if (!strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\rdccng.sys") ||
        !strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\CNG.SYS") ||
        !strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\vendor\\RDCCNG.SYS") ||
        !strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\vendor/cng.sys")) return 7;
    /* Plain images for the allocation case, one name for each attempt. */
    if (!strncmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\nomem", 33)) return 7;
    /* One whose headers the load check cannot walk (step 8). */
    if (!strcmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\badimg.sys")) return 9;
    /* Those that store at FS:[0]. */
    if (!strncmp(path, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\seh", 31)) return 8;
    --filesOpened;
    return 0;
}
unsigned long WkFileSize(unsigned long handle) { return handle >= 7 && handle <= 10 ? 256 : 0; }
unsigned long WkFileRead(unsigned long handle, unsigned long position, void *buffer, unsigned long bytes)
{
    /* An image of one code section, as far as the load check looks. */
    UCHAR file[256];
    static const UCHAR store[] = { 0x64, 0x89, 0x25, 0, 0, 0, 0 };
    memset(file, 0x90, sizeof(file));
    file[0] = 'M';
    file[1] = 'Z';
    memset(file + 0x3c, 0, 0xe0 - 0x3c);
    file[0x3c] = 0x40;
    file[0x40] = 'P';
    file[0x41] = 'E';
    file[0x46] = 1;
    file[0x54] = 96;
    file[0xb8 + 8] = file[0xb8 + 16] = 0x20;
    file[0xb8 + 20] = 0xe0;
    file[0xb8 + 36] = 0x20;
    if (handle == 8) memcpy(file + 0xe4, store, sizeof(store));
    if (handle == 10) file[0x30] = 1;
    if (handle == 9) file[0x40] = 'X';   /* no PE signature */
    memcpy(buffer, file + position, bytes);
    return bytes;
}
void WkFileClose(unsigned long handle) { (void)handle; }
const char *WkWindowsDirectory(void) { return "C:\\WINDOWS\\"; }
/* Stage 2's image reads (vxd_file.c, record 0008, section 3.9), here the
 * direct path of the stand-ins above. */
ULONG WkImageFileOpen(PCSTR path) { return WkFileOpen(path); }
ULONG WkImageFileSize(ULONG handle)
{
    if (handle != 11) return WkFileSize(handle);
    if (failRawImageAllocation) poolFailAt = 1;
    return rawImageSize;
}
ULONG WkImageFileRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes)
{
    if (handle != 11) return WkFileRead(handle, position, buffer, bytes);
    if (position != rawImageRead || bytes > rawImageSize - position || bytes > 32768) {
        CHECK(0);
        return 0;
    }
    memset(buffer, 0, bytes);
    if (!position) WkFileRead(7, 0, buffer, 256);
    rawImageRead += bytes;
    if (rawImageRead == rawImageSize) ((PUCHAR)buffer)[bytes - 1] = 0x5a;
    return bytes;
}
VOID WkImageFileClose(ULONG handle)
{
    if (handle == 11) ++rawImageCloses;
    WkFileClose(handle);
}
/* SHELL's system broadcasts (record 0185, section 4): vxd_shell.asm's
 * routines, its entry thunk calling the C routine as the image's does. */
static int shellPresent, shellRefuses, shellHooks, shellUnhooks, shellCalls;
static ULONG shellVersion = 0x0400;
static WK_BROADCAST_HOOK shellHook;
int WkVxdLoaded(const char *name) { return shellPresent && !strcmp(name, "SHELL"); }
ULONG WkShellGetVersion(VOID) { ++shellCalls; return shellVersion; }
ULONG_PTR WkShellHookBroadcast(WK_BROADCAST_HOOK hook, ULONG reference, ULONG order)
{
    (void)reference; (void)order;
    ++shellCalls;
    if (shellRefuses) return 0;
    ++shellHooks;
    shellHook = hook;
    return 0x5110;
}
VOID WkShellUnhookBroadcast(ULONG_PTR handle) { ++shellCalls; if (handle == 0x5110) ++shellUnhooks; }
ULONG WkSehBroadcastThunk(ULONG message, ULONG change, ULONG data, ULONG reference)
{
    return WkPnpBroadcast(message, change, data, reference);
}
/* vxd_sehx.c's (record 0007, step 8): whether the check is narrowed and an
 * image's range installed. */
static int sehNarrowed, sehCovered;
/* Each mapping has a page handle of its own, 100 and up, and its range is
 * installed when sehCovered is set at its mapping. */
#define HANDLES 64
static int coveredHandles[HANDLES];
int WkSehNarrowed(void) { return sehNarrowed; }
int WkSehIsCovered(unsigned long pages) { return pages >= 100 && pages < 100 + HANDLES && coveredHandles[pages - 100]; }

PVOID WkLoaderLookupTest(const char *name);
static PVOID shutdownNotice;
static int shutdownPnpRequests;
static NTSTATUS NTAPI modelEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);
static NTSTATUS NTAPI filterEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);
static UCHAR imageBytes[4096];
static int maps, unmaps;
/* When set, the allocation of that number after the next mapping fails. */
static int failAfterMap;
static ULONG lastHandle, lastUnmapped;
/* vxd_loader.c's: the level of the image being linked (record 0123, section
 * 3.5); with the host reporting 1.0 no image is lowered, and the level is
 * cleared after every mapping. */
static int imageLevelSets;
static ULONG imageLevelNow, expectMapLevel;
VOID WkLoaderSetImageLevel(ULONG level) { ++imageLevelSets; imageLevelNow = level; }
/* vxd_loader.c's: an image mapped and not run given back. */
VOID WkLoaderUnmap(ULONG pageHandle)
{
    ++unmaps;
    lastUnmapped = pageHandle;
    if (pageHandle >= 100 && pageHandle < 100 + HANDLES) coveredHandles[pageHandle - 100] = 0;
}
NTSTATUS WkLoaderMap(const char *path, const UCHAR *file, ULONG size, PUCHAR *base, PULONG handle, PULONG imageSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context)
{
    (void)note; (void)context;
    if (strstr(path, "rawsize")) {
        CHECK(size == rawImageSize && size == rawImageRead);
        CHECK(size && file[size - 1] == 0x5a);
    }
    ++maps;
    CHECK(imageLevelNow == expectMapLevel && imageLevelSets == 2 * maps - 1);
    if (failAfterMap) { poolFailAt = failAfterMap; failAfterMap = 0; }
    *base = imageBytes;
    *handle = lastHandle = 100 + (ULONG)maps;
    if (lastHandle < 100 + HANDLES) coveredHandles[lastHandle - 100] = sehCovered;
    *imageSize = sizeof(imageBytes);
    *entry = file[0x30] == 1 ? (PVOID)filterEntry : (PVOID)modelEntry;
    *imports = 12;
    *missing = 0;
    return STATUS_SUCCESS;
}

/* ----------------------------------------------------- CONFIGMG's stand-in */

#define DEVNODES 96
static int driverReads;
static DEVNODE_ devnodes[DEVNODES];
static int devnodeCount;

static WK_DEVNODE newDevnode(const char *id, WK_DEVNODE parent)
{
    DEVNODE_ *d = &devnodes[devnodeCount++];
    strncpy(d->Id, id, sizeof(d->Id) - 1);
    d->Parent = parent;
    return (WK_DEVNODE)devnodeCount;
}
static DEVNODE_ *dn(WK_DEVNODE handle) { return handle && handle <= (WK_DEVNODE)devnodeCount ? &devnodes[handle - 1] : NULL; }

WK_CONFIGRET WkCmLocateDevNode(WK_DEVNODE *devnode, const char *id, unsigned long flags)
{
    int i;
    (void)flags;
    for (i = 0; i < devnodeCount; ++i)
        if ((WK_DEVNODE)(i + 1) != unlocatableChild && !devnodes[i].Removed && !strcmp(devnodes[i].Id, id)) {
            *devnode = (WK_DEVNODE)(i + 1);
            return WK_CR_SUCCESS;
        }
    return 0x0D;
}
WK_CONFIGRET WkCmGetParent(WK_DEVNODE *parent, WK_DEVNODE child, unsigned long flags)
{
    DEVNODE_ *d = dn(child);
    CHECK(!mediaDriverCallback);
    CHECK(!flags);
    if (!d || d->Removed || !d->Parent) return WK_CR_INVALID_DEVNODE;
    *parent = d->Parent;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WkCmGetDeviceID(WK_DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags)
{
    CHECK(!(inAppy && callersWaiting));    /* CONFIGMG's own call is still open */
    (void)flags;
    CHECK(!mediaDriverCallback);
    if (mediaTest) ++mediaIdReads;
    if (!dn(devnode) || dn(devnode)->Removed) return WK_CR_INVALID_DEVNODE;
    if (fullDeviceId)
        memset(buffer, 'X', length);
    else
        strncpy(buffer, dn(devnode)->Id, length);
    return WK_CR_SUCCESS;
}
static void mediaReadAtCreate(DEVNODE_ *d, unsigned long flags)
{
    char path[130], value[64];
    ULONG type, bytes, config = ~(ULONG)0;
    WK_HKEY key, software;
    CHECK(inAppy && flags == WK_CM_CREATE_DEVNODE_NORMAL);
    snprintf(path, sizeof(path), "Enum\\%.120s", d->Id);
    if (mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &key, FALSE) != WK_ERROR_SUCCESS) {
        CHECK(!"MEDIA hardware key must exist at Create_DevNode");
        return;
    }
    bytes = sizeof(config);
    CHECK(mediaRegQuery(key, "ConfigFlags", &type, &config, &bytes) == WK_ERROR_SUCCESS &&
          type == 3 && bytes == sizeof(config) && config == 0);
    bytes = sizeof(value);
    CHECK(mediaRegQuery(key, "DeviceDesc", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, "RDC WinWDM audio"));
    bytes = sizeof(value);
    CHECK(mediaRegQuery(key, "HardwareID", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, "WDMKIT\\WINMM"));
    bytes = sizeof(value);
    CHECK(mediaRegQuery(key, "ClassGUID", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, "{4D36E96C-E325-11CE-BFC1-08002BE10318}"));
    bytes = sizeof(value);
    d->MediaClass = mediaRegQuery(key, "Class", &type, value, &bytes) == WK_ERROR_SUCCESS &&
                    type == 1 && !strcmp(value, "MEDIA");
    CHECK(d->MediaClass);
    bytes = sizeof(d->MediaLink);
    if (mediaRegQuery(key, "Driver", &type, d->MediaLink, &bytes) != WK_ERROR_SUCCESS ||
        type != 1 || bytes != sizeof(d->MediaLink) || d->MediaLink[10] ||
        strncmp(d->MediaLink, "MEDIA\\", 6)) {
        CHECK(!"MEDIA Driver link must exist at Create_DevNode");
        return;
    }
    snprintf(path, sizeof(path), "%s%s", MEDIA_TEST_CLASS, d->MediaLink + 6);
    if (mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &software, FALSE) != WK_ERROR_SUCCESS) {
        CHECK(!"MEDIA software key must exist at Create_DevNode");
        return;
    }
    bytes = sizeof(value);
    CHECK(mediaRegQuery(software, "WkWinmm95EnumReserved", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, d->Id));
    bytes = sizeof(value);
    CHECK(mediaRegQuery(software, "DevLoader", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, "mmdevldr.vxd"));
    bytes = sizeof(value);
    CHECK(mediaRegQuery(software, "Driver", &type, value, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && !strcmp(value, "*WDMKIT"));
}

static int alreadyDevnodes;
static int refuseCreateDevnode;
static WK_DEVNODE recycleDevnode;
WK_CONFIGRET WkCmCreateDevNode(WK_DEVNODE *devnode, const char *id, WK_DEVNODE parent, unsigned long flags)
{
    (void)flags;
    WK_DEVNODE existing;
    if (refuseCreateDevnode) {
        refuseCreateDevnode = 0;
        return WK_CR_OUT_OF_MEMORY;
    }
    if (WkCmLocateDevNode(&existing, id, flags) == WK_CR_SUCCESS) {
        ++alreadyDevnodes;
        *devnode = 0;                  /* the caller must locate the existing handle */
        return WK_CR_ALREADY_SUCH_DEVNODE;
    }
    if (recycleDevnode) {
        DEVNODE_ *recycled = dn(recycleDevnode);
        CHECK(recycled->Removed);
        memset(recycled, 0, sizeof(*recycled));
        strncpy(recycled->Id, id, sizeof(recycled->Id) - 1);
        recycled->Parent = parent;
        *devnode = recycleDevnode;
        recycleDevnode = 0;
    } else *devnode = newDevnode(id, parent);
    if (mediaTest && isMediaId(id)) mediaReadAtCreate(dn(*devnode), flags);
    if (childPropertyCase && parent == publishingParent) {
        DEVNODE_ *d = dn(*devnode);
        d->NoNtDriver = childPropertyCase != CHILD_PROPS_HOSTED;
        if (childPropertyCase == CHILD_PROPS_PUBLICATION_READ_FAILURE) d->NtDriverError = WK_CR_FAILURE;
        d->Status = WK_DN_HAS_PROBLEM;
        d->Problem = WK_CM_PROB_FAILED_START;
        if (childPropertyCase == CHILD_PROPS_WDMKIT) d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*WDMKIT";
        if (childPropertyCase == CHILD_PROPS_IOS) d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*IOS";
        if (childPropertyCase == CHILD_PROPS_VXDS) d->DeviceVxDsType[WK_CM_REGISTRY_SOFTWARE] = 1;
    }
    return WK_CR_SUCCESS;
}
static int subtreesRemoved, terminations;
static void terminate(WK_DEVNODE handle)
{
    int i;
    DEVNODE_ *d = dn(handle);
    if (!d || d->Removed) return;
    for (i = 0; i < devnodeCount; ++i)
        if (devnodes[i].Parent == handle) terminate((WK_DEVNODE)(i + 1));
    d->Removed = 1;
    if (d->Handler) {
        ++terminations;
        d->Handler(WK_CONFIG_REMOVE, 0, handle, d->Ref, 0);
    }
}
static int removalCallsInAppy, removalCallsOutside;
static void (*nativeProbe)(WK_DEVNODE);
static WK_CONFIGRET removeResult;
static int removeAttempts, localRemovals;
WK_CONFIGRET WkCmRemoveSubTree(WK_DEVNODE devnode, unsigned long flags)
{
    if (WkTree->CallAtAppyTime) {
        CHECK(inAppy && !WkSchedInPass() && flags == 1);
        ++removalCallsInAppy;
    } else {
        CHECK(!inAppy && WkSchedInPass() && flags == 0);
        ++localRemovals;
    }
    ++removeAttempts;
    if (nativeProbe) nativeProbe(devnode);
    if (removeResult != WK_CR_SUCCESS) return removeResult;
    ++subtreesRemoved;
    terminate(devnode);
    return WK_CR_SUCCESS;
}
/* CONFIGMG's query of a removal (record 0029, section 3.6): CONFIG_TEST
 * with CAN_REMOVE to the subtree, children first; a refusal is a veto,
 * and the subtree is told CONFIG_TEST_FAILED. */
static int queryRemoves;
static WK_CONFIGRET queryTree(WK_DEVNODE handle)
{
    int i;
    DEVNODE_ *d = dn(handle);
    WK_CONFIGRET result;
    for (i = 0; i < devnodeCount; ++i)
        if (devnodes[i].Parent == handle && !devnodes[i].Removed) {
            result = queryTree((WK_DEVNODE)(i + 1));
            if (result != WK_CR_SUCCESS) return result;
        }
    if (!d->Handler) return WK_CR_SUCCESS;
    result = d->Handler(WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE, handle, d->Ref, 0);
    return result == WK_CR_SUCCESS ? WK_CR_SUCCESS : WK_CR_REMOVE_VETOED;
}
static void testFailed(WK_DEVNODE handle)
{
    int i;
    DEVNODE_ *d = dn(handle);
    for (i = 0; i < devnodeCount; ++i)
        if (devnodes[i].Parent == handle && !devnodes[i].Removed) testFailed((WK_DEVNODE)(i + 1));
    if (d->Handler) d->Handler(WK_CONFIG_TEST_FAILED, WK_CONFIG_TEST_CAN_REMOVE, handle, d->Ref, 0);
}
WK_CONFIGRET WkCmQueryRemoveSubTree(WK_DEVNODE devnode, unsigned long flags)
{
    WK_CONFIGRET result;
    if (flags) { if (inAppy) ++removalCallsInAppy; else ++removalCallsOutside; }
    if (dn(devnode) && isMediaId(dn(devnode)->Id)) ++mediaQueries;
    ++queryRemoves;
    if (!dn(devnode) || dn(devnode)->Removed) return WK_CR_INVALID_DEVNODE;
    result = queryTree(devnode);
    if (result != WK_CR_SUCCESS) testFailed(devnode);
    return result;
}
/* CONFIGMG's appy time: the event is kept, and served while the caller
 * waits on its semaphore, as another thread would serve it; the two
 * removal calls are counted where they are made. */
static struct {
    WK_CMAPPYHANDLER Handler;
    unsigned long Ref;
} appySlot;
static int appyCount, appyInline;
static void deliverAppy(void);
static void (*beforeAppyWait)(void);
static int appyScheduled, appyServed, appyRefuse, appyAttempts;
static ULONG semaphoreTokens[8];
static int semaphoresOut;
WK_CONFIGRET WkCmCallAtAppyTime(WK_CMAPPYHANDLER handler, unsigned long refData, unsigned long flags)
{
    CHECK(flags == 0 && !WkSchedInPass());
    CHECK(!callersWaiting);            /* CONFIGMG's own call is still open */
    ++appyAttempts;
    CHECK(!appyCount && !inAppy);
    if (appyRefuse || appyCount) return WK_CR_FAILURE;
    ++appyScheduled;
    appySlot.Handler = handler;
    appySlot.Ref = refData;
    appyCount = 1;
    if (appyInline) deliverAppy();
    return WK_CR_SUCCESS;
}
ULONG WkPlatSemaphoreCreate(VOID)
{
    ULONG i;
    for (i = 1; i < 8; ++i)
        if (semaphoreTokens[i] == 0) { semaphoreTokens[i] = 1; ++semaphoresOut; return i; }
    return 0;
}
VOID WkPlatSemaphoreDestroy(ULONG s) { semaphoreTokens[s] = 0; --semaphoresOut; }
VOID WkPlatSemaphoreSignal(ULONG s) { ++semaphoreTokens[s]; }
static void deliverAppy(void)
{
    WK_CMAPPYHANDLER handler;
    unsigned long refData;
    int wasInAppy = inAppy;
    if (!appyCount) return;
    handler = appySlot.Handler;
    refData = appySlot.Ref;
    appyCount = 0;
    ++appyServed;
    inAppy = 1;
    handler(refData);
    inAppy = wasInAppy;
}
VOID WkPlatSemaphoreWait(ULONG s)
{
    if (beforeAppyWait) beforeAppyWait();
    while (semaphoreTokens[s] == 1 && appyCount) deliverAppy();
    CHECK(semaphoreTokens[s] > 1);     /* a wait no one would end */
    if (semaphoreTokens[s] > 1) --semaphoreTokens[s];
}
WK_CONFIGRET __cdecl WkPnpEnumHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags);
static WK_CONFIGRET (*registerDriverProbe)(WK_DEVNODE);
WK_CONFIGRET WkCmRegisterDeviceDriver(WK_DEVNODE devnode, WK_CMCONFIGHANDLER handler,
    unsigned long refData, unsigned long flags)
{
    DEVNODE_ *d = dn(devnode);
    WK_CONFIGRET result;
    CHECK(d != NULL);
    if (!d) return WK_CR_INVALID_DEVNODE;
    ++d->Registrations;
    if (d->RegisterFails) return WK_CR_FAILURE;
    d->Handler = handler;
    d->Ref = refData;
    if (registerDriverProbe) {
        result = registerDriverProbe(devnode);
        if (result != WK_CR_SUCCESS) {
            d->Handler = NULL;
            d->Ref = 0;
            return result;
        }
    }
    d->Status |= WK_DN_DRIVER_LOADED;
    if (flags & WK_CM_REGISTER_DEVICE_DRIVER_REMOVABLE) d->Status |= WK_DN_REMOVABLE;
    if (flags & WK_CM_REGISTER_DEVICE_DRIVER_DISABLEABLE) d->Status |= WK_DN_DISABLEABLE;
    return WK_CR_SUCCESS;
}
static int registerEnumerators, reenumerations;
static int queueNormalEnum, queuedEnums;
static WK_DEVNODE queuedEnum;
WK_CONFIGRET WkCmRegisterEnumerator(WK_DEVNODE devnode, WK_CMENUMHANDLER handler, unsigned long flags)
{
    (void)flags;
    ++registerEnumerators;
    if (dn(devnode)->EnumeratorRefused) return WK_CR_FAILURE;
    dn(devnode)->Enumerator = handler;
    return WK_CR_SUCCESS;
}
static WK_DEVNODE heldEnum;
static WK_DEVNODE crossRoot;            /* a devnode whose driver the re-enumeration calls inline */
WK_CONFIGRET WkCmReenumerateDevNode(WK_DEVNODE devnode, unsigned long flags)
{
    ++reenumerations;
    CHECK(flags == WK_CM_REENUMERATE_NORMAL);
    if (queueNormalEnum) {
        CHECK(inAppy && !WkSchedInPass());
        ++queuedEnums;
        queuedEnum = devnode;
        return WK_CR_SUCCESS;
    }
    if (dn(devnode)->Enumerator && devnode != heldEnum)
        dn(devnode)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, devnode, 0);
    if (crossRoot && crossRoot != devnode) {
        DEVNODE_ *d = dn(crossRoot);
        d->Handler(WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE, crossRoot, d->Ref, 0);
    }
    return WK_CR_SUCCESS;
}
WK_CONFIGRET WkCmGetAllocLogConf(WK_CMCONFIG *c, WK_DEVNODE devnode, unsigned long flags)
{
    (void)flags;
    if (devnode == deferredNode) {
        ++resourceReads;
        if (resourceError) return resourceError;
        if (emptyAllocation) return WK_CR_SUCCESS;
    }
    memset(c, 0, sizeof(*c));
    c->wNumMemWindows = 1;
    c->dMemBase[0] = devnode == deferredNode && replayMemory ? replayMemory : 0xfebf0000;
    c->dMemLength[0] = 0x4000;
    CHECK(flags == WK_CM_GET_ALLOC_LOG_CONF_ALLOC);
    c->wNumIRQs = allocatedIrqCount;
    c->bIRQRegisters[0] = devnode == deferredNode && replayMemory ? 11 : 10;
    c->bIRQRegisters[1] = 9;
    c->bIRQAttrib[0] = WK_FIRQD_SHARE | WK_FIRQD_LEVEL;
    return WK_CR_SUCCESS;
}
WK_CONFIGRET WkCmReadRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, void *buffer, unsigned long *length, unsigned long flags)
{
    DEVNODE_ *d = dn(devnode);
    CHECK(!mediaDriverCallback);
    (void)subkey; (void)type;
    if (!strcmp(name, "NTMPDriver")) {
        if (d && d->NtDriverError) return d->NtDriverError;
        if (childPropertyCase == CHILD_PROPS_NO_SOFTWARE_KEY && d && d->Parent == publishingParent)
            return WK_CR_NO_REGISTRY_HANDLE;
        if (d && (d->NoNtDriver || (childPropertyCase == CHILD_PROPS_LOCAL && d->Parent)))
            return WK_CR_NO_SUCH_VALUE;
        strncpy(buffer, driverFile, *length);
        *length = (unsigned long)strlen(driverFile) + 1;
        return WK_CR_SUCCESS;
    }
    if (!strcmp(name, "LowerFilters") || !strcmp(name, "UpperFilters")) {
        LONG result;
        unsigned index = !strcmp(name, "LowerFilters") ? 0 : 2;
        CHECK(!subkey && flags == WK_CM_REGISTRY_HARDWARE);
        /* CONFIGMG reads the type it is asked for. */
        if (filterValues[index] && type != filterType[index]) return WK_CR_FAILURE;
        result = filterValue(index, buffer, length);
        if (result == WK_ERROR_MORE_DATA) return WK_CR_BUFFER_SMALL;
        return result == WK_ERROR_SUCCESS ? WK_CR_SUCCESS : WK_CR_NO_SUCH_VALUE;
    }
    if (d && isMediaId(d->Id) && !strcmp(name, "Driver")) {
        if (!d->MediaLink[0]) return WK_CR_NO_SUCH_VALUE;
        CHECK(*length >= sizeof(d->MediaLink));
        memcpy(buffer, d->MediaLink, sizeof(d->MediaLink));
        *length = sizeof(d->MediaLink);
        return WK_CR_SUCCESS;
    }
    if (!strcmp(name, "Driver")) {
        ++driverReads;
        if (driverReadError) return driverReadError;
        if (nodeDriver) {
            strncpy(buffer, nodeDriver, *length);
            *length = (unsigned long)strlen(nodeDriver) + 1;
            return WK_CR_SUCCESS;
        }
        CHECK(flags == WK_CM_REGISTRY_HARDWARE && !subkey);
        return WK_CR_NO_SUCH_VALUE;
    }
    if (!strcmp(name, "AllowExceptions")) ++allowReads;
    if (!strcmp(name, "AllowExceptions") && type == 1 /* REG_SZ */ && allowExceptions) {
        strncpy(buffer, allowExceptions, *length);
        *length = (unsigned long)strlen(allowExceptions) + 1;
        return WK_CR_SUCCESS;
    }
    return WK_CR_NO_SUCH_VALUE;
}
static void (*publishChildProbe)(WK_DEVNODE);
WK_CONFIGRET WkCmWriteRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, const void *buffer, unsigned long length, unsigned long flags)
{
    (void)subkey; (void)type; (void)flags; (void)length;
    if (dn(devnode) && isMediaId(dn(devnode)->Id)) {
        CHECK(!"MEDIA binding writes must precede Create_DevNode");
        return WK_CR_FAILURE;
    }
    if (!strcmp(name, "HardwareID") && dn(devnode))
        strncpy(dn(devnode)->HardwareId, buffer, sizeof(dn(devnode)->HardwareId) - 1);
    if (!strcmp(name, "DeviceDesc") && refuseChildDescription) {
        --refuseChildDescription;
        return WK_CR_FAILURE;
    }
    if (!strcmp(name, "DeviceDesc") && dn(devnode))
        strncpy(dn(devnode)->Description, buffer, sizeof(dn(devnode)->Description) - 1);
    if (!strcmp(name, "HardwareID") && publishChildProbe) publishChildProbe(devnode);
    return WK_CR_SUCCESS;
}
WK_CONFIGRET WkCmGetDevNodeKey(WK_DEVNODE devnode, const char *subkey, char *buffer,
    unsigned long length, unsigned long flags)
{
    DEVNODE_ *d = dn(devnode);
    (void)subkey;
    if (childPropertyCase && d && d->Parent && flags == WK_CM_REGISTRY_HARDWARE) {
        strncpy(buffer, "ModelChildHardware", length);
        return WK_CR_SUCCESS;
    }
    if (devnode == deferredNode || (childPropertyCase == CHILD_PROPS_NO_SOFTWARE_KEY &&
        d && d->Parent == publishingParent && flags == WK_CM_REGISTRY_SOFTWARE))
        return WK_CR_NO_REGISTRY_HANDLE;
    if (nodeKeyError) return nodeKeyError;
    if (d && (d->PremarkRegistry || (childPropertyCase && d->Parent))) {
        snprintf(buffer, length, "Premark\\%lu\\%lu", (unsigned long)devnode, flags);
        return WK_CR_SUCCESS;
    }
    strncpy(buffer, "System\\CurrentControlSet\\Services\\Class\\MODEL\\0000", length);
    return WK_CR_SUCCESS;
}
WK_CONFIGRET WkCmGetDevNodeStatus(unsigned long *status, unsigned long *problem,
    WK_DEVNODE devnode, unsigned long flags)
{
    CHECK(!mediaDriverCallback);
    (void)flags;
    if (mediaTest && isMediaId(dn(devnode)->Id)) CHECK(inAppy && !WkSchedInPass());
    if (dn(devnode)->StatusReadFails) return WK_CR_FAILURE;
    *status = dn(devnode)->Status;
    *problem = dn(devnode)->Problem;
    return WK_CR_SUCCESS;
}
BOOLEAN WkVxdHasService(PCSTR paddedName, ULONG index)
{
    if (mediaTest && !strncasecmp(paddedName, "mmdevldr", 8))
        return mediaLoaderLoaded && index == 0;
    CHECK(!memcmp(paddedName, "CONFIGMG", 8) && index == 0x7A);
    return cmServiceCount > index;
}

WK_CONFIGRET WkCmSetDevNodeProblem(WK_DEVNODE devnode, unsigned long problem, unsigned long flags)
{
    DEVNODE_ *d = dn(devnode);
    CHECK(d && !d->Removed && ((problem == 10 && flags == 0) || (problem == 0 && flags == 1)));
    ++problemCalls;
    if (problemResult) return problemResult;
    if (d && (!d->Problem || flags == 1)) {
        d->Problem = problem;
        if (problem) d->Status |= WK_DN_HAS_PROBLEM;
        else d->Status &= ~WK_DN_HAS_PROBLEM;
    }
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WkCmGetDriverRef(WK_DEVNODE devnode, unsigned long *refData, unsigned long flags)
{
    DEVNODE_ *d = dn(devnode);
    CHECK(d && flags == 0);
    if (!d) return WK_CR_INVALID_DEVNODE;
    ++d->DriverRefReads;
    if (d->DriverRefReadFails) return WK_CR_FAILURE;
    if (!d->DriverRefUnwritten) *refData = d->OtherDriverRef ? d->OtherDriverRef : d->Ref;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkMediaRegisterDriver(WK_DEVNODE child, unsigned long ref)
{
    CHECK(mediaLoaderLoaded);
    ++mediaRegisters;
    return WkCmRegisterDeviceDriver(child, WkMediaConfig, ref, 0);
}

WK_CONFIGRET WK_CDECL WkCmSetupDevNode(WK_DEVNODE child, unsigned long flags)
{
    DEVNODE_ *d = dn(child);
    if (childPropertyCase && d && !isMediaId(d->Id)) {
        CHECK(inAppy && flags == WK_CM_SETUP_DEVNODE_READY && !d->Removed && !d->Handler);
        ++childReadyCalls;
        if (childPropertyCase == CHILD_PROPS_SETUP_FAILED) return WK_CR_FAILURE;
        d->Status = (d->Status & ~WK_DN_HAS_PROBLEM) | WK_DN_STARTED;
        d->Problem = WK_CM_PROB_NONE;
        return WK_CR_SUCCESS;
    }
    CHECK(inAppy && flags == 0 && d && d->MediaClass && d->MediaLink[0]);
    if (mediaSetupFail) return WK_CR_FAILURE;
    /* CONFIGMG loads the staged DevLoader before its directed call. */
    mediaLoaderLoaded = TRUE;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_ENUMERATOR) == WK_CR_DEFAULT);
    mediaDriverCallback = child;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DRIVER) == WK_CM_EXPLICIT_RESULT);
    mediaDriverCallback = 0;
    if (mediaWithholdStart) return WK_CR_SUCCESS;
    if (!d->Handler) return WK_CR_FAILURE;
    CHECK(d->Handler(WK_CONFIG_START, 0, child, d->Ref, 0) == WK_CR_SUCCESS);
    d->Status |= WK_DN_STARTED;
    return WK_CR_SUCCESS;
}

/* CONFIGMG calling a devnode's driver, from outside any pass. */
static WK_CONFIGRET config_(WK_DEVNODE devnode, unsigned long function, unsigned long sub)
{
    DEVNODE_ *d = dn(devnode);
    WK_CONFIGRET result = d->Handler(function, sub, devnode, d->Ref, 0);
    if (result == WK_CR_SUCCESS && function == WK_CONFIG_START && d->Enumerator &&
        !d->WithholdStartEnum && WkTree->CallAtAppyTime && !WkSchedInPass())
        CHECK(d->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, devnode, 0) == WK_CR_SUCCESS);
    return result;
}

/* ------------------------------------------------------- the model driver */

enum { ROOT_FDO = 1, CHILD_PDO, CHILD_FDO };
typedef struct {
    int Kind;
    PDEVICE_OBJECT Lower;
    int Counts[32];
    int Shutdowns, ShutdownSeq;
    int VetoStop, VetoRemove, FailRelations, InvalidateChild;
    PDEVICE_OBJECT Child;              /* a root's one child PDO */
    int ChildPresent;
    PDEVICE_OBJECT Twin;               /* a child FDO's second child PDO (Grow 2) */
    int Instance;
    PCM_RESOURCE_LIST Raw;             /* what START carried: its memory window */
    ULONG RawMemory, RawBus, TranslatedBus;
    BOOLEAN StartIrqVerified;
    int PendStop, PendVeto, HoldRemove, Grow;
    int HoldStop;                      /* STOP_DEVICE held 12 s by a timer: past CONFIGMG's 10 s */
    KTIMER StopTimer;
    KDPC StopDpc;
    PIRP HeldStop;
    KDPC Dpc;
    PIRP Pended;
    PDEVICE_OBJECT PendedDevice;
    /* System power (design record 0038). */
    int Queries, QuerySeq, Workings, WorkingSeq, Sleeps, SleepSeq;
    SYSTEM_POWER_STATE QueryState, SleepState;
    ULONG SleepAction;
    int PowerVeto, PowerFail, PowerHold, PowerLaterMs, PowerD3Hold, PowerHoldQuery;
    int StartLaterMs, ShutdownLaterMs, ShutdownMajorDone, ShutdownHold;
    ULONG ShutdownMajorAt, ShutdownPowerAt;
    PIRP HeldStart, HeldShutdown;
    KTIMER StartTimer, ShutdownTimer;
    KDPC StartDpc, ShutdownDpc;
    PIRP HeldPower;
    PDEVICE_OBJECT HeldPowerDevice;
    KTIMER PowerTimer;
    KDPC PowerDpc;
} EXT;

PVOID WkLoaderLookupTest(const char *name);
static PDRIVER_OBJECT modelDriver;
typedef VOID (NTAPI *INVALIDATE_STATE)(PDEVICE_OBJECT);
static PDEVICE_OBJECT stateTarget;
static ULONG stateQueries, requirementsQueries;
static BOOLEAN emptyRequirements;
static PNP_DEVICE_STATE stateFlags;
static NTSTATUS stateStatus;

static char removals[32];               /* c: a child FDO removed, r: a root FDO */
static int entries, addDevices, children;
static char entryPath[128];
static PDEVICE_OBJECT fdos[64];
static int fdoGone[64];                /* an FDO the model deleted */
static int fdoCount;

static EXT *ext(PDEVICE_OBJECT d) { return d->DeviceExtension; }
static char stops[32];                  /* STOP_DEVICE on FDOs, in order: c child, r root */
static int growNextChild;               /* the next child FDO grows a grandchild (2: two) */
static char stateSeq[16];               /* SURPRISE_REMOVAL (s) and REMOVE_DEVICE (r) at stateTarget, in order */
static int shutdownOnSurprise;          /* the next SURPRISE_REMOVAL at an FDO begins the shutdown */
static KEVENT *childStartGate;          /* native completion held by the test */
static int failNextStart;               /* the next START_DEVICE at an FDO fails */
static PDEVICE_OBJECT surpriseWatch;    /* ... noting this FDO's BusRelations count then */
static int surpriseRelations;
static int childCapsFail;               /* a child PDO refuses IRP_MN_QUERY_CAPABILITIES */

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS down(PDEVICE_OBJECT fdo, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);
    return WvIofCallDriver(ext(fdo)->Lower, irp);
}

/* A pended QUERY_STOP answered later from a DPC: agreed (passed down) or refused. */
static VOID NTAPI pendDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    PDEVICE_OBJECT device = context;
    EXT *e = ext(device);
    PIRP irp = e->Pended;
    (void)dpc; (void)a1; (void)a2;
    e->Pended = NULL;
    if (!irp) return;
    if (e->PendVeto) complete(irp, STATUS_UNSUCCESSFUL, 0);
    else down(device, irp);
}

/* A held STOP_DEVICE let go by its timer, from inside a pass: the only way
 * it can come back while runSync is still driving passes for CONFIGMG. */
static VOID NTAPI stopDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    PDEVICE_OBJECT device = context;
    EXT *e = ext(device);
    PIRP irp = e->HeldStop;
    (void)dpc; (void)a1; (void)a2;
    e->HeldStop = NULL;
    if (irp) down(device, irp);
}

/* The same behind the file worker (HoldStop 2). */
static PDEVICE_OBJECT stopBehind;
static VOID NTAPI startLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);
static void workerAnswers(void)
{
    EXT *e = ext(stopBehind);
    nativeBusy = fileBusy = FALSE;
    if (e->HeldStart) {
        WvKeInitializeDpc(&e->StartDpc, startLaterDpc, stopBehind);
        WvKeInsertQueueDpc(&e->StartDpc, NULL, NULL);
        return;
    }
    WvKeInitializeDpc(&e->StopDpc, stopDpc, stopBehind);
    WvKeInsertQueueDpc(&e->StopDpc, NULL, NULL);
}

static PWSTR wideCopy(const char *text, int multi)
{
    size_t n = strlen(text), i;
    PWSTR w = WkPoolAllocate((n + 2) * sizeof(WCHAR));
    for (i = 0; i < n; ++i) w[i] = (WCHAR)text[i];
    (void)multi;
    return w;                          /* zeroed: one or two terminators */
}

static PDEVICE_OBJECT makeChild(PDEVICE_OBJECT fdo)
{
    PDEVICE_OBJECT pdo;
    if (!NT_SUCCESS(WvIoCreateDevice(modelDriver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &pdo))) return NULL;
    ext(pdo)->Kind = CHILD_PDO;
    ext(pdo)->Instance = ++children;
    pdo->Flags &= ~DO_DEVICE_INITIALIZING;
    ext(fdo)->Child = pdo;
    ext(fdo)->ChildPresent = 1;
    return pdo;
}

static VOID NTAPI finishChildCaps(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    if (childPropertyCase == CHILD_PROPS_PENDING_GONE) queriedChild->Removed = 1;
    if (childPropertyCase == CHILD_PROPS_PENDING_REUSED) strcpy(queriedChild->Id, "MODEL\\OTHER");
    if (childPropertyCase == CHILD_PROPS_PENDING_BOUND) queriedChild->NoNtDriver = 0;
    complete(context, STATUS_SUCCESS, 0);
}

static VOID NTAPI startLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);

static BOOLEAN childHardwareKeyLive(PDEVICE_OBJECT pdo)
{
    NTSTATUS (NTAPI *open)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE) =
        (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE))WkLoaderLookupTest("IoOpenDeviceRegistryKey");
    HANDLE key;
    return open && NT_SUCCESS(open(pdo, PLUGPLAY_REGKEY_DEVICE, 0, &key));
}

static NTSTATUS NTAPI modelPnp(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    EXT *e = ext(device);
    UCHAR minor = stack->MinorFunction;
    if (minor < 32) ++e->Counts[minor];
    if (e->Kind == CHILD_PDO) {
        switch (minor) {
        case IRP_MN_QUERY_ID: {
            char text[32];
            switch (stack->Parameters.QueryId.IdType) {
            case BusQueryDeviceID: return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy("MODEL\\CHILD", 0));
            case BusQueryHardwareIDs: return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy("MODEL\\CHILD", 1));
            case BusQueryInstanceID:
                snprintf(text, sizeof(text), "%d", e->Instance);
                return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy(text, 0));
            default: return complete(irp, irp->IoStatus.Status, irp->IoStatus.Information);
            }
        }
        case IRP_MN_QUERY_DEVICE_TEXT:
            if (childPropertyCase) {
                BOOLEAN live = childHardwareKeyLive(device);
                if (live) ++childLiveText;
                if (live && childPropertyCase == CHILD_PROPS_RETRY_NO_TEXT && childLiveText > 1)
                    return complete(irp, STATUS_NOT_SUPPORTED, 0);
                if (live && childPropertyCase != CHILD_PROPS_PRESERVE)
                    return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy("Model serial port", 0));
                if ((childPropertyCase != CHILD_PROPS_PRESERVE && childPropertyCase != CHILD_PROPS_HEALTHY &&
                    childPropertyCase != CHILD_PROPS_WRITE_RETRY && childPropertyCase != CHILD_PROPS_PUBLISHING &&
                    childPropertyCase != CHILD_PROPS_WRITE_EXHAUSTED &&
                    childPropertyCase != CHILD_PROPS_RETRY_BOUND &&
                    childPropertyCase != CHILD_PROPS_RETRY_NO_TEXT) || live)
                    return complete(irp, STATUS_NOT_SUPPORTED, 0);
            }
            return complete(irp, STATUS_SUCCESS, (ULONG_PTR)wideCopy("Model child", 0));
        case IRP_MN_REMOVE_DEVICE:
            complete(irp, STATUS_SUCCESS, 0);
            WvIoDeleteDevice(device);
            return STATUS_SUCCESS;
        case IRP_MN_QUERY_CAPABILITIES: {
            /* A USB-like child: removable and safe to pull (design record
             * 0034); or a stack that refuses the query. */
            PDEVICE_CAPABILITIES c = stack->Parameters.DeviceCapabilities.Capabilities;
            if (childPropertyCase) {
                BOOLEAN live = childHardwareKeyLive(device);
                if (live) ++childLiveCaps;
                if (live == (childPropertyCase == CHILD_PROPS_PRESERVE))
                    return complete(irp, STATUS_NOT_SUPPORTED, 0);
                c->Address = 7;
                if (live && childPropertyCase == CHILD_PROPS_SYNC_BUSY) {
                    IoMarkIrpPending(irp);
                    heldChildCaps = irp;
                    return STATUS_PENDING;
                }
                if (live && childPropertyCase >= CHILD_PROPS_PENDING_GONE &&
                    childPropertyCase <= CHILD_PROPS_PENDING_BOUND) {
                    static KDPC finishCaps;
                    IoMarkIrpPending(irp);
                    WvKeInitializeDpc(&finishCaps, finishChildCaps, irp);
                    WvKeInsertQueueDpc(&finishCaps, NULL, NULL);
                    return STATUS_PENDING;
                }
            }
            if (childCapsFail) return complete(irp, STATUS_NOT_SUPPORTED, 0);
            c->Removable = 1;
            c->SurpriseRemovalOK = 1;
            c->DeviceD1 = 1;
            return complete(irp, STATUS_SUCCESS, irp->IoStatus.Information);
        }
        case IRP_MN_START_DEVICE: case IRP_MN_QUERY_STOP_DEVICE:
        case IRP_MN_STOP_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE:
        case IRP_MN_CANCEL_REMOVE_DEVICE: case IRP_MN_SURPRISE_REMOVAL: case IRP_MN_QUERY_PNP_DEVICE_STATE:
            return complete(irp, STATUS_SUCCESS, irp->IoStatus.Information);
        default:
            return complete(irp, irp->IoStatus.Status, irp->IoStatus.Information);
        }
    }
    if (device == stateTarget && minor == IRP_MN_REMOVE_DEVICE) busyAtRemove = WkPnpTestBusy(ext(stateTarget)->Lower);
    if (device == stateTarget && (minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_REMOVE_DEVICE))
        strncat(stateSeq, minor == IRP_MN_SURPRISE_REMOVAL ? "s" : "r", sizeof(stateSeq) - strlen(stateSeq) - 1);
    if (shutdownOnSurprise && minor == IRP_MN_SURPRISE_REMOVAL) {
        shutdownOnSurprise = 0;
        surpriseRelations = surpriseWatch ? ext(surpriseWatch)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] : 0;
        WkPnpTestBeginShutdown();
    }
    if (device == stateTarget) {
        if (minor == IRP_MN_QUERY_PNP_DEVICE_STATE) {
            CHECK(WkIrql == PASSIVE_LEVEL && WkSchedInThread());
            ++stateQueries;
            if (starveAfterStateQuery == 1) poolFailAt = -1;
            else if (starveAfterStateQuery) poolFailFrom = starveAfterStateQuery - 1;
            return complete(irp, stateStatus, stateFlags);
        }
        if (minor == IRP_MN_QUERY_RESOURCE_REQUIREMENTS) {
            CHECK(WkIrql == PASSIVE_LEVEL && WkSchedInThread());
            ++requirementsQueries;
            return complete(irp, STATUS_SUCCESS, emptyRequirements ? 0 : (ULONG_PTR)WkPoolAllocate(sizeof(IO_RESOURCE_REQUIREMENTS_LIST)));
        }
    }
    switch (minor) {
    case IRP_MN_START_DEVICE: {
        PCM_RESOURCE_LIST raw = stack->Parameters.StartDevice.AllocatedResources;
        PCM_RESOURCE_LIST translated = stack->Parameters.StartDevice.AllocatedResourcesTranslated;
        ULONG rawCount = raw && raw->Count ? raw->List[0].PartialResourceList.Count : 0;
        ULONG translatedCount = translated && translated->Count ?
            translated->List[0].PartialResourceList.Count : 0;
        if (failNextStart) {
            failNextStart = 0;
            return complete(irp, STATUS_UNSUCCESSFUL, 0);
        }
        e->RawMemory = rawCount ? raw->List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.LowPart : 0;
        e->RawBus = rawCount ? raw->List[0].BusNumber : 0xffffffffUL;
        e->TranslatedBus = translatedCount ? translated->List[0].BusNumber : 0xffffffffUL;
        e->StartIrqVerified = FALSE;
        if (rawCount == 2 && translatedCount == 2) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &raw->List[0].PartialResourceList.PartialDescriptors[1];
            PCM_PARTIAL_RESOURCE_DESCRIPTOR t = &translated->List[0].PartialResourceList.PartialDescriptors[1];
            ULONG irq = replayMemory && e->RawMemory == replayMemory ? 11 : 10;
            CHECK(r->Type == CmResourceTypeInterrupt && r->u.Interrupt.Vector == irq);
            CHECK(t->Type == CmResourceTypeInterrupt && t->u.Interrupt.Level == 27 - irq);
            CHECK(t->u.Interrupt.Vector == (vmmVersion == 0x0400 ? 0x30 + irq : irq));
            e->StartIrqVerified = TRUE;
        }
        if (childStartGate && e->Kind == CHILD_FDO)
            CHECK(WvKeWaitForSingleObject(childStartGate, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
        if (e->StartLaterMs) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)e->StartLaterMs * 10000;
            IoMarkIrpPending(irp);
            e->HeldStart = irp;
            if (e->StartLaterMs < 0) {                 /* behind a file request of the worker's */
                stopBehind = device;
                return STATUS_PENDING;
            }
            ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&e->StartTimer);
            WvKeInitializeDpc(&e->StartDpc, startLaterDpc, device);
            ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&e->StartTimer, due, &e->StartDpc);
            return STATUS_PENDING;
        }
        return down(device, irp);
    }
    case IRP_MN_QUERY_STOP_DEVICE:
        if (e->VetoStop) return complete(irp, STATUS_UNSUCCESSFUL, 0);
        if (e->HoldRemove == 4) {                      /* behind a registry call of the worker's */
            IoMarkIrpPending(irp);
            e->HeldStop = irp;
            stopBehind = device;
            busySince = clockMs;
            nativeBusy = TRUE;
            return STATUS_PENDING;
        }
        if (e->PendStop) {
            IoMarkIrpPending(irp);
            e->Pended = irp;
            WvKeInitializeDpc(&e->Dpc, pendDpc, device);
            WvKeInsertQueueDpc(&e->Dpc, NULL, NULL);
            return STATUS_PENDING;
        }
        return down(device, irp);
    case IRP_MN_QUERY_REMOVE_DEVICE:
        if (e->VetoRemove) return complete(irp, STATUS_UNSUCCESSFUL, 0);
        if (e->HoldRemove == 2 || e->HoldRemove == 3) {     /* behind the worker: a file, or a registry call */
            IoMarkIrpPending(irp);
            e->HeldStop = irp;
            stopBehind = device;
            busySince = clockMs;
            nativeBusy = e->HoldRemove == 3;
            return STATUS_PENDING;
        }
        if (e->HoldRemove) {
            if (busyAtHold) nativeBusy = TRUE;
            /* Held until the test lets it go: longer than CONFIGMG waits. */
            IoMarkIrpPending(irp);
            e->Pended = irp;
            e->PendedDevice = device;
            return STATUS_PENDING;
        }
        return down(device, irp);
    case IRP_MN_STOP_DEVICE:
        strncat(stops, e->Kind == ROOT_FDO ? "r" : "c", sizeof(stops) - strlen(stops) - 1);
        if (e->HoldStop >= 2) {                /* behind the worker: in a registry call, or 3 with a file */
            IoMarkIrpPending(irp);
            e->HeldStop = irp;
            stopBehind = device;
            busySince = clockMs;
            nativeBusy = e->HoldStop == 2;
            fileBusy = e->HoldStop == 3;
            return STATUS_PENDING;
        }
        if (e->HoldStop) {
            LARGE_INTEGER due;
            due.QuadPart = -12LL * 1000 * 10000;
            IoMarkIrpPending(irp);
            e->HeldStop = irp;
            ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&e->StopTimer);
            WvKeInitializeDpc(&e->StopDpc, stopDpc, device);
            ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&e->StopTimer, due, &e->StopDpc);
            return STATUS_PENDING;
        }
        return down(device, irp);
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (stack->Parameters.QueryDeviceRelations.Type != BusRelations) return down(device, irp);
        if (e->FailRelations) return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
        {
            PDEVICE_RELATIONS list = WkPoolAllocate(sizeof(DEVICE_RELATIONS) + sizeof(PDEVICE_OBJECT));
            if ((e->Kind == ROOT_FDO || e->Grow) && !e->Child) makeChild(device);
            if (e->Grow == 2 && !e->Twin) {
                PDEVICE_OBJECT first = e->Child;
                makeChild(device);
                e->Twin = e->Child;
                e->Child = first;
            }
            if (e->InvalidateChild && e->Child) {
                /* A request for the child queued now finds it gone when served. */
                ((VOID (NTAPI *)(PDEVICE_OBJECT, DEVICE_RELATION_TYPE))
                    WkLoaderLookupTest("IoInvalidateDeviceRelations"))(e->Child, BusRelations);
                if (stateTarget)
                    ((INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState"))(e->Child);
                e->ChildPresent = 0;
            }
            if ((e->Kind == ROOT_FDO || e->Grow) && e->ChildPresent) {
                list->Count = 1;
                list->Objects[0] = e->Child;
                WkObjectReference(e->Child);
                if (e->Twin) {
                    list->Objects[list->Count++] = e->Twin;
                    WkObjectReference(e->Twin);
                }
            }
            irp->IoStatus.Status = STATUS_SUCCESS;
            irp->IoStatus.Information = (ULONG_PTR)list;
        }
        return down(device, irp);
    case IRP_MN_REMOVE_DEVICE: {
        PDEVICE_OBJECT lower = e->Lower;
        strncat(removals, e->Kind == ROOT_FDO ? "r" : "c", sizeof(removals) - strlen(removals) - 1);
        NTSTATUS status = down(device, irp);
        ((VOID (NTAPI *)(PDEVICE_OBJECT))WkLoaderLookupTest("IoDetachDevice"))(lower);
        { int g; for (g = 0; g < fdoCount; ++g) if (fdos[g] == device) fdoGone[g] = 1; }
        {
            /* What this driver still reads out of the device it has deleted is there. */
            long blocks = blocksOut;
            WvIoDeleteDevice(device);
            CHECK(blocksOut == blocks && WkIoExtra(device) && WkIoExtra(device)->Deleted);
        }
        return status;
    }
    default:
        return down(device, irp);
    }
}

/* --------------------------------------- power (design record 0038) */

/* What each FDO saw of system power, in one sequence: a query, a sleep, the
 * working state or the shutdown, numbered so that the order across FDOs
 * shows. */
static int powerSeq;
static VOID NTAPI powerLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);
static VOID NTAPI startLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);

static void notePower(EXT *e, PIO_STACK_LOCATION stack)
{
    SYSTEM_POWER_STATE state = stack->Parameters.Power.State.SystemState;
    if (stack->Parameters.Power.Type != SystemPowerState) return;
    if (stack->MinorFunction == IRP_MN_QUERY_POWER) {
        ++e->Queries;
        e->QuerySeq = ++powerSeq;
        e->QueryState = state;
    } else if (stack->MinorFunction == IRP_MN_SET_POWER) {
        if (state == PowerSystemWorking) { ++e->Workings; e->WorkingSeq = ++powerSeq; }
        else if (state == PowerSystemShutdown) {
            ++e->Shutdowns;
            e->ShutdownSeq = ++powerSeq;
            e->ShutdownPowerAt = clockMs;
        }
        else { ++e->Sleeps; e->SleepSeq = ++powerSeq; e->SleepState = state; e->SleepAction = stack->Parameters.Power.ShutdownType; }
    }
}

/* The model's answers: a refused query, a request held until the test lets
 * it go, one passed down after a timer, a failed shutdown. */
static NTSTATUS modelFdoPower(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    EXT *e = ext(device);
    BOOLEAN system = stack->Parameters.Power.Type == SystemPowerState;
    if (system) notePower(e, stack);
    if (system && stack->MinorFunction == IRP_MN_QUERY_POWER && e->PowerVeto) return complete(irp, STATUS_UNSUCCESSFUL, 0);
    if (system && stack->MinorFunction == IRP_MN_SET_POWER && e->PowerFail &&
        stack->Parameters.Power.State.SystemState == PowerSystemShutdown)
        return complete(irp, STATUS_UNSUCCESSFUL, 0);
    if (system && e->PowerD3Hold && stack->MinorFunction == IRP_MN_SET_POWER &&
        stack->Parameters.Power.State.SystemState == PowerSystemShutdown) {
        /* Its device sent to D3 (as a host controller driver stops its
         * controller), the system IRP then held. */
        POWER_STATE d3;
        d3.DeviceState = PowerDeviceD3;
        ((NTSTATUS (NTAPI *)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PVOID, PVOID, PIRP *))
            WkLoaderLookupTest("PoRequestPowerIrp"))(e->Lower, IRP_MN_SET_POWER, d3, NULL, NULL, NULL);
        IoMarkIrpPending(irp);
        e->HeldPower = irp;
        e->HeldPowerDevice = device;
        return STATUS_PENDING;
    }
    if (system && (e->PowerHold || (e->PowerHoldQuery && stack->MinorFunction == IRP_MN_QUERY_POWER))) {
        IoMarkIrpPending(irp);
        e->HeldPower = irp;
        e->HeldPowerDevice = device;
        return STATUS_PENDING;
    }
    if (system && e->PowerLaterMs) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)e->PowerLaterMs * 10000;
        IoMarkIrpPending(irp);
        e->HeldPower = irp;
        e->HeldPowerDevice = device;
        ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&e->PowerTimer);
        WvKeInitializeDpc(&e->PowerDpc, powerLaterDpc, device);
        ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&e->PowerTimer, due, &e->PowerDpc);
        return STATUS_PENDING;
    }
    return down(device, irp);
}

/* A held power request let go: passed down, so the PDO answers it. */
static void releasePower(EXT *e)
{
    PIRP irp = e->HeldPower;
    e->HeldPower = NULL;
    if (irp) down(e->HeldPowerDevice, irp);
}

static VOID NTAPI powerLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    releasePower(ext((PDEVICE_OBJECT)context));
}

static NTSTATUS NTAPI modelPower(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = ext(device);
    if (e->Kind == CHILD_PDO) return complete(irp, STATUS_SUCCESS, 0);
    return modelFdoPower(device, irp);
}

/* What the next FDO made is given: a start passed down after a timer, a
 * failing shutdown (design record 0038's cases). */
static int nextStartLaterMs, nextPowerFail;

static VOID NTAPI startLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    PDEVICE_OBJECT device = context;
    PIRP irp = ext(device)->HeldStart;
    (void)dpc; (void)a1; (void)a2;
    ext(device)->HeldStart = NULL;
    if (irp) down(device, irp);
}

/* IRP_MJ_SHUTDOWN, completed after a timer when asked. */
static VOID NTAPI shutdownLaterDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    PDEVICE_OBJECT device = context;
    PIRP irp = ext(device)->HeldShutdown;
    (void)dpc; (void)a1; (void)a2;
    ext(device)->HeldShutdown = NULL;
    ext(device)->ShutdownMajorDone = 1;
    if (irp) complete(irp, STATUS_SUCCESS, 0);
}
static NTSTATUS NTAPI modelShutdown(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = ext(device);
    e->ShutdownMajorAt = clockMs;
    if (e->ShutdownHold) {
        IoMarkIrpPending(irp);
        e->HeldShutdown = irp;
        return STATUS_PENDING;
    }
    if (e->ShutdownLaterMs) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)e->ShutdownLaterMs * 10000;
        IoMarkIrpPending(irp);
        e->HeldShutdown = irp;
        ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&e->ShutdownTimer);
        WvKeInitializeDpc(&e->ShutdownDpc, shutdownLaterDpc, device);
        ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&e->ShutdownTimer, due, &e->ShutdownDpc);
        return STATUS_PENDING;
    }
    e->ShutdownMajorDone = 1;
    return complete(irp, STATUS_SUCCESS, 0);
}

static char addOrder[40];
static unsigned addCount, filterStarts, filterStops, filterRemoves;
static int failFilterAdd, failFilterStart, recordAdds;
static PDEVICE_OBJECT filterPdo;
static int reinitFixture, reinitFunctionEntered, reinitDependency, reinitReady;
static unsigned reinitCalls, bootOrder;

typedef VOID (NTAPI *MODEL_REINIT)(PDRIVER_OBJECT, PVOID, ULONG);

static VOID NTAPI fixtureReinit(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    CHECK(!addCount && !context && count == ++reinitCalls);
    if (count == 1)
        ((VOID (NTAPI *)(PDRIVER_OBJECT, MODEL_REINIT, PVOID))
            WkLoaderLookupTest("IoRegisterDriverReinitialization"))(driver, fixtureReinit, NULL);
    else {
        CHECK(count == 2 && reinitFunctionEntered && reinitDependency && !reinitReady);
        reinitReady = 1;
    }
}

static VOID NTAPI fixtureBootOrder(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    char role = (char)driver->DriverName.Buffer[8];
    CHECK(count == 1 && !context);
    if (role == 'a') {
        CHECK(!addCount && !filterStarts && ++bootOrder == 1);
    } else {
        CHECK(role == 'd' && !strcmp(addOrder, "abFd") && ++bootOrder == 2);
        CHECK(filterStarts == (failFilterAdd ? 0 : 3));
    }
}

static void registerFixtureReinit(PDRIVER_OBJECT driver)
{
    ((VOID (NTAPI *)(PDRIVER_OBJECT, MODEL_REINIT, PVOID))
        WkLoaderLookupTest("IoRegisterDriverReinitialization"))(driver, fixtureReinit, NULL);
}

static NTSTATUS NTAPI filterPnp(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    switch (minor) {
    case IRP_MN_START_DEVICE:
        ++filterStarts;
        if (failFilterStart) return complete(irp, STATUS_UNSUCCESSFUL, 0);
        break;
    case IRP_MN_STOP_DEVICE:
        ++filterStops;
        break;
    case IRP_MN_REMOVE_DEVICE:
        ++filterRemoves;
        {
            NTSTATUS status = down(device, irp);
            ((VOID (NTAPI *)(PDEVICE_OBJECT))WkLoaderLookupTest("IoDetachDevice"))(ext(device)->Lower);
            WvIoDeleteDevice(device);
            return status;
        }
    }
    return down(device, irp);
}

static NTSTATUS NTAPI filterAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    char role = (char)driver->DriverName.Buffer[8];   /* after \Driver\ */
    PDEVICE_OBJECT device;
    NTSTATUS status;
    if (reinitFixture == 2) CHECK(reinitReady);
    addOrder[addCount++] = role;
    if (!filterPdo) filterPdo = pdo;
    CHECK(pdo == filterPdo);
    if (role == failFilterAdd) return STATUS_UNSUCCESSFUL;
    status = WvIoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_BUS_EXTENDER, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    ext(device)->Lower = WvIoAttachDeviceToDeviceStack(device, pdo);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI filterEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    char role = (char)driver->DriverName.Buffer[8];
    CHECK(nodeKeyError || path->Length == strlen(classPath) * sizeof(WCHAR) + 5 * sizeof(WCHAR));
    if (role == 'k') {
        char actual[100];
        CHECK(WkUnicodeToAnsi(path, actual, sizeof(actual)) &&
            !strcmp(actual, "System\\CurrentControlSet\\Services\\Class\\MODEL\\9900"));
        ++enumEntryCalls;
    }
    if (reinitFixture == 2 && role == 'a') registerFixtureReinit(driver);
    if (reinitFixture == 2 && role == 'd') reinitDependency = 1;
    if (reinitFixture == 3 && (role == 'a' || role == 'd'))
        ((VOID (NTAPI *)(PDRIVER_OBJECT, MODEL_REINIT, PVOID))
            WkLoaderLookupTest(role == 'd' ? "IoRegisterBootDriverReinitialization" :
                "IoRegisterDriverReinitialization"))(driver, fixtureBootOrder, NULL);
    if (role == 'h') return STATUS_UNSUCCESSFUL;
    if (role != 'g') driver->DriverExtension->AddDevice = filterAdd;
    driver->MajorFunction[IRP_MJ_PNP] = filterPnp;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI modelAddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo;
    NTSTATUS status = WvIoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_BUS_EXTENDER, 0, FALSE, &fdo);
    if (recordAdds) {
        if (reinitFixture == 1 || reinitFixture == 2) CHECK(reinitReady);
        addOrder[addCount++] = 'F';
        if (filterPdo) CHECK(pdo == filterPdo);
    }
    if (!NT_SUCCESS(status)) return status;
    if (expectedAddDeviceBus) {
        NTSTATUS (NTAPI *property)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG))
            WkLoaderLookupTest("IoGetDeviceProperty");
        ULONG bus, needed;
        CHECK(property(pdo, DevicePropertyBusNumber, sizeof(bus), &bus, &needed) == STATUS_SUCCESS &&
            bus == expectedAddDeviceBus);
    }
    ++addDevices;
    ext(fdo)->Kind = pdo->DriverObject == driver && ext(pdo)->Kind == CHILD_PDO ? CHILD_FDO : ROOT_FDO;
    ext(fdo)->Lower = WvIoAttachDeviceToDeviceStack(fdo, pdo);
    if (ext(fdo)->Kind == CHILD_FDO && growNextChild) {
        ext(fdo)->Grow = growNextChild;
        growNextChild = 0;
    }
    ext(fdo)->StartLaterMs = nextStartLaterMs;
    ext(fdo)->PowerFail = nextPowerFail;
    nextStartLaterMs = nextPowerFail = 0;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    if (fdoCount < 64) fdos[fdoCount++] = fdo;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI modelEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    typedef NTSTATUS (*REQUEST)(PVOID *);
    USHORT i;
    if (!shutdownPnpRequests++) {
        CHECK(((REQUEST)WkLoaderLookupTest("PoRequestShutdownEvent"))(&shutdownNotice) == STATUS_SUCCESS);
        CHECK(shutdownNotice != NULL); /* PnP's own thread must never be waited for */
        CHECK(((REQUEST)WkLoaderLookupTest("PoRequestShutdownEvent"))(NULL) == STATUS_SUCCESS);
    }

    if (reinitFixture) reinitFunctionEntered = 1;
    if (reinitFixture == 1) registerFixtureReinit(driver);
    ++entries;
    modelDriver = driver;
    for (i = 0; i < path->Length / 2 && i < sizeof(entryPath) - 1; ++i) entryPath[i] = (char)path->Buffer[i];
    entryPath[i] = 0;
    driver->DriverExtension->AddDevice = modelAddDevice;
    driver->MajorFunction[IRP_MJ_PNP] = modelPnp;
    driver->MajorFunction[IRP_MJ_POWER] = modelPower;
    driver->MajorFunction[IRP_MJ_SHUTDOWN] = modelShutdown;
    return STATUS_SUCCESS;
}

/* The I/O manager's exports, as the loader links them. */
PVOID WkLoaderLookupTest(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkIoExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    for (e = WkSchedExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    for (e = WkPnpExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}

/* ------------------------------------------------------------------ cases */

static void drain(void)
{
    int i;
    for (i = 0; i < 40; ++i) {
        WkSchedPass();
        WkPnpSubmitNative();
        deliverAppy();
    }
}

static PDEVICE_OBJECT pdoName(const char *text, PDEVICE_OBJECT *resolved)
{
    WCHAR buffer[64];
    UNICODE_STRING s;
    size_t i;
    for (i = 0; text[i]; ++i) buffer[i] = (WCHAR)text[i];
    buffer[i] = 0;
    s.Buffer = buffer;
    s.Length = (USHORT)(i * 2);
    s.MaximumLength = (USHORT)(i * 2 + 2);
    *resolved = WkNameResolve(&s);
    return *resolved;
}

static WK_DEVNODE childOf(WK_DEVNODE parent)
{
    int i;
    for (i = devnodeCount - 1; i >= 0; --i)
        if (devnodes[i].Parent == parent && !devnodes[i].Removed) return (WK_DEVNODE)(i + 1);
    return 0;
}

static WK_CONFIGRET dpcResult;
static WK_DEVNODE dpcDevnode;
static VOID dpcCallsConfigmg(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    dpcResult = config_(dpcDevnode, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP);
}

/* A controller started with its child (and, with grow, a grandchild);
 * the FDOs in order root, child, grandchild. */
static int controllers = 6;
static void startController(WK_DEVNODE *root, PDEVICE_OBJECT fdo[3], int grow)
{
    char id[80];
    WK_DEVNODE child, grandchild;
    int first = fdoCount;
    snprintf(id, sizeof(id), "PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_%02X&FUNC_00", ++controllers);
    *root = newDevnode(id, 0);
    CHECK(WkPnpNewDevnode(*root, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(*root, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    child = childOf(*root);
    growNextChild = grow;
    CHECK(child && WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(child, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    if (grow) {
        grandchild = childOf(child);
        CHECK(grandchild && WkPnpNewDevnode(grandchild, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        CHECK(config_(grandchild, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
        drain();
    }
    CHECK(fdoCount == first + 2 + (grow ? 1 : 0));
    fdo[0] = fdos[first];
    fdo[1] = fdos[first + 1];
    fdo[2] = grow ? fdos[first + 2] : NULL;
}

static void deviceStateInvalidation(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child;
    PDEVICE_OBJECT f[3], pdo;
    KIRQL oldIrql;
    long before;
    int failuresBefore, nullsBefore, enumsBefore;
    PNP_DEVICE_STATE previous;
    cmServiceCount = 0x7C;
    startController(&root, f, 0);
    child = childOf(root);
    pdo = ext(f[1])->Lower;
    WkObjectReference(pdo);
    stateTarget = f[1];
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_FAILED | PNP_DEVICE_DONT_DISPLAY_IN_UI |
        PNP_DEVICE_NOT_DISABLEABLE | PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED;
    before = blocksOut;
    enumsBefore = reenumerations;
    oldIrql = WvKfRaiseIrql(DISPATCH_LEVEL);
    failuresBefore = poolFails;
    poolFailAt = -1;
    invalidate(pdo);
    invalidate(pdo);
    poolFailAt = 0;
    CHECK(poolFails == failuresBefore);
    CHECK(stateQueries == 0 && requirementsQueries == 0);
    WvKfLowerIrql(oldIrql);
    drain();
    CHECK(stateQueries == 1 && requirementsQueries == 1);
    CHECK(problemCalls == 1 && dn(child)->Problem == WK_CM_PROB_FAILED_START);
    CHECK(reenumerations == enumsBefore + 1);
    CHECK(WkPnpTestDeviceState(pdo) == stateFlags && blocksOut == before);

    nullsBefore = nullFrees;
    emptyRequirements = TRUE;
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 2 && requirementsQueries == 2);
    CHECK(nullFrees == nullsBefore);
    emptyRequirements = FALSE;

    previous = stateFlags;
    stateStatus = STATUS_NOT_SUPPORTED;
    stateFlags = 0;
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 3 && requirementsQueries == 2 && WkPnpTestDeviceState(pdo) == previous);
    stateStatus = STATUS_SUCCESS;
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 4 && requirementsQueries == 2 && WkPnpTestDeviceState(pdo) == 0);

    /* The parent queues a state query while reporting that its child left. */
    ext(f[0])->InvalidateChild = 1;
    WkPnpInvalidateRelations(ext(f[0])->Lower, BusRelations);
    drain();
    CHECK(dn(child)->Removed && stateQueries == 4);
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 4 && requirementsQueries == 2);
    stateTarget = NULL;
    WkObjectDereference(pdo);
}

static void watchdog(int signal_) { (void)signal_; printf("FAIL: the test hung\n"); _exit(1); }

/* ------------------------------ interfaces and notification (record 0005) */

typedef NTSTATUS (*REGISTER_INTERFACE)(PDEVICE_OBJECT, const GUID *, PUNICODE_STRING, PUNICODE_STRING);
typedef NTSTATUS (*SET_INTERFACE)(PUNICODE_STRING, BOOLEAN);
typedef NTSTATUS (*GET_INTERFACES)(const GUID *, PDEVICE_OBJECT, ULONG, PWSTR *);
typedef NTSTATUS (*GET_ALIAS)(PUNICODE_STRING, const GUID *, PUNICODE_STRING);
typedef NTSTATUS (*OPEN_INTERFACE_KEY)(PUNICODE_STRING, ACCESS_MASK, PHANDLE);
typedef NTSTATUS (*REGISTER_NOTIFY)(ULONG, ULONG, PVOID, PDRIVER_OBJECT, PVOID, PVOID, PVOID *);
typedef NTSTATUS (*UNREGISTER_NOTIFY)(PVOID);

typedef struct { USHORT Version, Size; GUID Event; GUID Class; PUNICODE_STRING Link; } IFACE_CHANGE;
typedef struct { USHORT Version, Size; GUID Event; PFILE_OBJECT File; LONG NameOffset; UCHAR Data[4]; } TARGET_CHANGE;

typedef struct {
    int Arrivals, Removals, Queries, Cancels, Completes, Customs;
    NTSTATUS Answer;                   /* to a query */
    PVOID Entry;
    int UnregisterSelf;
    PFILE_OBJECT File;
    WCHAR Last[128];
} SEEN;

static NTSTATUS NTAPI seenCall(PVOID structure, PVOID context)
{
    IFACE_CHANGE *c = structure;
    SEEN *s = context;
    CHECK(c->Version == 1 && WkIrql == PASSIVE_LEVEL);
    switch (c->Event.Data1) {
    case 0xcb3a4004: ++s->Arrivals; break;
    case 0xcb3a4005: ++s->Removals; break;
    case 0xcb3a4006: ++s->Queries; s->File = ((TARGET_CHANGE *)structure)->File; return s->Answer;
    case 0xcb3a4007: ++s->Cancels; return 0;
    case 0xcb3a4008: ++s->Completes; return 0;
    default: ++s->Customs; s->File = ((TARGET_CHANGE *)structure)->File; return 0;
    }
    CHECK(c->Size == sizeof(*c));
    memcpy(s->Last, c->Link->Buffer, c->Link->Length < sizeof(s->Last) - 2 ? c->Link->Length + 2u : sizeof(s->Last));
    if (s->UnregisterSelf) CHECK(((UNREGISTER_NOTIFY)WkLoaderLookupTest("IoUnregisterPlugPlayNotification"))(s->Entry) == STATUS_SUCCESS);
    return 0;
}

static void deviceStateRemovalNoMemory(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child;
    PDEVICE_OBJECT f[3], pdo;
    ULONG queriesBefore;

    busyAtRemove = -2;
    startController(&root, f, 0);
    child = childOf(root);
    ext(f[0])->ChildPresent = 0;
    stateTarget = f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    /* The query is answered, then no IRP can be had: the stack is kept. */
    starveAfterStateQuery = 1;
    queriesBefore = stateQueries;
    invalidate(pdo);
    drain();
    poolFailAt = 0;
    starveAfterStateQuery = 0;
    CHECK(stateQueries > queriesBefore);
    CHECK(ext(stateTarget)->Counts[IRP_MN_SURPRISE_REMOVAL] == 0 &&
        ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    CHECK(!dn(child)->Removed);
    /* Memory again: each IRP is delivered once. */
    clockMs += 60;
    drain();
    clockMs += 60;
    drain();
    CHECK(ext(stateTarget)->Counts[IRP_MN_SURPRISE_REMOVAL] == 1 &&
        ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(dn(child)->Removed);
    CHECK(!dn(root)->Removed);
    CHECK(busyAtRemove > 0);          /* the retry holds its root busy, as a served request does */
    WkObjectDereference(pdo);
    WkObjectDereference(stateTarget);
}

/* A removal that waits for memory is joined by another for the same stack
 * (the bus no longer lists it) while one allocation fails: each IRP still
 * reaches the stack once, whichever allocation that was. */
static int competeN;

static void deviceStateCompeting(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child;
    PDEVICE_OBJECT f[3], pdo;

    startController(&root, f, 0);
    child = childOf(root);
    ext(f[0])->ChildPresent = 0;
    stateTarget = f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    starveAfterStateQuery = 1;
    invalidate(pdo);
    drain();
    starveAfterStateQuery = 0;
    poolFailAt = 0;
    CHECK(ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    poolFailAt = competeN;
    WkPnpInvalidateRelations(ext(f[0])->Lower, BusRelations);
    drain();
    poolFailAt = 0;
    clockMs += 60;
    drain();
    clockMs += 60;
    drain();
    clockMs += 60;
    drain();
    CHECK(ext(stateTarget)->Counts[IRP_MN_SURPRISE_REMOVAL] == 1 &&
        ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(dn(child)->Removed);
    CHECK(WkPnpTestHeldIrps() == 0);
    WkObjectDereference(pdo);
    WkObjectDereference(stateTarget);
}

/* Shutdown gives back what a waiting removal had reserved. */
static void deviceStateShutdownRelease(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root;
    PDEVICE_OBJECT f[3], pdo;

    startController(&root, f, 0);
    ext(f[0])->ChildPresent = 0;
    stateTarget = f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    starveAfterStateQuery = 3;     /* the first IRP of the reservation is had, the rest fail */
    invalidate(pdo);
    drain();
    starveAfterStateQuery = 0;
    poolFailAt = 0;
    CHECK(WkPnpTestHeldIrps() > 0);
    WkPnpShutdown();
    clockMs += 60;
    drain();
    CHECK(WkPnpTestHeldIrps() == 0);
    CHECK(ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    WkObjectDereference(pdo);
    WkObjectDereference(stateTarget);
}

/* A removal that waits for memory, then an orderly CONFIG_REMOVE of the
 * stack (same) or of its parent (!same), after CONFIG_PREREMOVE or not,
 * while allocation raceN fails (raceFrom: and every one after it). The
 * stack is told SURPRISE_REMOVAL once, before its one REMOVE_DEVICE; a
 * CONFIG_REMOVE that succeeds has removed its stack on return, and one
 * that cannot take the memory for its IRPs is vetoed. */
static int raceN, raceFrom, raceSame, racePreremove, raceMustOvertake;

static void removalRace(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child, target;
    PDEVICE_OBJECT f[3], pdo, targetFdo;
    WK_CONFIGRET result;
    int removesAtReturn, i;

    startController(&root, f, 0);
    child = childOf(root);
    ext(f[0])->ChildPresent = 0;
    if (racePreremove) CHECK(config_(root, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS);
    stateTarget = f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(f[0]);
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    stateSeq[0] = 0;
    starveAfterStateQuery = 1;
    invalidate(pdo);
    drain();
    starveAfterStateQuery = 0;
    poolFailAt = 0;
    CHECK(stateSeq[0] == 0);
    target = raceSame ? child : root;
    targetFdo = raceSame ? f[1] : f[0];
    if (raceFrom) poolFailFrom = raceN;
    else poolFailAt = raceN;
    result = config_(target, WK_CONFIG_REMOVE, 0);
    removesAtReturn = ext(targetFdo)->Counts[IRP_MN_REMOVE_DEVICE];
    poolFailAt = poolFailFrom = 0;
    CHECK(result == WK_CR_SUCCESS || result == WK_CR_REMOVE_VETOED);
    if (result == WK_CR_SUCCESS) CHECK(removesAtReturn == 1);
    else CHECK(removesAtReturn == 0 && WkPnpTestHeldIrps() <= 1);   /* only the waiting stack's own */
    for (i = 0; i < 4; ++i) {
        clockMs += 60;
        drain();
    }
    CHECK(!strcmp(stateSeq, "sr"));
    CHECK(ext(stateTarget)->Counts[IRP_MN_SURPRISE_REMOVAL] == 1 &&
        ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(ext(f[0])->Counts[IRP_MN_SURPRISE_REMOVAL] == 0);
    if (!raceSame && result == WK_CR_REMOVE_VETOED) CHECK(ext(f[0])->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    CHECK(WkPnpTestHeldIrps() == 0);
    stateTarget = NULL;
    WkObjectDereference(pdo);
    WkObjectDereference(f[1]);
    WkObjectDereference(f[0]);
}

/* The bus stops listing a stack below which one of two child stacks waits
 * to be removed, and the shutdown begins at the first SURPRISE_REMOVAL
 * of that removal: what it reserved for the parent and for the sibling
 * not reached is given back. raceN: the one allocation that fails, so
 * that the waiting removal's own retry gives way to the bus's. */
static void removalShutdownInChild(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child, started, twin = 0;
    PDEVICE_OBJECT f[3], pdo;
    int i, overtaken, relationsBefore;

    startController(&root, f, 2);
    child = childOf(root);
    started = childOf(child);
    for (i = 0; i < devnodeCount; ++i)
        if (devnodes[i].Parent == child && (WK_DEVNODE)(i + 1) != started && !devnodes[i].Removed) twin = (WK_DEVNODE)(i + 1);
    CHECK(twin && WkPnpNewDevnode(twin, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(twin, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(fdos[fdoCount - 1] != f[2]);
    stateTarget = f[2];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(f[1]);
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    stateSeq[0] = 0;
    starveAfterStateQuery = 1;
    invalidate(pdo);
    drain();
    starveAfterStateQuery = 0;
    poolFailAt = 0;
    CHECK(stateSeq[0] == 0 && WkPnpTestHeldIrps() == 0);
    ext(f[0])->ChildPresent = 0;
    surpriseWatch = f[0];
    surpriseRelations = 0;
    relationsBefore = ext(f[0])->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    shutdownOnSurprise = 1;
    poolFailAt = raceN;
    WkPnpInvalidateRelations(ext(f[0])->Lower, BusRelations);
    drain();
    poolFailAt = 0;
    shutdownOnSurprise = 0;
    /* The bus's removal reached the child stacks before their own retry. */
    overtaken = surpriseRelations > relationsBefore && ext(f[1])->Counts[IRP_MN_REMOVE_DEVICE] == 0;
    surpriseWatch = NULL;
    CHECK(WkPnpTestHeldIrps() == 0);       /* before the shutdown's own pass */
    autoTick = 1;
    WkPnpShutdown();
    autoTick = 0;
    clockMs += 60;
    drain();
    CHECK(WkPnpTestHeldIrps() == 0);
    if (getenv("PNPLIFE_RACE")) printf("shutdown race %d: overtaken %d\n", raceN, overtaken);
    if (raceMustOvertake) CHECK(overtaken);
    stateTarget = NULL;
    WkObjectDereference(pdo);
    WkObjectDereference(f[2]);
    WkObjectDereference(f[1]);
}

/* A stopped stack's removal waits for memory and CONFIGMG starts it
 * again while allocation raceN fails: a restart, which would fail, is not
 * let in, and the stack is told SURPRISE_REMOVAL once before its one
 * REMOVE_DEVICE. */
static void removalRestart(void)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child;
    PDEVICE_OBJECT f[3], pdo;
    int i, starts;

    startController(&root, f, 0);
    child = childOf(root);
    ext(f[0])->ChildPresent = 0;
    CHECK(config_(child, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    stateTarget = f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = PNP_DEVICE_REMOVED;
    stateSeq[0] = 0;
    starveAfterStateQuery = 1;
    invalidate(pdo);
    drain();
    starveAfterStateQuery = 0;
    poolFailAt = 0;
    CHECK(stateSeq[0] == 0);
    failNextStart = 1;
    starts = ext(stateTarget)->Counts[IRP_MN_START_DEVICE];
    poolFailAt = raceN;
    config_(child, WK_CONFIG_START, 0);
    poolFailAt = 0;
    for (i = 0; i < 4; ++i) {
        clockMs += 60;
        drain();
    }
    failNextStart = 0;
    CHECK(ext(stateTarget)->Counts[IRP_MN_START_DEVICE] == starts);   /* the restart was not let in */
    CHECK(!strcmp(stateSeq, "sr"));
    CHECK(WkPnpTestHeldIrps() == 0);
    stateTarget = NULL;
    WkObjectDereference(pdo);
    WkObjectDereference(f[1]);
}

/* CONFIGMG removed a subtree through the gateway and its top stack's
 * removal is still owed: a stopped stack below it is not started again,
 * and is removed with it once the owed removal is served. */
static void ownedAncestorRestart(void)
{
    WK_DEVNODE root, child, grandchild;
    PDEVICE_OBJECT f[3];
    int starts, i;

    startController(&root, f, 1);
    child = childOf(root);
    grandchild = childOf(child);
    CHECK(config_(grandchild, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    CHECK(config_(child, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    WkObjectReference(f[2]);
    starts = ext(f[2])->Counts[IRP_MN_START_DEVICE];
    WkPnpTestOweRemoval(ext(f[1])->Lower, FALSE);
    config_(grandchild, WK_CONFIG_START, 0);
    clockMs += 60;
    drain();
    CHECK(ext(f[2])->Counts[IRP_MN_START_DEVICE] == starts);
    WkPnpTestOweRemoval(ext(f[1])->Lower, TRUE);
    for (i = 0; i < 3; ++i) {
        clockMs += 60;
        drain();
    }
    CHECK(ext(f[2])->Counts[IRP_MN_START_DEVICE] == starts);
    CHECK(ext(f[2])->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    WkObjectDereference(f[2]);
}

#define COMPETING(n) static void deviceStateCompeting##n(void) { competeN = n; deviceStateCompeting(); }
COMPETING(1)
COMPETING(2)
COMPETING(3)
COMPETING(4)
COMPETING(5)
COMPETING(6)
COMPETING(7)
COMPETING(8)
COMPETING(9)
COMPETING(10)
COMPETING(11)
COMPETING(12)
COMPETING(13)
COMPETING(14)
COMPETING(15)
COMPETING(16)
COMPETING(17)
COMPETING(18)
COMPETING(19)
COMPETING(20)
COMPETING(21)
COMPETING(22)
COMPETING(23)
COMPETING(24)

static void deviceStateRemoval(PNP_DEVICE_STATE flags, BOOLEAN rootTarget)
{
    INVALIDATE_STATE invalidate = (INVALIDATE_STATE)WkLoaderLookupTest("IoInvalidateDeviceState");
    WK_DEVNODE root, child;
    PDEVICE_OBJECT f[3], pdo;
    int removeBefore = removalCallsInAppy;

    startController(&root, f, 0);
    child = childOf(root);
    if (!rootTarget) ext(f[0])->ChildPresent = 0;
    stateTarget = rootTarget ? f[0] : f[1];
    pdo = ext(stateTarget)->Lower;
    WkObjectReference(stateTarget);
    WkObjectReference(pdo);
    stateStatus = STATUS_SUCCESS;
    stateFlags = flags | PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED;
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 1 && requirementsQueries == 0);
    CHECK(ext(stateTarget)->Counts[IRP_MN_SURPRISE_REMOVAL] == 1 &&
        ext(stateTarget)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(removalCallsInAppy > removeBefore && dn(child)->Removed);
    CHECK(!dn(root)->Removed);
    invalidate(pdo);
    drain();
    CHECK(stateQueries == 1);
    WkObjectDereference(pdo);
    WkObjectDereference(stateTarget);
}

static void deviceStateRemoved(void) { deviceStateRemoval(PNP_DEVICE_REMOVED, FALSE); }
static void deviceStateDisabled(void) { deviceStateRemoval(PNP_DEVICE_DISABLED, FALSE); }
static void deviceStateRootDisabled(void) { deviceStateRemoval(PNP_DEVICE_DISABLED, TRUE); }

static int sameString(const UNICODE_STRING *a, const UNICODE_STRING *b)
{
    return a->Length == b->Length && !memcmp(a->Buffer, b->Buffer, a->Length);
}

/* The gateway's calls (design record 0029, sections 3.2, 3.5 and 3.6): the
 * interfaces as programs get them, an interface found by its own entry, the
 * nodes stage 2 hosts, and a removal through CONFIGMG's query and removal. */
static void gatewayCalls(void)
{
    static const GUID three = { 0x33333333, 0x2222, 0x3333, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    REGISTER_INTERFACE registerInterface = (REGISTER_INTERFACE)WkLoaderLookupTest("IoRegisterDeviceInterface");
    SET_INTERFACE set = (SET_INTERFACE)WkLoaderLookupTest("IoSetDeviceInterfaceState");
    static WCHAR refText[] = u"pin";
    UNICODE_STRING ref = { 6, 8, refText }, l1, l2;
    WK_DEVNODE root, child, foreign;
    PDEVICE_OBJECT f[3], pdo, found = NULL;
    PCSTR reference = NULL;
    char list[512], name[160], rootId[200], childId[200];
    WK_GATE_NODE nodes[16];
    ULONG needed = 0, n, i, configRet = 99, removedBefore;
    int sawRoot = 0, sawChild = 0;
    startController(&root, f, 0);
    child = childOf(root);
    pdo = ext(f[0])->Lower;
    strcpy(rootId, dn(root)->Id);
    strcpy(childId, dn(child)->Id);
    CHECK(registerInterface(pdo, &three, NULL, &l1) == STATUS_SUCCESS);
    CHECK(registerInterface(pdo, &three, &ref, &l2) == STATUS_SUCCESS);
    CHECK(set(&l2, TRUE) == STATUS_SUCCESS);
    drain();
    /* Interfaces: the enabled one, without \??\, in ANSI, the list ended by
     * a second NUL; too short a buffer gets the length and nothing else. */
    memset(list, '.', sizeof(list));
    CHECK(WkPnpGateInterfaces(&three, 0, list, 4, &needed) == STATUS_SUCCESS && needed == (ULONG)(l2.Length / 2 - 4 + 2) &&
          list[0] == '.');
    CHECK(WkPnpGateInterfaces(&three, 0, list, sizeof(list), &needed) == STATUS_SUCCESS);
    for (i = 0; i + 4 < l2.Length / 2u; ++i) name[i] = (char)l2.Buffer[i + 4];
    name[i] = 0;
    CHECK(!strcmp(list, name) && !list[strlen(name) + 1] && !strncmp(name, "PCI#VEN_1234&DEV_0001#BUS_00&DEV_", sizeof("PCI#VEN_1234&DEV_0001#BUS_00&DEV_") - 1) &&
          strstr(name, "#{33333333-2222-3333-0102-030405060708}\\pin") &&
          !strcmp(name + strlen(name) - 4, "\\pin"));
    CHECK(WkPnpGateInterfaces(&three, WK_GATE_INCLUDE_NONACTIVE, list, sizeof(list), &needed) == STATUS_SUCCESS &&
          needed == (ULONG)((l1.Length / 2 - 4 + 1) + (l2.Length / 2 - 4 + 1) + 1));
    /* Resolved by its entry, without case; the disabled one not. */
    for (i = 0; name[i]; ++i) if (name[i] >= 'A' && name[i] <= 'Z') name[i] = (char)(name[i] + 32);
    CHECK(WkPnpGateResolve(name, NULL, &found, &reference) == STATUS_SUCCESS && found == pdo && !strcmp(reference, "pin"));
    if (found) WkObjectDereference(found);
    for (i = 0; i + 4 < l1.Length / 2u; ++i) name[i] = (char)l1.Buffer[i + 4];
    name[i] = 0;
    CHECK(WkPnpGateResolve(name, NULL, &found, &reference) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkPnpGateResolve("WDMIF#nothing", NULL, &found, &reference) == STATUS_OBJECT_NAME_NOT_FOUND);
    /* The nodes: the controller with its id, the child with its parent's. */
    n = WkPnpGateNodes(NULL, 0);
    CHECK(n >= 2 && n <= 16 && WkPnpGateNodes(nodes, 16) == n);
    for (i = 0; i < n && i < 16; ++i) {
        if (!strcmp(nodes[i].DeviceId, rootId)) sawRoot = nodes[i].State == WK_GATE_NODE_STARTED && !nodes[i].ParentId[0];
        if (!strcmp(nodes[i].DeviceId, childId)) sawChild = nodes[i].State == WK_GATE_NODE_STARTED && !strcmp(nodes[i].ParentId, rootId);
    }
    CHECK(sawRoot && sawChild);
    /* The capability word (design record 0034, section 3.3): the child's
     * answer, removable and safe to pull, its D1 carrying no bit; the
     * controller's, the host's own PCI PDO, a silent install. The bits are
     * the header's contract with programs. */
    CHECK(WK_GATE_NODE_REMOVABLE == 1 && WK_GATE_NODE_CAPS == 2 && WK_GATE_NODE_DEVCAP_SHIFT == 8 &&
          WK_GATE_NODE_DEVCAP_MASK == 0x3ff && WK_GATE_NODE_DEVCAP(0xfffffffeUL) == 0x3ff);
    for (i = 0; i < n && i < 16; ++i) {
        if (!strcmp(nodes[i].DeviceId, rootId))
            CHECK(nodes[i].Flags == (WK_GATE_NODE_CAPS | (WK_DEVCAP_SILENTINSTALL << WK_GATE_NODE_DEVCAP_SHIFT)) &&
                  WK_GATE_NODE_DEVCAP(nodes[i].Flags) == 0x20);
        if (!strcmp(nodes[i].DeviceId, childId))
            CHECK(nodes[i].Flags == (WK_GATE_NODE_REMOVABLE | WK_GATE_NODE_CAPS | (0x84UL << WK_GATE_NODE_DEVCAP_SHIFT)) &&
                  WK_GATE_NODE_DEVCAP(nodes[i].Flags) == (WK_DEVCAP_REMOVABLE | WK_DEVCAP_SURPRISEREMOVALOK));
    }
    /* No removal of an unknown or foreign devnode. */
    foreign = newDevnode("ROOT\\FOREIGN\\0000", 0);
    CHECK(WkPnpGateRemove("ROOT\\FOREIGN\\0000", &configRet) == STATUS_OBJECT_NAME_NOT_FOUND && !dn(foreign)->Removed);
    CHECK(WkPnpGateRemove("NOSUCH\\ID", &configRet) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkPnpGateRemove("", &configRet) == STATUS_OBJECT_NAME_NOT_FOUND);
    /* A veto: the query refused by the stack, nothing removed. */
    queryRemoves = 0;
    ext(f[0])->VetoRemove = 1;
    CHECK(WkPnpGateRemove(rootId, &configRet) == STATUS_SUCCESS && configRet == WK_CR_REMOVE_VETOED);
    ext(f[0])->VetoRemove = 0;
    drain();
    CHECK(queryRemoves == 1 && !dn(root)->Removed && WkPnpGateNodes(NULL, 0) == n);
    /* The removal: the query, then the removal, the controller and its
     * child gone from the nodes, the interface's name with them. */
    removedBefore = (ULONG)subtreesRemoved;
    CHECK(WkPnpGateRemove(rootId, &configRet) == STATUS_SUCCESS && configRet == WK_CR_SUCCESS);
    drain();
    CHECK(queryRemoves == 2 && (ULONG)subtreesRemoved > removedBefore && dn(root)->Removed && dn(child)->Removed);
    CHECK(WkPnpGateNodes(NULL, 0) == n - 2);
    CHECK(WkPnpGateRemove(rootId, &configRet) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(WkPnpGateInterfaces(&three, 0, list, sizeof(list), &needed) == STATUS_SUCCESS && needed == 1 && !list[0]);
    WkPoolFree(l1.Buffer);
    WkPoolFree(l2.Buffer);
    /* A child whose stack refuses the capabilities query: no word, and the
     * capabilities zeroed before the query leave it not removable. */
    childCapsFail = 1;
    startController(&root, f, 0);
    childCapsFail = 0;
    child = childOf(root);
    strcpy(childId, dn(child)->Id);
    strcpy(rootId, dn(root)->Id);
    n = WkPnpGateNodes(nodes, 16);
    sawRoot = sawChild = 0;
    for (i = 0; i < n && i < 16; ++i) {
        if (!strcmp(nodes[i].DeviceId, childId)) sawChild = nodes[i].Flags == 0;
        if (!strcmp(nodes[i].DeviceId, rootId)) sawRoot = (nodes[i].Flags & WK_GATE_NODE_CAPS) != 0;
    }
    CHECK(sawRoot && sawChild);
}

/* A child no driver was installed for (a device Windows found no driver
 * for: a devnode with no handler of stage 2's), removed through the
 * gateway: CONFIGMG removes its devnode without CONFIG_REMOVE, and the
 * node goes with it, its PDO sent REMOVE_DEVICE, its devnode not removed
 * again, gone from the nodes (record 0029, section 3.6). With failFirst
 * every allocation is refused through the gateway's call: the node's own
 * removal is owed, the node already gone from the nodes, and its PDO
 * removed once the PnP thread serves what is owed, memory back. */
static void gatewayDriverless(int failFirst)
{
    WK_DEVNODE root, child;
    PDEVICE_OBJECT childPdo;
    WK_GATE_NODE nodes[16];
    char childId[200];
    ULONG n, i, configRet = 99;
    int removedBefore, listed = 0, rootListed = 0;
    int first = fdoCount;
    char id[80];
    snprintf(id, sizeof(id), "PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_%02X&FUNC_00", ++controllers);
    root = newDevnode(id, 0);
    CHECK(WkPnpNewDevnode(root, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(root, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    child = childOf(root);
    CHECK(child && !dn(child)->Handler && fdoCount == first + 1);
    if (!child || fdoCount != first + 1) return;
    childPdo = ext(fdos[first])->Child;
    strcpy(childId, dn(child)->Id);
    n = WkPnpGateNodes(nodes, 16);
    for (i = 0; i < n && i < 16; ++i)
        if (!strcmp(nodes[i].DeviceId, childId)) listed = nodes[i].State == WK_GATE_NODE_NOT_STARTED;
    CHECK(listed);
    /* No appy time given: nothing removed, CONFIGMG's answer returned. */
    removedBefore = subtreesRemoved;
    appyRefuse = 1;
    CHECK(WkPnpGateRemove(childId, &configRet) == STATUS_SUCCESS && configRet == WK_CR_FAILURE);
    appyRefuse = 0;
    CHECK(!dn(child)->Removed && subtreesRemoved == removedBefore && semaphoresOut == 0 && WkPnpGateNodes(NULL, 0) == n);
    /* The two calls made at appy time, the caller waiting meanwhile. */
    appyScheduled = appyServed = 0;
    poolFails = 0;
    if (failFirst) {
        poolFailAt = -1;
        autoTick = 1;                  /* the call's 10 s of passes can pass */
    }
    CHECK(WkPnpGateRemove(childId, &configRet) == STATUS_SUCCESS && configRet == WK_CR_SUCCESS);
    autoTick = 0;
    if (!failFirst) CHECK(ext(childPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);   /* served within the call */
    if (failFirst) {
        /* Still no memory when the PnP thread first looks: kept owed. */
        drain();
        poolFailAt = 0;
        CHECK(poolFails >= 2 && ext(childPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 0 && WkPnpGateNodes(NULL, 0) == n - 1);
        autoTick = 1;                  /* its 20 ms pass */
    } else CHECK(poolFails == 0);
    drain();
    autoTick = 0;
    CHECK(appyScheduled == 1 && appyServed == 1 && semaphoresOut == 0 && !appyCount);
    CHECK(dn(child)->Removed && !dn(root)->Removed && subtreesRemoved == removedBefore + 1);
    CHECK(childPdo && ext(childPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(WkPnpGateNodes(NULL, 0) == n - 1);
    n = WkPnpGateNodes(nodes, 16);
    listed = 0;
    for (i = 0; i < n && i < 16; ++i) {
        if (!strcmp(nodes[i].DeviceId, childId)) listed = 1;
        if (!strcmp(nodes[i].DeviceId, id)) rootListed = nodes[i].State == WK_GATE_NODE_STARTED;
    }
    CHECK(!listed && rootListed);
    CHECK(WkPnpGateRemove(childId, &configRet) == STATUS_OBJECT_NAME_NOT_FOUND);
    /* No query or removal of the gateway's was made outside appy time, in
     * this case or the earlier ones (Windows 95 retail's fault). */
    CHECK(removalCallsInAppy >= 2 && removalCallsOutside == 0);
}

static int asyncDone;
static VOID NTAPI asyncCallback(PVOID context) { ++*(int *)context; }

static void interfacesAndNotification(void)
{
    static const GUID one = { 0x11111111, 0x2222, 0x3333, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    static const GUID two = { 0x99999999, 0x2222, 0x3333, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    REGISTER_INTERFACE registerInterface = (REGISTER_INTERFACE)WkLoaderLookupTest("IoRegisterDeviceInterface");
    SET_INTERFACE set = (SET_INTERFACE)WkLoaderLookupTest("IoSetDeviceInterfaceState");
    GET_INTERFACES get = (GET_INTERFACES)WkLoaderLookupTest("IoGetDeviceInterfaces");
    GET_ALIAS alias = (GET_ALIAS)WkLoaderLookupTest("IoGetDeviceInterfaceAlias");
    OPEN_INTERFACE_KEY openKey = (OPEN_INTERFACE_KEY)WkLoaderLookupTest("IoOpenDeviceInterfaceRegistryKey");
    REGISTER_NOTIFY add = (REGISTER_NOTIFY)WkLoaderLookupTest("IoRegisterPlugPlayNotification");
    UNREGISTER_NOTIFY drop = (UNREGISTER_NOTIFY)WkLoaderLookupTest("IoUnregisterPlugPlayNotification");
    NTSTATUS (*report)(PDEVICE_OBJECT, PVOID) = (NTSTATUS (*)(PDEVICE_OBJECT, PVOID))WkLoaderLookupTest("IoReportTargetDeviceChange");
    static WCHAR subText[] = u"sub", upperText[] = u"SUB", badText[] = { 0x263a, 0 };
    static WCHAR slashText[] = u"s/b", backslashText[] = u"s\\b";
    WCHAR longText[261];
    UNICODE_STRING tooLong = { sizeof(longText), sizeof(longText), longText };
    static const char expected[] = "System\\CurrentControlSet\\Services\\WinWdm\\Interfaces\\"
        "{11111111-2222-3333-0102-030405060708}\\PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_";
    UNICODE_STRING sub = { 6, 8, subText }, bad = { 2, 4, badText }, l1, l1b, l2, l3, a;
    UNICODE_STRING upper = { 6, 8, upperText }, slash = { 6, 8, slashText }, backslash = { 6, 8, backslashText };
    WK_DEVNODE root;
    PDEVICE_OBJECT f[3], pdo;
    FILE_OBJECT file;
    TARGET_CHANGE custom;
    SEEN s1, s2, s3, t1, t2;
    PVOID e1, e2, e3, et1, et2;
    PWSTR list = NULL;
    HANDLE key;
    long before;
    ULONG n;
    memset(&s1, 0, sizeof(s1)); memset(&s2, 0, sizeof(s2)); memset(&s3, 0, sizeof(s3));
    memset(&t1, 0, sizeof(t1)); memset(&t2, 0, sizeof(t2));
    startController(&root, f, 0);
    pdo = ext(f[0])->Lower;
    /* Registered twice it is one interface; a reference string makes another. */
    CHECK(registerInterface(pdo, &one, NULL, &l1) == STATUS_SUCCESS && registerInterface(pdo, &one, NULL, &l1b) == STATUS_OBJECT_NAME_EXISTS && sameString(&l1, &l1b));
    CHECK(registerInterface(pdo, &two, NULL, &l2) == STATUS_SUCCESS && !sameString(&l1, &l2));
    CHECK(registerInterface(pdo, &one, &sub, &l3) == STATUS_SUCCESS && !sameString(&l1, &l3) && !memcmp(l3.Buffer + l3.Length / 2 - 4, u"\\sub", 8));
    CHECK(registerInterface(pdo, &one, &upper, &a) == STATUS_OBJECT_NAME_EXISTS && sameString(&a, &l3));
    WkPoolFree(a.Buffer);
    CHECK(registerInterface(pdo, &one, &slash, &a) == STATUS_INVALID_DEVICE_REQUEST && !a.Buffer);
    WkPoolFree(a.Buffer);
    CHECK(registerInterface(pdo, &one, &backslash, &a) == STATUS_INVALID_DEVICE_REQUEST && !a.Buffer);
    WkPoolFree(a.Buffer);
    memset(longText, 0, sizeof(longText));
    longText[0] = '\\';
    CHECK(registerInterface(pdo, &one, &tooLong, &a) == STATUS_INVALID_PARAMETER);
    CHECK(registerInterface(pdo, &one, &bad, &a) == STATUS_INVALID_PARAMETER);
    CHECK(registerInterface((PDEVICE_OBJECT)imageBytes, &one, NULL, &a) == STATUS_INVALID_DEVICE_REQUEST);
    /* Aliases: the same device and reference string. */
    CHECK(alias(&l1, &two, &a) == STATUS_SUCCESS && sameString(&a, &l2));
    WkPoolFree(a.Buffer);
    CHECK(alias(&l3, &two, &a) == STATUS_OBJECT_NAME_NOT_FOUND);
    /* The key is named by the device, the class and the reference. */
    keyPath[0] = 0;
    CHECK(openKey(&l3, KEY_READ, &key) == STATUS_SUCCESS && keyAccessSeen == KEY_READ &&
        !strncmp(keyPath, expected, sizeof(expected) - 1) && strstr(keyPath, "\\rsub\\r\\Device Parameters"));
    CHECK(openKey(&sub, 0, &key) == STATUS_OBJECT_NAME_NOT_FOUND);
    {
        static const ULONG badTypes[] = { 0, PLUGPLAY_REGKEY_CURRENT_HWPROFILE,
            PLUGPLAY_REGKEY_DEVICE | PLUGPLAY_REGKEY_DRIVER,
            PLUGPLAY_REGKEY_DEVICE | PLUGPLAY_REGKEY_DRIVER | PLUGPLAY_REGKEY_CURRENT_HWPROFILE,
            0x80, 0x80 | PLUGPLAY_REGKEY_DEVICE, 0x80 | PLUGPLAY_REGKEY_DRIVER };
        NTSTATUS (NTAPI *openDeviceKey)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE))
                WkLoaderLookupTest("IoOpenDeviceRegistryKey");
        ULONG i;
        for (i = 0; i < sizeof(badTypes) / sizeof(badTypes[0]); ++i) {
            key = (HANDLE)(ULONG_PTR)1;
            CHECK(openDeviceKey(pdo, badTypes[i], KEY_READ, &key) == STATUS_INVALID_PARAMETER && !key);
        }
        CHECK(openDeviceKey(NULL, PLUGPLAY_REGKEY_DEVICE, KEY_READ, &key) == STATUS_INVALID_PARAMETER && !key);
        CHECK(openDeviceKey(f[0], PLUGPLAY_REGKEY_DEVICE, KEY_READ, &key) == STATUS_INVALID_PARAMETER && !key);
        CHECK(openDeviceKey(pdo, PLUGPLAY_REGKEY_DEVICE, KEY_READ, NULL) == STATUS_INVALID_PARAMETER);
        keyRootSeen = 0;
        CHECK(openDeviceKey(pdo, PLUGPLAY_REGKEY_DEVICE | PLUGPLAY_REGKEY_CURRENT_HWPROFILE,
            KEY_READ, &key) == STATUS_NOT_IMPLEMENTED && keyRootSeen == WK_HKEY_CURRENT_CONFIG);
        keyRootSeen = 0;
        CHECK(openDeviceKey(pdo, PLUGPLAY_REGKEY_DRIVER | PLUGPLAY_REGKEY_CURRENT_HWPROFILE,
            KEY_READ, &key) == STATUS_NOT_IMPLEMENTED && keyRootSeen == WK_HKEY_CURRENT_CONFIG);
    }
    /* Lists: enabled ones, all of them when asked, one device's. */
    CHECK(get(&one, NULL, 0, &list) == STATUS_SUCCESS && list && !list[0]);
    WkPoolFree(list);
    CHECK(get(&one, pdo, 1, &list) == STATUS_SUCCESS && !memcmp(list, l1.Buffer, l1.Length + 2) &&
          !memcmp(list + l1.Length / 2 + 1, l3.Buffer, l3.Length + 2) && !list[l1.Length / 2 + 1 + l3.Length / 2 + 1]);
    WkPoolFree(list);
    CHECK(get(&one, (PDEVICE_OBJECT)imageBytes, 1, &list) == STATUS_INVALID_DEVICE_REQUEST && !list);
    /* Told in the PnP thread, later; existing ones at once, and not again. */
    CHECK(add(2, 0, (PVOID)&one, NULL, (PVOID)seenCall, &s1, &e1) == STATUS_SUCCESS);
    /* Without memory the enabling is refused whole, at each allocation. */
    for (n = 1; n < 20; ++n) {
        long blocks = blocksOut;
        NTSTATUS status;
        poolFailAt = (int)n;
        status = set(&l1, TRUE);
        poolFailAt = 0;
        if (NT_SUCCESS(status)) break;
        CHECK(status == STATUS_INSUFFICIENT_RESOURCES && blocksOut == blocks);
        CHECK(get(&one, NULL, 0, &list) == STATUS_SUCCESS && list && !list[0]);
        WkPoolFree(list);
    }
    CHECK(n > 2 && n < 20);
    CHECK(set(&l1, TRUE) == STATUS_OBJECT_NAME_EXISTS && s1.Arrivals == 0 && set(&l3, TRUE) == STATUS_SUCCESS && set(&l2, TRUE) == STATUS_SUCCESS);
    CHECK(add(2, 1, (PVOID)&one, NULL, (PVOID)seenCall, &s2, &e2) == STATUS_SUCCESS && s2.Arrivals == 2);
    drain();
    CHECK(s1.Arrivals == 2 && s2.Arrivals == 2 && !s1.Removals && !memcmp(s1.Last, l3.Buffer, l3.Length));
    CHECK(get(&one, NULL, 0, &list) == STATUS_SUCCESS && !memcmp(list, l1.Buffer, l1.Length + 2));
    WkPoolFree(list);
    {
        WK_AUDIO_PIN first = {0}, second = {0};
        UNICODE_STRING reference;
        static const GUID audio = { 0x6994ad04, 0x93ef, 0x11d0, { 0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } };
        UNICODE_STRING k1, k3;
        /* Interfaces of other classes are no audio filters. */
        PDEVICE_OBJECT found = WkPnpAudioFilter(pdo, 0, &first, &reference);
        CHECK(!found);
        if (found) WkObjectDereference(found);
        CHECK(registerInterface(pdo, &audio, NULL, &k1) == STATUS_SUCCESS && set(&k1, TRUE) == STATUS_SUCCESS);
        CHECK(registerInterface(pdo, &audio, &sub, &k3) == STATUS_SUCCESS && set(&k3, TRUE) == STATUS_SUCCESS);
        drain();
        found = WkPnpAudioFilter(pdo, 0, &first, &reference);
        CHECK(found == pdo && first.Instance && first.Generation && !reference.Length);
        if (found) WkObjectDereference(found);
        found = WkPnpAudioFilter(pdo, first.Instance, &second, &reference);
        CHECK(found == pdo && second.Instance > first.Instance && !strcmp(second.Name, "sub"));
        if (found) WkObjectDereference(found);
        found = WkPnpAudioFilter(pdo, second.Instance, &first, &reference);
        CHECK(!found);
        if (found) WkObjectDereference(found);
        CHECK(set(&k1, FALSE) == STATUS_SUCCESS && set(&k3, FALSE) == STATUS_SUCCESS);
        drain();
    }
    /* One that unregisters itself in its routine is called once. */
    s3.UnregisterSelf = 1;
    CHECK(add(2, 0, (PVOID)&one, NULL, (PVOID)seenCall, &s3, &e3) == STATUS_SUCCESS);
    s3.Entry = e3;
    poolFailAt = -1;                   /* a disabling takes none */
    CHECK(set(&l1, FALSE) == STATUS_SUCCESS);
    poolFailAt = 0;
    /* A redundant request says so and changes nothing (WDK,
     * IoSetDeviceInterfaceState); the counts below hold it to that. */
    CHECK(set(&l1, FALSE) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(set(&l1, TRUE) == STATUS_SUCCESS);
    CHECK(set(&l1, TRUE) == STATUS_OBJECT_NAME_EXISTS);
    drain();
    CHECK(s1.Removals == 1 && s1.Arrivals == 3 && s2.Removals == 1 && s2.Arrivals == 3 && s3.Removals == 1 && s3.Arrivals == 0);
    CHECK(drop(e3) == STATUS_INVALID_PARAMETER && drop(e1) == STATUS_SUCCESS);
    CHECK(add(7, 0, NULL, NULL, (PVOID)seenCall, &s1, &e1) == STATUS_INVALID_PARAMETER && add(2, 0, NULL, NULL, (PVOID)seenCall, &s1, &e1) == STATUS_INVALID_PARAMETER);
    CHECK(add(1, 0, NULL, NULL, (PVOID)seenCall, &s1, &e1) == STATUS_SUCCESS && drop(e1) == STATUS_SUCCESS);
    /* An arrival waits for the device's start: enabled while stopped it is
     * told by the restart, to one that registers meanwhile too, and once. */
    CHECK(add(2, 0, (PVOID)&one, NULL, (PVOID)seenCall, &s1, &e1) == STATUS_SUCCESS);
    s1.Arrivals = s1.Removals = s2.Arrivals = s2.Removals = 0;
    CHECK(set(&l1, FALSE) == STATUS_SUCCESS);
    drain();
    CHECK(config_(root, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS && set(&l1, TRUE) == STATUS_SUCCESS);
    drain();
    CHECK(s1.Arrivals == 0 && s1.Removals == 1);
    memset(&s3, 0, sizeof(s3));
    CHECK(add(2, 1, (PVOID)&one, NULL, (PVOID)seenCall, &s3, &e3) == STATUS_SUCCESS && s3.Arrivals == 1);     /* l3 alone */
    /* Disabled again before the start: neither is told. */
    CHECK(set(&l1, FALSE) == STATUS_SUCCESS && set(&l1, TRUE) == STATUS_SUCCESS);
    CHECK(config_(root, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(s1.Arrivals == 1 && s1.Removals == 1 && s3.Arrivals == 2 && !s3.Removals && s2.Arrivals == 1);
    CHECK(drop(e1) == STATUS_SUCCESS && drop(e3) == STATUS_SUCCESS);
    s2.Removals = 1;
    /* The target device: asked before its stack, told of the outcome. */
    memset(&file, 0, sizeof(file));
    CHECK(add(3, 0, &file, NULL, (PVOID)seenCall, &t1, &et1) == STATUS_NO_SUCH_DEVICE);
    file.DeviceObject = f[0];
    CHECK(add(3, 0, &file, NULL, (PVOID)seenCall, &t1, &et1) == STATUS_SUCCESS && add(3, 0, &file, NULL, (PVOID)seenCall, &t2, &et2) == STATUS_SUCCESS);
    CHECK(config_(root, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS && t1.Queries == 1 && t2.Queries == 1 && t1.File == &file);
    CHECK(config_(root, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS && t1.Cancels == 1 && t2.Cancels == 1);
    n = (ULONG)ext(f[0])->Counts[IRP_MN_QUERY_REMOVE_DEVICE];
    t2.Answer = STATUS_UNSUCCESSFUL;
    CHECK(config_(root, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED &&
          (ULONG)ext(f[0])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == n && t1.Queries == 2 && t1.Cancels == 2);
    t2.Answer = 0;
    /* A stack's veto reaches those asked too. */
    ext(f[0])->VetoRemove = 1;
    CHECK(config_(root, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED && t1.Queries == 3 && t1.Cancels == 3);
    ext(f[0])->VetoRemove = 0;
    /* Custom events, the file filled in for each. */
    memset(&custom, 0, sizeof(custom));
    custom.Version = 1;
    custom.Size = sizeof(custom);
    custom.Event = one;
    t1.File = NULL;
    CHECK(report(pdo, &custom) == STATUS_SUCCESS && t1.Customs == 1 && t2.Customs == 1 && t1.File == &file && !custom.File);
    custom.Event.Data1 = 0xcb3a4006; custom.Event.Data2 = 0x46f0; custom.Event.Data3 = 0x11d0;
    memcpy(custom.Event.Data4, "\xb0\x8f\x00\x60\x97\x13\x05\x3f", 8);
    CHECK(report(pdo, &custom) == STATUS_INVALID_DEVICE_REQUEST && t1.Customs == 1);
    CHECK(report((PDEVICE_OBJECT)imageBytes, &custom) == STATUS_INVALID_DEVICE_REQUEST);
    /* A file filled in, or a structure shorter than its fixed part, is refused
     * before anyone is told (WkNotifyCustomCheck, which the NT host's
     * asynchronous form calls too). */
    custom.Event = one;
    custom.File = &file;
    CHECK(report(pdo, &custom) == STATUS_INVALID_PARAMETER && t1.Customs == 1);
    custom.File = NULL;
    custom.Size = 8;
    CHECK(report(pdo, &custom) == STATUS_INVALID_PARAMETER && t1.Customs == 1);
    /* The fixed part ends after NameBufferOffset (24 to 27 bytes are short
     * on x86, 28 the fixed part with no data): every size from the member
     * before it up to it is refused, the fixed part alone taken. */
    for (custom.Size = offsetof(TARGET_CHANGE, NameOffset); custom.Size < offsetof(TARGET_CHANGE, Data); ++custom.Size)
        CHECK(report(pdo, &custom) == STATUS_INVALID_PARAMETER && t1.Customs == 1);
    /* An allocation as short as its Size: refused on the size, nothing past
     * it read for the answer. */
    {
        USHORT head[2] = { 1, (USHORT)offsetof(TARGET_CHANGE, NameOffset) };
        unsigned char *shortOne = calloc(1, offsetof(TARGET_CHANGE, NameOffset));
        CHECK(shortOne != NULL);
        if (shortOne) {
            memcpy(shortOne, head, sizeof(head));
            memcpy(shortOne + offsetof(TARGET_CHANGE, Event), &one, sizeof(one));
            CHECK(report(pdo, (PVOID)shortOne) == STATUS_INVALID_PARAMETER && t1.Customs == 1);
            free(shortOne);
        }
    }
    CHECK(report(pdo, &custom) == STATUS_SUCCESS && t1.Customs == 2 && t2.Customs == 2);
    custom.Size = sizeof(custom);
    /* WDM 1.20's asynchronous form: checked at once, told later from a work
     * item with a copy of the structure, then its routine called. */
    {
        typedef NTSTATUS (*ASYNC)(PDEVICE_OBJECT, PVOID, PVOID, PVOID);
        ASYNC async = (ASYNC)WkLoaderLookupTest("IoReportTargetDeviceChangeAsynchronous");
        long blocks = blocksOut;
        CHECK(async(pdo, &custom, (PVOID)asyncCallback, &asyncDone) == STATUS_SUCCESS && t1.Customs == 2 && !asyncDone);
        memset(&custom.Event, 0, sizeof(custom.Event));     /* the caller's may change: a copy is told */
        drain();
        CHECK(t1.Customs == 3 && t2.Customs == 3 && asyncDone == 1 && blocksOut == blocks && !custom.File);
        custom.Event = one;
        CHECK(async(pdo, &custom, NULL, NULL) == STATUS_SUCCESS);
        drain();
        CHECK(t1.Customs == 4 && t2.Customs == 4 && blocksOut == blocks);
        custom.File = &file;
        CHECK(async(pdo, &custom, (PVOID)asyncCallback, &asyncDone) == STATUS_INVALID_PARAMETER);
        custom.File = NULL;
        custom.Event.Data1 = 0xcb3a4006; custom.Event.Data2 = 0x46f0; custom.Event.Data3 = 0x11d0;
        memcpy(custom.Event.Data4, "\xb0\x8f\x00\x60\x97\x13\x05\x3f", 8);
        CHECK(async(pdo, &custom, (PVOID)asyncCallback, &asyncDone) == STATUS_INVALID_DEVICE_REQUEST);
        custom.Event = one;
        CHECK(async((PDEVICE_OBJECT)imageBytes, &custom, (PVOID)asyncCallback, &asyncDone) == STATUS_INVALID_DEVICE_REQUEST);
        poolFailAt = 1;
        CHECK(async(pdo, &custom, (PVOID)asyncCallback, &asyncDone) == STATUS_INSUFFICIENT_RESOURCES);
        poolFailAt = 0;
        drain();
        CHECK(asyncDone == 1 && t1.Customs == 4 && blocksOut == blocks);
    }
    /* The removal: names gone before the PDO, its interfaces' removal and
     * its completion told, and nothing enabled on it again. */
    CHECK(drop(et2) == STATUS_SUCCESS);
    audioRemoveProbe = pdo;
    CHECK(config_(root, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
    CHECK(audioRemovals == 1);
    audioRemoveProbe = NULL;
    drain();
    CHECK(t1.Completes == 1 && !t2.Completes && s2.Removals == 3 && WkNameResolve(&l1) == NULL && set(&l1, TRUE) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(get(&one, NULL, 0, &list) == STATUS_SUCCESS && !list[0]);
    WkPoolFree(list);
    CHECK(drop(et1) == STATUS_SUCCESS && drop(e2) == STATUS_SUCCESS);
    before = blocksOut;
    WkPoolFree(l1.Buffer); WkPoolFree(l1b.Buffer); WkPoolFree(l2.Buffer); WkPoolFree(l3.Buffer);
    CHECK(blocksOut == before - 4);
}

static int shutdownRegistered, shutdownFinished;
static VOID shutdownClient(PVOID argument)
{
    typedef NTSTATUS (*REQUEST)(PVOID *);
    REQUEST request = (REQUEST)WkLoaderLookupTest("PoRequestShutdownEvent");
    PVOID event = NULL;
    CHECK(request != NULL);
    CHECK(request(&event) == STATUS_SUCCESS && event != NULL);
    if (shutdownNotice) CHECK(event == shutdownNotice);
    shutdownNotice = event;
    ++shutdownRegistered;
    CHECK(WvKeWaitForSingleObject(event, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    if (argument) {
        LARGE_INTEGER delay;
        delay.QuadPart = -100000000;   /* one client will outlive the deadline */
        ((NTSTATUS (*)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
            WkLoaderLookupTest("KeDelayExecutionThread"))(KernelMode, FALSE, &delay);
    }
    {
        REQUEST late = (REQUEST)WkLoaderLookupTest("PoRequestShutdownEvent");
        PVOID again = (PVOID)1;
        CHECK(late(&again) == STATUS_UNSUCCESSFUL && again == NULL);
    }
    ++shutdownFinished;
}

/* ------------------------- APM and the shutdown (design record 0038) */

static WK_CONFIGRET apm(WK_DEVNODE devnode, unsigned long sub) { return config_(devnode, WK_CONFIG_APM, sub); }

/* The PCI device number startController gave a root, for containment. */
static ULONG deviceOf(WK_DEVNODE root)
{
    ULONG bus, device, function;
    return WkPnpParsePciInstance(dn(root)->Id, &bus, &device, &function) ? device : 0xff;
}

static void apmCases(void)
{
    WK_DEVNODE c;
    PDEVICE_OBJECT f[3];
    EXT *r, *k;
    ULONGLONG timeBefore;
    int q, w, s, w0, k0;
    startController(&c, f, 0);
    r = ext(f[0]);
    k = ext(f[1]);
    w0 = r->Workings;                  /* the start's working state */
    k0 = k->Workings;
    debugText[0] = 0;
    /* Windows 98's CONFIGMG (VMM 4.10): left to the default. */
    vmmVersion = 0x040A;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_DEFAULT && r->Queries == 0);
    vmmVersion = 0x0400;
    /* A standby agreed, children first, the flag masked; the next devnode's
     * test answered from the phase; slept children first, S1, and resumed
     * parents first. */
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY | WK_CONFIG_APM_UI_ALLOWED) == WK_CR_SUCCESS);
    CHECK(r->Queries == 1 && k->Queries == 1 && k->QuerySeq < r->QuerySeq && r->QueryState == PowerSystemSleeping1);
    CHECK(apm(childOf(c), WK_CONFIG_APM_TEST_STANDBY) == WK_CR_SUCCESS && r->Queries == 1 && k->Queries == 1);
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY_SUCCEEDED) == WK_CR_SUCCESS);
    CHECK(r->Sleeps == 1 && k->Sleeps == 1 && k->SleepSeq < r->SleepSeq && r->SleepState == PowerSystemSleeping1 &&
          r->SleepAction == PowerActionSleep);
    CHECK(apm(childOf(c), WK_CONFIG_APM_TEST_STANDBY_SUCCEEDED) == WK_CR_SUCCESS && r->Sleeps == 1);
    timeBefore = Wk600InterruptTime();
    clockMs += 60;
    CHECK(Wk600InterruptTime() == timeBefore + 600000);
    CHECK(apm(c, WK_CONFIG_APM_RESUME_STANDBY) == WK_CR_SUCCESS);
    CHECK(r->Workings == w0 + 1 && k->Workings == k0 + 1 && r->WorkingSeq < k->WorkingSeq);
    CHECK(apm(childOf(c), WK_CONFIG_APM_RESUME_STANDBY) == WK_CR_SUCCESS && r->Workings == w0 + 1);
    /* A resume whose working state finds no memory: owed, and sent once
     * there is, with no further APM call. */
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_SUCCESS && apm(c, WK_CONFIG_APM_TEST_STANDBY_SUCCEEDED) == WK_CR_SUCCESS);
    {
        /* A resume during which one working state's IRP cannot be made:
         * that stack owes it, and the PnP thread sends it as soon as there
         * is memory, with no further APM call; every asleep FDO then has
         * its working state. */
        int i, missing = 0;
        debugText[0] = 0;
        poolFailAt = 3;                /* runSync's two, then the first working state's IRP */
        CHECK(apm(c, WK_CONFIG_APM_RESUME_STANDBY) == WK_CR_SUCCESS);
        poolFailAt = 0;
        autoTick = 1;
        drain();
        autoTick = 0;
        for (i = 0; i < fdoCount; ++i)
            if (!fdoGone[i] && ext(fdos[i])->Sleeps && ext(fdos[i])->SleepSeq > ext(fdos[i])->WorkingSeq) ++missing;
        CHECK(missing == 0 && strstr(debugText, "S0 c000009a") != NULL && strstr(debugText, "late power IRP completed, system power S0 00000000") != NULL);
    }
    w0 = r->Workings - 1;
    k0 = k->Workings - 1;
    /* A suspend is S3; its test failed: the working state to those that agreed. */
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND) == WK_CR_SUCCESS && r->QueryState == PowerSystemSleeping3);
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND_FAILED) == WK_CR_SUCCESS && r->Workings == w0 + 2 && k->Workings == k0 + 2);
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND_SUCCEEDED) == WK_CR_SUCCESS && r->SleepState == PowerSystemSleeping3);
    CHECK(apm(c, WK_CONFIG_APM_RESUME_SUSPEND) == WK_CR_SUCCESS && r->Workings == w0 + 3 && k->Workings == k0 + 3);
    /* A refusal by the child, queried first: vetoed, the parent not
     * queried; a refusal by the parent: the child that agreed told the
     * working state; a later test queries again. */
    k->PowerVeto = 1;
    q = r->Queries;
    w = r->Workings;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED && r->Queries == q && r->Workings == w);
    k->PowerVeto = 0;
    r->PowerVeto = 1;
    w = k->Workings;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED && r->Queries == q + 1 && k->Workings == w + 1);
    CHECK(apm(childOf(c), WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED && r->Queries == q + 2);
    r->PowerVeto = 0;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY_FAILED) == WK_CR_SUCCESS);
    /* A test of the other kind while queried: the working state, then the
     * query again. */
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_SUCCESS);
    w = r->Workings;
    q = r->Queries;
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND) == WK_CR_SUCCESS && r->Workings == w + 1 && r->Queries == q + 1 &&
          r->QueryState == PowerSystemSleeping3);
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND_FAILED) == WK_CR_SUCCESS);
    /* A critical resume with nothing asleep sends nothing; an unknown
     * subfunction neither. */
    q = r->Queries; w = r->Workings; s = r->Sleeps;
    CHECK(apm(c, WK_CONFIG_APM_RESUME_CRITICAL) == WK_CR_SUCCESS && apm(c, 9) == WK_CR_SUCCESS);
    CHECK(r->Queries == q && r->Workings == w && r->Sleeps == s && strstr(debugText, "critical resume") != NULL);
    /* A query not answered in 10 s vetoes; its late agreement is followed by
     * the working state, with no further APM call. */
    k->PowerHold = 1;
    autoTick = 1;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED);
    autoTick = 0;
    k->PowerHold = 0;
    w = k->Workings;
    q = r->Queries;
    debugText[0] = 0;
    poolFailAt = -1;                   /* the late completion takes no memory, */
    releasePower(k);
    {
        /* and its working state, with none, is tried again every 20 ms:
         * well past 500 tries, each failing at its IRP. */
        int i;
        poolFails = 0;
        for (i = 0; i < 2000 && poolFails <= 600; ++i) {
            clockMs += 25;
            WkSchedPass();
        }
        CHECK(poolFails > 600);
    }
    CHECK(k->Workings == w && strstr(debugText, "late power IRP completed") == NULL);
    poolFailAt = 0;
    autoTick = 1;
    drain();
    autoTick = 0;
    CHECK(k->Workings == w + 1 && r->Queries == q);
    /* A late query come back and owed, then a second one held before the
     * first is reconciled: the first owed working state is sent before the
     * second query, and the second, given up and come back, owed its own. */
    k->PowerHoldQuery = 1;
    autoTick = 1;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED);
    autoTick = 0;
    w = k->Workings;
    releasePower(k);                   /* owed; not yet reconciled: no pass run */
    autoTick = 1;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED && k->Workings == w + 1);
    autoTick = 0;
    k->PowerHoldQuery = 0;
    releasePower(k);
    drain();
    CHECK(k->Workings == w + 2);
    /* Two stacks of 6 s each, past runSync's 10 s: waited for to the end once
     * committed, and agreed. */
    r->PowerLaterMs = k->PowerLaterMs = 6000;
    autoTick = 1;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_SUCCESS);
    autoTick = 0;
    r->PowerLaterMs = k->PowerLaterMs = 0;
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY_FAILED) == WK_CR_SUCCESS);
    /* Left 10 s after Kernel32_Shutdown: a query is never told as agreed. */
    CHECK(apm(c, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_SUCCESS);
    r->PowerLaterMs = k->PowerLaterMs = 9000;          /* the working state, then the query */
    workerClosed = TRUE;
    closedClock = clockMs;
    WvKeInitializeDpc(&leaveDpc, leaveRan, NULL);
    autoTick = 1;
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND) == WK_CR_APM_VETOED);
    workerClosed = FALSE;
    CHECK(strstr(debugText, "not finished, left") != NULL);
    r->PowerLaterMs = k->PowerLaterMs = 0;
    clockMs += 20000;
    drain();
    clockMs += 20000;
    drain();
    autoTick = 0;
    CHECK(apm(c, WK_CONFIG_APM_TEST_SUSPEND_FAILED) == WK_CR_SUCCESS);
    drain();
}

/* Each shutdown in a child process of its own: a shutdown is once. */
/* -------------------------- hardware profile changes (record 0185, section 4) */

int WkPnpTestProfileLinks(BOOLEAN *owned, ULONG *events);
VOID WkPnpTestBeginShutdown(VOID);
#define DBT_QUERY 0x17
#define DBT_CHANGED 0x18
#define DBT_CANCELLED 0x19
typedef struct { USHORT Version, Size; GUID Event; } PROFILE_CHANGE;
typedef struct {
    char Name;
    NTSTATUS Answer;
    void (*Do)(char event);
} PROFILE_SEEN;
static char profileTold[512];
static int inProfileHook;
static WK_DEVNODE profileNode;
static PDEVICE_OBJECT profileFdo;
static PROFILE_SEEN profileA = { 'a', 0, NULL }, profileB = { 'b', 0, NULL };

static NTSTATUS NTAPI profileCall(PVOID structure, PVOID context)
{
    PROFILE_CHANGE *change = structure;
    PROFILE_SEEN *seen = context;
    size_t used = strlen(profileTold);
    char event = "?QXC"[change->Event.Data1 & 3];
    CHECK(change->Version == 1 && change->Size == 20 && WkIrql == PASSIVE_LEVEL && !inProfileHook);
    CHECK((change->Event.Data1 & ~3U) == 0xcb3a4000 && change->Event.Data2 == 0x46f0 && change->Event.Data3 == 0x11d0);
    if (used + 3 < sizeof(profileTold)) {
        profileTold[used] = seen->Name;
        profileTold[used + 1] = event;
        profileTold[used + 2] = 0;
    }
    if (seen->Do) seen->Do(event);
    return event == 'Q' ? seen->Answer : 0;
}

/* The hook answers at once, tells nothing itself and takes no memory. */
static void profileHookCall(ULONG change)
{
    size_t told = strlen(profileTold);
    int fails = poolFails, kept = poolFailAt;
    poolFailAt = -1;
    ++inProfileHook;
    CHECK(shellHook(0x12340219, 0x56780000 | change, 0, 0) == 1);
    --inProfileHook;
    poolFailAt = kept;
    CHECK(strlen(profileTold) == told && poolFails == fails);
}

static void profileExpect(const char *text, int line)
{
    BOOLEAN owned = TRUE;
    ULONG events = 1;
    drain();
    ++checks;
    if (strcmp(profileTold, text)) {
        ++failures;
        printf("FAIL profile line %d: told %s, expected %s\n", line, profileTold, text);
    }
    CHECK(WkPnpTestProfileLinks(&owned, &events) == 0 && !owned && !events);
    profileTold[0] = 0;
}
#define EXPECT_PROFILE(text) profileExpect(text, __LINE__)

static PVOID profileRegister(PROFILE_SEEN *seen)
{
    PVOID entry = NULL;
    CHECK(((REGISTER_NOTIFY)WkLoaderLookupTest("IoRegisterPlugPlayNotification"))(1, 0, NULL, NULL,
        (PVOID)profileCall, seen, &entry) == STATUS_SUCCESS && entry);
    return entry;
}

static void profileHooked(void)
{
    alarm(10);                          /* the child has none of its own */
    alarm(10);                          /* the child has none of its own */
    alarm(10);                          /* the child has none of its own */
    shellPresent = 1;
    WkPnpInitComplete();
    CHECK(shellHooks == 1 && shellHook == WkSehBroadcastThunk);
    if (!shellHook) shellHook = WkSehBroadcastThunk;
}

static void profileSequences(void)
{
    profileHooked();
    WkPnpInitComplete();
    CHECK(shellHooks == 1);
    profileRegister(&profileA);
    profileRegister(&profileB);
    /* What is not a profile change is let go by. */
    CHECK(shellHook(0x0218, DBT_CHANGED, 0, 0) == 1 && shellHook(0x0219, 0x16, 0, 0) == 1 &&
          shellHook(0x0219, 0x8000, 0, 0) == 1);
    EXPECT_PROFILE("");
    profileHookCall(DBT_QUERY); profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aQbQaCbC");
    profileHookCall(DBT_QUERY); profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("aQbQaXbX");
    profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("");
    profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aCbC");
    profileHookCall(DBT_QUERY); profileHookCall(DBT_QUERY); profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aQbQaXbXaQbQaCbC");
    profileHookCall(DBT_CHANGED); profileHookCall(DBT_CANCELLED); profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aCbCaCbC");
    profileHookCall(DBT_QUERY); profileHookCall(DBT_CANCELLED); profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("aQbQaXbX");
    /* A refusal is logged and stops nothing. */
    profileA.Answer = STATUS_UNSUCCESSFUL;
    debugText[0] = 0;
    profileHookCall(DBT_QUERY); profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aQbQaCbC");
    CHECK(strstr(debugText, "profile query refused by driver") != NULL);
}

static int profileCalls, profileCallsWanted, profileRelationsAt, profileRelationsBefore;
static void profileAgain(char event)
{
    BOOLEAN owned = FALSE;
    ULONG events = 9;
    (void)event;
    ++profileCalls;
    /* The one event is taken and its request running, not linked. */
    if (profileCallsWanted == 2 && profileCalls == 1) {
        CHECK(WkPnpTestProfileLinks(&owned, &events) == 0 && owned && !events);
        profileHookCall(DBT_CHANGED);
        CHECK(WkPnpTestProfileLinks(&owned, &events) == 0 && owned && events == 1);
    } else if (profileCalls < profileCallsWanted) profileHookCall(DBT_CHANGED);
    if (!profileRelationsAt && ext(profileFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] != profileRelationsBefore)
        profileRelationsAt = profileCalls;
}
static void profileOnce(char event)
{
    if (event == 'C' && !profileCalls++) profileHookCall(DBT_QUERY);
}
static void profileReentry(void)
{
    profileHooked();
    profileRegister(&profileA);
    /* Behind what is queued already. */
    profileA.Do = profileOnce;
    profileHookCall(DBT_CHANGED); profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aCaCaQ");
    profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("aX");
    /* From the routine of the only event. */
    profileCalls = 0;
    profileCallsWanted = 2;
    profileA.Do = profileAgain;
    profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aCaC");
    /* A new event at each: another request has its turn after the first. */
    profileCalls = 0;
    profileCallsWanted = 50;
    profileRelationsAt = 0;
    profileRelationsBefore = ext(profileFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    profileHookCall(DBT_CHANGED);
    WkPnpInvalidateRelations(ext(profileFdo)->Lower, BusRelations);
    drain();
    CHECK(profileCalls == 50 && profileRelationsAt == 2);
}

static void profileOverflow(void)
{
    char want[64];
    int i;
    profileHooked();
    profileRegister(&profileA);
    debugText[0] = 0;
    for (i = 0; i < 20; ++i) profileHookCall(DBT_CHANGED);
    for (i = 0; i < 15; ++i) memcpy(want + 2 * i, "aC", 3);
    EXPECT_PROFILE(want);
    CHECK(strstr(debugText, "5 event(s) lost") != NULL);
    /* A query told, the next one lost: closed at the loss, before what
     * comes after it. */
    for (i = 0; i < 14; ++i) profileHookCall(DBT_CHANGED);
    profileHookCall(DBT_QUERY);
    profileHookCall(DBT_QUERY);
    memcpy(want + 28, "aQaX", 5);
    EXPECT_PROFILE(want);
    profileHookCall(DBT_CHANGED);
    EXPECT_PROFILE("aC");
    profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("");
}

/* An event at each point of the drain's end where interrupts come on. */
static int profileRestores;
static void profileAtRestore(void)
{
    if (!physicalIf || --profileRestores > 0) interruptRestoreHook = profileAtRestore;
    else profileHookCall(DBT_CHANGED);
}
static void profileArm(char event)
{
    (void)event;
    if (!profileCalls++) interruptRestoreHook = profileAtRestore;
}
static void profileDrainEnd(void)
{
    int i;
    profileHooked();
    profileRegister(&profileA);
    profileA.Do = profileArm;
    physicalIf = WK_PLAT_INTERRUPT_FLAG;
    for (i = 1; i <= 24; ++i) {
        profileCalls = 0;
        profileRestores = i;
        profileHookCall(DBT_CHANGED);
        EXPECT_PROFILE("aCaC");
        CHECK(!interruptRestoreHook);
    }
}

/* An outer broadcast's later recipient calls CONFIGMG, whose synchronous
 * request drives passes: the event is told while that broadcast is still
 * running, in order, and never from inside the hook. */
static void profileNested(void)
{
    profileHooked();
    profileRegister(&profileA);
    profileHookCall(DBT_QUERY);
    CHECK(config_(profileNode, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    CHECK(!strcmp(profileTold, "aQ"));
    CHECK(config_(profileNode, WK_CONFIG_TEST_FAILED, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    profileHookCall(DBT_CHANGED);
    profileHookCall(DBT_QUERY);
    CHECK(config_(profileNode, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    CHECK(!strcmp(profileTold, "aQaCaQ"));
    CHECK(config_(profileNode, WK_CONFIG_TEST_FAILED, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    profileHookCall(DBT_CANCELLED);
    EXPECT_PROFILE("aQaCaQaX");
}

static void profileShutdown(char event) { (void)event; WkPnpTestBeginShutdown(); }
static void profileShutdownServing(void)
{
    profileHooked();
    profileRegister(&profileA);
    profileA.Do = profileShutdown;
    profileHookCall(DBT_CHANGED); profileHookCall(DBT_CHANGED); profileHookCall(DBT_CHANGED);
    drain();
    CHECK(!strcmp(profileTold, "aC") && shellUnhooks == 1);
    CHECK(strstr(debugText, "2 event(s) dropped by the shutdown") != NULL);
    profileHookCall(DBT_CHANGED);
    drain();
    CHECK(!strcmp(profileTold, "aC"));
}
static void profileShutdownLinked(void)
{
    BOOLEAN owned = FALSE;
    ULONG events = 0;
    profileHooked();
    profileRegister(&profileA);
    profileHookCall(DBT_CHANGED);
    CHECK(WkPnpTestProfileLinks(&owned, &events) == 1 && owned && events == 1);
    WkPnpTestBeginShutdown();
    CHECK(shellUnhooks == 1);
    drain();
    CHECK(!profileTold[0] && WkPnpTestProfileLinks(&owned, &events) == 0 && owned);
}

/* Whether SHELL is asked for the hook: by the platform, not by the tree,
 * which is still Windows 95's when Windows 3.x is the platform. */
static void profileGates(void)
{
    shellPresent = 1;
    vmmVersion = 0x030A;
    WkPnpInitComplete();
    CHECK(shellCalls == 0 && WkTree == &WkTreeCm95);
    vmmVersion = 0x0400;
    shellPresent = 0;
    WkPnpInitComplete();
    CHECK(shellCalls == 0);
    shellPresent = 1;
    shellVersion = 0x030A;
    WkPnpInitComplete();
    CHECK(shellCalls == 1 && !shellHooks);
    shellVersion = 0x0400;
    shellRefuses = 1;
    debugText[0] = 0;
    WkPnpInitComplete();
    CHECK(!shellHooks && strstr(debugText, "SHELL refused the hook") != NULL);
    WkPnpTestBeginShutdown();
    CHECK(!shellUnhooks);
}

static void inChild(void (*scenario)(void), const char *name)
{
    pid_t pid;
    int status = 0;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        failures = checks = 0;
        debugText[0] = 0;
        scenario();
        if (failures) printf("FAIL: %d of %d checks in %s\n%s", failures, checks, name, getenv("PNPLIFE_LOG") ? debugText : "");
        fflush(stdout);
        _exit(failures ? 1 : 0);
    }
    ++checks;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) {
        ++failures;
        printf("FAIL: the isolated case %s\n", name);
    }
}

static NTSTATUS pciConfigIrp(PDEVICE_OBJECT pdo, UCHAR minor, ULONG offset, PVOID buffer,
    ULONG length, ULONG_PTR *information)
{
    PIRP irp = WvIoAllocateIrp(WvIoGetAttachedDevice(pdo)->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    *information = 0;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = minor;
    stack->Parameters.ReadWriteConfig.WhichSpace = PCI_WHICHSPACE_CONFIG;
    stack->Parameters.ReadWriteConfig.Offset = offset;
    stack->Parameters.ReadWriteConfig.Buffer = buffer;
    stack->Parameters.ReadWriteConfig.Length = length;
    status = WkIoSendAndWait(pdo, irp);
    *information = irp->IoStatus.Information;
    WvIoFreeIrp(irp);
    return status;
}

static NTSTATUS queryPciBusInterface(PDEVICE_OBJECT pdo, BUS_INTERFACE_STANDARD *bus)
{
    static const GUID standard = { 0x496b8280, 0x6f25, 0x11d0, { 0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f } };
    PIRP irp = WvIoAllocateIrp(WvIoGetAttachedDevice(pdo)->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
    stack->Parameters.QueryInterface.InterfaceType = &standard;
    stack->Parameters.QueryInterface.Size = sizeof(*bus);
    stack->Parameters.QueryInterface.Version = 1;
    stack->Parameters.QueryInterface.Interface = (PINTERFACE)bus;
    status = WkIoSendAndWait(pdo, irp);
    WvIoFreeIrp(irp);
    return status;
}

static EXT *startPciPathNode(WK_DEVNODE node)
{
    int before = fdoCount;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    if (!dn(node)->Handler) { CHECK(dn(node)->Handler != NULL); return NULL; }
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(fdoCount == before + 1);
    return fdoCount == before + 1 ? ext(fdos[before]) : NULL;
}

static void pciPathLifecycle(void)
{
    static const char id[] = "PCI\\VEN_8086&DEV_15BF\\0000004000";
    static const UCHAR leafId[] = { 0x86, 0x80, 0xbf, 0x15 };
    static const UCHAR payload[] = { 0x12, 0x34, 0x56, 0x78 };
    NTSTATUS (NTAPI *property)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG) =
        (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG))
        WkLoaderLookupTest("IoGetDeviceProperty");
    UCHAR data[64] = { 0 }, old[sizeof(payload)];
    BUS_INTERFACE_STANDARD busInterface = { 0 };
    ULONG_PTR information;
    ULONG i, value, needed;
    WK_DEVNODE node;
    EXT *e;
    const struct {
        UCHAR *Bytes;
        UCHAR Changed[2];
        size_t Count;
        const char *Failure;
    } bad[] = {
        { &leafConfig[0], { 0x85 }, 1, "leaf id mismatch" },
        { &bridgeConfig[1][0], { 0xff, 0xff }, 2, "bridge not present" },
        { &bridgeConfig[1][0x0e], { 0 }, 1, "not a PCI-to-PCI bridge" },
        { &bridgeConfig[2][0x19], { 2 }, 1, "invalid secondary bus" },
        { &bridgeConfig[1][0x18], { 0 }, 1, "invalid primary bus" },
        { &bridgeConfig[2][0x1a], { 2 }, 1, "invalid subordinate bus" },
        /* The middle bridge still claims bus 3, outside the root bridge's range. */
        { &bridgeConfig[0][0x1a], { 2 }, 1, "secondary bus outside ancestor bridge range" }
    };

    pciBridgeModel = TRUE;
    leafBus = 3;
    vmmVersion = 0x0400;
    for (i = 0; i < 3; ++i) {
        bridgeConfig[i][0] = 0x36;
        bridgeConfig[i][1] = 0x1b;
        bridgeConfig[i][0x0e] = 1;
        bridgeConfig[i][0x18] = i;
        bridgeConfig[i][0x19] = i + 1;
        bridgeConfig[i][0x1a] = 4;
    }
    bridgeConfig[0][0x0e] |= 0x80;
    memcpy(leafConfig, leafId, sizeof(leafId));
    memcpy(old, config + 0x40, sizeof(old));
    WkPnpInitComplete();
    drain();

    node = newDevnode(id, 0);
    e = startPciPathNode(node);
    if (!e) return;   /* The child process owns the model. */
    CHECK(strstr(debugText, "model.sys, PCI, Register_Device_Driver") != NULL);
    CHECK(property(e->Lower, DevicePropertyBusNumber, sizeof(value), &value, &needed) == STATUS_SUCCESS &&
        value == 3);
    CHECK(property(e->Lower, DevicePropertyAddress, sizeof(value), &value, &needed) == STATUS_SUCCESS &&
        value == 0);
    CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0, data, sizeof(data), &information) == STATUS_SUCCESS &&
        information == sizeof(data) && !memcmp(data, leafId, sizeof(leafId)));
    memcpy(data, payload, sizeof(payload));
    CHECK(pciConfigIrp(e->Lower, IRP_MN_WRITE_CONFIG, 0x40, data, sizeof(payload), &information) == STATUS_SUCCESS &&
        information == sizeof(payload));
    CHECK(!memcmp(leafConfig + 0x40, payload, sizeof(payload)) && !memcmp(config + 0x40, old, sizeof(old)));
    CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0xf0, data, 32, &information) == STATUS_INVALID_PARAMETER &&
        information == 16);
    CHECK(e->RawBus == 3 && e->TranslatedBus == 3 && e->StartIrqVerified);
    CHECK((leafConfig[4] & 6) == 6);

    CHECK(queryPciBusInterface(e->Lower, &busInterface) == STATUS_SUCCESS);
    if (!busInterface.SetBusData || !busInterface.GetBusData || !busInterface.InterfaceDereference) {
        CHECK(busInterface.SetBusData && busInterface.GetBusData && busInterface.InterfaceDereference);
        return;
    }
    CHECK(config_(node, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    leafBus = bridgeConfig[2][0x19] = 4;
    leafConfig[4] = 0;
    pciPathProbeBus = 4;
    pciPathProbeOffset = 0;
    pciPathProbeInterface = &busInterface;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    pciPathProbeInterface = NULL;
    CHECK(pciPathProbeRuns > 0);
    CHECK(pciPathProbeSet == 1 && pciPathProbeGet == 1);
    CHECK(pciPathProbeValue == 0x5a && leafConfig[0x40] == 0x5a);
    CHECK(e->RawBus == 4 && e->TranslatedBus == 4 && e->StartIrqVerified);
    CHECK((leafConfig[4] & 6) == 6);

    CHECK(config_(node, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    bridgeConfig[2][0x19] = 2;
    pciPathProbeBus = 2;
    pciPathProbeOffset = 0x18;
    pciPathProbeRuns = 0;
    pciZeroAccesses = 0;
    pciPathProbeInterface = &busInterface;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    pciPathProbeInterface = NULL;
    CHECK(pciPathProbeRuns > 0);
    CHECK(pciPathProbeSet == 0 && pciPathProbeGet == 0);
    CHECK(pciZeroAccesses == 0);
    busInterface.InterfaceDereference(busInterface.Context);
    CHECK(e->Counts[IRP_MN_START_DEVICE] == 3 && e->RawBus == 0 && e->TranslatedBus == 0);
    CHECK(property(e->Lower, DevicePropertyBusNumber, sizeof(value), &value, &needed) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0, data, sizeof(data), &information) == STATUS_INVALID_PARAMETER &&
        information == 0);

    leafBus = bridgeConfig[2][0x19] = 3;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        UCHAR saved[sizeof(bad[i].Changed)];
        size_t logStart = strlen(debugText);
        memcpy(saved, bad[i].Bytes, bad[i].Count);
        memcpy(bad[i].Bytes, bad[i].Changed, bad[i].Count);
        e = startPciPathNode(newDevnode(id, 0));
        if (e) CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0, data, sizeof(data), &information) ==
            STATUS_INVALID_PARAMETER && information == 0 && strstr(debugText + logStart, bad[i].Failure));
        memcpy(bad[i].Bytes, saved, bad[i].Count);
    }

    {
        int before = fdoCount;
        size_t logStart = strlen(debugText);
        UCHAR saved = bridgeConfig[2][0x19];
        node = newDevnode(id, 0);
        bridgeConfig[2][0x19] = 2;
        CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        bridgeConfig[2][0x19] = saved;
        CHECK(strstr(debugText + logStart, "invalid secondary bus") != NULL);
        CHECK(dn(node)->Handler != NULL);
        if (dn(node)->Handler) {
            expectedAddDeviceBus = 3;
            CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
            drain();
            expectedAddDeviceBus = 0;
            CHECK(fdoCount == before + 1);
            if (fdoCount == before + 1) {
                e = ext(fdos[before]);
                CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0, data, sizeof(data), &information) ==
                    STATUS_SUCCESS && information == sizeof(data) && !memcmp(data, leafId, sizeof(leafId)));
                CHECK(e->RawBus == 3);
            }
        }
    }

    {
        int before = fdoCount;
        size_t logStart = strlen(debugText);
        node = newDevnode(id, 0);
        CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        CHECK(strstr(debugText + logStart, "PCI path resolved to 03:00.0") != NULL);
        CHECK(dn(node)->Handler != NULL);
        if (dn(node)->Handler) {
            leafBus = bridgeConfig[2][0x19] = 4;
            expectedAddDeviceBus = 4;
            CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
            drain();
            expectedAddDeviceBus = 0;
            CHECK(fdoCount == before + 1);
            if (fdoCount == before + 1) {
                e = ext(fdos[before]);
                CHECK(e->RawBus == 4 && e->TranslatedBus == 4);
            }
            leafBus = bridgeConfig[2][0x19] = 3;
        }
    }

    vmmVersion = 0x040a;
    e = startPciPathNode(newDevnode(id, 0));
    if (e) CHECK(pciConfigIrp(e->Lower, IRP_MN_READ_CONFIG, 0, data, sizeof(data), &information) ==
        STATUS_INVALID_PARAMETER && information == 0);
}

static void interfaceBoot(BOOLEAN reopen)
{
    static const GUID guid = { 0x21345678, 0x2222, 0x3333, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    REGISTER_INTERFACE registerInterface = (REGISTER_INTERFACE)WkLoaderLookupTest("IoRegisterDeviceInterface");
    OPEN_INTERFACE_KEY openKey = (OPEN_INTERFACE_KEY)WkLoaderLookupTest("IoOpenDeviceInterfaceRegistryKey");
    SET_INTERFACE set = (SET_INTERFACE)WkLoaderLookupTest("IoSetDeviceInterfaceState");
    WK_DEVNODE root;
    PDEVICE_OBJECT f[3], pdo, found = NULL;
    PCSTR suffix = NULL;
    char name[WK_GATE_NAME_CHARS + 1];
    WCHAR text[260];
    UNICODE_STRING ref = { sizeof(text), sizeof(text), text }, link;
    ULONG i, type, bytes, value = 0x95abcdUL;
    HANDLE key;
    WK_HKEY native;
    NTSTATUS status;

    startController(&root, f, 0);
    pdo = ext(f[0])->Lower;
    for (i = 0; i < sizeof(text) / sizeof(text[0]); ++i) text[i] = reopen ? 'Q' : 'q';
    status = registerInterface(pdo, &guid, &ref, &link);
    CHECK(status == (reopen ? STATUS_OBJECT_NAME_EXISTS : STATUS_SUCCESS) && link.Buffer);
    if (!link.Buffer) return;
    CHECK(link.Length / sizeof(WCHAR) == 4 + strlen(dn(root)->Id) + 1 + 38 + 1 + 260);
    CHECK(link.Buffer[link.Length / sizeof(WCHAR) - 1] == 'q');
    CHECK(set(&link, TRUE) == STATUS_SUCCESS);
    for (i = 0; i < link.Length / sizeof(WCHAR) - 4; ++i) name[i] = (char)link.Buffer[i + 4];
    name[i] = 0;
    CHECK(WkPnpGateResolve(name, &guid, &found, &suffix) == STATUS_SUCCESS && found == pdo &&
        suffix && strlen(suffix) == 260 && suffix[259] == 'q');
    if (found) WkObjectDereference(found);
    CHECK(openKey(&link, KEY_READ | KEY_WRITE, &key) == STATUS_SUCCESS && key);
    native = (WK_HKEY)(ULONG_PTR)key;
    if (key && !reopen) {
        ULONG count = link.Length / sizeof(WCHAR);
        char *saved = interfaceStore[0].Link;
        CHECK(strlen(saved) == count);
        for (i = 0; i < count; ++i) CHECK((UCHAR)saved[i] == link.Buffer[i]);
        CHECK(WkPlatRegSetValue(native, "Parameter", 4, &value, sizeof(value)) == WK_ERROR_SUCCESS);
    } else if (key) {
        char *saved = interfaceStore[0].Link;
        ULONG count = link.Length / sizeof(WCHAR);
        CHECK(strlen(saved) == count);
        for (i = 0; i < count; ++i) CHECK((UCHAR)saved[i] == link.Buffer[i]);
        bytes = sizeof(value);
        value = 0;
        CHECK(WkPlatRegQueryValue(native, "Parameter", &type, &value, &bytes) == WK_ERROR_SUCCESS &&
            type == 4 && bytes == sizeof(value) && value == 0x95abcdUL);
    }
    if (key) WkPlatRegCloseKey(native);
    WkPoolFree(link.Buffer);
}

static void interfaceFirstBoot(void) { interfaceBoot(FALSE); }
static void interfaceSecondBoot(void) { interfaceBoot(TRUE); }

static void interfacePersistence(void)
{
    INTERFACE_KEY_ *original = interfaceStore;
    interfaceStore = mmap(NULL, sizeof(interfaceKeys), PROT_READ | PROT_WRITE,
        MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(interfaceStore != MAP_FAILED);
    if (interfaceStore != MAP_FAILED) {
        /* The two processes share only the backing registry across boots. */
        inChild(interfaceFirstBoot, "interface registration on first boot");
        inChild(interfaceSecondBoot, "interface registration after reboot");
        munmap(interfaceStore, sizeof(interfaceKeys));
    }
    interfaceStore = original;
}

/* CONFIGMG asks the ancestor before starting and enumerating the child. */
static WK_CONFIGRET startHostedChildDuringRegistration(WK_DEVNODE child)
{
    DEVNODE_ *d = dn(child), *parent = dn(d->Parent);
    int fdosBefore = fdoCount, enumsBefore = reenumerations, appyBefore = appyAttempts;

    CHECK(parent && parent->Enumerator);
    if (!parent || !parent->Enumerator) return WK_CR_FAILURE;
    CHECK(parent->Enumerator(WK_CONFIG_FILTER, 0, d->Parent, child, 0) == WK_CR_DEFAULT);
    CHECK(parent->Enumerator(WK_CONFIG_START, 1, d->Parent, child, 0) == WK_CR_DEFAULT);
    CHECK(config_(child, WK_CONFIG_START, 1) == WK_CR_SUCCESS);
    CHECK(fdoCount == fdosBefore && reenumerations == enumsBefore && appyAttempts == appyBefore);
    return WK_CR_SUCCESS;
}

static PDEVICE_OBJECT publishingFdo;
static WK_CONFIGRET startDuringRegistration(WK_DEVNODE parent)
{
    DEVNODE_ *d = dn(parent);
    WK_DEVNODE child;
    int fdosBefore = fdoCount, enums = reenumerations;
    registerDriverProbe = NULL;
    CHECK(d->Enumerator && !(d->Status & WK_DN_DRIVER_LOADED));
    CHECK(d->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    CHECK(!childOf(parent));
    CHECK(d->Handler(WK_CONFIG_START, 0, parent, d->Ref, 0) == WK_CR_SUCCESS);
    CHECK(fdoCount == fdosBefore + 1 && !childOf(parent));
    publishingFdo = fdos[fdosBefore];
    CHECK(ext(publishingFdo)->Counts[IRP_MN_START_DEVICE] == 1);
    CHECK(ext(publishingFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 0);
    CHECK(d->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    CHECK(ext(publishingFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    child = childOf(parent);
    if (!child) return WK_CR_FAILURE;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(child, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(reenumerations == enums && !appyCount);
    return WK_CR_SUCCESS;
}

static void publicationDuringRegistration(void)
{
    int created;
    publishingParent = newDevnode("ROOT\\PUBLISHING", 0);
    registerDriverProbe = startDuringRegistration;
    CHECK(WkPnpNewDevnode(publishingParent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(childOf(publishingParent) && fdoCount > 0);
    created = devnodeCount;
    clockMs += 400;
    drain();
    CHECK(ext(publishingFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    WkPnpInvalidateRelations(ext(publishingFdo)->Lower, BusRelations);
    drain();
    CHECK(devnodeCount == created && !appyCount);
}

static WK_CONFIGRET startNestedChild(WK_DEVNODE child)
{
    int before = fdoCount;
    CHECK(config_(child, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(fdoCount == before && !childOf(child));
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET registerNestedChild(WK_DEVNODE parent)
{
    WK_DEVNODE child;
    int before;
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    child = childOf(parent);
    CHECK(child != 0);
    if (!child) return WK_CR_FAILURE;
    before = fdoCount;
    registerDriverProbe = startNestedChild;
    growNextChild = 1;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(fdoCount == before && !childOf(child));
    return WK_CR_SUCCESS;
}

static void deliverQueuedEnum(void);

static void publicationNestedRegistration(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\NESTED_REGISTRATION", 0), child;
    int before = fdoCount, enums = reenumerations;
    registerDriverProbe = registerNestedChild;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    child = childOf(parent);
    CHECK(child != 0 && fdoCount == before + 1);
    queueNormalEnum = 1;
    drain();
    CHECK(queuedEnums == 1 && queuedEnum == child && !childOf(child));
    deliverQueuedEnum();
    CHECK(childOf(child) && fdoCount == before + 2);
    CHECK(reenumerations == enums + 1);
}

/* Start with no children; the later invalidation discovers one in the
 * worker, then CONFIGMG can pull it after the appy callback has left. */
static void queuePublication(void)
{
    int fdosBefore = fdoCount;
    publishingParent = newDevnode("ROOT\\LATEPUBLICATION", 0);
    CHECK(WkPnpNewDevnode(publishingParent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(dn(publishingParent)->Handler(WK_CONFIG_START, 0, publishingParent,
        dn(publishingParent)->Ref, 0) == WK_CR_SUCCESS);
    publishingFdo = fdos[fdosBefore];
    makeChild(publishingFdo);
    ext(publishingFdo)->ChildPresent = 0;
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, publishingParent, 0) == WK_CR_SUCCESS);
    CHECK(!childOf(publishingParent));
    ext(publishingFdo)->ChildPresent = 1;
    WkPnpInvalidateRelations(ext(publishingFdo)->Lower, BusRelations);
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount == 1 && dn(publishingParent)->Enumerator);
}

static void deliverQueuedEnum(void)
{
    WK_DEVNODE parent = queuedEnum;
    CHECK(parent && !inAppy && !WkSchedInPass());
    queuedEnum = 0;
    CHECK(dn(parent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
}

static VOID NTAPI deferChildSetup(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    CHECK(WkSchedInPass());
    deliverAppy();
}

static void childPropertiesAfterPublication(void)
{
    NTSTATUS (NTAPI *property)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG) =
        (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG))
            WkLoaderLookupTest("IoGetDeviceProperty");
    WK_TREE local = WkTreeCm95;
    WK_DEVNODE child;
    DEVNODE_ *d;
    WCHAR description[32];
    ULONG address, bytes;
    NTSTATUS initialDescription = STATUS_SUCCESS;
    PDEVICE_OBJECT pdo;
    int writeExhausted = childPropertyCase == CHILD_PROPS_WRITE_EXHAUSTED;
    int publishing = childPropertyCase == CHILD_PROPS_PUBLISHING;
    int retryBound = childPropertyCase == CHILD_PROPS_RETRY_BOUND;
    int retryNoText = childPropertyCase == CHILD_PROPS_RETRY_NO_TEXT;
    int writeRetry = childPropertyCase == CHILD_PROPS_WRITE_RETRY || publishing || retryBound || retryNoText;
    int initialText = childPropertyCase == CHILD_PROPS_PRESERVE || childPropertyCase == CHILD_PROPS_HEALTHY ||
        writeRetry || writeExhausted;
    const char *expected = childPropertyCase == CHILD_PROPS_PRESERVE || writeExhausted || retryNoText ?
        "Model child" : "Model serial port";
    unsigned i;
    int attempts = appyAttempts;
    int pending = childPropertyCase >= CHILD_PROPS_PENDING_GONE && childPropertyCase <= CHILD_PROPS_PENDING_BOUND;
    int skipped = childPropertyCase == CHILD_PROPS_HOSTED || childPropertyCase == CHILD_PROPS_OWNED ||
        childPropertyCase == CHILD_PROPS_READ_FAILURE || childPropertyCase == CHILD_PROPS_WDMKIT ||
        childPropertyCase == CHILD_PROPS_VXDS || childPropertyCase == CHILD_PROPS_IOS ||
        childPropertyCase == CHILD_PROPS_98ME ||
        (childPropertyCase >= CHILD_PROPS_DELETED && childPropertyCase <= CHILD_PROPS_PENDING_BOUND);

    if (childPropertyCase == CHILD_PROPS_LOCAL) {
        int first = fdoCount;
        local.CallAtAppyTime = NULL;
        WkTree = &local;
        publishingParent = newDevnode("ROOT\\CHILDPROPS", 0);
        CHECK(WkPnpNewDevnode(publishingParent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        CHECK(config_(publishingParent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
        drain();
        publishingFdo = fdos[first];
    } else {
        if (childPropertyCase == CHILD_PROPS_98ME) vmmVersion = cmVersion = 0x040A;
        queuePublication();
        deliverAppy();
        attempts = appyAttempts;
    }
    child = childOf(publishingParent);
    CHECK(child && property && publishingFdo && ext(publishingFdo)->Child);
    if (!child || !property || !publishingFdo || !ext(publishingFdo)->Child) return;
    pdo = ext(publishingFdo)->Child;
    d = dn(child);
    if (childPropertyCase == CHILD_PROPS_LOCAL) {
        CHECK(ext(pdo)->Counts[IRP_MN_QUERY_DEVICE_TEXT] == 1);
        CHECK(ext(pdo)->Counts[IRP_MN_QUERY_CAPABILITIES] == 1);
        CHECK(childLiveText == 0 && childLiveCaps == 0);
        clockMs += 1500;
        drain();
        CHECK(childReadyCalls == 0 && appyAttempts == attempts);
        WkTree = &WkTreeCm95;
        return;
    }
    CHECK(ext(pdo)->Counts[IRP_MN_QUERY_DEVICE_TEXT] == 1 && childLiveText == 0 && childLiveCaps == 0);
    CHECK(!strcmp(d->Description, initialText ? "Model child" : ""));
    if (childPropertyCase == CHILD_PROPS_HOSTED || childPropertyCase == CHILD_PROPS_WDMKIT ||
        childPropertyCase == CHILD_PROPS_IOS || childPropertyCase == CHILD_PROPS_VXDS ||
        childPropertyCase == CHILD_PROPS_98ME)
        CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    if (childPropertyCase == CHILD_PROPS_READ_FAILURE) d->NtDriverError = WK_CR_FAILURE;
    if (childPropertyCase == CHILD_PROPS_PUBLICATION_READ_FAILURE) d->NtDriverError = WK_CR_SUCCESS;
    if (!d->DevLoader[WK_CM_REGISTRY_SOFTWARE] && childPropertyCase != CHILD_PROPS_NO_LOADER &&
        childPropertyCase != CHILD_PROPS_NO_SOFTWARE_KEY)
        d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*VcOmM";
    if (childPropertyCase == CHILD_PROPS_OTHER_LOADER) d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*OTHER";
    if (childPropertyCase == CHILD_PROPS_OWNED) {
        d->NoNtDriver = FALSE;
        CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS && d->Handler);
        d->NoNtDriver = TRUE;
    }
    if (skipped && childPropertyCase != CHILD_PROPS_DELETED) {
        initialDescription = property(pdo, DevicePropertyDeviceDescription, sizeof(description), description, &bytes);
        CHECK(!NT_SUCCESS(initialDescription));
    }
    if (childPropertyCase == CHILD_PROPS_DELETED) WkIoExtra(pdo)->Deleted = TRUE;
    if (childPropertyCase == CHILD_PROPS_GONE) d->Removed = 1;
    if (childPropertyCase == CHILD_PROPS_REUSED) strcpy(d->Id, "MODEL\\OTHER");
    queriedChild = d;
    if (childPropertyCase == CHILD_PROPS_HEALTHY) d->Status &= ~WK_DN_HAS_PROBLEM;
    if (childPropertyCase == CHILD_PROPS_UNCONFIGURED) d->Problem = WK_CM_PROB_NOT_CONFIGURED;
    if (childPropertyCase == CHILD_PROPS_DISABLED) d->Problem = WK_CM_PROB_DISABLED;
    if (childPropertyCase == CHILD_PROPS_SHUTDOWN_QUEUE) {
        WkPnpTestBeginShutdown();
        drain();
        CHECK(childLiveText == 0 && childLiveCaps == 0 && childReadyCalls == 0);
        CHECK(strstr(debugText, "cancelled by the shutdown") != NULL);
        return;
    }

    if (childPropertyCase == CHILD_PROPS_SYNC_BUSY) {
        CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
        CHECK(childLiveText == 0 && childLiveCaps == 0 && !heldChildCaps);
        WkSchedPass();
        CHECK(heldChildCaps && childLiveText == 1 && childLiveCaps == 1);
        CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
        if (heldChildCaps) {
            complete(heldChildCaps, STATUS_SUCCESS, 0);
            heldChildCaps = NULL;
        }
    }
    if (writeRetry || writeExhausted) refuseChildDescription = writeExhausted ? 3 : 1;
    if (publishing) WkPnpTestSetPublishingChildren(publishingParent, 1);
    drain();
    CHECK(childLiveText == (!skipped || pending) && childLiveCaps == (!skipped || pending));
    if (writeRetry || writeExhausted) {
        const char *old = "Model child";
        CHECK(refuseChildDescription == (writeExhausted ? 2 : 0) && !strcmp(d->Description, old));
        CHECK(property(pdo, DevicePropertyDeviceDescription, sizeof(description), description, &bytes) ==
            STATUS_SUCCESS);
        CHECK(bytes == (strlen(old) + 1) * sizeof(WCHAR));
        for (i = 0; i <= strlen(old); ++i) CHECK(description[i] == (WCHAR)old[i]);
        CHECK(property(pdo, DevicePropertyAddress, sizeof(address), &address, &bytes) ==
            STATUS_INVALID_DEVICE_REQUEST);
        clockMs += 300;
        if (publishing) {
            drain();
            CHECK(childLiveText == 1 && childLiveCaps == 1 && childReadyCalls == 0 && appyAttempts == attempts);
            WkPnpTestSetPublishingChildren(publishingParent, 0);
            clockMs += 300;
        }
        if (retryBound) {
            d->NoNtDriver = FALSE;
            /* Run the due scan before the worker can consume a queued request. */
            WkPnpTestServeNativeScan();
            CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
            clockMs += 1500;
            drain();
            CHECK(childLiveText == 1 && childLiveCaps == 1 && childReadyCalls == 0 && appyAttempts == attempts);
            return;
        }
        drain();
        CHECK(childLiveText == 2 && childLiveCaps == (retryNoText ? 1 : 2));
        if (retryNoText) {
            clockMs += 300;
            drain();
            CHECK(childLiveText == 3 && childLiveCaps == 2);
        }
        if (writeExhausted) {
            clockMs += 300;
            drain();
            CHECK(childLiveText == 3 && childLiveCaps == 3 && !refuseChildDescription);
        }
    }
    CHECK(ext(pdo)->Counts[IRP_MN_QUERY_DEVICE_TEXT] == 1 + childLiveText);
    CHECK(ext(pdo)->Counts[IRP_MN_QUERY_CAPABILITIES] == 1 + childLiveCaps);
    CHECK(childReadyCalls == 0 && appyAttempts == attempts);
    if (skipped) {
        CHECK(!d->Description[0]);
        if (childPropertyCase != CHILD_PROPS_DELETED) {
            CHECK(property(pdo, DevicePropertyDeviceDescription, sizeof(description), description, &bytes) ==
                initialDescription);
            CHECK(property(pdo, DevicePropertyAddress, sizeof(address), &address, &bytes) ==
                STATUS_INVALID_DEVICE_REQUEST);
        }
        clockMs += 1500;
        drain();
        CHECK(childReadyCalls == 0 && appyAttempts == attempts);
        return;
    }
    CHECK(!strcmp(d->Description, expected));
    CHECK(property(pdo, DevicePropertyDeviceDescription, sizeof(description), description, &bytes) == STATUS_SUCCESS);
    CHECK(bytes == (strlen(expected) + 1) * sizeof(WCHAR));
    for (i = 0; i <= strlen(expected); ++i) CHECK(description[i] == (WCHAR)expected[i]);
    CHECK(property(pdo, DevicePropertyAddress, sizeof(address), &address, &bytes) == STATUS_SUCCESS && address == 7);

    if (childPropertyCase == CHILD_PROPS_MEDIA_FIRST) {
        WK_HKEY settings;
        ULONG enabled = 1;
        mediaTest = TRUE;
        CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ROOT, &settings) == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegSetValue(settings, "Enabled", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
        clockMs += 1010;
        WkSchedPass();
        WkPnpSubmitNative();
        CHECK(appyCount == 1 && strstr(debugText, "queued for journal recovery"));
        deliverAppy();
        CHECK(childReadyCalls == 0);
        drain();
        CHECK(childReadyCalls == 1);
        return;
    }
    if (publishing) {
        WkPnpTestSetPublishingChildren(publishingParent, 1);
        clockMs += 300;
        drain();
        CHECK(childLiveText == 2 && childLiveCaps == 2 && childReadyCalls == 0 && appyAttempts == attempts);
        WkPnpTestSetPublishingChildren(publishingParent, 0);
    }
    appyRefuse = childPropertyCase == CHILD_PROPS_REFUSED || childPropertyCase == CHILD_PROPS_EXHAUSTED;
    clockMs += 300;
    WkSchedPass();
    WkPnpSubmitNative();
    if (childPropertyCase == CHILD_PROPS_SAME_ID) {
        WK_DEVNODE reused = 0;
        char id[sizeof(d->Id)];
        int previousAdoptions = alreadyDevnodes;
        EXT *bus = ext(publishingFdo);
        CHECK(appyCount == 1);
        strcpy(id, d->Id);
        d->Removed = 1;
        recycleDevnode = child;
        CHECK(WkCmCreateDevNode(&reused, id, publishingParent, 0) == WK_CR_SUCCESS && reused == child);
        d->NoNtDriver = TRUE;
        d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*vcomm";
        d->Status = WK_DN_HAS_PROBLEM;
        d->Problem = WK_CM_PROB_FAILED_START;
        bus->Twin = makeChild(publishingFdo);
        ext(bus->Twin)->Instance = ext(pdo)->Instance;
        bus->Child = pdo;
        CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, publishingParent, 0) == WK_CR_SUCCESS);
        CHECK(alreadyDevnodes == previousAdoptions + 1 && childOf(publishingParent) == child &&
            !strcmp(d->Id, id));
        deliverAppy();
        CHECK(childReadyCalls == 0);
        drain();
        clockMs += 300;
        drain();
        CHECK(childReadyCalls == 1 && ext(pdo)->Counts[IRP_MN_QUERY_DEVICE_TEXT] == 2 &&
            ext(bus->Twin)->Counts[IRP_MN_QUERY_DEVICE_TEXT] == 2);
        return;
    }
    if (childPropertyCase >= CHILD_PROPS_APPY_BOUND && childPropertyCase <= CHILD_PROPS_APPY_WDMKIT) {
        CHECK(appyCount == 1);
        if (childPropertyCase == CHILD_PROPS_APPY_BOUND) d->NoNtDriver = 0;
        if (childPropertyCase == CHILD_PROPS_APPY_READ_FAILURE) d->NtDriverError = WK_CR_FAILURE;
        if (childPropertyCase == CHILD_PROPS_APPY_WDMKIT) d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*WDMKIT";
        drain();
        clockMs += 1500;
        drain();
        CHECK(childReadyCalls == 0 && appyAttempts == attempts + 1);
        return;
    }
    if (childPropertyCase == CHILD_PROPS_UNLOCATABLE) {
        CHECK(appyCount == 1);
        unlocatableChild = child;
        drain();
        CHECK(childReadyCalls == 0 && appyAttempts == attempts + 1);
        return;
    }
    if (childPropertyCase == CHILD_PROPS_DEFERRED) {
        KDPC dpc;
        CHECK(appyCount == 1);
        WvKeInitializeDpc(&dpc, deferChildSetup, NULL);
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        WkSchedPass();
    }
    if (childPropertyCase >= CHILD_PROPS_REFUSED && childPropertyCase <= CHILD_PROPS_EXHAUSTED) {
        int exhausted = childPropertyCase == CHILD_PROPS_EXHAUSTED;
        CHECK(!appyCount && !childReadyCalls && appyAttempts == attempts + 1);
        appyRefuse = exhausted;
        drain();
        CHECK(appyAttempts == attempts + 1);
        for (i = 0; i < 5; ++i) {
            clockMs += 300;
            drain();
        }
        appyRefuse = 0;
        CHECK(childReadyCalls == !exhausted && appyAttempts == attempts + (exhausted ? 4 : 2));
        return;
    }
    if (childPropertyCase == CHILD_PROPS_REMOVED || childPropertyCase == CHILD_PROPS_SHUTDOWN_APPY) {
        CHECK(appyCount == 1);
        if (childPropertyCase == CHILD_PROPS_REMOVED) {
            ext(publishingFdo)->ChildPresent = 0;
            WkPnpInvalidateRelations(ext(publishingFdo)->Lower, BusRelations);
            WkSchedPass();
            CHECK(ext(pdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
        } else WkPnpTestBeginShutdown();
        drain();
        CHECK(childReadyCalls == 0);
        if (childPropertyCase == CHILD_PROPS_REMOVED) CHECK(d->Removed);
    } else {
        int ready = childPropertyCase == CHILD_PROPS_READY || childPropertyCase == CHILD_PROPS_PRESERVE ||
            childPropertyCase == CHILD_PROPS_SETUP_FAILED || childPropertyCase == CHILD_PROPS_SYNC_BUSY ||
            writeRetry || writeExhausted || childPropertyCase == CHILD_PROPS_PUBLICATION_READ_FAILURE;
        drain();
        CHECK(childReadyCalls == ready);
        if (childPropertyCase == CHILD_PROPS_HEALTHY) {
            const char *followup;
            CHECK(strstr(debugText, "child software DevLoader ReadRegistryValue") != NULL);
            CHECK(strstr(debugText, "skipped: no problem") != NULL);
            CHECK(strstr(debugText, "child publication follow-up") == NULL);
            clockMs += 3000;
            drain();
            clockMs += 3000;
            drain();
            followup = strstr(debugText, "child publication follow-up");
            CHECK(followup && !strstr(followup + 1, "child publication follow-up"));
            CHECK(childReadyCalls == 0 && appyAttempts == attempts);
        }
        if (ready && !writeRetry && !writeExhausted) {
            d->Status = WK_DN_HAS_PROBLEM;
            d->Problem = WK_CM_PROB_FAILED_START;
            CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, publishingParent, 0) == WK_CR_SUCCESS);
            clockMs += 300;
            drain();
            CHECK(childOf(publishingParent) == child && childReadyCalls == 1 && childLiveText == 1 && childLiveCaps == 1);
        }
    }
    WkTree = &WkTreeCm95;
}

static void publicationLateRelations(void)
{
    int enums;
    queuePublication();
    queueNormalEnum = 1;
    enums = reenumerations;
    deliverAppy();
    CHECK(queuedEnums == 1 && !childOf(publishingParent));
    deliverQueuedEnum();
    clockMs += 40;
    drain();
    CHECK(childOf(publishingParent) && reenumerations == enums + 1 && !appyCount);
}

static void publicationWithoutStartEnum(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\NO_START_ENUM", 0);
    int fdosBefore = fdoCount, enums = reenumerations;
    EXT *e;
    dn(parent)->WithholdStartEnum = 1;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    e = ext(fdos[fdosBefore]);
    CHECK(e->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 0);
    drain();
    CHECK(!childOf(parent) && reenumerations == enums);
    clockMs += 400;
    queueNormalEnum = 1;
    drain();
    CHECK(e->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    CHECK(queuedEnum == parent && !childOf(parent) && reenumerations == enums + 1);
    deliverQueuedEnum();
    CHECK(childOf(parent));
    clockMs += 1200;
    drain();
    CHECK(reenumerations == enums + 1);
}

static void publicationCreateRefused(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\CREATE_REFUSED", 0);
    int fdosBefore = fdoCount, enums = reenumerations;
    EXT *e;
    dn(parent)->WithholdStartEnum = 1;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    e = ext(fdos[fdosBefore]);
    makeChild(fdos[fdosBefore]);
    e->ChildPresent = 0;
    CHECK(dn(parent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    clockMs += 400;
    drain();
    CHECK(e->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1 && !childOf(parent));

    e->ChildPresent = 1;
    refuseCreateDevnode = 1;
    CHECK(dn(parent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    CHECK(!refuseCreateDevnode && !childOf(parent) && reenumerations == enums);
    clockMs += 200;
    drain();
    CHECK(e->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 2 && reenumerations == enums);
    clockMs += 100;
    queueNormalEnum = 1;
    drain();
    CHECK(e->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 3 && queuedEnum == parent);
    deliverQueuedEnum();
    CHECK(childOf(parent) && reenumerations == enums + 1);
}

static void publicationInlineAppy(void)
{
    int queries, enums;
    queuePublication();
    queries = ext(publishingFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    enums = reenumerations;
    deliverAppy();
    CHECK(childOf(publishingParent));
    CHECK(ext(publishingFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == queries);
    clockMs += 1200;
    drain();
    CHECK(reenumerations == enums + 1 && !appyCount);
}

static void publicationEnumeratorRefused(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\LEAF_PARENT", 0), leaf;
    int fdosBefore, registers, enums;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    leaf = childOf(parent);
    CHECK(leaf != 0);
    if (!leaf) return;
    fdosBefore = fdoCount;
    registers = registerEnumerators;
    enums = reenumerations;
    dn(leaf)->EnumeratorRefused = 1;
    CHECK(WkPnpNewDevnode(leaf, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(registerEnumerators == registers + 1 && !dn(leaf)->Enumerator);
    CHECK(dn(leaf)->Registrations == 1 && dn(leaf)->Handler);
    CHECK(config_(leaf, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(fdoCount == fdosBefore + 1);
    clockMs += 400;
    drain();
    if (fdoCount != fdosBefore + 1 || !fdos[fdosBefore] || fdoGone[fdosBefore]) {
        CHECK(!"leaf FDO unavailable after drain");
        return;
    }
    CHECK(ext(fdos[fdosBefore])->Counts[IRP_MN_START_DEVICE] == 1);
    CHECK(!childOf(leaf) && reenumerations == enums && !appyCount);
}

static void publicationSlowStart(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\SLOWSTART", 0);
    ULONG before = clockMs;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    nextStartLaterMs = 12000;
    autoTick = 1;
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(clockMs - before >= 12000 && clockMs - before < 30000);
    CHECK(childOf(parent));
}

/* The start needs the file worker: answered while the caller blocks. */
static void publicationStartWorker(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\STARTWORKER", 0);
    ULONG before = clockMs;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    nextStartLaterMs = -1;
    callerBlocks = 0;
    workerTurns = 3;
    autoTick = 1;
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(callerBlocks == 3 && clockMs - before < 1000);
    CHECK(childOf(parent) && !strstr(debugText, "withdrawn"));
}

/* An event of a caller's wait asks CONFIGMG for nothing: the submission
 * comes after the wait. */
static void publicationDuringWait(void)
{
    int fdosBefore = fdoCount, attempts, enums;
    WK_DEVNODE parent = newDevnode("ROOT\\WAITEVENT", 0);
    EXT *e;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    e = ext(fdos[fdosBefore]);
    makeChild(fdos[fdosBefore]);
    e->ChildPresent = 0;
    CHECK(dn(parent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    e->ChildPresent = 1;
    WkPnpInvalidateRelations(e->Lower, BusRelations);
    WkSchedPass();
    attempts = appyAttempts;
    e->HoldRemove = 2;
    callerBlocks = 0;
    workerTurns = 3;
    autoTick = 1;
    CHECK(config_(parent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
    autoTick = 0;
    e->HoldRemove = 0;
    CHECK(callerBlocks == 3 && appyAttempts == attempts);
    CHECK(passesAsked == 1);           /* the event that makes it, after the wait */
    if (callerBlocks != 3) return;     /* the query is still held */
    CHECK(config_(parent, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
    WkPnpSubmitNative();
    CHECK(appyAttempts == attempts + 1 && appyCount == 1);
    /* One that is delivered inside such a wait does nothing yet. */
    /* One that CONFIGMG delivers inside a wait does nothing yet, and the
     * event asked for as the wait ends submits it again, no attempt used up. */
    enums = reenumerations;
    e->HoldRemove = 2;
    workerTurns = 3;
    appyInWait = 1;
    autoTick = 1;
    CHECK(config_(parent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
    autoTick = appyInWait = 0;
    e->HoldRemove = 0;
    CHECK(reenumerations == enums && !queuedEnum && appyCount == 0 && appyAttempts == attempts + 1);
    if (passesAsked) WkPnpSubmitNative();
    CHECK(appyCount == 1 && appyAttempts == attempts + 2);
    CHECK(config_(parent, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
}

static void publicationStartTimeout(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\STARTTIMEOUT", 0);
    ULONG before = clockMs;
    int fdosBefore = fdoCount;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    nextStartLaterMs = 40000;
    autoTick = 1;
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    autoTick = 0;
    CHECK(clockMs - before >= 30000 && clockMs - before < 40000);
    CHECK(!childOf(parent) && fdoCount == fdosBefore + 1);
    clockMs = before + 41000;
    drain();
    CHECK(ext(fdos[fdosBefore])->Counts[IRP_MN_QUERY_STOP_DEVICE] == 0);
    CHECK(ext(fdos[fdosBefore])->Counts[IRP_MN_STOP_DEVICE] == 1);
    CHECK(dn(parent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, parent, 0) == WK_CR_SUCCESS);
    CHECK(!childOf(parent));
}

static void publicationAfterReregistration(void)
{
    WK_DEVNODE parent = newDevnode("ROOT\\RETRYREG", 0);
    int registers = registerEnumerators;
    dn(parent)->RegisterFails = 1;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(registerEnumerators == registers + 1 && !childOf(parent));
    dn(parent)->RegisterFails = 0;
    registerDriverProbe = startDuringRegistration;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(registerEnumerators >= registers + 1 && childOf(parent));
}

static void publicationDirectCallback(void)
{
    int enums;
    queuePublication();
    enums = reenumerations;
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, publishingParent, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(childOf(publishingParent) && reenumerations == enums && !appyCount);
}

static WK_CONFIGRET startWithWaitContext(WK_DEVNODE child)
{
    CHECK(!inAppy && WkPnpTestStartWaitContextAvailable());
    return config_(child, WK_CONFIG_START, 0);
}

/* Retail can dispatch the child loader and START while CONFIGMG is still
 * publishing the child, or independently in its driver registration. */
static void startWhilePublishing(WK_DEVNODE child)
{
    registerDriverProbe = startWithWaitContext;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
}

static void publicationNestedStart(int startsInline)
{
    int before;
    queuePublication();
    before = fdoCount;
    publishChildProbe = startWhilePublishing;
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0,
        publishingParent, 0) == WK_CR_SUCCESS);
    publishChildProbe = NULL;
    CHECK(childOf(publishingParent) && fdoCount == before + startsInline);
    if (startsInline && fdoCount == before + 1)
        CHECK(ext(fdos[before])->Counts[IRP_MN_START_DEVICE] == 1);
    drain();
    CHECK(fdoCount == before + 1);
    if (fdoCount == before + 1) {
        CHECK(ext(fdos[before])->Counts[IRP_MN_START_DEVICE] == 1);
        CHECK(ext(fdos[before])->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    }
}

static void publicationNestedStart95(void)
{
    publicationNestedStart(0);
}

static void publicationNestedStart98Me(void)
{
    vmmVersion = cmVersion = 0x040A;
    publicationNestedStart(1);
}

static void publicationFreshDriverStart(void)
{
    int before, opens;
    const char *savedDriverFile = driverFile;
    WK_DEVNODE child;
    queuePublication();
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0,
        publishingParent, 0) == WK_CR_SUCCESS);
    child = childOf(publishingParent);
    CHECK(child != 0);
    if (!child) return;
    before = fdoCount;
    opens = filesOpened;
    driverFile = "plain.sys";
    registerDriverProbe = startWithWaitContext;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    driverFile = savedDriverFile;
    CHECK(fdoCount == before && filesOpened == opens);
    drain();
    CHECK(fdoCount == before + 1 && filesOpened == opens + 1);
    if (fdoCount == before + 1) {
        CHECK(ext(fdos[before])->Counts[IRP_MN_START_DEVICE] == 1);
        CHECK(ext(fdos[before])->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    }
}

static WK_DEVNODE registrationChild;

static WK_DEVNODE publishChildForRegistration(void)
{
    queuePublication();
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0,
        publishingParent, 0) == WK_CR_SUCCESS);
    return childOf(publishingParent);
}

static WK_CONFIGRET startThenPullDuringRegistration(WK_DEVNODE child)
{
    EXT *owner = ext(publishingFdo);
    int before = fdoCount;
    int queries = owner->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    unsigned long beforeClock = clockMs;
    CHECK(startWithWaitContext(child) == WK_CR_SUCCESS);
    CHECK(fdoCount == before);
    autoTick = 1;
    CHECK(dn(publishingParent)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0,
        publishingParent, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(fdoCount == before && owner->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == queries);
    CHECK(clockMs - beforeClock < 1000);
    WkSchedPass();
    CHECK(fdoCount == before + 1);
    if (fdoCount == before + 1)
        CHECK(ext(fdos[before])->Counts[IRP_MN_START_DEVICE] == 1);
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET restartDuringRegistration(WK_DEVNODE other)
{
    (void)other;
    return startWithWaitContext(registrationChild);
}

static void publicationMappedDriverStart(void)
{
    EXT *child, *parent, *restart;
    KEVENT gate;
    WK_DEVNODE other, stopped;
    int before, adds, opens, cancels, queries, starts;
    unsigned long beforeClock;
    stopped = newDevnode("ROOT\\BLOCKED_START", 0);
    CHECK(WkPnpNewDevnode(stopped, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    before = fdoCount;
    CHECK(config_(stopped, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(fdoCount == before + 1);
    if (fdoCount != before + 1) return;
    restart = ext(fdos[before]);
    CHECK(config_(stopped, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    starts = restart->Counts[IRP_MN_START_DEVICE];
    registrationChild = publishChildForRegistration();
    CHECK(registrationChild != 0);
    if (!registrationChild) return;
    parent = ext(publishingFdo);
    CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    cancels = parent->Counts[IRP_MN_CANCEL_STOP_DEVICE];

    before = fdoCount;
    adds = addDevices;
    opens = filesOpened;
    WvKeInitializeEvent(&gate, NotificationEvent, FALSE);
    childStartGate = &gate;
    registerDriverProbe = startThenPullDuringRegistration;
    CHECK(WkPnpNewDevnode(registrationChild, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    CHECK(fdoCount == before + 1 && addDevices == adds + 1 && filesOpened == opens);
    if (fdoCount != before + 1) return;
    child = ext(fdos[before]);
    CHECK(child->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 0);

    beforeClock = clockMs;
    autoTick = 1;
    CHECK(config_(publishingParent, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
    CHECK(config_(publishingParent, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
    CHECK(startWithWaitContext(stopped) == WK_CR_SUCCESS);
    autoTick = 0;
    WkSchedPass();
    CHECK(restart->Counts[IRP_MN_START_DEVICE] == starts);
    CHECK(parent->Counts[IRP_MN_CANCEL_STOP_DEVICE] == cancels);
    CHECK(clockMs - beforeClock < 1000);
    CHECK(strstr(debugText, "refused behind async child START") != NULL);
    childStartGate = NULL;
    WvKeSetEvent(&gate, 0, FALSE);
    queries = parent->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    clockMs += 250;
    drain();
    CHECK(parent->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == queries + 1);
    CHECK(parent->Counts[IRP_MN_CANCEL_STOP_DEVICE] == cancels + 1);
    CHECK(restart->Counts[IRP_MN_START_DEVICE] == starts + 1);
    CHECK(child->Counts[IRP_MN_START_DEVICE] == 1);
    CHECK(child->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == 1);
    CHECK(config_(registrationChild, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);

    other = newDevnode("ROOT\\RESTART_CONTEXT", 0);
    registerDriverProbe = restartDuringRegistration;
    CHECK(WkPnpNewDevnode(other, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    CHECK(child->Counts[IRP_MN_START_DEVICE] == 1);
    drain();
    CHECK(fdoCount == before + 1 && addDevices == adds + 1);
    CHECK(child->Counts[IRP_MN_START_DEVICE] == 2);
}

static WK_CONFIGRET refuseRegistrationAfterStart(WK_DEVNODE child)
{
    CHECK(startWithWaitContext(child) == WK_CR_SUCCESS);
    return WK_CR_FAILURE;
}

static void publicationRegistrationRefusedAfterStart(void)
{
    WK_DEVNODE child = publishChildForRegistration();
    int before = fdoCount;
    CHECK(child != 0);
    if (!child) return;
    registerDriverProbe = refuseRegistrationAfterStart;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    registerDriverProbe = NULL;
    CHECK(fdoCount == before && !dn(child)->Handler);
    drain();
    CHECK(fdoCount == before);
}

static WK_CONFIGRET failRegistrationStartAllocation(WK_DEVNODE child)
{
    int failures = poolFails;
    poolFailAt = 1;
    CHECK(startWithWaitContext(child) == WK_CR_OUT_OF_MEMORY);
    CHECK(poolFails == failures + 1);
    poolFailAt = 0;
    return WK_CR_SUCCESS;
}

static void publicationRegistrationStartNoMemory(void)
{
    WK_DEVNODE child = publishChildForRegistration();
    int before = fdoCount;
    CHECK(child != 0);
    if (!child) return;
    registerDriverProbe = failRegistrationStartAllocation;
    CHECK(WkPnpNewDevnode(child, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    drain();
    CHECK(fdoCount == before);
    CHECK(config_(child, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(fdoCount == before + 1);
}

static WK_CONFIGRET localPublication(WK_DEVNODE parent, unsigned long flags)
{
    CHECK(WkSchedInPass() && WkSchedInThread() && !inAppy);
    return WkCmReenumerateDevNode(parent, flags);
}

static void publicationLocalTree(void)
{
    WK_TREE local = WkTreeCm95;
    int enums = reenumerations, attempts = appyAttempts;
    local.ReenumerateDevNode = localPublication;
    local.CallAtAppyTime = NULL;
    WkTree = &local;
    publishingParent = newDevnode("ROOT\\PUBLISHING", 0);
    CHECK(WkPnpNewDevnode(publishingParent, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(!dn(publishingParent)->Enumerator);
    CHECK(config_(publishingParent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(childOf(publishingParent) && reenumerations == enums + 1 && appyAttempts == attempts);
    WkTree = &WkTreeCm95;
}

static void publicationParentStopped(void)
{
    int enums;
    queuePublication();
    enums = reenumerations;
    CHECK(config_(publishingParent, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(!childOf(publishingParent) && reenumerations == enums && !appyCount);
    CHECK(config_(publishingParent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(childOf(publishingParent) && reenumerations == enums);
}

static void publicationParentRemoved(void)
{
    int enums;
    queuePublication();
    enums = reenumerations;
    queueNormalEnum = 1;
    deliverAppy();
    CHECK(queuedEnum == publishingParent);
    terminate(publishingParent);
    deliverQueuedEnum();
    drain();
    CHECK(!childOf(publishingParent) && reenumerations == enums + 1 && !appyCount);
}

static void publicationChildDisappeared(void)
{
    int enums;
    queuePublication();
    enums = reenumerations;
    ext(publishingFdo)->ChildPresent = 0;
    WkPnpInvalidateRelations(ext(publishingFdo)->Lower, BusRelations);
    WkSchedPass();
    drain();
    CHECK(!childOf(publishingParent) && reenumerations == enums && !appyCount);
}

static void publicationAcceptedWithoutDelivery(void)
{
    int i, enums;
    queuePublication();
    enums = reenumerations;
    queueNormalEnum = 1;
    drain();
    clockMs += 100;
    drain();
    CHECK(reenumerations == enums + 1);
    for (i = 0; i < 4; ++i) {
        clockMs += 1100;
        drain();
    }
    CHECK(!childOf(publishingParent) && reenumerations == enums + 3 && !appyCount);
    deliverQueuedEnum();
    CHECK(childOf(publishingParent));
}

static WK_DEVNODE sP, sQ, sR, sS, sA, sT;
static PDEVICE_OBJECT fP[3], fQ[3], fR[3], fS[3], fA[3], fT[3];

/* A root's own stack that does not answer, one that fails, one passed
 * over that answers with success before the containment, a child that
 * does not answer under a root that does, and a stack that answers. */
static void shutdownStacks(void)
{
    LARGE_INTEGER due;
    ext(fP[0])->PowerHold = 1;
    ext(fQ[0])->PowerFail = 1;
    ext(fR[1])->PowerHold = 1;
    ext(fS[0])->PowerLaterMs = 12000;
    ext(fT[0])->PowerD3Hold = 1;
    (void)due;
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fA[0])->Shutdowns == 1 && ext(fA[1])->Shutdowns == 1 && ext(fR[0])->Shutdowns == 1);
    CHECK(ext(fP[0])->Shutdowns == 1 && ext(fQ[0])->Shutdowns == 1 && ext(fS[0])->Shutdowns == 1);
    CHECK(strstr(debugText, "not answered in 10 s, passed over") != NULL && strstr(debugText, "shutdown pass ended") != NULL);
    WkPnpShutdown();
    CHECK(ext(fA[0])->Shutdowns == 1);
    /* After the beginning no request is served. */
    CHECK(config_(sA, WK_CONFIG_REMOVE, 0) == WK_CR_REMOVE_VETOED && ext(fA[0])->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    WkPnpContain();
    CHECK(contained[deviceOf(sP)] && contained[deviceOf(sQ)]);
    CHECK(!contained[deviceOf(sR)] && !contained[deviceOf(sA)] && !contained[deviceOf(sS)] && !contained[deviceOf(sT)]);
    CHECK(ext(fT[0])->Shutdowns == 1 && strstr(debugText, "sent to a low power state") != NULL);
    CHECK((config[4] & 4) == 0 && (config[5] & 4) != 0);
}

/* A request in service that does not end, with one served inline within
 * it on a second root: both roots left out and contained, the rest told. */
static void shutdownBusy(void)
{
    WK_DEVNODE y;
    PDEVICE_OBJECT fy;
    WK_TREE local = WkTreeCm95;
    /* The local tree still calls back on the scheduler thread. Native
     * CONFIGMG publication runs in its own appy slot. */
    local.CallAtAppyTime = NULL;
    WkTree = &local;
    ext(fS[0])->HoldRemove = 1;
    crossRoot = sS;
    y = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_1E&FUNC_00", 0);
    CHECK(WkPnpNewDevnode(y, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(y, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    fy = fdos[fdoCount - 1];
    CHECK(ext(fS[0])->Pended != NULL);
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fA[0])->Shutdowns == 1 && ext(fy)->Shutdowns == 0 && ext(fS[0])->Shutdowns == 0 && ext(fS[1])->Shutdowns == 0);
    WkPnpContain();
    CHECK(contained[0x1E] && contained[deviceOf(sS)] && !contained[deviceOf(sA)]);
    WkTree = &WkTreeCm95;
}

/* The same behind a registry call the worker is blocked in: the request is
 * not waited for (record 0021, section 3.5). */
static void shutdownNative(void)
{
    ULONG begun;
    WK_TREE local = WkTreeCm95;
    local.CallAtAppyTime = NULL;
    WkTree = &local;
    ext(fS[0])->HoldRemove = 1;
    crossRoot = sS;
    begun = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_1E&FUNC_00", 0);
    CHECK(WkPnpNewDevnode(begun, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(begun, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(ext(fS[0])->Pended != NULL);
    nativeBusy = TRUE;
    begun = clockMs;
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fA[0])->Shutdowns == 1 && ext(fS[0])->Shutdowns == 0);
    CHECK(ext(fA[0])->ShutdownPowerAt - begun < 10000);            /* told before the PnP thread's 10 s */
    nativeBusy = FALSE;
    WkPnpContain();
    WkTree = &WkTreeCm95;
}

/* A notification callback that waits: every root left out and contained. */
static KEVENT callbackGate;
static NTSTATUS NTAPI waitingCall(PVOID structure, PVOID context)
{
    (void)structure; (void)context;
    WvKeWaitForSingleObject(&callbackGate, Executive, KernelMode, FALSE, NULL);
    return 0;
}
static void shutdownTelling(void)
{
    static const GUID four = { 0x44444444, 0x2222, 0x3333, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    UNICODE_STRING link;
    PVOID entry;
    WvKeInitializeEvent(&callbackGate, NotificationEvent, FALSE);
    CHECK(((REGISTER_NOTIFY)WkLoaderLookupTest("IoRegisterPlugPlayNotification"))(2, 0, (PVOID)&four, NULL,
        (PVOID)waitingCall, NULL, &entry) == STATUS_SUCCESS);
    CHECK(((REGISTER_INTERFACE)WkLoaderLookupTest("IoRegisterDeviceInterface"))(ext(fA[0])->Lower, &four, NULL, &link) == STATUS_SUCCESS);
    CHECK(((SET_INTERFACE)WkLoaderLookupTest("IoSetDeviceInterfaceState"))(&link, TRUE) == STATUS_SUCCESS);
    drain();
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fA[0])->Shutdowns == 0 && ext(fP[0])->Shutdowns == 0 && strstr(debugText, "telling notices") != NULL);
    WkPnpContain();
    CHECK(contained[deviceOf(sA)] && contained[deviceOf(sP)] && contained[deviceOf(sR)]);
}

/* The shutdown begun (from a DPC, inside a pass) while an APM query waits
 * on the first of two roots: the query, given up at its bound, sends
 * nothing more; the stack with its query still out is sent no shutdown;
 * its root, which answers its own, is not contained; the older root told. */
static KDPC shutdownDpc;
static KTIMER shutdownTimer;
static VOID NTAPI shutdownFromDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    config_(sA, WK_CONFIG_SHUTDOWN, 0);
}
static void shutdownDuringApm(void)
{
    LARGE_INTEGER due;
    int queriesA = ext(fA[0])->Queries;
    ext(fT[1])->PowerHold = 1;           /* the newest of these: queried first */
    due.QuadPart = -2000LL * 10000;
    ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&shutdownTimer);
    WvKeInitializeDpc(&shutdownDpc, shutdownFromDpc, NULL);
    ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&shutdownTimer, due, &shutdownDpc);
    autoTick = 1;
    CHECK(apm(sT, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED);
    WkPnpShutdown();
    autoTick = 0;
    CHECK(ext(fA[0])->Queries == queriesA && ext(fA[0])->Shutdowns == 1);
    CHECK(ext(fT[1])->Shutdowns == 0 && ext(fT[0])->Shutdowns == 1 && strstr(debugText, "a power IRP still out") != NULL);
    WkPnpContain();
    CHECK(!contained[deviceOf(sT)] && !contained[deviceOf(sA)]);
}

/* The shutdown begun while an APM query's first stack is still answering
 * (in 3 s, with success): the query stops at its checkpoint and queries
 * no further stack; every stack is then told and none contained. */
static void shutdownAtCheckpoint(void)
{
    LARGE_INTEGER due;
    int queriesA = ext(fA[0])->Queries, queriesT = ext(fT[0])->Queries;
    ext(fT[1])->PowerLaterMs = 3000;
    due.QuadPart = -1000LL * 10000;
    ((VOID (NTAPI *)(PKTIMER))WkLoaderLookupTest("KeInitializeTimer"))(&shutdownTimer);
    WvKeInitializeDpc(&shutdownDpc, shutdownFromDpc, NULL);
    ((BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))WkLoaderLookupTest("KeSetTimer"))(&shutdownTimer, due, &shutdownDpc);
    autoTick = 1;
    CHECK(apm(sT, WK_CONFIG_APM_TEST_STANDBY) == WK_CR_APM_VETOED);
    ext(fT[1])->PowerLaterMs = 0;
    WkPnpShutdown();
    autoTick = 0;
    CHECK(ext(fT[1])->Queries == 1 && ext(fT[0])->Queries == queriesT && ext(fA[0])->Queries == queriesA);
    CHECK(ext(fT[1])->Shutdowns == 1 && ext(fT[0])->Shutdowns == 1 && ext(fA[0])->Shutdowns == 1);
    WkPnpContain();
    CHECK(!contained[deviceOf(sT)] && !contained[deviceOf(sA)]);
}

static VOID NTAPI startFromDpc(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    WK_DEVNODE devnode = (WK_DEVNODE)(ULONG_PTR)context;
    WK_DEVNODE shutdownDevnode = (WK_DEVNODE)(ULONG_PTR)arg1;
    (void)dpc; (void)arg2;
    CHECK(config_(devnode, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    if (shutdownDevnode) CHECK(config_(shutdownDevnode, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
}

static void startInPass(WK_DEVNODE devnode, WK_DEVNODE shutdownDevnode)
{
    KDPC dpc;
    WvKeInitializeDpc(&dpc, startFromDpc, (PVOID)(ULONG_PTR)devnode);
    WvKeInsertQueueDpc(&dpc, (PVOID)(ULONG_PTR)shutdownDevnode, NULL);
    WkSchedPass();
}

/* A start in service when the shutdown begins, which finishes within the
 * drain and then fails its shutdown: contained. */
static void shutdownStartDuring(void)
{
    WK_DEVNODE u = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_1D&FUNC_00", 0);
    CHECK(WkPnpNewDevnode(u, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    nextStartLaterMs = 3000;
    nextPowerFail = 1;
    startInPass(u, 0);
    WkSchedPass();
    CHECK(ext(fdos[fdoCount - 1])->HeldStart != NULL);
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fdos[fdoCount - 1])->Shutdowns == 1 && ext(fA[0])->Shutdowns == 1);
    WkPnpContain();
    CHECK(contained[0x1D] && !contained[deviceOf(sA)]);
}

#ifdef WK_CM_TRACE
static VOID NTAPI traceWaitThenDelay(PVOID context)
{
    KEVENT event;
    LARGE_INTEGER interval;
    char timer[32], expiry[80];
    const char *waitLog = debugText + strlen(debugText);
    const char *delayLog;
    int armed;

    interval.QuadPart = -300000;
    WvKeInitializeEvent(&event, NotificationEvent, FALSE);
    CHECK(WvKeWaitForSingleObject(&event, Executive, KernelMode, FALSE, &interval) == STATUS_TIMEOUT);
    waitLog = strstr(waitLog, "waitObjects arm timer ");
    armed = waitLog && sscanf(waitLog, "waitObjects arm timer %31s", timer) == 1;
    CHECK(armed);
    if (armed) {
        snprintf(expiry, sizeof(expiry), "expireTimers wait timer %s ", timer);
        CHECK(strstr(waitLog, expiry) != NULL);
    }
    delayLog = debugText + strlen(debugText);
    CHECK(((NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        WkLoaderLookupTest("KeDelayExecutionThread"))(KernelMode, FALSE, &interval) == STATUS_SUCCESS);
    if (armed) CHECK(strstr(delayLog, expiry) == NULL);
    *(volatile LONG *)context = 1;
}
#endif

/* A registered IRP_MJ_SHUTDOWN given up on at 10 s and answered at 25 s:
 * the callers wait for it, within the whole bound. */
static void shutdownMajorLateCase(void)
{
    CHECK(((NTSTATUS (NTAPI *)(PDEVICE_OBJECT))WkLoaderLookupTest("IoRegisterShutdownNotification"))(fA[0]) == STATUS_SUCCESS);
    ext(fA[0])->ShutdownLaterMs = 25000;
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(ext(fA[0])->ShutdownMajorDone == 1 && ext(fA[0])->Shutdowns == 1);
#ifdef WK_CM_TRACE
    {
        volatile LONG done = 0;
        const char *run = strstr(debugText, "WkSchedRunUntil enter clock");
        const char *expiry = strstr(debugText, "expireTimers wait timer");
        CHECK(run && strstr(run, "waitShutdown sample clock") != NULL);
        CHECK(expiry && strstr(expiry, "timedTo wait request ") != NULL);
        autoTick = 1;
        CHECK(NT_SUCCESS(WkSchedCreateThread(traceWaitThenDelay, (PVOID)&done, NULL)));
        CHECK(WkSchedRunUntil(&done, 1000));
        autoTick = 0;
    }
    CHECK(strstr(debugText, "CONFIG_SHUTDOWN calls waitShutdown inline") != NULL);
    CHECK(strstr(debugText, "WkSchedRunUntil pass enter entered 1 returned 0") != NULL);
    CHECK(strstr(debugText, "WkSchedRunUntil pass return entered 1 returned 1") != NULL);
    CHECK(strstr(debugText, "WkIoShutdown send start") != NULL && strstr(debugText, "WkIoShutdown send end") != NULL);
    CHECK(strstr(debugText, "waitObjects arm timer") != NULL && strstr(debugText, "expireTimers wait timer") != NULL);
    CHECK(strstr(debugText, "timedTo wake") != NULL && strstr(debugText, "timedTo timeout return") != NULL);
#endif
}

static VOID NTAPI idleProbe(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    idleDpcQueued = 0;
    ++idleDpcRan;
    dpcPass = passReturns + 1;
}

static void shutdownIdleBounds(ULONG callerIf)
{
    EXT *e = ext(fA[0]);
    ULONG start = clockMs;
    unsigned long seconds = 0;
    const char *begin;

    CHECK(((NTSTATUS (NTAPI *)(PDEVICE_OBJECT))WkLoaderLookupTest("IoRegisterShutdownNotification"))(fA[0]) == STATUS_SUCCESS);
    e->ShutdownHold = 1;
    physicalIf = callerIf;
    noAdvanceAttempt = 1;
    debugText[0] = 0;
    autoTick = 1;
    CHECK(config_(sA, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    autoTick = 0;
    CHECK(physicalIf == callerIf);
    CHECK(haltWithIfClear == 0 && haltWithWork == 0);
    CHECK((halts > 0) == (callerIf != 0));
    CHECK(e->HeldShutdown != NULL && e->ShutdownMajorDone == 0 && e->Shutdowns == 1);
    CHECK(e->ShutdownPowerAt - e->ShutdownMajorAt >= 10000 &&
          e->ShutdownPowerAt - e->ShutdownMajorAt < 10250);
    begin = strstr(debugText, "shutdown begun: ");
    CHECK(begin && sscanf(begin, "shutdown begun: %*u started stack(s), waited for up to %lu s", &seconds) == 1);
    CHECK(seconds > 0 && clockMs - start >= seconds * 1000 && clockMs - start < seconds * 1000 + 100);
    CHECK(strstr(debugText, "a shutdown IRP still out at the whole bound") != NULL);
#ifdef WK_CM_TRACE
    CHECK((strstr(debugText, "WkSchedRunUntil idle halt") != NULL) == (callerIf != 0));
    CHECK(strstr(debugText, "WkSchedRunUntil idle fallback") != NULL);
    CHECK(strstr(debugText, "callbacks 0 armed 1") != NULL);
    CHECK(strstr(debugText, "chained 0 unproven 1") != NULL || !callerIf);
    if (callerIf) {
        const char *total = strstr(debugText, "WkSchedRunUntil idle timeout");
        unsigned chained = 0, unproven = 0;
        if (total) total = strstr(total, "chained ");
        CHECK(total && sscanf(total, "chained %u unproven %u", &chained, &unproven) == 2);
        CHECK(chained == halts - 2 && unproven == 1);
    }
#endif
}

static void shutdownIdleCase(void) { shutdownIdleBounds(WK_PLAT_INTERRUPT_FLAG); }
static void shutdownMaskedCase(void) { shutdownIdleBounds(0); }

static void runIdleScript(const unsigned char *steps, unsigned count)
{
    volatile LONG done = 0;
    idleClockSteps = steps;
    idleStepCount = count;
    haltAttempts = halts = 0;
    passReturns = 0;
    idleDone = &done;
    CHECK(WkSchedRunUntilIdle(&done, 1000));
    idleDone = NULL;
    CHECK(passReturns == count);
    CHECK(physicalIf == WK_PLAT_INTERRUPT_FLAG);
}

static void shutdownIdleClockCase(void)
{
    static const unsigned char stalled[] = { 0, 0, 0, 0, 0 };
    static const unsigned char noAdvance[] = { 0, 9, 0, 1, 0, 9, 1, 0 };
    static const unsigned char blocked[] = { 0, 9, 0, 1, 0, 0, 0, 9, 1, 0 };
    physicalIf = WK_PLAT_INTERRUPT_FLAG;
    runIdleScript(stalled, sizeof(stalled));
    CHECK(haltAttempts == 0);

    noAdvanceAttempt = 2;
    runIdleScript(noAdvance, sizeof(noAdvance));
    CHECK(haltAttempts > 0 && haltPasses[0] == 4);
    CHECK(haltAttempts > 1 && haltPasses[1] == 5);
    CHECK(halts == 3 && haltAttempts == 3 && haltPasses[2] == 7);
    runIdleScript(stalled, sizeof(stalled));
    CHECK(haltAttempts == 0);            /* A new wait must earn its own evidence. */

    noAdvanceAttempt = 0;
    refuseAttempt = 2;
    idleDpcPass = 5;
    WvKeInitializeDpc(&idleProbeDpc, idleProbe, NULL);
    runIdleScript(blocked, sizeof(blocked));
    CHECK(idleDpcRan == 1 && haltWithIfClear == 0 && haltWithWork == 0);
    CHECK(haltAttempts == 3 && halts == 2);
    CHECK(haltPasses[0] == 4 && haltPasses[1] == 7 && haltPasses[2] == 9);
}

static WK_DEVNODE unplugRoot, unplugChild;
static PDEVICE_OBJECT unplugFdo, unplugPdo;
static int unplugDpcRan;

static VOID unplugDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    ++unplugDpcRan;
}

static VOID unplugAppyInPass(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    deliverAppy();
}

static void unplugNativeProbe(WK_DEVNODE devnode)
{
    KDPC dpc;
    int before = ext(unplugFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    CHECK(devnode == unplugChild && !dn(devnode)->Removed);
    if (devnode != unplugChild) return;
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
    CHECK(config_(devnode, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
    CHECK(config_(devnode, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS);
    CHECK(config_(unplugRoot, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_REMOVE_VETOED);
    /* The replacement has the same instance ID. CONFIGMG must not see it
     * until this removal has returned and the PnP worker can run again. */
    CHECK(makeChild(unplugFdo) != NULL);
    ext(ext(unplugFdo)->Child)->Instance = ext(unplugPdo)->Instance;
    WkPnpInvalidateRelations(ext(unplugFdo)->Lower, BusRelations);
    WvKeInitializeDpc(&dpc, unplugDpc, NULL);
    WvKeInsertQueueDpc(&dpc, NULL, NULL);
    WkSchedPass();
    CHECK(unplugDpcRan == 1);
    CHECK(ext(unplugFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == before);
}

static void submitUnplug(void)
{
    ext(unplugFdo)->ChildPresent = 0;
    WkPnpInvalidateRelations(ext(unplugFdo)->Lower, BusRelations);
    WkSchedPass();
    WkPnpSubmitNative();
}

static void replugSameId(void)
{
    CHECK(makeChild(unplugFdo) != NULL);
    ext(ext(unplugFdo)->Child)->Instance = ext(unplugPdo)->Instance;
    WkPnpInvalidateRelations(ext(unplugFdo)->Lower, BusRelations);
    WkSchedPass();
}

static void startReplacement(WK_DEVNODE replacement)
{
    CHECK(replacement && !strcmp(dn(replacement)->Id, dn(unplugChild)->Id));
    if (!replacement) return;
    CHECK(WkPnpNewDevnode(replacement, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(replacement, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(ext(ext(unplugFdo)->Child)->Counts[IRP_MN_START_DEVICE] == 1);
}

static void unplugAndReplug(void)
{
    KDPC dpc;
    WK_DEVNODE replacement;
    int attempts = appyAttempts, removed = subtreesRemoved;
    appyRefuse = 1;
    submitUnplug();
    WkSchedPass();
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1 && !dn(unplugChild)->Removed);
    CHECK(subtreesRemoved == removed && appyAttempts == attempts + 1);
    appyRefuse = 0;
    clockMs += 1001;
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount && appyAttempts == attempts + 2);
    WvKeInitializeDpc(&dpc, unplugAppyInPass, NULL);
    WvKeInsertQueueDpc(&dpc, NULL, NULL);
    WkSchedPass();
    CHECK(!appyCount && subtreesRemoved == removed);
    clockMs += 1001;
    WkSchedPass();
    nativeProbe = unplugNativeProbe;
    appyInline = 1;
    WkPnpSubmitNative();
    nativeProbe = NULL;
    CHECK(!appyCount && appyAttempts == attempts + 3);
    CHECK(dn(unplugChild)->Removed && subtreesRemoved == removed + 1);
    drain();
    replacement = childOf(unplugRoot);
    CHECK(replacement != unplugChild);
    startReplacement(replacement);
}

static void enumerateUnplugRoot(void)
{
    dn(unplugRoot)->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, unplugRoot, 0);
}

static void checkStaleReplug(void)
{
    int duplicates;
    replugSameId();
    duplicates = alreadyDevnodes;
    /* CONFIGMG can still call the enumerator while removal is owed. */
    enumerateUnplugRoot();
    CHECK(alreadyDevnodes == duplicates + 1);
    CHECK(childOf(unplugRoot) == unplugChild);
    CHECK(config_(unplugChild, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    CHECK(ext(ext(unplugFdo)->Child)->Counts[IRP_MN_START_DEVICE] == 0);
}

static void unplugRemovalFails(void)
{
    int i, attempts = removeAttempts;
    WK_DEVNODE replacement;
    debugText[0] = 0;
    removeResult = WK_CR_REMOVE_VETOED;
    submitUnplug();
    for (i = 0; i < 3; ++i) {
        CHECK(appyCount == 1);
        deliverAppy();
        WkSchedPass();
        clockMs += 1001;
        WkSchedPass();
        WkPnpSubmitNative();
    }
    CHECK(removeAttempts == attempts + 3 && !dn(unplugChild)->Removed);
    CHECK(strstr(debugText, "native removal still owed, CONFIGRET") != NULL);
    {
        DEVNODE_ *d = dn(unplugChild);
        WK_CMCONFIGHANDLER oldHandler = d->Handler;
        unsigned long oldRef = d->Ref, oldStatus = d->Status;
        unsigned oldRegistrations = d->Registrations, oldOpens = bindingOpens;
        unsigned oldRefReads = d->DriverRefReads;
        cmVersion = 0x040a;
        d->PremarkRegistry = 1;
        d->DevLoader[WK_CM_REGISTRY_HARDWARE] = "*WDMKIT";
        d->Ref = 0;
        d->Status = WK_DN_DRIVER_LOADED;
        CHECK(WkPnpNewDevnode(unplugChild, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
        CHECK(d->Handler == oldHandler && !d->Ref && d->Registrations == oldRegistrations);
        CHECK(d->DriverRefReads == oldRefReads + 1 && bindingOpens == oldOpens);
        cmVersion = 0x0400;
        d->Ref = oldRef;
        d->Status = oldStatus;
        d->PremarkRegistry = 0;
    }
    checkStaleReplug();
    CHECK(config_(unplugRoot, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    removeResult = WK_CR_SUCCESS;
    drain();
    CHECK(dn(unplugChild)->Removed && !appyCount);
    replacement = childOf(unplugRoot);
    CHECK(replacement != unplugChild);
    startReplacement(replacement);
}

static void unplugDeliveryDelayed(void)
{
    int i, attempts = appyAttempts, removals = removeAttempts;
    int registers = registerEnumerators, enums = reenumerations;
    int relations = ext(unplugFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    WK_DEVNODE replacement;
    submitUnplug();
    for (i = 0; i < 4; ++i) {
        clockMs += 1001;
        WkSchedPass();
        WkPnpSubmitNative();
        CHECK(appyCount == 1 && appyAttempts == attempts + 1);
    }
    CHECK(removeAttempts == removals);
    replugSameId();
    CHECK(ext(unplugFdo)->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == relations + 2);
    CHECK(registerEnumerators == registers && reenumerations == enums);
    CHECK(childOf(unplugRoot) == unplugChild);
    CHECK(ext(ext(unplugFdo)->Child)->Counts[IRP_MN_START_DEVICE] == 0);
    CHECK(config_(unplugRoot, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    deliverAppy();
    CHECK(removeAttempts == removals + 1 && dn(unplugChild)->Removed && !appyCount);
    CHECK(reenumerations == enums);
    drain();
    CHECK(reenumerations == enums + 1);
    replacement = childOf(unplugRoot);
    CHECK(replacement != unplugChild);
    startReplacement(replacement);
}

typedef enum {
    STOP_BEFORE_REMOVAL, STOP_BEFORE_SUBMIT, STOP_AFTER_SUBMIT
} UNPLUG_STOP_POINT;

static void checkUnplugAcrossStop(UNPLUG_STOP_POINT stopPoint)
{
    int attempts, enums;
    WK_DEVNODE replacement;
    submitUnplug();
    CHECK(appyCount == 1);
    checkStaleReplug();
    if (stopPoint != STOP_BEFORE_REMOVAL) {
        deliverAppy();
        WkSchedPass();
        if (stopPoint == STOP_AFTER_SUBMIT) WkPnpSubmitNative();
        CHECK(appyCount == (stopPoint == STOP_AFTER_SUBMIT) && dn(unplugChild)->Removed);
    }
    CHECK(config_(unplugRoot, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    CHECK(ext(unplugFdo)->Counts[IRP_MN_STOP_DEVICE] == 1);
    attempts = appyAttempts;
    enums = reenumerations;
    if (stopPoint == STOP_BEFORE_SUBMIT) {
        WkPnpSubmitNative();
        CHECK(!appyCount && appyAttempts == attempts);
    }
    drain();
    CHECK(dn(unplugChild)->Removed && !childOf(unplugRoot));
    CHECK(!appyCount && appyAttempts == attempts && reenumerations == enums);

    CHECK(config_(unplugRoot, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(ext(unplugFdo)->Counts[IRP_MN_START_DEVICE] == 2);
    CHECK(appyAttempts == attempts + 1 && reenumerations == enums + 1);
    replacement = childOf(unplugRoot);
    CHECK(replacement != unplugChild);
    startReplacement(replacement);
}

static void unplugStopBeforeRemoval(void)
{
    checkUnplugAcrossStop(STOP_BEFORE_REMOVAL);
}

static void unplugStopBeforeEnum(void)
{
    checkUnplugAcrossStop(STOP_AFTER_SUBMIT);
}

static void unplugStopBeforeSubmit(void)
{
    checkUnplugAcrossStop(STOP_BEFORE_SUBMIT);
}

static void unplugDescendantDebtDuringEnum(void)
{
    int enums = reenumerations, removals = subtreesRemoved;
    WK_DEVNODE late, replacement;
    submitUnplug();
    deliverAppy();
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount == 1 && dn(unplugChild)->Removed);

    /* A late enumerator callback sees the replacement before the queued
     * reenumeration. A second unplug then leaves a fresh native handle owed. */
    replugSameId();
    enumerateUnplugRoot();
    late = childOf(unplugRoot);
    CHECK(late && late != unplugChild);
    if (!late) return;
    submitUnplug();
    CHECK(appyCount == 1 && !dn(late)->Removed);
    replugSameId();
    deliverAppy();
    CHECK(reenumerations == enums && !dn(late)->Removed);
    drain();
    replacement = childOf(unplugRoot);
    CHECK(dn(late)->Removed && subtreesRemoved == removals + 2);
    CHECK(replacement && replacement != late && reenumerations == enums + 1);
}

static void unplugHandleRecycled(void)
{
    int removals = removeAttempts;
    submitUnplug();
    CHECK(appyCount == 1);
    /* CONFIGMG already retired and recycled the number without notifying
     * the old handler. The new live owner even has the same device ID. */
    dn(unplugChild)->Removed = 1;
    recycleDevnode = unplugChild;
    replugSameId();
    enumerateUnplugRoot();
    CHECK(!recycleDevnode && childOf(unplugRoot) == unplugChild);
    startReplacement(unplugChild);
    CHECK(removeAttempts == removals && !dn(unplugChild)->Removed);
}

static void unplugConfigRemoveDuringRetry(void)
{
    WK_DEVNODE replacement;
    int attempts = appyAttempts, removals = removeAttempts, enums;

    appyRefuse = 1;
    submitUnplug();
    WkSchedPass();
    CHECK(!appyCount && appyAttempts == attempts + 1);
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1 && !dn(unplugChild)->Removed);
    checkStaleReplug();

    CHECK(config_(unplugChild, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
    dn(unplugChild)->Removed = 1;
    appyRefuse = 0;
    enums = reenumerations;
    clockMs += 1001;
    drain();
    CHECK(reenumerations == enums + 1 && appyAttempts == attempts + 2);
    replacement = childOf(unplugRoot);
    CHECK(replacement != unplugChild);
    startReplacement(replacement);

    CHECK(!appyCount && appyAttempts == attempts + 2 && removeAttempts == removals);
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1 && childOf(unplugRoot) == replacement);
}

static void unplugTree31(void)
{
    WK_TREE local = WkTreeCm95;
    int attempts = appyAttempts, removals = localRemovals;
    local.CallAtAppyTime = NULL;
    WkTree = &local;
    submitUnplug();
    CHECK(localRemovals == removals + 1 && dn(unplugChild)->Removed);
    CHECK(appyAttempts == attempts && !appyCount);
    replugSameId();
    startReplacement(childOf(unplugRoot));
    CHECK(appyAttempts == attempts && !appyCount);
    WkTree = &WkTreeCm95;
}

static void unplugParentHandleChanged(void)
{
    int enums = reenumerations, registers = registerEnumerators;
    submitUnplug();
    deliverAppy();
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount == 1 && dn(unplugChild)->Removed);
    strcpy(dn(unplugRoot)->Id, "ROOT\\OTHER");
    deliverAppy();
    drain();
    CHECK(reenumerations == enums && registerEnumerators == registers);
    CHECK(config_(unplugRoot, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
}

static void unplugBeforeGateCallback(void)
{
    int attempts = appyAttempts;
    CHECK(appyCount == 1);
    submitUnplug();
    clockMs += 11000;
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount == 1 && appyAttempts == attempts);
}

static void unplugWhileGateQueued(void)
{
    ULONG result;
    int queries = queryRemoves, removed = subtreesRemoved;
    ext(unplugFdo)->VetoRemove = 1;
    beforeAppyWait = unplugBeforeGateCallback;
    CHECK(WkPnpGateRemove(dn(unplugRoot)->Id, &result) == STATUS_SUCCESS);
    beforeAppyWait = NULL;
    CHECK(result == WK_CR_REMOVE_VETOED && semaphoresOut == 0);
    CHECK(queryRemoves == queries + 1 && subtreesRemoved == removed && !appyCount);
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount == 1);
    CHECK(WkPnpGateRemove(dn(unplugRoot)->Id, &result) == STATUS_DEVICE_BUSY);
    drain();
    CHECK(dn(unplugChild)->Removed && subtreesRemoved == removed + 1 && !appyCount);
}

static void unplugBeforeGateSuccess(void)
{
    ULONG result;
    int attempts = appyAttempts, removed = subtreesRemoved, enums = reenumerations;
    appyRefuse = 1;
    submitUnplug();
    WkSchedPass();
    CHECK(!appyCount && appyAttempts == attempts + 1 && !dn(unplugChild)->Removed);
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);

    /* Exercise the gateway sweep when CONFIGMG removes a child without
     * invoking its handler. */
    dn(unplugChild)->Handler = NULL;
    appyRefuse = 0;
    CHECK(WkPnpGateRemove(dn(unplugRoot)->Id, &result) == STATUS_SUCCESS);
    CHECK(result == WK_CR_SUCCESS && semaphoresOut == 0);
    CHECK(dn(unplugRoot)->Removed && dn(unplugChild)->Removed);
    CHECK(subtreesRemoved == removed + 1 && appyAttempts == attempts + 2);
    clockMs += 1001;
    drain();
    CHECK(!appyCount && appyAttempts == attempts + 2 && reenumerations == enums);
    CHECK(ext(unplugPdo)->Counts[IRP_MN_REMOVE_DEVICE] == 1);
}

static void shutdownWithQueuedUnplug(void)
{
    int removed = subtreesRemoved;
    ext(unplugFdo)->ChildPresent = 0;
    WkPnpInvalidateRelations(ext(unplugFdo)->Lower, BusRelations);
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount && !dn(unplugChild)->Removed);
    autoTick = 1;
    WkPnpShutdown();
    autoTick = 0;
    deliverAppy();
    WkPnpSubmitNative();
    CHECK(!appyCount && subtreesRemoved == removed && ext(unplugFdo)->Shutdowns == 1);
}

static void shutDownInNativeCall(WK_DEVNODE devnode)
{
    (void)devnode;
    CHECK(config_(unplugRoot, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
    WkSchedPass();
    CHECK(ext(unplugFdo)->Shutdowns == 0);
}

static void shutdownWithRunningUnplug(void)
{
    submitUnplug();
    CHECK(appyCount == 1);
    nativeProbe = shutDownInNativeCall;
    deliverAppy();
    nativeProbe = NULL;
    CHECK(dn(unplugChild)->Removed);
    autoTick = 1;
    WkPnpShutdown();
    autoTick = 0;
    CHECK(ext(unplugFdo)->Shutdowns == 1);
}

static void shutdownCases(void)
{
    startController(&sA, fA, 0);
    startController(&sP, fP, 0);
    startController(&sQ, fQ, 0);
    startController(&sR, fR, 0);
    startController(&sS, fS, 0);
    startController(&sT, fT, 0);
    memset(contained, 0, sizeof(contained));
    inChild(shutdownStacks, "of stacks that do not answer, fail, answer late and answer");
    inChild(shutdownBusy, "of a request in service with one inline on a second root");
    inChild(shutdownNative, "of a request behind a registry call");
    inChild(shutdownTelling, "of a notification callback that waits");
    inChild(shutdownDuringApm, "begun while an APM query waits");
    inChild(shutdownAtCheckpoint, "begun while an APM query is answered, at its checkpoint");
    inChild(shutdownStartDuring, "with a start finishing during the drain");
    inChild(shutdownMajorLateCase, "with a registered shutdown answered after its bound");
    inChild(shutdownIdleCase, "with a held shutdown and a deferred VMM timeout");
    inChild(shutdownMaskedCase, "with a held shutdown and interrupts masked");
}

static void deviceFilters(void)
{
    static const char deviceLower[] = "afilter.sys\0bfilter.sys\0";
    static const char classLower[] = "cfilter.sys\0";
    static const char deviceUpper[] = "dfilter.sys\0";
    static const char classUpper[140] = "efilter.sys\0";
    static const char malformed[] = "dfilter.sys\0broken";
    static const char missing[] = "missing.sys\0";
    WK_DEVNODE node = newDevnode("MODEL\\FILTERS\\0", 0);

    filterValues[0] = deviceLower;
    filterBytes[0] = sizeof(deviceLower);
    filterValues[1] = classLower;
    filterBytes[1] = sizeof(classLower);
    filterValues[2] = malformed;
    filterBytes[2] = sizeof(malformed) - 1;    /* the last name has no NUL */
    filterValues[3] = classUpper;
    filterBytes[3] = sizeof(classUpper);
    recordAdds = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);

    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    drain();
    CHECK(!addCount && !filterStarts && !filterRemoves);

    filterValues[2] = missing;
    filterBytes[2] = sizeof(missing);
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    drain();
    CHECK(!addCount && !filterStarts && !filterRemoves);

    filterValues[2] = deviceUpper;
    filterBytes[2] = sizeof(deviceUpper);
    failFilterAdd = 'd';
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    drain();
    CHECK(!strcmp(addOrder, "abcFd") && filterStarts == 0 && filterRemoves == 3);

    failFilterAdd = 0;
    failFilterStart = 1;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    drain();
    CHECK(!strcmp(addOrder, "abcFdabcFde") && filterStarts == 1 && filterStops == 5);
    CHECK(classOpens == 4 && classCloses == 4);

    failFilterStart = 0;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(filterStarts == 6 && addCount == 11);
    CHECK(config_(node, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    CHECK(filterStops == 10);
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(filterStarts == 11 && addCount == 11);
    CHECK(config_(node, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
    CHECK(filterRemoves == 8 && classOpens == 4 && classCloses == 4);
}

/* The filter lists as 9x INFs keep them, and the cases the first test did
 * not reach (design record 0051). */
static WK_DEVNODE filterNode(const char *id)
{
    WK_DEVNODE node;
    unsigned i;
    for (i = 0; i < 4; ++i) {
        filterValues[i] = NULL;
        filterBytes[i] = 0;
        filterType[i] = 7;
    }
    memset(addOrder, 0, sizeof(addOrder));
    addCount = 0;
    filterPdo = NULL;
    recordAdds = 1;
    node = newDevnode(id, 0);
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    return node;
}

static void filterStart(WK_DEVNODE node, WK_CONFIGRET expected)
{
    CHECK(config_(node, WK_CONFIG_START, 0) == expected);
    drain();
}

static void filterEnd(WK_DEVNODE node)
{
    CHECK(config_(node, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
}

static void singleImageReinit(void)
{
    WK_DEVNODE node;
    driverFile = "nomem-reinit.sys";
    node = filterNode("MODEL\\REINIT\\SINGLE");
    reinitFixture = 1;
    reinitDependency = 1;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(reinitReady && !strcmp(addOrder, "F"));
    filterEnd(node);
}

static void stackImageReinit(void)
{
    static const char lower[] = "afilter.sys\0bfilter.sys\0";
    static const char upper[] = "dfilter.sys\0";
    WK_DEVNODE node;

    /* The parent process has already loaded model.sys. */
    driverFile = "plain.sys";
    node = filterNode("MODEL\\REINIT\\STACK");
    reinitFixture = 2;
    filterValues[0] = lower;
    filterBytes[0] = sizeof(lower);
    filterValues[2] = upper;
    filterBytes[2] = sizeof(upper);
    filterStart(node, WK_CR_SUCCESS);
    CHECK(reinitReady && !strcmp(addOrder, "abFd"));
    filterEnd(node);
}

static void bootStackCase(int fail)
{
    static const char lower[] = "afilter.sys\0bfilter.sys\0";
    static const char upper[] = "dfilter.sys\0";
    WK_DEVNODE node;

    driverFile = "plain.sys";
    node = filterNode("MODEL\\REINIT\\BOOT");
    reinitFixture = 3;
    filterValues[0] = lower;
    filterBytes[0] = sizeof(lower);
    filterValues[2] = upper;
    filterBytes[2] = sizeof(upper);
    failFilterAdd = fail ? 'd' : 0;
    filterStart(node, fail ? WK_CR_FAILURE : WK_CR_SUCCESS);
    CHECK(bootOrder == 2);
    filterEnd(node);
}

static void bootStackReinit(void) { bootStackCase(0); }
static void bootAfterAddFailure(void) { bootStackCase(1); }

static void abortedStackReinit(void)
{
    static const char lower[] = "afilter.sys\0";
    static const char upper[] = "dfilter.sys\0";
    static const char unrelatedLower[] = "cfilter.sys\0";
    WK_DEVNODE node, unrelated;
    int mapsBefore = maps, unmapsBefore = unmaps;

    driverFile = "retry.sys";
    node = filterNode("MODEL\\REINIT\\RETRY");
    reinitFixture = 2;
    filterValues[0] = lower;
    filterBytes[0] = sizeof(lower);
    filterValues[2] = upper;
    filterBytes[2] = sizeof(upper);
    filterStart(node, WK_CR_FAILURE);
    CHECK(maps == mapsBefore + 1 && unmaps == unmapsBefore);
    CHECK(!reinitCalls && !reinitFunctionEntered && !reinitDependency && !reinitReady && !addCount);

    reinitFixture = 0;
    driverFile = "nomem-reinit-other.sys";
    unrelated = filterNode("MODEL\\REINIT\\UNRELATED");
    filterValues[0] = unrelatedLower;
    filterBytes[0] = sizeof(unrelatedLower);
    filterStart(unrelated, WK_CR_SUCCESS);
    CHECK(maps == mapsBefore + 3 && unmaps == unmapsBefore);
    CHECK(filterStarts == 1 && !strcmp(addOrder, "cF"));
    CHECK(!reinitCalls && !reinitFunctionEntered && !reinitDependency && !reinitReady);

    addCount = 0;
    memset(addOrder, 0, sizeof(addOrder));
    filterPdo = NULL;
    reinitFixture = 2;
    driverFile = "retry.sys";
    filterValues[0] = lower;
    filterBytes[0] = sizeof(lower);
    filterValues[2] = upper;
    filterBytes[2] = sizeof(upper);
    retryDriverAvailable = 1;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(maps == mapsBefore + 5 && unmaps == unmapsBefore);
    CHECK(reinitCalls == 2 && reinitReady && !strcmp(addOrder, "aFd"));
    filterEnd(node);
    filterEnd(unrelated);
}

static void deferredStartCases(void)
{
    static const char link[] = "MODEL\\9900";
    static const char lower[] = "lfilter.sys\0";
    enum { RESUME, STOP, STOP_PENDING, PREREMOVE, PREREMOVE_SHUTDOWN, PREREMOVE_REBOOT,
        REMOVE, SLOW_BOOT, UNAVAILABLE, QUEUE_FAIL, RETRY_FAIL, STALE, OWNER_CHANGED,
        OWNER_ZERO, OWNER_UNREADABLE, RESOURCE_FAIL, NO_ALLOCATION, LOST_ALLOCATION,
        RESOURCELESS, EMPTY_SUCCESS, CHILD, ABSENT, READY_RACE, READY_LOCK, PERMANENT,
        OTHER_HOST, SHUTDOWN };
    WK_TREE local = WkTreeCm95;
    unsigned scenario;

    local.CallAtAppyTime = NULL;

    enumDriver = link;
    enumDriverBytes = sizeof(link);
    enumDriverType = 1;
    for (scenario = RESUME; scenario <= SHUTDOWN; ++scenario) {
        char id[] = "MODEL\\WORKER\\A";
        int attemptsBefore = enumAttempts, opensBefore = filesOpened;
        int addsBefore = addDevices;
        WK_DEVNODE devnode;

        id[sizeof(id) - 2] += (char)scenario;
        if (scenario == CHILD) {
            devnode = childOf(1);
            CHECK(devnode && WkPnpNewDevnode(devnode, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        } else
            devnode = filterNode(id);
        deferredNode = devnode;
        resourceReads = 0;
        resourceError = scenario == RESOURCELESS ? WK_CR_NO_MORE_LOG_CONF : WK_CR_SUCCESS;
        emptyAllocation = scenario == EMPTY_SUCCESS;
        replayMemory = 0;
        fileWorkerStatus = scenario == READY_LOCK ? WK_FILE_WORKER_READY :
            scenario == ABSENT ? WK_FILE_WORKER_ABSENT : WK_FILE_WORKER_PENDING;
        enumOpenError = scenario == PERMANENT ? WK_ERROR_FILE_NOT_FOUND : WK_ERROR_LOCK_FAILED;
        readyDuringLookup = scenario == READY_RACE;
        vmmVersion = scenario == OTHER_HOST ? 0x040A : 0x0400;
        debugText[0] = 0;
        if (scenario == RESUME) {
            filterValues[0] = lower;
            filterBytes[0] = sizeof(lower);
        }
        WkTree = &local;
        CHECK(config_(devnode, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
        WkTree = &WkTreeCm95;
        CHECK(enumAttempts == attemptsBefore && addDevices == addsBefore);
        drain();
        if (scenario == READY_LOCK || scenario == ABSENT || scenario == PERMANENT ||
                scenario == READY_RACE || scenario == OTHER_HOST) {
            CHECK(addDevices == addsBefore + 1);
            CHECK((strstr(debugText, "start deferred for software key") != NULL) == (scenario == READY_RACE));
            CHECK((strstr(debugText, "resuming deferred start") != NULL) == (scenario == READY_RACE));
            filterEnd(devnode);
            continue;
        }
        CHECK(strstr(debugText, "start deferred for software key") != NULL);
        CHECK(enumAttempts == attemptsBefore + 1 && addDevices == addsBefore && filesOpened == opensBefore);
        CHECK(resourceReads == (scenario == CHILD ? 0 : 1));
        CHECK(config_(devnode, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);

        if (scenario == RESUME) {
            filterStart(devnode, WK_CR_SUCCESS);        /* the repeated CONFIG_START has the same pending replay */
            CHECK(resourceReads == 2 && enumAttempts == attemptsBefore + 1 && addDevices == addsBefore);
            replayMemory = 0xfebd0000;
        }
        if (scenario == SLOW_BOOT) {
            clockMs += 60000;
            drain();
            CHECK(addDevices == addsBefore && enumAttempts == attemptsBefore + 1);
            CHECK(strstr(debugText, "deferred start failed") == NULL);
        }
        if (scenario == STALE) strcpy(dn(devnode)->Id, "MODEL\\WORKER\\REUSED");
        if (scenario == OWNER_CHANGED) dn(devnode)->OtherDriverRef = 1;
        if (scenario == OWNER_ZERO) dn(devnode)->DriverRefUnwritten = 1;
        if (scenario == OWNER_UNREADABLE) dn(devnode)->DriverRefReadFails = 1;
        if (scenario == RESOURCE_FAIL) resourceError = WK_CR_INVALID_DEVNODE;
        if (scenario == NO_ALLOCATION) resourceError = WK_CR_NO_MORE_LOG_CONF;
        if (scenario == LOST_ALLOCATION) emptyAllocation = 1;

        if (scenario == STOP_PENDING) CHECK(config_(devnode, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
        if (scenario == REMOVE) CHECK(config_(devnode, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
        if (scenario == PREREMOVE_SHUTDOWN)
            CHECK(config_(devnode, WK_CONFIG_PREREMOVE, WK_CONFIG_REMOVE_SHUTDOWN) == WK_CR_SUCCESS);
        if (scenario == PREREMOVE_REBOOT)
            CHECK(config_(devnode, WK_CONFIG_PREREMOVE2, WK_CONFIG_REMOVE_REBOOT) == WK_CR_SUCCESS);
        enumOpenError = scenario == RETRY_FAIL ? WK_ERROR_LOCK_FAILED : WK_ERROR_SUCCESS;
        setFileWorkerStatus(scenario == UNAVAILABLE || scenario == REMOVE ?
            WK_FILE_WORKER_ABSENT : WK_FILE_WORKER_READY);
        if (scenario == QUEUE_FAIL) poolFailAt = 1;
        /* These calls queue cancellation before the scheduler serves the worker's wake. */
        if (scenario == STOP) CHECK(config_(devnode, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
        if (scenario == PREREMOVE) CHECK(config_(devnode, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS);
        if (scenario == SHUTDOWN) WkPnpShutdown();
        drain();

        if (scenario == RESUME) {
            CHECK(addDevices == addsBefore + 1 && !strcmp(addOrder, "lF"));
            CHECK(strstr(debugText, "resuming deferred start") != NULL && resourceReads == 3);
            WK_600_IRQ line;
            CHECK(ext(fdos[fdoCount - 1])->RawMemory == replayMemory);
            CHECK(Wk600InterruptLine(ext(fdos[fdoCount - 1])->Lower, &line) == STATUS_SUCCESS &&
                line.Vector == 11);
        } else if (scenario == RESOURCELESS || scenario == EMPTY_SUCCESS || scenario == CHILD) {
            CHECK(addDevices == addsBefore + 1 && resourceReads == (scenario == CHILD ? 0 : 2));
            CHECK(ext(fdos[fdoCount - 1])->RawMemory == 0);
        } else if (scenario == SLOW_BOOT || scenario == OWNER_ZERO || scenario == OWNER_UNREADABLE) {
            CHECK(addDevices == addsBefore + 1 && enumAttempts == attemptsBefore + 2);
        } else {
            CHECK(addDevices == addsBefore && filesOpened == opensBefore);
            CHECK(enumAttempts == attemptsBefore + 1 +
                (scenario == RETRY_FAIL || scenario == RESOURCE_FAIL || scenario == NO_ALLOCATION ||
                    scenario == LOST_ALLOCATION));
        }
        if (scenario == RETRY_FAIL) CHECK(strstr(debugText, "software key retry failed") != NULL);
        if (scenario == UNAVAILABLE) CHECK(strstr(debugText, "native worker unavailable") != NULL);
        if (scenario == REMOVE) CHECK(strstr(debugText, "deferred start failed") == NULL);
        if (scenario == STALE || scenario == OWNER_CHANGED) CHECK(strstr(debugText, "invalid devnode") != NULL);
        if (scenario == RESOURCE_FAIL || scenario == NO_ALLOCATION || scenario == LOST_ALLOCATION)
            CHECK(strstr(debugText, "invalid devnode or allocated resources") != NULL);
        if (scenario == QUEUE_FAIL) CHECK(strstr(debugText, "could not queue replay") != NULL);
        if (scenario == STOP || scenario == STOP_PENDING || scenario == QUEUE_FAIL) {
            filterStart(devnode, WK_CR_SUCCESS);
            CHECK(addDevices == addsBefore + 1);  /* a later CONFIG_START is a new attempt */
        }
        if (scenario != REMOVE && scenario != SHUTDOWN) filterEnd(devnode);
    }
}

static WK_DEVNODE startCheckpoint;

static void queueStartCheckpoint(void)
{
    onWorkerEnumLookup = NULL;
    CHECK(config_(startCheckpoint, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
}

static void replaceQueuedStart(void)
{
    CHECK(config_(deferredNode, WK_CONFIG_PREREMOVE, WK_CONFIG_REMOVE_SHUTDOWN) == WK_CR_SUCCESS);
    fileWorkerStatus = WK_FILE_WORKER_PENDING;
    readyDuringLookup = 1;
    onWorkerEnumLookup = queueStartCheckpoint;
    CHECK(config_(deferredNode, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
}

static void deferredStartGeneration(void)
{
    const char *checkpoint, *resumed;
    int addsBefore = addDevices;

    vmmVersion = 0x0400;
    startCheckpoint = filterNode("MODEL\\CHECKPOINT\\ORDER");
    deferredNode = filterNode("MODEL\\WORKER\\REPLACE");
    fileWorkerStatus = WK_FILE_WORKER_PENDING;
    enumDriver = "MODEL\\9900";
    enumDriverBytes = (ULONG)strlen(enumDriver) + 1;
    enumDriverType = 1;
    enumOpenError = WK_ERROR_LOCK_FAILED;
    filterStart(deferredNode, WK_CR_SUCCESS);
    CHECK(addDevices == addsBefore);

    /* While allocating the old replay, retire it and queue the replacement
     * before the old request is posted. The replacement defers again and
     * queues the checkpoint before its own replay. */
    debugText[0] = 0;
    onPoolAllocate = replaceQueuedStart;
    setFileWorkerStatus(WK_FILE_WORKER_READY);
    drain();
    checkpoint = strstr(debugText, "stack 3: START_DEVICE");
    resumed = strstr(debugText, "stack 4: resuming deferred start");
    if (!checkpoint || !resumed || checkpoint >= resumed || addDevices != addsBefore + 2)
        fprintf(stderr, "Start generation trace:\n%s", debugText);
    CHECK(addDevices == addsBefore + 2 && checkpoint && resumed && checkpoint < resumed);
    filterEnd(deferredNode);
    filterEnd(startCheckpoint);
}

/* Record 0123, section 3.5: on Windows 95 with the host reporting 6.00, the
 * function driver's own WdmLevel from its devnode's software key. A value
 * the registry cannot give never leaves the driver the host's level: the
 * image is not loaded, and a value locked before the native worker runs
 * defers the start until it does. The image is linked once at the level of
 * its first load; a later use asking another is refused. */
/* A line "stack N<suffix>": the log names a stack by its run number, never
 * by its device instance id (record 0093, section 7). */
static int stackLine(const char *suffix)
{
    const char *at = debugText;
    while ((at = strstr(at, suffix)) != NULL) {
        const char *p = at;
        while (p > debugText && p[-1] >= '0' && p[-1] <= '9') --p;
        if (p < at && p - debugText >= 6 && !strncmp(p - 6, "stack ", 6)) return 1;
        ++at;
    }
    return 0;
}

static void ownLevelCases(void)
{
    WK_DEVNODE node, other;
    int adds = addDevices, mapped = maps;

    vmmVersion = 0x0400;
    WkIoSetReportedLevel(0x600, 0x600);
    fileWorkerStatus = WK_FILE_WORKER_READY;
    levelKeyPresent = 1;
    levelValue = 0x100;
    driverFile = "level.sys";

    /* The value's query fails: not loaded, told nothing. */
    levelQueryError = WK_ERROR_GEN_FAILURE;
    node = filterNode("MODEL\\LEVEL\\1");
    debugText[0] = 0;
    filterStart(node, WK_CR_FAILURE);
    CHECK(maps == mapped && addDevices == adds && levelQueries == 1 && levelCloses == levelOpens);
    CHECK(strstr(debugText, "level.sys: WdmLevel cannot be read (error 31): not loaded") != NULL);
    filterEnd(node);
    levelQueryError = WK_ERROR_SUCCESS;

    /* The key cannot be opened, the native worker running: the same. */
    levelOpenError = WK_ERROR_LOCK_FAILED;
    node = filterNode("MODEL\\LEVEL\\2");
    debugText[0] = 0;
    filterStart(node, WK_CR_FAILURE);
    CHECK(maps == mapped && addDevices == adds && levelQueries == 1);
    CHECK(strstr(debugText, "level.sys: WdmLevel cannot be read (error 167): not loaded") != NULL);
    CHECK(strstr(debugText, "start deferred") == NULL);
    filterEnd(node);
    levelOpenError = WK_ERROR_SUCCESS;

    /* No software key from CONFIGMG and its Driver binding unreadable (not
     * absent): the same, the image never mapped. */
    nodeKeyError = WK_CR_FAILURE;
    driverReadError = WK_CR_BUFFER_SMALL;
    node = filterNode("MODEL\\LEVEL\\8");
    debugText[0] = 0;
    filterStart(node, WK_CR_FAILURE);
    CHECK(maps == mapped && addDevices == adds);
    CHECK(stackLine(": WdmLevel key: CM_Read_Registry_Value Driver 0000001a") && !strstr(debugText, "MODEL\\LEVEL"));
    CHECK(strstr(debugText, "level.sys: WdmLevel cannot be read (error 31): not loaded") != NULL);
    filterEnd(node);
    driverReadError = WK_CR_SUCCESS;

    /* The retail fallback (no software key from CONFIGMG, no Driver from
     * it) finding a Driver value in Enum that names no key: a failure, not
     * an absence; the image never mapped. */
    nodeKeyError = WK_CR_NO_REGISTRY_HANDLE;
    enumDriver = "..\\x";
    enumDriverBytes = sizeof("..\\x");
    enumDriverType = 1;
    enumOpenError = WK_ERROR_SUCCESS;
    node = filterNode("MODEL\\FILTERS\\19");
    debugText[0] = 0;
    filterStart(node, WK_CR_FAILURE);
    CHECK(maps == mapped && addDevices == adds);
    CHECK(strstr(debugText, "level.sys: WdmLevel cannot be read (error 31): not loaded") != NULL);
    filterEnd(node);
    {
        /* ... and one too long for the binding's buffer (ERROR_MORE_DATA):
         * the same, never taken for the WdmLevel's own length error. */
        static char longBinding[160];
        memset(longBinding, 'A', sizeof(longBinding) - 1);
        longBinding[5] = '\\';
        enumDriver = longBinding;
        enumDriverBytes = sizeof(longBinding);
        node = filterNode("MODEL\\FILTERS\\19");
        debugText[0] = 0;
        filterStart(node, WK_CR_FAILURE);
        CHECK(maps == mapped && addDevices == adds);
        CHECK(strstr(debugText, "level.sys: WdmLevel cannot be read (error 31): not loaded") != NULL);
        filterEnd(node);
    }
    enumDriver = NULL;
    nodeKeyError = WK_CR_SUCCESS;
    levelOpenError = WK_ERROR_LOCK_FAILED;

    /* Locked before the native worker runs: the start waits for it, then
     * the value is read and the image linked at 1.0. */
    fileWorkerStatus = WK_FILE_WORKER_PENDING;
    node = filterNode("MODEL\\LEVEL\\3");
    debugText[0] = 0;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(stackLine(": start deferred for WdmLevel (ERROR_LOCK_FAILED)") && !strstr(debugText, "MODEL\\LEVEL"));
    CHECK(maps == mapped && addDevices == adds);
    levelOpenError = WK_ERROR_SUCCESS;
    expectMapLevel = 0x100;
    setFileWorkerStatus(WK_FILE_WORKER_READY);
    drain();
    expectMapLevel = 0;
    CHECK(stackLine(": resuming deferred start") && !strstr(debugText, "MODEL\\LEVEL"));
    CHECK(strstr(debugText, "level.sys: told WDM 100 by its WdmLevel (the host reports 600)") != NULL);
    CHECK(maps == mapped + 1 && addDevices == adds + 1 && imageLevelNow == 0);
    CHECK(levelCloses == levelOpens - 2);  /* two failed opens */

    /* Another devnode of the same image with no value asks for 6.00: refused,
     * never given the first use's binding; with the same value it shares it. */
    levelKeyPresent = 0;
    other = filterNode("MODEL\\LEVEL\\4");
    debugText[0] = 0;
    filterStart(other, WK_CR_FAILURE);
    CHECK(maps == mapped + 1 && addDevices == adds + 1);
    CHECK(strstr(debugText, "level.sys: bound to WDM level 100 at its first load, asked for 600 here: not shared") != NULL);
    filterEnd(other);
    levelKeyPresent = 1;
    levelType = 1;  /* REG_SZ: ignored, so 6.00 again */
    other = filterNode("MODEL\\LEVEL\\5");
    debugText[0] = 0;
    filterStart(other, WK_CR_FAILURE);
    CHECK(strstr(debugText, "level.sys: WdmLevel is not a four-byte REG_DWORD or REG_BINARY: ignored") != NULL &&
        strstr(debugText, "asked for 600 here: not shared") != NULL);
    filterEnd(other);
    levelType = 4;
    other = filterNode("MODEL\\LEVEL\\6");
    filterStart(other, WK_CR_SUCCESS);
    CHECK(maps == mapped + 1 && addDevices == adds + 2);
    filterEnd(other);
    levelType = 3;  /* the REG_BINARY of a Windows 95 INF: the same 1.0 */
    other = filterNode("MODEL\\LEVEL\\7");
    filterStart(other, WK_CR_SUCCESS);
    CHECK(maps == mapped + 1 && addDevices == adds + 3);
    filterEnd(other);
    levelType = 4;
    filterEnd(node);
    CHECK(levelCloses == levelOpens - 3);  /* and the absent key */
    driverFile = "model.sys";
}

static void deviceFilterCases(void)
{
    static const char one[] = "afilter.sys\0bfilter.sys\0";
    static const char single[] = "dfilter.sys";           /* REG_SZ: one NUL */
    static const char multi[] = "efilter.sys\0";          /* with the list's NUL */
    static const char classOne[] = "cfilter.sys\0";
    static const char padded[140] = "afilter.sys\0";       /* longer than the first buffer */
    static const char nuls[2] = { 0, 0 };
    static const char broken[] = "cfilter.sys\0broken";
    static const char noAdd[] = "afilter.sys\0gfilter.sys\0";
    static const char noEntry[] = "afilter.sys\0hfilter.sys\0";
    static const char dups[] = "afilter.sys\0afilter.sys\0";
    static const char upperCase[] = "AFILTER.SYS\0";
    static const char function[] = "model.sys\0";
    WK_DEVNODE node;
    unsigned starts, removes;
    int opens;
    WK_TREE local;

    /* The controller of retail Windows 95: CM_Get_DevNode_Key fails for its
     * software key, so it has no class key, and starts with no class filters. */
    node = filterNode("MODEL\\FILTERS\\1");
    nodeKeyError = WK_CR_FAILURE;
    debugText[0] = 0;
    opens = classOpens;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "F") && classOpens == opens);
    CHECK(strstr(debugText, ": software key: CM_Get_DevNode_Key 00000013") &&
        strstr(debugText, ": software key: CM_Read_Registry_Value Driver 00000025"));
    filterEnd(node);
    node = filterNode("MODEL\\FILTERS\\2");
    filterValues[0] = classOne;     /* device lower: c */
    filterBytes[0] = sizeof(classOne);
    filterValues[1] = noAdd;        /* class values, never read */
    filterBytes[1] = sizeof(noAdd);
    starts = filterStarts;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "cF") && filterStarts == starts + 1 && classOpens == opens);
    filterEnd(node);
    nodeKeyError = WK_CR_SUCCESS;

    /* Retail Windows 95 gives a root-enumerated devnode no software key: the
     * driver key is the class named by its Driver value, and a device with
     * no such value has none. */
    {
        NTSTATUS (NTAPI *open)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE))WkLoaderLookupTest("IoOpenDeviceRegistryKey");
        HANDLE key;
        node = filterNode("MODEL\\FILTERS\\15");
        filterValues[0] = classOne;
        filterBytes[0] = sizeof(classOne);
        nodeKeyError = WK_CR_FAILURE;
        nodeDriver = "MODEL\\9900";
        filterStart(node, WK_CR_SUCCESS);
        CHECK(!strcmp(addOrder, "cF"));
        keyPath[0] = 0;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, KEY_WRITE, &key) == STATUS_NOT_IMPLEMENTED && keyAccessSeen == KEY_WRITE);
        CHECK(!strcmp(keyPath, "System\\CurrentControlSet\\Services\\Class\\MODEL\\9900"));
        nodeDriver = "..\\x";
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        nodeDriver = NULL;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        nodeKeyError = WK_CR_SUCCESS;
        keyPath[0] = 0;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_NOT_IMPLEMENTED);
        CHECK(!strcmp(keyPath, "System\\CurrentControlSet\\Services\\Class\\MODEL\\0000"));
        filterEnd(node);
    }

    /* The retail trace: CM cannot see Driver, but Enum still contains it. */
    {
        static const char link[] = "MODEL\\9900";
        static const char enumFilter[] = "kfilter.sys\0";
        char oversized[101];
        NTSTATUS (NTAPI *open)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE))WkLoaderLookupTest("IoOpenDeviceRegistryKey");
        NTSTATUS (NTAPI *property)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG))WkLoaderLookupTest("IoGetDeviceProperty");
        HANDLE key;
        WCHAR binding[sizeof(link)];
        ULONG needed, i;
        int attempts, queries, reads;

        node = filterNode("MODEL\\FILTERS\\19");
        nodeKeyError = WK_CR_NO_REGISTRY_HANDLE;
        enumDriver = link;
        enumDriverBytes = sizeof(link);
        enumDriverType = 1;    /* REG_SZ */
        filterValues[1] = enumFilter;
        filterBytes[1] = sizeof(enumFilter);
        filterStart(node, WK_CR_SUCCESS);
        CHECK(!strcmp(addOrder, "kF") && enumEntryCalls == 1);
        CHECK(enumOpens > 0 && enumOpens == enumCloses);
        opens = enumOpens;
        keyPath[0] = 0;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, KEY_WRITE, &key) == STATUS_NOT_IMPLEMENTED && keyAccessSeen == KEY_WRITE);
        CHECK(!strcmp(keyPath, "System\\CurrentControlSet\\Services\\Class\\MODEL\\9900"));
        CHECK(enumOpens == opens + 1 && enumOpens == enumCloses);
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, 0, NULL, &needed) == STATUS_BUFFER_TOO_SMALL);
        CHECK(needed == sizeof(binding));
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, sizeof(binding), binding, &needed) == STATUS_SUCCESS);
        CHECK(needed == sizeof(binding));
        for (i = 0; i < sizeof(link); ++i) CHECK(binding[i] == (WCHAR)link[i]);
        CHECK(enumOpens == opens + 3 && enumOpens == enumCloses);
        CHECK(property(filterPdo, DevicePropertyClassGuid, sizeof(binding), binding, &needed) ==
              STATUS_INVALID_DEVICE_REQUEST);

        attempts = enumAttempts;
        nodeDriver = "MODEL\\0000";
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, sizeof(binding), binding, &needed) == STATUS_SUCCESS);
        CHECK(binding[6] == '0');
        nodeDriver = NULL;
        nodeKeyError = WK_CR_FAILURE;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        nodeKeyError = WK_CR_NO_SUCH_VALUE;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, sizeof(binding), binding, &needed) == STATUS_INVALID_DEVICE_REQUEST);
        nodeKeyError = WK_CR_NO_REGISTRY_HANDLE;
        driverReadError = WK_CR_BUFFER_SMALL;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        driverReadError = WK_CR_SUCCESS;
        local = WkTreeCm95;
        local.DeviceFilters = 0;
        WkTree = &local;
        reads = driverReads;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(driverReads == reads);
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, sizeof(binding), binding, &needed) == STATUS_INVALID_DEVICE_REQUEST);
        WkTree = &WkTreeCm95;
        CHECK(enumAttempts == attempts);

        opens = enumOpens;
        queries = enumQueries;
        enumOpenError = WK_ERROR_FILE_NOT_FOUND;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(enumAttempts == attempts + 1 && enumOpens == opens && enumCloses == opens && enumQueries == queries);
        enumOpenError = WK_ERROR_SUCCESS;
        fullDeviceId = 1;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(enumAttempts == attempts + 2 && enumOpens == opens && enumCloses == opens);
        fullDeviceId = 0;

        memset(oversized, 'X', sizeof(oversized));
        memcpy(oversized, "MODEL\\", 6);
        oversized[sizeof(oversized) - 1] = 0;
        enumDriver = oversized;
        enumDriverBytes = sizeof(oversized);
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(enumQueries == queries + 1 && enumOpens == opens + 1 && enumOpens == enumCloses);
        enumDriver = link;
        enumDriverBytes = sizeof(link);
        enumDriverType = 3;    /* REG_BINARY */
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        enumDriverType = 1;
        enumDriverBytes = sizeof(link) - 1;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        enumDriver = "..\\0000";
        enumDriverBytes = sizeof("..\\0000");
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(property(filterPdo, DevicePropertyDriverKeyName, sizeof(binding), binding, &needed) == STATUS_INVALID_DEVICE_REQUEST);
        enumDriver = NULL;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(enumOpens == enumCloses);
        nodeKeyError = WK_CR_SUCCESS;
        filterEnd(node);
    }

    /* Each type of value, a device list longer than the first buffer, the
     * class value of another type. */
    node = filterNode("MODEL\\FILTERS\\3");
    filterValues[0] = padded;
    filterBytes[0] = sizeof(padded);
    filterType[0] = 3;
    filterValues[1] = classOne;
    filterBytes[1] = sizeof(classOne);
    filterType[1] = 1;
    filterValues[2] = single;
    filterBytes[2] = sizeof(single);
    filterType[2] = 1;
    filterValues[3] = multi;
    filterBytes[3] = sizeof(multi);
    filterType[3] = 3;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "acFde"));
    CHECK(WkPnpDevnodeHostedBy(node, modelDriver));
    CHECK(WkPnpDevnodeHostedBy(node, filterPdo->AttachedDevice->DriverObject));
    CHECK(WkPnpDevnodeHostedBy(node, WvIoGetAttachedDevice(filterPdo)->DriverObject));
    CHECK(!WkPnpDevnodeHostedBy((WK_DEVNODE)-1, modelDriver));
    filterEnd(node);
    CHECK(!WkPnpDevnodeHostedBy(node, modelDriver));
    node = filterNode("MODEL\\FILTERS\\4");
    filterValues[0] = one;
    filterBytes[0] = sizeof(one);
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "abF"));
    filterEnd(node);

    /* Empty values are empty lists. */
    node = filterNode("MODEL\\FILTERS\\5");
    filterValues[0] = one;
    filterBytes[0] = 0;
    filterValues[1] = nuls;
    filterBytes[1] = sizeof(nuls);
    filterValues[2] = nuls;
    filterBytes[2] = 1;
    filterType[2] = 1;
    filterValues[3] = nuls;
    filterBytes[3] = 0;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "F"));
    filterEnd(node);

    /* The class key exists and holds one of the two values. */
    node = filterNode("MODEL\\FILTERS\\6");
    filterValues[1] = classOne;
    filterBytes[1] = sizeof(classOne);
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "cF"));
    filterEnd(node);

    /* A device value of a type no list has, and a malformed class list,
     * stop the assembly before any AddDevice. */
    node = filterNode("MODEL\\FILTERS\\7");
    filterValues[0] = one;
    filterBytes[0] = sizeof(one);
    filterType[0] = 4;
    starts = filterStarts;
    filterStart(node, WK_CR_FAILURE);
    CHECK(!addOrder[0] && filterStarts == starts);
    filterEnd(node);
    node = filterNode("MODEL\\FILTERS\\8");
    filterValues[1] = broken;
    filterBytes[1] = sizeof(broken) - 1;
    filterStart(node, WK_CR_FAILURE);
    CHECK(!addOrder[0] && filterStarts == starts);
    filterEnd(node);

    /* A missing AddDevice unwinds what attached before it. A failed
     * DriverEntry prevents any attachment. */
    node = filterNode("MODEL\\FILTERS\\9");
    filterValues[0] = noAdd;
    filterBytes[0] = sizeof(noAdd);
    removes = filterRemoves;
    filterStart(node, WK_CR_FAILURE);
    CHECK(!strcmp(addOrder, "a") && filterStarts == starts && filterRemoves == removes + 1);
    CHECK(WvIoGetAttachedDevice(filterPdo) == filterPdo);
    filterEnd(node);
    node = filterNode("MODEL\\FILTERS\\10");
    filterValues[0] = noEntry;
    filterBytes[0] = sizeof(noEntry);
    removes = filterRemoves;
    filterStart(node, WK_CR_FAILURE);
    CHECK(!addCount && filterStarts == starts && filterRemoves == removes);
    filterEnd(node);

    /* A name listed twice, in another case, or the function driver itself,
     * is attached once. */
    node = filterNode("MODEL\\FILTERS\\11");
    filterValues[0] = dups;
    filterBytes[0] = sizeof(dups);
    filterValues[1] = upperCase;
    filterBytes[1] = sizeof(upperCase);
    filterValues[2] = function;
    filterBytes[2] = sizeof(function);
    starts = filterStarts;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "aF") && filterStarts == starts + 1);
    filterEnd(node);

    /* A tree that holds no filter lists, and a copy of Windows 95's that does. */
    local = WkTreeCm95;
    WkTree = &local;
    local.DeviceFilters = 0;
    node = filterNode("MODEL\\FILTERS\\12");
    filterValues[0] = one;
    filterBytes[0] = sizeof(one);
    opens = classOpens;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "F") && classOpens == opens);
    filterEnd(node);
    local.DeviceFilters = 1;
    node = filterNode("MODEL\\FILTERS\\13");
    filterValues[0] = one;
    filterBytes[0] = sizeof(one);
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "abF"));
    filterEnd(node);
    WkTree = &WkTreeCm95;

    /* The PDO was deleted by another while the node was stopped: no restart,
     * and the filters are told to go, the PDO is not touched after. */
    node = filterNode("MODEL\\FILTERS\\14");
    filterValues[0] = classOne;
    filterBytes[0] = sizeof(classOne);
    starts = filterStarts;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "cF") && filterStarts == starts + 1);
    CHECK(config_(node, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    WvIoDeleteDevice(filterPdo);
    filterStart(node, WK_CR_FAILURE);
    CHECK(filterStarts == starts + 1);
    removes = filterRemoves;
    CHECK(config_(node, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
    CHECK(filterRemoves == removes + 1);

    /* Another failure to open the class key is no class key, and more names
     * in one list than a stack takes are refused before any AddDevice. */
    node = filterNode("MODEL\\FILTERS\\16");
    filterValues[0] = classOne;
    filterBytes[0] = sizeof(classOne);
    filterValues[1] = classOne;
    filterBytes[1] = sizeof(classOne);
    openError = 5;
    opens = classOpens;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(!strcmp(addOrder, "cF") && classOpens == opens);
    filterEnd(node);
    openError = 0;
    {
        static char many[32 * 12 + 1];
        unsigned i;
        for (i = 0; i < 32; ++i) memcpy(many + i * 12, "afilter.sys", 12);
        node = filterNode("MODEL\\FILTERS\\17");
        filterValues[0] = many;
        filterBytes[0] = sizeof(many);
        starts = filterStarts;
        filterStart(node, WK_CR_FAILURE);
        CHECK(!addOrder[0] && filterStarts == starts);
        filterEnd(node);
    }

    /* 31 distinct filters in all succeed; one more, from the class, fails
     * before attaching any of them. */
    {
        static char thirty[31 * 16 + 1];
        unsigned i, at = 0;
        for (i = 0; i < 31; ++i) at += (unsigned)sprintf(thirty + at, "a%02ufilter.sys", i) + 1;
        node = filterNode("MODEL\\FILTERS\\19");
        filterValues[0] = thirty;
        filterBytes[0] = at;
        starts = filterStarts;
        filterStart(node, WK_CR_SUCCESS);
        CHECK(strlen(addOrder) == 32 && addOrder[31] == 'F' && filterStarts == starts + 31);
        filterEnd(node);
        node = filterNode("MODEL\\FILTERS\\20");
        filterValues[0] = thirty;
        filterBytes[0] = at;
        filterValues[1] = classOne;
        filterBytes[1] = sizeof(classOne);
        removes = filterRemoves;
        starts = filterStarts;
        filterStart(node, WK_CR_FAILURE);
        CHECK(!addCount && filterStarts == starts && filterRemoves == removes);
        filterEnd(node);
    }

    /* A Driver value that is not <class>\<instance> gives no software key,
     * and the Windows 3.x tree takes none from it. */
    {
        static const char *const bad[] = { "MODEL", "MODEL\\", "\\0000", "MODEL\\0000\\x" };
        NTSTATUS (NTAPI *open)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE) =
            (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE))WkLoaderLookupTest("IoOpenDeviceRegistryKey");
        HANDLE key;
        unsigned i;
        node = filterNode("MODEL\\FILTERS\\18");
        nodeKeyError = WK_CR_FAILURE;
        filterValues[0] = classOne;     /* a filter, so that filterPdo is the node's PDO */
        filterBytes[0] = sizeof(classOne);
        filterStart(node, WK_CR_SUCCESS);
        CHECK(filterPdo && !strcmp(addOrder, "cF"));
        nodeDriver = "MODEL\\0000";
        keyPath[0] = 0;
        CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_NOT_IMPLEMENTED);
        CHECK(!strcmp(keyPath, "System\\CurrentControlSet\\Services\\Class\\MODEL\\0000"));
        for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
            nodeDriver = bad[i];
            debugText[0] = 0;
            CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
            CHECK(strstr(debugText, "software key: Driver value") && strstr(debugText, "has no software key"));
        }
        {
            WK_TREE local = WkTreeCm95;
            local.DeviceFilters = 0;     /* Windows 3.x's tree: no such fallback */
            WkTree = &local;
            nodeDriver = "MODEL\\0000";
            keyPath[0] = 0;
            CHECK(open(filterPdo, PLUGPLAY_REGKEY_DRIVER, 0, &key) == STATUS_INVALID_DEVICE_REQUEST);
            CHECK(!keyPath[0]);
            WkTree = &WkTreeCm95;
        }
        nodeDriver = NULL;
        nodeKeyError = WK_CR_SUCCESS;
        filterEnd(node);
    }
}

static WK_CONFIGRET foreignConfig(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
{
    (void)function; (void)subFunction; (void)devnode; (void)refData; (void)flags;
    return WK_CR_DEFAULT;
}

static void devloaderPremark(void)
{
    WK_DEVNODE node = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_05&FUNC_00", 0);
    DEVNODE_ *d = dn(node);
    unsigned long ownRef;

    cmVersion = 0x040a;
    d->PremarkRegistry = 1;
    d->Status = WK_DN_DRIVER_LOADED;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*wdmkit";
    d->DevLoader[WK_CM_REGISTRY_HARDWARE] = "*NTKERN";
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DevLoader[WK_CM_REGISTRY_HARDWARE] = "*WDMKIT";
    d->DevLoaderType[WK_CM_REGISTRY_HARDWARE] = 3;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DevLoader[WK_CM_REGISTRY_HARDWARE] = NULL;
    d->LoaderReadFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->LoaderReadFails = 0;
    d->DriverRefReadFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DriverRefReadFails = 0;
    d->DriverRefUnwritten = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DriverRefUnwritten = 0;
    d->StatusReadFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->StatusReadFails = 0;
    d->DeviceVxDsReadFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DeviceVxDsReadFails = 0;

    d->Handler = foreignConfig;
    d->DeviceVxDsType[WK_CM_REGISTRY_SOFTWARE] = 1;  /* REG_SZ */
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DeviceVxDsType[WK_CM_REGISTRY_SOFTWARE] = 7;  /* REG_MULTI_SZ */
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DeviceVxDsType[WK_CM_REGISTRY_SOFTWARE] = 0;
    d->DeviceVxDsType[WK_CM_REGISTRY_HARDWARE] = 3;  /* REG_BINARY */
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->DeviceVxDsType[WK_CM_REGISTRY_HARDWARE] = 0;
    d->Ref = 99;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->Ref = 0;
    d->Status |= WK_DN_DISABLEABLE;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->Status = WK_DN_DRIVER_LOADED | WK_DN_REMOVABLE;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->Status = WK_DN_DRIVER_LOADED | WK_DN_STARTED;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(d->Handler == foreignConfig && d->Registrations == 0);
    d->Handler = NULL;
    d->Status = WK_DN_DRIVER_LOADED;

    d->NoNtDriver = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->NoNtDriver = 0;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DRIVER) == WK_CR_FAILURE);
    CHECK(d->Registrations == 0);

    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    if (!d->Handler) { CHECK(d->Handler != NULL); return; }
    ownRef = d->Ref;
    CHECK(d->Status == (WK_DN_DRIVER_LOADED | WK_DN_DISABLEABLE | WK_DN_REMOVABLE));
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Registrations == 1 && d->Ref == ownRef);
    d->Ref = 99;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(d->Registrations == 1 && d->Ref == 99);
    d->Ref = ownRef;
    d->Status &= ~WK_DN_DRIVER_LOADED;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Registrations == 1 && d->Ref == ownRef);
    d->Status |= WK_DN_DRIVER_LOADED;
    d->PremarkRegistry = 0;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    WkPnpInitComplete();
    drain();
    CHECK(maps == 1 && entries == 1 && fdoCount == 1);
    if (fdoCount) CHECK(ext(fdos[0])->Counts[IRP_MN_START_DEVICE] == 1);

    node = newDevnode("MODEL\\SECOND\\0", 0);
    d = dn(node);
    cmVersion = 0x045a;
    d->PremarkRegistry = 1;
    d->Status = WK_DN_DRIVER_LOADED;
    d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*NTKERN";
    d->DevLoader[WK_CM_REGISTRY_HARDWARE] = "*WDMKIT";
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Registrations == 1);

    node = newDevnode("MODEL\\RETRY\\0", 0);
    d = dn(node);
    d->PremarkRegistry = 1;
    d->DevLoader[WK_CM_REGISTRY_SOFTWARE] = "*WDMKIT";
    d->Status = WK_DN_DRIVER_LOADED;
    d->RegisterFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(!d->Handler && d->Registrations == 1);
    d->RegisterFails = 0;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Handler && d->Registrations == 2);
    CHECK(bindingOpens == bindingCloses);

    node = newDevnode("MODEL\\LOADDRIVER\\0", 0);
    d = dn(node);
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DRIVER) == WK_CR_SUCCESS);
    CHECK(d->Handler && d->Registrations == 1);
}

static void devloaderWin95(void)
{
    WK_DEVNODE node = newDevnode("MODEL\\WIN95\\0", 0);
    DEVNODE_ *d = dn(node);
    d->PremarkRegistry = 1;
    d->DevLoader[WK_CM_REGISTRY_HARDWARE] = "*WDMKIT";
    d->Handler = foreignConfig;
    d->Status = WK_DN_DRIVER_LOADED;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(d->Handler == foreignConfig && d->Registrations == 0);
    cmVersion = 0x0409;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    CHECK(d->Handler == foreignConfig && d->Registrations == 0);
    cmVersion = 0x0400;
    d->StatusReadFails = 1;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Handler != foreignConfig && d->Registrations == 1);
    d->StatusReadFails = 0;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_FAILURE);
    d->Status = 0;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(d->Registrations == 2 && d->DriverRefReads == 0 && bindingOpens == 0);
}

static void startQueueFailures(void)
{
    WK_DEVNODE node = newDevnode("MODEL\\STARTPROB\\QUEUE", 0);
    cmServiceCount = 0x7C;
    CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    poolFailAt = 1;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_OUT_OF_MEMORY);
    CHECK(problemCalls == 0);

    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 0 && entries == 0);
    poolFailAt = 1;
    WkPnpInitComplete();
    drain();
    CHECK(problemCalls == 1 && dn(node)->Problem == 10 && entries == 0);
    WkPnpInitComplete();
    drain();
    CHECK(problemCalls == 1 && entries == 0);
}

static void deferredStartProblems(void)
{
    WK_TREE local = WkTreeCm95;
    static const char missing[] = "missing.sys\0";
    static const char filter[] = "afilter.sys\0";
    WK_DEVNODE node = filterNode("MODEL\\STARTPROB\\ASSEMBLY");
    WK_DEVNODE other = filterNode("MODEL\\STARTPROB\\IRP");
    unsigned long status, problem;
    cmServiceCount = 0x7C;
    filterValues[0] = missing;
    filterBytes[0] = sizeof(missing);
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_FAILURE);
    CHECK(problemCalls == 0 && !dn(node)->Problem);

    local.CallAtAppyTime = NULL;
    WkTree = &local;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    CHECK(problemCalls == 0);
    drain();
    CHECK(problemCalls == 1 && dn(node)->Problem == 10 && !dn(other)->Problem);

    filterValues[0] = filter;
    filterBytes[0] = sizeof(filter);
    failFilterStart = 1;
    CHECK(config_(other, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 2 && filterStarts == 1);
    CHECK(WkCmGetDevNodeStatus(&status, &problem, other, 0) == WK_CR_SUCCESS);
    CHECK((status & WK_DN_HAS_PROBLEM) && problem == 10);

    failFilterStart = 0;
    CHECK(config_(other, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 3 && filterStarts == 2);
    CHECK(WkCmGetDevNodeStatus(&status, &problem, other, 0) == WK_CR_SUCCESS);
    CHECK(!(status & WK_DN_HAS_PROBLEM) && problem == 0);
    CHECK(dn(node)->Problem == 10 && (dn(node)->Status & WK_DN_HAS_PROBLEM));

    /* The native manager may replace a problem between attempts. */
    dn(node)->Problem = 2;
    filterPdo = NULL;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 3 && filterStarts == 3);
    CHECK(WkCmGetDevNodeStatus(&status, &problem, node, 0) == WK_CR_SUCCESS);
    CHECK((status & WK_DN_HAS_PROBLEM) && problem == 2);
    WkTree = &WkTreeCm95;
}

static void replayedStartProblems(void)
{
    WK_DEVNODE node;
    int addsBefore = addDevices;

    vmmVersion = 0x0400;
    /* Expose the optional service in the model to observe the replay's report. */
    cmServiceCount = 0x7C;
    enumDriver = "MODEL\\9900";
    enumDriverBytes = (ULONG)strlen(enumDriver) + 1;
    enumDriverType = 1;
    node = filterNode("MODEL\\WORKER\\PROBLEM");
    deferredNode = node;
    fileWorkerStatus = WK_FILE_WORKER_PENDING;
    enumOpenError = WK_ERROR_LOCK_FAILED;
    filterStart(node, WK_CR_SUCCESS);
    CHECK(problemCalls == 0 && addDevices == addsBefore);

    setFileWorkerStatus(WK_FILE_WORKER_READY);
    drain();
    CHECK(problemCalls == 1 && addDevices == addsBefore);
    CHECK(dn(node)->Problem == WK_CM_PROB_FAILED_START && (dn(node)->Status & WK_DN_HAS_PROBLEM));

    setFileWorkerStatus(WK_FILE_WORKER_PENDING);
    filterStart(node, WK_CR_SUCCESS);
    CHECK(problemCalls == 1 && addDevices == addsBefore);
    enumOpenError = WK_ERROR_SUCCESS;
    setFileWorkerStatus(WK_FILE_WORKER_READY);
    drain();
    CHECK(problemCalls == 2 && addDevices == addsBefore + 1);
    CHECK(dn(node)->Problem == WK_CM_PROB_NONE && !(dn(node)->Status & WK_DN_HAS_PROBLEM));
    filterEnd(node);

    node = filterNode("MODEL\\WORKER\\STALE");
    deferredNode = node;
    setFileWorkerStatus(WK_FILE_WORKER_PENDING);
    enumOpenError = WK_ERROR_LOCK_FAILED;
    filterStart(node, WK_CR_SUCCESS);
    dn(node)->OtherDriverRef = 1;
    setFileWorkerStatus(WK_FILE_WORKER_READY);
    drain();
    CHECK(problemCalls == 2 && addDevices == addsBefore + 1 && !dn(node)->Problem);
    dn(node)->OtherDriverRef = 0;
    filterEnd(node);
}

static void deferredStartProblemFallback(void)
{
    WK_TREE local = WkTreeCm95;
    static const char missing[] = "missing.sys\0";
    WK_DEVNODE node = filterNode("MODEL\\STARTPROB\\FALLBACK");
    local.CallAtAppyTime = NULL;
    WkTree = &local;
    filterValues[0] = missing;
    filterBytes[0] = sizeof(missing);
    cmServiceCount = 0x6D;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 0 && !dn(node)->Problem);
    CHECK(strstr(debugText, "deferred start failed, CONFIGMG problem reporting unavailable"));

    cmServiceCount = 0x7D;
    problemResult = WK_CR_FAILURE;
    CHECK(config_(node, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(problemCalls == 1 && !dn(node)->Problem);
    CHECK(strstr(debugText, "deferred start failed, Set_DevNode_Problem returned 00000013"));
    WkTree = &WkTreeCm95;
}

static void mediaPass(void)
{
    clockMs += 1010;
    drain();
}

static void mediaValue(WK_HKEY root, const char *path, const char *name, const char *want)
{
    WK_HKEY key;
    char data[64];
    ULONG type, bytes = sizeof(data);
    CHECK(mediaRegOpen(root, path, &key, FALSE) == WK_ERROR_SUCCESS);
    if (mediaRegOpen(root, path, &key, FALSE) != WK_ERROR_SUCCESS) return;
    CHECK(mediaRegQuery(key, name, &type, data, &bytes) == WK_ERROR_SUCCESS &&
          type == 1 && bytes == strlen(want) + 1 && !strcmp(data, want));
}

static WK_DEVNODE mediaChildOf(WK_DEVNODE parent)
{
    int i;
    for (i = 0; i < devnodeCount; ++i)
        if (devnodes[i].Parent == parent && !devnodes[i].Removed && isMediaId(devnodes[i].Id))
            return (WK_DEVNODE)(i + 1);
    return 0;
}

static VOID NTAPI scanNativeThenMedia(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    /* The native scan found no work, but still queued the media callback. */
    CHECK(!WkPnpTestServeNativeScan());
}

static void mediaCases(void)
{
    WK_DEVNODE root, parent, wave, other, stale;
    PDEVICE_OBJECT f[3];
    WK_HKEY settings, foreign, key, journal;
    unsigned registrations, deleted, i, locks;
    int attempts;
    ULONG enabled = 1;
    unsigned long oldRef;
    char path[130], unpluggedId[sizeof(dn(wave)->Id)];
    struct { WK_AUDIO_REQUEST R; WK_AUDIO_PIN Pins[4]; } io = {0};

    mediaTest = TRUE;
    /* The sound setting is not read while a worker is owed; the worker's
     * first run and its refusal each wake the reading (record 0021, 3.5). */
    for (i = 0; i < 2; ++i) {
        WkPnpAudioForgetPolicy();
        setFileWorkerStatus(WK_FILE_WORKER_PENDING);
        mediaPass();
        CHECK(!WkPnpAudioPolicy());
        setFileWorkerStatus(i ? WK_FILE_WORKER_ABSENT : WK_FILE_WORKER_READY);
        drain();
        CHECK(WkPnpAudioPolicy() != NULL);
    }
    setFileWorkerStatus(WK_FILE_WORKER_READY);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ROOT, &settings) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0000", &foreign) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(foreign, "Driver", 1, "foreign.drv", 12) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(settings, "Enabled", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    /* The audio settings (record 0181, section 4.1): one out of range, one
     * set, and Best on a processor that does not get it. */
    WkPnpAudioForgetPolicy();
    CHECK(!WkPnpAudioPolicy());
    enabled = 7;
    CHECK(WkPlatRegSetValue(settings, "VolumeControl", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    enabled = 2;
    CHECK(WkPlatRegSetValue(settings, "SoftwareMixer", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(settings, "RateConversionQuality", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    enabled = 1;
    stale = newDevnode(MEDIA_TEST_ID "00100000", 0);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100000", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "DeviceDesc", 1, "Existing", 9) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_JOURNAL, &journal) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "unexpected-name", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0003", 1, "invalid", 8) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0001", 1, dn(stale)->Id, strlen(dn(stale)->Id) + 1) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, dn(stale)->Id, strlen(dn(stale)->Id) + 1) == WK_ERROR_SUCCESS);
    /* Crash after reserving the ID and creating the empty hardware key. */
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100001", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0002", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0002", 1, MEDIA_TEST_ID "00100001",
                            sizeof(MEDIA_TEST_ID "00100001")) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, MEDIA_TEST_ID "00100001",
                            sizeof(MEDIA_TEST_ID "00100001")) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95EnumReserved", 1, MEDIA_TEST_ID "00100001",
                            sizeof(MEDIA_TEST_ID "00100001")) == WK_ERROR_SUCCESS);
    startController(&root, f, 0);
    parent = childOf(root);
    dn(parent)->Status |= WK_DN_STARTED;
    i = mediaIdReads;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_ENUMERATOR) == WK_CR_DEFAULT);
    CHECK(mediaIdReads == i);
    mediaPdo = ext(f[1])->Lower;
    mediaPass();
    CHECK(!mediaChildOf(parent));  /* no eligible pins at start */
    {
        const WK_AUDIO_POLICY *policy = WkPnpAudioPolicy();
        WK_AUDIO_POLICY reply;
        ULONG returned = 0;
        WK_DIOC control = {0};
        CHECK(policy && policy->Version == 1 && policy->VolumeControl == 1 && policy->SoftwareMixer == 2 &&
              policy->QualitySetting == 2 && policy->Quality == 2 && policy->BestAllowed);
        /* Read once: a change waits for the next start of Windows. */
        CHECK(WkPlatRegSetValue(settings, "SoftwareMixer", 4, &returned, sizeof(returned)) == WK_ERROR_SUCCESS);
        control.Out = (ULONG_PTR)&reply;
        control.OutBytes = sizeof(reply) - 1;
        control.Returned = (ULONG_PTR)&returned;
        CHECK(!WkAudioPolicyControl(&control) && !returned);
        ++control.OutBytes;
        CHECK(WkAudioPolicyControl(&control) && returned == sizeof(reply) && reply.SoftwareMixer == 2);
    }
    {
        ULONG bytes = 0, type;
        CHECK(mediaRegQuery(journal, "unexpected-name", &type, NULL, &bytes) == WK_ERROR_FILE_NOT_FOUND);
        CHECK(mediaRegQuery(journal, "0002", &type, NULL, &bytes) == WK_ERROR_FILE_NOT_FOUND);
    }
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100001", &key, FALSE) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0002", &key, FALSE) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(dn(stale)->Removed && mediaKeyDeletes == 3 && mediaQueries == 1);
    mediaValue(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100000", "DeviceDesc", "Existing");
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", &key, FALSE) == WK_ERROR_FILE_NOT_FOUND);

    mediaDirections = 1 << WK_AUDIO_WAVE_OUT;
    mediaSetupFail = mediaKeyVeto = TRUE;
    WkPnpAudioChanged();
    clockMs += 1010;
    {
        KDPC scan;
        WvKeInitializeDpc(&scan, scanNativeThenMedia, NULL);
        WvKeInsertQueueDpc(&scan, NULL, NULL);
        WkSchedPass();
    }
    WkPnpSubmitNative();
    CHECK(appyCount == 1);
    deliverAppy();
    drain();
    /* A second look at the presentations: the settings stay as first read. */
    CHECK(WkPnpAudioPolicy()->SoftwareMixer == 2);
    CHECK(!mediaChildOf(parent) && mediaQueries == 2 && mediaKeyDeletes == 3);
    mediaValue(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00000001", "Driver", "MEDIA\\0001");
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", &key, FALSE) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "Abandoned", 1, "old", 4) == WK_ERROR_SUCCESS);
    mediaSetupFail = mediaKeyVeto = FALSE;
    mediaWithholdStart = TRUE;
    CHECK(!mediaLoaderLoaded);
    mediaPass();
    wave = mediaChildOf(parent);
    CHECK(wave && mediaLoaderLoaded && mediaRegisters == 1 && mediaKeyDeletes >= 5);
    /* The retry can reuse the slot only once the old subtree is gone. */
    if (wave) {
        ULONG type, bytes = 0;
        CHECK(!strcmp(dn(wave)->MediaLink, "MEDIA\\0001"));
        CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", &key, FALSE) == WK_ERROR_SUCCESS);
        CHECK(mediaRegQuery(key, "Abandoned", &type, NULL, &bytes) == WK_ERROR_FILE_NOT_FOUND);
    }
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00000001", &key, FALSE) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(strstr(debugText, "create child") && strstr(debugText, "setup child"));
    if (!wave) return;
    oldRef = dn(wave)->Ref;
    CHECK(!(dn(wave)->Status & WK_DN_STARTED));
    CHECK(timerDelay >= 500 && timerDelay <= 1000);
    for (i = 0; i < 4; ++i) mediaPass();
    attempts = appyAttempts;
    mediaPass();
    CHECK(appyAttempts == attempts && !appyCount && mediaChildOf(parent) == wave);
    mediaWithholdStart = FALSE;
    CHECK(dn(wave)->Handler(WK_CONFIG_START, 0, wave, oldRef, 0) == WK_CR_SUCCESS);
    dn(wave)->Status |= WK_DN_STARTED;
    snprintf(path, sizeof(path), "%s%s", MEDIA_TEST_CLASS, dn(wave)->MediaLink + 6);
    mediaValue(WK_HKEY_LOCAL_MACHINE, path, "DevLoader", "mmdevldr.vxd");
    mediaValue(WK_HKEY_LOCAL_MACHINE, path, "Driver", "*WDMKIT");
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &key, FALSE) == WK_ERROR_SUCCESS);
    mediaValue(WK_HKEY_LOCAL_MACHINE, path, "WkWinmm95Owner", dn(wave)->Id);
    mediaValue(key, "Drivers", "SubClasses", "wave,midi,mixer");
    mediaValue(key, "Drivers\\wave\\WDMWAV16.DRV", "Driver", "WDMWAV16.DRV");
    mediaValue(key, "Drivers\\midi\\WDMWAV16.DRV", "Description", "RDC WinWDM audio");
    mediaValue(key, "Drivers\\mixer\\WDMWAV16.DRV", "Driver", "WDMWAV16.DRV");
    locks = interruptLocks;
    CHECK(dn(wave)->Handler(WK_CONFIG_FILTER, 0, wave, oldRef, 0) == WK_CR_SUCCESS);
    CHECK(interruptLocks > locks);
    CHECK(dn(wave)->Handler(WK_CONFIG_ENUMERATE, 0, wave, oldRef, 0) == WK_CR_DEFAULT);

    io.R.Devnode = wave;
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_OK);
    io.R.Offset = sizeof(io.R);
    io.R.Length = sizeof(io.Pins);
    io.R.Header.Size = sizeof(io);
    --io.R.Length;
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_INVALID);
    ++io.R.Length;
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_OK &&
          io.R.Length == sizeof(WK_AUDIO_PIN) && io.Pins[0].Pin == WK_AUDIO_WAVE_OUT);

    /* The mixer class (section 5.1): its devices are the wave outputs, it
     * takes no other call, and it admits their levels without the wave class. */
    {
        ULONG op;
        io.R.Direction = WK_AUDIO_MIXER_CLASS;
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_STALE);
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_OK);
        io.R.Length = sizeof(io.Pins);
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_OK && io.R.Length == sizeof(WK_AUDIO_PIN) &&
              io.Pins[0].Pin == WK_AUDIO_WAVE_OUT);
        io.R.Pin = io.Pins[0];
        CHECK(!WkPnpMediaPin(&io.R) && !WkPnpMediaLevelPin(&io.R));
        io.R.Direction = WK_AUDIO_WAVE_OUT;
        CHECK(WkPnpMediaPin(&io.R) && WkPnpMediaLevelPin(&io.R));
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_EXIT, &io.R) == WK_AUDIO_OK);
        CHECK(!WkPnpMediaPin(&io.R) && WkPnpMediaLevelPin(&io.R));
        io.R.Direction = WK_AUDIO_MIXER_CLASS;
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_EXIT, &io.R) == WK_AUDIO_OK);
        io.R.Direction = WK_AUDIO_WAVE_OUT;
        CHECK(!WkPnpMediaLevelPin(&io.R));
        CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_OK);
        io.R.Direction = WK_AUDIO_MIXER_CLASS + 1;
        for (op = WK_VXD_AUDIO_INIT; op <= WK_VXD_AUDIO_EXIT; ++op)
            CHECK(WkPnpMediaCall(op, &io.R) == WK_AUDIO_INVALID);
        io.R.Direction = WK_AUDIO_WAVE_OUT;
        io.R.Length = sizeof(io.Pins);
    }

    mediaDirections |= 1 << WK_AUDIO_MIDI_OUT;
    mediaOpenStream = wave;
    WkPnpAudioChanged();
    mediaPass();
    CHECK(mediaChildOf(parent) == wave && !dn(wave)->Removed);
    mediaOpenStream = FALSE;
    WkPnpAudioChanged();
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount);
    mediaDirections = 1 << WK_AUDIO_WAVE_OUT;
    WkPnpAudioChanged();
    deliverAppy();
    CHECK(mediaChildOf(parent) == wave && !dn(wave)->Removed);

    mediaDirections |= 1 << WK_AUDIO_MIDI_OUT;
    removeResult = WK_CR_REMOVE_VETOED;
    WkPnpAudioChanged();
    mediaPass();
    CHECK(mediaChildOf(parent) == wave && !dn(wave)->Removed &&
          mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &key, FALSE) == WK_ERROR_SUCCESS);
    removeResult = WK_CR_SUCCESS;
    mediaPass();
    other = mediaChildOf(parent);
    CHECK(dn(wave)->Removed && other && other != wave);
    if (!other || other == wave) return;
    io.R.Direction = WK_AUDIO_MIDI_OUT;
    io.R.Devnode = other;
    io.R.Length = sizeof(io.Pins);
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_OK);
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_OK &&
          io.R.Length == sizeof(WK_AUDIO_PIN) && io.Pins[0].Pin == WK_AUDIO_MIDI_OUT);
    CHECK(WkPnpNewDevnode(other, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_DEFAULT);

    registrations = mediaRegisters;
    CHECK(config_(parent, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    mediaPass();
    CHECK(!mediaChildOf(parent));
    recycleDevnode = wave; /* MMSYSTEM has yet to send the old wave EXIT. */
    CHECK(config_(parent, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    mediaPass();
    CHECK(mediaRegisters <= registrations + 1 && mediaChildOf(parent) != wave);
    io.R.Devnode = wave;
    io.R.Direction = WK_AUDIO_WAVE_OUT;
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_STALE);
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_EXIT, &io.R) == WK_AUDIO_OK);
    mediaPass();
    wave = mediaChildOf(parent);
    CHECK(wave && mediaRegisters == registrations + 1);
    if (!wave) return;
    CHECK(dn(wave)->Handler(WK_CONFIG_START, 0, wave, oldRef, 0) == WK_CR_FAILURE);

    deleted = mediaKeyDeletes;
    CHECK(dn(wave)->Handler(WK_CONFIG_PRESHUTDOWN, 0, wave, dn(wave)->Ref, 0) == WK_CR_SUCCESS);
    io.R.Devnode = wave;
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_STALE);
    mediaPass();
    CHECK(!dn(wave)->Removed && mediaKeyDeletes == deleted);
    strcpy(unpluggedId, dn(wave)->Id);
    terminate(parent);
    CHECK(dn(wave)->Removed && mediaKeyDeletes == deleted);
    mediaPdo = NULL;
    mediaPass();
    CHECK(mediaKeyDeletes > deleted);
    snprintf(path, sizeof(path), "Enum\\%.120s", unpluggedId);
    CHECK(mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &key, FALSE) == WK_ERROR_FILE_NOT_FOUND);
    startController(&root, f, 0);
    parent = childOf(root);
    dn(parent)->Status |= WK_DN_STARTED;
    mediaPdo = ext(f[1])->Lower;
    WkPnpAudioChanged();
    mediaPass();
    CHECK(mediaChildOf(parent) && strcmp(dn(mediaChildOf(parent))->Id, unpluggedId));
    CHECK(WkPnpMediaCall(WK_VXD_AUDIO_INIT, &io.R) == WK_AUDIO_STALE);
    other = mediaChildOf(parent);
    mediaDirections ^= 1 << WK_AUDIO_MIDI_OUT;
    WkPnpAudioChanged();
    WkSchedPass();
    WkPnpSubmitNative();
    CHECK(appyCount);
    /* An OPEN can commit after submission and before appy time. */
    mediaOpenStream = other;
    CHECK(WkPlatRegDeleteValue(settings, "Enabled") == WK_ERROR_SUCCESS);
    deliverAppy();
    CHECK(other && mediaChildOf(parent) == other);
    mediaOpenStream = 0;
    WkPnpAudioChanged();
    mediaPass();
    CHECK(!mediaChildOf(parent));
    mediaValue(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0000", "Driver", "foreign.drv");
    CHECK(strstr(debugText, "replace child") && strstr(debugText, "key delete"));
}

/* A publication was interrupted after its journal value and before the
 * class owner marker, and the rollback never ran. A registry read
 * failure keeps the value for a retry; a slot that definitely carries
 * no marker for the journaled ID is left with any devnode, its value
 * alone is discarded, and another parent then publishes. */
static void mediaUnmarkedRecovery(void)
{
    WK_DEVNODE root, parent, stale, wave;
    PDEVICE_OBJECT f[3];
    WK_HKEY settings, journal, key;
    ULONG enabled = 1, type, bytes;

    mediaTest = TRUE;
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ROOT, &settings) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(settings, "Enabled", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    stale = newDevnode(MEDIA_TEST_ID "00100000", 0);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_JOURNAL, &journal) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0000", 1, dn(stale)->Id, strlen(dn(stale)->Id) + 1) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0000", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "Driver", 1, "kept.drv", 9) == WK_ERROR_SUCCESS);
    /* A slot whose marker names another presentation. */
    CHECK(WkPlatRegSetValue(journal, "0001", 1, dn(stale)->Id, strlen(dn(stale)->Id) + 1) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, MEDIA_TEST_ID "00100009",
                            sizeof(MEDIA_TEST_ID "00100009")) == WK_ERROR_SUCCESS);
    mediaOwnerReadFails = 1000;
    startController(&root, f, 0);
    parent = childOf(root);
    dn(parent)->Status |= WK_DN_STARTED;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_ENUMERATOR) == WK_CR_DEFAULT);
    mediaPdo = ext(f[1])->Lower;
    mediaDirections = 1 << WK_AUDIO_WAVE_OUT;
    mediaPass();
    CHECK(mediaOwnerReadFails < 1000 && strstr(debugText, "recovery journal incomplete"));
    CHECK(!strstr(debugText, "recovery journal complete"));
    CHECK(!mediaChildOf(parent));
    bytes = 0;
    CHECK(mediaRegQuery(journal, "0000", &type, NULL, &bytes) == WK_ERROR_SUCCESS);
    mediaOwnerReadFails = 0;
    WkPnpAudioChanged();
    mediaPass();
    mediaPass();
    CHECK(strstr(debugText, "recovery journal complete") != NULL);
    bytes = 0;
    CHECK(mediaRegQuery(journal, "0000", &type, NULL, &bytes) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(!dn(stale)->Removed);
    mediaValue(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0000", "Driver", "kept.drv");
    bytes = 0;
    CHECK(mediaRegQuery(journal, "0001", &type, NULL, &bytes) == WK_ERROR_FILE_NOT_FOUND);
    mediaValue(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0001", "WkWinmm95Owner", MEDIA_TEST_ID "00100009");
    wave = mediaChildOf(parent);
    CHECK(wave != 0);
    if (!wave) return;
    {
        const DEVNODE_ *w = dn(wave);
        const char *link = w ? w->MediaLink : "";
        CHECK(*link && strcmp(link, "MEDIA\\0000") && strcmp(link, "MEDIA\\0001"));
    }
}

static void mediaPresent(const char *path, BOOLEAN present)
{
    WK_HKEY key;
    CHECK((mediaRegOpen(WK_HKEY_LOCAL_MACHINE, path, &key, FALSE) == WK_ERROR_SUCCESS) == present);
}

static void mediaJournaled(WK_HKEY journal, const char *name, BOOLEAN present)
{
    ULONG type, bytes = 0;
    CHECK((mediaRegQuery(journal, name, &type, NULL, &bytes) == WK_ERROR_SUCCESS) == present);
}

/* Read errors on the Enum reservation and on the Enum owner value keep
 * the record, the class key and the Enum leaf for a retry; the retry
 * reclaims the leaf. Slot 0002 reserved an Enum leaf that never got its
 * owner value; slot 0003's leaf is owned. */
static void mediaEnumMarkerRecovery(void)
{
    WK_DEVNODE root, parent;
    PDEVICE_OBJECT f[3];
    WK_HKEY settings, journal, key;
    ULONG enabled = 1;
    static const char x[] = MEDIA_TEST_ID "00100001", y[] = MEDIA_TEST_ID "00100002";

    mediaTest = TRUE;
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ROOT, &settings) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(settings, "Enabled", 4, &enabled, sizeof(enabled)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_JOURNAL, &journal) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0002", 1, x, sizeof(x)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0002", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, x, sizeof(x)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95EnumReserved", 1, x, sizeof(x)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100001", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(journal, "0003", 1, y, sizeof(y)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_CLASS "0003", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, y, sizeof(y)) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_TEST_ENUM "00100002", &key) == WK_ERROR_SUCCESS);
    CHECK(WkPlatRegSetValue(key, "WkWinmm95Owner", 1, y, sizeof(y)) == WK_ERROR_SUCCESS);

    mediaReservedReadFails = 1000;
    startController(&root, f, 0);
    parent = childOf(root);
    dn(parent)->Status |= WK_DN_STARTED;
    CHECK(WkPnpNewDevnode(parent, WK_DLVXD_LOAD_ENUMERATOR) == WK_CR_DEFAULT);
    mediaPdo = ext(f[1])->Lower;
    mediaPass();
    CHECK(mediaReservedReadFails < 1000);
    mediaJournaled(journal, "0002", TRUE);
    mediaPresent(MEDIA_TEST_CLASS "0002", TRUE);
    mediaPresent(MEDIA_TEST_ENUM "00100001", TRUE);

    mediaReservedReadFails = 0;
    mediaEnumOwnerReadFails = 1000;
    WkPnpAudioChanged();
    mediaPass();
    CHECK(mediaEnumOwnerReadFails < 1000);
    mediaJournaled(journal, "0002", TRUE);
    mediaJournaled(journal, "0003", TRUE);
    mediaPresent(MEDIA_TEST_CLASS "0003", TRUE);
    mediaPresent(MEDIA_TEST_ENUM "00100002", TRUE);
    CHECK(!strstr(debugText, "recovery journal complete"));

    mediaEnumOwnerReadFails = 0;
    WkPnpAudioChanged();
    mediaPass();
    mediaPass();
    CHECK(strstr(debugText, "recovery journal complete") != NULL);
    mediaJournaled(journal, "0002", FALSE);
    mediaJournaled(journal, "0003", FALSE);
    mediaPresent(MEDIA_TEST_CLASS "0002", FALSE);
    mediaPresent(MEDIA_TEST_CLASS "0003", FALSE);
    mediaPresent(MEDIA_TEST_ENUM "00100001", FALSE);
    mediaPresent(MEDIA_TEST_ENUM "00100002", FALSE);
}

static void runMediaCase(void (*scenario)(void), const char *name)
{
    int status = 1;
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        int before = failures, firstCheck = checks;
        scenario();
        if (failures == before)
            printf("PASS: %d %s checks\n", checks - firstCheck, name);
        fflush(stdout);
        _exit(failures == before ? 0 : 1);
    }
    if (child > 0) CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
}

static void runMediaCases(void)
{
    int status = 1;
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        int before = failures, firstCheck = checks;
        mediaCases();
        if (failures == before)
            printf("PASS: %d MEDIA publication and retirement checks\n", checks - firstCheck);
        fflush(stdout);
        _exit(failures == before ? 0 : 1);
    }
    if (child > 0) CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
}

static void rawImageBoundaries(void)
{
    static const ULONG sizes[] = { 9730040, 16UL * 1024 * 1024, 16UL * 1024 * 1024 + 1, 0, 9730040 };
    char name[] = "rawsize0.sys", id[] = "PCI\\VEN_1234&DEV_0080\\0";
    unsigned i;
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        const int accept = i < 2;
        const int mapsBefore = maps, closesBefore = rawImageCloses, failsBefore = poolFails;
        WK_DEVNODE node;
        name[7] = id[sizeof(id) - 2] = (char)('0' + i);
        driverFile = name;
        rawImageSize = sizes[i];
        rawImageRead = 0;
        failRawImageAllocation = i == 4;
        node = newDevnode(id, 0);
        CHECK(WkPnpNewDevnode(node, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        config_(node, WK_CONFIG_START, 0);
        drain();
        CHECK(maps == mapsBefore + accept && rawImageCloses == closesBefore + 1);
        CHECK(rawImageRead == (accept ? rawImageSize : 0));
        CHECK(poolFails == failsBefore + failRawImageAllocation);
    }
}

static unsigned deferredDeletes;

static VOID observeDeferredDelete(PVOID object)
{
    CHECK(*(ULONG *)object == 0x5a && WkIrql == PASSIVE_LEVEL);
    ++deferredDeletes;
}

typedef struct {
    PVOID Registration;
    unsigned Calls;
} EX_NOTIFY_FIXTURE;

static unsigned driverDeletes;

static VOID observeDriverDelete(PVOID object)
{
    (void)object;
    ++driverDeletes;
}

/* A routine that removes its own registration keeps its driver: the
 * registration's driver reference lasts until the call returns. */
static NTSTATUS NTAPI removeSelf(PVOID change, PVOID context)
{
    EX_NOTIFY_FIXTURE *test = context;
    (void)change;
    ++test->Calls;
    CHECK(WkVxdUnregisterPlugPlayNotificationEx(test->Registration) == STATUS_SUCCESS);
    CHECK(WkVxdUnregisterPlugPlayNotificationEx(test->Registration) == STATUS_INVALID_PARAMETER);
    CHECK(!driverDeletes);
    return STATUS_SUCCESS;
}

static void coverageTeardown(void)
{
    EX_NOTIFY_FIXTURE test = { NULL, 0 };
    ULONG previous = wdmLevel;
    ULONG *object = WkObjectCreate(sizeof(*object), 0, observeDeferredDelete);
    ULONG *driver;
    long before = blocksOut;
    KIRQL old;

    CHECK(object != NULL);
    if (object) {
        *object = 0x5a;
        WkObjectReference(object);
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        WkVxdDereferenceObjectDeferDelete(object);
        CHECK(!deferredDeletes);
        WkVxdDereferenceObjectDeferDelete(object);
        CHECK(!deferredDeletes);
        WvKfLowerIrql(old);
        drain();
        CHECK(deferredDeletes == 1 && blocksOut == before - 1);
    }

    /* A reference taken and dropped while the deferred delete is queued
     * leaves the deletion to the worker: one removal, one free. */
    deferredDeletes = 0;
    object = WkObjectCreate(sizeof(*object), 0, observeDeferredDelete);
    CHECK(object != NULL);
    if (object) {
        *object = 0x5a;
        before = blocksOut;
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        WkVxdDereferenceObjectDeferDelete(object);
        WkObjectReference(object);
        WkObjectDereference(object);
        CHECK(!deferredDeletes && blocksOut == before);
        WvKfLowerIrql(old);
        drain();
        CHECK(deferredDeletes == 1 && blocksOut == before - 1);
    }

    /* Referenced again before the worker ran: the worker leaves it, and the
     * next final drop deletes it. */
    deferredDeletes = 0;
    object = WkObjectCreate(sizeof(*object), 0, observeDeferredDelete);
    CHECK(object != NULL);
    if (object) {
        *object = 0x5a;
        before = blocksOut;
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        WkVxdDereferenceObjectDeferDelete(object);
        WkObjectReference(object);
        WvKfLowerIrql(old);
        drain();
        CHECK(!deferredDeletes && blocksOut == before);
        WkObjectDereference(object);
        CHECK(deferredDeletes == 1 && blocksOut == before - 1);
    }

    wdmLevel = 0x600;
    CHECK(WkVxdUnregisterPlugPlayNotificationEx(NULL) == STATUS_INVALID_PARAMETER);
    driver = WkObjectCreate(sizeof(*driver), 0, observeDriverDelete);
    CHECK(driver != NULL);
    CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &test, NULL, (PDRIVER_OBJECT)driver, removeSelf,
                      &test, FALSE, &test.Registration) == STATUS_SUCCESS);
    if (driver) WkObjectDereference(driver);
    CHECK(!driverDeletes);
    CHECK(WkNotifyTarget(&test, 0) == STATUS_SUCCESS && test.Calls == 1);
    CHECK(driverDeletes == 1);
    CHECK(WkNotifyTarget(&test, 0) == STATUS_SUCCESS && test.Calls == 1);
    CHECK(WkVxdUnregisterPlugPlayNotificationEx(test.Registration) == STATUS_INVALID_PARAMETER);
    wdmLevel = previous;
}

int main(void)
{
    WK_DEVNODE a, b, childA, childB;
    PDEVICE_OBJECT rootA, rootB, childFdoA, childFdoB, resolved;
    EXT *ra, *rb;
    int before, stopsBefore, queriesBefore;
    long blocksBefore;

    signal(SIGALRM, watchdog);
    alarm(30);
    config[0] = 0x34; config[1] = 0x12; config[2] = 0x01; config[3] = 0x00;
    config[0x0b] = 0x0c; config[0x0a] = 0x03; config[0x09] = 0x30;

    WkSchedInitialize();
    inChild(shutdownIdleClockCase, "with scripted clock advances, wake time, and pending work");
    WkPnpInitialize();
    drain();

    inChild(coverageTeardown, "WDM 6.00 object and notification teardown");
    inChild(devloaderPremark, "resident devloader premark and ownership");
    inChild(devloaderWin95, "Windows 95 devloader dispatch");
    inChild(startQueueFailures, "with start request allocation failures");
    inChild(pciPathLifecycle, "with PCI functions behind bridges");

    /* PNP_NEW_DEVNODE, CONFIG_START before Init_Complete: the start waits
     * for the file system; at Init_Complete the image is loaded once. */
    a = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_05&FUNC_00", 0);
    CHECK(WkPnpNewDevnode(a, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(dn(a)->Handler != NULL);
    CHECK(config_(a, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(entries == 0 && addDevices == 0);
    WkPnpInitComplete();
    drain();
    CHECK(maps == 1 && entries == 1 && addDevices == 1 && fdoCount >= 1);
    CHECK(!strcmp(entryPath, "System\\CurrentControlSet\\Services\\Class\\MODEL\\0000"));
    rootA = fdos[0];
    ra = ext(rootA);
    CHECK(ra->Kind == ROOT_FDO && ra->Counts[IRP_MN_START_DEVICE] == 1 && ra->RawMemory == 0xfebf0000);
    CHECK(ra->StartIrqVerified);
    CHECK(ra->Counts[IRP_MN_FILTER_RESOURCE_REQUIREMENTS] == 1 && ra->Counts[IRP_MN_QUERY_CAPABILITIES] == 1);
    CHECK(pdoName("\\Device\\WinWdmPdo001", &resolved) && resolved == ra->Lower);

    profileNode = a;
    profileFdo = rootA;
    inChild(profileGates, "hardware profiles: when SHELL is hooked");
    inChild(profileSequences, "hardware profiles: each sequence of broadcasts");
    inChild(profileReentry, "hardware profiles: broadcasts from a routine");
    inChild(profileOverflow, "hardware profiles: more events than the ring has room for");
    inChild(profileDrainEnd, "hardware profiles: an event as a drain ends");
    inChild(profileNested, "hardware profiles: an outer broadcast still running");
    inChild(profileShutdownServing, "hardware profiles: shutdown while a routine runs");
    inChild(profileShutdownLinked, "hardware profiles: shutdown with the request linked");
    inChild(rawImageBoundaries, "with the PnP raw image size limits");
    inChild(deviceFilters, "with device and class filters");
    inChild(singleImageReinit, "with reinitialization before single-image AddDevice");
    inChild(stackImageReinit, "with reinitialization after the later filter enters");
    inChild(bootAfterAddFailure, "with boot reinitialization after AddDevice fails");
    inChild(abortedStackReinit, "with reinitialization deferred across an unrelated stack start");
    inChild(bootStackReinit, "with boot reinitialization after the complete stack starts");
    inChild(deferredStartProblems, "with CONFIGMG reporting deferred start problems");
    inChild(replayedStartProblems, "with CONFIGMG reporting and clearing a replay start problem");
    inChild(deferredStartProblemFallback, "with missing or refusing CONFIGMG problem service");
    inChild(deviceFilterCases, "with filter lists of each type, no class key and failing filters");
    inChild(ownLevelCases, "with a function driver's own WdmLevel on Windows 95 read, refused when unreadable and deferred when locked");
    inChild(deferredStartCases, "with Windows 95 software-key deferral and replay");
    inChild(deferredStartGeneration, "with a queued replay from an old start generation");

    /* Relations: the root's child gets a devnode through the enumerator,
     * and CONFIGMG gives it back to the same image (no second DriverEntry). */
    childA = childOf(a);
    CHECK(childA && !strcmp(dn(childA)->Id, "MODEL\\CHILD\\15B2263D&1") && !strcmp(dn(childA)->HardwareId, "MODEL\\CHILD"));
    registerDriverProbe = startHostedChildDuringRegistration;
    CHECK(WkPnpNewDevnode(childA, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    registerDriverProbe = NULL;
    drain();
    CHECK(entries == 1 && addDevices == 2 && maps == 1);
    childFdoA = fdos[1];
    CHECK(ext(childFdoA)->Kind == CHILD_FDO && ext(childFdoA)->Counts[IRP_MN_START_DEVICE] == 1);
    CHECK(ext(ra->Child)->Counts[IRP_MN_START_DEVICE] == 1);

    {
        static const char *const cases[] = {
            "delayed native READY and re-enumeration", "a healthy native child", "an unconfigured child",
            "native removal before the appy callback", "a software NTMPDriver binding", "a local tree",
            "shutdown before the property request", "shutdown before the appy callback",
            "unanswered refresh queries preserving initial properties", "a child already claimed by WINWDM",
            "an NTMPDriver read failure", "a *WDMKIT devloader", "an *IOS devloader", "a DeviceVxDs binding",
            "a refused setup submission", "a deferred setup callback", "setup retries exhausted",
            "a failed READY call", "a deleted PDO", "a missing handle", "a reused handle",
            "a handle removed during a pending query", "a handle reused during a pending query",
            "a binding added during a pending query", "an NTMPDriver added before appy",
            "an NTMPDriver read failure at appy", "a *WDMKIT devloader added before appy",
            "a pending property IRP blocks a synchronous CONFIGMG pump",
            "a refused DeviceDesc write followed by success", "adoption of the same handle and full ID",
            "media and child setup due in the same pass", "another foreign devloader", "an absent devloader",
            "a disabled child", "a VMM 4.10 child", "a parent still publishing children",
            "three refused DeviceDesc writes", "a child no longer found by LocateDevNode",
            "a binding read that fails at publication and succeeds in the worker",
            "an NTMPDriver installed before the delayed refresh retry",
            "a refused DeviceDesc write followed by two unanswered text queries",
            "an unclaimed child without a software key"
        };
        unsigned i;
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            childPropertyCase = (int)i + CHILD_PROPS_READY;
            inChild(childPropertiesAfterPublication, cases[i]);
        }
        childPropertyCase = 0;
    }
    inChild(publicationDuringRegistration, "with CONFIGMG waiting for the child before registration returns");
    inChild(publicationNestedRegistration, "with START during nested native registration");
    inChild(publicationLateRelations, "with BusRelations after driver registration returns");
    inChild(publicationWithoutStartEnum, "with no post-start CONFIG_ENUMERATE");
    inChild(publicationCreateRefused, "with Create_DevNode refused during a later pull");
    inChild(publicationInlineAppy, "with enumeration delivered inline at appy time");
    inChild(publicationEnumeratorRefused, "with enumerator registration refused for a leaf");
    inChild(publicationSlowStart, "with a start taking longer than 10 seconds");
    inChild(publicationStartWorker, "with a start behind the file worker");
    inChild(publicationDuringWait, "with a submission due while a caller waits");
    inChild(publicationStartTimeout, "with a start completing after the callback times out");
    inChild(publicationAfterReregistration, "with publication pending across re-registration");
    inChild(publicationDirectCallback, "with direct enumeration before queued publication is submitted");
    inChild(publicationNestedStart95, "with queued START inside native child publication on Windows 95");
    inChild(publicationNestedStart98Me, "with synchronous START inside native child publication on Windows 98 SE and Me");
    inChild(publicationFreshDriverStart, "with START inside registration of a fresh child driver");
    inChild(publicationMappedDriverStart, "with a mapped child START and later synchronous callbacks");
    inChild(publicationRegistrationRefusedAfterStart, "with registration refused after a child START is queued");
    inChild(publicationRegistrationStartNoMemory, "with child START allocation refused during registration");
    inChild(publicationLocalTree, "with deferred publication in the local tree");
    inChild(publicationParentStopped, "with a parent stopped while publication is queued");
    inChild(publicationParentRemoved, "with a parent removed while publication is queued");
    inChild(publicationChildDisappeared, "with a child gone while publication is queued");
    inChild(publicationAcceptedWithoutDelivery, "with accepted reenumeration and no delivery");

    /* A vetoed stop: CONFIGMG hears the veto, the stack is told to cancel
     * and keeps running. */
    ra->VetoStop = 1;
    CHECK(config_(a, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_REMOVE_VETOED);
    CHECK(ra->Counts[IRP_MN_QUERY_STOP_DEVICE] == 1 && ra->Counts[IRP_MN_CANCEL_STOP_DEVICE] == 1);
    CHECK(ra->Counts[IRP_MN_STOP_DEVICE] == 0);
    ra->VetoStop = 0;

    /* An agreed stop: CONFIG_STOP after CONFIG_TEST queries no second time. */
    CHECK(config_(a, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    queriesBefore = ra->Counts[IRP_MN_QUERY_STOP_DEVICE];
    CHECK(config_(a, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
    CHECK(ra->Counts[IRP_MN_QUERY_STOP_DEVICE] == queriesBefore && ra->Counts[IRP_MN_STOP_DEVICE] == 1);

    /* A restart is START alone on the stack that stayed attached. */
    stopsBefore = addDevices;
    allocatedIrqCount = 2;
    CHECK(config_(a, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    {
        WK_600_IRQ line;
        CHECK(Wk600InterruptLine(ra->Lower, &line) == STATUS_NOT_SUPPORTED);
    }
    allocatedIrqCount = 1;
    CHECK(addDevices == stopsBefore && ra->Counts[IRP_MN_START_DEVICE] == 2);
    CHECK(ext(childFdoA)->Counts[IRP_MN_REMOVE_DEVICE] == 0);

    /* A failed relations answer leaves the children as they were. */
    ra->FailRelations = 1;
    before = ra->Counts[IRP_MN_QUERY_DEVICE_RELATIONS];
    ((VOID (NTAPI *)(PDEVICE_OBJECT, DEVICE_RELATION_TYPE))WkLoaderLookupTest("IoInvalidateDeviceRelations"))(ra->Lower, BusRelations);
    drain();
    CHECK(ra->Counts[IRP_MN_QUERY_DEVICE_RELATIONS] == before + 1);
    CHECK(ext(childFdoA)->Counts[IRP_MN_SURPRISE_REMOVAL] == 0 && ext(childFdoA)->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    CHECK(!dn(childA)->Removed);
    ra->FailRelations = 0;

    /* A runSync call from inside a pass (here a DPC) cannot wait: refused. */
    {
        KDPC dpc;
        queriesBefore = ra->Counts[IRP_MN_QUERY_STOP_DEVICE];
        dpcDevnode = a;
        dpcResult = 0xffff;
        WvKeInitializeDpc(&dpc, dpcCallsConfigmg, NULL);
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        WkSchedPass();
        CHECK(dpcResult == WK_CR_REMOVE_VETOED);
        CHECK(ra->Counts[IRP_MN_QUERY_STOP_DEVICE] == queriesBefore);
        CHECK(strstr(debugText, "refused inside a pass") != NULL);
    }
    /* Nor one while the worker is blocked in a registry call: refused at
     * once, and one it catches in the pump withdrawn (record 0021, 3.5). */
    queriesBefore = ra->Counts[IRP_MN_QUERY_STOP_DEVICE];
    autoTick = 1;
    nativeBusy = TRUE;
    CHECK(!WkPnpTestStartWaitContextAvailable());
    CHECK(config_(a, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_REMOVE_VETOED);
    CHECK(ra->Counts[IRP_MN_QUERY_STOP_DEVICE] == queriesBefore);
    CHECK(strstr(debugText, "refused behind a registry call") != NULL);
    nativeBusy = FALSE;
    ra->HoldRemove = busyAtHold = 1;
    CHECK(config_(a, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
    CHECK(nativeBusy && strstr(debugText, "withdrawn behind a registry call") != NULL);
    nativeBusy = FALSE;
    ra->HoldRemove = busyAtHold = 0;
    autoTick = 0;
    {
        PIRP held = ra->Pended;
        CHECK(held != NULL);
        ra->Pended = NULL;
        down(ra->PendedDevice, held);
    }
    drain();
    CHECK(strstr(debugText, "served late") != NULL && ra->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
    /* A cancellation refused there still reaches the stack, later. */
    CHECK(config_(a, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
    queriesBefore = ra->Counts[IRP_MN_CANCEL_STOP_DEVICE];
    nativeBusy = TRUE;
    CHECK(config_(a, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
    CHECK(ra->Counts[IRP_MN_CANCEL_STOP_DEVICE] == queriesBefore);
    nativeBusy = FALSE;
    drain();
    CHECK(ra->Counts[IRP_MN_CANCEL_STOP_DEVICE] == queriesBefore + 1);

    /* A second controller, for removal. */
    blocksBefore = blocksOut;
    b = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_06&FUNC_00", 0);
    CHECK(WkPnpNewDevnode(b, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(b, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(entries == 1 && maps == 1 && fdoCount == 3);
    rootB = fdos[2];
    rb = ext(rootB);
    childB = childOf(b);
    /* the model child reports no UniqueID: qualified with its own parent */
    CHECK(childB && !strcmp(dn(childB)->Id, "MODEL\\CHILD\\CD0FF524&2"));
    CHECK(childB && WkPnpNewDevnode(childB, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
    CHECK(config_(childB, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
    drain();
    CHECK(fdoCount == 4);
    childFdoB = fdos[3];
    CHECK(pdoName("\\Device\\WinWdmPdo003", &resolved) && resolved == rb->Lower);

    /* A vetoed removal: the child that agreed is cancelled with the root. */
    rb->VetoRemove = 1;
    CHECK(config_(b, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
    CHECK(ext(childFdoB)->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1);
    CHECK(ext(childFdoB)->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
    CHECK(rb->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 && rb->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    CHECK(config_(b, WK_CONFIG_REMOVE, 0) == WK_CR_REMOVE_VETOED);
    CHECK(rb->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    rb->VetoRemove = 0;

    unplugRoot = b;
    unplugChild = childB;
    unplugFdo = rootB;
    unplugPdo = rb->Child;
    WkObjectReference(unplugPdo);       /* inspect the retired PDO across late delivery */
    inChild(unplugAndReplug, "with a refused appy submission and a queued replug");
    inChild(unplugRemovalFails, "with persistent native removal failure");
    inChild(unplugDeliveryDelayed, "with late appy delivery and a same-ID replug");
    inChild(unplugStopBeforeRemoval, "with parent stop before native child removal");
    inChild(unplugStopBeforeEnum, "with parent stop before native reenumeration");
    inChild(unplugStopBeforeSubmit, "with parent stop before appy submission");
    inChild(unplugParentHandleChanged, "with a changed devnode ID before reenumeration");
    inChild(unplugDescendantDebtDuringEnum, "with new descendant removal debt during queued reenumeration");
    inChild(unplugHandleRecycled, "with the native handle recycled to a live node");
    inChild(unplugConfigRemoveDuringRetry, "with CONFIG_REMOVE during a native removal retry");
    inChild(unplugTree31, "with the Windows 3.x in-process removal branch");
    inChild(unplugWhileGateQueued, "with gateway removal and surprise removal overlapping");
    inChild(unplugBeforeGateSuccess, "with gateway removal during a native removal retry");
    inChild(shutdownWithQueuedUnplug, "with native removal queued at shutdown");
    inChild(shutdownWithRunningUnplug, "with native removal running at shutdown");
    WkObjectDereference(unplugPdo);

    /* A relations request queued while the root answers, for a child the
     * answer drops: served after the child is gone, it is dropped. */
    rb->InvalidateChild = 1;
    {
        const char *removalLog = debugText + strlen(debugText);
        ((VOID (NTAPI *)(PDEVICE_OBJECT, DEVICE_RELATION_TYPE))WkLoaderLookupTest("IoInvalidateDeviceRelations"))(rb->Lower, BusRelations);
        drain();
        CHECK(dn(childB)->Removed);
        CHECK(strstr(removalLog, ": gone") != NULL);
    }
    rb->InvalidateChild = 0;

    /* The removal: children first, then the root; the own PDO's name goes.
     * (Root B's child went with the stale-request case: "c" so far.) */
    {
        CHECK(!strcmp(removals, "c"));
        CHECK(config_(b, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
        CHECK(config_(b, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
        CHECK(!pdoName("\\Device\\WinWdmPdo003", &resolved));
        CHECK(!strcmp(removals, "cr"));
    }
    drain();
    /* What stays: the two node records (a queued request may still name
     * them), nothing of the devices. */
    CHECK(blocksOut - blocksBefore == 2);

    /* Pending answers: a QUERY_STOP the driver pends and answers from a DPC;
     * CONFIGMG hears the answer it finally gave. */
    {
        WK_DEVNODE c;
        PDEVICE_OBJECT f[3];
        EXT *rc;
        startController(&c, f, 0);
        rc = ext(f[0]);
        rc->PendStop = 1;
        CHECK(config_(c, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
        CHECK(rc->Counts[IRP_MN_QUERY_STOP_DEVICE] == 1 && rc->Pended == NULL);
        /* CONFIG_TEST_FAILED after an agreed test: the stack is told to cancel. */
        CHECK(config_(c, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
        CHECK(rc->Counts[IRP_MN_CANCEL_STOP_DEVICE] == 1 && rc->Counts[IRP_MN_STOP_DEVICE] == 0);
        rc->PendVeto = 1;
        CHECK(config_(c, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_REMOVE_VETOED);
        CHECK(rc->Counts[IRP_MN_QUERY_STOP_DEVICE] == 2 && rc->Counts[IRP_MN_CANCEL_STOP_DEVICE] == 2);
        rc->PendStop = rc->PendVeto = 0;

        /* Timeout recovery: the root holds QUERY_REMOVE beyond CONFIGMG's
         * 10 s; the answer is a veto and the request withdrawn. A second
         * request queued behind it times out unbegun and is skipped. When the
         * held query is let go it is served late, and the agreement nobody
         * waited for is cancelled down the stack. Nothing is lost or freed
         * twice, and the next request works. */
        blocksBefore = blocksOut;
        rc->HoldRemove = 1;
        autoTick = 1;
        CHECK(config_(c, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
        CHECK(strstr(debugText, "not served within 10 s, withdrawn") != NULL && rc->Pended != NULL);
        CHECK(ext(f[1])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1);  /* the child agreed first */
        CHECK(config_(childOf(c), WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_REMOVE_VETOED);
        autoTick = 0;
        rc->HoldRemove = 0;
        {
            PIRP held = rc->Pended;
            rc->Pended = NULL;
            down(rc->PendedDevice, held);
        }
        drain();
        CHECK(strstr(debugText, "served late") != NULL);
        CHECK(strstr(debugText, "withdrawn before it was served") != NULL);
        CHECK(ext(f[1])->Counts[IRP_MN_QUERY_STOP_DEVICE] == 0);        /* the skipped request */
        CHECK(rc->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 && ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
        CHECK(blocksOut == blocksBefore);
        CHECK(config_(c, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
        CHECK(config_(c, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);

        /* CONFIG_PREREMOVE: the removal queried, then every stack of the
         * subtree stopped, children first; CONFIG_REMOVE then removes them,
         * CONFIGMG walking its own subtree. */
        stops[0] = 0;
        removals[0] = 0;
        before = terminations;
        CHECK(config_(c, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS);
        CHECK(!strcmp(stops, "cr") && rc->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 2 &&
              ext(f[1])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 2);
        {
            int native = subtreesRemoved;
            terminate(c);
            CHECK(!strcmp(removals, "cr") && terminations == before + 2 && subtreesRemoved == native);
        }
        CHECK(ext(ra->Child)->Counts[IRP_MN_REMOVE_DEVICE] == 0);      /* another controller's child untouched */
    }
    /* Both preremove messages honor a dynamic veto, including for a
     * subfunction outside the DDK's 0, 1 and 2. */
    {
        WK_DEVNODE d;
        PDEVICE_OBJECT f[3];
        startController(&d, f, 0);
        ext(f[0])->VetoRemove = 1;
        stops[0] = 0;
        CHECK(config_(d, WK_CONFIG_PREREMOVE, 0) == WK_CR_REMOVE_VETOED);
        CHECK(stops[0] == 0 && ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 &&
              ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
        CHECK(ext(f[0])->Counts[IRP_MN_STOP_DEVICE] == 0 && ext(f[1])->Counts[IRP_MN_STOP_DEVICE] == 0);
        CHECK(config_(d, WK_CONFIG_PREREMOVE2, 0) == WK_CR_REMOVE_VETOED);
        CHECK(stops[0] == 0 && ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 2 &&
              ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 2);
        CHECK(ext(f[0])->Counts[IRP_MN_STOP_DEVICE] == 0 && ext(f[1])->Counts[IRP_MN_STOP_DEVICE] == 0);
        CHECK(config_(d, WK_CONFIG_PREREMOVE, 3) == WK_CR_REMOVE_VETOED);
        CHECK(ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 3 &&
              ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 3);
        CHECK(config_(d, WK_CONFIG_PREREMOVE2, 3) == WK_CR_REMOVE_VETOED);
        CHECK(ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 4 &&
              ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 4);
        CHECK(config_(d, WK_CONFIG_REMOVE, 3) == WK_CR_SUCCESS);
        CHECK(stops[0] == 0 && ext(f[0])->Counts[IRP_MN_STOP_DEVICE] == 0 &&
              ext(f[1])->Counts[IRP_MN_STOP_DEVICE] == 0);
        CHECK(ext(f[0])->Counts[IRP_MN_REMOVE_DEVICE] == 0 &&
              ext(f[1])->Counts[IRP_MN_REMOVE_DEVICE] == 0);
        ext(f[0])->VetoRemove = 0;
    }
    /* A PREREMOVE whose removal query outlives CONFIGMG's 10 s: CONFIGMG is
     * told of a veto, so when the root agrees late nothing may be stopped;
     * the agreements are cancelled instead and the stacks stay started. */
    {
        WK_DEVNODE g;
        PDEVICE_OBJECT f[3];
        long blocksBefore;
        ULONG g0;
        startController(&g, f, 0);
        blocksBefore = blocksOut;
        stops[0] = 0;
        ext(f[0])->HoldRemove = 1;
        callerBlocks = 0;
        workerTurns = 1000000;                         /* not committed: it blocks, and the deadline holds */
        g0 = clockMs;
        autoTick = 1;
        CHECK(config_(g, WK_CONFIG_PREREMOVE, 0) == WK_CR_REMOVE_VETOED);
        autoTick = 0;
        workerTurns = 0;
        CHECK(callerBlocks > 100 && clockMs - g0 >= 10000 && clockMs - g0 < 10100);
        ext(f[0])->HoldRemove = 0;
        CHECK(ext(f[0])->Pended != NULL && ext(f[1])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1);
        {
            PIRP held = ext(f[0])->Pended;
            ext(f[0])->Pended = NULL;
            down(ext(f[0])->PendedDevice, held);
        }
        drain();
        CHECK(stops[0] == 0);
        CHECK(ext(f[0])->Counts[IRP_MN_STOP_DEVICE] == 0 && ext(f[1])->Counts[IRP_MN_STOP_DEVICE] == 0);
        CHECK(ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 &&
              ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
        CHECK(blocksOut == blocksBefore);
        /* Still started: an ordinary stop test is answered by the stack. */
        CHECK(config_(g, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
        CHECK(config_(g, WK_CONFIG_TEST_FAILED, 0) == WK_CR_SUCCESS);
    }
    /* A PREREMOVE whose removal query is agreed at once but whose child's
     * STOP_DEVICE is held past CONFIGMG's 10 s: the request was committed
     * before the first STOP, so the caller keeps waiting, CONFIGMG is told
     * success once the stops are done, the subtree ends up stopped children
     * first, and nothing is cancelled. */
    {
        WK_DEVNODE h;
        PDEVICE_OBJECT f[3];
        long blocksBefore;
        ULONG startMs;
        startController(&h, f, 0);
        blocksBefore = blocksOut;
        stops[0] = 0;
        debugText[0] = 0;
        ext(f[1])->HoldStop = 1;
        startMs = clockMs;
        autoTick = 1;
        CHECK(config_(h, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS);
        autoTick = 0;
        ext(f[1])->HoldStop = 0;
        CHECK(clockMs - startMs >= 12000);                         /* it really waited past 10 s */
        CHECK(strstr(debugText, "committed, waiting past 10 s") != NULL);
        CHECK(strstr(debugText, "withdrawn") == NULL);
        CHECK(!strcmp(stops, "cr") && ext(f[1])->HeldStop == NULL);
        CHECK(ext(f[0])->Counts[IRP_MN_STOP_DEVICE] == 1 && ext(f[1])->Counts[IRP_MN_STOP_DEVICE] == 1);
        CHECK(ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 0 &&
              ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 0);
        drain();
        CHECK(blocksOut == blocksBefore);
        /* Stopped, not removed: CONFIG_REMOVE then removes children first. */
        removals[0] = 0;
        CHECK(config_(h, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
        CHECK(!strcmp(removals, "cr"));
    }
    /* A CONFIG_STOP whose stop needs the file worker: the caller blocks and
     * the worker answers, however late, since the request is committed before
     * STOP_DEVICE. Before that, a query behind a registry call of the
     * worker's that does not end within a second is given up: the caller may
     * hold the lock it waits for (record 0021, section 3.5). */
    {
        WK_DEVNODE h;
        PDEVICE_OBJECT f[3];
        int round;
        startController(&h, f, 0);
        WvKeInitializeDpc(&busyDpc, busyRan, NULL);
        WvKeInitializeDpc(&leaveDpc, leaveRan, NULL);
        for (round = 0; round < 6; ++round) {      /* 5: a file request that waits for this caller */
            ULONG startMs;
            EXT *e = ext(f[0]);
            int late = round >= 2, was = e->Counts[IRP_MN_STOP_DEVICE], cancels = e->Counts[IRP_MN_CANCEL_STOP_DEVICE];
            debugText[0] = 0;
            if (round < 2) CHECK(config_(h, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_STOP) == WK_CR_SUCCESS);
            if (round == 4) {                          /* the worker cannot run: the deadline of before */
                cannotYield = TRUE;
                e->HoldStop = 3;
            } else if (late) e->HoldRemove = round == 2 ? 3 : 4;
            else e->HoldStop = round ? 3 : 2;
            if (round == 5) {
                e->HoldRemove = 0;
                e->HoldStop = 3;
            }
            callerBlocks = passesWhileBusy = 0;
            workerTurns = round == 0 ? 3 : round == 1 ? 3000 : round == 4 ? 0 : 100000;
            watchBusy = 1;
            startMs = clockMs;
            spinLimit = clockMs + 40000;
            autoTick = 1;
            logServes = 0;
            WkSchedLogServe = logServe;
            if (round < 2) CHECK(config_(h, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS);
            else if (round == 2) CHECK(config_(h, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
            else CHECK(config_(h, WK_CONFIG_STOP, 0) == WK_CR_FAILURE);
            autoTick = 0;
            CHECK(logServes > 0 && !WkSchedPumpHere());
            WkSchedLogServe = NULL;
            spinLimit = 0;
            cannotYield = FALSE;
            workerTurns = watchBusy = 0;
            e->HoldStop = e->HoldRemove = 0;
            CHECK(passesWhileBusy == 0);
            if (round == 5) {
                CHECK(clockMs - startMs >= 30000 && clockMs - startMs < 30100 && e->HeldStop != NULL);
                CHECK(strstr(debugText, "not finished, left") && !strstr(debugText, "withdrawn"));
            }
            if (round == 0) CHECK(callerBlocks == 3 && clockMs - startMs < 1000 && !strstr(debugText, "withdrawn"));
            if (round == 1) CHECK(callerBlocks == 3000 && clockMs - startMs > 10000 && strstr(debugText, "waiting past 10 s") && !strstr(debugText, "withdrawn"));
            if (round == 4) CHECK(clockMs - startMs >= 10000 && clockMs - startMs < 10100 && strstr(debugText, "not served within 10 s"));
            else if (late && round != 5) {
                CHECK(clockMs - startMs >= 1000 && clockMs - startMs < 1100 && strstr(debugText, "withdrawn behind a registry call"));
            }
            if (e->HeldStop) workerAnswers();
            drain();
            CHECK(e->Counts[IRP_MN_STOP_DEVICE] == was + (!late || round >= 4) && e->HeldStop == NULL);
            if (round == 3) CHECK(e->Counts[IRP_MN_CANCEL_STOP_DEVICE] == cancels + 1);
            if (!late || round >= 4) CHECK(config_(h, WK_CONFIG_START, 0) == WK_CR_SUCCESS);
            drain();
        }
        CHECK(config_(h, WK_CONFIG_PREREMOVE, 0) == WK_CR_SUCCESS && config_(h, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
        drain();
    }
    /* A PREREMOVE whose stop needs the file worker, which does not run while
     * the caller spins: the caller blocks, within the first 10 s and past
     * them. When Windows ends first and the worker with it, the caller goes
     * on without a veto (record 0021, section 3.5). */
    {
        int round;
        for (round = 0; round < 6; ++round) {
            WK_DEVNODE h;
            PDEVICE_OBJECT f[3];
            long blocksBefore;
            ULONG startMs;
            startController(&h, f, 0);
            blocksBefore = blocksOut;
            stops[0] = 0;
            debugText[0] = 0;
            ext(f[1])->HoldStop = round == 5 ? 2 : 3;      /* 5: a registry call that waits for this caller */
            callerBlocks = 0;
            passesAfterLeave = 0;
            WvKeInitializeDpc(&leaveDpc, leaveRan, NULL);
            workerTurns = round == 0 ? 3 : round == 1 ? 3000 : 100000;
            closeAt = round == 2 ? 1800 : round == 3 ? 200 : 0;    /* 12 s or 1 s: during the wait */
            startMs = clockMs;
            if (round == 4) {                          /* 5 s before the request */
                workerClosed = TRUE;
                closedClock = clockMs - 5000;
            }
            spinLimit = clockMs + 40000;
            autoTick = 1;
            logServes = 0;
            WkSchedLogServe = logServe;
            CHECK(config_(h, WK_CONFIG_PREREMOVE, 0) == (round == 5 ? WK_CR_REMOVE_VETOED : WK_CR_SUCCESS));
            CHECK(logServes > 0 && !WkSchedPumpHere());        /* left or answered: no writer any more */
            WkSchedLogServe = NULL;
            autoTick = 0;
            spinLimit = 0;
            ext(f[1])->HoldStop = 0;
            CHECK(strstr(debugText, "withdrawn") == NULL);
            if (round == 0) CHECK(callerBlocks == 3 && clockMs - startMs < 1000);
            if (round == 1) CHECK(callerBlocks == 3000 && clockMs - startMs >= 15000 && strstr(debugText, "waiting past 10 s") != NULL);
            if (round >= 2) {
                CHECK(passesAfterLeave == 0);
                if (round == 5) CHECK(clockMs - startMs >= 10000 && clockMs - startMs < 10100 && ext(f[1])->HeldStop != NULL);
                else CHECK(workerClosed && clockMs - closedClock >= 10000 && clockMs - closedClock < 10100 &&
                      ((LONG)(closedClock - startMs) > 10000) == (round == 2) && ext(f[1])->HeldStop != NULL);
                CHECK(strstr(debugText, "not finished, left") != NULL);
                CHECK(!strcmp(stops, "c"));
                workerClosed = FALSE;
                closeAt = 0;
                workerTurns = 0;
                workerAnswers();                       /* the worker ran after all */
            } else
                CHECK(ext(f[1])->HeldStop == NULL);
            drain();
            CHECK(!strcmp(stops, "cr") && blocksOut == blocksBefore);
            removals[0] = 0;
            CHECK(config_(h, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
            CHECK(!strcmp(removals, "cr"));
        }
    }
    /* A deep cancel: three levels agree to a removal below a root that then
     * refuses; every level that agreed hears CANCEL_REMOVE. Then the removal
     * goes through with each REMOVE_DEVICE sent once. */
    {
        WK_DEVNODE e;
        PDEVICE_OBJECT f[3];
        startController(&e, f, 1);
        CHECK(f[2] != NULL);
        if (f[2]) {
            ext(f[0])->VetoRemove = 1;
            CHECK(config_(e, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
            CHECK(ext(f[2])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1 && ext(f[1])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1);
            CHECK(ext(f[2])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 && ext(f[1])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1 &&
                  ext(f[0])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 1);
            ext(f[0])->VetoRemove = 0;
            /* The grandchild vetoing: nobody agreed, nobody is cancelled twice. */
            ext(f[2])->VetoRemove = 1;
            CHECK(config_(e, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_REMOVE_VETOED);
            CHECK(ext(f[1])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1 && ext(f[0])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 1);
            CHECK(ext(f[2])->Counts[IRP_MN_CANCEL_REMOVE_DEVICE] == 2);
            ext(f[2])->VetoRemove = 0;
            removals[0] = 0;
            CHECK(config_(e, WK_CONFIG_TEST, WK_CONFIG_TEST_CAN_REMOVE) == WK_CR_SUCCESS);
            CHECK(config_(e, WK_CONFIG_REMOVE, 0) == WK_CR_SUCCESS);
            CHECK(!strcmp(removals, "ccr"));
            CHECK(ext(f[2])->Counts[IRP_MN_REMOVE_DEVICE] == 1 && ext(f[1])->Counts[IRP_MN_REMOVE_DEVICE] == 1 &&
                  ext(f[0])->Counts[IRP_MN_REMOVE_DEVICE] == 1);
        }
    }
    drain();
    removals[0] = 0;
    strcpy(removals, "cr");                 /* the earlier controllers' record, for the cases below */

    interfacesAndNotification();
    removals[0] = 0;
    strcpy(removals, "cr");
    gatewayCalls();
    inChild(deviceStateInvalidation, "deferred PnP state and a removed PDO");
    interfacePersistence();
    inChild(deviceStateRemoved, "removal reported by the stack");
    inChild(deviceStateDisabled, "hardware disablement reported by the stack");
    inChild(deviceStateRemovalNoMemory, "a removal reported by the stack waits for memory");
    inChild(deviceStateCompeting1, "a competing removal while allocation 1 fails");
    inChild(deviceStateCompeting2, "a competing removal while allocation 2 fails");
    inChild(deviceStateCompeting3, "a competing removal while allocation 3 fails");
    inChild(deviceStateCompeting4, "a competing removal while allocation 4 fails");
    inChild(deviceStateCompeting5, "a competing removal while allocation 5 fails");
    inChild(deviceStateCompeting6, "a competing removal while allocation 6 fails");
    inChild(deviceStateCompeting7, "a competing removal while allocation 7 fails");
    inChild(deviceStateCompeting8, "a competing removal while allocation 8 fails");
    inChild(deviceStateCompeting9, "a competing removal while allocation 9 fails");
    inChild(deviceStateCompeting10, "a competing removal while allocation 10 fails");
    inChild(deviceStateCompeting11, "a competing removal while allocation 11 fails");
    inChild(deviceStateCompeting12, "a competing removal while allocation 12 fails");
    inChild(deviceStateCompeting13, "a competing removal while allocation 13 fails");
    inChild(deviceStateCompeting14, "a competing removal while allocation 14 fails");
    inChild(deviceStateCompeting15, "a competing removal while allocation 15 fails");
    inChild(deviceStateCompeting16, "a competing removal while allocation 16 fails");
    inChild(deviceStateCompeting17, "a competing removal while allocation 17 fails");
    inChild(deviceStateCompeting18, "a competing removal while allocation 18 fails");
    inChild(deviceStateCompeting19, "a competing removal while allocation 19 fails");
    inChild(deviceStateCompeting20, "a competing removal while allocation 20 fails");
    inChild(deviceStateCompeting21, "a competing removal while allocation 21 fails");
    inChild(deviceStateCompeting22, "a competing removal while allocation 22 fails");
    inChild(deviceStateCompeting23, "a competing removal while allocation 23 fails");
    inChild(deviceStateCompeting24, "a competing removal while allocation 24 fails");
    inChild(deviceStateShutdownRelease, "shutdown releases the reservation of a waiting removal");
    inChild(ownedAncestorRestart, "a stopped stack below an owed gateway removal is not started again");
    {
        int n, mode;
        char name[128];
        for (mode = 0; mode < 8; ++mode)
            for (n = 1; n <= 16; ++n) {
                raceN = n;
                raceFrom = mode & 1;
                raceSame = (mode >> 1) & 1;
                racePreremove = (mode >> 2) & 1;
                snprintf(name, sizeof(name), "a waiting removal and CONFIG_REMOVE of its %s%s, allocation %d%s fails",
                    raceSame ? "stack" : "parent", racePreremove ? " after CONFIG_PREREMOVE" : "", n, raceFrom ? " on" : "");
                inChild(removalRace, name);
            }
        for (n = 1; n <= 16; ++n) {
            raceN = n;
            snprintf(name, sizeof(name), "a stopped stack's waiting removal and a restart, allocation %d fails", n);
            inChild(removalRestart, name);
        }
        for (n = 1; n <= 16; ++n) {
            raceN = n;
            raceMustOvertake = n == 2 || n == 3;   /* these give the bus's removal the lead */
            snprintf(name, sizeof(name), "shutdown during a child stack's removal, allocation %d fails", n);
            inChild(removalShutdownInChild, name);
        }
    }
    inChild(deviceStateRootDisabled, "a root stack cannot remove its native devnode");
    gatewayDriverless(0);
    gatewayDriverless(1);
    removals[0] = 0;
    strcpy(removals, "cr");
    /* The load check: an image that stores at FS:[0] is mapped and not run,
     * but where its software key allows it, at its first load (record 0007). */
    {
        static const char *const values[] = { NULL, "0", "10", "1oops", "", "11111111", "1" };
        static const char *const names[] = { "sehno.sys", "sehno2.sys", "sehno3.sys", "sehno4.sys", "sehno5.sys", "sehno6.sys", "sehyes.sys" };
        char id[] = "PCI\\VEN_1234&DEV_0071\\0";
        int k, entriesBefore, addsBefore, mapsBefore = maps, unmapsBefore, readsBefore;
        for (k = 0; k < 7; ++k) {
            WK_DEVNODE s;
            id[sizeof(id) - 2] = (char)('0' + k);
            s = newDevnode(id, 0);
            driverFile = names[k];
            allowExceptions = values[k];
            entriesBefore = entries;
            addsBefore = addDevices;
            unmapsBefore = unmaps;
            readsBefore = allowReads;
            CHECK(WkPnpNewDevnode(s, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
            config_(s, WK_CONFIG_START, 0);
            drain();
            CHECK(entries == entriesBefore + (k == 6) && addDevices == addsBefore + (k == 6));
            CHECK(maps == mapsBefore + k + 1);
            /* The whole check reads the value; an image refused is given back. */
            CHECK(allowReads == readsBefore + 1);
            CHECK(unmaps == unmapsBefore + (k != 6) && (k == 6 || lastUnmapped == lastHandle));
        }
        driverFile = "model.sys";
        allowExceptions = NULL;
    }
    /* Narrowed (record 0007, step 8): an image that stores at FS:[0] is run
     * with no AllowExceptions once its range is installed; with its range
     * not installed no image is run, one with no structured exceptions
     * either; an image the check cannot walk is refused though its range is
     * installed and its key allows it; AllowExceptions is not read then, and
     * each image not run is given back. */
    {
        static const char *const names[] = { "sehnar.sys", "sehbar.sys", "plain.sys", "badimg.sys" };
        static const int covered[] = { 1, 0, 0, 1 };
        static const int runs[] = { 1, 0, 0, 0 };
        char id[] = "PCI\\VEN_1234&DEV_0072\\0";
        int k, entriesBefore, addsBefore, unmapsBefore, readsBefore = allowReads;
        sehNarrowed = 1;
        for (k = 0; k < 4; ++k) {
            WK_DEVNODE s;
            id[sizeof(id) - 2] = (char)('0' + k);
            s = newDevnode(id, 0);
            driverFile = names[k];
            allowExceptions = k == 1 || k == 3 ? "1" : NULL;
            sehCovered = covered[k];
            entriesBefore = entries;
            addsBefore = addDevices;
            unmapsBefore = unmaps;
            CHECK(WkPnpNewDevnode(s, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
            config_(s, WK_CONFIG_START, 0);
            drain();
            CHECK(entries == entriesBefore + runs[k] && addDevices == addsBefore + runs[k]);
            CHECK(unmaps == unmapsBefore + !runs[k] && (runs[k] || lastUnmapped == lastHandle));
            CHECK(runs[k] || !WkSehIsCovered(lastHandle));
        }
        CHECK(allowReads == readsBefore);
        sehNarrowed = sehCovered = 0;
        driverFile = "model.sys";
        allowExceptions = NULL;
    }
    /* An image mapped whose driver object cannot be made is given back too,
     * and not mapped again: the first and the second allocation after the
     * map, the driver object and its name (vxd_hio.c, WkIoCreateDriver). */
    {
        static char name[] = "nomem0.sys";
        char id[] = "PCI\\VEN_1234&DEV_0073\\0";
        int n, given = 0;
        for (n = 1; n <= 2; ++n) {
            WK_DEVNODE s;
            int entriesBefore = entries, mapsBefore = maps, unmapsBefore = unmaps;
            id[sizeof(id) - 2] = name[5] = (char)('0' + n);
            s = newDevnode(id, 0);
            driverFile = name;
            failAfterMap = n;
            WkPnpNewDevnode(s, WK_DLVXD_LOAD_DEVLOADER);
            config_(s, WK_CONFIG_START, 0);
            drain();
            poolFailAt = failAfterMap = 0;
            CHECK(entries == entriesBefore && maps == mapsBefore + 1);
            if (maps != mapsBefore) {
                ++given;
                CHECK(unmaps == unmapsBefore + 1 && lastUnmapped == lastHandle);
                config_(s, WK_CONFIG_START, 0);
                drain();
                CHECK(maps == mapsBefore + 1 && entries == entriesBefore);
            }
        }
        CHECK(given == 2);
        driverFile = "model.sys";
    }
    /* Neither name of the CNG pair is started as a device's driver, though
     * a plain image of each lies in SYSTEM32\\DRIVERS: the export driver is
     * linked to imports alone, so that both names keep one provider (design
     * record 0116); its file is not opened. */
    {
        static const char *const names[] = { "rdccng.sys", "CNG.SYS", "vendor\\RDCCNG.SYS", "vendor/cng.sys" };
        char id[] = "PCI\\VEN_1234&DEV_0079\\0";
        int k;
        for (k = 0; k < 4; ++k) {
            WK_DEVNODE s;
            int entriesBefore = entries, mapsBefore = maps, opensBefore = filesOpened;
            id[sizeof(id) - 2] = (char)('0' + k);
            s = newDevnode(id, 0);
            driverFile = names[k];
            WkPnpNewDevnode(s, WK_DLVXD_LOAD_DEVLOADER);
            config_(s, WK_CONFIG_START, 0);
            drain();
            CHECK(entries == entriesBefore && maps == mapsBefore && filesOpened == opensBefore);
        }
        driverFile = "model.sys";
    }
    removals[0] = 0;
    strcpy(removals, "cr");
    /* A CONFIG_REMOVE at a shutdown or restart is not a removal. */
    CHECK(config_(a, WK_CONFIG_REMOVE, 1) == WK_CR_SUCCESS);
    CHECK(ra->Counts[IRP_MN_REMOVE_DEVICE] == 0);

    runMediaCases();
    runMediaCase(mediaUnmarkedRecovery, "MEDIA unmarked journal recovery");
    runMediaCase(mediaEnumMarkerRecovery, "MEDIA Enum marker read failure recovery");

    /* APM standby and suspend (design record 0038, section 3.1). */
    apmCases();

    /* The shutdown, each case in a process of its own (record 0038,
     * sections 3.3 to 3.5). */
    shutdownCases();

    /* And a dynamic removal of root A takes its child down first. */
    removals[0] = 0;
    strcpy(removals, "cr");
    terminate(a);
    CHECK(!strcmp(removals, "crcr") && dn(childA)->Removed && !pdoName("\\Device\\WinWdmPdo001", &resolved));

    /* CONFIG_SHUTDOWN sends shutdown power to every started stack, once,
     * though System_Exit's WkPnpShutdown follows; every stack answered, so
     * nothing is contained; no request is served after it. */
    {
        WK_DEVNODE z;
        PDEVICE_OBJECT fz[3];
        int i, any = 0;
        WK_DEVNODE late;
        int addsBefore;
        ULONG start;
        WK_DEVNODE child, grandchild;
        startController(&z, fz, 1);
        child = childOf(z);
        grandchild = childOf(child);
        CHECK(config_(grandchild, WK_CONFIG_PREREMOVE, WK_CONFIG_REMOVE_SHUTDOWN) == WK_CR_SUCCESS);
        CHECK(config_(grandchild, WK_CONFIG_PREREMOVE2, WK_CONFIG_REMOVE_SHUTDOWN) == WK_CR_SUCCESS);
        CHECK(config_(child, WK_CONFIG_PREREMOVE, WK_CONFIG_REMOVE_REBOOT) == WK_CR_SUCCESS);
        CHECK(config_(child, WK_CONFIG_PREREMOVE2, WK_CONFIG_REMOVE_REBOOT) == WK_CR_SUCCESS);
        for (i = 0; i < 3; ++i) {
            CHECK(ext(fz[i])->Counts[IRP_MN_QUERY_REMOVE_DEVICE] == 0);
            CHECK(ext(fz[i])->Counts[IRP_MN_STOP_DEVICE] == 0);
            CHECK(ext(fz[i])->Shutdowns == 0);
        }
        /* A start queued before the shutdown and not yet served is
         * cancelled, not served. */
        late = newDevnode("PCI\\VEN_1234&DEV_0001\\BUS_00&DEV_1F&FUNC_00", 0);
        CHECK(WkPnpNewDevnode(late, WK_DLVXD_LOAD_DEVLOADER) == WK_CR_SUCCESS);
        /* The drivers that asked PoRequestShutdownEvent are told and waited
         * for, one of them past the 3 s deadline and logged once; the PnP
         * thread, which asked from a DriverEntry, is told and not waited for
         * (record 0040, section 3.7). */
        for (i = 0; i < 70; ++i)
            CHECK(WkSchedCreateThread(shutdownClient, (PVOID)(ULONG_PTR)(i == 0), NULL) == STATUS_SUCCESS);
        drain();
        CHECK(shutdownRegistered == 70);
        addsBefore = addDevices;
        debugText[0] = 0;
        start = clockMs;
        autoTick = 1;
        startInPass(late, z);
        CHECK(config_(z, WK_CONFIG_SHUTDOWN, 0) == WK_CR_SUCCESS);
        drain();
        autoTick = 0;
        CHECK(clockMs - start >= 3000 && clockMs - start < 5000);
        CHECK(shutdownFinished == 69);
        CHECK(strstr(debugText, "shutdown thread ") != NULL);
        CHECK(strstr(strstr(debugText, "shutdown thread ") + 1, "shutdown thread ") == NULL);
        CHECK(addDevices == addsBefore && strstr(debugText, "cancelled by the shutdown") != NULL);
        for (i = 0; i < 3; ++i) CHECK(ext(fz[i])->Shutdowns == 1);
        CHECK(ext(fz[2])->ShutdownSeq < ext(fz[1])->ShutdownSeq &&
              ext(fz[1])->ShutdownSeq < ext(fz[0])->ShutdownSeq);
        WkPnpShutdown();
        for (i = 0; i < 3; ++i) CHECK(ext(fz[i])->Shutdowns == 1);
        memset(contained, 0, sizeof(contained));
        WkPnpContain();
        for (i = 0; i < 256; ++i) any |= contained[i];
        CHECK(!any);
        CHECK(config_(z, WK_CONFIG_REMOVE, 0) == WK_CR_REMOVE_VETOED && ext(fz[0])->Counts[IRP_MN_REMOVE_DEVICE] == 0);
    }
    {
        typedef NTSTATUS (*REQUEST)(PVOID *);
        PVOID event = (PVOID)1;
        /* Outside a backend thread even after shutdown: refused, no event. */
        CHECK(((REQUEST)WkLoaderLookupTest("PoRequestShutdownEvent"))(&event) == STATUS_INVALID_PARAMETER);
        CHECK(event == NULL);
    }

    if (failures) {
        printf("FAIL: %d of %d Plug and Play lifecycle checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d Plug and Play lifecycle checks: resident devloader ownership, start deferred to Init_Complete and one DriverEntry, "
           "child publication, property refresh and delayed native setup, a vetoed and an agreed stop, a restart without AddDevice, "
           "children kept on a failed relations answer, a refusal inside a pass, a vetoed removal cancelled "
           "children first, a stale relations request dropped, removal children first with the PDO's name gone, "
           "shutdown power once and no request after it, APM standby and suspend translated (queries children first, a veto and its cancel, the working state parents first, a late answer reconciled, a query past runSync\'s 10 s, Windows 98 left alone), the shutdown bounded per stack and contained where a root\'s own stack did not complete it, a request in service and one inline left out, a notification callback, an APM query at the shutdown, a pended answer, timeout withdrawal and late service, CONFIG_TEST_FAILED, "
           "PREREMOVE stopping children first, its veto, its timeout and a stop held past it, a three-level cancel, Remove_SubTree callbacks, interfaces, their aliases, lists and keys, notification of interfaces and target devices, the gateway's interfaces, nodes and removal.\n", checks);
    return 0;
}
