/* Modules beside the system's kernel and HAL that WINWDM supplies to the
 * images it loads, each with a lookup of its own: one table in the VMM
 * backend's loader (vxd_loader.c) and one in the NT host's import resolution
 * and linker (host/hmodules.h, read by hexport.c and hload.c), both empty
 * until a part of the work fills them (the NDIS host adds "ndis.sys",
 * docs/roadmap.md, task 6.2). A module in a table is resolved
 * by its lookup alone: a name its lookup does not give is missing, and never
 * taken from a module of the system's of the same name. Each lookup asks its
 * table only where WK_MODULE_HOOKS says it holds a module, so that an empty
 * table leaves the image as it was without one. Touches nothing of the system,
 * so the build host's test reads it (qa/hpure_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMMODHOOK_H
#define WINWDM_WDMMODHOOK_H

typedef void *(*WK_MODULE_LOOKUP)(const char *name);

/* One module: its name as an image imports it, and its lookup. A table ends
 * with an entry whose Module is 0. */
typedef struct {
    const char *Module;
    WK_MODULE_LOOKUP Lookup;
} WK_MODULE_HOOK;

/* The number of modules in table, an array, known when compiled: with none,
 * a lookup guarded by it leaves no code in the image. */
#define WK_MODULE_HOOKS(table) (sizeof(table) / sizeof((table)[0]) - 1)

/* The entry of table for module, or 0; equal is the caller's comparison of
 * module names, nonzero when they are the same name. */
static __inline const WK_MODULE_HOOK *WkModuleHookFind(const WK_MODULE_HOOK *table, const char *module,
    int (*equal)(const char *a, const char *b))
{
    for (; table->Module; ++table) if (equal(table->Module, module)) return table;
    return 0;
}

#endif
