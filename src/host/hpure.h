/* Pieces of the host that touch nothing of the system, for the build host's
 * test (qa/hpure_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HPURE_H
#define WINWDM_HPURE_H

#include <stddef.h>
#include "../kernel/wkcc.h"
#include "../kernel/wdmpages.h"
#include "../kernel/wkalias.h"
#include "htree.h"

enum { WH_PREVIOUS_MODE_UP_BYTES = 13, WH_PREVIOUS_MODE_CODE_BYTES = 14 };

/* The x86 getters in record 0086 differ in how they read the PCR's current
 * thread. Both zero-extend its byte at disp32 and then return. */
static __inline unsigned WhPreviousModeOffset(const unsigned char *code, unsigned bytes)
{
    static const unsigned char up[] = { 0xa1, 0x24, 0xf1, 0xdf, 0xff, 0x0f, 0xb6, 0x80 };
    static const unsigned char mp[] = { 0x64, 0xa1, 0x24, 0x01, 0x00, 0x00, 0x0f, 0xb6, 0x80 };
    const unsigned char *prefix;
    unsigned i, length, offset;

    if (!code || bytes < WH_PREVIOUS_MODE_UP_BYTES) return 0;
    prefix = code[0] == 0x64 ? mp : up;
    length = prefix == mp ? sizeof(mp) : sizeof(up);
    if (bytes < length + 5 || code[length + 4] != 0xc3) return 0;
    for (i = 0; i < length; ++i)
        if (code[i] != prefix[i]) return 0;
    code += length;
    offset = (unsigned)code[0] | ((unsigned)code[1] << 8) |
             ((unsigned)code[2] << 16) | ((unsigned)code[3] << 24);
    return offset < 0x400 ? offset : 0;
}

static __inline int WhSetSecurityIrqlAllowed(unsigned irql, unsigned apcLevel)
{
    return irql <= apcLevel;
}

/* WDK 7.1 ntifs.h defines the Windows 7 x86 layout. The WDK 8.1 layout
 * adds two SIDs that KMDF 1.11's SDDL decoder reads past that prefix.
 * Legacy NT ends just before SeAuthenticatedUsersSid (record 0086). */
enum {
    WH_SE_EXPORTS_LEGACY_BYTES = 0x104,
    WH_SE_EXPORTS_WIN7_BYTES = 0x18c,
    WH_SE_EXPORTS_BYTES = 0x194
};

#define WH_SID_HEADER unsigned char Revision, Count, Authority[6]
static const struct {
    WH_SID_HEADER;
    unsigned int Rid;
} WhSeExportsSids[] = {
    { 1, 1, { 0, 0, 0, 0, 0, 5 }, 11 },    /* Authenticated Users */
    { 1, 1, { 0, 0, 0, 0, 0, 5 }, 12 },    /* Restricted */
    { 1, 1, { 0, 0, 0, 0, 0, 5 },  7 },    /* Anonymous Logon */
    { 1, 1, { 0, 0, 0, 0, 0, 5 }, 19 },    /* Local Service */
    { 1, 1, { 0, 0, 0, 0, 0, 5 }, 20 },    /* Network Service */
    { 1, 1, { 0, 0, 0, 0, 0, 5 }, 17 },    /* IUser */
    { 1, 1, { 0, 0, 0, 0, 0,16 }, 0x0000 }, /* Untrusted */
    { 1, 1, { 0, 0, 0, 0, 0,16 }, 0x1000 }, /* Low */
    { 1, 1, { 0, 0, 0, 0, 0,16 }, 0x2000 }, /* Medium */
    { 1, 1, { 0, 0, 0, 0, 0,16 }, 0x3000 }, /* High */
    { 1, 1, { 0, 0, 0, 0, 0,16 }, 0x4000 }, /* System */
    { 1, 1, { 0, 0, 0, 0, 0, 3 }, 4 }      /* Owner Rights */
};
static const struct { WH_SID_HEADER; unsigned int Rid[2]; }
    WhSeAllAppPackagesSid = { 1, 2, { 0, 0, 0, 0, 0, 15 }, { 2, 1 } };
static const struct { WH_SID_HEADER; unsigned int Rid[6]; }
    WhSeUserModeDriversSid = { 1, 6, { 0, 0, 0, 0, 0, 5 }, { 84, 0, 0, 0, 0, 0 } };
#undef WH_SID_HEADER
WK_STATIC_ASSERT(sizeof(unsigned int) == 4 && sizeof(WhSeExportsSids[0]) == 12 &&
    sizeof(WhSeAllAppPackagesSid) == 16 && sizeof(WhSeUserModeDriversSid) == 32);

static __inline void WhBuildSeExports(unsigned int *block, const void *source, unsigned bytes)
{
    static const unsigned offsets[] = {
        0x104, 0x108, 0x10c, 0x128, 0x12c,
        0x170, 0x174, 0x178, 0x17c, 0x180, 0x184, 0x188
    };
    const unsigned char *legacy = (const unsigned char *)source;
    unsigned char *out = (unsigned char *)block;
    unsigned i;

    if (bytes > WH_SE_EXPORTS_LEGACY_BYTES) bytes = WH_SE_EXPORTS_LEGACY_BYTES;
    for (i = 0; i < bytes; ++i) out[i] = legacy[i];
    for (; i < WH_SE_EXPORTS_BYTES; ++i) out[i] = 0;
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i)
        block[offsets[i] / 4] = (unsigned int)(size_t)&WhSeExportsSids[i];
    for (i = 0; i < 3; ++i) block[0x110 / 4 + i * 2] = 25 + i;
    for (i = 0; i < 8; ++i) block[0x130 / 4 + i * 2] = 28 + i;
    block[WH_SE_EXPORTS_WIN7_BYTES / 4] = (unsigned int)(size_t)&WhSeAllAppPackagesSid;
    block[0x190 / 4] = (unsigned int)(size_t)&WhSeUserModeDriversSid;
}

/* The number of an interface link, \DosDevices\WDMIF<number>, and nothing
 * else; FALSE (0) for any other text. */
static __inline int WhInterfaceNumber(const unsigned short *text, unsigned long chars, unsigned long *number)
{
    static const char prefix[] = "\\DOSDEVICES\\WDMIF";
    unsigned long i, n = 0, value = 0;
    if (!text) return 0;
    for (i = 0; prefix[i]; ++i) {
        unsigned short c;
        if (i >= chars) return 0;
        c = text[i];
        if (c >= 'a' && c <= 'z') c = (unsigned short)(c - 32);
        if (c != (unsigned char)prefix[i]) return 0;
    }
    for (; i < chars; ++i, ++n) {
        if (n == 9 || text[i] < '0' || text[i] > '9') return 0;
        value = value * 10 + (text[i] - '0');
    }
    if (!n) return 0;
    *number = value;
    return 1;
}

/* HalGetBusDataByOffset where the HAL has only the prefix call HalGetBusData:
 * how much of a prefix to ask for and what to hand back. The request is
 * clamped to a 256-byte space with no addition that can wrap. *want is the
 * prefix length to read (offset + clamped length); returns 0 when nothing can
 * be read (offset past the space or no length). After the read of got bytes,
 * WhPubPrefixTail gives the bytes to copy from offset (0 when the read did not
 * reach it). The same rule applies to an empty slot's two-byte Vendor ID:
 * the WDK's HalGetBusDataByOffset return value is the actual length read. */
static __inline int WhPubPrefixWant(unsigned long offset, unsigned long length, unsigned long space, unsigned long *want)
{
    if (offset >= space || !length) return 0;
    if (length > space - offset) length = space - offset;
    *want = offset + length;
    return 1;
}

static __inline unsigned long WhPubPrefixTail(unsigned long got, unsigned long offset, unsigned long want)
{
    if (got > want) got = want;
    return got > offset ? got - offset : 0;
}

/* A thread of the host's own, which must have ended before the host's image
 * can go. Its handle is kept until a reference to its object is, and a thread
 * whose object could not be referenced is waited for by the handle. */
typedef struct {
    void *Context;
    long (*Reference)(void *context, void *handle, void **object);   /* NTSTATUS */
    void (*Tell)(void *context);                                     /* asks it to end */
    void (*WaitObject)(void *context, void *object);                 /* waits, lets the reference go */
    void (*WaitHandle)(void *context, void *handle);
    void (*Close)(void *context, void *handle);
} WH_OWN_THREAD_OPS;
typedef struct { void *Handle, *Object; } WH_OWN_THREAD;

/* Takes the thread whose handle is given; the status of the reference. */
static __inline long WhOwnThreadTake(const WH_OWN_THREAD_OPS *ops, WH_OWN_THREAD *thread, void *handle)
{
    long status;
    thread->Object = 0;
    status = ops->Reference(ops->Context, handle, &thread->Object);
    if (status >= 0) {
        ops->Close(ops->Context, handle);
        thread->Handle = 0;
    } else {
        thread->Object = 0;
        thread->Handle = handle;
    }
    return status;
}

/* Tells it to end and returns when it has. */
static __inline void WhOwnThreadEnd(const WH_OWN_THREAD_OPS *ops, WH_OWN_THREAD *thread)
{
    if (!thread->Object && !thread->Handle) return;
    ops->Tell(ops->Context);
    if (thread->Object) ops->WaitObject(ops->Context, thread->Object);
    else {
        ops->WaitHandle(ops->Context, thread->Handle);
        ops->Close(ops->Context, thread->Handle);
    }
    thread->Object = thread->Handle = 0;
}
/* A dependency module that is also one of the host's own tables, usbd.sys:
 * a file of that name comes first and the table answers only where there is
 * none (design record 0024, questions 141 to 143). The answers of one import
 * descriptor's module: */
enum { WH_DEP_FILE = 1, WH_DEP_TABLE, WH_DEP_REFUSED };

/* Whether dll is such a module: usbd.sys, by any case. portcls.sys and ks.sys
 * are the host's own alone (question 141). */
static __inline int WhDepFileFirst(const char *dll)
{
    const char *want = "usbd.sys";
    for (; *dll && *want; ++dll, ++want) {
        char c = *dll >= 'A' && *dll <= 'Z' ? (char)(*dll + 32) : *dll;
        if (c != *want) return 0;
    }
    return !*dll && !*want;
}

/* The file opened first for an import of dll: its rdc-prefixed stand-in
 * from the shared alias table (kernel/wkalias.h; RDCCNG.SYS for cng.sys,
 * design record 0116), else dll itself. The import name is the fallback. */
static __inline const char *WhDependencyFile(const char *dll)
{
    const char *file = WkAliasFile(dll);
    return file ? file : dll;
}

/* Whether a read failed because there is no such file or folder, by the
 * status ZwCreateFile gave: STATUS_NO_SUCH_FILE, STATUS_OBJECT_NAME_NOT_FOUND,
 * STATUS_OBJECT_PATH_NOT_FOUND. Any other failure (a file there that cannot be
 * read or is not an image, its own names unlinked) is a file found and
 * refused. */
static __inline int WhDepAbsent(unsigned long status)
{
    return status == 0xC000000FUL || status == 0xC0000034UL || status == 0xC000003AUL;
}

/* A failed provider lookup cannot turn a disk refusal into absence.
 * When the disk is absent, a provider refusal is the only error observed.
 * No provider device (name not found, no such device) and a name the
 * provider is not asked for (object name invalid, WhBootName) are the
 * provider's absence, as WhBootProviderOpenFailure reads them. */
static __inline int WhDepProviderAbsent(unsigned long provider)
{
    return WhDepAbsent(provider) || provider == 0xC000000EUL || provider == 0xC0000033UL;
}

static __inline unsigned long WhDepReadFailure(unsigned long disk, unsigned long provider)
{
    return WhDepAbsent(disk) && !WhDepProviderAbsent(provider) ? provider : disk;
}

/* After a folder's attempt failed with status: whether the next folder is
 * tried. For usbd.sys only where the file was absent, so that a file found
 * and refused is not passed over (question 143); other libraries as before,
 * the next folder after any failure. */
static __inline int WhDepTryNext(int fileFirst, unsigned long status)
{
    return fileFirst ? WhDepAbsent(status) : 1;
}

/* NTSTATUS is signed: an initializer can veto a successful load. */
static __inline long WhDepInitStatus(long loadStatus, int initPresent, long initStatus)
{
    return loadStatus >= 0 && initPresent && initStatus < 0 ? initStatus : loadStatus;
}

/* The length of the importing image's folder in path (chars characters),
 * up to and with its last backslash, read over the whole path; 0 where it
 * has none. *fits is nonzero when that folder and a name of nameChars
 * characters fit in limit characters with a terminator to spare: where they
 * do not, the file beside the image is not looked for under a shortened
 * path, which would name another folder (design record 0024, section 3.1). */
static __inline unsigned long WhDepFolderEnd(const unsigned short *path, unsigned long chars, unsigned long nameChars,
    unsigned long limit, int *fits)
{
    unsigned long i, cut = 0;
    for (i = 0; i < chars; ++i) if (path[i] == '\\') cut = i + 1;
    *fits = cut + nameChars < limit;
    return cut;
}

/* What answers the module's names: the file when one was loaded; for usbd.sys
 * with no file in any folder, the host's table; else nothing, its names
 * unlinked and the importer refused. Never a mix of the two. */
static __inline int WhDepAnswer(int fileFirst, int loaded, unsigned long status)
{
    if (loaded) return WH_DEP_FILE;
    return fileFirst && WhDepAbsent(status) ? WH_DEP_TABLE : WH_DEP_REFUSED;
}

/* Which hosted image's MmProbeAndLockPages the host links to its own
 * WhStreamProbeAndLock (hstrlock.asm; design record 0033, section 3.10,
 * question 348): a library loaded as stream.sys, the name in any case, whose
 * export table names WinWdmStreamClass, the mark only this project's
 * STREAM.SYS exports. The name alone is not enough: another's stream.sys
 * keeps the kernel's routine, as every other image does, the mark's name
 * included. exportRva is the export directory's (0 where the image has
 * none); the image's own bytes are trusted as the loader trusts them. */
static __inline unsigned long WhExpU32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}
static __inline int WhExportsName(const unsigned char *base, unsigned long exportRva, const char *want)
{
    const unsigned char *names;
    unsigned long i, count;
    if (!exportRva) return 0;
    count = WhExpU32(base + exportRva + 24);           /* NumberOfNames */
    names = base + WhExpU32(base + exportRva + 32);    /* AddressOfNames */
    for (i = 0; i < count; ++i) {
        const unsigned char *a = base + WhExpU32(names + 4 * i);
        const char *b = want;
        while (*a && *a == (unsigned char)*b) ++a, ++b;
        if (!*a && !*b) return 1;
    }
    return 0;
}
static __inline int WhStreamLockImage(const char *name, const unsigned char *base, unsigned long exportRva)
{
    const char *want = "stream.sys";
    for (; *name && *want; ++name, ++want) {
        char c = *name >= 'A' && *name <= 'Z' ? (char)(*name + 32) : *name;
        if (c != *want) return 0;
    }
    if (*name || *want) return 0;
    return WhExportsName(base, exportRva, "WinWdmStreamClass");
}

/* Where a device's class name and class GUID (IoGetDeviceProperty's
 * DevicePropertyClassName and DevicePropertyClassGuid) come from (design
 * record 0003, section 3.4): the [Version] section of the INF that installed
 * the device's driver, which HOSTCTL install /inf records with the ID's
 * settings, as Windows 2000 takes them from the installed INF. Without one, a
 * PCI function of the host's of base class 04 (multimedia) keeps the MEDIA
 * class the host gave every PCI function before, for an audio driver whose
 * settings an earlier HOSTCTL recorded with no class; anything else has no
 * class, as a device no INF installed has none on Windows 2000. */
#define WH_CLASS_NONE 0
#define WH_CLASS_INF 1
#define WH_CLASS_MEDIA 2
static __inline int WhClassSource(int infNamesIt, int hostPci, unsigned baseClass)
{
    if (infNamesIt) return WH_CLASS_INF;
    return hostPci && baseClass == 0x04 ? WH_CLASS_MEDIA : WH_CLASS_NONE;
}

/* Text of the host's tree written as one word (design record 0034,
 * section 3.2): a character outside 21h to 7Eh as '?'. At most room
 * characters; returns how many it wrote. The PDO name and the fields below
 * are written so, so that a reader can tell the fields from the name. */
static __inline unsigned long WhTreeWord(char *out, unsigned long room, const unsigned short *text)
{
    unsigned long used = 0;
    if (!text) return 0;
    for (; *text && used < room; ++text) out[used++] = (char)(*text > 0x20 && *text < 0x7f ? *text : '?');
    return used;
}

/* The fields at the end of a node's line of the host's tree (WhTreeText;
 * design record 0034, section 3.2): " class:<name>", " guid:<GUID>" and
 * " caps:<word>", the word in eight upper-case hexadecimal digits, each only
 * where the node has it (a name or GUID that is NULL or empty, haveCaps 0:
 * none). The name and GUID are written by WhTreeWord's rule, so that each
 * field stays one word. Writes at most room characters, as the rest of the
 * line is written, and returns how many it wrote. */
static __inline unsigned long WhTreeFields(char *out, unsigned long room, const unsigned short *name,
                                           const unsigned short *guid, int haveCaps, unsigned long word)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned long used = 0;
    int f;
    for (f = 0; f < 3; ++f) {
        const char *key = f == 0 ? " class:" : f == 1 ? " guid:" : " caps:";
        const unsigned short *text = f == 0 ? name : f == 1 ? guid : 0;
        int i;
        if (f < 2 ? !text || !text[0] : !haveCaps) continue;
        for (; *key && used < room; ++key) out[used++] = *key;
        if (f < 2) {
            used += WhTreeWord(out + used, room - used, text);
        } else {
            for (i = 28; i >= 0 && used < room; i -= 4) out[used++] = hex[(word >> i) & 15];
        }
    }
    return used;
}

/* Whether a mapped image imports ntoskrnl.exe!_except_handler3 by name, in
 * any of its descriptors of that module, the module's name in any case:
 * such an image is given the host's whole set of the compiler's handlers in
 * every descriptor (hload.c; design record 0007, section 4a). importRva is
 * the import directory's; the image's own bytes are trusted as the loader
 * trusts them. */
static __inline unsigned long WhPeU32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}
static __inline int WhPeNameIs(const unsigned char *name, const char *want, int anyCase)
{
    for (;; ++name, ++want) {
        unsigned char a = *name, b = (unsigned char)*want;
        if (anyCase && a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
        if (a != b) return 0;
        if (!a) return 1;
    }
}

/* KMDF's AuxKlib needs NT major 5 to initialize (record 0086, amendment 2).
 * The scoped version packs major in the high byte and minor in the low byte. */
#define WH_WDFLDR_VERSION 0x0500
static __inline unsigned WhVersionScope(const char *name)
{
    return WhPeNameIs((const unsigned char *)name, "wdfldr.sys", 1) ? WH_WDFLDR_VERSION : 0;
}

static __inline int WhUseNativeZwDriverServices(unsigned ntVersion, int level600, int wdfLoader)
{
    return ntVersion < 0x0500 && !level600 && !wdfLoader;
}

/* MmAllocateContiguousMemorySpecifyCache's limits that NT 3.1 to 4.0's
 * MmAllocateContiguousMemory does not take: a block of the given physical
 * address and length is kept only at or above the lowest acceptable address
 * and, for a boundary given, within one window of it. The boundary is a
 * power of two (any other is refused, as a mask of it would mean nothing);
 * one at 4 GB or above cannot be crossed below 4 GB. Nonzero to keep. */
static __inline int WhContiguousFits(WK_U64 physical, unsigned long bytes, WK_U64 lowest, WK_U64 boundary)
{
    WK_U64 last;
    if (!bytes || physical < lowest) return 0;
    last = physical + bytes - 1;
    if (last < physical) return 0;
    if (!boundary) return 1;
    if (boundary & (boundary - 1)) return 0;
    if (boundary >= WK_U64C(0x100000000)) return 1;
    return (physical & ~(boundary - 1)) == (last & ~(boundary - 1));
}

#define WH_CONTIGUOUS_TRIES 16
#define WH_CONTIGUOUS_BUDGET (16UL * 1024 * 1024)
#define WH_CONTIGUOUS_SLOTS 64
#define WH_RETAG_BATCH_PAGES 64

static __inline unsigned WhContiguousRetagPages(unsigned remaining)
{
    return remaining < WH_RETAG_BATCH_PAGES ? remaining : WH_RETAG_BATCH_PAGES;
}

static __inline unsigned WhContiguousTries(unsigned long bytes)
{
    unsigned long limit;
    if (!bytes) return 0;
    /* Allow one native request at any size; bound the total when retrying. */
    if (bytes > WH_CONTIGUOUS_BUDGET) return 1;
    limit = WH_CONTIGUOUS_BUDGET / ((bytes + 4095) & ~4095UL);
    return limit < WH_CONTIGUOUS_TRIES ? (unsigned)limit : WH_CONTIGUOUS_TRIES;
}

typedef struct {
    void *Context;
    void *(*Allocate)(void *context, unsigned long bytes, WK_U64 highest);
    WK_U64 (*Physical)(void *context, void *block);
    void (*Free)(void *context, void *block);
} WH_CONTIGUOUS_OPS;

static __inline void *WhContiguousSearch(const WH_CONTIGUOUS_OPS *ops, unsigned long bytes,
    WK_U64 lowest, WK_U64 highest, WK_U64 boundary, WK_U64 *physical, unsigned *remaining)
{
    void *held[WH_CONTIGUOUS_TRIES], *block = 0;
    unsigned count = 0;
    if (highest > 0xffffffffUL) highest = 0xffffffffUL;
    if (!bytes || lowest > highest || bytes - 1 > highest - lowest ||
        (boundary && ((boundary & (boundary - 1)) || bytes > boundary))) return 0;

    /* Charge every native allocation to the caller's budget, including the
     * candidate it may keep after a failed retag. */
    while (*remaining) {
        WK_U64 start;
        --*remaining;
        block = ops->Allocate(ops->Context, bytes, highest);
        if (!block) break;
        start = ops->Physical(ops->Context, block);
        if (start <= highest && bytes - 1 <= highest - start &&
            WhContiguousFits(start, bytes, lowest, boundary)) {
            *physical = start;
            break;
        }
        /* Keep misses allocated so the next attempt cannot get them again. */
        held[count++] = block;
        block = 0;
    }
    while (count) ops->Free(ops->Context, held[--count]);
    return block;
}

typedef struct {
    void *Base;
    unsigned long Bytes;
    unsigned Cache;
    WK_U64 Physical;
} WH_CONTIGUOUS;

static __inline WH_CONTIGUOUS *WhContiguousLookup(WH_CONTIGUOUS *table, void *base)
{
    unsigned i;
    if (base) for (i = 0; i < WH_CONTIGUOUS_SLOTS; ++i) {
        if (table[i].Base == base) return &table[i];
    }
    return 0;
}

static __inline WH_CONTIGUOUS *WhContiguousInsert(WH_CONTIGUOUS *table, void *base,
    unsigned long bytes, unsigned cache, WK_U64 physical)
{
    WH_CONTIGUOUS *slot;
    unsigned i;
    if (!base || WhContiguousLookup(table, base)) return 0;
    for (i = 0; i < WH_CONTIGUOUS_SLOTS; ++i) {
        slot = &table[i];
        if (!slot->Base) {
            slot->Base = base;
            slot->Bytes = bytes;
            slot->Cache = cache;
            slot->Physical = physical;
            return slot;
        }
    }
    return 0;
}

static __inline WH_CONTIGUOUS *WhContiguousMatch(WH_CONTIGUOUS *table, void *base,
    unsigned long bytes, unsigned cache)
{
    WH_CONTIGUOUS *slot = WhContiguousLookup(table, base);
    return slot && slot->Cache == cache && bytes && slot->Bytes &&
        ((slot->Bytes - 1) >> 12) == ((bytes - 1) >> 12) ? slot : 0;
}

static __inline void WhContiguousRemove(WH_CONTIGUOUS *slot)
{
    slot->Base = 0;
}

/* MEMORY_CACHING_TYPE, Windows 2000 DDK NTDDK.H. */
enum {
    WH_NONCACHED, WH_CACHED, WH_WRITE_COMBINED, WH_HARDWARE_COHERENT,
    WH_NONCACHED_UNORDERED, WH_USWC
};
enum {
    WH_CACHE_REFUSE, WH_CACHE_NATIVE, WH_CACHE_RETAG
};

static __inline int WhContiguousCache(unsigned cache, int uniprocessor, int pae)
{
    switch (cache) {
    case WH_CACHED:
    case WH_HARDWARE_COHERENT:
        return WH_CACHE_NATIVE;
    case WH_NONCACHED:
    case WH_NONCACHED_UNORDERED:
        return uniprocessor && !pae ? WH_CACHE_RETAG : WH_CACHE_REFUSE;
    case WH_WRITE_COMBINED:
    case WH_USWC:
    default:
        return WH_CACHE_REFUSE;
    }
}

#define WH_X86_PRESENT 0x01UL
#define WH_X86_WRITE 0x02UL
#define WH_X86_CACHE 0x18UL             /* PCD and PWT */
#define WH_X86_PS 0x80UL                /* PAT on a 4 KB leaf instead */
#define WH_X86_FRAME 0xfffff000UL

/* XP's x86 mapping selectors with the default PAT. PCD alone selects UC-,
 * which permits an MTRR WC range to supply write combining. */
static __inline int WhMdlCacheBits(unsigned long cache, unsigned long *bits)
{
    switch (cache) {
    case WH_CACHED:
    case WH_HARDWARE_COHERENT:
        *bits = 0;
        return 1;
    case WH_NONCACHED:
    case WH_NONCACHED_UNORDERED:
        *bits = WH_X86_CACHE;
        return 1;
    case WH_WRITE_COMBINED:
    case WH_USWC:
        *bits = 0x10UL;
        return 1;
    }
    return 0;
}

static __inline unsigned long WhMdlSpanPages(unsigned long start, unsigned long offset,
    unsigned long bytes)
{
    return (bytes >> 12) + (((start + offset) & 0xfffUL) + (bytes & 0xfffUL) + 0xfffUL) / 0x1000UL;
}

static __inline int WhMdlPteMatches(unsigned long pde, unsigned long pte, unsigned long pfn)
{
    return (pde & (WH_X86_PRESENT | WH_X86_PS)) == WH_X86_PRESENT &&
        (pte & WH_X86_PRESENT) && ((pte & WH_X86_FRAME) >> 12) == pfn;
}

static __inline unsigned long WhMdlPteValue(unsigned long old, unsigned long pfn,
    unsigned long bits)
{
    return (pfn << 12) | (old & 0xfffUL & ~WH_X86_CACHE) | bits;
}

static __inline unsigned long WhContiguousCacheBits(unsigned long pte, unsigned long cacheBits)
{
    return (pte & ~WH_X86_CACHE) | (cacheBits & WH_X86_CACHE);
}

/* Intel SDM vol. 3A, 32-bit paging and PAT selection. PS is tested in the
 * directory entry, since the same bit in a leaf is the PAT selector. */
static __inline int WhContiguousPte(unsigned long pde, unsigned long pte,
    unsigned long cacheBits, unsigned long *updated, unsigned long *oldBits)
{
    if ((pde & (WH_X86_PRESENT | WH_X86_PS)) != WH_X86_PRESENT ||
        !(pte & WH_X86_PRESENT)) return 0;
    *oldBits = pte & WH_X86_CACHE;
    *updated = WhContiguousCacheBits(pte, cacheBits);
    return 1;
}

/* A large mapping can alias our frames even when the allocation itself
 * uses 4 KB pages. Treat PSE-36's low address as a possible alias too. */
static __inline int WhContiguousLargeAlias(unsigned long pde, unsigned long first, unsigned long last)
{
    unsigned long frame = pde & 0xffc00000UL;
    return frame <= last && (frame | 0x003fffffUL) >= first;
}

/* MmAllocatePagesForMdl on NT 3.1 to 4.0, which have none (design record
 * 0040, section 4.4, question 441): pages one at a time by
 * MmAllocateContiguousMemory with each range's highest address (ops'
 * Allocate), each tested against the range's lowest by its physical
 * address (ops' Physical), the refused ones held until the allocation ends,
 * chained through their own first bytes, so that the allocator does not
 * hand them back again (inference), then given back (ops' Free); each page
 * taken zeroed here over its mapping (the NT 4.0 NTDDK.H does not say the
 * allocator zeroes). The ranges by kernel/wdmpages.h. Up to want pages:
 * their frames and addresses in frames and pages; the number taken. */
typedef struct {
    void *Context;
    void *(*Allocate)(void *context, WK_U64 highest);
    WK_U64 (*Physical)(void *context, void *page);
    void (*Free)(void *context, void *page);
} WH_PAGES_OPS;

static __inline void WhZeroPage(void *page)
{
    volatile unsigned long *p = (volatile unsigned long *)page;
    unsigned i;
    for (i = 0; i < 4096 / sizeof(*p); ++i) p[i] = 0;
}

static __inline unsigned long WhPagesTake(const WH_PAGES_OPS *ops, WK_PAGE_RANGES *ranges, unsigned long want,
    unsigned long *frames, void **pages)
{
    void *held = 0;
    unsigned long taken = 0;
    while (taken < want && WkPageRangesNext(ranges)) {
        WK_U64 highest = ((WK_U64)ranges->Last + 1) * 4096 - 1;
        while (taken < want) {
            void *page = ops->Allocate(ops->Context, highest);
            WK_U64 frame;
            if (!page) break;
            frame = ops->Physical(ops->Context, page) >> 12;
            if (frame < ranges->First || frame > ranges->Last) {
                *(void **)page = held;
                held = page;
                continue;
            }
            WhZeroPage(page);
            frames[taken] = (unsigned long)frame;
            pages[taken] = page;
            ++taken;
        }
    }
    while (held) {
        void *next = *(void **)held;
        ops->Free(ops->Context, held);
        held = next;
    }
    return taken;
}

/* Windows XP's limit, APC_LEVEL (1): the host's allocator is not documented
 * for a higher one, so a call above it is refused. */
static __inline int WhPagesIrqlServed(unsigned irql) { return irql <= 1; }

/* The table the free walks: each MDL the allocation made, with the address
 * of each of its pages, by the order of its frames. */
typedef struct WH_PAGES_RECORD {
    struct WH_PAGES_RECORD *Next;
    void *Mdl;
    unsigned long Count;
    void *Pages[1];
} WH_PAGES_RECORD;

static __inline void WhPagesRecordPut(WH_PAGES_RECORD **list, WH_PAGES_RECORD *record)
{
    record->Next = *list;
    *list = record;
}

static __inline WH_PAGES_RECORD *WhPagesRecordFind(WH_PAGES_RECORD *list, const void *mdl)
{
    for (; list; list = list->Next) if (list->Mdl == mdl) return list;
    return 0;
}

static __inline WH_PAGES_RECORD *WhPagesRecordTake(WH_PAGES_RECORD **list, const void *mdl)
{
    for (; *list; list = &(*list)->Next)
        if ((*list)->Mdl == mdl) {
            WH_PAGES_RECORD *found = *list;
            *list = found->Next;
            return found;
        }
    return 0;
}

/* MmAdvanceMdl's span (design record 0040, sections 3.6 and 4.4): the
 * fields of an MDL it moves on, and the frames moved with them. 0, nothing
 * moved, for an advance past the end. */
typedef struct {
    unsigned char *StartVa;
    unsigned long ByteOffset, ByteCount;
    unsigned char *MappedVa;
} WH_SPAN;

static __inline int WhSpanAdvance(WH_SPAN *s, unsigned long *frames, unsigned long bytes, int movesMapped)
{
    unsigned long offset, passed, count, pages, i;
    if (bytes > s->ByteCount) return 0;
    offset = s->ByteOffset + bytes;
    passed = offset >> 12;
    count = s->ByteCount - bytes;
    pages = count ? ((offset & 4095) + count + 4095) >> 12 : 0;
    for (i = 0; i < pages; ++i) frames[i] = frames[i + passed];
    s->StartVa += passed * 4096;
    s->ByteOffset = offset & 4095;
    s->ByteCount = count;
    if (movesMapped) s->MappedVa += bytes;
    return 1;
}

/* NT 3.1 to 4.0 document no way to unlock some of an MDL's pages, so the
 * host keeps the pages an advance passed locked and records the MDL as it
 * was (question 433, partial): its span, its frames, and the mapping it had
 * then (MappedVa, NULL for none), with the span it has now, by which a
 * record is known for its MDL, so that an MDL freed by another than the
 * host and a new one at the same address are not taken for each other.
 * Put back, the system's MmUnlockPages unlocks every page once, and its
 * MmUnmapLockedPages unmaps the mapping whole. */
typedef struct WH_ADVANCED {
    struct WH_ADVANCED *Next;
    void *Mdl;
    WH_SPAN Original, Now, Mapping;
    unsigned long Pages;
    unsigned long Frames[1];
} WH_ADVANCED;

static __inline int WhSpanSame(const WH_SPAN *a, const WH_SPAN *b)
{
    return a->StartVa == b->StartVa && a->ByteOffset == b->ByteOffset && a->ByteCount == b->ByteCount;
}

static __inline WH_ADVANCED *WhAdvancedFind(WH_ADVANCED *list, const void *mdl, const WH_SPAN *now)
{
    for (; list; list = list->Next) if (list->Mdl == mdl && WhSpanSame(&list->Now, now)) return list;
    return 0;
}

static __inline void WhAdvancedUnlink(WH_ADVANCED **list, const WH_ADVANCED *record)
{
    for (; *list; list = &(*list)->Next)
        if (*list == record) {
            *list = record->Next;
            return;
        }
}

/* The bytes advanced since the record was made. */
static __inline unsigned long WhAdvancedBytes(const WH_ADVANCED *a)
{
    return (unsigned long)((a->Now.StartVa + a->Now.ByteOffset) - (a->Original.StartVa + a->Original.ByteOffset));
}

/* The MDL put back as the record has it: its span and every frame. */
static __inline void WhAdvancedRestore(const WH_ADVANCED *a, WH_SPAN *s, unsigned long *frames)
{
    unsigned long i;
    *s = a->Original;
    for (i = 0; i < a->Pages; ++i) frames[i] = a->Frames[i];
}

/* The two spans of unmapping a mapped MDL that was advanced: the complete
 * mapping to give the native unmap, then the advanced, unmapped span to put
 * back. Each writes the MDL's frames for its own span, so the unmap span is
 * applied and the native unmap called before the after span is made.
 * WhAdvancedUnmapSpan returns 0 when the mapping was made after the advance
 * (the current span is then the whole mapping). */
static __inline int WhAdvancedUnmapSpan(const WH_ADVANCED *a, WH_SPAN *unmap, unsigned long *frames)
{
    if (!a->Mapping.MappedVa) return 0;
    WhAdvancedRestore(a, unmap, frames);
    WhSpanAdvance(unmap, frames, a->Original.ByteCount - a->Mapping.ByteCount, 0);
    unmap->MappedVa = a->Mapping.MappedVa;
    return 1;
}

static __inline void WhAdvancedAfterSpan(const WH_ADVANCED *a, WH_SPAN *after, unsigned long *frames)
{
    WhAdvancedRestore(a, after, frames);
    WhSpanAdvance(after, frames, WhAdvancedBytes(a), 0);
    after->MappedVa = NULL;
}

static __inline int WhSehImageImports(const unsigned char *base, unsigned long importRva)
{
    const unsigned char *d;
    if (!importRva) return 0;
    for (d = base + importRva; WhPeU32(d + 12); d += 20) {
        const unsigned char *lookup;
        unsigned long first = WhPeU32(d) ? WhPeU32(d) : WhPeU32(d + 16);
        if (!WhPeNameIs(base + WhPeU32(d + 12), "ntoskrnl.exe", 1)) continue;
        for (lookup = base + first; WhPeU32(lookup); lookup += 4) {
            unsigned long entry = WhPeU32(lookup);
            if (!(entry & 0x80000000UL) && WhPeNameIs(base + entry + 2, "_except_handler3", 0)) return 1;
        }
    }
    return 0;
}
/* Microsoft KB 199311: pre-SP4 NT returns the first page's base,
 * while later kernels already include the MDL's byte offset. */
static __inline void *WhMappedBufferAddress(void *base, unsigned long offset)
{
    return (void *)(((unsigned long)base & ~(unsigned long)0xfff) + offset);
}

typedef struct WH_MAPPING WH_MAPPING;
struct WH_MAPPING {
    void *Base, *Mapped, *Mdl;
    unsigned long Pages, Tag, Used;
    WH_MAPPING *Next;
};

static __inline WH_MAPPING *WhMappingFind(WH_MAPPING *list, const void *address, int mapped)
{
    for (; list; list = list->Next)
        if (list->Base == address || (mapped && list->Mapped && list->Mapped == address)) return list;
    return 0;
}

/* The base name a boot provider is asked for, from a file's path (design
 * record 0035, section 2): the part after the last backslash, slash or
 * colon, in ASCII, lower case, at most capacity - 1 characters with the
 * terminator. 0 where the path has no name, the name is too long, or a
 * character is not one an 8.3 name may hold (a letter, a digit, one dot,
 * or one of the marks below): the provider is then not asked. */
static __inline int WhBootName(const unsigned short *path, unsigned long chars, char *out, unsigned long capacity)
{
    unsigned long i, start = 0, n, dots = 0, stem = 0, ext = 0;
    if (!path || !out || capacity < 2) return 0;
    for (i = 0; i < chars && path[i]; ++i) if (path[i] == '\\' || path[i] == '/' || path[i] == ':') start = i + 1;
    n = i - start;
    if (!n || n > 12 || n + 1 > capacity) return 0;
    for (i = 0; i < n; ++i) {
        unsigned short c = path[start + i];
        if (c >= 'A' && c <= 'Z') c = (unsigned short)(c + 32);
        if (c == '.') {
            if (++dots > 1 || !stem) return 0;
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '$' || c == '~') {
            if (dots) ++ext; else ++stem;
        } else return 0;
        out[i] = (char)c;
    }
    if (stem > 8 || ext > 3 || (dots && !ext)) return 0;
    out[n] = 0;
    return 1;
}

enum { WH_BOOT_PROVIDER_ABSENT, WH_BOOT_PROVIDER_NEEDED, WH_BOOT_PROVIDER_ERROR };

/* The failed device open is distinct from a provider that opened but did
 * not have the requested image. A missing file or path may mean the system
 * volume is not ready, so give boot-start guidance only for that pair. */
static __inline int WhBootProviderOpenFailure(unsigned long fileStatus, unsigned long providerStatus)
{
    /* STATUS_OBJECT_NAME_NOT_FOUND or STATUS_NO_SUCH_DEVICE */
    if (providerStatus != 0xC0000034UL && providerStatus != 0xC000000EUL)
        return WH_BOOT_PROVIDER_ERROR;
    /* STATUS_OBJECT_NAME_NOT_FOUND or STATUS_OBJECT_PATH_NOT_FOUND */
    if (fileStatus == 0xC0000034UL || fileStatus == 0xC000003AUL)
        return WH_BOOT_PROVIDER_NEEDED;
    return WH_BOOT_PROVIDER_ABSENT;
}

/* Whether the host's wait for its tree has ended (design record 0035,
 * section 4): quietMs or waitMs 0 is no wait; else it ends once quietMs have passed
 * since the last change (a node made, or enumeration pending, as last
 * seen) or waitMs since the wait began. Times are in milliseconds from the
 * caller's clock, which may wrap: only differences are taken. */
static __inline int WhBootWaitDone(unsigned long quietMs, unsigned long waitMs, unsigned long began,
    unsigned long lastChange, unsigned long now, int pending)
{
    if (!waitMs || !quietMs) return 1;
    if ((unsigned long)(now - began) >= waitMs) return 1;
    if (pending) return 0;
    return (unsigned long)(now - lastChange) >= quietMs;
}

/* Leave time for the boot provider to finish its own 30 s start wait. */
#define WH_BOOT_DISK_MAX_MS 25000UL
static __inline unsigned long WhBootDiskBudget(unsigned long preset)
{
    return preset > WH_BOOT_DISK_MAX_MS ? WH_BOOT_DISK_MAX_MS : preset;
}

enum { WH_BOOT_DISK_WAIT, WH_BOOT_DISK_STARTED, WH_BOOT_DISK_TIMEOUT };

static __inline int WhBootDiskResult(unsigned long total, unsigned long now, int storageStarted)
{
    if (storageStarted) return WH_BOOT_DISK_STARTED;
    return now >= total ? WH_BOOT_DISK_TIMEOUT : WH_BOOT_DISK_WAIT;
}

/* Hosted USB functions use the USB\VID_ device ID prefix. The SCSI
 * port can already exist while the storage function is probing units. */
static __inline int WhBootStorageStarted(const unsigned short *id, int numberedPort, int started)
{
    const unsigned short *suffix;
    if (!started || !numberedPort) return 0;
    suffix = WhIdSuffix(id, "usb\\vid_");
    return suffix && *suffix;
}

/* The suffix after \Device\ScsiPort must be a nonempty decimal number. */
static __inline int WhBootPortNumbered(const unsigned short *suffix)
{
    if (!suffix || !*suffix) return 0;
    for (; *suffix; ++suffix)
        if (*suffix < '0' || *suffix > '9') return 0;
    return 1;
}

/* The base of the image that holds the address routine (hload.c, the
 * kernel's and the HAL's image from a routine the host imports from each):
 * the first page at or below it, walking down at most 4 MB and never below
 * 0x80000000, that starts with an MZ header whose PE header's image covers
 * routine; 0 where there is none. read copies bytes at an address and says
 * whether it could. */
typedef int (*WH_READ_AT)(void *context, unsigned long address, void *out, unsigned long bytes);
static __inline unsigned long WhScanImage(unsigned long routine, WH_READ_AT read, void *context, unsigned long *imageSize)
{
    unsigned long page = routine & ~0xfffUL, stop = page > 0x00400000UL ? page - 0x00400000UL : 0;
    for (; page > stop && page >= 0x80000000UL; page -= 0x1000UL) {
        unsigned short magic;
        int lfanew;   /* the header's fields are 32 bits wide */
        unsigned int signature, size;
        if (!read(context, page, &magic, sizeof(magic)) || magic != 0x5a4d) continue;
        if (!read(context, page + 0x3c, &lfanew, sizeof(lfanew)) || lfanew <= 0 || lfanew > 0x0f00) continue;
        if (!read(context, page + (unsigned long)lfanew, &signature, sizeof(signature)) || signature != 0x00004550UL) continue;
        /* SizeOfImage: the optional header's, after the signature and the
         * 20-byte file header, at 56 into it (winnt.h, IMAGE_OPTIONAL_HEADER32). */
        if (!read(context, page + (unsigned long)lfanew + 4 + 20 + 56, &size, sizeof(size))) continue;
        if (routine - page >= size) continue;
        *imageSize = size;
        return page;
    }
    return 0;
}

/* Whether bytes of a module that MmIsAddressValid calls not valid may be
 * read all the same (hload.c, residentOnTouch): only a system module's, not
 * a hosted image's, only at PASSIVE_LEVEL, where a read brings a pageable
 * page in, and only bytes inside the image that lie wholly in one section
 * that is not discardable. The section's index, else -1. */
typedef struct { unsigned long Address, Size, Characteristics; } WH_SECTION_SPAN;
static __inline int WhTouchSection(int hosted, int passive, unsigned long rva, unsigned long bytes,
    unsigned long imageSize, const WH_SECTION_SPAN *sections, unsigned long count)
{
    unsigned long i;
    if (hosted || !passive || !bytes || rva + bytes < rva || rva + bytes > imageSize) return -1;
    for (i = 0; i < count; ++i) {
        const WH_SECTION_SPAN *s = &sections[i];
        if (rva < s->Address || rva + bytes > s->Address + s->Size || s->Address + s->Size < s->Address) continue;
        return (s->Characteristics & 0x02000000UL) ? -1 : (int)i;   /* IMAGE_SCN_MEM_DISCARDABLE */
    }
    return -1;
}

/* NT 3.1 and 3.5 mark their kernels 1.0. KeTickCount distinguishes
 * them when there is no build number. Later kernels report their version. */
static __inline unsigned WhNtVersionClassify(unsigned headerVersion, int haveBuild,
    unsigned build, int haveTickCount)
{
    if (headerVersion >= 0x0500) return headerVersion;
    build = haveBuild ? build & 0x3fff : 0;
    if (build >= 1381) return 0x0400;
    if (build >= 1057) return 0x0351;
    return build || haveTickCount ? 0x0350 : 0x0310;
}

/* How the host finds the kernel and the HAL (hload.c, WhFindSystemModules):
 * the loader's list through the host's own record, DriverSection, where
 * there is one that reads; then, for whichever of the two the list did not
 * give, the image found by WhScanImage from a routine imported from it. At
 * a boot start the system fills DriverSection and DriverStart only once
 * DriverEntry has returned (DriverStart read as 0 on NT 3.51 and 4.0, design
 * record 0035, section 5), so neither is needed. What was done, as bits. */
#define WH_MODS_LIST 1u          /* the loader's list was walked */
#define WH_MODS_NO_RECORD 2u     /* no record of its own that reads */
#define WH_MODS_SCAN_KERNEL 4u
#define WH_MODS_SCAN_HAL 8u
#define WH_MODS_INCOMPLETE 16u   /* the kernel or the HAL not found */
typedef struct {
    void *Context;
    int (*Readable)(void *context, void *record);
    void (*Walk)(void *context, void *record);
    int (*Found)(void *context, int hal);
    void (*Scan)(void *context, int hal);
} WH_SYSTEM_MODULES_OPS;
static __inline unsigned WhSystemModules(const WH_SYSTEM_MODULES_OPS *ops, void *section)
{
    unsigned how = 0;
    if (section && ops->Readable(ops->Context, section)) {
        ops->Walk(ops->Context, section);
        how |= WH_MODS_LIST;
    } else how |= WH_MODS_NO_RECORD;
    if (!ops->Found(ops->Context, 0)) { ops->Scan(ops->Context, 0); how |= WH_MODS_SCAN_KERNEL; }
    if (!ops->Found(ops->Context, 1)) { ops->Scan(ops->Context, 1); how |= WH_MODS_SCAN_HAL; }
    if (!ops->Found(ops->Context, 0) || !ops->Found(ops->Context, 1)) how |= WH_MODS_INCOMPLETE;
    return how;
}

/* In a KMDF service ImagePath only a leading %SystemRoot% is supported.
 * Reject other complete %VAR% pairs, treating lone or adjacent percent
 * signs as literal. After the prefix only a relative suffix is valid. */
static __inline const unsigned short *WhKmdfLiteralPath(const unsigned short *path)
{
    static const char prefix[] = "%systemroot%\\";
    const unsigned short *p, *percent = NULL;
    unsigned i;

    for (i = 0; prefix[i]; ++i) {
        unsigned short c = path[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != (unsigned char)prefix[i]) break;
    }
    if (!prefix[i]) {
        path += i;
        if (!path[0] || path[0] == '\\' || path[1] == ':') return NULL;
    }
    for (p = path; *p; ++p) {
        if (*p != '%') continue;
        if (percent && percent + 1 != p) return NULL;
        percent = p;
    }
    return path;
}

/* Whether the replay of an INF value leaves the target's alone (design record
 * 0188, section 3.3), from the statuses of asking for its marker and for the
 * target's value. Only a name known to be missing (0xC0000034,
 * STATUS_OBJECT_NAME_NOT_FOUND) counts as missing, so that a reading that
 * failed never overwrites a setting. */
static __inline int WhAddRegMissing(int status)
{
    return (unsigned)status == 0xC0000034U;
}

static __inline int WhAddRegKeep(int marker, int target)
{
    return !WhAddRegMissing(marker) && !WhAddRegMissing(target);
}

/* HOSTCTL of the releases up to 1.8 stored only the first two items of binary
 * data (REG_BINARY, 3) and of a list of strings (REG_MULTI_SZ, 7). The length
 * of such a copy of a template's value, 0 when it would have been whole
 * (design record 0216). */
static __inline unsigned long WhAddRegCutBytes(unsigned long type, const void *whole, unsigned long bytes)
{
    const unsigned short *text = (const unsigned short *)whole;
    unsigned long chars = bytes / 2, i = 0, start, n;
    if (type == 3) return bytes > 2 ? 2 : 0;
    if (type != 7) return 0;
    for (n = 0; n < 2; ++n) {
        for (start = i; i < chars && text[i]; ++i) ;
        if (i == start || i >= chars) return 0;
        ++i;
    }
    return i < chars && text[i] ? 2 * (i + 1) : 0;      /* a third string */
}

/* Whether OLD, of WhAddRegCutBytes' length CUT, is that copy. */
static __inline int WhAddRegCutCopy(unsigned long type, const void *whole, const void *old, unsigned long cut)
{
    const unsigned char *a = (const unsigned char *)whole, *b = (const unsigned char *)old;
    unsigned long i, same = type == 7 ? cut - 2 : cut;
    for (i = 0; i < same; ++i) if (a[i] != b[i]) return 0;
    for (; i < cut; ++i) if (b[i]) return 0;
    return 1;
}

/* Whether an image file is read on a new thread: when less kernel stack is
 * left here than the margin the read needs (hload.c, readImageFile). */
static __inline int WhReadOnNewThread(unsigned long left, unsigned long margin)
{
    return left < margin;
}

#endif
