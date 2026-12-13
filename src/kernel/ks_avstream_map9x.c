/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_MAP9X_TEST)
#include <ntddk.h>
#include "wdxp9xpages.h"
#include "wdxp9x.h"

const WK_XP_9X_PAGES *WkW120ReservedPageServices(void);
BOOLEAN WkW120QueryPageEntry(ULONG page, PULONG entry);

typedef struct AVS_9X_ALIAS {
    struct AVS_9X_ALIAS *Next;
    PMDL Mdl;
    ULONG Linear, Count;
    BOOLEAN Locked;
} AVS_9X_ALIAS;

static AVS_9X_ALIAS *pendingAliases;
static KSPIN_LOCK pendingLock; /* A released x86 spin lock is zero. */

static BOOLEAN releaseAlias(AVS_9X_ALIAS *alias)
{
    const WK_XP_9X_PAGES *pages = WkW120ReservedPageServices();
    if (!pages) return FALSE;
    if (alias->Locked) {
        if (!pages->Unlock(alias->Linear / PAGE_SIZE, alias->Count, 0)) return FALSE;
        alias->Locked = FALSE;
    }
    return (BOOLEAN)(pages->Free(alias->Linear, 0) != 0);
}

static VOID releaseMdl(PMDL mdl)
{
    if (mdl->MdlFlags & MDL_PAGES_LOCKED) MmUnlockPages(mdl);
    IoFreeMdl(mdl);
}

static VOID deferAlias(AVS_9X_ALIAS *alias)
{
    KIRQL old;
    KeAcquireSpinLock(&pendingLock, &old);
    alias->Next = pendingAliases;
    pendingAliases = alias;
    KeReleaseSpinLock(&pendingLock, old);
}

static VOID retryAliases(VOID)
{
    AVS_9X_ALIAS *alias, *next;
    KIRQL old;
    KeAcquireSpinLock(&pendingLock, &old);
    alias = pendingAliases;
    pendingAliases = NULL;
    KeReleaseSpinLock(&pendingLock, old);
    for (; alias; alias = next) {
        next = alias->Next;
        if (!releaseAlias(alias)) {
            deferAlias(alias);
        } else {
            releaseMdl(alias->Mdl);
            ExFreePool(alias);
        }
    }
}

/* The probe owns the MDL and runs in the originating address space.
 * Windows 2000 DDK ntddk.h, MmGetMdlPfnArray: its frame array is stable
 * while the MDL remains locked. The Windows 95 DDK KERNEL.DOC VMM page
 * services give us a fallible system alias for those same frames. */
PVOID WkAvsMap9xPages(PMDL mdl)
{
    const WK_XP_9X_PAGES *pages = WkW120ReservedPageServices();
    const PFN_NUMBER *frames;
    AVS_9X_ALIAS *alias;
    ULONG_PTR start;
    ULONG count, linear, target, source, i, entry;
    retryAliases();
    if (!mdl || !pages) return NULL;
    start = (ULONG_PTR)mdl->StartVa;
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED) ||
        (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) ||
        !mdl->ByteCount || mdl->ByteOffset >= PAGE_SIZE || (start & (PAGE_SIZE - 1)) ||
        start >= WK_9X_USER_PROBE || mdl->ByteOffset >= WK_9X_USER_PROBE - start ||
        mdl->ByteCount > WK_9X_USER_PROBE - start - mdl->ByteOffset)
        return NULL;
    frames = MmGetMdlPfnArray(mdl);
    count = (mdl->ByteCount - 1 + mdl->ByteOffset) / PAGE_SIZE + 1;
    source = (ULONG)(start / PAGE_SIZE);
    for (i = 0; i < count; ++i) {
        /* Do not create a differently cached alias for the same frame. */
        if (!WkW120QueryPageEntry(source + i, &entry) || (entry & 0x9dUL) != 5 ||
            (entry >> 12) != frames[i]) return NULL;
    }
    alias = ExAllocatePool(NonPagedPool, sizeof(*alias));
    if (!alias) return NULL;
    linear = pages->Reserve(0x80080000UL, count, 8);
    if (!linear || linear == 0xffffffffUL) {
        ExFreePool(alias);
        return NULL;
    }
    alias->Mdl = mdl;
    alias->Linear = linear;
    alias->Count = count;
    alias->Locked = FALSE;
    /* This mapper owns MappedSystemVa privately; it does not set the
     * native MDL mapping flag or hand this field to NTKERN. */
    mdl->MappedSystemVa = alias;
    if (linear < 0xc0000000UL || (linear & (PAGE_SIZE - 1)) ||
        count > (0xffffffffUL - linear) / PAGE_SIZE + 1) goto release;
    target = linear / PAGE_SIZE;
    for (i = 0; i < count; ++i)
        if (!pages->CommitPhys(target + i, 1, frames[i], 0x20000UL)) goto release;
    if (!pages->Lock(target, count, 0)) goto release;
    alias->Locked = TRUE;
    for (i = 0; i < count; ++i) {
        if (!WkW120QueryPageEntry(target + i, &entry) || (entry & 0x9fUL) != 3 ||
            (entry >> 12) != frames[i]) goto release;
    }
    return (PVOID)(ULONG_PTR)linear;

release:
    if (releaseAlias(alias)) {
        mdl->MappedSystemVa = NULL;
        ExFreePool(alias);
    }
    return NULL;
}

/* Takes the MDL even if rollback or unmap needs a later retry. */
VOID WkAvsUnmap9xPages(PMDL mdl)
{
    AVS_9X_ALIAS *alias;
    if (!mdl) return;
    alias = mdl->MappedSystemVa;
    mdl->MappedSystemVa = NULL;
    if (alias) {
        if (!releaseAlias(alias)) {
            deferAlias(alias);
            return;
        }
        ExFreePool(alias);
    }
    releaseMdl(mdl);
}
#endif
