/* The modules the driver host supplies beside the kernel, the HAL and the
 * class modules, each with a lookup of its own (kernel/wdmmodhook.h):
 * "ndis.sys", answered by WKNDIS.SYS, the NDIS 5 miniport host (design
 * record 0030, section 3.2; WhNdisLookup, hload.c). Read by the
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

#include "../ndis/wkn6lookup.h"

/* Without an importing image, the NDIS 5 host is the default provider. */
PVOID WhNdisLookup(const char *name);

static const WK_MODULE_HOOK WhHostModules[] = {
    { "ndis.sys", (WK_MODULE_LOOKUP)WhNdisLookup },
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
