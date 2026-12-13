/* WKW120.SYS's approximations under the option (design record 0042,
 * sections 4.3 and 4.4): the names recorded none on a system, supplied only
 * with the option, each with its limit stated where it is written
 * (kernel/wkw120opt.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120OPT_H
#define WK_W120OPT_H

/* The base approximations by name, ending { 0, 0 }. XP-extra forms may
 * be served by the library's other lookup tables. */
extern const WK_RTL_EXPORT WkW120ApproxForms[];

/* Called once by WkW120Initialize with the frozen option, at PASSIVE_LEVEL. */
NTSTATUS NTAPI W120_PoRequestShutdownEvent(PVOID *event);
VOID NTAPI W120_PoSetSystemState(ULONG flags);
typedef NTSTATUS (NTAPI *WK_XP_VERIFIER_QUERY)(PULONG flags);
VOID WkW120SetVerifierQuery(WK_XP_VERIFIER_QUERY query);
VOID WkW120OptInitialize(BOOLEAN family98, ULONG options);
NTSTATUS NTAPI WkW120AdvanceMdl(PMDL mdl, ULONG bytes);
PVOID WkW120OwnedMdlPage(PMDL mdl, ULONG index);

/* The pure parts, given their inputs, for the host test. */
BOOLEAN WkW600StackLimits(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high);
VOID WkW120OptStackPage(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high);
LONGLONG WkW120OptBias(void);

/* Step 9's NTKERN registry bridge lives with the common Zw imports. */
NTSTATUS NTAPI W120_RtlCheckRegistryKey(ULONG relative, PCWSTR path);
NTSTATUS NTAPI W120_RtlCreateRegistryKey(ULONG relative, PCWSTR path);
#endif
