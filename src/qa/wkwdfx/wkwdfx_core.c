/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwdfx_core.h"
#include "../../include/wkwdfx_ledger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#define DIR_FLAG 0x80000000UL
#define DIR_OFFSET 0x7fffffffUL
#define PE_EXECUTABLE_IMAGE 0x0002
#define PE_DLL 0x2000
#define PE_SUBSYSTEM_NATIVE 1
/* Microsoft PE Format, Optional Header Windows-Specific Fields (PE32). */
#define PE_OPTIONAL_FIXED_SIZE 96
#define PE_SUBSYSTEM_OFFSET 68
/* Microsoft PE Format, Optional Header Standard Fields (PE32). */
#define PE_ENTRY_RVA_OFFSET 16
#define PE_SIZE_OF_IMAGE_OFFSET 56

const char *const WkwdfxFiles[WKWDFX_FILE_COUNT] = {
    "wdfldr.sys", "wdf01000.sys"
};

static unsigned word(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned long dword(const unsigned char *p)
{
    return word(p) | ((unsigned long)word(p + 2) << 16);
}

static const unsigned char *span(WkwdfxBlob blob, size_t off, size_t len)
{
    if (off > blob.size || len > blob.size - off)
        return NULL;
    return blob.data + off;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static const char *prefix(const char *s, const char *start)
{
    while (*start) {
        if (lower(*s++) != lower(*start++))
            return NULL;
    }
    return s;
}

int WkwdfxEqual(const char *a, const char *b)
{
    const char *end = prefix(a, b);
    return end && !*end;
}

int WkwdfxPlainDirectory(unsigned long attrs)
{
    return (attrs & (WKWDFX_ATTR_DIRECTORY | WKWDFX_ATTR_REPARSE_POINT)) == WKWDFX_ATTR_DIRECTORY;
}

int WkwdfxPath(char *out, const char *dir, const char *name)
{
    size_t len = strlen(dir);
    size_t tail = strlen(name);
    int sep = len && dir[len - 1] != '\\' && dir[len - 1] != '/';

    if (!len || len >= WKWDFX_PATH || tail >= WKWDFX_PATH - len - sep)
        return 0;
    memcpy(out, dir, len);
    if (sep)
        out[len++] = '\\';
    memcpy(out + len, name, tail + 1);
    return 1;
}

typedef struct {
    const unsigned char *optional;
    unsigned optional_size, machine, count, characteristics, subsystem;
    const unsigned char *sections;
    size_t end;
} Pe;

static int pe_open(WkwdfxBlob image, Pe *pe)
{
    const unsigned char *header, *section;
    size_t offset, i;
    unsigned long raw, length;

    if (!span(image, 0, 64) || word(image.data) != 0x5a4d)
        return 0;
    offset = dword(image.data + 60);
    header = span(image, offset, 24);
    if (!header || dword(header) != 0x4550)
        return 0;
    pe->machine = word(header + 4);
    pe->count = word(header + 6);
    pe->characteristics = word(header + 22);
    pe->optional_size = word(header + 20);
    offset += 24;
    pe->optional = span(image, offset, pe->optional_size);
    if (!pe->optional || pe->optional_size < PE_OPTIONAL_FIXED_SIZE || word(pe->optional) != 0x10b)
        return 0;
    pe->subsystem = word(pe->optional + PE_SUBSYSTEM_OFFSET);
    offset += pe->optional_size;
    pe->sections = span(image, offset, (size_t)pe->count * 40);
    if (!pe->sections)
        return 0;
    pe->end = dword(pe->optional + 60);
    if (pe->end < offset + (size_t)pe->count * 40 || pe->end > image.size)
        return 0;
    for (i = 0, section = pe->sections; i < pe->count; ++i, section += 40) {
        length = dword(section + 16);
        raw = dword(section + 20);
        if (!length)
            continue;
        if (!span(image, raw, length))
            return 0;
        if ((size_t)raw + length > pe->end)
            pe->end = (size_t)raw + length;
    }
    return 1;
}

static const unsigned char *pe_rva(WkwdfxBlob image, const Pe *pe,
                                   unsigned long rva, unsigned long len)
{
    const unsigned char *s = pe->sections;
    unsigned i;
    unsigned long base, raw_size, delta;

    for (i = 0; i < pe->count; ++i, s += 40) {
        base = dword(s + 12);
        raw_size = dword(s + 16);
        if (rva < base || rva - base >= raw_size)
            continue;
        delta = rva - base;
        if (len <= raw_size - delta)
            return image.data + dword(s + 20) + delta;
    }
    return NULL;
}

static int resource_name(WkwdfxBlob tree, unsigned long id, const char *name)
{
    const unsigned char *s;
    size_t n = strlen(name);
    size_t off = id & DIR_OFFSET;
    size_t i;

    if (!(id & DIR_FLAG))
        return 0;
    s = span(tree, off, 2);
    if (!s || word(s) != n || !span(tree, off + 2, n * 2))
        return 0;
    for (i = 0; i < n; ++i)
        if (word(s + 2 + i * 2) != (unsigned char)name[i])
            return 0;
    return 1;
}

static const unsigned char *entries(WkwdfxBlob tree, size_t off, size_t *count)
{
    const unsigned char *p = span(tree, off, 16);
    if (!p)
        return NULL;
    *count = (size_t)word(p + 12) + word(p + 14);
    return span(tree, off + 16, *count * 8);
}

static int subdir(WkwdfxBlob tree, size_t *off, unsigned id, const char *name)
{
    size_t n;
    const unsigned char *p = entries(tree, *off, &n);
    unsigned long key, child;

    if (!p)
        return 0;
    for (; n; --n, p += 8) {
        key = dword(p);
        child = dword(p + 4);
        if ((child & DIR_FLAG) &&
            (name ? resource_name(tree, key, name) : key == id)) {
            *off = child & DIR_OFFSET;
            return 1;
        }
    }
    return 0;
}

static int resource(WkwdfxBlob image, const Pe *pe, unsigned type,
                    const char *type_name, const char *name, WkwdfxBlob *out)
{
    WkwdfxBlob tree;
    const unsigned char *names, *langs, *data;
    size_t nn, nl, off;
    unsigned long child;

    if (pe->optional_size < 120 || dword(pe->optional + 92) < 3)
        return 0;
    tree.size = dword(pe->optional + 116);
    tree.data = pe_rva(image, pe, dword(pe->optional + 112), tree.size);
    if (!tree.data)
        return 0;
    off = 0;
    if (!subdir(tree, &off, type, type_name))
        return 0;
    names = entries(tree, off, &nn);
    if (!names)
        return 0;
    for (; nn; --nn, names += 8) {
        child = dword(names + 4);
        if (!(child & DIR_FLAG) ||
            (name && !resource_name(tree, dword(names), name)))
            continue;
        langs = entries(tree, child & DIR_OFFSET, &nl);
        if (!langs)
            continue;
        for (; nl; --nl, langs += 8) {
            child = dword(langs + 4);
            if (child & DIR_FLAG)
                continue;
            data = span(tree, child, 16);
            if (data) {
                out->size = dword(data + 4);
                out->data = pe_rva(image, pe, dword(data), out->size);
                if (out->data && out->size)
                    return 1;
            }
        }
    }
    return 0;
}

int WkwdfxResource(WkwdfxBlob image, unsigned type, const char *type_name,
                   const char *name, WkwdfxBlob *out)
{
    Pe pe;
    return pe_open(image, &pe) && pe.machine == 0x14c &&
           resource(image, &pe, type, type_name, name, out);
}

int WkwdfxVersionOf(WkwdfxBlob image, WkwdfxVersion *out)
{
    static const char key[] = "VS_VERSION_INFO";
    Pe pe;
    WkwdfxBlob ver;
    const unsigned char *p;
    size_t i, value = (6 + sizeof(key) * 2 + 3) & ~(size_t)3;
    unsigned length;

    if (!pe_open(image, &pe) || pe.machine != 0x14c ||
        (pe.characteristics & (PE_EXECUTABLE_IMAGE | PE_DLL)) != PE_EXECUTABLE_IMAGE ||
        pe.subsystem != PE_SUBSYSTEM_NATIVE ||
        !resource(image, &pe, 16, NULL, NULL, &ver) || ver.size < value + 52)
        return 0;
    p = ver.data;
    length = word(p);
    if (length > ver.size || length < value + 52 || word(p + 4) != 0 ||
        word(p + 2) < 52 || word(p + 2) > length - value)
        return 0;
    for (i = 0; i < sizeof(key); ++i)
        if (word(p + 6 + i * 2) != (unsigned char)key[i])
            return 0;
    p += value;
    if (dword(p) != 0xfeef04bdUL)
        return 0;
    out->major = word(p + 10);
    out->minor = word(p + 8);
    out->build = word(p + 14);
    out->revision = word(p + 12);
    return 1;
}

struct WkwdfxCabInput {
    WkwdfxBlob blob;
    size_t offset;
};

WkwdfxCabInput *WkwdfxCabOpen(WkwdfxBlob blob)
{
    WkwdfxCabInput *input;

    if (blob.size > LONG_MAX)
        return NULL;
    input = malloc(sizeof(*input));
    if (input) {
        input->blob = blob;
        input->offset = 0;
    }
    return input;
}

unsigned WkwdfxCabRead(WkwdfxCabInput *input, void *data, unsigned size)
{
    size_t remaining = input->blob.size - input->offset;

    if (size > remaining)
        size = (unsigned)remaining;
    memcpy(data, input->blob.data + input->offset, size);
    input->offset += size;
    return size;
}

long WkwdfxCabSeek(WkwdfxCabInput *input, long distance, int origin)
{
    long base, size = (long)input->blob.size;

    switch (origin) {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = (long)input->offset; break;
    case SEEK_END: base = size; break;
    default: return -1;
    }
    if (distance < -base || distance > size - base)
        return -1;
    input->offset = (size_t)(base + distance);
    return (long)input->offset;
}

int WkwdfxCabinetValid(WkwdfxBlob cab)
{
    return cab.size >= 36 && !memcmp(cab.data, "MSCF", 4) &&
           dword(cab.data + 8) == cab.size && cab.data[24] == 3 && cab.data[25] == 1;
}

unsigned long WkwdfxInputLimit(const char *name)
{
    const char *base = name;

    for (; *name; ++name)
        if (*name == '\\' || *name == '/')
            base = name + 1;
    if (WkwdfxEqual(base, WkwdfxFiles[0]) || WkwdfxEqual(base, WkwdfxFiles[1]))
        return WKWDFX_MAX_DRIVER_SIZE;
    return WKWDFX_MAX_IMAGE_SIZE;
}

int WkwdfxAppendedCabinet(WkwdfxBlob image, WkwdfxBlob *out)
{
    Pe pe;
    size_t off;

    if (!pe_open(image, &pe) || pe.machine != 0x14c)
        return 0;
    /* The self-extracting package keeps its cabinet after the section
     * table's last entry, inside or after the last section. Take the first
     * whole cabinet (version 1.3 header, size within the file) from the end
     * of the headers; the cabinet's own header gives its size. */
    for (off = 0x200; off + 36 <= image.size; ++off) {
        out->data = image.data + off;
        out->size = image.size - off;
        if (!memcmp(out->data, "MSCF", 4) && out->data[24] == 3 &&
            out->data[25] == 1 && dword(out->data + 8) >= 36 &&
            dword(out->data + 8) <= out->size) {
            out->size = dword(out->data + 8);
            return 1;
        }
    }
    return 0;
}

/* A cabinet kept as a resource is padded to the resource's alignment; the
 * cabinet header gives its own size. */
int WkwdfxTrimCabinet(WkwdfxBlob *cab)
{
    unsigned long size;

    if (cab->size < 36 || memcmp(cab->data, "MSCF", 4))
        return 0;
    size = dword(cab->data + 8);
    if (size < 36 || size > cab->size)
        return 0;
    cab->size = size;
    return WkwdfxCabinetValid(*cab);
}

int WkwdfxCabinetResult(int copied, int destroyed, int marked_stop,
                        int user_abort, int complete)
{
    return destroyed && (copied || (marked_stop && user_abort && complete));
}

int WkwdfxCabinetFinish(int ok, int complete, int visiting,
                        WkwdfxBlob member, WkwdfxBlob *result,
                        void (*release)(void *, WkwdfxBlob), void *context)
{
    if (ok && complete && result) {
        *result = member;
        return 1;
    }
    if (member.data)
        release(context, member);
    return ok && visiting && !result;
}

int WkwdfxReparseSource(unsigned long attrs)
{
    return attrs != 0xffffffffUL && (attrs & WKWDFX_ATTR_REPARSE_POINT) != 0;
}

static int extract(const WkwdfxIO *io, WkwdfxBlob cab, const char *name,
                   WkwdfxBlob *out)
{
    return WkwdfxCabinetValid(cab) &&
           io->cabinet(io->context, cab, NULL, NULL, name, out);
}

const char *const WkwdfxCabinetNames[2] = {
    "Windows6.1-KB2685811-x86.cab", "Windows6.0-KB2685811-x86.cab"
};

int WkwdfxUpdateCabinet(const WkwdfxIO *io, WkwdfxBlob image,
                        const char **name, WkwdfxBlob *out)
{
    static const char *const res[] = {
        "KMDF-1.11-WIN-6.1.MSU", "KMDF-1.11-WIN-6.0.MSU"
    };
    WkwdfxBlob msu;
    unsigned i;

    for (i = 0; i < sizeof(WkwdfxCabinetNames) / sizeof(WkwdfxCabinetNames[0]); ++i) {
        if (!WkwdfxResource(image, 10, NULL, res[i], &msu) ||
            !WkwdfxTrimCabinet(&msu) || !extract(io, msu, WkwdfxCabinetNames[i], out))
            continue;
        if (WkwdfxTrimCabinet(out)) {
            *name = WkwdfxCabinetNames[i];
            return 1;
        }
        io->release(io->context, *out);
    }
    return 0;
}

static int decimal(const char **text, unsigned long *number)
{
    const char *p = *text;
    unsigned long n = 0;

    if (*p < '0' || *p > '9')
        return 0;
    do {
        n = n * 10 + (*p++ - '0');
        if (n > 65535)
            return 0;
    } while (*p >= '0' && *p <= '9');
    *text = p;
    *number = n;
    return 1;
}

typedef struct {
    char path[WKWDFX_PATH];
    unsigned long minor, build, revision;
} Choice;

static void choose_kb(void *arg, const char *name)
{
    Choice *pick = arg;
    const char *p = prefix(name, "Windows6.");
    unsigned long minor;

    if (p && decimal(&p, &minor) && (p = prefix(p, "-KB")) != NULL) {
        const char *digits = p;
        while (*p >= '0' && *p <= '9')
            ++p;
        if (p != digits && WkwdfxEqual(p, "-x86.cab") &&
            strlen(name) < sizeof(pick->path) &&
            (!pick->path[0] || minor > pick->minor ||
             (minor == pick->minor && strcmp(name, pick->path) < 0))) {
            strcpy(pick->path, name);
            pick->minor = minor;
        }
    }
}

static void choose_dir(void *arg, const char *name)
{
    static const char start[] = "x86_microsoft-windows-wdf-kernellibrary_"
                                "31bf3856ad364e35_6.";
    Choice *pick = arg;
    const char *p = prefix(name, start);
    unsigned long minor, build, revision;
    size_t len;

    if (!p || !decimal(&p, &minor) || minor > 1 || *p++ != '.' ||
        !decimal(&p, &build) || *p++ != '.' || !decimal(&p, &revision) ||
        (p = prefix(p, "_none_")) == NULL)
        return;
    len = 0;
    while ((p[len] >= '0' && p[len] <= '9') ||
           (lower(p[len]) >= 'a' && lower(p[len]) <= 'f'))
        ++len;
    if (!len || (p[len] != '\\' && p[len] != '/') ||
        (!WkwdfxEqual(p + len + 1, WkwdfxFiles[0]) &&
         !WkwdfxEqual(p + len + 1, WkwdfxFiles[1])))
        return;
    len += (size_t)(p - name) + 1;
    if (len + strlen(WkwdfxFiles[1]) >= sizeof(pick->path))
        return;
    if (pick->path[0] &&
        (minor < pick->minor ||
         (minor == pick->minor &&
          (build < pick->build ||
           (build == pick->build &&
            (revision < pick->revision ||
             (revision == pick->revision &&
              strncmp(name, pick->path, len) >= 0)))))))
        return;
    memcpy(pick->path, name, len);
    pick->path[len] = '\0';
    pick->minor = minor;
    pick->build = build;
    pick->revision = revision;
}

static int cab_pair(const WkwdfxIO *io, WkwdfxBlob cab, const char *dir,
                    WkwdfxPair *pair)
{
    char name[WKWDFX_PATH];
    unsigned i;

    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        if (*dir) {
            if (!WkwdfxPath(name, dir, WkwdfxFiles[i]))
                return 0;
        } else {
            strcpy(name, WkwdfxFiles[i]);
        }
        if (!extract(io, cab, name, &pair->files[i]))
            return 0;
    }
    return 1;
}

static int msu_pair(const WkwdfxIO *io, WkwdfxBlob msu, WkwdfxPair *pair)
{
    WkwdfxBlob kb;
    Choice pick;
    int ok;

    memset(&pick, 0, sizeof(pick));
    if (!WkwdfxCabinetValid(msu) ||
        !io->cabinet(io->context, msu, choose_kb, &pick, NULL, NULL) ||
        !pick.path[0] || !extract(io, msu, pick.path, &kb))
        return 0;
    pick.path[0] = '\0';
    ok = WkwdfxTrimCabinet(&kb) &&
         io->cabinet(io->context, kb, choose_dir, &pick, NULL, NULL) &&
         pick.path[0] && cab_pair(io, kb, pick.path, pair);
    io->release(io->context, kb);
    return ok;
}

static int packaged_pair(const WkwdfxIO *io, WkwdfxBlob image, WkwdfxPair *pair,
                         int coinstaller)
{
    static const char exe9[] = "Microsoft Kernel-Mode Driver Framework "
                               "Install-v1.9-Win2k-WinXP-Win2k3.exe";
    static const char exe7[] = "Microsoft Kernel-Mode Driver Framework "
                               "Install-v1.7-Win2k-WinXP-Win2k3.exe";
    WkwdfxBlob cab, exe;
    Pe pe;
    int ok;

    if (coinstaller && (!pe_open(image, &pe) || !(pe.characteristics & PE_DLL)))
        return 0;
    if (WkwdfxResource(image, 10, NULL, "WDFCAB_RESOURCE", &cab)) {
        if (!WkwdfxTrimCabinet(&cab) ||
            (!extract(io, cab, exe9, &exe) &&
             (coinstaller || !extract(io, cab, exe7, &exe))))
            return 0;
        ok = WkwdfxAppendedCabinet(exe, &cab) && cab_pair(io, cab, "", pair);
        io->release(io->context, exe);
        return ok;
    }
    if (coinstaller)
        return 0;
    if (WkwdfxResource(image, 10, NULL, "KMDF-1.11-WIN-6.1.MSU", &cab) ||
        WkwdfxResource(image, 10, NULL, "KMDF-1.11-WIN-6.0.MSU", &cab)) {
        return WkwdfxTrimCabinet(&cab) && msu_pair(io, cab, pair);
    }
    return WkwdfxAppendedCabinet(image, &cab) && cab_pair(io, cab, "", pair);
}

int WkwdfxImageMetadata(WkwdfxBlob image, WkwdfxImage *out)
{
    Pe pe;

    if (!pe_open(image, &pe) || pe.machine != 0x14c)
        return 0;
    out->entry_rva = dword(pe.optional + PE_ENTRY_RVA_OFFSET);
    out->size = dword(pe.optional + PE_SIZE_OF_IMAGE_OFFSET);
    return out->entry_rva && out->entry_rva < out->size && out->size <= WKWDFX_MAX_IMAGE_SIZE;
}

int WkwdfxOwnBuildId(char *id, unsigned machine, unsigned long sequence)
{
    const char *arch = machine == 0x14c ? "x86" : machine == 0x8664 ? "amd64" : NULL;

    if (!arch || !sequence)
        return 0;
#if ULONG_MAX > 0xffffffffUL
    if (sequence > 0xffffffffUL)
        return 0;
#endif
    sprintf(id, "%s-%lu", arch, sequence);
    return 1;
}

int WkwdfxOwnNativeServices(unsigned long version, unsigned machine)
{
    unsigned major = version & 0xff, minor = (version >> 8) & 0xff;

    if (version & 0x80000000UL)
        return 0;
    if (machine == 0x8664)
        return major == 5 && minor == 2;
    return machine == 0x14c && (major == 5 || (major == 6 && !minor));
}

/* NT 3.x uses the DOS path spelling in its NTDLL (NT 3.1 through
 * 3.51 media); NT 4.0 introduced the short prefix used by later systems. */
const char *WkwdfxNtDosPrefix(unsigned long version)
{
    return !(version & 0x80000000UL) && (version & 0xff) < 4 ?
        "\\DosDevices\\" : "\\??\\";
}

int WkwdfxNtRenamePath(char *name, size_t capacity, unsigned long version, const char *target)
{
    const char *prefix = WkwdfxNtDosPrefix(version);
    int unc = target[0] == '\\' && target[1] == '\\';
    const char *suffix = unc ? "UNC\\" : "";

    if (unc) target += 2;
    if (strlen(prefix) + strlen(suffix) + strlen(target) >= capacity) return 0;
    sprintf(name, "%s%s%s", prefix, suffix, target);
    return 1;
}

unsigned WkwdfxOwnInstallFiles(unsigned long version, const WkwdfxOwnManifest *manifest)
{
    if (WkwdfxOwnNativeServices(version, manifest->machine))
        return manifest->sizes[WKWDFX_OWN_PUBLISHER] ? WKWDFX_OWN_FILES : 0;
    if (manifest->machine == 0x14c && ((version & 0xff) < 5 || (version & 0x80000000UL)))
        return WKWDFX_FILE_COUNT;
    return 0;
}

unsigned WkwdfxOwnServiceMask(unsigned slot, unsigned owner, unsigned boot)
{
    return (owner == slot + 1 ? 1 : 0) | (boot == slot + 1 ? 2 : 0);
}

int WkwdfxOwnReadManifest(WkwdfxBlob blob, WkwdfxOwnManifest *out)
{
    const unsigned char *p = blob.data;
    char id[WKWDFX_OWN_ID_SIZE];
    unsigned i;
    unsigned long machine;

    if (blob.size < WKWDFX_OWN_MANIFEST_SIZE || memcmp(p, "WKOWN002", 8))
        return 0;
    machine = dword(p + 8);
    if (blob.size != (machine == 0x8664 ?
                     WKWDFX_OWN_AMD64_MANIFEST_SIZE : WKWDFX_OWN_MANIFEST_SIZE))
        return 0;
    if (machine == 0x8664) {
        for (i = 0; i < WKWDFX_OWN_AMD64_STUBS; ++i) {
            const unsigned char *digest;
            if (!WkwdfxOwnStubSize(blob, i, &digest))
                return 0;
        }
    }
    out->machine = (unsigned)machine;
    out->sequence = dword(p + 12);
    out->serves_min = dword(p + 16);
    out->serves_max = dword(p + 20);
    if (machine != out->machine || !WkwdfxOwnBuildId(id, out->machine, out->sequence))
        return 0;
    for (i = 0, p += 24; i < WKWDFX_OWN_FILES; ++i, p += 36) {
        out->sizes[i] = dword(p);
        if (out->sizes[i] > WKWDFX_MAX_DRIVER_SIZE ||
            (i < WKWDFX_FILE_COUNT && !out->sizes[i]))
            return 0;
        memcpy(out->sha256[i], p + 4, 32);
    }
    if (!!out->sizes[WKWDFX_OWN_OWNER] != !!out->sizes[WKWDFX_OWN_PUBLISHER])
        return 0;
    if (!out->sizes[WKWDFX_OWN_OWNER]) {
        static const unsigned char zero[32] = {0};

        return out->machine == 0x14c && !out->serves_min && !out->serves_max && !memcmp(out->sha256[WKWDFX_OWN_OWNER], zero, 32) &&
               !memcmp(out->sha256[WKWDFX_OWN_PUBLISHER], zero, 32);
    }
    return out->serves_min && out->serves_min <= out->sequence && out->sequence <= out->serves_max;
}

unsigned long WkwdfxOwnStubSize(WkwdfxBlob manifest, unsigned stub,
                               const unsigned char **digest)
{
    const unsigned char *slot;
    unsigned long size;

    if (manifest.size != WKWDFX_OWN_AMD64_MANIFEST_SIZE || stub >= WKWDFX_OWN_AMD64_STUBS)
        return 0;
    slot = manifest.data + WKWDFX_OWN_MANIFEST_SIZE + stub * 36;
    size = dword(slot);
    if (!size || size > WKWDFX_MAX_DRIVER_SIZE)
        return 0;
    *digest = slot + 4;
    return size;
}

static int owner_serves(const WkwdfxOwnManifest *owner, unsigned long sequence)
{
    return !sequence || (owner->serves_min <= sequence && sequence <= owner->serves_max);
}

enum WkwdfxUpgrade WkwdfxOwnUpgrade(unsigned long active, unsigned long boot,
                                    const WkwdfxOwnManifest *installed,
                                    const WkwdfxOwnManifest *next, int pending)
{
    if (pending)
        return WKWDFX_UPGRADE_PENDING;
    if (!installed || installed->machine != next->machine ||
        !owner_serves(installed, active) || !owner_serves(installed, boot) ||
        !owner_serves(installed, next->sequence))
        return WKWDFX_UPGRADE_INSTALLED_RANGE;
    if (!owner_serves(next, active) || !owner_serves(next, boot) ||
        !owner_serves(next, next->sequence))
        return WKWDFX_UPGRADE_NEXT_RANGE;
    return WKWDFX_UPGRADE_OK;
}

int WkwdfxOwnSelected(const char *id, const char *const *builds, unsigned count,
                      unsigned *selected)
{
    unsigned i;

    *selected = 0;
    if (!id)
        return 1;
    for (i = 0; i < count; ++i)
        if (builds[i][0] && WkwdfxEqual(builds[i], id)) {
            *selected = i + 1;
            return 1;
        }
    return 0;
}

int WkwdfxOwnPendingRoute(const char *route, unsigned active)
{
    return !route || WkwdfxEqual(route, "microsoft") || (active && WkwdfxEqual(route, "own"));
}

int WkwdfxVolumeRoot(char *root, size_t capacity, const char *path)
{
    size_t length;
    const char *share;

    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
        path[1] == ':' && path[2] == '\\') {
        length = 3;
    } else if (path[0] == '\\' && path[1] == '\\' && path[2] && path[2] != '\\') {
        /* \\server\share\: GetVolumeInformation takes the share's root. */
        share = strchr(path + 2, '\\');
        if (!share || !share[1] || share[1] == '\\')
            return 0;
        share = strchr(share + 1, '\\');
        length = share ? (size_t)(share - path) : strlen(path);
        if (length + 2 > capacity)
            return 0;
        memcpy(root, path, length);
        root[length] = '\\';
        root[length + 1] = '\0';
        return 1;
    } else {
        return 0;
    }
    if (length + 1 > capacity)
        return 0;
    memcpy(root, path, length);
    root[length] = '\0';
    return 1;
}

int WkwdfxShortPath(const char *path)
{
    unsigned skip, base = 0, extension = 0;
    int dotted = 0;

    if (path[0] && path[1] == ':') {
        path += 2;
    } else if (path[0] == '\\' && path[1] == '\\') {
        for (skip = 0, path += 2; *path && skip < 2; ++path)
            skip += *path == '\\';
    }
    for (;; ++path) {
        if (!*path || *path == '\\') {
            if (dotted && (!base || !extension))
                return 0;
            if (!*path)
                return 1;
            base = extension = 0;
            dotted = 0;
        } else if (*path == '.') {
            if (dotted)
                return 0;
            dotted = 1;
        } else if (dotted ? ++extension > 3 : ++base > 8) {
            return 0;
        }
    }
}

int WkwdfxOwnLegacyScope(unsigned long version)
{
    return !(version & 0x80000000UL) && (version & 0xff) < 5;
}

enum WkwdfxOwnRoute WkwdfxOwnRouteChoice(const char *route, int unreadable, int pending,
                                         int legacy)
{
    if (pending)
        return WKWDFX_ROUTE_PENDING;
    if (unreadable)
        return WKWDFX_ROUTE_REFUSE;
    if (!route)
        return legacy ? WKWDFX_ROUTE_WRITE_MICROSOFT : WKWDFX_ROUTE_WRITE_OWN;
    /* An explicit Microsoft selection is the user's and stays; own, off or
     * another value is not one a fresh install can take over. */
    return WkwdfxEqual(route, "microsoft") ? WKWDFX_ROUTE_KEEP_MICROSOFT : WKWDFX_ROUTE_REFUSE;
}

int WkwdfxOwnRetired(unsigned long build, unsigned long active, unsigned long boot,
                     int pending)
{
    /* A journal with a later sequence is an unpublished upgrade. */
    return build && build < active && boot == active && !pending;
}

int WkwdfxOwnCanRestage(unsigned long build, unsigned long active, unsigned long boot,
                        unsigned long installed, int pending)
{
    /* The staged owner may already be at the fixed path after a reboot. */
    return active && build > active && build != boot && build != installed && !pending;
}

static int pending_in_kmdf(const char *path, const char *kmdf)
{
    const char *end = kmdf && *kmdf ? prefix(path, kmdf) : NULL;

    return end && (!*end || *end == '\\');
}

/* Session Manager stores source/destination pairs. An empty destination is
 * a deletion, and a replacement destination may start with '!'. Match the
 * kit tree on either side. Recognize both service images by basename
 * and the publisher's versioned staging name outside that tree. */
int WkwdfxOwnPendingRename(const char *data, size_t size, const char *kmdf,
                          const char *short_kmdf, unsigned machine)
{
    int destination = 0, queued = 0;
    const char *end, *base, *path;

    while (size) {
        end = memchr(data, 0, size);
        if (!end)
            break;
        if (end == data && !destination) {
            while (size && !*data) {
                --size;
                ++data;
            }
            return size ? -1 : queued;
        }
        path = destination && *data == '!' ? data + 1 : data;
        base = strrchr(path, '\\');
        base = base ? base + 1 : path;
        if (WkwdfxEqual(base, "WKWDFH.SYS") || WkwdfxEqual(base, "WKWDFB.SYS") ||
            prefix(base, "WKWDFB.SYS.") ||
            (machine == 0x8664 && (WkwdfxEqual(base, "WkWdfLdr_wkc.sys") ||
                                  WkwdfxEqual(base, "WkWdf01000_wkc.sys"))))
            queued = 1;
        if (prefix(path, "\\??\\") || prefix(path, "\\\\?\\"))
            path += 4;
        if (pending_in_kmdf(path, kmdf) || pending_in_kmdf(path, short_kmdf))
            queued = 1;
        size -= (size_t)(end - data) + 1;
        data = end + 1;
        destination = !destination;
    }
    /* MoveFileEx can use the last destination terminator as the final NUL. */
    return !size && !destination ? queued : -1;
}

int WkwdfxOwnImage(WkwdfxBlob image, unsigned machine, WkwdfxImage *out)
{
    const unsigned char *coff, *optional;
    size_t pe;

    /* Microsoft PE Format: the fields below have the same offsets in PE32
     * and PE32+. The Windows machine and optional-header magic must agree. */
    if (image.size < 64 || word(image.data) != 0x5a4d)
        return 0;
    pe = dword(image.data + 60);
    coff = span(image, pe, 24);
    if (!coff || memcmp(coff, "PE\0\0", 4) || word(coff + 4) != machine ||
        !(word(coff + 22) & PE_EXECUTABLE_IMAGE) || (word(coff + 22) & PE_DLL) ||
        word(coff + 20) <= PE_SUBSYSTEM_OFFSET + 1)
        return 0;
    optional = span(image, pe + 24, word(coff + 20));
    if (!optional || word(optional) != (machine == 0x14c ? 0x10b : 0x20b) ||
        word(optional + PE_SUBSYSTEM_OFFSET) != PE_SUBSYSTEM_NATIVE)
        return 0;
    out->entry_rva = dword(optional + PE_ENTRY_RVA_OFFSET);
    out->size = dword(optional + PE_SIZE_OF_IMAGE_OFFSET);
    return out->entry_rva && out->entry_rva < out->size && out->size <= WKWDFX_MAX_IMAGE_SIZE;
}

int WkwdfxOwnOwnerRange(WkwdfxBlob image, const WkwdfxOwnManifest *manifest)
{
    const unsigned char *record;
    size_t i;
    int found = 0;

    for (i = 0; (record = span(image, i, 20)) != NULL; ++i) {
        if (memcmp(record, "WKWFOWN1", 8))
            continue;
        if (found || dword(record + 8) != manifest->machine ||
            dword(record + 12) != manifest->serves_min ||
            dword(record + 16) != manifest->serves_max)
            return 0;
        found = 1;
    }
    return found;
}

int WkwdfxReadPair(const WkwdfxIO *io, const char *source, enum WkwdfxSourceKind kind,
                   WkwdfxPair *pair)
{
    WkwdfxBlob image;
    WkwdfxVersion loader;
    char path[WKWDFX_PATH];
    unsigned i;
    int ok = 0;

    memset(pair, 0, sizeof(*pair));
    if (kind == WKWDFX_FOLDER || kind == WKWDFX_FOLDER_111) {
        for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
            if (!WkwdfxPath(path, source, WkwdfxFiles[i]) ||
                !io->read(io->context, path, &pair->files[i]))
                break;
        ok = i == WKWDFX_FILE_COUNT;
    } else if (io->read(io->context, source, &image)) {
        ok = packaged_pair(io, image, pair, kind == WKWDFX_COINSTALLER);
        io->release(io->context, image);
    }
    if (ok && WkwdfxVersionOf(pair->files[0], &loader) &&
        WkwdfxVersionOf(pair->files[1], &pair->version) &&
        (kind != WKWDFX_COINSTALLER ||
         (pair->version.major == 1 && pair->version.minor == 9)) &&
        (kind != WKWDFX_FOLDER_111 ||
         (pair->version.major == 1 && pair->version.minor == 11)) &&
        loader.major == pair->version.major && loader.minor == pair->version.minor &&
        loader.build == pair->version.build && loader.revision == pair->version.revision &&
        WkwdfxImageMetadata(pair->files[0], &pair->images[0]) &&
        WkwdfxImageMetadata(pair->files[1], &pair->images[1]))
        return WKWDFX_OK;
    WkwdfxFreePair(io, pair);
    return ok ? WKWDFX_VERIFY : WKWDFX_SOURCE;
}

void WkwdfxFreePair(const WkwdfxIO *io, WkwdfxPair *pair)
{
    unsigned i;

    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        if (pair->files[i].data)
            io->release(io->context, pair->files[i]);
    memset(pair, 0, sizeof(*pair));
}

void WkwdfxRegistry(WkwdfxReg *entries, const char *dir, const char *image,
                    const WkwdfxPair *pair, int nt, const unsigned char *loader_digest,
                    const unsigned char *library_digest)
{
    static const WkwdfxReg list[WKWDFX_REG_COUNT] = {
        {"System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
         "Service", "Wdf01000", 0, NULL},
        {"System\\CurrentControlSet\\Services\\Wdf01000", "ImagePath", NULL, 0, NULL},
        {"System\\CurrentControlSet\\Services\\Wdf01000", "Type", NULL, 1, NULL},
        {"System\\CurrentControlSet\\Services\\Wdf01000", "Start", NULL, 3, NULL},
        {"System\\CurrentControlSet\\Services\\Wdf01000", "ErrorControl", NULL, 1, NULL},
        {WKWDFX_PENDING_KEY,
         "KmdfLdrEntryRva", NULL, 0, NULL},
        {WKWDFX_PENDING_KEY,
         "KmdfLdrImageSize", NULL, 0, NULL},
        {WKWDFX_PENDING_KEY,
         "KmdfLibEntryRva", NULL, 0, NULL},
        {WKWDFX_PENDING_KEY,
         "KmdfLibImageSize", NULL, 0, NULL},
        {NULL, NULL, NULL, 0, NULL},
        {NULL, NULL, NULL, 0, NULL},
        {WKWDFX_PENDING_KEY, WKWDFX_FILES_NAME, NULL, 0, NULL}
    };

    static const WkwdfxReg nt_values[] = {
        {WKWDFX_NT_KEY, WKWDFX_NT_ENTRY_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_NT_SIZE_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_NT_LIB_ENTRY_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_NT_LIB_SIZE_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_NT_HASH_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_NT_LIB_HASH_NAME, NULL, 0, NULL},
        {WKWDFX_NT_KEY, WKWDFX_FILES_NAME, NULL, 0, NULL}
    };

    typedef char NtRegistryRowsFit[
        sizeof(nt_values) / sizeof(nt_values[0]) == WKWDFX_REG_COUNT - WKWDFX_IMAGE_REG_FIRST ? 1 : -1];

    (void)sizeof(NtRegistryRowsFit);
    memcpy(entries, list, sizeof(list));
    if (nt) {
        memcpy(entries + WKWDFX_IMAGE_REG_FIRST, nt_values, sizeof(nt_values));
        entries[WKWDFX_NT_HASH_REG].digest = loader_digest;
        entries[WKWDFX_NT_LIB_HASH_REG].digest = library_digest;
    }
    entries[WKWDFX_SERVICE_IMAGE].text = image;
    entries[WKWDFX_MARKER].text = dir;
    if (pair) {
        entries[WKWDFX_IMAGE_REG_FIRST].number = pair->images[0].entry_rva;
        entries[WKWDFX_IMAGE_REG_FIRST + 1].number = pair->images[0].size;
        entries[WKWDFX_IMAGE_REG_FIRST + 2].number = pair->images[1].entry_rva;
        entries[WKWDFX_IMAGE_REG_FIRST + 3].number = pair->images[1].size;
    }
}

/* Standalone install and its recovery (design record 0095). */

const char *const WkwdfxBackupNames[WKWDFX_FILE_COUNT] = {"WKWD-LDR.BAK", "WKWD-LIB.BAK"};
static const char *const stageNames[WKWDFX_FILE_COUNT] = {"WKWD-LDR.NEW", "WKWD-LIB.NEW"};
static const char *const oldNames[WKWDFX_FILE_COUNT] = {"WKWD-LDR.OLD", "WKWD-LIB.OLD"};

int WkwdfxPendingPaths(const char *dir, unsigned i, char *dest, char *stage,
                       char *old, char *backup)
{
    return i < WKWDFX_FILE_COUNT && WkwdfxPath(dest, dir, WkwdfxFiles[i]) &&
           WkwdfxPath(stage, dir, stageNames[i]) && WkwdfxPath(old, dir, oldNames[i]) &&
           WkwdfxPath(backup, dir, WkwdfxBackupNames[i]);
}

unsigned WkwdfxPendingFileCount(const WkwdfxPending *p)
{
    return p->kind >= WKWDFX_PENDING_CAB_61 ? 1 : WKWDFX_FILE_COUNT;
}

const char *WkwdfxPendingFileName(const WkwdfxPending *p, unsigned i)
{
    if (p->kind == WKWDFX_PENDING_CAB_61 || p->kind == WKWDFX_PENDING_CAB_60)
        return WkwdfxCabinetNames[p->kind - WKWDFX_PENDING_CAB_61];
    return WkwdfxFiles[i];
}

static int pending_paths(const WkwdfxPending *p, unsigned i, char *dest, char *stage,
                         char *old, char *backup)
{
    return WkwdfxPendingPaths(p->dir, i, dest, stage, old, backup) &&
           WkwdfxPath(dest, p->dir, WkwdfxPendingFileName(p, i));
}

#define RESERVE_STAGE(i) (1u << (i))
#define RESERVE_BACKUP(i) (4u << (i))
#define RESERVE_PROOF 16u

static unsigned artifact_reservation(const WkwdfxPending *p, const char *path)
{
    const char *name = strrchr(path, '\\');
    unsigned i;

    if (!name)
        return 0;
    ++name;
    if (!strcmp(name, WKWDFX_DIR_MARKER))
        return RESERVE_PROOF;
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        if (!strcmp(name, stageNames[i]))
            return RESERVE_STAGE(i);
        if (!strcmp(name, WkwdfxBackupNames[i]))
            return RESERVE_BACKUP(i);
    }
    return 0;
}

static void scratch_name(unsigned i, char *name)
{
    static const char hex[] = "0123456789ABCDEF";

    strcpy(name, "WKWR0000.TMP");
    name[6] = hex[i >> 4];
    name[7] = hex[i & 15];
}

int WkwdfxScratchPath(const char *dir, unsigned i, char *path)
{
    char name[sizeof("WKWR0000.TMP")];

    if (i >= WKWDFX_SCRATCH_COUNT)
        return 0;
    scratch_name(i, name);
    return WkwdfxPath(path, dir, name);
}

static int scratch_valid(const WkwdfxPending *p)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    char name[sizeof(p->scratch_name)];
    unsigned i;

    if (!memchr(p->scratch_name, '\0', sizeof(p->scratch_name)) ||
        !memchr(p->scratch_source, '\0', sizeof(p->scratch_source)) ||
        !WkwdfxPath(dest, p->dir, p->scratch_name))
        return 0;
    for (i = 0; i < WKWDFX_SCRATCH_COUNT; ++i) {
        scratch_name(i, name);
        if (!strcmp(name, p->scratch_name))
            break;
    }
    if (i == WKWDFX_SCRATCH_COUNT)
        return 0;
    if (WkwdfxPath(dest, p->dir, WKWDFX_DIR_MARKER) && !strcmp(dest, p->scratch_source))
        return 1;
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i)
        if (pending_paths(p, i, dest, stage, old, backup) &&
            (!strcmp(dest, p->scratch_source) || !strcmp(stage, p->scratch_source) ||
             !strcmp(old, p->scratch_source) || !strcmp(backup, p->scratch_source)))
            return 1;
    return 0;
}

const unsigned char *WkwdfxRegBytes(const WkwdfxRegValue *value)
{
    return value->size > sizeof(value->data) ? value->large_data : value->data;
}

void WkwdfxRegData(const WkwdfxReg *entry, WkwdfxRegValue *value)
{
    unsigned i;

    memset(value, 0, sizeof(*value));
    if (!entry->key) return;
    /* A table built for queries can name a hash without supplying its data. */
    if (!entry->digest && (!strcmp(entry->name, WKWDFX_NT_HASH_NAME) ||
                           !strcmp(entry->name, WKWDFX_NT_LIB_HASH_NAME))) return;
    value->present = 1;
    if (entry->digest) {
        value->type = 3; /* REG_BINARY */
        value->size = 32;
        memcpy(value->data, entry->digest, value->size);
    } else if (entry->text) {
        value->type = 1; /* REG_SZ */
        value->size = strlen(entry->text) + 1;
        memcpy(value->data, entry->text, value->size);
    } else {
        value->type = 4; /* REG_DWORD */
        value->size = 4;
        for (i = 0; i < 4; ++i)
            value->data[i] = (unsigned char)(entry->number >> (8 * i));
    }
}

int WkwdfxRegSame(const WkwdfxRegValue *a, const WkwdfxRegValue *b)
{
    if (a->present != b->present)
        return 0;
    return !a->present || (a->type == b->type && a->size == b->size &&
                           WkwdfxRegBytes(a) && WkwdfxRegBytes(b) &&
                           !memcmp(WkwdfxRegBytes(a), WkwdfxRegBytes(b), a->size));
}

/* Owned records append a NUL-terminated owner id to the original ledger.
 * Pending installs and removals carry that same ledger in their snapshots. */
int WkwdfxReadLedger(const WkwdfxRegValue *marker, WkwdfxLedger *record,
                       const char **owner)
{
    unsigned i;
    size_t size;

    memset(record, 0, sizeof(*record));
    *owner = "";
    if (marker->type == 3 /* REG_BINARY */ && marker->size >= sizeof(*record)) {
        size = marker->size - sizeof(*record);
        if (size) {
            const unsigned char *id = marker->data + sizeof(*record);

            if (size > WKWDFX_OWNER_SPACE || size < 2 ||
                memchr(id, 0, size) != id + size - 1)
                return 0;
            *owner = (const char *)id;
        }
        memcpy(record, marker->data, sizeof(*record));
        if (record->version != WKWDFX_LEDGER_VERSION || record->made_dir > 1 ||
            !memchr(record->dir, '\0', sizeof(record->dir)) || !record->dir[0])
            return 0;
        for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
            if (record->owner[i] > WKWDFX_REPLACED)
                return 0;
    } else if (marker->type == 1 /* REG_SZ */) {
        /* The old marker gives the route but proves no file or directory ownership. */
        size = marker->size;
        if (size < 2 || size > sizeof(record->dir) ||
            memchr(marker->data, 0, size) != marker->data + size - 1)
            return 0;
        memcpy(record->dir, marker->data, size);
    } else {
        return 0;
    }
    return 1;
}

int WkwdfxWriteLedger(WkwdfxRegValue *marker, const WkwdfxLedger *record, const char *owner)
{
    size_t size = *owner ? strlen(owner) + 1 : 0;

    if (size > WKWDFX_OWNER_SPACE)
        return 0;
    memset(marker, 0, sizeof(*marker));
    marker->present = 1;
    marker->type = 3; /* REG_BINARY */
    marker->size = sizeof(*record) + size;
    memcpy(marker->data, record, sizeof(*record));
    memcpy(marker->data + sizeof(*record), owner, size);
    return 1;
}

void WkwdfxRemoveRegistry(const WkwdfxReg *entries, WkwdfxPending *p, const int *known_image)
{
    typedef char ImageRowsFit[
        WKWDFX_NT_HASH_REG == WKWDFX_IMAGE_REG_FIRST + 2 * WKWDFX_FILE_COUNT &&
        WKWDFX_NT_LIB_HASH_REG == WKWDFX_NT_HASH_REG + 1 &&
        WKWDFX_MARKER == WKWDFX_NT_HASH_REG + WKWDFX_FILE_COUNT ? 1 : -1];
    WkwdfxRegValue expected;
    int nt = entries[WKWDFX_NT_HASH_REG].key != NULL;
    int known_hash[WKWDFX_FILE_COUNT];
    unsigned i;

    (void)sizeof(ImageRowsFit);
    if (nt) {
        /* Use the ledger hash as proof of ownership for the whole triplet. */
        for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
            unsigned row = WKWDFX_NT_HASH_REG + i;
            WkwdfxRegData(&entries[row], &expected);
            known_hash[i] = expected.present && WkwdfxRegSame(&p->before[row], &expected);
        }
    }
    for (i = 0; i < WKWDFX_MARKER; ++i) {
        if (!entries[i].key)
            continue;
        if (nt && i >= WKWDFX_IMAGE_REG_FIRST) {
            unsigned image = i >= WKWDFX_NT_HASH_REG ? i - WKWDFX_NT_HASH_REG :
                (i - WKWDFX_IMAGE_REG_FIRST) / 2;
            if (!known_hash[image])
                p->after[i] = p->before[i];
            continue;
        }
        WkwdfxRegData(&entries[i], &expected);
        if (i >= WKWDFX_IMAGE_REG_FIRST) {
            unsigned image = (i - WKWDFX_IMAGE_REG_FIRST) / 2;
            if (!known_image || !known_image[image]) {
                p->after[i] = p->before[i];
                continue;
            }
        }
        if (!WkwdfxRegSame(&p->before[i], &expected))
            p->after[i] = p->before[i];
    }
}

/* Return the first value that would conflict with an unmarked install. */
unsigned WkwdfxInstallRegistryConflict(const WkwdfxReg *entries,
                                       const WkwdfxRegValue *current, int nt)
{
    WkwdfxRegValue expected;
    unsigned i;
    int matching_service;

    WkwdfxRegData(&entries[WKWDFX_SERVICE_IMAGE], &expected);
    matching_service = nt && WkwdfxRegSame(&current[WKWDFX_SERVICE_IMAGE], &expected);
    for (i = 0; i < WKWDFX_MARKER; ++i) {
        if (!current[i].present)
            continue;
        if (i < WKWDFX_IMAGE_REG_FIRST && !matching_service)
            break;
        WkwdfxRegData(&entries[i], &expected);
        if (!WkwdfxRegSame(&current[i], &expected))
            break;
    }
    return i;
}

static int reg_valid(const WkwdfxRegValue *value, unsigned index)
{
    return value->present <= 1 && (value->size <= WKWDFX_REG_DATA ||
           (value->present && index >= WKWDFX_IMAGE_REG_FIRST && index < WKWDFX_MARKER &&
            value->large_data));
}

static unsigned journal_rows(const WkwdfxPending *p)
{
    return p->version == WKWDFX_PENDING_NT_VERSION ? WKWDFX_REG_COUNT : WKWDFX_REG_COUNT_9X;
}

static unsigned journal_row(const WkwdfxPending *p, unsigned i)
{
    return i == journal_rows(p) - 1 ? WKWDFX_MARKER : i;
}

static unsigned journal_version(const WkwdfxInstallIO *io)
{
    return io->entries[WKWDFX_NT_HASH_REG].key ? WKWDFX_PENDING_NT_VERSION : WKWDFX_PENDING_VERSION;
}

int WkwdfxPendingValid(const WkwdfxPending *p)
{
    unsigned i, reserved = p->made_dir && p->kind != WKWDFX_PENDING_REMOVE
                           ? RESERVE_PROOF : 0;

    if ((p->version != WKWDFX_PENDING_VERSION && p->version != WKWDFX_PENDING_NT_VERSION) ||
        (p->state != WKWDFX_PENDING_PREPARED && p->state != WKWDFX_PENDING_COMMITTED) ||
        p->kind > WKWDFX_PENDING_CAB_60 ||
        p->made_dir > 1 || !memchr(p->dir, '\0', sizeof(p->dir)) || !p->dir[0] ||
        (p->scratch_name[0] && !scratch_valid(p)))
        return 0;
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        if ((i >= WkwdfxPendingFileCount(p) && p->action[i]) ||
            p->action[i] > WKWDFX_ACTION_REPLACE || p->new_backup[i] > 1 ||
            (p->new_backup[i] && (p->kind == WKWDFX_PENDING_REMOVE ||
                                 p->action[i] != WKWDFX_ACTION_REPLACE)))
            return 0;
        if (p->action[i] == WKWDFX_ACTION_REPLACE ||
            (p->kind != WKWDFX_PENDING_REMOVE && p->action[i] == WKWDFX_ACTION_CREATE))
            reserved |= RESERVE_STAGE(i);
        if (p->new_backup[i])
            reserved |= RESERVE_BACKUP(i);
    }
    if (p->reserved_names & ~reserved)
        return 0;
    if (p->version == WKWDFX_PENDING_VERSION)
        for (i = WKWDFX_NT_HASH_REG; i < WKWDFX_MARKER; ++i)
            if (p->before[i].present || p->after[i].present || p->before[i].size || p->after[i].size)
                return 0;
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        if (!reg_valid(&p->before[i], i) || !reg_valid(&p->after[i], i) ||
            ((p->kind >= WKWDFX_PENDING_EXTRACT ||
              (p->kind == WKWDFX_PENDING_REMOVE && p->after[i].present)) &&
             !WkwdfxRegSame(&p->before[i], &p->after[i])))
            return 0;
    return 1;
}

/* On disk, the fixed fields retain their original x86 layout.
 * Versions 3 and 4 pack each snapshot as type, length, presence and value
 * bytes. Version 4 adds the two NT hash rows before the marker. */
#define PENDING_ALIGN(size) (((size) + sizeof(unsigned long) - 1) & ~(sizeof(unsigned long) - 1))
#define PENDING_PREFIX PENDING_ALIGN(offsetof(WkwdfxPending, dir) + WKWDFX_PATH)
#define PENDING_TRAILER offsetof(WkwdfxPending, kind)
#define PENDING_TAIL PENDING_ALIGN(offsetof(WkwdfxPending, scratch_digest) + 32 - PENDING_TRAILER)
#define SNAPSHOT_HEADER offsetof(WkwdfxRegValue, data)
#define LEGACY_SNAPSHOT PENDING_ALIGN(SNAPSHOT_HEADER + WKWDFX_REG_DATA)
#define LEGACY_REG_COUNT 6
#define LEGACY_PREFIX (PENDING_PREFIX + 2 * LEGACY_REG_COUNT * LEGACY_SNAPSHOT)

size_t WkwdfxPendingSize(const WkwdfxPending *p)
{
    size_t size = PENDING_PREFIX + PENDING_TAIL + 2 * journal_rows(p) * SNAPSHOT_HEADER;
    unsigned side, i;

    for (side = 0; side < 2; ++side) {
        const WkwdfxRegValue *values = side ? p->after : p->before;
        for (i = 0; i < journal_rows(p); ++i) {
            unsigned row = journal_row(p, i);
            if (values[row].size > (size_t)-1 - size)
                return 0;
            size += values[row].size;
        }
    }
    return size;
}

int WkwdfxPendingEncode(const WkwdfxPending *p, unsigned char *data)
{
    unsigned side, i;

    if (!WkwdfxPendingValid(p))
        return 0;
    memcpy(data, p, PENDING_PREFIX);
    data += PENDING_PREFIX;
    memcpy(data, (const unsigned char *)p + PENDING_TRAILER, PENDING_TAIL);
    data += PENDING_TAIL;
    for (side = 0; side < 2; ++side) {
        const WkwdfxRegValue *values = side ? p->after : p->before;
        for (i = 0; i < journal_rows(p); ++i) {
            unsigned row = journal_row(p, i);
            memcpy(data, &values[row], SNAPSHOT_HEADER);
            data += SNAPSHOT_HEADER;
            memcpy(data, WkwdfxRegBytes(&values[row]), values[row].size);
            data += values[row].size;
        }
    }
    return 1;
}

static int decode_legacy(WkwdfxPending *p, const unsigned char *data, size_t size)
{
    size_t tail = p->version == 1 ? 0 : PENDING_TAIL;
    unsigned side, i;

    if (size != LEGACY_PREFIX + tail)
        return 0;
    data += PENDING_PREFIX;
    for (side = 0; side < 2; ++side) {
        WkwdfxRegValue *values = side ? p->after : p->before;
        for (i = 0; i < LEGACY_REG_COUNT; ++i, data += LEGACY_SNAPSHOT)
            memcpy(&values[i == LEGACY_REG_COUNT - 1 ? WKWDFX_MARKER : i], data, LEGACY_SNAPSHOT);
    }
    memcpy((unsigned char *)p + PENDING_TRAILER, data, tail);
    p->version = WKWDFX_PENDING_VERSION;
    p->reserved_names = 0;
    return p->kind <= WKWDFX_PENDING_REMOVE && WkwdfxPendingValid(p);
}

int WkwdfxPendingDecode(WkwdfxPending *p, const unsigned char *data, size_t size)
{
    unsigned side, i;

    if (size < PENDING_PREFIX)
        return 0;
    memset(p, 0, sizeof(*p));
    memcpy(p, data, PENDING_PREFIX);
    if (p->version == 1 || p->version == 2)
        return decode_legacy(p, data, size);
    if ((p->version != WKWDFX_PENDING_VERSION && p->version != WKWDFX_PENDING_NT_VERSION) ||
        size < PENDING_PREFIX + PENDING_TAIL)
        return 0;
    data += PENDING_PREFIX;
    memcpy((unsigned char *)p + PENDING_TRAILER, data, PENDING_TAIL);
    data += PENDING_TAIL;
    size -= PENDING_PREFIX + PENDING_TAIL;
    for (side = 0; side < 2; ++side) {
        WkwdfxRegValue *values = side ? p->after : p->before;
        for (i = 0; i < journal_rows(p); ++i) {
            unsigned row = journal_row(p, i);
            if (size < SNAPSHOT_HEADER)
                return 0;
            memcpy(&values[row], data, SNAPSHOT_HEADER);
            data += SNAPSHOT_HEADER;
            size -= SNAPSHOT_HEADER;
            if (values[row].size > size)
                return 0;
            if (values[row].size > WKWDFX_REG_DATA)
                values[row].large_data = data;
            else
                memcpy(values[row].data, data, values[row].size);
            data += values[row].size;
            size -= values[row].size;
        }
    }
    return size == 0 && WkwdfxPendingValid(p);
}

static void blocked(char *blocking, const char *what)
{
    size_t n;

    if (!blocking[0]) {
        for (n = 0; n < WKWDFX_PATH - 1 && what[n]; ++n)
            blocking[n] = what[n];
        blocking[n] = '\0';
    }
}

static int same_digest(const unsigned char *a, const unsigned char *b)
{
    return !memcmp(a, b, 32);
}

static int step(const WkwdfxInstallIO *io, int result)
{
    if (result > 0 && io->step)
        io->step(io->context);
    return result;
}

static int save_pending(const WkwdfxInstallIO *io, const WkwdfxPending *p)
{
    return step(io, io->save_pending(io->context, p));
}

static int move_file(const WkwdfxInstallIO *io, const char *from, const char *to)
{
    return step(io, io->move(io->context, from, to));
}

/* A recorded scratch file is either ours to erase or a foreign file to
 * put back. If both names are occupied, preserve both for inspection. */
static int finish_scratch(const WkwdfxInstallIO *io, WkwdfxPending *p,
                          char *blocking, int *foreign)
{
    char temp[WKWDFX_PATH];
    unsigned char d[32];
    int k;

    *foreign = 0;
    if (!p->scratch_name[0])
        return 1;
    WkwdfxPath(temp, p->dir, p->scratch_name);
    k = io->exists(io->context, temp);
    if (k < 0 || (k && io->exists(io->context, p->scratch_source) != 0))
        goto stuck;
    if (k) {
        if (io->digest(io->context, temp, d) == 1 && same_digest(d, p->scratch_digest)) {
            if (!step(io, io->erase(io->context, temp, p->scratch_digest)))
                goto stuck;
        } else {
            unsigned reserved = p->reserved_names & artifact_reservation(p, p->scratch_source);

            if (reserved) {
                p->reserved_names &= ~reserved;
                if (!save_pending(io, p)) {
                    blocked(blocking, "KmdfPending");
                    return 0;
                }
            }
            if (!move_file(io, temp, p->scratch_source))
                goto stuck;
            *foreign = 1;
        }
    }
    p->scratch_name[0] = '\0';
    if (save_pending(io, p))
        return 1;
    blocked(blocking, "KmdfPending");
    return 0;

stuck:
    blocked(blocking, temp);
    return 0;
}

static int remove_matching(const WkwdfxInstallIO *io, WkwdfxPending *p,
                            const char *path, const unsigned char *digest, char *blocking)
{
    char temp[WKWDFX_PATH];
    unsigned i;
    int foreign;

    for (i = 0; i < WKWDFX_SCRATCH_COUNT; ++i)
        if (WkwdfxScratchPath(p->dir, i, temp) && io->exists(io->context, temp) == 0)
            break;
    if (i == WKWDFX_SCRATCH_COUNT)
        return 0;
    scratch_name(i, p->scratch_name);
    strcpy(p->scratch_source, path);
    memcpy(p->scratch_digest, digest, 32);
    if (!save_pending(io, p)) {
        blocked(blocking, "KmdfPending");
        return 0;
    }
    if (!move_file(io, path, temp))
        return 0;
    return finish_scratch(io, p, blocking, &foreign) && !foreign;
}

/* Only new records can use an absent-name check to claim a short write.
 * Still record the digest found so the discard cannot erase swapped bytes. */
static int clean_artifact(const WkwdfxInstallIO *io, WkwdfxPending *p, const char *path,
                          const unsigned char *want, int keep_foreign, char *blocking)
{
    unsigned char digest[32];
    int k = io->digest(io->context, path, digest);

    if (!k)
        return 1;
    if (k == 1) {
        if (same_digest(digest, want) ||
            (p->reserved_names & artifact_reservation(p, path))) {
            if (remove_matching(io, p, path, digest, blocking))
                return 1;
        } else if (keep_foreign) {
            return 1;
        }
    }
    blocked(blocking, path);
    return 0;
}

/* Put file i back as it was before the attempt. A destination that is
 * neither the original nor the new file belongs to someone else: a created
 * one is kept, a replaced one blocks (the original stays in the .OLD file). */
static int undo_file(const WkwdfxInstallIO *io, WkwdfxPending *p, unsigned i, char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    unsigned char d[32], o[32];
    int dk, ok;

    if (!p->action[i])
        return 1;
    if (!pending_paths(p, i, dest, stage, old, backup)) {
        blocked(blocking, p->dir);
        return 0;
    }
    dk = io->digest(io->context, dest, d);
    if (dk < 0) {
        blocked(blocking, dest);
        return 0;
    }
    if (p->action[i] == WKWDFX_ACTION_CREATE) {
        if (dk && same_digest(d, p->installed[i]) &&
            !remove_matching(io, p, dest, p->installed[i], blocking)) {
            blocked(blocking, dest);
            return 0;
        }
    } else if (!dk || !same_digest(d, p->prior[i])) {
        ok = io->digest(io->context, old, o);
        if (!ok && dk && !same_digest(d, p->installed[i])) {
            /* Nothing was renamed aside and the file there is not ours
             * (it replaced the original before the rename): keep it. */
        } else if (ok != 1 || !same_digest(o, p->prior[i])) {
            blocked(blocking, dk ? dest : old);
            return 0;
        } else {
            if (dk && (!same_digest(d, p->installed[i]) ||
                       !remove_matching(io, p, dest, p->installed[i], blocking))) {
                blocked(blocking, dest);
                return 0;
            }
            if (!move_file(io, old, dest) || !step(io, io->flush(io->context, dest))) {
                blocked(blocking, old);
                return 0;
            }
        }
    }
    return clean_artifact(io, p, stage, p->installed[i], 1, blocking) &&
           (!p->new_backup[i] || clean_artifact(io, p, backup, p->prior[i], 1, blocking));
}

/* A directory this attempt made goes when its proof file is ours or gone
 * (an earlier recovery may have removed the proof) and it is empty. */
static int undo_dir(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    char proof[WKWDFX_PATH];
    unsigned char d[32];
    int k;

    if (!p->made_dir)
        return 1;
    if (!WkwdfxPath(proof, p->dir, WKWDFX_DIR_MARKER)) {
        blocked(blocking, p->dir);
        return 0;
    }
    k = io->digest(io->context, proof, d);
    if (k < 0) {
        blocked(blocking, proof);
        return 0;
    }
    if (k) {
        if (!same_digest(d, p->proof) && !(p->reserved_names & RESERVE_PROOF))
            return 1;
        if (!remove_matching(io, p, proof, d, blocking)) {
            blocked(blocking, proof);
            return 0;
        }
    }
    if (step(io, io->remove_dir(io->context, p->dir)) < 0) {
        blocked(blocking, p->dir);
        return 0;
    }
    return 1;
}

/* The service group of record 0180, section 3.1: the Versions\1 Service row
 * and the four Wdf01000 rows, changed in this order, ImagePath last. */
#define GROUP_ROWS WKWDFX_IMAGE_REG_FIRST
static const unsigned char groupOrder[GROUP_ROWS] = {0, 2, 3, 4, WKWDFX_SERVICE_IMAGE};

/* Whether live holds what the kit's 9x install writes for group row r. Text
 * is compared without regard to case, as the earlier VxDs read it. */
static int group_row_expected(const WkwdfxReg *entries, unsigned r, const WkwdfxRegValue *live)
{
    WkwdfxRegValue expected;
    const unsigned char *bytes;

    WkwdfxRegData(&entries[r], &expected);
    if (!expected.present || expected.type != 1 /* REG_SZ */ ||
        live->type != expected.type || live->size != expected.size || !live->present)
        return WkwdfxRegSame(live, &expected);
    bytes = WkwdfxRegBytes(live);
    return bytes && !bytes[live->size - 1] &&
           WkwdfxEqual((const char *)bytes, (const char *)expected.data);
}

/* Read the group's live rows into live: 1 every row belongs to the legacy
 * pair, 0 one does not, -1 a row could not be read. A row belongs when it is
 * absent or holds what the kit's 9x install writes for it; for the rollback
 * of a prepared install (p given), when it is absent or holds its after or
 * its before value. */
static int group_belongs(const WkwdfxInstallIO *io, const WkwdfxPending *p,
                         WkwdfxRegValue *live, char *blocking)
{
    unsigned r;
    int belongs = 1;

    for (r = 0; r < GROUP_ROWS; ++r) {
        if (!io->reg_get(io->context, r, &live[r])) {
            blocked(blocking, io->entries[r].name);
            return -1;
        }
        if (!live[r].present)
            continue;
        if (p) {
            if (WkwdfxRegSame(&live[r], &p->after[r]) || WkwdfxRegSame(&live[r], &p->before[r]))
                continue;
        } else if (group_row_expected(io->entries, r, &live[r])) {
            continue;
        }
        belongs = 0;
    }
    return belongs;
}

/* Only a value that still holds what the attempt wrote is put back. */
static int undo_row(const WkwdfxInstallIO *io, const WkwdfxPending *p, unsigned r,
                    const WkwdfxRegValue *known, char *blocking)
{
    WkwdfxRegValue current;

    if (WkwdfxRegSame(&p->before[r], &p->after[r]))
        return 1;
    if (known)
        current = *known;
    else if (!io->reg_get(io->context, r, &current)) {
        blocked(blocking, io->entries[r].name);
        return 0;
    }
    if (!WkwdfxRegSame(&current, &p->after[r]) || WkwdfxRegSame(&current, &p->before[r]))
        return 1;
    if (!step(io, io->reg_put(io->context, r, &p->before[r]))) {
        blocked(blocking, io->entries[r].name);
        return 0;
    }
    return 1;
}

static int undo_registry(const WkwdfxInstallIO *io, const WkwdfxPending *p, char *blocking)
{
    WkwdfxRegValue live[GROUP_ROWS];
    unsigned r, last = io->service_group ? GROUP_ROWS : 0;
    int belongs;

    for (r = WKWDFX_REG_COUNT; r-- > last;)
        if (!undo_row(io, p, r, NULL, blocking))
            return 0;
    if (!last)
        return 1;
    for (r = 0; r < GROUP_ROWS && WkwdfxRegSame(&p->before[r], &p->after[r]); ++r)
        ;
    if (r == GROUP_ROWS)
        return 1;
    /* A group with a foreign row is kept whole. */
    belongs = group_belongs(io, p, live, blocking);
    if (belongs <= 0)
        return !belongs;
    for (r = 0; r < GROUP_ROWS; ++r)
        if (!undo_row(io, p, groupOrder[r], &live[groupOrder[r]], blocking))
            return 0;
    return 1;
}

static int has_digest(const WkwdfxInstallIO *io, const char *path, const unsigned char *want)
{
    unsigned char d[32];

    return io->digest(io->context, path, d) == 1 && same_digest(d, want);
}

/* Publish without overwriting a name. When absence is unexpected, the
 * expected prior bytes at .OLD prove the first rename already happened. */
static int publish_file(const WkwdfxInstallIO *io, const char *dest, const char *stage,
                         const char *old, const unsigned char *want, const unsigned char *prior,
                         int allow_absent)
{
    unsigned char d[32];
    int k = io->digest(io->context, dest, d);

    if (k < 0)
        return 0;
    if (k && same_digest(d, want))
        return step(io, io->flush(io->context, dest));
    if (!has_digest(io, stage, want))
        return 0;
    if (k) {
        if (!prior || !same_digest(d, prior) || !move_file(io, dest, old))
            return 0;
        if (!has_digest(io, old, prior)) {
            /* A replacement raced the check. Put it back without overwriting. */
            move_file(io, old, dest);
            return 0;
        }
    } else if (prior && !allow_absent && !has_digest(io, old, prior)) {
        return 0;
    }
    return move_file(io, stage, dest) && has_digest(io, dest, want) &&
           step(io, io->flush(io->context, dest));
}

static int clean_file(const WkwdfxInstallIO *io, WkwdfxPending *p, const char *path,
                      const unsigned char *want, int keep_foreign, char *blocking)
{
    unsigned char d[32];
    int k = io->digest(io->context, path, d);

    if (!k || (k == 1 && !same_digest(d, want) && keep_foreign))
        return 1;
    if (k == 1 && same_digest(d, want) && remove_matching(io, p, path, want, blocking))
        return 1;
    blocked(blocking, path);
    return 0;
}

/* A committed record is evidence of intent, not evidence that a rename
 * survived. Check the entire pair before discarding either original. */
static int finish_install(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    char proof[WKWDFX_PATH];
    unsigned i;

    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        if (!has_digest(io, dest, p->installed[i]) &&
            !publish_file(io, dest, stage, old, p->installed[i],
                          p->action[i] == WKWDFX_ACTION_REPLACE ? p->prior[i] : NULL, 1)) {
            blocked(blocking, dest);
            return 0;
        }
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        /* Extraction wrote the backup before commit. Changed bytes may
         * belong to another writer even if preflight reserved the name. */
        if ((p->action[i] && !clean_file(io, p, stage, p->installed[i], 0, blocking)) ||
            (p->action[i] == WKWDFX_ACTION_REPLACE &&
             !clean_file(io, p, old, p->prior[i], 1, blocking)) ||
            (p->kind >= WKWDFX_PENDING_EXTRACT && p->new_backup[i] &&
             !clean_file(io, p, backup, p->prior[i], 1, blocking)))
            return 0;
    }
    if (p->kind >= WKWDFX_PENDING_EXTRACT && p->made_dir) {
        WkwdfxPath(proof, p->dir, WKWDFX_DIR_MARKER);
        return clean_file(io, p, proof, p->proof, 0, blocking);
    }
    return 1;
}

/* Removal runs forward from the prepared record. The backup survives
 * until the restored pair and registry deletions are committed. */
static int finish_remove_files(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    unsigned char d[32];
    unsigned i;
    int k;

    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        if (p->action[i] == WKWDFX_ACTION_CREATE) {
            if (!clean_file(io, p, dest, p->installed[i], 0, blocking))
                return 0;
        } else if (p->action[i] == WKWDFX_ACTION_REPLACE) {
            k = io->digest(io->context, dest, d);
            if (k == 1 && same_digest(d, p->prior[i])) {
                if (step(io, io->flush(io->context, dest)))
                    continue;
            } else if (!k || (k == 1 && same_digest(d, p->installed[i]))) {
                if (!has_digest(io, stage, p->prior[i])) {
                    if (!clean_artifact(io, p, stage, p->prior[i], 0, blocking))
                        goto restore_installed;
                    if (!step(io, io->stage_backup(io->context, backup, stage, p->prior[i]))) {
                        blocked(blocking, stage);
                        goto restore_installed;
                    }
                }
                /* Restore a verified backup even if the user deleted the live file. */
                if (publish_file(io, dest, stage, old, p->prior[i], p->installed[i], 1))
                    continue;
            }
restore_installed:
            /* If publication is blocked, put the installed file back when
             * we still have it and the live name is free. Keep the journal. */
            if (io->exists(io->context, dest) == 0 && has_digest(io, old, p->installed[i]) &&
                move_file(io, old, dest))
                step(io, io->flush(io->context, dest));
            if (!blocking[0])
                blocked(blocking, dest);
            return 0;
        }
    }
    return 1;
}

static int finish_remove_registry(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    const WkwdfxReg *entries = io->entries;
    WkwdfxRegValue current, live[GROUP_ROWS], none;
    unsigned i = 0;
    int belongs;

    if (io->service_group) {
        /* By the live values, not the record's snapshot (which may hold a
         * changed row, or an earlier kit's order of deletion). */
        belongs = group_belongs(io, NULL, live, blocking);
        if (belongs < 0)
            return 0;
        memset(&none, 0, sizeof(none));
        for (i = 0; belongs && i < GROUP_ROWS; ++i)
            if (live[groupOrder[i]].present &&
                !step(io, io->reg_put(io->context, groupOrder[i], &none))) {
                blocked(blocking, entries[groupOrder[i]].name);
                return 0;
            }
        i = GROUP_ROWS;
    }
    for (; i < WKWDFX_REG_COUNT; ++i) {
        if (WkwdfxRegSame(&p->before[i], &p->after[i]))
            continue;
        if (!io->reg_get(io->context, i, &current) ||
            ((WkwdfxRegSame(&current, &p->before[i]) || !current.present) &&
             !step(io, io->reg_put(io->context, i, &p->after[i])))) {
            blocked(blocking, entries[i].name);
            return 0;
        }
    }
    return 1;
}

static int finish_remove(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    unsigned i;

    if (!finish_remove_files(io, p, blocking))
        return 0;
    if (p->state == WKWDFX_PENDING_PREPARED) {
        p->state = WKWDFX_PENDING_COMMITTED;
        if (!save_pending(io, p)) {
            blocked(blocking, "KmdfPending");
            return 0;
        }
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        if (p->action[i] != WKWDFX_ACTION_REPLACE)
            continue;
        pending_paths(p, i, dest, stage, old, backup);
        if (!clean_file(io, p, stage, p->prior[i], 0, blocking) ||
            !clean_file(io, p, old, p->installed[i], 1, blocking) ||
            !clean_file(io, p, backup, p->prior[i], 1, blocking))
            return 0;
    }
    return undo_dir(io, p, blocking) && finish_remove_registry(io, p, blocking);
}

enum WkwdfxInstallResult WkwdfxRecover(const WkwdfxInstallIO *io, WkwdfxPending *p, char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    unsigned i;
    int foreign;

    blocking[0] = '\0';
    if (!io->entries || p->version != journal_version(io) || !WkwdfxPendingValid(p)) {
        blocked(blocking, "KmdfPending");
        return WKWDFX_INSTALL_STUCK;
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i)
        if (!pending_paths(p, i, dest, stage, old, backup)) {
            blocked(blocking, p->dir);
            return WKWDFX_INSTALL_STUCK;
        }
    if (!finish_scratch(io, p, blocking, &foreign))
        return WKWDFX_INSTALL_STUCK;
    if (p->kind == WKWDFX_PENDING_REMOVE || p->state == WKWDFX_PENDING_COMMITTED) {
        if (p->kind == WKWDFX_PENDING_REMOVE ? !finish_remove(io, p, blocking) :
                                               !finish_install(io, p, blocking))
            return WKWDFX_INSTALL_STUCK;
        if (!save_pending(io, NULL)) {
            blocked(blocking, "KmdfPending");
            return WKWDFX_INSTALL_CLEANUP;
        }
        return WKWDFX_INSTALL_DONE;
    }
    if (!undo_registry(io, p, blocking))
        return WKWDFX_INSTALL_STUCK;
    for (i = WkwdfxPendingFileCount(p); i-- > 0;)
        if (!undo_file(io, p, i, blocking))
            return WKWDFX_INSTALL_STUCK;
    if (!undo_dir(io, p, blocking))
        return WKWDFX_INSTALL_STUCK;
    if (!save_pending(io, NULL)) {
        blocked(blocking, "KmdfPending");
        return WKWDFX_INSTALL_STUCK;
    }
    return WKWDFX_INSTALL_FAILED;
}

enum WkwdfxInstallResult WkwdfxRemoveRun(const WkwdfxInstallIO *io, WkwdfxPending *p,
                                         char *blocking)
{
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    unsigned char digest[32];
    unsigned i;
    int state;

    blocking[0] = '\0';
    if (!io->entries) return WKWDFX_INSTALL_FAILED;
    p->version = journal_version(io);
    p->kind = WKWDFX_PENDING_REMOVE;
    p->reserved_names = 0;
    p->state = WKWDFX_PENDING_PREPARED;
    if (!WkwdfxPendingValid(p))
        return WKWDFX_INSTALL_FAILED;
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        if (!pending_paths(p, i, dest, stage, old, backup))
            return WKWDFX_INSTALL_FAILED;
        if (p->action[i] == WKWDFX_ACTION_NONE)
            continue;
        state = io->digest(io->context, dest, digest);
        if (state < 0) {
            blocked(blocking, dest);
            return WKWDFX_REMOVE_READ_ERROR;
        }
        if (state == 1 && p->action[i] == WKWDFX_ACTION_REPLACE &&
            !same_digest(digest, p->installed[i]) && !same_digest(digest, p->prior[i])) {
            blocked(blocking, dest);
            return WKWDFX_REMOVE_REFUSED;
        }
        if (state == 1 && p->action[i] == WKWDFX_ACTION_CREATE &&
            !same_digest(digest, p->installed[i]))
            p->action[i] = WKWDFX_ACTION_NONE;
        if (p->action[i] == WKWDFX_ACTION_REPLACE) {
            int restore = !state || !same_digest(digest, p->prior[i]);

            /* Cleanup must be able to read any backup, even if no restore is needed. */
            state = io->digest(io->context, backup, digest);
            if (state < 0 || (restore && (state != 1 || !same_digest(digest, p->prior[i])))) {
                blocked(blocking, backup);
                return state < 0 ? WKWDFX_REMOVE_READ_ERROR : WKWDFX_REMOVE_BAD_BACKUP;
            }
            if (io->exists(io->context, stage) != 0 || io->exists(io->context, old) != 0) {
                blocked(blocking, p->dir);
                return WKWDFX_INSTALL_STUCK;
            }
            p->reserved_names |= RESERVE_STAGE(i);
        }
    }
    if (!save_pending(io, p)) {
        blocked(blocking, "KmdfPending");
        return WKWDFX_INSTALL_STUCK;
    }
    return WkwdfxRecover(io, p, blocking);
}

/* The order: record, directory, backups, staged copies, publication by
 * rename (an original is renamed aside first), registry values with the
 * ownership marker last, the committed record, cleanup. Any failure before
 * the committed record undoes the attempt from the record alone, as a
 * later run does after an interruption. */
enum WkwdfxInstallResult WkwdfxInstallRun(const WkwdfxInstallIO *io, WkwdfxPending *p,
                                          const WkwdfxBlob *files, const WkwdfxBlob *previous,
                                          char *blocking)
{
    static const unsigned char marker[] = WKWDFX_DIR_MARKER;
    char dest[WKWDFX_PATH], stage[WKWDFX_PATH], old[WKWDFX_PATH], backup[WKWDFX_PATH];
    char proof[WKWDFX_PATH];
    WkwdfxBlob proof_blob;
    unsigned i;

    blocking[0] = '\0';
    if (!io->entries) return WKWDFX_INSTALL_FAILED;
    p->version = journal_version(io);
    p->reserved_names = 0;
    p->state = WKWDFX_PENDING_PREPARED;
    if (p->kind == WKWDFX_PENDING_REMOVE || !WkwdfxPendingValid(p) ||
        !WkwdfxPath(proof, p->dir, WKWDFX_DIR_MARKER))
        return WKWDFX_INSTALL_FAILED;
    if (p->made_dir) {
        if (io->exists(io->context, proof) != 0) {
            blocked(blocking, proof);
            return WKWDFX_INSTALL_STUCK;
        }
        p->reserved_names |= RESERVE_PROOF;
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        if (!pending_paths(p, i, dest, stage, old, backup))
            return WKWDFX_INSTALL_FAILED;
        if (io->exists(io->context, stage) != 0 ||
            (p->action[i] == WKWDFX_ACTION_REPLACE && io->exists(io->context, old) != 0)) {
            blocked(blocking, p->dir);
            return WKWDFX_INSTALL_STUCK;
        }
        if (p->action[i])
            p->reserved_names |= RESERVE_STAGE(i);
        if (p->new_backup[i]) {
            if (io->exists(io->context, backup) != 0) {
                blocked(blocking, backup);
                return WKWDFX_INSTALL_STUCK;
            }
            p->reserved_names |= RESERVE_BACKUP(i);
        }
    }
    if (!save_pending(io, p)) {
        blocked(blocking, "KmdfPending");
        return WKWDFX_INSTALL_STUCK;
    }
    if (p->made_dir) {
        proof_blob.data = marker;
        proof_blob.size = sizeof(marker);
        if (!step(io, io->make_dir(io->context, p->dir))) {
            /* Do not undo from a record that still claims the directory. */
            p->made_dir = 0;
            p->reserved_names &= ~RESERVE_PROOF;
            if (!save_pending(io, p)) {
                blocked(blocking, "KmdfPending");
                return WKWDFX_INSTALL_STUCK;
            }
            goto undo;
        }
        if (!step(io, io->write_new(io->context, proof, proof_blob)))
            goto undo;
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        if (p->new_backup[i] && !step(io, io->write_new(io->context, backup, previous[i])))
            goto undo;
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        if (p->action[i] && !step(io, io->write_new(io->context, stage, files[i])))
            goto undo;
    }
    for (i = 0; i < WkwdfxPendingFileCount(p); ++i) {
        pending_paths(p, i, dest, stage, old, backup);
        if (p->action[i] &&
            !publish_file(io, dest, stage, old, p->installed[i],
                          p->action[i] == WKWDFX_ACTION_REPLACE ? p->prior[i] : NULL, 0))
            goto undo;
    }
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        if (!WkwdfxRegSame(&p->before[i], &p->after[i]) &&
            !step(io, io->reg_put(io->context, i, &p->after[i])))
            goto undo;
    p->state = WKWDFX_PENDING_COMMITTED;
    if (save_pending(io, p))
        return WkwdfxRecover(io, p, blocking);
    /* The committed record may or may not be on disk: undo only once the
     * prepared one is written again, else leave both states recoverable. */
    p->state = WKWDFX_PENDING_PREPARED;
    if (!save_pending(io, p)) {
        blocked(blocking, "KmdfPending");
        return WKWDFX_INSTALL_STUCK;
    }
undo:
    p->state = WKWDFX_PENDING_PREPARED;
    return WkwdfxRecover(io, p, blocking);
}

int WkwdfxLaysPair(unsigned long version)
{
    return !(version & 0x80000000UL);
}

/* retire9x (record 0180, section 3.1). 1: absent, or the empty owner with
 * the folder dir; 0: another owner or folder; -1: unreadable. */
static int retire_owner(const WkwdfxRegValue *marker, const char *dir)
{
    WkwdfxLedger record;
    const char *owner;

    if (!marker->present)
        return 1;
    if (!WkwdfxReadLedger(marker, &record, &owner))
        return -1;
    return !*owner && WkwdfxEqual(record.dir, dir);
}

enum WkwdfxResult WkwdfxRetireEligible(const WkwdfxRegValue *ledger, const WkwdfxPending *pending,
                                       const char *dir)
{
    int own[3];
    unsigned i, count = pending ? 3 : 1;

    own[0] = retire_owner(ledger, dir);
    if (pending) {
        own[1] = retire_owner(&pending->before[WKWDFX_MARKER], dir);
        own[2] = retire_owner(&pending->after[WKWDFX_MARKER], dir);
    }
    for (i = 0; i < count; ++i)
        if (own[i] < 0)
            return WKWDFX_WRITE;
    for (i = 0; i < count; ++i)
        if (!own[i])
            return WKWDFX_OWNERSHIP;
    return pending && !WkwdfxEqual(pending->dir, dir) ? WKWDFX_OWNERSHIP : WKWDFX_OK;
}

enum WkwdfxLegacy WkwdfxRetireLegacy(const WkwdfxRegValue *ledger, const WkwdfxPending *pending,
                                     const char *dir)
{
    if (!ledger->present && !pending)
        return WKWDFX_LEGACY_NONE;
    if (WkwdfxRetireEligible(ledger, pending, dir) != WKWDFX_OK)
        return WKWDFX_LEGACY_KEPT;
    if (ledger->present || pending->kind <= WKWDFX_PENDING_REMOVE)
        return WKWDFX_LEGACY_REMOVABLE;
    return WKWDFX_LEGACY_EXTRACTION;
}

static void retire_note(const WkwdfxRetireIO *r, const char *what, const char *name)
{
    r->note(r->io->context, what, name);
}

typedef struct {
    const WkwdfxRetireIO *retire;
    unsigned left;
} RetireListing;

static void retire_left(void *arg, const char *path)
{
    RetireListing *listing = arg;

    retire_note(listing->retire, "Left in the folder:", path);
    ++listing->left;
}

/* A sharing violation is exit 6: the records stay, and a later run
 * completes from them what this one began. Anything else is a failure. */
static enum WkwdfxResult retire_stopped(const WkwdfxRetireIO *r, const char *blocking)
{
    if (blocking[0])
        retire_note(r, "Stopped at:", blocking);
    if (r->locked(r->io->context)) {
        retire_note(r, "A file is in use. The records are kept for the next run.", NULL);
        return WKWDFX_LOCKED;
    }
    return WKWDFX_WRITE;
}

int WkwdfxRetireKit(const WkwdfxRegValue *location, char *folder)
{
    char kit[WKWDFX_PATH];
    size_t length;

    if (!location->present)
        return 0;
    if (location->type != 1 /* REG_SZ */ || location->size < 2 || location->size > sizeof(kit) ||
        location->data[location->size - 1])
        return -1;
    memcpy(kit, location->data, location->size);
    length = strlen(kit);
    if (length + 1 != location->size)
        return -1;
    if (kit[length - 1] == '\\')
        kit[length - 1] = '\0';
    return WkwdfxPath(folder, kit, "WKWDF") ? 1 : -1;
}

/* Delete key and each key above it while it is left empty, keeping the first
 * three levels. Windows 95, 98 and Me's RegDeleteKey takes the subkeys with
 * it, so a key goes only when it holds neither a value nor a subkey. */
static void retire_prune(const WkwdfxRetireIO *r, const char *key)
{
    char path[WKWDFX_PATH], *cut, *p;
    unsigned depth;
    int state;

    if (strlen(key) >= sizeof(path))
        return;
    strcpy(path, key);
    for (;;) {
        for (depth = 1, p = path; *p; ++p)
            depth += *p == '\\';
        cut = strrchr(path, '\\');
        if (depth <= 3 || !cut)
            return;
        state = r->key_state(r->io->context, path);
        if (state < 0 || state > 1 || (state && !r->drop_key(r->io->context, path)))
            return;
        *cut = '\0';
    }
}

/* Today's 9x removal of the ledger's pair (WKWDFX remove), with the service
 * group planned as one. */
static enum WkwdfxResult retire_remove(const WkwdfxRetireIO *r, const char *dir,
                                       const WkwdfxRegValue *marker)
{
    const WkwdfxInstallIO *io = r->io;
    void *c = io->context;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    WkwdfxPending p;
    WkwdfxPair pair;
    WkwdfxLedger record;
    const char *owner;
    int known_image[WKWDFX_FILE_COUNT], belongs = 1, k;
    char paths[WKWDFX_FILE_COUNT][WKWDFX_PATH], proof[WKWDFX_PATH], blocking[WKWDFX_PATH];
    unsigned char digest[32];
    unsigned i;
    enum WkwdfxInstallResult result;

    blocking[0] = '\0';
    /* From here a sharing violation stops with nothing changed. */
    (void)r->locked(c);
    if (!WkwdfxReadLedger(marker, &record, &owner) || *owner || !WkwdfxEqual(record.dir, dir) ||
        !WkwdfxPath(proof, dir, WKWDFX_DIR_MARKER))
        return WKWDFX_WRITE;
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, dir);
    memcpy(p.proof, r->proof, sizeof(p.proof));
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        if (!WkwdfxPath(paths[i], dir, WkwdfxFiles[i]))
            return WKWDFX_WRITE;
    if (record.made_dir) {
        k = io->digest(c, proof, digest);
        if (k < 0) {
            blocked(blocking, proof);
            return retire_stopped(r, blocking);
        }
        p.made_dir = k && same_digest(digest, p.proof);
    }
    memcpy(p.action, record.owner, sizeof(p.action));
    memcpy(p.installed, record.installed, sizeof(p.installed));
    memcpy(p.prior, record.original, sizeof(p.prior));
    memset(&pair, 0, sizeof(pair));
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        known_image[i] = r->image(c, paths[i], record.installed[i], &pair.images[i]) == 1;
        if (!known_image[i] && r->locked(c)) {
            retire_note(r, "Stopped at:", paths[i]);
            retire_note(r, "A file is in use. The records are kept for the next run.", NULL);
            return WKWDFX_LOCKED;
        }
    }
    WkwdfxRegistry(entries, dir, paths[1], &pair, 0, NULL, NULL);
    for (i = 0; i < WKWDFX_MARKER; ++i)
        if (!r->snapshot(c, i, &p.before[i])) {
            retire_note(r, "Could not read the registry value", entries[i].name);
            return WKWDFX_WRITE;
        }
    WkwdfxRemoveRegistry(entries, &p, known_image);
    for (i = 0; i < GROUP_ROWS; ++i)
        if (p.before[i].present && !group_row_expected(entries, i, &p.before[i]))
            belongs = 0;
    /* The removal changes the group by its live values. A group kept whole is
     * not in the record (a foreign value may be longer than it holds). */
    for (i = 0; i < GROUP_ROWS; ++i) {
        memset(&p.after[i], 0, sizeof(p.after[i]));
        if (!belongs)
            memset(&p.before[i], 0, sizeof(p.before[i]));
    }
    p.before[WKWDFX_MARKER] = *marker;
    result = WkwdfxRemoveRun(io, &p, blocking);
    if (result == WKWDFX_REMOVE_REFUSED) {
        retire_note(r, "A file that /FORCE replaced has changed since; the record and the backup "
                       "are kept for a check by hand:", blocking);
        return WKWDFX_RECOVER;
    }
    if (result == WKWDFX_REMOVE_BAD_BACKUP) {
        retire_note(r, "The backup of a file that /FORCE replaced is missing or changed:", blocking);
        return WKWDFX_WRITE;
    }
    if (result != WKWDFX_INSTALL_DONE)
        return retire_stopped(r, blocking);
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        if (record.owner[i] == WKWDFX_REPLACED)
            retire_note(r, "Restored the original file:", paths[i]);
        else if (record.owner[i] == WKWDFX_CREATED && p.action[i] == WKWDFX_ACTION_NONE)
            retire_note(r, "Kept a file that changed after it was laid:", paths[i]);
        else if (record.owner[i] == WKWDFX_KEEP && io->exists(c, paths[i]) == 1)
            retire_note(r, "Kept a file that was in place before the pair was laid:", paths[i]);
    }
    retire_note(r, "Removed the recorded KMDF installation at", dir);
    return WKWDFX_OK;
}

static void retire_row_name(char *name, const WkwdfxReg *entry)
{
    size_t key = strlen(entry->key);

    if (key + strlen(entry->name) + 2 > WKWDFX_PATH) {
        strcpy(name, entry->name);
        return;
    }
    memcpy(name, entry->key, key);
    name[key] = '\\';
    strcpy(name + key + 1, entry->name);
}

enum WkwdfxResult WkwdfxRetire9x(const WkwdfxRetireIO *r, const char *dir)
{
    /* Every name of a pair or an extraction, for a folder that cannot be listed. */
    static const char *const *const known[] = {
        WkwdfxFiles, WkwdfxCabinetNames, WkwdfxBackupNames, stageNames, oldNames
    };
    const WkwdfxInstallIO *io = r->io;
    void *c = io->context;
    WkwdfxRegValue marker, value;
    WkwdfxPending p;
    RetireListing listing;
    char blocking[WKWDFX_PATH], name[WKWDFX_PATH];
    int pending, kept = 0, unread = 0, listed, group = 0;
    unsigned i;
    enum WkwdfxResult rc;
    enum WkwdfxInstallResult result;

    blocking[0] = '\0';
    if (!io->entries || io->entries[WKWDFX_NT_HASH_REG].key || !io->service_group)
        return WKWDFX_USAGE;
    if (!io->reg_get(c, WKWDFX_MARKER, &marker)) {
        retire_note(r, "Could not read the KmdfFiles record. Nothing was changed.", NULL);
        return WKWDFX_WRITE;
    }
    pending = r->load_pending(c, &p);
    if (pending < 0) {
        retire_note(r, "The KmdfPending record is not usable. Nothing was changed.", NULL);
        return WKWDFX_WRITE;
    }
    rc = WkwdfxRetireEligible(&marker, pending ? &p : NULL, dir);
    if (rc == WKWDFX_OWNERSHIP) {
        retire_note(r, "The recorded KMDF files belong to another owner or folder. Nothing was "
                       "changed:", pending && !marker.present ? p.dir : dir);
        return rc;
    }
    if (rc != WKWDFX_OK) {
        retire_note(r, "An ownership record of the KMDF files cannot be read. Nothing was changed.",
                    NULL);
        return WKWDFX_WRITE;
    }
    if (pending) {
        retire_note(r, p.kind == WKWDFX_PENDING_REMOVE || p.state == WKWDFX_PENDING_COMMITTED
                       ? "Finishing an interrupted KMDF operation at" :
                       "Undoing an interrupted KMDF operation at", dir);
        (void)r->locked(c);
        result = WkwdfxRecover(io, &p, blocking);
        if (result != WKWDFX_INSTALL_FAILED && result != WKWDFX_INSTALL_DONE)
            return retire_stopped(r, blocking);
        for (i = 0; p.kind == WKWDFX_PENDING_REMOVE && i < WKWDFX_FILE_COUNT; ++i)
            if (p.action[i] == WKWDFX_ACTION_REPLACE && WkwdfxPath(name, dir, WkwdfxFiles[i]))
                retire_note(r, "Restored the original file:", name);
        if (p.kind >= WKWDFX_PENDING_EXTRACT && p.state == WKWDFX_PENDING_COMMITTED)
            retire_note(r, "The output of an earlier extraction is kept in", dir);
        if (!io->reg_get(c, WKWDFX_MARKER, &marker)) {
            retire_note(r, "Could not read the KmdfFiles record.", NULL);
            return WKWDFX_WRITE;
        }
    }
    if (marker.present) {
        rc = retire_remove(r, dir, &marker);
        if (rc != WKWDFX_OK)
            return rc;
    } else if (!pending) {
        retire_note(r, "No KMDF installation is recorded at", dir);
    }

    /* The result is read from what is left, also what an earlier run kept. */
    for (i = 0; i < WKWDFX_MARKER; ++i) {
        if (!io->entries[i].key)
            continue;
        retire_row_name(name, &io->entries[i]);
        if (!io->reg_get(c, i, &value)) {
            retire_note(r, "Could not read the registry value", name);
            unread = 1;
        } else if (value.present) {
            retire_note(r, "Kept the registry value", name);
            kept = 1;
            group |= i < GROUP_ROWS;
        }
    }
    if (group)
        retire_note(r, "The Wdf01000 service registration is kept whole.", NULL);
    else if (!unread) {
        /* Keys the pair's rows leave empty go; other values and subkeys stay. */
        retire_prune(r, io->entries[WKWDFX_SERVICE_IMAGE].key);
        retire_prune(r, io->entries[0].key);
    }
    listing.retire = r;
    listing.left = 0;
    listed = r->list_dir(c, dir, retire_left, &listing);
    if (listing.left)
        kept = 1;
    if (!listed) {
        for (i = 0; i <= 2 * sizeof(known) / sizeof(known[0]); ++i)
            if (WkwdfxPath(name, dir, i / 2 < sizeof(known) / sizeof(known[0])
                                      ? known[i / 2][i % 2] : WKWDFX_DIR_MARKER) &&
                io->exists(c, name) == 1) {
                retire_note(r, "Kept:", name);
                kept = 1;
            }
        retire_note(r, "The folder could not be listed:", dir);
    }
    if (kept) {
        retire_note(r, "Some files or settings were kept. They are not used.", NULL);
        return WKWDFX_RETAINED;
    }
    if (!listed || unread)
        return WKWDFX_UNLISTED;
    retire_note(r, "Nothing is left of Microsoft's KMDF files in", dir);
    return WKWDFX_OK;
}
