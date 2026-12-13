/* The WDM 1.20 opt-in's approximations on the VMM backend (design record
 * 0042, section 3.4): the three names that are missing without the option,
 * read by the loader's resolver only with it. Each is approximate where it
 * is declared.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmcpu.h"

ULONG WK_CDECL WkPlatFpuEmulated(VOID);
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info);   /* vxd_plat.asm */
ULONG WK_CDECL WkPlatTestFdiv(VOID);
ULONG WK_CDECL WkPlatReadTscLow(VOID);

static LONGLONG timeBias95, bootBias95;
static BOOLEAN haveTimeBias95;
static ULONG timerRequests95;

VOID WkVxd95RefreshTimeBias(VOID)
{
    WK_HKEY key;
    ULONG type, bytes = sizeof(LONG);
    LONG minutes, result;
    ULONG flags;
    LONGLONG bias;

    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\Control\\TimeZoneInformation", &key) != WK_ERROR_SUCCESS) return;
    result = WkPlatRegQueryValue(key, "ActiveTimeBias", &type, &minutes, &bytes);
    WkPlatRegCloseKey(key);
    /* Win9x stores four little-endian bytes. Accept both registry encodings. */
    if (result != WK_ERROR_SUCCESS || (type != 4 && type != 3) || bytes != sizeof(minutes)) return;

    bias = (LONGLONG)minutes * 600000000L;
    flags = WkPlatDisable();
    if (!haveTimeBias95) bootBias95 = bias;
    timeBias95 = bias;
    haveTimeBias95 = TRUE;
    WkPlatRestore(flags);
}

LONGLONG WkVxd95BootBias(VOID)
{
    ULONG flags = WkPlatDisable();
    LONGLONG bias = bootBias95;
    WkPlatRestore(flags);
    return bias;
}

static LONGLONG readTimeBias95(VOID)
{
    ULONG flags = WkPlatDisable();
    LONGLONG bias = timeBias95;
    WkPlatRestore(flags);
    return bias;
}

static VOID NTAPI exSystemTimeToLocalTime95(PLARGE_INTEGER system, PLARGE_INTEGER local)
{
    local->QuadPart = (LONGLONG)((ULONGLONG)system->QuadPart - readTimeBias95());
}

static VOID NTAPI exLocalTimeToSystemTime95(PLARGE_INTEGER local, PLARGE_INTEGER system)
{
    system->QuadPart = (LONGLONG)((ULONGLONG)local->QuadPart + readTimeBias95());
}

static ULONG NTAPI exSetTimerResolution95(ULONG desired, BOOLEAN set)
{
    ULONG flags = WkPlatDisable();
    (void)desired;
    if (set) {
        if (timerRequests95 != 0xffffffffUL) ++timerRequests95;
    } else if (timerRequests95) --timerRequests95;
    WkPlatRestore(flags);
    return WkPlatTimerIncrement95();
}

/* The identity. The VMM backend's system time is the CMOS clock's, which
 * Windows 95 keeps in local time (record 0042, section 3.4), so a time the
 * backend gave converts to itself; a UTC time from elsewhere is off by the
 * bias. Approximate, the exact form (record 0040, section 3.1) is release 2. */
static VOID NTAPI exSystemTimeToLocalTime(PLARGE_INTEGER system, PLARGE_INTEGER local)
{
    *local = *system;
}
static VOID NTAPI exLocalTimeToSystemTime(PLARGE_INTEGER local, PLARGE_INTEGER system)
{
    *system = *local;
}

/* The shared core (wdmcpu.c) over the CPUID leaves and CR4 gathered once. */
static WK_CPU_INFO cpuInfo;
static BOOLEAN cpuRead, fdivRead, fdivErratum;
static ULONG sharedAlignment = 64;
static ULONG readCacheGeometry(PULONG alignment);

ULONG NTAPI WkVxd95SharedAlignment(VOID) { return sharedAlignment; }

/* RtlRandomEx (record 0123): the next value of the caller's own sequence,
 * kept in *seed, in 0 to MAXLONG - 1 as the WDK documents; the generator of
 * WDMHOST's fallback (host/hwdm600.c), stepped once more past MAXLONG so that
 * the sequence keeps its full cycle less that one value. */
ULONG NTAPI WkVxd95RandomEx(PULONG seed)
{
    ULONG next = (*seed * 214013UL + 2531011UL) & 0x7fffffffUL;
    if (next == 0x7fffffffUL) next = (next * 214013UL + 2531011UL) & 0x7fffffffUL;
    *seed = next;
    return next;
}

/* RtlCaptureStackBackTrace (record 0123), for the own framework's tag
 * tracker (its verifier's, off unless a client's settings turn it on). The
 * VMM keeps no unwind data for a hosted image and an image built without
 * frame pointers cannot be walked safely, so no frame is captured: the count
 * 0 and the hash 0, what NT returns when it cannot walk a stack. */
USHORT NTAPI WkVxd95CaptureStackBackTrace(ULONG skip, ULONG count, PVOID *frames, PULONG hash)
{
    (void)skip;
    (void)count;
    (void)frames;
    if (hash) *hash = 0;
    return 0;
}
static VOID readCpuInfo(VOID)
{
    ULONG flags = WkPlatDisable();
    if (!cpuRead) {
        WkPlatCpuInfo(&cpuInfo);
        cpuInfo.Cr0 = WkPlatFpuEmulated() ? WK_CR0_EM : 0;
        cpuRead = TRUE;
    }
    WkPlatRestore(flags);
}

static BOOLEAN NTAPI exIsProcessorFeaturePresent(ULONG feature)
{
    readCpuInfo();
    return (BOOLEAN)WkCpuFeature(feature, &cpuInfo);
}

VOID WkVxd95InitExecutive(VOID)
{
    ULONG flags;
    readCpuInfo();
    flags = WkPlatDisable();
    if (!fdivRead) {
        if (cpuInfo.Features & 1) fdivErratum = (BOOLEAN)WkPlatTestFdiv();
        if (cpuInfo.Features || cpuInfo.IntelSignature)
            (void)readCacheGeometry(&sharedAlignment);
        fdivRead = TRUE;
    }
    WkPlatRestore(flags);
    WkVxd95RefreshTimeBias();
}

#ifndef _MSC_VER
VOID WkPlatPrefetchLeaf(ULONG leaf, PULONG registers);
VOID WkPlatPrefetchHint(ULONG_PTR address);
#else
static VOID WkPlatPrefetchLeaf(ULONG leaf, PULONG registers)
{
    __asm {
        mov eax, leaf
        xor ecx, ecx
        cpuid
        mov esi, registers
        mov [esi], eax
        mov [esi+4], ebx
        mov [esi+8], ecx
        mov [esi+12], edx
    }
}

static VOID WkPlatPrefetchHint(ULONG_PTR address)
{
    __asm {
        mov eax, address
        _emit 0x0f
        _emit 0x18
        _emit 0x00              /* prefetchnta [eax] */
    }
}
#endif

static ULONG prefetchStride = 32;

static ULONG readCacheGeometry(PULONG alignment)
{
    ULONG regs[4], repeats, i, j, stride = 32;
    BOOLEAN intel;
    WkPlatPrefetchLeaf(0, regs);
    if (regs[1] == 0x68747541UL && regs[3] == 0x69746e65UL && regs[2] == 0x444d4163UL) {
        ULONG maxLeaf;
        WkPlatPrefetchLeaf(0x80000000UL, regs);
        maxLeaf = regs[0];
        if (alignment && maxLeaf >= 0x80000006UL) {
            ULONG line;
            WkPlatPrefetchLeaf(0x80000006UL, regs);
            line = regs[2] & 0xff;
            if (line > *alignment) *alignment = line;
        }
        if (maxLeaf >= 0x80000005UL) {
            ULONG line;
            WkPlatPrefetchLeaf(0x80000005UL, regs);
            line = regs[2] & 0xff;
            if (line) return line;
        }
        return stride;
    }
    intel = regs[1] == 0x756e6547UL && regs[3] == 0x49656e69UL && regs[2] == 0x6c65746eUL;
    if (regs[0] < 2) return stride;
    WkPlatPrefetchLeaf(2, regs);
    repeats = regs[0] & 0xff;
    for (;;) {
        for (i = 0; i < 4; ++i) {
            if (regs[i] & 0x80000000UL) continue;
            for (j = i ? 0 : 8; j < 32; j += 8) {
                ULONG descriptor = (regs[i] >> j) & 0xff;
                if (alignment && intel && descriptor >= 0x79 && descriptor <= 0x7c)
                    *alignment = 128;
                if (descriptor == 0xf1) stride = 128;
                if (stride < 64 && (descriptor == 0x2c || descriptor == 0xf0 ||
                    (descriptor >= 0x66 && descriptor <= 0x68))) stride = 64;
            }
        }
        if (repeats <= 1) return stride;
        --repeats;
        WkPlatPrefetchLeaf(2, regs);
    }
}

static VOID FASTCALL prefetch95(PVOID buffer, ULONG bytes)
{
    ULONG_PTR address = (ULONG_PTR)buffer;
    ULONG stride = prefetchStride;
    for (;;) {
        WkPlatPrefetchHint(address);
        if (bytes <= stride) break;
        address += stride;
        bytes -= stride;
    }
}

static VOID FASTCALL prefetchUnavailable(PVOID buffer, ULONG bytes)
{
    (void)buffer;
    (void)bytes;
}

PVOID WkVxd95Prefetch(VOID)
{
    readCpuInfo();
    if (!(cpuInfo.Features & (1u << 25))) return (PVOID)prefetchUnavailable;
    prefetchStride = readCacheGeometry(NULL);
    return (PVOID)prefetch95;
}

/* CR0.EM, read at each call, answers the emulated x87 and withholds MMX
 * and 3DNow; the division test's answer is the one WkVxd95InitExecutive
 * cached. */
static BOOLEAN NTAPI exIsProcessorFeaturePresent95(ULONG feature)
{
    WK_CPU_INFO info;
    readCpuInfo();
    info = cpuInfo;
    info.Cr0 = WkPlatFpuEmulated() ? WK_CR0_EM : 0;
    info.DivideErrata = fdivErratum;
    return (BOOLEAN)WkCpuFeature(feature, &info);
}

/* XP DDK ntddk.h:6864-6871. The two register arguments are pointers,
 * and EDX:EAX returns the value that was in destination. */
static LONGLONG FASTCALL compareExchange64(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    return WkCcCompareExchange64(destination, *exchange, *comparand);
}

static LONGLONG FASTCALL compareExchange64Up(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    ULONG flags = WkPlatDisable();
    LONGLONG previous = *destination;
    if (previous == *comparand) *destination = *exchange;
    WkPlatRestore(flags);
    return previous;
}

PVOID WkVxdXpCompareExchange64(VOID)
{
    ULONG signature;
    if (!exIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE)) return NULL;
    signature = cpuInfo.IntelSignature;
    /* Intel 242480-041 errata 52 and 81, and the OverDrive erratum 70.
     * The myB2 (0582h) is the documented fixed family 5 stepping. */
    if ((signature & 0x0ff00f00UL) == 0x00500UL && (signature & 0x3fffUL) != 0x582)
        return (PVOID)compareExchange64Up;
    return (PVOID)compareExchange64;
}

const WK_EXPORT WkApproximateExports[] = {
    { "ExSystemTimeToLocalTime", (PVOID)exSystemTimeToLocalTime },
    { "ExLocalTimeToSystemTime", (PVOID)exLocalTimeToSystemTime },
    { "ExIsProcessorFeaturePresent", (PVOID)exIsProcessorFeaturePresent },
    { NULL, NULL }
};

/* The loader's lookup in the table above, only with the option (record
 * 0042, section 3.4): NULL without it, and NULL for a name not there. */
static char approxLower(char c) { return (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
static BOOLEAN approxSame(const char *a, const char *b)
{
    while (*a && approxLower(*a) == approxLower(*b)) { ++a; ++b; }
    return approxLower(*a) == approxLower(*b);
}

/* The override bound without the option: the processor features, whose
 * form does what Windows XP's does (record 0090). */
BOOLEAN WkVxd95ExecutiveDefault(const char *name)
{
    return approxSame(name, "ExIsProcessorFeaturePresent");
}

/* Whether the processor has RDTSC, for the UUID allocator's jitter. */
BOOLEAN WkVxd95HasTsc(VOID)
{
    readCpuInfo();
    return (cpuInfo.Features & (1u << 4)) != 0;
}

BOOLEAN WkVxd95ExecutiveOverride(const char *name, PVOID *address)
{
    if (approxSame(name, "ExIsProcessorFeaturePresent"))
        *address = (PVOID)exIsProcessorFeaturePresent95;
    else if (approxSame(name, "ExSystemTimeToLocalTime"))
        *address = haveTimeBias95 ? (PVOID)exSystemTimeToLocalTime95 : NULL;
    else if (approxSame(name, "ExLocalTimeToSystemTime"))
        *address = haveTimeBias95 ? (PVOID)exLocalTimeToSystemTime95 : NULL;
    else if (approxSame(name, "ExSetTimerResolution"))
        *address = (PVOID)exSetTimerResolution95;
    else return FALSE;
    return TRUE;
}
PVOID WkApproximateLookup(BOOLEAN optedIn, const char *name)
{
    const WK_EXPORT *x;
    for (x = optedIn ? WkApproximateExports : NULL; x && x->Name; ++x) {
        const char *a = x->Name, *b = name;
        /* ASCII case folded, as the loader matches every kernel name. */
        while (*a && approxLower(*a) == approxLower(*b)) { ++a; ++b; }
        if (approxLower(*a) == approxLower(*b)) return x->Address;
    }
    return NULL;
}
