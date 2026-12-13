/* Native HOSTCTL KMDF route command policy (design record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HOSTCTL_KMDF_ROUTE_H
#define WINWDM_HOSTCTL_KMDF_ROUTE_H
#include "../include/wkwdfroute.h"
#ifndef WKRT_H
#include <stdio.h>
#endif
#include <string.h>

#define HC_KMDF_ROUTE_SYNTAX "Usage: HOSTCTL kmdf route own|microsoft"
#define HC_KMDF_ROUTE_OWN "KMDF route unchanged. Install or repair the RDC pair in Setup's KMDF component."
#define HC_KMDF_ROUTE_MICROSOFT "KMDF route unchanged. Install Microsoft's framework files using Setup's KMDF component."
#define HC_KMDF_ROUTE_ERROR "KMDF route unchanged. Cannot set the pending route (error %ld)."
#define HC_KMDF_ROUTE_SET "KMDF route set to %s for the next Windows start."
/* Record 0086, section 5: Microsoft's framework on NT 3.1 to 4.0 needs the
 * host's WDM 6.00 option. */
#define HC_KMDF_ROUTE_LEVEL "KMDF route unchanged. Microsoft's framework on Windows NT 4.0 and earlier needs WDM 6.00: run HOSTCTL wdm120 600 first."

/* Replace a file name in a path buffer whose directory is already set. */
static int HcKmdfReplaceLeaf(char *path, size_t capacity, size_t offset, const char *leaf)
{
    if (offset >= capacity || strlen(leaf) >= capacity - offset) return 0;
    strcpy(path + offset, leaf);
    return 1;
}

typedef struct {
    void *Context;
    long (*Begin)(void *context);
    long (*Verify)(void *context, int route, int *invalid);
    long (*SetPending)(void *context, const char *route);
    /* Nonzero when the route cannot run at the configured WDM level; NULL
     * where every route can. */
    int (*LevelMissing)(void *context, int route);
} HC_KMDF_ROUTE_OPS;

static int HcKmdfRouteCommand(int argc, char **argv, const HC_KMDF_ROUTE_OPS *ops, char *line)
{
    int route, invalid = 0;
    long error;
    const char *token;

    route = argc == 4 ? WkWdfRouteParse(argv[3], (unsigned)strlen(argv[3]) + 1, 1, 0) :
        WK_WDF_INVALID;
    if (!route) {
        strcpy(line, HC_KMDF_ROUTE_SYNTAX);
        return 2;
    }
    token = route == WK_WDF_OWN ? "own" : "microsoft";
    error = ops->Begin(ops->Context);
    if (!error) error = ops->Verify(ops->Context, route, &invalid);
    if (invalid) {
        strcpy(line, route == WK_WDF_OWN ? HC_KMDF_ROUTE_OWN : HC_KMDF_ROUTE_MICROSOFT);
        return 1;
    }
    if (!error && ops->LevelMissing && ops->LevelMissing(ops->Context, route)) {
        strcpy(line, HC_KMDF_ROUTE_LEVEL);
        return 1;
    }
    if (!error) error = ops->SetPending(ops->Context, token);
    if (error) {
        sprintf(line, HC_KMDF_ROUTE_ERROR, error);
        return 1;
    }
    sprintf(line, HC_KMDF_ROUTE_SET, token);
    return 0;
}
#endif
