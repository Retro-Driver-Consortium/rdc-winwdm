/* Host tests of the x86 NT WDM 6.00 batch A entry points.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hcov2a_host.h"
#include "../host/hcov2a.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static DEVICE_OBJECT pdo, fdo, unknown;
static WH_NODE node = { &pdo };
static unsigned references, allocations;
static BOOLEAN failAllocation;

WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device)
{
    if (device != &pdo && device != &fdo) return NULL;
    ++references;
    return &node;
}

VOID WhNodeRelease(WH_NODE *record)
{
    if (record) {
        assert(record == &node && references != 0);
        --references;
    }
}

PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    void *block;
    assert(pool == NonPagedPool);
    if (failAllocation) return NULL;
    block = malloc(bytes);
    if (block) ++allocations;
    return block;
}

VOID WhFree(PVOID block)
{
    assert(allocations != 0);
    --allocations;
    free(block);
}

static void testIoGetDeviceNumaNode(void)
{
    USHORT result = 0xffff;
    assert(WhCov2IoGetDeviceNumaNode(&fdo, &result) == STATUS_INVALID_PARAMETER);
    assert(WhCov2IoGetDeviceNumaNode(&unknown, &result) == STATUS_INVALID_PARAMETER);
    assert(WhCov2IoGetDeviceNumaNode(NULL, &result) == STATUS_INVALID_PARAMETER);
    assert(result == 0xffff);
    assert(WhCov2IoGetDeviceNumaNode(&pdo, NULL) == STATUS_INVALID_PARAMETER);
    assert(WhCov2IoGetDeviceNumaNode(&pdo, &result) == STATUS_SUCCESS);
    assert(result == 0 && references == 0);
}

static void testKeGetCurrentNodeNumber(void)
{
    assert(WhCov2KeGetCurrentNodeNumber() == 0);
}

static void testKeQueryNodeActiveAffinity(void)
{
    WK_600_GROUP_AFFINITY result;
    USHORT count;

    WhCov2Init(0x80000009u, 3);
    assert(WhCov2HasActiveMask());
    memset(&result, 0x5a, sizeof(result));
    WhCov2KeQueryNodeActiveAffinity(0, &result, &count);
    assert(result.Mask == 0x80000009u && result.Group == 0 && count == 3);
    for (size_t i = 0; i < 3; ++i) assert(result.Reserved[i] == 0);
    WhCov2KeQueryNodeActiveAffinity(1, &result, NULL);
    assert(result.Mask == 0 && result.Group == 0);
    WhCov2KeQueryNodeActiveAffinity(1, NULL, &count);
    assert(count == 0);
    WhCov2KeQueryNodeActiveAffinity(0, NULL, NULL);

    WhCov2Init(0, 1);
    assert(WhCov2HasActiveMask());
    WhCov2KeQueryNodeActiveAffinity(0, &result, &count);
    assert(result.Mask == 1 && count == 1);
    WhCov2Init(0, 3);
    assert(!WhCov2HasActiveMask());
}

static void testKeQueryNodeMaximumProcessorCount(void)
{
    WhCov2Init(0x80000009u, 3);
    assert(WhCov2KeQueryNodeMaximumProcessorCount(0) == 3);
    assert(WhCov2KeQueryNodeMaximumProcessorCount(1) == 0);
    assert(WhCov2KeQueryNodeMaximumProcessorCount(0xffff) == 0);
    WhCov2Init(0, 2);
    assert(WhCov2KeQueryNodeMaximumProcessorCount(0) == 2);
}

typedef struct {
    WH_COV2_PROCESSOR_CHANGE Calls[8];
    ULONG Count, Veto;
} CAPTURE;

static VOID NTAPI recordProcessor(PVOID context, WH_COV2_PROCESSOR_CHANGE *change, PNTSTATUS status)
{
    CAPTURE *capture = context;
    assert(capture->Count < sizeof(capture->Calls) / sizeof(capture->Calls[0]));
    assert(change->ProcNumber.Group == 0 && change->ProcNumber.Reserved == 0);
    assert(change->ProcNumber.Number == change->NtNumber);
    capture->Calls[capture->Count++] = *change;
    assert(*status == change->Status);
    if (change->State == WhCov2ProcessorAddStart && change->NtNumber == capture->Veto)
        *status = STATUS_UNSUCCESSFUL;
}

static void testKeRegisterProcessorChangeCallback(void)
{
    CAPTURE capture = { .Veto = UINT32_MAX };
    PVOID handle, quiet;

    WhCov2Init(0x80000009u, 3);
    quiet = WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, 0);
    assert(quiet && capture.Count == 0);
    handle = WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, WH_COV2_PROCESSOR_ADD_EXISTING);
    assert(handle && handle != quiet && capture.Count == 6);
    for (ULONG i = 0; i < 3; ++i) {
        const ULONG cpus[] = { 0, 3, 31 };
        assert(capture.Calls[i].State == WhCov2ProcessorAddStart);
        assert(capture.Calls[i + 3].State == WhCov2ProcessorAddComplete);
        assert(capture.Calls[i].NtNumber == cpus[i] && capture.Calls[i + 3].NtNumber == cpus[i]);
        assert(capture.Calls[i].Status == STATUS_SUCCESS && capture.Calls[i + 3].Status == STATUS_SUCCESS);
    }
    WhCov2KeDeregisterProcessorChangeCallback(handle);
    WhCov2KeDeregisterProcessorChangeCallback(quiet);

    capture.Count = 0;
    capture.Veto = 3;
    handle = WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, WH_COV2_PROCESSOR_ADD_EXISTING);
    assert(handle && capture.Count == 3);
    assert(capture.Calls[0].State == WhCov2ProcessorAddStart && capture.Calls[0].NtNumber == 0);
    assert(capture.Calls[1].State == WhCov2ProcessorAddStart && capture.Calls[1].NtNumber == 3);
    assert(capture.Calls[2].State == WhCov2ProcessorAddFailure && capture.Calls[2].NtNumber == 0);
    assert(capture.Calls[2].Status == STATUS_UNSUCCESSFUL);
    WhCov2KeDeregisterProcessorChangeCallback(handle);

    capture.Count = 0;
    failAllocation = TRUE;
    assert(!WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, WH_COV2_PROCESSOR_ADD_EXISTING));
    failAllocation = FALSE;
    quiet = WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, 2);
    assert(quiet && capture.Count == 0);
    WhCov2KeDeregisterProcessorChangeCallback(quiet);
    assert(!WhCov2KeRegisterProcessorChangeCallback(NULL, &capture, 0));
    WhCov2Init(0, 3);
    assert(!WhCov2KeRegisterProcessorChangeCallback(recordProcessor, &capture, WH_COV2_PROCESSOR_ADD_EXISTING));
    assert(capture.Count == 0 && allocations == 0);
}

static void testKeDeregisterProcessorChangeCallback(void)
{
    PVOID handle = WhCov2KeRegisterProcessorChangeCallback(recordProcessor, NULL, 0);
    assert(handle && allocations == 1);
    WhCov2KeDeregisterProcessorChangeCallback(handle);
    WhCov2KeDeregisterProcessorChangeCallback(NULL);
    assert(allocations == 0);
}

static LONG counterAtEnd = -1;
static ULONG *busyCells;
LONG WhInterlockedAdd(volatile LONG *value, LONG add)
{
    assert(value == (volatile LONG *)&busyCells[1]);
    if (add < 0) counterAtEnd = (LONG)busyCells[0];
    return *value += add;
}

static void testPoStartDeviceBusy(void)
{
    ULONG cells[] = { 21, 2, 23 };
    busyCells = cells;
    WhCov2PoStartDeviceBusy(cells);
    WhCov2PoStartDeviceBusy(NULL);
    assert(cells[0] == 21 && cells[1] == 3 && cells[2] == 23);
}

static void testPoEndDeviceBusy(void)
{
    ULONG cells[] = { 21, 2, 23 };
    busyCells = cells;
    WhCov2PoEndDeviceBusy(cells);
    WhCov2PoEndDeviceBusy(NULL);
    /* The counter is 0 before the last period is taken away. */
    assert(cells[0] == 0 && cells[1] == 1 && cells[2] == 23 && counterAtEnd == 0);
}

static void testPoSetDeviceBusyEx(void)
{
    ULONG cells[] = { 21, 22, 23 };
    WhCov2PoSetDeviceBusyEx(cells);
    WhCov2PoSetDeviceBusyEx(NULL);
    assert(cells[0] == 0 && cells[1] == 22 && cells[2] == 23);
}

static void testPoQueryWatchdogTime(void)
{
    ULONG seconds = 123;
    assert(!WhCov2PoQueryWatchdogTime(&pdo, &seconds));
    assert(seconds == 123);
}

static void testKeQueryDpcWatchdogInformation(void)
{
    WH_COV2_DPC_WATCHDOG information, expected;
    memset(&information, 0x5a, sizeof(information));
    expected = information;
    assert(WhCov2KeQueryDpcWatchdogInformation(&information) == STATUS_UNSUCCESSFUL);
    assert(memcmp(&information, &expected, sizeof(information)) == 0);
}

static void testMmIsDriverVerifyingByAddress(void)
{
    assert(WhCov2MmIsDriverVerifyingByAddress(&pdo) == FALSE);
    assert(WhCov2MmIsDriverVerifyingByAddress(NULL) == FALSE);
}

static void testRtlGetEnabledExtendedFeatures(void)
{
    assert(WhCov2RtlGetEnabledExtendedFeatures(UINT64_MAX) == 0);
    assert(WhCov2RtlGetEnabledExtendedFeatures(0) == 0);
}

static void testRtlNumberOfSetBitsUlongPtr(void)
{
    assert(WhCov2RtlNumberOfSetBitsUlongPtr(0) == 0);
    assert(WhCov2RtlNumberOfSetBitsUlongPtr(0x80000009u) == 3);
    assert(WhCov2RtlNumberOfSetBitsUlongPtr(UINT32_MAX) == 32);
}

static void testPsWrapApcWow64Thread(void)
{
    PVOID context = &pdo, routine = &fdo;
    assert(WhCov2PsWrapApcWow64Thread(&context, &routine) == STATUS_SUCCESS);
    assert(context == &pdo && routine == &fdo);
}

int main(void)
{
    testIoGetDeviceNumaNode();
    testKeGetCurrentNodeNumber();
    testKeQueryNodeActiveAffinity();
    testKeQueryNodeMaximumProcessorCount();
    testKeRegisterProcessorChangeCallback();
    testKeDeregisterProcessorChangeCallback();
    testPoStartDeviceBusy();
    testPoEndDeviceBusy();
    testPoSetDeviceBusyEx();
    testPoQueryWatchdogTime();
    testKeQueryDpcWatchdogInformation();
    testMmIsDriverVerifyingByAddress();
    testRtlGetEnabledExtendedFeatures();
    testRtlNumberOfSetBitsUlongPtr();
    testPsWrapApcWow64Thread();
    puts("Legacy NT WDM 6.00 batch A: 15 API tests passed");
    return 0;
}
