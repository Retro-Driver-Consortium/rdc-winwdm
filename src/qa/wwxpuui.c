/* UUID status, bounds and same-boot uniqueness. The judge compares the
 * first UUID across restart and rollback experiments.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__ExUuidCreate)(GUID *);

static GUID seen[16];

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    struct { ULONG low; GUID uuid; ULONG high; } guarded;
    LARGE_INTEGER delay;
    ULONG i, j, ready = 0, failures = 0;
    (void)driver;
    (void)registry;
    delay.QuadPart = -100000;
    guarded.low = 0x4b455931;
    guarded.high = 0x4b455932;

    for (i = 0; i < 64 && ready < sizeof(seen) / sizeof(seen[0]); ++i) {
        NTSTATUS status = _imp__ExUuidCreate(&guarded.uuid);
        if (guarded.low != 0x4b455931 || guarded.high != 0x4b455932) ++failures;
        if (status == (NTSTATUS)0xc000022dL) { /* STATUS_RETRY */
            KeDelayExecutionThread(KernelMode, FALSE, &delay);
            continue;
        }
        if (status != STATUS_SUCCESS && status != (NTSTATUS)0x40020056L) {
            ++failures;
            break;
        }
        if ((guarded.uuid.Data3 & 0xf000) != 0x1000 ||
            (guarded.uuid.Data4[0] & 0xc0) != 0x80) ++failures;
        for (j = 0; j < ready; ++j) {
            const UCHAR *prior = (const UCHAR *)&seen[j], *now = (const UCHAR *)&guarded.uuid;
            ULONG byte = 0;
            while (byte < sizeof(GUID) && prior[byte] == now[byte]) ++byte;
            if (byte == sizeof(GUID)) ++failures;
        }
        seen[ready++] = guarded.uuid;
    }
    if (ready != sizeof(seen) / sizeof(seen[0])) ++failures;
    DbgPrint("WWXPUUI: failures=%lu first=%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x\r\n",
        failures, seen[0].Data1, seen[0].Data2, seen[0].Data3,
        seen[0].Data4[0], seen[0].Data4[1], seen[0].Data4[2], seen[0].Data4[3],
        seen[0].Data4[4], seen[0].Data4[5], seen[0].Data4[6], seen[0].Data4[7]);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
