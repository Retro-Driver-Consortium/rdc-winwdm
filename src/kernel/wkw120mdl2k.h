/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_MDL2K_H
#define WK_W120_MDL2K_H

typedef PVOID (NTAPI *WK_W120_SYSTEM_LOOKUP)(PUNICODE_STRING);

VOID WkW120Mdl2kInitialize(WK_W120_SYSTEM_LOOKUP lookup, ULONG cr4, ULONG features);
PVOID NTAPI WkW120Mdl2kMapCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugcheck, MM_PAGE_PRIORITY priority);
PVOID NTAPI WkW120Mdl2kMap(PMDL mdl, KPROCESSOR_MODE mode);
NTSTATUS NTAPI WkW120Mdl2kProtect(PMDL mdl, ULONG protect);
BOOLEAN WkW120Mdl2kActive(void);

#endif
