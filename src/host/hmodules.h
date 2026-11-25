/* The modules the driver host supplies beside the kernel, the HAL and the
 * class modules, each with a lookup of its own (kernel/wdmmodhook.h); none
 * yet (the NDIS host adds "ndis.sys", docs/roadmap.md, task 6.2). Read by the
 * linker (hload.c), which takes an image's imports from such a module through
 * WhResolveImport and never loads the system's module of the same name, and
 * by WhResolveImport (hexport.c), which asks the module's lookup alone. With
 * the table empty, WhHookedModule is a constant 0 and leaves no code.
 * Include after host.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HMODULES_H
#define WINWDM_HMODULES_H

#include "../kernel/wdmmodhook.h"

static const WK_MODULE_HOOK WhHostModules[] = {
    { NULL, NULL }
};

static __inline int WhSameModule(const char *a, const char *b)
{
    return !WhStrICmp(a, b);
}

/* The entry for module, or NULL when the host does not supply it. */
static __inline const WK_MODULE_HOOK *WhHookedModule(const char *module)
{
    return WK_MODULE_HOOKS(WhHostModules) ? WkModuleHookFind(WhHostModules, module, WhSameModule) : NULL;
}

#endif
