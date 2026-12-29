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
 *    Resolve. Each library is given the option before its platform checks;
 *  - every listed name is detected before any table is registered: Detect
 *    loads the name's detector image (0041, section 6) and answers 0 when
 *    its image was refused with PELDR_ERR_IMAGE_UNDEFINEDIMPORT (absent),
 *    1 when it bound (present); a name with Detect 0 is never detected, and
 *    an option name only with the option (0042, section 4.3);
 *  - the opted-in set is complete when every listed name of the default and
 *    option sets detected absent is kept, none held absent (0042, section
 *    4.6);
 *  - each loaded library's initializer is called; a failure frees the
 *    library and skips its entries, with nothing registered;
 *  - each entry of an initialized library registers the kept names in
 *    ascending order, ordinals 0 to n-1 from base 1, with a separate table
 *    for reserved mappings. It keeps only names detected absent,
 *    never a name of question 502 while its held
 *    flag is set, an option name only with the option, a name with Requires
 *    only where the name it names is detected absent (0041, section 7).
 *    The level name is withheld (0042, section 4.2).
 *  - a later registration's failure removes each earlier table of that
 *    library and frees the library and its state; a removal's failure keeps
 *    them, since a registered table may point into them;
 *  - once every table of a library is in, SetRegistered is called once with
 *    the names it registered (0042, section 4.9); a rollback never calls it.
 *
 * Device_Init succeeds in every case. The supplement handle lets the
 * optional KMDF library use its private driver-object bridge.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wkw120vxd.h"

/* The status the initializer answers to go on (NTSTATUS STATUS_SUCCESS). */
#define WKW120_STATUS_SUCCESS 0L
/* A decimal answer appended to a log line, or this to append none. */
#define WKW120_NO_NUM 0x7FFFFFFFL

/* Per-entry state the pass keeps. Present is transient, per name 0 detected
 * absent, 1 present, WK_UNKNOWN not told, WK_INAPPLICABLE unsupported; Names, Ordinals and
 * Addresses are the arrays the registered table points into, kept for the
 * life of the system on success (0039, section 3.5, "Registration"). */
typedef struct {
    unsigned long Table;
    unsigned long Kept;
    int Uncertain;
    const char **Names;
    unsigned short *Ordinals;
    void **Addresses;
} WKW120_TABLE_STATE;

typedef struct WKW120_RESERVATION_TABLE {
    struct WKW120_RESERVATION_TABLE *Next;
    unsigned long Module;
    WKW120_TABLE_STATE Exports;
} WKW120_RESERVATION_TABLE;

typedef struct {
    const WKW120_ENTRY *Entry;
    unsigned char *Present;
    WKW120_TABLE_STATE Ordinary;
    WKW120_RESERVATION_TABLE *Reserved;
} WKW120_ENTRY_STATE;

static WKW120_RESERVATION_TABLE *wkReservationTables;

/* Per-library state. Each library is loaded once and initialized once; its
 * entries share it. Registered and RegisteredCount are the array
 * SetRegistered takes, kept for the life of the system. */
typedef struct {
    const char *Library;
    unsigned long Module;
    void *Initializer;
    WKW120_SET_REGISTERED_FN SetRegistered;
    WKW120_SET_REGISTERED_LEVEL_FN SetRegisteredLevel;
    unsigned long Level;
    int KeepWorkQueue;
    int RetainThread;
    WKW120_SET_OPTIONS_FN SetOptions;
    WKW120_CAN_SUPPLY98_FN CanSupply98;
    unsigned short First;
    unsigned short Count;
    WKW120_REGISTERED *Registered;
    unsigned long RegisteredCount;
    int Failed;                     /* a registration failed: no more tables */
} WKW120_LIB_STATE;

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

static void wkUnsigned(char **p, unsigned long value)
{
    char digits[sizeof(value) * 3];
    int n = 0;
    do { digits[n++] = (char)('0' + (unsigned char)(value % 10)); value /= 10; } while (value);
    while (n) *(*p)++ = digits[--n];
}

static void wkNum(char **p, long value)
{
    if (value < 0) *(*p)++ = '-';
    wkUnsigned(p, value < 0 ? 0UL - (unsigned long)value : (unsigned long)value);
}

/* A log line: a fixed text, one string, then the decimal answer (or none). */
static void wkLogWrite(const WKW120_LOADER *loader, const char *a, const char *b, long value)
{
    char line[WKW120_KMDF_PATH + 64];
    char *p = line;
    wkText(&p, a);
    if (b) wkText(&p, b);
    if (value != WKW120_NO_NUM) { *p++ = ' '; wkNum(&p, value); }
    *p = 0;
    loader->Log(loader->Ctx, line);
}

static const WKW120_NAME *wkNameOf(const WKW120_ENTRY *entry, unsigned short index);

/* A name whose detection could not tell (0042, section 4.6). */
#define WK_UNKNOWN 2
#define WK_INAPPLICABLE 3

/* The ordinary filter excludes HELD, SCOPED, thread group and LEVEL names.
 * An option name needs the option. A native wrapper needs a present name,
 * and most other forms need an absent one. A name named by Requires must
 * be absent. */
static int wkKept(const WKW120_ENTRY_STATE *es, unsigned short index, int option)
{
    const WKW120_NAME *n = wkNameOf(es->Entry, index);
    const WKW120_NAME *r;
    if (!n || es->Present[index] == WK_UNKNOWN) return 0;
    if (n->Flags & (WKW120_FLAG_HELD | WKW120_FLAG_SCOPED | WKW120_FLAG_THREAD_GROUP |
        WKW120_FLAG_LEVEL)) return 0;
    if (option && (n->Flags & WKW120_FLAG_REMOVE_LOCK)) {
        unsigned short i;
        int waitAbsent = 0;
        /* Replace the native forms as a family only when every detection
         * is known and the wait form is absent. */
        for (i = 0; i < es->Entry->Count; ++i) {
            r = wkNameOf(es->Entry, i);
            if (!(r->Flags & WKW120_FLAG_REMOVE_LOCK)) continue;
            if (es->Present[i] == WK_UNKNOWN) return 0;
            if (r->Requires >= 0) waitAbsent = es->Present[i] == 0;
        }
        return waitAbsent;
    }
    if (n->Flags & WKW120_FLAG_NATIVE_WRAPPER) {
        if (es->Present[index] != 1) return 0;
    } else if (es->Present[index] && !(n->Flags & WKW120_FLAG_REPLACE_NATIVE)) {
        return 0;
    }
    if ((n->Flags & WKW120_FLAG_OPTION) && !option) return 0;
    if (n->Flags & WKW120_FLAG_CONTROLLER) {
        unsigned short k;
        for (k = 0; k < es->Entry->Count; ++k)
            if ((es->Entry->Names[k].Flags & WKW120_FLAG_CONTROLLER) && es->Present[k])
                return 0;   /* Keep the whole controller family under one owner. */
        return 1;
    }
    if (n->Requires >= 0) {
        r = wkNameOf(es->Entry, (unsigned short)n->Requires);
        return r && !es->Present[n->Requires];
    }
    return 1;
}

static int wkPublishName(const WKW120_ENTRY_STATE *es, unsigned short index,
    int option, int forms)
{
    /* KMDF alone needs the default FE family and the native SE/Me lock. */
    if (!es->Present) return 0;
    if (es->Entry->Names[index].Flags & (WKW120_FLAG_REMOVE_LOCK | WKW120_FLAG_PLATFORM))
        forms = option;
    return wkKept(es, index, forms);
}

/* The name at index of an entry, or NULL past its end. */
static const WKW120_NAME *wkNameOf(const WKW120_ENTRY *entry, unsigned short index)
{
    return index < entry->Count ? &entry->Names[index] : (const WKW120_NAME *)0;
}

/* The generated 6.00 additions and opt-in thread overrides use separate rows. */
static int wkActive(const WKW120_ENTRY *entry, int option)
{
    if (!entry->Count) return 1;
    if (entry->Names[0].Flags & WKW120_FLAG_THREAD_GROUP) return option != 0;
    return option == 2 || !(entry->Names[0].Flags & WKW120_FLAG_600);
}

/* Both SE and Me export the native remove-lock name. Its own registration
 * happens later, so a supplement on FE cannot satisfy this check: the first
 * edition is told by the supplement, from the installed build, and takes the
 * later editions' names, its own option names still under the option. */
static int wkCheckSeNames(const WKW120_ENTRY *entries, WKW120_ENTRY_STATE *states,
                          unsigned short count, int option, int firstEdition)
{
    unsigned short e, k;
    /* A first edition is never taken for a later one, whatever a reload finds
     * published: its own option names stay under the option. */
    for (e = 0; !firstEdition && e < count; ++e) {
        if (!states[e].Present || !wkEq(entries[e].Module, "ntoskrnl.exe")
            || !wkEq(entries[e].Library, WKW120_SUPPLEMENT))
            continue;
        for (k = 0; k < entries[e].Count; ++k)
            if (states[e].Present[k] == 1
                && wkEq(entries[e].Names[k].Name, "IoAcquireRemoveLockEx"))
                return 1;
    }
    for (e = 0; e < count; ++e) {
        if (!states[e].Present) continue;
        for (k = 0; k < entries[e].Count; ++k)
            if ((!firstEdition && (entries[e].Names[k].Flags & WKW120_FLAG_SE_LATER)) ||
                (!option && (entries[e].Names[k].Flags & WKW120_FLAG_FE_OPTION)))
                states[e].Present[k] = WK_UNKNOWN;
    }
    return firstEdition;
}

static void wkDropArrays(const WKW120_LOADER *loader, WKW120_TABLE_STATE *es)
{
    loader->Free(loader->Ctx, (void *)es->Names);
    loader->Free(loader->Ctx, es->Ordinals);
    loader->Free(loader->Ctx, es->Addresses);
    es->Names = (const char **)0; es->Ordinals = (unsigned short *)0; es->Addresses = (void **)0;
    es->Kept = 0;
}

static int wkReservationName(const WKW120_ENTRY *entry, unsigned short i)
{
    const WKW120_NAME *name = &entry->Names[i];
    return (name->Flags & WKW120_FLAG_PLATFORM) && wkEq(entry->Library, WKW120_SUPPLEMENT) &&
        (wkEq(name->Name, "MmAllocateMappingAddress") || wkEq(name->Name, "MmFreeMappingAddress") ||
         wkEq(name->Name, "MmMapLockedPagesWithReservedMapping") || wkEq(name->Name, "MmUnmapReservedMapping"));
}

static int wkRemoveRegistered(const WKW120_LOADER *loader, WKW120_TABLE_STATE *table,
                             const char *module)
{
    long rc;
    if (!table->Table) return 1;
    rc = loader->RemoveTable(loader->Ctx, table->Table);
    if (rc) {
        wkLogWrite(loader, "WKW120: removal of ", module, rc);
        return 0;
    }
    table->Table = 0;
    wkDropArrays(loader, table);
    return 1;
}

/* VXDLDR.H gives PELDR a table handle, with no per-name removal.
 * Keep the reserved-mapping names in their own table so requalification
 * can remove them without disrupting unrelated imports. Old IATs are
 * unaffected and can still call the resident SYS for teardown. */
void WK_CDECL WkW120VxdWithdrawReservations(const WKW120_LOADER *loader, unsigned long module,
    WKW120_CAN_SUPPLY98_FN canSupply)
{
    WKW120_RESERVATION_TABLE **link = &wkReservationTables;
    WKW120_RESERVATION_TABLE *reserved;
    if (canSupply && canSupply("MmAllocateMappingAddress")) return;
    while ((reserved = *link) != 0) {
        if (reserved->Module == module &&
            wkRemoveRegistered(loader, &reserved->Exports, "reserved mappings")) {
            *link = reserved->Next;
            loader->Free(loader->Ctx, reserved);
        } else
            link = &reserved->Next;
    }
}

/* One table of an entry's published names, the reserved mappings or the
 * rest. label names the table in the log; a replacement row's table must
 * come back with a handle. */
static int wkRegisterNames(const WKW120_LOADER *loader, WKW120_ENTRY_STATE *es,
    WKW120_TABLE_STATE *table, unsigned long module, unsigned long kept, int reservations,
    const char *label, int replace, int option, int forms)
{
    const WKW120_ENTRY *entry = es->Entry;
    unsigned short i;
    long rc;
    table->Names = (const char **)loader->Allocate(loader->Ctx, kept * sizeof(const char *));
    table->Ordinals = (unsigned short *)loader->Allocate(loader->Ctx, kept * sizeof(unsigned short));
    table->Addresses = (void **)loader->Allocate(loader->Ctx, kept * sizeof(void *));
    if (!table->Names || !table->Ordinals || !table->Addresses)
        wkLogWrite(loader, "WKW120: no memory for the table of ", label, WKW120_NO_NUM);
    else {
        kept = 0;
        for (i = 0; i < entry->Count; ++i) {
            void *address;
            if (!wkPublishName(es, i, option, forms) ||
                wkReservationName(entry, i) != reservations) continue;
            address = loader->Resolve(loader->Ctx, module, entry->Names[i].Name);
            if (!address) {
                /* A listed name the library does not export: the build's
                 * check (mkw120 lists against the export list) rules it
                 * out; met here, the library's registration stops. */
                wkLogWrite(loader, "WKW120: no ", entry->Names[i].Name, WKW120_NO_NUM);
                break;
            }
            table->Names[kept] = entry->Names[i].Name;
            table->Ordinals[kept] = (unsigned short)kept;
            table->Addresses[kept++] = address;
        }
        if (i == entry->Count) {
            table->Kept = kept;
            rc = loader->AddTable(loader->Ctx, &table->Table, entry->Module, kept, kept, 1,
                table->Names, table->Ordinals, table->Addresses);
            if (!rc && (!replace || table->Table)) return 1;
            wkLogWrite(loader, "WKW120: table of ", label, rc);
        }
    }
    table->Table = 0;
    wkDropArrays(loader, table);
    return 0;
}

static void wkRegisterThreadGroup(const WKW120_LOADER *loader, const WKW120_ENTRY *entry,
                                  WKW120_TABLE_STATE *table, WKW120_LIB_STATE *lib)
{
#define WK_THREAD_ALIAS(name) { #name, "WkW120Thread_" #name },
    static const struct { const char *Name, *Alias; } names[] = {
        WKW120_THREAD_NAMES(WK_THREAD_ALIAS)
    };
#undef WK_THREAD_ALIAS
    WKW120_THREAD_STATE_FN activate = 0, ready = 0;
    unsigned i;
#ifdef WK_W120_THREAD_CANDIDATE
    (void)table;
#else
    long rc;
#endif

#ifdef WK_W120_THREAD_CANDIDATE
    if (!loader->PrepareThreadGroup) {
        wkLogWrite(loader, "WKW120: private thread-wait candidate has no PrepareThreadGroup", 0, WKW120_NO_NUM);
        return;
    }
    if (lib->RetainThread) return;
#else
    if (!loader->PrepareThreadGroup || lib->RetainThread) return;
#endif
    if (entry->Count != WKW120_THREAD_COUNT || !wkEq(entry->Module, "ntoskrnl.exe")) {
        wkLogWrite(loader, "WKW120: invalid thread wait override table for ", entry->Module, WKW120_NO_NUM);
        return;
    }
    for (i = 0; i < WKW120_THREAD_COUNT; ++i)
        if (entry->Names[i].Flags != WKW120_FLAG_THREAD_GROUP || entry->Names[i].Detect ||
            !wkEq(entry->Names[i].Name, names[i].Name)) {
            wkLogWrite(loader, "WKW120: invalid thread wait override ", entry->Names[i].Name, WKW120_NO_NUM);
            return;
        }

#ifdef WK_W120_THREAD_CANDIDATE
    /* An isolated fixture imports the existing private PE aliases. Leave
     * the kernel namespace and its public lookup out of this experiment. */
    for (i = 0; i < WKW120_THREAD_COUNT; ++i)
        if (!loader->Resolve(loader->Ctx, lib->Module, names[i].Alias)) {
            wkLogWrite(loader, "WKW120: no ", names[i].Alias, WKW120_NO_NUM);
            return;
        }
    if (loader->PrepareThreadGroup(loader->Ctx, lib->Module, &activate, &ready)) {
        lib->RetainThread = 1;
        if (activate && ready && activate() && ready())
            wkLogWrite(loader, "WKW120: private thread-wait candidate active", 0, WKW120_NO_NUM);
        else
            wkLogWrite(loader, "WKW120: private thread-wait candidate activation failed", 0, WKW120_NO_NUM);
    } else {
        wkLogWrite(loader, "WKW120: private thread-wait candidate refused", 0, WKW120_NO_NUM);
    }
#else
    table->Names = (const char **)loader->Allocate(loader->Ctx, sizeof(*table->Names) * WKW120_THREAD_COUNT);
    table->Ordinals = (unsigned short *)loader->Allocate(loader->Ctx, sizeof(*table->Ordinals) * WKW120_THREAD_COUNT);
    table->Addresses = (void **)loader->Allocate(loader->Ctx, sizeof(*table->Addresses) * WKW120_THREAD_COUNT);
    if (!table->Names || !table->Ordinals || !table->Addresses) {
        wkLogWrite(loader, "WKW120: no memory for ", "thread wait overrides", WKW120_NO_NUM);
        wkDropArrays(loader, table);
        return;
    }
    for (i = 0; i < WKW120_THREAD_COUNT; ++i) {
        table->Names[i] = names[i].Name;
        table->Ordinals[i] = (unsigned short)i;
        table->Addresses[i] = loader->Resolve(loader->Ctx, lib->Module, names[i].Alias);
        if (!table->Addresses[i]) {
            wkLogWrite(loader, "WKW120: no ", names[i].Alias, WKW120_NO_NUM);
            wkDropArrays(loader, table);
            return;
        }
    }
    if (!loader->PrepareThreadGroup(loader->Ctx, lib->Module, &activate, &ready)) {
        wkDropArrays(loader, table);
        return;
    }
    /* A prepared callback and any static binding can outlive removal. */
    lib->RetainThread = 1;
    if (!activate || !ready) {
        wkLogWrite(loader, "WKW120: missing thread wait activation or readiness callback", 0, WKW120_NO_NUM);
        wkDropArrays(loader, table);
        return;
    }
    table->Kept = WKW120_THREAD_COUNT;
    rc = loader->AddTable(loader->Ctx, &table->Table, entry->Module,
        WKW120_THREAD_COUNT, WKW120_THREAD_COUNT, 1,
        table->Names, table->Ordinals, table->Addresses);
    if (!rc && table->Table && activate() && ready()) return;
    wkLogWrite(loader, "WKW120: thread wait override failure", 0, rc);
    if (table->Table && wkRemoveRegistered(loader, table, "thread wait overrides")) return;
    /* An unsuccessful AddTable cannot attest to all ten bindings. A
     * successful AddTable with a retained handle still describes a full
     * table, even when activation failed. Leave its code callable. */
    table->Uncertain = rc != 0 || !table->Table;
#endif
}

/* A library's registration failed at entry e: every earlier table of it is
 * removed; if every removal succeeds the library is freed with its state,
 * else the library and every array a table may point into are kept, and
 * the tables still in are published by SetRegistered (0042, section 4.9).
 * No further table of the library is registered either way. */
static void wkRollback(const WKW120_LOADER *loader, const WKW120_ENTRY *entries,
    WKW120_ENTRY_STATE *states, WKW120_LIB_STATE *lib, unsigned short e)
{
    unsigned short step;
    int allGone = 1;
    /* Tear down the extended work-item table before the legacy queue. If
     * removal fails, keep its earlier dependencies registered. */
    for (step = lib->First; step < e; ++step) {
        unsigned short back = lib->KeepWorkQueue ? (unsigned short)(e - 1 - (step - lib->First)) : step;
        WKW120_ENTRY_STATE *es = &states[back];
        if (!wkEq(entries[back].Library, lib->Library)) continue;
        if (es->Reserved) {
            if (!wkRemoveRegistered(loader, &es->Reserved->Exports, entries[back].Module))
                allGone = 0;
            else {
                loader->Free(loader->Ctx, es->Reserved);
                es->Reserved = 0;
            }
        }
        if (!wkRemoveRegistered(loader, &es->Ordinary, entries[back].Module)) {
            allGone = 0;
            if (lib->KeepWorkQueue) break;
        }
    }
    lib->Failed = 1;
    if (allGone && !lib->RetainThread) {
        loader->FreeLibrary(loader->Ctx, lib->Module);
        lib->Module = 0;
    }
}

unsigned long WK_CDECL WkW120VxdRun(const WKW120_LOADER *loader, const WKW120_ENTRY *entries, unsigned short count)
{
    WKW120_LIB_STATE *libs;
    WKW120_ENTRY_STATE *states;
    unsigned short e, l, i, nLib, nSeen;
    long rc;
    int option, complete120, complete600, choice, kmdf, forms;
    int workItemsSafe = 1;
    unsigned long supplement = 0;
    int replacing = 0;

    if (!count || !loader || !entries) return 0;
    choice = loader->ReadOption ? (int)loader->ReadOption(loader->Ctx) : 0;
    kmdf = choice >= WKW120_KMDF_OPTION && choice <= WKW120_KMDF_OPTION + 2;
    option = kmdf ? choice - WKW120_KMDF_OPTION : choice;
    if (option != 1 && option != 2) option = 0;
    forms = kmdf && !option ? 1 : option;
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
        return 0;
    }

    /* The per-entry state, its detections, and the per-library records in
     * the order the libraries first appear. */
    nSeen = 0;
    for (e = 0; e < count; ++e) {
        states[e].Entry = &entries[e];
        if (!wkActive(&entries[e], option)) continue;
        if (!entries[e].Count || !(entries[e].Names[0].Flags & WKW120_FLAG_THREAD_GROUP)) {
            states[e].Present = (unsigned char *)loader->Allocate(loader->Ctx, entries[e].Count);
            if (!states[e].Present)
                wkLogWrite(loader, "WKW120: no memory for the detections of ", entries[e].Module, WKW120_NO_NUM);
        }
        for (l = 0; l < nSeen; ++l)
            if (wkEq(libs[l].Library, entries[e].Library)) break;
        if (l == nSeen) {
            libs[l].Library = entries[e].Library;
            libs[l].First = e;
            ++nSeen;
        }
        ++libs[l].Count;
    }
    nLib = nSeen;

    /* Each library loaded once, its private exports resolved. */
    for (l = 0; l < nLib; ++l) {
        unsigned long module = 0;
        rc = loader->Load(loader->Ctx, libs[l].Library, &module);
        if (rc != 0 || !module) {
            wkLogWrite(loader, "WKW120: load of ", libs[l].Library, rc ? rc : -1L);
            continue;
        }
        libs[l].Module = module;
        if (wkEq(libs[l].Library, WKW120_SUPPLEMENT)) {
            libs[l].CanSupply98 = (WKW120_CAN_SUPPLY98_FN)loader->Resolve(loader->Ctx, module,
                WKW120_CAN_SUPPLY98);
            if (wkReservationTables)
                WkW120VxdWithdrawReservations(loader, module, libs[l].CanSupply98);
        }
        /* An entry may have no initializer (0039, section 3.5); one named and
         * not exported fails the library. */
        libs[l].Initializer = entries[libs[l].First].Initialize ?
            loader->Resolve(loader->Ctx, module, entries[libs[l].First].Initialize) : (void *)0;
        if (wkEq(libs[l].Library, WKW120_SUPPLEMENT))
            libs[l].SetRegisteredLevel = (WKW120_SET_REGISTERED_LEVEL_FN)loader->Resolve(
                loader->Ctx, module, WKW120_SET_REGISTERED_LEVEL);
        else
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
        if (!libs[l].SetRegisteredLevel && wkEq(libs[l].Library, WKW120_SUPPLEMENT)) {
            wkLogWrite(loader, "WKW120: no WkW120SetRegisteredLevel in ", libs[l].Library, WKW120_NO_NUM);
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
        if (libs[l].SetRegistered || libs[l].SetRegisteredLevel) {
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
        if (libs[l].Module && libs[l].SetOptions)
            libs[l].SetOptions((unsigned long)forms);
    }

    /* Every listed name detected before any table is registered. A name with
     * no detector is never detected, and an option name only with the
     * option, so no time is spent on them without it (0042, section 4.3). */
    for (e = 0; e < count; ++e) {
        unsigned short k;
        int keepRanges = 1;
        if (!states[e].Present) continue;
        for (k = 0; k < entries[e].Count; ++k) {
            const WKW120_NAME *n = &entries[e].Names[k];
            int enabled = n->Flags & WKW120_FLAG_PLATFORM ? option : forms;
            if (n->Detect == 0) { states[e].Present[k] = 0; continue; }
            if ((n->Flags & WKW120_FLAG_OPTION) && !(n->Flags & WKW120_FLAG_HELD) && !enabled) {
                /* One line per name: a platform binding (inapplicable) or a
                 * supplement name not published at this option. */
                states[e].Present[k] = (n->Flags & WKW120_FLAG_PLATFORM) ? WK_INAPPLICABLE : 0;
                if ((n->Flags & WKW120_FLAG_PLATFORM) || wkEq(entries[e].Library, WKW120_SUPPLEMENT))
                    wkLogWrite(loader, "WKW120: refusing ", n->Name, WKW120_NO_NUM);
                continue;
            }
            {
                long d = loader->Detect(loader->Ctx, n->Detect);
                states[e].Present[k] = (unsigned char)(d < 0 ? WK_UNKNOWN : d != 0);
                if (((n->Flags & (WKW120_FLAG_HELD | WKW120_FLAG_NATIVE_WRAPPER)) && d <= 0) ||
                    ((n->Flags & WKW120_FLAG_REPLACE_NATIVE) && d < 0))
                    wkLogWrite(loader, "WKW120: refusing ", n->Name, WKW120_NO_NUM);
                if (!d && (n->Flags & WKW120_FLAG_HELD) && (n->Flags & WKW120_FLAG_REFUSED))
                    states[e].Present[k] = WK_INAPPLICABLE;
                if (!d && (n->Flags & WKW120_FLAG_PLATFORM) && !(n->Flags & WKW120_FLAG_HELD)) {
                    for (l = 0; l < nLib; ++l)
                        if (wkEq(libs[l].Library, entries[e].Library)) break;
                    if (l == nLib || !libs[l].Module || !libs[l].CanSupply98 ||
                        !libs[l].CanSupply98(n->Name)) {
                        states[e].Present[k] = n->Flags & WKW120_FLAG_REFUSED ? WK_INAPPLICABLE : WK_UNKNOWN;
                        wkLogWrite(loader, "WKW120: refusing unverified platform binding for ",
                            n->Name, WKW120_NO_NUM);
                    }
                }
                if (!d && (n->Flags & WKW120_FLAG_CX8)) {
                    typedef unsigned long (WKW120_STDCALL *HAS_CX8)(void);
                    HAS_CX8 hasCx8;
                    for (l = 0; l < nLib; ++l)
                        if (wkEq(libs[l].Library, entries[e].Library)) break;
                    hasCx8 = l < nLib && libs[l].Module ? (HAS_CX8)loader->Resolve(
                        loader->Ctx, libs[l].Module, "WkW120HasCx8") : (HAS_CX8)0;
                    if (!hasCx8 || !hasCx8()) states[e].Present[k] = WK_UNKNOWN;
                }
                if (!d && option == 2 && (n->Flags & WKW120_FLAG_DEVICE_EJECT)) {
                    typedef int (WK_CDECL *BIND_EJECT)(unsigned long module);
                    BIND_EJECT bind;
                    int available;
                    for (l = 0; l < nLib && !wkEq(libs[l].Library, entries[e].Library); ++l) ;
                    bind = l < nLib && libs[l].Module ? (BIND_EJECT)loader->Resolve(
                        loader->Ctx, libs[l].Module, WKW120_BIND_DEVICE_EJECT) : (BIND_EJECT)0;
                    available = bind ? bind(libs[l].Module) : -1;
                    if (available < 0) states[e].Present[k] = WK_UNKNOWN;
                    else if (!available) states[e].Present[k] = WK_INAPPLICABLE;
                }
            }
        }
        /* The system and supplement cannot mutate each other's range lists. */
        for (k = 0; k < entries[e].Count; ++k) {
            if ((entries[e].Names[k].Flags & WKW120_FLAG_RANGE) && states[e].Present[k]) {
                keepRanges = 0;
                break;
            }
        }
        if (!keepRanges) {
            for (k = 0; k < entries[e].Count; ++k) {
                const WKW120_NAME *n = &entries[e].Names[k];
                if ((n->Flags & WKW120_FLAG_RANGE) && !states[e].Present[k]) {
                    states[e].Present[k] = WK_UNKNOWN;
                    wkLogWrite(loader, "WKW120: refusing mixed range provider for ", n->Name, WKW120_NO_NUM);
                }
            }
        }
    }

    /* Publish one work-item layout. Keep the native queue and free
     * addresses for opaque items allocated before this table was installed. */
    if (option == 2) {
        typedef void (WKW120_STDCALL *SET_WORK_FAMILY)(void *, void *);
        SET_WORK_FAMILY set = (SET_WORK_FAMILY)0;
        void *queue = (void *)0, *release = (void *)0;
        for (e = 0; e < count; ++e) {
            unsigned short k;
            if (!wkEq(entries[e].Library, WKW120_SUPPLEMENT) || !states[e].Present) continue;
            for (k = 0; k < entries[e].Count; ++k) {
                const WKW120_NAME *name = &entries[e].Names[k];
                void *native;
                if (!(name->Flags & (WKW120_FLAG_WORK_QUEUE | WKW120_FLAG_WORK_ALLOC)) ||
                    states[e].Present[k] == 0) continue;
                if (states[e].Present[k] == WK_UNKNOWN) {
                    workItemsSafe = 0;
                    continue;
                }
                if (name->Flags & WKW120_FLAG_WORK_ALLOC) continue;
                native = loader->NativeAddress ? loader->NativeAddress(name->Detect) : (void *)0;
                if (!native) workItemsSafe = 0;
                else if (wkEq(name->Name, "IoFreeWorkItem")) release = native;
                else queue = native;
            }
        }
        if (queue || release) {
            for (l = 0; l < nLib && !wkEq(libs[l].Library, WKW120_SUPPLEMENT); ++l) ;
            if (l < nLib && libs[l].Module)
                set = (SET_WORK_FAMILY)loader->Resolve(loader->Ctx, libs[l].Module, "WkW120SetNativeWorkFamily");
            if (!set) workItemsSafe = 0;
        }
        if (workItemsSafe && set) set(queue, release);
        for (e = 0; e < count; ++e) {
            unsigned short k;
            if (!wkEq(entries[e].Library, WKW120_SUPPLEMENT) || !states[e].Present) continue;
            for (k = 0; k < entries[e].Count; ++k) {
                unsigned long flags = entries[e].Names[k].Flags;
                if (flags & (WKW120_FLAG_WORK_QUEUE | WKW120_FLAG_WORK_ALLOC))
                    states[e].Present[k] = workItemsSafe ? 0 : WK_UNKNOWN;
                else if (!workItemsSafe && (flags & WKW120_FLAG_WORK_EXTENDED))
                    states[e].Present[k] = WK_UNKNOWN;
            }
        }
        if (!workItemsSafe)
            wkLogWrite(loader, "WKW120: native work-item family could not be bound", (const char *)0, WKW120_NO_NUM);
    }

    {
        typedef unsigned long (WKW120_STDCALL *IS_FIRST_EDITION)(void);
        int firstEdition = 0, older = 0;
        for (l = 0; l < nLib; ++l) {
            IS_FIRST_EDITION is;
            if (!libs[l].Module || !wkEq(libs[l].Library, WKW120_SUPPLEMENT)) continue;
            is = (IS_FIRST_EDITION)loader->Resolve(loader->Ctx, libs[l].Module, "zWkW120IsFirstEdition");
            if (!is) older = 1;
            else if (is()) firstEdition = 1;
        }
        /* A supplement older than this VxD answers PsGetVersion with a
         * refusal unless the option is set: it is not published then. */
        for (e = 0; older && !option && e < count; ++e) {
            unsigned short k;
            if (!wkEq(entries[e].Library, WKW120_SUPPLEMENT) || !states[e].Present) continue;
            for (k = 0; k < entries[e].Count; ++k)
                if (wkEq(entries[e].Names[k].Name, "PsGetVersion"))
                    states[e].Present[k] = WK_UNKNOWN;
        }
        if (wkCheckSeNames(entries, states, count, option, firstEdition)) {
            typedef void (WKW120_STDCALL *SET_SE_LATER)(void);
            for (l = 0; l < nLib; ++l) {
                SET_SE_LATER setSeLater;
                if (!libs[l].Module || !wkEq(libs[l].Library, WKW120_SUPPLEMENT)) continue;
                setSeLater = (SET_SE_LATER)loader->Resolve(loader->Ctx, libs[l].Module, "WkW120SetSeLater");
                if (setSeLater) setSeLater();
            }
        }
    }

    /* The opted-in set is complete when, on the running system, every listed
     * name of the default and option sets detected absent is kept (none held
     * absent, 0042, section 4.6). The level name and the XP additions
     * are outside this gate (0063, section 4). */
    complete120 = complete600 = 1;
    for (e = 0; e < count; ++e) {
        unsigned short k;
        if (!wkEq(entries[e].Library, WKW120_SUPPLEMENT) || !wkActive(&entries[e], option)) continue;
        if (entries[e].Count && (entries[e].Names[0].Flags & WKW120_FLAG_THREAD_GROUP)) continue;
        if (entries[e].Count == 1 && (entries[e].Names[0].Flags & WKW120_FLAG_REPLACE)) continue;
        if (!states[e].Present) {
            if (entries[e].Count && (entries[e].Names[0].Flags & WKW120_FLAG_600)) complete600 = 0;
            else complete120 = 0;
            continue;
        }
        for (k = 0; k < entries[e].Count; ++k) {
            if (entries[e].Names[k].Flags & (WKW120_FLAG_LEVEL | WKW120_FLAG_XP_EXTRA)) continue;
            /* A refusal of record 0109 is refused at load, logged, and
             * outside the gate as the XP additions are (maintainers: "Level,
             * skip refused"); a question 502 hold still counts. */
            if ((entries[e].Names[k].Flags & (WKW120_FLAG_HELD | WKW120_FLAG_REFUSED)) ==
                (WKW120_FLAG_HELD | WKW120_FLAG_REFUSED)) continue;
            /* Unknown or absent needs a binding of our own (0042, 4.6). */
            if ((entries[e].Names[k].Flags & WKW120_FLAG_OPTION) && !option) continue;
            if (states[e].Present[k] == 1 || states[e].Present[k] == WK_INAPPLICABLE ||
                wkKept(&states[e], k, option)) continue;
            if (entries[e].Names[k].Flags & WKW120_FLAG_600) complete600 = 0;
            else complete120 = 0;
        }
    }

    if (option == 2 && !complete600) complete120 = 0;

    /* Each loaded library initialized after detection; a failure frees
     * it and its entries are not registered. */
    for (l = 0; l < nLib; ++l) {
        long status;
        if (!libs[l].Module) continue;
        if (!libs[l].Initializer) continue;
        status = ((WKW120_INITIALIZER)libs[l].Initializer)();
        if (status != WKW120_STATUS_SUCCESS) {
            wkLogWrite(loader, "WKW120: initializer of ", libs[l].Library, status);
            loader->FreeLibrary(loader->Ctx, libs[l].Module);
            libs[l].Module = 0;
        }
    }

    /* Ordinary tables are all or none per library, the withdrawable names
     * (reserved mappings) in a table of their own within each entry. The
     * final replacements are independent, with class and private aliases
     * set up first. */
    for (e = 0; e < count; ++e) {
        unsigned long kept = 0, reserved = 0;
        const WKW120_ENTRY *entry = &entries[e];
        int replace = entry->Count == 1 && (entry->Names[0].Flags & WKW120_FLAG_REPLACE);
        const char *label = replace ? entry->Names[0].Name : entry->Module;
        WKW120_ENTRY_STATE *es = &states[e];
        WKW120_LIB_STATE *lib;
        int thread = entry->Count && (entry->Names[0].Flags & WKW120_FLAG_THREAD_GROUP);
        if (replace && !replacing) {
            replacing = 1;
            if (loader->BeginReplacements) loader->BeginReplacements(loader->Ctx);
        }
        if (!wkActive(entry, option)) continue;
        for (l = 0; l < nLib; ++l)
            if (wkEq(libs[l].Library, entry->Library)) break;
        lib = &libs[l];
        if (!lib->Module || lib->Failed) continue;
        if (thread) {
            if (wkEq(entry->Library, WKW120_SUPPLEMENT))
                wkRegisterThreadGroup(loader, entry, &es->Ordinary, lib);
            continue;
        }
        if (!es->Present) {
            if (replace) wkLogWrite(loader, "WKW120: no memory for the table of ", label, WKW120_NO_NUM);
            /* No detections for this entry: nothing of it can be told
             * absent, so the library's registration stops here. */
            if (!replace) wkRollback(loader, entries, states, lib, e);
            continue;
        }
        for (i = 0; i < entry->Count; ++i) {
            if (!wkPublishName(es, i, option, forms)) continue;
            if (wkReservationName(entry, i)) ++reserved;
            else ++kept;
        }
        /* The version helpers use the opted-in tier for a complete set. */
        if (entry->Count == 1 && (entry->Names[0].Flags & WKW120_FLAG_LEVEL) && option && complete120)
            lib->Level = option == 2 ? 0x600 : 0x120;
        if (kept && !wkRegisterNames(loader, es, &es->Ordinary, lib->Module, kept, 0, label, replace,
                option, forms)) {
            if (!replace) wkRollback(loader, entries, states, lib, e);
            continue;
        }
        for (i = 0; i < entry->Count; ++i)
            if ((entry->Names[i].Flags & WKW120_FLAG_WORK_EXTENDED) &&
                wkKept(es, i, option)) lib->KeepWorkQueue = 1;
        if (reserved) {
            es->Reserved = (WKW120_RESERVATION_TABLE *)loader->Allocate(loader->Ctx, sizeof(*es->Reserved));
            if (!es->Reserved)
                wkLogWrite(loader, "WKW120: no memory for the table of ", entry->Module, WKW120_NO_NUM);
            if (!es->Reserved || !wkRegisterNames(loader, es, &es->Reserved->Exports,
                    lib->Module, reserved, 1, entry->Module, 0, option, forms)) {
                wkRollback(loader, entries, states, lib, (unsigned short)(e + 1));
                continue;
            }
            es->Reserved->Module = lib->Module;
        }
    }

    /* SetRegistered, once per initialized library, after all of its tables. */
    for (l = 0; l < nLib; ++l) {
        unsigned long at = 0;
        if (!libs[l].Module || !libs[l].Registered) continue;
        for (e = libs[l].First; e < count; ++e) {
            WKW120_ENTRY_STATE *es = &states[e];
            const WKW120_TABLE_STATE *table[2];
            unsigned group;
            if (!wkEq(entries[e].Library, libs[l].Library)) continue;
            table[0] = &es->Ordinary;
            table[1] = es->Reserved ? &es->Reserved->Exports : 0;
            for (group = 0; group < 2; ++group) {
                unsigned short k;
                if (!table[group] || !table[group]->Table || table[group]->Uncertain) continue;
                for (k = 0; k < table[group]->Kept; ++k) {
                    libs[l].Registered[at].Module = entries[e].Module;
                    libs[l].Registered[at].Name = table[group]->Names[k];
                    libs[l].Registered[at].Address = table[group]->Addresses[k];
                    ++at;
                }
            }
        }
        /* With no names registered, leave the tier uncommitted. The
         * library and its publication storage are freed below. */
        if (!at) continue;
        libs[l].RegisteredCount = at;
        if (libs[l].SetRegisteredLevel)
            libs[l].SetRegisteredLevel(libs[l].Registered, at, libs[l].Failed ? 0 : libs[l].Level);
        else
            libs[l].SetRegistered(libs[l].Registered, at);
    }

    /* What no registered table needs is given back: a library with no table
     * in is freed with its publication storage, the detections and the
     * bookkeeping go. The arrays a table points into and the publication of
     * a library with tables stay for the life of the system. */
    for (l = 0; l < nLib; ++l) {
        int any = 0;
        for (e = libs[l].First; e < count; ++e) {
            WKW120_ENTRY_STATE *es = &states[e];
            if (!wkEq(entries[e].Library, libs[l].Library)) continue;
            if (es->Ordinary.Table) any = 1;
            if (es->Reserved) {
                es->Reserved->Next = wkReservationTables;
                wkReservationTables = es->Reserved;
                any = 1;
            }
        }
        if (!libs[l].RegisteredCount)
            loader->Free(loader->Ctx, libs[l].Registered);
        if (!any && !libs[l].RetainThread && libs[l].Module)
            loader->FreeLibrary(loader->Ctx, libs[l].Module);
        if (libs[l].RegisteredCount && !libs[l].Failed && wkEq(libs[l].Library, WKW120_SUPPLEMENT))
            supplement = libs[l].Module;
    }
    for (e = 0; e < count; ++e) loader->Free(loader->Ctx, states[e].Present);
    loader->Free(loader->Ctx, states);
    loader->Free(loader->Ctx, libs);
    return supplement;
}

#include "wkw120cold.h"
#include "wkmoduleinfo.h"

/* A second library, published after the kernel names its imports need.
 * The arrays live as long as VXDLDR can refer to their tables. */
static const char *wkWdfNames[] = {
    "WdfLdrDiagnosticsValueByNameAsULONG", "WdfLdrQueryInterface",
    "WdfRegisterClassLibrary", "WdfRegisterLibrary", "WdfVersionBind",
    "WdfVersionBindClass", "WdfVersionUnbind", "WdfVersionUnbindClass"
};
#define WK_WDF_EXPORTS (sizeof(wkWdfNames) / sizeof(wkWdfNames[0]))

static struct {
    const WKW120_KMDF_LOADER *Platform;
    WKW120_LOG_PATH LogPath;
    const WKW120_KMDF_API *volatile Api;
    WKW120_KMDF_BRIDGE Bridge;
    char LoaderPath[WKW120_KMDF_PATH], FrameworkPath[WKW120_KMDF_PATH];
    unsigned long Loader, Framework, WdfTable, KernelTable;
    void *LoaderEntry, *LoaderDriver, *FrameworkDriver;
    WKW120_KMDF_IMAGE LoaderImage;
    const char *Names[WKW120_KMDF_MAX_NAMES];
    unsigned short Ordinals[WKW120_KMDF_MAX_NAMES], WdfOrdinals[WK_WDF_EXPORTS];
    void *Addresses[WKW120_KMDF_MAX_NAMES], *WdfAddresses[WK_WDF_EXPORTS];
    volatile long Busy, Ready, LoaderStarted;
    void *volatile LoaderOwner;
    int LoaderAttempted, FrameworkStarted;
    long LoaderStatus;
    volatile long ModuleCount, ExitLogged;
    int ColdSelected;
    WK_MODULE_INFORMATION Modules[2];
} wkKmdf;

#define WK_REFUSED_KEY 38
/* MAX_DEVICE_ID_LEN from Windows 98 DDK CONFIGMG.H, plus the NUL
 * (CONFIGMG_Get_Device_ID and Get_Device_ID_Size in the DDK help). */
#define WK_REFUSED_ID (200 + 1)
static struct {
    char Keys[16][WK_REFUSED_KEY];
    char Ids[16][WK_REFUSED_ID];
    unsigned Count;
    int Closed;
} wkKmdfRefused;

/* NTKERN's PELDR images have no resident headers and PELDR offers no
 * enumeration (Windows 98 DDK VXDLDR.H). Only our two images are known. */
static long WK_CDECL wkKmdfQueryModules(void *buffer, unsigned long size, unsigned long *returned)
{
    WK_MODULES *modules = buffer;
    unsigned long capacity = WkModuleInformationCapacity(size);
    unsigned int count, index;
    long status;
#ifdef _MSC_VER
    unsigned long flags = WkCcSaveDisable();
#endif
    count = (unsigned int)WK_LOAD(&wkKmdf.ModuleCount);
    status = WkModuleInformationBuffer(modules, size, count, returned);
    for (index = 0; modules && index < count && index < capacity; ++index)
        *WkModuleInformationAt(modules, index) = wkKmdf.Modules[index];
#ifdef _MSC_VER
    WkCcRestore(flags);
#endif
    return status;
}

#ifndef WKW120_TEST_HOOKS
static
#endif
void wkKmdfRecordModule(int framework, const char *path, const void *entry,
    const WKW120_KMDF_IMAGE *image)
{
    unsigned int base;
    long count;

    if (framework < 0 || framework >= 2) return;
    base = (unsigned int)((size_t)entry - image->EntryRva);
    WkModuleInformationEntry(&wkKmdf.Modules[framework], base, (unsigned int)image->Size,
        (unsigned int)framework, path);
    do {
        count = WK_LOAD(&wkKmdf.ModuleCount);
    } while (count < framework + 1 &&
        WK_CMPXCHG(&wkKmdf.ModuleCount, framework + 1, count) != count);
}

#if defined(_M_IX86) || defined(__i386__)
typedef char WK_KMDF_BRIDGE_X86_LAYOUT[
    (sizeof(WKW120_KMDF_API) == 24 && offsetof(WKW120_KMDF_API, Yield) == 20 &&
     sizeof(WKW120_KMDF_BRIDGE) == 36 && offsetof(WKW120_KMDF_BRIDGE, QueryValueTrace) == 32 &&
     sizeof(WKW120_KMDF_LOADER) == 24 && offsetof(WKW120_KMDF_LOADER, ColdContext) == 20) ? 1 : -1];
#endif

static unsigned wkKmdfFold(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

static int wkKmdfPathEqual(const char *a, const char *b)
{
    while (*a && wkKmdfFold((unsigned char)*a) == wkKmdfFold((unsigned char)*b)) {
        ++a;
        ++b;
    }
    return *a == *b;
}

/* The own route is the only one (record 0180, section 3.2). The active
 * build's folder is already checked and includes a trailing separator. */
int WK_CDECL WkW120KmdfPrepareOwn(const WKW120_KMDF_LOADER *platform, const char *folder,
    WKW120_LOG_PATH logPath, int coldSelected)
{
    char *p;
    if (!platform->LoadOwn) return 0;
    if (wkKmdf.Loader || wkKmdf.Framework || wkKmdf.KernelTable || wkKmdf.WdfTable) return 0;
    wkKmdf.LoaderAttempted = 0;
    WK_STORE(&wkKmdf.LoaderStarted, 0);
    wkKmdf.FrameworkStarted = 0;
    wkKmdf.ColdSelected = coldSelected;
    p = wkKmdf.LoaderPath;
    wkText(&p, folder);
    wkText(&p, "wdfldr.sys");
    *p = 0;
    p = wkKmdf.FrameworkPath;
    wkText(&p, folder);
    wkText(&p, "wdf01000.sys");
    *p = 0;
    wkKmdf.LogPath = logPath;
    wkKmdf.Platform = platform;
    return 1;
}

static void wkKmdfLogPath(const char *prefix, const char *path, const char *ringPath, long value)
{
    if (wkKmdf.LogPath) {
        char suffix[sizeof(value) * 3 + 3], *p = suffix;
        if (value != WKW120_NO_NUM) { *p++ = ' '; wkNum(&p, value); }
        *p = 0;
        wkKmdf.LogPath(prefix, path, ringPath, suffix);
    } else {
        wkLogWrite(wkKmdf.Platform->Loader, prefix, path, value);
    }
}

static void wkKmdfLogSlot(const char *prefix, const char *key, int slot, long value)
{
    char ring[sizeof("slot 15")], *p = ring;
    if (slot >= 0) {
        wkText(&p, "slot ");
        wkUnsigned(&p, slot);
    }
    *p = 0;
    wkKmdfLogPath(prefix, key, ring, value);
}

static void wkKmdfStatus(char **p, unsigned long status);

typedef struct {
    unsigned short Length, MaximumLength;
    const unsigned short *Buffer;
} WK_KMDF_UNICODE_STRING;

static const char *wkKmdfRefusedKey(const WK_KMDF_UNICODE_STRING *path, char *text)
{
    static const char machine[] = "\\Registry\\Machine\\";
    static const char classes[] = "System\\CurrentControlSet\\Services\\Class\\";
    const char *key, *p;
    unsigned i, chars;

    if (!path || !path->Buffer || (path->Length & 1) || path->Length > path->MaximumLength)
        return 0;
    chars = path->Length / 2;
    if (chars >= sizeof(machine) + sizeof(classes) + WK_REFUSED_KEY - 2) return 0;
    for (i = 0; i < chars; ++i) {
        unsigned c = path->Buffer[i];
        if (c < 0x20 || c > 0x7e) return 0;
        text[i] = (char)wkKmdfFold(c);
    }
    text[chars] = 0;
    p = text;
    if (*p == '\\') {
        for (i = 0; machine[i]; ++i)
            if ((unsigned char)*p++ != wkKmdfFold(machine[i])) return 0;
    }
    for (i = 0; classes[i]; ++i)
        if ((unsigned char)*p++ != wkKmdfFold(classes[i])) return 0;
    key = p;
    while (*p && *p != '\\') ++p;
    if (p == key || p - key > 32 || *p != '\\') return 0;
    for (++p, i = 0; i < 4; ++p, ++i)
        if (*p < '0' || *p > '9') return 0;
    return *p ? 0 : key;
}

static void wkKmdfRecordRefused(const WK_KMDF_UNICODE_STRING *path)
{
    char text[sizeof("\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\") +
              WK_REFUSED_KEY - 1];
    const char *key = wkKmdfRefusedKey(path, text);
    const char *message;
    unsigned i;
    int slot = -1;
#ifdef _MSC_VER
    unsigned long flags = WkCcSaveDisable();
#endif
    if (wkKmdfRefused.Closed) {
        message = "WKW120: KMDF refusal table closed";
    } else if (!key) {
        message = "WKW120: KMDF refusal has no valid driver key";
    } else {
        for (i = 0; i < wkKmdfRefused.Count; ++i)
            if (wkKmdfPathEqual(key, wkKmdfRefused.Keys[i])) break;
        if (i < wkKmdfRefused.Count) {
            slot = i;
            message = "WKW120: KMDF refusal already recorded";
        } else if (i == sizeof(wkKmdfRefused.Keys) / sizeof(wkKmdfRefused.Keys[0])) {
            message = "WKW120: KMDF refusal table full";
        } else {
            char *p = wkKmdfRefused.Keys[wkKmdfRefused.Count++];
            wkText(&p, key);
            *p = 0;
            slot = i;
            message = "WKW120: KMDF refusal recorded";
        }
    }
#ifdef _MSC_VER
    WkCcRestore(flags);
#endif
    if (key) {
        char prefix[48], *p = prefix;
        wkText(&p, message);
        *p++ = ' ';
        *p = 0;
        wkKmdfLogSlot(prefix, key, slot, WKW120_NO_NUM);
    } else {
        wkLogWrite(wkKmdf.Platform->Loader, message, 0, WKW120_NO_NUM);
    }
}

/* Windows 98 DDK inc/win98/CONFIGMG.H. Read_Registry_Value takes the
 * expected type by value. REG_SZ is 1 (Windows 98 DDK inc/win98/VMM.H). */
#define WK_CM_NO_NODE 0x0dUL
#define WK_CM_BUFFER_SMALL 0x1aUL
#define WK_CM_NO_VALUE 0x25UL
#define WK_CM_WRONG_TYPE 0x26UL
#define WK_CM_HARDWARE 0UL
#define WK_CM_READY 0UL
#define WK_CM_DEVLOADER_FAILED 2UL
#define WK_DN_STARTED 0x00000008UL
#define WK_DN_HAS_PROBLEM 0x00000400UL
#define WK_DN_WILL_BE_REMOVED 0x00040000UL

enum { WK_CM_UNKNOWN = -1, WK_CM_NO_MATCH, WK_CM_MATCH };

static int wkKmdfNodeMatches(const WKW120_CM *cm, unsigned long node, const char *key)
{
    char value[WK_REFUSED_KEY];
    unsigned long bytes = sizeof(value), length = 0, i;
    unsigned long rc = cm->ReadValue(node, 0, "Driver", 1, value, &bytes, WK_CM_HARDWARE);

    if (rc == WK_CM_NO_VALUE || rc == WK_CM_BUFFER_SMALL || rc == WK_CM_WRONG_TYPE)
        return WK_CM_NO_MATCH;
    if (rc) return WK_CM_UNKNOWN;
    while (key[length]) ++length;
    if (bytes != length + 1) return WK_CM_NO_MATCH;
    for (i = 0; i < bytes; ++i)
        if (wkKmdfFold((unsigned char)value[i]) != (unsigned char)key[i]) return WK_CM_NO_MATCH;
    return WK_CM_MATCH;
}

static void wkKmdfRetryNode(const WKW120_CM *cm, unsigned long node, const char *key, unsigned slot)
{
    char line[112], *p = line;
    unsigned long status = 0, problem = 0, setup, rc;
    int ready;

    rc = cm->Status(&status, &problem, node, 0);
    if (rc) {
        wkKmdfLogSlot("WKW120: KMDF retry status failed for ", key, slot, (long)rc);
        return;
    }
    ready = (status & WK_DN_HAS_PROBLEM) && problem == WK_CM_DEVLOADER_FAILED &&
        !(status & (WK_DN_STARTED | WK_DN_WILL_BE_REMOVED));
    wkText(&p, ready ? "WKW120: KMDF retrying status " : "WKW120: KMDF retry skipped, status ");
    wkKmdfStatus(&p, status);
    wkText(&p, " problem ");
    wkUnsigned(&p, problem);
    wkText(&p, " for ");
    *p = 0;
    wkKmdfLogSlot(line, key, slot, WKW120_NO_NUM);
    if (!ready) return;

    if (wkKmdfNodeMatches(cm, node, key) != WK_CM_MATCH) {
        wkKmdfLogSlot("WKW120: KMDF retry Driver changed or unreadable for ", key, slot, WKW120_NO_NUM);
        return;
    }
    setup = cm->Setup(node, WK_CM_READY);
    p = line;
    wkText(&p, "WKW120: KMDF retry returned ");
    wkKmdfStatus(&p, setup);
    /* Setup can remove the node or let Configuration Manager reuse its handle. */
    rc = cm->Locate(&node, wkKmdfRefused.Ids[slot], 0);
    if (rc == WK_CM_NO_NODE) {
        wkText(&p, ", node gone");
        goto logSlot;
    }
    if (rc) {
        wkText(&p, ", node lookup failed ");
        wkKmdfStatus(&p, rc);
        goto logSlot;
    }
    if (wkKmdfNodeMatches(cm, node, key) != WK_CM_MATCH) {
        wkText(&p, ", Driver changed or unreadable");
        goto logSlot;
    }
    rc = cm->Status(&status, &problem, node, 0);
    if (rc) {
        wkText(&p, ", status read failed ");
        wkKmdfStatus(&p, rc);
    } else {
        wkText(&p, ", status ");
        wkKmdfStatus(&p, status);
        wkText(&p, " problem ");
        wkUnsigned(&p, problem);
    }
    wkText(&p, " for ");
    *p = 0;
    wkKmdfLogSlot(line, key, slot, WKW120_NO_NUM);
    return;

logSlot:
    wkText(&p, " for slot ");
    wkUnsigned(&p, slot);
    *p = 0;
    wkLogWrite(wkKmdf.Platform->Loader, line, 0, WKW120_NO_NUM);
}

static unsigned long wkKmdfFindNode(const WKW120_CM *cm, unsigned slot)
{
    const char *key = wkKmdfRefused.Keys[slot];
    unsigned long root = 0, node, next, parent = 0, reported, match = 0, rc;
    unsigned depth = 0, visited = 0;

    rc = cm->Locate(&root, 0, 0);
    if (rc == WK_CM_NO_NODE) goto unmatched;
    if (rc || !root) goto invalid;
    node = root;
    for (;;) {
        int result;
        if (++visited > 4096) {
            wkKmdfLogSlot("WKW120: KMDF retry tree limit for ", key, slot, (long)visited);
            return 0;
        }
        result = wkKmdfNodeMatches(cm, node, key);
        if (result == WK_CM_UNKNOWN) {
            unsigned long status = 0, problem = 0;
            rc = cm->Status(&status, &problem, node, 0);
            if (rc) {
                wkKmdfLogSlot("WKW120: KMDF retry Driver and status unreadable for ",
                              key, slot, (long)rc);
                return 0;
            }
            if ((status & WK_DN_HAS_PROBLEM) && problem == WK_CM_DEVLOADER_FAILED) {
                wkKmdfLogSlot("WKW120: KMDF retry Driver unreadable at problem 2 for ",
                              key, slot, WKW120_NO_NUM);
                return 0;
            }
        } else if (result == WK_CM_MATCH) {
            if (match) {
                wkKmdfLogSlot("WKW120: KMDF retry found two nodes for ", key, slot, WKW120_NO_NUM);
                return 0;
            }
            match = node;
        }
        next = 0;
        rc = cm->Child(&next, node, 0);
        if (rc == WK_CM_NO_NODE) {
            /* Climb until a sibling remains. The descent bounds this climb
             * even if the parent links change while the tree is read. */
            while (depth) {
                next = 0;
                rc = cm->Sibling(&next, node, 0);
                if (rc != WK_CM_NO_NODE) break;
                node = parent;
                if (--depth) {
                    parent = 0;
                    rc = cm->Parent(&parent, node, 0);
                    if (rc || !parent || (parent == root) != (depth == 1)) goto invalid;
                }
            }
            if (!depth) break;
        } else {
            parent = node;
            ++depth;
        }
        if (rc || !next || next == root || next == node || next == parent) goto invalid;
        reported = 0;
        rc = cm->Parent(&reported, next, 0);
        if (rc || reported != parent) goto invalid;
        node = next;
    }
    if (match) return match;
unmatched:
    wkKmdfLogSlot("WKW120: KMDF retry found no node for ", key, slot, WKW120_NO_NUM);
    return 0;
invalid:
    wkKmdfLogSlot("WKW120: KMDF retry tree invalid for ", key, slot, (long)rc);
    return 0;
}

static int wkKmdfReadId(const WKW120_CM *cm, unsigned long node, char *id)
{
    unsigned i;

    if (cm->Id(node, id, WK_REFUSED_ID, 0) || !id[0]) return 0;
    for (i = 1; i < WK_REFUSED_ID; ++i)
        if (!id[i]) return 1;
    return 0;
}

static int wkKmdfSameNode(const WKW120_CM *cm, unsigned long node, unsigned slot)
{
    char id[WK_REFUSED_ID];
    return wkKmdfReadId(cm, node, id) && wkKmdfPathEqual(id, wkKmdfRefused.Ids[slot]);
}

void WK_CDECL WkW120KmdfStartRefused(const WKW120_CM *cm, int enabled)
{
    unsigned i, count;
#ifdef _MSC_VER
    unsigned long flags = WkCcSaveDisable();
#endif
    count = wkKmdfRefused.Closed ? 0 : wkKmdfRefused.Count;
    wkKmdfRefused.Closed = 1;
#ifdef _MSC_VER
    WkCcRestore(flags);
#endif
    if (!count) return;
    if (!enabled) {
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF retry switched off", 0, WKW120_NO_NUM);
        return;
    }
    if (!wkKmdf.Platform->ColdContext || wkKmdf.Platform->ColdContext() != WK_COLD_USE_PELDR) {
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF retry IFSMgr not ready", 0, WKW120_NO_NUM);
        return;
    }
    /* Capture every identity before Setup can change the tree. */
    for (i = 0; i < count; ++i) {
        unsigned long node = wkKmdfFindNode(cm, i);
        char *id = wkKmdfRefused.Ids[i];
        id[0] = 0;
        if (node && !wkKmdfReadId(cm, node, id)) {
            id[0] = 0;
            wkKmdfLogSlot("WKW120: KMDF retry device ID unreadable for ",
                          wkKmdfRefused.Keys[i], i, WKW120_NO_NUM);
        }
    }
    for (i = 0; i < count; ++i) {
        unsigned long node;
        if (!wkKmdfRefused.Ids[i][0]) continue;
        node = wkKmdfFindNode(cm, i);
        if (!node) continue;
        if (!wkKmdfSameNode(cm, node, i)) {
            wkKmdfLogSlot("WKW120: KMDF retry device ID changed or unreadable for ",
                          wkKmdfRefused.Keys[i], i, WKW120_NO_NUM);
            continue;
        }
        wkKmdfRetryNode(cm, node, wkKmdfRefused.Keys[i], i);
    }
}

static int wkKmdfRemove(unsigned long *table);
/* An IofCallDriver table PELDR would not remove, tried again at each later
 * service call (each client's bind of Wdf01000 makes one). */
static unsigned long wkKmdfCallLeft;

/* wdf01000.sys takes the supplement's IofCallDriver (wkw120kmdfusb.c): a
 * table registered only while PELDR binds that image, so that no other
 * image is bound to it (the last table registered wins, 0039, section 3.6;
 * 0084, section 3.4). Without it the framework binds the system's form. */
static void wkKmdfOpenCallWindow(unsigned long *table)
{
    static const char *names[] = { "IofCallDriver" };
    static const unsigned short ordinals[] = { 0 };
    static void *addresses[1];
    const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
    long rc;
    *table = 0;
    addresses[0] = wkKmdf.Api ? wkKmdf.Api->Lookup("IofCallDriver") : 0;
    if (!addresses[0]) {
        wkLogWrite(loader, "WKW120: KMDF IofCallDriver form not found", 0, WKW120_NO_NUM);
        return;
    }
    rc = loader->AddTable(loader->Ctx, table, "ntoskrnl.exe", 1, 1, 1, names, ordinals, addresses);
    wkLogWrite(loader, "WKW120: KMDF IofCallDriver table registration returned", 0, rc);
    if (rc) *table = 0;
}

/* The points of the log that survives a hang (record 0198, section 4.1) round
 * a load and an unload of the pair: set only with that log on. */
void (WK_CDECL *WkW120KmdfPoint)(const char *line) = 0;

static void wkKmdfPoint(const char *line)
{
    if (WkW120KmdfPoint) WkW120KmdfPoint(line);
}

static long wkKmdfMap(int framework, const char *path, WKW120_KMDF_IMAGE *image, unsigned long *module,
    void **entry)
{
    unsigned long callTable = 0;
    long rc;
    /* A table left from an earlier load still gives the framework the
     * form; a second is not registered, so that one handle is kept. */
    if (framework && !wkKmdfCallLeft) wkKmdfOpenCallWindow(&callTable);
    wkKmdfLogPath("WKW120: KMDF PELDR load start ", path, 0, WKW120_NO_NUM);
    rc = wkKmdf.Platform->LoadOwn(framework, path, module);
    wkKmdfLogPath("WKW120: KMDF PELDR load returned ", path, 0, rc);
    /* A table that cannot be removed stays until a later try: it is logged,
     * and meanwhile its form passes every other request on unchanged. */
    if (!wkKmdfRemove(&callTable)) wkKmdfCallLeft = callTable;
    if (rc) return rc;
    if (!*module) return WKW120_KMDF_BAD_IMAGE;
    wkKmdfLogPath("WKW120: KMDF entry lookup start ", path, 0, WKW120_NO_NUM);
    *entry = wkKmdf.Platform->Entry(*module);
    wkKmdfLogPath("WKW120: KMDF entry lookup returned ", path, 0,
               *entry ? 0 : WKW120_KMDF_BAD_IMAGE);
    if (!*entry) return WKW120_KMDF_BAD_IMAGE;
    /* PELDR discards the headers. Validate the range using the active
     * build's recorded header values and the layout read from its file. */
    wkKmdfLogPath("WKW120: KMDF image check start ", path, 0, WKW120_NO_NUM);
    rc = wkKmdf.Platform->ValidateImage(framework, path, *entry, image);
    wkKmdfLogPath("WKW120: KMDF image check returned ", path, 0, rc);
    return rc;
}

static void WK_CDECL wkKmdfEntryTrace(int framework, int entering, long status,
    unsigned long count, unsigned long flags)
{
    const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
    char line[80];
    char *p = line;

    if (entering == 2) {
        loader->Log(loader->Ctx, "WKW120: KMDF IoRequestDeviceEject: no eject on this system");
        return;
    }
    wkLogWrite(loader,
               framework ? "WKW120: KMDF wdf01000.sys" : "WKW120: KMDF wdfldr.sys",
               entering ? " DriverEntry start" : " DriverEntry returned",
               entering ? WKW120_NO_NUM : status);
    wkText(&p, "WKW120: KMDF driver object count ");
    wkKmdfStatus(&p, count);
    wkText(&p, " flags ");
    wkKmdfStatus(&p, flags);
    *p = 0;
    loader->Log(loader->Ctx, line);
}

static int wkKmdfStopDriver(void **driver)
{
    long rc;

    if (!*driver) return 1;
    rc = wkKmdf.Api->Stop(*driver);
    if (rc) {
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF driver still in use", 0, rc);
        return 0;
    }
    *driver = 0;
    return 1;
}

static int wkKmdfRelease(unsigned long *module, void **driver, int index);

static long wkKmdfLoadLoader(const char **missing)
{
    const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
    unsigned i;
    long rc = wkKmdfMap(0, wkKmdf.LoaderPath, &wkKmdf.LoaderImage, &wkKmdf.Loader,
                        &wkKmdf.LoaderEntry);
    if (rc) return rc;
    for (i = 0; i < WK_WDF_EXPORTS; ++i) {
        wkLogWrite(loader, "WKW120: KMDF export lookup start ", wkWdfNames[i], WKW120_NO_NUM);
        wkKmdf.WdfAddresses[i] = loader->Resolve(loader->Ctx, wkKmdf.Loader, wkWdfNames[i]);
        rc = wkKmdf.WdfAddresses[i] ? 0 : WKW120_KMDF_BAD_IMAGE;
        wkLogWrite(loader, "WKW120: KMDF export lookup returned ", wkWdfNames[i], rc);
        if (rc) {
            *missing = wkWdfNames[i];
            return rc;
        }
    }
    return 0;
}

static long wkKmdfEnsureLoader(unsigned index, int *refused)
{
    const WKW120_LOADER *loader;
    const WKW120_KMDF_API *api;
    long rc = WKW120_KMDF_UNSUPPORTED;

    if (refused) *refused = 0;
    for (;;) {
        /* Only a started loader has callable exports. Wdf01000 can call
         * WdfRegisterLibrary with the service holding Busy. */
        if (WK_LOAD(&wkKmdf.LoaderStarted)) return 0;
        if (!WK_LOAD(&wkKmdf.Ready)) return rc;
        if (WK_CMPXCHG(&wkKmdf.Busy, 1, 0) == 0) break;
        api = WK_LOAD_PTR(&wkKmdf.Api);
        if (!api || !api->AtPassive()) return rc;
        /* A call back from DriverEntry cannot wait for its own start. */
        if (api->CurrentThread() == WK_LOAD_PTR(&wkKmdf.LoaderOwner)) return rc;
        api->Yield();
    }
    if (WK_LOAD(&wkKmdf.Ready)) {
        loader = wkKmdf.Platform->Loader;
        api = wkKmdf.Api;
        if (WK_LOAD(&wkKmdf.LoaderStarted)) {
            rc = 0;
        } else if (!api->AtPassive()) {
            wkLogWrite(loader, "WKW120: KMDF loader start requires passive level", 0, rc);
        } else if (wkKmdf.ColdSelected &&
                   (!wkKmdf.Platform->ColdContext ||
                    wkKmdf.Platform->ColdContext() != WK_COLD_USE_PELDR)) {
            /* Leave the start available for requests made after IFSMgr is ready. */
            rc = WK_COLD_UNABLE;
            if (refused) *refused = 1;
        } else if (wkKmdf.LoaderAttempted) {
            rc = wkKmdf.LoaderStatus;
        } else {
            (void)WK_XCHG_PTR(&wkKmdf.LoaderOwner, api->CurrentThread());
            wkKmdfPoint("WKW120: hang log point: KMDF load of wdfldr.sys\r\n");
            rc = 0;
            {
                const char *missing = 0;
                rc = wkKmdfLoadLoader(&missing);
                if (rc) (void)wkKmdfRelease(&wkKmdf.Loader, &wkKmdf.LoaderDriver, 0);
                else wkKmdfRecordModule(0, wkKmdf.LoaderPath, wkKmdf.LoaderEntry, &wkKmdf.LoaderImage);
            }
            if (!rc) {
                wkLogWrite(loader, "WKW120: KMDF deferred loader start for ",
                           wkWdfNames[index], WKW120_NO_NUM);
                rc = api->Start(wkKmdf.LoaderEntry, &wkKmdf.LoaderImage,
                                WKW120_KMDF_START_OWN,
                                &wkKmdf.LoaderDriver, wkKmdfEntryTrace);
                wkLogWrite(loader, "WKW120: KMDF deferred loader returned", 0, rc);
                if (rc) wkKmdfStopDriver(&wkKmdf.LoaderDriver);
                else WK_STORE(&wkKmdf.LoaderStarted, 1);
            }
            /* IFSMgr starts after this VxD. A later passive call can retry
             * a load refused before IFSMgr's Device_Init. */
            wkKmdf.LoaderAttempted = rc != WKW120_KMDF_NOT_READY || wkKmdf.Loader != 0;
            wkKmdf.LoaderStatus = rc;
            wkKmdfPoint("WKW120: hang log point: KMDF load of wdfldr.sys done\r\n");
            (void)WK_XCHG_PTR(&wkKmdf.LoaderOwner, 0);
        }
    }
    WK_STORE(&wkKmdf.Busy, 0);
    return rc;
}

#ifdef WKW120_TEST_HOOKS
unsigned wkKmdfTestResolvedExports(void)
{
    unsigned i, count = 0;
    for (i = 0; i < WK_WDF_EXPORTS; ++i)
        if (wkKmdf.WdfAddresses[i]) ++count;
    return count;
}

void wkKmdfTestHoldBusy(void *owner, int clearReady)
{
    (void)WK_XCHG_PTR(&wkKmdf.LoaderOwner, owner);
    WK_STORE(&wkKmdf.Busy, owner != 0);
    if (clearReady) WK_STORE(&wkKmdf.Ready, 0);
}
#endif

/* WDK 7.1 wdfldr.lib supplies the four bind/unbind stdcall sizes.
 * WDFLDR.SYS 1.9.7600.16385 has ret 8 for diagnostics, ret 4 for query
 * interface and ret 12 for each register export. */
typedef long (WKW120_STDCALL *WK_WDF_CALL1)(void *);
typedef long (WKW120_STDCALL *WK_WDF_CALL2)(void *, void *);
typedef long (WKW120_STDCALL *WK_WDF_CALL3)(void *, void *, void *);
typedef long (WKW120_STDCALL *WK_WDF_CALL4)(void *, void *, void *, void **);

static long WKW120_STDCALL wkWdfDiagnostics(void *name, void *value)
{
    long rc = wkKmdfEnsureLoader(0, 0);
    return rc ? rc : ((WK_WDF_CALL2)wkKmdf.WdfAddresses[0])(name, value);
}

static long WKW120_STDCALL wkWdfQueryInterface(void *request)
{
    long rc = wkKmdfEnsureLoader(1, 0);
    return rc ? rc : ((WK_WDF_CALL1)wkKmdf.WdfAddresses[1])(request);
}

static long WKW120_STDCALL wkWdfRegisterClass(void *info, void *path, void *bind)
{
    long rc = wkKmdfEnsureLoader(2, 0);
    if (rc) return rc;
    rc = ((WK_WDF_CALL3)wkKmdf.WdfAddresses[2])(info, path, bind);
    if (wkKmdf.Platform)
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF WdfRegisterClassLibrary returned", 0, rc);
    return rc;
}

static long WKW120_STDCALL wkWdfRegister(void *info, void *path, void *bind)
{
    long rc = wkKmdfEnsureLoader(3, 0);
    if (rc) return rc;
    rc = ((WK_WDF_CALL3)wkKmdf.WdfAddresses[3])(info, path, bind);
    if (wkKmdf.Platform)
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF WdfRegisterLibrary returned", 0, rc);
    return rc;
}

static long WKW120_STDCALL wkWdfBind(void *driver, void *path, void *bind, void **globals)
{
    int refused;
    long rc = wkKmdfEnsureLoader(4, &refused);
    if (refused && globals) *globals = 0;
    if (rc && !refused) return rc;
    if (!rc) rc = ((WK_WDF_CALL4)wkKmdf.WdfAddresses[4])(driver, path, bind, globals);
    if (wkKmdf.Platform)
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF WdfVersionBind returned", 0, rc);
    if (refused) wkKmdfRecordRefused(path);
    return rc;
}

static long WKW120_STDCALL wkWdfBindClass(void *bind, void *classBind, void *globals)
{
    long rc = wkKmdfEnsureLoader(5, 0);
    if (rc) return rc;
    rc = ((WK_WDF_CALL3)wkKmdf.WdfAddresses[5])(bind, classBind, globals);
    if (wkKmdf.Platform)
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF WdfVersionBindClass returned", 0, rc);
    return rc;
}

static long WKW120_STDCALL wkWdfUnbind(void *path, void *bind, void *globals)
{
    long rc = wkKmdfEnsureLoader(6, 0);
    return rc ? rc : ((WK_WDF_CALL3)wkKmdf.WdfAddresses[6])(path, bind, globals);
}

static long WKW120_STDCALL wkWdfUnbindClass(void *bind, void *classBind, void *globals)
{
    long rc = wkKmdfEnsureLoader(7, 0);
    return rc ? rc : ((WK_WDF_CALL3)wkKmdf.WdfAddresses[7])(bind, classBind, globals);
}

static void *wkWdfThunks[WK_WDF_EXPORTS] = {
    (void *)wkWdfDiagnostics, (void *)wkWdfQueryInterface, (void *)wkWdfRegisterClass,
    (void *)wkWdfRegister, (void *)wkWdfBind, (void *)wkWdfBindClass,
    (void *)wkWdfUnbind, (void *)wkWdfUnbindClass
};

static int wkKmdfUnload(unsigned long *module, void **driver, int index)
{
    const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
    long rc, count;
    unsigned i;
    if (!wkKmdfStopDriver(driver)) return 0;
    if (!*module) return 1;
    /* The own route can still publish its thunks after an export lookup
     * fails. Clear any targets from this image before PELDR unmaps it. */
    if (index == 0) {
        for (i = 0; i < WK_WDF_EXPORTS; ++i) wkKmdf.WdfAddresses[i] = 0;
    }
    count = WK_LOAD(&wkKmdf.ModuleCount);
    if (count > index) WK_STORE(&wkKmdf.ModuleCount, index);
    rc = loader->FreeLibrary(loader->Ctx, *module);
    if (rc) {
        WK_STORE(&wkKmdf.ModuleCount, count);
        wkLogWrite(loader, "WKW120: KMDF module release", 0, rc);
        return 0;
    }
    *module = 0;
    return 1;
}

static int wkKmdfRelease(unsigned long *module, void **driver, int index)
{
    int released, loaded = *driver || *module;
    if (loaded) wkKmdfPoint("WKW120: hang log point: KMDF unload\r\n");
    released = wkKmdfUnload(module, driver, index);
    if (loaded) wkKmdfPoint("WKW120: hang log point: KMDF unload done\r\n");
    return released;
}

static long WK_CDECL wkKmdfService(int unload)
{
    WKW120_KMDF_IMAGE image;
    long rc = WKW120_KMDF_NOT_FOUND;
    if (unload == WKW120_KMDF_REJECT_SERVICE) {
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF service does not match the boot route", 0,
                   WKW120_KMDF_UNSUPPORTED);
        return WKW120_KMDF_UNSUPPORTED;
    }
    if (WK_CMPXCHG(&wkKmdf.Busy, 1, 0) != 0)
        return WKW120_KMDF_UNSUPPORTED;
    if (wkKmdfCallLeft) (void)wkKmdfRemove(&wkKmdfCallLeft);
    if (!WK_LOAD(&wkKmdf.Ready) || !WK_LOAD(&wkKmdf.LoaderStarted)) {
        rc = WKW120_KMDF_UNSUPPORTED;
    } else if (wkKmdf.FrameworkStarted) {
        /* The bridge cannot establish that all native references have drained. */
        rc = unload ? WKW120_KMDF_CANNOT_UNLOAD : WKW120_KMDF_ALREADY_LOADED;
    } else if (!unload && !wkKmdf.Framework) {
        const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
        void *entry;
        wkLogWrite(loader, "WKW120: KMDF WkWdf01000 service start", 0, WKW120_NO_NUM);
        wkKmdfPoint("WKW120: hang log point: KMDF load of wdf01000.sys\r\n");
        rc = wkKmdfMap(1, wkKmdf.FrameworkPath, &image, &wkKmdf.Framework, &entry);
        if (!rc) rc = wkKmdf.Api->Start(entry, &image,
            WKW120_KMDF_START_FRAMEWORK | WKW120_KMDF_START_OWN,
            &wkKmdf.FrameworkDriver, wkKmdfEntryTrace);
        wkLogWrite(loader, "WKW120: KMDF wdf01000 service start returned", 0, rc);
        if (rc) wkKmdfRelease(&wkKmdf.Framework, &wkKmdf.FrameworkDriver, 1);
        else {
            wkKmdfRecordModule(1, wkKmdf.FrameworkPath, entry, &image);
            wkKmdf.FrameworkStarted = 1;
        }
        wkKmdfPoint("WKW120: hang log point: KMDF load of wdf01000.sys done\r\n");
    }
    WK_STORE(&wkKmdf.Busy, 0);
    return rc;
}

static int wkKmdfRemove(unsigned long *table)
{
    const WKW120_LOADER *loader = wkKmdf.Platform->Loader;
    long rc;
    if (!*table) return 1;
    rc = loader->RemoveTable(loader->Ctx, *table);
    if (rc) {
        wkLogWrite(loader, "WKW120: KMDF table removal", 0, rc);
        return 0;
    }
    *table = 0;
    return 1;
}

static void wkKmdfRollbackPublication(void)
{
    WK_STORE(&wkKmdf.Ready, 0);
    if (!wkKmdfRelease(&wkKmdf.Framework, &wkKmdf.FrameworkDriver, 1) ||
        !wkKmdfRemove(&wkKmdf.WdfTable)) return;
    WK_STORE(&wkKmdf.LoaderStarted, 0);
    if (wkKmdfRelease(&wkKmdf.Loader, &wkKmdf.LoaderDriver, 0) &&
        wkKmdfRemove(&wkKmdf.KernelTable) && wkKmdf.Api) {
        WK_STORE(&wkKmdf.Bridge.Count, 0);
        wkKmdf.Bridge.NativeRemoveLockRelease = 0;
        (void)WK_XCHG_PTR(&wkKmdf.Api, 0);
    }
}

static void wkKmdfStatus(char **p, unsigned long status)
{
    static const char digits[] = "0123456789ABCDEF";
    int shift;
    wkText(p, "0x");
    for (shift = 28; shift >= 0; shift -= 4) *(*p)++ = digits[(status >> shift) & 15];
}

static void WK_CDECL wkKmdfQueryValueTrace(long native, unsigned long length, long answered)
{
    const WKW120_KMDF_LOADER *platform = wkKmdf.Platform;
    char line[96];
    char *p = line;
    if (!platform) return;
    wkText(&p, "WKW120: KMDF ZwQueryValueKey probe native ");
    wkKmdfStatus(&p, (unsigned long)native);
    wkText(&p, " length ");
    wkUnsigned(&p, length);
    wkText(&p, " answered ");
    wkKmdfStatus(&p, (unsigned long)answered);
    *p = 0;
    platform->Loader->Log(platform->Loader->Ctx, line);
}

void WK_CDECL WkW120KmdfPublish(unsigned long supplement, unsigned long level,
    const WKW120_NAME *names, unsigned short count)
{
    const WKW120_LOADER *loader;
    unsigned i, kept = 0;
    WKW120_SET_REGISTERED_LEVEL_FN setRegistered;
    long rc = -1;
    const char *step = "the supplement's registration setter", *name = 0;
    if (!wkKmdf.Platform) return;          /* KMDF off: nothing to log through */
    loader = wkKmdf.Platform->Loader;
    /* Each refusal names itself: the run hands back no supplement when the
     * library's registration stopped (a listed name it does not export, for
     * example a WKW120.SYS from another build than the VxD). */
    if (!supplement) {
        wkLogWrite(loader, "WKW120: KMDF publication skipped: no registered supplement", 0, WKW120_NO_NUM);
        return;
    }
    if (count > WKW120_KMDF_MAX_NAMES) {
        wkLogWrite(loader, "WKW120: KMDF publication skipped: too many kernel names", 0, (long)count);
        return;
    }
    if (wkKmdf.KernelTable || wkKmdf.Loader) {
        wkLogWrite(loader, "WKW120: KMDF publication skipped: already published", 0, WKW120_NO_NUM);
        return;
    }
    /* The supplement exports only the level form; the reserved count
     * carries the bridge, the level argument is not read for it. */
    setRegistered = (WKW120_SET_REGISTERED_LEVEL_FN)loader->Resolve(loader->Ctx, supplement,
        WKW120_SET_REGISTERED_LEVEL);
    if (!setRegistered) goto failed;
    wkKmdf.Bridge.Service = wkKmdfService;
    wkKmdf.Bridge.Level = level | WKW120_KMDF_OWN_OFFER;
    wkKmdf.Bridge.Names = wkKmdf.Names;
    wkKmdf.Bridge.Addresses = wkKmdf.Addresses;
    wkKmdf.Bridge.Api = 0;
    wkKmdf.Bridge.NativeRemoveLockRelease = 0;
    wkKmdf.Bridge.QueryModules = wkKmdfQueryModules;
    wkKmdf.Bridge.QueryValueTrace = wkKmdfQueryValueTrace;
    setRegistered((const WKW120_REGISTERED *)&wkKmdf.Bridge, WKW120_KMDF_REGISTERED, 0);
    (void)WK_XCHG_PTR(&wkKmdf.Api, wkKmdf.Bridge.Api);
    step = "the supplement's KMDF interface";
    if (!wkKmdf.Api || !wkKmdf.Api->AtPassive || !wkKmdf.Api->CurrentThread ||
        !wkKmdf.Api->Yield) goto failed;
    step = "the own KMDF bridge interface";
    if (!(wkKmdf.Bridge.Level & WKW120_KMDF_OWN_ACCEPTED)) {
        wkKmdf.Bridge.Level = level;
        goto failed;
    }
    for (i = 0; i < count; ++i) {
        long detected = names[i].Detect ? loader->Detect(loader->Ctx, names[i].Detect) : 0;
        name = names[i].Name;
        step = "detection of ";
        if (detected < 0) goto failed;
        if (detected) continue;
        if (wkEq(names[i].Name, "IoReleaseRemoveLockAndWaitEx")) {
            /* FE already bound the supplement's wait. On SE and Me the
             * native release must bind before the KMDF wait can be offered. */
            step = "the native remove-lock release for ";
            if (!wkKmdf.Platform->NativeRemoveLockRelease) goto failed;
            wkKmdf.Bridge.NativeRemoveLockRelease = wkKmdf.Platform->NativeRemoveLockRelease();
            if (!wkKmdf.Bridge.NativeRemoveLockRelease) goto failed;
        }
        wkKmdf.Names[kept] = names[i].Name;
        wkKmdf.Ordinals[kept] = (unsigned short)kept;
        wkKmdf.Addresses[kept] = wkKmdf.Api->Lookup(names[i].Name);
        step = "the supplement's form of ";
        if (!wkKmdf.Addresses[kept]) goto failed;
        ++kept;
    }
    name = 0;
    step = "the kernel table";
    wkLogWrite(loader, "WKW120: KMDF kernel table registration start", 0, WKW120_NO_NUM);
    rc = loader->AddTable(loader->Ctx, &wkKmdf.KernelTable, "ntoskrnl.exe",
                          kept, kept, 1, wkKmdf.Names, wkKmdf.Ordinals, wkKmdf.Addresses);
    wkLogWrite(loader, "WKW120: KMDF kernel table registration returned", 0, rc);
    if (wkKmdf.KernelTable) WK_STORE(&wkKmdf.Bridge.Count, kept);
    if (rc || !wkKmdf.KernelTable) goto failed;
    for (i = 0; i < WK_WDF_EXPORTS; ++i)
        wkKmdf.WdfOrdinals[i] = (unsigned short)i;
    /* Publish the loader's thunks last (0039, section 3.6). The own loader
     * is mapped on the first passive call, once IFSMgr can safely open the
     * active build. */
    name = 0;
    step = "the loader table";
    wkLogWrite(loader, "WKW120: KMDF loader table registration start", 0, WKW120_NO_NUM);
    rc = loader->AddTable(loader->Ctx, &wkKmdf.WdfTable, "wdfldr.sys",
        WK_WDF_EXPORTS, WK_WDF_EXPORTS, 1, wkWdfNames, wkKmdf.WdfOrdinals, wkWdfThunks);
    wkLogWrite(loader, "WKW120: KMDF loader table registration returned", 0, rc);
    if (rc || !wkKmdf.WdfTable) goto failed;
    WK_STORE(&wkKmdf.Ready, 1);
    wkLogWrite(loader, "WKW120: own KMDF loader published; verified map deferred", 0, WKW120_NO_NUM);
    return;

failed:
    {
        char line[160];
        char *p = line;
        wkText(&p, "WKW120: KMDF publication failed at ");
        wkText(&p, step);
        if (name) wkText(&p, name);
        *p = 0;
        wkLogWrite(loader, line, 0, rc ? rc : -1L);
    }
    wkKmdfRollbackPublication();
}

void WK_CDECL WkW120KmdfExit(void)
{
    /* System_Exit runs once per run; a second call adds no lines. */
    if (WK_XCHG(&wkKmdf.ExitLogged, 1)) return;
    if (WK_LOAD(&wkKmdf.Ready))
        wkLogWrite(wkKmdf.Platform->Loader, "WKW120: KMDF remains resident at System_Exit",
                   0, WKW120_NO_NUM);
}

#ifdef WKW120_TEST_HOOKS
void wkKmdfTestReset(void)
{
    wkKmdfRollbackPublication();
    wkKmdfCallLeft = 0;
    wkKmdf.ExitLogged = 0;
    wkKmdfRefused.Count = wkKmdfRefused.Closed = 0;
}
#endif
