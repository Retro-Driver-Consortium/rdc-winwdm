/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <string.h>
#include "wkclaim.h"

#define CLAIM_MAGIC "WKC1"
#define ATTR_DIRECTORY 0x10UL
#define ATTR_REPARSE_POINT 0x400UL

/* Win32 access rights. */
#define R_DELETE 0x00010000UL
#define R_WRITE_DAC 0x00040000UL
#define R_WRITE_OWNER 0x00080000UL
#define R_GENERIC_ALL 0x10000000UL
#define R_GENERIC_WRITE 0x40000000UL
#define R_WRITE_DATA 0x0002UL      /* FILE_ADD_FILE on a folder, KEY_SET_VALUE on a key */
#define R_APPEND_DATA 0x0004UL     /* FILE_ADD_SUBDIRECTORY, KEY_CREATE_SUB_KEY */
#define R_DELETE_CHILD 0x0040UL

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned long get32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 |
           (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

/* At most WKCLAIM_PATH - 1 bytes; the rest of the field stays zero. */
static void copy_path(unsigned char *out, const char *path)
{
    size_t len = strlen(path);

    if (len >= WKCLAIM_PATH)
        len = WKCLAIM_PATH - 1;
    memcpy(out, path, len);
}

void WkclaimEncode(const WkclaimRecord *record, unsigned char *data)
{
    unsigned char *p = data;

    memset(data, 0, WKCLAIM_SIZE);
    memcpy(p, CLAIM_MAGIC, 4);
    p += 4;
    put32(p, record->state);
    p += 4;
    memcpy(p, record->digest, 32);
    p += 32;
    put32(p, record->id.volume);
    put32(p + 4, record->id.index_high);
    put32(p + 8, record->id.index_low);
    put32(p + 12, record->id.size_high);
    put32(p + 16, record->id.size_low);
    p += 20;
    copy_path(p, record->staged);
    p += WKCLAIM_PATH;
    copy_path(p, record->target);
}

static int text(char *out, const unsigned char *in)
{
    if (!memchr(in, 0, WKCLAIM_PATH) || !in[0])
        return 0;
    strcpy(out, (const char *)in);
    return 1;
}

int WkclaimDecode(WkclaimRecord *record, const unsigned char *data, size_t size)
{
    const unsigned char *p = data;

    memset(record, 0, sizeof(*record));
    if (size != WKCLAIM_SIZE || memcmp(p, CLAIM_MAGIC, 4))
        return 0;
    p += 4;
    record->state = (unsigned)get32(p);
    if (record->state < WKCLAIM_STAGED || record->state > WKCLAIM_WITHDRAWN)
        return 0;
    p += 4;
    memcpy(record->digest, p, 32);
    p += 32;
    record->id.volume = get32(p);
    record->id.index_high = get32(p + 4);
    record->id.index_low = get32(p + 8);
    record->id.size_high = get32(p + 12);
    record->id.size_low = get32(p + 16);
    p += 20;
    return text(record->staged, p) && text(record->target, p + WKCLAIM_PATH);
}

int WkclaimName(const char *name)
{
    size_t i, len = strlen(name);

    if (!len || len >= WKCLAIM_NAME)
        return 0;
    for (i = 0; i < len; ++i) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '-' || c == '_'))
            return 0;
    }
    return 1;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

int WkclaimUnder(const char *path, const char *root)
{
    size_t len = strlen(root), i;
    const char *rest;

    if (len < 2 || len >= WKCLAIM_PATH || strlen(path) >= WKCLAIM_PATH)
        return 0;
    /* The root itself: a drive folder or a network folder, absolute. */
    if (!((root[1] == ':' && root[2] == '\\' && len > 3) ||
          (root[0] == '\\' && root[1] == '\\' && len > 2)) ||
        root[len - 1] == '\\')
        return 0;
    for (i = 0; i < len; ++i)
        if (lower((unsigned char)path[i]) != lower((unsigned char)root[i]))
            return 0;
    if (path[len] != '\\' || !path[len + 1])
        return 0;
    rest = path + len;
    /* No stream names, forward slashes or wildcards anywhere. */
    if (strchr(path + 2, ':') || strchr(path, '/') || strchr(path, '*') || strchr(path, '?'))
        return 0;
    while (*rest == '\\') {
        const char *end = strchr(rest + 1, '\\');
        size_t part = end ? (size_t)(end - rest - 1) : strlen(rest + 1);

        /* Win32 drops a component's trailing dots and spaces ("..." and
         * ".. " name the parent), so no component may end in either. */
        if (!part || rest[part] == '.' || rest[part] == ' ')
            return 0;
        if (!end)
            break;
        rest = end;
    }
    return 1;
}

static int same_path(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return !*a && !*b;
}

int WkclaimStagedPath(char *out, const char *target, enum WkclaimStaged form)
{
    static const char *const suffix[] = { ".KNW", ".KMDFNEW", ".WKNEW" };
    const char *name = strrchr(target, '\\'), *dot;
    size_t keep, add = strlen(suffix[form]);

    name = name ? name + 1 : target;
    dot = strchr(name, '.');
    /* NAME.EXT becomes NAME plus the new extension; any other final name
     * (no dot, or more than one) keeps itself whole. */
    keep = form == WKCLAIM_STAGED_FILE && dot && dot > name && !strchr(dot + 1, '.') && dot[1]
           ? (size_t)(dot - target) : strlen(target);
    if (!*name || keep + add >= WKCLAIM_PATH)
        return 0;
    memcpy(out, target, keep);
    memcpy(out + keep, suffix[form], add + 1);
    /* A final name that already carries the staged extension has no staged name. */
    return !same_path(out, target);
}

int WkclaimOwnPaths(const WkclaimRecord *record, const char *root, const char *boot)
{
    char staged[WKCLAIM_PATH];
    int form;

    if (WkclaimUnder(record->target, root) && WkclaimUnder(record->staged, root))
        return 1;
    if (!boot || !same_path(record->target, boot))
        return 0;
    /* The staged name this release writes, or the one an earlier release
     * wrote and recorded. */
    for (form = WKCLAIM_STAGED_FILE; form <= WKCLAIM_EARLIER_FILE; ++form)
        if (WkclaimStagedPath(staged, boot, (enum WkclaimStaged)form) &&
            same_path(record->staged, staged))
            return 1;
    return 0;
}

int WkclaimJournalPath(char *out, const char *base, const char *slot, const char *suffix)
{
    size_t base_len = strlen(base), slot_len = strlen(slot), suffix_len = strlen(suffix);

    if (base_len >= WKCLAIM_PATH || slot_len >= WKCLAIM_PATH - base_len ||
        suffix_len >= WKCLAIM_PATH - base_len - slot_len)
        return 0;
    memcpy(out, base, base_len);
    memcpy(out + base_len, slot, slot_len);
    memcpy(out + base_len + slot_len, suffix, suffix_len + 1);
    return 1;
}

int WkclaimSameDirectory(const WkclaimIdentity *expected, const WkclaimIdentity *seen,
                         unsigned long attrs)
{
    return (attrs & (ATTR_DIRECTORY | ATTR_REPARSE_POINT)) == ATTR_DIRECTORY &&
           expected->volume == seen->volume && expected->index_high == seen->index_high &&
           expected->index_low == seen->index_low;
}

enum WkclaimVerdict WkclaimJudge(const WkclaimRecord *record, enum WkclaimSeen seen,
                                 const WkclaimIdentity *id, unsigned long attrs,
                                 const unsigned char *digest)
{
    if (seen == WKCLAIM_ABSENT)
        return WKCLAIM_GONE;
    if (seen != WKCLAIM_OPENED)
        return WKCLAIM_RETRY;
    if (attrs & (ATTR_DIRECTORY | ATTR_REPARSE_POINT))
        return WKCLAIM_FOREIGN;
    /* Another file at the path, even one of the same size or the same bytes. */
    if (id->volume != record->id.volume || id->index_high != record->id.index_high ||
        id->index_low != record->id.index_low || id->size_high != record->id.size_high ||
        id->size_low != record->id.size_low) {
        /* A claim still in its staged state whose bytes are found under
         * another identity: on a FAT drive the rename alone changes the
         * file index, so this may be Setup's own file: kept, never lost. */
        if (record->state == WKCLAIM_STAGED && digest && !memcmp(digest, record->digest, 32))
            return WKCLAIM_AMBIGUOUS;
        return WKCLAIM_FOREIGN;
    }
    if (!digest)
        return WKCLAIM_RETRY;
    /* The same file written over in place. */
    if (memcmp(digest, record->digest, 32))
        return WKCLAIM_FOREIGN;
    return WKCLAIM_DELETE;
}

unsigned long WktrustRights(enum WktrustRole role)
{
    unsigned long common = R_WRITE_DAC | R_WRITE_OWNER | R_GENERIC_ALL;

    switch (role) {
    case WKTRUST_FILE:
        return common | R_DELETE | R_GENERIC_WRITE | R_WRITE_DATA | R_APPEND_DATA;
    case WKTRUST_EXEC_DIR:
        return common | R_DELETE | R_GENERIC_WRITE | R_WRITE_DATA | R_APPEND_DATA | R_DELETE_CHILD;
    case WKTRUST_ANCESTOR:
        return common | R_DELETE | R_DELETE_CHILD;
    case WKTRUST_KEY:
        return common | R_DELETE | R_GENERIC_WRITE | R_WRITE_DATA | R_APPEND_DATA;
    }
    return ~0UL;
}

int WktrustOpen(enum WktrustRole role, int owner_trusted, int dacl_present,
                const WktrustAce *aces, unsigned count)
{
    unsigned long rights = WktrustRights(role);
    unsigned i;

    if (!owner_trusted || !dacl_present)
        return 1;
    for (i = 0; i < count; ++i) {
        if (aces[i].type != WKTRUST_ALLOWED || (aces[i].flags & WKTRUST_INHERIT_ONLY) ||
            aces[i].trusted)
            continue;
        if (aces[i].mask & rights)
            return 1;
    }
    return 0;
}

/* The intent is durable before Start changes. Only that intermediate
 * receipt can explain either setting after an interruption. */
enum WkclaimBootAction WkclaimBootRemoval(enum WkclaimBootPhase phase,
                                         enum WkclaimBootStart start, int files_released)
{
    switch (phase) {
    case WKCLAIM_BOOT_UNRECORDED:
        if (start == WKCLAIM_BOOT_ABSENT)
            return WKCLAIM_BOOT_READY;
        if (start == WKCLAIM_BOOT_ENABLED)
            return WKCLAIM_BOOT_DISABLE;
        break;
    case WKCLAIM_BOOT_DETACHING:
        if (start == WKCLAIM_BOOT_ENABLED)
            return WKCLAIM_BOOT_DISABLE;
        break;
    case WKCLAIM_BOOT_RETIRING:
        if (start == WKCLAIM_BOOT_ENABLED)
            return WKCLAIM_BOOT_DISABLE;
        if (start == WKCLAIM_BOOT_DISABLED)
            return WKCLAIM_BOOT_FINISH;
        break;
    case WKCLAIM_BOOT_RETIRED:
        if (start == WKCLAIM_BOOT_DISABLED || (start == WKCLAIM_BOOT_ABSENT && files_released))
            return WKCLAIM_BOOT_READY;
        break;
    }
    return WKCLAIM_BOOT_REFUSE;
}
