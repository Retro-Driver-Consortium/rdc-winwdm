/* The Program Manager wizard's KMDF component on NT 3.1 to 3.51 (design
 * record 0101, amendment for NT 3.1 to 3.51, "The wizard's steps" and
 * "Recovery by operation"), driven against a model of its receipt, its
 * private folder and WKWDFX: every receipt transition with every helper
 * exit code, each run cut off at each step and run again, the digest
 * checks of Setup's and Uninstall's helper, the trust codes and the
 * availability rules. kmdfnt3_wizard_test.py runs it and its altered
 * copies (argument: the case name).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../gui/kmdfnt3.h"
#include "../qa/wkwdfx/wkwdfx_core.h"

static int failures;
static const char *current;
#define CHECK(c) do { if (!(c)) { printf("%s: line %d: %s\n", current, __LINE__, #c); ++failures; } } while (0)

/* The model's persistent state: what a restart keeps. */
enum { P_NONE, P_INSTALL, P_UPGRADE, P_UPGRADE_AFTER, P_REMOVAL };
typedef struct {
    int Receipt;
    int Installed, Pending, Build, Old, Other, Damaged;
    char Trust[16];
} WORLD;

static WORLD world;
/* The run's environment. */
static unsigned char goodHelper[32], goodMetadata[32], stagedHelper[32], stagedMetadata[32];
static int forced[5], forcedSet[5];       /* a scripted exit code per command */
static int runs[5], stages, staged, stagedFrom, stagedPair, unstaged, receiptWrites;
static int newBuild = 2;
static int receiptReadFails, receiptWriteFails, stageFails;
static int trustCode;
/* A cut: after this many steps the process ends; nothing more happens. */
static int cutAt, steps, cut;
static char order[256];

static int step(void)
{
    if (cut) return 1;
    if (cutAt && ++steps >= cutAt) {
        cut = 1;
        return 1;
    }
    return 0;
}

static void note(char c)
{
    size_t n = strlen(order);
    if (n + 1 < sizeof(order)) {
        order[n] = c;
        order[n + 1] = 0;
    }
}

static int readReceipt(void *context, int *receipt)
{
    (void)context;
    if (cut || receiptReadFails) return WK_KMDF_FAIL;
    *receipt = world.Receipt;
    return WK_KMDF_OK;
}

static int writeReceipt(void *context, int receipt)
{
    (void)context;
    if (cut || receiptWriteFails) return WK_KMDF_FAIL;
    if (step()) return WK_KMDF_FAIL;
    world.Receipt = receipt;
    ++receiptWrites;
    note((char)('0' + receipt));
    return WK_KMDF_OK;
}

static int stage(void *context, int from, int pair, unsigned char helper[32], unsigned char metadata[32])
{
    (void)context;
    if (cut || stageFails) return WK_KMDF_FAIL;
    ++stages;
    staged = 1;
    stagedFrom = from;
    stagedPair = pair;
    memcpy(helper, stagedHelper, 32);
    memcpy(metadata, stagedMetadata, 32);
    return WK_KMDF_OK;
}

static void unstage(void *context)
{
    (void)context;
    staged = 0;
    ++unstaged;
}

static int status(void)
{
    if (world.Other) return WKWDFX_OWNERSHIP;
    if (world.Pending == P_INSTALL) return WKWDFX_STATUS_PENDING_INSTALL;
    if (world.Pending == P_UPGRADE) return WKWDFX_STATUS_PENDING_UPGRADE;
    if (world.Pending == P_UPGRADE_AFTER) return WKWDFX_STATUS_PENDING_UPGRADE_AFTER;
    if (world.Pending == P_REMOVAL) return WKWDFX_STATUS_PENDING_REMOVAL;
    if (world.Damaged) return WKWDFX_STATUS_DAMAGED;
    /* An earlier build not yet retired: past the upgrade's commit point. */
    if (world.Old) return WKWDFX_STATUS_PENDING_UPGRADE_AFTER;
    return world.Installed ? WKWDFX_OK : WKWDFX_STATUS_ABSENT;
}

/* The helper's journal: each command records its operation first, then
 * finishes it; a cut between the two leaves it pending. remove first
 * undoes or finishes a pending install or upgrade. */
static int run(void *context, int command, int *code)
{
    (void)context;
    if (cut) return WK_KMDF_FAIL;
    if (!staged) {
        printf("%s: helper run without a staged helper\n", current);
        ++failures;
        return WK_KMDF_FAIL;
    }
    ++runs[command];
    note("TSIMR"[command]);
    if (forcedSet[command]) {
        forcedSet[command] = 0;
        *code = forced[command];
        if (*code != WKWDFX_OK || command == WK_KMDF_RUN_STATUS || command == WK_KMDF_RUN_TRUST)
            return WK_KMDF_OK;
    }
    switch (command) {
    case WK_KMDF_RUN_TRUST:
        *code = trustCode;
        return WK_KMDF_OK;
    case WK_KMDF_RUN_STATUS:
        *code = status();
        return WK_KMDF_OK;
    case WK_KMDF_RUN_INSTALL:
        if (world.Other) { *code = WKWDFX_OWNERSHIP; return WK_KMDF_OK; }
        if (!stagedPair) { *code = WKWDFX_SOURCE; return WK_KMDF_OK; }
        /* A pending removal is finished by remove, not by install. */
        if (world.Pending == P_REMOVAL) { *code = WKWDFX_RECOVER; return WK_KMDF_OK; }
        if (step()) return WK_KMDF_FAIL;
        if (world.Pending == P_NONE) world.Pending = world.Installed ? P_UPGRADE : P_INSTALL;
        if (step()) return WK_KMDF_FAIL;
        /* An upgrade's commit point: ActiveBuild names the new build. */
        if (world.Pending == P_UPGRADE) {
            world.Pending = P_UPGRADE_AFTER;
            if (step()) return WK_KMDF_FAIL;
        }
        if (world.Installed && world.Build != newBuild) world.Old = 1;
        world.Installed = 1;
        world.Build = newBuild;
        world.Pending = P_NONE;
        world.Damaged = 0;
        *code = WKWDFX_OK;
        return WK_KMDF_OK;
    case WK_KMDF_RUN_MAINTAIN:
        if (step()) return WK_KMDF_FAIL;
        world.Old = 0;
        *code = WKWDFX_OK;
        return WK_KMDF_OK;
    default:
        if (world.Other) { *code = WKWDFX_OWNERSHIP; return WK_KMDF_OK; }
        if (step()) return WK_KMDF_FAIL;
        world.Pending = P_REMOVAL;
        if (step()) return WK_KMDF_FAIL;
        world.Installed = world.Old = world.Damaged = 0;
        world.Build = 0;
        world.Pending = P_NONE;
        *code = WKWDFX_OK;
        return WK_KMDF_OK;
    }
}

static int trustWarning(void *context, const char *value)
{
    (void)context;
    if (cut) return WK_KMDF_FAIL;
    strcpy(world.Trust, value ? value : "");
    return WK_KMDF_OK;
}

static char digestLine[200];

static void logLine(void *context, const char *step, const char *detail, long status)
{
    (void)context; (void)status;
    if (strstr(step, "digest")) sprintf(digestLine, "%.150s", detail);
}

static const char *report(void *context)
{
    (void)context;
    return "";
}

static const WK_KMDF_OPS ops = {
    NULL, readReceipt, writeReceipt, stage, run, unstage, trustWarning, logLine, report
};

static WK_KMDF_REQUEST request;
static WK_KMDF_OUTCOME outcome;

/* A new process: nothing of the last run's but the world. */
static void boot(void)
{
    memset(runs, 0, sizeof(runs));
    memset(forcedSet, 0, sizeof(forcedSet));
    stages = staged = unstaged = receiptWrites = 0;
    receiptReadFails = receiptWriteFails = stageFails = 0;
    cutAt = steps = cut = 0;
    trustCode = WKWDFX_OK;
    memcpy(stagedHelper, goodHelper, 32);
    memcpy(stagedMetadata, goodMetadata, 32);
    order[0] = 0;
}

static void fresh(void)
{
    memset(&world, 0, sizeof(world));
    boot();
}

static void ask(int keep, int uninstall, int upgrade)
{
    request.Keep = keep;
    request.Uninstall = uninstall;
    request.Upgrade = upgrade;
    request.HelperSha = goodHelper;
    request.MetadataSha = goodMetadata;
}

static int go(void)
{
    int result = WkKmdfRun(&ops, &request, &outcome);
    CHECK(!staged);          /* every staging is undone */
    return result;
}

static void force(int command, int code)
{
    forced[command] = code;
    forcedSet[command] = 1;
}

static int kept(void)
{
    return world.Receipt == WK_KMDF_RECEIPT_INSTALLED && world.Installed && world.Pending == P_NONE &&
           world.Build == newBuild && !world.Old;
}

static int removed(void)
{
    return world.Receipt == WK_KMDF_RECEIPT_NONE && !world.Installed && world.Pending == P_NONE;
}

/* ------------------------------------------------------------- cases */

/* What a helper that changed nothing makes the wizard say. */
static const char *unchangedText(int code)
{
    return code == WK_KMDF_X_GUARD ?
        "WDMHOST is running without a KMDF snapshot. Restart Windows, then retry." :
        code == WK_KMDF_X_PROCESSORS ? WkKmdfUnavailableText(WK_KMDF_PROCESSORS) :
        "The pending KMDF route is malformed, so nothing was changed. "
        "Run HOSTCTL kmdf route own or HOSTCTL kmdf route microsoft, then retry.";
}

/* WKWDFX's codes are the ones the wizard names. */
static void exitCodes(void)
{
    CHECK(WK_KMDF_X_USAGE == WKWDFX_USAGE && WK_KMDF_X_OWNERSHIP == WKWDFX_OWNERSHIP);
    CHECK(WK_KMDF_X_LOCKED == WKWDFX_LOCKED && WK_KMDF_X_TRUST_NOACL == WKWDFX_TRUST_NOACL);
    CHECK(WK_KMDF_X_TRUST_OPEN == WKWDFX_TRUST_OPEN);
    CHECK(WK_KMDF_X_ROUTE == WKWDFX_ROUTE && WK_KMDF_X_ABSENT == WKWDFX_STATUS_ABSENT);
    CHECK(WK_KMDF_X_PENDING_INSTALL == WKWDFX_STATUS_PENDING_INSTALL);
    CHECK(WK_KMDF_X_DAMAGED == WKWDFX_STATUS_DAMAGED);
    CHECK(WK_KMDF_X_TRUST_UNCHECKED == WKWDFX_TRUST_UNCHECKED);
    CHECK(WK_KMDF_X_PENDING_UPGRADE == WKWDFX_STATUS_PENDING_UPGRADE);
    CHECK(WK_KMDF_X_PENDING_REMOVAL == WKWDFX_STATUS_PENDING_REMOVAL);
    CHECK(WK_KMDF_X_PENDING_UPGRADE_AFTER == WKWDFX_STATUS_PENDING_UPGRADE_AFTER);
    CHECK(WK_KMDF_X_GUARD == WKWDFX_GUARD && WK_KMDF_X_DEFERRED == WKWDFX_DEFERRED);
    CHECK(WK_KMDF_X_ROUTE_MALFORMED == WKWDFX_STATUS_ROUTE_MALFORMED);
    CHECK(WK_KMDF_X_PROCESSORS == WKWDFX_PROCESSORS && WK_KMDF_X_LAST == WKWDFX_ROUTE);
}

/* The receipt's text, both ways. */
static void receiptText(void)
{
    int i;
    for (i = WK_KMDF_RECEIPT_NONE; i <= WK_KMDF_RECEIPT_WANTED; ++i)
        CHECK(WkKmdfReceiptParse(WkKmdfReceiptText(i)) == i);
    CHECK(WkKmdfReceiptParse("pending") == WK_KMDF_RECEIPT_OTHER);
    CHECK(WkKmdfReceiptParse("Installed") == WK_KMDF_RECEIPT_OTHER);
    CHECK(!strcmp(WkKmdfReceiptText(WK_KMDF_RECEIPT_INSTALLED), "installed"));
    /* The page's box: unticked where no run recorded the framework. */
    CHECK(!WkKmdfReceiptKeeps(WK_KMDF_RECEIPT_NONE) && !WkKmdfReceiptKeeps(WK_KMDF_RECEIPT_RESTART));
    CHECK(WkKmdfReceiptKeeps(WK_KMDF_RECEIPT_WANTED) && WkKmdfReceiptKeeps(WK_KMDF_RECEIPT_INSTALLED));
}

/* Offered on NT 3.1, 3.50 and 3.51 only, whatever the volume (every name is
 * 8.3, question 1693) and the processor count (question 1690): only the
 * host's published refusal makes it unavailable. The log's name per
 * version. */
static void availability(void)
{
    static const unsigned long nt3[] = { 0x0a03UL, 0x3203UL, 0x3303UL };
    unsigned i;
    for (i = 0; i < 3; ++i) {
        CHECK(WkKmdfAvailability(nt3[i], 0, 1) == WK_KMDF_OFFERED);
        CHECK(WkKmdfAvailability(nt3[i], 1, 1) == WK_KMDF_PROCESSORS);
        CHECK(WkKmdfAvailability(nt3[i], 0, 0) == WK_KMDF_NO_PAYLOAD);
        CHECK(!strcmp(WkSetupLogName(nt3[i] | 0x05280000UL), "WWSETUP.LOG"));
    }
    CHECK(WkKmdfAvailability(0x0004UL, 0, 1) == WK_KMDF_NOT_NT3);
    CHECK(WkKmdfAvailability(0x0005UL, 0, 1) == WK_KMDF_NOT_NT3);
    CHECK(WkKmdfAvailability(0x80000a03UL, 0, 1) == WK_KMDF_NOT_NT3);
    CHECK(*WkKmdfUnavailableText(WK_KMDF_NO_KIT) && *WkKmdfUnavailableText(WK_KMDF_PROCESSORS));
    CHECK(!strcmp(WkSetupLogName(0x05650004UL), "WINWDM-SETUP.LOG"));
    CHECK(!strcmp(WkSetupLogName(0x0a280005UL), "WINWDM-SETUP.LOG"));
    CHECK(!strcmp(WkSetupLogName(0xc0000a04UL), "WINWDM-SETUP.LOG"));
}

/* Setup's and Uninstall's helper and OWN.MET must be the compiled ones. */
static void digests(void)
{
    int pass, which;
    for (pass = 0; pass < 2; ++pass)
        for (which = 0; which < 2; ++which) {
            fresh();
            if (pass) world.Receipt = WK_KMDF_RECEIPT_INSTALLED, world.Installed = 1, world.Build = newBuild;
            ask(!pass, pass, 0);
            (which ? stagedMetadata : stagedHelper)[7] ^= 1;
            digestLine[0] = 0;
            CHECK(go() == WK_KMDF_FAILED);
            /* The log keeps both digests as read, the helper's first. */
            {
                char want[3];
                sprintf(want, "%02x", (which ? stagedMetadata : stagedHelper)[7]);
                CHECK(strlen(digestLine) == 129 && digestLine[64] == ' ' &&
                      !strncmp(digestLine + which * 65 + 14, want, 2));
            }
            CHECK(!runs[WK_KMDF_RUN_TRUST] && !runs[WK_KMDF_RUN_STATUS] && !runs[WK_KMDF_RUN_INSTALL] &&
                  !runs[WK_KMDF_RUN_REMOVE] && unstaged == 1);
            CHECK(world.Receipt == (pass ? WK_KMDF_RECEIPT_INSTALLED : WK_KMDF_RECEIPT_NONE));
            CHECK(stagedFrom == (pass ? WK_KMDF_FROM_IMAGE : WK_KMDF_FROM_MEDIA));
        }
    /* Uninstall's carried helper: no pair, from its own image. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    ask(0, 1, 0);
    CHECK(go() == WK_KMDF_DONE && removed() && stagedFrom == WK_KMDF_FROM_IMAGE && !stagedPair);
}

/* The first run of every staging is the trust check, recorded. */
static void trustCodes(void)
{
    static const struct { int Code; const char *Value; } map[] = {
        { WKWDFX_OK, "" }, { WKWDFX_TRUST_NOACL, "fat" }, { WKWDFX_TRUST_OPEN, "acl" },
        { WKWDFX_TRUST_UNCHECKED, "unchecked" }, { WKWDFX_WRITE, "unchecked" }, { 99, "unchecked" }
    };
    unsigned i;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        fresh();
        strcpy(world.Trust, "old");
        ask(1, 0, 0);
        trustCode = map[i].Code;
        CHECK(go() == WK_KMDF_DONE && kept());
        CHECK(!strcmp(world.Trust, map[i].Value));
        CHECK((outcome.Warning != NULL) == (map[i].Code != WKWDFX_OK));
        CHECK(order[0] == 'T');
    }
}

/* "Fresh install" with every exit code of the install. */
static void freshInstall(void)
{
    int code;
    fresh();
    ask(1, 0, 0);
    CHECK(go() == WK_KMDF_DONE && kept() && !strcmp(order, "TS1I3"));
    for (code = 1; code <= WK_KMDF_X_LAST; ++code) {
        fresh();
        ask(1, 0, 0);
        force(WK_KMDF_RUN_INSTALL, code);
        go();
        if (code == WKWDFX_ROUTE || code == WKWDFX_OWNERSHIP || code == WKWDFX_USAGE) {
            CHECK(world.Receipt == (code == WKWDFX_OWNERSHIP ? WK_KMDF_RECEIPT_NONE : WK_KMDF_RECEIPT_WANTED));
            CHECK(outcome.Result == (code == WKWDFX_OWNERSHIP ? WK_KMDF_UNAVAILABLE : WK_KMDF_FAILED));
        } else if (code == WK_KMDF_X_GUARD || code == WK_KMDF_X_ROUTE_MALFORMED ||
                   code == WK_KMDF_X_PROCESSORS) {
            /* Nothing changed: the choice alone is left, for the next run. */
            CHECK(world.Receipt == WK_KMDF_RECEIPT_WANTED && outcome.Result == WK_KMDF_FAILED);
            CHECK(!strcmp(outcome.Message, unchangedText(code)));
        } else {
            CHECK(world.Receipt == WK_KMDF_RECEIPT_INSTALL && outcome.Result == WK_KMDF_FAILED);
            /* The next run resumes by the table. */
            boot();
            CHECK(go() == WK_KMDF_DONE && kept());
        }
        /* The reason gone, a run whose box the choice ticks installs it. */
        if (world.Receipt == WK_KMDF_RECEIPT_WANTED) {
            CHECK(WkKmdfReceiptKeeps(world.Receipt));
            boot();
            CHECK(go() == WK_KMDF_DONE && kept());
        }
        CHECK(!runs[WK_KMDF_RUN_REMOVE]);
    }
    /* A receipt that cannot be read or written changes nothing. */
    fresh();
    ask(1, 0, 0);
    receiptReadFails = 1;
    CHECK(go() == WK_KMDF_FAILED && !stages);
    boot();
    receiptWriteFails = 1;
    CHECK(go() == WK_KMDF_FAILED && !runs[WK_KMDF_RUN_INSTALL] && world.Receipt == WK_KMDF_RECEIPT_NONE);
    boot();
    stageFails = 1;
    CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_NONE);
}

/* "Adoption": an installation of this kit folder with no receipt. */
static void adoption(void)
{
    fresh();
    world.Installed = 1;
    world.Build = newBuild;
    ask(1, 0, 0);
    CHECK(go() == WK_KMDF_DONE && kept() && !strcmp(order, "TS26I3M"));
    /* One laid by hand from an earlier kit takes this kit's build. */
    fresh();
    world.Installed = 1;
    world.Build = 1;
    CHECK(go() == WK_KMDF_DONE && kept() && world.Build == newBuild);
    /* A cut between adopt and installed: decided from status again. */
    fresh();
    world.Installed = 1;
    world.Build = newBuild;
    world.Receipt = WK_KMDF_RECEIPT_ADOPT;
    CHECK(go() == WK_KMDF_DONE && kept() && !strcmp(order, "TS6I3M"));
    /* Another owner or folder: unavailable, nothing written. */
    fresh();
    world.Other = 1;
    CHECK(go() == WK_KMDF_UNAVAILABLE && world.Receipt == WK_KMDF_RECEIPT_NONE && !receiptWrites);
    CHECK(!strcmp(outcome.Message, "Another KMDF installation is present."));
    /* Setup with the box cleared takes no installation it did not record. */
    fresh();
    world.Installed = 1;
    ask(0, 0, 0);
    CHECK(go() == WK_KMDF_DONE && world.Installed && !stages);
}

/* "Upgrade": the new build beside the old, then maintain; a refused or
 * failed install leaves the old one, and no removal runs. */
static void upgradeRun(void)
{
    int code;
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = 1;
    ask(1, 0, 1);
    CHECK(go() == WK_KMDF_DONE && kept() && !strcmp(order, "TS6I3M") && stagedPair);
    for (code = 1; code <= WK_KMDF_X_LAST; ++code) {
        fresh();
        world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
        world.Installed = 1;
        world.Build = 1;
        ask(1, 0, 1);
        force(WK_KMDF_RUN_INSTALL, code);
        CHECK(go() == WK_KMDF_FAILED);
        CHECK(world.Receipt == WK_KMDF_RECEIPT_UPGRADE && world.Installed && world.Build == 1);
        CHECK(!runs[WK_KMDF_RUN_REMOVE] && !runs[WK_KMDF_RUN_MAINTAIN] && receiptWrites == 1);
        if (code == WK_KMDF_X_GUARD || code == WK_KMDF_X_ROUTE_MALFORMED || code == WK_KMDF_X_PROCESSORS)
            CHECK(!strcmp(outcome.Message, unchangedText(code)));
    }
    /* The mark Setup makes before it commits the kit's version: a run cut
     * right after it finds the kit current and still installs the build. */
    {
        static const int from[] = { WK_KMDF_RECEIPT_ADOPT, WK_KMDF_RECEIPT_INSTALLED };
        static const int stay[] = { WK_KMDF_RECEIPT_WANTED, WK_KMDF_RECEIPT_INSTALL, WK_KMDF_RECEIPT_REMOVING, WK_KMDF_RECEIPT_RESTART,
                                    WK_KMDF_RECEIPT_UPGRADE, WK_KMDF_RECEIPT_OTHER };
        for (code = 0; code < 2; ++code) {
            fresh();
            world.Receipt = from[code];
            world.Installed = 1;
            world.Build = 1;
            CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK && world.Receipt == WK_KMDF_RECEIPT_UPGRADE);
            boot();
            ask(1, 0, 0);
            CHECK(go() == WK_KMDF_DONE && kept() && !strcmp(order, "TSI3M"));
        }
        for (code = 0; code < 6; ++code) {
            fresh();
            world.Receipt = stay[code];
            CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK && world.Receipt == stay[code] && !receiptWrites);
        }
        /* No receipt: the choice alone. The next run, its box ticked by it,
         * installs the build, or this kit's over one laid by hand. */
        for (code = 0; code < 2; ++code) {
            fresh();
            world.Installed = code;
            world.Build = 1;
            CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK && world.Receipt == WK_KMDF_RECEIPT_WANTED);
            CHECK(WkKmdfReceiptKeeps(world.Receipt));
            boot();
            ask(1, 0, 0);
            CHECK(go() == WK_KMDF_DONE && kept() && world.Build == newBuild);
        }
        /* It claims nothing: another's installation is not Uninstall's to
         * remove, and the choice goes with the answer, the box cleared or
         * Uninstall. */
        for (code = 0; code < 6; ++code) {
            int mode = code % 3;
            /* Nor does an install written down before its helper ran. */
            fresh();
            world.Other = 1;
            world.Receipt = code < 3 ? WK_KMDF_RECEIPT_WANTED : WK_KMDF_RECEIPT_INSTALL;
            ask(mode == 0, mode == 2, 0);
            CHECK(go() == (mode ? WK_KMDF_DONE : WK_KMDF_UNAVAILABLE));
            CHECK(world.Receipt == WK_KMDF_RECEIPT_NONE && !runs[WK_KMDF_RUN_REMOVE]);
        }
        fresh();
        world.Installed = 1;
        world.Receipt = WK_KMDF_RECEIPT_WANTED;
        ask(0, 0, 0);
        CHECK(go() == WK_KMDF_DONE && world.Installed && world.Receipt == WK_KMDF_RECEIPT_NONE);
        /* A resumed first install that is refused: the receipt stays with
         * what was begun, so that clearing the box then undoes it, also when
         * the helper finished it before it refused an upgrade. */
        for (code = 0; code < 4; ++code) {
            fresh();
            world.Pending = P_INSTALL;
            world.Receipt = code & 1 ? WK_KMDF_RECEIPT_WANTED : WK_KMDF_RECEIPT_INSTALL;
            ask(1, 0, 0);
            force(WK_KMDF_RUN_INSTALL, code & 2 ? WK_KMDF_X_ROUTE : WK_KMDF_X_GUARD);
            CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_INSTALL);
            boot();
            if (code & 2) {
                world.Pending = P_NONE;
                world.Installed = 1;
            }
            ask(0, 0, 0);
            CHECK(go() == WK_KMDF_DONE && removed());
        }
        ask(1, 0, 1);
        fresh();
        receiptReadFails = 1;
        CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_FAIL);
        fresh();
        world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
        receiptWriteFails = 1;
        CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_FAIL);
        ask(1, 0, 1);
    }
    /* maintain's restart answer leaves the old build to the next run. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = 1;
    force(WK_KMDF_RUN_MAINTAIN, WKWDFX_LOCKED);
    CHECK(go() == WK_KMDF_RESTART && world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
    /* WKWDFX_DEFERRED: the new build is selected, installed stays. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = 1;
    force(WK_KMDF_RUN_MAINTAIN, WK_KMDF_X_DEFERRED);
    CHECK(go() == WK_KMDF_RESTART && world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
    CHECK(!strcmp(outcome.Message, "Restart Windows, then run Setup again to retire the earlier KMDF build."));
    CHECK(!runs[WK_KMDF_RUN_REMOVE]);
    /* The next run after the restart, a maintenance run, retires the
     * earlier build. */
    boot();
    ask(1, 0, 0);
    CHECK(world.Old && go() == WK_KMDF_DONE && !world.Old && !strcmp(order, "TS6I3M"));
    CHECK(world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = 1;
    ask(1, 0, 1);
    force(WK_KMDF_RUN_MAINTAIN, WK_KMDF_X_GUARD);
    CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
    /* A pending route the publisher refuses, reported by status: nothing
     * more is run, the receipt stays, HOSTCTL named. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = newBuild;
    ask(1, 0, 0);
    force(WK_KMDF_RUN_STATUS, WK_KMDF_X_ROUTE_MALFORMED);
    CHECK(go() == WK_KMDF_FAILED && !receiptWrites && !strcmp(order, "TS"));
    CHECK(!strcmp(outcome.Message, unchangedText(WK_KMDF_X_ROUTE_MALFORMED)));
    /* The same build in maintenance: status alone when nothing earlier is
     * left (a host that started before the route key would refuse a needless
     * maintain), else the upgrade finished and the earlier build retired. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = newBuild;
    ask(1, 0, 0);
    force(WK_KMDF_RUN_MAINTAIN, WK_KMDF_X_GUARD);
    CHECK(go() == WK_KMDF_DONE && !strcmp(order, "TS") && !receiptWrites);
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = newBuild;
    world.Old = 1;
    ask(1, 0, 0);
    CHECK(go() == WK_KMDF_DONE && !strcmp(order, "TS6I3M") && !world.Old);
    CHECK(!runs[WK_KMDF_RUN_REMOVE] && world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
    /* An upgrade cut before its commit point, its retry then refused (a
     * route change queued meanwhile): the earlier build is installed still,
     * the upgrade owed. */
    for (code = 0; code < 3; ++code) {
        static const int refusals[] = { WKWDFX_ROUTE, WKWDFX_OWNERSHIP, WKWDFX_USAGE };
        fresh();
        world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
        world.Installed = 1;
        world.Build = 1;
        world.Pending = P_UPGRADE;
        ask(1, 0, 0);
        force(WK_KMDF_RUN_INSTALL, refusals[code]);
        go();
        CHECK(outcome.Result == WK_KMDF_FAILED);
        CHECK(world.Receipt == WK_KMDF_RECEIPT_UPGRADE && !strcmp(order, "TS6I"));
        CHECK(outcome.Message && !strcmp(outcome.Message,
              "The KMDF upgrade could not be finished. Run Setup again to retry."));
        /* The attempt undone and the run cut before it was repeated: the
         * earlier build stands alone, and the next run upgrades it. */
        boot();
        world.Pending = P_NONE;
        world.Build = 1;
        CHECK(go() == WK_KMDF_DONE && kept() && world.Build == newBuild);
    }
    /* The new build selected, the earlier one's retirement failing: said as
     * that; the upgrade stays owed, the media's build may be a later one. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = newBuild;
    world.Pending = P_UPGRADE_AFTER;
    ask(1, 0, 0);
    force(WK_KMDF_RUN_INSTALL, WKWDFX_WRITE);
    CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_UPGRADE && !strcmp(order, "TS6I"));
    CHECK(outcome.Message && !strcmp(outcome.Message, "The KMDF upgrade could not be finished. Run Setup again to retry."));
    /* A first install done but its receipt not yet written, then the kit
     * refreshed: its build is not the kit's any more. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALL;
    world.Installed = 1;
    world.Build = 1;
    CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK);
    ask(1, 0, 0);
    CHECK(go() == WK_KMDF_DONE && kept() && world.Build == newBuild);
    /* An upgrade with the box cleared is a removal before any install. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    world.Installed = 1;
    world.Build = 1;
    ask(0, 0, 1);
    CHECK(go() == WK_KMDF_DONE && removed() && !runs[WK_KMDF_RUN_INSTALL] && !stagedPair);
}

/* "Removal" with every exit code; Uninstall from every receipt. */
static void removalMarks(void)
{
    static const int before[] = { WK_KMDF_RECEIPT_NONE, WK_KMDF_RECEIPT_WANTED, WK_KMDF_RECEIPT_INSTALL,
        WK_KMDF_RECEIPT_ADOPT, WK_KMDF_RECEIPT_INSTALLED, WK_KMDF_RECEIPT_UPGRADE, WK_KMDF_RECEIPT_REMOVING,
        WK_KMDF_RECEIPT_RESTART };
    static const int after[] = { WK_KMDF_RECEIPT_NONE, WK_KMDF_RECEIPT_WANTED, WK_KMDF_RECEIPT_REMOVING,
        WK_KMDF_RECEIPT_REMOVING, WK_KMDF_RECEIPT_REMOVING, WK_KMDF_RECEIPT_REMOVING, WK_KMDF_RECEIPT_REMOVING,
        WK_KMDF_RECEIPT_RESTART };
    unsigned i;
    for (i = 0; i < sizeof(before) / sizeof(before[0]); ++i) {
        fresh();
        world.Receipt = before[i];
        CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_OK && world.Receipt == after[i]);
        CHECK(WkKmdfReceiptKeeps(before[i]) == (before[i] != WK_KMDF_RECEIPT_NONE &&
              before[i] != WK_KMDF_RECEIPT_REMOVING && before[i] != WK_KMDF_RECEIPT_RESTART));
    }
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
    receiptWriteFails = 1;
    CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_FAIL);
    receiptWriteFails = 0;
    receiptReadFails = 1;
    CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_FAIL);
    receiptReadFails = 0;
}

static void removalRun(void)
{
    int code, from, uninstall;
    for (code = 0; code <= WK_KMDF_X_LAST; ++code) {
        fresh();
        world.Receipt = WK_KMDF_RECEIPT_INSTALLED;
        world.Installed = 1;
        world.Build = newBuild;
        ask(0, 1, 0);
        force(WK_KMDF_RUN_REMOVE, code);
        /* The status of a ledger newer than the helper. */
        if (code == WKWDFX_OWNERSHIP) force(WK_KMDF_RUN_STATUS, WKWDFX_STATUS_DAMAGED);
        go();
        if (code == WKWDFX_OK) {
            CHECK(outcome.Result == WK_KMDF_DONE && removed());
        } else if (code == WKWDFX_LOCKED) {
            CHECK(outcome.Result == WK_KMDF_RESTART && world.Receipt == WK_KMDF_RECEIPT_RESTART);
            CHECK(!strcmp(outcome.Message, "Restart Windows, then run Setup or Uninstall again to finish removing the KMDF framework."));
            /* After the restart the second Uninstall finishes. */
            boot();
            CHECK(go() == WK_KMDF_DONE && removed());
        } else if (code == WK_KMDF_X_GUARD || code == WK_KMDF_X_ROUTE_MALFORMED ||
                   code == WK_KMDF_X_PROCESSORS) {
            /* Not a restart: the receipt is back as it was. */
            CHECK(outcome.Result == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_INSTALLED);
            CHECK(!strcmp(outcome.Message, unchangedText(code)));
        } else if (code == WKWDFX_OWNERSHIP) {
            /* The carried helper refuses a newer ledger and changes nothing. */
            CHECK(outcome.Result == WK_KMDF_FAILED && world.Installed && world.Receipt == WK_KMDF_RECEIPT_REMOVING);
            CHECK(outcome.Message && !strcmp(outcome.Message, "Run the newer Setup again, then retry."));
            CHECK(runs[WK_KMDF_RUN_REMOVE] == 1 && runs[WK_KMDF_RUN_STATUS] == 1);
        } else {
            CHECK(outcome.Result == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_REMOVING);
        }
    }
    for (uninstall = 0; uninstall < 2; ++uninstall)
        for (from = WK_KMDF_RECEIPT_INSTALL; from <= WK_KMDF_RECEIPT_OTHER; ++from) {
            if (from == WK_KMDF_RECEIPT_WANTED && !uninstall) continue; /* no claim: upgrades() */
            fresh();
            world.Receipt = from;
            world.Installed = 1;
            world.Build = newBuild;
            ask(0, uninstall, 0);
            CHECK(go() == WK_KMDF_DONE && removed());
            CHECK(runs[WK_KMDF_RUN_REMOVE] == 1 && !runs[WK_KMDF_RUN_INSTALL]);
        }
    /* Another kit owns the framework, whatever receipt this one holds: Setup
     * cut off before the helper ran, then the box cleared (its mark before
     * the kit's version included) or Uninstall. The receipt goes, the other
     * kit's framework stays, and the next run has nothing to fail on. */
    for (uninstall = 0; uninstall < 2; ++uninstall)
        for (from = WK_KMDF_RECEIPT_WANTED; from >= WK_KMDF_RECEIPT_INSTALL; --from) {
            fresh();
            world.Receipt = from;
            world.Other = 1;
            world.Installed = 1;
            CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_OK);
            boot();
            ask(0, uninstall, 0);
            /* A run that stops at the status keeps the receipt for the next. */
            force(WK_KMDF_RUN_STATUS, WK_KMDF_X_LAST);
            if (from != WK_KMDF_RECEIPT_WANTED)
                CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_REMOVING && world.Installed);
            else
                forcedSet[WK_KMDF_RUN_STATUS] = 0;
            CHECK(go() == WK_KMDF_DONE && world.Receipt == WK_KMDF_RECEIPT_NONE && world.Installed);
            CHECK(!runs[WK_KMDF_RUN_INSTALL]);
            CHECK(go() == WK_KMDF_DONE && world.Installed);
        }
    /* A resumed install the guard refused leaves the choice over what was
     * begun: an upgrade that clears the box removes that. */
    fresh();
    world.Pending = P_INSTALL;
    world.Receipt = WK_KMDF_RECEIPT_WANTED;
    CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_OK);
    boot();
    ask(0, 0, 1);
    CHECK(go() == WK_KMDF_DONE && removed());
    /* One laid by hand in the kit's folder and never adopted stays, a newer
     * build published beside its first included. */
    for (code = 0; code < 3; ++code) {
        fresh();
        world.Installed = 1;
        world.Pending = code == 1 ? P_UPGRADE : code == 2 ? P_UPGRADE_AFTER : P_NONE;
        world.Receipt = WK_KMDF_RECEIPT_WANTED;
        CHECK(WkKmdfMarkRemoval(&ops) == WK_KMDF_OK);
        boot();
        ask(0, 0, 1);
        CHECK(go() == WK_KMDF_DONE && world.Installed && !runs[WK_KMDF_RUN_REMOVE] &&
              world.Receipt == WK_KMDF_RECEIPT_NONE);
    }
    /* Uninstall with no receipt removes this kit folder's installation, and
     * leaves another owner's and an absent one alone. */
    fresh();
    world.Installed = 1;
    ask(0, 1, 0);
    CHECK(go() == WK_KMDF_DONE && removed());
    fresh();
    world.Other = 1;
    world.Installed = 1;
    CHECK(go() == WK_KMDF_DONE && world.Installed && !runs[WK_KMDF_RUN_REMOVE]);
    fresh();
    CHECK(go() == WK_KMDF_DONE && !runs[WK_KMDF_RUN_REMOVE] && !receiptWrites);
}

/* "Recovery by operation": each pending kind, keep and remove. */
static void recovery(void)
{
    static const int pending[] = { P_INSTALL, P_UPGRADE, P_UPGRADE_AFTER, P_REMOVAL };
    static const int receipts[] = {
        WK_KMDF_RECEIPT_NONE, WK_KMDF_RECEIPT_INSTALL, WK_KMDF_RECEIPT_INSTALLED, WK_KMDF_RECEIPT_REMOVING,
        WK_KMDF_RECEIPT_RESTART, WK_KMDF_RECEIPT_ADOPT, WK_KMDF_RECEIPT_OTHER
    };
    unsigned i, j;
    int mode;
    for (i = 0; i < sizeof(pending) / sizeof(pending[0]); ++i)
        for (j = 0; j < sizeof(receipts) / sizeof(receipts[0]); ++j)
            for (mode = 0; mode < 3; ++mode) {
                /* An installed receipt too: an upgrade cut off before or after
                 * its commit point leaves one, and only status tells. */
                fresh();
                world.Pending = pending[i];
                world.Installed = pending[i] != P_INSTALL;
                world.Build = 1;
                world.Receipt = receipts[j];
                ask(mode == 0, mode == 2, 0);
                go();
                if (mode == 0) {
                    CHECK(outcome.Result == WK_KMDF_DONE && kept());
                    CHECK(runs[WK_KMDF_RUN_STATUS] == 1 && runs[WK_KMDF_RUN_INSTALL] == 1);
                    CHECK(runs[WK_KMDF_RUN_REMOVE] == (pending[i] == P_REMOVAL));
                } else if (mode == 1 && receipts[j] == WK_KMDF_RECEIPT_NONE) {
                    /* Setup with the box cleared takes nothing unrecorded. */
                    CHECK(outcome.Result == WK_KMDF_DONE && !stages);
                } else {
                    CHECK(outcome.Result == WK_KMDF_DONE && removed());
                    CHECK(runs[WK_KMDF_RUN_REMOVE] == 1 && !runs[WK_KMDF_RUN_INSTALL]);
                }
            }
    /* Status codes the keep side cannot act on. */
    fresh();
    world.Receipt = WK_KMDF_RECEIPT_INSTALL;
    world.Damaged = 1;
    ask(1, 0, 0);
    CHECK(go() == WK_KMDF_FAILED && world.Receipt == WK_KMDF_RECEIPT_INSTALL && !runs[WK_KMDF_RUN_REMOVE]);
}

/* Each run cut off at each step, then run again until it ends: it always
 * ends where an uninterrupted run does. */
static void interrupted(void)
{
    static const struct { int Keep, Uninstall, Upgrade, Receipt, Installed, Build; } scenes[] = {
        { 1, 0, 0, WK_KMDF_RECEIPT_NONE, 0, 0 },
        { 1, 0, 0, WK_KMDF_RECEIPT_NONE, 1, 2 },
        { 1, 0, 1, WK_KMDF_RECEIPT_NONE, 1, 1 },
        { 1, 0, 1, WK_KMDF_RECEIPT_NONE, 0, 0 },
        { 1, 0, 1, WK_KMDF_RECEIPT_INSTALLED, 1, 1 },
        { 0, 0, 0, WK_KMDF_RECEIPT_INSTALLED, 1, 2 },
        { 0, 0, 1, WK_KMDF_RECEIPT_INSTALLED, 1, 1 },
        { 0, 1, 0, WK_KMDF_RECEIPT_INSTALLED, 1, 2 },
        { 0, 1, 0, WK_KMDF_RECEIPT_NONE, 1, 2 }
    };
    unsigned s;
    int at, again, total;
    for (s = 0; s < sizeof(scenes) / sizeof(scenes[0]); ++s) {
        /* The steps of an uninterrupted run. */
        fresh();
        world.Receipt = scenes[s].Receipt;
        world.Installed = scenes[s].Installed;
        world.Build = scenes[s].Build;
        ask(scenes[s].Keep, scenes[s].Uninstall, scenes[s].Upgrade);
        if (scenes[s].Upgrade && scenes[s].Keep) CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK);
        cutAt = 1000;
        go();
        total = steps;
        CHECK(outcome.Result == WK_KMDF_DONE && (scenes[s].Keep ? kept() : removed()));
        for (at = 1; at <= total; ++at) {
            fresh();
            world.Receipt = scenes[s].Receipt;
            world.Installed = scenes[s].Installed;
            world.Build = scenes[s].Build;
            ask(scenes[s].Keep, scenes[s].Uninstall, scenes[s].Upgrade);
            if (scenes[s].Upgrade && scenes[s].Keep) CHECK(WkKmdfMarkUpgrade(&ops) == WK_KMDF_OK);
            steps = 0;
            cutAt = at;
            go();
            /* The kit's version is committed: the next runs see no upgrade. */
            ask(scenes[s].Keep, scenes[s].Uninstall, 0);
            for (again = 0; again < 3; ++again) {
                boot();
                if (go() == WK_KMDF_DONE) break;
            }
            CHECK(outcome.Result == WK_KMDF_DONE);
            if (scenes[s].Keep) {
                CHECK(kept());
            } else if (!scenes[s].Uninstall && scenes[s].Receipt == WK_KMDF_RECEIPT_NONE) {
                CHECK(world.Installed);
            } else {
                CHECK(removed());
            }
        }
    }
}

/* The private folder's maker: its answers in order, then success. */
static long makeAnswers[20];
static unsigned makeCount, makeCalls;
static char makePaths[20][64];

static long makeOne(void *context, const char *path)
{
    (void)context;
    if (makeCalls < 20) strcpy(makePaths[makeCalls], path);
    return makeCalls < makeCount ? makeAnswers[makeCalls++] : (++makeCalls, 0L);
}

/* The staging helpers: the held folders, the plain-file and plain-folder
 * tests, the private folder's name and its retries, the native path. */
static void helpers(void)
{
    unsigned lengths[8], i;
    char path[64], native[64], line[64], detail[600];
    CHECK(WkKmdfHeldFolders("C:\\WINNT", lengths, 8) == 2 && lengths[0] == 3 && lengths[1] == 8);
    CHECK(WkKmdfHeldFolders("d:\\NT\\SYS", lengths, 8) == 3 && lengths[1] == 5 && lengths[2] == 9);
    CHECK(WkKmdfHeldFolders("C:\\", lengths, 8) == 1 && lengths[0] == 3);
    CHECK(WkKmdfHeldFolders("C:\\NT\\SYS", lengths, 2) == 0);
    CHECK(WkKmdfHeldFolders("C:\\NT\\", lengths, 8) == 0);
    CHECK(WkKmdfHeldFolders("C:\\NT\\\\SYS", lengths, 8) == 0);
    CHECK(WkKmdfHeldFolders("\\\\SERVER\\NT", lengths, 8) == 0);
    CHECK(WkKmdfHeldFolders("1:\\NT", lengths, 8) == 0 && WkKmdfHeldFolders("C:NT", lengths, 8) == 0);
    CHECK(WkKmdfPlainFolder(0x10UL) && !WkKmdfPlainFolder(0x410UL) && !WkKmdfPlainFolder(0x20UL));
    CHECK(WkKmdfPlainFile(0x20UL, 0, 16384, 16384) && !WkKmdfPlainFile(0x20UL, 0, 16385, 16384));
    CHECK(!WkKmdfPlainFile(0x20UL, 1, 0, 16384) && !WkKmdfPlainFile(0x10UL, 0, 1, 16384));
    CHECK(!WkKmdfPlainFile(0x400UL, 0, 1, 16384));
    /* Only a name taken is tried again, with the next number. */
    makeCount = makeCalls = 0;
    CHECK(WkKmdfMakeStage("C:\\WINNT", 0xABCDEUL, path, sizeof(path), makeOne, NULL) == 0);
    CHECK(makeCalls == 1 && !strcmp(path, "C:\\WINNT\\KMSABCDE.STG"));
    makeCount = 2;
    makeCalls = 0;
    makeAnswers[0] = makeAnswers[1] = WK_KMDF_NAME_COLLISION;
    CHECK(WkKmdfMakeStage("C:\\WINNT", 0xFFFFFUL, path, sizeof(path), makeOne, NULL) == 0);
    CHECK(makeCalls == 3 && !strcmp(makePaths[1], "C:\\WINNT\\KMS00000.STG"));
    CHECK(!strcmp(path, "C:\\WINNT\\KMS00001.STG"));
    makeCount = 1;
    makeCalls = 0;
    makeAnswers[0] = (long)0xC0000022L;
    CHECK(WkKmdfMakeStage("C:\\WINNT", 1, path, sizeof(path), makeOne, NULL) == (long)0xC0000022L);
    CHECK(makeCalls == 1);
    makeCount = 20;
    makeCalls = 0;
    for (i = 0; i < 20; ++i) makeAnswers[i] = WK_KMDF_NAME_COLLISION;
    CHECK(WkKmdfMakeStage("C:\\WINNT", 1, path, sizeof(path), makeOne, NULL) == WK_KMDF_NAME_COLLISION);
    CHECK(makeCalls == 16);
    makeCalls = 0;
    CHECK(WkKmdfMakeStage("C:\\WINNT", 1, path, 21, makeOne, NULL) == -1 && !makeCalls);
    CHECK(WkKmdfMakeStage("C:\\WINNT", 1, path, 22, makeOne, NULL) != -1);
    /* NT 3.x has no \??\ directory. */
    CHECK(WkKmdfNativePath(0x03330003UL, "C:\\WINNT", native, sizeof(native)));
    CHECK(!strcmp(native, "\\DosDevices\\C:\\WINNT"));
    CHECK(WkKmdfNativePath(0x05650004UL, "C:\\WINNT", native, sizeof(native)));
    CHECK(!strcmp(native, "\\??\\C:\\WINNT"));
    CHECK(!WkKmdfNativePath(0x03330003UL, "C:\\WINNT", native, 20));
    CHECK(WkKmdfNativePath(0x03330003UL, "C:\\WINNT", native, 21));
    /* A detail longer than the line is cut, the line's end kept. */
    memset(line, '#', sizeof(line));
    memset(detail, 'd', sizeof(detail));
    detail[sizeof(detail) - 1] = 0;
    CHECK(WkKmdfLogText(line, 40, "run", detail, " status=1\r\n") == 39 && line[40] == '#');
    CHECK(!strcmp(line, "kmdf step=run detail=ddddddd status=1\r\n"));
    CHECK(WkKmdfLogText(line, 40, "run", "x", " status=1\r\n") == 33);
    CHECK(!strcmp(line, "kmdf step=run detail=x status=1\r\n"));
    CHECK(WkKmdfLogText(line, 40, "run", NULL, " status=1\r\n") == 32);
    CHECK(WkKmdfLogText(line, 33, "run", detail, " status=1\r\n") == 32 && !WkKmdfLogText(line, 32, "run", detail, " status=1\r\n"));
}

static const struct { const char *Name; void (*Run)(void); } cases[] = {
    { "helpers", helpers },
    { "exit-codes", exitCodes },
    { "receipt-text", receiptText },
    { "availability", availability },
    { "digests", digests },
    { "trust", trustCodes },
    { "fresh-install", freshInstall },
    { "adoption", adoption },
    { "upgrade", upgradeRun },
    { "removal-marks", removalMarks },
    { "removal", removalRun },
    { "recovery", recovery },
    { "interrupted", interrupted },
};

int main(int argc, char **argv)
{
    unsigned i;
    for (i = 0; i < 32; ++i) {
        goodHelper[i] = (unsigned char)(i * 7 + 1);
        goodMetadata[i] = (unsigned char)(i * 11 + 3);
    }
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (argc > 1 && strcmp(argv[1], cases[i].Name)) continue;
        current = cases[i].Name;
        cases[i].Run();
    }
    if (failures) return 1;
    if (argc == 1) printf("kmdfnt3_wizard_test: %u cases passed\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
    return 0;
}
