/* The WDM 6.00 name table behind WKN6.SYS's kernel lookup on Windows 2000, XP and Server 2003 x86 (design records 0089, section 3, and 0122).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Built with -DWKN6_XP_TABLE: on XP wkn6load.c asks WkXp2Lookup for every kernel and HAL name, and the lookup
 * asks the system itself, behind the stubs' guard, before the table; the table is the portable WDM 6.00 supply
 * of kernel/wdm600.c over w120/wk600nt.c, the same one the WDM 6.00 loader stubs use (the kernel names that
 * arrived after XP, which a Windows 7 vendor image imports). The Windows 2000 build (-DWKN6_NDIS50 as well)
 * asks the table's overrides first, then the module's mapped exports, then the same lookup for the
 * names 2000 lacks and for the services and runtime names (kernel/wdmsvc.c, kernel/wdmrtl.c tables).
 */
#ifndef WINWDM_WKN6XP2_H
#define WINWDM_WKN6XP2_H

PVOID WkXp2Lookup(const char *name);

/* The table's work-item family (allocate, free, queue, with the table's own queue Ex and initialize
 * forms) is the one family a vendor image sees, ahead of any kernel export: Wk600LookupWorkItemOverride
 * answers it where the kernel has no IoSizeofWorkItem. On 2000 this also wraps WMI registration
 * for XP-style WPP callback blocks (record 0099). Returns NULL when no override is available. */
PVOID WkN6TableOverride(const char *name);
/* The image lifetime (kernel/wdm600.h, Wk600SetImageHolds): Attach before the vendor image is bound,
 * Retire at unload (FALSE while an item is queued or running in the image, which then stays), Detach
 * once the image is gone. */
VOID WkN6TableAttach(PDRIVER_OBJECT object);
BOOLEAN WkN6TableRetire(BOOLEAN failedEntry);
VOID WkN6TableDetach(VOID);
/* Retire answers FALSE while an item is queued or running, and, for a failed DriverEntry, once any item has been
 * queued (the system unmaps a driver whose entry failed whatever references it holds, with a worker possibly
 * still on its way out of the stub): the unload then keeps the images, as for a native
 * withdrawal pending, until the system restarts (no cleanup is left to a worker: it would race the unload that
 * armed it). The backend is set up once, at PASSIVE_LEVEL during the bind, by WkN6TableReady, before the
 * loader hands out the table's lookup routine as the vendor's. */
BOOLEAN WkN6TableReady(VOID);

/* The vendor image's own MmGetSystemRoutineAddress: it answers as the static binding does, from the table,
 * so a name looked up at run time (the work-item family included) is the family the image was bound to. */
PVOID NTAPI WkN6TableGetRoutine(PUNICODE_STRING name);
/* The running kernel's and HAL's mapped export tables (wkn6load.c). On XP the table reads a name there that the
 * guard does not let it ask MmGetSystemRoutineAddress. */
PVOID WkN6NativeKernelName(const char *name);
#ifdef WKN6_NDIS50
/* Windows 2000: the loader asks the table's overrides first, then the requested module's mapped export table,
 * then the rest of the table, and the table itself asks the kernel's and the HAL's mapped export tables
 * (wkn6load.c) instead of MmGetSystemRoutineAddress, whose bad name search (wkw120ask.h) the stubs already avoid. */
#endif
#define WKN6_KERNEL_LOOKUP(module, name) WkXp2Lookup(name)

#endif
