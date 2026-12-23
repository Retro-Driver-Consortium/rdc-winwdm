/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The claims of DESKTOP Setup's KMDF files (design record 0100, section 3):
 * the SHA-256 and file identity of each file Setup publishes, recorded
 * before it is published, so that a later removal deletes only that very
 * file; and the reading of access control lists that tells Setup whether a
 * user who is not an administrator can change the kit's files. The parts
 * here are portable; wkclaim_win.c holds the Win32 side.
 */
#ifndef WKCLAIM_H
#define WKCLAIM_H

#include <stddef.h>

#define WKCLAIM_PATH 260
#define WKCLAIM_NAME 32
#define WKCLAIM_SIZE (4 + 4 + 32 + 5 * 4 + 2 * WKCLAIM_PATH)

/* WITHDRAWN: an undo found the staged file there, never renamed, and is
 * about to delete it: the claim is that file's alone from then on, and
 * whatever is at the final name another's. */
enum WkclaimState { WKCLAIM_STAGED = 1, WKCLAIM_PUBLISHED = 2, WKCLAIM_WITHDRAWN = 3 };

/* The volume serial number, the file index and the size, as
 * GetFileInformationByHandle reports them. */
typedef struct {
    unsigned long volume, index_high, index_low, size_high, size_low;
} WkclaimIdentity;

typedef struct {
    unsigned state;
    unsigned char digest[32];
    WkclaimIdentity id;
    char staged[WKCLAIM_PATH], target[WKCLAIM_PATH];
} WkclaimRecord;

void WkclaimEncode(const WkclaimRecord *record, unsigned char *data);
/* 1 for a well-formed record, 0 otherwise. */
int WkclaimDecode(WkclaimRecord *record, const unsigned char *data, size_t size);
/* A claim name: 1 to WKCLAIM_NAME - 1 letters, digits, '.', '-' or '_'. */
int WkclaimName(const char *name);
/* An absolute path below root (a drive or network folder, no trailing
 * backslash) with no "." or ".." component, no '/' and no stream name. */
int WkclaimUnder(const char *path, const char *root);
/* The name a file is filled at before it takes its final name (record 0101,
 * amendment for NT 3.1 to 3.51: 8.3 names on NT 3.1's FAT): NAME.EXT is
 * staged as NAME.KNW; a final name with no dot or with more than one keeps
 * itself whole before the extension. Earlier releases staged a file at the
 * final name plus .KMDFNEW and a folder at it plus .WKNEW: those forms are
 * read, never written. 0 when the path does not fit or the final name
 * already has the staged extension. */
enum WkclaimStaged { WKCLAIM_STAGED_FILE, WKCLAIM_EARLIER_FILE, WKCLAIM_EARLIER_FOLDER };
int WkclaimStagedPath(char *out, const char *target, enum WkclaimStaged form);
/* Own Setup may also claim the exact system boot-publisher path, staged
 * at either of its staged names. */
int WkclaimOwnPaths(const WkclaimRecord *record, const char *root, const char *boot);
int WkclaimJournalPath(char *out, const char *base, const char *slot, const char *suffix);
int WkclaimSameDirectory(const WkclaimIdentity *expected, const WkclaimIdentity *seen,
                         unsigned long attrs);

enum WkclaimBootPhase { WKCLAIM_BOOT_UNRECORDED, WKCLAIM_BOOT_RETIRING, WKCLAIM_BOOT_RETIRED,
                       WKCLAIM_BOOT_DETACHING };
enum WkclaimBootStart { WKCLAIM_BOOT_ABSENT, WKCLAIM_BOOT_ENABLED, WKCLAIM_BOOT_DISABLED,
                       WKCLAIM_BOOT_FOREIGN };
enum WkclaimBootAction { WKCLAIM_BOOT_REFUSE, WKCLAIM_BOOT_READY, WKCLAIM_BOOT_DISABLE,
                        WKCLAIM_BOOT_FINISH };
enum WkclaimBootAction WkclaimBootRemoval(enum WkclaimBootPhase phase,
                                         enum WkclaimBootStart start, int files_released);

enum WkclaimSeen { WKCLAIM_ABSENT, WKCLAIM_LOCKED, WKCLAIM_OPENED, WKCLAIM_FAILED };
enum WkclaimVerdict {
    WKCLAIM_GONE,    /* nothing at the path */
    WKCLAIM_DELETE,  /* the file Setup published: delete it through the open handle */
    WKCLAIM_FOREIGN, /* another file: leave it */
    WKCLAIM_RETRY,   /* in use or unreadable: keep the claim for another run */
    WKCLAIM_AMBIGUOUS /* a staged claim's bytes under another identity: kept for a check by hand */
};
/* attrs: the open file's attributes; digest: NULL when the file could not
 * be read through the handle. */
enum WkclaimVerdict WkclaimJudge(const WkclaimRecord *record, enum WkclaimSeen seen,
                                 const WkclaimIdentity *id, unsigned long attrs,
                                 const unsigned char *digest);

/* Access control. An entry is "trusted" when its SID is SYSTEM, the
 * Administrators group or the user running Setup. */
enum WktrustRole {
    WKTRUST_FILE,     /* a program or file of the kit */
    WKTRUST_EXEC_DIR, /* a folder that holds programs: no new file may appear */
    WKTRUST_ANCESTOR, /* a folder above: no child may be renamed or deleted */
    WKTRUST_KEY       /* the claims' registry key */
};

#define WKTRUST_ALLOWED 0
#define WKTRUST_INHERIT_ONLY 0x08

typedef struct {
    unsigned char type, flags;
    unsigned long mask;
    int trusted;
} WktrustAce;

/* The access rights by which a user changes an object in the given role. */
unsigned long WktrustRights(enum WktrustRole role);
/* 1 when a principal that is not trusted may change the object: an owner
 * that is not trusted, no DACL at all, or an allowing entry of such a
 * principal with one of the role's rights. Denying entries are not counted
 * (the reading errs towards a warning). */
int WktrustOpen(enum WktrustRole role, int owner_trusted, int dacl_present,
                const WktrustAce *aces, unsigned count);

#endif
