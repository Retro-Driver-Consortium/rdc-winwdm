/* RDCN95.SYS (design record 0151, sections 3.1 and 3.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn95t.h"
#include <stdarg.h>

#define W95T_FAILURE 0xC0000001UL

#if defined(_MSC_VER)
__declspec(align(4))
#else
__attribute__((aligned(4)))
#endif
W95T_TARGET Wk95tTarget = { "RDCN95-TARGET", { 0 } };

typedef union {
    W95T_U64 Value;
    struct { W95T_U32 Low, High; } Words;
} W95T_TIME;

static W95T_U64 timeBase;
static W95T_U32 lastMs, wraps;
static int clockTraced;

/* The longest line holds the binder's 63-byte module and 127-byte name.
 * The format takes strings (%s) and fixed-width W95T_U32 values (%x). */
static void trace(const char *text, ...)
{
    static const char prefix[] = "RDCN95: ";
    static const char hex[] = "0123456789ABCDEF";
    char line[224], *out = line;
    const char *part;
    va_list args;

    for (part = prefix; *part; ++part) *out++ = *part;
    va_start(args, text);
    while (*text) {
        if (*text != '%') {
            *out++ = *text++;
            continue;
        }
        ++text;
        if (*text++ == 's') {
            part = va_arg(args, const char *);
            while (*part) *out++ = *part++;
        } else {
            W95T_U32 value = va_arg(args, W95T_U32);
            int shift;
            for (shift = 28; shift >= 0; shift -= 4)
                *out++ = hex[(value >> shift) & 15];
        }
    }
    va_end(args);
    *out++ = '\n';
    *out = 0;
    Wk95tDebugPort(line);
}

static int nameChar(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' ||
           c == '$' || c == '~' || c == '!';
}

static int targetName(char *name)
{
    const volatile W95T_TARGET *target = &Wk95tTarget;
    unsigned i, stem = 0, extension = 0;
    int dot = 0;

    for (i = 0; i < sizeof(target->Image); ++i) {
        char c = target->Image[i];
        if (!c) break;
        if (c == '.' && !dot) {
            dot = 1;
        } else {
            if (!nameChar(c)) return 0;
            if (dot) ++extension;
            else ++stem;
        }
        name[i] = c;
    }
    if (i == sizeof(target->Image) || stem < 1 || stem > 8 ||
        extension < 1 || extension > 3) return 0;
    name[i] = 0;
    return 1;
}

/* The low product contributes to both halves. Only the low word of
 * the high product survives the shift, so neither product needs _allmul. */
static W95T_U64 scale(W95T_U64 value, W95T_U32 factor)
{
    W95T_TIME input, low, high;
    input.Value = value;
    low.Value = Wk95tMultiply32(input.Words.Low, factor);
    high.Value = Wk95tMultiply32(input.Words.High, factor);
    low.Words.High += high.Words.Low;
    return low.Value;
}

static W95T_U64 timeBias(void)
{
    W95T_U32 key, type, minutes, result, bytes = sizeof(minutes);

    if (Wk95tRegOpenKey(0x80000002UL,
        "System\\CurrentControlSet\\Control\\TimeZoneInformation", &key)) return 0;
    result = Wk95tRegQueryValueEx(key, "ActiveTimeBias", 0, &type, &minutes, &bytes);
    Wk95tRegCloseKey(key);
    if (result || (type != 4 && type != 3) || bytes != sizeof(minutes)) return 0;

    /* The DWORD is a signed count of minutes, including when stored as
     * REG_BINARY (vxd_approx.c). Take its magnitude in unsigned arithmetic. */
    if (minutes & 0x80000000UL)
        return 0 - Wk95tMultiply32(0u - minutes, 600000000);
    return Wk95tMultiply32(minutes, 600000000);
}

static unsigned fromBcd(unsigned value, int binary)
{
    return binary ? value : (value >> 4) * 10 + (value & 15);
}

static void initClock(void)
{
    static const unsigned short before[] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365
    };
    W95T_U64 bias = timeBias(), seconds;
    unsigned flags = Wk95tLock();
    unsigned spins, status, second, minute, hour, day, month, year, century;
    unsigned y, days, secondsOfDay;
    int binary, pm, leap;

    timeBase = 0;
    wraps = 0;
    for (spins = 0; spins < 100000; ++spins)
        if (!(Wk95tCmos(0x0A) & 0x80)) break;
    if (spins == 100000) {
        lastMs = Wk95tMilliseconds();
        Wk95tUnlock(flags);
        return;
    }
    status = Wk95tCmos(0x0B);
    second = Wk95tCmos(0x00);
    minute = Wk95tCmos(0x02);
    hour = Wk95tCmos(0x04);
    day = Wk95tCmos(0x07);
    month = Wk95tCmos(0x08);
    year = Wk95tCmos(0x09);
    century = Wk95tCmos(0x32);
    lastMs = Wk95tMilliseconds();
    Wk95tUnlock(flags);

    binary = (status & 4) != 0;
    pm = !(status & 2) && (hour & 0x80);
    second = fromBcd(second, binary);
    minute = fromBcd(minute, binary);
    hour = fromBcd(hour & 0x7F, binary);
    if (!(status & 2)) hour = hour % 12 + (pm ? 12 : 0);
    day = fromBcd(day, binary);
    month = fromBcd(month, binary);
    year = fromBcd(year, binary);
    century = fromBcd(century, binary);
    year += century >= 19 && century <= 21 ? century * 100 : (year < 80 ? 2000 : 1900);
    leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month < 1 || month > 12 || day < 1 ||
        day > (unsigned)(before[month] - before[month - 1] + (month == 2 && leap))) return;

    y = year - 1601;
    days = y * 365 + y / 4 - y / 100 + y / 400 + before[month - 1] + day - 1;
    if (month > 2 && leap) ++days;
    secondsOfDay = hour * 3600 + minute * 60 + second;
    seconds = Wk95tMultiply32(days, 86400) + secondsOfDay;
    timeBase = scale(seconds, 10000000) + bias - Wk95tMultiply32(lastMs, 10000);
}

void W95API NdisGetCurrentSystemTime(PLARGE_INTEGER time)
{
    unsigned flags = Wk95tLock();
    W95T_U32 ms = Wk95tMilliseconds();
    int first = !clockTraced;
    W95T_TIME elapsed;

    clockTraced = 1;

    if (ms < lastMs) ++wraps;
    lastMs = ms;
    elapsed.Words.Low = ms;
    elapsed.Words.High = wraps;
    Wk95tUnlock(flags);
    time->QuadPart = timeBase + scale(elapsed.Value, 10000);
    if (first) trace("first NdisGetCurrentSystemTime");
}

#ifndef WKN95T_HOST_TEST
typedef W95STATUS (W95API *W95T_ENTRY)(void *, void *);
#define Wk95tCallEntry(entry, driver, registryPath) ((W95T_ENTRY)(entry))(driver, registryPath)
#endif

static void *readFile(const char *name, W95T_U32 *fileSize)
{
    char path[260];
    W95T_U32 handle = 0, position, initState;
    unsigned status;
    void *copy = 0;

    status = Wk95tOpenFile(name, path, &handle);
    trace("open %s status %x handle %x", name, status, handle);
    if (status) return 0;

    status = Wk95tDosSeek(handle, 2, fileSize);
    trace("file size %x", *fileSize);
    if (status || !*fileSize || *fileSize > 64UL * 1024 * 1024 ||
        Wk95tDosSeek(handle, 0, &position) ||
        NdisAllocateMemory(&copy, *fileSize, 0, 0xFFFFFFFFUL, -1L)) {
        Wk95tDosClose(handle);
        return 0;
    }

    initState = Wk95tSystemInitState();
    trace("init state %x", initState);
    /* The temporary V86 area's VMM services are initialization-only.
     * Windows 95 DDK VMM.INC: SYSSTATE_VXDINITCOMPLETED is 40000000h. */
    if (initState >= 0x40000000UL) {
        status = Wk95tReadVxdInt(handle, copy, *fileSize);
        trace("read vxdint %x", status);
    } else {
        status = Wk95tReadNested(handle, copy, *fileSize);
        trace("read nested %x", status);
        if (status == 1 && !Wk95tDosSeek(handle, 0, &position)) {
            status = Wk95tReadVxdInt(handle, copy, *fileSize);
            trace("read vxdint %x", status);
        }
    }
    Wk95tDosClose(handle);
    if (status) {
        NdisFreeMemory(copy, *fileSize, 0);
        return 0;
    }
    return copy;
}

W95STATUS W95API DriverEntry(void *driver, void *registryPath)
{
    static const WKPB_ENTRY supplement[] = {
        { "NdisGetCurrentSystemTime", (void *)&NdisGetCurrentSystemTime }
    };
    WKPB_RESOLVER resolvers[2];
    WKPB_RESULT result;
    char name[sizeof(Wk95tTarget.Image)];
    W95STATUS status;
    void *copy, *image = 0;
    unsigned char *entry;
    W95T_U32 fileSize = 0;
    unsigned imageSize, version;
    int bound;

    trace("DriverEntry driver %x path %x",
          (W95T_U32)(WKPB_ADDR)driver, (W95T_U32)(WKPB_ADDR)registryPath);
    version = Wk95tVmmVersion();
    trace("VMM version %x", version);
    if (!targetName(name)) {
        trace("target field refused");
        return W95T_FAILURE;
    }
    if (version != 0x0400) {
        trace("not Windows 95, refused");
        return W95T_FAILURE;
    }

    initClock();
    copy = readFile(name, &fileSize);
    if (!copy) return W95T_FAILURE;

    imageSize = (unsigned)WkPbImageSize(copy, fileSize);
    trace("image size %x", imageSize);
    if (!imageSize) {
        NdisFreeMemory(copy, fileSize, 0);
        return W95T_FAILURE;
    }

    status = NdisAllocateMemory(&image, imageSize, 0, 0xFFFFFFFFUL, -1L);
    trace("allocate status %x at %x", (W95T_U32)status, (W95T_U32)(WKPB_ADDR)image);
    if (status) {
        NdisFreeMemory(copy, fileSize, 0);
        return W95T_FAILURE;
    }

    Wk95tInitSystemNdis();
    resolvers[0].Module = "ndis.sys";
    resolvers[0].Table = supplement;
    resolvers[0].Count = sizeof(supplement) / sizeof(supplement[0]);
    resolvers[0].Callback = 0;
    resolvers[0].Context = 0;
    resolvers[1] = resolvers[0];
    resolvers[1].Table = Wk95tSystemNdis;
    resolvers[1].Count = Wk95tSystemNdisCount;
    bound = WkPbBind(copy, fileSize, image, imageSize, (WKPB_ADDR)image,
                     resolvers, 2, &result);
    NdisFreeMemory(copy, fileSize, 0);
    trace("bind result %x", (W95T_U32)bound);
    if (bound != WKPB_OK) {
        if (bound == WKPB_UNRESOLVED)
            trace("unresolved %s!%s", (const char *)result.Module, (const char *)result.Name);
        NdisFreeMemory(image, imageSize, 0);
        return W95T_FAILURE;
    }
    if (!result.EntryRva || !WkPbExecutableRva(image, imageSize, result.EntryRva)) {
        trace("image entry refused rva %x", (W95T_U32)result.EntryRva);
        NdisFreeMemory(image, imageSize, 0);
        return W95T_FAILURE;
    }

    entry = (unsigned char *)image + result.EntryRva;
    trace("calling image entry at %x", (W95T_U32)(WKPB_ADDR)entry);
    status = Wk95tCallEntry(entry, driver, registryPath);
    trace("image entry returned %x", (W95T_U32)status);
    if (status) NdisFreeMemory(image, imageSize, 0);
    return status;
}
