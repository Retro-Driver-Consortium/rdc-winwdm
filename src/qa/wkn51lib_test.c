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
VOID WK51_API WkN51PowerSource(unsigned);
void WK51_API WkW120SetRegistered(const WKW120_REGISTERED *, unsigned long);
ULONG WK51_API version(VOID);
UCHAR WK51_API partialId(VOID);
ULONG WK51_API dmaAlignment(PVOID);
unsigned WK51_API packetSize(unsigned);
PVOID WK51_API routineAddress(PUNICODE_STRING);
VOID WK51_API firstBuffer(WKN_PACKET *, PMDL *, PVOID *, unsigned *, unsigned *, unsigned);
VOID WK51_API copyPackets(WKN_PACKET *, unsigned, unsigned, WKN_PACKET *, unsigned, unsigned *, unsigned);

static unsigned checks, failures, initialized, legacyMaps, safeMaps, lastPriority;
static PMDL unmappable;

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
{ (void)tag; *address = malloc(size); return *address ? WK51_OK : WK51_RESOURCES; }
VOID NdisFreeMemory(PVOID address, unsigned size, unsigned flags)
{ (void)size; (void)flags; free(address); }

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
    CHECK(address == NULL && safeMaps == 1 && legacyMaps == 2 && lastPriority == 17);
#else
    CHECK(address == a && legacyMaps == 2 && !safeMaps);
#endif

    unmappable = &tail.Poison;
    copyPackets(&output, 0, 5, &source, 1, &done, 23);
#ifdef WK51_QUERY_SAFE
    CHECK(done == 2 && !strcmp(target, "-bc--------"));
    CHECK(safeMaps == 5 && legacyMaps == 3 && lastPriority == 23);
    unmappable = NULL;
    copyPackets(&output, 0, 5, &source, 1, &done, 31);
    CHECK(safeMaps == 9 && legacyMaps == 3 && lastPriority == 31);
#else
    CHECK(legacyMaps == 6 && !safeMaps);
#endif
    CHECK(done == 5 && !strcmp(target, "-bcdef-----"));

    memset(target, '-', sizeof(target) - 1);
    copyPackets(&output, 4, UINT_MAX, &source, 0, &done, 0);
    CHECK(done == 1 && !strcmp(target, "-----a-----"));
    memset(target, '-', sizeof(target) - 1);
    copyPackets(&output, 5, 2, &source, 0, &done, 0);
    CHECK(!done && !strcmp(target, "-----------"));
    copyPackets(&output, 6, 2, &source, 0, &done, 0);
    CHECK(!done && !strcmp(target, "-----------"));
    copyPackets(&output, 0, 2, &source, 6, &done, 0);
    CHECK(!done && !strcmp(target, "-----------"));
    copyPackets(&output, UINT_MAX, 2, &source, 0, &done, 0);
    CHECK(!done && !strcmp(target, "-----------"));
    copyPackets(&output, 0, UINT_MAX, &source, UINT_MAX, &done, 0);
    CHECK(!done && !strcmp(target, "-----------"));

    source.Private.Head = &empty.Poison;
    copyPackets(&output, 1, UINT_MAX, &source, 3, &done, 0);
    CHECK(done == 3 && !strcmp(target, "--def------"));

    memset(target, '-', sizeof(target) - 1);
    destination.Next = &secondDestination.Poison;
    copyPackets(&output, 4, 4, &source, 0, &done, 0);
    CHECK(done == 4 && !strcmp(target, "-----a-bcd-"));
    head.Length = UINT_MAX;
    firstBuffer(&source, &first, &address, &length, &total, 0);
    CHECK(first == &empty.Poison && address == a && length == 0 && total == UINT_MAX);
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
    checkPublication();
    for (i = 0; i < 258; ++i) CHECK(partialId() == i % 255 + 1);
    checkPower();
    checkMapping();
    packetSizeCases();
    CHECK(dmaAlignment(NULL) == 1);
    CHECK(dmaAlignment(&checks) == 1);
#ifdef WK51_QUERY_SAFE
    printf("wkn51 library (safe mapper): %u checks, %u failures\n", checks, failures);
#else
    printf("wkn51 library (legacy mapper): %u checks, %u failures\n", checks, failures);
#endif
    return failures ? 1 : 0;
}
