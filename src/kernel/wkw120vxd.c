/* The core of WKW120.VXD (design records 0039, sections 3.5 and 3.6, 0041,
 * sections 6 and 7, and 0042, sections 4.1 to 4.6 and 4.9): the table list
 * run over a WKW120_LOADER. Written over the loader alone, so that the host
 * test in src/qa stands a fake loader in its place; the VxD's platform
 * adapter (wkw120vxd_plat.c) supplies the real services.
 *
 * One pass, in order (0039, section 3.5):
 *  - the option is read once by ReadOption (0042, section 4.1);
 *  - every library is loaded once by Load with its KEEP_INIT flag, its
 *    initializer's, SetOptions' and each listed name's address taken by
 *    Resolve;
 *  - every listed name is detected before any table is registered: Detect
 *    loads the name's detector image (0041, section 6) and answers 0 when
 *    its image was refused with PELDR_ERR_IMAGE_UNDEFINEDIMPORT (absent),
 *    1 when it bound (present); a name with Detect 0 is never detected, and
 *    an option name only with the option (0042, section 4.3);
 *  - the opted-in set is complete when every listed name of the default and
 *    option sets detected absent is kept, none held absent (0042, section
 *    4.6);
 *  - each loaded library's SetOptions is called with the option and its
 *    initializer called; a failure frees the library and skips its entries,
 *    nothing registered;
 *  - each entry of an initialized library registers one table of the kept
 *    names, in ascending order, ordinals 0 to n-1 from base 1, only the
 *    names detected absent, never a name of question 502 while its held
 *    flag is set, an option name only with the option, a name with Requires
 *    only where the name it names is detected absent (0041, section 7), and
 *    the level name only with the option and a complete set, its own entry
 *    after every other table of the library (0042, section 4.2);
 *  - a later registration's failure removes each earlier table of that
 *    library and frees the library and its state; a removal's failure keeps
 *    them, since a registered table may point into them;
 *  - once every table of a library is in, SetRegistered is called once with
 *    the names it registered (0042, section 4.9); a rollback never calls it.
 *
 * Nothing is returned: the VxD's Device_Init succeeds in every case.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkw120vxd.h"

/* The status the initializer answers to go on (NTSTATUS STATUS_SUCCESS). */
#define WKW120_STATUS_SUCCESS 0L
/* A decimal answer appended to a log line, or this to append none. */
#define WKW120_NO_NUM 0x7FFFFFFFL

/* Per-entry state the pass keeps. Present is transient, per name 0 detected
 * absent, 1 present, WK_UNKNOWN not told; Names, Ordinals and
 * Addresses are the arrays the registered table points into, kept for the
 * life of the system on success (0039, section 3.5, "Registration"). */
typedef struct {
    const WKW120_ENTRY *Entry;
    unsigned char *Present;
    unsigned long Table;
    unsigned long Kept;
    const char **Names;
    unsigned short *Ordinals;
    void **Addresses;
} WKW120_ENTRY_STATE;

/* Per-library state. Each library is loaded once and initialized once; its
 * entries share it. Registered and RegisteredCount are the array
 * SetRegistered takes, kept for the life of the system. */
typedef struct {
    const char *Library;
    unsigned long Module;
    void *Initializer;
    WKW120_SET_REGISTERED_FN SetRegistered;
    WKW120_SET_OPTIONS_FN SetOptions;
    unsigned short First;
    unsigned short Count;
    WKW120_REGISTERED *Registered;
    unsigned long RegisteredCount;
    int Failed;                     /* a registration failed: no more tables */
} WKW120_LIB_STATE;

static char wkLog[192];

/* Byte-for-byte equality of two NUL-terminated strings (no run time). */
static int wkEq(const char *a, const char *b)
{
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static void wkText(char **p, const char *s)
{
    while (*s) *(*p)++ = *s++;
}

static void wkNum(char **p, long value)
{
    char digits[12];
    int n = 0;
    unsigned long u;
    if (value < 0) { *(*p)++ = '-'; u = (unsigned long)(-value); }
    else u = (unsigned long)value;
    do { digits[n++] = (char)('0' + (unsigned char)(u % 10)); u /= 10; } while (u);
    while (n) *(*p)++ = digits[--n];
}

/* A log line: a fixed text, one string, then the decimal answer (or none). */
static void wkLogWrite(const WKW120_LOADER *loader, const char *a, const char *b, long value)
{
    char *p = wkLog;
    wkText(&p, a);
    if (b) wkText(&p, b);
    if (value != WKW120_NO_NUM) { *p++ = ' '; wkNum(&p, value); }
    *p = 0;
    loader->Log(loader->Ctx, wkLog);
}

static const WKW120_NAME *wkNameOf(const WKW120_ENTRY *entry, unsigned short index);

/* A name whose detection could not tell (0042, section 4.6). */
#define WK_UNKNOWN 2

/* Whether entry's name at index may be registered, given the detections of
 * that entry, the option and whether the running system's opted-in set is
 * complete: absent, not held by question 502, an option name only with the
 * option, the level name only with the option and a complete set, and its
 * Requires name (an index into the same entry) absent where it has one. */
static int wkKept(const WKW120_ENTRY_STATE *es, unsigned short index, int option, int complete)
{
    const WKW120_NAME *n = wkNameOf(es->Entry, index);
    const WKW120_NAME *r;
    if (!n || es->Present[index]) return 0;
    if (n->Flags & WKW120_FLAG_HELD) return 0;
    if (n->Flags & WKW120_FLAG_LEVEL) return option && complete;
    if ((n->Flags & WKW120_FLAG_OPTION) && !option) return 0;
    if (n->Requires >= 0) {
        r = wkNameOf(es->Entry, (unsigned short)n->Requires);
        return r && !es->Present[n->Requires];
    }
    return 1;
}

/* The name at index of an entry, or NULL past its end. */
static const WKW120_NAME *wkNameOf(const WKW120_ENTRY *entry, unsigned short index)
{
    return index < entry->Count ? &entry->Names[index] : (const WKW120_NAME *)0;
}

static void wkDropArrays(const WKW120_LOADER *loader, WKW120_ENTRY_STATE *es)
{
    loader->Free(loader->Ctx, (void *)es->Names);
    loader->Free(loader->Ctx, es->Ordinals);
    loader->Free(loader->Ctx, es->Addresses);
    es->Names = (const char **)0; es->Ordinals = (unsigned short *)0; es->Addresses = (void **)0;
    es->Kept = 0;
}

/* A library's registration failed at entry e: every earlier table of it is
 * removed; if every removal succeeds the library is freed with its state,
 * else the library and every array a table may point into are kept, and
 * the tables still in are published by SetRegistered (0042, section 4.9).
 * No further table of the library is registered either way. */
static void wkRollback(const WKW120_LOADER *loader, const WKW120_ENTRY *entries,
    WKW120_ENTRY_STATE *states, WKW120_LIB_STATE *lib, unsigned short e)
{
    unsigned short back;
    int allGone = 1;
    for (back = lib->First; back < e; ++back) {
        long rr;
        if (!wkEq(entries[back].Library, lib->Library) || !states[back].Table) continue;
        rr = loader->RemoveTable(loader->Ctx, states[back].Table);
        if (rr != 0) {
            wkLogWrite(loader, "WKW120: removal of ", states[back].Entry->Module, rr);
            allGone = 0;
        } else {
            states[back].Table = 0;
            wkDropArrays(loader, &states[back]);
        }
    }
    lib->Failed = 1;
    if (allGone) {
        loader->FreeLibrary(loader->Ctx, lib->Module);
        lib->Module = 0;
    }
}

void WK_CDECL WkW120VxdRun(const WKW120_LOADER *loader, const WKW120_ENTRY *entries, unsigned short count)
{
    WKW120_LIB_STATE *libs;
    WKW120_ENTRY_STATE *states;
    unsigned short e, l, i, nLib, nSeen;
    long rc;
    int option, complete;

    if (!count || !loader || !entries) return;
    option = loader->ReadOption && loader->ReadOption(loader->Ctx) != 0;
    nLib = 0;
    for (e = 0; e < count; ++e) {
        for (l = 0; l < e; ++l)
            if (wkEq(entries[l].Library, entries[e].Library)) break;
        if (l == e) ++nLib;
    }
    libs = (WKW120_LIB_STATE *)loader->Allocate(loader->Ctx, (unsigned long)nLib * sizeof(WKW120_LIB_STATE));
    states = (WKW120_ENTRY_STATE *)loader->Allocate(loader->Ctx, (unsigned long)count * sizeof(WKW120_ENTRY_STATE));
    if (!libs || !states) {
        wkLogWrite(loader, "WKW120: no memory for the table list", (const char *)0, WKW120_NO_NUM);
        if (libs) loader->Free(loader->Ctx, libs);
        if (states) loader->Free(loader->Ctx, states);
        return;
    }

    /* The per-entry state, its detections, and the per-library records in
     * the order the libraries first appear. */
    nSeen = 0;
    for (e = 0; e < count; ++e) {
        states[e].Entry = &entries[e];
        states[e].Present = (unsigned char *)loader->Allocate(loader->Ctx, entries[e].Count);
        if (!states[e].Present)
            wkLogWrite(loader, "WKW120: no memory for the detections of ", entries[e].Module, WKW120_NO_NUM);
        for (l = 0; l < nSeen; ++l)
            if (wkEq(libs[l].Library, entries[e].Library)) break;
        if (l == nSeen) {
            libs[l].Library = entries[e].Library;
            libs[l].First = e;
            ++nSeen;
        }
        ++libs[l].Count;
    }

    /* Each library loaded once, its private exports resolved. */
    for (l = 0; l < nLib; ++l) {
        unsigned long module = 0;
        rc = loader->Load(loader->Ctx, libs[l].Library, &module);
        if (rc != 0 || !module) {
            wkLogWrite(loader, "WKW120: load of ", libs[l].Library, rc ? rc : -1L);
            continue;
        }
        libs[l].Module = module;
        /* An entry may have no initializer (0039, section 3.5); one named and
         * not exported fails the library. */
        libs[l].Initializer = entries[libs[l].First].Initialize ?
            loader->Resolve(loader->Ctx, module, entries[libs[l].First].Initialize) : (void *)0;
        libs[l].SetRegistered = (WKW120_SET_REGISTERED_FN)loader->Resolve(loader->Ctx, module, WKW120_SET_REGISTERED);
        libs[l].SetOptions = (WKW120_SET_OPTIONS_FN)loader->Resolve(loader->Ctx, module, WKW120_SET_OPTIONS);
        if (entries[libs[l].First].Initialize && !libs[l].Initializer) {
            wkLogWrite(loader, "WKW120: no initializer in ", libs[l].Library, WKW120_NO_NUM);
            loader->FreeLibrary(loader->Ctx, module);
            libs[l].Module = 0;
            continue;
        }
        /* The supplement's lookup answers only what it is told was
         * registered (0042, section 4.9), and its option must reach it
         * before it initializes (0042, section 4.1), so WKW120.SYS without
         * either setter registers nothing; another library's are optional. */
        if (!libs[l].SetRegistered && wkEq(libs[l].Library, WKW120_SUPPLEMENT)) {
            wkLogWrite(loader, "WKW120: no WkW120SetRegistered in ", libs[l].Library, WKW120_NO_NUM);
            loader->FreeLibrary(loader->Ctx, module);
            libs[l].Module = 0;
            continue;
        }
        if (!libs[l].SetOptions && wkEq(libs[l].Library, WKW120_SUPPLEMENT)) {
            wkLogWrite(loader, "WKW120: no WkW120SetOptions in ", libs[l].Library, WKW120_NO_NUM);
            loader->FreeLibrary(loader->Ctx, module);
            libs[l].Module = 0;
            continue;
        }
        /* The publication's storage, for every name the library could
         * register, taken before any table so that a table is never in
         * without its publication. */
        if (libs[l].SetRegistered) {
            unsigned long most = 0;
            for (e = libs[l].First; e < count; ++e)
                if (wkEq(entries[e].Library, libs[l].Library)) most += entries[e].Count;
            libs[l].Registered = most ? (WKW120_REGISTERED *)loader->Allocate(loader->Ctx,
                most * sizeof(WKW120_REGISTERED)) : (WKW120_REGISTERED *)0;
            if (most && !libs[l].Registered) {
                wkLogWrite(loader, "WKW120: no memory for the registered names of ", libs[l].Library, WKW120_NO_NUM);
                loader->FreeLibrary(loader->Ctx, module);
                libs[l].Module = 0;
            }
        }
    }

    /* Every listed name detected before any table is registered. A name with
     * no detector is never detected, and an option name only with the
     * option, so no time is spent on them without it (0042, section 4.3). */
    for (e = 0; e < count; ++e) {
        unsigned short k;
        if (!states[e].Present) continue;
        for (k = 0; k < entries[e].Count; ++k) {
            const WKW120_NAME *n = &entries[e].Names[k];
            if (n->Detect == 0) { states[e].Present[k] = 0; continue; }
            if ((n->Flags & WKW120_FLAG_OPTION) && !option) { states[e].Present[k] = 0; continue; }
            {
                long d = loader->Detect(loader->Ctx, n->Detect);
                states[e].Present[k] = (unsigned char)(d < 0 ? WK_UNKNOWN : d != 0);
                if (!d && (n->Flags & WKW120_FLAG_CX8)) {
                    typedef unsigned long (WKW120_STDCALL *HAS_CX8)(void);
                    HAS_CX8 hasCx8;
                    for (l = 0; l < nLib; ++l)
                        if (wkEq(libs[l].Library, entries[e].Library)) break;
                    hasCx8 = l < nLib && libs[l].Module ? (HAS_CX8)loader->Resolve(
                        loader->Ctx, libs[l].Module, "WkW120HasCx8") : (HAS_CX8)0;
                    if (!hasCx8 || !hasCx8()) states[e].Present[k] = WK_UNKNOWN;
                }
            }
        }
    }

    /* The opted-in set is complete when, on the running system, every listed
     * name of the default and option sets detected absent is kept (none held
     * absent, 0042, section 4.6). The level name and the XP additions
     * are outside this gate (0063, section 4). */
    complete = 1;
    for (e = 0; e < count; ++e) {
        unsigned short k;
        if (!wkEq(entries[e].Library, WKW120_SUPPLEMENT)) continue;
        if (!states[e].Present) { complete = 0; continue; }
        for (k = 0; k < entries[e].Count; ++k) {
            if (entries[e].Names[k].Flags & (WKW120_FLAG_LEVEL | WKW120_FLAG_XP_EXTRA)) continue;
            /* A name not told may be absent and not bound (0042, 4.6). */
            if (states[e].Present[k] == WK_UNKNOWN) complete = 0;
            if (!states[e].Present[k] && !wkKept(&states[e], k, option, 1)) complete = 0;
        }
    }

    /* Each loaded library given the option and initialized; a failure frees
     * it and its entries are not registered. */
    for (l = 0; l < nLib; ++l) {
        long status;
        if (!libs[l].Module) continue;
        if (libs[l].SetOptions) libs[l].SetOptions(option ? 1UL : 0UL);
        if (!libs[l].Initializer) continue;
        status = ((WKW120_INITIALIZER)libs[l].Initializer)();
        if (status != WKW120_STATUS_SUCCESS) {
            wkLogWrite(loader, "WKW120: initializer of ", libs[l].Library, status);
            loader->FreeLibrary(loader->Ctx, libs[l].Module);
            libs[l].Module = 0;
        }
    }

    /* The tables, one per entry, all or none per library. */
    for (e = 0; e < count; ++e) {
        unsigned long module, kept = 0;
        const WKW120_ENTRY *entry = &entries[e];
        WKW120_ENTRY_STATE *es = &states[e];
        for (l = 0; l < nLib; ++l)
            if (wkEq(libs[l].Library, entry->Library)) break;
        if (!libs[l].Module || libs[l].Failed) continue;
        module = libs[l].Module;
        if (!es->Present) {
            /* No detections for this entry: nothing of it can be told
             * absent, so the library's registration stops here. */
            wkRollback(loader, entries, states, &libs[l], e);
            continue;
        }
        for (i = 0; i < entry->Count; ++i)
            if (es->Present && wkKept(es, i, option, complete)) ++kept;
        if (!kept) continue;
        es->Names = (const char **)loader->Allocate(loader->Ctx, kept * sizeof(const char *));
        es->Ordinals = (unsigned short *)loader->Allocate(loader->Ctx, kept * sizeof(unsigned short));
        es->Addresses = (void **)loader->Allocate(loader->Ctx, kept * sizeof(void *));
        if (!es->Names || !es->Ordinals || !es->Addresses) {
            wkLogWrite(loader, "WKW120: no memory for the table of ", entry->Module, WKW120_NO_NUM);
            wkDropArrays(loader, es);
            wkRollback(loader, entries, states, &libs[l], e);
            continue;
        }
        kept = 0;
        for (i = 0; i < entry->Count; ++i) {
            void *address;
            if (!(es->Present && wkKept(es, i, option, complete))) continue;
            address = loader->Resolve(loader->Ctx, module, entry->Names[i].Name);
            if (!address) {
                /* A listed name the library does not export: the build's
                 * check (mkw120 lists against the export list) rules it
                 * out; met here, the library's registration stops. */
                wkLogWrite(loader, "WKW120: no ", entry->Names[i].Name, WKW120_NO_NUM);
                break;
            }
            es->Names[kept] = entry->Names[i].Name;
            es->Ordinals[kept] = (unsigned short)kept;
            es->Addresses[kept] = address;
            ++kept;
        }
        if (i < entry->Count) {
            wkDropArrays(loader, es);
            wkRollback(loader, entries, states, &libs[l], e);
            continue;
        }
        es->Kept = kept;
        rc = loader->AddTable(loader->Ctx, &es->Table, entry->Module, kept, kept, 1,
            es->Names, es->Ordinals, es->Addresses);
        if (rc != 0) {
            wkLogWrite(loader, "WKW120: table of ", entry->Module, rc);
            es->Table = 0;
            wkDropArrays(loader, es);
            wkRollback(loader, entries, states, &libs[l], e);
        }
    }

    /* SetRegistered, once per initialized library, after all of its tables. */
    for (l = 0; l < nLib; ++l) {
        unsigned long n = 0, at = 0;
        if (!libs[l].Module || !libs[l].SetRegistered) continue;
        for (e = libs[l].First; e < count; ++e)
            if (wkEq(entries[e].Library, libs[l].Library) && states[e].Table) n += states[e].Kept;
        if (!n || !libs[l].Registered) continue;
        for (e = libs[l].First; e < count; ++e) {
            unsigned short k;
            if (!wkEq(entries[e].Library, libs[l].Library) || !states[e].Table) continue;
            for (k = 0; k < states[e].Kept; ++k) {
                libs[l].Registered[at].Module = entries[e].Module;
                libs[l].Registered[at].Name = states[e].Names[k];
                libs[l].Registered[at].Address = states[e].Addresses[k];
                ++at;
            }
        }
        libs[l].RegisteredCount = at;
        libs[l].SetRegistered(libs[l].Registered, at);
    }

    /* What no registered table needs is given back: a library with no table
     * in is freed with its publication storage, the detections and the
     * bookkeeping go. The arrays a table points into and the publication of
     * a library with tables stay for the life of the system. */
    for (l = 0; l < nLib; ++l) {
        int any = 0;
        for (e = libs[l].First; e < count; ++e)
            if (wkEq(entries[e].Library, libs[l].Library) && states[e].Table) any = 1;
        if (!any) {
            if (libs[l].Module) loader->FreeLibrary(loader->Ctx, libs[l].Module);
            loader->Free(loader->Ctx, libs[l].Registered);
        }
    }
    for (e = 0; e < count; ++e) loader->Free(loader->Ctx, states[e].Present);
    loader->Free(loader->Ctx, states);
    loader->Free(loader->Ctx, libs);
}
