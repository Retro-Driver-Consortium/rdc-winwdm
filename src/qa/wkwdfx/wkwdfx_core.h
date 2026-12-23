/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWDFX_CORE_H
#define WKWDFX_CORE_H

#include "../../include/wkwdfx_ledger.h"

#include <stddef.h>

#define WKWDFX_PATH 260
#define WKWDFX_FILE_COUNT 2
#define WKWDFX_SERVICE_IMAGE 1
#define WKWDFX_IMAGE_REG_FIRST 5
#define WKWDFX_REG_COUNT_9X 10
#define WKWDFX_NT_HASH_REG (WKWDFX_REG_COUNT_9X - 1)
#define WKWDFX_NT_LIB_HASH_REG (WKWDFX_NT_HASH_REG + 1)
#define WKWDFX_REG_COUNT (WKWDFX_REG_COUNT_9X + 2)
#define WKWDFX_MARKER (WKWDFX_REG_COUNT - 1)
#define WKWDFX_MAX_IMAGE_SIZE (64UL * 1024 * 1024)
#define WKWDFX_MAX_DRIVER_SIZE (8UL * 1024 * 1024)

enum WkwdfxSourceKind {
    WKWDFX_PACKAGE, WKWDFX_FOLDER, WKWDFX_COINSTALLER, WKWDFX_FOLDER_111
};

/* Win32 file attribute bits, shared with the host test. */
#define WKWDFX_ATTR_DIRECTORY 0x10UL
#define WKWDFX_ATTR_REPARSE_POINT 0x400UL

enum WkwdfxResult {
    WKWDFX_OK, WKWDFX_USAGE, WKWDFX_SOURCE, WKWDFX_VERIFY, WKWDFX_WRITE,
    WKWDFX_OWNERSHIP = 5, /* A live record or a pending install or removal belongs to a different owner or destination. */
    WKWDFX_LOCKED = 6,       /* A claimed Setup file is in use: its claim is kept for another removal. */
    WKWDFX_TRUST_NOACL = 7,  /* The kit's drive keeps no access rights (FAT). */
    WKWDFX_TRUST_OPEN = 8,   /* Somebody other than an administrator may change the kit. */
    WKWDFX_JOURNAL = 10,     /* The claims journal is missing its protection or cannot be opened (9 is the test stop). */
    WKWDFX_RECOVER = 11,     /* A claimed file holds Setup's bytes under another identity: kept for a check by hand. */
    WKWDFX_REPORT = 12,      /* The report file (/LOG=) could not be made new: nothing was done. */
    WKWDFX_REPAIR = 13,      /* Removal cannot establish ownership of an NT service registration. */
    WKWDFX_RETAINED = 14,    /* retire9x is done, but something is left in the folder or the registry. */
    WKWDFX_UNLISTED = 15,    /* retire9x is done, but the folder could not be listed. */
    WKWDFX_TRUST_UNCHECKED = 19, /* trust: the volume, an owner, an identity or the rights could not be read. */
    /* /SETUP status of the own KMDF (0 is installed and checked, WKWDFX_OWNERSHIP another owner or folder). */
    WKWDFX_STATUS_ABSENT = 16,   /* No own installation. */
    WKWDFX_STATUS_PENDING_INSTALL = 17,  /* An install of this kit folder is unfinished. */
    WKWDFX_STATUS_DAMAGED = 18,  /* This kit folder's installation fails its checks. */
    WKWDFX_STATUS_PENDING_UPGRADE = 20,  /* An upgrade is unfinished, before its commit point (ActiveBuild). */
    WKWDFX_STATUS_PENDING_REMOVAL = 21,  /* A removal of this kit folder is unfinished. */
    WKWDFX_STATUS_PENDING_UPGRADE_AFTER = 22, /* An upgrade is past its commit point; the earlier build remains. */
    /* Record 0101, amendment for NT 3.1 to 3.51, "Publication guard": WDMHOST
     * runs without a complete, readable KMDF snapshot, is neither running
     * nor stopped, or the service database could not be locked: nothing was
     * changed. */
    WKWDFX_GUARD = 23,
    /* maintain: the new build is selected; the earlier one stays for the
     * running boot (or the next one) until a restart. */
    WKWDFX_DEFERRED = 24,
    /* /SETUP status and every retry: the install is finished and gave way
     * to a PendingRoute that the boot publisher would not promote; its
     * repair is HOSTCTL kmdf route, and WKWDFX wrote nothing. */
    WKWDFX_STATUS_ROUTE_MALFORMED = 25,
    /* install: WDMHOST refused the own route on this computer's processors
     * at this start (its published State): nothing was written. */
    WKWDFX_PROCESSORS = 26,
    WKWDFX_ROUTE = 27        /* The KMDF route is unreadable, not own or microsoft, or a change is pending: the proposed
                              * build was not selected; what a retry did before is reported apart. */
};

/* Record 0180: Microsoft's pair is not laid on Windows 95, 98 and Me.
 * version is GetVersion()'s value; nonzero when the pair may be laid. */
int WkwdfxLaysPair(unsigned long version);
#define WKWDFX_9X_REFUSAL "Microsoft's KMDF files are not used on Windows 95, 98 and Me. " \
    "Run the kit's Setup: its own KMDF serves KMDF drivers there."

typedef struct {
    const unsigned char *data;
    size_t size;
} WkwdfxBlob;

typedef struct {
    unsigned major, minor, build, revision;
} WkwdfxVersion;

typedef void (*WkwdfxMember)(void *arg, const char *name);

typedef struct {
    void *context;
    /* Successful reads and extractions return owned blobs. */
    int (*read)(void *context, const char *path, WkwdfxBlob *out);
    void (*release)(void *context, WkwdfxBlob blob);
    /* Enumerate with visit, or extract the single named member into out. */
    int (*cabinet)(void *context, WkwdfxBlob cab, WkwdfxMember visit,
                   void *arg, const char *member, WkwdfxBlob *out);
} WkwdfxIO;

enum WkwdfxOwnership { WKWDFX_KEEP, WKWDFX_CREATED, WKWDFX_REPLACED };
/* Success requires destroy and either a successful copy or a complete, marked user abort. */
int WkwdfxCabinetResult(int copied, int destroyed, int marked_stop,
                        int user_abort, int complete);
/* FDI can open the same cabinet for its file table and compressed data. */
typedef struct WkwdfxCabInput WkwdfxCabInput;
WkwdfxCabInput *WkwdfxCabOpen(WkwdfxBlob blob);
unsigned WkwdfxCabRead(WkwdfxCabInput *input, void *data, unsigned size);
long WkwdfxCabSeek(WkwdfxCabInput *input, long distance, int origin);
int WkwdfxTrimCabinet(WkwdfxBlob *cab);
int WkwdfxUpdateCabinet(const WkwdfxIO *io, WkwdfxBlob image,
                        const char **name, WkwdfxBlob *out);

typedef struct {
    unsigned long entry_rva, size;
} WkwdfxImage;

int WkwdfxImageMetadata(WkwdfxBlob image, WkwdfxImage *out);

/* The binary package manifest is independent of host structure alignment. */
/* The manifest and removal receipts share this on-disk slot order. */
#define WKWDFX_OWN_OWNER 2
#define WKWDFX_OWN_PUBLISHER 3
#define WKWDFX_OWN_FILES 4
#define WKWDFX_OWN_MANIFEST_SIZE (24 + WKWDFX_OWN_FILES * 36)
#define WKWDFX_OWN_AMD64_STUBS 2
#define WKWDFX_OWN_AMD64_MANIFEST_SIZE (WKWDFX_OWN_MANIFEST_SIZE + WKWDFX_OWN_AMD64_STUBS * 36)
#define WKWDFX_OWN_ID_SIZE 32
typedef struct {
    unsigned machine;
    unsigned long sequence, serves_min, serves_max;
    unsigned long sizes[WKWDFX_OWN_FILES];
    unsigned char sha256[WKWDFX_OWN_FILES][32];
} WkwdfxOwnManifest;

int WkwdfxOwnNativeServices(unsigned long version, unsigned machine);
/* DOS namespace spelling for native NT file calls. */
const char *WkwdfxNtDosPrefix(unsigned long version);
/* Convert a DOS or UNC rename target to its native NT name. */
int WkwdfxNtRenamePath(char *name, size_t capacity, unsigned long version, const char *target);
/* Which fixed files still hold a receipt from this slot. */
unsigned WkwdfxOwnInstallFiles(unsigned long version, const WkwdfxOwnManifest *manifest);
unsigned WkwdfxOwnServiceMask(unsigned slot, unsigned owner, unsigned boot);

int WkwdfxOwnReadManifest(WkwdfxBlob blob, WkwdfxOwnManifest *out);
unsigned long WkwdfxOwnStubSize(WkwdfxBlob manifest, unsigned stub,
                               const unsigned char **digest);
int WkwdfxOwnBuildId(char *id, unsigned machine, unsigned long sequence);
int WkwdfxOwnSelected(const char *id, const char *const *builds, unsigned count,
                      unsigned *selected);
int WkwdfxOwnPendingRoute(const char *route, unsigned active);
/* The volume root of path ("C:\\" or "\\\\server\\share\\"); 0 when path has none. */
int WkwdfxVolumeRoot(char *root, size_t capacity, const char *path);
/* Whether every name below path's volume root is an 8.3 one. */
int WkwdfxShortPath(const char *path);
/* Record 0101, amendment for NT 3.1 to 3.51: the x86 build folder
 * x86-<sequence> keeps an 8.3 name, so the sequence is at most 9999. */
#define WKWDFX_OWN_X86_SEQUENCE_MAX 9999UL
/* Same amendment, "The route WKWDFX writes": what a fresh own install does
 * with Route. route is Route's value or NULL when absent; unreadable is
 * nonzero when Route, PendingRoute or the legacy registration could not be
 * read; legacy is the shared predicate's answer (Microsoft's or none). */
enum WkwdfxOwnRoute {
    WKWDFX_ROUTE_WRITE_OWN = 1, WKWDFX_ROUTE_WRITE_MICROSOFT, WKWDFX_ROUTE_KEEP_MICROSOFT,
    WKWDFX_ROUTE_REFUSE, WKWDFX_ROUTE_PENDING
};
enum WkwdfxOwnRoute WkwdfxOwnRouteChoice(const char *route, int unreadable, int pending,
                                         int legacy);
/* NT 3.1 to 4.0, whose capture is wkwdfboot.c's publisher: only there does
 * a legacy registration make the install write Route = microsoft. */
int WkwdfxOwnLegacyScope(unsigned long version);
int WkwdfxOwnImage(WkwdfxBlob image, unsigned machine, WkwdfxImage *out);
int WkwdfxOwnOwnerRange(WkwdfxBlob image, const WkwdfxOwnManifest *manifest);
enum WkwdfxUpgrade {
    WKWDFX_UPGRADE_OK, WKWDFX_UPGRADE_PENDING,
    WKWDFX_UPGRADE_INSTALLED_RANGE, WKWDFX_UPGRADE_NEXT_RANGE
};
enum WkwdfxUpgrade WkwdfxOwnUpgrade(unsigned long active, unsigned long boot,
                                    const WkwdfxOwnManifest *installed,
                                    const WkwdfxOwnManifest *next, int pending);
int WkwdfxOwnRetired(unsigned long build, unsigned long active, unsigned long boot,
                     int pending);
int WkwdfxOwnCanRestage(unsigned long build, unsigned long active, unsigned long boot,
                        unsigned long installed, int pending);
int WkwdfxOwnPendingRename(const char *data, size_t size, const char *kmdf,
                          const char *short_kmdf, unsigned machine);

typedef struct {
    WkwdfxBlob files[WKWDFX_FILE_COUNT];
    WkwdfxVersion version;
    WkwdfxImage images[WKWDFX_FILE_COUNT];
} WkwdfxPair;

typedef struct {
    const char *key;
    const char *name;
    const char *text;
    unsigned long number;
    const unsigned char *digest; /* A 32-byte binary value when present. */
} WkwdfxReg;

extern const char *const WkwdfxFiles[WKWDFX_FILE_COUNT];

int WkwdfxCabinetFinish(int ok, int complete, int visiting,
                        WkwdfxBlob member, WkwdfxBlob *result,
                        void (*release)(void *, WkwdfxBlob), void *context);
int WkwdfxReparseSource(unsigned long attrs);
int WkwdfxPlainDirectory(unsigned long attrs);
int WkwdfxEqual(const char *a, const char *b);
int WkwdfxPath(char *out, const char *dir, const char *name);
int WkwdfxResource(WkwdfxBlob image, unsigned type, const char *type_name,
                   const char *name, WkwdfxBlob *out);
int WkwdfxCabinetValid(WkwdfxBlob cab);
unsigned long WkwdfxInputLimit(const char *name);
int WkwdfxAppendedCabinet(WkwdfxBlob image, WkwdfxBlob *out);
int WkwdfxVersionOf(WkwdfxBlob image, WkwdfxVersion *out);
int WkwdfxReadPair(const WkwdfxIO *io, const char *source, enum WkwdfxSourceKind kind,
                   WkwdfxPair *pair);
void WkwdfxFreePair(const WkwdfxIO *io, WkwdfxPair *pair);
/* The remove operation uses the same file and registry lists. The last
 * registry entry records ownership and is removed after all other work. */
void WkwdfxRegistry(WkwdfxReg *entries, const char *dir, const char *image,
                    const WkwdfxPair *pair, int nt, const unsigned char *loader_digest,
                    const unsigned char *library_digest);
/* Standalone install with a pending record (design record 0095). The
 * record is written before the first change and names every path and
 * value the attempt may touch; WkwdfxRecover undoes a prepared attempt
 * or finishes a committed one. */
#define WKWDFX_REG_DATA (WKWDFX_PATH + 160)
#define WKWDFX_PENDING_VERSION 3
#define WKWDFX_PENDING_NT_VERSION 4
#define WKWDFX_OWNER_SPACE (WKWDFX_REG_DATA - sizeof(WkwdfxLedger))
#define WKWDFX_DIR_MARKER "WKWD-DIR.OWN"
#define WKWDFX_SCRATCH_COUNT 64

enum WkwdfxPendingState { WKWDFX_PENDING_PREPARED = 1, WKWDFX_PENDING_COMMITTED };
enum WkwdfxPendingKind {
    WKWDFX_PENDING_INSTALL, WKWDFX_PENDING_REMOVE, WKWDFX_PENDING_EXTRACT,
    WKWDFX_PENDING_CAB_61, WKWDFX_PENDING_CAB_60
};
enum WkwdfxAction {
    WKWDFX_ACTION_NONE = WKWDFX_KEEP,
    WKWDFX_ACTION_CREATE = WKWDFX_CREATED,
    WKWDFX_ACTION_REPLACE = WKWDFX_REPLACED
};
enum WkwdfxInstallResult {
    WKWDFX_INSTALL_FAILED,  /* nothing left changed; the record is gone */
    WKWDFX_INSTALL_DONE,    /* committed and clean */
    WKWDFX_INSTALL_STUCK,   /* not undone; the record stays; blocking names why */
    WKWDFX_INSTALL_CLEANUP, /* committed; could not delete the record */
    WKWDFX_REMOVE_REFUSED,    /* live file conflict; nothing changed or recorded */
    WKWDFX_REMOVE_BAD_BACKUP, /* restore source missing or changed; nothing recorded */
    WKWDFX_REMOVE_READ_ERROR  /* digest failed; nothing changed or recorded */
};

typedef struct {
    unsigned long type, size, present;
    unsigned char data[WKWDFX_REG_DATA];
    const unsigned char *large_data; /* Used only when size exceeds data. */
} WkwdfxRegValue;

typedef struct {
    unsigned long version, state;
    unsigned char made_dir, action[WKWDFX_FILE_COUNT], new_backup[WKWDFX_FILE_COUNT];
    /* Artifact names proved absent by the prepared record's writer. */
    unsigned char reserved_names, unused[2];
    /* prior: the original (REPLACE); installed: the framework file. */
    unsigned char prior[WKWDFX_FILE_COUNT][32], installed[WKWDFX_FILE_COUNT][32];
    unsigned char proof[32];
    char dir[WKWDFX_PATH];
    WkwdfxRegValue before[WKWDFX_REG_COUNT], after[WKWDFX_REG_COUNT];
    unsigned long kind;
    char scratch_name[sizeof("WKWR0000.TMP")];
    char scratch_source[WKWDFX_PATH];
    unsigned char scratch_digest[32];
} WkwdfxPending;

typedef struct {
    void *context;
    /* 1 a regular file (SHA-256 in digest), 0 absent, -1 anything else */
    int (*digest)(void *context, const char *path, unsigned char *digest);
    /* Rename without replacing. */
    int (*move)(void *context, const char *from, const char *to);
    /* 1 any object, 0 absent, -1 query failed. */
    int (*exists)(void *context, const char *path);
    /* Delete a checked scratch file. */
    int (*erase)(void *context, const char *path, const unsigned char *digest);
    int (*flush)(void *context, const char *path);
    /* Stage verified backup bytes under a new name. */
    int (*stage_backup)(void *context, const char *backup, const char *stage,
                        const unsigned char *digest);
    /* Create a new file (never an existing one), write and flush it. */
    int (*write_new)(void *context, const char *path, WkwdfxBlob blob);
    int (*make_dir)(void *context, const char *dir);
    /* 1 removed or absent, 0 kept because it is not empty, -1 failure */
    int (*remove_dir)(void *context, const char *dir);
    int (*reg_get)(void *context, unsigned index, WkwdfxRegValue *out);
    int (*reg_put)(void *context, unsigned index, const WkwdfxRegValue *value);
    /* Write and flush the record; NULL deletes it. */
    int (*save_pending)(void *context, const WkwdfxPending *pending);
    /* Called after each successful transaction step, when supplied. */
    void (*step)(void *context);
    const WkwdfxReg *entries; /* Required registry table for the running platform. */
    /* retire9x (record 0180, section 3.1): the Wdf01000 service rows and the
     * Versions\1 Service row change only as one group, judged by their live
     * values, ImagePath last. */
    int service_group;
} WkwdfxInstallIO;

extern const char *const WkwdfxBackupNames[WKWDFX_FILE_COUNT];
extern const char *const WkwdfxCabinetNames[2];
unsigned WkwdfxPendingFileCount(const WkwdfxPending *pending);
const char *WkwdfxPendingFileName(const WkwdfxPending *pending, unsigned i);
int WkwdfxPendingValid(const WkwdfxPending *pending);
size_t WkwdfxPendingSize(const WkwdfxPending *pending);
int WkwdfxPendingEncode(const WkwdfxPending *pending, unsigned char *data);
/* Oversized snapshots borrow storage from data through recovery. */
int WkwdfxPendingDecode(WkwdfxPending *pending, const unsigned char *data, size_t size);
const unsigned char *WkwdfxRegBytes(const WkwdfxRegValue *value);
void WkwdfxRegData(const WkwdfxReg *entry, WkwdfxRegValue *value);
/* The destination, staged, displaced and backup paths of file i. */
int WkwdfxPendingPaths(const char *dir, unsigned i, char *dest, char *stage,
                       char *old, char *backup);
int WkwdfxScratchPath(const char *dir, unsigned i, char *path);
int WkwdfxRegSame(const WkwdfxRegValue *a, const WkwdfxRegValue *b);
int WkwdfxReadLedger(const WkwdfxRegValue *marker, WkwdfxLedger *record, const char **owner);
int WkwdfxWriteLedger(WkwdfxRegValue *marker, const WkwdfxLedger *record, const char *owner);
/* On 9x, known_image identifies metadata read from verified installed files. */
void WkwdfxRemoveRegistry(const WkwdfxReg *entries, WkwdfxPending *pending,
                         const int *known_image);

/* Returns WKWDFX_MARKER if an install without an ownership marker can proceed. */
unsigned WkwdfxInstallRegistryConflict(const WkwdfxReg *entries,
                                       const WkwdfxRegValue *current, int nt);
/* files: the pair or one cabinet; previous: originals for new backups. */
enum WkwdfxInstallResult WkwdfxInstallRun(const WkwdfxInstallIO *io, WkwdfxPending *pending,
                                          const WkwdfxBlob *files, const WkwdfxBlob *previous,
                                          char *blocking);
enum WkwdfxInstallResult WkwdfxRemoveRun(const WkwdfxInstallIO *io, WkwdfxPending *pending,
                                         char *blocking);
/* Undo a prepared install or finish a committed install or any removal,
 * then delete the record. Returns WKWDFX_INSTALL_FAILED (undone), _DONE (finished),
 * _STUCK or _CLEANUP with blocking set. */
enum WkwdfxInstallResult WkwdfxRecover(const WkwdfxInstallIO *io, WkwdfxPending *pending,
                                       char *blocking);

/* retire9x (record 0180, section 3.1): the legacy 9x pair laid by hand with
 * the empty owner in <kit>\WKWDF, removed after its journal is recovered. */
typedef struct {
    const WkwdfxInstallIO *io;  /* entries for the folder, service_group set */
    const unsigned char *proof; /* SHA-256 of WKWDFX_DIR_MARKER's bytes */
    /* 1 a pending record decoded into out (its storage kept through
     * recovery), 0 none, -1 unreadable or unusable. */
    int (*load_pending)(void *context, WkwdfxPending *out);
    /* reg_get for a snapshot: a large value stays readable until the run ends. */
    int (*snapshot)(void *context, unsigned index, WkwdfxRegValue *out);
    /* Visit the path of every entry of dir but . and ..: 1 listed (an absent
     * dir lists empty), 0 failed. */
    int (*list_dir)(void *context, const char *dir, WkwdfxMember visit, void *arg);
    /* Nonzero when a file call failed by a sharing violation since the last
     * query; the query clears it. */
    int (*locked)(void *context);
    /* 1 with the image metadata when path holds the bytes of digest. */
    int (*image)(void *context, const char *path, const unsigned char *digest, WkwdfxImage *out);
    /* A line of the report: what, then name when given. */
    void (*note)(void *context, const char *what, const char *name);
    /* The key under HKEY_LOCAL_MACHINE: 0 absent, 1 empty (no value, no
     * subkey), 2 not empty, -1 unreadable. */
    int (*key_state)(void *context, const char *key);
    /* Delete an empty key: 1 deleted. */
    int (*drop_key)(void *context, const char *key);
} WkwdfxRetireIO;

/* WKWDFX_OK when the live ledger and both ownership snapshots of a pending
 * record (each may be absent) have the empty owner and the folder dir, and
 * the record's own folder is dir; WKWDFX_OWNERSHIP when one does not;
 * WKWDFX_WRITE when an ownership record cannot be read. */
enum WkwdfxResult WkwdfxRetireEligible(const WkwdfxRegValue *ledger, const WkwdfxPending *pending,
                                       const char *dir);
/* The WKWDF folder of the kit whose InstallLocation value is location, as
 * the value spells it, in folder: 1, 0 no kit is recorded, -1 unusable. */
int WkwdfxRetireKit(const WkwdfxRegValue *location, char *folder);
/* What RDC WinWDM Info says of the legacy pair (record 0180, section 3.5). */
enum WkwdfxLegacy {
    WKWDFX_LEGACY_NONE,       /* no ledger and no pending record */
    WKWDFX_LEGACY_REMOVABLE,  /* retire9x removes it */
    WKWDFX_LEGACY_EXTRACTION, /* retire9x only recovers an extraction */
    WKWDFX_LEGACY_KEPT        /* another owner or folder, or unreadable */
};
enum WkwdfxLegacy WkwdfxRetireLegacy(const WkwdfxRegValue *ledger, const WkwdfxPending *pending,
                                     const char *dir);
/* WKWDFX_OK, WKWDFX_RETAINED, WKWDFX_UNLISTED, WKWDFX_OWNERSHIP,
 * WKWDFX_LOCKED, WKWDFX_RECOVER or WKWDFX_WRITE. */
enum WkwdfxResult WkwdfxRetire9x(const WkwdfxRetireIO *retire, const char *dir);
#endif
