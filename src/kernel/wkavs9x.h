/* VXDLDR resolver between WKW120.VXD and the native WDM devnode probe.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AVS9X_H
#define WK_AVS9X_H

#include "wkcc.h"

#define WK_AVS_9X_MODULE "wkavs9x.sys"
#define WK_AVS_9X_LEASES 96
#define WK_AVS_9X_ABI 1

typedef struct {
    /* 1 bound, 0 absent, -1 indeterminate. Leases start at zero and belong
     * to the adopted service through its own unload. */
    int (WK_CDECL *Resolve)(const char *module, const char *name, unsigned long *leases, void **out);
    void (WK_CDECL *Release)(unsigned long *leases);
    void *(WK_CDECL *PrivateKs)(const char *name);
    void (WK_CDECL *Log)(const char *line);
} WK_AVS_9X_API;

#endif
