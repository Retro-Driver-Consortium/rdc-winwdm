/* Native NBUF and NT MDL fixtures for record 0129.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define MDL_CANARY 0x1937bceaU
typedef union {
    struct { PMDL Next; PVOID Va; PVOID Pool; unsigned Length, Guard; } Common;
    struct { PMDL Next; unsigned Guard, Length; PVOID Pool; PVOID Va; } Safe;
} TEST_NBUF;
typedef struct {
    unsigned Before;
    MDL Mdl;
    unsigned Pages[4];
    unsigned After;
} TEST_MDL;

static int mdlSafeLayout, mdlNativeFail, mdlFailAt, mdlAttempts, mdlBuilt, mdlLive, twinsLive;
static int mdlNativeMaps, mdlNativeUnmaps, mdlNativeFrees, mdlMapFails;
static TEST_NBUF *mdlTwin;
static unsigned nativeBufferPools;
static int bufferPoolTag, dmaPoolTag, dmaPoolLive;
static int dmaStarts, dmaCompletes, dmaRegisterFrees, dmaReturnZero;
static unsigned dmaLength;
static PVOID dmaVa;
static PMDL dmaExpectedBuffer;
static BOOLEAN dmaWrite;
static struct {
    PMDL Buffer;
    PVOID Adapter, Va;
    unsigned Length;
} dmaNative[4];
static unsigned packetVariantAlloc, packetVariantFree;
static int missingMdlProvider;
static MDL mdlForeign;

static MDL *fixtureMdl(PMDL mdl)
{
    TEST_MDL *test = (TEST_MDL *)((PUCHAR)mdl - FIELD_OFFSET(TEST_MDL, Mdl));
    CHECK(test->Before == MDL_CANARY && test->After == MDL_CANARY);
    return &test->Mdl;
}

static VOID fixtureBuffer(TEST_NBUF *b, PMDL next, PVOID va, PVOID pool, unsigned length)
{
    memset(b, 0, sizeof(*b));
    if (mdlSafeLayout) {
        b->Safe.Next = next; b->Safe.Guard = MDL_CANARY;
        b->Safe.Va = va; b->Safe.Length = length; b->Safe.Pool = pool;
    } else {
        b->Common.Next = next; b->Common.Guard = MDL_CANARY;
        b->Common.Va = va; b->Common.Length = length; b->Common.Pool = pool;
    }
}

static VOID fixtureQuery(PMDL mdl, PVOID *va, unsigned *length)
{
    TEST_NBUF *b = (TEST_NBUF *)mdl;
    callback();
    if (mdlSafeLayout) {
        CHECK(b->Safe.Guard == MDL_CANARY);
        *va = b->Safe.Va; *length = b->Safe.Length;
    } else {
        CHECK(b->Common.Guard == MDL_CANARY);
        *va = b->Common.Va; *length = b->Common.Length;
    }
}

static VOID fixtureOffset(PMDL mdl, unsigned *offset, unsigned *length)
{
    PVOID va;
    fixtureQuery(mdl, &va, length);
    *offset = (unsigned)((ULONG_PTR)va & 0xfff);
}

static VOID fixtureAllocateBuffer(PULONG status, PMDL *out, PVOID pool, PVOID va, unsigned length)
{
    callback();
    CHECK(pool != NULL);
    *status = WK51_RESOURCES;
    if (mdlNativeFail) return;
    mdlTwin = malloc(sizeof(*mdlTwin));
    assert(mdlTwin);
    fixtureBuffer(mdlTwin, NULL, va, pool, length);
    *out = (PMDL)mdlTwin;
    *status = WK51_OK;
    ++twinsLive;
}

static VOID fixtureFreeBuffer(PMDL mdl)
{
    callback();
    CHECK(twinsLive > 0 && mdl && !Wk51NextBuffer(mdl));
    if ((PMDL)mdlTwin == mdl) mdlTwin = NULL;
    free(mdl);
    --twinsLive;
}

static VOID fixtureAdjust(PMDL mdl, unsigned length)
{
    TEST_NBUF *b = (TEST_NBUF *)mdl;
    callback();
    if (mdlSafeLayout) b->Safe.Length = length;
    else b->Common.Length = length;
}

static PMDL fixtureAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    TEST_MDL *test;
    callback();
    CHECK(!secondary && !charge && !irp);
    if (++mdlAttempts == mdlFailAt) return NULL;
    test = calloc(1, sizeof(*test));
    assert(test);
    test->Before = test->After = MDL_CANARY;
    test->Mdl.ByteCount = (unsigned)length;
    test->Mdl.ByteOffset = (unsigned)((ULONG_PTR)va & 0xfff);
    test->Mdl.StartVa = (PVOID)((ULONG_PTR)va & ~(ULONG_PTR)0xfff);
    ++mdlLive;
    return &test->Mdl;
}

static VOID fixtureBuildMdl(PMDL mdl)
{
    TEST_MDL *test = (TEST_MDL *)((PUCHAR)mdl - FIELD_OFFSET(TEST_MDL, Mdl));
    unsigned n = mdl->ByteCount ? (mdl->ByteOffset + mdl->ByteCount + 0xfff) >> 12 : 0;
    unsigned i;
    callback();
    CHECK(mdl == fixtureMdl(mdl) && n <= 4);
    test->Mdl.Address = (PVOID)((ULONG_PTR)mdl->StartVa + mdl->ByteOffset);
    test->Mdl.MdlFlags = 4; /* MDL_SOURCE_IS_NONPAGED_POOL */
    test->Mdl.Size = (short)(0x1c + n * 4);
    for (i = 0; i < n; ++i) test->Pages[i] = 0x1200 + i * 13;
    ++mdlBuilt;
}

static VOID fixtureFreeMdl(PMDL mdl)
{
    callback();
    if (mdl == &mdlForeign) { ++mdlNativeFrees; return; }
    CHECK(mdl == fixtureMdl(mdl));
    --mdlLive;
    free((PUCHAR)mdl - FIELD_OFFSET(TEST_MDL, Mdl));
}

static PVOID fixtureMap(PMDL mdl, KPROCESSOR_MODE mode)
{
    callback();
    CHECK(mode == 1 || mdl == &mdlForeign);
    ++mdlNativeMaps;
    return mdlMapFails ? NULL : mdl->Address;
}

static PVOID fixtureMapCache(PMDL mdl, KPROCESSOR_MODE mode, int cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    callback();
    CHECK(mode == 1 && cache == 0 && !base && !bugCheck && priority == 17);
    return fixtureMap(mdl, mode);
}

static VOID fixtureUnmap(PVOID va, PMDL mdl)
{
    callback();
    CHECK(va == mdl->Address);
    ++mdlNativeUnmaps;
}

static VOID fixtureAllocatePacketPool(PULONG status, PVOID *pool, unsigned count, unsigned reserve)
{
    callback();
    NdisAllocatePacketPoolEx(status, pool, count, 0, reserve);
}

static VOID fixtureAllocateBufferPool(PULONG status, PVOID *pool, unsigned count)
{
    callback();
    if (count == 1) {
        CHECK(!dmaPoolLive);
        ++dmaPoolLive;
        *pool = &dmaPoolTag;
        *status = WK51_OK;
        return;
    }
    CHECK(!nativeBufferPools && count == 2);
    ++nativeBufferPools;
    *pool = &bufferPoolTag;
    *status = WK51_OK;
}

static VOID fixtureFreeBufferPool(PVOID pool)
{
    callback();
    if (pool == &dmaPoolTag) {
        CHECK(dmaPoolLive == 1);
        --dmaPoolLive;
        return;
    }
    CHECK(pool == &bufferPoolTag && nativeBufferPools == 1 && !twinsLive);
    --nativeBufferPools;
}

static VOID fixtureDprAllocatePacket(PULONG status, WKN_PACKET **packet, PVOID pool)
{
    callback();
    packetVariantAlloc = PACKET_DPR;
    NdisAllocatePacket(status, packet, pool);
}

static VOID fixtureDprFreePacket(WKN_PACKET *packet)
{
    callback();
    packetVariantFree = PACKET_DPR;
    NdisFreePacket(packet);
}

static VOID fixtureNonInterlockedAllocatePacket(PULONG status, WKN_PACKET **packet, PVOID pool)
{
    callback();
    packetVariantAlloc = PACKET_NONINTERLOCKED;
    NdisAllocatePacket(status, packet, pool);
}

static VOID fixtureNonInterlockedFreePacket(WKN_PACKET *packet)
{
    callback();
    packetVariantFree = PACKET_NONINTERLOCKED;
    NdisFreePacket(packet);
}

static VOID fixtureStartDma(PVOID adapter, PMDL b, ULONG index, BOOLEAN write, PVOID array, unsigned *count)
{
    PVOID va;
    unsigned length;
    callback();
    CHECK(index < sizeof(dmaNative) / sizeof(*dmaNative));
    if (index >= sizeof(dmaNative) / sizeof(*dmaNative)) return;
    CHECK(!dmaNative[index].Buffer && write == dmaWrite);
    CHECK(!dmaExpectedBuffer || b == dmaExpectedBuffer);
    fixtureQuery(b, &va, &length);
    CHECK(va == dmaVa && length == dmaLength);
    dmaNative[index].Buffer = b;
    dmaNative[index].Adapter = adapter;
    dmaNative[index].Va = va;
    dmaNative[index].Length = length;
    ++dmaStarts;
    *(unsigned *)array = length;
    *count = dmaReturnZero ? 0 : 1;
}

static VOID fixtureCompleteDma(PVOID adapter, PMDL b, ULONG index)
{
    PVOID va;
    unsigned length;
    callback();
    CHECK(index < sizeof(dmaNative) / sizeof(*dmaNative));
    if (index >= sizeof(dmaNative) / sizeof(*dmaNative)) return;
    CHECK(dmaNative[index].Adapter == adapter && dmaNative[index].Buffer == b);
    fixtureQuery(b, &va, &length);
    CHECK(va == dmaNative[index].Va && length == dmaNative[index].Length);
    dmaNative[index].Buffer = NULL;
    ++dmaCompletes;
}

static VOID fixtureFreeMapRegisters(PVOID adapter)
{
    callback();
    for (unsigned i = 0; i < sizeof(dmaNative) / sizeof(*dmaNative); ++i)
        CHECK(!dmaNative[i].Buffer || dmaNative[i].Adapter != adapter);
    ++dmaRegisterFrees;
}

static const WK51_MDL_OPS mdlOps = {
    fixtureAllocateBuffer, fixtureFreeBuffer, fixtureFreeBufferPool, fixtureAdjust, fixtureQuery, NULL, fixtureOffset,
    fixtureAllocateMdl, fixtureBuildMdl, fixtureFreeMdl, fixtureMap, fixtureMapCache, fixtureUnmap,
    fixtureStartDma, fixtureCompleteDma, fixtureAllocateBufferPool, fixtureFreeMapRegisters
};

static VOID bindMdlProviders(WK51_MDL_OPS *ops)
{
    *ops = mdlOps;
    if (missingMdlProvider) ops->FreeBuffer = NULL;
    nativeAllocatePacketPool = fixtureAllocatePacketPool;
    nativeAllocatePacketPoolEx = NdisAllocatePacketPoolEx;
    nativeAllocateBufferPool = fixtureAllocateBufferPool;
    nativePacketAlloc[PACKET_NORMAL] = NdisAllocatePacket;
    nativePacketAlloc[PACKET_DPR] = fixtureDprAllocatePacket;
    nativePacketAlloc[PACKET_NONINTERLOCKED] = fixtureNonInterlockedAllocatePacket;
    nativePacketFree[PACKET_NORMAL] = NdisFreePacket;
    nativePacketFree[PACKET_DPR] = fixtureDprFreePacket;
    nativePacketFree[PACKET_NONINTERLOCKED] = fixtureNonInterlockedFreePacket;
}


static void mdlWrite32(PUCHAR p, unsigned value)
{
    p[0] = (UCHAR)value; p[1] = (UCHAR)(value >> 8);
    p[2] = (UCHAR)(value >> 16); p[3] = (UCHAR)(value >> 24);
}

static VOID mdlDmaCases(void)
{
    puts("routed_mdl_map_register_dma");
    for (int profile = 0; profile < 2; ++profile) {
        UCHAR bytes[64];
        TEST_NBUF source, tail;
        WK51_MDL_VIEW view, receive;
        PMDL owned, borrowed;
        PVOID pool, adapter = &source;
        ULONG status;
        unsigned count, array, length;
        PVOID va;
        int starts = dmaStarts, completes = dmaCompletes;

        mdlSafeLayout = profile;
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        nativeAllocateBufferPool = fixtureAllocateBufferPool;
        CHECK(mdlInitializeScatterGather(adapter, TRUE, sizeof(bytes)) == 0xc00000bbUL);
        fixtureBuffer(&tail, NULL, bytes + 48, NULL, 4);
        fixtureBuffer(&source, (PMDL)&tail, bytes + 1, NULL, 47);
        CHECK(Wk51MdlBuildView(&mdlRegistry, (PMDL)&source, (PMDL)&tail, &view));
        borrowed = view.Head;
        dmaExpectedBuffer = (PMDL)&source;
        dmaVa = bytes + 1;
        dmaLength = 47;
        dmaWrite = TRUE;
        mdlStartDma(adapter, borrowed, 0, TRUE, &array, &count);
        CHECK(count == 1 && array == 47 && dmaStarts == starts + 1);
        mdlStartDma(adapter, view.Tail, 0, TRUE, &array, &count);
        CHECK(!count && dmaStarts == starts + 1);
        mdlCompleteDma(adapter, borrowed, 1);
        mdlCompleteDma(&tail, borrowed, 0);
        mdlCompleteDma(adapter, view.Tail, 0);
        CHECK(dmaCompletes == completes);
        mdlCompleteDma(adapter, borrowed, 0);
        mdlCompleteDma(adapter, borrowed, 0);
        CHECK(dmaCompletes == completes + 1);

        borrowed->ByteCount = 17;
        dmaExpectedBuffer = NULL;
        dmaLength = 17;
        dmaWrite = FALSE;
        mdlNativeFail = 1;
        mdlStartDma(adapter, borrowed, 1, FALSE, &array, &count);
        mdlNativeFail = 0;
        CHECK(!count && !dmaPoolLive && !twinsLive && dmaStarts == starts + 1);
        mdlStartDma(adapter, borrowed, 1, FALSE, &array, &count);
        CHECK(count == 1 && array == 17 && dmaPoolLive && twinsLive == 1);
        CHECK(dmaNative[1].Buffer != (PMDL)&source && Wk51NextBuffer((PMDL)&source) == (PMDL)&tail);
        fixtureQuery((PMDL)&source, &va, &length);
        CHECK(va == bytes + 1 && length == 47);
        Wk51MdlDetachView(&mdlRegistry, &view);
        CHECK(dmaCompletes == completes + 2 && !dmaPoolLive && !twinsLive && !mdlLive);

        mdlAllocateBufferPool(&status, &pool, 2);
        CHECK(status == WK51_OK);
        mdlAllocateBuffer(&status, &owned, pool, bytes + 3, 32);
        CHECK(status == WK51_OK && owned && mdlTwin);
        owned->ByteCount = 23;
        dmaExpectedBuffer = (PMDL)mdlTwin;
        dmaVa = bytes + 3;
        dmaLength = 23;
        mdlStartDma(adapter, &mdlForeign, 0, FALSE, &array, &count);
        CHECK(!count && dmaStarts == starts + 2);
        mdlStartDma(adapter, owned, 0, FALSE, &array, &count);
        CHECK(count == 1 && array == 23 && dmaStarts == starts + 3);
        CHECK(!Wk51MdlPrepareReceive(&mdlRegistry, owned, owned, &receive));
        owned->ByteCount = 26;
        mdlStartDma(adapter, owned, 2, FALSE, &array, &count);
        CHECK(!count && dmaStarts == starts + 3);
        owned->ByteCount = 23;
        mdlStartDma(adapter, owned, 2, FALSE, &array, &count);
        CHECK(count == 1 && dmaStarts == starts + 4);
        dmaReturnZero = 1;
        mdlStartDma(adapter, owned, 3, FALSE, &array, &count);
        dmaReturnZero = 0;
        CHECK(!count && !dmaNative[3].Buffer && dmaCompletes == completes + 3);
        mdlIoFree(owned);
        mdlFreeBufferPool(pool);
        CHECK(twinsLive == 1 && mdlLive == 1 && nativeBufferPools == 1);
        mdlCompleteDma(adapter, owned, 0);
        CHECK(twinsLive == 1 && mdlLive == 1 && dmaCompletes == completes + 4);
        mdlFreeMapRegisters(adapter);
        CHECK(dmaCompletes == completes + 5 && dmaRegisterFrees == profile + 1);
        CHECK(!twinsLive && !mdlLive && !nativeBufferPools && !mdlRegistry.Dma);
        Wk51MdlRundown(&mdlRegistry);
    }
    mdlSafeLayout = 0;
}

static VOID routeSendInfoCases(void)
{
    typedef struct {
        WKN_PACKET Packet;
        UCHAR Reserve[24];
        WKN_PACKET_OOB Oob;
        PVOID Extension[10];
    } NATIVE_PACKET;
    NATIVE_PACKET native = { 0 };
    WK51_SHADOW shadow = { 0 };
    WK51_COPY_SEND_INFO copyInfo;
    UNICODE_STRING name;
    USHORT pool[9] = { 0 };
    unsigned i, nativeOffset = FIELD_OFFSET(NATIVE_PACKET, Oob);
    unsigned shadowOffset = FIELD_OFFSET(WK51_SHADOW, Oob);

    RtlInitUnicodeString(&name, L"NdisIMCopySendPerPacketInfo");
    copyInfo = (WK51_COPY_SEND_INFO)routineAddress(&name);
    CHECK(copyInfo != NULL);
    if (!copyInfo) return;
    native.Packet.Private.NdisPacketFlags = shadow.Packet.Private.NdisPacketFlags = 0x80;
    native.Packet.Private.NdisPacketOobOffset = nativeOffset;
    native.Packet.Reserved[1] = 0x4b41504eUL; /* NPAK */
    pool[8] = nativeOffset + sizeof(native.Oob) + sizeof(native.Extension);
    native.Packet.Private.Pool = (PVOID)((ULONG_PTR)pool | 1); /* Overflow allocation. */
    shadow.Packet.Private.NdisPacketOobOffset = shadowOffset;
    for (i = 0; i < 10; ++i) native.Extension[i] = (PVOID)(ULONG_PTR)(i + 1);
    for (i = 0; i < 9; ++i) shadow.Extension[i] = &shadow;
    shadow.Oob.Status = WK51_RESOURCES;

    copyInfo(&shadow.Packet, &native.Packet);
    for (i = 0; i < 9; ++i)
        CHECK(shadow.Extension[i] == (i < 4 || i == 6 ? native.Extension[i] : &shadow));
    CHECK(shadow.Oob.Status == WK51_RESOURCES);
    shadow.Extension[0] = &native;
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(native.Extension[0] == &native);
    CHECK(native.Extension[4] == (PVOID)5 && native.Extension[5] == (PVOID)6);
    CHECK(native.Extension[7] == (PVOID)8 && native.Extension[8] == (PVOID)9 &&
          native.Extension[9] == (PVOID)10);

    native.Packet.Private.NdisPacketFlags = 0;
    shadow.Extension[0] = &shadow;
    copyInfo(&native.Packet, &shadow.Packet);
    copyInfo(&shadow.Packet, &native.Packet);
    CHECK(native.Extension[0] == &native && shadow.Extension[0] == &shadow);
    native.Packet.Private.NdisPacketFlags = 0x80;
    native.Packet.Private.NdisPacketOobOffset++;
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(native.Extension[0] == &native);

    native.Packet.Private.NdisPacketOobOffset = nativeOffset + sizeof(PVOID);
    copyInfo(&shadow.Packet, &native.Packet);
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(shadow.Extension[0] == &shadow && native.Extension[1] == (PVOID)2);
    native.Packet.Private.NdisPacketOobOffset = nativeOffset;
    shadow.Packet.Private.NdisPacketOobOffset = shadowOffset + sizeof(PVOID);
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(native.Extension[0] == &native);

    /* A pool-allocated descriptor (bit 0 clear) has the same layout; a
     * signed descriptor without a pool is refused. */
    shadow.Packet.Private.NdisPacketOobOffset = shadowOffset;
    shadow.Extension[0] = &shadow;
    native.Packet.Private.Pool = pool;
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(native.Extension[0] == &shadow);
    native.Extension[0] = &native;
    native.Packet.Private.Pool = NULL;
    copyInfo(&native.Packet, &shadow.Packet);
    CHECK(native.Extension[0] == &native);
}

static VOID routeStringCases(void)
{
    WK51_INIT_STRING initialize;
    UNICODE_STRING name, string;
    static UCHAR text[0x8000];

    RtlInitUnicodeString(&name, L"NdisInitializeString");
    initialize = (WK51_INIT_STRING)routineAddress(&name);
    CHECK(initialize != NULL);
    if (!initialize) return;
    initialize(&string, (PUCHAR)"a\x80z");
    CHECK(string.Buffer && string.Length == 6 && string.MaximumLength == 8);
    if (string.Buffer) {
        CHECK(string.Buffer[0] == 'a' && string.Buffer[1] == 0x80 &&
              string.Buffer[2] == 'z' && string.Buffer[3] == 0);
        NdisFreeMemory(string.Buffer, string.MaximumLength, 0);
    }
    CHECK(!allocations);
    initialize(&string, (PUCHAR)"");
    CHECK(string.Buffer && !string.Length && string.MaximumLength == 2 && !string.Buffer[0]);
    if (string.Buffer) NdisFreeMemory(string.Buffer, string.MaximumLength, 0);
    memset(text, 'x', sizeof(text));
    text[0x7ffe] = 0;
    initialize(&string, text);
    CHECK(string.Buffer && string.Length == 0xfffc && string.MaximumLength == 0xfffe);
    if (string.Buffer) {
        CHECK(string.Buffer[0x7ffd] == 'x' && string.Buffer[0x7ffe] == 0);
        NdisFreeMemory(string.Buffer, string.MaximumLength, 0);
    }
    text[0x7ffe] = 'x';
    text[0x7fff] = 0;
    initialize(&string, text);
    CHECK(!string.Buffer && !string.Length && !string.MaximumLength && !allocations);
    failPool = 1;
    initialize(&string, (PUCHAR)"a");
    failPool = 0;
    CHECK(!string.Buffer && !string.Length && !string.MaximumLength && !allocations);
}

static VOID mdlImportFixtures(void)
{
    UCHAR pe[0x600] = {
        [0] = 'M', [1] = 'Z', [0x3c] = 0x40, [0x40] = 'P', [0x41] = 'E',
        [0x44] = 0x4c, [0x45] = 1, [0x46] = 1, [0x54] = 0xe0,
        [0x58] = 0x0b, [0x59] = 1,
        [0x91] = 0x20, [0x95] = 2, [0xb4] = 16,
        [0xc1] = 0x10, [0xc4] = 60,
        [0x141] = 4, [0x145] = 0x10, [0x149] = 4, [0x14d] = 2
    };
    ULONG untouched;
    unsigned count;
    WKPB_RESOLVER r[WK51_RESOLVER_CAP];
    WKPB_RESULT result;
    UCHAR bound[0x2000];
    enum WK51_MDL_FORM form;

    puts("routed_mdl_import_profiles_and_buffer_resolvers");
    mdlWrite32(pe + 0x200, 0x1080);
    mdlWrite32(pe + 0x20c, 0x1040);
    mdlWrite32(pe + 0x210, 0x10e0);
    mdlWrite32(pe + 0x214, 0x1090);
    mdlWrite32(pe + 0x220, 0x1060);
    mdlWrite32(pe + 0x224, 0x10f0);
    memcpy(pe + 0x240, "NDIS.SyS", sizeof("NDIS.SyS"));
    memcpy(pe + 0x260, "NTOSKRNL.ExE", sizeof("NTOSKRNL.ExE"));
    memcpy(pe + 0x302, "NdisAllocateBuffer", sizeof("NdisAllocateBuffer"));
    memcpy(pe + 0x322, "NdisFreeBuffer", sizeof("NdisFreeBuffer"));
    memcpy(pe + 0x342, "IoFreeMdl", sizeof("IoFreeMdl"));
    mdlWrite32(pe + 0x280, 0x1100);
    mdlWrite32(pe + 0x284, 0x1120);

    CHECK(Wk51MdlClassify(pe, sizeof(pe)) == WK51_MDL_NATIVE);
    mdlWrite32(pe + 0x290, 0x1140);
    CHECK(Wk51MdlClassify(pe, sizeof(pe)) == WK51_MDL_AMBIGUOUS);
    mdlWrite32(pe + 0x284, 0);
    form = Wk51MdlClassify(pe, sizeof(pe));
    CHECK(form == WK51_MDL_NT);
    CHECK(Wk51MdlRefuse(form, FALSE, TRUE));
    CHECK(Wk51MdlRefuse(form, TRUE, FALSE));
    CHECK(!Wk51MdlRefuse(form, TRUE, TRUE));
    CHECK(Wk51MdlRefuse(WK51_MDL_AMBIGUOUS, TRUE, TRUE));
    CHECK(!Wk51MdlRefuse(WK51_MDL_NATIVE, FALSE, FALSE));
    mdlWrite32(pe + 0x120, 0x1180);
    CHECK(Wk51MdlClassify(pe, sizeof(pe)) == WK51_MDL_BAD_IMAGE);
    mdlWrite32(pe + 0x120, 0);
    mdlWrite32(pe + 0x290, 0);
    CHECK(Wk51MdlClassify(pe, sizeof(pe)) == WK51_MDL_AMBIGUOUS);
    mdlWrite32(pe + 0x280, 0x80000001);
    CHECK(Wk51MdlClassify(pe, sizeof(pe)) == WK51_MDL_BAD_IMAGE);
    mdlWrite32(pe + 0x280, 0x11ff);
    CHECK(Wk51MdlClassify(pe, 0x400) == WK51_MDL_BAD_IMAGE);
    mdlWrite32(pe + 0x280, 0x1100);
    mdlWrite32(pe + 0x290, 0x1140);

    CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
    translateMdls = TRUE;
    count = Wk51Resolvers(r);
    CHECK(count == 1 && r[0].Callback == mdlAddress);
    CHECK(WkPbBind(pe, sizeof(pe), bound, sizeof(bound), 0, r, count, &result) == WKPB_OK);
    untouched = (ULONG)(ULONG_PTR)mdlAllocateBuffer & 0xffffffffUL;
    CHECK(!memcmp(bound + 0x10e0, &untouched, 4));
    untouched = (ULONG)(ULONG_PTR)mdlIoFree & 0xffffffffUL;
    CHECK(!memcmp(bound + 0x10f0, &untouched, 4));
    CHECK(r[0].Callback(NULL, "NDIS.SYS", "NdisSend", 0) == NULL);
    CHECK(routineAddress(&(UNICODE_STRING){ sizeof(L"NdisFreeBuffer") - 2, 0, L"NdisFreeBuffer" }) ==
        (PVOID)mdlFreeBuffer);
    CHECK(routineAddress(&(UNICODE_STRING){ sizeof(L"NdisMSendComplete") - 2, 0, L"NdisMSendComplete" }) ==
        (PVOID)routeSendComplete);
    {
        static const char *const names[] = {
            "NdisMInitializeScatterGatherDma", "NdisMStartBufferPhysicalMapping",
            "NdisMCompleteBufferPhysicalMapping", "NdisMFreeMapRegisters"
        };
        PVOID entries[] = { (PVOID)mdlInitializeScatterGather, (PVOID)mdlStartDma,
                            (PVOID)mdlCompleteDma, (PVOID)mdlFreeMapRegisters };
        mdlWrite32(pe + 0x200, 0x11d0);
        mdlWrite32(pe + 0x210, 0x10b0);
        mdlWrite32(pe + 0x3d0, 0x1100);
        for (unsigned i = 0; i < sizeof(entries) / sizeof(*entries); ++i) {
            unsigned offset = 0x400 + i * 0x30;
            mdlWrite32(pe + 0x3d4 + i * 4, offset + 0xe00);
            memcpy(pe + offset + 2, names[i], strlen(names[i]) + 1);
        }
        CHECK(WkPbBind(pe, sizeof(pe), bound, sizeof(bound), 0, r, count, &result) == WKPB_OK);
        for (unsigned i = 0; i < sizeof(entries) / sizeof(*entries); ++i) {
            untouched = (ULONG)(ULONG_PTR)entries[i] & 0xffffffffUL;
            CHECK(!memcmp(bound + 0x10b4 + i * 4, &untouched, 4));
        }
        mdlWrite32(pe + 0x200, 0x1080);
        mdlWrite32(pe + 0x210, 0x10e0);
    }
    mdlRegistry.Ops.MapSpecifyCache = NULL;
    CHECK(r[0].Callback(NULL, "ntoskrnl.exe", "MmMapLockedPagesSpecifyCache", 0) == NULL);
    translateMdls = FALSE;

    /* Run all the way through DriverEntry, using a bounded companion
     * and both catalog profiles. The vendor entry is the gate's witness. */
    mdlWrite32(pe + 0x68, 0x11c0);
    mdlWrite32(pe + 0xe0, 0x1180);
    mdlWrite32(pe + 0xe4, 10);
    mdlWrite32(pe + 0x384, 10);
    pe[0x3c0] = 0xc3;
    mdlWrite32(pe + 0x294, 0x1160);
    memcpy(pe + 0x362, "MmMapLockedPagesSpecifyCache", sizeof("MmMapLockedPagesSpecifyCache"));
    for (unsigned trial = 0; trial < 4; ++trial) {
        UNICODE_STRING path;
        NTSTATUS status;
        RtlInitUnicodeString(&path, L"System\\CurrentControlSet\\Services\\Class\\Net\\0001");
        memset(&object, 0, sizeof(object));
        companionStart = sectionStart = pe;
        companionEnd = pe + sizeof(pe);
        sectionSize = expectedFileSize = sizeof(pe);
        expectedImagePath = &path;
        expectedEntryRva = 0x11c0;
        companionOpens = companionCloses = entryCalls = bindCalls = 0;
        routeLoading = 1;
        nativeSafeQuery = !!(trial & 1);
        nativeCacheProvider = trial == 2 ? NULL : (PVOID)fixtureMapCache;
        missingMdlProvider = trial == 3;
        expectedTranslation = (BOOLEAN)(trial < 2);
        status = DriverEntry(&object, &path);
        if (expectedTranslation) {
            CHECK(status == STATUS_SUCCESS && translateMdls && entryCalls == 1 && bindCalls == 1);
            CHECK(mdlRegistry.Ops.MapSpecifyCache == fixtureMapCache);
            CHECK(!!mdlRegistry.Ops.QuerySafe == nativeSafeQuery);
            CHECK(!!nativeCopySendInfo == nativeSafeQuery && !!nativeInitializeString == nativeSafeQuery);
            if (nativeSafeQuery) {
                UNICODE_STRING copyName, initName, string;
                WK51_SHADOW source = { 0 }, destination = { 0 };
                WK51_COPY_SEND_INFO copyInfo;
                WK51_INIT_STRING init;
                RtlInitUnicodeString(&copyName, L"NdisIMCopySendPerPacketInfo");
                RtlInitUnicodeString(&initName, L"NdisInitializeString");
                copyInfo = (WK51_COPY_SEND_INFO)routineAddress(&copyName);
                init = (WK51_INIT_STRING)routineAddress(&initName);
                CHECK(copyInfo && init);
                if (copyInfo && init) {
                    source.Packet.Private.NdisPacketFlags = destination.Packet.Private.NdisPacketFlags = 0x80;
                    source.Packet.Private.NdisPacketOobOffset = destination.Packet.Private.NdisPacketOobOffset =
                        FIELD_OFFSET(WK51_SHADOW, Oob);
                    source.Extension[0] = &source;
                    copyInfo(&destination.Packet, &source.Packet);
                    init(&string, (PUCHAR)"a");
                    CHECK(nativeCopyCalls == 1 && destination.Extension[0] == &source);
                    CHECK(nativeStringCalls == 1);
                }
            }
            CHECK(object.DriverUnload == unload);
            if (object.DriverUnload) object.DriverUnload(&object);
        } else CHECK(status == STATUS_DRIVER_UNABLE_TO_LOAD && !entryCalls && !bindCalls);
        CHECK(!translateMdls && !companionOpen && companionCloses == 1 && !allocations);
        CHECK(!nativeCopySendInfo && !nativeInitializeString);
    }
    expectedEntryRva = 0x1000;
    expectedTranslation = FALSE;
    nativeSafeQuery = 1;
    nativeCacheProvider = NULL;
    missingMdlProvider = routeLoading = 0;
}

static VOID mdlBufferCases(void)
{
    static UCHAR data[3 * 4096];
    ULONG_PTR page = ((ULONG_PTR)data + 4095) & ~(ULONG_PTR)4095;
    PVOID start = (PVOID)(page + 4093);
    unsigned profile, n, offset;
    int before;
    ULONG status;
    PMDL mdl;
    PVOID va, pool;
    TEST_MDL *record;
    WK51_MDL_OPS incomplete = mdlOps;

    puts("routed_mdl_requires_buffer_pool_release_and_rejects_unknown_pool");
    incomplete.FreeBufferPool = NULL;
    CHECK(!Wk51MdlInit(&mdlRegistry, &incomplete));
    CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
    mdlAllocateBuffer(&status, &mdl, data, start, 23);
    CHECK(status == WK51_RESOURCES && !mdl);
    if (mdl) mdlIoFree(mdl);

    puts("routed_mdl_twin_allocation_lengths_mapping_and_failure");
    for (profile = 0; profile < 2; ++profile) {
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        nativeAllocateBufferPool = fixtureAllocateBufferPool;
        mdlSafeLayout = profile;
        translateMdls = TRUE;
        mdlAllocateBufferPool(&status, &pool, 2);
        CHECK(status == WK51_OK && pool);
        mdlAllocateBuffer(&status, &mdl, pool, start, 23);
        CHECK(status == WK51_OK && mdl && mdlLive == 1 && twinsLive == 1);
        if (!mdl) {
            mdlFreeBufferPool(pool);
            continue;
        }
        record = (TEST_MDL *)((PUCHAR)mdl - FIELD_OFFSET(TEST_MDL, Mdl));
        CHECK(mdl->Address == start && mdl->StartVa == (PVOID)page && mdl->ByteOffset == 4093);
        CHECK(mdl->ByteCount == 23 && mdl->MdlFlags == 4 && mdl->Size == 0x24);
        CHECK(record->Pages[0] == 0x1200 && record->Pages[1] == 0x120d);
        CHECK(mdlBufferAddress(mdl) == start && mdlBufferAddressSafe(mdl, 2) == start);
        mdl->ByteCount = 7; /* XP's inline NdisAdjustBufferLength. */
        CHECK(fixtureMdl(mdl) == mdl);
        mdlQueryBuffer(mdl, NULL, &n);
        CHECK(n == 7);
        mdlQueryOffset(mdl, &offset, &n);
        CHECK(offset == 4093 && n == 7 && mdlBufferLength(mdl) == 7);
        fixtureQuery((PMDL)mdlTwin, &va, &n);
        CHECK(va == start && n == 23);
        mdlAdjustLength(mdl, 24);
        CHECK(mdl->ByteCount == 7);
        mdlAdjustLength(mdl, 23);
        CHECK(mdl->ByteCount == 23);
        mdl->ByteCount = 24;
        mdlQuerySafe(mdl, &va, &n, 17);
        CHECK(!va && n == 24);
        CHECK(!mdlMap(mdl, KernelMode));
        mdlAdjustLength(mdl, 23);
        before = mdlNativeMaps;
        CHECK(mdlMap(mdl, KernelMode) == start);
        CHECK(mdlMapSpecifyCache(mdl, KernelMode, 1, NULL, 0, 17) == start);
        mdlUnmap(start, mdl);
        CHECK(mdlNativeMaps == before && mdlNativeUnmaps == 2 * (int)profile);
        CHECK(mdlMapSpecifyCache(mdl, 1, 0, NULL, 0, 17) == start);
        mdlUnmap(start, mdl);
        CHECK(mdlNativeMaps == before + 1 && mdlNativeUnmaps == 2 * (int)profile + 1);
        mdlMapFails = 1;
        CHECK(!mdlMap(mdl, 1));
        mdlMapFails = 0;
        if (profile) mdlFreeBuffer(mdl);
        else mdlIoFree(mdl);
        CHECK(!twinsLive && !mdlLive);

        mdlForeign.Address = start;
        CHECK(mdlMap(&mdlForeign, KernelMode) == start);
        mdlUnmap(start, &mdlForeign);
        mdlIoFree(&mdlForeign);
        CHECK(mdlNativeFrees == (int)profile + 1);
        CHECK(mdlNativeUnmaps == 2 * ((int)profile + 1));

        mdlAllocateBuffer(&status, &mdl, pool, start, 0);
        CHECK(status == WK51_OK && mdl && !mdl->ByteCount && mdl->Size == 0x1c);
        if (mdl) mdlIoFree(mdl);
        before = mdlAttempts;
        mdlAllocateBuffer(&status, &mdl, pool, (PVOID)(ULONG_PTR)-2, 4);
        CHECK(status == WK51_RESOURCES && !mdl && mdlAttempts == before);
        mdlAllocateBuffer(&status, &mdl, pool, start, 0x2000000);
        CHECK(status == WK51_RESOURCES && !mdl && mdlAttempts == before);
        mdlNativeFail = 1;
        mdlAllocateBuffer(&status, &mdl, pool, start, 10);
        CHECK(status == WK51_RESOURCES && !mdl && mdlAttempts == before);
        mdlNativeFail = 0;
        mdlFailAt = mdlAttempts + 1;
        mdlAllocateBuffer(&status, &mdl, pool, start, 10);
        CHECK(status == WK51_RESOURCES && !mdl && !twinsLive && !mdlLive);
        mdlFailAt = 0;
        failPool = 1;
        mdlAllocateBuffer(&status, &mdl, pool, start, 10);
        CHECK(status == WK51_RESOURCES && !mdl && !twinsLive && !mdlLive);
        failPool = 0;
        mdlFreeBufferPool(pool);
        CHECK(!nativeBufferPools && !mdlRegistry.Pools);
    }
    translateMdls = FALSE;
}

static VOID mdlViewCases(void)
{
    UCHAR a[] = { 0x10, 0x20, 0x30 }, b[] = { 0x40, 0x50 }, output[sizeof(a) + sizeof(b)] = { 0 };
    TEST_NBUF first, second, target;
    WK51_MDL_VIEW source, destination;
    WKN_PACKET from = { 0 }, to = { 0 };
    PMDL mdl;
    unsigned n;

    puts("routed_mdl_views_empty_cycle_copy_and_unchain");
    CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
    translateMdls = TRUE;
    mdlSafeLayout = 0;
    CHECK(Wk51MdlBuildView(&mdlRegistry, NULL, NULL, &source));
    CHECK(!source.Head && !source.Tail && !source.Length);
    Wk51MdlDetachView(&mdlRegistry, &source);

    fixtureBuffer(&first, (PMDL)&second, a, NULL, sizeof(a));
    fixtureBuffer(&second, (PMDL)&first, b, NULL, sizeof(b));
    CHECK(!Wk51MdlBuildView(&mdlRegistry, (PMDL)&first, (PMDL)&second, &source));
    CHECK(!source.Head && !source.Tail && !mdlLive);

    Wk51SetNextBuffer(&second, NULL);
    fixtureBuffer(&target, NULL, output, NULL, sizeof(output));
    CHECK(Wk51MdlBuildView(&mdlRegistry, (PMDL)&first, (PMDL)&second, &source));
    CHECK(Wk51MdlBuildView(&mdlRegistry, (PMDL)&target, (PMDL)&target, &destination));
    from.Private.Head = source.Head; from.Private.Tail = source.Tail;
    to.Private.Head = destination.Head; to.Private.Tail = destination.Tail;
    mdlCopyPackets(&to, 0, sizeof(output), &from, 0, &n);
    CHECK(n == sizeof(output) && !memcmp(output, a, sizeof(a)) && !memcmp(output + sizeof(a), b, sizeof(b)));
    from.Private.ValidCounts = TRUE;
    mdlUnchainBack(&from, &mdl);
    CHECK(mdl == source.Tail && from.Private.Tail == source.Head && !from.Private.ValidCounts);
    mdlIoFree(mdl);
    CHECK(mdlLive == 3); /* A borrowed descriptor belongs to the view. */
    mdlUnchainFront(&from, &mdl);
    CHECK(mdl == source.Head && !from.Private.Head && !from.Private.Tail && !mdl->Next);
    mdlUnchainFront(&from, &mdl);
    CHECK(!mdl);
    CHECK(Wk51NextBuffer(&first) == &second && !Wk51NextBuffer(&second));
    Wk51MdlDetachView(&mdlRegistry, &source);
    Wk51MdlDetachView(&mdlRegistry, &destination);
    CHECK(!mdlLive);
    translateMdls = FALSE;
}

static WKN_MINIPORT_BLOCK mdlAdapter;
static WK51_SHADOW mdlNative[2];
static TEST_NBUF mdlBuffers[2][2];
static const UCHAR mdlPayload[] = { 0x6a, 0x73, 0x51, 0x2f, 0xfa, 0x98, 0x42 };
static WKN_PACKET *mdlVendorPacket;
static ULONG mdlSendStatus;
static unsigned mdlSendsSeen, mdlCompletionsSeen, mdlExpectedBatch;
static int mdlInline, mdlReenter, mdlPrepared;
static ULONG mdlLastCompletion;
static WKN_PACKET *mdlLastNative, *mdlOobOnly;

static VOID fixtureNativeComplete(PVOID handle, WKN_PACKET *packet, ULONG status)
{
    WK51_SEND *entry;
    callback();
    CHECK(handle == &mdlAdapter);
    CHECK(packet == &mdlNative[0].Packet || packet == &mdlNative[1].Packet || packet == mdlOobOnly);
    for (entry = routedSends; entry && &entry->Miniport.Packet != mdlVendorPacket; entry = entry->Next) { }
    if (entry && entry->State == COMPLETED) {
        CHECK(!entry->ViewActive && !entry->Miniport.Packet.Private.Head && !entry->Miniport.Packet.Private.Tail);
        CHECK(!entry->Miniport.Packet.Private.ValidCounts);
    }
    ++mdlCompletionsSeen;
    mdlLastNative = packet;
    mdlLastCompletion = status;
    if (mdlReenter) {
        WKN_PACKET *vendor = mdlVendorPacket;
        mdlReenter = 0;
        mdlInline = 0;
        mdlSendStatus = WK51_PENDING;
        CHECK(registered.SendHandler(&contexts[0], &mdlNative[1].Packet, 0) == WK51_PENDING);
        CHECK(mdlVendorPacket != vendor);
    }
}

static VOID fixtureNativeIndicate(PVOID, WKN_PACKET **, unsigned);
static VOID fixtureNativeTdComplete(PVOID, WKN_PACKET *, ULONG, unsigned);

static ULONG mdlMiniInitialize(PULONG error, unsigned *selected, unsigned *media, unsigned count, PVOID h, PVOID config)
{
    CHECK(h == &mdlAdapter && mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete &&
        mdlAdapter.PacketIndicateHandler == (PVOID)routePacketIndicate &&
        mdlAdapter.TDCompleteHandler == (PVOID)routeTdComplete);
    return miniInitialize(error, selected, media, count, h, config);
}

static ULONG mdlMiniSend(PVOID c, WKN_PACKET *packet, unsigned flags)
{
    PMDL first = packet->Private.Head, second;
    WK51_SEND_COMPLETE complete = (WK51_SEND_COMPLETE)mdlAdapter.SendCompleteHandler;
    WKN_PACKET_OOB *oob;
    unsigned length, total;
    PVOID va;
    (void)flags;
    callback();
    ++mdlSendsSeen;
    mdlVendorPacket = packet;
    CHECK(c == &contexts[0] && packet != &mdlNative[0].Packet && packet != &mdlNative[1].Packet);
    CHECK(first && first != (PMDL)&mdlBuffers[0][0] && first != (PMDL)&mdlBuffers[1][0]);
    if (!first || first == (PMDL)&mdlBuffers[0][0] || first == (PMDL)&mdlBuffers[1][0]) return WK51_FAILURE;
    second = first->Next;
    CHECK(second && second == packet->Private.Tail && !second->Next);
    CHECK(first->ByteCount == 3 && second && second->ByteCount == 4);
    CHECK(first->Address == mdlPayload && second && second->Address == mdlPayload + 3);
    CHECK(!packet->Private.ValidCounts && !packet->Private.Count);
    CHECK(packet->Private.Flags == 0x1234 && packet->Private.Pool == mdlNative);
    CHECK(packet->MiniportReserved[0] == 0 && packet->ProtocolReserved[0] == 0);
    CHECK(getCancel(packet) == (mdlPrepared ? routedSends : NULL));
    firstBuffer(packet, &first, &va, &length, &total, 17);
    CHECK(va == mdlPayload && length == 3 && total == sizeof(mdlPayload));
    packet->MiniportReserved[0] = 0x55;
    oob = (WKN_PACKET_OOB *)((PUCHAR)packet + packet->Private.NdisPacketOobOffset);
    CHECK(oob->HeaderSize == 14);
    CHECK(((PVOID *)(oob + 1))[0] ==
          (packet->Private.NdisPacketFlags & 0x80 ? (PVOID)0x1234 : NULL));
    oob->TimeToSendLow = 123;
    if (mdlInline == 2)
        complete = (WK51_SEND_COMPLETE)mdlAddress(NULL, "ndis.sys", "NdisMSendComplete", 0);
    if (mdlInline) complete(&mdlAdapter, packet, mdlSendStatus);
    return mdlInline ? WK51_PENDING : mdlSendStatus;
}

static VOID mdlMiniCancel(PVOID c, PVOID id)
{
    WK51_SEND_COMPLETE complete = (WK51_SEND_COMPLETE)mdlAdapter.SendCompleteHandler;
    callback();
    CHECK(c == &contexts[0] && id && id == getCancel(mdlVendorPacket));
    complete(&mdlAdapter, mdlVendorPacket, WK51_ABORTED);
}

static VOID mdlMiniSends(PVOID c, WKN_PACKET **packets, unsigned n)
{
    unsigned i;
    CHECK(n == mdlExpectedBatch);
    for (i = 0; i < n; ++i) packetStatus(packets[i], mdlMiniSend(c, packets[i], 0));
}

static VOID mdlPacket(unsigned i)
{
    memset(&mdlNative[i], 0, sizeof(mdlNative[i]));
    fixtureBuffer(&mdlBuffers[i][0], (PMDL)&mdlBuffers[i][1], (PVOID)mdlPayload, NULL, 3);
    fixtureBuffer(&mdlBuffers[i][1], NULL, (PVOID)(mdlPayload + 3), NULL, 4);
    mdlNative[i].Packet.Private.Head = &mdlBuffers[i][0];
    mdlNative[i].Packet.Private.Tail = &mdlBuffers[i][1];
    mdlNative[i].Packet.Private.Count = 2;
    mdlNative[i].Packet.Private.PhysicalCount = 7;
    mdlNative[i].Packet.Private.ValidCounts = TRUE;
    mdlNative[i].Packet.Private.Flags = 0x1234;
    mdlNative[i].Packet.Private.Pool = mdlNative;
    mdlNative[i].Packet.Private.NdisPacketFlags = 0x80;
    mdlNative[i].Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
    mdlNative[i].Packet.MiniportReserved[0] = 0xbe;
    mdlNative[i].Packet.ProtocolReserved[0] = 0xef;
    mdlNative[i].Oob.HeaderSize = 14;
    mdlNative[i].Extension[0] = (PVOID)0x1234;
}

static VOID mdlNativeUnchanged(unsigned i)
{
    CHECK(mdlNative[i].Packet.Private.Head == &mdlBuffers[i][0]);
    CHECK(mdlNative[i].Packet.Private.Tail == &mdlBuffers[i][1]);
    CHECK(mdlNative[i].Packet.Private.Count == 2 && mdlNative[i].Packet.Private.PhysicalCount == 7);
    CHECK(mdlNative[i].Packet.Private.ValidCounts);
    CHECK(Wk51NextBuffer(&mdlBuffers[i][0]) == &mdlBuffers[i][1] && !Wk51NextBuffer(&mdlBuffers[i][1]));
    CHECK(mdlNative[i].Packet.MiniportReserved[0] == 0xbe && mdlNative[i].Packet.ProtocolReserved[0] == 0xef);
    CHECK(mdlNative[i].Extension[0] == (PVOID)0x1234);
}

static VOID mdlSendCases(void)
{
    WK51_CHARS c = sample();
    ULONG error, status;
    unsigned selected, medium, before, profile;
    WKN_PACKET *packet = &mdlNative[0].Packet, *pendingPacket, *protocol;
    WKN_PACKET *batch[] = { &mdlNative[0].Packet, &mdlNative[1].Packet };
    WK51_SEND_COMPLETE wrap;

    puts("routed_mdl_send_sync_retry_inline_pending_batch_and_cancel");
    c.InitializeHandler = mdlMiniInitialize;
    c.SendHandler = mdlMiniSend;
    c.SendPacketsHandler = mdlMiniSends;
    c.CancelSendPacketsHandler = mdlMiniCancel;
    for (profile = 0; profile < 2; ++profile) {
        mdlSafeLayout = profile;
        attributes = profile ? WK51_DESERIALIZE : 0;
        begin(&c);
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        translateMdls = TRUE;
        memset(&mdlAdapter, 0, sizeof(mdlAdapter));
        CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_FAILURE);
        CHECK(!adapters && !allocations);
        mdlAdapter.SendCompleteHandler = (PVOID)fixtureNativeComplete;
        mdlAdapter.PacketIndicateHandler = (PVOID)fixtureNativeIndicate;
        mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
        initializeFail = 1;
        CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_FAILURE);
        CHECK(!adapters && !allocations && mdlAdapter.SendCompleteHandler == (PVOID)fixtureNativeComplete);
        initializeFail = 0;
        CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_OK);
        wrap = (WK51_SEND_COMPLETE)mdlAdapter.SendCompleteHandler;
        mdlPacket(0); mdlPacket(1);
        mdlSendStatus = WK51_OK;
        before = mdlCompletionsSeen;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_OK));
        CHECK(!mdlLive && mdlCompletionsSeen == before + profile && mdlNative[0].Oob.TimeToSendLow == 123);
        mdlNativeUnchanged(0);

        /* The native allocation ends at OOB. ASan also catches any read
         * of a native extension during dispatch or delayed completion. */
        mdlOobOnly = malloc(FIELD_OFFSET(WK51_SHADOW, Extension));
        assert(mdlOobOnly);
        memcpy(mdlOobOnly, &mdlNative[0], FIELD_OFFSET(WK51_SHADOW, Extension));
        mdlOobOnly->Private.NdisPacketFlags = 0;
        mdlSendStatus = WK51_PENDING;
        CHECK(registered.SendHandler(&contexts[0], mdlOobOnly, 0) == WK51_PENDING);
        wrap(&mdlAdapter, mdlVendorPacket, WK51_OK);
        CHECK(mdlLastNative == mdlOobOnly && packetOob(mdlOobOnly)->TimeToSendLow == 123 && !mdlLive);
        free(mdlOobOnly);
        mdlOobOnly = NULL;

        mdlSendStatus = WK51_RESOURCES;
        before = mdlAttempts;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_RESOURCES));
        CHECK(!mdlLive && mdlAttempts == (int)before + 2);
        mdlSendStatus = WK51_PENDING;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == WK51_PENDING);
        CHECK(mdlLive == 2 && mdlVendorPacket->MiniportReserved[0] == 0x55);
        pendingPacket = mdlVendorPacket;
        before = mdlCompletionsSeen;
        wrap(&mdlAdapter, pendingPacket, WK51_ABORTED);
        wrap(&mdlAdapter, pendingPacket, WK51_OK);
        CHECK(mdlCompletionsSeen == before + 1 && mdlLastNative == packet && mdlLastCompletion == WK51_ABORTED);
        CHECK(!mdlLive);
        mdlNativeUnchanged(0);

        mdlInline = 2;
        mdlSendStatus = WK51_FAILURE;
        mdlReenter = (int)profile;
        before = mdlCompletionsSeen;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_FAILURE));
        CHECK(mdlCompletionsSeen == before + profile && mdlLive == 2 * (int)profile);
        if (profile) {
            wrap(&mdlAdapter, mdlVendorPacket, WK51_OK);
            CHECK(mdlCompletionsSeen == before + 2 && mdlLastNative == batch[1] && !mdlLive);
        }
        mdlInline = (int)profile;
        mdlSendStatus = WK51_OK;

        before = mdlSendsSeen;
        mdlFailAt = mdlAttempts + 2;
        mdlExpectedBatch = 1;
        registered.SendPacketsHandler(&contexts[0], batch, 2);
        CHECK(mdlSendsSeen == before + 1 && !mdlLive);
        if (!profile) CHECK((ULONG)mdlNative[0].Oob.Status == WK51_RESOURCES && (ULONG)mdlNative[1].Oob.Status == WK51_OK);
        else CHECK(mdlLastNative == batch[1] && mdlLastCompletion == WK51_OK);
        mdlFailAt = 0;
        mdlInline = 0;
        mdlNativeUnchanged(0); mdlNativeUnchanged(1);

        before = mdlSendsSeen;
        failPool = 1;
        registered.SendPacketsHandler(&contexts[0], batch, 2);
        failPool = 0;
        CHECK(mdlSendsSeen == before && !mdlLive);
        if (profile) CHECK(mdlLastNative == batch[1] && mdlLastCompletion == WK51_RESOURCES);
        else CHECK((ULONG)mdlNative[0].Oob.Status == WK51_RESOURCES && (ULONG)mdlNative[1].Oob.Status == WK51_RESOURCES);

        /* Fail native query after the first borrowed MDL has been built. */
        fixtureBuffer(&mdlBuffers[0][1], NULL, NULL, NULL, 4);
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_RESOURCES));
        CHECK(mdlSendsSeen == before && !mdlLive);
        mdlPacket(0);

        protocol = prepareSend(mdlNative, packet);
        CHECK(protocol);
        setCancel(protocol, (PVOID)1);
        routeSend(&status, mdlNative, protocol);
        CHECK(status == WK51_PENDING);
        mdlPrepared = 1;
        mdlSendStatus = WK51_PENDING;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == WK51_PENDING);
        CHECK(mdlLive == 2);
        pendingPacket = mdlVendorPacket;
        wrap(&mdlAdapter, pendingPacket, WK51_OK);
        releaseSendPacket(protocol);
        CHECK(!mdlLive);
        protocol = prepareSend(mdlNative, packet);
        CHECK(protocol);
        setCancel(protocol, (PVOID)1);
        routeSend(&status, mdlNative, protocol);
        CHECK(status == WK51_PENDING);
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == WK51_PENDING);
        before = mdlCompletionsSeen;
        cancelSend(mdlNative, (PVOID)1);
        CHECK(!mdlLive && mdlCompletionsSeen == before + 1 && mdlLastCompletion == WK51_ABORTED);
        releaseSendPacket(protocol);
        stopAdapter(0);
        mdlPrepared = 0;
        CHECK(!mdlLive && !allocations && !routedSends && mdlAdapter.SendCompleteHandler == (PVOID)fixtureNativeComplete);
    }
    attributes = WK51_SURPRISE_OK;
    translateMdls = FALSE;
}

/* XP packet extension and WDM scatter/gather layout, in host widths. */
typedef struct {
    PHYSICAL_ADDRESS Address;
    ULONG Length;
    ULONG_PTR Reserved;
} TEST_SG_ELEMENT;
typedef struct {
    ULONG Count;
    ULONG_PTR Reserved;
} TEST_SG_LIST;

static __thread KIRQL sgIrql;
static unsigned sgMapCalls, sgMapFrees, sgSharedLive, sgSharedLimit;
static unsigned sgSendCalls, sgCompletions, sgResetCompletions;
static BOOLEAN sgMaps, sgBadPhysical, sgFailInitialize, sgInline, sgScripted;
static ULONG sgMapStatus, sgSendStatus, sgResetStatus;
static PVOID sgShared;
static WKN_PACKET *sgVendor;
static UCHAR sgSourceSpace[0x3000];
static UCHAR *sgSource;

KIRQL KeGetCurrentIrql(VOID) { return sgIrql; }
VOID KeRaiseIrql(KIRQL level, KIRQL *old)
{
    callback();
    CHECK(sgIrql <= level);
    *old = sgIrql;
    sgIrql = level;
}
VOID KeLowerIrql(KIRQL old)
{
    callback();
    CHECK(sgIrql >= old);
    sgIrql = old;
}

ULONG NdisMAllocateMapRegisters(PVOID adapter, unsigned channel, UCHAR size, ULONG count, ULONG maximum)
{
    callback();
    CHECK(adapter == &mdlAdapter && !channel && size == 1 && count == 1 && maximum == 0x1000);
    CHECK(!sgMaps && KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++sgMapCalls;
    sgMaps = (BOOLEAN)(sgMapStatus == WK51_OK);
    return sgMapStatus;
}

VOID NdisMFreeMapRegisters(PVOID adapter)
{
    callback();
    CHECK(adapter == &mdlAdapter && sgMaps && !sgSharedLive && KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (sgScripted) CHECK(!sharedLive);
    sgMaps = FALSE;
    ++sgMapFrees;
}

static VOID WK51_API sgAllocateShared(PVOID adapter, ULONG bytes, BOOLEAN cached, PVOID *address, PHYSICAL_ADDRESS *physical)
{
    callback();
    CHECK(adapter == &mdlAdapter && sgMaps && bytes == 0x1000 && cached);
    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    *address = NULL;
    if (sgSharedLive >= sgSharedLimit) return;
    sgShared = *address = malloc(bytes);
    assert(*address);
    memset(*address, 0xee, bytes);
    physical->QuadPart = sgBadPhysical ? 0xfffffff8LL : 0x00300ff8LL;
    ++sgSharedLive;
}

VOID NdisMFreeSharedMemory(PVOID adapter, ULONG bytes, BOOLEAN cached, PVOID address, PHYSICAL_ADDRESS physical)
{
    callback();
    CHECK(adapter == &mdlAdapter && sgMaps && bytes == 0x1000 && cached);
    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (sgScripted) {
        nativeSharedFree(adapter, bytes, cached, address, physical);
        return;
    }
    CHECK(address == sgShared);
    CHECK(physical.QuadPart == (sgBadPhysical ? 0xfffffff8LL : 0x00300ff8LL));
    free(address);
    sgShared = NULL;
    --sgSharedLive;
}

typedef ULONG (WK51_API *TEST_SG_INIT)(PVOID, BOOLEAN, ULONG);
static TEST_SG_INIT sgInitializer(void)
{
    return (TEST_SG_INIT)mdlAddress(NULL, "ndis.sys", "NdisMInitializeScatterGatherDma", 0);
}

static ULONG sgMiniInitialize(PULONG error, unsigned *selected, unsigned *media, unsigned count, PVOID h, PVOID config)
{
    TEST_SG_INIT init = sgInitializer();
    ULONG status = mdlMiniInitialize(error, selected, media, count, h, config);
    unsigned before = sgMapCalls;
    CHECK(init != NULL);
    if (!init || status != WK51_OK) return WK51_FAILURE;
    CHECK(init(NULL, FALSE, 0x1000) == 0xc00000bbUL);
    CHECK(init(h, TRUE, 0x1000) == 0xc00000bbUL);
    CHECK(init(h, FALSE, 0) == 0xc00000bbUL && init(h, FALSE, 0x1001) == 0xc00000bbUL);
    sgIrql = DISPATCH_LEVEL;
    CHECK(init(h, FALSE, 0x1000) == 0xc00000bbUL);
    sgIrql = PASSIVE_LEVEL;
    CHECK(sgMapCalls == before);
    status = init(h, FALSE, 0x1000);
    if (status == WK51_OK) {
        CHECK(init(h, FALSE, 0x1000) == 0xc00000bbUL && sgMapCalls == before + 1);
        if (sgFailInitialize) return WK51_FAILURE;
    }
    return status;
}

static TEST_SG_LIST *sgPacketList(WKN_PACKET *packet)
{
    PVOID *extension = (PVOID *)((PUCHAR)packet + packet->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB));
    return extension[5];
}

static ULONG sgMiniSend(PVOID context, WKN_PACKET *packet, unsigned flags)
{
    static const ULONG lengths[] = { 3, 5, 4, 7 };
    TEST_SG_LIST *list = sgPacketList(packet);
    TEST_SG_ELEMENT *elements;
    unsigned i, offset = 0;

    (void)flags;
    callback();
    CHECK(context == &contexts[0] && KeGetCurrentIrql() == DISPATCH_LEVEL);
    ++sgSendCalls;
    sgVendor = packet;
    CHECK(packet != &mdlNative[0].Packet && packet != &mdlNative[1].Packet);
    CHECK(sgShared && list && list->Count == 4 && !list->Reserved);
    if (!list || list->Count != 4 || !sgShared) return WK51_FAILURE;
    CHECK(packet->Private.Head != &mdlBuffers[0][0] && packet->Private.Tail != &mdlBuffers[0][1]);
    elements = (TEST_SG_ELEMENT *)(list + 1);
    for (i = 0; i < 4; ++i) {
        CHECK(elements[i].Address.QuadPart == 0x00300ff8LL + offset);
        CHECK(elements[i].Length == lengths[i] && !elements[i].Reserved);
        offset += lengths[i];
    }
    CHECK(!memcmp(sgShared, sgSource, 12) &&
        !memcmp((PUCHAR)sgShared + 12, sgSource + 32, 7));
    if (sgInline) {
        routeSendComplete(&mdlAdapter, packet, sgSendStatus);
        return WK51_PENDING;
    }
    return sgSendStatus;
}

static VOID sgMiniSends(PVOID context, WKN_PACKET **packets, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        packetStatus(packets[i], sgMiniSend(context, packets[i], 0));
}

static VOID sgNativeComplete(PVOID handle, WKN_PACKET *packet, ULONG status)
{
    callback();
    CHECK(handle == &mdlAdapter && (packet == &mdlNative[0].Packet || packet == &mdlNative[1].Packet));
    if (status != WK51_RESOURCES) CHECK(sgVendor && !sgPacketList(sgVendor));
    CHECK(sgPacketList(packet) == (PVOID)0xbeef);
    mdlLastCompletion = status;
    ++sgCompletions;
}

static ULONG sgMiniReset(PBOOLEAN addressing, PVOID context)
{
    callback();
    CHECK(context == &contexts[0] && sgVendor && sgPacketList(sgVendor));
    *addressing = TRUE;
    return sgResetStatus;
}

static VOID sgNativeResetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    callback();
    CHECK(handle == &mdlAdapter && status == WK51_OK && addressing);
    CHECK(sgVendor && !sgPacketList(sgVendor) && !mdlLive);
    ++sgResetCompletions;
}

static VOID sgMiniHalt(PVOID context)
{
    CHECK(sgSharedLive == 1 && sgVendor && sgPacketList(sgVendor));
    miniHalt(context);
}

static ULONG sgStart(void)
{
    ULONG error;
    unsigned selected, medium;
    memset(&mdlAdapter, 0, sizeof(mdlAdapter));
    mdlAdapter.SendCompleteHandler = (PVOID)sgNativeComplete;
    mdlAdapter.PacketIndicateHandler = (PVOID)fixtureNativeIndicate;
    mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
    mdlAdapter.ResetCompleteHandler = (PVOID)sgNativeResetComplete;
    return registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL);
}

static VOID mdlScatterGatherCases(void)
{
    WK51_CHARS c = sample();
    WKN_PACKET *packet = &mdlNative[0].Packet, *other = &mdlNative[1].Packet;
    WKN_PACKET *batch[] = { packet, other };
    unsigned i, profile, before, frees;
    int allocated;
    ULONG status;
    BOOLEAN addressing;

    puts("routed_sg_dma_init_fragmented_sends_completion_reset_and_halt");
    nativeSharedAllocator = sgAllocateShared;
    c.InitializeHandler = sgMiniInitialize;
    c.HaltHandler = sgMiniHalt;
    c.ResetHandler = sgMiniReset;
    c.SendHandler = sgMiniSend;
    c.SendPacketsHandler = sgMiniSends;
    begin(&c);
    CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
    translateMdls = TRUE;

    attributes = 0;
    CHECK(sgStart() == 0xc00000bbUL && !sgMapCalls && !allocations);
    attributes = 8;
    sgMapStatus = WK51_FAILURE;
    CHECK(sgStart() == WK51_FAILURE && sgMapCalls == 1 && !sgMapFrees && !allocations);
    sgMapStatus = WK51_OK;
    CHECK(sgStart() == WK51_RESOURCES && sgMapFrees == 1 && !sgSharedLive && !allocations);
    sgSharedLimit = 1;
    sgBadPhysical = TRUE;
    CHECK(sgStart() == WK51_RESOURCES && sgMapFrees == 2 && !sgSharedLive && !allocations);
    sgBadPhysical = FALSE;
    sgFailInitialize = TRUE;
    CHECK(sgStart() == WK51_FAILURE && sgMapFrees == 3 && !sgSharedLive && !allocations);
    sgFailInitialize = FALSE;

    sgSource = (PUCHAR)(((ULONG_PTR)sgSourceSpace + 0xfff) & ~(ULONG_PTR)0xfff) + 0xffd;
    for (i = 0; i < 39; ++i) sgSource[i] = (UCHAR)(0x90 + i);
    for (profile = 0; profile < 2; ++profile) {
        frees = sgMapFrees;
        attributes = 8 | (profile ? WK51_DESERIALIZE : 0);
        status = sgStart();
        CHECK(status == WK51_OK);
        if (status != WK51_OK) break;
        CHECK(sgSharedLive == 1 && sgInitializer()(&mdlAdapter, FALSE, 0x1000) == 0xc00000bbUL);
        for (i = 0; i < 2; ++i) {
            mdlPacket(i);
            fixtureBuffer(&mdlBuffers[i][0], (PMDL)&mdlBuffers[i][1], sgSource, NULL, 12);
            fixtureBuffer(&mdlBuffers[i][1], NULL, sgSource + 32, NULL, 7);
            mdlNative[i].Extension[5] = (PVOID)0xbeef;
        }

        if (!profile) {
            before = sgSendCalls;
            sgSendStatus = WK51_OK;
            registered.SendPacketsHandler(&contexts[0], batch, 2);
            CHECK(sgSendCalls == before + 2 && !mdlLive &&
                (ULONG)mdlNative[0].Oob.Status == WK51_OK && (ULONG)mdlNative[1].Oob.Status == WK51_OK);
        }
        sgSendStatus = WK51_PENDING;
        before = sgSendCalls;
        registered.SendPacketsHandler(&contexts[0], batch, 2);
        CHECK(sgSendCalls == before + 1 && sgVendor && sgPacketList(sgVendor) && mdlLive == 2);
        CHECK(sgPacketList(other) == (PVOID)0xbeef);
        if (!profile) CHECK((ULONG)mdlNative[1].Oob.Status == WK51_RESOURCES);
        before = sgCompletions;
        allocated = allocations;
        routeSendComplete(&mdlAdapter, sgVendor, WK51_OK);
        CHECK(sgCompletions == before + 1 && !mdlLive && !sgPacketList(sgVendor));
        CHECK(allocations == allocated - 3); /* Two view records and the SG list. */
        routeSendComplete(&mdlAdapter, sgVendor, WK51_OK);
        CHECK(sgCompletions == before + 1 && allocations == allocated - 3);

        before = sgSendCalls;
        fixtureBuffer(&mdlBuffers[0][1], NULL, sgSource + 32, NULL, 0x1000);
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_RESOURCES));
        CHECK(sgSendCalls == before && !mdlLive && !sgPacketList(sgVendor));
        fixtureBuffer(&mdlBuffers[0][1], NULL, sgSource + 32, NULL, 7);

        sgSendStatus = WK51_RESOURCES;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_RESOURCES));
        CHECK(sgSendCalls == before + 1 && !mdlLive && !sgPacketList(sgVendor));
        sgInline = TRUE;
        sgSendStatus = WK51_OK;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_OK));
        CHECK(!mdlLive && !sgPacketList(sgVendor));
        sgInline = FALSE;

        sgSendStatus = WK51_PENDING;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == WK51_PENDING);
        sgResetStatus = profile ? WK51_PENDING : WK51_OK;
        before = sgCompletions;
        allocated = allocations;
        addressing = FALSE;
        sgIrql = DISPATCH_LEVEL;
        CHECK(registered.ResetHandler(&addressing, &contexts[0]) == sgResetStatus && addressing);
        if (profile) {
            CHECK(sgPacketList(sgVendor) && mdlLive == 2 && allocations == allocated);
            ((WK51_RESET_COMPLETE)mdlAdapter.ResetCompleteHandler)(&mdlAdapter, WK51_OK, addressing);
            CHECK(sgResetCompletions == 1 && sgCompletions == before + 1 && mdlLastCompletion == WK51_ABORTED);
        } else CHECK(sgCompletions == before);
        sgIrql = PASSIVE_LEVEL;
        CHECK(!mdlLive && !sgPacketList(sgVendor) && allocations == allocated - 3);
        before = sgCompletions;
        routeSendComplete(&mdlAdapter, sgVendor, WK51_OK);
        CHECK(sgCompletions == before);

        CHECK(registered.SendHandler(&contexts[0], packet, 0) == WK51_PENDING);
        CHECK(sgPacketList(sgVendor) && mdlLive == 2 && sgSharedLive);
        stopAdapter(0);
        CHECK(!mdlLive && !allocations && !routedSends && !sgMaps &&
            !sgSharedLive && sgMapFrees == frees + 1);
        sgVendor = NULL;
    }
    CHECK(sgIrql == PASSIVE_LEVEL);
    nativeSharedAllocator = nativeSharedAllocate;
    translateMdls = FALSE;
    attributes = WK51_SURPRISE_OK;
}

static ULONG sgSharedInitialize(PULONG error, unsigned *selected, unsigned *media,
                                unsigned count, PVOID h, PVOID config)
{
    ULONG status = sgMiniInitialize(error, selected, media, count, h, config);
    WK51_ADAPTER *a = find(h, 1);
    WK51_MDL_SG_POOL *pool = a->Sg;
    unsigned held = sharedNoFree ? 0 : 2;
    unsigned i;

    CHECK(a->State == INITIALIZING && a->LowHold.Open);
    CHECK(status == WK51_OK && pool && pool->Count == WK51_SG_SLOTS);
    CHECK(a->LowHold.Count == held && !!a->LowHold.Held == !!held && !sharedFrees && !sharedBadFrees);
    CHECK(a->LowHold.Kept == (sharedNoFree ? 2u : 0u) && a->LowHold.Calls == WK51_SG_SLOTS);
    CHECK(a->LowHold.HighSeen && a->LowHold.FirstHigh == 0x200000UL);
    CHECK(sharedNext == WK51_SG_SLOTS + held && sharedLive == sharedNext);
    for (i = 0; pool && i < pool->Count; ++i) {
        CHECK(pool->Slots[i].Address == sharedBlocks[i + held].Address);
        CHECK(pool->Slots[i].Physical.QuadPart == sharedBlocks[i + held].Physical.QuadPart);
        CHECK((pool->Slots[i].Physical.QuadPart < 0x100000LL) == (sharedNoFree && i < 2));
    }
    return status;
}

static VOID mdlSharedMemoryCases(void)
{
    WK51_CHARS c = sample();
    unsigned missingFree;

    c.InitializeHandler = sgSharedInitialize;
    sgScripted = TRUE;
    captureImageTrace = 1;
    for (missingFree = 0; missingFree < 2; ++missingFree) {
        unsigned held = missingFree ? 0 : 2;
        unsigned mapFrees = sgMapFrees;
        unsigned i;
        WK51_ADAPTER *a;

        puts(missingFree ? "routed_sg_dma_without_native_free_still_creates_pool" :
                          "routed_sg_dma_holds_low_blocks_until_initialize_returns");
        begin(&c);
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        translateMdls = TRUE;
        attributes = 8;
        sharedNoFree = missingFree;
        sharedReset(WK51_SG_SLOTS + held, 0x8000ULL, 2, 0x200000ULL);
        CHECK(sgStart() == WK51_OK);
        a = find(&mdlAdapter, 1);
        CHECK(a && !a->LowHold.Open && !a->LowHold.Held && !a->LowHold.Count);
        CHECK(sharedFrees == held && sharedLive == WK51_SG_SLOTS && !sharedBadFrees);
        for (i = 0; i < WK51_SG_SLOTS + held; ++i) CHECK(sharedBlocks[i].Live == (i >= held));
        CHECK(sharedTraceValue("shared blocks below 1 MB held back") == held);
        CHECK(sharedTraceValue("shared blocks below 1 MB given") == (missingFree ? 2u : 0u));
        CHECK(sharedTraceValue("first shared block at or above 1 MB") == 0x200000UL);

        /* Slot teardown uses the direct native import even without a lookup cell. */
        stopAdapter(0);
        CHECK(sharedFrees == WK51_SG_SLOTS + held && !sharedLive && !sharedBadFrees);
        CHECK(!adapters && !allocations && !sgMaps && sgMapFrees == mapFrees + 1);
    }
    sharedNoFree = 0;
    sgScripted = FALSE;
    translateMdls = FALSE;
    attributes = WK51_SURPRISE_OK;
    captureImageTrace = 0;
}

static VOID mdlContiguousSgCase(void)
{
    WK51_CHARS c = sample();
    unsigned i, mapFrees = sgMapFrees;
    WK51_ADAPTER *a;

    puts("routed_sg_dma_holds_and_frees_ntkern_blocks");
    c.InitializeHandler = sgMiniInitialize;
    begin(&c);
    CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
    translateMdls = TRUE;
    attributes = 8;
    ntkernNames = 1;
    memset(contiguousBlocks, 0, sizeof(contiguousBlocks));
    contiguousNext = contiguousLive = contiguousFrees = contiguousBadFrees = 0;
    /* Two low 64 KB chunks held back, then two above 1 MB: the 32 one-page
     * slots are slices of those two. */
    contiguousCount = 4;
    for (i = 0; i < contiguousCount; ++i)
        contiguousScript[i] = (i < 2 ? 0x10000ULL : 0x200000ULL) + i * 0x10000ULL;
    sharedReset(0, 0, 0, 0);

    CHECK(sgStart() == WK51_OK);
    a = find(&mdlAdapter, 1);
    CHECK(a && a->Sg && a->Sg->Count == WK51_SG_SLOTS && !a->OwnHold.Open);
    if (a && a->Sg)
        for (i = 0; i < a->Sg->Count; ++i) {
            CHECK(a->Sg->Slots[i].Address ==
                  (PUCHAR)contiguousBlocks[2 + i / 16].Address + (i % 16) * 0x1000u);
            CHECK(a->Sg->Slots[i].Physical.QuadPart ==
                  contiguousBlocks[2 + i / 16].Physical.QuadPart + (i % 16) * 0x1000);
        }
    CHECK(contiguousNext == contiguousCount && contiguousFrees == 2 && contiguousLive == 2);
    CHECK(!contiguousBlocks[0].Live && !contiguousBlocks[1].Live);
    CHECK(!sharedNext && !sgSharedLive);
    stopAdapter(0);
    CHECK(contiguousFrees == contiguousCount && !contiguousLive && !contiguousBadFrees && !ownShared && !ownChunks);
    CHECK(!sharedFrees && !sharedBadFrees && !adapters && !allocations && !sgMaps && sgMapFrees == mapFrees + 1);
    ntkernNames = 0;
    translateMdls = FALSE;
    attributes = WK51_SURPRISE_OK;
}

enum { RX_IMMEDIATE, RX_PENDING, RX_INLINE_RETURN, RX_RESOURCES };
static unsigned rxMode, rxNativeCalls, rxReturns;
static int rxInsideIndicate, rxInDpc, rxExpectDpc, rxFreeInReturn;
static WKN_PACKET *rxPacket, *rxAtHalt;
static PMDL rxMdls[2];
static UCHAR rxBytes[17];
static unsigned rxLength[2];

static VOID fixtureNativeIndicate(PVOID handle, WKN_PACKET **packets, unsigned count)
{
    WKN_PACKET *packet = packets[0];
    PMDL head = packet->Private.Head, tail = packet->Private.Tail;
    unsigned length;
    PVOID va;
    callback();
    ++rxNativeCalls;
    CHECK(handle == &mdlAdapter && count == 1 && packet == rxPacket);
    CHECK(head && tail && head != rxMdls[0] && tail != rxMdls[1]);
    if (!head || !tail || head == rxMdls[0] || tail == rxMdls[1]) return;
    CHECK(Wk51NextBuffer(head) == tail && !Wk51NextBuffer(tail));
    CHECK(!packet->Private.ValidCounts && packetOob(packet)->HeaderSize == 14);
    fixtureQuery(head, &va, &length);
    CHECK(va == rxBytes && length == rxLength[0]);
    fixtureQuery(tail, &va, &length);
    CHECK(va == rxBytes + 8 && length == rxLength[1]);
    CHECK(rxMdls[0]->Next == rxMdls[1] && !rxMdls[1]->Next);
    if (rxMode == RX_RESOURCES) CHECK((ULONG)packetOob(packet)->Status == WK51_RESOURCES);
    packetStatus(packet, rxMode == RX_PENDING ? WK51_PENDING : WK51_OK);
    if (rxMode == RX_INLINE_RETURN || rxMode == RX_RESOURCES) {
        unsigned before = rxReturns;
        rxInsideIndicate = 1;
        registered.ReturnPacketHandler(&contexts[0], packet);
        registered.ReturnPacketHandler(&contexts[0], packet);
        rxInsideIndicate = 0;
        CHECK(rxReturns == before && packet->Private.Head == head && packet->Private.Tail == tail);
    }
}

static VOID fixtureMiniReturn(PVOID context, WKN_PACKET *packet)
{
    callback();
    CHECK(context == &contexts[0] && !rxInsideIndicate && rxInDpc == rxExpectDpc);
    CHECK(packet->Private.Head == rxMdls[0] && packet->Private.Tail == rxMdls[1]);
    CHECK(rxMdls[0]->Next == rxMdls[1] && !rxMdls[1]->Next && !packet->Private.ValidCounts);
    ++rxReturns;
    if (rxFreeInReturn) mdlFreePacketDpr(packet);
}

static VOID fixtureMiniHalt(PVOID context)
{
    if (rxAtHalt) {
        registered.ReturnPacketHandler(context, rxAtHalt);
        rxAtHalt = NULL;
    }
    miniHalt(context);
}

static VOID runReceiveDpc(void)
{
    WK51_ADAPTER *a = find(&mdlAdapter, 1);
    PKDPC dpc = &a->ReturnDpc;
    CHECK(dpc->Queued && a->ReturnDpcQueued && !a->Calls && a->Refs == 1);
    dpc->Queued = FALSE;
    rxInDpc = 1;
    dpc->Routine(dpc, dpc->Context, NULL, NULL);
    rxInDpc = 0;
    CHECK(!dpc->Queued && !a->ReturnDpcQueued && !a->ReturnHead && !a->Refs);
}

static VOID prepareMdlAdapter(WK51_CHARS *c)
{
    WK51_MDL_OPS ops;
    begin(c);
    bindMdlProviders(&ops);
    CHECK(Wk51MdlInit(&mdlRegistry, &ops));
    translateMdls = TRUE;
    memset(&mdlAdapter, 0, sizeof(mdlAdapter));
}

static VOID beginMdlAdapter(WK51_CHARS *c)
{
    ULONG error;
    unsigned selected, medium;

    prepareMdlAdapter(c);
    mdlAdapter.SendCompleteHandler = (PVOID)fixtureNativeComplete;
    mdlAdapter.PacketIndicateHandler = (PVOID)fixtureNativeIndicate;
    mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
    CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_OK);
}

static ULONG mediaAnswer;
static unsigned mediaQueries;

static ULONG fixtureMediaQuery(PVOID c, ULONG oid, PVOID buffer, unsigned length, unsigned *done, unsigned *needed)
{
    callback();
    CHECK(c == &contexts[0] && oid == WK51_OID_MEDIA_CONNECT_STATUS && buffer && length == sizeof(ULONG) && done && needed);
    CHECK(find(c, 0) && find(c, 0)->State == LIVE && find(c, 0)->Calls == 1);
    ++mediaQueries;
    *(ULONG *)buffer = mediaAnswer;
    *done = sizeof(ULONG);
    return WK51_OK;
}

/* Rtenic 5.780 on 98 SE: the first send after a re-enable came while the
 * miniport's media state was still disconnected, and its ISR then leaves the
 * NIC's interrupt unserviced. No send may reach a translated miniport while
 * it answers disconnected. */
static VOID mdlMediaSenseCase(void)
{
    WK51_CHARS c = sample();
    WKN_PACKET *packet = &mdlNative[0].Packet;
    WKN_PACKET *batch[] = { &mdlNative[0].Packet, &mdlNative[1].Packet };
    unsigned sends, completions, profile;

    puts("routed_mdl_send_refused_while_the_miniport_answers_media_disconnected");
    c.InitializeHandler = mdlMiniInitialize;
    c.SendHandler = mdlMiniSend;
    c.SendPacketsHandler = mdlMiniSends;
    c.QueryInformationHandler = fixtureMediaQuery;
    for (profile = 0; profile < 2; ++profile) {
        mdlSafeLayout = profile;
        attributes = profile ? WK51_DESERIALIZE : 0;
        mediaQueries = 0;
        beginMdlAdapter(&c);
        CHECK(!mediaQueries);
        mdlPacket(0); mdlPacket(1);
        mdlInline = 0;
        mdlSendStatus = WK51_OK;

        mediaAnswer = 1;                /* NdisMediaStateDisconnected */
        sends = mdlSendsSeen; completions = mdlCompletionsSeen;
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_FAILURE));
        CHECK(mdlSendsSeen == sends && mediaQueries == 1 && !mdlLive);
        CHECK(mdlCompletionsSeen == completions + profile);
        if (profile) CHECK(mdlLastNative == packet && mdlLastCompletion == WK51_FAILURE);
        registered.SendPacketsHandler(&contexts[0], batch, 2);
        CHECK(mdlSendsSeen == sends && mediaQueries == 2 && !mdlLive);
        if (profile) CHECK(mdlCompletionsSeen == completions + 3 && mdlLastNative == batch[1] && mdlLastCompletion == WK51_FAILURE);
        else CHECK((ULONG)mdlNative[0].Oob.Status == WK51_FAILURE && (ULONG)mdlNative[1].Oob.Status == WK51_FAILURE);
        mdlNativeUnchanged(0); mdlNativeUnchanged(1);
        CHECK(!find(&mdlAdapter, 1)->Calls && !find(&mdlAdapter, 1)->Refs);

        mediaAnswer = 0;                /* NdisMediaStateConnected: asked once more, then no longer */
        CHECK(registered.SendHandler(&contexts[0], packet, 0) == (profile ? WK51_PENDING : WK51_OK));
        CHECK(mdlSendsSeen == sends + 1 && mediaQueries == 3 && !mdlLive);
        mdlPacket(0);
        mediaAnswer = 1;
        mdlExpectedBatch = 2;
        mdlInline = (int)profile;       /* a deserialized miniport completes its batch itself */
        registered.SendPacketsHandler(&contexts[0], batch, 2);
        mdlInline = 0;
        CHECK(mdlSendsSeen == sends + 3 && mediaQueries == 3 && !mdlLive);
        stopAdapter(0);
        CHECK(!mdlLive && !allocations && !routedSends && !adapters);
    }
    attributes = WK51_SURPRISE_OK;
    translateMdls = FALSE;
}

static unsigned mdlAllocationCompletions;

static VOID fixtureAllocationComplete(PVOID context, PVOID va, PHYSICAL_ADDRESS *pa,
                                       ULONG length, PVOID request)
{
    callback();
    CHECK(context == &contexts[0] && va == &handles[0] && pa && pa->QuadPart == 0x1234);
    CHECK(length == 64 && request == &handles[1]);
    ++mdlAllocationCompletions;
}

static VOID mdlAllocationCompletionCase(void)
{
    WK51_CHARS c = sample();
    WK51_ADAPTER *a;
    PHYSICAL_ADDRESS pa = { 0x1234 };

    puts("routed_mdl_delivers_owed_shared_memory_completion_after_slot_loss");
    c.InitializeHandler = mdlMiniInitialize;
    c.AllocateCompleteHandler = fixtureAllocationComplete;
    beginMdlAdapter(&c);
    a = find(&mdlAdapter, 1);
    mdlAdapter.TDCompleteHandler = NULL;
    registered.AllocateCompleteHandler(&contexts[0], &handles[0], &pa, 64, &handles[1]);
    CHECK(a->SlotsLost && mdlAllocationCompletions == 1 && !a->Calls && !a->Refs);
    stopAdapter(0);
    CHECK(!allocations && !adapters);
    translateMdls = FALSE;
}

static const UCHAR latePayload[] = {0x12, 0x34, 0x56, 0x78, 0x9a};
static unsigned lateInterrupts, lateIndications, lateTimers, lateResetCompletions;
static BOOLEAN lateReset;

static VOID fixtureLateIndicate(PVOID handle, WKN_PACKET **packets, unsigned count)
{
    WKN_PACKET *packet = packets[0];
    unsigned length;
    PVOID va;

    ++lateIndications;
    fixtureNativeIndicate(handle, packets, count);
    if (packet->Private.Head == rxMdls[0]) return;
    fixtureQuery(packet->Private.Head, &va, &length);
    CHECK(length == 3 && !memcmp(va, latePayload, 3));
    fixtureQuery(packet->Private.Tail, &va, &length);
    CHECK(length == 2 && !memcmp(va, latePayload + 3, 2));
}

static VOID fixtureInlineIndicate(PVOID context)
{
    WK51_PACKET_INDICATE indicate = (WK51_PACKET_INDICATE)mdlAdapter.PacketIndicateHandler;
    callback();
    CHECK(context == &contexts[0] && indicate == routePacketIndicate);
    indicate(&mdlAdapter, &rxPacket, 1);
}

static VOID fixtureReceiveInterrupt(PVOID context)
{
    ++lateInterrupts;
    fixtureInlineIndicate(context);
}

static VOID fixtureReceiveTimer(PVOID arg0, PVOID context, PVOID arg2, PVOID arg3)
{
    WK51_RESET_COMPLETE complete;

    ++lateTimers;
    CHECK(arg0 == &contexts[1] && arg2 == &handles[0] && arg3 == &handles[1]);
    if (lateReset) {
        complete = (WK51_RESET_COMPLETE)mdlAdapter.ResetCompleteHandler;
        CHECK(complete == routeResetComplete);
        complete(&mdlAdapter, WK51_OK, TRUE);
    } else fixtureInlineIndicate(context);
}

static VOID fixtureLateResetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    callback();
    CHECK(handle == &mdlAdapter && status == WK51_OK && addressing);
    ++lateResetCompletions;
}

static ULONG fixtureLatePendingReset(PBOOLEAN addressing, PVOID context)
{
    callback();
    CHECK(addressing && context == &contexts[0]);
    return WK51_PENDING;
}

static PVOID mdlAttributeTarget;
static int mdlAttributeBadTd;

static VOID fixtureAttributeWrite(PVOID handle)
{
    WKN_MINIPORT_BLOCK *block = handle;
    CHECK(block == &mdlAdapter);
    block->SendCompleteHandler = mdlAttributeTarget;
    if (mdlAttributeBadTd) block->TDCompleteHandler = NULL;
}

static VOID mdlLateIndicateCases(void)
{
    WK51_CHARS c = sample();
    WK51_ADAPTER *a;
    WKN_MINIPORT_TIMER timer;
    WK51_TIMER *tracked;
    ULONG status;
    BOOLEAN addressing = FALSE;
    PVOID packetPool, bufferPool;
    unsigned start;
    unsigned reserve = sizeof(WKN_PACKET) - FIELD_OFFSET(WKN_PACKET, ProtocolReserved);

    puts("routed_mdl_reinstalls_late_ethernet_indication_before_vendor_callbacks");
    c.InitializeHandler = mdlMiniInitialize;
    c.HandleInterruptHandler = fixtureReceiveInterrupt;
    c.ReturnPacketHandler = fixtureMiniReturn;
    c.ResetHandler = fixtureLatePendingReset;
    attributes = WK51_DESERIALIZE;
    mdlSafeLayout = 0;
    for (start = 0; start < 4; ++start) {
        unsigned returned = rxReturns, indicated = lateIndications;
        unsigned interrupts = lateInterrupts, timers = lateTimers;
        unsigned completions = lateResetCompletions;
        unsigned me = start / 2;
        ULONG_PTR code = (ULONG_PTR)fixtureLateIndicate - (me ? 0x6b80 : 0x78b0);
        PVOID initial = (PVOID)(code + (me ? 0x11f0 : 0x1280));
        PVOID sendInitial = (PVOID)(code + (me ? 0x1ea0 : 0x57b0));
        PVOID sendDeserialized = (PVOID)(code + (me ? 0x1f40 : 0x5870));
        PVOID td = (PVOID)(code + (me ? 0x57c0 : 0x44d0));
        PVOID rejected = (PVOID)(code + (me ? 0x6b81 : 0x8330));
        ULONG error;
        unsigned selected, medium;

        prepareMdlAdapter(&c);
        mdlAdapter.PacketIndicateHandler = initial;
        mdlAdapter.SendCompleteHandler = sendInitial;
        mdlAdapter.TDCompleteHandler = td;
        mdlAdapter.ResetCompleteHandler = (PVOID)fixtureLateResetComplete;
        mdlAttributeTarget = sendDeserialized;
        nativeAttributesWrite = fixtureAttributeWrite;
        status = registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL);
        nativeAttributesWrite = NULL;
        CHECK(status == WK51_OK);
        if (status != WK51_OK) continue;
        a = find(&mdlAdapter, 1);
        CHECK(a->NdisProfile == &ndisProfiles[me] && a->NdisCode == code);
        CHECK(!a->SlotsLost && (PVOID)a->NativeIndicate == initial &&
            (PVOID)a->NativeSendComplete == sendDeserialized &&
            mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete);
        if (!a->NdisProfile) {
            registered.HaltHandler(&contexts[0]);
            continue;
        }
        mdlAdapter.SendCompleteHandler = sendInitial;
        if (me) mdlAdapter.PacketIndicateHandler = (PVOID)(code + 0x7b50);
        memset(&timer, 0, sizeof(timer));
        Wk51InitializeTimer(&timer, &mdlAdapter, (PVOID)fixtureReceiveTimer, &contexts[1]);
        tracked = findTimer((WKN_NDIS_TIMER *)&timer);
        CHECK(tracked && tracked->Native.Dpc.DeferredRoutine == (PVOID)timerCallback &&
            tracked->Native.Dpc.DeferredContext == tracked);

        CHECK(registered.ResetHandler(&addressing, &contexts[0]) == WK51_PENDING);
        CHECK(a->Resetting && (PVOID)a->NativeSendComplete == sendInitial);
        if (me) {
            CHECK((ULONG_PTR)a->NativeIndicate == code + 0x7b50);
            mdlAdapter.PacketIndicateHandler = (PVOID)(code + 0x75c0);
        }
        lateReset = TRUE;
        mdlAdapter.SendCompleteHandler = sendDeserialized;
        mdlAdapter.ResetCompleteHandler = (PVOID)fixtureLateResetComplete;
        Wk51SetTimerEx((WKN_NDIS_TIMER *)&timer, 1, &contexts[0]);
        timerCallback(&contexts[1], tracked, &handles[0], &handles[1]);
        CHECK(lateTimers == timers + 1 && lateResetCompletions == completions + 1 && !a->Resetting);
        CHECK((PVOID)a->NativeSendComplete == sendDeserialized &&
            mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete);
        if (me) CHECK((ULONG_PTR)a->NativeIndicate == code + 0x75c0);
        timers = lateTimers;
        lateReset = FALSE;
        if (a->Resetting) {
            /* Continue the other cases when the negative control loses the timer. */
            a->Resetting = FALSE;
            mdlAdapter.ResetCompleteHandler = (PVOID)routeResetComplete;
        }

        mdlAllocatePacketPool(&status, &packetPool, 3, reserve);
        CHECK(status == WK51_OK);
        mdlAllocatePacketNormal(&status, &rxPacket, packetPool);
        CHECK(status == WK51_OK);
        mdlAllocateBufferPool(&status, &bufferPool, 2);
        CHECK(status == WK51_OK);
        memcpy(rxBytes, latePayload, 3);
        memcpy(rxBytes + 8, latePayload + 3, 2);
        mdlAllocateBuffer(&status, &rxMdls[0], bufferPool, rxBytes, 8);
        CHECK(status == WK51_OK);
        mdlAllocateBuffer(&status, &rxMdls[1], bufferPool, rxBytes + 8, 9);
        CHECK(status == WK51_OK);
        rxMdls[0]->Next = rxMdls[1];
        rxPacket->Private.Head = rxMdls[0];
        rxPacket->Private.Tail = rxMdls[1];
        rxMdls[0]->ByteCount = rxLength[0] = 3;
        rxMdls[1]->ByteCount = rxLength[1] = 2;
        packetOob(rxPacket)->HeaderSize = 14;
        rxExpectDpc = 1;
        rxMode = RX_INLINE_RETURN;

        mdlAdapter.PacketIndicateHandler = (PVOID)fixtureLateIndicate;
        registered.HandleInterruptHandler(&contexts[0]);
        CHECK(lateInterrupts == interrupts + 1 && lateIndications == indicated + 1);
        if (a->ReturnDpcQueued) runReceiveDpc();
        CHECK(rxReturns == returned + 1 && rxPacket->Private.Head == rxMdls[0]);

        mdlAdapter.PacketIndicateHandler = (PVOID)fixtureLateIndicate;
        mdlAdapter.TDCompleteHandler = td;
        Wk51SetTimerEx((WKN_NDIS_TIMER *)&timer, 1, &contexts[0]);
        timerCallback(&contexts[1], tracked, &handles[0], &handles[1]);
        CHECK(lateTimers == timers + 1 && lateIndications == indicated + 2);
        if (a->ReturnDpcQueued) runReceiveDpc();
        CHECK(rxReturns == returned + 2 && rxPacket->Private.Head == rxMdls[0]);
        CHECK(mdlAdapter.TDCompleteHandler == (PVOID)routeTdComplete);

        if (start % 2) {
            mdlAdapter.PacketIndicateHandler = rejected;
            registered.HandleInterruptHandler(&contexts[0]);
            CHECK(a->SlotsLost && lateInterrupts == interrupts + 1);
        } else {
            mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeComplete;
            Wk51SetTimerEx((WKN_NDIS_TIMER *)&timer, 1, &contexts[0]);
            timerCallback(&contexts[1], tracked, &handles[0], &handles[1]);
            CHECK(a->SlotsLost && lateTimers == timers + 1);
        }
        mdlFreePacketNormal(rxPacket);
        mdlIoFree(rxMdls[0]);
        mdlIoFree(rxMdls[1]);
        mdlFreePacketPool(packetPool);
        mdlFreeBufferPool(bufferPool);
        registered.HaltHandler(&contexts[0]);
        CHECK(mdlAdapter.PacketIndicateHandler ==
            (start % 2 ? rejected : (PVOID)fixtureLateIndicate));
        CHECK(mdlAdapter.TDCompleteHandler ==
            (start % 2 ? td : (PVOID)fixtureNativeComplete));
        CHECK(mdlAdapter.SendCompleteHandler == sendDeserialized);
        CHECK(mdlAdapter.ResetCompleteHandler == (PVOID)fixtureLateResetComplete);
        CHECK(!findTimer((WKN_NDIS_TIMER *)&timer));
        CHECK(lateTimers == timers + 1 && !allocations && !adapters);
        translateMdls = FALSE;
    }
    rxExpectDpc = 0;
    attributes = WK51_SURPRISE_OK;
}

static WKN_MINIPORT_TIMER haltTimer;
static unsigned haltTimerCalls;

static VOID fixtureHaltTimer(PVOID arg0, PVOID context, PVOID arg2, PVOID arg3)
{
    (void)arg0; (void)context; (void)arg2; (void)arg3;
    ++haltTimerCalls;
}

static VOID fixtureHaltWithTimer(PVOID context)
{
    WK51_TIMER_FUNCTION fire = (WK51_TIMER_FUNCTION)haltTimer.MiniportTimerFunction;

    fire(NULL, haltTimer.MiniportTimerContext, NULL, NULL);
    miniHalt(context);
}

static VOID mdlHaltTimerCase(void)
{
    WK51_CHARS c = sample();
    WK51_TIMER_FUNCTION fire;
    ULONG error, status;
    unsigned selected, medium;

    puts("routed_mdl_timer_admission_closes_before_vendor_halt");
    c.InitializeHandler = mdlMiniInitialize;
    c.HaltHandler = fixtureHaltWithTimer;
    prepareMdlAdapter(&c);
    mdlAdapter.PacketIndicateHandler = (PVOID)(ULONG_PTR)0x1001280;
    mdlAdapter.SendCompleteHandler = (PVOID)(ULONG_PTR)0x10057b0;
    mdlAdapter.TDCompleteHandler = (PVOID)(ULONG_PTR)0x10044d0;
    status = registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL);
    CHECK(status == WK51_OK);
    if (status != WK51_OK) return;
    memset(&haltTimer, 0, sizeof(haltTimer));
    haltTimerCalls = 0;
    Wk51InitializeTimer(&haltTimer, &mdlAdapter, (PVOID)fixtureHaltTimer, NULL);
    fire = (WK51_TIMER_FUNCTION)haltTimer.MiniportTimerFunction;
    CHECK(fire == mdlTimer);
    fire(NULL, haltTimer.MiniportTimerContext, NULL, NULL);
    CHECK(haltTimerCalls == 1);
    registered.HaltHandler(&contexts[0]);
    CHECK(haltTimerCalls == 1 && !allocations && !adapters);
    translateMdls = FALSE;
}

static VOID mdlReceiveCases(void)
{
    WK51_CHARS c = sample();
    WKN_PACKET *packet, *other, *spare, *batch[2];
    WK51_PACKET_INDICATE indicate;
    PVOID packetPool, bufferPool;
    ULONG status;
    unsigned before, profile;
    unsigned reserve = sizeof(WKN_PACKET) - FIELD_OFFSET(WKN_PACKET, ProtocolReserved);

    puts("routed_mdl_receive_lengths_resources_return_and_pool_rundown");
    c.InitializeHandler = mdlMiniInitialize;
    c.HaltHandler = fixtureMiniHalt;
    c.ReturnPacketHandler = fixtureMiniReturn;
    for (profile = 0; profile < 2; ++profile) {
        mdlSafeLayout = profile;
        attributes = profile ? WK51_DESERIALIZE : 0;
        beginMdlAdapter(&c);
        if (profile) mdlAllocatePacketPoolEx(&status, &packetPool, 3, 0, reserve);
        else mdlAllocatePacketPool(&status, &packetPool, 3, reserve);
        CHECK(status == WK51_OK && packetPool && opened == 1);
        failPool = 1;
        mdlAllocatePacketNormal(&status, &packet, packetPool);
        CHECK(status == WK51_RESOURCES && !packet && !issued);
        failPool = 0;
        mdlAllocatePacketNormal(&status, &packet, packetPool);
        CHECK(status == WK51_OK && packet && outstanding == 1);
        mdlAllocatePacketDpr(&status, &other, packetPool);
        CHECK(status == WK51_OK && other && packetVariantAlloc == PACKET_DPR);
        mdlAllocatePacketNonInterlocked(&status, &spare, packetPool);
        CHECK(status == WK51_OK && spare && packetVariantAlloc == PACKET_NONINTERLOCKED);
        mdlFreePacketNonInterlocked(spare);
        CHECK(packetVariantFree == PACKET_NONINTERLOCKED && outstanding == 2);
        mdlAllocateBufferPool(&status, &bufferPool, 2);
        CHECK(status == WK51_OK && bufferPool && nativeBufferPools == 1);
        mdlAllocateBuffer(&status, &rxMdls[0], bufferPool, rxBytes, 8);
        CHECK(status == WK51_OK);
        mdlAllocateBuffer(&status, &rxMdls[1], bufferPool, rxBytes + 8, 9);
        CHECK(status == WK51_OK && twinsLive == 2);
        rxMdls[0]->Next = rxMdls[1];
        packet->Private.Head = other->Private.Head = rxMdls[0];
        packet->Private.Tail = other->Private.Tail = rxMdls[1];
        packetOob(packet)->HeaderSize = packetOob(other)->HeaderSize = 14;
        rxPacket = batch[0] = batch[1] = packet;
        indicate = (WK51_PACKET_INDICATE)mdlAdapter.PacketIndicateHandler;

        rxMdls[0]->ByteCount = rxLength[0] = 3;
        rxMdls[1]->ByteCount = rxLength[1] = 4;
        rxMode = RX_RESOURCES;
        packetStatus(packet, WK51_RESOURCES);
        packet->Private.ValidCounts = TRUE;
        before = rxReturns;
        indicate(&mdlAdapter, batch, 1);
        CHECK(rxReturns == before && (ULONG)packetOob(packet)->Status == WK51_RESOURCES);
        CHECK(packet->Private.Head == rxMdls[0] && packet->Private.Tail == rxMdls[1] && !packet->Private.ValidCounts);

        rxMode = RX_IMMEDIATE;
        packetStatus(packet, WK51_OK);
        indicate(&mdlAdapter, batch, 1);
        if (profile) {
            CHECK(packet->Private.Head != rxMdls[0]);
            registered.ReturnPacketHandler(&contexts[0], packet);
            ++before;
        }
        CHECK(rxReturns == before && packet->Private.Head == rxMdls[0]);

        rxMode = RX_PENDING;
        rxMdls[0]->ByteCount = rxLength[0] = 8;
        rxMdls[1]->ByteCount = rxLength[1] = 9;
        before = rxNativeCalls;
        indicate(&mdlAdapter, batch, 2);
        CHECK(rxNativeCalls == before + 1 && packet->Private.Head != rxMdls[0]);
        packetStatus(other, WK51_OK);
        indicate(&mdlAdapter, &other, 1); /* Same MDLs already belong to packet. */
        CHECK(rxNativeCalls == before + 1 && other->Private.Head == rxMdls[0]);
        before = rxReturns;
        if (profile) {
            rxExpectDpc = 1;
            runReceiveDpc();
            rxExpectDpc = 0;
            ++before;
        }
        registered.ReturnPacketHandler(&contexts[0], packet);
        registered.ReturnPacketHandler(&contexts[0], packet);
        CHECK(rxReturns == before + 1 && packet->Private.Head == rxMdls[0]);

        rxMode = RX_INLINE_RETURN;
        indicate = (WK51_PACKET_INDICATE)mdlAddress(NULL, "ndis.sys", "NdisMIndicateReceivePacket", 0);
        before = rxReturns;
        indicate(&mdlAdapter, batch, 1);
        CHECK(rxReturns == before);
        rxExpectDpc = 1;
        runReceiveDpc();
        rxExpectDpc = 0;
        CHECK(rxReturns == before + 1 && packet->Private.Head == rxMdls[0]);

        rxMdls[0]->ByteCount = 9; /* Beyond the owned span. No native call. */
        before = rxNativeCalls;
        failPool = 1; /* The indication and dropped return need no allocation. */
        indicate(&mdlAdapter, batch, 1);
        failPool = 0;
        CHECK(rxNativeCalls == before && packet->Private.Head == rxMdls[0]);
        if (profile) {
            rxExpectDpc = 1;
            runReceiveDpc();
            rxExpectDpc = 0;
        } else CHECK((ULONG)packetOob(packet)->Status == WK51_OK);
        rxMdls[0]->ByteCount = 8;

        rxPacket = other;
        rxMode = RX_PENDING;
        indicate(&mdlAdapter, &other, 1);
        rxFreeInReturn = !profile;
        rxAtHalt = profile ? NULL : other;
        before = rxReturns;
        stopAdapter(0);
        rxFreeInReturn = 0;
        if (profile) {
            CHECK(!adapters && outstanding == 2 && rxReturns == before);
            mdlFreePacketDpr(other);
            CHECK(outstanding == 2); /* Native still has the loan. */
            registered.ReturnPacketHandler(&contexts[0], other);
            CHECK(rxReturns == before && outstanding == 1);
        } else CHECK(rxReturns == before + 1 && packetVariantFree == PACKET_DPR && outstanding == 1);
        CHECK(mdlAdapter.PacketIndicateHandler == (PVOID)fixtureNativeIndicate);
        mdlFreePacketPool(packetPool);
        mdlFreeBufferPool(bufferPool);
        CHECK(opened == 1 && nativeBufferPools == 1);
        mdlFreePacketNormal(packet);
        mdlIoFree(rxMdls[0]);
        mdlIoFree(rxMdls[1]);
        CHECK(!opened && !outstanding && !nativeBufferPools && !twinsLive && !mdlLive && !allocations);
        translateMdls = FALSE;
    }
    attributes = WK51_SURPRISE_OK;
}

static unsigned mdlAttributeCompletions;
static int mdlLegacyAttribute;

static VOID fixtureAttributeComplete(PVOID handle, WKN_PACKET *packet, ULONG status)
{
    ++mdlAttributeCompletions;
    fixtureNativeComplete(handle, packet, status);
}

static ULONG fixtureInitializeWithAttributes(PULONG error, unsigned *selected, unsigned *media,
                                             unsigned count, PVOID handle, PVOID config)
{
    ULONG status = mdlMiniInitialize(error, selected, media, count, handle, config);

    if (find(handle, 1)->SlotsLost) return status;
    CHECK(mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete);
    nativeAttributesWrite = NULL;
    Wk51Attributes(handle, &contexts[0], 3, attributes, 0);
    CHECK(mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete);
    if (mdlLegacyAttribute) {
        nativeAttributesWrite = fixtureAttributeWrite;
        Wk51AttributesLegacy(handle, &contexts[0], TRUE, 0);
        nativeAttributesWrite = NULL;
        CHECK(mdlAdapter.SendCompleteHandler == (PVOID)routeSendComplete);
    }
    return status;
}

static VOID mdlAttributeCases(void)
{
    WK51_CHARS c = sample();
    ULONG_PTR code = (ULONG_PTR)fixtureAttributeComplete - 0x5870;
    PVOID initial = (PVOID)(code + 0x57b0);
    PVOID indicate = (PVOID)(code + 0x1280);
    PVOID td = (PVOID)(code + 0x44d0);
    ULONG error;
    unsigned selected, medium, before;
    int fail;

    puts("routed_mdl_native_attribute_send_completion_replacement");
    c.InitializeHandler = fixtureInitializeWithAttributes;
    c.SendHandler = mdlMiniSend;
    mdlSafeLayout = 0;
    attributes = WK51_DESERIALIZE;
    for (fail = 0; fail < 2; ++fail) {
        begin(&c);
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        translateMdls = TRUE;
        memset(&mdlAdapter, 0, sizeof(mdlAdapter));
        mdlAdapter.SendCompleteHandler = initial;
        mdlAdapter.PacketIndicateHandler = indicate;
        mdlAdapter.TDCompleteHandler = td;
        mdlAttributeTarget = (PVOID)fixtureAttributeComplete;
        nativeAttributesWrite = fixtureAttributeWrite;
        initializeFail = mdlLegacyAttribute = fail;
        if (fail) {
            CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_FAILURE);
        } else if (registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_OK) {
            WK51_SEND_COMPLETE complete = (WK51_SEND_COMPLETE)mdlAdapter.SendCompleteHandler;
            mdlPacket(0);
            mdlSendStatus = WK51_PENDING;
            before = mdlAttributeCompletions;
            CHECK(registered.SendHandler(&contexts[0], &mdlNative[0].Packet, 0) == WK51_PENDING);
            complete(&mdlAdapter, mdlVendorPacket, WK51_OK);
            complete(&mdlAdapter, mdlVendorPacket, WK51_OK);
            CHECK(mdlAttributeCompletions == before + 1 && mdlLastNative == &mdlNative[0].Packet);
            registered.HaltHandler(&contexts[0]);
        } else {
            CHECK(0 && "native attributes must not fail a successful Initialize");
        }
        CHECK(!adapters && !allocations && !mdlLive);
        CHECK(mdlAdapter.SendCompleteHandler == (PVOID)fixtureAttributeComplete &&
              mdlAdapter.PacketIndicateHandler == indicate &&
              mdlAdapter.TDCompleteHandler == td);
        translateMdls = FALSE;
    }
    initializeFail = mdlLegacyAttribute = 0;
    for (fail = 0; fail < 3; ++fail) {
        int haltedBefore = halted;
        ULONG status;

        begin(&c);
        CHECK(Wk51MdlInit(&mdlRegistry, &mdlOps));
        translateMdls = TRUE;
        memset(&mdlAdapter, 0, sizeof(mdlAdapter));
        mdlAdapter.SendCompleteHandler = initial;
        mdlAdapter.PacketIndicateHandler = indicate;
        mdlAdapter.TDCompleteHandler = td;
        mdlAttributeTarget = fail == 2 ? (PVOID)fixtureNativeComplete :
                             fail == 1 ? (PVOID)fixtureAttributeComplete : NULL;
        mdlAttributeBadTd = fail == 1;
        nativeAttributesWrite = fixtureAttributeWrite;
        status = registered.InitializeHandler(&error, &selected, &medium, 1, &mdlAdapter, NULL);
        CHECK(status == WK51_FAILURE);
        if (status == WK51_OK) registered.HaltHandler(&contexts[0]);
        CHECK(halted == haltedBefore + 1 && !adapters && !allocations);
        CHECK(mdlAdapter.SendCompleteHandler == mdlAttributeTarget);
        CHECK(mdlAdapter.TDCompleteHandler == (mdlAttributeBadTd ? NULL : td));
        translateMdls = FALSE;
    }
    mdlAttributeBadTd = 0;
    attributes = WK51_SURPRISE_OK;
}

static unsigned rxReturnsBeforeHalt;

static ULONG fixtureInitializeWithReceive(PULONG error, unsigned *selected, unsigned *media,
                                          unsigned count, PVOID handle, PVOID config)
{
    ULONG status = mdlMiniInitialize(error, selected, media, count, handle, config);
    WK51_PACKET_INDICATE indicate = (WK51_PACKET_INDICATE)mdlAdapter.PacketIndicateHandler;

    indicate(handle, &rxPacket, 1);
    if (status == WK51_OK)
        mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
    return status;
}

static VOID fixtureHaltAfterSlotLoss(PVOID context)
{
    CHECK(rxReturns == rxReturnsBeforeHalt + 1);
    miniHalt(context);
}

static VOID mdlInitializeRundownCases(void)
{
    WK51_CHARS c = sample();
    WK51_MDL_OPS ops;
    PVOID packetPool, bufferPool;
    ULONG status;
    unsigned before, selected, medium;
    int fail, haltedBefore;

    puts("routed_mdl_initialize_failure_drains_receive_ownership");
    c.InitializeHandler = fixtureInitializeWithReceive;
    c.HaltHandler = fixtureHaltAfterSlotLoss;
    c.ReturnPacketHandler = fixtureMiniReturn;
    mdlSafeLayout = 0;
    for (fail = 0; fail < 2; ++fail) {
        begin(&c);
        bindMdlProviders(&ops);
        CHECK(Wk51MdlInit(&mdlRegistry, &ops));
        translateMdls = TRUE;
        memset(&mdlAdapter, 0, sizeof(mdlAdapter));
        mdlAdapter.SendCompleteHandler = (PVOID)fixtureNativeComplete;
        mdlAdapter.PacketIndicateHandler = (PVOID)fixtureNativeIndicate;
        mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
        mdlAllocatePacketPool(&status, &packetPool, 3,
            sizeof(WKN_PACKET) - FIELD_OFFSET(WKN_PACKET, ProtocolReserved));
        CHECK(status == WK51_OK && packetPool);
        mdlAllocatePacketNormal(&status, &rxPacket, packetPool);
        CHECK(status == WK51_OK && rxPacket);
        mdlAllocateBufferPool(&status, &bufferPool, 2);
        CHECK(status == WK51_OK && bufferPool);
        rxLength[0] = 8;
        rxLength[1] = 9;
        mdlAllocateBuffer(&status, &rxMdls[0], bufferPool, rxBytes, rxLength[0]);
        CHECK(status == WK51_OK && rxMdls[0]);
        mdlAllocateBuffer(&status, &rxMdls[1], bufferPool, rxBytes + 8, rxLength[1]);
        CHECK(status == WK51_OK && rxMdls[1]);
        rxMdls[0]->Next = rxMdls[1];
        rxPacket->Private.Head = rxMdls[0];
        rxPacket->Private.Tail = rxMdls[1];
        packetOob(rxPacket)->HeaderSize = 14;
        rxMode = RX_INLINE_RETURN;
        before = rxNativeCalls;
        rxReturnsBeforeHalt = rxReturns;
        haltedBefore = halted;
        initializeFail = fail;
        rxExpectDpc = dispatchReceiveDpcOnQueue = 1;
        CHECK(registered.InitializeHandler(&status, &selected, &medium, 1, &mdlAdapter, NULL) == WK51_FAILURE);
        rxExpectDpc = dispatchReceiveDpcOnQueue = initializeFail = 0;
        CHECK(!adapters && halted == haltedBefore + !fail && rxNativeCalls == before + 1);
        CHECK(rxReturns == rxReturnsBeforeHalt + !fail);
        CHECK(mdlAdapter.SendCompleteHandler == (PVOID)fixtureNativeComplete &&
              mdlAdapter.PacketIndicateHandler == (PVOID)fixtureNativeIndicate &&
              mdlAdapter.TDCompleteHandler == (PVOID)fixtureNativeTdComplete);
        CHECK(rxPacket->Private.Head == rxMdls[0] && rxPacket->Private.Tail == rxMdls[1]);
        mdlFreePacketNormal(rxPacket);
        mdlFreePacketPool(packetPool);
        mdlIoFree(rxMdls[0]);
        mdlIoFree(rxMdls[1]);
        mdlFreeBufferPool(bufferPool);
        CHECK(!opened && !outstanding && !nativeBufferPools && !twinsLive && !mdlLive && !allocations);
        translateMdls = FALSE;
    }
}

static ULONG tdStatus;
static unsigned tdCount, tdCalls, tdCompletions, tdNativeCount;
static int tdInline;
static ULONG tdNativeStatus, resetStatus;
static unsigned resetCompletions;
static WKN_PACKET *tdPacket;
static PVOID tdReceive = (PVOID)0x5678;
static UCHAR tdPayload[7];

static ULONG fixtureMiniTransfer(WKN_PACKET *packet, unsigned *done, PVOID context,
                                 PVOID receive, unsigned offset, unsigned requested)
{
    PMDL first = packet->Private.Head, tail = packet->Private.Tail;
    WK51_TD_COMPLETE complete = (WK51_TD_COMPLETE)mdlAdapter.TDCompleteHandler;
    callback();
    ++tdCalls;
    tdPacket = packet;
    CHECK(packet != &mdlNative[0].Packet && first && tail && first != (PMDL)&mdlBuffers[0][0]);
    if (!first || !tail || first == (PMDL)&mdlBuffers[0][0]) return WK51_FAILURE;
    CHECK(first->Next == tail && !tail->Next && !packet->Private.ValidCounts);
    CHECK(context == &contexts[0] && receive == tdReceive && offset == 13 && requested == 8);
    CHECK(first->ByteCount == 3 && tail->ByteCount == 4);
    memset(first->Address, 0x42, first->ByteCount);
    memset(tail->Address, 0x53, tail->ByteCount);
    if (tdInline == 2) complete = (WK51_TD_COMPLETE)mdlAddress(NULL, "ndis.sys", "NdisMTransferDataComplete", 0);
    if (tdInline) {
        complete(&mdlAdapter, packet, tdStatus, tdCount);
        complete(&mdlAdapter, packet, WK51_OK, 0);
        CHECK(mdlLive >= 2);
        return WK51_PENDING;
    }
    *done = tdCount;
    return tdStatus;
}

static VOID fixtureNativeTdComplete(PVOID handle, WKN_PACKET *packet, ULONG status, unsigned n)
{
    callback();
    CHECK(handle == &mdlAdapter && packet == &mdlNative[0].Packet);
    CHECK(!tdPacket->Private.Head && !tdPacket->Private.Tail && !tdPacket->Private.ValidCounts);
    mdlNativeUnchanged(0);
    ++tdCompletions;
    tdNativeStatus = status;
    tdNativeCount = n;
}

static ULONG fixtureMiniReset(PBOOLEAN addressing, PVOID context)
{
    (void)addressing; (void)context;
    callback();
    return resetStatus;
}

static VOID fixtureNativeResetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    callback();
    CHECK(handle == &mdlAdapter && status == WK51_OK && addressing);
    ++resetCompletions;
}

static VOID mdlTransferCases(void)
{
    WK51_CHARS c = sample();
    UCHAR want[7] = { 0x42, 0x42, 0x42, 0x53, 0x53, 0x53, 0x53 };
    ULONG status;
    unsigned done, before, profile;
    BOOLEAN addressing = FALSE;
    WK51_TD_COMPLETE complete;
    WKN_PACKET *packet = &mdlNative[0].Packet;

    puts("routed_mdl_transfer_writes_inline_async_reset_and_retirement");
    c.InitializeHandler = mdlMiniInitialize;
    c.TransferDataHandler = fixtureMiniTransfer;
    c.ResetHandler = fixtureMiniReset;
    for (profile = 0; profile < 2; ++profile) {
        mdlSafeLayout = profile;
        beginMdlAdapter(&c);
        /* Reinitialize with the optional asynchronous reset slot. */
        stopAdapter(0);
        memset(&mdlAdapter, 0, sizeof(mdlAdapter));
        mdlAdapter.SendCompleteHandler = (PVOID)fixtureNativeComplete;
        mdlAdapter.PacketIndicateHandler = (PVOID)fixtureNativeIndicate;
        mdlAdapter.TDCompleteHandler = (PVOID)fixtureNativeTdComplete;
        mdlAdapter.ResetCompleteHandler = (PVOID)fixtureNativeResetComplete;
        CHECK(registered.InitializeHandler(&status, &done, &before, 1, &mdlAdapter, NULL) == WK51_OK);
        mdlPacket(0);
        fixtureBuffer(&mdlBuffers[0][0], (PMDL)&mdlBuffers[0][1], tdPayload, NULL, 3);
        fixtureBuffer(&mdlBuffers[0][1], NULL, tdPayload + 3, NULL, 4);
        complete = (WK51_TD_COMPLETE)mdlAdapter.TDCompleteHandler;
        tdStatus = WK51_OK;
        tdCount = 7;
        memset(tdPayload, 0, sizeof(tdPayload));
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_OK);
        CHECK(done == 7 && !memcmp(tdPayload, want, sizeof(want)) && !mdlLive);
        mdlNativeUnchanged(0);

        tdInline = 2;
        tdStatus = WK51_FAILURE;
        tdCount = 4;
        before = tdCompletions;
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_FAILURE);
        CHECK(done == 4 && tdCompletions == before && !mdlLive);
        tdInline = 0;
        tdStatus = WK51_OK;
        tdCount = 8; /* Destination span is only seven bytes. */
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_FAILURE);
        CHECK(!done && !mdlLive);

        before = tdCalls;
        mdlFailAt = mdlAttempts + 2;
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_RESOURCES);
        CHECK(!done && tdCalls == before && !mdlLive);
        mdlFailAt = 0;

        tdStatus = WK51_PENDING;
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_PENDING);
        CHECK(!done && mdlLive == 2);
        before = tdCompletions;
        done = 1;
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[1], tdReceive, 13, 8) == WK51_FAILURE);
        CHECK(!done && mdlLive == 2);
        resetStatus = WK51_PENDING;
        CHECK(registered.ResetHandler(&addressing, &contexts[0]) == WK51_PENDING);
        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_FAILURE);
        CHECK(!done && mdlLive == 2);
        complete(&mdlAdapter, tdPacket, WK51_OK, 6);
        complete(&mdlAdapter, tdPacket, WK51_FAILURE, 0);
        CHECK(!mdlLive && tdCompletions == before + 1 && tdNativeCount == 6 && tdNativeStatus == WK51_OK);
        before = resetCompletions;
        ((WK51_RESET_COMPLETE)mdlAdapter.ResetCompleteHandler)(&mdlAdapter, WK51_OK, TRUE);
        ((WK51_RESET_COMPLETE)mdlAdapter.ResetCompleteHandler)(&mdlAdapter, WK51_OK, TRUE);
        CHECK(resetCompletions == before + 1);

        CHECK(registered.TransferDataHandler(packet, &done, &contexts[0], tdReceive, 13, 8) == WK51_PENDING);
        before = tdCompletions;
        surpriseAdapter(0);
        CHECK(mdlLive == 2 && tdCompletions == before);
        complete(&mdlAdapter, tdPacket, WK51_OK, 6);
        CHECK(!mdlLive && tdCompletions == before);
        stopAdapter(0);
        CHECK(!allocations && mdlAdapter.TDCompleteHandler == (PVOID)fixtureNativeTdComplete &&
            mdlAdapter.ResetCompleteHandler == (PVOID)fixtureNativeResetComplete);
        translateMdls = FALSE;
    }
}
