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
/* Record 0101, amendment for NT 3.1 to 3.51, "Processors" (question 1690). */
#define HC_KMDF_ROUTE_PROCESSORS "KMDF route unchanged. WDMHOST refused the RDC framework on this computer's processors at this start; its log names the check."
/* Same amendment, "HOSTCTL": no snapshot of this boot and nothing to repair. */
#define HC_KMDF_ROUTE_RESTART "Restart Windows with WDMHOST registered, then retry."
/* The repair to Microsoft's route needs neither its pair nor WDM 6.00. */
#define HC_KMDF_ROUTE_CLEARED "KMDF route set to microsoft for the next Windows start. The RDC framework is no longer selected: KMDF clients bind no framework until one is installed."

/* The host's capability refusal for the processor condition (record 0101,
 * amendment for NT 3.1 to 3.51, "Capture and the host's decision"). */
#define HC_KMDF_STATE_PROCESSORS "refused processors"

/* GetVersion's low word: NT 3.1, 3.50 and 3.51, as on NT 4.0, run the
 * hosted route of WDMHOST. */
static int HcKmdfRouteNt3(unsigned long version)
{
    unsigned low = (unsigned)(version & 0xffff);
    return !(version & 0x80000000UL) && (low == 0x0A03 || low == 0x3203 || low == 0x3303);
}

/* The systems whose route WDMHOST publishes: NT 3.1 to 4.0. */
static int HcKmdfRouteHosted(unsigned long version)
{
    return HcKmdfRouteNt3(version) || (!(version & 0x80000000UL) && (version & 0xffff) == 4);
}

/* NT 3.1 to 4.0, 2000 to Server 2003, and Vista. */
static int HcKmdfRouteSupported(unsigned long version)
{
    return HcKmdfRouteHosted(version) ||
        (!(version & 0x80000000UL) && ((version & 0xff) == 5 || (version & 0xffff) == 6));
}

/* The host alone reads the processors and decides (its mask unread, or its
 * per-processor flush threads not verified on NT 3.1 and 3.50 with more
 * than one processor): any NT 3.x refuses the own route where the host
 * published the processor refusal for this boot. HOSTCTL counts no
 * processors of its own (question 1690). state is the host's State or
 * NULL. */
static int HcKmdfProcessorLimit(unsigned long version, const char *state)
{
    if (!HcKmdfRouteNt3(version)) return 0;
    return state && WkWdfRouteEqual(state, (unsigned)strlen(state) + 1, 1, HC_KMDF_STATE_PROCESSORS);
}

/* Without this boot's snapshot the publisher refused the boot (record 0101,
 * amendment for NT 3.1 to 3.51, "HOSTCTL"). A write then needs a time when
 * no capture can run beside it: the host published a State this boot other
 * than own (online), or it published none and the write is made under the
 * Service Control Manager's lock with WDMHOST stopped (offline). state is
 * NULL when the host published none. */
enum { HC_KMDF_WRITE_REFUSED, HC_KMDF_WRITE_ONLINE, HC_KMDF_WRITE_OFFLINE };

static int HcKmdfNoSnapshotWrite(const char *state)
{
    if (!state) return HC_KMDF_WRITE_OFFLINE;
    return WkWdfRouteEqual(state, (unsigned)strlen(state) + 1, 1, "own") ?
        HC_KMDF_WRITE_REFUSED : HC_KMDF_WRITE_ONLINE;
}

/* A repair needs a broken selection, read under the writer mutex: a
 * malformed PendingRoute, or an effective selection of own whose build
 * registration is missing. The effective selection is the one the boot
 * publisher captures: a valid PendingRoute where there is one, Route
 * otherwise (record 0101, amendment for NT 3.1 to 3.51, "HOSTCTL"), so a
 * stale Route of own under a valid PendingRoute of microsoft is healthy. */
enum { HC_KMDF_PENDING_NONE, HC_KMDF_PENDING_OWN, HC_KMDF_PENDING_MICROSOFT,
       HC_KMDF_PENDING_MALFORMED };

static int HcKmdfEffectiveOwn(int pending, int routeOwn)
{
    if (pending == HC_KMDF_PENDING_OWN) return 1;
    return pending == HC_KMDF_PENDING_NONE && routeOwn;
}

static int HcKmdfSelectionBroken(int pending, int routeOwn, int ownMissing)
{
    if (pending == HC_KMDF_PENDING_MALFORMED) return 1;
    return HcKmdfEffectiveOwn(pending, routeOwn) && ownMissing;
}

/* Offline: under the lock, WDMHOST exactly SERVICE_STOPPED (1) or not
 * registered at all (no start, and so no capture, can begin). */
static int HcKmdfOfflineAllowed(int locked, int registered, unsigned long serviceState)
{
    return locked && (!registered || serviceState == 1);
}

/* What the command does: a normal switch, a repair, or nothing. */
enum { HC_KMDF_ROUTE_REFUSE, HC_KMDF_ROUTE_NORMAL, HC_KMDF_ROUTE_REPAIR };

/* The repair decision from what the writer mutex's reads found: pending
 * is HC_KMDF_PENDING_*, or -1 when PendingRoute could not be read; routeOwn
 * whether Route reads own; ownMissing, asked only for an effective own
 * selection, whether its build registration fails as missing. */
static int HcKmdfRepairMode(int pending, int routeOwn, int (*ownMissing)(void *context),
                            void *context)
{
    if (pending < 0) return HC_KMDF_ROUTE_REFUSE;
    return HcKmdfSelectionBroken(pending, routeOwn,
                                 HcKmdfEffectiveOwn(pending, routeOwn) && ownMissing(context))
        ? HC_KMDF_ROUTE_REPAIR : HC_KMDF_ROUTE_NORMAL;
}

/* How a write without this boot's snapshot is made (same amendment,
 * "HOSTCTL"): a healthy selection only offline, under the service lock
 * with the host stopped or not registered, keeping every normal check; a
 * repair online once State says the host's publication is over, offline
 * without State, and not at all with State own. write is
 * HcKmdfNoSnapshotWrite's answer. */
static int HcKmdfNoSnapshotPlan(int mode, int write)
{
    if (mode == HC_KMDF_ROUTE_REFUSE) return HC_KMDF_WRITE_REFUSED;
    return mode == HC_KMDF_ROUTE_NORMAL ? HC_KMDF_WRITE_OFFLINE : write;
}

/* SetPending's answer when the offline write found WDMHOST not stopped or
 * could not take the lock: nothing was written. */
#define HC_KMDF_ROUTE_NOT_OFFLINE (-1L)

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
    /* Nonzero when the own route is refused on the processor limit; NULL
     * where no limit applies. */
    int (*ProcessorLimit)(void *context);
    /* HC_KMDF_ROUTE_NORMAL, _REPAIR or _REFUSE; NULL where a missing
     * snapshot was already an error of Begin. */
    int (*Repairable)(void *context, int route);
} HC_KMDF_ROUTE_OPS;

static int HcKmdfRouteCommand(int argc, char **argv, const HC_KMDF_ROUTE_OPS *ops, char *line)
{
    int route, invalid = 0, mode = HC_KMDF_ROUTE_NORMAL, cleared;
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
    if (!error && route == WK_WDF_OWN && ops->ProcessorLimit && ops->ProcessorLimit(ops->Context)) {
        strcpy(line, HC_KMDF_ROUTE_PROCESSORS);
        return 1;
    }
    if (!error && ops->Repairable) mode = ops->Repairable(ops->Context, route);
    if (!error && mode == HC_KMDF_ROUTE_REFUSE) {
        strcpy(line, HC_KMDF_ROUTE_RESTART);
        return 1;
    }
    /* As a repair, Microsoft's route only clears the own selection. */
    cleared = mode == HC_KMDF_ROUTE_REPAIR && route == WK_WDF_MICROSOFT;
    if (!error && !cleared) error = ops->Verify(ops->Context, route, &invalid);
    if (invalid) {
        strcpy(line, route == WK_WDF_OWN ? HC_KMDF_ROUTE_OWN : HC_KMDF_ROUTE_MICROSOFT);
        return 1;
    }
    if (!error && !cleared && ops->LevelMissing && ops->LevelMissing(ops->Context, route)) {
        strcpy(line, HC_KMDF_ROUTE_LEVEL);
        return 1;
    }
    if (!error) error = ops->SetPending(ops->Context, token);
    if (error == HC_KMDF_ROUTE_NOT_OFFLINE) {
        strcpy(line, HC_KMDF_ROUTE_RESTART);
        return 1;
    }
    if (error) {
        sprintf(line, HC_KMDF_ROUTE_ERROR, error);
        return 1;
    }
    if (cleared) strcpy(line, HC_KMDF_ROUTE_CLEARED);
    else sprintf(line, HC_KMDF_ROUTE_SET, token);
    return 0;
}
#endif
