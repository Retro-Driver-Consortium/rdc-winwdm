/* ExUuidCreate on Windows 95 (record 0090, after record 0094's form): the
 * portable core (wdmrtl.c) over the backend's system time, the clock
 * sequence kept across starts under HKEY_LOCAL_MACHINE\Software\WINWDM as
 * the REG_DWORD UuidSequenceNumber, as the NT host keeps it, and 8254 and
 * time-stamp jitter as the start's entropy (an identifier seed, no claim of
 * cryptographic entropy). The registry is the VMM's, written at
 * PASSIVE_LEVEL only. Like the device lock in vxd_hio.c, a synchronization
 * event serves as a binary semaphore for hosted and outside callers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmrtl.h"

ULONG WK_CDECL WkPlatReadTscLow(VOID);

static KEVENT uuidAvailable;

VOID WkVxd95UuidInitialize(VOID)
{
    WvKeInitializeEvent(&uuidAvailable, SynchronizationEvent, TRUE);
}

static ULONG uuidRandom(ULONG seed)
{
    unsigned i;
    BOOLEAN tsc = WkVxd95HasTsc();
    for (i = 0; i < 8; ++i) {
        WkPlatPortWrite(0x43, 1, 0); /* latch the 8254 channel 0 count */
        seed ^= WkPlatPortRead(0x40, 1);
        seed ^= WkPlatPortRead(0x40, 1) << 8;
        if (tsc) seed ^= WkPlatReadTscLow();
        seed ^= seed >> 16;
        seed *= 0x85ebca6bUL;
        seed ^= seed >> 13;
        seed *= 0xc2b2ae35UL;
        seed ^= seed >> 16;
    }
    return seed;
}

static int uuidSequence(unsigned long *sequence, int write)
{
    WK_HKEY key;
    ULONG type = 0, value = 0, bytes = sizeof(value);
    LONG status = write ? WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "Software\\WINWDM", &key)
                        : WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "Software\\WINWDM", &key);
    if (status != WK_ERROR_SUCCESS) return 0;
    if (write) {
        value = (ULONG)*sequence;
        status = WkPlatRegSetValue(key, "UuidSequenceNumber", 4 /* REG_DWORD */, &value, bytes);
        if (status == WK_ERROR_SUCCESS) status = WkPlatRegFlushKey(key);
    } else {
        status = WkPlatRegQueryValue(key, "UuidSequenceNumber", &type, &value, &bytes);
        /* Win9x stores four little-endian bytes; accept either encoding. */
        if (status == WK_ERROR_SUCCESS && ((type != 4 && type != 3) || bytes != sizeof(value)))
            status = WK_ERROR_FILE_NOT_FOUND;
        if (status == WK_ERROR_SUCCESS) *sequence = value;
    }
    WkPlatRegCloseKey(key);
    return status == WK_ERROR_SUCCESS;
}

static int uuidRead(unsigned long *sequence) { return uuidSequence(sequence, 0); }
static int uuidWrite(unsigned long sequence) { return uuidSequence(&sequence, 1); }

static void uuidClock(unsigned long *low, unsigned long *high)
{
    LARGE_INTEGER system;
    WvKeQuerySystemTime(&system);
    *low = system.LowPart;
    *high = (unsigned long)system.HighPart;
}

static void uuidSample(WK_UUID_ENTROPY *entropy)
{
    ULONG i, flags = WkPlatDisable();
    for (i = 0; i < 3; ++i) {
        entropy->Low[i] = uuidRandom(i * 0x9e3779b9UL);
        entropy->High[i] = WkPlatMilliseconds();
    }
    WkPlatRestore(flags);
}

NTSTATUS NTAPI WkVxd95UuidCreate(PVOID uuid)
{
    static WK_UUID_STATE state;
    NTSTATUS status;
    if (WkIrql != PASSIVE_LEVEL) return (NTSTATUS)0xc000022dL; /* STATUS_RETRY */
    status = WvKeWaitForSingleObject(&uuidAvailable, Executive, KernelMode, FALSE, NULL);
    if (status != STATUS_SUCCESS) return status;
    status = (NTSTATUS)WkUuidCreate(&state, uuid, uuidClock, uuidRead, uuidWrite, uuidSample);
    WvKeSetEvent(&uuidAvailable, 0, FALSE);
    return status;
}
