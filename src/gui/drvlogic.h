/* What Info's Drivers page makes of the converter's plan, of HOSTCTL's
 * answers and of the driver list (design record 0197): texts and command
 * lines alone, no Windows, for the host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DRV_LOGIC_H
#define WK_DRV_LOGIC_H

#include <stddef.h>
#include "hosted.h"

#define WK_PLAN_DRIVERS 32
#define WK_DRV_TEXT 8000

typedef struct {
    char service[128], file[WK_HOSTED_PATH], inf[WK_HOSTED_PATH], title[128];
    unsigned models;                    /* how many devices of the package it has */
    const char *fullTitle;              /* the first one's name in TEXT, not cut */
    size_t titleSize;
    int mixed;                          /* and they have different names */
} WkPlanDriver;

typedef struct {
    WkPlanDriver driver[WK_PLAN_DRIVERS];
    unsigned count;
    unsigned bare;                      /* devices with no driver of their own */
    int kmdf, net, more;                /* more: what this could not hold */
    char missing[400];                  /* the first missing functions, with commas */
    const char *text;                   /* the plan itself, which stays the caller's */
} WkPlan;

/* TEXT is a whole INFCONV.PLN. 1 when it is one for TARGET ("nt351-x86"). */
int WkPlanRead(WkPlan *plan, const char *text, const char *target);
/* The converter's id of the system that GetVersion's VERSION tells. */
const char *WkPlanTarget(unsigned long version);
/* 1 when the package can go to HOSTCTL as it is: one driver, and no device
 * that is not its own, as HOSTCTL gives a driver every ID of its INF. */
int WkPlanWhole(const WkPlan *plan);
/* 1 when that one driver is WANTED, from the same INF and with as many devices. */
int WkPlanIsOnly(const WkPlan *plan, const WkPlanDriver *wanted);
/* 1 when one of the hardware IDs that the plan has for driver I is in TREE,
 * the text of HOSTCTL tree. */
int WkPlanPresent(const WkPlan *plan, unsigned i, const char *tree);
/* A driver for devices of different names gets the name of the one in TREE, or
 * none: the first of the INF would name a device that is not there. */
void WkPlanTitles(WkPlan *plan, const char *tree);

/* HOSTCTL's answer: outcome, reason and so on, "" where it has none. */
typedef struct {
    char outcome[16], reason[16], state[16], sound[16], name[WK_HOSTED_PATH], other[WK_HOSTED_PATH], error[16];
    char kept[2700], left[2700];        /* names, with commas: as many as HOSTCTL has */
    char missing[2600];                 /* names, each with a line end */
} WkDrvResult;
void WkResultRead(WkDrvResult *result, const char *text);
/* No answer when HOSTCTL's exit code says something else. */
void WkResultCheck(WkDrvResult *result, unsigned long code);
/* The sentence for HOSTCTL's reason. */
void WkReasonText(char *out, size_t capacity, const WkDrvResult *result);
void WkInstallText(char *out, size_t capacity, const WkDrvResult *result, int took);
void WkUninstallText(char *out, size_t capacity, const WkDrvResult *result);

/* TEXT with NAME in the place of its "|", added to OUT; 0 when it did not fit. */
int WkDrvAdd(char *out, size_t capacity, const char *text, const char *name);
/* An argument in quotes, a blank before it when OUT has something. */
int WkDrvArgument(char *out, size_t capacity, const char *text);
/* "/model:KEY" for each device of driver I; 0 when it does not fit. */
int WkPlanModels(char *out, size_t capacity, const WkPlan *plan, unsigned i);

/* The command line that installs D of the package in FOLDER: HOSTCTL's
 * install, with a record and its answer in RESULT. NULL, or HOSTCTL's word
 * for why there is none. */
const char *WkInstallCommand(char *out, size_t capacity, const char *hostctl, const char *folder, const WkPlanDriver *d,
                             const char *result);

/* A driver's state in the list. ROW is NULL for a record with no driver. */
const char *WkDriverState(const WkHostedRow *row, int recorded, int running);

/* Where the page's boxes stand, from TOP to the bottom row at BOTTOM; ROW is
 * the height of a line. */
typedef struct { int listTop, listHeight, detailsTop, detailsHeight, buttonTop, buttonHeight; } WkDrvRows;
void WkListRows(WkDrvRows *rows, int top, int bottom, int row);
void WkPlanRows(WkDrvRows *rows, int top, int bottom, int row, int several);

#endif
