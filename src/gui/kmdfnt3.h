/* The KMDF framework component of the Program Manager wizard on Windows NT
 * 3.1, 3.50 and 3.51 (design record 0101, amendment "the own route on NT 3.1
 * to 3.51": "Setup", "The wizard's helper runs", "Records, upgrade and
 * recovery", "Recovery by operation", "The wizard's steps").
 *
 * The decisions are here, written against WK_KMDF_OPS, so that the host
 * test (qa/kmdfnt3_wizard_test.c) drives them with a model of the registry,
 * the private folder and the helper; kmdfnt3w.c gives the wizard the
 * Windows forms. Nothing here includes windows.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_KMDFNT3_H
#define WK_KMDFNT3_H

/* WKWDFX's exit codes the wizard reads (qa/wkwdfx/wkwdfx_core.h, enum
 * WkwdfxResult; the host test holds the two lists equal). */
#define WK_KMDF_X_OK 0
#define WK_KMDF_X_USAGE 1
#define WK_KMDF_X_OWNERSHIP 5
#define WK_KMDF_X_LOCKED 6
#define WK_KMDF_X_TRUST_NOACL 7
#define WK_KMDF_X_TRUST_OPEN 8
#define WK_KMDF_X_ROUTE 27
#define WK_KMDF_X_ABSENT 16
#define WK_KMDF_X_PENDING_INSTALL 17
#define WK_KMDF_X_DAMAGED 18
#define WK_KMDF_X_TRUST_UNCHECKED 19
#define WK_KMDF_X_PENDING_UPGRADE 20
#define WK_KMDF_X_PENDING_REMOVAL 21
#define WK_KMDF_X_PENDING_UPGRADE_AFTER 22
/* WKWDFX_GUARD: WDMHOST runs with no KMDF snapshot; nothing was changed.
 * WKWDFX_DEFERRED: maintain selected the new build and kept the earlier
 * one for the running boot. */
#define WK_KMDF_X_GUARD 23
#define WK_KMDF_X_DEFERRED 24
/* WKWDFX_STATUS_ROUTE_MALFORMED: the install gave way to a PendingRoute the
 * boot publisher refuses; nothing was changed and HOSTCTL repairs it. */
#define WK_KMDF_X_ROUTE_MALFORMED 25
/* WKWDFX_PROCESSORS: WDMHOST refused the framework on this computer's
 * processors at this start; nothing was changed. */
#define WK_KMDF_X_PROCESSORS 26
/* The highest exit code the wizard's tests drive. */
#define WK_KMDF_X_LAST 27

/* The receipt, KmdfOwnSetup (REG_SZ) under HKLM\SOFTWARE\WINWDM. */
enum {
    WK_KMDF_RECEIPT_NONE, WK_KMDF_RECEIPT_INSTALL, WK_KMDF_RECEIPT_ADOPT,
    WK_KMDF_RECEIPT_INSTALLED, WK_KMDF_RECEIPT_REMOVING, WK_KMDF_RECEIPT_RESTART,
    /* The kit's refresh brings a build whose install is not yet done:
     * written before the kit's new version is, so that a run cut between
     * the two still installs it. */
    WK_KMDF_RECEIPT_UPGRADE,
    /* The user keeps the framework and nothing of it is known to be the
     * kit's yet: the choice, written before the kit's new version is; no
     * claim of an installation. */
    WK_KMDF_RECEIPT_WANTED,
    WK_KMDF_RECEIPT_OTHER
};

/* Helper commands. */
enum {
    WK_KMDF_RUN_TRUST, WK_KMDF_RUN_STATUS, WK_KMDF_RUN_INSTALL,
    WK_KMDF_RUN_MAINTAIN, WK_KMDF_RUN_REMOVE
};

/* Where the staged helper and OWN.MET come from. */
enum { WK_KMDF_FROM_MEDIA, WK_KMDF_FROM_IMAGE };

/* An operation's answer. Nonzero from an operation that writes means it did
 * not happen (or its outcome is not known); the caller stops there. */
#define WK_KMDF_OK 0
#define WK_KMDF_FAIL 1

typedef struct {
    void *Context;
    /* The receipt's state; WK_KMDF_FAIL when it could not be read. */
    int (*ReadReceipt)(void *context, int *receipt);
    /* Written (NONE: deleted) and the key flushed before the call returns. */
    int (*WriteReceipt)(void *context, int receipt);
    /* The held folders, the private folder and the helper and OWN.MET in it
     * (with the framework pair from the media for an install); the two
     * digests read through the files' held handles. */
    int (*Stage)(void *context, int from, int pair, unsigned char helper[32],
                 unsigned char metadata[32]);
    /* One helper run: its exit code, its report read into the log. */
    int (*Run)(void *context, int command, int *exitCode);
    void (*Unstage)(void *context);
    /* KmdfTrustWarning: "fat", "acl", "unchecked", or NULL to delete it. */
    int (*TrustWarning)(void *context, const char *value);
    void (*Log)(void *context, const char *step, const char *detail, long status);
    /* The last report's text, for a failure message ("" when none). */
    const char *(*Report)(void *context);
} WK_KMDF_OPS;

typedef struct {
    /* Setup: keep (the box ticked) or remove (cleared). Uninstall: remove. */
    int Keep, Uninstall;
    /* Setup's kit refresh brought a new build (record 0177, committed). */
    int Upgrade;
    /* The compiled SHA-256 of the helper and OWN.MET this program accepts. */
    const unsigned char *HelperSha, *MetadataSha;
} WK_KMDF_REQUEST;

/* Results of WkKmdfRun. */
enum {
    WK_KMDF_DONE, WK_KMDF_FAILED, WK_KMDF_RESTART, WK_KMDF_UNAVAILABLE
};

typedef struct {
    int Result;
    /* The receipt after the run (NONE when it went). */
    int Receipt;
    /* What to tell the user; NULL when nothing. */
    const char *Message;
    /* The trust warning to show once; NULL when none. */
    const char *Warning;
} WK_KMDF_OUTCOME;

/* Setup, before it commits the kit's new version, with the framework kept:
 * the receipt "upgrade" where it says installed or adopted, "wanted" where
 * there is none.
 * WK_KMDF_FAIL when it could not be read or written. */
int WkKmdfMarkUpgrade(const WK_KMDF_OPS *ops);
/* The same for a run that takes the framework off: "removing" where it says
 * install, installed, adopted or upgrade; the choice "wanted" stays, and the
 * step judges it by the status. */
int WkKmdfMarkRemoval(const WK_KMDF_OPS *ops);
/* Whether a run that is told nothing keeps the framework: not after a
 * removal begun, which it finishes. */
int WkKmdfReceiptKeeps(int receipt);
int WkKmdfRun(const WK_KMDF_OPS *ops, const WK_KMDF_REQUEST *request, WK_KMDF_OUTCOME *outcome);

/* The receipt's text and its parse ("" for NONE). */
const char *WkKmdfReceiptText(int receipt);
int WkKmdfReceiptParse(const char *text);

/* Why the component is not offered or not available. */
enum {
    WK_KMDF_OFFERED, WK_KMDF_NOT_NT3, WK_KMDF_NO_KIT, WK_KMDF_PROCESSORS,
    WK_KMDF_NO_PAYLOAD
};

/* version: GetVersion's low word (0x0a03, 0x3203, 0x3303 for 3.10, 3.50,
 * 3.51); hostRefused: WDMHOST's State for this boot is "refused
 * processors" (the host alone reads the processors and decides; the wizard
 * makes no count check of its own, question 1690); payload: the media
 * carries the kit's KMDF files. Every name the component makes is 8.3, so
 * no volume is refused (question 1693). */
int WkKmdfAvailability(unsigned long version, int hostRefused, int payload);

/* The wizard's and Setup's log in %TEMP%: an 8.3 name on NT 3.x, whose FAT
 * has no long names, and Explorer Setup's name on NT 4.0 and later.
 * version: GetVersion's value. */
#define WK_SETUP_LOG_NT3 "WWSETUP.LOG"
#define WK_SETUP_LOG "WINWDM-SETUP.LOG"
const char *WkSetupLogName(unsigned long version);
const char *WkKmdfUnavailableText(int reason);

/* The held folders: the lengths of the prefixes of the Windows folder's
 * full form, the drive's root first, the folder itself last (at most cap).
 * 0 when the form is not a drive letter's path. */
unsigned WkKmdfHeldFolders(const char *windows, unsigned *lengths, unsigned cap);
/* A handle's attributes name a plain folder (no reparse point), a plain
 * file of at most limit bytes. */
int WkKmdfPlainFolder(unsigned long attributes);
int WkKmdfPlainFile(unsigned long attributes, unsigned long sizeHigh, unsigned long sizeLow,
                    unsigned long limit);
/* The private folder: KMS<five hexadecimal digits>.STG in the Windows
 * folder, made by create(context, path) (0, an NTSTATUS collision code, or
 * another status). Only a name taken is tried again, with the next number,
 * up to sixteen times. Returns create's last status; path holds the name. */
#define WK_KMDF_NAME_COLLISION ((long)0xC0000035L)
long WkKmdfMakeStage(const char *windows, unsigned long seed, char *path, unsigned cap,
                     long (*create)(void *context, const char *path), void *context);
/* The native form of a drive path: \DosDevices\ on NT 3.x, \??\ later. */
int WkKmdfNativePath(unsigned long version, const char *path, char *out, unsigned cap);
/* A log line in out, its length returned: step, detail and tail, the detail
 * cut where the line would pass cap. */
unsigned WkKmdfLogText(char *out, unsigned cap, const char *step, const char *detail, const char *tail);

/* /KMDF=own, /KMDF=none, /REMOVE-KMDF (record 0101; Explorer Setup's
 * meaning on NT 4.0, setup_kmdf.nsh). */
enum { WK_KMDF_SWITCH_NONE, WK_KMDF_SWITCH_OWN, WK_KMDF_SWITCH_SKIP, WK_KMDF_SWITCH_REMOVE };
#endif
