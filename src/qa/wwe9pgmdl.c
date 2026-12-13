/* Windows 98 family guest probe: MmAllocatePagesForMdl and MmFreePagesFromMdl.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9PGMDL"
#include "wwxpe9.h"

extern PMDL (NTAPI *_imp__MmAllocatePagesForMdl)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
    PHYSICAL_ADDRESS, SIZE_T);
extern VOID (NTAPI *_imp__MmFreePagesFromMdl)(PMDL);

static void Exercise(ULONG lowBytes, ULONG highBytes, ULONG skipBytes,
    ULONG requested, BOOLEAN partial, BOOLEAN logOnly)
{
    PHYSICAL_ADDRESS low, high, skip;
    ULONG first = lowBytes >> PAGE_SHIFT, last = highBytes >> PAGE_SHIFT;
    ULONG step = skipBytes >> PAGE_SHIFT, bad = 0;
    ULONG count, i, frame, offset, bytes;
    BOOLEAN crossedSkip = FALSE;
    PMDL mdl;
    PPFN_NUMBER pfns;
    volatile UCHAR *mapping;

    low.QuadPart = lowBytes;
    high.QuadPart = highBytes;
    skip.QuadPart = skipBytes;
    LOG("request bytes", requested);
    mdl = _imp__MmAllocatePagesForMdl(low, high, skip, requested);
    LOG("allocated", mdl != NULL);
    if (!logOnly)
        CHECK(mdl != NULL);
    if (!mdl)
        return;

    bytes = MmGetMdlByteCount(mdl);
    count = bytes >> PAGE_SHIFT;
    LOG("returned bytes", bytes);
    LOG("MDL Size raw", (USHORT)mdl->Size);
    LOG("MDL descriptor bytes", sizeof(MDL) + count * sizeof(PFN_NUMBER));
    LOG("crossed 0x7fff", sizeof(MDL) + count * sizeof(PFN_NUMBER) > 0x7fff);
    pfns = MmGetMdlPfnArray(mdl);
    if (count) {
        LOG("first PFN", pfns[0]);
        LOG("last PFN", pfns[count - 1]);
    }
    for (i = 0; i < count; ++i) {
        frame = pfns[i];
        if (frame < first || frame >= (1UL << (32 - PAGE_SHIFT))) {
            ++bad;
        } else {
            offset = frame - first;
            if (step) {
                if (offset >= step)
                    crossedSkip = TRUE;
                offset %= step;
            }
            if (offset > last - first)
                ++bad;
        }
    }
    LOG("out-of-window PFNs", bad);
    LOG("crossed skip", crossedSkip);
    if (!logOnly) {
        CHECK(bytes > 0 && bytes <= requested && bytes % PAGE_SIZE == 0 &&
              MmGetMdlByteOffset(mdl) == 0);
        CHECK(partial ? bytes < requested : bytes == requested);
        CHECK(bad == 0 && (!step || crossedSkip));
    }

    if (bytes > 0 && bytes <= requested) {
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
        mapping = MmMapLockedPages(mdl, KernelMode);
        mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
        LOG("mapped", mapping != NULL);
        if (!logOnly)
            CHECK(mapping != NULL);
        if (mapping) {
            for (i = 0; i < bytes && mapping[i] == 0; ++i) {
            }
            LOG("initial zero bytes", i);
            if (!logOnly) {
                CHECK(i == bytes);
                mapping[0] = 0x5a;
                mapping[bytes - 1] = 0xa5;
            }
            MmUnmapLockedPages((PVOID)mapping, mdl);
        }
    }
    _imp__MmFreePagesFromMdl(mdl);
    for (i = 0; i < count && pfns[i] == (PFN_NUMBER)-1; ++i) {
    }
    LOG("invalidated PFNs", i);
    if (!logOnly)
        CHECK(i == count && !(mdl->MdlFlags & MDL_PAGES_LOCKED));
    ExFreePool(mdl);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG pass;
    (void)driver;
    (void)registry;
    BEGIN();
    for (pass = 1; pass <= 2; ++pass) {
        LOG("small pass", pass);
        Exercise(0x01000093, 0x0100f017, 0x01000000, 17 * PAGE_SIZE, FALSE, FALSE);
    }
    Exercise(0x00400093, 0x01300017, 0, 0x01400000, TRUE, FALSE);
    Exercise(0, 0x0fffffff, 0, 0x02400000, FALSE, TRUE);
    FINISH();
}

