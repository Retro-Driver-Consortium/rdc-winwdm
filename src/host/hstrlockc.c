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
    /* For a freshly allocated MDL, a failed probe releases what it had
     * locked before the exception reaches the frame; the class sees
     * MDL_PAGES_LOCKED clear and fails the request with
     * STATUS_INVALID_USER_BUFFER, then frees the MDL without unlocking it. */
    WhLog("host: stream.sys: a buffer at %p of %u bytes did not lock (%x); returned not locked%s\n",
          MmGetMdlVirtualAddress(mdl), (ULONG)MmGetMdlByteCount(mdl), (ULONG)code,
          (mdl->MdlFlags & MDL_PAGES_LOCKED) ? ", but the MDL says locked" : "");
}
