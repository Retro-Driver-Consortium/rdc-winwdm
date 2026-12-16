/* Built-in module hooks shared by the hosted image linker and resolver.
 * The empty table lets both paths skip the hook lookup.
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
