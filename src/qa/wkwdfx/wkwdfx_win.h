/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWDFX_WIN_H
#define WKWDFX_WIN_H
#include <windows.h>
#include "wkwdfx_core.h"

typedef void (*WkwdfxWinStep)(unsigned long step);

/* Hold the same mutex through recovery and each file transaction. */
HANDLE WkwdfxWinLock(void);
/* A foreign live record, or a pending install or removal of another owner or destination, returns WKWDFX_OWNERSHIP before writes. */
enum WkwdfxResult WkwdfxWinInstall(const char *target, const WkwdfxPair *pair, int force,
                                   const char *owner, WkwdfxWinStep on_step);
enum WkwdfxResult WkwdfxWinRemove(const char *owner, const char *target, WkwdfxWinStep on_step);
/* retire9x (record 0180, section 3.1), Windows 95, 98 and Me only: target is
 * <kit>\WKWDF. Hold the mutex. */
enum WkwdfxResult WkwdfxWinRetire9x(const char *target, WkwdfxWinStep on_step);
int WkwdfxWinReadPair(const char *source, enum WkwdfxSourceKind kind, WkwdfxPair *pair);
/* A reparse source returns WKWDFX_SOURCE.
 * 0 done, 1 source unreadable or native x86 PE32 pair verification failed, 2 write refused or failed,
 * 3 KMDF 1.11: its update cabinet was written out for expand.exe (no framework file yet);
 * on Windows 95, 98 and Me refused with WKWDFX_USAGE (1) before anything is read (record 0180) */
int WkwdfxWinExtract(const char *source, const char *dir, int force);
/* DESKTOP Setup's file claims (wkclaim_win.c, design record 0100). The
 * journal is HKLM unless a test build points it elsewhere. */
void WkclaimWinConfigure(HKEY hive, const char *key, int simulate_noacl);
/* The test build's faults: the staged claim cannot be written, the new file cannot be deleted. */
void WkclaimWinFaults(int fail_staged_claim, int fail_discard);
/* Fill a new file beside target from source, claim it (SHA-256 and identity), publish it at
 * target, record the published identity. */
int WkclaimWinPlace(const char *name, const char *source, const char *target, const char *root,
                    WkwdfxWinStep on_step);
/* Delete every claimed file still verified as Setup's; WKWDFX_LOCKED keeps the claims of files in use. */
int WkclaimWinCleanup(const char *root, WkwdfxWinStep on_step);
/* The own package uses a separate claims journal from the Microsoft pair. */
int WkclaimWinInstallOwn(const char *source, const char *root, WkwdfxWinStep on_step);
int WkclaimWinMaintainOwn(const char *root, WkwdfxWinStep on_step);
int WkclaimWinRemoveOwn(const char *root, WkwdfxWinStep on_step);
/* Read only: WKWDFX_OK (installed and checked), WKWDFX_STATUS_ABSENT,
 * WKWDFX_STATUS_PENDING_INSTALL, _UPGRADE or _REMOVAL, WKWDFX_OWNERSHIP (another owner or kit folder) or
 * WKWDFX_STATUS_DAMAGED for the own KMDF of the kit folder root. */
int WkclaimWinStatusOwn(const char *root);
/* Resolve every function the own commands take from a DLL at run time, so
 * that none is loaded while a 32-bit helper has WOW64 file system
 * redirection off (the system folder then holds the 64-bit DLLs). */
void WkclaimWinPrepare(void);
/* WKWDFX_OK, WKWDFX_TRUST_NOACL (confirmed: no access rights), WKWDFX_TRUST_OPEN
 * (confirmed: others may change them) or WKWDFX_TRUST_UNCHECKED (a read failed)
 * for the paths and the folders above them. */
int WkclaimWinTrust(int count, char **paths, WkwdfxWinStep on_step);
#endif
