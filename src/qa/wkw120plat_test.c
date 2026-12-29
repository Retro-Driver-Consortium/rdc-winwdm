/* Host test of WKW120.VXD's platform adapter (src/kernel/wkw120vxd_plat.c;
 * design records 0039, section 3.5, 0041, section 6, and 0042, sections 4.1
 * and 4.5), with the VMM's and VXDLDR's thunks replaced: the heap asked for
 * zeroed memory (HEAPZEROINIT), the paths built under <Windows>\SYSTEM\WKW120\
 * with or without the directory's trailing backslash, the library loaded
 * with PELDR_LOADFLAG_KEEP_INIT as _PELDR_LoadModuleEx's last argument, a
 * detector refused with -9 or -12 taken as absent, nothing loaded when the
 * Windows directory is unknown, empty or too long, and the option and mark
 * read and written by the registry thunks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/personality.h>
#include <errno.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "wkwdfx_ledger.h"

#include "../kernel/wkw120vxd.h"
#include "wdxpcmbus.h"
#include "wdxp9xpages.h"
#include "wdxppciread.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static WK_XP_PCI_READ pciReader;
static unsigned pciSets, pciReads, pciWidth, pciOffset;
static int pciPresent, pciLocked;
static unsigned long pciSelector = 0x80001010;

static void WKW120_STDCALL setPciReader(WK_XP_PCI_READ reader)
{
    pciReader = reader;
    ++pciSets;
}

unsigned long modelPciDisable(void)
{
    CHECK(!pciLocked);
    pciLocked = 1;
    return 0x200;
}

void modelPciRestore(unsigned long flags)
{
    CHECK(pciLocked && flags == 0x200 && pciSelector == 0x80001010);
    pciLocked = 0;
}

void modelPciWrite(unsigned short port, unsigned long value)
{
    CHECK(pciLocked && port == 0xcf8);
    if (pciPresent) pciSelector = value;
}

static unsigned long modelPciData(unsigned short port, unsigned width)
{
    CHECK(pciLocked && port >= 0xcfc && port + width <= 0xd00);
    pciOffset = (pciSelector & 0xfc) + (port & 3);
    pciWidth = width;
    ++pciReads;
    if ((pciSelector & 0xffffff00UL) != 0x80001800UL) return 0xffffffffUL;
    if (!pciOffset) return 0x8086;
    if (pciOffset == 0x0e) return 0;
    return 0xa5;
}

unsigned char modelPciByte(unsigned short port)
{
    return (unsigned char)modelPciData(port, 1);
}

unsigned short modelPciWord(unsigned short port)
{
    return (unsigned short)modelPciData(port, 2);
}

unsigned long modelPciDword(unsigned short port)
{
    if (port != 0xcf8) return modelPciData(port, 4);
    CHECK(pciLocked);
    return pciPresent ? pciSelector : 0xffffffffUL;
}

static const char *configDir;
static unsigned long debuggerPresent, receivedBuild, receivedMinor, receivedDebugger;
static unsigned factsSet, pageQuerySet;
static unsigned pageServicesSet, pageServicesCleared;
static const WK_XP_9X_PAGES *reservationServices;
static unsigned profileSetupStep, checkProfileOrder, oldSupplement;
static unsigned long WKW120_STDCALL isFirstEdition(void) { return 0; }

static void WKW120_STDCALL setSeLater(void)
{
    CHECK(profileSetupStep == 0);
    ++profileSetupStep;
}
static int factsExport = 1, pageQueryExport = 1, pageQueryValid = 1, pageServicesExport = 1;
static unsigned fixedLinear, fixedHandle, fixedPte, fixedRead, fixedFrees, absentPage;
static unsigned watchedPage, watchedReads;
static unsigned long callerPte = 7UL;
static int logCaller;
static unsigned long lockedPages;
static unsigned pte[16];
static size_t firstPage, lastPage, lastQuery;
static unsigned pageQueries;
static const unsigned long *expectedImagePages;
static unsigned expectedImagePageCount;
static int interruptsMasked, queryFails;
typedef unsigned long (WK_CDECL *COPY_PTES)(unsigned long, unsigned long, unsigned long *, unsigned long);

unsigned long WK_CDECL WkW120CopyPageTable(unsigned long page, unsigned long count,
                                         unsigned long *entries, unsigned long flags)
{
    if (logCaller && page < 0xc0000) {
        CHECK(count == 1 && flags == 0);
        *entries = callerPte;
        return 1;
    }
    if (interruptsMasked) {
        CHECK(count == 1 && flags == 0);
        if (expectedImagePages)
            CHECK(pageQueries < expectedImagePageCount && page == expectedImagePages[pageQueries]);
        else
            CHECK(pageQueries == 0 || page == lastQuery + 1);
        ++pageQueries;
        lastQuery = page;
        *entries = page >= firstPage && page <= lastPage && page != absentPage;
        return !queryFails;
    }
    if (page >= 0x400 && page < 0x410 && count == 1 && !flags) {
        *entries = pte[page - 0x400];
        return 1;
    }
    if (page != 0xffbfe || (fixedLinear && page == fixedLinear >> 12)) {
        CHECK((!fixedLinear || page == fixedLinear >> 12) && count == 1 && flags == 0);
        if (page == watchedPage) ++watchedReads;
        *entries = page == absentPage ? 0 : fixedPte;
        return fixedRead;
    }
    CHECK(count == 1 && !flags);
    *entries = 0x123003;
    return pageQueryValid;
}

static unsigned long reserveResult;
static unsigned reserveCalls;
unsigned long WK_CDECL WkW120PageReserve(unsigned long base, unsigned long count, unsigned long flags)
{ (void)base; (void)count; (void)flags; ++reserveCalls; return reserveResult; }
unsigned long WK_CDECL WkW120PageCommit(unsigned long page, unsigned long count, unsigned long pager,
                                       unsigned long data, unsigned long flags)
{ (void)page; (void)count; (void)pager; (void)data; (void)flags; return 0; }
unsigned long WK_CDECL WkW120PageFree(unsigned long linear, unsigned long flags)
{ CHECK(linear == fixedHandle && !flags); ++fixedFrees; return 0; }
unsigned long WK_CDECL WkW120PageCommitPhys(unsigned long page, unsigned long count,
                                           unsigned long frame, unsigned long flags)
{ (void)page; (void)count; (void)frame; (void)flags; return 0; }
unsigned long WK_CDECL WkW120PageDecommit(unsigned long page, unsigned long count, unsigned long flags)
{ (void)page; (void)count; (void)flags; return 0; }
/* The VMM's page services for the user mapper: a page table of 16 pages
 * from page 400h, a global alias at C1230000h, locks and unlocks counted. */
static unsigned long lockFlags, lockPage, lockCount, unlockPage, unlockCount, unlockFlags;
static int locks, unlocks, lockFails;
unsigned long WK_CDECL WkW120LinPageLock(unsigned long page, unsigned long count, unsigned long flags)
{
    ++locks; lockPage = page; lockCount = count; lockFlags = flags;
    if (lockFails) return 0;
    /* The log controls lock the caller's pages without a global alias. */
    if (!(flags & 0x40000000UL)) lockedPages += count;
    return 0xC1230000UL;
}
unsigned long WK_CDECL WkW120LinPageUnLock(unsigned long page, unsigned long count, unsigned long flags)
{
    ++unlocks; unlockPage = page; unlockCount = count; unlockFlags = flags;
    if (!(flags & 0x40000000UL)) {
        CHECK(count <= lockedPages);
        lockedPages -= count;
    }
    return 1;
}

unsigned long WK_CDECL WkW120PageModifyPermissions(unsigned long page, unsigned long count,
                                                  unsigned long andMask, unsigned long orMask)
{ (void)page; (void)count; (void)andMask; (void)orMask; return 0xffffffffUL; }
unsigned long WK_CDECL WkW120SupervisorWriteProtect(void)
{ return 0; }

unsigned long WK_CDECL WkW120AllocatePages(unsigned long count, unsigned long type, unsigned long vm,
    unsigned long alignment, unsigned long first, unsigned long limit, unsigned long *physical, unsigned long flags)
{
    (void)count; (void)type; (void)vm; (void)alignment; (void)first; (void)limit; (void)physical; (void)flags;
    return 0;
}

static unsigned long WKW120_STDCALL setPageServices(const WK_XP_9X_PAGES *services)
{
    if (!services) {
        ++pageServicesCleared;
        reservationServices = NULL;
        return 0;
    }
    if (checkProfileOrder) {
        CHECK(profileSetupStep == 1);
        ++profileSetupStep;
    }
    CHECK(services->Reserve == WkW120PageReserve && services->Commit == WkW120PageCommit &&
          services->Free == WkW120PageFree && services->CommitPhys == WkW120PageCommitPhys &&
          services->Decommit == WkW120PageDecommit && services->Lock == WkW120LinPageLock &&
          services->Unlock == WkW120LinPageUnLock && services->ModifyPermissions == WkW120PageModifyPermissions &&
          services->SupervisorWriteProtect == WkW120SupervisorWriteProtect && services->Allocate == WkW120AllocatePages);
    ++pageServicesSet;
    reservationServices = services;
    return pageQueryValid;
}

static COPY_PTES installedPageQuery;

static unsigned long WKW120_STDCALL qualifyPageQuery(COPY_PTES copy)
{
    unsigned long entry;
    CHECK(!copy || copy == WkW120CopyPageTable);
    installedPageQuery = copy;
    ++pageQuerySet;
    if (!copy || !copy(0xffbfe, 1, &entry, 0)) return 0;
    CHECK(entry == 0x123003);
    return entry == 0x123003;
}
static const struct {
    unsigned Slot;
    const char *Name;
} requiredPageSlots[] = {
    { 0x61, "_CopyPageTable" }, { 0x11d, "_PageReserve" },
    { 0x11e, "_PageCommit" }, { 0x55, "_PageFree" },
    { 0x128, "_PageCommitPhys" }, { 0x11f, "_PageDecommit" },
    { 0x63, "_LinPageLock" }, { 0x64, "_LinPageUnLock" },
    { 0x133, "_PageModifyPermissions" }, { 0x53, "_PageAllocate" }
};
enum { VMM_DDB_ADDRESS = 0xc2000000u, VMM_TABLE_ADDRESS = 0xc2001000u,
       VMM_TABLE_COUNT = 0x134, VMM_WINDOW_ADDRESS = 0xff800000u };
static unsigned *const vmmDdb = (unsigned *)VMM_DDB_ADDRESS;
static unsigned *const vmmServices = (unsigned *)VMM_TABLE_ADDRESS;
static unsigned long vmmDdbAddress;
static unsigned vmmDdbLookups;

/* IFSMgr's DDB and service table beside the VMM's, in the same mapped
 * fixture pages (record 0109, section 6). */
enum { IFS_DDB_ADDRESS = 0xc2000200u, IFS_TABLE_ADDRESS = 0xc2001800u, IFS_TABLE_COUNT = 0x40 };
static unsigned long ifsDdbAddress;
static unsigned ifsDdbLookups;

unsigned WK_CDECL WkW120GetDdb(unsigned device)
{
    if (device == 0x40) {
        ++ifsDdbLookups;
        return ifsDdbAddress;
    }
    if (device == 0x15) return 1; /* Descriptor presence grants no DOS admission. */
    CHECK(device == 1);
    ++vmmDdbLookups;
    return vmmDdbAddress;
}

/* IFSMgr after its Device_Init: DDB_DEVICE_INIT_DONE in DDB_Flags (byte
 * 10), the service table at byte 48 with its count at 52, and a nonzero
 * IFSMgr_Ring0_FileIO slot (32h). */
static void resetIfsMgr(void)
{
    unsigned *ddb = (unsigned *)IFS_DDB_ADDRESS, *table = (unsigned *)IFS_TABLE_ADDRESS;
    memset(ddb, 0, 80);
    memset(table, 0, IFS_TABLE_COUNT * sizeof(unsigned));
    *(unsigned short *)((unsigned char *)ddb + 10) = 3; /* SYS_CRIT and DEVICE_INIT done */
    ddb[48 / 4] = IFS_TABLE_ADDRESS;
    ddb[52 / 4] = IFS_TABLE_COUNT;
    table[0x32] = 0xc0123456u;
    ifsDdbAddress = IFS_DDB_ADDRESS;
    ifsDdbLookups = 0;
}

static void resetVmmServices(void)
{
    unsigned i;
    vmmDdbAddress = (unsigned long)vmmDdb;
    /* Windows 98 DDK VMM.H VxD_Desc_Block: service table at byte 48,
     * service count at byte 52. The descriptor contains 32-bit fields. */
    vmmDdb[48 / 4] = (unsigned long)vmmServices;
    vmmDdb[52 / 4] = VMM_TABLE_COUNT;
    for (i = 0; i < sizeof(requiredPageSlots) / sizeof(requiredPageSlots[0]); ++i)
        vmmServices[requiredPageSlots[i].Slot] = 1;
}

static const char *versionValue;
static const char *acpValue;
unsigned long WK_CDECL WkW120TestDebugInstalled(void) { return debuggerPresent; }

/* The order of the load's hand-offs: the facts come first. */
static unsigned handOffs, factsAt, versionAt;
static void WKW120_STDCALL set9xFacts(unsigned long minor, unsigned long build, unsigned long debugger)
{
    ++factsSet;
    factsAt = ++handOffs;
    receivedMinor = minor;
    receivedBuild = build;
    receivedDebugger = debugger;
}
static unsigned long heapFlags, loadFlags, loadList;
static char loaded[300];
static int loads, loadExs, frees;
static long loadAnswer, loadExAnswer, addAnswer;
static int checkThreadDeviceInit;
static int adds, bridgeEnabled, keepTable, haveEntry, supplementOpens, avsLookups, deviceInitTest;
enum KMDF_LOG_CASE { KMDF_INACTIVE, KMDF_LOAD_FAIL, KMDF_ENTRY_FAIL, KMDF_IMAGE_FAIL, KMDF_IMAGE_OK,
                     KMDF_REFUSED };
static enum KMDF_LOG_CASE kmdfLogCase;
typedef long (WKW120_STDCALL *KMDF_TEST_BIND)(void *, void *, void *, void **);
static KMDF_TEST_BIND kmdfRefusedBind;

static const char *workingDetector, *nativeVersion;
static void *nativeQueueSlot;
static unsigned long versionMajor, versionMinor, versionBuild;

static void WKW120_STDCALL recordVersion(unsigned long major, unsigned long minor, unsigned long build)
{
    versionAt = ++handOffs;
    versionMajor = major;
    versionMinor = minor;
    versionBuild = build;
}
static int usbdTest, usbdAdds, usbdFailAdd;
static int failSnprintf, snprintfLookups, snprintfAdds, dbgPrintAdds, formatMissing;
static unsigned long usbdResident, usbdDrivers, usbdSystem, freedModules[4];
static int usbdUndecorated, usbdDecorated, usbdFallback;
/* Default to a native plain parser so other alias cases stay independent. */
static int usbdParsePlain, usbdParseDecorated;
static void *usbdAddress;
/* Windows 7's two names (record 0089, section 3b), each a bit, 1
 * USBD_GetRegistryKeyValue and 2 USBD_ValidateConfigurationDescriptor:
 * usbdW7 those the system's USBD.SYS exports, usbdW7Own those WKW120.SYS
 * (module 4) answers. */
static int usbdW7 = 3, usbdW7Own, w7GetRoutine, w7ValidateRoutine;
static unsigned usbdCount;
/* Me (record 0089, section 3b): USBD.SYS loads only once KS.SYS is loaded,
 * module usbdKs (0: no KS.SYS). */
static int usbdNeedsKs, usbdKsLoaded, usbdAbsent;
static unsigned long usbdKs;
static const char *usbdNames[4];
static void *usbdAddresses[4];
static int decoratedRoutine, fallbackRoutine, adoptedDelay, adoptedSpin;
static int parseRoutine, parseDecoratedRoutine;
static int nativeDelay, nativeSpin;
enum { TEST_SUPPLEMENT = 1, TEST_NTKERN = 20, TEST_HAL = 21 };
static int nativeNamespaces, nativeKernel, nativeHal;
static unsigned lookupSet;
static int cmPresent;
static unsigned cmRetryIdReads;
static WK_XP_CM_SOURCE cmSource;

static void WKW120_STDCALL setCmBus(WK_XP_CM_SOURCE source) { cmSource = source; }

unsigned long WK_CDECL WkW120CmLocate(unsigned long *node, const char *name, unsigned long flags)
{
    CHECK(!name && !flags);
    if (!cmPresent) return 0x0d;
    *node = 1;
    return 0;
}

unsigned long WK_CDECL WkW120CmId(unsigned long node, char *id, unsigned long bytes, unsigned long flags)
{
    const char *text = "ROOT\\*PNP0A03\\0000";
    if (cmRetryIdReads) text = cmRetryIdReads++ == 1 ? "PRIVATE-OLD-ID" : "PRIVATE-NEW-ID";
    CHECK(node == 1 && bytes > strlen(text) && !flags);
    strcpy(id, text);
    return 0;
}

unsigned long WK_CDECL WkW120CmChild(unsigned long *out, unsigned long node, unsigned long flags)
{
    (void)out;
    CHECK(node == 1 && !flags);
    return 0x0d;
}

unsigned long WK_CDECL WkW120CmSibling(unsigned long *out, unsigned long node, unsigned long flags)
{
    (void)out; (void)node; (void)flags;
    CHECK(0);
    return 0x0d;
}

unsigned long WK_CDECL WkW120CmParent(unsigned long *out, unsigned long node, unsigned long flags)
{
    (void)out; (void)node; (void)flags;
    CHECK(0);
    return 0x0d;
}

unsigned long WK_CDECL WkW120CmReadValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags)
{
    static const char driver[] = "USB\\1234";
    CHECK(cmRetryIdReads && node == 1 && !subkey && !strcmp(name, "Driver") &&
          type == 1 && *bytes >= sizeof(driver) && !flags);
    memcpy(data, driver, sizeof(driver));
    *bytes = sizeof(driver);
    return 0;
}

unsigned long WK_CDECL WkW120CmStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags)
{
    (void)status; (void)problem; (void)node; (void)flags;
    CHECK(0);
    return 0x0d;
}

unsigned long WK_CDECL WkW120CmSetup(unsigned long node, unsigned long flags)
{
    (void)node; (void)flags;
    CHECK(0);
    return 0x0d;
}

static void seeCmBus(unsigned long node, const char *id, void *context)
{
    CHECK(node == 1 && !strcmp(id, "ROOT\\*PNP0A03\\0000"));
    ++*(unsigned *)context;
}
static void *(WK_CDECL *nativeExport)(const char *);
static unsigned long WKW120_STDCALL set9xLookup(void *(WK_CDECL *lookup)(const char *))
{
    ++lookupSet;
    nativeExport = lookup;
    return 1;
}
static int portClsTest, portClsAdds, portClsFailAdd, portClsMissingFactory;
static int portClsFailSetter, portClsMissingShim, portClsSets, portClsLookups;
static int portClsFactory, portClsShim;
static void *portClsFactorySet;
static unsigned long portClsResident, portClsDrivers, portClsSystem, portClsSupplement;
static unsigned long ksModule, drmModule, ksResident, drmResident;
static long drmLoadFailure;
static const char *portClsPaths[8];
static int powerAvailable, powerChecks, powerRegistrations, platformSets, threadNotifies;
static unsigned long powerResult, notifiedThread;
static int powerNotifies;
static unsigned long (WK_CDECL *powerHandler)(unsigned long, unsigned long);

static long WKW120_STDCALL portClsSetFactory(void *factory)
{
    ++portClsSets;
    if (portClsFailSetter) return -1;
    portClsFactorySet = factory;
    return 0;
}


#include "../kernel/wklog.h"
#include "../kernel/wklogfile.h"
#include "../kernel/wkhang.h"
#include "wk_hang.h"

static unsigned long irqFlags = 0x200UL;
static unsigned long fileCallCount;
static int ifsPresent = 1, fileWouldBlock, fileWriteFails, scheduleFails;
static int logSchedules;
static void (WK_CDECL *pendingLogEvent)(void);

void WK_CDECL WkW120LogSaveEvent(void);
unsigned long WK_CDECL WkW120ScheduleLogSave(void)
{
    ++logSchedules;
    CHECK(!pendingLogEvent);
    if (scheduleFails) return 0;
    pendingLogEvent = WkW120LogSaveEvent;
    return 1;
}

static void runLogEvent(void)
{
    void (WK_CDECL *callback)(void) = pendingLogEvent;
    CHECK(callback != NULL);
    pendingLogEvent = NULL;
    if (callback) callback();
}

typedef struct {
    char Name[32];
    char Data[4096];
    unsigned long Bytes;
} LOG_FILE;
static LOG_FILE logFiles[4];
static LOG_FILE *openLogFile;
static int fileShortWrite, removeKitAtClose, unreadableKitAtClose, retireAtClose;
static unsigned long retireAtCloseResult;
static void (*closeHook)(void);
static long regOpenRc;

static LOG_FILE *findLogFile(const char *name)
{
    unsigned int i;
    for (i = 0; i < sizeof(logFiles) / sizeof(logFiles[0]); ++i)
        if (!strcmp(logFiles[i].Name, name)) return &logFiles[i];
    return NULL;
}

static void seedLogFiles(void)
{
    memset(logFiles, 0, sizeof(logFiles));
    strcpy(logFiles[0].Name, "C:\\WIN98\\WINWDM.LOG");
    strcpy(logFiles[0].Data, "previous");
    logFiles[0].Bytes = strlen(logFiles[0].Data);
    strcpy(logFiles[1].Name, "C:\\WIN98\\WINWDM.OLD");
    strcpy(logFiles[1].Data, "older");
    logFiles[1].Bytes = strlen(logFiles[1].Data);
    openLogFile = NULL;
}

static int logFileEquals(const char *name, const char *content)
{
    LOG_FILE *file = findLogFile(name);
    return file && file->Bytes == strlen(content) && !memcmp(file->Data, content, file->Bytes);
}

static unsigned long ifsError(WK_FILE_CALL *call, unsigned long error)
{
    call->Eax = error;
    return 1;
}

unsigned long WkW120LogTime(void) { return 0x123UL; }
unsigned long WkW120LogDisable(void)
{
    unsigned long token = irqFlags;
    irqFlags = 0;
    return token;
}
static unsigned long vmmReentered;
unsigned long WK_CDECL WkW120VmmReenterCount(void) { return vmmReentered; }
static int nestAfterAppend;
void WkW120LogRestore(unsigned long token)
{
    irqFlags = token;
    if (nestAfterAppend) {
        nestAfterAppend = 0;
        WkLogWrite("NESTED\r\n");
    }
}
unsigned long WK_CDECL WkW120IfsPresent(void) { return ifsPresent; }
/* The file of the hang log only (record 0198). */
static int hangTest, hangQueries, hangIdQueries;
static unsigned long hangSetting;
static const char *hangIdentity;
static unsigned char hangFile[WK_HANG_FILE_BYTES];
static unsigned long WK_CDECL hangFileCall(WK_FILE_CALL *call)
{
    switch (call->Eax) {
    case 0xD500:
        CHECK(!strcmp((const char *)call->Esi, "C:\\WIN98\\WINWDM.HNG") && call->Edx == 0x101);
        call->Eax = 9;
        return 0;
    case 0xD800:
        call->Eax = sizeof(hangFile);
        return 0;
    case 0xD600:
        memcpy((void *)call->Esi, hangFile + call->Edx, call->Ecx);
        call->Eax = call->Ecx;
        return 0;
    case 0xD601:
        memcpy(hangFile + call->Edx, (void *)call->Esi, call->Ecx);
        call->Eax = call->Ecx;
        return 0;
    }
    CHECK(call->Eax == 0xD700 && call->Ebx == 9);
    return 0;
}

unsigned long WK_CDECL WkW120FileCall(WK_FILE_CALL *call)
{
    const char *path = (const char *)call->Esi;
    LOG_FILE *file;

    ++fileCallCount;
    CHECK(irqFlags == 0x200UL);
    if (hangTest) return hangFileCall(call);
    /* An inline invocation would hang in the real service. */
    if (fileWouldBlock) {
        CHECK(!fileWouldBlock);
        return ifsError(call, 5);
    }
    switch (call->Eax) {
    case 0x4100:
        file = findLogFile(path);
        if (!file) return ifsError(call, 2);
        file->Name[0] = 0;
        return 0;
    case 0x5600:
        file = findLogFile(path);
        if (!file) return ifsError(call, 2);
        if (findLogFile((const char *)call->Edx)) return ifsError(call, 5);
        strcpy(file->Name, (const char *)call->Edx);
        return 0;
    case 0xD500:
        file = findLogFile(path);
        if (!file) file = findLogFile("");
        if (!file || openLogFile) return ifsError(call, 5);
        strcpy(file->Name, path);
        file->Bytes = 0;
        openLogFile = file;
        call->Eax = 17;
        return 0;
    case 0xD601: {
        /* The count comes back in EAX; ECX keeps the requested length. */
        unsigned long count = call->Ecx;
        if (fileWriteFails || !openLogFile || call->Edx != openLogFile->Bytes ||
            call->Ecx > sizeof(openLogFile->Data) - openLogFile->Bytes)
            return ifsError(call, 5);
        if (fileShortWrite && count) --count;
        memcpy(openLogFile->Data + openLogFile->Bytes, path, count);
        openLogFile->Bytes += count;
        call->Eax = count;
        return 0;
    }
    case 0x4300:
        if (!findLogFile(path)) return ifsError(call, 2);
        call->Ecx = 0x20;
        return 0;
    case 0xD700:
        CHECK(openLogFile != NULL);
        openLogFile = NULL;
        /* The uninstaller asks to retire the log while the save runs. */
        if (retireAtClose && closeHook) {
            retireAtClose = 0;
            closeHook();
        }
        /* The registry stops answering while the save is under way. */
        if (unreadableKitAtClose) {
            unreadableKitAtClose = 0;
            regOpenRc = 5;
        }
        /* The uninstaller runs while the save is under way. */
        if (removeKitAtClose) {
            removeKitAtClose = 0;
            regOpenRc = 2;
            for (file = logFiles; file < logFiles + 4; ++file)
                if (strstr(file->Name, ".LOG") || strstr(file->Name, ".OLD")) file->Name[0] = 0;
        }
        return 0;
    }
    CHECK(0);
    return ifsError(call, 1);
}
void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags)
{ heapFlags = flags; return calloc(1, bytes); }
void WK_CDECL WkW120HeapFree(void *address, unsigned long flags) { (void)flags; free(address); }
static void checkKmdfOpenFile(const char *file);
/* The cng.sys alias (record 0116, section 8): what the fakes answer. */
static int cngTest, cngAdds, cngOpens, cngMissingName;
static unsigned long cngResident, cngSystemFile, cngKitFile, cngKitResident;
static unsigned cngTableServes;     /* one bit a name another VxD's table serves */
static long cngDetectorAnswer;      /* what PELDR answers for a name not served */
static long cngAddResult;
static char cngLoaded[280];
static const char *cngRegistered[12];
static void *cngAddresses[12];
static unsigned long avsInitState = 0x20000000;
long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file, unsigned long list, unsigned long flags)
{
    ++loadExs;
    checkKmdfOpenFile(file);
    if (strstr(file, "\\WKW120.SYS")) ++supplementOpens;
    strcpy(loaded, file);
    loadList = list;
    loadFlags = flags;
    *module = 1;
    if (cngTest) {
        CHECK(flags == 4 && list == 0);
        ++cngOpens;
        if (strstr(file, "\\CNG.SYS")) {
            *module = cngSystemFile;
            return *module ? 0 : -3;
        }
        strcpy(cngLoaded, file);
        *module = cngKitFile;
        return *module ? 0 : -3;
    }
    if (portClsTest) {
        CHECK(flags == 4 && list == 0);
        static const char *const paths[] = {
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\KS.SYS", "C:\\WINDOWS\\SYSTEM\\KS.SYS",
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\DRMK.SYS", "C:\\WINDOWS\\SYSTEM\\DRMK.SYS",
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\PORTCLS.SYS", "C:\\WINDOWS\\SYSTEM\\PORTCLS.SYS",
            "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"
        };
        unsigned long modules[] = { ksModule, 0, drmModule, 0,
            portClsDrivers, portClsSystem, portClsSupplement };
        unsigned i;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
            if (!strcmp(file, paths[i])) break;
        CHECK(i < sizeof(paths) / sizeof(paths[0]) && loadExs <= 8);
        if (i == sizeof(paths) / sizeof(paths[0]) || loadExs > 8) return -1;
        portClsPaths[loadExs - 1] = paths[i];
        *module = modules[i];
        if (i == 2 && !*module) return drmLoadFailure;
        if (i == 3) return -3;
        return *module ? 0 : -12;
    }
    if (usbdTest) {
        if (!strcmp(file, "C:\\WINDOWS\\SYSTEM\\WKW120\\FORMAT.SYS")) {
            if (formatMissing) return -2;
            *module = 8;
            return 0;
        }
        if (bridgeEnabled && strstr(file, "\\WKD")) return loadExAnswer;
        if (bridgeEnabled && strstr(file, "\\WKW120.SYS")) return 0;
        if (strstr(file, "\\KS.SYS")) {
            *module = usbdKs;
            if (usbdKs) usbdKsLoaded = 1;
            return *module ? 0 : -12;
        }
        if (strstr(file, "USBD.SYS") && usbdAbsent) return -3;   /* unable to open: no such file */
        if (strstr(file, "USBD.SYS") && usbdNeedsKs && !usbdKsLoaded) return -12;
        if (strstr(file, "SYSTEM32")) *module = usbdDrivers;
        else if (strstr(file, "USBD.SYS")) *module = usbdSystem;
        else *module = usbdFallback ? 4 : 0;
        return *module ? 0 : -12;
    }
    return strstr(file, "WKD") && (!workingDetector || strcmp(file, workingDetector)) ? loadExAnswer : 0;
}
static int imageLoader;
static long mockImageLoad(unsigned long *module, const char *file);
static int mockImageFree(unsigned long module, long *result);
long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list)
{
    if (cngTest) {
        const char *detector = strstr(file, "\\WKW120\\WKDCNG");
        unsigned number;
        CHECK(detector && !list && strlen(detector) == strlen("\\WKW120\\WKDCNG00.SYS"));
        number = (unsigned)((detector[14] - '0') * 10 + detector[15] - '0');
        CHECK(number < 12);
        if (!(cngTableServes & (1u << number))) return cngDetectorAnswer;
        *module = 0x44;
        return 0;
    }
    if (imageLoader) {
        CHECK(!list);
        return mockImageLoad(module, file);
    }
    ++loads;
    strcpy(loaded, file);
    *module = 2;
    return loadAnswer;
}
unsigned long WK_CDECL WkW120PeldrGetModuleHandle(const char *name)
{
    if (cngTest) {
        if (!strcmp(name, "rdccng.sys")) return cngKitResident;
        CHECK(!strcmp(name, "cng.sys"));
        return cngResident;
    }
    if (portClsTest) {
        ++portClsLookups;
        if (!strcmp(name, "ks.sys")) return ksResident;
        if (!strcmp(name, "drmk.sys")) return drmResident;
        CHECK(!strcmp(name, "portcls.sys"));
        return portClsResident;
    }
    if (!strcmp(name, "ntoskrnl.exe")) return nativeNamespaces == 0 ? 0 : TEST_NTKERN;
    if (!strcmp(name, "hal.dll")) return nativeNamespaces == 0 ? 0 : TEST_HAL;
    if ((deviceInitTest || checkThreadDeviceInit) && strcmp(name, "usbd.sys")) return 0;  /* no resident KS, DRMK or PortCls */
    if (!strcmp(name, "ks.sys")) return 0;
    CHECK(!strcmp(name, "usbd.sys"));
    return usbdResident;
}
long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list)
{
    long result;
    (void)list;
    if (mockImageFree(module, &result)) return result;
    if ((usbdTest || portClsTest) && frees < (int)(sizeof(freedModules) / sizeof(freedModules[0]))) freedModules[frees] = module;
    ++frees;
    return 0;
}
static const void *apiSet;
static int apiSets, noSetApi, initializeSeq, setApiSeq, seq;
static void WKW120_STDCALL setApi(const void *api) { apiSet = api; ++apiSets; setApiSeq = ++seq; }
static void *WKW120_STDCALL provider(const char *name)
{
    if (!strcmp(name, "WkAvsSet9xApi")) return noSetApi ? NULL : (void *)setApi;
    return !strcmp(name, "KsGetParent") ? (void *)0xC0001780UL : NULL;
}
static long WKW120_STDCALL initialize(void)
{
    initializeSeq = ++seq;
    if (checkProfileOrder) {
        CHECK(profileSetupStep == 2);
        ++profileSetupStep;
    }
    return 0;
}

static void WKW120_STDCALL platformNotify(unsigned long event, unsigned long thread)
{
    if (!event) {
        ++threadNotifies;
        notifiedThread = thread;
    } else {
        ++powerNotifies;
    }
}
static unsigned long vmmCurrentThread;
unsigned long WK_CDECL WkW600VmmCurrentThread(void) { return vmmCurrentThread; }
void WK_CDECL WkW600CallOnMyStack(void (WK_CDECL *callback)(void *), void *argument,
    void *top, unsigned long bytes)
{ (void)callback; (void)argument; (void)top; (void)bytes; }
typedef void (WKW120_STDCALL *TEST_PLATFORM_NOTIFY)(unsigned long, unsigned long);
typedef void (WK_CDECL *TEST_STACK_SWITCH)(void (WK_CDECL *)(void *), void *, void *, unsigned long);
static TEST_PLATFORM_NOTIFY WKW120_STDCALL setPlatform(unsigned long (WK_CDECL *current)(void),
    TEST_STACK_SWITCH stack)
{
    CHECK(current == WkW600VmmCurrentThread && stack == WkW600CallOnMyStack);
    ++platformSets;
    return platformNotify;
}
int WK_CDECL WkW600PowerAvailable(void) { ++powerChecks; return powerAvailable; }
unsigned long WK_CDECL WkW600RegisterPower(unsigned long (WK_CDECL *handler)(unsigned long,
    unsigned long), unsigned long priority)
{
    ++powerRegistrations;
    CHECK(priority == 0x800000a5UL && handler(7, 0) == 0);
    if (!powerResult) powerHandler = handler;
    return powerResult;
}
/* The image hold's loader and VMM thunks (record 0083, section 3.3). */
static int holdExport, hookAnswer, hookCalls, holdSets, maskDepth, mutexHeld;
static void *boundBind, *boundHold, *boundRelease, *boundFree;
static unsigned *loadScanMasks;
static unsigned long simulatedThreadFlags;
static int simulateThreadIrq;
static unsigned long vmmVersion = 0x040a;
#define ENTRY(i) ((void *)(size_t)(0xE0000UL + 0x100UL * (unsigned)(i)))
int WK_CDECL WkW120HookImageFree(void) { ++hookCalls; return hookAnswer; }
unsigned long WK_CDECL WkW120VmmVersion(void) { return vmmVersion; }
unsigned long WK_CDECL WkW120Mask(void)
{
    if (simulateThreadIrq) {
        unsigned long flags = simulatedThreadFlags;
        ++maskDepth;
        simulatedThreadFlags &= ~0x200UL;
        return flags;
    }
    if (loadScanMasks) ++*loadScanMasks;
    return (unsigned long)++maskDepth;
}
void WK_CDECL WkW120Unmask(unsigned long flags)
{
    if (simulateThreadIrq)
        simulatedThreadFlags = flags;
    else
        CHECK(flags == (unsigned long)maskDepth);
    --maskDepth;
}
unsigned long WK_CDECL WkW120CreateMutex(long boost, unsigned long flags) { CHECK(!boost && !flags && !maskDepth); return 1; }
void WK_CDECL WkW120EnterMutex(unsigned long mutex, unsigned long flags)
{
    CHECK(mutex == 1 && flags == 5 && !maskDepth && !mutexHeld);
    mutexHeld = 1;
}
void WK_CDECL WkW120LeaveMutex(unsigned long mutex)
{
    CHECK(mutex == 1 && !maskDepth && mutexHeld);
    mutexHeld = 0;
}
static void WKW120_STDCALL setImageHold(void *bind, void *hold, void *release, void *freeOwed)
{
    ++holdSets;
    boundBind = bind;
    boundHold = hold;
    boundRelease = release;
    boundFree = freeOwed;
}

/* The load windows' hooks and the guard's export (record 0083, section 3.3). */
static int guardExport, completedHookAnswer = 1, askedHookAnswer = 1, completedHooks, askedHooks;
static int loadHookAnswer = 1, loadHooks;
static int guardSets, guardAdds, guardAddAnswer;
static void *boundGuard;
static unsigned long guardTable = 9;
static char guardForm;
int WK_CDECL WkW120HookEntryCompleted(void) { ++completedHooks; return completedHookAnswer; }
int WK_CDECL WkW120HookEntryAsked(void) { ++askedHooks; return askedHookAnswer; }
int WK_CDECL WkW120HookLoad(void) { ++loadHooks; return loadHookAnswer; }
static void WKW120_STDCALL setDeleteGuard(void *guard) { ++guardSets; boundGuard = guard; }

static unsigned long kmdfBootForms;
static unsigned kmdfBootTables;
static void WKW120_STDCALL setBootOptions(unsigned long forms) { kmdfBootForms = forms; }
static int WKW120_STDCALL kmdfAtPassive(void) { return 1; }
static void *WKW120_STDCALL kmdfCurrentThread(void) { return &kmdfLogCase; }
static void WKW120_STDCALL kmdfYield(void) { }
static const WKW120_KMDF_API kmdfLogApi = {
    NULL, kmdfAtPassive, NULL, NULL, kmdfCurrentThread, kmdfYield
};
static void WKW120_STDCALL setBootRegistered(const WKW120_REGISTERED *names,
    unsigned long count, unsigned long level)
{
    /* The bridge itself is exercised in wkw120_test. */
    if (count == WKW120_KMDF_REGISTERED) {
        WKW120_KMDF_BRIDGE *bridge = (WKW120_KMDF_BRIDGE *)names;
        if (kmdfLogCase) bridge->Api = &kmdfLogApi;
        if (kmdfLogCase) bridge->Level |= WKW120_KMDF_OWN_ACCEPTED;
        return;
    }
    CHECK(names && count == 1 && level == 0);
}

static void *WK_CDECL addressEntry(void) { return (void *)0xC0001120UL; }
void *WK_CDECL WkW120PeldrGetEntryPoint(unsigned long module)
{
    if (module == 43 && kmdfLogCase >= KMDF_IMAGE_FAIL) return (void *)(0xc29c7ac0UL + 0xb03e);
    return module == 1 && haveEntry ? (void *)addressEntry : NULL;
}
/* wkSetPlatform98 over a fake supplement (module 77) and NTKERN. */
static WKW120_PLATFORM98 seenPlatform;
static int criticalExports, platformSets, nativeEjectExport, noPlatform98;
static const unsigned char *criticalAnchor;
static void *capturedEject;
static int fakeEject;
static void *ejectSlot = &fakeEject;
static const unsigned char *WKW120_STDCALL feAnchor(void) { return criticalAnchor; }
static void WKW120_STDCALL captureEject(void *address) { capturedEject = address; }
static void WKW120_STDCALL nativeEnterCritical(void) { }
static void WKW120_STDCALL nativeLeaveCritical(void) { }
static void *enterSlot = (void *)nativeEnterCritical, *leaveSlot = (void *)nativeLeaveCritical;
static void WKW120_STDCALL capturePlatform(const WKW120_PLATFORM98 *platform)
{
    seenPlatform = *platform;
    ++platformSets;
}

static const char *const threadExports[] = {
    WKW120_THREAD_ALLOCATE, WKW120_THREAD_FREE, WKW120_THREAD_DRAIN,
    WKW120_PREPARE_THREAD_GROUP, WKW120_ACTIVATE_THREAD_GROUP,
    WKW120_THREAD_READY, WKW120_THREAD_CONTROL
};
static unsigned threadResolves, threadVerifyCalls, threadPrepareCalls, threadMissingExport;
static unsigned threadEvents, threadMessage, threadSubject;
static unsigned threadAliases, threadActivates;
static unsigned threadReadyChecks;
static int deviceInitHasPrepare;
static unsigned threadSubmits, threadRetries, threadDrains;
static int threadEventQueued, threadRetryQueued;
static int threadRejectProviders, threadUnsafe, threadRejectSchedule, threadRejectRetry;
static int threadScheduleReenter, threadDrainReenter, threadNeedsNamespace;
static void *threadContext, *threadNamespace;
static int fakeThreadStorage;

static void *WKW120_STDCALL threadAllocate(void *ctx, WK_W120_THREAD_WORD bytes)
{
    CHECK(ctx == threadContext && bytes == 80 && !maskDepth);
    return &fakeThreadStorage;
}

static void WKW120_STDCALL threadFree(void *ctx, void *address)
{
    CHECK(ctx == threadContext && address == &fakeThreadStorage && !maskDepth);
}

void WK_CDECL WkW120ThreadDrainEvent(void);
void WK_CDECL WkW120ThreadRetryDrain(void);
static WK_W120_THREAD_REQUEST_DRAIN requestThreadDrain;
static int wkPrepareThreadProfiles(unsigned long, unsigned, WKW120_THREAD_STATE_FN *,
    WKW120_THREAD_STATE_FN *);

static unsigned char WKW120_STDCALL threadDrain(void)
{
    CHECK(!maskDepth);
    ++threadDrains;
    if (threadDrainReenter) {
        threadDrainReenter = 0;
        CHECK(requestThreadDrain(threadContext));
        WkW120ThreadDrainEvent();
    }
    return !threadNeedsNamespace || threadNamespace == &fakeThreadStorage;
}

#ifdef WK_W120_THREAD_CANDIDATE
void WK_CDECL WkW120Debug(const char *text);

static void WKW120_STDCALL setThreadPrintLog(WK_W120_THREAD_PRINT_LOG log)
{
    CHECK(log == WkW120Debug);
}
#endif

static unsigned WKW120_STDCALL prepareThread(const WKW120_THREAD_PLATFORM *profile)
{
    const WK_W120_THREAD_QUALIFIED_PLATFORM *qualified =
        (const WK_W120_THREAD_QUALIFIED_PLATFORM *)profile;
    WKW120_THREAD_STATE_FN activate = NULL, ready = NULL;

#ifdef WK_W120_THREAD_CANDIDATE
    CHECK(profile->Abi == WK_W120_THREAD_CANDIDATE_ABI);
#else
    CHECK(profile->Abi == WK_W120_THREAD_QUALIFIED_ABI);
#endif
    CHECK(profile->CurrentVmmThread == WkW600VmmCurrentThread && !threadEvents);
    CHECK(qualified->Services && qualified->Services->Allocate == threadAllocate);
    threadContext = qualified->Services->Context;
    requestThreadDrain = qualified->Services->RequestDrain;
    CHECK(!requestThreadDrain(threadContext));
    ++threadPrepareCalls;
    CHECK(!wkPrepareThreadProfiles(TEST_SUPPLEMENT, profile->Profile, &activate, &ready));
    CHECK(!activate && !ready);
    return !threadUnsafe;
}

static unsigned WKW120_STDCALL threadActivate(void) { ++threadActivates; return 1; }
static unsigned WKW120_STDCALL threadState(void) { ++threadReadyChecks; return 1; }

static void WKW120_STDCALL threadControl(unsigned long message, unsigned long subject)
{
    ++threadEvents;
    threadMessage = (unsigned)message;
    threadSubject = (unsigned)subject;
}

void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{
    (void)list;
    if (cngTest) {
        CHECK(module == cngKitFile);
        return cngMissingName && !strcmp(name, "BCryptHashData") ? NULL : (void *)name;
    }
    if (module == TEST_SUPPLEMENT) {
        void *addresses[] = {
            (void *)threadAllocate, (void *)threadFree, (void *)threadDrain,
            (void *)prepareThread, (void *)threadActivate, (void *)threadState, (void *)threadControl
        };
#ifdef WK_W120_THREAD_CANDIDATE
        if (!strcmp(name, WKW120_SET_THREAD_PRINT_LOG))
            return (void *)setThreadPrintLog;
#endif
        unsigned i;
        if (checkThreadDeviceInit && !strncmp(name, "WkW120Thread_", 13)) {
            ++threadAliases;
            return &fakeThreadStorage;
        }
        for (i = 0; i < sizeof(threadExports) / sizeof(threadExports[0]); ++i)
            if (!strcmp(name, threadExports[i])) {
                ++threadResolves;
                return threadMissingExport == i + 1 ? NULL : addresses[i];
            }
    }
    if ((module == 1 || module == 77 || module == TEST_SUPPLEMENT) && !strcmp(name, WKW120_SET98_PLATFORM))
        return noPlatform98 ? NULL : (void *)capturePlatform;
    if (module == 77 && !strcmp(name, WKW120_GET98_ANCHOR)) return (void *)feAnchor;
    if (module == 77 && !strcmp(name, "WkW120SetNativeEject")) return (void *)captureEject;
    if (module == 77) return NULL;
    if (module == 2 && !strcmp(name, "WkDetectedImport") && strstr(loaded, "WKD00106"))
        return nativeEjectExport ? &ejectSlot : NULL;
    /* The detector images of the region pair (WKD00104 and WKD00105 in
     * the list below): each import read only where the system has it. */
    if (criticalExports && module == 2 && !strcmp(name, "WkDetectedImport") && strstr(loaded, "WKD00104"))
        return criticalExports == 2 ? &enterSlot : NULL;
    if (criticalExports && module == 2 && !strcmp(name, "WkDetectedImport") && strstr(loaded, "WKD00105"))
        return &leaveSlot;
    if (portClsTest) {
        if (module == portClsSupplement && !strcmp(name, "WkW120SetPortClsFactory"))
            return (void *)portClsSetFactory;
        if (module == portClsSupplement && !strcmp(name, "W120_PcNewInterruptSync"))
            return portClsMissingShim ? NULL : &portClsShim;
        if ((module == portClsDrivers || module == portClsSystem) && !strcmp(name, "PcNewInterruptSync"))
            return portClsMissingFactory ? NULL : &portClsFactory;
    }
    if (!strcmp(name, "WkW120QualifyPageQuery"))
        return pageQueryExport ? (void *)qualifyPageQuery : NULL;
    if (!strcmp(name, "WkW120SetPageServices"))
        return pageServicesExport ? (void *)setPageServices : NULL;
    if (!strcmp(name, "zWkW120IsFirstEdition"))
        return oldSupplement ? NULL : (void *)isFirstEdition;
    if (!strcmp(name, "WkW120SetSeLater"))
        return checkProfileOrder ? (void *)setSeLater : NULL;
    if (!strcmp(name, "WkW120Set9xFacts")) return factsExport ? (void *)set9xFacts : NULL;
    if (!strcmp(name, "WkW120Set9xLookup")) return (void *)set9xLookup;
    if (!strcmp(name, "WkW120SetPciReader")) return (void *)setPciReader;
    if (!strcmp(name, "WkW120SetCmBusSource")) return (void *)setCmBus;
    if (module == TEST_NTKERN && nativeKernel && (!strcmp(name, "KeInitializeEvent") ||
                                         !strcmp(name, "Collision")))
        return &nativeKernel;
    if (module == TEST_HAL && nativeHal && (!strcmp(name, "HalGetBusData") ||
                                     !strcmp(name, "Collision") || !strcmp(name, "HalOnly")))
        return &nativeHal;
    if (module == 8 && !strcmp(name, "_snprintf")) {
        CHECK(usbdAdds == 1 && usbdAddress == &decoratedRoutine && adds == 1);
        ++snprintfLookups;
        return failSnprintf ? NULL : &fallbackRoutine;
    }
    if (module == 8 && !strcmp(name, "DbgPrint")) return &fallbackRoutine;
    if (module == 4 && usbdFallback == 1 && !strcmp(name, "WkW120BuildUsbRequest")) return &fallbackRoutine;
    if (!strcmp(name, "USBD_GetRegistryKeyValue") || !strcmp(name, "USBD_ValidateConfigurationDescriptor")) {
        int bit = !strcmp(name, "USBD_GetRegistryKeyValue") ? 1 : 2;
        int usbdModule = module && (module == usbdResident || module == usbdDrivers || module == usbdSystem);
        return (usbdW7 & bit) && usbdModule && module != 4 ? &decoratedRoutine : NULL;
    }
    if (module == 4 && (usbdW7Own & 1) && !strcmp(name, "WkW120UsbdGetRegistryKeyValue")) return &w7GetRoutine;
    if (module == 4 && (usbdW7Own & 2) && !strcmp(name, "WkW120UsbdValidate")) return &w7ValidateRoutine;
    if (usbdUndecorated && !strcmp(name, "USBD_CreateConfigurationRequestEx")) return &decoratedRoutine;
    if (usbdDecorated && !strcmp(name, "_USBD_CreateConfigurationRequestEx@8")) return &decoratedRoutine;
    if (usbdParsePlain && !strcmp(name, "USBD_ParseConfigurationDescriptorEx")) return &parseRoutine;
    if (usbdParseDecorated && !strcmp(name, "_USBD_ParseConfigurationDescriptorEx@28")) return &parseDecoratedRoutine;
    /* Also answer for handle zero so the provider must enforce its gate
     * before consulting the resolver with no adopted supplement. */
    if (!strcmp(name, "KeDelayExecutionThread")) {
        if (module == TEST_NTKERN) return &nativeDelay;
        if (module == TEST_SUPPLEMENT || !module) return &adoptedDelay;
    }
    if (!strcmp(name, "KeAcquireSpinLockRaiseToSynch")) {
        if (module == TEST_HAL) return &nativeSpin;
        if (module == TEST_SUPPLEMENT || !module) return &adoptedSpin;
    }
    if (!strcmp(name, "WkDetectedImport")) return module == 2 ? &nativeQueueSlot : NULL;
    if (!strcmp(name, "WkW120SetNativeVersion")) return (void *)recordVersion;
    if (!strcmp(name, "WkW600SetPlatform") && module == 1) return (void *)setPlatform;
    if (!strcmp(name, "WkW120SetImageHold") && module == 1 && holdExport) return (void *)setImageHold;
    if (!strcmp(name, "WkW120SetDeleteGuard") && module == 1 && guardExport) return (void *)setDeleteGuard;
    if (!strcmp(name, "W120_IoDeleteDevice98") && module == 1 && guardExport) return &guardForm;
    if (module == TEST_SUPPLEMENT) {
        if (!strcmp(name, WKW120_SET_OPTIONS)) return (void *)setBootOptions;
        if (!strcmp(name, WKW120_SET_REGISTERED_LEVEL)) return (void *)setBootRegistered;
        if (!strcmp(name, "OptionalForm")) return &guardForm;
    }
    if (module == TEST_SUPPLEMENT && !strcmp(name, "WkW120AvsAddress")) ++avsLookups;
    if (module != TEST_SUPPLEMENT || !bridgeEnabled) return NULL;
    if (!strcmp(name, "WkW120AvsAddress")) return (void *)provider;
    if (!strcmp(name, "WkW120Initialize")) return (void *)initialize;
    return NULL;
}
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{
    if (cngTest) {
        unsigned i;
        CHECK(!strcmp(module, "cng.sys") && functions == 12 && names == 12 && ordinalBase == 0x1000 && !list);
        for (i = 0; i < 12 && names == 12; ++i) {
            CHECK(ordinals[i] == i);
            cngRegistered[i] = nameList[i];
            cngAddresses[i] = addresses[i];
        }
        ++cngAdds;
        *table = cngAddResult ? 0 : 77;
        return cngAddResult;
    }
    if (!strcmp(module, "wkw120test.sys")) {
        ++kmdfBootTables;
        CHECK(functions == 1 && names == 1 && ordinalBase == 1 && !list && ordinals[0] == 0);
        CHECK(!strcmp(nameList[0], "OptionalForm") && addresses[0] == &guardForm);
        *table = 10;
        return 0;
    }
    if (kmdfLogCase && !strcmp(module, "wdfldr.sys")) {
        CHECK(names == 8 && !strcmp(nameList[4], "WdfVersionBind"));
        kmdfRefusedBind = (KMDF_TEST_BIND)addresses[4];
        *table = 45;
        return 0;
    }
    if (kmdfLogCase) {
        CHECK(!strcmp(module, "ntoskrnl.exe") && !functions && !names && ordinalBase == 1 && !list);
        *table = 44;
        return 0;
    }
    if (!strcmp(module, "ntoskrnl.exe") && names == 1 &&
        (!strcmp(nameList[0], "_snprintf") || !strcmp(nameList[0], "DbgPrint"))) {
        CHECK(usbdAdds == 1 && usbdAddress == &decoratedRoutine && adds == 1);
        if (!strcmp(nameList[0], "_snprintf")) ++snprintfAdds;
        else ++dbgPrintAdds;
        *table = 7;
        return 0;
    }
    if (!strcmp(module, "ntoskrnl.exe")) {
        ++guardAdds;
        CHECK(boundGuard == NULL);               /* the name before the guard */
        CHECK(functions == 1 && names == 1 && ordinalBase == 1 && !list && ordinals[0] == 0);
        CHECK(!strcmp(nameList[0], "IoDeleteDevice") && addresses[0] == &guardForm);
        if (guardAddAnswer) return guardAddAnswer;
        *table = guardTable;
        return 0;
    }
    if (!strcmp(module, "portcls.sys")) {
        ++portClsAdds;
        CHECK(portClsFactorySet == &portClsFactory);
        CHECK(functions == 1 && names == 1 && ordinalBase == 0x100 && !list && ordinals[0] == 0);
        CHECK(!strcmp(nameList[0], "PcNewInterruptSync") && addresses[0] == &portClsShim);
        if (portClsFailAdd) return portClsFailAdd < 0 ? -10 : 0;
        *table = 6;
        return 0;
    }
    if (!usbdTest || !strcmp(module, "wkavs9x.sys")) {
        ++adds;
        CHECK(!strcmp(module, "wkavs9x.sys"));
        CHECK(functions == 1 && names == 1 && ordinalBase == 1);
        CHECK(!strcmp(nameList[0], "WkAvs9xApi") && ordinals[0] == 0 && addresses[0]);
        if (keepTable) *table = 2;
        return addAnswer;
    }
    ++usbdAdds;
    CHECK(functions == names && functions >= 1 && functions <= 4 && ordinalBase == 1 && !list);
    CHECK(!strcmp(module, "usbd.sys"));
    usbdCount = functions <= 4 ? functions : 0;
    for (unsigned i = 0; i < usbdCount; ++i) {
        CHECK(ordinals[i] == i && addresses[i]);
        if (i) CHECK(strcmp(nameList[i - 1], nameList[i]) < 0);   /* sorted */
        usbdNames[i] = nameList[i];
        usbdAddresses[i] = addresses[i];
    }
    usbdAddress = !strcmp(nameList[0], "USBD_CreateConfigurationRequestEx") ? addresses[0] : NULL;
    if (usbdFailAdd) return usbdFailAdd < 0 ? -1 : 0;
    *table = 5;
    return 0;
}
static unsigned long reservedExportTable, nextMappingTable = 18;
static unsigned unrelatedMappingTableRemoves;
static long refuseMappingRemoval;
long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list)
{
    CHECK(!list);
    if (table == 18) ++unrelatedMappingTableRemoves;
    if (table == reservedExportTable) {
        if (refuseMappingRemoval) return refuseMappingRemoval;
        reservedExportTable = 0;
    }
    return 0;
}
const char *WK_CDECL WkW120ConfigDirectory(void) { return configDir; }

/* A fake registry of two values (0042, sections 4.1 and 4.5), and the log. */
static long regOpenRc, regQueryRc, regSetRc, regDeleteRc, regFlushRc, markQueryRc;
static long autoSaveRc = 2;
static unsigned long autoSaveType = 4, autoSaveData, autoSaveBytes = 4;
static int regOpens, regCloses, regQueries, regSets, regDeletes, regFlushes;
static int haveApproximate, haveLevels;
static const char *kitFolder;
static const char *kmdfRoute, *kmdfBuild, *kmdfSetupRecord;
static int kmdfKeyMissing, kmdfMissingFlag;
static long startRefusedRc = 2;
static unsigned long startRefusedType, startRefusedBytes, startRefusedData;
static unsigned startRefusedReads;
static int kmdfRouteKeyOpen;
static unsigned char kmdfDigest[2][32];
static int kmdfBadBuildMetadata;
#define KMDF_TEST_ENTRY 0x4010
#define KMDF_TEST_IMAGE_SIZE 0x9000
#define KMDF_TEST_FILE_SIZE KMDF_TEST_IMAGE_SIZE
static unsigned int kmdfBuildImageSize[2] = { KMDF_TEST_IMAGE_SIZE, KMDF_TEST_IMAGE_SIZE };
static unsigned long approximateType, approximateData, approximateSize;
static unsigned long levelsType, levelsData, levelsSize;
static char logBuf[32768];
static int wkLogReady;
static unsigned long traceData;
static unsigned long eventLevel, eventMirror;
static int eventSettings, eventQueries;
static int diagnosticsKey, checkLogKitKey;
static long diagnosticsOpenRc;

void WK_CDECL WkW120DebugPort(const char *text)
{
    size_t used = strlen(logBuf), bytes = strlen(text);
    CHECK(irqFlags == (!strncmp(text, "00000123 W120 ", 14) ? 0 : 0x200UL));
    CHECK(bytes < sizeof(logBuf) - used);
    if (bytes < sizeof(logBuf) - used)
        memcpy(logBuf + used, text, bytes + 1);
}

void WK_CDECL WkW120Debug(const char *text)
{
    if (wkLogReady) WkLogWrite(text);
    WkW120DebugPort(text);
}
void WK_CDECL WkW120OutDebugString(const char *text) { (void)text; }

long WK_CDECL WkW120RegOpenKey(unsigned long key, const char *subkey, unsigned long *result)
{
    if (checkLogKitKey) {
        CHECK(key == 0x80000002UL);
        CHECK(!strcmp(subkey, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    }
    if (!strcmp(subkey, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\Diagnostics")) {
        if (diagnosticsOpenRc) return diagnosticsOpenRc;
        if (!diagnosticsKey) return 2;
        *result = 2;
        return 0;
    }
    if (!strcmp(subkey, "System\\CurrentControlSet\\Control\\WkWdf")) {
        if (kmdfKeyMissing) return 2;
        if (kmdfRoute) {
            kmdfRouteKeyOpen = 1;
            *result = 3;
            return 0;
        }
    }
    if (!strcmp(subkey, "System\\CurrentControlSet\\Control\\WkWdf\\Builds\\Build1") && kmdfRoute) {
        *result = 4;
        return 0;
    }
    ++regOpens;
    if (regOpenRc) return regOpenRc;
    *result = 1;
    return 0;
}
long WK_CDECL WkW120RegCloseKey(unsigned long key)
{
    if (key == 3) kmdfRouteKeyOpen = 0;
    ++regCloses;
    return 0;
}
long WK_CDECL WkW120RegQueryValueEx(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *data, unsigned long *bytes)
{
    unsigned i;
    (void)reserved;
    if (key == 2 && !strcmp(name, "Trace")) {
        CHECK(*bytes == 4);
        *type = 4;
        memcpy(data, &traceData, 4);
        return 0;
    }
    if (key == 2 && !strcmp(name, "HangLog")) {
        CHECK(*bytes == 4);
        ++hangQueries;
        if (!hangSetting) return 2;
        *type = 4;
        memcpy(data, &hangSetting, 4);
        return 0;
    }
    if (key == 2 && !strcmp(name, "HangLogId")) {
        CHECK(hangSetting == 1 && *bytes >= WK_HANG_ID_CHARS + 1);
        ++hangIdQueries;
        if (!hangIdentity) return 2;
        *type = 1;
        *bytes = strlen(hangIdentity) + 1;
        strcpy(data, hangIdentity);
        return 0;
    }
    if (key == 2 && !strcmp(name, "AutoSave")) {
        CHECK(*bytes == 4);
        if (autoSaveRc) return autoSaveRc;
        *type = autoSaveType;
        *bytes = autoSaveBytes;
        memcpy(data, &autoSaveData, 4);
        return 0;
    }
    if (key == 2 && (!strcmp(name, "LogLevel") || !strcmp(name, "LogMirror"))) {
        CHECK(*bytes == 4);
        if (!eventSettings) return 2;
        ++eventQueries;
        *type = 4;
        *(unsigned long *)data = !strcmp(name, "LogLevel") ? eventLevel : eventMirror;
        return 0;
    }
    if (!strcmp(name, "StartRefused")) {
        CHECK(key == 2 && *bytes == 4 && !kmdfRouteKeyOpen);
        ++startRefusedReads;
        if (startRefusedRc) return startRefusedRc;
        memcpy(data, &startRefusedData, 4);
        *type = startRefusedType;
        *bytes = startRefusedBytes;
        return 0;
    }
    ++regQueries;
    if (regQueryRc) return regQueryRc;
    if (key == 3) {
        const char *text = !strcmp(name, "Route") ? kmdfRoute : kmdfBuild;
        size_t length;
        CHECK(!strcmp(name, "Route") || !strcmp(name, "ActiveBuild"));
        if (!text) return 2;
        length = strlen(text) + 1;
        if (length > *bytes) return 234;
        *type = 1;
        *bytes = length;
        memcpy(data, text, length);
        return 0;
    }
    if (key == 4) {
        static const char *const names[2][4] = {
            { "WdfLdrSize", "WdfLdrSha256", "WdfLdrEntryRva", "WdfLdrImageSize" },
            { "Wdf01000Size", "Wdf01000Sha256", "Wdf01000EntryRva", "Wdf01000ImageSize" }
        };
        unsigned j;
        for (i = 0; i < 2; ++i) {
            for (j = 0; j < 4; ++j) {
                unsigned int value = j == 0 ? KMDF_TEST_FILE_SIZE :
                    j == 2 ? KMDF_TEST_ENTRY + i : kmdfBuildImageSize[i];
                if (strcmp(name, names[i][j])) continue;
                if (j == 1 && i == 1 && kmdfBadBuildMetadata) return 2;
                CHECK(*bytes == (j == 1 ? 32 : 4));
                *type = j == 1 ? 3 : 4;
                memcpy(data, j == 1 ? (const void *)kmdfDigest[i] : &value, *bytes);
                return 0;
            }
        }
        CHECK(0);
        return 2;
    }
    if (!strcmp(name, "KmdfRegistrationMissing")) {
        unsigned int value = kmdfMissingFlag;
        if (!kmdfMissingFlag) return 2;
        CHECK(*bytes == sizeof(value));
        *type = 4;
        memcpy(data, &value, sizeof(value));
        return 0;
    }
    if (!strcmp(name, "Kmdf98Setup")) {
        size_t length;
        if (!kmdfSetupRecord) return 2;
        length = strlen(kmdfSetupRecord) + 1;
        if (length > *bytes) return 234;
        *type = 1;
        *bytes = length;
        memcpy(data, kmdfSetupRecord, length);
        return 0;
    }
    if (!strcmp(name, "InstallLocation")) {
        const char *path = kitFolder;
        size_t size;
        if (!path) return 2;
        size = strlen(path) + 1;
        *type = 1;
        if (*bytes < size) { *bytes = size; return 234; }
        *bytes = size;
        memcpy(data, path, size);
        return 0;
    }
    /* As the VMM's service: *bytes is the buffer's size on the way in; a
     * value longer than it answers ERROR_MORE_DATA (234) with its length,
     * nothing copied. */
    if (!strcmp(name, "VersionNumber")) {
        unsigned long length;
        const char *version = versionValue ? versionValue : nativeVersion;
        if (!version) return 2;
        length = strlen(version) + 1;
        if (*bytes < length) return 234;
        memcpy(data, version, length);
        *bytes = length;
        *type = 1;
        return 0;
    }
    if (!strcmp(name, "ACP")) {
        unsigned long length;
        if (!acpValue) return 2;
        length = strlen(acpValue) + 1;
        if (*bytes < length) return 234;
        memcpy(data, acpValue, length);
        *bytes = length;
        *type = 1;
        return 0;
    }
    if (!strcmp(name, "WdmApproximate")) {
        if (!haveApproximate) return 2;
        *type = approximateType;
        if (*bytes < approximateSize) { *bytes = approximateSize; return 234; }
        *bytes = approximateSize;
        if (data) memcpy(data, &approximateData, approximateSize < 4 ? approximateSize : 4);
        return 0;
    }
    if (!strcmp(name, "LevelsPending")) {
        if (markQueryRc) return markQueryRc;
        if (!haveLevels) return 2;
        *type = levelsType;
        if (*bytes < levelsSize) { *bytes = levelsSize; return 234; }
        *bytes = levelsSize;
        if (data) memcpy(data, &levelsData, levelsSize < 4 ? levelsSize : 4);
        return 0;
    }
    return 2;
}
long WK_CDECL WkW120RegSetValueEx(unsigned long key, const char *name, unsigned long reserved,
    unsigned long type, const void *data, unsigned long bytes)
{
    (void)key; (void)reserved;
    ++regSets;
    if (regSetRc) return regSetRc;
    if (!strcmp(name, "LevelsPending")) {
        haveLevels = 1; levelsType = type; levelsSize = bytes;
        if (data && bytes >= 4) memcpy(&levelsData, data, 4);
    }
    if (!strcmp(name, "KmdfRegistrationMissing")) kmdfMissingFlag = 1;
    return 0;
}
long WK_CDECL WkW120RegDeleteValue(unsigned long key, const char *name)
{
    (void)key;
    if (!strcmp(name, "KmdfRegistrationMissing")) {
        if (!kmdfMissingFlag) return 2;
        if (regDeleteRc) return regDeleteRc;
        kmdfMissingFlag = 0;
        return 0;
    }
    ++regDeletes;
    if (regDeleteRc) return regDeleteRc;
    if (!strcmp(name, "LevelsPending")) haveLevels = 0;
    return 0;
}
long WK_CDECL WkW120RegFlushKey(unsigned long key) { (void)key; ++regFlushes; return regFlushRc; }

static const WKW120_NAME xpNames[] = {
    { "PsGetVersion", 100, WKW120_FLAG_SE_LATER, -1 },
    { "MmIsAddressValid", 101, WKW120_FLAG_SE_LATER, -1 },
    { "IoQueryDeviceDescription", 102, WKW120_FLAG_OPTION, -1 },
    { "HalGetBusDataByOffset", 103, WKW120_FLAG_OPTION, -1 },
    { "IoAcquireRemoveLockEx", 199, WKW120_FLAG_REMOVE_LOCK, -1 },
    { "MmAllocateMappingAddress", 111, WKW120_FLAG_OPTION | WKW120_FLAG_PLATFORM, -1 },
    { "MmFreeMappingAddress", 112, WKW120_FLAG_OPTION | WKW120_FLAG_PLATFORM, -1 },
    { "MmMapLockedPagesWithReservedMapping", 113, WKW120_FLAG_OPTION | WKW120_FLAG_PLATFORM, -1 },
    { "MmUnmapReservedMapping", 115, WKW120_FLAG_OPTION | WKW120_FLAG_PLATFORM, -1 }
};
static const WKW120_ENTRY xpEntries[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", xpNames, sizeof(xpNames) / sizeof(xpNames[0]) }
};

/* IFSMgr_Ring0_FileIO over one fake file (IFS.H: R0_OPENCREATFILE 0D500h,
 * R0_READFILE 0D600h, R0_CLOSEFILE 0D700h, R0_GETFILESIZE 0D800h). */
static const char *r0Path;
static unsigned char r0Bytes[KMDF_TEST_FILE_SIZE];
static unsigned long r0Size, r0ReadAnswer;
static int r0ReadAnswerSet;
static unsigned long r0Fail[4];
static unsigned r0Opens, r0Closes, r0Reads, r0Sizes, r0Calls;
static char r0Opened[600];
static int kmdfVerifyPeldr;
static unsigned kmdfPeldrCalls;
static void checkKmdfOpenFile(const char *file)
{
    if (!kmdfVerifyPeldr) return;
    ++kmdfPeldrCalls;
    CHECK(r0Opens == 1 && r0Reads == 1 && !r0Closes && !strcmp(r0Opened, file));
}

#define R0_HANDLE 0x77UL
long WK_CDECL WkW120Ring0FileIo(unsigned long function, unsigned long ebx, unsigned long ecx,
                                unsigned long edx, void *esi, unsigned long *result)
{
    unsigned slot = (unsigned)((function >> 8) - 0xD5);
    ++r0Calls;
    *result = 0xDEADUL;
    CHECK(slot < 4);
    if (slot >= 4) return 1;
    if (slot != 0) CHECK(ebx == R0_HANDLE);
    switch (slot) {
    case 0:
        CHECK(function == 0xD500UL && ebx == 0x2020UL && ecx == 0 && edx == 1);
        ++r0Opens;
        if (strlen((const char *)esi) < sizeof(r0Opened)) strcpy(r0Opened, (const char *)esi);
        if (r0Fail[0]) return (long)r0Fail[0];
        if (!r0Path || strcmp((const char *)esi, r0Path)) return 2;
        *result = R0_HANDLE;
        return 0;
    case 1:
        CHECK(function == 0xD600UL && edx == 0 && esi != NULL);
        ++r0Reads;
        if (r0Fail[1]) return (long)r0Fail[1];
        *result = r0ReadAnswerSet ? r0ReadAnswer : (ecx < r0Size ? ecx : r0Size);
        memcpy(esi, r0Bytes, *result <= ecx ? *result : ecx);
        return 0;
    case 2:
        CHECK(function == 0xD700UL);
        ++r0Closes;
        *result = 0;
        return (long)r0Fail[2];
    default:
        CHECK(function == 0xD800UL);
        ++r0Sizes;
        if (r0Fail[3]) return (long)r0Fail[3];
        *result = r0Size;
        return 0;
    }
}

/* IFSMgr_Get_Version after Get_DDB: 0 while IFSMgr does not answer. */
static unsigned long ifsVersion = 0x22;
static unsigned ifsCalls;
unsigned long WK_CDECL WkW120IfsMgrVersion(void)
{
    ++ifsCalls;
    return ifsVersion;
}

static void resetIfsMgr(void);
static void r0Reset(const char *path, unsigned long size)
{
    unsigned long i;
    ifsVersion = 0x22;
    ifsCalls = 0;
    resetIfsMgr();
    r0Path = path;
    r0Size = size;
    for (i = 0; i < sizeof(r0Bytes); ++i) r0Bytes[i] = (unsigned char)(i * 7 + 1);
    r0ReadAnswer = 0;
    r0ReadAnswerSet = 0;
    memset(r0Fail, 0, sizeof(r0Fail));
    r0Opens = r0Closes = r0Reads = r0Sizes = r0Calls = 0;
    r0Opened[0] = 0;
}
static const WKW120_NAME bootForms[] = { { "OptionalForm", 0, WKW120_FLAG_OPTION, -1 } };
static const WKW120_ENTRY bootEntries[] = { { "wkw120test.sys", WKW120_SUPPLEMENT, NULL, bootForms, 1 } };
static const WKW120_NAME snprintfName = { "_snprintf", 0, WKW120_FLAG_REPLACE, -1 };
static const WKW120_NAME dbgPrintName = { "DbgPrint", 0, WKW120_FLAG_REPLACE, -1 };
static const WKW120_ENTRY formatEntries[] = {
    { "ntoskrnl.exe", "FORMAT.SYS", NULL, &snprintfName, 1 },
    { "ntoskrnl.exe", "FORMAT.SYS", NULL, &dbgPrintName, 1 }
};
/* The list Device_Init runs: the WKW120.SYS row with the XP names by
 * default, the KMDF boot form while kmdfOnlyBindings runs, or the two
 * replacement rows while formatterAfterAliases runs. */
static const WKW120_ENTRY *testEntries = xpEntries;
static unsigned short testEntryCount = sizeof(xpEntries) / sizeof(xpEntries[0]);
#define WkW120Entries testEntries
#define WkW120EntryCount testEntryCount
const WKW120_NAME WkW120KmdfNames[1];
const unsigned short WkW120KmdfNameCount = 0;

#ifdef WK_AVS_TRACE_TEST
#include "../kernel/ks_avstream_trace.h"
#undef WkAvsTrace
#undef WkAvsTraceValue
#undef WkAvsTraceParts
static char traceBuf[2048];

static void WkAvsTrace(const char *message)
{
    if (strlen(traceBuf) + strlen(message) < sizeof(traceBuf))
        strcat(traceBuf, message);
}

static void WkAvsTraceParts(const char *a, const char *b, const char *c)
{
    WkAvsTrace(a);
    WkAvsTrace(b);
    WkAvsTrace(c);
}

static void WkAvsTraceValue(const char *message, unsigned long value)
{
    char hex[16];
    snprintf(hex, sizeof(hex), "%08lx\r\n", value & 0xffffffffUL);
    WkAvsTrace(message);
    WkAvsTrace(hex);
}
#endif

#define WkW120VxdDeviceInit WkW120VxdDeviceInitUnderTest
unsigned WK_CDECL WkW120PageAllocate(unsigned first, unsigned last, unsigned *linear)
{
    CHECK(first == 3 && last == 5);
    *linear = fixedLinear;
    return fixedHandle;
}

/* Keep the 6.00 adapter and the production paired writer in this model. */
#define WKW120_PLAT_TEST
#define WkCcSaveDisable modelPciDisable
#define WkCcRestore modelPciRestore
#define WkCcOutDword modelPciWrite
#define WkCcInByte modelPciByte
#define WkCcInWord modelPciWord
#define WkCcInDword modelPciDword

unsigned long WK_CDECL WkW120MaskInterrupts(void)
{
    CHECK(!interruptsMasked);
    interruptsMasked = 1;
    return 0x200;
}

void WK_CDECL WkW120RestoreInterrupts(unsigned long flags)
{
    CHECK(interruptsMasked && flags == 0x200);
    interruptsMasked = 0;
}

static unsigned long runDeviceInit(const WKW120_LOADER *loader,
    const WKW120_ENTRY *entries, unsigned short count)
{
    if (checkThreadDeviceInit && entries == testEntries)
        deviceInitHasPrepare = loader->PrepareThreadGroup != NULL;
    return WkW120VxdRun(loader, entries, count);
}

static unsigned retryCalls, powerBeforeRetry;
static int retryEnabled;

static void WK_CDECL startRefused(const WKW120_CM *cm, int enabled)
{
    CHECK(cm->Locate == WkW120CmLocate && cm->Parent == WkW120CmParent &&
          cm->Child == WkW120CmChild && cm->Sibling == WkW120CmSibling &&
          cm->ReadValue == WkW120CmReadValue && cm->Status == WkW120CmStatus &&
          cm->Setup == WkW120CmSetup && cm->Id == WkW120CmId);
    ++retryCalls;
    powerBeforeRetry = powerRegistrations;
    retryEnabled = enabled;
    WkW120KmdfStartRefused(cm, enabled);
}

#define WkW120KmdfStartRefused startRefused
#define WkW120VxdRun runDeviceInit
#define WK_KMDF_COLD_BUILDS { "OTHER", { { 0, { 0 }, { 0, 0 } }, { 0, { 0 }, { 0, 0 } } } },
/* qa/kmdf_route_alter.py compiles altered copies in its place. */
#ifdef WKW120_PLAT_SOURCE
#include WKW120_PLAT_SOURCE
#else
#include "../kernel/wkw120vxd_plat.c"
#endif
#undef WkW120VxdRun
#undef WkW120KmdfStartRefused
#undef WK_KMDF_COLD_BUILDS
#undef WkCcSaveDisable
#undef WkCcRestore
#undef WkCcOutDword
#undef WkCcInByte
#undef WkCcInWord
#undef WkCcInDword

#ifdef WK_AVS_TRACE_TEST
enum { IMAGE_OK, IMAGE_OPEN, IMAGE_SIZE, IMAGE_EMPTY, IMAGE_ALLOC,
       IMAGE_READ, IMAGE_SHORT, IMAGE_CLOSE };
static int imageFailure, imageCalls, imageAllocations, imageFrees;
static unsigned long imageOps[4];
static const char *imagePath;
static unsigned char imageData[4];

unsigned long WK_CDECL wkAvsInitState(void) { return avsInitState; }

unsigned long WK_CDECL wkAvsFileCall(WK_AVS_FILE_REGS *r)
{
    CHECK(imageCalls < 4);
    imageOps[imageCalls++] = r->Eax;
    if (r->Eax == 0xd500) {
        CHECK(r->Ebx == 0x20 && r->Ecx == 0 && r->Edx == 1);
        CHECK(imagePath && !strcmp(r->Esi, imagePath));
        if (imageFailure == IMAGE_OPEN) { r->Eax = 2; return 1; }
        r->Eax = 0xc0102030;
        return 0;
    }
    CHECK(r->Ebx == 0xc0102030);
    switch (r->Eax) {
    case 0xd800:
        if (imageFailure == IMAGE_SIZE) { r->Eax = 6; return 1; }
        r->Eax = imageFailure == IMAGE_EMPTY ? 0 : sizeof(imageData);
        return 0;
    case 0xd600:
        CHECK(r->Edx == 0 && r->Ecx == sizeof(imageData) && r->Esi == imageData);
        if (imageFailure == IMAGE_READ) { r->Eax = 5; return 1; }
        /* The bytes read in EAX; ECX left at the count asked. */
        r->Eax = sizeof(imageData) - (imageFailure == IMAGE_SHORT);
        memset(imageData, 0x5a, r->Eax);
        return 0;
    case 0xd700:
        if (imageFailure == IMAGE_CLOSE) { r->Eax = 6; return 1; }
        return 0;
    }
    CHECK(0);
    return 1;
}

static void *WK_CDECL imageAllocate(unsigned long bytes)
{
    CHECK(bytes == sizeof(imageData));
    ++imageAllocations;
    return imageFailure == IMAGE_ALLOC ? NULL : imageData;
}

static void WK_CDECL imageFree(void *data)
{
    CHECK(data == imageData);
    ++imageFrees;
}
#endif

static void checkRingLine(const char *line)
{
    char output[512], expected[512];
    unsigned long total, bytes = WkLogRead(0, output, sizeof(output) - 1, &total);

    output[bytes] = 0;
    snprintf(expected, sizeof(expected), "[00000123] %s", line);
    CHECK(bytes == total && !strcmp(output, expected));
}

static void fresh(const char *dir)
{
    configDir = dir;
    wkFolderReady = 0; wkFolderOk = 0;
    kitFolder = NULL;
    loads = loadExs = frees = adds = 0;
    bridgeEnabled = keepTable = haveEntry = 0;
    workingDetector = NULL;
    loaded[0] = logBuf[0] = wkLogWindowsDirectory[0] = 0;
#ifdef WK_AVS_TRACE_TEST
    traceBuf[0] = 0;
#endif
    loadAnswer = loadExAnswer = addAnswer = 0;
    WkLogClear();
}


enum DOS_CASE {
    DOS_OK, DOS_REUSE, DOS_SHORT, DOS_NO_AREA, DOS_OPEN, DOS_SIZE, DOS_EMPTY,
    DOS_LARGE, DOS_LIMIT, DOS_SEEK, DOS_POSITION, DOS_NO_BUFFER, DOS_READ,
    DOS_SECOND_READ, DOS_EOF, DOS_OVERREAD, DOS_CLOSE, DOS_FREE
};
static enum DOS_CASE dosCase;
static char dosOps[20];
static unsigned dosCalls, dosReads, dosCopied, dosFrees;
static unsigned char dosData[0x8003];

static void dosOp(char op)
{
    CHECK(dosCalls + 1 < sizeof(dosOps));
    if (dosCalls + 1 >= sizeof(dosOps)) return;
    dosOps[dosCalls++] = op;
    dosOps[dosCalls] = 0;
}

void WK_CDECL wkAvsGetXlat(WK_AVS_XLAT *state)
{
    dosOp('G');
    state->Available = dosCase == DOS_REUSE ? 0x9000 : 0;
    state->Capacity = 0x9000;
    state->Segment = 0x70;
    state->Vm = 0x12345678;
}

void WK_CDECL wkAvsSetXlat(const WK_AVS_XLAT *state)
{
    CHECK(state->Vm == 0x12345678);
    if (state->Available) {
        dosOp('S');
        CHECK(state->Available == 0x10000 && state->Capacity == 0x10000);
        CHECK(state->Segment == 0x1234);
    } else {
        dosOp('T');
        CHECK(state->Capacity == 0x9000 && state->Segment == 0x70);
    }
}

unsigned long WK_CDECL wkAvsAllocXlat(void)
{
    dosOp('A');
    return dosCase == DOS_NO_AREA ? 0 : 0x12340;
}

unsigned long WK_CDECL wkAvsFreeXlat(void)
{
    dosOp('F');
    return dosCase != DOS_FREE;
}

unsigned long WK_CDECL wkAvsDosInt(WK_AVS_DOS_REGS *r)
{
    unsigned long ax = r->Ax;
    CHECK(r->Dx == 0);
    CHECK(r->Bx == (ax == 0x3d20 ? 0 : 7));
    switch (ax) {
    case 0x3d20:
        dosOp('O');
        CHECK(r->Cx == 0 &&
              !strcmp(r->Buffer, "D:\\WIN98~1\\SYS.123\\SYSTEM32\\DRIVERS\\abcdefgh.sys"));
        r->Ax = 7;
        if (dosCase != DOS_OPEN) return 0;
        break;
    case 0x4202:
        dosOp('E');
        CHECK(r->Cx == 0 && !r->Buffer);
        r->Ax = dosCase == DOS_EMPTY || dosCase == DOS_LARGE || dosCase == DOS_LIMIT
            ? 0 : sizeof(dosData);
        r->Dx = dosCase == DOS_LARGE ? 0x101 : dosCase == DOS_LIMIT ? 0x100 : 0;
        if (dosCase != DOS_SIZE) return 0;
        break;
    case 0x4200:
        dosOp('B');
        CHECK(r->Cx == 0 && !r->Buffer);
        r->Ax = dosCase == DOS_POSITION;
        if (dosCase != DOS_SEEK) return 0;
        break;
    case 0x3f00:
        dosOp('R');
        ++dosReads;
        CHECK(r->Buffer == dosData + dosCopied);
        CHECK(r->Cx == (dosReads == 1 ? 0x8000 : sizeof(dosData) - dosCopied));
        if (dosCase == DOS_READ || (dosCase == DOS_SECOND_READ && dosReads == 2)) break;
        r->Ax = r->Cx;
        if (dosCase == DOS_EOF) r->Ax = 0;
        if (dosCase == DOS_OVERREAD) r->Ax++;
        if (dosCase == DOS_SHORT && dosReads == 1) r->Ax = 0x7000;
        if (r->Ax <= r->Cx) {
            memset(dosData + dosCopied, dosReads, r->Ax);
            dosCopied += r->Ax;
        }
        return 0;
    case 0x3e00:
        dosOp('C');
        CHECK(r->Cx == 0 && !r->Buffer);
        if (dosCase != DOS_CLOSE) return 0;
        break;
    default:
        CHECK(0);
    }
    r->Ax = 5;
    return 1;
}

static void *WK_CDECL dosAllocate(unsigned long bytes)
{
    dosOp('M');
    CHECK(dosCase != DOS_LARGE);
    CHECK(bytes == (dosCase == DOS_LIMIT ? 0x1000000UL : sizeof(dosData)));
    return dosCase == DOS_NO_BUFFER || dosCase == DOS_LARGE || dosCase == DOS_LIMIT
        ? NULL : dosData;
}

static void WK_CDECL dosFree(void *data)
{
    CHECK(data == dosData);
    ++dosFrees;
}

static void dosImageCases(void)
{
    static const struct { const char *Ops; int Frees; } cases[] = {
        { "GASOEBMRRCTF", 0 }, { "GOEBMRRC", 0 }, { "GASOEBMRRCTF", 0 },
        { "GA", 0 }, { "GASOTF", 0 }, { "GASOECTF", 0 }, { "GASOECTF", 0 },
        { "GASOECTF", 0 }, { "GASOEBMCTF", 0 },
        { "GASOEBCTF", 0 }, { "GASOEBCTF", 0 },
        { "GASOEBMCTF", 0 }, { "GASOEBMRCTF", 1 }, { "GASOEBMRRCTF", 1 },
        { "GASOEBMRCTF", 1 }, { "GASOEBMRCTF", 1 }, { "GASOEBMRRCTF", 1 },
        { "GASOEBMRRCTF", 1 }
    };
    static const char *const names[] = {
        "", "abcdefghi.sys", "a.sysx", "a.", "a.b.c", "..", "a b.sys",
        "sub\\b.sys", "CON.sys", "LPT1", "a*"
    };
    static const char *const directories[] = {
        "WINDOWS", "C:\\LONGFOLDER", "C:\\A.1234", "C:\\DIR\\\\DIR", "C:\\.."
    };
    const WK_AVS_IMAGE_PROBE *dos = ((const WK_AVS_9X_API *)wkAvsApi(WK_AVS_9X_ABI))->PrivateKs("WkAvsImageDos");
    unsigned long bytes;
    unsigned i;
    void *data;
    puts("DOS image reader sequence, short paths and failure cleanup");
    CHECK(dos && dos->InitState() == 0x20000000);
    if (!dos) return;

    fresh("D:\\WIN98~1\\SYS.123\\");
    wkSystemFolder();
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        bytes = 1;
        CHECK(!dos->Read(names[i], dosAllocate, dosFree, &bytes) && !bytes && !dosCalls);
    }
    for (i = 0; i < sizeof(directories) / sizeof(directories[0]); ++i) {
        fresh(directories[i]);
        wkSystemFolder();
        bytes = 1;
        CHECK(!dos->Read("abcdefgh.sys", dosAllocate, dosFree, &bytes) && !bytes && !dosCalls);
    }

    fresh("D:\\WIN98~1\\SYS.123");
    wkSystemFolder();
    for (dosCase = DOS_OK; dosCase <= DOS_FREE; ++dosCase) {
        dosCalls = dosReads = dosCopied = dosFrees = 0;
        bytes = 1;
        data = dos->Read("abcdefgh.sys", dosAllocate, dosFree, &bytes);
        CHECK(!strcmp(dosOps, cases[dosCase].Ops));
        CHECK(dosFrees == (unsigned)cases[dosCase].Frees);
        if (dosCase <= DOS_SHORT) {
            CHECK(data == dosData && bytes == sizeof(dosData) && dosCopied == bytes);
            CHECK(dosData[0] == 1 && dosData[bytes - 1] == 2);
        } else {
            CHECK(!data && !bytes);
        }
    }
}


static void regReset(void)
{
    regOpenRc = regQueryRc = regSetRc = regDeleteRc = regFlushRc = markQueryRc = 0;
    regOpens = regCloses = regQueries = regSets = regDeletes = regFlushes = 0;
    haveApproximate = haveLevels = 0;
    approximateType = approximateData = approximateSize = 0;
    levelsType = levelsData = levelsSize = 0;
    logBuf[0] = 0;
    wkMarkDelete = 0;
}

/* The option is 1 when the setting is DWORD 1 with no mark, which is then
 * written and flushed; 0 when it is absent, the wrong type, the wrong size
 * or 0 (0042, sections 4.1 and 4.5). */
static void optionTests(void)
{
    hookAnswer = 1;
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 1);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && levelsType == 4 && levelsSize == 4 && levelsData == 1);
    CHECK(wkMarkDelete == 1);

    regReset();
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* absent */

    regReset();
    haveApproximate = 1; approximateType = 3; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* wrong type */

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 8; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* wrong size */

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 0;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* off */

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 2;
    CHECK(wkReadOption(0) == 2 && regSets == 1);

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 3;
    CHECK(wkReadOption(0) == 0 && regSets == 0);
    CHECK(strstr(logBuf, "WdmApproximate not understood") != NULL);

    /* The image free hook is taken with the option: refused, the option is
     * off for the start (no name served with its image unheld); taken once. */
    CHECK(wkFreeHooked && hookCalls == 1 && wkLoadHooked && loadHooks == 1);
    wkFreeHooked = wkImageLive = wkNtkernFreeKnown = 0; hookCalls = 0; hookAnswer = 0;
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && hookCalls == 1 && !wkFreeHooked &&
          strstr(logBuf, "_PELDR_FreeModule hook refused") != NULL);
    regReset();
    CHECK(wkReadOption(0) == 0 && hookCalls == 1);      /* absent: no hook asked */
    hookCalls = 0; hookAnswer = 1;
    wkEntryHooked = 0;
    askedHookAnswer = 0;
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && !wkImageLive &&
          strstr(logBuf, "_PELDR_GetEntryPoint hook refused"));
    askedHookAnswer = 1;
    wkLoadHooked = 0;
    loadHooks = 0;
    loadHookAnswer = 0;
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && loadHooks == 1 && !wkLoadHooked && !wkImageLive &&
          strstr(logBuf, "_PELDR_LoadModule2 hook refused"));
    loadHookAnswer = 1;
}

/* The mark found ignores the option for the start (logged) and is deleted
 * at Kernel32_Initialized, which also flushes (0042, section 4.5). */
static void markFoundTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    haveLevels = 1; levelsType = 4; levelsSize = 4; levelsData = 1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 0 && regFlushes == 0 && haveLevels);
    CHECK(wkMarkDelete == 1);
    CHECK(strstr(logBuf, "LevelsPending found") != NULL);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 1 && !haveLevels);
    CHECK(wkMarkDelete == 0);
}

/* The mark written and flushed gives 1; Kernel32_Initialized then deletes
 * it and flushes again (0042, section 4.5). */
static void markWrittenTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 1);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && wkMarkDelete == 1);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 2 && !haveLevels && wkMarkDelete == 0);
    CHECK(!strcmp(logBuf, "WKW120: KMDF off: Microsoft's KMDF pair is not used on this system; "
                          "run Setup to install the kit's own KMDF\r\n"));
}

/* The warning is kept beside the route's own line: a missing route or key
 * is off, as Route = microsoft is (record 0180, section 3.2). */
static const char kmdfMicrosoftOff[] = "WKW120: KMDF off: Microsoft's KMDF pair is not used on this system; "
    "run Setup to install the kit's own KMDF\r\n";
static void kmdfRegistrationMissingTests(void)
{
    const char *savedVersion = versionValue;
    unsigned long savedVmm = vmmVersion;

    regReset();
    kmdfRoute = 0; kmdfBuild = 0; kmdfMissingFlag = 0;
    kmdfSetupRecord = "installed";
    kitFolder = "C:\\Kit";
    kmdfKeyMissing = 1;
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "KMDF registration missing") != NULL);
    CHECK(strstr(logBuf, "re-run Setup") != NULL);
    CHECK(kmdfMissingFlag == 1 && regSets == 1 && regFlushes == 1);

    regReset();
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, "KMDF registration missing") != NULL);
    CHECK(kmdfMissingFlag == 1 && regSets == 0 && regFlushes == 0);

    regReset();
    kmdfKeyMissing = 0;
    kmdfMissingFlag = 0;
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "KMDF registration missing") != NULL && kmdfMissingFlag == 1);

    /* Route = microsoft is not a missing route: off with its line, and the
     * diagnostic cleared. */
    regReset();
    kmdfRoute = "microsoft";
    kmdfBuild = "Build1";
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "registration missing") == NULL && kmdfMissingFlag == 0);
    kmdfRoute = 0; kmdfBuild = 0;

    /* An incomplete own registration is distinct from a missing route. */
    regReset();
    kmdfRoute = "own";
    versionValue = "4.10.2222";
    vmmVersion = 0x040a;
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, "the own route has no valid ActiveBuild") != NULL);
    CHECK(strstr(logBuf, "registration missing") == NULL && kmdfMissingFlag == 0);
    versionValue = savedVersion;
    vmmVersion = savedVmm;

    regReset();
    kmdfRoute = 0; kmdfSetupRecord = "pending";
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "registration missing") == NULL && kmdfMissingFlag == 0);

    regReset();
    kmdfSetupRecord = 0;
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "registration missing") == NULL && kmdfMissingFlag == 0);
    kitFolder = 0;
    regReset();
}

/* The compiled row (OTHER here) serves 98 First Edition as it serves SE and
 * Me: FE takes the boot gate, and a 4.10 build that is neither keeps the
 * ordinary path, where OTHER has no registry metadata. */
static void kmdfColdEditionTests(void)
{
    static const struct {
        const char *Version;
        unsigned long Vmm;
        int Cold;
    } cases[] = {
        { "4.10.1998", 0x040a, 1 }, { "4.10.2222", 0x040a, 1 }, { "4.90.3000", 0x045a, 1 },
        { "4.10.1999", 0x040a, 0 }, { "4.10.2183", 0x040a, 0 }, { "4.10.1998", 0x0400, 0 },
        { NULL, 0x040a, 0 },
    };
    const char *savedVersion = versionValue, *savedNative = nativeVersion;
    unsigned long savedVmm = vmmVersion;
    unsigned i;

    nativeVersion = NULL;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        regReset();
        kitFolder = "C:\\Kit";
        kmdfRoute = "own";
        kmdfBuild = "OTHER";
        versionValue = cases[i].Version;
        vmmVersion = cases[i].Vmm;
        CHECK(wkKmdfInstalled(1) == cases[i].Cold);
        CHECK((strstr(logBuf, "KMDF cold Device_Init captured build") != NULL) == cases[i].Cold);
        CHECK((strstr(logBuf, "invalid active build metadata") != NULL) == !cases[i].Cold);
    }
    versionValue = savedVersion;
    nativeVersion = savedNative;
    vmmVersion = savedVmm;
    kmdfRoute = kmdfBuild = NULL;
    kitFolder = 0;
    regReset();
    puts("PASS: the compiled own KMDF row serves 98 FE, SE and Me and no other 4.10 build");
}

/* A write or a flush that fails ignores the option for that start (0042,
 * section 4.5); the mark written is still deleted at Kernel32_Initialized. */
static void markFailureTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    regSetRc = -1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 1 && regFlushes == 0 && wkMarkDelete == 0);

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    regFlushRc = -1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && wkMarkDelete == 1);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 2 && !haveLevels);

    /* A mark that cannot be read (ERROR_REGISTRY_IO_FAILED) is not written
     * over: the option is off for the start, nothing to delete. */
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    markQueryRc = 1016;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 0 && regFlushes == 0 && wkMarkDelete == 0);
}

static void probeScopedImports(const WK_AVS_9X_API *api, unsigned long *leases)
{
    static const struct {
        const char *Module;
        const char *Upper;
        const char *Mixed;
        const char *Name;
        void *Native;
        void *Adopted;
        unsigned long Handle;
    } entries[] = {
        { "ntoskrnl.exe", "NTOSKRNL.EXE", "NtOsKrNl.ExE", "KeDelayExecutionThread",
          &nativeDelay, &adoptedDelay, TEST_NTKERN },
        { "hal.dll", "HAL.DLL", "Hal.DlL", "KeAcquireSpinLockRaiseToSynch",
          &nativeSpin, &adoptedSpin, TEST_HAL }
    };
    unsigned long supplement = wkAvsSupplement;
    void *address;
    unsigned i;
    CHECK(supplement == TEST_SUPPLEMENT);
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        unsigned long native = WkW120PeldrGetModuleHandle(entries[i].Module);
        unsigned long wrong = WkW120PeldrGetModuleHandle(entries[1 - i].Module);
        CHECK(native == entries[i].Handle && native != wrong);
        CHECK(WkW120PeldrGetProcAddress(native, entries[i].Name, 0) == entries[i].Native);
        CHECK(!WkW120PeldrGetProcAddress(wrong, entries[i].Name, 0));
        CHECK(api->Resolve(entries[i].Upper, entries[i].Name, leases, &address) == 1 &&
            address == entries[i].Adopted);
        CHECK(api->Resolve(entries[i].Module, entries[i].Name, leases, &address) == 1 &&
            address == entries[i].Adopted);
        CHECK(api->Resolve(entries[i].Mixed, entries[i].Name, leases, &address) == 1 &&
            address == entries[i].Adopted);
        CHECK(api->Resolve(entries[1 - i].Module, entries[i].Name, leases, &address) == -1 &&
            !address);
        wkAvsSupplement = 0;
        CHECK(api->Resolve(entries[i].Module, entries[i].Name, leases, &address) == -1 &&
            !address);
        CHECK(WkW120PeldrGetProcAddress(native, entries[i].Name, 0) == entries[i].Native);
        wkAvsSupplement = supplement;
    }
}

static void testAvsWindowsDirectory(void)
{
    const void *(WK_CDECL *getApi)(unsigned) =
        wkAvsExport(NULL, 0, "WkAvs9xApi");
    const WK_AVS_9X_API *api;
    const char *directory;
    static char longDirectory[226];

    CHECK(getApi != NULL);
    if (!getApi) return;
    /* Versions 1 and 2 (96 leases) are not answered. */
    CHECK(!getApi(WK_AVS_9X_ABI_V1) && !getApi(WK_AVS_9X_ABI_V2));
    api = getApi(WK_AVS_9X_ABI);
    CHECK(api && api->WindowsDirectory);
    if (!api || !api->WindowsDirectory) return;

    fresh("C:\\WIN98\\");
    CHECK(api->WindowsDirectory() == NULL);
    CHECK(wkSystemFolder() != NULL);
    directory = api->WindowsDirectory();
    CHECK(directory && !strcmp(directory, "C:\\WIN98\\"));

    memcpy(longDirectory, "C:\\", 3);
    memset(longDirectory + 3, 'x', sizeof(longDirectory) - 4);
    longDirectory[225] = 0;
    fresh(longDirectory);
    CHECK(wkSystemFolder() == NULL);
    CHECK(api->WindowsDirectory() == NULL);

    longDirectory[224] = 0;
    fresh(longDirectory);
    CHECK(wkSystemFolder() != NULL);
    directory = api->WindowsDirectory();
    CHECK(directory && !strcmp(directory, longDirectory));
}

/* Record 0109, section 6: bridge version 4 answers whether the system is
 * the 98 first edition and reads a driver image by IFSMgr ring-0 file I/O,
 * every handle it opens closed again. */
static void testAvsReadDriverImage(void)
{
    const void *(WK_CDECL *getApi)(unsigned) = wkAvsExport(NULL, 0, "WkAvs9xApi");
    const WK_AVS_9X_API *api;
    unsigned char buffer[0x300];
    unsigned long size;
    static const char *const invalid[] = {
        "", "a\\b.sys", "a/b.sys", "C:b.sys", ".", "..", ".sys", "a..sys"
    };
    static char longName[WK_AVS_9X_IMAGE_NAME_MAX + 2];
    static char longPath[WK_AVS_9X_IMAGE_NAME_MAX + 40];
    static const char *const versions[] = { "4.10.1998", "4.10.2222", "4.90.3000", "4.00.950", "4.10.1999" };
    static const int firstAnswers[] = { 1, 0, -1, -1, -1 };
    static const unsigned long vmms[] = { 0x040a, 0x045a, 0x0400 };
    unsigned i, j;
    unsigned long savedVmm = vmmVersion;
    const char *savedVersion, *savedNative;

    puts("avs_bridge_version_4");
    CHECK(getApi != NULL);
    if (!getApi) return;
    api = getApi(WK_AVS_9X_ABI);
    CHECK(api && !getApi(WK_AVS_9X_ABI_V1) && !getApi(WK_AVS_9X_ABI_V2) &&
          !getApi(WK_AVS_9X_ABI_V3) && !getApi(WK_AVS_9X_ABI + 1));
    if (!api) return;
    CHECK(api->FirstEdition && api->ReadDriverImage);
    if (!api->FirstEdition || !api->ReadDriverImage) return;

    puts("avs_first_edition_by_version");
    savedVersion = versionValue;
    savedNative = nativeVersion;
    /* Under VMM 4.10 (FE and SE): FE 1, SE 0, any other value -1 (Me's
     * 4.90.3000 included: it contradicts the running VMM). */
    vmmVersion = 0x040a;
    for (i = 0; i < sizeof(versions) / sizeof(*versions); ++i) {
        regReset();
        versionValue = versions[i];
        CHECK(api->FirstEdition() == firstAnswers[i]);
        CHECK(regOpens == regCloses && regOpens == 1);
    }
    /* No answer the VxD can read under VMM 4.10: the build may be FE, so
     * the answer is -1 (the stub then reads through the VxD); under Me's
     * VMM 4.90 and 95's 4.00 it is 0 whatever the registry says, and the
     * registry is not read. */
    for (j = 0; j < sizeof(vmms) / sizeof(*vmms); ++j) {
        int unknown = vmms[j] == 0x040a ? -1 : 0;
        int fe = vmms[j] == 0x040a;
        vmmVersion = vmms[j];
        regReset();
        versionValue = "4.10.1998";
        regOpenRc = 2;              /* the key cannot be opened */
        CHECK(api->FirstEdition() == unknown);
        regReset();
        regQueryRc = 5;             /* the value cannot be read */
        CHECK(api->FirstEdition() == unknown && regCloses == fe);
        regReset();
        versionValue = NULL;
        nativeVersion = NULL;
        CHECK(api->FirstEdition() == unknown);
        versionValue = "4.10.1999"; /* another build */
        CHECK(api->FirstEdition() == unknown);
        versionValue = "4.10.1998"; /* FE only under its own VMM */
        CHECK(api->FirstEdition() == fe);
        versionValue = "4.90.3000"; /* Me's value under 4.10 is not trusted */
        CHECK(api->FirstEdition() == unknown);
        versionValue = "4.10.2222";
        CHECK(api->FirstEdition() == 0);
        versionValue = savedVersion;
        nativeVersion = savedNative;
    }
    vmmVersion = savedVmm;
    regReset();

    puts("avs_read_driver_image");
    fresh("C:\\WIN98\\");
    r0Reset("C:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys", 0x2c0);
    size = 1;
    /* The folder is not known yet: refused before any file call. */
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == WK_AVS_9X_READ_REFUSED);
    CHECK(r0Calls == 0);
    CHECK(wkSystemFolder() != NULL);

    size = 0;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 0);
    CHECK(size == 0x2c0 && r0Opens == 1 && r0Sizes == 1 && r0Reads == 0 && r0Closes == 1);
    CHECK(!strcmp(r0Opened, "C:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys"));

    r0Reset(r0Path, 0x2c0);
    memset(buffer, 0, sizeof(buffer));
    size = 0;
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2c0, &size) == 0);
    CHECK(size == 0x2c0 && !memcmp(buffer, r0Bytes, 0x2c0) && buffer[0x2c0] == 0);
    CHECK(r0Opens == 1 && r0Sizes == 1 && r0Reads == 1 && r0Closes == 1);

    /* The file changed size since the first call: nothing read. */
    r0Reset(r0Path, 0x2c0);
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2bf, &size) == WK_AVS_9X_READ_CHANGED);
    CHECK(r0Opens == 1 && r0Reads == 0 && r0Closes == 1);

    /* A short read. */
    r0Reset(r0Path, 0x2c0);
    r0ReadAnswerSet = 1;
    r0ReadAnswer = 0x100;
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2c0, &size) == WK_AVS_9X_READ_CHANGED);
    CHECK(r0Reads == 1 && r0Closes == 1);

    /* IFSMgr's errors are the answer; an opened handle is always closed. */
    r0Reset(r0Path, 0x2c0);
    r0Fail[0] = 3;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 3);
    CHECK(r0Opens == 1 && r0Sizes == 0 && r0Closes == 0);
    r0Reset("C:\\WIN98\\SYSTEM32\\DRIVERS\\other.sys", 0x2c0);
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 2);
    CHECK(r0Opens == 1 && r0Closes == 0);
    r0Reset("C:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys", 0x2c0);
    r0Fail[3] = 5;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 5);
    CHECK(r0Opens == 1 && r0Sizes == 1 && r0Closes == 1);
    r0Reset(r0Path, 0x2c0);
    r0Fail[1] = 30;
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2c0, &size) == 30);
    CHECK(r0Reads == 1 && r0Closes == 1);
    /* A failed close is the answer when nothing failed before it; an
     * earlier size or read error stands. */
    r0Reset(r0Path, 0x2c0);
    r0Fail[2] = 6;
    size = 1;
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2c0, &size) == 6 && r0Closes == 1 && size == 1);
    r0Reset(r0Path, 0x2c0);
    r0Fail[2] = 6;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 6 && r0Closes == 1 && size == 1);
    r0Reset(r0Path, 0x2c0);
    r0Fail[1] = 30;
    r0Fail[2] = 6;
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0x2c0, &size) == 30 && r0Closes == 1);
    r0Reset(r0Path, 0x2c0);
    r0Fail[3] = 5;
    r0Fail[2] = 6;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 5 && r0Closes == 1);

    /* Before IFSMgr answers (an early boot load), the read is refused with
     * no file call; once it answers, the same read succeeds. */
    r0Reset(r0Path, 0x2c0);
    ifsVersion = 0;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == WK_AVS_9X_READ_NOT_READY);
    CHECK(r0Calls == 0 && ifsCalls == 1);
    ifsVersion = 0x22;
    size = 0;
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 0 && size == 0x2c0 && r0Closes == 1);

    /* IFSMgr answers its version but its Device_Init has not run, or its
     * service table cannot serve the file call: refused with no file call. */
    {
        static const char *const cases[] = {
            "Device_Init pending", "no DDB", "no Ring0_FileIO slot", "short table",
            "table outside the system arena", "DDB outside the system arena"
        };
        unsigned c;
        for (c = 0; c < sizeof(cases) / sizeof(*cases); ++c) {
            unsigned *ddb = (unsigned *)IFS_DDB_ADDRESS;
            r0Reset(r0Path, 0x2c0);
            switch (c) {
            case 0: *(unsigned short *)((unsigned char *)ddb + 10) = 1; break;
            case 1: ifsDdbAddress = 0; break;
            case 2: ((unsigned *)IFS_TABLE_ADDRESS)[0x32] = 0; break;
            case 3: ddb[52 / 4] = 0x32; break;
            case 4: ddb[48 / 4] = 0x90000000u; break;
            default: ifsDdbAddress = 0x90000000u; break;
            }
            CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == WK_AVS_9X_READ_NOT_READY);
            CHECK(r0Calls == 0 && ifsDdbLookups == 1 && ifsCalls == 0);
            if (r0Calls || ifsDdbLookups != 1 || ifsCalls) puts(cases[c]);
        }
        /* Ready again: the same read is served. */
        r0Reset(r0Path, 0x2c0);
        CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 0 && r0Opens == 1 && ifsCalls == 1);
    }

    /* Names that are not a plain filename, and a missing size pointer. */
    for (i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        r0Reset(r0Path, 0x2c0);
        CHECK(api->ReadDriverImage(invalid[i], NULL, 0, &size) == WK_AVS_9X_READ_REFUSED);
        CHECK(r0Calls == 0);
    }
    r0Reset(r0Path, 0x2c0);
    CHECK(api->ReadDriverImage(NULL, NULL, 0, &size) == WK_AVS_9X_READ_REFUSED);
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, NULL) == WK_AVS_9X_READ_REFUSED);
    CHECK(api->ReadDriverImage("adopted.sys", buffer, 0, &size) == WK_AVS_9X_READ_REFUSED);
    CHECK(r0Calls == 0);
    memset(longName, 'x', WK_AVS_9X_IMAGE_NAME_MAX + 1);
    longName[WK_AVS_9X_IMAGE_NAME_MAX + 1] = 0;
    CHECK(api->ReadDriverImage(longName, NULL, 0, &size) == WK_AVS_9X_READ_REFUSED && r0Calls == 0);
    longName[WK_AVS_9X_IMAGE_NAME_MAX] = 0;
    strcpy(longPath, "C:\\WIN98\\SYSTEM32\\DRIVERS\\");
    strcat(longPath, longName);
    r0Reset(longPath, 0x10);
    CHECK(api->ReadDriverImage(longName, NULL, 0, &size) == 0 && size == 0x10 && r0Closes == 1);

    /* A folder without the trailing separator gets one. */
    fresh("D:\\WINDOWS");
    CHECK(wkSystemFolder() != NULL);
    r0Reset("D:\\WINDOWS\\SYSTEM32\\DRIVERS\\adopted.sys", 0x20);
    CHECK(api->ReadDriverImage("adopted.sys", NULL, 0, &size) == 0 && size == 0x20);
    /* The longest folder still builds its path. */
    {
        static char longDirectory[WK_AVS_9X_CONFIG_DIRECTORY_MAX + 1];
        static char path[WK_AVS_9X_CONFIG_DIRECTORY_MAX + WK_AVS_9X_IMAGE_NAME_MAX + 40];
        memcpy(longDirectory, "C:\\", 3);
        memset(longDirectory + 3, 'y', WK_AVS_9X_CONFIG_DIRECTORY_MAX - 3);
        longDirectory[WK_AVS_9X_CONFIG_DIRECTORY_MAX] = 0;
        fresh(longDirectory);
        CHECK(wkSystemFolder() != NULL);
        strcpy(path, longDirectory);
        strcat(path, "\\SYSTEM32\\DRIVERS\\");
        strcat(path, longName);
        r0Reset(path, 0x10);
        CHECK(api->ReadDriverImage(longName, NULL, 0, &size) == 0 && r0Opens == 1);
    }
    fresh("C:\\WINDOWS");
}

#include "avstream_rebind_names.h"

static void probeCases(void)
{
    unsigned long leases[WK_AVS_9X_LEASES] = {0};
    void *address = NULL;
    const WK_AVS_9X_API *api;
    int bridgeLoads = 1, bridgeRecheckFrees = 0;

#ifdef WK_AVS_TRACE_TEST
    /* The qualification trace rechecks the gate and releases it if found. */
    ++bridgeLoads;
    ++bridgeRecheckFrees;
#endif

    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    wkInstallAvsProbe(); /* The bridge name already has a provider. */
    CHECK(loads == bridgeLoads && adds == 0 && frees == 2 + bridgeRecheckFrees);
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = -2;      /* Indeterminate detection also keeps it out. */
    wkInstallAvsProbe();
    CHECK(loads == bridgeLoads && adds == 0 && frees == 1);
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = -9;
    addAnswer = -1;
    wkInstallAvsProbe();
    CHECK(loads == bridgeLoads && adds == 1 && frees == 1 && strstr(logBuf, "table of wkavs9x.sys"));
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = WKW120_PELDR_UNDEFINEDDLL;
    keepTable = 1;
    wkInstallAvsProbe();
    CHECK(loads == bridgeLoads && adds == 1 && !frees);
    /* Version 4 joins the user lock and the image read. Versions 1 and 2
     * belonged to stubs with 96 leases, which the resolver could overrun,
     * and 3 (the user lock alone) never shipped: none is answered. */
    CHECK(!wkAvsApi(0) && !wkAvsApi(WK_AVS_9X_ABI_V1) && !wkAvsApi(WK_AVS_9X_ABI_V2) &&
          !wkAvsApi(WK_AVS_9X_ABI_V3) && !wkAvsApi(WK_AVS_9X_ABI + 1));
    api = wkAvsApi(WK_AVS_9X_ABI);
    CHECK(api && api->LockUser && api->UnlockUser && api->WindowsDirectory &&
          api->FirstEdition && api->ReadDriverImage);
    if (!api) return;
    CHECK(api->PrivateKs("KsGetParent") == (void *)0xC0001780UL);
    probeScopedImports(api, leases);

    loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
    CHECK(api->Resolve("ks.sys", "KsGetParent", leases, &address) == 0 && !address);
    loadExAnswer = WKW120_PELDR_UNABLETOOPEN;
    CHECK(api->Resolve("ks.sys", "KsGetParent", leases, &address) == -1 && !address);
#ifdef WK_AVS_TRACE_TEST
    CHECK(strstr(traceBuf, "WKW120: AVStream detector rc=0xfffffffd\r\n") != NULL);
#endif
    loadExAnswer = -2;
    CHECK(api->Resolve("ks.sys", "KsGetParent", leases, &address) == -1 && !address);
    CHECK(api->Resolve("ks.sys", "KsUnknown", leases, &address) == -1 && !address);
    loadExAnswer = 0;
    CHECK(api->Resolve("ks.sys", "KsGenerateEvent", leases, &address) == -1 && !address); /* no entry */
    haveEntry = 1;
    CHECK(api->Resolve("KS.SYS", "KsGenerateEvent", leases, &address) == 1 &&
          address == (void *)0xC0001120UL);
    CHECK(loadExs == 5 && loadFlags == WKW120_PELDR_KEEP_INIT);
    api->Release(leases);
    CHECK(frees == 1);
    api->Release(leases);
    CHECK(frees == 1);
    {
        unsigned i;
        char path[280];
        for (i = 0; i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]); ++i)
            if (!strcmp(wkAvsNames[i].Name, "USBD_ParseDescriptors")) break;
        CHECK(i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]) && wkAvsNames[i].Alias);
        CHECK(wkDetectorPath(path, wkAvsNames[i].Alias));
        loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
        CHECK(api->Resolve("usbd.sys", "USBD_ParseDescriptors", leases, &address) == 0 && !address);
        CHECK(loadExs == 7 && !strcmp(loaded, path) && !leases[i]);

        workingDetector = path;
        loadExAnswer = WKW120_PELDR_UNDEFINEDDLL;
        address = &decoratedRoutine;
        CHECK(api->Resolve("usbd.sys", "USBD_ParseDescriptors", leases, &address) == 0 && !address);
        CHECK(loadExs == 8 && strcmp(loaded, path) && !leases[i]);
#ifdef WK_AVS_TRACE_TEST
        CHECK(strstr(traceBuf, "WKW120: AVStream detector rc=0xfffffff4\r\n") != NULL);
#endif

        loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
        CHECK(api->Resolve("usbd.sys", "USBD_ParseDescriptors", leases, &address) == 1);
        CHECK(address == (void *)0xC0001120UL && !strcmp(loaded, path) && leases[i] == 1);
        CHECK(loadExs == 10);
        api->Release(leases);
        CHECK(frees == 2);
        workingDetector = NULL;
    }
    {
        unsigned i;
        for (i = 0; i < AVS_REBIND_COUNT; ++i) {
            const char *name = avsRebindNames[i];
            int before = loadExs;
            loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
            CHECK(api->Resolve("ks.sys", name, leases, &address) == 0 && !address);
            CHECK(loadExs == before + 1);
            loadExAnswer = WKW120_PELDR_UNDEFINEDDLL;
            address = &decoratedRoutine;
            CHECK(api->Resolve("ks.sys", name, leases, &address) == 0 && !address);
            CHECK(loadExs == before + 2);
            loadExAnswer = 0;
            CHECK(api->Resolve("KS.SYS", name, leases, &address) == 1);
            CHECK(address == (void *)0xC0001120UL && loadExs == before + 3);
            CHECK(api->Resolve("ks.sys", name, leases, &address) == 1);
            CHECK(loadExs == before + 3);
        }
        api->Release(leases);
        CHECK(frees == 2 + AVS_REBIND_COUNT);
        api->Release(leases);
        CHECK(frees == 2 + AVS_REBIND_COUNT);
        puts("wkw120plat_test: all 31 additional KS detectors resolve, miss or refuse");
    }
}

/* The bridge hands the supplement its table before the supplement's
 * initialization, and a supplement without the entry is not loaded. */
static void apiHandoffCases(void)
{
    unsigned long module = 0;
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    apiSet = NULL; apiSets = 0; seq = setApiSeq = initializeSeq = 0;
    CHECK(wkAvsLoad(NULL, "wkavs9x.sys", &module) == 0 && module);
    CHECK(apiSets == 1 && apiSet == wkAvsApi(WK_AVS_9X_ABI) && setApiSeq == 1 && initializeSeq == 2);
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    noSetApi = 1;
    apiSets = 0; seq = initializeSeq = 0;
    module = 0;
    CHECK(wkAvsLoad(NULL, "wkavs9x.sys", &module) == -1L && !module && !apiSets && !initializeSeq && frees == 1);
    noSetApi = 0;
    puts("wkw120plat_test: the bridge table reaches the supplement before its initialization");
}

/* The user mapper: arena bounds, the lock with PAGEMAPGLOBAL (PAGEMARKDIRTY
 * for a range written), every original page present and user (and writable),
 * the alias with the byte offset, the unlock of the alias's pages. */
static void userMapperCases(void)
{
    const WK_AVS_9X_API *api = wkAvsApi(WK_AVS_9X_ABI);
    unsigned i;
    void *alias;
    for (i = 0; i < 16; ++i) pte[i] = 0x7;
    locks = unlocks = lockFails = 0;
    CHECK(!api->LockUser((void *)0x3FF000UL, 0x1000, 0) && !locks);        /* below the arenas */
    CHECK(!api->LockUser((void *)0xBFFFF000UL, 0x1001, 0) && !locks);      /* into the system arena */
    CHECK(!api->LockUser((void *)0x400000UL, 0, 0) && !locks);             /* empty */
    CHECK(!api->LockUser((void *)0xFFFFF000UL, 0x2000, 0) && !locks);      /* wraps */
    alias = api->LockUser((void *)0x400FF0UL, 0x20, 1);                    /* two pages, written */
    CHECK(alias == (void *)0xC1230FF0UL && locks == 1 && lockPage == 0x400 && lockCount == 2);
    CHECK(lockFlags == 0xC0000000UL && !unlocks);
    api->UnlockUser(alias, 0x20);
    CHECK(unlocks == 1 && unlockPage == 0xC1230 && unlockCount == 2 && unlockFlags == 0x40000000UL);
    alias = api->LockUser((void *)0x401000UL, 0x1000, 0);
    CHECK(alias == (void *)0xC1230000UL && lockFlags == 0x40000000UL && lockCount == 1);
    api->UnlockUser(alias, 0x1000);
    pte[3] = 0x5;                                                           /* read-only page */
    unlocks = 0;
    alias = api->LockUser((void *)0x402000UL, 0x2000, 0);
    CHECK(alias == (void *)0xC1230000UL);
    api->UnlockUser(alias, 0x2000);
    CHECK(unlocks == 1 && unlockPage == 0xC1230 && unlockCount == 2);
    unlocks = 0;
    CHECK(!api->LockUser((void *)0x402000UL, 0x2000, 1));
    CHECK(unlocks == 1 && unlockPage == 0xC1230 && unlockCount == 2 && unlockFlags == 0x40000000UL);
    pte[5] = 0x3;                                                           /* supervisor page */
    CHECK(!api->LockUser((void *)0x405800UL, 0x10, 0) && unlocks == 2);
    pte[6] = 0x6;                                                           /* not present */
    CHECK(!api->LockUser((void *)0x406000UL, 0x10, 0) && unlocks == 3);
    lockFails = 1;
    i = locks;
    CHECK(!api->LockUser((void *)0x407000UL, 0x10, 0) && locks == (int)i + 1 && unlocks == 3);
    lockFails = 0;
    api->UnlockUser(NULL, 0x10);
    api->UnlockUser((void *)0xC1230000UL, 0);
    CHECK(unlocks == 3);
    puts("wkw120plat_test: the user mapper locks a checked range under a global alias");
}

static void resetUsbd(void)
{
    fresh("C:\\WINDOWS");
    usbdAdds = usbdFailAdd = 0;
    usbdUndecorated = usbdDecorated = usbdFallback = 0;
    usbdParsePlain = 1;
    usbdParseDecorated = 0;
    usbdResident = usbdDrivers = usbdSystem = 0;
    usbdAddress = NULL;
    usbdW7 = 3;
    usbdW7Own = 0;
    usbdCount = 0;
    usbdNeedsKs = usbdKsLoaded = usbdAbsent = 0;
    usbdKs = 0;
    wkUsbdTable = 0;
    loadAnswer = -9;
    logBuf[0] = 0;
}

static void usbdTests(void)
{
    char longDir[249];

    usbdTest = 1;
    resetUsbd();
    usbdResident = usbdUndecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 0 && frees == 0 && usbdAdds == 0);

    resetUsbd();
    wkAddUsbdAlias(0);
    /* USBD.SYS refused in both folders, not absent (-12): KS.SYS tried in both too, then nothing. */
    CHECK(loadExs == 4 && frees == 0 && usbdAdds == 0 && loads == 0);
    CHECK(strstr(logBuf, "USBD.SYS unavailable, no USBD alias"));
    CHECK(!strstr(logBuf, "USBD_CreateConfigurationRequestEx unavailable"));

    resetUsbd();
    usbdDrivers = usbdUndecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 1 && frees == 1 && usbdAdds == 0 && loads == 0);

    resetUsbd();
    usbdSystem = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 2 && loads == 1 && frees == 0 && usbdAdds == 1);
    CHECK(usbdAddress == &decoratedRoutine && wkUsbdTable == 5);

    resetUsbd();
    memset(longDir, 'A', sizeof(longDir) - 1);
    longDir[sizeof(longDir) - 1] = 0;
    fresh(longDir);
    wkAddUsbdAlias(0);
    CHECK(loadExs == 0 && loads == 0 && frees == 0 && usbdAdds == 0);

    resetUsbd();
    usbdDrivers = 1;
    usbdSystem = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 1 && frees == 0 && usbdAdds == 1 && loads == 1);
    CHECK(usbdAddress == &decoratedRoutine && wkUsbdTable == 5);
    wkAddUsbdAlias(0);
    CHECK(loadExs == 1 && usbdAdds == 1);

    resetUsbd();
    usbdDrivers = 1;
    usbdSystem = usbdResident = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 2 && frees == 1 && freedModules[0] == 1 && usbdAdds == 1);
    CHECK(usbdAddress == &decoratedRoutine);

    resetUsbd();
    usbdDrivers = 1;
    usbdDecorated = 1;
    loadAnswer = 0;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && frees == 2 && freedModules[0] == 2 && freedModules[1] == 1);

    resetUsbd();
    usbdDrivers = 1;
    usbdFallback = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 0 && frees == 1 && loadExs == 1);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdFallback = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && frees == 0 && loadExs == 2 && usbdAddress == &fallbackRoutine);
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && frees == 0 && loadExs == 2);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    loadAnswer = -12;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 0 && loads == 1 && frees == 1 && loadExs == 1);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 0 && frees == 1 && loadExs == 2);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdFallback = 2;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 0 && frees == 2 && loadExs == 2);
    CHECK(freedModules[0] == 4 && freedModules[1] == 1);

    for (int error = -1; error <= 1; error += 2) {
        resetUsbd();
        usbdDrivers = usbdResident = 1;
        usbdFallback = 1;
        usbdFailAdd = error;
        wkAddUsbdAlias(1);
        CHECK(usbdAdds == 1 && wkUsbdTable == 0 && frees == 2);
        CHECK(freedModules[0] == 4 && freedModules[1] == 1);
        CHECK(strstr(logBuf, "USBD alias registration failed"));
    }

    /* One sorted table combines the native decorated routines and both
     * Windows 7 names supplied by WKW120.SYS. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdDecorated = usbdFallback = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && wkUsbdTable == 5 && usbdCount == 4 && frees == 0 && loadExs == 2 && loads == 2);
    CHECK(usbdCount == 4 && !strcmp(usbdNames[0], "USBD_CreateConfigurationRequestEx") &&
          !strcmp(usbdNames[1], "USBD_GetRegistryKeyValue") &&
          !strcmp(usbdNames[2], "USBD_ParseConfigurationDescriptorEx") &&
          !strcmp(usbdNames[3], "USBD_ValidateConfigurationDescriptor"));
    CHECK(usbdAddresses[0] == &decoratedRoutine && usbdAddresses[1] == &w7GetRoutine &&
          usbdAddresses[2] == &parseDecoratedRoutine && usbdAddresses[3] == &w7ValidateRoutine);

    /* The constructor exported undecorated: the two alone, no probe. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdUndecorated = usbdFallback = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 2 && loads == 0 && loadExs == 2 && frees == 0);
    CHECK(usbdCount == 2 && !strcmp(usbdNames[0], "USBD_GetRegistryKeyValue") &&
          usbdAddresses[0] == &w7GetRoutine && usbdAddresses[1] == &w7ValidateRoutine);
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1);

    /* Me: USBD.SYS imports ks.sys; the system's KS.SYS is loaded, kept
     * while the table stands, and USBD.SYS loaded again. */
    resetUsbd();
    usbdDrivers = usbdUndecorated = usbdFallback = 1;
    usbdKs = 6;
    usbdNeedsKs = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 2 && frees == 0 && usbdKsLoaded);
    CHECK(usbdAddresses[0] == &w7GetRoutine && usbdAddresses[1] == &w7ValidateRoutine);
    /* USBD.SYS absent from both folders: KS.SYS not tried. */
    resetUsbd();
    usbdKs = 6;
    usbdAbsent = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 2 && !usbdKsLoaded && !usbdAdds && frees == 0);
    /* No KS.SYS either: nothing added, nothing kept. */
    resetUsbd();
    usbdDrivers = usbdUndecorated = usbdFallback = 1;
    usbdNeedsKs = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    wkAddUsbdAlias(0);
    CHECK(!usbdAdds && frees == 0 && strstr(logBuf, "USBD.SYS unavailable, no USBD alias"));
    /* KS.SYS loaded and USBD.SYS still refused in both folders: KS.SYS
     * released, nothing added, the constructor's line not logged. */
    resetUsbd();
    usbdKs = 6;
    usbdNeedsKs = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 5 && usbdKsLoaded && !usbdAdds && !wkUsbdTable && loads == 0);
    CHECK(frees == 1 && freedModules[0] == 6);
    CHECK(strstr(logBuf, "USBD.SYS unavailable, no USBD alias"));
    CHECK(!strstr(logBuf, "USBD_CreateConfigurationRequestEx unavailable"));
    /* KS.SYS loaded and the table refused: WKW120.SYS, USBD.SYS and KS.SYS released. */
    resetUsbd();
    usbdDrivers = usbdUndecorated = usbdFallback = 1;
    usbdKs = 6;
    usbdNeedsKs = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    usbdFailAdd = -1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && !wkUsbdTable && frees == 3 && freedModules[0] == 4 && freedModules[1] == 1 &&
          freedModules[2] == 6);

    /* Each name on its own: the system lacking one has that one added. */
    for (int bit = 1; bit <= 2; ++bit) {
        resetUsbd();
        usbdDrivers = usbdResident = usbdUndecorated = usbdFallback = 1;
        usbdW7 = 3 & ~bit;
        usbdW7Own = 3;
        wkAddUsbdAlias(0);
        CHECK(usbdAdds == 1 && usbdCount == 1 && frees == 0);
        CHECK(usbdCount == 1 && !strcmp(usbdNames[0], bit == 1 ? "USBD_GetRegistryKeyValue"
                                                               : "USBD_ValidateConfigurationDescriptor") &&
              usbdAddresses[0] == (bit == 1 ? (void *)&w7GetRoutine : (void *)&w7ValidateRoutine));
        CHECK(!strstr(logBuf, "USBD Windows 7 names unavailable"));
    }

    /* WKW120.SYS answering one of the two the system lacks: that one added, the other said unavailable. */
    resetUsbd();
    usbdDrivers = usbdResident = usbdUndecorated = usbdFallback = 1;
    usbdW7 = 0;
    usbdW7Own = 2;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 1 && !strcmp(usbdNames[0], "USBD_ValidateConfigurationDescriptor") &&
          usbdAddresses[0] == &w7ValidateRoutine && frees == 0);
    CHECK(strstr(logBuf, "USBD Windows 7 names unavailable") != NULL);

    /* WKW120.SYS without its two routines: the constructor alone, the
     * supplement released, the two said unavailable. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdDecorated = 1;
    usbdW7 = 0;
    usbdFallback = 2;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 1 && usbdAddress == &decoratedRoutine && frees == 1 && freedModules[0] == 4);
    CHECK(strstr(logBuf, "USBD Windows 7 names unavailable") != NULL);

    /* Nothing to register: the supplement and the native file released. */
    resetUsbd();
    usbdDrivers = usbdResident = usbdUndecorated = 1;
    usbdW7 = 0;
    usbdFallback = 2;
    wkAddUsbdAlias(0);
    CHECK(!usbdAdds && !wkUsbdTable && frees == 2 && freedModules[0] == 4 && freedModules[1] == 1);

    /* The table refused: every reference released. */
    resetUsbd();
    usbdDrivers = usbdResident = usbdUndecorated = usbdFallback = 1;
    usbdW7 = 0;
    usbdW7Own = 3;
    usbdFailAdd = -1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && !wkUsbdTable && frees == 2 && freedModules[0] == 4 && freedModules[1] == 1);

    resetUsbd();
    usbdDrivers = usbdResident = usbdFallback = 1;
    wkAddUsbdAlias(0);
    CHECK(!usbdAdds && !wkUsbdTable && frees == 1 && loadExs == 1);
    CHECK(strstr(logBuf, "USBD_CreateConfigurationRequestEx unavailable"));
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && wkUsbdTable == 5 && usbdAddress == &fallbackRoutine);

    /* USBD_ParseConfigurationDescriptorEx (rtux86xp.sys, 98 FE and SE): the
     * constructor resident, the parser plain absent, its decorated export
     * on the native module; its own detector says absent. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdUndecorated = 1;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 1 && wkUsbdTable == 5 && frees == 0 && loads == 1);
    CHECK(!strcmp(usbdNames[0], "USBD_ParseConfigurationDescriptorEx") &&
          usbdAddresses[0] == &parseDecoratedRoutine && strstr(loaded, "WKDUSBP.SYS"));
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && loads == 1);

    /* Both plain spellings absent: one table, the constructor first. */
    resetUsbd();
    usbdDrivers = 1;
    usbdDecorated = 1;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 2 && loads == 2 && frees == 0);
    CHECK(usbdAddress == &decoratedRoutine && usbdAddresses[1] == &parseDecoratedRoutine);
    CHECK(!strcmp(usbdNames[1], "USBD_ParseConfigurationDescriptorEx") && strstr(loaded, "WKDUSBP.SYS"));

    /* The parser has no decorated export: the constructor alone, the
     * parser logged unavailable; there is no fallback for the parser. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdDecorated = 1;
    usbdParsePlain = 0;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && usbdCount == 1 && usbdAddress == &decoratedRoutine);
    CHECK(strstr(logBuf, "USBD_ParseConfigurationDescriptorEx unavailable") &&
          !strstr(logBuf, "USBD_CreateConfigurationRequestEx unavailable"));
    /* The same without the approximation option. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdDecorated = 1;
    usbdParsePlain = 0;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 1 && usbdAddress == &decoratedRoutine && frees == 0);
    CHECK(strstr(logBuf, "USBD_ParseConfigurationDescriptorEx unavailable") &&
          !strstr(logBuf, "USBD_CreateConfigurationRequestEx unavailable"));

    /* The option's fallback serves the constructor only. */
    resetUsbd();
    usbdDrivers = usbdResident = usbdFallback = 1;
    usbdParsePlain = 0;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && usbdCount == 1 && usbdAddress == &fallbackRoutine && frees == 0);
    CHECK(strstr(logBuf, "USBD_ParseConfigurationDescriptorEx unavailable"));

    /* The supplement maps but lacks the constructor's form: it is freed at
     * once, and the parser's alias alone is registered. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdFallback = 2;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && usbdCount == 1 && usbdAddresses[0] == &parseDecoratedRoutine && wkUsbdTable == 5);
    CHECK(frees == 1 && freedModules[0] == 4);

    /* The parser's detector binds (another table has the name): nothing. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdUndecorated = 1;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    loadAnswer = 0;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && loads == 1 && frees == 2 && !wkUsbdTable);

    /* An indeterminate detector answer keeps the parser out. */
    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdUndecorated = 1;
    usbdParsePlain = 0;
    usbdParseDecorated = 1;
    loadAnswer = -12;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && frees == 1 && strstr(logBuf, "USBD_ParseConfigurationDescriptorEx unavailable"));

    /* The native module answers the parser plain: left to the system. */
    resetUsbd();
    usbdDrivers = 1;
    usbdUndecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && loads == 0 && frees == 1);

    /* A failed registration of both names releases the native module and
     * leaves no table; each name is logged. */
    resetUsbd();
    usbdDrivers = 1;
    usbdDecorated = usbdParseDecorated = 1;
    usbdParsePlain = 0;
    usbdFailAdd = -1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 1 && usbdCount == 2 && !wkUsbdTable && frees == 1);
    CHECK(strstr(logBuf, "USBD_CreateConfigurationRequestEx registration failed") &&
          strstr(logBuf, "USBD_ParseConfigurationDescriptorEx registration failed"));
    usbdTest = 0;
}

static void resetPortCls(void)
{
    fresh("C:\\WINDOWS");
    wkPortClsTable = 0;
    logBuf[0] = 0;
    portClsAdds = portClsLookups = portClsSets = 0;
    portClsFailAdd = portClsMissingFactory = portClsFailSetter = portClsMissingShim = 0;
    portClsFactorySet = NULL;
    portClsResident = portClsDrivers = 2;
    portClsSystem = 3;
    portClsSupplement = 4;
    ksModule = ksResident = 7;
    drmModule = drmResident = 8;
    drmLoadFailure = -3;
    memset(portClsPaths, 0, sizeof(portClsPaths));
}

static void portClsTests(void)
{
    portClsTest = 1;
    resetPortCls();
    wkAddPortClsAlias(0);
    CHECK(portClsLookups == 0 && loadExs == 0 && portClsAdds == 0 && !logBuf[0]);

    portClsResident = 3;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 3 && loadExs == 5 && frees == 1 && freedModules[0] == 2);
    CHECK(!strcmp(portClsPaths[0], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\KS.SYS"));
    CHECK(!strcmp(portClsPaths[1], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\DRMK.SYS"));
    CHECK(!strcmp(portClsPaths[2], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\PORTCLS.SYS"));
    CHECK(!strcmp(portClsPaths[3], "C:\\WINDOWS\\SYSTEM\\PORTCLS.SYS"));
    CHECK(!strcmp(portClsPaths[4], "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"));
    CHECK(portClsAdds == 1 && portClsSets == 1 && wkPortClsTable == 6);
    {
        char line[160];
        snprintf(line, sizeof(line),
            "WKW120: PortCls interrupt synchronization alias registered, native=0x%08lX registered=0x%08lX\r\n",
            (unsigned long)&portClsFactory, (unsigned long)&portClsShim);
        CHECK(strstr(logBuf, line) != NULL);
        checkRingLine("WKW120: matching resident handle for PORTCLS.SYS failed, rc=0x00000000\r\n"
                      "[00000123] WKW120: PortCls interrupt synchronization alias registered\r\n");
    }
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 3 && loadExs == 5 && portClsAdds == 1);

    resetPortCls();
    drmModule = drmResident = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 5 && !frees && wkPortClsTable == 6);
    CHECK(strstr(logBuf, "DRMK.SYS failed, rc=0xFFFFFFFD") != NULL);

    resetPortCls();
    ksModule = 0;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 1 && loadExs == 2 && !frees && !portClsAdds);
    CHECK(strstr(logBuf, "C:\\WINDOWS\\SYSTEM\\KS.SYS failed, rc=0xFFFFFFF4\r\n") != NULL);
    {
        char output[512];
        unsigned long total, bytes = WkLogRead(0, output, sizeof(output) - 1, &total);
        output[bytes] = 0;
        CHECK(bytes == total && strstr(output, "KS.SYS failed, rc=0xFFFFFFF4\r\n"));
        CHECK(!strstr(output, "C:\\WINDOWS\\"));
    }

    resetPortCls();
    drmModule = drmResident = 0;
    drmLoadFailure = -12;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 2 && loadExs == 3 && frees == 1 && freedModules[0] == 7);
    CHECK(!portClsAdds && strstr(logBuf, "DRMK.SYS failed, rc=0xFFFFFFF4"));

    resetPortCls();
    portClsResident = portClsDrivers = portClsSystem = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 4 && frees == 2 && freedModules[0] == 8 && freedModules[1] == 7);
    CHECK(!portClsAdds && !portClsSets && !wkPortClsTable);
    CHECK(strstr(logBuf, "PORTCLS.SYS failed, rc=0xFFFFFFF4") != NULL);

    resetPortCls();
    portClsMissingFactory = 1;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 3 && frees == 3 && freedModules[0] == 2 && !portClsAdds && !portClsSets);
    CHECK(strstr(logBuf, "_PELDR_GetProcAddress PORTCLS.SYS!PcNewInterruptSync") != NULL);

    resetPortCls();
    portClsSupplement = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 4 && frees == 3 && freedModules[0] == 2 && !portClsAdds && !portClsSets);
    CHECK(strstr(logBuf, "WKW120.SYS failed, rc=0xFFFFFFF4") != NULL);

    resetPortCls();
    portClsMissingShim = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && freedModules[0] == 4 && freedModules[1] == 2 && !portClsAdds && !portClsSets);

    resetPortCls();
    portClsFailSetter = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && !portClsAdds && portClsSets == 1 && !wkPortClsTable);
    CHECK(strstr(logBuf, "WkW120SetPortClsFactory WKW120.SYS failed, rc=0xFFFFFFFF") != NULL);

    resetPortCls();
    portClsFailAdd = -1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && freedModules[0] == 4 && freedModules[1] == 2 &&
        freedModules[2] == 8 && freedModules[3] == 7);
    CHECK(portClsSets == 2 && portClsAdds == 1 && !portClsFactorySet && !wkPortClsTable);
    CHECK(strstr(logBuf, "_PELDR_AddExportTable PORTCLS.SYS failed, rc=0xFFFFFFF6") != NULL);
    CHECK(strstr(logBuf, "alias registration failed") != NULL);

    resetPortCls();
    portClsFailAdd = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && portClsSets == 2 && !portClsFactorySet && !wkPortClsTable);
    CHECK(strstr(logBuf, "_PELDR_AddExportTable PORTCLS.SYS failed, rc=0x00000000") != NULL);
    portClsTest = 0;
}

static void fixedPages(void)
{
    unsigned frame = 0, linear = 0;
    WKW120_PLATFORM98 platform = {0};
    logBuf[0] = 0;
    wkIdentifyFe(NULL, &platform, NULL);
    CHECK(!platform.EnterCritical && !platform.LeaveCritical && !platform.UpdatePower);
    fixedLinear = 0xc000a000u;
    wkIdentifyFe((const unsigned char *)0xc000ae5bUL, &platform, NULL);
    fixedLinear = 0;
    CHECK(!platform.EnterCritical && !platform.LeaveCritical && !platform.UpdatePower);
    CHECK(!logBuf[0]);
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && !fixedFrees);
    fixedHandle = 17;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 1);
    fixedLinear = 0xc0000001u;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 2);
    fixedLinear = 0xc0000000u;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 3);
    fixedRead = 1;
    fixedPte = 4u << 12;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 4);
    fixedPte = (2u << 12) | 1;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 5);
    fixedPte = (6u << 12) | 1;
    CHECK(!wkAllocateFixedPage(3, 5, &frame, &linear) && fixedFrees == 6);
    fixedPte = (4u << 12) | 1;
    CHECK(wkAllocateFixedPage(3, 5, &frame, &linear) == fixedHandle && frame == 4 && fixedFrees == 6);
    wkFreeFixedPage(fixedHandle);
    CHECK(fixedFrees == 7);
}

static const unsigned char *WKW120_STDCALL resolveFeIrql(unsigned selector)
{
    if (selector == 0x8000010fu)
        return (const unsigned char *)0xc0001030u;
    if (selector == 0x8000010eu)
        return (const unsigned char *)0xc0001060u;
    return NULL;
}

static void installFeCritical(unsigned char *base)
{
    /* Synthetic window with the FE checksum and the two actual branch
     * offsets. The filler has no executable meaning. */
    static const unsigned char window[66] = {
        [10] = 0x7f, 0x2c, 0x4c, 0x95,
        [20] = 0xe8, 0xca, 0x2f,
        [60] = 0xe9, 0xac, 0x2f
    };
    static const unsigned char thunks[] = {
        0xb8,0x0f,1,0,0x80,0xcd,0x2e,0x90,0x90,0x90,
        0xb8,0x0e,1,0,0x80,0xcd,0x2e,0x90,0x90,0x90
    };
    memcpy(base + 0xad24, window, sizeof(window));
    memcpy(base + 0xdd07, thunks, sizeof(thunks));
}

static void fePlatformGroups(void)
{
    /* Synthetic test windows with the expected checksums. No native code is
     * run. Altering one unmasked byte invalidates only the affected group. */
    static const unsigned char wait[] = {26, 219, 25, 249, 0};
    static const unsigned char power[] = {69, 81, 243, 48, 0};
    static const unsigned char powerLock[] = {191, 29, 187, 149, 5};
    unsigned char *base = mmap((void *)0xc0000000UL, 0xf000, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    WKW120_PLATFORM98 platform = {0};
    if (base == MAP_FAILED) { CHECK(base != MAP_FAILED); return; }
    if (base == (void *)0xc0000000UL) {
        memcpy(base + 0xae5b + 48 - sizeof(wait), wait, sizeof(wait));
        installFeCritical(base);
        memcpy(base + 0x3a44 + 136 - sizeof(power), power, sizeof(power));
        memcpy(base + 0x5cea + 80 - sizeof(powerLock), powerLock, sizeof(powerLock));
        memset(base + 0x3a44 + 101, 0xfe, 4);
        memset(base + 0x5cea + 59, 0xfd, 4);
        wkFeMismatchLogged = 0;
        logBuf[0] = 0;
        fixedLinear = 0;
        fixedRead = fixedPte = 1;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK((size_t)platform.LockPower == (size_t)(base + 0x5cea) &&
            (size_t)platform.UnlockPower == (size_t)(base + 0x5d06) &&
            (size_t)platform.UpdatePower == (size_t)(base + 0x3a44));
        CHECK(!logBuf[0] && platform.EnterCritical && platform.LeaveCritical);
        base[0xad24] ^= 1;
        memset(&platform, 0, sizeof(platform));
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        CHECK(platform.LockPower && platform.UnlockPower && platform.UpdatePower);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN critical fingerprint mismatch\r\n"));
        logBuf[0] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!logBuf[0]);
        base[0xad24] ^= 1;
        base[0x3a44] = 1;
        memset(&platform, 0, sizeof(platform));
        WkLogClear();
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.LockPower && !platform.UnlockPower && !platform.UpdatePower);
        CHECK(platform.EnterCritical && platform.LeaveCritical);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN wait=0x0000AE5B site=0x00003A44 hash=0xB024B2AF bytes="
            "0100000000000000000000000000000000000000000000000000000000000000"
            "0000000000000000000000000000000000000000000000000000000000000000"
            "0000000000000000000000000000000000000000000000000000000000000000"
            "0000000000000000000000000000000000000000000000000000000000000000"
            "0000004551F33000\r\n"));
        checkRingLine("WKW120: FE NTKERN wait=0x0000AE5B site=0x00003A44 hash=0xB024B2AF length=0x00000088\r\n");
        logBuf[0] = 0;
        base[0x5cea] = 1;
        WkLogClear();
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.LockPower && !platform.UnlockPower && !platform.UpdatePower);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN wait=0x0000AE5B site=0x00005CEA peer=0x00005D06 hash=0x543B52CF bytes="
            "0100000000000000000000000000000000000000000000000000000000000000"
            "0000000000000000000000000000000000000000000000000000000000000000"
            "0000000000000000000000BF1DBB9505\r\n"));
        checkRingLine("WKW120: FE NTKERN wait=0x0000AE5B site=0x00005CEA peer=0x00005D06 hash=0x543B52CF length=0x00000050\r\n");
        logBuf[0] = 0;
        base[0x3a44] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.LockPower && !platform.UnlockPower && !platform.UpdatePower && !logBuf[0]);
        base[0xae5b] = 1;
        memset(&platform, 0, sizeof(platform));
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        CHECK(!platform.LockPower && !platform.UnlockPower && !platform.UpdatePower);
        CHECK(!logBuf[0]);

        /* A new boot with a matching anchor and a missing power-code page. */
        wkFeMismatchLogged = 0;
        base[0xae5b] = base[0x5cea] = 0;
        absentPage = 0xc0003u;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.LockPower && !platform.UnlockPower && !platform.UpdatePower);
        CHECK(platform.EnterCritical && platform.LeaveCritical);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN wait=0x0000AE5B site=0x00003A44 unreadable\r\n"));
        logBuf[0] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!logBuf[0]);
        absentPage = 0;
    }
    CHECK(!munmap(base, 0xf000));
}

static void feSetBranchTarget(unsigned char *site, unsigned target)
{
    unsigned rel = target - ((unsigned)(size_t)site + 5u);
    memcpy(site + 1, &rel, sizeof(rel));
}

static void feCriticalCall(void)
{
    static const unsigned char wait[] = {26, 219, 25, 249, 0};
    static const struct {
        unsigned Site, Target, Watch;
        const char *Branch;
    } wrong[] = {
        {0xad38, 0xbfffffe0u, 0xbffffu, "call"},
        {0xad38, 0xc000effdu, 0xc000eu, "call"},
        {0xad38, 0xc000f000u, 0xc000fu, "call"},
        {0xad38, 0xc000dd11u, 0xc000du, "call"},
        {0xad60, 0xc000dd07u, 0xc000du, "jmp"},
        {0xad38, 0xc0001060u, 0xc0001u, "call"},
        {0xad60, 0xc0001030u, 0xc0001u, "jmp"},
        {0xad38, 0xc000102fu, 0xc0001u, "call"},
        {0xad38, 0xc0001031u, 0xc0001u, "call"},
        {0xad60, 0xc000105fu, 0xc0001u, "jmp"},
        {0xad60, 0xc0001061u, 0xc0001u, "jmp"}
    };
    unsigned char *base = mmap((void *)0xc0000000UL, 0xf000,
        PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    const unsigned raiseTarget = 0xc0001030u, lowerTarget = 0xc0001060u;
    WKW120_PLATFORM98 platform = {0};
    unsigned i;

    CHECK(base == (void *)0xc0000000UL);
    if (base == MAP_FAILED) return;
    if (base == (void *)0xc0000000UL) {
        memcpy(base + 0xae5b + 48 - sizeof(wait), wait, sizeof(wait));
        installFeCritical(base);
        fixedLinear = 0;
        fixedRead = fixedPte = 1;
        /* Power diagnostics are covered separately. */
        wkFeMismatchLogged = 6;
        logBuf[0] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(platform.EnterCritical && platform.LeaveCritical && !logBuf[0]);
        feSetBranchTarget(base + 0xad38, raiseTarget);
        memset(&platform, 0, sizeof(platform));
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(platform.EnterCritical && platform.LeaveCritical);
        memset(&platform, 0, sizeof(platform));
        wkIdentifyFe(base + 0xae5b, &platform, NULL);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        feSetBranchTarget(base + 0xad60, lowerTarget);
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(platform.EnterCritical && platform.LeaveCritical);

        for (i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
            char expected[100];
            /* On-disk branches in the peer let us test which branch fails. */
            installFeCritical(base);
            if (wrong[i].Site == 0xad60)
                feSetBranchTarget(base + 0xad38, raiseTarget);
            feSetBranchTarget(base + wrong[i].Site, wrong[i].Target);
            memset(&platform, 0, sizeof(platform));
            watchedPage = wrong[i].Watch;
            watchedReads = 0;
            wkFeMismatchLogged = 6;
            logBuf[0] = 0;
            WkLogClear();
            wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
            CHECK(!platform.EnterCritical && !platform.LeaveCritical);
            CHECK(watchedReads == (wrong[i].Site == 0xad60 && watchedPage == 0xc0001u));
            snprintf(expected, sizeof(expected),
                "WKW120: FE NTKERN critical %s target=0x%08X unexpected\r\n",
                wrong[i].Branch, wrong[i].Target);
            CHECK(!strcmp(logBuf, expected));
            snprintf(expected, sizeof(expected),
                "WKW120: FE NTKERN critical %s target unexpected\r\n", wrong[i].Branch);
            checkRingLine(expected);
            logBuf[0] = 0;
            wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
            CHECK(!logBuf[0]);
        }
        watchedPage = 0;

        installFeCritical(base);
        base[0xdd08] = 0x0e;
        wkFeMismatchLogged = 6;
        memset(&platform, 0, sizeof(platform));
        WkLogClear();
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN critical call thunk=0xC000DD07 mismatch\r\n"));
        checkRingLine("WKW120: FE NTKERN critical call thunk mismatch\r\n");
        logBuf[0] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!logBuf[0]);

        installFeCritical(base);
        absentPage = 0xc000du;
        wkFeMismatchLogged = 6;
        WkLogClear();
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN critical call thunk=0xC000DD07 unreadable\r\n"));
        checkRingLine("WKW120: FE NTKERN critical call thunk unreadable\r\n");
        logBuf[0] = 0;
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!logBuf[0]);

        feSetBranchTarget(base + 0xad38, raiseTarget);
        absentPage = 0xc0001u;
        wkFeMismatchLogged = 6;
        WkLogClear();
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN critical call target=0xC0001030 unreadable\r\n"));
        checkRingLine("WKW120: FE NTKERN critical call target unreadable\r\n");
        absentPage = 0;
        logBuf[0] = 0;

        /* FE's INT 2Eh fallback can link the DD11 thunk in place. */
        base[0xdd11] = 0xe9;
        feSetBranchTarget(base + 0xdd11, lowerTarget);
        base[0xdd16] = 0x0d;
        memset(base + 0xdd17, 0, 4);
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(platform.EnterCritical && platform.LeaveCritical);
        memset(&platform, 0, sizeof(platform));
        ++base[0xdd12];
        wkIdentifyFe(base + 0xae5b, &platform, resolveFeIrql);
        CHECK(!platform.EnterCritical && !platform.LeaveCritical);

        /* Place the CALL operand at EFFE, with two bytes past the mapping.
         * The unreadable page must be probed once via its PTE. The window
         * must be rejected before any bytes on that page are dereferenced. */
        memcpy(base + 0xefe9, base + 0xad24, 0x17);
        absentPage = watchedPage = 0xc000fu;
        watchedReads = 0;
        wkFeMismatchLogged = 6;
        logBuf[0] = 0;
        CHECK(!wkMatchFeCritical(base + 0x42c5, resolveFeIrql));
        CHECK(watchedReads == 1);
        CHECK(!strcmp(logBuf, "WKW120: FE NTKERN critical window unreadable\r\n"));
        logBuf[0] = 0;
        CHECK(!wkMatchFeCritical(base + 0x42c5, resolveFeIrql) && !logBuf[0]);
        absentPage = watchedPage = 0;
    }
    CHECK(!munmap(base, 0xf000));
}

static void testNativeInputs(void)
{
    unsigned long module;
    int option = 2;
    fresh("C:\\WIN98");
    nativeVersion = "4.10.2222";
    factsAt = versionAt = 0;
    CHECK(wkLoad(&option, "WKW120.SYS", &module) == 0 && versionMajor == 4 &&
        versionMinor == 10 && versionBuild == 2222);
    CHECK(factsAt && versionAt && factsAt < versionAt);
    nativeVersion = "4.90";
    CHECK(wkLoad(&option, "WKW120.SYS", &module) == 0 && versionBuild == 2222);
    nativeVersion = NULL;
    nativeQueueSlot = (void *)0x1234;
    CHECK(wkNativeAddress(7) == nativeQueueSlot && frees == 1);
    CHECK(!strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKD00007.SYS"));
    nativeQueueSlot = NULL;
    CHECK(!wkNativeAddress(7) && frees == 2);
    loadAnswer = -9;
    CHECK(!wkNativeAddress(7) && frees == 2);
}

/* A counted VXDLDR. The mock handle stores its name at +8 and embeds
 * the DeviceInfo at +0x29, like the 98-family loader. */
typedef struct {
    union {
        void *Align;
        unsigned char Bytes[0x29 + sizeof(WK_LOADER_DEVICE)];
    } Record;
    char Name[511];
    WK_LOADER_OBJECT Objects[2];
    unsigned Refs, Loads, Frees, Unmaps;
} MOCK_IMAGE;
static MOCK_IMAGE images[WK_IMAGE_SLOTS + 1];
static WK_LOADER_DEVICE nonPe;
static MOCK_IMAGE *wrongModule;
static unsigned lookups, listReads;
static int inspectFree;
static void *dyingEntry, *dyingToken;
/* The thunk starts at +9 and the free routine at thunk +0x12
 * (record 0083, section 3.3). */
static const unsigned char ntkernAsk[] = {
    0xe8, 4, 0, 0, 0, 0x59, 0x89, 0x46, 0x0c, 0xcd, 0x20, 0x0a, 0x80, 0x27, 0,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0x55, 0x8b, 0xec, 0x6a, 0x00, 0xff, 0x75, 0x08, 0xcd, 0x20, 0x0e, 0x00,
    0x27, 0x00, 0x83, 0xc4, 0x08, 0xc9, 0xc3
};
static const unsigned char ntkernAskNoFree[sizeof(ntkernAsk)] = {
    0xe8, 4, 0, 0, 0, 0x59, 0x89, 0x46, 0x0c, 0xcd, 0x20, 0x0a, 0x80, 0x27, 0
};
static const unsigned char ntkernFree[] = {
    0x6a, 0, 0xff, 0x75, 8, 0xcd, 0x20, 0x0e, 0, 0x27, 0, 0x83, 0xc4, 8, 0xc9, 0xc3
};

/* NTKERN's LoadModule2 call and the VMM-linked form (record 0083, section 3.3). */
static const unsigned char ntkernLoad[] = {
    0x6a, 0, 0xff, 0x75, 8, 0xff, 0x75, 0x0c, 0xcd, 0x20, 0x12, 0, 0x27, 0,
    0x83, 0xc4, 0x20, 0xc9, 0xc3
};
static const unsigned char ntkernLoadLinked[] = {
    0x6a, 0, 0xff, 0x75, 8, 0xff, 0x75, 0x0c, 0xff, 0x15, 0x78, 0x56, 0x34, 0x12,
    0x83, 0xc4, 0x20, 0xc9, 0xc3
};
static unsigned belowLoads;
static const int belowMutex = 0;
static void (*beforeBelowCount)(MOCK_IMAGE *), (*afterBelowCount)(MOCK_IMAGE *);
static void *belowHold;
static unsigned belowRetirements;

static unsigned long mockHandle(MOCK_IMAGE *image)
{
    return (unsigned long)(size_t)image->Record.Bytes;
}

static WK_LOADER_DEVICE *mockDevice(MOCK_IMAGE *image)
{
    return (WK_LOADER_DEVICE *)(image->Record.Bytes + 0x29);
}

static MOCK_IMAGE *mockOpen(unsigned i)
{
    MOCK_IMAGE *image = &images[i];
    WK_LOADER_DEVICE *device = mockDevice(image);
    const char *name = image->Name;
    if (!image->Refs) {
        sprintf(image->Name, "DRIVER%u.SYS", i);
        memcpy(image->Record.Bytes + 8, &name, sizeof(name));
        device->Ddb = (void *)1;
        device->ObjCount = 2;
        device->ObjInfo = image->Objects;
        image->Objects[0].LinearAddress = 0x1000;
        image->Objects[0].Size = 0x100;
        image->Objects[1].LinearAddress = (unsigned)(size_t)ENTRY(i) - 8;
        image->Objects[1].Size = 16;
        device->Next = nonPe.Next;
        nonPe.Next = device;
    }
    ++image->Refs;
    ++image->Loads;
    return image;
}

/* Independent SplitPath model for the duplicate lookup (record 0083,
 * section 3.3). The extension includes its leading dot. */
static void mockLoadKey(char *key, const char *path)
{
    const char *slash, *backslash, *ext;
    size_t stemLength, extLength;

    if (path[0] && path[1] == ':') path += 2;
    slash = strrchr(path, '/');
    backslash = strrchr(path, '\\');
    if (slash) path = slash + 1;
    if (backslash && backslash >= path) path = backslash + 1;
    ext = strrchr(path, '.');
    if (!ext) ext = path + strlen(path);
    stemLength = (size_t)(ext - path);
    extLength = strlen(ext);
    if (stemLength > 255) stemLength = 255;
    if (extLength > 255) extLength = 255;
    memcpy(key, path, stemLength);
    memcpy(key + stemLength, ext, extLength);
    key[stemLength + extLength] = 0;
}

static int cngBelow;
static long cngBelowResult;
static const char *cngBelowLibrary, *cngBelowImport;
static unsigned long cngBelowGot[8];
static int cngBelowSilent;      /* PELDR writes nothing into the buffers */
static int cngBelowLibraryOnly; /* PELDR names no import */
static const char *cngBelowWatch[2], *cngBelowWatched[2];     /* bytes PELDR must find as left */

long WK_CDECL WkW120LoadModule2Below(const unsigned long *args)
{
    unsigned long *module = (unsigned long *)(size_t)args[0];
    char key[511];
    unsigned i;
    if (cngBelow) {
        unsigned n;
        for (n = 0; n < 8; ++n) cngBelowGot[n] = args[n];
        for (n = 0; n < 2; ++n)
            if (cngBelowWatch[n]) CHECK(!strcmp(cngBelowWatch[n], cngBelowWatched[n]));
        if (!cngBelowSilent && args[4] && args[3] > strlen(cngBelowLibrary))
            strcpy((char *)args[4], cngBelowLibrary);
        if (!cngBelowSilent && !cngBelowLibraryOnly && args[6] && args[5] > strlen(cngBelowImport))
            strcpy((char *)args[6], cngBelowImport);
        return cngBelowResult;
    }
    CHECK(!maskDepth && mutexHeld == belowMutex);
    ++belowLoads;
    mockLoadKey(key, (const char *)(size_t)args[1]);
    for (i = 0; i < sizeof(images) / sizeof(images[0]); ++i) {
        char name[24];
        MOCK_IMAGE *image = &images[i];
        sprintf(name, "DRIVER%u.SYS", i);
        if (!strcasecmp(key, image->Refs ? image->Name : name)) {
            if (beforeBelowCount) beforeBelowCount(image);
            *module = mockHandle(mockOpen(i));
            if (afterBelowCount) afterBelowCount(image);
            return 0;
        }
    }
    return -1;
}

WK_LOADER_DEVICE *WK_CDECL WkW120GetDeviceList(void)
{
    CHECK(maskDepth && mutexHeld);
    ++listReads;
    return &nonPe;
}

void *WK_CDECL WkW120ImageEntryPoint(unsigned long module)
{
    MOCK_IMAGE *image = (MOCK_IMAGE *)(size_t)module;
    CHECK(!maskDepth && mutexHeld && image->Refs);
    ++lookups;
    return ENTRY(image - images);
}

static long mockImageLoad(unsigned long *module, const char *file)
{
    unsigned i;
    CHECK(!maskDepth && mutexHeld);
    for (i = 0; i < sizeof(images) / sizeof(images[0]); ++i) {
        if (images[i].Refs && !strcmp(file, images[i].Name)) {
            MOCK_IMAGE *image = wrongModule ? wrongModule : &images[i];
            ++image->Loads;
            ++image->Refs;
            *module = mockHandle(image);
            return 0;
        }
    }
    CHECK(0);
    return -1;
}

long WK_CDECL WkW120ImageFreeNow(unsigned long module, unsigned long list)
{
    MOCK_IMAGE *image = (MOCK_IMAGE *)(size_t)module;
    CHECK(!maskDepth && mutexHeld && !list && image->Refs);
    if (inspectFree && image->Refs == 1) {
        void *token;
        CHECK(wkImageBind(dyingEntry, 0, &token) == -2 && !token);
        CHECK(!wkImageHold(dyingToken));
    }
    ++image->Frees;
    if (--image->Refs == 0) {
        WK_LOADER_DEVICE *device = mockDevice(image);
        WK_LOADER_DEVICE *before = &nonPe;
        while (before->Next != device) before = before->Next;
        before->Next = device->Next;
        ++image->Unmaps;
    }
    return (long)image->Refs;
}

/* A free through PELDR of a mock image (the KMDF bridge's): VXDLDR
 * counts it as any other caller's. kmdfFreeAnswer makes it fail. */
static long kmdfFreeAnswer;
static int mockImageFree(unsigned long module, long *result)
{
    const char *at = (const char *)(size_t)module;
    if (!imageLoader || at < (const char *)images || at >= (const char *)(images + WK_IMAGE_SLOTS + 1))
        return 0;
    *result = kmdfFreeAnswer;
    if (!kmdfFreeAnswer) (void)WkW120ImageFreeNow(module, 0);
    return 1;
}

static int imageAsked(MOCK_IMAGE *image)
{
    return WkW120EntryAsked(mockHandle(image), ENTRY(image - images), ntkernAsk + 5);
}

static long imageFreed(MOCK_IMAGE *image)
{
    return WkW120ImageFreeHook(mockHandle(image), 0, ntkernFree + 11);
}

static void mockBalanced(MOCK_IMAGE *image)
{
    CHECK(!image->Refs && image->Loads == image->Frees && image->Unmaps == 1);
}

static void dropBaseBeforeCount(MOCK_IMAGE *image)
{
    CHECK(imageFreed(image) == 1 && image->Refs == 1 && !image->Unmaps);
}

static void drainAfterCount(MOCK_IMAGE *image)
{
    CHECK(image->Refs == 2 && !image->Unmaps);
    CHECK(wkImageRelease(belowHold));
    wkImageFreeOwed();
    CHECK(image->Refs == 1 && !image->Unmaps && !wkImageHold(belowHold));
}

static void dropBaseAfterCount(MOCK_IMAGE *image)
{
    CHECK(image->Refs == 3 && !image->Unmaps);
    CHECK(imageFreed(image) == 2 && image->Refs == 2);
}

static void retireOtherImages(MOCK_IMAGE *image)
{
    unsigned i;
    CHECK(image->Refs == 1);
    for (i = 20; i < 20 + belowRetirements; ++i) {
        MOCK_IMAGE *other = mockOpen(i);
        CHECK(imageAsked(other) == 0 && imageFreed(other) == 1);
        CHECK(!other->Refs && other->Loads == other->Frees);
    }
}

static void retireDifferentName(MOCK_IMAGE *image)
{
    char name[sizeof("DRIVER19.SYS")];
    CHECK(image == &images[19] && image->Refs == 1);
    CHECK(mockOpen(19) == image && image->Refs == 2);
    memcpy(name, image->Name, sizeof(name));
    strcpy(image->Name, "ANOTHER9.SYS");
    CHECK(imageAsked(image) == 0 && image->Refs == 3);
    CHECK(imageFreed(image) == 2 && image->Refs == 1);
    memcpy(image->Name, name, sizeof(name));
}

static void testImageHold(void)
{
    typedef long (WKW120_STDCALL *BIND)(void *, int, void **);
    typedef int (WKW120_STDCALL *HOLD)(void *);
    typedef void (WKW120_STDCALL *FREE_OWED)(void);
    BIND bind;
    HOLD hold, release;
    FREE_OWED freeOwed;
    MOCK_IMAGE *image, *other;
    void *first, *second, *token, *stale;
    unsigned long module = 0;
    int option = 1, off = 0;
    unsigned i, order;

    fresh("C:\\WIN98");
    holdExport = imageLoader = 1;
    wkHoldModule = wk600Module = 0;
    wk600Notify = NULL;
    wkImageLive = wkFreeHooked = wkEntryHooked = 0;
    hookCalls = holdSets = 0;
    boundBind = boundHold = boundRelease = boundFree = NULL;
    CHECK(wkLoad(&option, WKW120_SUPPLEMENT, &module) == 0 && wkHoldModule == 1);
    CHECK(!holdSets);
    CHECK(wkFreeLibrary(0, module) == 0 && !wkHoldModule);

    hookAnswer = 1;
    CHECK(wkHookImageHold());
    noPlatform98 = 1;
    CHECK(wkLoad(&option, WKW120_SUPPLEMENT, &module) == 0 && !wkHoldModule && !wk600Module);
    CHECK(!holdSets);
    noPlatform98 = 0;
    {
        int level600 = 2;
        CHECK(wkLoad(&off, WKW120_SUPPLEMENT, &module) == 0 && !wkHoldModule && !wk600Module);
        CHECK(wkLoad(&level600, "OTHER.SYS", &module) == 0 && !wkHoldModule && !wk600Module);
        CHECK(!holdSets);
        CHECK(wkLoad(&level600, WKW120_SUPPLEMENT, &module) == 0);
        CHECK(wkHoldModule == 1 && wk600Module == 1 && holdSets == 1 && !wk600Notify);
        CHECK(wkFreeLibrary(0, module) == 0 && !wkHoldModule && !wk600Module);
    }
    wkKmdfOption = 1;
    CHECK(wkLoad(&off, WKW120_SUPPLEMENT, &module) == 0 && wkHoldModule == 1 && !wk600Module);
    wkKmdfOption = 0;
    CHECK(holdSets == 2 && hookCalls == 1 && !wkMeThunks);
    CHECK(boundBind && boundHold && boundRelease && boundFree);
    if (!boundBind || !boundHold || !boundRelease || !boundFree) {
        wkFreeLibrary(0, module);
        imageLoader = holdExport = 0;
        wkImageLive = wkFreeHooked = wkEntryHooked = 0;
        return;
    }
    bind = (BIND)boundBind;
    hold = (HOLD)boundHold;
    release = (HOLD)boundRelease;
    freeOwed = (FREE_OWED)boundFree;

    /* Without a recognised free, the lookup and both binds take no reference. */
    image = mockOpen(12);
    listReads = lookups = 0;
    CHECK(!wkNtkernFreeKnown);
    CHECK(WkW120EntryAsked(mockHandle(image), ENTRY(12), ntkernAskNoFree + 5) == 0);
    CHECK(!wkNtkernFreeKnown && image->Loads == 1 && image->Refs == 1);
    token = image;
    CHECK(bind(ENTRY(12), 0, &token) == 0 && !token);
    token = image;
    CHECK(bind(ENTRY(12), 1, &token) == 0 && !token);
    token = image;
    CHECK(bind(NULL, 1, &token) == 0 && !token);
    CHECK(!listReads && !lookups && image->Loads == 1 && image->Refs == 1);
    CHECK(imageFreed(image) == 0);
    mockBalanced(image);

    /* P1: failed DriverEntry, with one queued callback. */
    image = mockOpen(0);
    CHECK(imageAsked(image) == 0);
    CHECK(wkNtkernFreeKnown && image->Refs == 2 && image->Loads == 2);
    CHECK(bind(ENTRY(0), 0, &first) == 0 && first && hold(first));
    CHECK(imageFreed(image) == 1 && image->Frees == 1 && !image->Unmaps);
    CHECK(release(first) && image->Refs == 1 && !image->Unmaps);
    CHECK(bind(ENTRY(0), 1, &token) == -2 && !token && !hold(first));
    dyingEntry = ENTRY(0);
    dyingToken = first;
    inspectFree = 1;
    freeOwed();
    inspectFree = 0;
    mockBalanced(image);

    /* P2/P3: an idle image unloads in the hook; a binding alone does not hold. */
    image = mockOpen(1);
    CHECK(imageAsked(image) == 0);
    CHECK(imageFreed(image) == 1 && image->Frees == 2);
    mockBalanced(image);
    image = mockOpen(2);
    CHECK(imageAsked(image) == 0);
    CHECK(bind(ENTRY(2), 1, &stale) == 0 && stale);
    CHECK(imageFreed(image) == 1 && !hold(stale));
    CHECK(bind(ENTRY(2), 1, &token) == -1 && !token);
    mockBalanced(image);

    /* P4: pre-unload and post-unload binds share the same live generation.
     * Releasing either hold first leaves the other free to queue again. */
    for (order = 0; order != 2; ++order) {
        image = mockOpen(3 + order);
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(3 + order), 0, &first) == 0 && hold(first));
        CHECK(hold(first));
        CHECK(imageFreed(image) == 1 && image->Refs == 1);
        CHECK(bind(ENTRY(3 + order), 0, &second) == 0 && hold(second));
        CHECK(!release(order ? second : first));
        CHECK(hold(second) && !release(second));
        CHECK(!release(first));
        freeOwed();
        CHECK(image->Refs == 1 && !image->Unmaps);
        CHECK(release(order ? first : second));
        CHECK(image->Refs == 1 && !image->Unmaps);
        freeOwed();
        mockBalanced(image);
    }

    /* P5: reuse the same table index for a different image. */
    image = mockOpen(5);
    CHECK(WkW120EntryAsked(mockHandle(image), ENTRY(2), ntkernAsk + 5) == 0);
    CHECK(bind(ENTRY(2), 0, &token) == 0 && token != stale);
    CHECK(((size_t)token & 255) == ((size_t)stale & 255) && !hold(stale));
    CHECK(imageFreed(image) == 1);
    mockBalanced(image);

    /* P6: refuse a duplicate while a hold still keeps the old image. */
    image = mockOpen(6);
    CHECK(imageAsked(image) == 0);
    CHECK(imageAsked(image) == 0 && image->Loads == 2);   /* repeat lookup with Base set */
    CHECK(bind(ENTRY(6), 0, &first) == 0 && first && hold(first));
    CHECK(imageFreed(image) == 1 && image->Refs == 1 && !image->Unmaps);
    CHECK(mockOpen(6) == image && image->Refs == 2);
    wkGuardLive = 1;
    CHECK(imageAsked(image) != 0 && image->Refs == 2 && image->Loads == 3);
    CHECK(!wkEntriesBusy && strstr(logBuf, "load of an image still held refused"));
    wkGuardLive = 0;
    CHECK(imageFreed(image) == 1 && image->Refs == 1 && !image->Unmaps);
    CHECK(bind(ENTRY(6), 0, &token) == 0 && token == first);
    CHECK(release(first) && image->Refs == 1 && !image->Unmaps);
    freeOwed();
    mockBalanced(image);
    CHECK(imageAsked(mockOpen(6)) == 0);                 /* the slot has retired */
    CHECK(imageFreed(image) == 1 && !image->Refs && image->Loads == image->Frees &&
          image->Unmaps == 2);

    /* Reload after the last hold, before the owed free is drained. */
    image = mockOpen(9);
    CHECK(imageAsked(image) == 0);
    CHECK(bind(ENTRY(9), 0, &first) == 0 && first && hold(first));
    CHECK(imageFreed(image) == 1 && release(first) && image->Refs == 1 && !image->Unmaps);
    CHECK(mockOpen(9) == image && image->Refs == 2);
    CHECK(imageAsked(image) != 0 && image->Refs == 2 && image->Loads == 3);
    CHECK(imageFreed(image) == 1 && image->Refs == 1 && !image->Unmaps);
    CHECK(bind(ENTRY(9), 0, &token) == -2 && !token);
    freeOwed();
    mockBalanced(image);

    /* Refuse an already held name before VXDLDR counts it
     * (record 0083, section 3.3). */
    {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        unsigned masks = 0;
        unsigned char otherCaller[sizeof(ntkernLoad)];
        args[0] = (unsigned long)(size_t)&loadedModule;
        memcpy(otherCaller, ntkernLoad, sizeof(otherCaller));
        otherCaller[10] = 0x0e;           /* a different service */

        image = mockOpen(13);
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(13), 0, &first) == 0 && first && hold(first));
        CHECK(imageFreed(image) == 1 && image->Refs == 1 && image->Loads == 2);
        logBuf[0] = 0;
        loadScanMasks = &masks;
        args[1] = (unsigned long)(size_t)"C:\\WINDOWS\\DrIvEr13.sYs";
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -11);
        args[1] = (unsigned long)(size_t)"DRIVER13.SYS";
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -11);
        args[1] = (unsigned long)(size_t)"X:driver13.sys";
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -11);
        args[1] = (unsigned long)(size_t)"WINDOWS/driver13.sys";
        CHECK(WkW120LoadHook(args, ntkernLoadLinked + 14) == -11);
        loadScanMasks = NULL;
        CHECK(!masks && !belowLoads && !loadedModule && image->Refs == 1 && image->Loads == 2);
        CHECK(strstr(logBuf, "WKW120: load of an image still held refused\r\n"));

        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, otherCaller + 14) == 0 && belowLoads == 1);
        CHECK(loadedModule == mockHandle(image) && image->Refs == 2 && !logBuf[0]);
        CHECK(imageFreed(image) == 1 && image->Refs == 1);

        loadedModule = 0;
        args[1] = (unsigned long)(size_t)"C:\\WINDOWS/driver14.sys";
        CHECK(WkW120LoadHook(args, ntkernLoadLinked + 14) == 0 && belowLoads == 2);
        other = &images[14];
        CHECK(!mutexHeld && loadedModule == mockHandle(other) && other->Refs == 1);
        CHECK(image->Refs == 1 && imageFreed(other) == 0);
        mockBalanced(other);

        CHECK(release(first));
        freeOwed();
        mockBalanced(image);
        loadedModule = 0;
        args[1] = (unsigned long)(size_t)"C:\\WINDOWS\\DrIvEr13.sYs";
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == 0 && belowLoads == 3);
        CHECK(!mutexHeld && loadedModule == mockHandle(image) && image->Refs == 1);
        CHECK(imageAsked(image) == 0 && image->Refs == 2);
        CHECK(bind(ENTRY(13), 0, &token) == 0 && token && token != first);
        CHECK(imageFreed(image) == 1 && !image->Refs && image->Loads == image->Frees &&
              image->Unmaps == 2);
    }

    /* Colons after the drive prefix are part of the name
     * (record 0083, section 3.3). */
    {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        unsigned calls = belowLoads;
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)"A:B:DRIVER15.SYS";

        image = mockOpen(15);
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(15), 0, &first) == 0 && first && hold(first));
        CHECK(imageFreed(image) == 1);
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -1 && belowLoads == calls + 1);
        CHECK(!loadedModule && image->Refs == 1);
        strcpy(image->Name, "B:DRIVER15.SYS");
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -11 && belowLoads == calls + 1);
        CHECK(!loadedModule && image->Refs == 1);
        CHECK(release(first));
        freeOwed();
        mockBalanced(image);
    }

    /* Both retail component caps apply before joining the key
     * (record 0083, section 3.3). */
    {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        unsigned calls = belowLoads, masks = 0;
        char path[530] = "X:\\DIR.VXD/";
        char *base = path + strlen(path);
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)path;

        image = mockOpen(16);
        memset(image->Name, 'A', 255);
        image->Name[255] = '.';
        memset(image->Name + 256, 'B', 254);
        image->Name[510] = 0;
        memset(base, 'a', 258);
        base[258] = '.';
        memset(base + 259, 'b', 258);
        base[517] = 0;
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(16), 0, &first) == 0 && first && hold(first));
        CHECK(imageFreed(image) == 1);
        CHECK(WkW120LoadModule2Below(args) == 0 && loadedModule == mockHandle(image));
        CHECK(imageFreed(image) == 1);
        loadedModule = 0;
        loadScanMasks = &masks;
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == -11 && belowLoads == calls + 1);
        loadScanMasks = NULL;
        CHECK(!masks && !loadedModule && image->Refs == 1);
        CHECK(release(first));
        freeOwed();
        mockBalanced(image);
    }

    /* Lose Base inside VXDLDR, before or after its duplicate count.
     * In the first order the last hold drains before the service returns
     * (record 0083, section 3.3). */
    for (order = 0; order < 2; ++order) {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        unsigned calls = belowLoads;
        unsigned index = 17 + order;
        char path[24];
        long result;
        sprintf(path, "driver%u.sys", index);
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)path;

        image = mockOpen(index);
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(index), 0, &first) == 0 && first && hold(first));
        belowHold = first;
        beforeBelowCount = order ? NULL : dropBaseBeforeCount;
        afterBelowCount = order ? dropBaseAfterCount : drainAfterCount;
        logBuf[0] = 0;
        result = WkW120LoadHook(args, ntkernLoad + 14);
        beforeBelowCount = afterBelowCount = NULL;
        if (!result) {
            CHECK(loadedModule == mockHandle(image) && imageAsked(image) != 0);
            (void)imageFreed(image);
        }
        CHECK(result == -11 && !mutexHeld && belowLoads == calls + 1);
        CHECK(loadedModule == mockHandle(image) && image->Loads == 3);
        CHECK(strstr(logBuf, "WKW120: load of an image still held refused\r\n"));

        if (order) {
            CHECK(image->Refs == 1 && !image->Unmaps);
            CHECK(bind(ENTRY(index), 0, &token) == 0 && token == first);
            CHECK(release(first));
            freeOwed();
        }
        mockBalanced(image);
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == 0 && belowLoads == calls + 2);
        CHECK(loadedModule == mockHandle(image) && image->Refs == 1);
        CHECK(imageAsked(image) == 0 && image->Refs == 2);
        CHECK(bind(ENTRY(index), 0, &token) == 0 && token && token != first);
        CHECK(imageFreed(image) == 1 && !image->Refs && image->Loads == image->Frees &&
              image->Unmaps == 2);
    }

    /* The reload can count a duplicate while Base is still set. If the
     * slot drains before the entry lookup, the record controls whether
     * INIT is still available (record 0083, section 3.3). */
    for (order = 0; order < 2; ++order) {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        unsigned index = 37 + order;
        char path[24];
        sprintf(path, "DRIVER%u.SYS", index);
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)path;

        image = mockOpen(index);
        CHECK(imageAsked(image) == 0);
        CHECK(bind(ENTRY(index), 0, &first) == 0 && first && hold(first));
        image->Record.Bytes[0x25] = 1;   /* InitCompleted dword, high bytes zero. */
        image->Record.Bytes[4] = order ? 3 : 1;
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == 0 && !logBuf[0]);
        CHECK(loadedModule == mockHandle(image) && image->Refs == 3);
        CHECK(imageFreed(image) == 2 && image->Refs == 2);
        CHECK(release(first));
        freeOwed();
        CHECK(image->Refs == 1 && !image->Unmaps && !hold(first));

        if (order) {
            CHECK(imageAsked(image) == 0 && !strstr(logBuf, "load of an image still held refused") && image->Refs == 2);
            CHECK(imageFreed(image) == 1);
        } else {
            CHECK(imageAsked(image) != 0 && image->Refs == 1);
            CHECK(strstr(logBuf, "WKW120: load of an image still held refused\r\n"));
            CHECK(imageFreed(image) == 0);
        }
        mockBalanced(image);
        image->Record.Bytes[0x25] = 0;
        image->Record.Bytes[4] = 0;
    }

    /* A full history can clear an unrelated load. An incomplete one
     * cannot rule out an overwritten retirement (record 0083, section 3.3). */
    for (belowRetirements = 16; belowRetirements <= 17; ++belowRetirements) {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)"DRIVER19.SYS";
        image = &images[19];
        logBuf[0] = 0;
        afterBelowCount = retireOtherImages;
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == (belowRetirements == 16 ? 0 : -11));
        afterBelowCount = NULL;
        CHECK(loadedModule == mockHandle(image) && !mutexHeld);
        if (belowRetirements == 16) {
            CHECK(image->Refs == 1 && !logBuf[0]);
            CHECK(imageFreed(image) == 0);
            mockBalanced(image);
        } else {
            CHECK(!image->Refs && image->Loads == image->Frees && image->Unmaps == 2);
            CHECK(strstr(logBuf, "image retirement history overflowed"));
        }
    }

    /* A different name can retire at the returned address during the
     * load (record 0083, section 3.3). */
    {
        unsigned long loadedModule = 0;
        unsigned long args[8] = {0};
        args[0] = (unsigned long)(size_t)&loadedModule;
        args[1] = (unsigned long)(size_t)"DRIVER19.SYS";
        image = &images[19];
        logBuf[0] = 0;
        afterBelowCount = retireDifferentName;
        CHECK(WkW120LoadHook(args, ntkernLoad + 14) == 0);
        afterBelowCount = NULL;
        CHECK(loadedModule == mockHandle(image) && !mutexHeld && image->Refs == 1 && !strstr(logBuf, "load of an image still held refused"));
        if (image->Refs) CHECK(imageFreed(image) == 0);
        CHECK(!image->Refs && image->Loads == image->Frees && image->Unmaps == 3);
    }

    /* P7: lazy lookup needs PASSIVE and a matching PELDR entry and handle. */
    listReads = lookups = 0;
    image = mockOpen(7);
    other = mockOpen(8);
    CHECK(bind(ENTRY(7), 0, &token) == -1 && !token);
    CHECK(!listReads && !lookups);
    CHECK(bind((char *)ENTRY(7) + 1, 1, &token) == -1 && !token && lookups == 1);
    wrongModule = other;
    CHECK(bind(ENTRY(7), 1, &token) == -1 && !token && other->Refs == 1 && other->Frees == 1);
    CHECK(strstr(logBuf, "reference returned a different module"));
    wrongModule = NULL;
    CHECK(bind(ENTRY(7), 1, &token) == 0 && hold(token) && image->Refs == 2);
    CHECK(imageFreed(image) == 1 && release(token));
    freeOwed();
    mockBalanced(image);
    CHECK(imageFreed(other) == 0);
    mockBalanced(other);

    /* P8: the guard window closes without affecting the base or a hold. */
    {
        static const unsigned char done[] = {
            0xff, 0x70, 4, 0xe8, 4, 0, 0, 0, 0x59, 0xc2, 4, 0,
            0xcd, 0x20, 0x10, 0x80, 0x27, 0
        };
        wkGuardLive = 1;
        image = mockOpen(10);
        CHECK(imageAsked(image) == 0);
        CHECK(wkEntriesBusy == 1 && image->Refs == 2);
        WkW120EntryCompleted(mockHandle(image), done + 8);
        CHECK(!wkEntriesBusy && image->Refs == 2 && imageFreed(image) == 1);
        mockBalanced(image);

        image = mockOpen(11);
        CHECK(imageAsked(image) == 0);
        CHECK(wkEntriesBusy == 1 && bind(ENTRY(11), 0, &first) == 0 && hold(first));
        CHECK(imageFreed(image) == 1 && !wkEntriesBusy && image->Refs == 1);
        CHECK(release(first));
        freeOwed();
        mockBalanced(image);
        wkGuardLive = 0;
    }

    /* P9: 256 slots, one warning, no loader reference or binding past it. */
    memset(images, 0, sizeof(images));
    logBuf[0] = 0;
    for (i = 0; i <= WK_IMAGE_SLOTS; ++i) CHECK(imageAsked(mockOpen(i)) == 0);
    image = &images[WK_IMAGE_SLOTS];
    CHECK(image->Loads == 1 && image->Refs == 1);
    CHECK(bind(ENTRY(WK_IMAGE_SLOTS), 0, &token) == -1 && !token);
    CHECK(bind(ENTRY(WK_IMAGE_SLOTS), 1, &token) == -1 && !token);
    CHECK(!strcmp(logBuf, "WKW120: image hold table full\r\n"));
    for (i = 0; i <= WK_IMAGE_SLOTS; ++i) {
        CHECK(imageFreed(&images[i]) == (i < WK_IMAGE_SLOTS ? 1 : 0));
        mockBalanced(&images[i]);
    }
    CHECK(!nonPe.Next && !maskDepth && !mutexHeld);
    imageLoader = holdExport = 0;
    wkHoldModule = 0;
    wkImageLive = wkFreeHooked = wkEntryHooked = wkLoadHooked = wkNtkernFreeKnown = 0;
}

/* The IoDeleteDevice guard: bound after the image hold and completion
 * hooks are in, refused without them or without
 * the exports; the guard is given only after the name is registered, and a
 * failed registration gives none. A window opens only when NTKERN's loader
 * asks for an entry (its caller's code compared) and closes as failed only
 * on NTKERN's free; the guard sets Flags bit 0 only for a driver whose image
 * is in a window and only when it was clear; the success of DriverEntry
 * clears what the guard set, a repeated lookup keeps it to clear, a failed
 * DriverEntry leaves it; a full table opens no window, so that load keeps
 * the system's behaviour. */
static void cngReset(void)
{
    wkCngTable = 0;
    cngAdds = cngOpens = cngMissingName = 0;
    cngResident = cngSystemFile = cngKitResident = 0;
    cngTableServes = 0;
    cngDetectorAnswer = -9;     /* PELDR: an undefined import */
    cngKitFile = 0x33;
    cngAddResult = 0;
    cngLoaded[0] = 0;
    frees = 0;
}

static void testCng(void)
{
    unsigned long args[8] = { 0 }, module = 0;
    unsigned i;

    fresh("C:\\WINDOWS");
    cngTest = 1;

    /* Only the 6.00 option serves it. */
    cngReset();
    wkAddCngAlias(0);
    wkAddCngAlias(1);
    CHECK(!cngOpens && !cngAdds);

    cngReset();
    wkAddCngAlias(2);
    CHECK(cngAdds == 1 && wkCngTable == 77 && !frees);
    CHECK(!strcmp(cngLoaded, "C:\\WINDOWS\\SYSTEM\\WKW120\\RDCCNG.SYS"));
    for (i = 0; i < 12; ++i) {
        CHECK(cngAddresses[i] == (void *)cngRegistered[i]);
        CHECK(!i || strcmp(cngRegistered[i - 1], cngRegistered[i]) < 0);
    }
    wkAddCngAlias(2);
    CHECK(cngAdds == 1);

    /* Someone else's cng.sys, resident or in a system folder, stays. */
    cngReset();
    cngResident = 5;
    wkAddCngAlias(2);
    CHECK(!cngOpens && !cngAdds && !wkCngTable);
    cngReset();
    cngKitResident = 7;
    wkAddCngAlias(2);
    CHECK(!cngOpens && !cngAdds && !wkCngTable);
    cngReset();
    cngSystemFile = 6;
    wkAddCngAlias(2);
    CHECK(cngOpens == 1 && !cngAdds && !wkCngTable && frees == 1);

    /* Another VxD's table serving even one of the names keeps it: ours,
     * registered later, would win that name from it. */
    for (i = 0; i < 12; ++i) {
        cngReset();
        cngTableServes = 1u << i;
        wkAddCngAlias(2);
        CHECK(!cngAdds && !wkCngTable && frees == 1);
    }

    /* No table under cng.sys at all: PELDR names the library instead. */
    cngReset();
    cngDetectorAnswer = -12;
    wkAddCngAlias(2);
    CHECK(cngAdds == 1 && wkCngTable == 77);
    /* A detector that cannot be read says nothing: nothing is registered. */
    cngReset();
    cngDetectorAnswer = -3;
    logBuf[0] = 0;
    wkAddCngAlias(2);
    CHECK(!cngAdds && !wkCngTable && strstr(logBuf, "could not be ruled out"));

    cngReset();
    cngKitFile = 0;
    wkAddCngAlias(2);
    CHECK(!cngAdds && !wkCngTable && !frees);
    cngReset();
    cngMissingName = 1;
    wkAddCngAlias(2);
    CHECK(!cngAdds && !wkCngTable && frees == 1);
    cngReset();
    cngAddResult = -1;
    wkAddCngAlias(2);
    CHECK(cngAdds == 1 && !wkCngTable && frees == 1);
    cngTest = 0;

    /* A load PELDR refused for an import: it names the library and the
     * import in the buffers the hook gives where the caller gives none. */
    args[0] = (unsigned long)&module;
    cngBelow = 1;
    cngBelowResult = WKW120_PELDR_UNDEFINEDIMPORT;
    cngBelowLibrary = "CNG.sys";
    cngBelowImport = "BCryptGenRandom";
    wkCngTable = 77;
    logBuf[0] = 0;
    CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT);
    CHECK(cngBelowGot[3] >= 32 && cngBelowGot[4] && cngBelowGot[5] >= 32 && cngBelowGot[6]);
    CHECK(strstr(logBuf, "cng.sys BCryptGenRandom is not served by RDCCNG.SYS"));
    CHECK(!args[3] && !args[4] && !args[5] && !args[6]);

    /* The caller's own buffers take what PELDR writes; PELDR itself is given
     * buffers of the hook's, so theirs are as they left them while it runs. */
    {
        static char library[64], import[64];
        args[3] = sizeof(library);
        args[4] = (unsigned long)library;
        args[5] = sizeof(import);
        args[6] = (unsigned long)import;
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT);
        CHECK(cngBelowGot[4] != (unsigned long)library && cngBelowGot[6] != (unsigned long)import);
        CHECK(cngBelowGot[3] == sizeof(library) && cngBelowGot[5] == sizeof(import));
        CHECK(!strcmp(import, "BCryptGenRandom") && strstr(logBuf, "BCryptGenRandom"));
        args[3] = args[4] = args[5] = args[6] = 0;
    }

    /* A name that does not end within the caller's buffer is not printed,
     * nor is one an earlier load left there, and a library buffer too short
     * for cng.sys is not compared. */
    {
        static char library[64], import[16];
        args[3] = sizeof(library);
        args[4] = (unsigned long)library;
        args[5] = 8;
        args[6] = (unsigned long)import;
        memcpy(import, "BCryptGenRandom", sizeof(import));
        cngBelowImport = "BCryptGenRandom";     /* too long for 8: left as it was */
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT && !strstr(logBuf, "cng.sys"));
        memcpy(import, "BCryptX", 8);           /* fits, but not this load's */
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT && !strstr(logBuf, "cng.sys"));
        args[3] = 4;
        args[5] = sizeof(import);
        memcpy(library, "cng.sys", 8);
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT && !strstr(logBuf, "cng.sys"));
        args[3] = args[4] = args[5] = args[6] = 0;
    }

    /* Where PELDR writes nothing, the caller's buffers are as it left them,
     * whether the load succeeds or fails. */
    {
        static const long answers[] = { 0, -3, WKW120_PELDR_UNDEFINEDIMPORT };
        static char library[64], import[64];
        args[3] = sizeof(library);
        args[4] = (unsigned long)library;
        args[5] = sizeof(import);
        args[6] = (unsigned long)import;
        cngBelowSilent = 1;
        for (i = 0; i < 3; ++i) {
            strcpy(library, "cng.sys");
            strcpy(import, "BCryptStale");
            cngBelowResult = answers[i];
            logBuf[0] = 0;
            CHECK(WkW120LoadHook(args, 0) == answers[i] && !strstr(logBuf, "cng.sys"));
            CHECK(!strcmp(library, "cng.sys") && !strcmp(import, "BCryptStale"));
        }
        cngBelowSilent = 0;
        cngBelowResult = WKW120_PELDR_UNDEFINEDIMPORT;
        args[3] = args[4] = args[5] = args[6] = 0;
    }

    {
        static char library[200], import[64], shared[64];
        args[3] = sizeof(library);
        args[4] = (unsigned long)library;
        args[5] = sizeof(import);
        args[6] = (unsigned long)import;
        strcpy(library, "cng.sys");
        strcpy(import, "BCryptStale");
        cngBelowWatch[0] = library; cngBelowWatched[0] = "cng.sys";
        cngBelowWatch[1] = import; cngBelowWatched[1] = "BCryptStale";
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT);
        CHECK(cngBelowGot[3] == 128);       /* a larger buffer is given as the hook's */
        CHECK(!strcmp(import, "BCryptGenRandom"));
        cngBelowWatch[0] = cngBelowWatch[1] = 0;

        /* One buffer for both names, and PELDR names the library alone: that
         * name is not read as the import's. */
        args[3] = args[5] = sizeof(shared);
        args[4] = args[6] = (unsigned long)shared;
        shared[0] = 0;
        cngBelowLibraryOnly = 1;
        logBuf[0] = 0;
        CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT);
        CHECK(!strcmp(shared, "CNG.sys") && !strstr(logBuf, "is not served"));
        cngBelowLibraryOnly = 0;
        args[3] = args[4] = args[5] = args[6] = 0;
    }

    /* Another module's name, another answer, or no table: nothing said. */
    cngBelowLibrary = "ntoskrnl.exe";
    logBuf[0] = 0;
    CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT && !strstr(logBuf, "cng.sys"));
    cngBelowLibrary = "cng.sys";
    cngBelowResult = -3;
    CHECK(WkW120LoadHook(args, 0) == -3 && !strstr(logBuf, "cng.sys"));
    cngBelowResult = WKW120_PELDR_UNDEFINEDIMPORT;
    wkCngTable = 0;
    CHECK(WkW120LoadHook(args, 0) == WKW120_PELDR_UNDEFINEDIMPORT);
    CHECK(!cngBelowGot[4] && !strstr(logBuf, "cng.sys"));
    cngBelow = 0;
}

static void testDeleteGuard(void)
{
    typedef void (WKW120_STDCALL *GUARD)(void *);
    GUARD guard;
    unsigned long module = 0, *flags;
    int option = 1, i;
    static unsigned char driver[0x40], other[0x40];
    static unsigned char record[0x20];
    /* NTKERN's callers: the entry lookup (98 SE 0x1f4a1, Me 0x216b3) and the
     * free (SE 0x1f1c9), each with the return address after the call. The
     * call's target, the VxDJmp thunk, follows the code here (rel32 7): as
     * VMM leaves it after its first use (jmp [address]) or before it.
     * The lookup arrays leave the free routine area zeroed. */
    static unsigned char seAsk[12 + 0x12 + 19] = { 0xe8, 0x07, 0x00, 0x00, 0x00, 0x59, 0x89, 0x46, 0x0c, 0x8b, 0x46, 0x0c,
                                     0xff, 0x25, 0x78, 0x56, 0x34, 0x12 };
    static unsigned char meAsk[sizeof(seAsk)] = { 0xe8, 0x07, 0x00, 0x00, 0x00, 0x85, 0xc0, 0x59, 0x89, 0x46, 0x0c, 0x75,
                                     0xcd, 0x20, 0x0a, 0x80, 0x27, 0x00 };
    static unsigned char badAsk[] = { 0xe8, 0x07, 0x00, 0x00, 0x00, 0x59, 0x89, 0x46, 0x0c, 0x8b, 0x46, 0x0c,
                                      0xcd, 0x20, 0x0b, 0x80, 0x27, 0x00 };
    static unsigned char badFree[] = { 0x6a, 0x00, 0xff, 0x75, 0x08, 0xcd, 0x20, 0x0f, 0x00, 0x27, 0x00,
                                       0x83, 0xc4, 0x08, 0xc9, 0xc3 };
    static unsigned char jumpFree[] = { 0x6a, 0x00, 0xff, 0x75, 0x08, 0xff, 0x25, 0x78, 0x56, 0x34, 0x12,
                                        0x83, 0xc4, 0x08, 0xc9, 0xc3 };
    static unsigned char fixedFree[] = { 0x6a, 0x00, 0xff, 0x75, 0x08, 0xff, 0x15, 0x78, 0x56, 0x34, 0x12,
                                         0x83, 0xc4, 0x08, 0xc9, 0xc3 };
    static unsigned char seFree[] = { 0x6a, 0x00, 0xff, 0x75, 0x08, 0xcd, 0x20, 0x0e, 0x00, 0x27, 0x00,
                                      0x83, 0xc4, 0x08, 0xc9, 0xc3 };
    static unsigned char notAsk[] = { 0xe8, 0, 0, 0, 0, 0x59, 0x89, 0x46, 0x0d, 0, 0, 0 };
    static unsigned char notCall[] = { 0x90, 0, 0, 0, 0, 0x59, 0x89, 0x46, 0x0c, 0, 0, 0 };
    static unsigned char notFree[] = { 0x6a, 0x01, 0xff, 0x75, 0x08, 0xcd, 0x20, 0x0e, 0x00, 0x27, 0x00,
                                       0x83, 0xc4, 0x08, 0xc9, 0xc3 };
    /* The completion (98 SE 0x873a, Me 0x9ad8), the return address after the call. */
    static unsigned char seDone[] = { 0x85, 0xc0, 0x74, 0x09, 0xff, 0x70, 0x04, 0xe8, 4, 0, 0, 0, 0x59, 0xc2, 0x04, 0x00,
                                      0xcd, 0x20, 0x10, 0x80, 0x27, 0x00 };
    static unsigned char meDone[] = { 0xff, 0x70, 0x04, 0x80, 0x48, 0x10, 0x02, 0xe8, 4, 0, 0, 0, 0x59, 0xc2, 0x04, 0x00,
                                      0xff, 0x25, 0x78, 0x56, 0x34, 0x12 };
    static unsigned char badDone[] = { 0x85, 0xc0, 0x74, 0x09, 0xff, 0x70, 0x04, 0xe8, 4, 0, 0, 0, 0x59, 0xc2, 0x04, 0x00,
                                       0xcd, 0x20, 0x10, 0x00, 0x27, 0x00 };
    static unsigned char notDone[] = { 0x85, 0xc0, 0x74, 0x09, 0xff, 0x71, 0x04, 0xe8, 0, 0, 0, 0, 0x59, 0xc2, 0x04, 0x00 };
    const unsigned char *ask = seAsk + 5, *meCaller = meAsk + 5, *freed = seFree + 11, *done = seDone + 12;
    unsigned char *thunk = record + 0x11;
    unsigned long low = (unsigned long)(size_t)record & 0xffffffffUL, meEntry = (unsigned long)(size_t)ENTRY(5);

    fresh("C:\\WIN98");
    holdExport = 1;
    hookAnswer = 0;
    guardExport = 0;
    wkHoldModule = 0;
    wkFreeHooked = 0;
    CHECK(wkLoad(&option, "WKW120.SYS", &module) == 0 && wkHoldModule == 1);
    guardExport = 1;
    wkBindDeleteGuard();                                       /* no free hook: nothing */
    CHECK(!completedHooks && !guardSets && !guardAdds);
    hookAnswer = 1;
    CHECK(wkHookImageHold());
    CHECK(wkLoad(&option, WKW120_SUPPLEMENT, &module) == 0 && boundBind);
    CHECK(wkFreeHooked && wkEntryHooked);
    guardExport = 0;
    wkBindDeleteGuard();                                       /* no export: nothing */
    CHECK(!completedHooks && !guardSets && !guardAdds);
    guardExport = 1;
    completedHookAnswer = 0;
    wkBindDeleteGuard();
    CHECK(completedHooks == 1 && wkEntryHooked && !guardSets && strstr(logBuf, "VXDLDR hook refused"));
    completedHookAnswer = 1;
    guardAddAnswer = -10;
    wkBindDeleteGuard();
    CHECK(guardAdds == 1 && !guardSets && !boundGuard && !wkDeleteTable && !wkGuardLive &&
          strstr(logBuf, "guard registration failed"));
    wkImageLive = 0;                                          /* synthetic guard-only handles */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);           /* not live: no window */
    wkImageLive = 1;
    CHECK(!wkEntriesBusy);
    guardAddAnswer = 0;
    wkBindDeleteGuard();
    CHECK(guardAdds == 2 && guardSets == 1 && boundGuard && wkDeleteTable == guardTable && wkGuardLive &&
          strstr(logBuf, "IoDeleteDevice guard registered"));
    wkBindDeleteGuard();                                       /* once */
    CHECK(guardAdds == 2 && guardSets == 1);
    guard = (GUARD)boundGuard;
    wkImageLive = 0;                                          /* synthetic guard-only handles */

    flags = (unsigned long *)(driver + 8);
    *(void **)(driver + 0x2c) = ENTRY(0);
    *(void **)(other + 0x2c) = ENTRY(1);
    /* No window: the system's behaviour. */
    guard(driver);
    CHECK(*flags == 0 && !wkEntriesBusy);
    /* Lookups by others open nothing. */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), notAsk + 5) == 0);
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), notCall + 5) == 0);
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), badAsk + 5) == 0);     /* calls another service */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), NULL) == 0);
    CHECK(!wkEntriesBusy);
    /* DriverEntry runs: the flag is set once and cleared at its success. */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    CHECK(wkEntriesBusy == 1);
    guard(other);                                              /* another image */
    CHECK(*(unsigned long *)(other + 8) == 0);
    *flags = 0x10;
    guard(driver);
    guard(driver);
    CHECK(*flags == 0x11);
    WkW120EntryCompleted(0x52, done);                          /* another image's success */
    CHECK(*flags == 0x11 && wkEntriesBusy == 1);
    WkW120EntryCompleted(0x51, notDone + 12);                  /* not NTKERN's completion */
    WkW120EntryCompleted(0x51, badDone + 12);                  /* a VxDCall, not the VxDJmp */
    WkW120EntryCompleted(0x51, NULL);
    CHECK(*flags == 0x11 && wkEntriesBusy == 1);
    WkW120EntryCompleted(0x51, done);
    CHECK(*flags == 0x10 && !wkEntriesBusy);
    guard(driver);                                             /* loaded: as the system */
    CHECK(*flags == 0x10);
    /* A flag the system set is not the guard's to clear. */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    *flags = 0x11;
    guard(driver);
    WkW120EntryCompleted(0x51, done);
    CHECK(*flags == 0x11 && !wkEntriesBusy);
    /* DriverEntry fails: NTKERN's free ends the window, the flag stays;
     * another caller's free of the image does not end it. */
    *flags = 0;
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    guard(driver);
    CHECK(!WkW120EntryFreed(0x51, notFree + 11));
    CHECK(!WkW120EntryFreed(0x51, badFree + 11));              /* another service */
    CHECK(!WkW120EntryFreed(0x51, jumpFree + 11));             /* a jump, not a call */
    CHECK(!WkW120EntryFreed(0x51, NULL));
    CHECK(*flags == 1 && wkEntriesBusy == 1);
    CHECK(!WkW120EntryFreed(0x52, freed));                     /* another image */
    CHECK(wkEntriesBusy == 1);
    CHECK(WkW120EntryFreed(0x51, freed) == 1);                 /* the window's free */
    CHECK(*flags == 1 && !wkEntriesBusy);
    CHECK(!WkW120EntryFreed(0x51, freed));                     /* no window left */
    WkW120EntryCompleted(0x51, done);
    CHECK(*flags == 1);
    /* The free's VxDCall as VMM leaves it after its first use. */
    *flags = 0;
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    guard(driver);
    CHECK(WkW120EntryFreed(0x51, fixedFree + 11) == 1);
    CHECK(*flags == 1 && !wkEntriesBusy);
    /* An entry asked again keeps its window and the driver to clear. */
    *flags = 0;
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    guard(driver);
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    CHECK(wkEntriesBusy == 1);
    WkW120EntryCompleted(0x51, done);
    CHECK(*flags == 0 && !wkEntriesBusy);
    /* A different module at the same entry drops the earlier driver. */
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    guard(driver);
    CHECK(*flags == 1);
    CHECK(WkW120EntryAsked(0x52, ENTRY(0), ask) == 0);
    CHECK(wkEntriesBusy == 1);
    wkEntryClose(0x52, 1);
    CHECK(*flags == 1 && !wkEntriesBusy);
    /* Nothing asked: no window. */
    CHECK(WkW120EntryAsked(0, ENTRY(0), ask) == 0);
    CHECK(WkW120EntryAsked(0x51, NULL, ask) == 0);
    CHECK(!wkEntriesBusy);
    /* Me: its lookup's caller, and DriverInit the record's thunk, named by
     * the record's entry. */
    for (i = 0; i < 4; ++i) {
        record[0xc + i] = (unsigned char)(meEntry >> (8 * i));
        thunk[1 + i] = (unsigned char)(low >> (8 * i));
    }
    thunk[0] = 0x68;
    thunk[5] = 0x68;
    thunk[10] = 0xc3;
    wkMeThunks = 1;
    *flags = 0;
    *(void **)(driver + 0x2c) = thunk;
    CHECK(WkW120EntryAsked(0x56, ENTRY(5), meCaller) == 0);
    guard(driver);
    CHECK(*flags == 1);
    WkW120EntryCompleted(0x56, meDone + 12);
    CHECK(*flags == 0 && !wkEntriesBusy);
    wkMeThunks = 0;
    *(void **)(driver + 0x2c) = ENTRY(0);
    /* A full table: the next load opens no window and is not guarded. */
    for (i = 0; i < WK_ENTRY_SLOTS; ++i)
        CHECK(WkW120EntryAsked(0x60 + i, ENTRY(10 + i), ask) == 0);
    CHECK(wkEntriesBusy == WK_ENTRY_SLOTS);
    CHECK(WkW120EntryAsked(0x51, ENTRY(0), ask) == 0);
    CHECK(wkEntriesBusy == WK_ENTRY_SLOTS && strstr(logBuf, "load window table full"));
    guard(driver);
    CHECK(*flags == 0);
    for (i = 0; i < WK_ENTRY_SLOTS; ++i)
        WkW120EntryCompleted(0x60 + i, done);
    CHECK(!wkEntriesBusy && !maskDepth);
    guardExport = 0;
    holdExport = 0;
    wkHoldModule = 0;
    wkDeleteTable = 0;
    wkGuardLive = 0;
    wkFreeHooked = 0;
    boundGuard = 0;
}

static void resetPlatformPower(void)
{
    wk600Module = 1;
    wk600Notify = NULL;
    wk600PowerState = WK600_POWER_UNTRIED;
    powerAvailable = powerChecks = powerRegistrations = platformSets = 0;
    powerResult = 0;
    powerNotifies = 0;
    powerHandler = NULL;
    logBuf[0] = 0;
}

static void testPlatformPower(void)
{
    WkW600DestroyThread(17);
    CHECK(!threadNotifies);
    WkW120VxdInitComplete();
    CHECK(powerChecks == 0 && powerRegistrations == 0);

    resetPlatformPower();
    wk600SetPlatform();
    CHECK(platformSets == 1 && powerChecks == 1 && powerRegistrations == 0);
    CHECK(strstr(logBuf, "6.00 VPOWERD registration service unavailable\r\n"));
    WkW600DestroyThread(17);
    CHECK(threadNotifies == 1 && notifiedThread == 17);
    CHECK(strstr(logBuf, "6.00 Destroy_Thread notify\r\n"));
    logBuf[0] = 0;
    WkW600DestroyThread(21);
    CHECK(threadNotifies == 2 && notifiedThread == 21 && !logBuf[0]);

    powerAvailable = 1;
    WkW120VxdInitComplete();
    CHECK(platformSets == 1 && powerChecks == 2 && powerRegistrations == 1);
    CHECK(strstr(logBuf, "6.00 power handler retry at Init_Complete\r\n"));
    CHECK(strstr(logBuf, "6.00 power handler registered\r\n"));
    WkW120VxdInitComplete();
    CHECK(powerChecks == 2 && powerRegistrations == 1);
    CHECK(powerHandler != NULL);
    if (powerHandler) {
        CHECK(powerHandler(2, 0) == 0 && powerHandler(5, 0) == 0);
        CHECK(powerNotifies == 2);
        CHECK(wkFreeLibrary(0, 1) == 0);
        CHECK(powerHandler(2, 0) == 0 && powerHandler(5, 0) == 0);
        CHECK(powerNotifies == 2);
    }

    resetPlatformPower();
    wk600SetPlatform();
    CHECK(wk600PowerState == WK600_POWER_RETRY);
    CHECK(wkFreeLibrary(0, 1) == 0);
    CHECK(!wk600Module && !wk600Notify && wk600PowerState == WK600_POWER_DONE);
    powerAvailable = 1;
    WkW120VxdInitComplete();
    CHECK(powerChecks == 1 && powerRegistrations == 0);

    resetPlatformPower();
    wk600SetPlatform();
    wk600Notify = NULL;
    powerAvailable = 1;
    WkW120VxdInitComplete();
    CHECK(powerChecks == 1 && powerRegistrations == 0);

    resetPlatformPower();
    wk600SetPlatform();
    WkW120VxdInitComplete();
    CHECK(powerChecks == 2 && powerRegistrations == 0);
    powerAvailable = 1;
    WkW120VxdInitComplete();
    CHECK(powerChecks == 2 && powerRegistrations == 0);

    resetPlatformPower();
    powerAvailable = 1;
    wk600SetPlatform();
    CHECK(powerChecks == 1 && powerRegistrations == 1);
    WkW120VxdInitComplete();
    CHECK(powerChecks == 1 && powerRegistrations == 1);

    resetPlatformPower();
    powerAvailable = 1;
    powerResult = 1;
    wk600SetPlatform();
    CHECK(strstr(logBuf, "VPOWERD power handler registration failed\r\n"));
    WkW120VxdInitComplete();
    CHECK(powerChecks == 1 && powerRegistrations == 1);
}

/* SE and Me: the system's exported pair is taken when FE's private one is
 * not identified; neither half alone (record 0109, section 4). */
static void platformCriticalExports(void)
{
    static const WKW120_NAME pair[] = {
        { "KeEnterCriticalRegion", 104, 64, 1 },
        { "KeLeaveCriticalRegion", 105, 64, 0 },
    };
    static const WKW120_ENTRY entries[] = {
        { "hal.dll", "WKW120.SYS", "WkW120Initialize", pair, 2 },
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", pair, 2 },
    };
    fresh("C:\\WINDOWS");
    for (criticalExports = 0; criticalExports <= 2; ++criticalExports) {
        memset(&seenPlatform, 0, sizeof(seenPlatform));
        platformSets = 0;
        wkSetPlatform98From(77, entries, 2, 1, 1);
        CHECK(platformSets == 1);
        if (criticalExports == 2)
            CHECK(seenPlatform.EnterCritical == nativeEnterCritical &&
                  seenPlatform.LeaveCritical == nativeLeaveCritical);
        else
            CHECK(!seenPlatform.EnterCritical && !seenPlatform.LeaveCritical);
    }
    criticalExports = 0;
    /* No list entry for the pair: nothing is read and nothing bound. */
    memset(&seenPlatform, 0, sizeof(seenPlatform));
    criticalExports = 2;
    loads = 0;
    wkSetPlatform98From(77, entries, 1, 1, 1);
    CHECK(!seenPlatform.EnterCritical && !seenPlatform.LeaveCritical && loads == 0);
    criticalExports = 0;
    fresh(NULL);
}

static void kmdfImageTests(void)
{
    static const char path[] = "C:\\Kit\\KMDF\\B\\wdfldr.sys";
    WKW120_KMDF_IMAGE image = { 0, 0 };
    size_t base = 0xc29c7ac0UL, entry = base + 0xb03e;
    firstPage = base >> 12;
    lastPage = (base + 0x12000 - 1) >> 12;
    wkKmdfImages[0].EntryRva = 0xb03e;
    wkKmdfImages[0].Size = 0x12000;
    wkKmdfImages[1].EntryRva = 0x1100;
    wkKmdfImages[1].Size = 0x4000;
    /* The own route's file layout: here one range over each whole image. */
    wkKmdfLayouts[0].Layout.Count = wkKmdfLayouts[1].Layout.Count = 1;
    wkKmdfLayouts[0].Layout.Ranges[0].Rva = wkKmdfLayouts[1].Layout.Ranges[0].Rva = 0;
    wkKmdfLayouts[0].Layout.Ranges[0].Size = 0x12000;
    wkKmdfLayouts[1].Layout.Ranges[0].Size = 0x4000;
    wkKmdfLayouts[0].Valid = wkKmdfLayouts[1].Valid = 1;
    logBuf[0] = 0;
    WkLogClear();

    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == 0);
    CHECK(image.EntryRva == 0xb03e && image.Size == 0x12000);
    CHECK(pageQueries == 19 && lastQuery == lastPage && !interruptsMasked);
    CHECK(!strcmp(logBuf, "WKW120: KMDF image C:\\Kit\\KMDF\\B\\wdfldr.sys base 0xC29C7AC0 size 0x00012000\r\n"));
    checkRingLine("WKW120: KMDF image wdfldr.sys size 0x00012000\r\n");

    pageQueries = 0;
    logBuf[0] = 0;
    WkLogClear();
    CHECK(wkValidateKmdfImage(1, "C:\\Kit\\KMDF\\B\\wdf01000.sys", (void *)(base + 0x1100), &image) == 0);
    CHECK(!strcmp(logBuf, "WKW120: KMDF image C:\\Kit\\KMDF\\B\\wdf01000.sys base 0xC29C7AC0 size 0x00004000\r\n"));
    checkRingLine("WKW120: KMDF image wdf01000.sys size 0x00004000\r\n");
    CHECK(image.EntryRva == 0x1100 && image.Size == 0x4000 && pageQueries == 5);

    pageQueries = 0;
    absentPage = firstPage + 1;
    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 2 && !interruptsMasked);
    CHECK(strstr(logBuf, "WKW120: KMDF invalid mapped image C:\\Kit\\KMDF\\B\\wdfldr.sys\r\n") != NULL);
    absentPage = 0;

    /* An image with no layout is not one the own route loaded: refused
     * before any page is looked at (record 0180, section 3.2). */
    pageQueries = 0;
    logBuf[0] = 0;
    wkKmdfLayouts[0].Valid = 0;
    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 0 && !interruptsMasked);
    CHECK(strstr(logBuf, "WKW120: KMDF invalid mapped image C:\\Kit\\KMDF\\B\\wdfldr.sys\r\n") != NULL);
    wkKmdfLayouts[0].Valid = 1;

    pageQueries = 0;
    queryFails = 1;
    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 1 && !interruptsMasked);
    queryFails = 0;

    pageQueries = 0;
    CHECK(wkValidateKmdfImage(0, path, (void *)(size_t)0xb03d, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(wkValidateKmdfImage(0, path, (void *)(size_t)0xffffb03eUL, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 0);

    wkKmdfImages[0].Size = 64UL * 1024 * 1024 + 1;
    logBuf[0] = 0;
    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 0);
    CHECK(strstr(logBuf, "image metadata missing or invalid") != NULL);
    pageQueries = 0;
    wkKmdfImages[0].Size = 0x12000;

    base = 0xfffee000UL;
    entry = base + 0xb03e;
    firstPage = base >> 12;
    lastPage = 0xfffffUL;
    CHECK(wkValidateKmdfImage(0, path, (void *)entry, &image) == 0);
    CHECK(pageQueries == 18 && lastQuery == lastPage && !interruptsMasked);
    pageQueries = 0;
    CHECK(wkValidateKmdfImage(0, path, (void *)(entry + 1), &image) == WKW120_KMDF_BAD_IMAGE);
    CHECK(pageQueries == 0);
    wkKmdfLayouts[0].Valid = wkKmdfLayouts[1].Valid = 0;
}

enum {
    KMDF_TEST_NT = 0x80,
    KMDF_TEST_OPT = KMDF_TEST_NT + WK_PE_NT_OPTIONAL,
    KMDF_TEST_OPT_SIZE = 0xe0,
    KMDF_TEST_SECTIONS = KMDF_TEST_OPT + KMDF_TEST_OPT_SIZE
};

static void kmdfPeField(unsigned char *bytes, unsigned offset, unsigned width, unsigned long value)
{
    unsigned i;
    for (i = 0; i < width; ++i) {
        bytes[offset + i] = (unsigned char)value;
        value >>= 8;
    }
}

static void kmdfPeHeader(unsigned char *bytes, unsigned count, unsigned long entry,
    unsigned long size, unsigned long exportRva, unsigned long exportSize)
{
    kmdfPeField(bytes, 0, 2, 0x5a4d);
    kmdfPeField(bytes, WK_PE_DOS_LFANEW, 4, KMDF_TEST_NT);
    kmdfPeField(bytes, KMDF_TEST_NT, 4, 0x4550);
    kmdfPeField(bytes, KMDF_TEST_NT + WK_PE_NT_MACHINE, 2, 0x14c);
    kmdfPeField(bytes, KMDF_TEST_NT + WK_PE_NT_SECTION_COUNT, 2, count);
    kmdfPeField(bytes, KMDF_TEST_NT + WK_PE_NT_OPTIONAL_SIZE, 2, KMDF_TEST_OPT_SIZE);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_MAGIC, 2, 0x10b);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_ENTRY, 4, entry);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_IMAGE_SIZE, 4, size);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_DIRECTORY_COUNT, 4, 16);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_EXPORT_RVA, 4, exportRva);
    kmdfPeField(bytes, KMDF_TEST_OPT + WK_PE_OPT_EXPORT_SIZE, 4, exportSize);
}

static void kmdfPeSection(unsigned char *bytes, unsigned index, const char *name,
    unsigned long rva, unsigned long size, unsigned long rawSize, unsigned long flags)
{
    unsigned char *section = bytes + KMDF_TEST_SECTIONS + index * WK_PE_SECTION_BYTES;
    memcpy(section, name, strlen(name));
    kmdfPeField(section, WK_PE_SEC_RVA, 4, rva);
    kmdfPeField(section, WK_PE_SEC_VIRTUAL_SIZE, 4, size);
    kmdfPeField(section, WK_PE_SEC_RAW_SIZE, 4, rawSize);
    kmdfPeField(section, WK_PE_SEC_RAW_OFFSET, 4, rawSize ? rva : 0);
    kmdfPeField(section, WK_PE_SEC_FLAGS, 4, flags);
}

static void kmdfOwnPeFile(unsigned framework)
{
    memset(r0Bytes, 0, sizeof(r0Bytes));
    kmdfPeHeader(r0Bytes, 4, KMDF_TEST_ENTRY + framework, KMDF_TEST_IMAGE_SIZE, 0x6000, 0x149);
    kmdfPeSection(r0Bytes, 0, ".text", 0x1000, 0xf81, 0x1000, 0x60000020);
    kmdfPeSection(r0Bytes, 1, "INIT", 0x4000, 0x100, 0x200, 0xe2000020);
    kmdfPeSection(r0Bytes, 2, ".edata", 0x6000, 0, 0x200, 0x40000040);
    kmdfPeSection(r0Bytes, 3, ".reloc", 0x7000, 0x2000, 0x2000, 0x42000040);
}

static void kmdfImageFileLayoutTests(void)
{
    static unsigned char bytes[0x66000 + 1];
    WK_WDF_IMAGE_LAYOUT layout = { 0 };
    unsigned i, j;
    /* Section tables of the own PELDR builds with zero-filled section data. */
    static const struct {
        unsigned long Entry, Size, ExportRva, ExportSize;
        struct {
            const char *Name;
            unsigned long Rva, Size, RawSize, Flags;
        } Sections[6];
    } images[] = {
        { 0x4bf70, 0x66000, 0, 0, {
            { ".text",    0x01000, 0x5119c, 0x52000, 0x68000020 },
            { ".rdata",   0x53000,  0x69d4,  0x7000, 0x48000040 },
            { ".data",    0x5a000,  0x164c,  0x2000, 0xc8000040 },
            { "PAGEWdfV", 0x5c000,  0x32f1,  0x4000, 0x60000020 },
            { "INIT",     0x60000,  0x1056,  0x2000, 0xe2000020 },
            { ".reloc",   0x62000,  0x3e00,  0x4000, 0x42000040 }
        } },
        { 0x3467, 0x9000, 0x6000, 0x149, {
            { ".text",  0x1000, 0x2488, 0x3000, 0x68000020 },
            { ".rdata", 0x4000,   0xac, 0x1000, 0x48000040 },
            { ".data",  0x5000,  0x9a0, 0x1000, 0xc8000040 },
            { ".edata", 0x6000,  0x149, 0x1000, 0x40000040 },
            { "INIT",   0x7000,  0x1dc, 0x1000, 0xe2000020 },
            { ".reloc", 0x8000,  0x1d4, 0x1000, 0x42000040 }
        } }
    };

    for (i = 0; i < sizeof(images) / sizeof(images[0]); ++i) {
        unsigned lastSection = KMDF_TEST_SECTIONS + 5 * WK_PE_SECTION_BYTES;

        memset(bytes, 0, sizeof(bytes));
        kmdfPeHeader(bytes, 6, images[i].Entry, images[i].Size, images[i].ExportRva, images[i].ExportSize);
        for (j = 0; j < 6; ++j)
            kmdfPeSection(bytes, j, images[i].Sections[j].Name, images[i].Sections[j].Rva,
                          images[i].Sections[j].Size, images[i].Sections[j].RawSize, images[i].Sections[j].Flags);
        CHECK(WkWdfImageFileLayout(bytes, images[i].Size, images[i].Entry, images[i].Size, &layout));
        CHECK(layout.Count == 4);
        for (j = 0; j < 4; ++j)
            CHECK(layout.Ranges[j].Rva == images[i].Sections[j].Rva &&
                  layout.Ranges[j].Size == images[i].Sections[j].Size);
        CHECK(!WkWdfImageFileLayout(bytes, KMDF_TEST_SECTIONS + 6 * WK_PE_SECTION_BYTES - 1,
                                   images[i].Entry, images[i].Size, &layout));

        /* Even the discardable last section must fit both the file and the image. */
        kmdfPeField(bytes, lastSection + WK_PE_SEC_RAW_OFFSET, 4, images[i].Sections[5].Rva - 1);
        CHECK(!WkWdfImageFileLayout(bytes, images[i].Size, images[i].Entry, images[i].Size, &layout));
        kmdfPeField(bytes, lastSection + WK_PE_SEC_RAW_OFFSET, 4, images[i].Sections[5].Rva);
        CHECK(!WkWdfImageFileLayout(bytes, images[i].Size - 1, images[i].Entry, images[i].Size, &layout));
        kmdfPeField(bytes, lastSection + WK_PE_SEC_RAW_SIZE, 4, images[i].Sections[5].RawSize + 1);
        CHECK(!WkWdfImageFileLayout(bytes, images[i].Size + 1, images[i].Entry, images[i].Size, &layout));
    }
}

static void kmdfOwnMappedPages(unsigned framework, const char *path)
{
    static const unsigned long pages[] = { 0xc1001, 0xc1002, 0xc1004, 0xc1006 };
    static const unsigned absent[] = { 0xc1000, 0xc1007, 0xc1008, 0xc1009, 0xc1002, 0xc1004, 0xc1006 };
    size_t entry = 0xc1000080UL + KMDF_TEST_ENTRY + framework;
    WKW120_KMDF_IMAGE image;
    unsigned i;

    expectedImagePages = pages;
    expectedImagePageCount = sizeof(pages) / sizeof(pages[0]);
    firstPage = 0xc1000;
    lastPage = 0xc1009;
    for (i = 0; i < sizeof(absent) / sizeof(absent[0]); ++i) {
        pageQueries = 0;
        absentPage = absent[i];
        if (i < 4) {
            CHECK(wkValidateKmdfImage(framework, path, (void *)entry, &image) == 0);
            CHECK(image.EntryRva == KMDF_TEST_ENTRY + framework && image.Size == KMDF_TEST_IMAGE_SIZE);
            CHECK(pageQueries == expectedImagePageCount);
        } else {
            CHECK(wkValidateKmdfImage(framework, path, (void *)entry, &image) == WKW120_KMDF_BAD_IMAGE);
            CHECK(lastQuery == absentPage);
        }
        CHECK(!interruptsMasked);
    }
    absentPage = 0;
    expectedImagePages = NULL;
    pageQueries = 0;
}

static void kmdfStartRefusedCases(void)
{
    static const struct {
        long OpenRc, QueryRc;
        unsigned long Type, Bytes, Data;
        int Enabled;
    } cases[] = {
        { 2, 0, 4, 4, 0, 1 }, { 5, 0, 4, 4, 0, 1 },
        { 0, 2, 0, 0, 0, 1 }, { 0, 5, 0, 0, 0, 1 },
        { 0, 0, 1, 4, 0, 1 }, { 0, 0, 4, 2, 0, 1 },
        { 0, 0, 4, 4, 1, 1 }, { 0, 0, 4, 4, 7, 1 },
        { 0, 0, 4, 4, 0, 0 },
    };
    int savedDiagnosticsKey = diagnosticsKey;
    unsigned i;

    diagnosticsKey = 1;
    kmdfRoute = "own";
    kmdfBuild = "Build1";
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        regReset();
        resetPlatformPower();
        wkDiagnosticsRead = 0;
        wkKmdfStartRefused = 1;
        diagnosticsOpenRc = cases[i].OpenRc;
        startRefusedRc = cases[i].QueryRc;
        startRefusedType = cases[i].Type;
        startRefusedBytes = cases[i].Bytes;
        startRefusedData = cases[i].Data;
        startRefusedReads = retryCalls = 0;
        CHECK(wkKmdfReadRoute(1) == WK_KMDF_ROUTE_OWN && !startRefusedReads && !kmdfRouteKeyOpen);
        wkReadLogTrace();
        CHECK(startRefusedReads == !cases[i].OpenRc);
        startRefusedData = !startRefusedData;
        wkReadLogTrace();
        wkKmdfOption = 0;
        WkW120VxdInitComplete();
        CHECK(!retryCalls);
        wk600SetPlatform();
        powerAvailable = wkKmdfOption = 1;
        WkW120VxdInitComplete();
        CHECK(retryCalls == 1 && retryEnabled == cases[i].Enabled &&
              powerBeforeRetry == 1 && startRefusedReads == !cases[i].OpenRc);
    }
    kmdfRoute = kmdfBuild = NULL;
    wkKmdfOption = 0;
    wkKmdfStartRefused = 1;
    diagnosticsKey = savedDiagnosticsKey;
    diagnosticsOpenRc = 0;
    startRefusedRc = 2;
    resetPlatformPower();
}

static void kmdfColdContextCases(void)
{
    static const char path[] = "C:\\Kit\\KMDF\\Build1\\wdfldr.sys";
    unsigned *ddb = (unsigned *)IFS_DDB_ADDRESS;
    unsigned c;

    for (c = 0; c < 5; ++c) {
        r0Reset(path, 256);
        switch (c) {
        case 1: ifsDdbAddress = 0; break;
        case 2: *(unsigned short *)((unsigned char *)ddb + 10) = 1; break;
        case 3: ((unsigned *)IFS_TABLE_ADDRESS)[0x32] = 0; break;
        case 4: ifsVersion = 0; break;
        }
        CHECK(wkKmdfColdContext() == (c == 0 ? WK_COLD_USE_PELDR : WK_COLD_UNABLE));
        CHECK(r0Calls == 0);
    }
    r0Reset(path, 256);
    CHECK(wkKmdfColdContext() == WK_COLD_USE_PELDR);
}

static void kmdfOwnFiles(void)
{
    static const char *const paths[] = {
        "C:\\Kit\\KMDF\\Build1\\wdfldr.sys", "C:\\Kit\\KMDF\\Build1\\wdf01000.sys"
    };
    static const struct {
        unsigned Offset, Width;
        unsigned long Value;
    } malformed[] = {
        { 0, 2, 0 },
        { WK_PE_DOS_LFANEW, 4, 0xffffffffUL },
        { KMDF_TEST_NT, 4, 0 },
        { KMDF_TEST_NT + WK_PE_NT_MACHINE, 2, 0x8664 },
        { KMDF_TEST_NT + WK_PE_NT_SECTION_COUNT, 2, 0 },
        { KMDF_TEST_NT + WK_PE_NT_SECTION_COUNT, 2, WK_WDF_IMAGE_MAX_SECTIONS + 1 },
        { KMDF_TEST_NT + WK_PE_NT_OPTIONAL_SIZE, 2, 0xffff },
        { KMDF_TEST_OPT + WK_PE_OPT_MAGIC, 2, 0x20b },
        { KMDF_TEST_OPT + WK_PE_OPT_ENTRY, 4, KMDF_TEST_ENTRY + 2 },
        { KMDF_TEST_OPT + WK_PE_OPT_IMAGE_SIZE, 4, KMDF_TEST_IMAGE_SIZE + 0x1000 },
        { KMDF_TEST_SECTIONS + WK_PE_SEC_VIRTUAL_SIZE, 4, 0xffffffffUL },
        { KMDF_TEST_SECTIONS + WK_PE_SECTION_BYTES + WK_PE_SEC_VIRTUAL_SIZE, 4, 0x10 },
        { KMDF_TEST_OPT + WK_PE_OPT_EXPORT_RVA, 4, 0x7000 },
        { KMDF_TEST_OPT + WK_PE_OPT_EXPORT_SIZE, 4, 0x300 },
        { KMDF_TEST_OPT + WK_PE_OPT_EXPORT_SIZE, 4, 0xffffffffUL }
    };
    unsigned long module;
    unsigned i, j;

    regReset();
    kitFolder = "C:\\Kit";
    kmdfRoute = "typo";
    kmdfBuild = "Build1";
    CHECK(!wkKmdfInstalled(1));
    kmdfRoute = "OwN";
    kmdfBuild = "..";
    CHECK(!wkKmdfInstalled(1));
    kmdfBuild = "Build1";
    kmdfBadBuildMetadata = 1;
    CHECK(!wkKmdfInstalled(1));
    kmdfBadBuildMetadata = 0;
    versionValue = "4.10.2222";
    for (i = 0; i < 2; ++i) {
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
        kmdfOwnPeFile(i);
        WkSha256(r0Bytes, r0Size, kmdfDigest[i]);
    }
    CHECK(wkKmdfInstalled(1) && wkKmdfImages[0].EntryRva == KMDF_TEST_ENTRY &&
          wkKmdfImages[1].EntryRva == KMDF_TEST_ENTRY + 1 &&
          wkKmdfImages[1].Size == KMDF_TEST_IMAGE_SIZE);
    kmdfRoute = "typo"; /* The installed boot route and digest are already copied. */
    memset(kmdfDigest, 0, sizeof(kmdfDigest));
    kmdfVerifyPeldr = 1;
    for (i = 0; i < 2; ++i) {
        kmdfPeldrCalls = 0;
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE - 1);
        module = 0;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == (long)(int)WK_KMDF_BAD_HASH);
        CHECK(!kmdfPeldrCalls && !r0Reads && r0Closes == 1 && !module);
        CHECK(strstr(logBuf, "wrong active build file size") != NULL);
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
        kmdfOwnPeFile(i);
        r0Bytes[10] ^= 1;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == (long)(int)WK_KMDF_BAD_HASH);
        CHECK(!kmdfPeldrCalls && r0Reads == 1 && r0Closes == 1 && !module);
        CHECK(strstr(logBuf, "wrong active build SHA-256") != NULL);
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
        kmdfOwnPeFile(i);
        ifsVersion = 0;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == WKW120_KMDF_NOT_READY);
        CHECK(!r0Calls && !kmdfPeldrCalls && !module);
        ifsVersion = 0x22;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == 0);
        CHECK(kmdfPeldrCalls == 1 && r0Closes == 1 && module && wkKmdfLayouts[i].Valid);
        kmdfOwnMappedPages(i, paths[i]);
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
        kmdfOwnPeFile(i);
        r0Fail[2] = 6;
        module = 0;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == 0);
        CHECK(kmdfPeldrCalls == 2 && r0Closes == 1 && module);
        CHECK(strstr(logBuf, "cannot close active build image") != NULL);
        r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
        r0ReadAnswerSet = 1;
        r0Fail[2] = 6;
        r0ReadAnswer = 100;
        module = 0;
        CHECK(wkLoadOwnKmdf(i, paths[i], &module) == WKW120_KMDF_BAD_IMAGE);
        CHECK(kmdfPeldrCalls == 2 && r0Closes == 1 && !module && !wkKmdfLayouts[i].Valid);

        for (j = 0; j < sizeof(malformed) / sizeof(malformed[0]); ++j) {
            WK_WDF_IMAGE_LAYOUT layout;

            r0Reset(paths[i], KMDF_TEST_FILE_SIZE);
            kmdfOwnPeFile(i);
            kmdfPeField(r0Bytes, malformed[j].Offset, malformed[j].Width, malformed[j].Value);
            CHECK(!WkWdfImageFileLayout(r0Bytes, r0Size, KMDF_TEST_ENTRY + i, KMDF_TEST_IMAGE_SIZE, &layout));
            /* A matching digest must still lead to a layout refusal before PELDR. */
            WkSha256(r0Bytes, r0Size, wkKmdfOwn.Sha256[i]);
            logBuf[0] = 0;
            CHECK(wkLoadOwnKmdf(i, paths[i], &module) == WKW120_KMDF_BAD_IMAGE);
            CHECK(kmdfPeldrCalls == 2 && r0Reads == 1 && r0Closes == 1 && !module && !wkKmdfLayouts[i].Valid);
            CHECK(strstr(logBuf, "active build image layout invalid") != NULL);
        }
    }
    kmdfVerifyPeldr = 0;
    /* Route = microsoft with the own build's records all present: off with
     * its line, nothing read (record 0180, section 3.2). */
    r0Reset(NULL, 0);
    kmdfRoute = "microsoft";
    CHECK(wkKmdfReadRoute(1) == WK_KMDF_ROUTE_OFF);
    logBuf[0] = 0;
    CHECK(!wkKmdfInstalled(1) && !r0Calls && strstr(logBuf, kmdfMicrosoftOff) != NULL);
    CHECK(strstr(logBuf, "own KMDF active build registered") == NULL);
    kmdfRoute = "MicroSoft";
    CHECK(!wkKmdfInstalled(1) && !r0Calls);
    kmdfBuild = kmdfRoute = NULL;
    puts("PASS: own KMDF rejects wrong route configuration, wrong size and changed bytes before PELDR");
    fresh("C:\\WINDOWS");
    regReset();
}

static void kmdfOnlyBindings(void)
{
    int option = -1;
    int holds = holdSets, guards = guardSets;
    fresh("C:\\WINDOWS");
    regReset();
    kmdfRoute = "own";
    kmdfBuild = "Build1";
    kitFolder = "C:\\Kit";
    wkFreeHooked = 0;
    hookCalls = 0;
    hookAnswer = 0;
    CHECK(wkReadOption(&option) == 0 && option == 0 && !wkKmdfOption);
    CHECK(hookCalls == 1 && !wkFreeHooked &&
          strstr(logBuf, "image hold unavailable; the option and KMDF are off for this start\r\n"));

    regReset();
    hookCalls = 0;
    hookAnswer = 1;
    holdExport = guardExport = 1;
    kmdfBootForms = 0;
    kmdfBootTables = 0;
    testEntries = bootEntries;
    testEntryCount = sizeof(bootEntries) / sizeof(bootEntries[0]);
    WkW120VxdDeviceInitUnderTest();
    testEntries = xpEntries;
    testEntryCount = sizeof(xpEntries) / sizeof(xpEntries[0]);
    CHECK(!haveApproximate && wkKmdfOption && kmdfBootForms == 1 && kmdfBootTables == 1);
    CHECK(hookCalls == 1 && wkFreeHooked && wkEntryHooked && wkLoadHooked && wkImageLive);
    /* The counted hold is bound when the supplement loads (record 0083), for the
     * KMDF step alone as for the option; Device_Init binds only the guard. */
    CHECK(holdSets == holds + 1 && wkHoldModule == TEST_SUPPLEMENT);
    CHECK(boundBind == (void *)wkImageBind && boundHold == (void *)wkImageHold &&
          boundRelease == (void *)wkImageRelease && boundFree == (void *)wkImageFreeOwed);
    CHECK(guardSets == guards + 1 && wkGuardLive && boundGuard);
    WkW120VxdKernel32();

    holdExport = guardExport = 0;
    wkHoldModule = wkDeleteTable = 0;
    wkKmdfOption = wkGuardLive = wkFreeHooked = 0;
    boundGuard = NULL;
    kmdfRoute = kmdfBuild = NULL;
}

/* The KMDF bridge's own frees of wdfldr.sys and wdf01000.sys (record
 * 0084): a lazy bind during their DriverEntry gives the image a base, and
 * the bridge's free after a failed DriverEntry drops it once that free has
 * succeeded. An allocated but unqueued item (no hold) drains at once; with one or
 * two outstanding holds the image stays until they are released.
 * A failed free keeps the base. */
static void kmdfBridgeFrees(void)
{
    typedef long (WK_CDECL *FREE_LIBRARY)(void *, unsigned long);
    FREE_LIBRARY freeLibrary = (FREE_LIBRARY)wkKmdfLoader.FreeLibrary;
    MOCK_IMAGE *image;
    void *token;
    unsigned i, queued;

    fresh("C:\\WIN98");
    memset(images, 0, sizeof(images));
    memset(wkImages, 0, sizeof(wkImages));
    nonPe.Next = NULL;
    holdExport = imageLoader = hookAnswer = 1;
    wkHoldModule = wk600Module = 0;
    wkImageLive = wkFreeHooked = wkEntryHooked = wkLoadHooked = 0;
    CHECK(wkHookImageHold());
    wkNtkernFreeKnown = 1;   /* as after NTKERN's free was recognised */

    /* Allocated but unqueued item (token bound, no hold): the bridge's free
     * unloads the image and the slot retires. */
    image = mockOpen(30);
    CHECK(wkImageBind(ENTRY(30), 1, &token) == 0 && token && image->Refs == 2);
    CHECK(freeLibrary(0, mockHandle(image)) == 0 && !mutexHeld);
    mockBalanced(image);
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) CHECK(wkImages[i].Module != mockHandle(image));
    CHECK(!wkImageHold(token));

    /* One outstanding hold, then two: the holds keep the image until released. */
    for (queued = 0; queued != 2; ++queued) {
        image = mockOpen(31 + queued);
        CHECK(wkImageBind(ENTRY(31 + queued), 1, &token) == 0 && wkImageHold(token));
        if (queued) CHECK(wkImageHold(token));
        CHECK(freeLibrary(0, mockHandle(image)) == 0);
        CHECK(image->Refs == 1 && !image->Unmaps && image->Frees == 1);
        if (queued) CHECK(!wkImageRelease(token));
        CHECK(wkImageRelease(token));
        CHECK(image->Refs == 1 && !image->Unmaps);
        wkImageFreeOwed();
        mockBalanced(image);
    }

    /* A failed free keeps the base; the next one drops it. */
    image = mockOpen(33);
    CHECK(wkImageBind(ENTRY(33), 1, &token) == 0 && image->Refs == 2);
    kmdfFreeAnswer = -5;
    CHECK(freeLibrary(0, mockHandle(image)) == -5 && image->Refs == 2 && wkImageHold(token));
    kmdfFreeAnswer = 0;
    CHECK(!wkImageRelease(token));
    CHECK(freeLibrary(0, mockHandle(image)) == 0);
    mockBalanced(image);

    CHECK(!nonPe.Next && !maskDepth && !mutexHeld);
    imageLoader = holdExport = 0;
    wkImageLive = wkFreeHooked = wkEntryHooked = wkLoadHooked = wkNtkernFreeKnown = 0;
}

/* Device_Init in each option configuration from fresh mock state: neither,
 * the WDM option alone (1.20 and 6.00), the KMDF step alone, and both. The
 * counted hold is bound once when either is on, never otherwise; the
 * AVStream probe's second open of the supplement binds nothing, and its
 * rollback leaves the primary binding, module and 6.00 module as they were. */
static void deviceInitConfigurations(void)
{
    static const struct { unsigned long Wdm; int Kmdf; } configs[] = {
        { 0, 0 }, { 1, 0 }, { 2, 0 }, { 0, 1 }, { 1, 1 }, { 2, 1 }
    };
    unsigned c, rollback;
    deviceInitTest = 1;
    /* The KMDF boot row: the supplement stays loaded with its one form. */
    testEntries = bootEntries;
    testEntryCount = sizeof(bootEntries) / sizeof(bootEntries[0]);
    for (c = 0; c < sizeof(configs) / sizeof(configs[0]); ++c)
        for (rollback = 0; rollback != 2; ++rollback) {
            int on = configs[c].Wdm || configs[c].Kmdf;
            fresh("C:\\WINDOWS");
            regReset();
            memset(wkImages, 0, sizeof(wkImages));
            if (configs[c].Wdm) {
                haveApproximate = 1; approximateType = 4; approximateSize = 4;
                approximateData = configs[c].Wdm;
            }
            kmdfRoute = kmdfBuild = NULL;
            if (configs[c].Kmdf) {
                kmdfRoute = "own";
                kmdfBuild = "Build1";
                kitFolder = "C:\\Kit";
            }
            /* The probe's open succeeds and the bridge name, already
             * provided, has it released (wkAvsFree), or the open lacks the
             * bridge exports and the probe rolls it back itself. */
            bridgeEnabled = !rollback;
            hookAnswer = holdExport = guardExport = 1;
            hookCalls = holdSets = guardSets = supplementOpens = avsLookups = 0;
            wkHoldModule = wk600Module = wkDeleteTable = 0;
            wkImageLive = wkFreeHooked = wkEntryHooked = wkLoadHooked = wkGuardLive = 0;
            wkKmdfOption = 0;
            wkAvsSupplement = 0;
            wkAvsProvider = NULL;
            wk600Notify = NULL;
            boundBind = boundHold = boundRelease = boundFree = boundGuard = NULL;
            WkW120VxdDeviceInitUnderTest();
            CHECK(wkKmdfOption == configs[c].Kmdf);
            CHECK(holdSets == on && guardSets == on && wkGuardLive == on);
            CHECK(wkHoldModule == (on ? TEST_SUPPLEMENT : 0UL));
            CHECK(wk600Module == (configs[c].Wdm == 2 ? TEST_SUPPLEMENT : 0UL));
            CHECK(supplementOpens == 2 && avsLookups == 1);
            CHECK(!wkAvsSupplement && !wkAvsProvider);
            if (on)
                CHECK(boundBind == (void *)wkImageBind && boundHold == (void *)wkImageHold &&
                      boundRelease == (void *)wkImageRelease && boundFree == (void *)wkImageFreeOwed);
            else
                CHECK(!boundBind && !boundHold && !boundRelease && !boundFree && !hookCalls);
            WkW120VxdKernel32();
        }
    deviceInitTest = 0;
    kmdfRoute = kmdfBuild = NULL;
    testEntries = xpEntries;
    testEntryCount = sizeof(xpEntries) / sizeof(xpEntries[0]);
    holdExport = guardExport = 0;
    wkHoldModule = wk600Module = wkDeleteTable = 0;
    wkKmdfOption = wkGuardLive = wkFreeHooked = wkImageLive = 0;
    wk600Notify = NULL;
    boundGuard = NULL;
}

static void kmdfOptionTests(void)
{
    int option = -1;
    fresh("C:\\WINDOWS");
    regReset();
    kitFolder = "C:\\Kit";
    kmdfBuild = "Build1";
    /* Route = microsoft with the own build's records present: off, nothing
     * written (record 0180, section 3.2). */
    kmdfRoute = "microsoft";
    CHECK(wkReadOption(&option) == 0 && option == 0 && regSets == 0);
    CHECK(strstr(logBuf, kmdfMicrosoftOff) != NULL);
    kmdfRoute = "own";
    kmdfBadBuildMetadata = 1;
    logBuf[0] = 0;
    CHECK(wkReadOption(&option) == 0 && regSets == 0);
    CHECK(strstr(logBuf, "invalid active build metadata") != NULL);
    kmdfBadBuildMetadata = 0;
    kmdfBuildImageSize[1] = 64UL * 1024 * 1024 + 1;
    logBuf[0] = 0;
    CHECK(!wkKmdfInstalled(1));
    CHECK(strstr(logBuf, "invalid active build metadata") != NULL);
    kmdfBuildImageSize[1] = KMDF_TEST_IMAGE_SIZE;
    kitFolder = NULL;
    logBuf[0] = 0;
    CHECK(wkReadOption(&option) == 0 && regSets == 0);
    CHECK(strstr(logBuf, "the active build's folder is unavailable") != NULL);
    kitFolder = "C:\\Kit";
    CHECK(wkReadOption(&option) == WKW120_KMDF_OPTION && option == 0 && regSets == 1);
    CHECK(wkReadOption(&option) == 0 && option == 0);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && !haveLevels);
    kmdfRoute = kmdfBuild = NULL;
    kitFolder = NULL;
}

static const WKW120_NAME familyNames[] = {
    { "KeEnterCriticalRegion", 104, WKW120_FLAG_HELD, -1 },
    { "KeLeaveCriticalRegion", 105, WKW120_FLAG_HELD, -1 },
    { "IoRequestDeviceEject", 106, WKW120_FLAG_HELD | WKW120_FLAG_REFUSED, -1 },
};
static const WKW120_NAME compositeNames[] = {
    { "ExEnterCriticalRegionAndAcquireResourceExclusive", 107,
        WKW120_FLAG_600 | WKW120_FLAG_PLATFORM | WKW120_FLAG_REFUSED, -1 },
    { "ExEnterCriticalRegionAndAcquireResourceShared", 108,
        WKW120_FLAG_600 | WKW120_FLAG_PLATFORM | WKW120_FLAG_REFUSED, -1 },
    { "ExReleaseResourceAndLeaveCriticalRegion", 109,
        WKW120_FLAG_600 | WKW120_FLAG_PLATFORM | WKW120_FLAG_REFUSED, -1 },
};
static const WKW120_ENTRY familyEntries[] = {
    { "ntoskrnl.exe", WKW120_SUPPLEMENT, NULL, familyNames, 3 },
    { "ntoskrnl.exe", WKW120_SUPPLEMENT, NULL, compositeNames, 3 },
};
static unsigned compositePublications;
static long WK_CDECL loadFamily(void *ctx, const char *file, unsigned long *module)
{
    (void)ctx;
    CHECK(!strcmp(file, WKW120_SUPPLEMENT));
    *module = 77;
    wkSetPlatform98From(*module, familyEntries, 2, 1, 1);
    return 0;
}
static long WK_CDECL detectFamily(void *ctx, unsigned short number)
{
    (void)ctx;
    if (number == 104 || number == 105) return criticalExports == 2;
    if (number == 106) return nativeEjectExport;
    return 0;
}
static unsigned WKW120_STDCALL canSupplyFamily(const char *name)
{
    (void)name;
    return seenPlatform.EnterCritical && seenPlatform.LeaveCritical;
}
static void WKW120_STDCALL retainFamily(const WKW120_REGISTERED *names, unsigned long count,
    unsigned long level)
{
    (void)level;
    CHECK(count == 3);
    for (; count; --count, ++names)
        CHECK(wkListEq(names->Name, compositeNames[0].Name) ||
            wkListEq(names->Name, compositeNames[1].Name) ||
            wkListEq(names->Name, compositeNames[2].Name));
}
static void WKW120_STDCALL setFamilyOptions(unsigned long option) { CHECK(option == 2); }
static void *WK_CDECL resolveFamily(void *ctx, unsigned long module, const char *name)
{
    (void)ctx; (void)module;
    if (wkListEq(name, WKW120_CAN_SUPPLY98)) return (void *)canSupplyFamily;
    if (wkListEq(name, WKW120_SET_REGISTERED_LEVEL)) return (void *)retainFamily;
    if (wkListEq(name, WKW120_SET_OPTIONS)) return (void *)setFamilyOptions;
    return (void *)nativeEnterCritical;
}
static long WK_CDECL publishFamily(void *ctx, unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long base,
    const char **symbols, const unsigned short *ordinals, void **addresses)
{
    (void)ctx; (void)module; (void)base; (void)ordinals; (void)addresses;
    CHECK(functions == 3 && names == 3);
    if (names == 3)
        CHECK(wkListEq(symbols[0], compositeNames[0].Name) &&
            wkListEq(symbols[1], compositeNames[1].Name) &&
            wkListEq(symbols[2], compositeNames[2].Name));
    ++compositePublications;
    *table = 1;
    return 0;
}
static long WK_CDECL familyOption(void *ctx) { (void)ctx; return 2; }

static void platformCompositePublication(void)
{
    static const unsigned char wait[] = {26, 219, 25, 249, 0};
    const WKW120_LOADER loader = {
        NULL, wkAllocate, wkFree, loadFamily, resolveFamily, detectFamily,
        publishFamily, wkRemoveTable, wkFreeLibrary, wkLog, familyOption, wkNativeAddress, 0, 0
    };
    unsigned char *base = mmap((void *)0xc0000000UL, 0xf000, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    unsigned system;
    CHECK(base == (void *)0xc0000000UL);
    if (base == MAP_FAILED) return;
    if (base != (void *)0xc0000000UL) {
        munmap(base, 0xf000);
        CHECK(base == (void *)0xc0000000UL);
        return;
    }
    memcpy(base + 0xae5b + 48 - sizeof(wait), wait, sizeof(wait));
    installFeCritical(base);
    fixedLinear = 0;
    fixedRead = fixedPte = 1;
    for (system = 0; system < 4; ++system) {
        /* Matched FE, unmatched FE, then native SE and Me. The latter
         * expose the same pair of detector imports on each system. */
        fresh("C:\\WINDOWS");
        vmmVersion = system == 3 ? 0x045a : 0x040a;
        criticalAnchor = system < 2 ? base + 0xae5b : NULL;
        if (system == 1) base[0xad24] ^= 1;
        criticalExports = system >= 2 ? 2 : 0;
        nativeEjectExport = system >= 2;
        compositePublications = 0;
        capturedEject = NULL;
        memset(&seenPlatform, 0, sizeof(seenPlatform));
        wkFeMismatchLogged = 0;
        WkW120VxdRun(&loader, familyEntries, 2);
        CHECK(compositePublications == (system != 1));
        CHECK(!!(wkFeMismatchLogged & WKW120_FE_LOG_CRITICAL) == (system == 1));
        CHECK(capturedEject == (system >= 2 ? ejectSlot : NULL));
    }
    /* A later load whose detector fails keeps the verified address. */
    nativeEjectExport = 1;
    capturedEject = NULL;
    wkSetPlatform98From(77, familyEntries, 2, 1, 1);
    CHECK(capturedEject == ejectSlot);
    nativeEjectExport = 0;
    wkSetPlatform98From(77, familyEntries, 2, 1, 1);
    CHECK(capturedEject == ejectSlot);
    noPlatform98 = 1;
    capturedEject = NULL;
    wkSetPlatform98From(77, familyEntries, 2, 1, 1);
    CHECK(!capturedEject);
    noPlatform98 = 0;
    criticalAnchor = NULL;
    criticalExports = nativeEjectExport = 0;
    fixedRead = fixedPte = 0;
    wkFeMismatchLogged = 0;
    vmmVersion = 0x040a;
    munmap(base, 0xf000);
    fresh(NULL);
}

static void loggingTests(void)
{
    static WK_LOG_INFO_REPLY info;
    static WK_DIAG_VXD_EVENTS events;
    static WK_LOG_READ_REQUEST request;
    static unsigned long count, mask;
    static char output[256];
    WKW120_DIOC control = {0};

    logCaller = 1;
    CHECK(offsetof(WKW120_DIOC, Code) == 0x0C && offsetof(WKW120_DIOC, Returned) == 0x20);
    CHECK(WkW120VxdControl(&control) == 0);
    control.Code = 0xffffffffUL;
    CHECK(WkW120VxdControl(&control) == 0);

    fresh("C:\\WIN98");
    diagnosticsKey = 1;
    traceData = 8;
    wkLogReady = wkEventReady = 0;
    WkW120LogInit();
    startRefusedReads = 0;
    WkW120VxdDeviceInitUnderTest();
    CHECK(startRefusedReads == 1 && wkKmdfStartRefused);
    CHECK(WkLogGetTrace() == 0 && strstr(logBuf, "Diagnostics\\Trace is not a DWORD"));
    /* AutoSave absent: the automatic save is off and nothing is said. */
    CHECK(!WkLogGetAutoSave() && !strstr(logBuf, "AutoSave"));
    CHECK(!strcmp(wkLogWindowsDirectory, "C:\\WIN98\\"));
    configDir = NULL;

    control.Code = WK_LOG_INFO;
    control.Out = (unsigned long)&info;
    control.OutBytes = sizeof(info);
    control.Returned = (unsigned long)&count;
    CHECK(WkW120VxdControl(&control) == 0 && count == sizeof(info) && info.Retained > 0);
    control.OutBytes = WK_LOG_RING_BYTES + 1;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_INVALID_PARAMETER);
    control.OutBytes = sizeof(info);
    callerPte = 5;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_INVALID_PARAMETER && lockedPages == 0);
    callerPte = 7;

    control.Code = WK_LOG_READ;
    control.In = (unsigned long)&request;
    control.InBytes = sizeof(request);
    control.Out = (unsigned long)output;
    control.OutBytes = 12;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_MORE_DATA && count == 12);
    CHECK(!memcmp(output, "[00000123] W", 12));

    control.Code = WK_LOG_EVENTS;
    control.In = control.InBytes = 0;
    control.Out = (unsigned long)&events;
    control.OutBytes = sizeof(events) - 1;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_INSUFFICIENT_BUFFER && lockedPages == 0);
    control.OutBytes = sizeof(events);
    memset(&events, 0xa5, sizeof(events));
    WkEvLogEvent(WK_EVLOG_W120, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
    CHECK(WkW120VxdControl(&control) == 0 && count == sizeof(events) && lockedPages == 0);
    CHECK(events.cbSize == sizeof(events) && events.Version == WK_DIAG_VERSION);
    CHECK(events.Header.Version == WK_EVLOG_VERSION && events.Header.RecordSize == sizeof(WK_EVLOG_RECORD));
    CHECK(events.Header.Retained > 0 && events.Header.Retained < WK_EVLOG_CAPACITY);
    CHECK(events.Records[WK_EVLOG_CAPACITY - 1].Tag == 0);
    wkEventHeld = 1;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_BUSY && lockedPages == 0);
    wkEventHeld = 0;

    control.Code = WK_LOG_TRACE;
    control.In = (unsigned long)&mask;
    control.InBytes = sizeof(mask);
    control.Out = (unsigned long)&info;
    control.OutBytes = sizeof(info);
    mask = 8;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_INVALID_PARAMETER && WkLogGetTrace() == 0);
    mask = 7;
    CHECK(WkW120VxdControl(&control) == 0 && info.Trace == 7);
    mask = 0;
    CHECK(WkW120VxdControl(&control) == 0 && info.Trace == 0);

    control.Code = WK_LOG_SAVE;
    control.InBytes = control.OutBytes = 0;
    seedLogFiles();
    CHECK(WkW120VxdControl(&control) == 0 && count == 0 && fileCallCount != 0);

    control.Code = WK_LOG_CLEAR;
    CHECK(WkW120VxdControl(&control) == 0);
    WkLogInfo(&info);
    CHECK(info.Retained == 0 && info.Saves == 1 && lockedPages == 0);
    logCaller = 0;
}

static int ringContainsOnce(const char *line)
{
    char text[512];
    const char *match;
    unsigned long total, size = WkLogRead(0, text, sizeof(text) - 1, &total);
    text[size] = 0;
    match = strstr(text, line);
    return match && !strstr(match + strlen(line), line);
}

/* A core line is one append: a nested writer lands after it, never in it. */
static void coreLineWhole(void)
{
    char input[400], expected[512];

    WkW120LogInit();
    WkLogClear();
    logBuf[0] = 0;
    memset(input, 'x', sizeof(input) - 1);
    input[sizeof(input) - 1] = 0;
    nestAfterAppend = 1;
    wkLog(0, input);
    CHECK(!nestAfterAppend && irqFlags == 0x200UL);
    snprintf(expected, sizeof(expected), "%s\r\n", input);
    CHECK(!strcmp(logBuf, expected));
    snprintf(expected, sizeof(expected), "%.*s\r\n[00000123] NESTED\r\n",
        (int)WK_LOG_MAX_LINE - 3, input);
    checkRingLine(expected);
}

/* The own loader's map on the first passive call: PELDR answers through
 * this LoadOwn, the image check is the platform's over a whole-image
 * layout. */
static unsigned kmdfLogLoads;
static long WK_CDECL kmdfLogLoadOwn(int framework, const char *path, unsigned long *module)
{
    ++kmdfLogLoads;
    CHECK(!framework && !strcmp(path, "C:\\Kit\\KMDF\\Build1\\wdfldr.sys"));
    *module = kmdfLogCase == KMDF_LOAD_FAIL ? 0 : 43;
    wkKmdfLayouts[0].Layout.Count = 1;
    wkKmdfLayouts[0].Layout.Ranges[0].Rva = 0;
    wkKmdfLayouts[0].Layout.Ranges[0].Size = 0x12000;
    wkKmdfLayouts[0].Valid = *module != 0;
    return *module ? 0 : WKW120_KMDF_NOT_FOUND;
}

void wkKmdfTestReset(void);

/* The points of the log that survives a hang (record 0198): one letter each. */
static char kmdfPoints[16];
static void WK_CDECL kmdfPoint(const char *line)
{
    static const char *const lines[] = {
        "WKW120: hang log point: KMDF load of wdfldr.sys\r\n",
        "WKW120: hang log point: KMDF load of wdfldr.sys done\r\n",
        "WKW120: hang log point: KMDF unload\r\n",
        "WKW120: hang log point: KMDF unload done\r\n"
    };
    unsigned i;
    size_t at = strlen(kmdfPoints);
    for (i = 0; i < 4 && strcmp(line, lines[i]); ++i) ;
    CHECK(i < 4 && at + 1 < sizeof(kmdfPoints));
    if (at + 1 < sizeof(kmdfPoints)) kmdfPoints[at] = "LlUu?"[i];
}

static void kmdfLogTests(void)
{
    static const WKW120_KMDF_LOADER platform = {
        &wkKmdfLoader, WkW120PeldrGetEntryPoint, wkValidateKmdfImage,
        wkKmdfNativeRemoveLockRelease, kmdfLogLoadOwn, wkKmdfColdContext
    };
    static const char path[] = "C:\\Kit\\KMDF\\Build1\\wdfldr.sys", basename[] = "wdfldr.sys";
    enum { LOAD = 1 << KMDF_LOAD_FAIL, ENTRY = 1 << KMDF_ENTRY_FAIL,
           BAD = 1 << KMDF_IMAGE_FAIL, GOOD = 1 << KMDF_IMAGE_OK };
    static const struct {
        const char *Prefix, *PortSuffix, *RingSuffix;
        unsigned Cases;
    } lines[] = {
        { "PELDR load start", "", "", LOAD | ENTRY | BAD | GOOD },
        { "PELDR load returned", " -1073741772", " -1073741772", LOAD },
        { "PELDR load returned", " 0", " 0", ENTRY | BAD | GOOD },
        { "entry lookup start", "", "", ENTRY | BAD | GOOD },
        { "entry lookup returned", " -1073741701", " -1073741701", ENTRY },
        { "entry lookup returned", " 0", " 0", BAD | GOOD },
        { "image check start", "", "", BAD | GOOD },
        { "invalid mapped image", "", "", BAD },
        { "image check returned", " -1073741701", " -1073741701", BAD },
        { "image", " base 0xC29C7AC0 size 0x00012000", " size 0x00012000", GOOD },
        { "image check returned", " 0", " 0", GOOD }
    };
    static char output[4096];
    static WK_LOG_READ_REQUEST request;
    static unsigned long bytes;
    WKW120_DIOC control = {0};
    unsigned i;

    for (kmdfLogCase = KMDF_LOAD_FAIL; kmdfLogCase <= KMDF_IMAGE_OK; ++kmdfLogCase) {
        struct {
            unsigned short Length, MaximumLength;
            const unsigned short *Buffer;
        } service = { 0, 0, NULL };
        void *globals = NULL;
        fresh("C:\\WIN98");
        regReset();
        wkKmdfTestReset();
        CHECK(wkSystemFolder());
        CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\Build1\\", WkW120DebugPath, 0));
        wkKmdfImages[0].EntryRva = 0xb03e;
        wkKmdfImages[0].Size = 0x12000;
        wkKmdfLayouts[0].Valid = 0;
        kmdfLogLoads = 0;
        kmdfRefusedBind = NULL;
        CHECK(!WkW120KmdfPoint);           /* that log is off */
        WkW120KmdfPoint = kmdfPoint;
        memset(kmdfPoints, 0, sizeof(kmdfPoints));
        firstPage = 0xc29c7;
        lastPage = 0xc29d9;
        pageQueries = 0;
        absentPage = kmdfLogCase == KMDF_IMAGE_FAIL ? firstPage + 1 : 0;
        /* Publication maps nothing; the first bind maps and checks the
         * loader. The success case's absent export then lets the
         * production release free it like the other cases. */
        WkW120KmdfPublish(TEST_SUPPLEMENT, 0, NULL, 0);
        CHECK(kmdfRefusedBind != NULL && !kmdfLogLoads);
        if (kmdfRefusedBind) CHECK(kmdfRefusedBind(NULL, &service, NULL, &globals) != 0);
        WkW120KmdfPoint = 0;
        CHECK(kmdfLogLoads == 1);
        /* What was not loaded is not unloaded. */
        CHECK(!strcmp(kmdfPoints, kmdfLogCase == KMDF_LOAD_FAIL ? "Ll" : "LUul"));
        CHECK(pageQueries == (kmdfLogCase == KMDF_IMAGE_OK ? 19u :
                             kmdfLogCase == KMDF_IMAGE_FAIL ? 2u : 0u));

        logCaller = 1;
        control.Code = WK_LOG_READ;
        control.In = (unsigned long)&request;
        control.InBytes = sizeof(request);
        control.Out = (unsigned long)output;
        control.OutBytes = sizeof(output) - 1;
        control.Returned = (unsigned long)&bytes;
        bytes = 0;
        CHECK(WkW120VxdControl(&control) == 0 && bytes > 0 && bytes < sizeof(output));
        if (bytes >= sizeof(output)) bytes = 0;
        output[bytes] = 0;
        CHECK(!strstr(output, "C:\\Kit\\KMDF") && !strcasestr(output, "C29C7AC0"));
        for (i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
            char line[160];
            int present = !!(lines[i].Cases & (1u << kmdfLogCase));
            snprintf(line, sizeof(line), "WKW120: KMDF %s %s%s\r\n",
                lines[i].Prefix, path, lines[i].PortSuffix);
            CHECK((strstr(logBuf, line) != NULL) == present);
            CHECK(!strstr(output, line));
            snprintf(line, sizeof(line), "[00000123] WKW120: KMDF %s %s%s\r\n",
                lines[i].Prefix, basename, lines[i].RingSuffix);
            CHECK((strstr(output, line) != NULL) == present);
        }

        seedLogFiles();
        control.Code = WK_LOG_SAVE;
        control.InBytes = control.OutBytes = 0;
        CHECK(WkW120VxdControl(&control) == 0 && bytes == 0);
        CHECK(logFileEquals("C:\\WIN98\\WINWDM.LOG", output));
        logCaller = 0;
    }
    kmdfLogCase = KMDF_INACTIVE;
    absentPage = 0;
    wkKmdfTestReset();
    wkKmdfLayouts[0].Valid = 0;
    fresh(NULL);
}

static void kmdfRefusalLogTests(void)
{
    static const WKW120_KMDF_LOADER platform = {
        &wkKmdfLoader, WkW120PeldrGetEntryPoint, wkValidateKmdfImage,
        wkKmdfNativeRemoveLockRelease, wkLoadOwnKmdf, wkKmdfColdContext
    };
    static const char *const paths[] = {
        "System\\CurrentControlSet\\Services\\Class\\Usb\\1234",
        "System\\CurrentControlSet\\Services\\Class\\Usb\\5678",
        "System\\CurrentControlSet\\Services\\Class\\Usb\\9012"
    };
    struct {
        unsigned short Length, MaximumLength;
        const unsigned short *Buffer;
    } path;
    unsigned short buffer[80];
    char output[4096];
    unsigned long bytes, total;
    unsigned i, j;

    fresh("C:\\WIN98");
    WkW120LogInit();
    wkKmdfTestReset();
    kmdfLogCase = KMDF_REFUSED;
    kmdfRefusedBind = NULL;
    ifsDdbAddress = 0;
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\Build1\\", WkW120DebugPath, 1));
    WkW120KmdfPublish(TEST_SUPPLEMENT, 0, NULL, 0);
    CHECK(kmdfRefusedBind != NULL);
    for (i = 0; kmdfRefusedBind && i < sizeof(paths) / sizeof(paths[0]); ++i) {
        void *globals = NULL;
        if (i == 2) {
            cmPresent = 1;
            cmRetryIdReads = 1;
            r0Reset("C:\\Kit\\KMDF\\Build1\\wdfldr.sys", 256);
            WkW120KmdfStartRefused(&wkKmdfCm, 1);
            CHECK(cmRetryIdReads == 3);
            cmRetryIdReads = 0;
            cmPresent = 0;
            ifsDdbAddress = 0;
        }
        for (j = 0; paths[i][j]; ++j) buffer[j] = paths[i][j];
        path.Length = path.MaximumLength = j * sizeof(buffer[0]);
        path.Buffer = buffer;
        CHECK(kmdfRefusedBind(NULL, &path, NULL, &globals) == WK_COLD_UNABLE);
    }
    bytes = WkLogRead(0, output, sizeof(output) - 1, &total);
    output[bytes] = 0;
    CHECK(bytes == total);
    CHECK(strstr(logBuf, "refusal recorded usb\\1234\r\n"));
    CHECK(strstr(logBuf, "refusal recorded usb\\5678\r\n"));
    CHECK(strstr(logBuf, "retry device ID changed or unreadable for usb\\1234\r\n"));
    CHECK(strstr(logBuf, "retry found no node for usb\\5678\r\n"));
    CHECK(strstr(logBuf, "refusal table closed usb\\9012\r\n"));
    CHECK(strstr(output, "refusal recorded slot 0\r\n"));
    CHECK(strstr(output, "refusal recorded slot 1\r\n"));
    CHECK(strstr(output, "retry device ID changed or unreadable for slot 0\r\n"));
    CHECK(strstr(output, "retry found no node for slot 1\r\n"));
    CHECK(strstr(output, "refusal table closed\r\n"));
    CHECK(!strstr(logBuf, "PRIVATE-") && !strstr(output, "PRIVATE-"));
    CHECK(!strstr(output, "usb\\") && !strstr(output, " 1234\r\n") &&
          !strstr(output, " 5678\r\n") && !strstr(output, " 9012\r\n"));

    wkKmdfTestReset();
    kmdfLogCase = KMDF_INACTIVE;
    fresh(NULL);
}

static void retireNow(void)
{
    WKW120_DIOC retire = {0};
    retire.Code = WK_LOG_RETIRE;
    retireAtCloseResult = WkW120VxdControl(&retire);
}

/* WK_LOG_RETIRE: busy while a save runs; afterwards no save starts. */
static void retireTests(void)
{
    WKW120_DIOC control = {0};

    closeHook = retireNow;

    logCaller = 1;
    seedLogFiles();
    WkW120LogInit();
    control.Code = WK_LOG_SAVE;
    retireAtClose = 1;
    CHECK(WkW120VxdControl(&control) == 0 && retireAtCloseResult == WKW120_ERROR_BUSY);
    /* The save under way finished. */
    CHECK(findLogFile("C:\\WIN98\\WINWDM.LOG") && !logFileEquals("C:\\WIN98\\WINWDM.LOG", "previous"));
    control.Code = WK_LOG_RETIRE;
    CHECK(WkW120VxdControl(&control) == 0);
    seedLogFiles();
    fileCallCount = 0;
    control.Code = WK_LOG_SAVE;
    CHECK(WkW120VxdControl(&control) == WKW120_ERROR_BUSY && fileCallCount == 0);
    WkLogSetAutoSave(1);
    CHECK(wkSaveLog(1) == WKW120_ERROR_BUSY && fileCallCount == 0);
    CHECK(ringContainsOnce("WKW120: kit removal began, log not saved"));
    CHECK(logFileEquals("C:\\WIN98\\WINWDM.LOG", "previous"));
    wkLogRetired = 0;
    WkLogSetAutoSave(0);
    logCaller = 0;
}

static void exitLoggingTests(void)
{
    enum {
        SE, ME, WRITE_FAILS, NO_KEY, KEY_REMOVED, FE, FE_410, UNKNOWN_410, NO_EVENT, NO_IFSMGR,
        DEFAULT_OFF, SHORT_COUNT, REMOVED_DURING, UNREADABLE_AFTER
    } scenario;
    const char *savedVersion = versionValue;

    versionValue = NULL;

    for (scenario = SE; scenario <= UNREADABLE_AFTER; ++scenario) {
        WK_LOG_INFO_REPLY info;
        WKW120_DIOC control = {0};
        int queued = scenario == SE || scenario == WRITE_FAILS ||
                     scenario == NO_KEY || scenario == KEY_REMOVED || scenario == NO_IFSMGR ||
                     scenario == SHORT_COUNT || scenario == REMOVED_DURING ||
                     scenario == UNREADABLE_AFTER;
        int saved = scenario == SE || scenario == UNREADABLE_AFTER;
        int disabled = scenario == FE || scenario == ME || scenario == FE_410 || scenario == UNKNOWN_410;
        int wrote = saved || scenario == WRITE_FAILS || scenario == SHORT_COUNT ||
                    scenario == REMOVED_DURING;
        unsigned long calls;
        int opens, closes;

        seedLogFiles();
        fileCallCount = logSchedules = 0;
        wkLogExitRequested = wkLogExitPending = wkLogReady = 0;
        logBuf[0] = 0;
        WkW120LogInit();
        WkLogSetAutoSave(scenario != DEFAULT_OFF);
        WkW120Debug("this run\r\n");
        regOpenRc = 0;
        vmmVersion = scenario == FE ? 0x0400 : scenario == ME ? 0x045a : 0x040a;
        checkLogKitKey = 0;
        nativeVersion = scenario == FE || scenario == FE_410 ? "4.10.1998" :
                        scenario == UNKNOWN_410 ? NULL : "4.10.2222";
        wkDetectLogAutoSave();
        opens = regOpens;
        closes = regCloses;
        checkLogKitKey = 1;
        if (scenario == NO_KEY) regOpenRc = 2;
        scheduleFails = scenario == NO_EVENT;
        fileWriteFails = scenario == WRITE_FAILS;
        fileShortWrite = scenario == SHORT_COUNT;
        removeKitAtClose = scenario == REMOVED_DURING;
        unreadableKitAtClose = scenario == UNREADABLE_AFTER;
        fileWouldBlock = 1;
        ifsPresent = scenario != NO_IFSMGR;

        /* System_Exit and Device_Reboot_Notify share this control body. */
        WkW120VxdSystemExit();
        WkW120VxdSystemExit();
        CHECK(fileCallCount == 0 && (pendingLogEvent != NULL) == queued);
        CHECK(logSchedules == (queued || scheduleFails));
        CHECK(wkLogExitPending == queued);
        CHECK(regOpens == opens && regCloses == closes);

        fileWouldBlock = 0;
        if (scenario == KEY_REMOVED) regOpenRc = 2;
        if (queued) {
            int kitChecks = scenario == NO_KEY || scenario == KEY_REMOVED || scenario == NO_IFSMGR ? 1 : 2;
            int present = scenario == NO_KEY || scenario == KEY_REMOVED ? 0 :
                          scenario == REMOVED_DURING || scenario == UNREADABLE_AFTER ? 1 : kitChecks;
            runLogEvent();
            CHECK(regOpens == opens + kitChecks && regCloses == closes + present);
        }
        WkLogInfo(&info);
        /* REMOVED_DURING published, then took the files back. */
        CHECK(info.Saves == (unsigned long)(saved || scenario == REMOVED_DURING));
        CHECK((fileCallCount != 0) == wrote);
        CHECK(!openLogFile);
        if (scenario == REMOVED_DURING) {
            /* The save took back what it wrote after the uninstaller ran. */
            CHECK(!findLogFile("C:\\WIN98\\WINWDM.LOG") && !findLogFile("C:\\WIN98\\WINWDM.OLD"));
            CHECK(!findLogFile("C:\\WIN98\\WINWDM.NEW") && !findLogFile("C:\\WIN98\\WINWDM.BAK"));
            CHECK(ringContainsOnce("WKW120: kit removed during the save, log files removed"));
        } else if (saved) {
            CHECK(logFileEquals("C:\\WIN98\\WINWDM.LOG",
                                "[00000123] this run\r\n"
                                "[00000123] WKW120: leaving Windows, saving the log\r\n"));
            CHECK(logFileEquals("C:\\WIN98\\WINWDM.OLD", "previous"));
        } else {
            CHECK(logFileEquals("C:\\WIN98\\WINWDM.LOG", "previous"));
            CHECK(logFileEquals("C:\\WIN98\\WINWDM.OLD", "older"));
        }
        if (scenario == NO_KEY || scenario == KEY_REMOVED)
            CHECK(ringContainsOnce("WKW120: kit removed, log not saved"));
        if (disabled || scenario == NO_EVENT)
            CHECK(ringContainsOnce("WKW120: automatic log save is off on this system, use KITCHK /LOG"));
        if (scenario == DEFAULT_OFF)
            CHECK(ringContainsOnce("WKW120: automatic log save is off (Diagnostics\\AutoSave), use KITCHK /LOG"));
        /* A registry that does not answer is not taken for a removed kit. */
        if (scenario == UNREADABLE_AFTER)
            CHECK(ringContainsOnce("WKW120: the kit key could not be read after the save, files kept"));
        if (scenario == SHORT_COUNT) {
            WkLogInfo(&info);
            CHECK(info.LastSaveError == 4 && ringContainsOnce("could not write WINWDM.NEW"));
        }
        if (scenario == NO_IFSMGR)
            CHECK(ringContainsOnce("WKW120: log not saved: IFSMgr unavailable"));

        calls = fileCallCount;
        WkW120LogSaveEvent();
        WkW120VxdSystemExit();
        CHECK(!pendingLogEvent && fileCallCount == calls);
        if (disabled || scenario == NO_KEY || scenario == DEFAULT_OFF) {
            control.Code = WK_LOG_SAVE;
            CHECK(WkW120VxdControl(&control) == 0 && fileCallCount > calls);
        }
    }
    regOpenRc = fileWriteFails = scheduleFails = checkLogKitKey = 0;
    fileShortWrite = removeKitAtClose = 0;
    ifsPresent = 1;
    nativeVersion = NULL;
    versionValue = savedVersion;
    vmmVersion = 0x040a;
}

/* Record 0198: the setting read, and each control message a point written on
 * the thread that sent it, System_Exit the last. */
static void hangLogPoints(void)
{
    static const struct { unsigned long Message; const char *Line; } points[] = {
        { 2, "WKW120: hang log point: Init_Complete\r\n" },
        { 0x31, "WKW120: hang log point: Kernel32_Initialized\r\n" },
        { 0x32, "WKW120: hang log point: Kernel32_Shutdown\r\n" },
        { 4, "WKW120: hang log point: Sys_VM_Terminate\r\n" },
        { 0x17, "WKW120: hang log point: Device_Reboot_Notify\r\n" },
        { 5, "WKW120: hang log point: System_Exit\r\n" }
    };
    unsigned i, on;
    unsigned long calls, savedFlags = irqFlags;
    int savedTest = hangTest, savedIfs = ifsPresent;
    char savedFolder[sizeof(wkLogWindowsDirectory)];

    memcpy(savedFolder, wkLogWindowsDirectory, sizeof(savedFolder));
    strcpy(wkLogWindowsDirectory, "C:\\WIN98\\");
    irqFlags = 0x200UL;
    ifsPresent = 1;
    hangTest = 1;
    for (on = 0; on < 2; ++on) {
        hangSetting = on;
        hangIdentity = "0123456789ABCDEF";
        hangQueries = hangIdQueries = 0;
        CHECK(wkHangIdValid(hangIdentity));
        wkHangMakeFirst(hangFile, hangIdentity);
        for (i = 1; i < WK_HANG_SECTORS; ++i)
            wkHangMakeSector(hangFile + i * WK_HANG_SECTOR, hangIdentity, 0, 0, 0);
        wkLogReady = 0;
        WkW120LogInit();
        wkReadHangLog(2);
        CHECK(hangQueries == 1 && hangIdQueries == (int)on);
        CHECK(WkW120KmdfPoint == (on ? wkHangKmdfPoint : 0));
        calls = fileCallCount;
        for (i = 0; i < sizeof(points) / sizeof(points[0]); ++i) {
            const unsigned char *sector = hangFile + (1 + i) * WK_HANG_SECTOR;
            WkW120HangMessage(points[i].Message);
            if (!on) {
                CHECK(fileCallCount == calls && !ringContainsOnce("hang log point"));
                continue;
            }
            {
                char text[WK_HANG_SECTOR + 1];
                memcpy(text, sector, WK_HANG_SECTOR);
                CHECK(!wkHangSame(sector, sector + WK_HANG_SECTOR));
                text[WK_HANG_SECTOR] = 0;
                CHECK(strstr(text, points[i].Line) != NULL);
            }
            calls = fileCallCount;
            WkW120HangMessage(0x22);             /* another message: nothing */
            CHECK(fileCallCount == calls);
        }
        if (!on) continue;
        /* Stopped at System_Exit: no file call from then on. */
        WkW120HangMessage(0x17);
        CHECK(fileCallCount == calls);

        /* Not with interrupts masked, nor with the VMM reentered. */
        wkLogReady = 0;
        WkW120LogInit();
        wkReadHangLog(2);
        WkHangReady();
        WkLogWrite("text to write\r\n");
        irqFlags = 0;
        CHECK(!WkHangWrite() && fileCallCount == calls && irqFlags == 0);
        irqFlags = 0x200UL;
        vmmReentered = 1;
        WkW120HangMessage(0x31);
        CHECK(fileCallCount == calls);
        vmmReentered = 0;
        WkW120HangMessage(0x31);
        CHECK(fileCallCount > calls);

        /* No identity: off, one line. */
        hangIdentity = NULL;
        wkLogReady = 0;
        WkW120LogInit();
        wkReadHangLog(2);
        calls = fileCallCount;
        WkW120HangMessage(2);
        CHECK(fileCallCount == calls && ringContainsOnce("HangLogId is missing or not valid"));
        /* Off again for the tests that follow. */
        hangSetting = 0;
    }
    WkW120KmdfPoint = 0;
    wkLogReady = 0;
    WkW120LogInit();
    hangTest = savedTest;
    ifsPresent = savedIfs;
    irqFlags = savedFlags;
    memcpy(wkLogWindowsDirectory, savedFolder, sizeof(savedFolder));
}

static unsigned WKW120_STDCALL canSupplyMapping(const char *name)
{
    unsigned i;
    for (i = 5; i < sizeof(xpNames) / sizeof(xpNames[0]); ++i)
        if (!strcmp(name, xpNames[i].Name)) return reservationServices != NULL;
    return 0;
}

static void WKW120_STDCALL setMappingOptions(unsigned long option) { CHECK(option == 1); }

static void WKW120_STDCALL setMappingRegistered(const WKW120_REGISTERED *names,
    unsigned long count, unsigned long level)
{
    unsigned i;
    CHECK(count <= 5 && level == 0);
    for (i = 0; i < count; ++i)
        CHECK(!strcmp(names[i].Name, "MmIsAddressValid") || canSupplyMapping(names[i].Name));
    free((void *)names);
}

static void *WK_CDECL resolveMapping(void *ctx, unsigned long module, const char *name)
{
    if (!strcmp(name, WKW120_SET_OPTIONS)) return (void *)setMappingOptions;
    if (!strcmp(name, WKW120_SET_REGISTERED_LEVEL)) return (void *)setMappingRegistered;
    if (!strcmp(name, WKW120_CAN_SUPPLY98)) return (void *)canSupplyMapping;
    if (!strcmp(name, "MmIsAddressValid")) return &pageQuerySet;
    if (canSupplyMapping(name)) return &reservationServices;
    return wkResolve(ctx, module, name);
}

static unsigned mappingNamesPublished, queryNamesPublished;
static const char **publishedMappingNames;
static const unsigned short *publishedMappingOrdinals;
static void **publishedMappingAddresses;

static long WK_CDECL addMappingTable(void *ctx, unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses)
{
    unsigned i;
    (void)ctx;
    CHECK(!strcmp(module, "ntoskrnl.exe") && functions == names && ordinalBase == 1);
    for (i = 0; i < names; ++i) {
        CHECK(ordinals[i] == i);
        if (!strcmp(nameList[i], "MmIsAddressValid")) {
            CHECK(addresses[i] == &pageQuerySet);
            ++queryNamesPublished;
        } else {
            CHECK(canSupplyMapping(nameList[i]) && addresses[i] == &reservationServices);
            ++mappingNamesPublished;
        }
    }
    if (!strcmp(nameList[0], "MmIsAddressValid")) {
        CHECK(names == 1);
        publishedMappingNames = nameList;
        publishedMappingOrdinals = ordinals;
        publishedMappingAddresses = addresses;
        *table = 18;
    } else {
        CHECK(names == 4);
        reservedExportTable = *table = ++nextMappingTable;
    }
    return 0;
}

static long WK_CDECL enableMappingOption(void *ctx) { (void)ctx; return 1; }

static long WK_CDECL detectPageNames(void *ctx, unsigned short number)
{
    /* Model the native remove-lock marker required by the SE-later names. */
    if (number == 199) return 1;
    return wkDetect(ctx, number);
}

static void checkVmmServices(const char *version, int allowed, int query, int fixed,
                             const char *missing)
{
    static const WKW120_LOADER loader = {
        NULL, wkAllocate, wkFree, wkLoad, resolveMapping, detectPageNames, addMappingTable,
        wkRemoveTable, wkFreeLibrary, wkLog, enableMappingOption, NULL, NULL, NULL
    };
    WKW120_NAME names[6];
    const WKW120_ENTRY entry = { "ntoskrnl.exe", WKW120_SUPPLEMENT, NULL, names, 6 };
    static const char prefix[] = "WKW120: VMM service table lacks ";
    char expected[96];
    const char *line;
    unsigned i;
    int published = allowed && !missing && pageQueryExport;

    fresh("C:\\WINDOWS");
    loadAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
    versionValue = version;
    names[0] = xpNames[1];
    memcpy(names + 1, xpNames + 4, 5 * sizeof(names[0]));
    platformSets = 0;
    vmmDdbLookups = pageQuerySet = pageServicesSet = pageServicesCleared = 0;
    mappingNamesPublished = queryNamesPublished = 0;
    WkW120VxdRun(&loader, &entry, 1);
    CHECK(wkVersionQualified == allowed && vmmDdbLookups == 1);
    CHECK(wkPageQueryQualified == query && pageQuerySet == (unsigned)pageQueryExport);
    if (pageQueryExport) CHECK((installedPageQuery != NULL) == query);
    CHECK(queryNamesPublished == (unsigned)query);
    CHECK(platformSets == 1);
    CHECK((seenPlatform.AllocatePage != NULL) == fixed && (seenPlatform.FreePage != NULL) == fixed);
    CHECK(wkUncachedQualified == published && pageServicesSet == (unsigned)published);
    CHECK(pageServicesCleared == (unsigned)!published);
    CHECK((reservationServices != NULL) == published);
    CHECK(mappingNamesPublished == (published ? 4u : 0u));
    for (i = 2; i < entry.Count; ++i)
        CHECK(canSupplyMapping(entry.Names[i].Name) == (unsigned)published);
    line = strstr(logBuf, prefix);
    if (missing) {
        snprintf(expected, sizeof(expected), "%s%s\r\n", prefix, missing);
        CHECK(line && !strncmp(line, expected, strlen(expected)));
        CHECK(line && !strstr(line + sizeof(prefix) - 1, prefix));
    } else {
        CHECK(!line);
    }
    free(publishedMappingNames);
    free((void *)publishedMappingOrdinals);
    free(publishedMappingAddresses);
    publishedMappingNames = NULL;
    publishedMappingOrdinals = NULL;
    publishedMappingAddresses = NULL;
}

static unsigned long requiredSlotBit(unsigned slot)
{
    switch (slot) {
    case 0x61: return WK_9X_SLOT_QUERY;
    case 0x53: return WK_9X_SLOT_ALLOCATE;
    case 0x55: return WK_9X_SLOT_FREE;
    case 0x11d: return WK_9X_SLOT_RESERVE;
    case 0x11e: return WK_9X_SLOT_COMMIT;
    case 0x128: return WK_9X_SLOT_COMMITPHYS;
    case 0x11f: return WK_9X_SLOT_DECOMMIT;
    case 0x63: return WK_9X_SLOT_LOCK;
    case 0x64: return WK_9X_SLOT_UNLOCK;
    case 0x133: return WK_9X_SLOT_MODIFY;
    }
    return 0;
}

/* A double-byte character whose trail byte is a backslash (Shift-JIS 0x83
 * 0x5C) is not a separator: the path to the supplement keeps its own. */
static void testDoubleByteFolder(void)
{
    static const char sjis[] = "C:\\WIN\x83\x5c";
    static const char sjisSlash[] = "C:\\WIN\x83\x5c\\";
    static const char latin[] = "C:\\W\xe9\\";
    const char *folder;

    acpValue = "932";
    fresh(sjis);
    folder = wkSystemFolder();
    CHECK(folder && !strcmp(folder, "C:\\WIN\x83\x5c\\SYSTEM\\WKW120\\"));
    fresh(sjisSlash);
    folder = wkSystemFolder();
    CHECK(folder && !strcmp(folder, "C:\\WIN\x83\x5c\\SYSTEM\\WKW120\\"));
    /* Simplified Chinese (936) has the same trap with 0xB0 0x5C. */
    acpValue = "936";
    fresh("C:\\W\xb0\x5c");
    folder = wkSystemFolder();
    CHECK(folder && !strcmp(folder, "C:\\W\xb0\x5c\\SYSTEM\\WKW120\\"));
    /* A single-byte code page, or none known, leaves a final 0x5C as a separator. */
    acpValue = "1252";
    fresh(latin);
    folder = wkSystemFolder();
    CHECK(folder && !strcmp(folder, "C:\\W\xe9\\SYSTEM\\WKW120\\"));
    acpValue = NULL;
    fresh(latin);
    folder = wkSystemFolder();
    CHECK(folder && !strcmp(folder, "C:\\W\xe9\\SYSTEM\\WKW120\\"));
}

static void testVmmServices(void)
{
    static const char *const versions[] = { "4.10.1998", "4.10.2222", "4.90.3000" };
    unsigned *const edgeTable = (unsigned *)(VMM_WINDOW_ADDRESS -
                                             VMM_TABLE_COUNT * sizeof(unsigned));
    unsigned *const edgeDdb = (unsigned *)(VMM_WINDOW_ADDRESS - 80u);
    unsigned i;
    resetVmmServices();
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i)
        checkVmmServices(versions[i], 1, 1, 1, NULL);
    checkVmmServices("4.00.950", 0, 1, 1, NULL);
    vmmServices[0x61] = 0;
    checkVmmServices("4.00.950", 0, 0, 0, "_CopyPageTable");
    vmmServices[0x61] = 1;
    factsExport = 0;
    checkVmmServices("4.00.950", 0, 1, 1, NULL);
    vmmServices[0x61] = 0;
    checkVmmServices("4.00.950", 0, 0, 0, "_CopyPageTable");
    vmmServices[0x61] = 1;
    factsExport = 1;
    vmmServices[0x133] = 0;
    checkVmmServices("4.00.950", 0, 1, 1, NULL);
    vmmServices[0x133] = 1;
    for (i = 0; i < sizeof(requiredPageSlots) / sizeof(requiredPageSlots[0]); ++i) {
        unsigned slot = requiredPageSlots[i].Slot;
        int query = slot != 0x61;
        int fixed = query && slot != 0x53 && slot != 0x55;
        vmmServices[slot] = 0;
        checkVmmServices(versions[1], 1, query, fixed, requiredPageSlots[i].Name);
        /* The table a live reservation keeps says which slot the system lost. */
        CHECK(wkPageServices.Missing == requiredSlotBit(slot));
        vmmServices[slot] = 1;
    }
    vmmDdb[52 / 4] = 0x133;
    checkVmmServices(versions[1], 1, 1, 1, "_PageModifyPermissions");
    resetVmmServices();

    /* The fake loader returns the same resident supplement on each load. */
    checkVmmServices(versions[1], 1, 1, 1, NULL);
    CHECK(wkPageServices.Missing == 0);
    CHECK(reservedExportTable != 0);
    vmmServices[0x61] = 0;
    refuseMappingRemoval = -3;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    CHECK(reservedExportTable != 0 && strstr(logBuf, "removal of reserved mappings"));
    refuseMappingRemoval = 0;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    CHECK(reservedExportTable == 0 && unrelatedMappingTableRemoves == 0);
    vmmServices[0x61] = 1;
    /* The bridge's reload of the supplement, not only a second registration
     * run, takes the four names' table out when the load stops qualifying. */
    checkVmmServices(versions[1], 1, 1, 1, NULL);
    CHECK(reservedExportTable != 0);
    vmmServices[0x61] = 0;
    refuseMappingRemoval = -3;
    {
        unsigned long reloaded = 0;
        long answer = wkAvsLoad(NULL, "WKW120.SYS", &reloaded);
        (void)answer;
        CHECK(reservedExportTable != 0 && strstr(logBuf, "removal of reserved mappings"));
        refuseMappingRemoval = 0;
        reloaded = 0;
        answer = wkAvsLoad(NULL, "WKW120.SYS", &reloaded);
        CHECK(reservedExportTable == 0 && unrelatedMappingTableRemoves == 0);
    }
    vmmServices[0x61] = 1;
    vmmServices[0x11d] = 0;
    checkVmmServices(versions[1], 1, 1, 1, "_PageReserve");
    vmmServices[0x11d] = 1;
    checkVmmServices(versions[1], 1, 1, 1, NULL);
    pageQueryExport = 0;
    checkVmmServices(versions[1], 1, 0, 1, NULL);
    pageQueryExport = 1;
    checkVmmServices(versions[1], 1, 1, 1, NULL);

    vmmDdb[48 / 4] = 0x90000000u;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    vmmDdb[48 / 4] = VMM_WINDOW_ADDRESS;
    vmmDdb[52 / 4] = 0;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    vmmDdb[52 / 4] = 0xffffffffu;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    resetVmmServices();
    vmmDdbAddress = 0;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    resetVmmServices();
    vmmDdb[48 / 4] = 0;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    vmmDdb[48 / 4] = 0xffffff00UL;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    resetVmmServices();
    vmmDdbAddress = 0x90000000u;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
    vmmDdbAddress = 0xffffffc8u;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");

    /* Both descriptor fields are readable even when the full DDB crosses. */
    edgeDdb[48 / 4] = (unsigned)vmmServices;
    edgeDdb[52 / 4] = VMM_TABLE_COUNT;
    vmmDdbAddress = (unsigned)edgeDdb;
    checkVmmServices(versions[1], 1, 1, 1, NULL);
    edgeDdb[52 / 4] = (unsigned)vmmServices;
    edgeDdb[56 / 4] = VMM_TABLE_COUNT;
    vmmDdbAddress += sizeof(*edgeDdb);
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");

    resetVmmServices();
    for (i = 0; i < sizeof(requiredPageSlots) / sizeof(requiredPageSlots[0]); ++i)
        edgeTable[requiredPageSlots[i].Slot] = 1;
    vmmDdb[48 / 4] = (unsigned)edgeTable;
    checkVmmServices(versions[1], 1, 1, 1, NULL);

    /* The first required service would read into the inaccessible window. */
    vmmDdb[48 / 4] = 0xff7fff00u;
    vmmDdb[52 / 4] = 0x100;
    checkVmmServices(versions[1], 1, 0, 0, "_CopyPageTable");
}

static void formatterAfterAliases(void)
{
    int fail;
    testEntries = formatEntries;
    testEntryCount = sizeof(formatEntries) / sizeof(formatEntries[0]);
    usbdTest = 1;
    for (fail = 0; fail <= 1; ++fail) {
        resetUsbd();
        regReset();
        usbdSystem = 3;
        usbdDecorated = 1;
        bridgeEnabled = keepTable = 1;
        loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
        failSnprintf = fail;
        snprintfLookups = snprintfAdds = dbgPrintAdds = 0;
        WkW120VxdDeviceInitUnderTest();
        CHECK(snprintfLookups == 1 && snprintfAdds == !fail);
        CHECK(dbgPrintAdds == 1 && usbdAdds == 1 && adds == 1);
    }
    /* The replacement library cannot be loaded: every replacement row is
     * skipped, and the phase still sets up the aliases, once. */
    resetUsbd();
    regReset();
    usbdSystem = 3;
    usbdDecorated = 1;
    bridgeEnabled = keepTable = 1;
    loadExAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
    failSnprintf = 0;
    formatMissing = 1;
    snprintfLookups = snprintfAdds = dbgPrintAdds = 0;
    WkW120VxdDeviceInitUnderTest();
    CHECK(!snprintfLookups && !snprintfAdds && !dbgPrintAdds);
    CHECK(usbdAdds == 1 && adds == 1);
    formatMissing = 0;
    usbdTest = 0;
    testEntries = xpEntries;
    testEntryCount = sizeof(xpEntries) / sizeof(xpEntries[0]);
}

static int WK_CDECL verifyThreadProviders(unsigned long module, unsigned profile,
    const WK_THREAD_EXPORTS *exports)
{
    CHECK(module == TEST_SUPPLEMENT && (profile == WKW120_THREAD_SE || profile == WKW120_THREAD_ME));
    CHECK(exports->Allocate == threadAllocate && exports->Free == threadFree &&
          exports->Drain == threadDrain && exports->Prepare == prepareThread);
    CHECK(exports->Activate == threadActivate && exports->Ready == threadState &&
          exports->Control == threadControl);
    ++threadVerifyCalls;
    return !threadRejectProviders;
}

static void *WKW120_STDCALL fakeThreadNamespace(void *ctx, void *handle)
{
    CHECK(ctx == threadContext && handle == &fakeThreadStorage && !maskDepth);
    return threadNamespace;
}

static unsigned char WKW120_STDCALL fakeIsThread(void *ctx, void *body)
{
    CHECK(ctx == threadContext && !maskDepth);
    return body == &fakeThreadStorage;
}

static void *WKW120_STDCALL fakeWaitTarget(void *ctx, void *body)
{
    CHECK(ctx == threadContext && !maskDepth);
    return body == &fakeThreadStorage ? NULL : body;
}

static unsigned long WK_CDECL scheduleThreadDrain(void)
{
    CHECK(!maskDepth);
    ++threadSubmits;
    if (threadScheduleReenter) {
        threadScheduleReenter = 0;
        CHECK(requestThreadDrain(threadContext));
    }
    if (threadRejectSchedule)
        return 0;
    CHECK(!threadEventQueued);
    threadEventQueued = 1;
    return 0x80000100UL + threadSubmits;
}

static unsigned long WK_CDECL armThreadRetry(void)
{
    CHECK(!maskDepth && !threadRetryQueued && !threadEventQueued);
    ++threadRetries;
    if (threadRejectRetry)
        return 0;
    threadRetryQueued = 1;
    return 1;
}

static void deliverThreadRetry(void)
{
    CHECK(threadRetryQueued && !threadEventQueued);
    threadRetryQueued = 0;
    WkW120ThreadRetryDrain();
}

static void deliverThreadDrain(void *space)
{
    CHECK(threadEventQueued && !threadRetryQueued);
    threadEventQueued = 0;
    threadNamespace = space;
    WkW120ThreadDrainEvent();
}

static const WK_THREAD_CANDIDATE threadCandidate = {
    verifyThreadProviders, fakeThreadNamespace, fakeIsThread, fakeWaitTarget,
    scheduleThreadDrain, armThreadRetry
};

static void resetThreadProvider(void)
{
    memset(&wkThreadPlatform, 0, sizeof(wkThreadPlatform));
    memset(&wkThreadProvider, 0, sizeof(wkThreadProvider));
    wkThreadControl = NULL;
    wk600Notify = NULL;
    wkThreadTestCandidate = &threadCandidate;
    threadResolves = threadVerifyCalls = threadPrepareCalls = threadEvents = 0;
    threadRejectProviders = threadUnsafe = threadMissingExport = 0;
}

static void testThreadDeviceInit(void)
{
#define THREAD_NAME(name) { #name, 0, WKW120_FLAG_THREAD_GROUP, -1 },
    static const WKW120_NAME names[] = { WKW120_THREAD_NAMES(THREAD_NAME) };
#undef THREAD_NAME
    static const WKW120_ENTRY entries[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", names, WKW120_THREAD_COUNT }
    };
    static const struct {
        const char *Version;
        unsigned Vmm, Profile;
    } cases[] = {
        { "4.10.1998", 0x040a, 0 },
        { "4.90.3000", 0x045a, WKW120_THREAD_ME },
        { "4.10.2222", 0x040a, WKW120_THREAD_SE }
    };
    unsigned i, option;

    testEntries = entries;
    testEntryCount = sizeof(entries) / sizeof(entries[0]);
    checkThreadDeviceInit = 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        for (option = 0; option <= 2; ++option) {
            unsigned profile = 0;
            fresh("C:\\WINDOWS");
            regReset();
            resetThreadProvider();
            versionValue = cases[i].Version;
            vmmVersion = cases[i].Vmm;
            haveApproximate = 1;
            approximateType = approximateSize = 4;
            approximateData = option;
            bridgeEnabled = hookAnswer = 1;
            initializeSeq = 0;
            threadAliases = threadActivates = threadReadyChecks = 0;
            WkW120VxdDeviceInitUnderTest();
#ifdef WK_W120_THREAD_CANDIDATE
            CHECK(deviceInitHasPrepare);
            if (option) profile = cases[i].Profile;
#else
            CHECK(!deviceInitHasPrepare);
#endif
#ifdef WK_W120_THREAD_CANDIDATE
            CHECK(threadAliases == (option ? WKW120_THREAD_COUNT : 0));
#else
            CHECK(!threadAliases);
#endif
            CHECK(threadPrepareCalls == (profile != 0u ? 1u : 0u));
            CHECK(threadActivates == (profile != 0u ? 1u : 0u));
            CHECK(threadReadyChecks == threadActivates);
            CHECK(wkThreadPlatform.Base.Profile == profile);
            CHECK(!adds);
            if (profile) CHECK(initializeSeq != 0);
        }
    }
    checkThreadDeviceInit = 0;
    testEntries = xpEntries;
    testEntryCount = sizeof(xpEntries) / sizeof(xpEntries[0]);
    resetThreadProvider();
    wkThreadTestCandidate = NULL;
    regReset();
}

static void testThreadBridge(void)
{
    static const struct {
        const char *Version;
        unsigned Vmm, Profile;
    } cases[] = {
        {"4.00.950", 0x0400, 0}, {"4.10.1998", 0x040a, 0},
        {"4.10.2222", 0x040a, WKW120_THREAD_SE},
        {"4.90.3000", 0x045a, WKW120_THREAD_ME},
        {"4.90.3000", 0x040a, 0}, {"4.10.2222", 0x045a, 0},
        {"4.10.2223", 0x040a, 0}, {"5.10.2222", 0x040a, 0}, {NULL, 0x040a, 0},
    };
    const unsigned exportCount = sizeof(threadExports) / sizeof(threadExports[0]);
    unsigned i, fail;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        for (fail = 0; fail <= exportCount + 4; ++fail) {
            WKW120_THREAD_STATE_FN activate = NULL, ready = NULL;
            WK_THREAD_CANDIDATE incomplete = threadCandidate;
            int installed = cases[i].Profile && !fail;
            int resolves = cases[i].Profile && fail != exportCount + 1 && fail != exportCount + 2;
            int verifies = resolves && (fail == 0 || fail >= exportCount + 3);
            int prepares = verifies && fail != exportCount + 3;
            fresh("C:\\WINDOWS");
            versionValue = cases[i].Version;
            nativeVersion = NULL;
            vmmVersion = cases[i].Vmm;
            resetThreadProvider();
            if (fail <= exportCount) threadMissingExport = fail;
            if (fail == exportCount + 1) wkThreadTestCandidate = NULL;
            if (fail == exportCount + 2) {
                incomplete.HandleNamespace = NULL;
                wkThreadTestCandidate = &incomplete;
            }
            threadRejectProviders = fail == exportCount + 3;
            threadUnsafe = fail == exportCount + 4;
            CHECK(!WkW120ThreadControl(0x20, 7));

            CHECK(!wkPrepareThreadGroup(NULL, TEST_SUPPLEMENT, &activate, &ready));
            CHECK(!activate && !ready && !threadResolves && !threadVerifyCalls && !threadPrepareCalls);
            CHECK(!wkThreadProvider.Drain && !WkW120ThreadControl(0x21, 7));

            CHECK(wkPrepareThreadProfiles(TEST_SUPPLEMENT, WKW120_THREAD_SE | WKW120_THREAD_ME,
                &activate, &ready) == installed);
            CHECK(threadResolves == (resolves ? exportCount : 0));
            CHECK(threadVerifyCalls == (unsigned)verifies);
            CHECK(threadPrepareCalls == (unsigned)prepares);
            CHECK(!threadEvents);
            CHECK(WkW120ThreadControl(0x20, 19) == (unsigned)installed);
            if (installed) {
                CHECK(activate && activate() && ready && ready());
                CHECK(threadEvents == 1 && threadMessage == 0x20 && threadSubject == 19);
                CHECK(!wkPrepareThreadProfiles(TEST_SUPPLEMENT, cases[i].Profile, &activate, &ready));
            } else {
                CHECK(!activate && !ready && !wkThreadProvider.Drain && !wkThreadPlatform.Base.Profile);
            }
            CHECK(WkW120ThreadControl(0x21, 25) == (unsigned)installed);
            CHECK(threadEvents == (installed ? 2u : 0u));
            if (installed) CHECK(threadMessage == 0x21 && threadSubject == 25);
            if (cases[i].Profile && fail == exportCount + 4) {
                threadUnsafe = 0;
                CHECK(wkPrepareThreadProfiles(TEST_SUPPLEMENT, cases[i].Profile, &activate, &ready));
                CHECK(threadPrepareCalls == 2 && activate && ready);
            }
        }
    }
    resetThreadProvider();
    wkThreadTestCandidate = NULL;
    vmmVersion = 0x040a;
}

static void testThreadDrainProvider(void)
{
    WKW120_THREAD_STATE_FN activate = NULL, ready = NULL;
    const WK_W120_THREAD_SERVICES *services;
    WK_W120_THREAD_WORD outer, inner;

    fresh("C:\\WINDOWS");
    versionValue = "4.10.2222";
    nativeVersion = NULL;
    vmmVersion = 0x040a;
    resetThreadProvider();
    CHECK(!WkW120QualifiedThreadPlatform(TEST_SUPPLEMENT, WKW120_THREAD_ME, WkW600VmmCurrentThread));
    CHECK(!WkW120QualifiedThreadPlatform(TEST_SUPPLEMENT, WKW120_THREAD_SE, NULL));
    CHECK(!WkW120QualifiedThreadPlatform(0, WKW120_THREAD_SE, WkW600VmmCurrentThread));
    CHECK(!threadResolves);
    CHECK(wkPrepareThreadProfiles(TEST_SUPPLEMENT, WKW120_THREAD_SE, &activate, &ready));
    if (!activate || !ready)
        return;
    services = wkThreadPlatform.Services;
    CHECK(services->Allocate(services->Context, 80) == &fakeThreadStorage);
    services->Free(services->Context, &fakeThreadStorage);
    CHECK(services->HandleNamespace(services->Context, &fakeThreadStorage) == NULL);
    CHECK(services->IsThread(services->Context, &fakeThreadStorage));
    CHECK(!services->IsThread(services->Context, NULL));
    CHECK(!services->HandleWaitTarget(services->Context, &fakeThreadStorage));
    CHECK(services->HandleWaitTarget(services->Context, &outer) == &outer);

    simulateThreadIrq = 1;
    simulatedThreadFlags = 0x642;
    outer = services->Lock(services->Context);
    CHECK(outer == 0x642 && simulatedThreadFlags == 0x442);
    inner = services->Lock(services->Context);
    CHECK(inner == 0x442 && simulatedThreadFlags == 0x442);
    services->Unlock(services->Context, inner);
    CHECK(simulatedThreadFlags == 0x442);
    services->Unlock(services->Context, outer);
    CHECK(simulatedThreadFlags == 0x642 && !maskDepth);
    simulateThreadIrq = 0;

    CHECK(!requestThreadDrain(NULL));
    CHECK(!requestThreadDrain(&fakeThreadStorage));
    WkW120ThreadDrainEvent();
    WkW120ThreadRetryDrain();
    CHECK(!threadSubmits && !threadRetries && !threadDrains);

    threadRejectSchedule = threadScheduleReenter = 1;
    CHECK(requestThreadDrain(threadContext));
    CHECK(requestThreadDrain(threadContext));
    CHECK(threadSubmits == 1 && threadRetries == 1 && !threadDrains);
    deliverThreadRetry();
    CHECK(threadSubmits == 2 && threadRetries == 2 && !threadDrains);
    threadRejectSchedule = 0;
    deliverThreadRetry();
    CHECK(threadSubmits == 3 && threadRetries == 2 && !threadDrains);

    threadNeedsNamespace = 1;
    deliverThreadDrain(&threadContext);
    WkW120ThreadDrainEvent();
    CHECK(threadSubmits == 3 && threadRetries == 3 && threadDrains == 1);

    threadDrainReenter = 1;
    deliverThreadRetry();
    CHECK(threadSubmits == 4 && threadRetries == 3 && threadDrains == 1);
    deliverThreadDrain(&fakeThreadStorage);
    CHECK(services->HandleNamespace(services->Context, &fakeThreadStorage) == &fakeThreadStorage);
    CHECK(threadSubmits == 5 && threadRetries == 3 && threadDrains == 2);
    deliverThreadDrain(&fakeThreadStorage);
    WkW120ThreadDrainEvent();
    WkW120ThreadRetryDrain();
    CHECK(threadSubmits == 5 && threadRetries == 3 && threadDrains == 3);
    CHECK(!wkThreadProvider.Pending && wkThreadProvider.State == WK_THREAD_IDLE && !maskDepth);
    CHECK(!threadEventQueued && !threadRetryQueued);

    threadRejectSchedule = threadRejectRetry = 1;
    CHECK(!requestThreadDrain(threadContext));
    CHECK(wkThreadProvider.Pending && wkThreadProvider.State == WK_THREAD_IDLE);
    CHECK(!threadEventQueued && !threadRetryQueued);
    threadRejectSchedule = threadRejectRetry = 0;
    CHECK(requestThreadDrain(threadContext));
    deliverThreadDrain(&fakeThreadStorage);
    CHECK(!wkThreadProvider.Pending && wkThreadProvider.State == WK_THREAD_IDLE);

    threadNamespace = NULL;
    resetThreadProvider();
    wkThreadTestCandidate = NULL;
}

#ifdef WK_W120_THREAD_TRACE
static void testThreadTrace(void)
{
    unsigned long i;

    CHECK(!WkW120ThreadTraceNext && !wkThreadControl);
    logBuf[0] = 0;
    vmmCurrentThread = 0xc1460278UL;
    WkW120ThreadTrace(0x20, 0xc14c92b8UL, 0x246);
    CHECK(!strcmp(logBuf, "WKW120: thread trace message 0x00000020 subject 0xC14C92B8"
        " current 0xC1460278 flags 0x00000246\r\n"));
    CHECK(WkW120ThreadTraceNext == 1 && !maskDepth);
    vmmCurrentThread = 0;
    WkW120ThreadTraceNext = 0;
    for (i = 0; i < WK_THREAD_TRACE_COUNT + 3; ++i)
        WkW120ThreadTrace(0x1d + i % 5, 0x200 + i, 0x202 + (i & 1));
    CHECK(strstr(logBuf, "WKW120: thread trace message 0x0000001D subject 0x00000200"
        " current 0x00000000 flags 0x00000202\r\n") != NULL);
    logBuf[0] = 0;
    CHECK(WkW120ThreadTraceNext == WK_THREAD_TRACE_COUNT + 3);
    for (i = 3; i < WkW120ThreadTraceNext; ++i) {
        const volatile WK_THREAD_TRACE_ENTRY *entry =
            &WkW120ThreadTraceEntries[i % WK_THREAD_TRACE_COUNT];
        CHECK(entry->Message == 0x1d + i % 5 && entry->Subject == 0x200 + i &&
              entry->Flags == 0x202 + (i & 1));
    }
    CHECK(!maskDepth && !wkThreadControl);
}
#endif

static void commonEventTests(void)
{
    static const char start[] = "00000123 W120 3 0000\r\n";
    static const char status[] = "00000123 W120 3 0003 00000001\r\n";
    static const char stop[] = "00000123 W120 3 0001\r\n";
    char output[512];
    unsigned long bytes, total;
    int run;

    for (run = 0; run < 3; ++run) {
        fresh("C:\\WIN98");
        diagnosticsKey = eventSettings = 1;
        eventLevel = run ? WK_EVLOG_INFO : WK_EVLOG_WARN;
        eventMirror = run == 2;
        wkEventReady = wkLogExitRequested = eventQueries = 0;
        WkW120LogInit();
        WkLogSetAutoSave(0);
        WkLogClear();

        wkEventInit();
        eventLevel = WK_EVLOG_WARN;
        wkEventInit();
        CHECK(eventQueries == 2);
        WkEvLogEvent(WK_EVLOG_W120, WK_EVLOG_STATUS, WK_EVLOG_INFO, 1, 1, 0, 0, 0);
        WkW120VxdSystemExit();
        WkW120VxdSystemExit();
        CHECK(irqFlags == 0x200UL);
        bytes = WkLogRead(0, output, sizeof(output) - 1, &total);
        output[bytes] = 0;
        CHECK(bytes == total);
        if (!run) CHECK(!strstr(output, " W120 "));
        else {
            static const char stamped[] =
                "[00000123] 00000123 W120 3 0000\r\n"
                "[00000123] 00000123 W120 3 0003 00000001\r\n"
                "[00000123] 00000123 W120 3 0001\r\n";
            CHECK(!strncmp(output, stamped, sizeof(stamped) - 1));
        }
        CHECK((strstr(logBuf, start) != NULL) == (run == 2));
        CHECK((strstr(logBuf, status) != NULL) == (run == 2));
        CHECK((strstr(logBuf, stop) != NULL) == (run == 2));
        if (run == 2) CHECK(!strncmp(logBuf, start, sizeof(start) - 1) &&
                            !strncmp(logBuf + sizeof(start) - 1, status, sizeof(status) - 1) &&
                            !strncmp(logBuf + sizeof(start) + sizeof(status) - 2, stop, sizeof(stop) - 1));
    }
}

/* MmBadPointer's cell on the 98 family: a failed or zero reservation leaves
 * the cell NULL (the supplement then withholds the name, as
 * WkW120CanSupply98 reads that cell) and is retried at the next load; a
 * reservation is kept across reloads. */
static void testBadPointerCell(void)
{
    void *cell = NULL;
    reserveCalls = 0;
    CHECK(!WkW120PublishBadPointer(NULL) && !reserveCalls);
    reserveResult = 0xffffffffUL;
    CHECK(!WkW120PublishBadPointer(&cell) && !cell && reserveCalls == 1);
    reserveResult = 0;
    CHECK(!WkW120PublishBadPointer(&cell) && !cell && reserveCalls == 2);
    reserveResult = 0xc1230000UL;
    CHECK(WkW120PublishBadPointer(&cell) && cell == (void *)0xc1230000UL && reserveCalls == 3);
    cell = NULL;
    reserveResult = 0xc4560000UL;
    CHECK(WkW120PublishBadPointer(&cell) && cell == (void *)0xc1230000UL && reserveCalls == 3);
    reserveResult = 0;
    reserveCalls = 0;
}

int main(int argc, char **argv)
{
    unsigned long module = 0;
    void *p;
    static char longDir[300];

    const int fixedMap = MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE;

    if (mmap(vmmDdb, 8192, PROT_READ | PROT_WRITE, fixedMap, -1, 0) != vmmDdb ||
        mmap((void *)0x90000000u, 4096, PROT_NONE, fixedMap, -1, 0) != (void *)0x90000000u ||
        mmap((void *)(VMM_WINDOW_ADDRESS - 4096), 4096, PROT_READ | PROT_WRITE,
             fixedMap, -1, 0) != (void *)(VMM_WINDOW_ADDRESS - 4096) ||
        mmap((void *)VMM_WINDOW_ADDRESS, 4096, PROT_NONE, fixedMap, -1, 0) !=
            (void *)VMM_WINDOW_ADDRESS ||
        mmap((void *)0xffbfe000u, 4096, PROT_NONE, fixedMap, -1, 0) != (void *)0xffbfe000u) {
        int err = errno;
        int persona = personality(0xffffffff);
        (void)argc;
        /* A randomized 32-bit stack can occupy a fixture page; retry once
         * with a fixed layout. */
        if (err == EEXIST && persona != -1 && !(persona & ADDR_NO_RANDOMIZE) &&
            personality((unsigned long)persona | ADDR_NO_RANDOMIZE) != -1)
            execv("/proc/self/exe", argv);
        errno = err;
        perror("mapping VMM service-table fixtures");
        return 1;
    }
    resetVmmServices();
    WkW120LogInit();
#ifdef WK_W120_THREAD_CANDIDATE
    testThreadDeviceInit();
    commonEventTests();
    printf("candidate Device_Init: %u checks, %u failures\n", checks, failures);
    return failures != 0;
#endif
    testThreadBridge();
    testThreadDrainProvider();
#ifdef WK_W120_THREAD_TRACE
    testThreadTrace();
#endif
    testNativeInputs();
    platformCriticalExports();
    platformCompositePublication();
    p = wkAllocate(0, 16);
    CHECK(p && heapFlags == 1);
    wkFree(0, p);

    fresh("C:\\WINDOWS");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && module == 1);
    CHECK(!strcmp(loaded, "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"));
    CHECK(loadFlags == 4 && loadList == 0);
    fresh("C:\\WIN98\\");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0);
    CHECK(!strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKW120.SYS"));
    loadAnswer = -9;
    CHECK(wkDetect(0, 42) == 0 && !strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKD00042.SYS") && frees == 0);
    loadAnswer = 0;
    CHECK(wkDetect(0, 7) == 1 && frees == 1);
    loadAnswer = -2;
    CHECK(wkDetect(0, 7) == -1 && frees == 1);
    loadAnswer = WKW120_PELDR_UNDEFINEDDLL;
    CHECK(wkDetect(0, 7) == -1 && frees == 1);

    fresh(NULL);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == -1 && loads == 0);
    fresh("");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    memset(longDir, 'A', 250); longDir[250] = 0;
    fresh(longDir);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == -1 && loads == 0);

    /* The loader still uses a long SYSTEM path. The log prefix includes
     * the trailing backslash and must fit the save routine's limit. */
    longDir[0] = 'C'; longDir[1] = ':'; longDir[2] = '\\';
    longDir[199] = 0;
    fresh(longDir);
    CHECK(wkSystemFolder() != NULL && strlen(wkLogWindowsDirectory) == 200);
    longDir[199] = 'A';
    longDir[200] = 0;
    fresh(longDir);
    CHECK(wkSystemFolder() != NULL && !wkLogWindowsDirectory[0]);
    longDir[200] = 'A';
    longDir[sizeof(wkFolder) - 32] = 0;
    fresh(longDir);
    CHECK(wkSystemFolder() != NULL && !wkLogWindowsDirectory[0]);

    fresh("C:\\WINDOWS");
    factsSet = pageQuerySet = 0;
    debuggerPresent = 2;
    versionValue = "4.10.2222";
    pciSets = 0;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && factsSet == 1);
    CHECK(pciSets == 1 && !pciReader && !pciLocked);
    CHECK(pageQuerySet == 1);
    CHECK(receivedBuild == 2222 && receivedMinor == 10 && receivedDebugger == 2);
    loadAnswer = -9;
    CHECK(wkDetect(0, 100) == 0);
    CHECK(wkDetect(0, 101) == 0);
    /* No resident hal.dll module (record 0039, section 2): the bus name
     * is qualified by the supplement's boot import, not by the lookup. */
    CHECK(wkDetect(0, 102) == -1 && wkDetect(0, 103) == 0 && !cmSource);
    CHECK(wkLoad(0, "OTHER.SYS", &module) == 0 && pageQuerySet == 1);
    CHECK(wkDetect(0, 101) == 0);
    CHECK(!lookupSet);
    nativeNamespaces = nativeKernel = nativeHal = 1;
    cmPresent = 1;
    versionValue = "4.90.3000";
    pciPresent = 1;
    debuggerPresent = 0;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && factsSet == 2);
    CHECK(pageQuerySet == 2);
    CHECK(pciSets == 2 && pciReader && !pciLocked);
    if (pciReader) {
        unsigned char data[3] = {0xee, 0xee, 0xee};
        pciReads = 0;
        CHECK(pciReader(0, 3, data, 255, sizeof(data)) == 1 &&
            data[0] == 0xa5 && data[1] == 0xee && data[2] == 0xee);
        CHECK(pciReads == 2 && pciWidth == 1 && pciOffset == 255 && !pciLocked);
        pciReads = 0;
        CHECK(!pciReader(0, 3, data, 256, 1));
        CHECK(!pciReader(0, 3, data, 0xffffffffUL, 1));
        CHECK(!pciReader(0, 3, data, 0, 0));
        CHECK(!pciReader(0, 3, NULL, 0, 1));
        CHECK(!pciReader(256, 3, data, 0, 1));
        CHECK(!pciReader(0, 256, data, 0, 1));
        CHECK(pciReads == 0 && data[0] == 0xa5);
        CHECK(pciReader(0, 4, data, 0, sizeof(data)) == 2 &&
            data[0] == 0xff && data[1] == 0xff && data[2] == 0xee);
        data[0] = 0xee;
        CHECK(!pciReader(0, 4, data, 0, 1));
        CHECK(!pciReader(0, 4, data, 255, 1));
        CHECK(!pciReader(0, 3 | (1u << 5), data, 0, sizeof(data)));
        CHECK(!pciReader(1, 3, data, 0, sizeof(data)));
        CHECK(data[0] == 0xee && data[1] == 0xff && data[2] == 0xee);
    }
    CHECK(receivedBuild == 3000 && receivedMinor == 90 && receivedDebugger == 0);
    CHECK(lookupSet == 1 && nativeExport != NULL);
    CHECK(wkDetect(0, 102) == 0 && wkDetect(0, 103) == 0 && cmSource);
    if (cmSource) {
        unsigned visited = 0;
        CHECK(cmSource(seeCmBus, &visited) && visited == 1);
        cmPresent = 0;
        CHECK(!cmSource(seeCmBus, &visited) && visited == 1);
    }
    if (nativeExport) {
        CHECK(nativeExport("Collision") == &nativeKernel);
        CHECK(nativeExport("HalOnly") == &nativeHal);
        CHECK(!nativeExport("collision") && !nativeExport("Unknown"));
    }
    nativeKernel = nativeHal = 0;
    loadAnswer = 0;
    CHECK(wkDetect(0, 100) == 1);
    versionValue = "4.10.1998";
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && factsSet == 3);
    /* The first edition takes PsGetVersion as the later editions do. */
    CHECK(receivedBuild == 1998 && receivedMinor == 10 && wkDetect(0, 100) == 1);
    CHECK(wkDetect(0, 102) == -1 && wkDetect(0, 103) == 1);
    CHECK(pciSets == 3 && pciReader);
    /* 98 FE binds the CONFIGMG bus source too (neither XP_9X_BUS name
     * carries W120_SE_LATER). */
    cmPresent = 1;
    cmSource = NULL;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && cmSource && wkDetect(0, 102) == 1);
    cmPresent = 0;
    factsSet = 3;
    pciSets = 3;
    versionValue = "4.00.950";
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && factsSet == 4);
    CHECK(receivedBuild == 950 && receivedMinor == 0 && wkDetect(0, 100) == -1);
    CHECK(pageQuerySet == 5);
    versionValue = NULL;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && factsSet == 5);
    CHECK(!receivedBuild && wkDetect(0, 100) == -1);
    CHECK(pageQuerySet == 6);
    versionValue = "4.10.2222";
    loadAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
    pageQueryExport = 0;
    pageServicesSet = 0;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && pageQuerySet == 6);
    CHECK(wkDetect(0, 101) == -1 && wkDetect(0, 100) == 0 && !pageServicesSet);
    pageQueryExport = 1;
    pageQueryValid = 0;
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && pageQuerySet == 7);
    CHECK(pageServicesSet == 1);
    CHECK(wkDetect(0, 101) == -1 && wkDetect(0, 100) == 0);
    pageQueryValid = 1;

    {
        static const char *const versions[] = { "4.10.1998", "4.10.2222", "4.90.3000" };
        unsigned i;
        pageServicesSet = 0;
        for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
            versionValue = versions[i];
            CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && wkVersionQualified);
            CHECK(pageServicesSet == i + 1);
        }
        pageServicesExport = 0;
        CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && wkVersionQualified);
        CHECK(pageServicesSet == 3);
        pageServicesExport = 1;
        versionValue = "4.10.1999";
        CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && !wkVersionQualified);
        CHECK(pageServicesSet == 3);
        versionValue = "4.10.2222";
        CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && wkVersionQualified &&
              wkLaterVersionQualified && pageServicesSet == 4);
        bridgeEnabled = checkProfileOrder = 1;
        profileSetupStep = 0;
        loadAnswer = 0;
        nativeQueueSlot = (void *)0x1234;
        CHECK(wkAvsLoad(0, WKW120_SUPPLEMENT, &module) == 0 && profileSetupStep == 3);
        CHECK(wkAvsFree(0, module) == 0);
        /* FE can resolve the supplement's own remove-lock export
         * after publication, without becoming an SE/Me profile. */
        versionValue = "4.10.1998";
        profileSetupStep = 0; /* FE takes the later editions' names too. */
        CHECK(wkAvsLoad(0, WKW120_SUPPLEMENT, &module) == 0 && profileSetupStep == 3 &&
              wkVersionQualified && !wkLaterVersionQualified);
        CHECK(wkAvsFree(0, module) == 0);
        /* A supplement without the edition's export, as an upgrade cut short
         * leaves it, is not used on the first edition: it could be taken for
         * a later one. Both opens free it and say so. */
        oldSupplement = 1;
        {
            int before = frees;
            profileSetupStep = 1;
            logBuf[0] = 0;
            CHECK(wkAvsLoad(0, WKW120_SUPPLEMENT, &module) != 0 && !module && frees == before + 1);
            CHECK(profileSetupStep == 1 && strstr(logBuf, "older than WKW120.VXD"));
            logBuf[0] = 0;
            CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) != 0 && !module && frees == before + 2);
            CHECK(profileSetupStep == 1 && strstr(logBuf, "older than WKW120.VXD"));
            /* The later editions use it as before. */
            versionValue = "4.10.2222";
            logBuf[0] = 0;
            checkProfileOrder = 0;
            CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && !strstr(logBuf, "older than"));
            checkProfileOrder = 1;
        }
        oldSupplement = 0;
        versionValue = "4.10.2222";
        nativeQueueSlot = NULL;
        loadAnswer = WKW120_PELDR_UNDEFINEDIMPORT;
        bridgeEnabled = checkProfileOrder = 0;
        CHECK(wkLoad(0, WKW120_SUPPLEMENT, &module) == 0 && wkLaterVersionQualified);
    }
    optionTests();
    markFoundTests();
    markWrittenTests();
    markFailureTests();
    kmdfRegistrationMissingTests();
    kmdfColdEditionTests();
    testAvsWindowsDirectory();
    testAvsReadDriverImage();
    testCng();
    probeCases();
    apiHandoffCases();
    userMapperCases();
    usbdTests();
    portClsTests();
    testPlatformPower();
    testImageHold();
    testDeleteGuard();
    loggingTests();
    exitLoggingTests();
    hangLogPoints();
    coreLineWhole();
    retireTests();
    kmdfOptionTests();
    kmdfImageTests();
    kmdfImageFileLayoutTests();
    kmdfLogTests();
    kmdfRefusalLogTests();
    kmdfOwnFiles();
    kmdfOnlyBindings();
    kmdfBridgeFrees();
    deviceInitConfigurations();
    formatterAfterAliases();

    kmdfColdContextCases();
    kmdfStartRefusedCases();
    dosImageCases();
#ifdef WK_AVS_TRACE_TEST
    {
        const WK_AVS_IMAGE_PROBE *probe = ((const WK_AVS_9X_API *)wkAvsApi(WK_AVS_9X_ABI))->PrivateKs(WK_AVS_9X_IMAGE_PROBE);
        unsigned long bytes;
        void *data;
        int failure;
        CHECK(probe && probe->InitState() == 0x20000000);
        fresh("WINDOWS");
        wkSystemFolder();
        CHECK(!probe->Read("adopted.sys", imageAllocate, imageFree, &bytes) && !bytes && !imageCalls);
        fresh("D:\\WIN98\\");
        wkSystemFolder();
        CHECK(!probe->Read("a*.*", imageAllocate, imageFree, &bytes) && !bytes && !imageCalls);
        CHECK(!probe->Read("", imageAllocate, imageFree, &bytes) && !bytes && !imageCalls);
        CHECK(!probe->Read("a.", imageAllocate, imageFree, &bytes) && !bytes && !imageCalls);
        memset(longDir, 'a', sizeof(longDir) - 1);
        longDir[sizeof(longDir) - 1] = 0;
        CHECK(!probe->Read(longDir, imageAllocate, imageFree, &bytes) && !bytes && !imageCalls);
        for (failure = IMAGE_OK; failure <= IMAGE_CLOSE; ++failure) {
            const char *initTrace, *openTrace;
            imageFailure = failure;
            imageCalls = imageAllocations = imageFrees = 0;
            bytes = 99;
            if (failure == IMAGE_OK) imagePath = "D:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys";
            else {
                fresh("C:\\WINDOWS");
                wkSystemFolder();
                imagePath = "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\adopted.sys";
            }
            data = probe->Read("adopted.sys", imageAllocate, imageFree, &bytes);
            initTrace = strstr(traceBuf, "WKW120: IFSMgr VMM init state=0x20000000\r\n");
            openTrace = strstr(traceBuf, "WKW120: IFSMgr open\r\n");
            CHECK(initTrace && openTrace && initTrace < openTrace);
            CHECK(imageOps[0] == 0xd500);
            if (failure == IMAGE_OPEN) CHECK(imageCalls == 1);
            else {
                CHECK(imageOps[1] == 0xd800 && imageOps[imageCalls - 1] == 0xd700);
                if (failure == IMAGE_SIZE || failure == IMAGE_EMPTY || failure == IMAGE_ALLOC)
                    CHECK(imageCalls == 3);
                else CHECK(imageCalls == 4 && imageOps[2] == 0xd600);
            }
            CHECK(imageAllocations == (failure != IMAGE_OPEN && failure != IMAGE_SIZE && failure != IMAGE_EMPTY));
            CHECK(imageFrees == (failure == IMAGE_READ || failure == IMAGE_SHORT || failure == IMAGE_CLOSE));
            if (failure == IMAGE_OK)
                CHECK(data == imageData && bytes == sizeof(imageData) && imageData[3] == 0x5a);
            else CHECK(!data && !bytes);
        }
    }
#endif

    fixedPages();
    fePlatformGroups();
    feCriticalCall();
    testVmmServices();
    testDoubleByteFolder();
    testThreadDeviceInit();
    testBadPointerCell();
    commonEventTests();
    if (failures) { printf("FAIL: %d of %d WKW120.VXD adapter checks\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.VXD adapter checks: zeroed heap, the paths under SYSTEM\\WKW120 with and without\n"
        "the directory's backslash, KEEP_INIT as the last argument, a detector refused as absent, nothing\n"
        "loaded when the Windows directory is unknown, empty or too long, the option read (1 on, absent,\n"
        "wrong type, wrong size and off), the mark found giving 0 and deleted at Kernel32_Initialized, the mark\n"
        "written and flushed giving 1, a write or flush failing giving 0, the deletion and its flush,\n"
        "the AVStream probe, the USBD alias and fallback paths, the PortCls alias paths,\n"
        "the image hold, the IoDeleteDevice guard, KMDF registry metadata, unaligned base, absent page and\n"
        "address overflow, the running VMM's page services, and the log controls and file saves.\n", checks);
    return 0;
}
