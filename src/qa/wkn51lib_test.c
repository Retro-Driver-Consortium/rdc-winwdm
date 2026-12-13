/* The native NDIS supplement over the Second Edition and Me buffer mappers.
 * Design record 0044, sections 3.2 and 3.3.1.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ndis/wkn51.h"
#include "../kernel/wkw120vxd.h"

long WK51_API WkN51Initialize(void);
PVOID WK51_API resolveNative(unsigned, PVOID, const char *);
void WK51_API WkN51SetNativeLookup(void *(WK_CDECL *)(unsigned, void *, const char *));
VOID WK51_API WkN51PowerSource(unsigned);
void WK51_API WkW120SetRegistered(const WKW120_REGISTERED *, unsigned long);
ULONG WK51_API version(VOID);
/* The WK51_9X build compiles the Fddi bodies wkn51l.def exports
 * (record 0044, section 3.3.4): taking their addresses fails the link here
 * when they are compiled out under WK51_9X. */
ULONG WK51_API fddiChangeLong(PVOID filter, PVOID handle, PVOID request, unsigned count,
    PUCHAR addresses, BOOLEAN set);
BOOLEAN WK51_API fddiCreate(unsigned maxLong, unsigned maxShort, PVOID addressChange,
    PVOID filterChange, PVOID closeAction, PUCHAR adapterLong, PUCHAR adapterShort, PVOID lock, PVOID *filter);
VOID WK51_API fddiComplete(PVOID filter);
UCHAR WK51_API partialId(VOID);
ULONG WK51_API dmaAlignment(PVOID);
VOID WK51_API registerUnload(PVOID, PDRIVER_UNLOAD);
PDRIVER_UNLOAD WkN51TestUnloadHandler(PVOID);
unsigned WK51_API packetSize(unsigned);
PVOID WK51_API packetPool(WKN_PACKET *);
PVOID WK51_API routineAddress(PUNICODE_STRING);
VOID WK51_API firstBuffer(WKN_PACKET *, PMDL *, PVOID *, unsigned *, unsigned *, unsigned);
VOID WK51_API copyPackets(WKN_PACKET *, unsigned, unsigned, WKN_PACKET *, unsigned, unsigned *, unsigned);

static unsigned checks, failures, initialized, legacyMaps, safeMaps, lengthQueries, lastPriority;
static PMDL unmappable;
static unsigned allocations;
static int failAllocation;

/* Native answers come from a different layout, with poisoned MDL fields. */
typedef struct {
    MDL Poison;
    PMDL Next;
    unsigned Length;
    PVOID Address;
} NATIVE_BUFFER;

void *Wk51NextBuffer(void *buffer) { return ((NATIVE_BUFFER *)buffer)->Next; }

#define CHECK(test) do { ++checks; if (!(test)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #test); } } while (0)
#include "wkn51packet_host.h"

VOID KeInitializeSpinLock(KSPIN_LOCK *value) { *value = 0; ++initialized; }
VOID KeAcquireSpinLock(KSPIN_LOCK *value, KIRQL *old) { (void)value; *old = 0; }
VOID KeReleaseSpinLock(KSPIN_LOCK *value, KIRQL old) { (void)value; (void)old; }
VOID NdisAllocateSpinLock(WKN_SPIN_LOCK *value) { (void)value; }
VOID NdisFreeSpinLock(WKN_SPIN_LOCK *value) { (void)value; }
VOID NdisAcquireSpinLock(WKN_SPIN_LOCK *value) { (void)value; }
VOID NdisReleaseSpinLock(WKN_SPIN_LOCK *value) { (void)value; }
LONG NdisInterlockedIncrement(PLONG p)
{
    LONG value = ++*p;
    return (value > 0) - (value < 0);
}
ULONG NdisAllocateMemoryWithTag(PVOID *address, unsigned size, ULONG tag)
{
    (void)tag;
    *address = failAllocation ? NULL : malloc(size);
    if (!*address) return WK51_RESOURCES;
    ++allocations;
    return WK51_OK;
}
VOID NdisFreeMemory(PVOID address, unsigned size, unsigned flags)
{ (void)size; (void)flags; --allocations; free(address); }

static void checkQueryOutputs(PVOID *address, unsigned *length)
{
    if (!address || !length) {
        fputs("FAIL: NDIS buffer query requires both outputs\n", stderr);
        exit(EXIT_FAILURE);
    }
}

VOID NdisQueryBuffer(PMDL mdl, PVOID *address, unsigned *length)
{
    NATIVE_BUFFER *buffer = (NATIVE_BUFFER *)mdl;
    checkQueryOutputs(address, length);
    ++legacyMaps;
    *address = buffer->Address;
    *length = buffer->Length;
}

VOID NdisQueryBufferOffset(PMDL mdl, unsigned *offset, unsigned *length)
{
    ++lengthQueries;
    *offset = 0;
    *length = ((NATIVE_BUFFER *)mdl)->Length;
}

VOID NdisQueryBufferSafe(PMDL mdl, PVOID *address, unsigned *length, unsigned priority)
{
    NATIVE_BUFFER *buffer = (NATIVE_BUFFER *)mdl;
    checkQueryOutputs(address, length);
    ++safeMaps;
    lastPriority = priority;
    *address = mdl == unmappable ? NULL : buffer->Address;
    *length = *address ? buffer->Length : 0;
}

static PVOID lookup(const char *name)
{
    WCHAR wide[128];
    unsigned i;
    UNICODE_STRING query;
    /* Length counts the name alone. The next character is deliberately set. */
    for (i = 0; name[i]; ++i) wide[i] = (WCHAR)name[i];
    wide[i] = '!';
    query.Buffer = wide;
    query.Length = (USHORT)(i * sizeof(WCHAR));
    query.MaximumLength = query.Length + sizeof(WCHAR);
    return routineAddress(&query);
}

static void checkPublication(void)
{
    static int version, lookupRoutine, excluded;
    static const WKW120_REGISTERED names[] = {
        { "ndis.sys", "NdisGetRoutineAddress", &lookupRoutine },
        { "ndis.sys", "NdisGetVersion", &version },
        { "ndis.sys", "NdisQueryBufferSafe", &excluded },
    };
    CHECK(WkN51Initialize() == 0);
    CHECK(initialized == 1);
    CHECK(lookup("NdisGetVersion") == NULL);
    WkW120SetRegistered(names, 2);
    CHECK(lookup("NdisGetRoutineAddress") == &lookupRoutine);
    CHECK(lookup("NdisGetVersion") == &version);
    CHECK(lookup("NdisQueryBufferSafe") == NULL);
    CHECK(lookup("ndisgetversion") == NULL);
    WkW120SetRegistered(names + 1, 1);
    CHECK(lookup("NdisGetRoutineAddress") == NULL);
    CHECK(lookup("NdisGetVersion") == &version);
    WkW120SetRegistered(NULL, 0);
    CHECK(lookup("NdisGetVersion") == NULL);
}

static void *WK_CDECL oldVxdLookup(unsigned operation, void *lease, const char *name)
{
    switch (operation) {
    case WK51_ROUTE_THREAD_TABLE_V1:
    case WK51_ROUTE_THREAD_STOPPING_V1:
    case WK51_SE_NDIS_ABSENT:
        return NULL;
    case WK51_NATIVE_FIND:
        return name && !strcmp(name, "native") ? lease : NULL;
    default:
        return NULL;
    }
}

static void checkOldVxd(void)
{
    const WKW120_ROUTE_THREAD_TABLE_V1 *table = NULL;

    WkN51SetNativeLookup(oldVxdLookup);
    CHECK(resolveNative(WK51_ROUTE_THREAD_TABLE_V1, &table, NULL) == NULL && !table);
    CHECK(resolveNative(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL) == NULL);
    CHECK(resolveNative(WK51_SE_NDIS_ABSENT, NULL, "native") == NULL);
    CHECK(resolveNative(WK51_NATIVE_FIND, &table, "native") == &table);
    CHECK(lookup(WKW120_ROUTE_THREAD_QUERY) == NULL);
    WkN51SetNativeLookup(NULL);
}

static void checkBindingPublication(void)
{
    static const WKW120_REGISTERED names[] = {
        { "ndis.sys", "NdisClGetProtocolVcContextFromTapiCallId", (PVOID)WkN51TapiContext },
        { "ndis.sys", "NdisMCmRequest", (PVOID)WkN51MCmRequest },
        { "ndis.sys", "NdisIMCancelInitializeDeviceInstance", (PVOID)WkN51CancelInitialize },
        { "ndis.sys", "NdisQueryBindInstanceName", (PVOID)WkN51QueryBindName }
    };
    static const struct {
        WCHAR Text[12];
        USHORT Bytes;
        unsigned Value;
    } cases[] = {
        { { 'a', 'B', '3' }, 6, 0xab3 },
        { { 1, ' ', '+', 'f', 'Z', '1' }, 12, 15 },
        { { '-', 'F', 'f' }, 6, 0xffffff01u },
        { { 'F' }, 0, 0 },
        { { 1, ' ' }, 4, 0 },
        { { ' ', '-' }, 4, 0 },
        { { 'z', 'a' }, 4, 0 },
        { { 'e', 0, 'a' }, 6, 14 },
        { { '0', 'x', 'f' }, 6, 0 },
        { { '1', 0xff21, 'a' }, 6, 1 },
        { { 'A', 'B' }, 3, 10 },
        { { '1', '0', '0', '0', '0', '0', '0', '0', 'f' }, 18, 15 },
        { { '-', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f' }, 18, 1 }
    };
    WCHAR text[] = { 'x' };
    UNICODE_STRING name = { 2, 2, text };
    PVOID context = &name;
    unsigned char request[] = { 8, 9, 10, 11 };
    unsigned i, before = allocations;

    WkW120SetRegistered(names, sizeof(names) / sizeof(names[0]));
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(lookup(names[i].Name) == names[i].Address);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        UNICODE_STRING callId = { cases[i].Bytes, cases[i].Bytes, (WCHAR *)cases[i].Text };
        context = &name;
        CHECK(WkN51TapiContext(callId, &context) == WK51_OK);
        CHECK((ULONG_PTR)context == cases[i].Value);
    }
    CHECK(WkN51TapiContext(name, NULL) == (int)WK51_FAILURE);
    context = &name;
    CHECK(WkN51TapiContext((UNICODE_STRING){ 2, 0, text }, &context) == (int)WK51_FAILURE && context == &name);
    CHECK(WkN51TapiContext((UNICODE_STRING){ 2, 2, NULL }, &context) == (int)WK51_FAILURE && context == &name);
    CHECK(WkN51TapiContext((UNICODE_STRING){ 0, 0, NULL }, &context) == WK51_OK && !context);
    CHECK(WkN51MCmRequest((PVOID)1, NULL, NULL, (struct _NDIS_REQUEST *)request) == (int)WK51_FAILURE);
    CHECK(WkN51MCmRequest(NULL, (PVOID)1, (PVOID)1, (struct _NDIS_REQUEST *)1) == (int)WK51_FAILURE);
    CHECK(!memcmp(request, (unsigned char[]){ 8, 9, 10, 11 }, sizeof(request)));
    CHECK(WkN51CancelInitialize((PVOID)1, &name) == WK51_OK);
    CHECK(WkN51CancelInitialize((PVOID)1, (PUNICODE_STRING)1) == WK51_OK);
    CHECK(WkN51QueryBindName(&name, (PVOID)1) == (int)WK51_FAILURE);
    CHECK(name.Length == 2 && name.MaximumLength == 2 && name.Buffer == text && text[0] == 'x');
    CHECK(allocations == before);
    WkW120SetRegistered(NULL, 0);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) CHECK(!lookup(names[i].Name));
}

static void checkMapping(void)
{
    char a[8] = "abc", b[8] = "def", target[12] = "-----------";
    NATIVE_BUFFER tail = { { NULL, 7, NULL }, NULL, 3, b };
    NATIVE_BUFFER head = { { NULL, 7, NULL }, &tail.Poison, 3, a };
    NATIVE_BUFFER empty = { { NULL, 7, NULL }, &head.Poison, 0, a };
    NATIVE_BUFFER destination = { { NULL, 7, NULL }, NULL, 5, target + 1 };
    NATIVE_BUFFER secondDestination = { { NULL, 7, NULL }, NULL, 3, target + 7 };
    WKN_PACKET source = {0}, output = {0};
    PMDL first = &tail.Poison;
    PVOID address = target;
    unsigned length = 99, total = 99, done;

    firstBuffer(&source, &first, &address, &length, &total, 17);
    CHECK(!first && !address && !length && !total);
    CHECK(!legacyMaps && !safeMaps);

    source.Private.Head = &head.Poison;
    output.Private.Head = &destination.Poison;
    unmappable = &head.Poison;
    firstBuffer(&source, &first, &address, &length, &total, 17);
    CHECK(first == &head.Poison && length == 3 && total == 6);
#ifdef WK51_QUERY_SAFE
    CHECK(address == NULL && !legacyMaps);
    CHECK(safeMaps == 1 && lengthQueries == 2 && lastPriority == 17);
    CHECK(resolveNative(WK51_NATIVE_SAFE_QUERY, NULL, NULL) == (PVOID)NdisQueryBufferSafe);

    copyPackets(&output, 0, 5, &source, 3, &done, 21);
    CHECK(!done && safeMaps == 3 && !strcmp(target, "-----------"));
    unmappable = &tail.Poison;
    copyPackets(&output, 0, 5, &source, 1, &done, 23);
    CHECK(done == 2 && !strcmp(target, "-bc--------"));
    CHECK(safeMaps == 6 && lastPriority == 23);
    unmappable = NULL;
    copyPackets(&output, 0, 5, &source, 1, &done, 31);
    CHECK(done == 5 && !strcmp(target, "-bcdef-----"));
    CHECK(safeMaps == 9 && lastPriority == 31);
    copyPackets(&output, 0, 0, &source, 1, &done, 47);
    CHECK(!done && safeMaps == 9 && lastPriority == 31);

    memset(target, '-', sizeof(target) - 1);
    source.Private.Head = &empty.Poison;
    destination.Next = &secondDestination.Poison;
    copyPackets(&output, 4, 4, &source, 0, &done, 0);
    CHECK(done == 4 && !strcmp(target, "-----a-bcd-"));
#else
    (void)empty;
    (void)secondDestination;
    /* Native 98's NdisQueryBuffer maps nothing and cannot fail: the head's
     * address is returned, the other lengths are queried without it. */
    CHECK(address == a && legacyMaps == 1 && !safeMaps && lengthQueries == 1);
    CHECK(resolveNative(WK51_NATIVE_SAFE_QUERY, NULL, NULL) == NULL);
    copyPackets(&output, 0, 5, &source, 1, &done, 23);
    CHECK(done == 5 && !strcmp(target, "-bcdef-----") && !safeMaps);
#endif
    head.Length = UINT_MAX;
    firstBuffer(&source, &first, &address, &length, &total, 0);
#ifdef WK51_QUERY_SAFE
    CHECK(length == (first == &head.Poison ? UINT_MAX : 0) && total == 2);
    CHECK(!legacyMaps);
#else
    CHECK(length == UINT_MAX && total == 2);
#endif
}

static void WK51_API firstUnload(PDRIVER_OBJECT driver)
{
    (void)driver;
    CHECK(0);
}

static void WK51_API secondUnload(PDRIVER_OBJECT driver)
{
    (void)driver;
    CHECK(0);
}

static void checkUnloadRegistration(void)
{
    int first, second, missing;

    registerUnload(NULL, firstUnload);
    registerUnload(&first, firstUnload);
    registerUnload(&second, secondUnload);
    CHECK(allocations == 2);
    CHECK(WkN51TestUnloadHandler(&first) == firstUnload);
    CHECK(WkN51TestUnloadHandler(&second) == secondUnload);

    /* Native teardown may discard the wrapper. Its storage is not ours. */
    memset(&second, 0, sizeof(second));
    CHECK(WkN51TestUnloadHandler(&second) == secondUnload);

    failAllocation = 1;
    registerUnload(&missing, firstUnload);
    registerUnload(&first, secondUnload);
    failAllocation = 0;
    CHECK(WkN51TestUnloadHandler(&missing) == NULL);
    CHECK(WkN51TestUnloadHandler(&first) == secondUnload);
    CHECK(allocations == 2);
    registerUnload(&first, NULL);
    registerUnload(&second, NULL);
    CHECK(WkN51TestUnloadHandler(&first) == NULL);
    CHECK(WkN51TestUnloadHandler(&second) == NULL);
    CHECK(allocations == 0);
}

static unsigned powerEvents, lastAc;
static void WKW120_STDCALL notifyPower(unsigned ac)
{
    ++powerEvents;
    lastAc = ac;
}
static void checkPower(void)
{
    WK51_POWER_LISTENER listener = { NULL, notifyPower };
    resolveNative(WK51_POWER_ADD, &listener, NULL);
    CHECK(powerEvents == 1 && lastAc == 1);
    resolveNative(WK51_POWER_ADD, &listener, NULL);
    CHECK(powerEvents == 1);
    WkN51PowerSource(0);
    CHECK(powerEvents == 2 && !lastAc);
    WkN51PowerSource(0);
    CHECK(powerEvents == 2);
    resolveNative(WK51_POWER_REMOVE, &listener, NULL);
    WkN51PowerSource(1);
    CHECK(powerEvents == 2);
}
int main(void)
{
    unsigned i;
    CHECK(version() == 0x00050000);
    CHECK(fddiChangeLong != NULL && fddiCreate != NULL && fddiComplete != NULL);
    checkPublication();
    checkOldVxd();
    /* A stale publication pointer cannot safely accept a larger count. */
    if (failures) return 1;
    checkBindingPublication();
    checkUnloadRegistration();
    for (i = 0; i < 258; ++i) CHECK(partialId() == i % 255 + 1);
    checkPower();
    checkMapping();
    packetSizeCases();
    {
        WKN_PACKET first = {0}, second = {0};
        first.Private.Pool = &checks;
        second.Private.Pool = &failures;
        CHECK(packetPool(&first) == &checks);
        CHECK(packetPool(&second) == &failures);
        CHECK(!first.Private.Head && !second.Private.Head);
    }
    CHECK(dmaAlignment(NULL) == 1);
    CHECK(dmaAlignment(&checks) == 1);
#ifdef WK51_QUERY_SAFE
    printf("wkn51 library (safe mapper): %u checks, %u failures\n", checks, failures);
#else
    printf("wkn51 library (legacy mapper): %u checks, %u failures\n", checks, failures);
#endif
    return failures ? 1 : 0;
}
