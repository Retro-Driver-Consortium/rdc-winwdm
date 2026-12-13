/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

typedef PVOID (NTAPI *MDL2K_MAP)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE,
                                PVOID, ULONG, MM_PAGE_PRIORITY);
typedef PVOID (NTAPI *MDL2K_LEGACY_MAP)(PMDL, KPROCESSOR_MODE);
typedef NTSTATUS (NTAPI *MDL2K_PROTECT)(PMDL, ULONG);
typedef PVOID (NTAPI *MDL2K_LOOKUP)(PUNICODE_STRING);

#define MDL2K_SOURCE 0x91010000UL
#define MDL2K_ALIAS  0xe0102000UL
#define MDL2K_NOT_MAPPED ((NTSTATUS)0xc0000019L)
#define MDL2K_BAD_PROTECT ((NTSTATUS)0xc0000045L)

static ULONG mdl2kDirectory[4096], mdl2kSource[4], mdl2kAlias[4];
static ULONG mdl2kCr4, mdl2kCr0, mdl2kPatLow, mdl2kPatHigh;
static ULONG_PTR mdl2kSystemStart = 0x80000000UL;
static ULONG mdl2kMapCalls, mdl2kUnmaps, mdl2kCache, mdl2kBugcheck, mdl2kPriority;
static ULONG mdl2kTbCalls, mdl2kProtectFlushes, mdl2kMapFlushes;
static ULONG mdl2kCacheFlushes;
static CCHAR mdl2kCpuCount = 1;
static ULONG mdl2kForcePteBits;
static PVOID mdl2kBase;
static CSHORT mdl2kNativeFlags;
static KPROCESSOR_MODE mdl2kMode;
static int mdl2kRunning, mdl2kExhausted, mdl2kForceShortcut;
static int mdl2kNoRanges, mdl2kNoFlush, mdl2kNoMap, mdl2kNoSystemStart;

static struct {
    MDL Header;
    PFN_NUMBER Frame;
} mdl2kWitness;
static PVOID mdl2kWitnessPage;
static ULONG mdl2kWitnessBits, mdl2kWitnessHighXor, mdl2kWitnessTouches;

PMDL NTAPI IoAllocateMdl(PVOID base, ULONG length, BOOLEAN secondary, BOOLEAN chargeQuota, PIRP irp)
{
    CHECK(mdl2kRunning && base && length == PAGE_SIZE && !secondary && !chargeQuota && !irp);
    memset(&mdl2kWitness, 0, sizeof(mdl2kWitness));
    mdl2kWitnessPage = base;
    mdl2kWitness.Header.Size = sizeof(mdl2kWitness);
    mdl2kWitness.Header.StartVa = (PVOID)MDL2K_SOURCE;
    mdl2kWitness.Header.ByteCount = length;
    return &mdl2kWitness.Header;
}

VOID NTAPI MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    CHECK(mdl == &mdl2kWitness.Header && mode == KernelMode && operation == IoModifyAccess);
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl2kWitness.Frame = (mdl2kCr4 & 0x20) ? 0x101234 : 0x1234;
}

VOID MmUnlockPages(PMDL mdl)
{
    CHECK(mdl == &mdl2kWitness.Header && (mdl->MdlFlags & MDL_PAGES_LOCKED) &&
          !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
}

VOID IoFreeMdl(PMDL mdl)
{
    CHECK(mdl == &mdl2kWitness.Header && !(mdl->MdlFlags & MDL_PAGES_LOCKED));
    mdl2kWitnessPage = NULL;
}

void WkMdl2kTestTouchAlias(PVOID address)
{
    CHECK(address == (PVOID)MDL2K_ALIAS && mdl2kWitnessPage);
    ++mdl2kWitnessTouches;
    mdl2kAlias[0] |= 0x40;
}

static ULONG mdl2kEntryWords(void) { return (mdl2kCr4 & 0x20) ? 2 : 1; }

volatile ULONG *WkMdl2kTestEntry(ULONG_PTR address)
{
    ULONG_PTR dir = mdl2kEntryWords() == 2 ? 0xc0600000UL : 0xc0300000UL;
    ULONG_PTR source = 0xc0000000UL + (MDL2K_SOURCE >> 12) * mdl2kEntryWords() * 4;
    ULONG_PTR alias = 0xc0000000UL + (MDL2K_ALIAS >> 12) * mdl2kEntryWords() * 4;
    if (address >= dir && address < dir + mdl2kEntryWords() * mdl2kEntryWords() * 4096)
        return &mdl2kDirectory[(address - dir) / 4];
    if (address >= source && address < source + sizeof(mdl2kSource))
        return &mdl2kSource[(address - source) / 4];
    if (address >= alias && address < alias + sizeof(mdl2kAlias))
        return &mdl2kAlias[(address - alias) / 4];
    CHECK(0 && "unexpected self-map access");
    return &mdl2kAlias[0];
}

ULONG WkMdl2kTestCr0(void) { return mdl2kCr0; }

void WkMdl2kTestPat(ULONG *words)
{
    words[0] = mdl2kPatLow;
    words[1] = mdl2kPatHigh;
}

void WkMdl2kTestCpu(ULONG *cr4, ULONG *features)
{
    *cr4 = mdl2kCr4;
    *features = 0x10000UL;
}

void WkMdl2kTestFlushCaches(void)
{
    ++mdl2kCacheFlushes;
    CHECK(mdl2kCacheFlushes <= mdl2kMapFlushes);
}

static ULONG *mdl2kPde(ULONG_PTR va)
{
    ULONG shift = mdl2kEntryWords() == 2 ? 21 : 22;
    return &mdl2kDirectory[(va >> shift) * mdl2kEntryWords()];
}

static void NTAPI mdl2kFlush(BOOLEAN invalid, BOOLEAN all)
{
    ++mdl2kTbCalls;
    CHECK(all);
    if (invalid) {
        ++mdl2kProtectFlushes;
        CHECK(KeGetCurrentIrql() <= DISPATCH_LEVEL);
    } else
        ++mdl2kMapFlushes;
}

static PVOID NTAPI mdl2kRanges(void)
{
    LARGE_INTEGER *ranges = calloc(6, sizeof(*ranges));
    CHECK(ranges != NULL);
    ranges[0].QuadPart = 0x100000;
    ranges[1].QuadPart = 0x08000000;
    ranges[2].QuadPart = 0x100000000LL;
    ranges[3].QuadPart = 0x04000000;
    return ranges;
}

static PVOID NTAPI mdl2kNativeMap(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE cache,
    PVOID base, ULONG bugcheck, MM_PAGE_PRIORITY priority)
{
    PPFN_NUMBER frame = MmGetMdlPfnArray(mdl);
    ULONG i, bits = cache == MmNonCached ? 0x18 : cache == MmWriteCombined ? 0x08 : 0;
    ULONG count = (mdl->ByteCount + mdl->ByteOffset + 4095) >> 12;
    ++mdl2kMapCalls;
    mdl2kCache = cache;
    mdl2kBase = base;
    mdl2kMode = mode;
    mdl2kBugcheck = bugcheck;
    mdl2kPriority = priority;
    mdl2kNativeFlags = mdl->MdlFlags;
    if (mode == UserMode)
        return base;
    if (mdl == &mdl2kWitness.Header) {
        CHECK(mode == KernelMode && cache == 3 && !base && !bugcheck &&
              priority == NormalPagePriority && (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL));
        mdl2kAlias[0] = (frame[0] << 12) | mdl2kWitnessBits;
        if (mdl2kEntryWords() == 2)
            mdl2kAlias[1] = (frame[0] >> 20) ^ mdl2kWitnessHighXor;
        mdl->MappedSystemVa = (PVOID)MDL2K_ALIAS;
    } else if (count == 1 && frame[0] < 0x20000 && (cache == MmCached || mdl2kForceShortcut)) {
        mdl->MappedSystemVa = (PVOID)(0x80000000UL + ((ULONG_PTR)frame[0] << 12) + mdl->ByteOffset);
    } else {
        if (mdl2kExhausted) {
            if (bugcheck && !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL))
                KeBugCheckEx(0x3f, 0, 0, 0, 0);
            return NULL;
        }
        if (mdl2kForcePteBits)
            bits = mdl2kForcePteBits;
        for (i = 0; i < count && i < 2; ++i) {
            ULONG j = i * mdl2kEntryWords();
            mdl2kAlias[j] = (frame[i] << 12) | bits | 3;
            if (mdl2kEntryWords() == 2)
                mdl2kAlias[j + 1] = frame[i] >> 20;
        }
        mdl->MappedSystemVa = (PVOID)(MDL2K_ALIAS + mdl->ByteOffset);
    }
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    return mdl->MappedSystemVa;
}

static PVOID NTAPI mdl2kNativeLegacy(PMDL mdl, KPROCESSOR_MODE mode)
{
    return mdl2kNativeMap(mdl, mode, MmCached, NULL, TRUE, (MM_PAGE_PRIORITY)0x20);
}

static void mdl2kNativeUnmap(PVOID base, PMDL mdl)
{
    if (!mdl2kRunning)
        return;
    ++mdl2kUnmaps;
    CHECK(mdl->MappedSystemVa == base && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl->MdlFlags &= ~MDL_MAPPED_TO_SYSTEM_VA;
    memset(mdl2kAlias, 0, sizeof(mdl2kAlias));
}

static BOOLEAN mdl2kNameIs(PUNICODE_STRING name, const char *text)
{
    size_t i, length = strlen(text);
    if (name->Length != length * sizeof(WCHAR))
        return FALSE;
    for (i = 0; i < length; ++i)
        if (name->Buffer[i] != (WCHAR)text[i])
            return FALSE;
    return TRUE;
}

static PVOID NTAPI mdl2kLookup(PUNICODE_STRING name)
{
    if (mdl2kNameIs(name, "MmMapLockedPagesSpecifyCache"))
        return mdl2kNoMap ? NULL : (PVOID)mdl2kNativeMap;
    if (mdl2kNameIs(name, "MmMapLockedPages"))
        return (PVOID)mdl2kNativeLegacy;
    if (mdl2kNameIs(name, "KeFlushEntireTb"))
        return mdl2kNoFlush ? NULL : (PVOID)mdl2kFlush;
    if (mdl2kNameIs(name, "KeNumberProcessors"))
        return &mdl2kCpuCount;
    if (mdl2kNameIs(name, "MmGetPhysicalMemoryRanges"))
        return mdl2kNoRanges ? NULL : (PVOID)mdl2kRanges;
    if (mdl2kNameIs(name, "MmSystemRangeStart"))
        return mdl2kNoSystemStart ? NULL : &mdl2kSystemStart;
    return fakeSystemLookup(name);
}

static PVOID mdl2kResolve(const char *text)
{
    WCHAR buffer[40];
    UNICODE_STRING name;
    MDL2K_LOOKUP lookup = form("MmGetSystemRoutineAddress");
    size_t i, length = strlen(text);
    for (i = 0; i <= length; ++i)
        buffer[i] = (WCHAR)text[i];
    RtlInitUnicodeString(&name, buffer);
    return lookup(&name);
}

static void mdl2kEnterWitness(ULONG cr4, ULONG patLow, ULONG bits, ULONG parent, ULONG highXor)
{
    WkW120State = 0;
    mdl2kUnknownLogs = 0;
    mdl2kCr4 = cr4;
    mdl2kCr0 = 0x10000;
    mdl2kPatLow = patLow;
    mdl2kPatHigh = 0x00070406UL;
    mdl2kMapCalls = mdl2kUnmaps = mdl2kTbCalls = mdl2kProtectFlushes = mdl2kMapFlushes = mdl2kCacheFlushes = 0;
    mdl2kForcePteBits = 0;
    mdl2kExhausted = mdl2kForceShortcut = 0;
    memset(mdl2kDirectory, 0, sizeof(mdl2kDirectory));
    memset(mdl2kSource, 0, sizeof(mdl2kSource));
    memset(mdl2kAlias, 0, sizeof(mdl2kAlias));
    *mdl2kPde(MDL2K_SOURCE) = 3;
    *mdl2kPde(MDL2K_ALIAS) = parent;
    mdl2kWitnessBits = bits;
    mdl2kWitnessHighXor = highXor;
    mdl2kWitnessTouches = 0;
    WkW120SetSystemLookup((PVOID)mdl2kLookup);
    WkW120SetOptions(1);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(!mdl2kWitnessPage && mdl2kMapCalls == mdl2kUnmaps);
    *mdl2kPde(MDL2K_ALIAS) = 3;
    mdl2kMapCalls = mdl2kUnmaps = 0;
}

static void mdl2kEnter(ULONG cr4, ULONG patLow)
{
    mdl2kEnterWitness(cr4, patLow, 0x63, 3, 0);
    CHECK(mdl2kWitnessTouches == (ULONG)(!mdl2kNoMap && !mdl2kNoSystemStart));
}

typedef struct {
    MDL Header;
    PFN_NUMBER Frame[2];
} MDL2K_FIXTURE;

static PMDL mdl2kBuild(MDL2K_FIXTURE *fixture, PFN_NUMBER first, PFN_NUMBER next)
{
    memset(fixture, 0, sizeof(*fixture));
    fixture->Header.Size = sizeof(*fixture);
    fixture->Header.MdlFlags = MDL_PAGES_LOCKED;
    fixture->Header.ByteCount = next ? 8192 - 24 : 4096 - 24;
    fixture->Header.ByteOffset = 24;
    fixture->Header.StartVa = (PVOID)MDL2K_SOURCE;
    fixture->Frame[0] = first;
    fixture->Frame[1] = next;
    return &fixture->Header;
}

static void mdl2kCheckMapping(MDL2K_MAP map, PMDL mdl, ULONG request, ULONG native, ULONG bits)
{
    PVOID alias = map(mdl, KernelMode, (MEMORY_CACHING_TYPE)request, NULL, FALSE, NormalPagePriority);
    CHECK(alias == (PVOID)(MDL2K_ALIAS + mdl->ByteOffset));
    CHECK(mdl2kCache == native && (mdl2kAlias[0] & 0x98) == bits);
    if (alias)
        MmUnmapLockedPages(alias, mdl);
}

static void mdl2kMapCases(void)
{
    static const ULONG native[] = { 0, 3, 2, 3, 0, 2 };
    static const ULONG bits[] = { 0x18, 0, 0x08, 0, 0x18, 0x08 };
    MDL2K_FIXTURE fixture;
    PMDL mdl;
    MDL2K_MAP map;
    MDL2K_LEGACY_MAP plain;
    PVOID alias;
    ULONG i, calls;

    mdl2kEnter(0x10, 0x00070106);
    map = (MDL2K_MAP)mdl2kResolve("MmMapLockedPagesSpecifyCache");
    plain = (MDL2K_LEGACY_MAP)mdl2kResolve("MmMapLockedPages");
    CHECK(map && map != mdl2kNativeMap);
    CHECK(plain && plain != mdl2kNativeLegacy);
    if (!map) map = mdl2kNativeMap;
    if (!plain) plain = mdl2kNativeLegacy;
    mdl = mdl2kBuild(&fixture, 0x1234, 0);
    alias = plain(mdl, KernelMode);
    CHECK(alias == (PVOID)(MDL2K_ALIAS + 24) && mdl2kCache == 3 && mdl2kPriority == 0x20 &&
          mdl2kBugcheck == TRUE && mdl2kBase == NULL);
    if (alias)
        MmUnmapLockedPages(alias, mdl);

    /* Each request over a source whose own mapping has that type. */
    for (i = 0; i < sizeof(native) / sizeof(native[0]); ++i) {
        mdl2kSource[0] = (fixture.Frame[0] << 12) | 3 | bits[i];
        mdl2kCheckMapping(map, mdl, i, native[i], bits[i]);
    }
    CHECK(mdl2kMapFlushes == 4 && mdl2kCacheFlushes == 4);
    /* RAM whose cache type cannot be read (no valid source entry, or a
     * user address): a cached request maps as the native mapper does, an
     * uncached or write-combined one is refused before the native mapper
     * could make a differently cached alias. */
    mdl2kSource[0] = 0;
    calls = mdl2kMapCalls;
    CHECK(!map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) && mdl2kMapCalls == calls);
    CHECK(!map(mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority) && mdl2kMapCalls == calls);
    mdl2kCheckMapping(map, mdl, MmCached, 3, 0);
    mdl->StartVa = (PVOID)0x00410000UL;
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3;
    calls = mdl2kMapCalls;
    CHECK(!map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) && mdl2kMapCalls == calls);
    mdl->StartVa = (PVOID)MDL2K_SOURCE;
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3;
    mdl2kCheckMapping(map, mdl, MmNonCached, 3, 0);
    mdl2kSource[0] |= 0x18;
    mdl2kCheckMapping(map, mdl, MmCached, 0, 0x18);
    mdl2kSource[0] ^= 0x1000;           /* the entry maps another frame */
    calls = mdl2kMapCalls;
    CHECK(!map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) && mdl2kMapCalls == calls);
    mdl2kSource[0] ^= 0x1000;
    mdl2kCpuCount = 2;
    calls = mdl2kCacheFlushes;
    mdl2kCheckMapping(map, mdl, MmNonCached, 0, 0x18);
    CHECK(mdl2kCacheFlushes == calls);
    mdl2kCpuCount = 1;
    mdl = mdl2kBuild(&fixture, 0x50000, 0);
    mdl->MdlFlags |= MDL_IO_SPACE;
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3;
    mdl2kCheckMapping(map, mdl, MmNonCached, 0, 0x18);
    /* A frame outside RAM keeps the caller's type without a readable source. */
    mdl = mdl2kBuild(&fixture, 0x50000, 0);
    mdl2kSource[0] = 0;
    mdl2kCheckMapping(map, mdl, MmNonCached, 0, 0x18);
    /* ... and with a readable write-back source entry, I/O flag clear. */
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3;
    mdl2kCheckMapping(map, mdl, MmNonCached, 0, 0x18);
    mdl = mdl2kBuild(&fixture, 0x1234, 0x1235);
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3;
    calls = mdl2kMapCalls;
    alias = map(mdl, KernelMode, MmNonCached, NULL, TRUE, NormalPagePriority);
    CHECK(!alias && mdl2kMapCalls == calls);
    if (alias) MmUnmapLockedPages(alias, mdl);

    mdl = mdl2kBuild(&fixture, 0x1234, 0);
    mdl2kForceShortcut = 1;
    calls = mdl2kUnmaps;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) &&
          mdl2kUnmaps == calls + 1 && !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl2kForceShortcut = 0;
    mdl2kSource[0] = (fixture.Frame[0] << 12) | 3 | 0x08; /* a write-combined source */
    mdl2kForcePteBits = 0x10;
    calls = mdl2kUnmaps;
    CHECK(!map(mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority) &&
          mdl2kUnmaps == calls + 1 && !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl2kForcePteBits = 0;

    mdl2kExhausted = 1;
    bugCheckAllowed = 1;
    bugChecks = 0;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !bugChecks);
    mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, TRUE, NormalPagePriority) &&
          !bugChecks && !mdl2kBugcheck && (mdl2kNativeFlags & MDL_MAPPING_CAN_FAIL));
    mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    CHECK(!plain(mdl, KernelMode) && bugChecks == 1 && mdl2kBugcheck);
    bugCheckAllowed = 0;
    alias = map(mdl, UserMode, (MEMORY_CACHING_TYPE)5, (PVOID)0x234000, 2, NormalPagePriority);
    CHECK(alias == (PVOID)0x234000 && mdl2kMode == UserMode && mdl2kCache == 5 &&
          mdl2kBugcheck == 2 && mdl2kPriority == NormalPagePriority);
}

static void mdl2kLargeCases(ULONG cr4, PFN_NUMBER first)
{
    MDL2K_FIXTURE fixture;
    PMDL mdl = mdl2kBuild(&fixture, first, first + 1);
    PVOID alias;
    ULONG *pde;
    MDL2K_MAP map;

    mdl2kEnter(cr4, 0x00070106);
    map = (MDL2K_MAP)mdl2kResolve("MmMapLockedPagesSpecifyCache");
    if (!map) map = mdl2kNativeMap;
    pde = mdl2kPde(0x82000000UL);
    *pde = ((first + 1) << 12) | 0x83;
    if (cr4 & 0x20)
        pde[1] = (first + 1) >> 20;
    alias = map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority);
    CHECK(!alias && !mdl2kMapCalls && !mdl2kMapFlushes);
    if (alias) MmUnmapLockedPages(alias, mdl);
    mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    alias = map(mdl, KernelMode, MmWriteCombined, NULL, TRUE, NormalPagePriority);
    CHECK(!alias && !mdl2kMapCalls);
    if (alias) MmUnmapLockedPages(alias, mdl);
    mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    xpTerminalArmed = 1;
    if (setjmp(xpTerminal) == 0) {
        alias = map(mdl, KernelMode, (MEMORY_CACHING_TYPE)5, NULL, TRUE, NormalPagePriority);
        CHECK(0 && "large-page conflict must bugcheck");
        if (alias) MmUnmapLockedPages(alias, mdl);
    } else {
        CHECK(xpStopCode == 0x1a && xpStopParameters[0] == 0x1000 &&
              xpStopParameters[1] == (ULONG_PTR)mdl && xpStopParameters[2] == first + 1 &&
              xpStopParameters[3] == 2);
    }
    xpTerminalArmed = 0;
    mdl2kCheckMapping(map, mdl, MmCached, 3, 0);
}

static void mdl2kProtectCases(ULONG cr4, PFN_NUMBER frame)
{
    MDL2K_FIXTURE fixture;
    PMDL mdl = mdl2kBuild(&fixture, frame, frame + 1);
    ULONG countWords, before, high;
    MDL2K_PROTECT protect;

    mdl2kEnter(cr4, 0x00070106);
    protect = (MDL2K_PROTECT)mdl2kResolve("MmProtectMdlSystemAddress");
    CHECK(protect != NULL);
    if (!protect) return;
    CHECK(protect(mdl, 0) == MDL2K_NOT_MAPPED);
    mdl->MappedSystemVa = (PVOID)(MDL2K_ALIAS + 24);
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    CHECK(protect(mdl, 0) == MDL2K_BAD_PROTECT);
    CHECK(protect(mdl, 1) == STATUS_NOT_SUPPORTED && !mdl2kTbCalls);
    irql = DISPATCH_LEVEL + 1;
    CHECK(protect(mdl, 2) == STATUS_INVALID_PARAMETER);
    irql = PASSIVE_LEVEL;
    CHECK(mdl2kWitnessTouches == 1 && !mdl2kUnknownLogs); /* UP 0063h template. */
    countWords = mdl2kEntryWords();
    before = (frame << 12) | 0x9b;
    high = (frame >> 20) | 0x80000000UL;
    mdl2kAlias[0] = before;
    mdl2kAlias[countWords] = ((frame + 1) << 12) | 0x03;
    if (countWords == 2) {
        mdl2kAlias[1] = high;
        mdl2kAlias[3] = high;
    }
    mdl2kAlias[countWords] ^= 0x1000;
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && mdl2kAlias[0] == before && !mdl2kTbCalls);
    mdl2kAlias[countWords] ^= 0x1000;
    mdl->Size = sizeof(MDL) + sizeof(PFN_NUMBER);
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && mdl2kAlias[0] == before && !mdl2kTbCalls);
    mdl->Size = sizeof(fixture);
    CHECK(protect(mdl, 2) == STATUS_SUCCESS && mdl2kAlias[0] == (before & ~2UL) &&
          !(mdl2kAlias[countWords] & 2) && mdl2kProtectFlushes == 1);
    CHECK(protect(mdl, 0x10) == STATUS_SUCCESS && protect(mdl, 0x20) == STATUS_SUCCESS &&
          mdl2kProtectFlushes == 3);
    CHECK(protect(mdl, 0x40) == STATUS_SUCCESS && protect(mdl, 4) == STATUS_SUCCESS &&
          mdl2kAlias[0] == (before | 0x40) && mdl2kProtectFlushes == 5);
    CHECK(countWords != 2 || (mdl2kAlias[1] == high && mdl2kAlias[3] == high));
    mdl2kAlias[countWords] &= ~1UL;
    bugCheckAllowed = 1;
    bugChecks = 0;
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && bugChecks == 1 && xpStopCode == 0x1a &&
          xpStopParameters[0] == 0x1235 && xpStopParameters[1] == (ULONG_PTR)mdl &&
          xpStopParameters[2] == 0xc0000000UL + ((MDL2K_ALIAS >> 12) + 1) * countWords * 4 &&
          xpStopParameters[3] == mdl2kAlias[countWords] && mdl2kProtectFlushes == 5);
    bugCheckAllowed = 0;
    mdl2kAlias[countWords] |= 1;
    *mdl2kPde(MDL2K_ALIAS) |= 0x80;
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && mdl2kProtectFlushes == 5);
    mdl->MappedSystemVa = (PVOID)(MDL2K_SOURCE + 24);
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && mdl2kProtectFlushes == 5);
    mdl->MappedSystemVa = (PVOID)(MDL2K_ALIAS + 24);
    mdl2kCr0 = 0;
    CHECK(protect(mdl, 2) == STATUS_NOT_SUPPORTED && mdl2kProtectFlushes == 5);
    MmUnmapLockedPages(mdl->MappedSystemVa, mdl);
}

static void mdl2kRestrictedProtectCases(ULONG cr4, ULONG witness, ULONG parent, ULONG highXor,
                                       BOOLEAN split)
{
    static const ULONG readOnly[] = { 0x02, 0x10, 0x20 };
    static const ULONG writable[] = { 0x04, 0x40 };
    PFN_NUMBER frame = (cr4 & 0x20) ? 0x101234 : 0x1234;
    MDL2K_FIXTURE fixture;
    PMDL mdl = mdl2kBuild(&fixture, frame, 0);
    ULONG before = (frame << 12) | 0x21;
    ULONG high = (frame >> 20) | 0x80000000UL;
    ULONG i;
    MDL2K_PROTECT protect;

    mdl2kEnterWitness(cr4, 0x00070106, witness, parent, highXor);
    CHECK(mdl2kWitnessTouches == (ULONG)split && mdl2kUnknownLogs == (unsigned)!split);
    protect = (MDL2K_PROTECT)mdl2kResolve("MmProtectMdlSystemAddress");
    CHECK(protect != NULL);
    if (!protect) return;
    mdl->MappedSystemVa = (PVOID)(MDL2K_ALIAS + 24);
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    mdl2kAlias[0] = before | 0x42 | (split ? 0x800 : 0);
    mdl2kAlias[1] = high;
    for (i = 0; i < sizeof(readOnly) / sizeof(readOnly[0]); ++i) {
        CHECK(protect(mdl, readOnly[i]) == STATUS_NOT_SUPPORTED);
        CHECK(mdl2kAlias[0] == (before | 0x42 | (split ? 0x800 : 0)) &&
              mdl2kAlias[1] == high && !mdl2kTbCalls);
    }
    for (i = 0; i < sizeof(writable) / sizeof(writable[0]); ++i) {
        mdl2kAlias[0] = before;
        CHECK(protect(mdl, writable[i]) == STATUS_SUCCESS);
        CHECK(mdl2kAlias[0] == (before | 0x42 | (split ? 0x800 : 0)) &&
              mdl2kAlias[1] == high && mdl2kProtectFlushes == i + 1);
    }
    MmUnmapLockedPages(mdl->MappedSystemVa, mdl);
}

static void mdl2kRefusals(void)
{
    MDL2K_FIXTURE fixture;
    PMDL mdl = mdl2kBuild(&fixture, 0x1234, 0);
    MDL2K_MAP map;
    mdl2kEnter(0x10, 0x00070406);
    map = (MDL2K_MAP)mdl2kResolve("MmMapLockedPagesSpecifyCache");
    if (!map) map = mdl2kNativeMap;
    CHECK(!map(mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    CHECK(!map(mdl, KernelMode, (MEMORY_CACHING_TYPE)6, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    /* A nonpaged-pool MDL (MmBuildMdlForNonPagedPool) maps a fresh alias, as XP. */
    mdl->MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    mdl2kCheckMapping(map, mdl, MmCached, 3, 0);
    CHECK(mdl2kMapCalls == 1);
    mdl2kMapCalls = 0;
    mdl = mdl2kBuild(&fixture, 0x1234, 0);
    mdl->MdlFlags = 0;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl = mdl2kBuild(&fixture, 0x1234, 0);
    mdl->Size = sizeof(MDL);
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl->Size = sizeof(fixture);
    irql = DISPATCH_LEVEL + 1;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    irql = PASSIVE_LEVEL;
    mdl = mdl2kBuild(&fixture, 0x1234, 0x1235);
    mdl->StartVa = (PVOID)0xfffff000;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl = mdl2kBuild(&fixture, 0x100000, 0);
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl = mdl2kBuild(&fixture, 0x1234, 0);
    mdl2kNoRanges = 1;
    mdl2kEnter(0x10, 0x00070106);
    CHECK(!map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl2kNoRanges = 0;
    mdl2kNoFlush = 1;
    mdl2kEnter(0x10, 0x00070106);
    CHECK(!map(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl2kNoFlush = 0;
    mdl2kNoSystemStart = 1;
    mdl2kEnter(0x10, 0x00070106);
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl2kNoSystemStart = 0;
    mdl2kNoMap = 1;
    mdl2kEnter(0x10, 0x00070106);
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl2kNoMap = 0;
}

static void mdl2kTruncatedSize(void)
{
    enum { Frames = 64 * 1024 * 1024 / 4096 + 2 };
    static struct {
        MDL Header;
        PFN_NUMBER Frame[Frames];
    } fixture;
    MDL2K_LEGACY_MAP plain;
    MDL2K_MAP map;
    MDL2K_PROTECT protect;
    PMDL mdl = &fixture.Header;
    ULONG i;

    mdl2kEnter(0x10, 0x00070106);
    plain = (MDL2K_LEGACY_MAP)mdl2kResolve("MmMapLockedPages");
    CHECK(plain && plain != mdl2kNativeLegacy);
    if (!plain)
        return;

    mdl->Size = (CSHORT)(USHORT)(sizeof(*mdl) + sizeof(fixture.Frame));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->StartVa = (PVOID)MDL2K_SOURCE;
    mdl->ByteOffset = 24;
    mdl->ByteCount = Frames * 4096UL - mdl->ByteOffset;
    for (i = 0; i < Frames; ++i)
        fixture.Frame[i] = 0x1234 + i;

    CHECK((USHORT)mdl->Size < sizeof(*mdl) + sizeof(fixture.Frame));
    CHECK(mdl->ByteCount > 64UL * 1024 * 1024);
    CHECK(mappedVa && plain(mdl, KernelMode) == mappedVa);
    CHECK(mappedMode == KernelMode && mappedFlagsSeen == MDL_PAGES_LOCKED);
    mdl->Size = (CSHORT)(USHORT)(sizeof(*mdl) + sizeof(fixture.Frame) + sizeof(PFN_NUMBER));
    CHECK(plain(mdl, KernelMode) == mappedVa);
    /* A partial MDL can use a larger allocation than its own PFN span. */
    mdl->MdlFlags = MDL_PARTIAL;
    mdl->ByteCount -= 2 * 4096UL;
    CHECK(sizeof(*mdl) + (Frames - 2) * sizeof(PFN_NUMBER) > 0xffffUL);
    CHECK(plain(mdl, KernelMode) == mappedVa);
    CHECK(mappedMode == KernelMode && mappedFlagsSeen == MDL_PARTIAL);
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->ByteCount += 2 * 4096UL;
    map = (MDL2K_MAP)mdl2kResolve("MmMapLockedPagesSpecifyCache");
    protect = (MDL2K_PROTECT)mdl2kResolve("MmProtectMdlSystemAddress");
    CHECK(map && protect);
    if (!map || !protect)
        return;
    CHECK(!map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) && !mdl2kMapCalls);
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    mdl->MappedSystemVa = (PVOID)(MDL2K_ALIAS + mdl->ByteOffset);
    CHECK(protect(mdl, 2) == MDL2K_NOT_MAPPED && !mdl2kTbCalls);
}

static void testMdl2k(void)
{
    mdl2kRunning = 1;
    mdl2kMapCases();
    mdl2kTruncatedSize();
    mdl2kLargeCases(0x10, 0x13ff);
    mdl2kLargeCases(0x20, 0x1001ff);
    mdl2kProtectCases(0x10, 0x1234);
    mdl2kProtectCases(0x20, 0x101234);
    mdl2kRestrictedProtectCases(0x10, 0x863, 3, 0, TRUE);
    mdl2kRestrictedProtectCases(0x20, 0x863, 3, 0, TRUE);
    mdl2kRestrictedProtectCases(0x10, 0x862, 3, 0, FALSE); /* absent */
    mdl2kRestrictedProtectCases(0x10, 0x861, 3, 0, FALSE); /* read-only */
    mdl2kRestrictedProtectCases(0x10, 0x867, 3, 0, FALSE); /* user */
    mdl2kRestrictedProtectCases(0x10, 0xa63, 3, 0, FALSE); /* copy-on-write */
    mdl2kRestrictedProtectCases(0x10, 0x863, 0x83, 0, FALSE); /* large PDE */
    mdl2kRestrictedProtectCases(0x20, 0x863, 3, 1, FALSE); /* wrong high PFN */
    mdl2kRefusals();
    mdl2kRunning = 0;
    asDefault();
}
