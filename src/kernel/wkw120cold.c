/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wkw120cold.h"
#include "wkavs9x.h"
#include "pebind.h"
#include "../rt/rtsha256.h"

#if defined(_M_IX86) || defined(__i386__)
typedef char WK_COLD_METADATA_X86_LAYOUT[
    (sizeof(WK_COLD_METADATA) == 44 && offsetof(WK_COLD_METADATA, Hash) == 4 &&
     offsetof(WK_COLD_METADATA, Image) == 36 && offsetof(WK_COLD_BUILD, Images) == 4 &&
     offsetof(WKW120_KMDF_IMAGE, EntryRva) == 0 && offsetof(WKW120_KMDF_IMAGE, Size) == 4) ? 1 : -1];
#endif

static unsigned upper(unsigned c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

static int equal(const char *a, const char *b, int fold)
{
    while (*a && (fold ? upper((unsigned char)*a) == upper((unsigned char)*b) : *a == *b)) {
        ++a;
        ++b;
    }
    return *a == *b;
}

int WkColdEdition(unsigned long vmm, unsigned minor, unsigned long build)
{
    vmm &= 0xffffUL;
    return (vmm == 0x040a && minor == 10 && build == 2222) ||
           (vmm == 0x045a && minor == 90 && build == 3000);
}

int WkColdContext(unsigned long initState, int nativeEntry, int dosReady, int sameDosRoute)
{
    /* Windows Me DDK VMM.H: SYSSTATE_PREDEVICEINIT through Device_Init. */
    return initState >= 0x10000000UL && initState < WK_AVS_9X_KERNEL32_INITED &&
           nativeEntry && (dosReady || sameDosRoute);
}

const char *WkColdComponent(const char *name)
{
    static const char punctuation[] = "!#$%&'()-@^_`{}~";
    char base[9];
    unsigned length = 0, extension = 0;
    const char *p;
    int dot = 0;

    for (p = name; *p && *p != '\\'; ++p) {
        unsigned c = upper((unsigned char)*p);
        const char *allowed = punctuation;
        if (c == '.' && length && !dot) {
            dot = 1;
            continue;
        }
        while (*allowed && (unsigned char)*allowed != c) ++allowed;
        if (!*allowed && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return 0;
        if (dot) {
            if (++extension > 3) return 0;
        } else {
            if (length == 8) return 0;
            base[length++] = (char)c;
        }
    }
    if (!length || (dot && !extension)) return 0;
    base[length] = 0;
    if (equal(base, "CON", 0) || equal(base, "PRN", 0) || equal(base, "AUX", 0) ||
        equal(base, "NUL", 0) || equal(base, "CLOCK$", 0)) return 0;
    if (length == 4 && base[3] >= '1' && base[3] <= '9' &&
        ((base[0] == 'C' && base[1] == 'O' && base[2] == 'M') ||
         (base[0] == 'L' && base[1] == 'P' && base[2] == 'T'))) return 0;
    return p;
}

const WK_COLD_BUILD *WkColdSelect(const WK_COLD_BUILD *builds, const char *active)
{
    const char *end = WkColdComponent(active);
    if (!end || *end) return 0;
    for (; builds->Build; ++builds)
        if (equal(builds->Build, active, 1)) return builds;
    return 0;
}

int WkColdPaths(const char *folder, const char *build, char paths[2][WKW120_KMDF_PATH])
{
    static const char *const leaves[2] = { "\\WDFLDR.SYS", "\\WDF01000.SYS" };
    const char *part, *end, *from;
    unsigned i;
    unsigned drive = upper((unsigned char)folder[0]);
    if (drive < 'A' || drive > 'Z' || folder[1] != ':' || folder[2] != '\\') return 0;
    for (part = folder + 3;; part = end + 1) {
        end = WkColdComponent(part);
        if (!end) return 0;
        if (!*end) break;
    }
    if (!equal(part, build, 1) || (size_t)(end - folder) > WKW120_KMDF_PATH - sizeof("\\WDF01000.SYS"))
        return 0;
    for (i = 0; i < 2; ++i) {
        char *to = paths[i];
        for (from = folder; *from; ++from) *to++ = *from;
        for (from = leaves[i]; (*to++ = *from++) != 0;) { }
    }
    return 1;
}

int WkColdBudget(const WK_COLD_BUILD *build)
{
    /* The temporary V86 area plus four pages for the transaction, stack
     * scratch and heap bookkeeping. Reserve worst-case alignment slack for
     * each map. Reserve 64 KiB for the bounded provider detector and its
     * loader bookkeeping. Check bounds before rounding on a 32-bit host. */
    unsigned long used = 2 * WK_COLD_ALIGNMENT + 4 * 4096UL;
    unsigned i;
    for (i = 0; i < 2; ++i) {
        unsigned long length = build->Images[i].Length, size = build->Images[i].Image.Size;
        if (!length || length > WK_COLD_LIMIT || !size || size > WK_COLD_LIMIT) return 0;
        used += ((length + 4095) & ~4095UL) +
                ((size + WK_COLD_ALIGNMENT - 1 + 4095) & ~4095UL);
        if (used > WK_COLD_LIMIT) return 0;
    }
    return 1;
}

void *WkColdExport(const WK_COLD_MAP *map, const char *name)
{
    const unsigned char *address = WkPbFindExportMapped(map->Base, map->Image.Size, name);
    if (!address ||
        !WkPbExecutableRva(map->Base, map->Image.Size, (unsigned long)(address - map->Base)))
        return 0;
    return (void *)address;
}

typedef struct {
    const WK_COLD_IO *Io;
    const WK_COLD_PAIR *Pair;
    int Framework;
} WK_COLD_RESOLVER;

static void *resolveCold(void *context, const char *module, const char *name, unsigned ordinal)
{
    const WK_COLD_RESOLVER *resolver = context;
    if (equal(module, "wdfldr.sys", 1))
        return resolver->Framework && name ? WkColdExport(&resolver->Pair->Maps[0], name) : 0;
    if (resolver->Framework && name && equal(module, "ntoskrnl.exe", 1) &&
        equal(name, "IofCallDriver", 0))
        return resolver->Io->CallDriver;
    return resolver->Io->Lookup(resolver->Pair->Lease, module, name, ordinal);
}

static long mapCold(const WK_COLD_IO *io, const unsigned char *buffer, unsigned long length,
                    const WK_COLD_METADATA *metadata, int framework, WK_COLD_PAIR *pair)
{
    WK_COLD_MAP *map = &pair->Maps[framework];
    unsigned long extent = metadata->Image.Size;
    size_t address, aligned;
    WK_COLD_RESOLVER context = { io, pair, framework };
    WKPB_RESOLVER resolver = { 0, 0, 0, resolveCold, &context };
    WKPB_RESULT result;

    if (!extent || WkPbImageSize(buffer, length) != extent ||
        !WkPbColdHeaders(buffer, length, extent, metadata->Image.EntryRva))
        return WKW120_KMDF_BAD_IMAGE;

    map->Allocation = io->Allocate(io->Context, extent + WK_COLD_ALIGNMENT - 1);
    if (!map->Allocation) return WK_COLD_RESOURCES;
    address = (size_t)map->Allocation;
    if (address > (size_t)-1 - (WK_COLD_ALIGNMENT - 1)) return WK_COLD_RESOURCES;
    aligned = (address + WK_COLD_ALIGNMENT - 1) & ~(size_t)(WK_COLD_ALIGNMENT - 1);
    if (aligned > (size_t)-1 - (extent - 1)) return WK_COLD_RESOURCES;
    map->Base = (unsigned char *)aligned;
    map->Image = metadata->Image;

    WkPbBind(buffer, length, map->Base, extent, (WKPB_ADDR)aligned, &resolver, 1, &result);
    if (result.Status == WKPB_UNRESOLVED) {
        io->Trace("WKW120: KMDF cold unresolved module ", result.Module, 0);
        io->Trace("WKW120: KMDF cold unresolved import ", result.Name, result.Ordinal);
        return WK_COLD_EXPORT;
    }
    if (result.Status != WKPB_OK) return WKW120_KMDF_BAD_IMAGE;
    io->Trace("WKW120: KMDF cold private map ", framework ? "WDF01000" : "WDFLDR", (long)aligned);
    return 0;
}

void WkColdRelease(const WK_COLD_IO *io, WK_COLD_PAIR *pair)
{
    unsigned i = 2;
    while (i) {
        WK_COLD_MAP *map = &pair->Maps[--i];
        map->Base = 0;
        if (map->Allocation) io->Free(io->Context, map->Allocation);
        map->Allocation = 0;
    }
    if (pair->Lease) io->Release(io->Context, pair->Lease);
    pair->Lease = 0;
}

long WkColdPrepare(const WK_COLD_IO *io, const WK_COLD_BUILD *build,
                   const char paths[2][WKW120_KMDF_PATH], const char *const *exports,
                   unsigned count, void **targets, WK_COLD_PAIR *pair)
{
    unsigned char *buffers[2] = { 0, 0 };
    unsigned i, j;
    long status;

    if (!io->Allocate || !io->Free || !io->Acquire || !io->Release ||
        !io->Lookup || !io->Read || !io->Trace || !io->CallDriver)
        return WKW120_KMDF_NOT_READY;
    if (!WkColdBudget(build)) return WK_COLD_RESOURCES;
    status = io->Acquire(io->Context, build, &pair->Lease);
    if (!status && !pair->Lease) status = WKW120_KMDF_NOT_READY;
    if (status) goto done;

    for (i = 0; i < 2; ++i) {
        unsigned char digest[32];
        const WK_COLD_METADATA *metadata = &build->Images[i];
        buffers[i] = io->Allocate(io->Context, metadata->Length);
        if (!buffers[i]) {
            status = WK_COLD_RESOURCES;
            goto done;
        }
        status = io->Read(io->Context, paths[i], buffers[i], metadata->Length);
        if (status) goto done;
        WkSha256(buffers[i], metadata->Length, digest);
        for (j = 0; j < sizeof(digest); ++j) {
            if (digest[j] != metadata->Hash[j]) {
                status = WK_COLD_HASH;
                goto done;
            }
        }
        io->Trace("WKW120: KMDF cold SHA-256 verified ", paths[i], 0);
    }

    status = mapCold(io, buffers[0], build->Images[0].Length, &build->Images[0], 0, pair);
    if (status) goto done;
    if (!WkPbColdExports(pair->Maps[0].Base, pair->Maps[0].Image.Size)) {
        status = WKW120_KMDF_BAD_IMAGE;
        goto done;
    }
    for (i = 0; i < count; ++i) {
        targets[i] = WkColdExport(&pair->Maps[0], exports[i]);
        if (!targets[i]) {
            io->Trace("WKW120: KMDF cold unresolved WDFLDR export ", exports[i], 0);
            status = WK_COLD_EXPORT;
            goto done;
        }
    }
    status = mapCold(io, buffers[1], build->Images[1].Length, &build->Images[1], 1, pair);

done:
    for (i = 0; i < 2; ++i)
        if (buffers[i]) io->Free(io->Context, buffers[i]);
    if (status) {
        for (i = 0; i < count; ++i) targets[i] = 0;
        WkColdRelease(io, pair);
    }
    return status;
}
