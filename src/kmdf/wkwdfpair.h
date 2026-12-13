/* The amd64 owner's first-load transaction (design record 0101, section 9).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFPAIR_H
#define WINWDM_WKWDFPAIR_H

/* IoCreateDriver calls the loader entry synchronously under imageLock. */
static PUCHAR verifiedLibrary;
static ULONG verifiedLibraryBytes;

static NTSTATUS mapPair(VOID)
{
    PUCHAR file;
    ULONG bytes;
    NTSTATUS status = readImage(&loader, &file, &bytes);
    if (!NT_SUCCESS(status)) return status;

    /* Map only the buffers that passed verification. Reopening either file
     * after this point would let a late read failure leave a partial pair. */
    status = readImage(&library, &verifiedLibrary, &verifiedLibraryBytes);
    if (NT_SUCCESS(status)) {
        status = mapImage(&loader, enterLoader, file, bytes);
        if (!NT_SUCCESS(status)) {
            releaseCarrier(&library);
            releaseCarrier(&loader);
        }
        ExFreePool(verifiedLibrary);
        verifiedLibrary = NULL;
        verifiedLibraryBytes = 0;
    }
    ExFreePool(file);
    return status;
}

#endif
