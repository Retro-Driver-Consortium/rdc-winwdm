/* Windows 98 SE/Me Net class adoption for the Route B stub (record 0119).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "hostctl_ndis6_probe.h"
#include "hostctl_ndis5_probe.h"
#include "../include/wkn6imports.h"

/* HOSTCTL and the Win32 thunk target hash whole images through size_t. */
typedef char HcN6ImageSizeFitsSizeT[sizeof(size_t) >= 4 ? 1 : -1];

enum {
    HC_N6_DRIVER, HC_N6_VXDS, HC_N6_SAVED_DRIVER, HC_N6_SAVED_VXDS,
    HC_N6_IMAGE, HC_N6_COMPANION, HC_N6_GUID, HC_N6_DEVICE, HC_N6_CLEANUP, HC_N6_VALUES
};
#define HC_N6_DEVICE_VALUE "WkN6BoundEnum"
static const char *const hcN6Values[HC_N6_VALUES] = {
    "NTMPDriver", "DeviceVxDs", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs",
    HC_NDIS6_VENDOR, "WkNdis6Companion", "NetCfgInstanceId", "Ndi\\" HC_N6_DEVICE_VALUE, "WkNdis6Cleanup"
};
static const char *const hcN6Conflicts[] = {
    "WkNdis51Image", "WkNdis51Companion", "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
    "WkNdis51Cleanup", "WkNdis51Intent", NULL
};

/* The NDIS 5 scheme (record 0148, section 3.3): the values WKN51R.SYS and
 * the manual ndis51 path read, in the NDIS 6 scheme's order. */
#define HC_N51_DEVICE_VALUE "WkN51BoundEnum"
static const char *const hcN51Values[HC_N6_VALUES] = {
    "NTMPDriver", "DeviceVxDs", "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
    "WkNdis51Image", "WkNdis51Companion", "NetCfgInstanceId", "Ndi\\" HC_N51_DEVICE_VALUE, "WkNdis51Cleanup"
};
static const char *const hcN51Conflicts[] = {
    "WkNdis6Image", "WkNdis6Companion", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs",
    "WkNdis6Cleanup", "WkNdis6Intent", NULL
};

typedef struct {
    const char *const *values, *const *conflicts;
    const char *prefix, *template, *templateLeaf, *intent, *pending, *package, *removal;
    int imports, ndis5;
} HcN6Scheme;

enum { HC_N6_SCHEME_NDIS6, HC_N6_SCHEME_NDIS5, HC_N6_SCHEMES };
static const HcN6Scheme hcN6Schemes[HC_N6_SCHEMES] = {
    { hcN6Values, hcN6Conflicts, "WK6R", "WKN51\\WKN6R.SYS", "WKN6R.SYS", "WkNdis6Intent",
      "Software\\WINWDM\\Ndis6Pending", "WkN6Adopt", "WkN6Remove", WK6_IMPORT_NDIS6, 0 },
    { hcN51Values, hcN51Conflicts, "WK51", "WKN51\\WKN51R.SYS", "WKN51R.SYS", "WkNdis51Intent",
      "Software\\WINWDM\\Ndis51Pending", "WkN51Adopt", "WkN51Remove", WK6_IMPORT_LEGACY, 1 }
};

/* The instance's private stub, PREFIX and the four digits of INSTANCE. */
static void hcN6Stub(char stub[13], const HcN6Scheme *k, const char *instance)
{
    memcpy(stub, k->prefix, 4);
    memcpy(stub + 4, instance, 4);
    strcpy(stub + 8, ".SYS");
}

typedef struct {
    void *context;
    int (*read)(void *, const char *, HcValue *);
    int (*write)(void *, const char *, const HcValue *);
    int (*flush)(void *);
    int (*exists)(void *, const char *);
    /* Reads return allocated bytes, or NULL with ABSENT set only for not found.
     * A held read keeps the source from being changed during adoption. */
    unsigned char *(*readFile)(void *, const char *, unsigned long *, int *, int held);
    int (*stage)(void *, char *, const unsigned char *, unsigned long);
    /* The staging name remains on disk until a no-replace move succeeds. */
    int (*place)(void *, const char *, const char *);
    int (*remove)(void *, const char *);
    int (*dosName)(const char *, char *, unsigned);
    int (*guid)(char *, unsigned);
    /* Read returns 1, 0 for absent, or -1 for error. Write and clear
     * return 1 only when they succeed. */
    int (*intent)(void *, int, unsigned char *, unsigned *);
    int (*owners)(void *, const char *, const HcValue *, const char *, int sharing);
    const char *identity;
    int (*pending)(void *, const char *);
    /* NULL: the NDIS 6 scheme. ME: the NDIS 5 companion keeps Me's providers. */
    const HcN6Scheme *scheme;
    int me;
    /* NetDi hook only: the vendor SYS beside the selected INF. Under
     * DI_NOVCP (SETUPX.H, DEVINST.DOC) the caller's copy queue places
     * SYSTEM\<leaf> after NDI_INSTALL returns, so a hook that finds no
     * installed image reads this one, held, under the package SHA-256. */
    const char *package;
    /* Set the file at PATH aside under a fresh staging name in its folder,
     * returned in STAGED, only while its bytes are DATA: compared under a
     * handle that denies other opens, renamed, then compared again under
     * such a handle at the staging name. 1: set aside. 0: PATH is kept or
     * put back and STAGED is empty, also for a read-only file. -1: renamed, then found changed, and
     * not put back; STAGED names it. */
    int (*retire)(void *, const char *path, const unsigned char *data, unsigned long size, char *staged);
    /* Every Net class key, this instance's included, read through
     * hcN6FileValues: 1 when one of them names any of the COUNT leaves
     * (NULL entries skipped), 0 when none does, -1 when one cannot be read. */
    int (*named)(void *, const char *const *leaves, unsigned count);
} HcN6NetOps;

/* The Net values through which NDIS or a Route B loader opens a file: the
 * binding, the bindings saved for release, and each scheme's image (its
 * companion is the image leaf with hcNetCompanion appended) and explicit
 * companion alias (src/ndis/wkn6load9x.c reads WkNdis6Image and
 * WkNdis6Companion). */
static const char *const hcN6FileValues[] = {
    "NTMPDriver", "DeviceVxDs",
    "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs", "WkNdis6Image", "WkNdis6Companion",
    "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs", "WkNdis51Image", "WkNdis51Companion", NULL
};

static int hcN6NamedLeaf(const char *token, const char *const *leaves, unsigned count)
{
    const char *leaf = hcPathLeaf(token);
    unsigned i;
    for (i = 0; i < count; ++i)
        if (leaves[i] && *leaves[i] && hcSame(leaf, leaves[i])) return 1;
    return 0;
}

/* 1 when the value NAME, V, names any of LEAVES, comma-separated entries
 * and paths included; an image value also names its companion. 0 when it
 * names none of them, -1 when it is present but not a string. */
static int hcN6ValueNames(const char *name, const HcValue *v, const char *const *leaves, unsigned count)
{
    char token[HC_PATH_CAP];
    const char *p, *end;
    size_t n = strlen(name);
    int image = n > 5 && hcSame(name + n - 5, "Image");
    if (!v->present) return 0;
    /* A well-formed empty string names no file. */
    if ((v->type == 1 || v->type == 2) && (!v->size || (v->size == 1 && !v->data[0]))) return 0;
    if (!hcString(v)) return -1;
    for (p = (const char *)v->data; ; p = end + 1) {
        end = strchr(p, ',');
        if (!end) end = p + strlen(p);
        while (p < end && (*p == ' ' || *p == '\t')) ++p;
        n = (size_t)(end - p);
        while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) --n;
        if (n + sizeof(hcNetCompanion) > sizeof(token)) return -1;
        memcpy(token, p, n);
        token[n] = 0;
        if (n && hcN6NamedLeaf(token, leaves, count)) return 1;
        if (n && image) {
            strcat(token, hcNetCompanion);
            if (hcN6NamedLeaf(token, leaves, count)) return 1;
        }
        if (!*end) return 0;
    }
}

static const HcN6Scheme *hcN6Kind(const HcN6NetOps *ops)
{
    return ops->scheme ? ops->scheme : &hcN6Schemes[HC_N6_SCHEME_NDIS6];
}

enum { HC_N6_STUB_FILE, HC_N6_COMPANION_FILE, HC_N6_FILES };
enum { HC_N6_COMPANION_BIT = 1 << HC_N6_COMPANION_FILE, HC_N6_ALL_FILES = (1 << HC_N6_FILES) - 1 };
enum { HC_N6_SHA_SIZE = 32, HC_N6_FILE_LEAF = 1 + HC_N6_FILES * HC_N6_SHA_SIZE };
enum { HC_N6_IDENTITY_CAP = 256, HC_N6_PENDING_CAP = HC_N6_IDENTITY_CAP + HC_N6_FILE_LEAF + 256 };

static int HcNdis6NetSystem(unsigned long version, const char *text)
{
    if ((version & 0x800000ffUL) != 0x80000004UL) return 0;
    if (text) {
        if (!strncmp(text, "4.00.", 5)) return 0;
        if (!strncmp(text, "4.90.", 5) || !strncmp(text, "4.10.", 5)) {
            const char *p = text + 5;
            unsigned long build = 0;
            while (*p >= '0' && *p <= '9' && build <= 65535)
                build = build * 10 + (unsigned)(*p++ - '0');
            if (!*p && p != text + 5 && build <= 65535)
                return text[2] == '9' || build >= 2222;
        }
    }
    return ((version >> 8) & 0xff) == 90 ||
        (((version >> 8) & 0xff) == 10 && ((version >> 16) & 0x3fff) >= 2222);
}

static void hcN6SetString(HcValue *v, const char *text)
{
    size_t length = strlen(text) + 1;
    memmove(v->data, text, length);
    v->present = 1;
    v->type = 1;
    v->size = (unsigned long)length;
}

/* A cleanup record outlives the live binding and each individual delete.
 * Its mask indicates which paths this adoption created. The two content
 * identities keep a replaced file from being removed on a later retry. */
static int hcN6ValidRecord(const HcValue *v)
{
    HcValue name;
    if (!v->present || v->type != 3 || v->size <= HC_N6_FILE_LEAF ||
        v->size > HC_N6_FILE_LEAF + 256) return 0;
    if (v->data[0] > HC_N6_ALL_FILES) return 0;
    name.present = 1;
    name.type = 1;
    name.size = v->size - HC_N6_FILE_LEAF;
    memcpy(name.data, v->data + HC_N6_FILE_LEAF, name.size);
    return hcNetImage(&name) != NULL;
}

static int hcN6Record(HcValue *v, const char *leaf)
{
    size_t bytes = strlen(leaf) + 1;
    if (bytes > 256) return 0;
    v->present = 1;
    v->type = 3;
    v->size = (unsigned long)(HC_N6_FILE_LEAF + bytes);
    v->largeData = NULL;
    memset(v->data, 0, HC_N6_FILE_LEAF);
    memcpy(v->data + HC_N6_FILE_LEAF, leaf, bytes);
    return 1;
}

static int hcN6PendingDecode(const unsigned char *data, unsigned long size, HcValue *record,
                             char *identity, unsigned capacity)
{
    const unsigned char *end;
    unsigned length;
    if (!size || size > HC_N6_PENDING_CAP) return 0;
    end = memchr(data, 0, size);
    if (!end || end - data >= HC_N6_IDENTITY_CAP) return 0;
    length = (unsigned)(end - data) + 1;
    if (identity && length > capacity) return 0;
    if (size - length <= HC_N6_FILE_LEAF || size - length > HC_N6_FILE_LEAF + 256 ||
        size - length > sizeof(record->data)) return 0;
    record->present = 1;
    record->type = 3;
    record->size = size - length;
    record->largeData = NULL;
    memcpy(record->data, end + 1, record->size);
    if (!hcN6ValidRecord(record) || record->data[0] != HC_N6_ALL_FILES) return 0;
    if (identity) memcpy(identity, data, length);
    return 1;
}

static int hcN6CheckOwned(const HcN6NetOps *ops, const char *path, const HcValue *record, int which)
{
    int absent;
    unsigned long len;
    unsigned char digest[HC_N6_SHA_SIZE];
    unsigned char *data = ops->readFile(ops->context, path, &len, &absent, 0);
    if (!data) return absent ? 0 : -1;
    WkSha256(data, len, digest);
    free(data);
    return memcmp(digest, record->data + 1 + which * HC_N6_SHA_SIZE, sizeof(digest)) ? -1 : 1;
}

static int hcN6SaveRecord(const HcN6NetOps *ops, const HcValue *record)
{
    return ops->write(ops->context, hcN6Kind(ops)->values[HC_N6_CLEANUP], record) && ops->flush(ops->context);
}

static int hcN6DosName(const HcN6NetOps *ops, const char *path, char *dos, unsigned capacity)
{
    int length;
    memset(dos, 0xff, capacity);
    length = ops->dosName(path, dos, capacity);
    return length > 0 && (unsigned)length < capacity &&
        memchr(dos, 0, (unsigned)length + 1) == dos + length ? length : 0;
}

static int hcN6OtherRefs(const HcN6NetOps *ops, const char *instance, const char *path,
                        const HcValue *record)
{
    char dos[13];
    int size = hcN6DosName(ops, path, dos, sizeof(dos));
    return ops->owners(ops->context, instance, record, size > 0 ? dos : NULL, 0);
}

/* 0 when no Net key names the existing file at PATH by its leaf or its
 * DOS alias; -1 also when the alias cannot be read. */
static int hcN6Named(const HcN6NetOps *ops, const char *path)
{
    char dos[13];
    const char *names[2];
    names[0] = hcPathLeaf(path);
    names[1] = dos;
    if (hcN6DosName(ops, path, dos, sizeof(dos)) <= 0) return -1;
    return ops->named(ops->context, names, 2);
}

static int hcN6RemoveFiles(const HcN6NetOps *ops, char paths[HC_N6_FILES][HC_PATH_CAP],
                           HcValue *record, const char *instance, int borrowed)
{
    int i, refs = borrowed;
    if (!hcN6ValidRecord(record)) return 0;
    if ((record->data[0] & HC_N6_COMPANION_BIT) && !borrowed) {
        refs = hcN6OtherRefs(ops, instance, paths[HC_N6_COMPANION_FILE], record);
        if (refs < 0) return 0;
    }
    for (i = 0; i < HC_N6_FILES; ++i) {
        int owned;
        if (!(record->data[0] & (1 << i))) continue;
        if (i != HC_N6_COMPANION_FILE || !refs) {
            /* A file some Net key still names, managed or not, stays: the
             * loader would open it by that name. */
            owned = hcN6CheckOwned(ops, paths[i], record, i);
            if (owned < 0 || (owned && (hcN6Named(ops, paths[i]) != 0 ||
                                        !ops->remove(ops->context, paths[i])))) return 0;
        }
        record->data[0] &= (unsigned char)~(1 << i);
    }
    return 1;
}

static int hcN6Cleanup(const HcN6NetOps *ops, char paths[HC_N6_FILES][HC_PATH_CAP],
                       HcValue *record, const char *instance, int borrowed)
{
    int removed;
    if (!hcN6ValidRecord(record)) return 0;
    removed = hcN6RemoveFiles(ops, paths, record, instance, borrowed);
    if (removed) record->present = 0;
    return hcN6SaveRecord(ops, record) && removed;
}

static int hcN6Apply(const HcN6NetOps *ops, HcValue *before, HcValue *after,
                     const int *order, unsigned count)
{
    unsigned i;
    int rollback = 1;
    for (i = 0; i < count; ++i) {
        int which = order[i];
        if ((which == HC_N6_GUID && before[which].present) ||
            (which == HC_N6_DEVICE && !before[which].present && !after[which].present)) continue;
        if (!ops->write(ops->context, hcN6Kind(ops)->values[which], &after[which])) break;
    }
    if (i == count && ops->flush(ops->context)) return 1;
    while (i) {
        int which = order[--i];
        if ((which == HC_N6_GUID && before[which].present) ||
            (which == HC_N6_DEVICE && !before[which].present && !after[which].present)) continue;
        if (!ops->write(ops->context, hcN6Kind(ops)->values[which], &before[which])) rollback = 0;
    }
    return ops->flush(ops->context) && rollback ? 0 : -1;
}

static int hcN6PlainBinding(const HcValue *driver, const HcValue *vxds, const char *leaf)
{
    const char *a = hcNetImage(driver), *b = hcNetImage(vxds);
    return (a || b) && (!driver->present || (a && hcSame(a, leaf))) &&
           (!vxds->present || (b && hcSame(b, leaf)));
}

/* The NetDi hook's selected INF against the class key's InfPath. Me copies
 * an INF chosen from another folder into INF\OTHER when the driver is
 * selected, so the selected driver node already names that copy. 98 SE
 * copies it only during the native install: the node still names the
 * source (C:\T2UBCV\NETRTWLANU.INF) while InfPath records the copy's 8.3
 * leaf (TP-LIN~1.INF). A bare InfPath that differs from the selected leaf
 * matches only when that copy, WINDOWS\INF\OTHER\<InfPath>, has the
 * selected file's exact bytes; INF itself is not consulted, so a stale
 * file of the same name there cannot stand in. SAME returns 1 for
 * identical files. */
typedef int (*HcN6SameFile)(void *context, const char *a, const char *b);

static int hcN6InfMatches(const char *selected, const char *infPath, const char *windows,
                          HcN6SameFile same, void *context)
{
    static const char other[] = "INF\\OTHER\\";
    char path[HC_PATH_CAP];
    const char *leaf, *chosen;
    size_t base, slash;
    if (!selected || !infPath || !*infPath || !*selected) return 0;
    leaf = hcPathLeaf(infPath);
    chosen = hcPathLeaf(selected);
    if (!*leaf || !*chosen) return 0;
    if (hcSame(leaf, chosen)) return 1;
    if (leaf != infPath || chosen == selected || !windows || !*windows || !same) return 0;
    base = strlen(windows);
    slash = windows[base - 1] == '\\' ? 0 : 1;
    if (base + slash + strlen(other) + strlen(leaf) >= sizeof(path)) return 0;
    memcpy(path, windows, base);
    if (slash) path[base] = '\\';
    strcpy(path + base + slash, other);
    strcat(path, leaf);
    return same(context, path, selected) == 1;
}

/* The vendor SYS beside the selected INF: the converter writes both to
 * one folder. 0 when the INF has no folder or the path is too long. */
static int hcN6PackageImage(const char *selected, const char *leaf, char *out)
{
    char folder[HC_PATH_CAP];
    const char *base;
    size_t n;
    if (!selected || !leaf || !*leaf || hcPathLeaf(leaf) != leaf) return 0;
    base = hcPathLeaf(selected);
    if (base == selected || !*base) return 0;
    n = (size_t)(base - selected) - 1;
    if (!n || selected[n] != '\\' || n >= sizeof(folder)) return 0;
    memcpy(folder, selected, n);
    folder[n] = 0;
    return hcJoin(out, folder, leaf);
}

static int hcN6PrivateLeaf(const char *leaf)
{
    unsigned i;
    if (hcSame(leaf, "WKN6R.SYS") || hcSame(leaf, "WKN51R.SYS")) return 1;
    if (strlen(leaf) != 12 || !hcSame(leaf + 8, ".SYS") ||
        hcLower(leaf[0]) != 'w' || hcLower(leaf[1]) != 'k') return 0;
    if ((leaf[2] != '5' || leaf[3] != '1') && (leaf[2] != '6' || hcLower(leaf[3]) != 'r')) return 0;
    for (i = 4; i < 8; ++i)
        if (leaf[i] < '0' || leaf[i] > '9') return 0;
    return 1;
}

static int hcN6Paths(const char *system, const char *leaf, const char *stub,
                     char paths[HC_N6_FILES][HC_PATH_CAP])
{
    if (!hcJoin(paths[HC_N6_STUB_FILE], system, stub) ||
        !hcJoin(paths[HC_N6_COMPANION_FILE], system, leaf) ||
        strlen(paths[HC_N6_COMPANION_FILE]) + sizeof(hcNetCompanion) > HC_PATH_CAP) return 0;
    strcat(paths[HC_N6_COMPANION_FILE], hcNetCompanion);
    return 1;
}

static const int hcN6CommitOrder[] = {HC_N6_SAVED_DRIVER, HC_N6_SAVED_VXDS,
    HC_N6_IMAGE, HC_N6_COMPANION, HC_N6_GUID, HC_N6_DEVICE, HC_N6_VXDS, HC_N6_DRIVER};

enum { HC_N6_STAGE_CAP = 13 };
enum { HC_N6_INTENT_CAP = 7 + HC_N6_IDENTITY_CAP + HC_N6_FILES * HC_N6_STAGE_CAP +
    2 * HC_N6_VALUES * (9 + HC_VALUE_CAP) };
enum { HC_N6_INTENT_READ, HC_N6_INTENT_WRITE, HC_N6_INTENT_CLEAR };
#define HC_N6_GUID_CAP 39

static HcValue *hcN6AllocValues(unsigned count)
{
    HcValue *values = malloc(count * sizeof(*values));
    if (values) memset(values, 0, count * sizeof(*values));
    return values;
}

static int hcN6Equal(const HcValue *a, const HcValue *b)
{
    return a->present == b->present && (!a->present ||
        (a->type == b->type && a->size == b->size &&
         a->size <= sizeof(a->data) && !memcmp(a->data, b->data, a->size)));
}

static int hcN6Instance(const char *instance)
{
    unsigned i;
    /* The length first: GCC cannot see the digit loop stop at a shorter end. */
    if (!instance || strlen(instance) != 4) return 0;
    for (i = 0; i < 4; ++i)
        if (instance[i] < '0' || instance[i] > '9') return 0;
    return 1;
}

static int hcN6SameCompanion(const HcValue *a, const HcValue *b)
{
    return hcSame((const char *)a->data + HC_N6_FILE_LEAF,
                  (const char *)b->data + HC_N6_FILE_LEAF);
}

static int hcN6PendingOwner(const HcValue *pending, const HcValue *record, int sharing)
{
    if (!hcN6ValidRecord(pending) || !hcN6ValidRecord(record)) return -1;
    if (!hcN6SameCompanion(pending, record)) return 0;
    if (memcmp(pending->data + 1 + HC_N6_SHA_SIZE,
               record->data + 1 + HC_N6_SHA_SIZE, HC_N6_SHA_SIZE)) return -1;
    return !sharing;
}

static int hcN6LiveBinding(const HcValue *v, const char *stub, const char *leaf)
{
    const char *image = hcNetImage(&v[HC_N6_IMAGE]);
    const char *driver = hcNetImage(&v[HC_N6_DRIVER]), *vxds = hcNetImage(&v[HC_N6_VXDS]);
    const HcValue *device = &v[HC_N6_DEVICE];
    return image && hcSame(image, leaf) && driver && vxds && hcSame(driver, stub) &&
        hcSame(vxds, stub) && hcN6PlainBinding(&v[HC_N6_SAVED_DRIVER], &v[HC_N6_SAVED_VXDS], leaf) &&
        (!device->present || (device->type == 1 && hcString(device)));
}

static int hcN6ValidAlias(const HcValue *alias)
{
    return alias->type == 1 && alias->size <= 13 && hcString(alias) &&
        WkN51DosCompanion((const char *)alias->data, (unsigned)alias->size - 1);
}

/* An owner with no image may be in the delete phase. It protects the
 * companion but cannot establish a live binding for a new adopter. */
static int hcN6Owner(const HcN6Scheme *k, const HcValue *v, const char *instance,
                     const HcValue *record, const char *dos, int sharing)
{
    char stub[13];
    const HcValue *other = &v[HC_N6_CLEANUP];
    const char *leaf;
    const char *image = hcNetImage(&v[HC_N6_IMAGE]);
    const char *driver = hcNetImage(&v[HC_N6_DRIVER]), *vxds = hcNetImage(&v[HC_N6_VXDS]);
    const HcValue *alias = &v[HC_N6_COMPANION], *device = &v[HC_N6_DEVICE];
    if (!hcN6Instance(instance) || !hcN6ValidRecord(record)) return -1;
    leaf = (const char *)record->data + HC_N6_FILE_LEAF;
    hcN6Stub(stub, k, instance);
    if (!other->present) {
        return (image && hcSame(leaf, image)) || device->present ||
            (driver && hcSame(driver, stub)) || (vxds && hcSame(vxds, stub)) ? -1 : 0;
    }
    if (!hcN6ValidRecord(other) ||
        (device->present && (device->type != 1 || !hcString(device)))) return -1;
    if (!hcN6SameCompanion(other, record))
        return image && hcSame(leaf, image) ? -1 : 0;
    if (memcmp(other->data + 1 + HC_N6_SHA_SIZE,
               record->data + 1 + HC_N6_SHA_SIZE, HC_N6_SHA_SIZE)) return -1;
    if (!v[HC_N6_IMAGE].present) {
        if (v[HC_N6_SAVED_DRIVER].present || v[HC_N6_SAVED_VXDS].present || alias->present || device->present ||
            (v[HC_N6_DRIVER].present && (!driver || !hcSame(driver, leaf))) ||
            (v[HC_N6_VXDS].present && (!vxds || !hcSame(vxds, leaf)))) return -1;
        return !sharing && (other->data[0] & HC_N6_COMPANION_BIT) ? 1 : 0;
    }
    if (other->data[0] != HC_N6_ALL_FILES || !hcN6LiveBinding(v, stub, leaf) ||
        !hcN6ValidAlias(alias) ||
        (dos && !hcSame((const char *)alias->data, dos))) return -1;
    return 1;
}

static void hcN6Pack32(unsigned char *p, unsigned long value)
{
    unsigned i;
    for (i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (8 * i));
}

static int hcN6Snapshot(unsigned char **cursor, unsigned char *end, HcValue *v, int write)
{
    unsigned char *p = *cursor;
    unsigned long type, size;
    if (p == end) return 0;
    if (write) *p = (unsigned char)(v->present != 0);
    else memset(v, 0, sizeof(*v));
    if (*p > 1) return 0;
    v->present = *p++;
    if (v->present) {
        if (end - p < 8) return 0;
        type = write ? v->type : hcU32(p);
        size = write ? v->size : hcU32(p + 4);
        if (size > sizeof(v->data) || size > (unsigned long)(end - p - 8)) return 0;
        if (write) {
            hcN6Pack32(p, type);
            hcN6Pack32(p + 4, size);
            memcpy(p + 8, v->data, size);
        } else {
            v->type = type;
            v->size = size;
            memcpy(v->data, p + 8, size);
        }
        p += 8 + size;
    }
    *cursor = p;
    return 1;
}

static int hcN6StageName(const char *name)
{
    size_t i, n = strlen(name);
    if (n < 8 || n >= HC_N6_STAGE_CAP || hcLower(name[0]) != 's' ||
        hcLower(name[1]) != 't' || hcLower(name[2]) != 'r' ||
        !hcSame(name + n - 4, ".TMP")) return 0;
    for (i = 3; i < n - 4; ++i) {
        int c = hcLower(name[i]);
        if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return 0;
    }
    return 1;
}

/* A staged source still present after a restart proves its rename did
 * not take place. Even identical bytes at the destination then belong
 * to somebody else. Version 1 journals had only the content hashes. */
static int hcN6IntentSave(const HcN6NetOps *ops, const char *instance, int borrowed,
                          char staged[HC_N6_FILES][HC_PATH_CAP],
                          HcValue *before, HcValue *after)
{
    unsigned char *buf, *p;
    const char *identity = ops->identity ? ops->identity : "";
    unsigned i, n;
    int result = 0;
    if (strlen(identity) >= HC_N6_IDENTITY_CAP || !hcN6Instance(instance)) return 0;
    buf = malloc(HC_N6_INTENT_CAP);
    if (!buf) return 0;
    p = buf + 7;
    buf[0] = 2;
    buf[1] = (unsigned char)borrowed;
    memcpy(buf + 2, instance, 4);
    buf[6] = 0; /* Reserved. */
    n = (unsigned)strlen(identity) + 1;
    memcpy(p, identity, n);
    p += n;
    for (i = 0; i < HC_N6_FILES; ++i) {
        const char *leaf = hcPathLeaf(staged[i]);
        if (*leaf && !hcN6StageName(leaf)) goto done;
        n = (unsigned)strlen(leaf) + 1;
        memcpy(p, leaf, n);
        p += n;
    }
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (!hcN6Snapshot(&p, buf + HC_N6_INTENT_CAP, &before[i], 1) ||
            !hcN6Snapshot(&p, buf + HC_N6_INTENT_CAP, &after[i], 1)) goto done;
    n = (unsigned)(p - buf);
    result = ops->intent(ops->context, HC_N6_INTENT_WRITE, buf, &n) == 1 &&
        ops->flush(ops->context);
done:
    free(buf);
    return result;
}

static int hcN6IntentDecode(unsigned char *buf, unsigned n, const char *instance,
                            const char *identity, HcValue *before, const char **staged)
{
    unsigned char *p, *end, *zero;
    unsigned i;
    HcValue *after = before + HC_N6_VALUES, *record = &after[HC_N6_CLEANUP];
    if (n < 8 || n > HC_N6_INTENT_CAP || (buf[0] != 1 && buf[0] != 2) ||
        buf[1] > 1 || buf[6] || !hcN6Instance(instance) || memcmp(buf + 2, instance, 4)) return 0;
    end = buf + n;
    p = memchr(buf + 7, 0, n - 7);
    if (!p || p - (buf + 7) >= HC_N6_IDENTITY_CAP ||
        (identity && !hcSame(identity, (const char *)buf + 7))) return 0;
    ++p;
    for (i = 0; i < HC_N6_FILES; ++i) {
        staged[i] = "";
        if (buf[0] == 1) continue;
        zero = memchr(p, 0, end - p);
        if (!zero) return 0;
        staged[i] = (const char *)p;
        if (i == HC_N6_COMPANION_FILE && buf[1]) {
            if (*p) return 0;
        } else if (!hcN6StageName(staged[i])) return 0;
        p = zero + 1;
    }
    if (*staged[0] && hcSame(staged[0], staged[1])) return 0;
    for (i = 0; i < HC_N6_VALUES; ++i)
        if (!hcN6Snapshot(&p, end, &before[i], 0) || !hcN6Snapshot(&p, end, &after[i], 0)) return 0;
    return p == end && !before[HC_N6_CLEANUP].present && hcN6ValidRecord(record) &&
        record->data[0] == HC_N6_ALL_FILES &&
        (!after[HC_N6_COMPANION].present || hcN6ValidAlias(&after[HC_N6_COMPANION]));
}

static int hcN6IntentClear(const HcN6NetOps *ops)
{
    return ops->intent(ops->context, HC_N6_INTENT_CLEAR, NULL, NULL) == 1 &&
        ops->flush(ops->context);
}

static int hcN6Recover(const HcN6NetOps *ops, const char *system, const char *instance,
                       const char *stub, HcValue *current, int rollback)
{
    unsigned char *buf = malloc(HC_N6_INTENT_CAP);
    unsigned n = HC_N6_INTENT_CAP, i;
    HcValue *before = NULL, *after, *record, *live = &current[HC_N6_CLEANUP];
    char paths[HC_N6_FILES][HC_PATH_CAP], dos[13];
    char stagedPaths[HC_N6_FILES][HC_PATH_CAP];
    const HcValue *alias;
    const char *leaf, *staged[HC_N6_FILES];
    unsigned stagedMask = 0;
    int read, result = -1, committed = 1;
    if (!buf) return -1;
    read = ops->intent(ops->context, HC_N6_INTENT_READ, buf, &n);
    if (read != 1) {
        if (!read) result = 0;
        goto done;
    }
    before = hcN6AllocValues(2 * HC_N6_VALUES);
    if (!before || !hcN6IntentDecode(buf, n, instance, ops->identity, before, staged)) goto done;
    after = before + HC_N6_VALUES;
    record = &after[HC_N6_CLEANUP];
    alias = &after[HC_N6_COMPANION];
    leaf = (const char *)record->data + HC_N6_FILE_LEAF;
    if (hcN6PrivateLeaf(leaf) || !hcN6Paths(system, leaf, stub, paths) ||
        !hcN6PlainBinding(&before[HC_N6_DRIVER], &before[HC_N6_VXDS], leaf)) goto done;
    if (live->present && (!hcN6ValidRecord(live) || live->size != record->size ||
        memcmp(live->data + 1, record->data + 1, record->size - 1))) goto done;
    for (i = 0; i < HC_N6_FILES; ++i) {
        int state;
        if (!*staged[i]) continue;
        if (!hcJoin(stagedPaths[i], system, staged[i])) goto done;
        state = hcN6CheckOwned(ops, stagedPaths[i], record, (int)i);
        if (state < 0) goto done;
        if (state) stagedMask |= 1U << i;
    }
    for (i = 0; i < HC_N6_CLEANUP; ++i) {
        if (!hcN6Equal(&current[i], &after[i])) {
            committed = 0;
            if (!hcN6Equal(&current[i], &before[i])) goto done;
        }
    }
    /* Match the journal's values and file identities, with a DOS name
     * check only when the journal recorded one. */
    if (!rollback && committed && !stagedMask && live->present && live->data[0] == HC_N6_ALL_FILES &&
        hcN6LiveBinding(current, stub, leaf) &&
        hcN6CheckOwned(ops, paths[HC_N6_STUB_FILE], record, HC_N6_STUB_FILE) == 1 &&
        hcN6CheckOwned(ops, paths[HC_N6_COMPANION_FILE], record, HC_N6_COMPANION_FILE) == 1 &&
        (!alias->present || (hcN6DosName(ops, paths[HC_N6_COMPANION_FILE], dos, sizeof(dos)) &&
                            hcSame(dos, (const char *)alias->data)))) {
        if (ops->flush(ops->context) && hcN6IntentClear(ops)) result = 1;
        goto done;
    }
    for (i = sizeof(hcN6CommitOrder) / sizeof(hcN6CommitOrder[0]); i; ) {
        int which = hcN6CommitOrder[--i];
        if (!hcN6Equal(&current[which], &before[which]) &&
            !ops->write(ops->context, hcN6Kind(ops)->values[which], &before[which])) goto done;
    }
    if (!ops->flush(ops->context)) goto done;
    if (live->present) {
        live->data[0] &= (unsigned char)~stagedMask;
        if (!hcN6Cleanup(ops, paths, live, instance, buf[1])) goto done;
    }
    /* Make the cleared mask durable before removing the evidence of an
     * unsuccessful rename. */
    for (i = 0; i < HC_N6_FILES; ++i)
        if ((stagedMask & (1U << i)) && !ops->remove(ops->context, stagedPaths[i])) goto done;
    if (hcN6IntentClear(ops)) result = 1;
done:
    free(before);
    free(buf);
    return result;
}

static int hcN6Commit(const HcN6NetOps *ops, const char *instance, int borrowed,
                      char staged[HC_N6_FILES][HC_PATH_CAP],
                      HcValue *before, HcValue *after)
{
    unsigned i;
    if (!hcN6IntentSave(ops, instance, borrowed, staged, before, after)) return 0;
    for (i = 0; i < sizeof(hcN6CommitOrder) / sizeof(hcN6CommitOrder[0]); ++i) {
        int which = hcN6CommitOrder[i];
        if ((which == HC_N6_GUID && before[which].present) ||
            (which == HC_N6_DEVICE && !before[which].present && !after[which].present)) continue;
        if (!ops->write(ops->context, hcN6Kind(ops)->values[which], &after[which])) return 0;
    }
    if (!ops->flush(ops->context)) return 0;
    /* The binding is durable. Leave it in place if finalizing the journal fails. */
    return hcN6IntentClear(ops) ? 1 : -1;
}

static int hcN6ReadValues(const HcN6NetOps *ops, HcValue *values)
{
    int i;
    for (i = 0; i < HC_N6_VALUES; ++i) {
        int read = ops->read(ops->context, hcN6Kind(ops)->values[i], &values[i]);
        if (read < 0 || (read && values[i].size > sizeof(values[i].data))) return 0;
        values[i].present = read;
    }
    return 1;
}

static int hcN6SameDevice(const HcValue *device, const char *identity)
{
    return device->type == 1 && hcString(device) && hcSame((const char *)device->data, identity);
}

static int hcN6Adopt(const HcN6NetOps *ops, const char *system, const char *source,
                     const char *instance, const char *stub, const unsigned char *expected,
                     HcValue *before, HcValue *after, const char **why)
{
    char paths[HC_N6_FILES][HC_PATH_CAP], installed[HC_PATH_CAP], template[HC_PATH_CAP];
    char staged[HC_N6_FILES][HC_PATH_CAP] = {{0}};
    unsigned char *driver = NULL, *input = NULL, *files[HC_N6_FILES] = {NULL, NULL};
    const unsigned char *stubImage;
    unsigned long sizes[HC_N6_FILES], length, inputSize, pe;
    const char *leaf = hcPathLeaf(source), *base;
    HcValue *record = &after[HC_N6_CLEANUP], *image = &after[HC_N6_IMAGE];
    HcValue *alias = &after[HC_N6_COMPANION];
    int i, rc = 0, absent, dosLength, companionExists, stubExists, borrowed = 0, recovering = 0, committed;
    int state, retired = 0;
    const char *names[2];
    int repeat = expected && before[HC_N6_CLEANUP].present;
    unsigned char digest[HC_N6_SHA_SIZE];
    HcValue placing;
    char guid[HC_N6_GUID_CAP], dos[13];
    const HcN6Scheme *k = hcN6Kind(ops);

    *why = "vendor SYS must match the Net instance's single SYS binding";
    if (strlen(leaf) > 255) return 0;
    hcN6SetString(image, leaf);
    if (!hcNetImage(image) || hcN6PrivateLeaf(leaf) ||
        (!repeat && !hcN6PlainBinding(&before[HC_N6_DRIVER], &before[HC_N6_VXDS], leaf))) return 0;
    *why = "another adoption or cleanup is already recorded for this Net instance";
    for (i = HC_N6_SAVED_DRIVER; i < HC_N6_VALUES; ++i)
        if (!repeat && i != HC_N6_GUID && before[i].present) return 0;
    for (i = 0; k->conflicts[i]; ++i)
        if (ops->read(ops->context, k->conflicts[i], record) != 0) return 0;

    *why = "cannot form paths in SYSTEM";
    if (!hcN6Paths(system, leaf, stub, paths) || !hcJoin(installed, system, leaf) ||
        !hcJoin(template, system, k->template)) return 0;
    *why = "a private stub or companion name is already in use or cannot be checked";
    companionExists = ops->exists(ops->context, paths[HC_N6_COMPANION_FILE]);
    stubExists = repeat ? 0 : ops->exists(ops->context, paths[HC_N6_STUB_FILE]);
    if (stubExists < 0 || companionExists < 0) return 0;
    *why = "cannot read the installed vendor SYS in SYSTEM";
    driver = ops->readFile(ops->context, installed, &length, &absent, 1);
    if (!driver && absent && expected && source == leaf && ops->package && *ops->package &&
        hcSame(hcPathLeaf(ops->package), leaf)) {
        /* Not yet placed by the copy queue: the SHA-256 check below pins
         * the package copy to the bytes the queue will place. */
        *why = "vendor SYS is not yet in SYSTEM and the package copy cannot be read";
        driver = ops->readFile(ops->context, ops->package, &length, &absent, 1);
    }
    if (!driver) goto done;
    if (source != leaf) {
        *why = "supplied SYS differs from the installed vendor image in SYSTEM";
        input = ops->readFile(ops->context, source, &inputSize, &absent, 1);
        if (!input || length != inputSize || memcmp(input, driver, length)) goto done;
        free(input);
        input = NULL;
    }
    *why = "carried driver image exceeds 16 MiB";
    if (length > HC_N6_IMAGE_CAP) goto done;
    *why = "the Windows 98 SE/Me miniport must be an x86 PE";
    if (length < 64) goto done;
    pe = hcU32(driver + 60);
    if (pe > length - 24 || hcU16(driver + pe + 4) != 0x14c) goto done;
    if (expected) {
        *why = "installed vendor SYS differs from the package SHA-256";
        WkSha256(driver, length, digest);
        if (memcmp(expected, digest, sizeof(digest))) goto done;
    }
    /* The NDIS 5 scheme has no manual adoption to skip the check (record 0148). */
    if (expected || k->ndis5) {
        *why = k->ndis5 ? "the selected image does not have unambiguous x86 NDIS 5 imports" :
            "the selected image does not have unambiguous x86 NDIS 6 imports";
        if (Wk6ClassifyRawImports(driver, length, NULL, NULL) != (WK6_IMPORT_CLASS)k->imports) goto done;
    }
    base = hcPathLeaf(paths[HC_N6_COMPANION_FILE]);
    files[HC_N6_COMPANION_FILE] = k->ndis5 ?
        HcNdis5Companion(driver, length, base, ops->me, &sizes[HC_N6_COMPANION_FILE], why) :
        HcNdis6Companion(driver, length, base, &sizes[HC_N6_COMPANION_FILE], why);
    if (!files[HC_N6_COMPANION_FILE]) goto done;
    *why = "the generated companion does not contain the installed SYS bytes";
    if (HcCompanionMatches(driver, length, files[HC_N6_COMPANION_FILE],
        sizes[HC_N6_COMPANION_FILE]) != HC_COMPANION_MATCH) goto done;
    *why = k->ndis5 ? "SYSTEM\\WKN51\\WKN51R.SYS is not a valid template; repair the NDIS layer" :
        "SYSTEM\\WKN51\\WKN6R.SYS is not a valid template; repair the NDIS layer";
    files[HC_N6_STUB_FILE] = ops->readFile(ops->context, template, &sizes[HC_N6_STUB_FILE], &absent, 0);
    stubImage = files[HC_N6_STUB_FILE];
    if (!stubImage) goto done;
    length = sizes[HC_N6_STUB_FILE];
    if (length < 64 || memcmp(stubImage, "MZ", 2)) goto done;
    pe = hcU32(stubImage + 60);
    if (pe < 64 || pe > length - 24 || memcmp(stubImage + pe, "PE\0\0", 4) ||
        hcU16(stubImage + pe + 4) != 0x14c) goto done;

    if (!hcN6Record(record, leaf)) goto done;
    record->data[0] = HC_N6_ALL_FILES;
    for (i = 0; i < HC_N6_FILES; ++i)
        WkSha256(files[i], sizes[i], record->data + 1 + i * HC_N6_SHA_SIZE);
    *why = "existing companion is foreign, unreadable or has conflicting owners";
    if (companionExists) {
        input = ops->readFile(ops->context, paths[HC_N6_COMPANION_FILE], &inputSize, &absent, 1);
        if (!input || inputSize != sizes[HC_N6_COMPANION_FILE] ||
            memcmp(input, files[HC_N6_COMPANION_FILE], inputSize)) goto done;
        dosLength = hcN6DosName(ops, paths[HC_N6_COMPANION_FILE], dos, sizeof(dos));
        if (dosLength <= 0 || !WkN51DosCompanion(dos, (unsigned)dosLength)) goto done;
        if (repeat) {
            if ((ops->identity && !hcN6SameDevice(&before[HC_N6_DEVICE], ops->identity)) ||
                hcN6Owner(hcN6Kind(ops), before, instance, record, dos, 1) != 1 ||
                !hcN6Equal(&before[HC_N6_CLEANUP], record) ||
                hcN6CheckOwned(ops, paths[HC_N6_STUB_FILE], record, HC_N6_STUB_FILE) != 1) goto done;
            /* An earlier clear can be visible even if its flush failed. */
            if (!ops->flush(ops->context)) {
                *why = "adoption recovery outstanding; retry with the adapter disabled";
                rc = -1;
                goto done;
            }
            *why = "already adopted; original Net binding preserved";
            rc = 1;
            goto done;
        }
        /* 1: another managed owner shares it. 0: no Net instance, pending
         * removal or journal names it, and its bytes are exactly the
         * regenerated companion: the leftover of an install that SETUPX
         * rolled back after the commit (a cancelled wizard installs the
         * NULL driver and deletes the Net key). Reuse it as borrowed:
         * this transaction's rollback keeps it, and release removes it
         * once nothing references it. */
        state = ops->owners(ops->context, instance, record, dos, 1);
        if (state < 0) goto done;
        if (!state) {
            /* Sharing mode also answers 0 for a delete-phase record or a
             * pending removal of another instance: neither lends a live
             * binding, yet both still reference the companion. The plain
             * count must be 0 too, and no Net key, managed or not, may
             * name the companion by its leaf or DOS alias. */
            names[0] = base;
            names[1] = dos;
            if (ops->owners(ops->context, instance, record, dos, 0) != 0) goto done;
            *why = "a Net key still names the leftover companion";
            if (ops->named(ops->context, names, 2) != 0) goto done;
        }
        borrowed = 1;
    } else if (repeat || ops->owners(ops->context, instance, record, NULL, 0) != 0) goto done;
    if (stubExists) {
        /* WK6RNNNN.SYS is private to this Net instance, which holds no
         * Route B record here (checked above) and has no pending removal
         * (checked by the transaction). A file there with exactly the
         * template's bytes that no Net key names is a rolled-back
         * install's leftover. It is set aside below, verified under an
         * exclusive handle, and becomes the staged copy that is placed
         * again. Any other file stays. */
        *why = "a private stub name is already in use by a file other than the current template";
        input = ops->readFile(ops->context, paths[HC_N6_STUB_FILE], &inputSize, &absent, 0);
        if (!input || inputSize != sizes[HC_N6_STUB_FILE] ||
            memcmp(input, files[HC_N6_STUB_FILE], inputSize)) goto done;
        free(input);
        input = NULL;
        *why = "a Net key still names the leftover private stub";
        if (hcN6Named(ops, paths[HC_N6_STUB_FILE]) != 0) goto done;
    }

    *why = "cannot generate NetCfgInstanceId";
    after[HC_N6_GUID] = before[HC_N6_GUID];
    if (!after[HC_N6_GUID].present) {
        if (!ops->guid(guid, sizeof(guid))) goto done;
        hcN6SetString(&after[HC_N6_GUID], guid);
    }
    if (ops->identity) hcN6SetString(&after[HC_N6_DEVICE], ops->identity);
    after[HC_N6_SAVED_DRIVER] = before[HC_N6_DRIVER];
    after[HC_N6_SAVED_VXDS] = before[HC_N6_VXDS];
    hcN6SetString(&after[HC_N6_DRIVER], stub);
    after[HC_N6_VXDS] = after[HC_N6_DRIVER];
    *why = "cannot stage the private companion or stub";
    for (i = 0; i < HC_N6_FILES; ++i) {
        if (i == HC_N6_COMPANION_FILE && borrowed) continue;
        if (i == HC_N6_STUB_FILE && stubExists) {
            /* The journal records staging names, not a file set aside
             * before it: the intent below names this one. A stop before
             * it leaves a staging copy of the template and a free stub
             * name, which the next adoption does not need. */
            *why = "the leftover private stub changed or could not be set aside";
            state = ops->retire(ops->context, paths[i], files[i], sizes[i], staged[i]);
            if (state < 0) {
                *why = "the leftover private stub changed while being set aside; "
                    "it is kept under a STR*.TMP name in SYSTEM";
                staged[i][0] = 0;
                rc = -1;
            }
            if (state != 1) {
                staged[i][0] = 0;
                goto done;
            }
            retired = 1;
            *why = "cannot stage the private companion or stub";
            continue;
        }
        if (!ops->stage(ops->context, staged[i], files[i], sizes[i])) goto done;
    }
    *why = "cannot record cleanup information";
    recovering = 1;
    if (!hcN6IntentSave(ops, instance, borrowed, staged, before, after)) goto rollback;
    placing = *record;
    placing.data[0] = 0;
    if (!hcN6SaveRecord(ops, &placing)) goto rollback;

    for (i = HC_N6_FILES; i > 0; ) {
        --i;
        placing.data[0] |= (unsigned char)(1 << i);
        *why = "cannot record cleanup information";
        if (!hcN6SaveRecord(ops, &placing)) goto rollback;
        if (i == HC_N6_COMPANION_FILE && borrowed) continue;
        *why = "cannot place the private companion or stub without replacing an existing file";
        if (ops->place(ops->context, staged[i], paths[i]) != 1) goto rollback;
    }
    /* A staged copy is closed before it is moved: the bytes now under
     * each placed name must still be the recorded ones before the binding
     * names them. A mismatch rolls back, and recovery keeps the file. */
    *why = "a placed private stub or companion changed before the commit";
    for (i = 0; i < HC_N6_FILES; ++i)
        if (hcN6CheckOwned(ops, paths[i], record, i) != 1) goto rollback;
    dosLength = hcN6DosName(ops, paths[HC_N6_COMPANION_FILE], dos, sizeof(dos));
    *why = "cannot form a DOS name for the companion";
    if (dosLength <= 0 || !WkN51DosCompanion(dos, (unsigned)dosLength)) goto rollback;
    hcN6SetString(alias, dos);
    *why = "registry update failed; original Net values restored";
    committed = hcN6Commit(ops, instance, borrowed, staged, before, after);
    if (!committed) goto rollback;
    if (committed < 0) {
        *why = "adoption recovery outstanding; retry with the adapter disabled";
        rc = -1;
        goto done;
    }
    *why = "adopted; original Net binding saved";
    rc = 1;
    goto done;
rollback:
    recovering = hcN6ReadValues(ops, before) ?
        hcN6Recover(ops, system, instance, stub, before, 1) : -1;
    if (recovering < 0) {
        *why = "adoption recovery outstanding; retry with the adapter disabled";
        rc = -1;
    }
done:
    if (!recovering) {
        /* A leftover stub set aside goes back under its name. If it
         * cannot, it is deleted only while it still holds the template's
         * bytes, which every adoption regenerates; anything else stays. */
        if (retired && *staged[HC_N6_STUB_FILE] &&
            (ops->place(ops->context, staged[HC_N6_STUB_FILE], paths[HC_N6_STUB_FILE]) == 1 ||
             hcN6CheckOwned(ops, staged[HC_N6_STUB_FILE], record, HC_N6_STUB_FILE) != 1)) {
            if (ops->exists(ops->context, staged[HC_N6_STUB_FILE]) != 0) {
                *why = "a leftover private stub set aside changed and cannot go back; "
                    "it is kept under a STR*.TMP name in SYSTEM";
                rc = -1;
            }
            staged[HC_N6_STUB_FILE][0] = 0;
        }
        for (i = 0; i < HC_N6_FILES; ++i)
            if (*staged[i] && !ops->remove(ops->context, staged[i])) {
                *why = "cannot remove a staging file";
                rc = -1;
            }
    }
    free(input);
    free(driver);
    for (i = 0; i < HC_N6_FILES; ++i) free(files[i]);
    return rc;
}

static int hcN6Release(const HcN6NetOps *ops, const char *system, const char *instance, const char *stub,
                       HcValue *before, HcValue *after, const char **why)
{
    static const int order[] = {HC_N6_DRIVER, HC_N6_VXDS, HC_N6_IMAGE,
        HC_N6_COMPANION, HC_N6_SAVED_DRIVER, HC_N6_SAVED_VXDS, HC_N6_DEVICE};
    HcValue *record = &before[HC_N6_CLEANUP];
    const char *driver = hcNetImage(&before[HC_N6_DRIVER]), *vxds = hcNetImage(&before[HC_N6_VXDS]);
    const char *leaf, *image = hcNetImage(&before[HC_N6_IMAGE]);
    const HcValue *alias = &before[HC_N6_COMPANION];
    char paths[HC_N6_FILES][HC_PATH_CAP], dos[13];
    int i, state[HC_N6_FILES], rc;
    *why = "no managed adoption; remove or rebind a manually routed adapter before removing its files";
    if (!record->present) {
        static const int stray[] = {HC_N6_IMAGE, HC_N6_COMPANION};
        if ((!before[HC_N6_IMAGE].present && !alias->present) ||
            before[HC_N6_SAVED_DRIVER].present || before[HC_N6_SAVED_VXDS].present ||
            before[HC_N6_DEVICE].present ||
            (before[HC_N6_DRIVER].present && (!driver || hcSame(driver, stub) ||
                                               hcSame(driver, hcN6Kind(ops)->templateLeaf))) ||
            (before[HC_N6_VXDS].present && (!vxds || hcSame(vxds, stub) ||
                                             hcSame(vxds, hcN6Kind(ops)->templateLeaf)))) return 0;
        rc = hcN6Apply(ops, before, after, stray, sizeof(stray) / sizeof(stray[0]));
        *why = rc == 1 ? "cleared leftover Route B image and companion values" :
            rc < 0 ? "registry cleanup and rollback failed; check Net values before retrying" :
            "registry cleanup failed; Net values restored";
        return rc;
    }
    *why = "cannot validate the Route B cleanup record";
    if (!hcN6ValidRecord(record)) return 0;
    leaf = (const char *)record->data + HC_N6_FILE_LEAF;
    if (hcN6PrivateLeaf(leaf) || !hcN6Paths(system, leaf, stub, paths)) return 0;

    *why = "an owned stub or companion changed or could not be checked; files preserved";
    for (i = 0; i < HC_N6_FILES; ++i) {
        state[i] = 0;
        if (record->data[0] & (1 << i)) {
            state[i] = hcN6CheckOwned(ops, paths[i], record, i);
            if (state[i] < 0) return 0;
        }
    }
    *why = "current Net binding or saved values changed; files preserved";
    if (before[HC_N6_IMAGE].present) {
        if (record->data[0] != HC_N6_ALL_FILES || !image || !hcSame(image, leaf) ||
            (before[HC_N6_DEVICE].present &&
             (before[HC_N6_DEVICE].type != 1 || !hcString(&before[HC_N6_DEVICE]) ||
              (ops->identity && !hcN6SameDevice(&before[HC_N6_DEVICE], ops->identity)))) ||
            !hcN6PlainBinding(&before[HC_N6_SAVED_DRIVER], &before[HC_N6_SAVED_VXDS], leaf) ||
            !driver || !vxds || !hcSame(driver, stub) || !hcSame(vxds, stub) ||
            !hcString(alias) || alias->type != 1 || alias->size > sizeof(dos) ||
            !WkN51DosCompanion((const char *)alias->data, (unsigned)alias->size - 1) ||
            (state[HC_N6_COMPANION_FILE] && (!hcN6DosName(ops, paths[HC_N6_COMPANION_FILE], dos, sizeof(dos)) ||
                !hcSame(dos, (const char *)alias->data)))) return 0;
        after[HC_N6_DRIVER] = before[HC_N6_SAVED_DRIVER];
        after[HC_N6_VXDS] = before[HC_N6_SAVED_VXDS];
        rc = hcN6Apply(ops, before, after, order, sizeof(order) / sizeof(order[0]));
        if (rc != 1) {
            *why = rc < 0 ? "release and registry rollback failed; check Net values before retrying" :
                "registry write failed; routed Net values restored";
            return rc;
        }
    } else if (before[HC_N6_SAVED_DRIVER].present || before[HC_N6_SAVED_VXDS].present ||
               alias->present || before[HC_N6_DEVICE].present || (before[HC_N6_DRIVER].present && (!driver || hcSame(driver, stub))) ||
               (before[HC_N6_VXDS].present && (!vxds || hcSame(vxds, stub)))) return 0;

    *why = "released; keep disabled until the adapter is removed or bound to a native driver";
    if (hcN6Cleanup(ops, paths, record, instance, 0)) return 1;
    *why = "original Net binding restored; retry ndis6 release to finish file cleanup";
    return -1;
}

static int hcN6NetTransaction(const HcN6NetOps *ops, const char *system, const char *instance,
                              const char *source, const unsigned char *expected, const char **why)
{
    HcValue *values;
    char stub[13];
    int rc = 0, pending;
    *why = "Route B transaction callbacks are incomplete";
    if (!ops || !ops->read || !ops->write || !ops->flush || !ops->exists ||
        !ops->readFile || !ops->stage || !ops->place || !ops->remove || !ops->dosName ||
        !ops->guid || !ops->intent || !ops->owners || !ops->pending || !ops->retire ||
        !ops->named) return 0;
    *why = "invalid Net class instance or Enum identity";
    if (!hcN6Instance(instance) || (ops->identity && strlen(ops->identity) >= HC_N6_IDENTITY_CAP)) return 0;
    pending = ops->pending(ops->context, instance);
    if (pending) {
        *why = pending < 0 ? "cannot read pending Net removal" : "Net instance has a pending removal";
        return pending < 0 ? -1 : 0;
    }
    hcN6Stub(stub, hcN6Kind(ops), instance);
    *why = "cannot allocate Net class values";
    values = hcN6AllocValues(2 * HC_N6_VALUES);
    if (!values) return 0;
    *why = "cannot read Net class values";
    if (hcN6ReadValues(ops, values)) {
        int recovered = hcN6Recover(ops, system, instance, stub, values, 0);
        if (recovered < 0) {
            *why = "cannot recover an interrupted Route B adoption";
            rc = -1;
        } else if (recovered && !hcN6ReadValues(ops, values)) {
            *why = "cannot reread Net class values after Route B recovery";
            rc = -1;
        } else {
            rc = source ? hcN6Adopt(ops, system, source, instance, stub, expected,
                                   values, values + HC_N6_VALUES, why) :
                hcN6Release(ops, system, instance, stub, values, values + HC_N6_VALUES, why);
        }
    }
    free(values);
    return rc;
}

static int HcNdis6Net(const HcN6NetOps *ops, const char *system, const char *instance,
                      const char *source, const char **why)
{
    return hcN6NetTransaction(ops, system, instance, source, NULL, why);
}

static int hcN6Expected(const char *text, unsigned char *digest)
{
    unsigned i;
    for (i = 0; i < 64; ++i) {
        int c = hcLower(*text++), value;
        if (c >= '0' && c <= '9') value = c - '0';
        else if (c >= 'a' && c <= 'f') value = c - 'a' + 10;
        else return 0;
        if (i & 1) digest[i / 2] |= (unsigned char)value;
        else digest[i / 2] = (unsigned char)(value << 4);
    }
    return !*text;
}

static int HcNdis6NetAdopt(const HcN6NetOps *ops, const char *system, const char *instance,
                           const char *leaf, const char *expected, const char **why)
{
    unsigned char digest[HC_N6_SHA_SIZE];
    HcValue name;
    *why = "invalid Route B vendor leaf or SHA-256";
    if (!leaf || !expected || strlen(leaf) > 255 || !hcN6Expected(expected, digest)) return 0;
    hcN6SetString(&name, leaf);
    if (!hcNetImage(&name) || hcPathLeaf(leaf) != leaf) return 0;
    return hcN6NetTransaction(ops, system, instance, leaf, digest, why);
}
