/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Host test of the portable part of DESKTOP Setup's KMDF file claims
 * (qa/wkwdfx/wkclaim.c, design record 0100, section 3).
 */
#include <stdio.h>
#include <string.h>
#include "wkwdfx/wkclaim.h"

static int checks, failures;

#define CHECK(cond, what) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)

#define DELETE_RIGHT 0x00010000UL
#define WRITE_DAC 0x00040000UL
#define GENERIC_ALL 0x10000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_READ 0x00120089UL     /* FILE_GENERIC_READ */
#define FILE_EXECUTE 0x001200A0UL  /* FILE_GENERIC_EXECUTE */
#define FILE_CHANGE 0x001301BFUL   /* "Change" (RWXD) */
#define FILE_FULL 0x001F01FFUL     /* "Full Control" */
#define ADD_FILE 0x0002UL
#define DELETE_CHILD 0x0040UL

static WkclaimRecord sample(void)
{
    WkclaimRecord r;
    unsigned i;

    memset(&r, 0, sizeof(r));
    r.state = WKCLAIM_PUBLISHED;
    for (i = 0; i < 32; ++i)
        r.digest[i] = (unsigned char)(i * 7 + 1);
    r.id.volume = 0x0C6B6B34UL;
    r.id.index_high = 1;
    r.id.index_low = 0x2345UL;
    r.id.size_low = 512;
    strcpy(r.staged, "C:\\WWK\\KMDFSTG.1\\KMDF-NOTICE.TXT");
    strcpy(r.target, "C:\\WWK\\KMDF-NOTICE.TXT");
    return r;
}

static void test_record(void)
{
    WkclaimRecord r = sample(), back;
    unsigned char data[WKCLAIM_SIZE];

    WkclaimEncode(&r, data);
    CHECK(WkclaimDecode(&back, data, sizeof(data)), "a record decodes");
    CHECK(!memcmp(&back.id, &r.id, sizeof(r.id)) && !memcmp(back.digest, r.digest, 32) &&
          back.state == r.state && !strcmp(back.staged, r.staged) && !strcmp(back.target, r.target),
          "a record keeps every field");
    CHECK(!WkclaimDecode(&back, data, sizeof(data) - 1), "a short record is refused");
    data[0] = 'X';
    CHECK(!WkclaimDecode(&back, data, sizeof(data)), "a record without its magic is refused");
    WkclaimEncode(&r, data);
    data[4] = WKCLAIM_WITHDRAWN;
    CHECK(WkclaimDecode(&back, data, sizeof(data)) && back.state == WKCLAIM_WITHDRAWN, "a withdrawn claim is read");
    data[4] = 4;
    CHECK(!WkclaimDecode(&back, data, sizeof(data)), "an unknown state is refused");
    WkclaimEncode(&r, data);
    memset(data + 4 + 4 + 32 + 20, 'A', WKCLAIM_PATH);
    CHECK(!WkclaimDecode(&back, data, sizeof(data)), "a staged path without its end is refused");
    WkclaimEncode(&r, data);
    data[4 + 4 + 32 + 20 + WKCLAIM_PATH] = 0;
    CHECK(!WkclaimDecode(&back, data, sizeof(data)), "an empty target is refused");
}

static void test_paths(void)
{
    CHECK(WkclaimName("KMDF-NOTICE.TXT") && WkclaimName("WDF-LICENSE.RTF"), "file names are claim names");
    CHECK(!WkclaimName("") && !WkclaimName("a\\b") && !WkclaimName("a b") &&
          !WkclaimName("0123456789012345678901234567890123"), "bad claim names are refused");
    CHECK(WkclaimUnder("C:\\WWK\\KMDF-NOTICE.TXT", "C:\\WWK"), "a file in the kit folder");
    CHECK(WkclaimUnder("c:\\wwk\\KMDFSTG.1\\X.TXT", "C:\\WWK"), "the root compares without case");
    CHECK(WkclaimUnder("\\\\srv\\share\\kit\\X.TXT", "\\\\srv\\share\\kit"), "a network kit folder");
    CHECK(!WkclaimUnder("C:\\WWK", "C:\\WWK"), "the root itself is not below it");
    CHECK(!WkclaimUnder("C:\\WWKX\\A.TXT", "C:\\WWK"), "a sibling with the same prefix is not below");
    CHECK(!WkclaimUnder("C:\\WWK\\..\\WINNT\\A.DLL", "C:\\WWK"), "a .. component is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\.\\A.TXT", "C:\\WWK"), "a . component is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\.. \\WINNT\\A.DLL", "C:\\WWK"), "a .. with a trailing space is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\...\\WINNT\\A.DLL", "C:\\WWK"), "an all-dot component is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\A.", "C:\\WWK"), "a trailing dot is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\A ", "C:\\WWK"), "a trailing space is refused");
    CHECK(WkclaimUnder("C:\\WWK\\.A\\B C.TXT", "C:\\WWK"), "inner dots and spaces are names");
    CHECK(!WkclaimUnder("C:\\WWK\\A.TXT:x", "C:\\WWK"), "a stream name is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\A/B.TXT", "C:\\WWK"), "a forward slash is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\\\A.TXT", "C:\\WWK"), "an empty component is refused");
    CHECK(!WkclaimUnder("C:\\WWK\\A*.TXT", "C:\\WWK"), "a wildcard is refused");
    CHECK(!WkclaimUnder("C:\\A.TXT", "C:\\"), "a drive root is no kit folder");
    CHECK(!WkclaimUnder("WWK\\A.TXT", "WWK"), "a relative root is refused");
}

static void test_judge(void)
{
    WkclaimRecord r = sample();
    WkclaimIdentity same = r.id, other = r.id;
    unsigned char digest[32], changed[32];

    memcpy(digest, r.digest, 32);
    memcpy(changed, r.digest, 32);
    changed[31] ^= 1;
    CHECK(WkclaimJudge(&r, WKCLAIM_ABSENT, NULL, 0, NULL) == WKCLAIM_GONE, "a missing file is gone");
    CHECK(WkclaimJudge(&r, WKCLAIM_LOCKED, NULL, 0, NULL) == WKCLAIM_RETRY,
          "a locked file keeps its claim");
    CHECK(WkclaimJudge(&r, WKCLAIM_FAILED, NULL, 0, NULL) == WKCLAIM_RETRY,
          "a file that cannot be opened keeps its claim");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &same, 0x20, digest) == WKCLAIM_DELETE,
          "the file Setup published is deleted");
    other.index_low ^= 0x10;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, digest) == WKCLAIM_FOREIGN,
          "a byte-identical replacement (same size, same digest, another file) is left");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, changed) == WKCLAIM_FOREIGN,
          "a same-size replacement is left");
    r.state = WKCLAIM_STAGED;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, digest) == WKCLAIM_AMBIGUOUS,
          "a staged claim's bytes under another identity (a FAT rename) are kept with the claim");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, changed) == WKCLAIM_FOREIGN,
          "a staged claim's other bytes under another identity are left");
    r.state = WKCLAIM_WITHDRAWN;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, digest) == WKCLAIM_FOREIGN,
          "a withdrawn claim is its staged file's alone");
    r.state = WKCLAIM_PUBLISHED;
    other = r.id;
    other.volume ^= 1;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, digest) == WKCLAIM_FOREIGN,
          "a file on another volume is left");
    other = r.id;
    other.size_low += 1;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &other, 0x20, digest) == WKCLAIM_FOREIGN,
          "a file of another size is left");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &same, 0x20, changed) == WKCLAIM_FOREIGN,
          "the published file written over in place is left");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &same, 0x20, NULL) == WKCLAIM_RETRY,
          "a file that cannot be read keeps its claim");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &same, 0x10, digest) == WKCLAIM_FOREIGN,
          "a folder at the path is left");
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &same, 0x400, digest) == WKCLAIM_FOREIGN,
          "a reparse point at the path is left");
}

static void test_trust(void)
{
    WktrustAce admin_only[2] = {{WKTRUST_ALLOWED, 0, FILE_FULL, 1}, {WKTRUST_ALLOWED, 0, FILE_FULL, 1}};
    WktrustAce everyone_read[2] = {{WKTRUST_ALLOWED, 0, FILE_FULL, 1},
                                   {WKTRUST_ALLOWED, 0, FILE_READ | FILE_EXECUTE, 0}};
    WktrustAce everyone_change[2] = {{WKTRUST_ALLOWED, 0, FILE_FULL, 1},
                                     {WKTRUST_ALLOWED, 0, FILE_CHANGE, 0}};
    WktrustAce everyone_full[1] = {{WKTRUST_ALLOWED, 0, FILE_FULL, 0}};
    WktrustAce inherit_only[1] = {{WKTRUST_ALLOWED, WKTRUST_INHERIT_ONLY, FILE_FULL, 0}};
    WktrustAce denied[1] = {{1, 0, FILE_FULL, 0}};
    WktrustAce generic_write[1] = {{WKTRUST_ALLOWED, 0, GENERIC_WRITE, 0}};
    WktrustAce add_file[1] = {{WKTRUST_ALLOWED, 0, ADD_FILE, 0}};
    WktrustAce write_dac[1] = {{WKTRUST_ALLOWED, 0, WRITE_DAC, 0}};
    WktrustAce generic_all[1] = {{WKTRUST_ALLOWED, 0, GENERIC_ALL, 0}};
    WktrustAce key_set[1] = {{WKTRUST_ALLOWED, 0, 0x0002UL, 0}};
    WktrustAce key_read[1] = {{WKTRUST_ALLOWED, 0, 0x00020019UL, 0}};

    CHECK(!WktrustOpen(WKTRUST_FILE, 1, 1, admin_only, 2), "administrators only: closed");
    CHECK(!WktrustOpen(WKTRUST_FILE, 1, 1, everyone_read, 2), "everyone may read: closed");
    CHECK(WktrustOpen(WKTRUST_FILE, 1, 1, everyone_change, 2), "everyone may change a file: open");
    CHECK(WktrustOpen(WKTRUST_EXEC_DIR, 1, 1, everyone_change, 2),
          "everyone may add files to a program folder: open");
    CHECK(!WktrustOpen(WKTRUST_ANCESTOR, 1, 1, everyone_read, 2), "a readable folder above: closed");
    CHECK(WktrustOpen(WKTRUST_ANCESTOR, 1, 1, everyone_full, 1),
          "everyone may delete children of a folder above (NT 4.0 drive root): open");
    CHECK(WktrustOpen(WKTRUST_ANCESTOR, 1, 1, everyone_change, 2),
          "everyone may rename a folder above (Change includes delete): open");
    CHECK(!WktrustOpen(WKTRUST_ANCESTOR, 1, 1, add_file, 1),
          "adding files to a folder above replaces nothing: closed");
    CHECK(WktrustOpen(WKTRUST_EXEC_DIR, 1, 1, add_file, 1),
          "adding files beside programs plants libraries: open");
    CHECK(WktrustOpen(WKTRUST_EXEC_DIR, 1, 1, generic_write, 1), "generic write on a program folder: open");
    CHECK(!WktrustOpen(WKTRUST_ANCESTOR, 1, 1, generic_write, 1),
          "generic write on a folder above deletes no child: closed");
    CHECK(WktrustOpen(WKTRUST_FILE, 1, 1, write_dac, 1), "a user who may rewrite the rights: open");
    CHECK(WktrustOpen(WKTRUST_ANCESTOR, 1, 1, generic_all, 1), "generic all: open");
    CHECK(!WktrustOpen(WKTRUST_FILE, 1, 1, inherit_only, 1), "an inherit-only entry does not apply: closed");
    CHECK(!WktrustOpen(WKTRUST_FILE, 1, 1, denied, 1), "a denying entry grants nothing: closed");
    CHECK(WktrustOpen(WKTRUST_FILE, 0, 1, admin_only, 2), "an owner who is not trusted: open");
    CHECK(WktrustOpen(WKTRUST_FILE, 1, 0, NULL, 0), "no DACL at all: open");
    CHECK(!WktrustOpen(WKTRUST_FILE, 1, 1, NULL, 0), "an empty DACL: closed");
    CHECK(WktrustOpen(WKTRUST_KEY, 1, 1, key_set, 1), "a key whose values others may set: open");
    CHECK(!WktrustOpen(WKTRUST_KEY, 1, 1, key_read, 1), "a key others may only read: closed");
    CHECK((WktrustRights(WKTRUST_FILE) & DELETE_RIGHT) && (WktrustRights(WKTRUST_ANCESTOR) & DELETE_CHILD),
          "the roles' rights include deletion");
}

static void test_own_dirs(void)
{
    WkclaimRecord r = sample();
    WkclaimIdentity other = r.id;

    CHECK(WkclaimSameDirectory(&r.id, &other, 0x10), "plain directory with the claimed identity");
    CHECK(!WkclaimSameDirectory(&r.id, &other, 0x410), "reparse directory is foreign");
    CHECK(!WkclaimSameDirectory(&r.id, &other, 0x20), "a regular file is foreign");
    ++other.index_low;
    CHECK(!WkclaimSameDirectory(&r.id, &other, 0x10), "replacement directory is foreign");
    other = r.id;
    ++other.volume;
    CHECK(!WkclaimSameDirectory(&r.id, &other, 0x10), "another volume is foreign");
}

/* Record 0101, amendment for NT 3.1 to 3.51: 8.3 staged names written, the
 * earlier long forms read. */
static void test_staged_names(void)
{
    char path[WKCLAIM_PATH], longest[WKCLAIM_PATH];

    CHECK(WkclaimStagedPath(path, "C:\\WINWDM\\KMDF\\x86-1\\WDF01000.SYS", WKCLAIM_STAGED_FILE) &&
          !strcmp(path, "C:\\WINWDM\\KMDF\\x86-1\\WDF01000.KNW"), "a file NAME.EXT is staged as NAME.KNW");
    CHECK(WkclaimStagedPath(path, "C:\\WINWDM\\KMDF\\x86-1\\OWN.MET", WKCLAIM_STAGED_FILE) &&
          !strcmp(path, "C:\\WINWDM\\KMDF\\x86-1\\OWN.KNW"), "the manifest's staged name");
    CHECK(WkclaimStagedPath(path, "C:\\WIN.WDM\\NOTICE", WKCLAIM_STAGED_FILE) &&
          !strcmp(path, "C:\\WIN.WDM\\NOTICE.KNW"), "a dot above the final name is not its extension");
    CHECK(WkclaimStagedPath(path, "C:\\WINWDM\\KMDF-NOTICE.TXT", WKCLAIM_STAGED_FILE) &&
          !strcmp(path, "C:\\WINWDM\\KMDF-NOTICE.KNW"), "the notice's staged name");
    CHECK(WkclaimStagedPath(path, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2",
                            WKCLAIM_STAGED_FILE) &&
          !strcmp(path, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2.KNW"),
          "a final name of two dots keeps itself whole");
    CHECK(WkclaimStagedPath(path, "C:\\WINWDM\\KMDF\\x86-1\\WDF01000.SYS", WKCLAIM_EARLIER_FILE) &&
          !strcmp(path, "C:\\WINWDM\\KMDF\\x86-1\\WDF01000.SYS.KMDFNEW"), "the earlier file form");
    CHECK(WkclaimStagedPath(path, "C:\\WINWDM\\KMDF\\x86-1", WKCLAIM_EARLIER_FOLDER) &&
          !strcmp(path, "C:\\WINWDM\\KMDF\\x86-1.WKNEW"), "the earlier folder form");
    CHECK(!WkclaimStagedPath(path, "C:\\WINWDM\\A.KNW", WKCLAIM_STAGED_FILE),
          "a final name with the staged extension has no staged name");
    CHECK(!WkclaimStagedPath(path, "C:\\WINWDM\\", WKCLAIM_STAGED_FILE), "an empty final name");
    memset(longest, 'x', sizeof(longest));
    strcpy(longest, "C:\\");
    longest[3] = 'x';
    longest[WKCLAIM_PATH - 4] = '\0';
    CHECK(!WkclaimStagedPath(path, longest, WKCLAIM_STAGED_FILE), "a staged name that does not fit");
    longest[WKCLAIM_PATH - 5] = '\0';
    CHECK(WkclaimStagedPath(path, longest, WKCLAIM_STAGED_FILE) && strlen(path) == WKCLAIM_PATH - 1,
          "a staged name that just fits");
}

static void test_own_journal(void)
{
    static const char slot[] = "\\Upgrade1", files[] = "\\OwnFiles";
    char path[WKCLAIM_PATH], base[WKCLAIM_PATH];
    size_t limit = sizeof(path) - sizeof(slot) - sizeof(files) + 1;

    CHECK(WkclaimJournalPath(path, "Test\\Claims", slot, files) &&
          !strcmp(path, "Test\\Claims\\Upgrade1\\OwnFiles"), "file claims use the redirected base");
    CHECK(WkclaimJournalPath(path, "Test\\Claims", slot, "") &&
          !strcmp(path, "Test\\Claims\\Upgrade1"), "record uses the same redirected slot");
    memset(base, 'x', sizeof(base));
    base[limit] = '\0';
    CHECK(WkclaimJournalPath(path, base, slot, files) && strlen(path) == sizeof(path) - 1,
          "base, slot, suffix and terminator exactly fit");
    base[limit] = 'x';
    base[limit + 1] = '\0';
    CHECK(!WkclaimJournalPath(path, base, slot, files), "one byte too long including the slot");
}

static void test_boot_claim(void)
{
    static const char root[] = "C:\\WINWDM";
    static const char boot[] = "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS";
    WkclaimRecord r = sample();
    WkclaimIdentity replacement = r.id;

    strcpy(r.target, boot);
    strcpy(r.staged, "c:\\windows\\system32\\drivers\\wkwdfb.knw");
    CHECK(WkclaimOwnPaths(&r, root, boot), "exact system publisher paths can be claimed");
    strcpy(r.staged, "c:\\windows\\system32\\drivers\\wkwdfb.sys.kmdfnew");
    CHECK(WkclaimOwnPaths(&r, root, boot), "and the staged path an earlier release recorded");
    strcpy(r.staged, "c:\\windows\\system32\\drivers\\wkwdfb.sys.knw");
    CHECK(!WkclaimOwnPaths(&r, root, boot), "but no other spelling of a staged path");
    strcpy(r.staged, "c:\\windows\\system32\\drivers\\wkwdfb.sys.kmdfnew");
    CHECK(!WkclaimOwnPaths(&r, root, NULL), "ordinary kit claims cannot reach system drivers");
    ++replacement.index_low;
    CHECK(WkclaimJudge(&r, WKCLAIM_OPENED, &replacement, 0, r.digest) == WKCLAIM_FOREIGN,
          "a replacement publisher survives cleanup");
    CHECK(WkclaimJudge(&r, WKCLAIM_LOCKED, &r.id, 0, NULL) == WKCLAIM_RETRY,
          "a locked publisher keeps its receipt");
    strcpy(r.staged, "C:\\WINDOWS\\System32\\Drivers\\another.sys");
    CHECK(!WkclaimOwnPaths(&r, root, boot), "a receipt cannot name another staged system file");
    strcpy(r.target, r.staged);
    CHECK(!WkclaimOwnPaths(&r, root, boot), "a receipt cannot target another system driver");
    strcpy(r.target, "C:\\WINWDM\\KMDF\\x86-2\\WKWDFB.SYS");
    strcpy(r.staged, "C:\\WINWDM\\KMDF\\x86-2\\WKWDFB.SYS.KMDFNEW");
    CHECK(WkclaimOwnPaths(&r, root, NULL), "ordinary claims stay inside the kit");
    strcpy(r.target, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2");
    strcpy(r.staged, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2.KMDFNEW");
    CHECK(!WkclaimOwnPaths(&r, root, boot), "first-install receipt cannot delete an upgrade file");
    CHECK(WkclaimOwnPaths(&r, root, r.target), "upgrade receipt authorizes its exact system paths");
    strcpy(r.staged, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2.KNW");
    CHECK(WkclaimOwnPaths(&r, root, r.target), "and the staged name this release writes for it");
    strcpy(r.staged, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.x86-2.KMDFNEW");
    strcpy(r.target, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.amd64-2");
    strcpy(r.staged, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS.amd64-2.KMDFNEW");
    CHECK(WkclaimOwnPaths(&r, root, r.target), "amd64 publisher upgrade uses the system-volume receipt");
    CHECK(!WkclaimOwnPaths(&r, root, boot), "amd64 publisher upgrade receipt cannot name the live path");
    strcpy(r.target, "C:\\WINWDM\\KMDF\\amd64\\WKWDFH.SYS");
    strcpy(r.staged, "C:\\WINWDM\\KMDF\\amd64\\WKWDFH.SYS.KMDFNEW");
    CHECK(WkclaimOwnPaths(&r, root, NULL), "amd64 fixed owner remains inside the kit");
    CHECK(WkclaimJudge(&r, WKCLAIM_LOCKED, &r.id, 0, NULL) == WKCLAIM_RETRY,
          "a locked amd64 owner keeps its receipt");
}

static void test_boot_removal(void)
{
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_UNRECORDED, WKCLAIM_BOOT_ENABLED, 0) ==
          WKCLAIM_BOOT_DISABLE, "first removal retires a boot-start publisher");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_UNRECORDED, WKCLAIM_BOOT_ABSENT, 0) ==
          WKCLAIM_BOOT_READY, "a partial first publication can roll back");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_UNRECORDED, WKCLAIM_BOOT_DISABLED, 0) ==
          WKCLAIM_BOOT_REFUSE, "an unexplained disable is foreign");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_DETACHING, WKCLAIM_BOOT_ENABLED, 0) ==
          WKCLAIM_BOOT_DISABLE, "verified detachment can start retirement");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_DETACHING, WKCLAIM_BOOT_DISABLED, 0) ==
          WKCLAIM_BOOT_REFUSE, "detachment never disables the publisher");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_DETACHING, WKCLAIM_BOOT_ABSENT, 0) ==
          WKCLAIM_BOOT_REFUSE, "detachment keeps the publisher registered");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRING, WKCLAIM_BOOT_ENABLED, 0) ==
          WKCLAIM_BOOT_DISABLE, "retry after writing the intent");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRING, WKCLAIM_BOOT_DISABLED, 0) ==
          WKCLAIM_BOOT_FINISH, "retry after disabling the publisher");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRING, WKCLAIM_BOOT_ABSENT, 1) ==
          WKCLAIM_BOOT_REFUSE, "pending retirement cannot explain a missing Start value");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRED, WKCLAIM_BOOT_DISABLED, 0) ==
          WKCLAIM_BOOT_READY, "retry cleanup after the disabled setting is durable");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRED, WKCLAIM_BOOT_ENABLED, 0) ==
          WKCLAIM_BOOT_REFUSE, "a re-enabled retired service is foreign");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRED, WKCLAIM_BOOT_FOREIGN, 1) ==
          WKCLAIM_BOOT_REFUSE, "another start setting never becomes owned");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRED, WKCLAIM_BOOT_ABSENT, 0) ==
          WKCLAIM_BOOT_REFUSE, "a missing start setting still requires completed file cleanup");
    CHECK(WkclaimBootRemoval(WKCLAIM_BOOT_RETIRED, WKCLAIM_BOOT_ABSENT, 1) ==
          WKCLAIM_BOOT_READY, "resume after deleting files and the disabled start value");
}

static void test_two_pass_service_claims(void)
{
    WkclaimRecord publisher = sample(), owner = sample();
    enum WkclaimBootPhase phase = WKCLAIM_BOOT_UNRECORDED;

    strcpy(publisher.target, "C:\\WINDOWS\\System32\\Drivers\\WKWDFB.SYS");
    strcpy(owner.target, "C:\\WINWDM\\KMDF\\amd64\\WKWDFH.SYS");
    ++owner.id.index_low;

    CHECK(WkclaimBootRemoval(phase, WKCLAIM_BOOT_ENABLED, 0) == WKCLAIM_BOOT_DISABLE,
          "first pass starts retirement before the SCM requests");
    phase = WKCLAIM_BOOT_RETIRING;
    CHECK(WkclaimBootRemoval(phase, WKCLAIM_BOOT_DISABLED, 0) == WKCLAIM_BOOT_FINISH,
          "disabled publisher can commit retirement intent");
    phase = WKCLAIM_BOOT_RETIRED;
    CHECK(WkclaimBootRemoval(phase, WKCLAIM_BOOT_DISABLED, 0) == WKCLAIM_BOOT_READY &&
          WkclaimJudge(&publisher, WKCLAIM_LOCKED, &publisher.id, 0, NULL) == WKCLAIM_RETRY &&
          WkclaimJudge(&owner, WKCLAIM_LOCKED, &owner.id, 0, NULL) == WKCLAIM_RETRY,
          "SCM requests leave both loaded images under their receipts");

    CHECK(WkclaimBootRemoval(phase, WKCLAIM_BOOT_ABSENT, 1) == WKCLAIM_BOOT_READY &&
          WkclaimJudge(&publisher, WKCLAIM_OPENED, &publisher.id, 0, publisher.digest) == WKCLAIM_DELETE &&
          WkclaimJudge(&owner, WKCLAIM_OPENED, &owner.id, 0, owner.digest) == WKCLAIM_DELETE,
          "after one restart both released images can be removed");
    CHECK(WkclaimJudge(&owner, WKCLAIM_OPENED, &publisher.id, 0, owner.digest) == WKCLAIM_FOREIGN,
          "a replacement owner must survive the second pass");
}

int main(void)
{
    test_record();
    test_paths();
    test_judge();
    test_trust();
    test_own_dirs();
    test_staged_names();
    test_own_journal();
    test_boot_claim();
    test_boot_removal();
    test_two_pass_service_claims();
    printf("wkclaim_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
