/* What the driver host says of a buffer of this project's STREAM.SYS that
 * the kernel's MmProbeAndLockPages raised for (hstrlock.asm; design record
 * 0033, section 3.10, question 348). Called from the routine's way out, with
 * the exception frame already off the chain, at the caller's IRQL; WhLog
 * takes no lock and may be called at any IRQL.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"

VOID NTAPI WhStreamLockFailed(PMDL mdl, NTSTATUS code)
{
    /* The kernel sets MDL_PAGES_LOCKED only once every page is locked, and
     * undoes what it had locked before it raises; the class sees the flag
     * clear and fails the request (STATUS_INVALID_USER_BUFFER). */
    WhLog("host: stream.sys: a buffer at %p of %u bytes did not lock (%x); returned not locked%s\n",
          MmGetMdlVirtualAddress(mdl), (ULONG)MmGetMdlByteCount(mdl), (ULONG)code,
          (mdl->MdlFlags & MDL_PAGES_LOCKED) ? ", but the MDL says locked" : "");
}
