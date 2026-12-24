/* The KMDF framework component of the Program Manager wizard on Windows NT
 * 3.1 to 3.51: its decisions (kmdfnt3.h). Every receipt change is written
 * and flushed (WriteReceipt) before the next step, so that a run that is cut
 * off anywhere finds one consistent receipt; a receipt it does not expect is
 * judged from WKWDFX /SETUP status, never from the receipt alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <string.h>
#include "kmdfnt3.h"

static const char *const receiptNames[] = {
    "", "install", "adopt", "installed", "removing", "restart", "upgrade", "wanted"
};

const char *WkKmdfReceiptText(int receipt)
{
    return receipt >= WK_KMDF_RECEIPT_NONE && receipt <= WK_KMDF_RECEIPT_WANTED ?
        receiptNames[receipt] : "";
}

int WkKmdfReceiptParse(const char *text)
{
    int i;
    if (!text || !*text) return WK_KMDF_RECEIPT_NONE;
    for (i = WK_KMDF_RECEIPT_INSTALL; i <= WK_KMDF_RECEIPT_WANTED; ++i)
        if (!strcmp(text, receiptNames[i])) return i;
    return WK_KMDF_RECEIPT_OTHER;
}

int WkKmdfAvailability(unsigned long version, int hostRefused, int payload)
{
    unsigned long system = version & 0x8000ffffUL;
    if (system != 0x0a03UL && system != 0x3203UL && system != 0x3303UL) return WK_KMDF_NOT_NT3;
    /* The host refused the own route on this computer's processors. */
    if (hostRefused) return WK_KMDF_PROCESSORS;
    return payload ? WK_KMDF_OFFERED : WK_KMDF_NO_PAYLOAD;
}

const char *WkKmdfUnavailableText(int reason)
{
    switch (reason) {
    case WK_KMDF_NO_KIT:
        return "The kit's folder could not be found.";
    case WK_KMDF_PROCESSORS:
        return "WDMHOST refused the KMDF framework on this computer's processors at this start. Its log names the check.";
    case WK_KMDF_NO_PAYLOAD:
        return "The KMDF framework files are missing from this Setup's kmdf folder.";
    default:
        return "";
    }
}

const char *WkSetupLogName(unsigned long version)
{
    return (version & 0x800000ffUL) < 4 ? WK_SETUP_LOG_NT3 : WK_SETUP_LOG;
}

unsigned WkKmdfHeldFolders(const char *windows, unsigned *lengths, unsigned cap)
{
    unsigned n = (unsigned)strlen(windows), i, count = 0;
    if (n < 3 || windows[1] != ':' || windows[2] != '\\') return 0;
    if (!((windows[0] >= 'A' && windows[0] <= 'Z') || (windows[0] >= 'a' && windows[0] <= 'z'))) return 0;
    for (i = 3; i <= n; ++i) {
        if (i > 3 && i < n && windows[i] != '\\') continue;
        /* A doubled or trailing separator is not a full form. */
        if (i > 3 && windows[i - 1] == '\\') return 0;
        if (count == cap) return 0;
        lengths[count++] = i;
    }
    return count;
}

int WkKmdfPlainFolder(unsigned long attributes)
{
    return (attributes & 0x410UL) == 0x10UL;
}

int WkKmdfPlainFile(unsigned long attributes, unsigned long sizeHigh, unsigned long sizeLow,
                    unsigned long limit)
{
    return !(attributes & 0x410UL) && !sizeHigh && sizeLow <= limit;
}

static void hex5(char *out, unsigned long value)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;
    for (i = 4; i >= 0; --i, value >>= 4) out[i] = digits[value & 15];
    out[5] = 0;
}

long WkKmdfMakeStage(const char *windows, unsigned long seed, char *path, unsigned cap,
                     long (*create)(void *context, const char *path), void *context)
{
    unsigned tries, n = (unsigned)strlen(windows);
    long status = WK_KMDF_NAME_COLLISION;
    char number[6];
    if (n + sizeof("\\KMS00000.STG") > cap) return -1;
    for (tries = 0; tries < 16 && status == WK_KMDF_NAME_COLLISION; ++tries) {
        hex5(number, (seed + tries) & 0xfffffUL);
        strcpy(path, windows);
        strcat(path, "\\KMS");
        strcat(path, number);
        strcat(path, ".STG");
        status = create(context, path);
    }
    return status;
}

int WkKmdfNativePath(unsigned long version, const char *path, char *out, unsigned cap)
{
    const char *prefix = (version & 0x800000ffUL) < 4 ? "\\DosDevices\\" : "\\??\\";
    if (strlen(prefix) + strlen(path) + 1 > cap) return 0;
    strcpy(out, prefix);
    strcat(out, path);
    return 1;
}

unsigned WkKmdfLogText(char *out, unsigned cap, const char *step, const char *detail, const char *tail)
{
    static const char head[] = "kmdf step=", middle[] = " detail=";
    unsigned fixed = (unsigned)(sizeof(head) + sizeof(middle) - 1 + strlen(step) + strlen(tail));
    unsigned n = detail ? (unsigned)strlen(detail) : 0, at;
    out[0] = 0;
    if (fixed > cap) return 0;
    if (n > cap - fixed) n = cap - fixed;
    strcat(out, head);
    strcat(out, step);
    strcat(out, middle);
    at = (unsigned)strlen(out);
    if (n) memcpy(out + at, detail, n);
    strcpy(out + at + n, tail);
    return (unsigned)strlen(out);
}

int WkKmdfReceiptKeeps(int receipt)
{
    return receipt != WK_KMDF_RECEIPT_NONE && receipt != WK_KMDF_RECEIPT_REMOVING &&
           receipt != WK_KMDF_RECEIPT_RESTART;
}

#define M_STAGE "The KMDF helper could not be prepared. The Setup log names the step. Nothing more was changed."
#define M_DIGEST "The KMDF helper or OWN.MET is not the one this program carries. Nothing was changed."
#define M_RECEIPT "The KMDF framework's record could not be read or written. Run Setup again to retry."
#define M_RESTART "Restart Windows, then run Setup or Uninstall again to finish removing the KMDF framework."
#define M_OTHER "Another KMDF installation is present."
#define M_INSTALL "The KMDF framework could not be installed. Run Setup again to retry."
#define M_FINISH "The KMDF upgrade could not be finished. Run Setup again to retry."
#define M_MAINTAIN "Restart Windows, then run Setup again to retire the earlier KMDF build."
#define M_MAINTAIN_FAILED "The earlier KMDF build could not be retired. Run Setup again to retry."
#define M_REMOVE "The KMDF framework could not be removed. Run Setup or Uninstall again to retry."
#define M_NEWER "Run the newer Setup again, then retry."
#define M_GUARD "WDMHOST is running without a KMDF snapshot. Restart Windows, then retry."
#define M_ROUTE "The pending KMDF route is malformed, so nothing was changed. Run HOSTCTL kmdf route own or HOSTCTL kmdf route microsoft, then retry."
#define M_DAMAGED "The kit's KMDF installation failed its checks. Run Setup again; if that fails, run Uninstall."
#define W_FAT "The kit's drive keeps no file permissions (FAT, for example), so any user of this computer can change the kit's programs, which maintenance and uninstall run with administrator rights. Setup carries on. To close this, install the kit on an NTFS drive and let only administrators change its folder."
#define W_ACL "Users who are not administrators can change the kit's folder, its programs or a folder above them, and maintenance and uninstall run those programs with administrator rights. Setup carries on. To close this, let only administrators change the kit's folder and the folders above it."
#define W_UNCHECKED "Setup could not read who may change the kit's folder. Maintenance and uninstall run the kit's programs with administrator rights. Setup carries on."

typedef struct {
    const WK_KMDF_OPS *Ops;
    const WK_KMDF_REQUEST *Request;
    WK_KMDF_OUTCOME *Outcome;
    int Staged;
} RUN;

static int stop(RUN *r, int result, const char *message)
{
    r->Outcome->Result = result;
    r->Outcome->Message = message;
    return WK_KMDF_FAIL;
}

/* The trust run's answer recorded and shown (record 0100, section 3). */
static void trust(RUN *r, int code)
{
    const char *value = NULL, *warning = NULL;
    if (code == WK_KMDF_X_TRUST_NOACL) {
        value = "fat";
        warning = W_FAT;
    } else if (code == WK_KMDF_X_TRUST_OPEN) {
        value = "acl";
        warning = W_ACL;
    } else if (code != WK_KMDF_X_OK) {
        /* WKWDFX_TRUST_UNCHECKED, and any code it does not name. */
        value = "unchecked";
        warning = W_UNCHECKED;
    }
    if (r->Ops->TrustWarning(r->Ops->Context, value))
        r->Ops->Log(r->Ops->Context, "KMDF trust record not written", value ? value : "(deleted)", code);
    r->Outcome->Warning = warning;
}

/* 32 bytes as 64 characters and the end. */
static void digestText(char *out, const unsigned char *digest)
{
    static const char hex[] = "0123456789abcdef";
    unsigned i;
    for (i = 0; i < 32; ++i) {
        out[2 * i] = hex[digest[i] >> 4];
        out[2 * i + 1] = hex[digest[i] & 15];
    }
    out[64] = 0;
}

/* The helper and OWN.MET, staged once a run needs them and checked through
 * their held handles against this program's compiled digests: Setup's from
 * its media, Uninstall's from its own image. Setup with the box ticked
 * stages the pair too, which every install needs. The first run is the
 * trust check. Staging comes before any receipt change, so that a refused
 * helper changes nothing. */
static int stage(RUN *r)
{
    const WK_KMDF_OPS *ops = r->Ops;
    unsigned char helper[32], metadata[32];
    char digests[130];
    int code;
    if (r->Staged) return WK_KMDF_OK;
    if (ops->Stage(ops->Context, r->Request->Uninstall ? WK_KMDF_FROM_IMAGE : WK_KMDF_FROM_MEDIA,
                   r->Request->Keep && !r->Request->Uninstall, helper, metadata))
        return stop(r, WK_KMDF_FAILED, M_STAGE);
    r->Staged = 1;
    if (memcmp(helper, r->Request->HelperSha, 32) || memcmp(metadata, r->Request->MetadataSha, 32)) {
        /* What was read, for the report of a refusal nobody can repeat. */
        digestText(digests, helper);
        digestText(digests + 65, metadata);
        digests[64] = ' ';
        ops->Log(ops->Context, "KMDF helper or OWN.MET digest, not this program's, read", digests, 0);
        return stop(r, WK_KMDF_FAILED, M_DIGEST);
    }
    if (ops->Run(ops->Context, WK_KMDF_RUN_TRUST, &code)) return stop(r, WK_KMDF_FAILED, M_STAGE);
    trust(r, code);
    return WK_KMDF_OK;
}

static int run(RUN *r, int command, int *code)
{
    if (stage(r)) return WK_KMDF_FAIL;
    if (r->Ops->Run(r->Ops->Context, command, code)) return stop(r, WK_KMDF_FAILED, M_STAGE);
    r->Ops->Log(r->Ops->Context, "KMDF helper",
                command == WK_KMDF_RUN_STATUS ? "status" : command == WK_KMDF_RUN_INSTALL ? "install" :
                command == WK_KMDF_RUN_MAINTAIN ? "maintain" : "remove", *code);
    return WK_KMDF_OK;
}

static int receipt(RUN *r, int value)
{
    if (r->Ops->WriteReceipt(r->Ops->Context, value)) return stop(r, WK_KMDF_FAILED, M_RECEIPT);
    r->Outcome->Receipt = value;
    return WK_KMDF_OK;
}

/* The answers of a helper that changed nothing and names what to do first:
 * the publication guard's (WKWDFX_GUARD), a malformed PendingRoute's
 * (WKWDFX_STATUS_ROUTE_MALFORMED) and the host's refusal of the processors
 * (WKWDFX_PROCESSORS). NULL for any other code. */
static const char *unchanged(int code)
{
    return code == WK_KMDF_X_GUARD ? M_GUARD : code == WK_KMDF_X_ROUTE_MALFORMED ? M_ROUTE :
           code == WK_KMDF_X_PROCESSORS ? WkKmdfUnavailableText(WK_KMDF_PROCESSORS) : NULL;
}

/* After one of them the receipt goes back to what it was before the step. */
static int guarded(RUN *r, int prior, int code)
{
    if (receipt(r, prior)) return WK_KMDF_FAIL;
    return stop(r, WK_KMDF_FAILED, unchanged(code));
}

/* "Removal": removing, then WKWDFX /SETUP remove. It also finishes or undoes
 * any pending install, upgrade or removal of this kit folder first. */
static int removal(RUN *r)
{
    int code, prior = r->Outcome->Receipt;
    if (stage(r) || receipt(r, WK_KMDF_RECEIPT_REMOVING) || run(r, WK_KMDF_RUN_REMOVE, &code))
        return WK_KMDF_FAIL;
    if (code == WK_KMDF_X_OK) return receipt(r, WK_KMDF_RECEIPT_NONE);
    if (unchanged(code)) return guarded(r, prior, code);
    /* Nothing changed. The removal refuses a ledger newer than this helper
     * (an upgrade's UNINST.EXE lost to a reset) the same way as another
     * kit's; the status tells them apart: it names another owner only when
     * the ledger is another kit folder's, or there is none and a registration
     * stands that no ledger records, and reads a newer or unusable one as
     * damaged. Then nothing there is on record as this kit's (Setup cut off
     * between the receipt "install" and the helper's run leaves that), and
     * the receipt goes. */
    if (code == WK_KMDF_X_OWNERSHIP) {
        if (run(r, WK_KMDF_RUN_STATUS, &code)) return WK_KMDF_FAIL;
        if (code == WK_KMDF_X_OWNERSHIP) return receipt(r, WK_KMDF_RECEIPT_NONE);
        return stop(r, WK_KMDF_FAILED, M_NEWER);
    }
    if (code == WK_KMDF_X_LOCKED) {
        if (receipt(r, WK_KMDF_RECEIPT_RESTART)) return WK_KMDF_FAIL;
        return stop(r, WK_KMDF_RESTART, M_RESTART);
    }
    return stop(r, WK_KMDF_FAILED, M_REMOVE);
}

/* After a new build is published beside the old, maintain retires the old.
 * WKWDFX_DEFERRED (the earlier build kept for the running boot), and a file
 * in use, leave the retirement to a run after a restart; installed stays. */
static int maintain(RUN *r)
{
    int code;
    if (run(r, WK_KMDF_RUN_MAINTAIN, &code)) return WK_KMDF_FAIL;
    if (code == WK_KMDF_X_OK) return WK_KMDF_OK;
    if (unchanged(code)) return stop(r, WK_KMDF_FAILED, unchanged(code));
    if (code == WK_KMDF_X_DEFERRED || code == WK_KMDF_X_LOCKED) return stop(r, WK_KMDF_RESTART, M_MAINTAIN);
    return stop(r, WK_KMDF_FAILED, M_MAINTAIN_FAILED);
}

/* "Fresh install", and a resumed install: install, then the helper. A
 * refusal that changed nothing leaves the user's choice (wanted) to a later
 * run, unless another owner's installation is there; any other failure, and
 * any over an install already begun, keeps install for the next run, which
 * resumes by the table. */
static int install(RUN *r, int begun)
{
    int code, refused = begun ? WK_KMDF_RECEIPT_INSTALL : WK_KMDF_RECEIPT_WANTED;
    if (stage(r) || receipt(r, WK_KMDF_RECEIPT_INSTALL) || run(r, WK_KMDF_RUN_INSTALL, &code))
        return WK_KMDF_FAIL;
    if (unchanged(code)) return guarded(r, refused, code);
    if (code == WK_KMDF_X_OK) return receipt(r, WK_KMDF_RECEIPT_INSTALLED);
    if (code == WK_KMDF_X_OWNERSHIP) {
        if (receipt(r, WK_KMDF_RECEIPT_NONE)) return WK_KMDF_FAIL;
        return stop(r, WK_KMDF_UNAVAILABLE, M_OTHER);
    }
    if ((code == WK_KMDF_X_ROUTE || code == WK_KMDF_X_USAGE) && receipt(r, refused)) return WK_KMDF_FAIL;
    return stop(r, WK_KMDF_FAILED, M_INSTALL);
}

/* "Upgrade": the kit's refresh is committed; the new pair goes beside the
 * old, then maintain. A refused or failed install leaves the old build and
 * its registration as they were, no removal runs, and the receipt stays
 * upgrade, so that the next run tries again, also when a resumed attempt
 * was undone and not yet repeated. */
static int upgrade(RUN *r)
{
    int code;
    if (r->Outcome->Receipt != WK_KMDF_RECEIPT_UPGRADE && receipt(r, WK_KMDF_RECEIPT_UPGRADE)) return WK_KMDF_FAIL;
    if (run(r, WK_KMDF_RUN_INSTALL, &code)) return WK_KMDF_FAIL;
    if (unchanged(code)) return stop(r, WK_KMDF_FAILED, unchanged(code));
    if (code != WK_KMDF_X_OK) {
        /* It can come before any change, after an earlier build's
         * retirement or after the new one's selection: the helper's report
         * tells. */
        return stop(r, WK_KMDF_FAILED, M_FINISH);
    }
    if (receipt(r, WK_KMDF_RECEIPT_INSTALLED)) return WK_KMDF_FAIL;
    return maintain(r);
}

/* Setup with the box ticked, from WKWDFX /SETUP status ("Recovery by
 * operation", the Keep column; "Adoption"). Every keep run asks, an
 * installed receipt included: an upgrade cut off around its commit point
 * leaves upgrade, one cut off while maintain runs leaves installed, and
 * only the helper's phase tells how far it came. An installation found
 * current needs nothing more (or the kit's upgrade); an earlier build a deferral or a
 * restart answer left is reported as an upgrade after its commit point. */
static int keep(RUN *r, int found)
{
    int code;
    if (run(r, WK_KMDF_RUN_STATUS, &code)) return WK_KMDF_FAIL;
    switch (code) {
    case WK_KMDF_X_OK:
        if ((found == WK_KMDF_RECEIPT_NONE || found == WK_KMDF_RECEIPT_WANTED) && receipt(r, WK_KMDF_RECEIPT_ADOPT))
            return WK_KMDF_FAIL;
        /* Only installed says that the build is the kit's: an adopted one,
         * or one whose install the kit's refresh overtook, can be earlier.
         * Its install is the upgrade's, which changes nothing when they are
         * the same. */
        if (r->Request->Upgrade || found != WK_KMDF_RECEIPT_INSTALLED) return upgrade(r);
        return WK_KMDF_OK;
    case WK_KMDF_X_ABSENT:
    case WK_KMDF_X_PENDING_INSTALL:
        return install(r, code == WK_KMDF_X_PENDING_INSTALL);
    case WK_KMDF_X_PENDING_UPGRADE:
    case WK_KMDF_X_PENDING_UPGRADE_AFTER:
        /* Before the commit point the install undoes the attempt and repeats
         * it; after it, the install finishes it. Then maintain either way. */
        return upgrade(r);
    case WK_KMDF_X_PENDING_REMOVAL:
        if (removal(r)) return WK_KMDF_FAIL;
        return install(r, 0);
    case WK_KMDF_X_OWNERSHIP:
        /* Neither the choice nor an install that never began is a claim. */
        if ((found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) && receipt(r, WK_KMDF_RECEIPT_NONE))
            return WK_KMDF_FAIL;
        return stop(r, WK_KMDF_UNAVAILABLE, M_OTHER);
    default:
        /* A malformed pending route, damaged, and any code this program
         * does not name: nothing more is run and the receipt stays. */
        return stop(r, WK_KMDF_FAILED, unchanged(code) ? unchanged(code) : M_DAMAGED);
    }
}

/* Setup with the box cleared, and Uninstall: every pending kind ends in
 * WKWDFX /SETUP remove. Without a receipt only an installation /SETUP status
 * reports for this kit folder is the kit's; Setup takes none it did not
 * record, Uninstall removes it. "wanted" is only the user's choice, and
 * "install" can be there before the helper ran: the status says whether
 * anything of the kit's is behind them. An installation behind the choice, or
 * an upgrade of one, is not Setup's: its own have a receipt of their own. */
static int discard(RUN *r, int found)
{
    int code;
    if (found == WK_KMDF_RECEIPT_NONE || found == WK_KMDF_RECEIPT_WANTED || found == WK_KMDF_RECEIPT_INSTALL) {
        code = WK_KMDF_X_ABSENT;
        if ((r->Request->Uninstall || found != WK_KMDF_RECEIPT_NONE) && run(r, WK_KMDF_RUN_STATUS, &code))
            return WK_KMDF_FAIL;
        if (code == WK_KMDF_X_ABSENT || code == WK_KMDF_X_OWNERSHIP ||
            (found == WK_KMDF_RECEIPT_WANTED && !r->Request->Uninstall &&
             (code == WK_KMDF_X_OK || code == WK_KMDF_X_PENDING_UPGRADE || code == WK_KMDF_X_PENDING_UPGRADE_AFTER)))
            return found == WK_KMDF_RECEIPT_NONE ? WK_KMDF_OK : receipt(r, WK_KMDF_RECEIPT_NONE);
    }
    return removal(r);
}

int WkKmdfMarkUpgrade(const WK_KMDF_OPS *ops)
{
    int found;
    if (ops->ReadReceipt(ops->Context, &found)) return WK_KMDF_FAIL;
    /* A pending operation's receipt stays: its own resumption installs the
     * media's build. With none there may be nothing of the kit's, so only
     * the user's choice is recorded: the next run asks the status. */
    if (found == WK_KMDF_RECEIPT_NONE) return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_WANTED);
    if (found != WK_KMDF_RECEIPT_ADOPT && found != WK_KMDF_RECEIPT_INSTALLED)
        return WK_KMDF_OK;
    return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_UPGRADE);
}

int WkKmdfMarkRemoval(const WK_KMDF_OPS *ops)
{
    int found;
    if (ops->ReadReceipt(ops->Context, &found)) return WK_KMDF_FAIL;
    /* A choice alone stays for the step: it is no claim, and only the status
     * tells whether there is anything behind it. An install cut short becomes a removal, whether
     * it had begun or not: with nothing there the helper's removal is done at
     * once, and another kit's framework lets the receipt go. */
    if (found == WK_KMDF_RECEIPT_WANTED) return WK_KMDF_OK;
    if (!WkKmdfReceiptKeeps(found)) return WK_KMDF_OK;
    return ops->WriteReceipt(ops->Context, WK_KMDF_RECEIPT_REMOVING);
}

int WkKmdfRun(const WK_KMDF_OPS *ops, const WK_KMDF_REQUEST *request, WK_KMDF_OUTCOME *outcome)
{
    RUN r;
    int found, failed;
    r.Ops = ops;
    r.Request = request;
    r.Outcome = outcome;
    r.Staged = 0;
    outcome->Result = WK_KMDF_DONE;
    outcome->Message = NULL;
    outcome->Warning = NULL;
    outcome->Receipt = WK_KMDF_RECEIPT_NONE;
    if (ops->ReadReceipt(ops->Context, &found)) {
        stop(&r, WK_KMDF_FAILED, M_RECEIPT);
        return outcome->Result;
    }
    outcome->Receipt = found;
    failed = request->Keep && !request->Uninstall ? keep(&r, found) : discard(&r, found);
    (void)failed;
    if (r.Staged) ops->Unstage(ops->Context);
    return outcome->Result;
}
