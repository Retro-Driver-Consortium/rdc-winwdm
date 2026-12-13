/* Host tests for RDCN95.SYS (design record 0151, section 5).
 * The PE binder is real. The entry call is observed through a fake so the
 * fixture can exercise x86 relocation and imports on any test host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../ndis/wkn95t.h"

#define FAILURE 0xC0000001UL
#define FILE_SIZE 0x400u
#define FILE_HANDLE 7u
#define IMAGE_SIZE 0x2000u
#define ENTRY_RVA 0x1000u
#define EPOCH_2000 125911584000000000ULL

static const char validName[] = "Ab9_-$~!.sYs";
static const char *caseName;
static unsigned failures, checks;
#define CHECK(rule) do { \
    ++checks; \
    if (!(rule)) { \
        printf("FAIL %s:%d %s\n", caseName, __LINE__, #rule); \
        ++failures; \
    } \
} while (0)

static unsigned char fileBytes[FILE_SIZE], copyBytes[FILE_SIZE], imageBytes[IMAGE_SIZE];
static unsigned char cmos[0x33];
static unsigned uipReads, polls, version, irqFlags, lockCount;
static W95T_U32 milliseconds, biasType, biasValue, biasBytes;
static int keyMissing, valueMissing;
static unsigned regOpens, regQueries, regCloses;
static int openFails, endSeekFails, copyAllocationFails, imageAllocationFails;
static unsigned rewinds, failedRewind, nestedStatus, vxdIntStatus;
static W95T_U32 reportedSize, filePosition, initState;
static W95STATUS entryStatus;
static char events[24];
static unsigned eventCount;
static char traceText[2048];
static size_t traceLength;
static int fileOpen, copyAllocated, imageAllocated;
static int driverObject, registryPath;

WKPB_ENTRY Wk95tSystemNdis[] = { { "NdisAllocateMemory", NULL } };
const unsigned long Wk95tSystemNdisCount = sizeof(Wk95tSystemNdis) / sizeof(Wk95tSystemNdis[0]);

void Wk95tInitSystemNdis(void)
{
    Wk95tSystemNdis[0].Address = (void *)0x12345678UL;
}

static void event(char value)
{
    CHECK(eventCount < sizeof(events) - 1);
    if (eventCount < sizeof(events) - 1) events[eventCount++] = value;
}

void Wk95tDebugPort(const char *text)
{
    size_t length = strlen(text);
    CHECK(length < sizeof(traceText) - traceLength);
    if (length >= sizeof(traceText) - traceLength) return;
    memcpy(traceText + traceLength, text, length + 1);
    traceLength += length;
}

unsigned Wk95tVmmVersion(void)
{
    return version;
}

W95T_U32 Wk95tMilliseconds(void)
{
    CHECK(!(irqFlags & 0x200));
    return milliseconds;
}

W95T_U32 Wk95tRegOpenKey(W95T_U32 root, const char *path, W95T_U32 *key)
{
    CHECK(irqFlags & 0x200);
    CHECK(root == 0x80000002UL);
    CHECK(!strcmp(path, "System\\CurrentControlSet\\Control\\TimeZoneInformation"));
    ++regOpens;
    if (keyMissing) return 2;
    *key = 123;
    return 0;
}

W95T_U32 Wk95tRegQueryValueEx(W95T_U32 key, const char *name, void *reserved,
                             W95T_U32 *type, void *data, W95T_U32 *bytes)
{
    CHECK(irqFlags & 0x200);
    CHECK(key == 123 && !reserved && *bytes == sizeof(biasValue));
    CHECK(!strcmp(name, "ActiveTimeBias"));
    ++regQueries;
    if (valueMissing) return 2;
    *type = biasType;
    memcpy(data, &biasValue, sizeof(biasValue));
    *bytes = biasBytes;
    return 0;
}

W95T_U32 Wk95tRegCloseKey(W95T_U32 key)
{
    CHECK(irqFlags & 0x200);
    CHECK(key == 123);
    ++regCloses;
    return 0;
}

unsigned Wk95tCmos(unsigned index)
{
    if (index == 0x0A) {
        ++polls;
        if (polls == 1) CHECK(!(irqFlags & 0x200));
        if (uipReads) {
            --uipReads;
            return 0x80;
        }
    } else {
        CHECK(!(irqFlags & 0x200));
        CHECK(index < sizeof(cmos));
        CHECK(!uipReads);
    }
    return cmos[index];
}

unsigned Wk95tLock(void)
{
    unsigned flags = irqFlags;
    irqFlags &= ~0x200u;
    ++lockCount;
    return flags;
}

void Wk95tUnlock(unsigned flags)
{
    CHECK(!(irqFlags & 0x200));
    CHECK(lockCount > 0);
    --lockCount;
    irqFlags = flags;
}

W95T_U64 Wk95tMultiply32(W95T_U32 a, W95T_U32 b)
{
    return (W95T_U64)a * b;
}

unsigned Wk95tOpenFile(const char *name, char *path260, W95T_U32 *handle)
{
    event('o');
    CHECK(irqFlags & 0x200);
    CHECK(!fileOpen);
    CHECK(!strcmp(name, validName));
    if (openFails) return 1;
    memset(path260, 0, 260);
    memcpy(path260, name, sizeof(validName));
    *handle = FILE_HANDLE;
    fileOpen = 1;
    return 0;
}

unsigned Wk95tDosSeek(W95T_U32 handle, unsigned method, W95T_U32 *position)
{
    CHECK(handle == FILE_HANDLE && fileOpen);
    CHECK(method == 2 || method == 0);
    if (method == 2) {
        event('s');
        if (endSeekFails) return 1;
        filePosition = reportedSize;
    } else {
        event('b');
        if (++rewinds == failedRewind) return 1;
        filePosition = 0;
    }
    *position = filePosition;
    return 0;
}

static unsigned readFile(W95T_U32 handle, void *dest, W95T_U32 size, unsigned status)
{
    CHECK(handle == FILE_HANDLE && fileOpen && copyAllocated);
    CHECK(dest == copyBytes && size == FILE_SIZE && filePosition == 0);
    if (!status && dest == copyBytes && size == FILE_SIZE) {
        memcpy(dest, fileBytes, size);
        filePosition = size;
    }
    return status;
}

W95T_U32 Wk95tSystemInitState(void)
{
    return initState;
}

unsigned Wk95tReadNested(W95T_U32 handle, void *dest, W95T_U32 size)
{
    CHECK(initState < 0x40000000UL);
    event('n');
    return readFile(handle, dest, size, nestedStatus);
}

unsigned Wk95tReadVxdInt(W95T_U32 handle, void *dest, W95T_U32 size)
{
    event('v');
    CHECK(rewinds == (initState >= 0x40000000UL ? 1u : 2u));
    return readFile(handle, dest, size, vxdIntStatus);
}

void Wk95tDosClose(W95T_U32 handle)
{
    event('c');
    CHECK(handle == FILE_HANDLE && fileOpen);
    fileOpen = 0;
}

W95STATUS NdisAllocateMemory(void **address, unsigned length, unsigned flags,
                            WKN_U32 highestLow, long highestHigh)
{
    CHECK(!flags && highestLow == 0xFFFFFFFFUL && highestHigh == -1);
    if (length == FILE_SIZE) {
        event('p');
        CHECK(fileOpen && !copyAllocated && !imageAllocated);
        if (copyAllocationFails) return FAILURE;
        *address = copyBytes;
        copyAllocated = 1;
    } else {
        event('a');
        CHECK(length == IMAGE_SIZE && !fileOpen && copyAllocated && !imageAllocated);
        if (imageAllocationFails) return FAILURE;
        *address = imageBytes;
        imageAllocated = 1;
    }
    return 0;
}

void NdisFreeMemory(void *address, unsigned length, unsigned flags)
{
    CHECK(!fileOpen && !flags);
    if (address == copyBytes) {
        event('r');
        CHECK(copyAllocated && length == FILE_SIZE);
        copyAllocated = 0;
    } else {
        event('f');
        CHECK(imageAllocated && address == imageBytes && length == IMAGE_SIZE);
        imageAllocated = 0;
    }
}

static void write16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void write32(unsigned char *p, unsigned long value)
{
    write16(p, (unsigned)value);
    write16(p + 2, (unsigned)(value >> 16));
}

static W95T_U32 read32(const unsigned char *p)
{
    return p[0] | (W95T_U32)p[1] << 8 | (W95T_U32)p[2] << 16 | (W95T_U32)p[3] << 24;
}

/* One file-backed section contains two imports and one HIGHLOW relocation. */
static void makeImage(const char *module, const char *name)
{
    unsigned char *opt = fileBytes + 0x58, *sec = opt + 0xE0;
    unsigned char *raw = fileBytes + 0x200;
    memset(fileBytes, 0, sizeof(fileBytes));
    fileBytes[0] = 'M';
    fileBytes[1] = 'Z';
    write32(fileBytes + 0x3C, 0x40);
    write32(fileBytes + 0x40, 0x4550);
    write16(fileBytes + 0x44, 0x14C);
    write16(fileBytes + 0x46, 1);
    write16(fileBytes + 0x54, 0xE0);
    write16(opt, 0x10B);
    write32(opt + 16, ENTRY_RVA);
    write32(opt + 28, 0x10000);
    write32(opt + 56, IMAGE_SIZE);
    write32(opt + 60, 0x200);
    write32(opt + 92, 16);
    write32(opt + 104, 0x1020);
    write32(opt + 108, 40);
    write32(opt + 136, 0x10E0);
    write32(opt + 140, 12);
    memcpy(sec, ".text", 5);
    write32(sec + 8, 0x200);
    write32(sec + 12, ENTRY_RVA);
    write32(sec + 16, 0x200);
    write32(sec + 20, 0x200);
    write32(sec + 36, 0x60000020);
    write32(raw + 0x10, 0x11000);
    write32(raw + 0x20, 0x1050);
    write32(raw + 0x2C, 0x1070);
    write32(raw + 0x30, 0x1060);
    write32(raw + 0x50, 0x1080);
    write32(raw + 0x54, 0x10A0);
    strcpy((char *)raw + 0x70, module);
    strcpy((char *)raw + 0x82, name);
    strcpy((char *)raw + 0xA2, "NdisGetCurrentSystemTime");
    write32(raw + 0xE0, ENTRY_RVA);
    write32(raw + 0xE4, 12);
    write16(raw + 0xE8, 0x3010);
}

W95STATUS Wk95tCallEntry(unsigned char *entry, void *driver, void *path)
{
    event('e');
    CHECK(!fileOpen && !copyAllocated && imageAllocated);
    CHECK(entry == imageBytes + ENTRY_RVA);
    CHECK(driver == &driverObject && path == &registryPath);
    CHECK(read32(imageBytes + 0x1010) == (W95T_U32)(WKPB_ADDR)entry);
    CHECK(read32(imageBytes + 0x1060) == 0x12345678UL);
    CHECK(read32(imageBytes + 0x1064) == (W95T_U32)(WKPB_ADDR)&NdisGetCurrentSystemTime);
    return entryStatus;
}

static void reset(void)
{
    memset(Wk95tTarget.Image, 0, sizeof(Wk95tTarget.Image));
    memcpy(Wk95tTarget.Image, validName, sizeof(validName));
    Wk95tSystemNdis[0].Address = NULL;
    memset(cmos, 0, sizeof(cmos));
    cmos[0x07] = cmos[0x08] = 1;
    cmos[0x0B] = 2;
    cmos[0x32] = 0x20;
    uipReads = polls = 0;
    version = 0x0400;
    initState = 0x3FFFFFFFUL;
    irqFlags = 0x246;
    lockCount = 0;
    milliseconds = 1234;
    biasType = 4;
    biasBytes = sizeof(biasValue);
    biasValue = 0;
    keyMissing = 1;
    valueMissing = 0;
    regOpens = regQueries = regCloses = 0;
    openFails = endSeekFails = copyAllocationFails = imageAllocationFails = 0;
    rewinds = failedRewind = nestedStatus = vxdIntStatus = 0;
    reportedSize = sizeof(fileBytes);
    filePosition = 0;
    entryStatus = 0;
    memset(events, 0, sizeof(events));
    eventCount = 0;
    traceText[0] = '\0';
    traceLength = 0;
    fileOpen = copyAllocated = imageAllocated = 0;
    memset(copyBytes, 0, sizeof(copyBytes));
    makeImage("NDIS.SYS", "NdisAllocateMemory");
}

static void load(W95STATUS status, const char *expectedEvents, int retained)
{
    CHECK(DriverEntry(&driverObject, &registryPath) == status);
    CHECK(!strcmp(events, expectedEvents));
    CHECK(imageAllocated == retained);
    CHECK(!fileOpen && !copyAllocated && !lockCount && irqFlags == 0x246);
}

static W95T_U64 now(void)
{
    LARGE_INTEGER value;
    NdisGetCurrentSystemTime(&value);
    return (W95T_U64)value.QuadPart;
}

static void bcd24(void)
{
    cmos[0x00] = 0x56;
    cmos[0x02] = 0x34;
    cmos[0x04] = 0x23;
    uipReads = 2;
    load(0, "osbpncare", 1);
    CHECK(polls == 3);
    CHECK(now() == EPOCH_2000 + (23 * 3600ULL + 34 * 60 + 56) * 10000000);
    CHECK(regOpens == 1 && regQueries == 0 && regCloses == 0);
}

static void binary12(void)
{
    cmos[0x0B] = 4;
    cmos[0x04] = 0x80 | 11;
    cmos[0x02] = 18;
    cmos[0x00] = 32;
    cmos[0x32] = 20;
    load(0, "osbpncare", 1);
    CHECK(now() == EPOCH_2000 + (23 * 3600ULL + 18 * 60 + 32) * 10000000);
    reset();
    cmos[0x0B] = 4;
    cmos[0x04] = 12;
    cmos[0x02] = 18;
    cmos[0x00] = 32;
    cmos[0x32] = 20;
    load(0, "osbpncare", 1);
    CHECK(now() == EPOCH_2000 + (18 * 60ULL + 32) * 10000000);
}

static void century(void)
{
    cmos[0x32] = 0x21;
    load(0, "osbpncare", 1);
    CHECK(now() == EPOCH_2000 + 36525ULL * 864000000000ULL);
}

static void bias(void)
{
    keyMissing = 0;
    biasValue = 90;
    load(0, "osbpncare", 1);
    CHECK(now() == EPOCH_2000 + 90 * 600000000ULL);
    CHECK(regOpens == 1 && regQueries == 1 && regCloses == 1);
}

static void negativeBias(void)
{
    keyMissing = 0;
    biasType = 3;
    biasValue = (W95T_U32)-60;
    load(0, "osbpncare", 1);
    CHECK(now() == EPOCH_2000 - 60 * 600000000ULL);
}

static void unavailableBias(void)
{
    keyMissing = 0;
    valueMissing = 1;
    biasValue = 120;
    openFails = 1;
    load(FAILURE, "o", 0);
    CHECK(regOpens == 1 && regQueries == 1 && regCloses == 1);
    CHECK(now() == EPOCH_2000);
    valueMissing = 0;
    biasType = 1;
    CHECK(DriverEntry(&driverObject, &registryPath) == FAILURE);
    CHECK(now() == EPOCH_2000);
    biasType = 4;
    biasBytes = 3;
    CHECK(DriverEntry(&driverObject, &registryPath) == FAILURE);
    CHECK(now() == EPOCH_2000);
}

static void invalidDate(void)
{
    keyMissing = 0;
    biasValue = 120;
    cmos[0x08] = 0x13;
    openFails = 1;
    load(FAILURE, "o", 0);
    CHECK(now() == 12340000);
    cmos[0x08] = 0x02;
    cmos[0x07] = 0x30;
    CHECK(DriverEntry(&driverObject, &registryPath) == FAILURE);
    CHECK(now() == 12340000);
    milliseconds += 40;
    CHECK(now() == 12740000);
}

static void stuckCmos(void)
{
    cmos[0x0A] = 0x80;
    openFails = 1;
    load(FAILURE, "o", 0);
    CHECK(now() == 12340000);
}

static void wrap(void)
{
    W95T_U64 before, after;
    milliseconds = 0xFFFFFFFEUL;
    load(0, "osbpncare", 1);
    before = now();
    CHECK(before == EPOCH_2000);
    milliseconds = 0xFFFFFFFFUL;
    CHECK(now() == before + 10000);
    irqFlags = 0x46;
    milliseconds = 0;
    after = now();
    CHECK(after == before + 20000);
    CHECK(now() == after);
    milliseconds = 5;
    CHECK(now() == after + 50000);
    CHECK(!lockCount && irqFlags == 0x46);
}

static void refusedTarget(void)
{
    static const char *const badNames[] = {
        "", "123456789.sys", "a.sysx", "nodot", "a.", ".sys", "a..b",
        "x/y.sys", "a\\b.sys", "c:a.sys", "a b.sys", "a?.sys"
    };
    unsigned i;

    for (i = 0; i < sizeof(badNames) / sizeof(badNames[0]); ++i) {
        strcpy(Wk95tTarget.Image, badNames[i]);
        load(FAILURE, "", 0);
    }
    CHECK(!regOpens);
}

static void unterminatedTarget(void)
{
    memset(Wk95tTarget.Image, 'a', sizeof(Wk95tTarget.Image));
    load(FAILURE, "", 0);
    CHECK(strstr(traceText, "RDCN95: VMM version 00000400\n"
                            "RDCN95: target field refused\n"));
    CHECK(!regOpens);
}

static void refusedVersion(void)
{
    version = 0x040A;
    load(FAILURE, "", 0);
    CHECK(strstr(traceText, "RDCN95: VMM version 0000040A\n"
                            "RDCN95: not Windows 95, refused\n"));
    version = 0x045A;
    load(FAILURE, "", 0);
    CHECK(!regOpens);
}

static void success(void)
{
    char expected[512];
    size_t loadTraceLength;

    load(0, "osbpncare", 1);
    snprintf(expected, sizeof(expected),
             "RDCN95: DriverEntry driver %08X path %08X\n"
             "RDCN95: VMM version 00000400\n"
             "RDCN95: open %s status 00000000 handle 00000007\n"
             "RDCN95: file size 00000400\n"
             "RDCN95: init state 3FFFFFFF\n"
             "RDCN95: read nested 00000000\n"
             "RDCN95: image size 00002000\n"
             "RDCN95: allocate status 00000000 at %08X\n"
             "RDCN95: bind result 00000000\n"
             "RDCN95: calling image entry at %08X\n"
             "RDCN95: image entry returned 00000000\n",
             (W95T_U32)(WKPB_ADDR)&driverObject, (W95T_U32)(WKPB_ADDR)&registryPath,
             validName, (W95T_U32)(WKPB_ADDR)imageBytes,
             (W95T_U32)(WKPB_ADDR)(imageBytes + ENTRY_RVA));
    CHECK(!strcmp(traceText, expected));

    loadTraceLength = traceLength;
    now();
    now();
    CHECK(!strcmp(traceText + loadTraceLength, "RDCN95: first NdisGetCurrentSystemTime\n"));
}

static void otherModule(void)
{
    makeImage("other.sys", "NdisAllocateMemory");
    load(FAILURE, "osbpncarf", 0);
}

static void unknownName(void)
{
    makeImage("NDIS.SYS", "UnknownName");
    load(FAILURE, "osbpncarf", 0);
    CHECK(strstr(traceText, "RDCN95: bind result 00000006\n"
                            "RDCN95: unresolved NDIS.SYS!UnknownName\n"));
}

static void zeroEntryRva(void)
{
    write32(fileBytes + 0x58 + 16, 0);
    load(FAILURE, "osbpncarf", 0);
    CHECK(strstr(traceText, "RDCN95: image entry refused rva 00000000\n"));
}

static void nonExecutableEntryRva(void)
{
    write32(fileBytes + 0x58 + 0xE0 + 36, 0x40000040);
    load(FAILURE, "osbpncarf", 0);
}

static void outOfRangeEntryRva(void)
{
    write32(fileBytes + 0x58 + 16, IMAGE_SIZE);
    load(FAILURE, "osbpncarf", 0);
}

static void failedEntry(void)
{
    entryStatus = 0x40000001UL;
    load(entryStatus, "osbpncaref", 0);
}

static void failedOpen(void)
{
    openFails = 1;
    load(FAILURE, "o", 0);
    CHECK(strstr(traceText, "RDCN95: open Ab9_-$~!.sYs status 00000001 handle 00000000\n"));
}

static void failedEndSeek(void)
{
    endSeekFails = 1;
    load(FAILURE, "osc", 0);
    CHECK(strstr(traceText, "RDCN95: file size 00000000\n"));
}

static void refusedSize(void)
{
    reportedSize = 0;
    load(FAILURE, "osc", 0);
    CHECK(strstr(traceText, "RDCN95: file size 00000000\n"));
    reset();
    reportedSize = 64u * 1024 * 1024 + 1;
    load(FAILURE, "osc", 0);
    CHECK(strstr(traceText, "RDCN95: file size 04000001\n"));
}

static void failedFirstRewind(void)
{
    failedRewind = 1;
    load(FAILURE, "osbc", 0);
}

static void failedCopyAllocation(void)
{
    copyAllocationFails = 1;
    load(FAILURE, "osbpc", 0);
}

static void fallback(void)
{
    nestedStatus = 1;
    load(0, "osbpnbvcare", 1);
    CHECK(strstr(traceText, "RDCN95: read nested 00000001\n"
                            "RDCN95: read vxdint 00000000\n"
                            "RDCN95: image size 00002000\n"));
}

static void postInitRead(void)
{
    initState = 0x40000000UL;
    load(0, "osbpvcare", 1);
    CHECK(strstr(traceText, "RDCN95: init state 40000000\n"
                            "RDCN95: read vxdint 00000000\n"));
    CHECK(!strstr(traceText, "read nested"));

    reset();
    initState = 0x50000000UL;
    vxdIntStatus = 1;
    load(FAILURE, "osbpvcr", 0);
}

static void failedNestedRead(void)
{
    nestedStatus = 2;
    load(FAILURE, "osbpncr", 0);
    CHECK(strstr(traceText, "RDCN95: read nested 00000002\n"));
    CHECK(!strstr(traceText, "read vxdint"));
}

static void failedFallbackRewind(void)
{
    nestedStatus = 1;
    failedRewind = 2;
    load(FAILURE, "osbpnbcr", 0);
    CHECK(strstr(traceText, "RDCN95: read nested 00000001\n"));
    CHECK(!strstr(traceText, "read vxdint"));
}

static void failedVxdIntRead(void)
{
    nestedStatus = vxdIntStatus = 1;
    load(FAILURE, "osbpnbvcr", 0);
    CHECK(strstr(traceText, "RDCN95: read nested 00000001\n"
                            "RDCN95: read vxdint 00000001\n"));
}

static void badHeaders(void)
{
    fileBytes[0] = 0;
    load(FAILURE, "osbpncr", 0);
}

static void failedImageAllocation(void)
{
    imageAllocationFails = 1;
    load(FAILURE, "osbpncar", 0);
    CHECK(strstr(traceText, "RDCN95: allocate status C0000001 at 00000000\n"));
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        /* The success case checks the first clock call for this process. */
        { "success", success },
        { "bcd24", bcd24 }, { "binary12", binary12 }, { "century", century },
        { "bias", bias }, { "negativeBias", negativeBias },
        { "unavailableBias", unavailableBias }, { "invalidDate", invalidDate },
        { "stuckCmos", stuckCmos }, { "wrap", wrap },
        { "refusedTarget", refusedTarget }, { "unterminatedTarget", unterminatedTarget },
        { "refusedVersion", refusedVersion },
        { "otherModule", otherModule }, { "unknownName", unknownName },
        { "zeroEntryRva", zeroEntryRva }, { "nonExecutableEntryRva", nonExecutableEntryRva },
        { "outOfRangeEntryRva", outOfRangeEntryRva },
        { "failedEntry", failedEntry }, { "failedOpen", failedOpen },
        { "failedEndSeek", failedEndSeek }, { "refusedSize", refusedSize },
        { "failedFirstRewind", failedFirstRewind }, { "failedCopyAllocation", failedCopyAllocation },
        { "fallback", fallback }, { "postInitRead", postInitRead },
        { "failedNestedRead", failedNestedRead },
        { "failedFallbackRewind", failedFallbackRewind }, { "failedVxdIntRead", failedVxdIntRead },
        { "badHeaders", badHeaders }, { "failedImageAllocation", failedImageAllocation }
    };
    unsigned i, run = 0;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        caseName = cases[i].name;
        if (argc > 1 && strcmp(caseName, argv[1])) continue;
        reset();
        cases[i].run();
        ++run;
    }
    printf("wkn95t: %u cases, %u checks, %u failures\n", run, checks, failures);
    return failures || !run;
}
