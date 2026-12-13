/* Windows 95 Net class adoption (record 0151, section 3.3).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

enum { HC_95_VXDS, HC_95_ORIGINAL, HC_95_IMAGE, HC_95_LOADER, HC_95_VALUES };
static const char *const hcNdis95Values[] = {
    "DeviceVxDs", "WkNdis95OriginalVxDs", "WkNdis95Image", "DevLoader"
};

enum { HC_95_ADOPT, HC_95_RELEASE, HC_95_INUSE };
enum { HC_95_FAILED = -1, HC_95_SKIP, HC_95_CHANGED, HC_95_ADOPTED, HC_95_UNANSWERED };

typedef struct {
    void *context;
    int (*read)(void *, int, HcValue *);
    int (*write)(void *, int, const HcValue *);
    /* 1 with malloc-owned data, 0 absent, -1 unreadable. */
    int (*readFile)(void *, const char *, unsigned char **, unsigned long *);
    int (*readCopy)(void *, const char *, unsigned char **, unsigned long *);
    /* 1 named by an instance value, 0 unreferenced, -1 unreadable. */
    int (*referencesCopy)(void *, const char *);
    /* 1 made, 0 failed without creating a file, -1 failed with a file to remove. */
    int (*copy)(void *, const char *, const unsigned char *, unsigned long);
    int (*patch)(void *, unsigned long, const char *);
    int (*remove)(void *, const char *); /* success includes an absent file */
} HcNdis95Ops;

static const char *hc95String(const HcValue *v)
{
    return v->type == 1 && hcString(v) ? (const char *)v->data : NULL;
}

static int hc95Target(const char *name, char target[16])
{
    size_t i, n;
    if (!name) return 0;
    n = strlen(name);
    if (n < 5 || n > 12 || !hcSame(name + n - 4, ".sys")) return 0;
    for (i = 0; i < n - 4; ++i) {
        int c = hcLower(name[i]);
        if ((c < 'a' || c > 'z') && (c < '0' || c > '9') && !strchr("_-$~!", c))
            return 0;
    }
    memset(target, 0, 16);
    for (i = 0; i < n; ++i) {
        int c = hcLower(name[i]);
        target[i] = (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    /* DOS device names can resolve to a device even with an extension. */
    if (n == 7 && (!memcmp(target, "CON", 3) || !memcmp(target, "PRN", 3) ||
                   !memcmp(target, "AUX", 3) || !memcmp(target, "NUL", 3))) return 0;
    if (n == 8 && target[3] >= '1' && target[3] <= '9' &&
        (!memcmp(target, "COM", 3) || !memcmp(target, "LPT", 3))) return 0;
    return 1;
}

static void hc95Module(void *context, const char *name)
{
    if (!hcSame(name, "ndis.sys")) *(int *)context = 0;
}

static int hc95NdisOnly(const unsigned char *data, unsigned long size)
{
    int only = 1;
    int read = hcWalkImageImports(data, size, hc95Module, &only, HC_MACHINE_X86);
    return read == 1 && only;
}

typedef struct {
    const unsigned char *data;
    unsigned long size;
    HcExports exports;
    int needsSupplement, unanswered, badTemplate;
} Hc95Imports;

typedef struct {
    const char *wanted;
    int found, invalid;
} Hc95TableLookup;

static int hc95TableName(void *context, const char *module, const char *name, unsigned long ordinal)
{
    Hc95TableLookup *lookup = (Hc95TableLookup *)context;
    (void)module;
    (void)ordinal;
    if (!name || !*name) lookup->invalid = 1;
    if (name && lookup->wanted && !strcmp(name, lookup->wanted)) {
        lookup->found = 1;
        return 0;
    }
    return 1;
}

static int hc95DriverName(void *context, const char *module, const char *name, unsigned long ordinal)
{
    Hc95Imports *imports = (Hc95Imports *)context;
    Hc95TableLookup lookup;
    char forward[HC_IMPORT_CAP];
    int exported;
    if (hcSame(module, "ndis.sys") && name && *name) {
        memset(&lookup, 0, sizeof(lookup));
        lookup.wanted = name;
        HcWalkImportedNames(imports->data, imports->size, hc95TableName, &lookup);
        if (lookup.found) return 1;
        exported = HcExportFind(&imports->exports, name, ordinal, forward);
        if (exported == HC_EXPORT_FOUND) {
            imports->needsSupplement = 1;
            return 1;
        }
        if (exported < 0) imports->badTemplate = 1;
    }
    hcWhy2("vendor import unavailable: ", module);
    strcat(hcWhy, "!");
    if (name && *name) strcat(hcWhy, name);
    else if (name) strcat(hcWhy, "<empty name>");
    else sprintf(hcWhy + strlen(hcWhy), "#%lu", ordinal);
    imports->unanswered = 1;
    return 0;
}

/* The vendor's imports decide eligibility. A broken template is a scan failure. */
static int hc95Eligibility(const unsigned char *driver, unsigned long size,
                           const unsigned char *data, unsigned long length)
{
    Hc95Imports imports;
    Hc95TableLookup lookup;
    int walked;
    memset(&lookup, 0, sizeof(lookup));
    memset(&imports, 0, sizeof(imports));
    imports.data = data;
    imports.size = length;
    if (!hc95NdisOnly(data, length) ||
        HcWalkImportedNames(data, length, hc95TableName, &lookup) != 1 || lookup.invalid ||
        HcReadExports(&imports.exports, data, length) != 1)
        return HC_95_FAILED;

    walked = HcWalkImportedNames(driver, size, hc95DriverName, &imports);
    if (imports.badTemplate) return HC_95_FAILED;
    if (imports.unanswered) return HC_95_UNANSWERED;
    return walked == 1 && imports.needsSupplement ? HC_95_CHANGED : HC_95_SKIP;
}

/* The tag alone establishes ownership. A template also needs an empty field. */
static unsigned long hc95TagEnd(const unsigned char *data, unsigned long size)
{
    static const char tag[16] = "RDCN95-TARGET";
    unsigned long i, end = 0;
    if (size < sizeof(tag)) return 0;
    for (i = 0; i <= size - sizeof(tag); ++i) {
        if (memcmp(data + i, tag, sizeof(tag))) continue;
        if (end) return 0;
        end = i + sizeof(tag);
    }
    return end;
}

static int hc95TargetOffset(const unsigned char *data, unsigned long size, unsigned long *out)
{
    static const char empty[16] = {0};
    *out = hc95TagEnd(data, size);
    return *out && size - *out >= sizeof(empty) && !memcmp(data + *out, empty, sizeof(empty));
}

/* Look for a bare name or the leaf of a path in registry strings and lists. */
static int hc95NamesCopy(const unsigned char *data, unsigned long size, const char *copyName)
{
    char leaf[sizeof("RDC50000.SYS")];
    unsigned long i, start = 0;
    for (i = 0; i <= size; ++i) {
        int c = i < size ? data[i] : 0;
        if (c && !strchr(" \\,;\t\r\n\"=/:", c)) continue;
        if (i - start == sizeof(leaf) - 1) {
            memcpy(leaf, data + start, sizeof(leaf) - 1);
            leaf[sizeof(leaf) - 1] = 0;
            if (hcSame(leaf, copyName)) return 1;
        }
        start = i + 1;
    }
    return 0;
}

static int hc95ValueNamesCopy(const HcValue *value, const char *copyName)
{
    return value->present && (value->type == 1 || value->type == 2 || value->type == 7) &&
           hc95NamesCopy(value->largeData ? value->largeData : value->data, value->size, copyName);
}

static int hc95CheckCopy(const HcNdis95Ops *ops, const char *path, const char *copyName,
                         const char **why)
{
    unsigned char *data;
    unsigned long size;
    int tagged, referenced, read = ops->readCopy(ops->context, path, &data, &size);
    if (!read) return HC_95_SKIP;
    if (read < 0) {
        *why = hcWhyCopy("cannot read existing private copy", copyName, "");
        return HC_95_FAILED;
    }
    tagged = hc95TagEnd(data, size) != 0;
    free(data);
    if (!tagged) {
        *why = hcWhyCopy("existing private copy needs exactly one RDCN95-TARGET tag", copyName, "");
        return HC_95_FAILED;
    }
    referenced = ops->referencesCopy(ops->context, copyName);
    if (referenced) {
        *why = hcWhyCopy(referenced > 0 ? "existing private copy is named by an instance value" :
                         "cannot check instance values for the existing private copy", copyName, "");
        return HC_95_FAILED;
    }
    return HC_95_CHANGED;
}

static int hc95RemoveLeftover(const HcNdis95Ops *ops, const char *path, const char *copyName,
                              const char **why)
{
    int result = hc95CheckCopy(ops, path, copyName, why);
    if (result == HC_95_CHANGED) {
        if (!ops->remove(ops->context, path)) {
            *why = hcWhyCopy("cannot remove leftover private copy", copyName, "");
            return HC_95_FAILED;
        }
        *why = hcWhyCopy("leftover copy removed", copyName, "");
    }
    return result;
}

static int hc95Undo(const HcNdis95Ops *ops, const int *order, unsigned count,
                    const HcValue *before)
{
    int ok = 1;
    while (count) {
        int field = order[--count];
        if (!ops->write(ops->context, field, &before[field])) ok = 0;
    }
    return ok;
}

static int hc95Release(const HcNdis95Ops *ops, const HcValue *before,
                       const char *copy, int bound, const char **why)
{
    static const int order[] = {HC_95_VXDS, HC_95_IMAGE, HC_95_ORIGINAL};
    HcValue absent;
    unsigned start = bound ? 0 : 1, i;
    memset(&absent, 0, sizeof(absent));
    for (i = start; i < sizeof(order) / sizeof(order[0]); ++i) {
        const HcValue *value = i == 0 ? &before[HC_95_ORIGINAL] : &absent;
        if (!ops->write(ops->context, order[i], value)) break;
    }
    if (i == sizeof(order) / sizeof(order[0]) && ops->remove(ops->context, copy)) {
        *why = bound ? "released" : "removed stale adoption";
        return HC_95_CHANGED;
    }
    *why = hc95Undo(ops, order + start, i - start, before) ?
        "release failed; registry values restored" : "release failed; registry rollback failed";
    return HC_95_FAILED;
}

static int hc95Adopt(const HcNdis95Ops *ops, const HcValue *before, const char *system,
                     const char *copy, const char *copyName, const char **why)
{
    static const int order[] = {HC_95_ORIGINAL, HC_95_IMAGE, HC_95_VXDS};
    const char *vendor = hc95String(&before[HC_95_VXDS]), *loader;
    char path[HC_PATH_CAP], target[16];
    unsigned char *driver, *data;
    unsigned long size, length, offset;
    HcValue value;
    int result, made = 0, restored, replaced, ndisOnly = 1;
    unsigned written = 0;

    memset(&value, 0, sizeof(value));
    *why = "cannot read DevLoader";
    result = ops->read(ops->context, HC_95_LOADER, &value);
    if (result < 0) return HC_95_FAILED;
    value.present = result;
    loader = hc95String(&value);
    *why = "DevLoader is not *ndis";
    if (!loader || !hcSame(loader, "*ndis")) return HC_95_SKIP;
    *why = "DeviceVxDs must name one 8.3 SYS file";
    if (!hc95Target(vendor, target)) return HC_95_SKIP;
    if (!hcJoin(path, system, vendor)) {
        *why = "vendor image path is too long";
        return HC_95_FAILED;
    }
    result = ops->readFile(ops->context, path, &driver, &size);
    if (result <= 0) {
        *why = result == 0 ? "vendor image is absent from SYSTEM" : "cannot read vendor image";
        return result == 0 ? HC_95_SKIP : HC_95_FAILED;
    }
    *why = "vendor image must be PE32 x86 and import only ndis.sys";
    result = HC_95_SKIP;
    if (hcWalkImageImports(driver, size, hc95Module, &ndisOnly, HC_MACHINE_X86) != 1)
        goto done;
    if (!hcJoin(path, system, "RDCN95.SYS") ||
        ops->readFile(ops->context, path, &data, &length) != 1) {
        if (ndisOnly) {
            *why = "cannot read RDCN95.SYS";
            result = HC_95_FAILED;
        }
        goto done;
    }

    result = hc95Eligibility(driver, size, data, length);
    if (result == HC_95_UNANSWERED) {
        *why = hcWhy;
    } else if (!ndisOnly) {
        result = HC_95_SKIP;
    } else if (result != HC_95_CHANGED) {
        *why = result == HC_95_SKIP ? "vendor imports do not qualify for the supplement" :
                                    "invalid RDCN95.SYS import or export table";
    } else if (!hc95TargetOffset(data, length, &offset)) {
        *why = "RDCN95.SYS needs exactly one target tag with an empty field";
        result = HC_95_FAILED;
    } else if ((replaced = hc95RemoveLeftover(ops, copy, copyName, why)) == HC_95_FAILED) {
        result = HC_95_FAILED;
    } else {
        made = ops->copy(ops->context, copy, data, length);
        *why = hcWhyCopy("cannot create the private copy", copyName, "");
        result = HC_95_FAILED;
        if (made == 1) {
            *why = "cannot write the target field";
            if (ops->patch(ops->context, offset, target)) {
                value.present = 1;
                value.type = 1;
                value.size = (unsigned long)strlen(copyName) + 1;
                memcpy(value.data, copyName, value.size);
                *why = "cannot save the Net binding";
                for (; written < sizeof(order) / sizeof(order[0]); ++written) {
                    const HcValue *next = order[written] == HC_95_VXDS ? &value : &before[HC_95_VXDS];
                    if (!ops->write(ops->context, order[written], next)) break;
                }
                if (written == sizeof(order) / sizeof(order[0])) {
                    *why = replaced == HC_95_CHANGED ?
                        hcWhyCopy("adopted; leftover copy replaced", copyName, "") : "adopted";
                    result = HC_95_CHANGED;
                }
            }
        }
        if (result == HC_95_FAILED) {
            restored = hc95Undo(ops, order, written, before);
            if (made && !ops->remove(ops->context, copy))
                *why = restored ? "adoption failed; private copy could not be removed" :
                                  "adoption failed; registry rollback and copy removal failed";
            else if (!restored) *why = "adoption failed; registry rollback failed";
        }
    }
    free(data);
done:
    free(driver);
    return result;
}

static int HcNdis95Net(const HcNdis95Ops *ops, const char *system, const char *instance,
                       int mode, const char **why)
{
    HcValue before[HC_95_VALUES];
    char copyName[] = "RDC50000.SYS", path[HC_PATH_CAP], target[16];
    const char *current, *saved, *image;
    int i, bound;
    *why = "invalid Net class instance";
    if (!HcNdis51VersionKey(path, instance, 1)) return HC_95_FAILED;
    memcpy(copyName + 4, instance, 4);
    memset(before, 0, sizeof(before));
    *why = "cannot read Net class values";
    for (i = 0; i <= (mode == HC_95_INUSE ? HC_95_VXDS : HC_95_IMAGE); ++i) {
        int r = ops->read(ops->context, i, &before[i]);
        if (r < 0) return HC_95_FAILED;
        before[i].present = r;
    }
    current = hc95String(&before[HC_95_VXDS]);
    bound = current && hcSame(current, copyName);
    /* Even a damaged adoption is in use while the registry names the copy. */
    if (mode == HC_95_INUSE) {
        *why = bound ? "in use" : "not adopted";
        return bound ? HC_95_ADOPTED : HC_95_SKIP;
    }
    *why = "private copy path is too long";
    if (!hcJoin(path, system, copyName)) return HC_95_FAILED;
    if (bound) {
        saved = hc95String(&before[HC_95_ORIGINAL]);
        image = hc95String(&before[HC_95_IMAGE]);
        *why = hcWhyCopy("private copy is bound but saved values do not agree", copyName, "");
        if (!hc95Target(saved, target) || !image || !hcSame(saved, image) ||
            hcSame(saved, copyName)) return HC_95_FAILED;
        if (mode == HC_95_RELEASE) return hc95Release(ops, before, path, 1, why);
        *why = "already adopted";
        return HC_95_ADOPTED;
    }
    if (before[HC_95_ORIGINAL].present || before[HC_95_IMAGE].present) {
        int result;
        if (hc95CheckCopy(ops, path, copyName, why) == HC_95_FAILED) return HC_95_FAILED;
        result = hc95Release(ops, before, path, 0, why);
        if (mode == HC_95_RELEASE || result == HC_95_FAILED) return result;
        memset(&before[HC_95_ORIGINAL], 0, sizeof(before[HC_95_ORIGINAL]));
        memset(&before[HC_95_IMAGE], 0, sizeof(before[HC_95_IMAGE]));
    }
    if (mode == HC_95_ADOPT) return hc95Adopt(ops, before, system, path, copyName, why);
    *why = "not adopted";
    return hc95RemoveLeftover(ops, path, copyName, why);
}

static int hc95SingleExit(int mode, int result)
{
    return result == HC_95_CHANGED ||
           (mode == HC_95_ADOPT && result == HC_95_ADOPTED) ||
           (mode == HC_95_RELEASE && result == HC_95_SKIP) ? 0 : 1;
}

/* next returns 0 at the clean end and -1 on an enumeration error. */
typedef struct {
    void *context;
    int (*next)(void *, unsigned, char *, int);
    int (*apply)(void *, const char *, int, const char **);
    void (*report)(void *, const char *, const char *);
} HcNdis95List;

static int HcNdis95All(const HcNdis95List *list, int mode)
{
    char name[256], key[512];
    unsigned i;
    int next, code = 0;
    for (i = 0; (next = list->next(list->context, i, name, sizeof(name))) == 1; ++i) {
        const char *why;
        int result;
        if (!HcNdis51VersionKey(key, name, 1)) continue;
        result = list->apply(list->context, name, mode, &why);
        if (mode == HC_95_ADOPT || result != HC_95_SKIP) list->report(list->context, name, why);
        if (result == HC_95_FAILED) code = mode == HC_95_INUSE ? 2 : 1;
        if (mode == HC_95_INUSE && result == HC_95_ADOPTED && !code) code = 1;
    }
    if (next < 0) {
        list->report(list->context, NULL, "cannot enumerate Net class instances");
        return mode == HC_95_INUSE ? 2 : 1;
    }
    return code;
}
