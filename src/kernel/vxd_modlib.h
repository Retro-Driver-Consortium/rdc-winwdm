/* Libraries for the VMM backend's loader (vxd_loader.c; design record 0020):
 * an image that imports a module other than the kernel, the HAL and the
 * modules WINWDM supplies (wdmmodhook.h) is linked to a library of that name,
 * the one already loaded, else the file of that name in WINWDM's own folder
 * (usbd.sys first in the system's folders, design record 0024), mapped and
 * linked as stage 2 maps its images, its DllInitialize called once.
 * A library stays loaded for the session, as stage 2's images do (record 0004,
 * section 3.15, R3).
 *
 * Plain C over the mapped bytes and the calls a loader passes in, so that the
 * build host's test reads the same code (qa/vmm_modlib_test.c); the loader
 * gives the system's file reads, mapping and logging.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_MODLIB_H
#define WINWDM_VXD_MODLIB_H

#define WK_LIB_NAME_CHARS 64             /* a name, its terminator included */
#define WK_LIB_PATH_CHARS 260
#define WK_LIB_DEPTH      4              /* libraries loaded inside a library's own link */
#define WK_LIB_FILE_LIMIT (8UL * 1024 * 1024)

enum { WK_LIB_LOADING = 1, WK_LIB_READY, WK_LIB_REFUSED, WK_LIB_ABSENT };
enum { WK_LIB_NOT_FOUND, WK_LIB_FOUND, WK_LIB_OPEN_FAILED };

/* An NTSTATUS failure, read from its top bit as NT_SUCCESS reads a LONG, so
 * that a long of 64 bits on the build host reads it the same. */
#define WK_LIB_FAILED(status) (((unsigned long)(status) & 0x80000000UL) != 0)

typedef struct _WK_LIBRARY {
    struct _WK_LIBRARY *Next;
    char Name[WK_LIB_NAME_CHARS];
    unsigned char *Base;
    unsigned long Size;
    unsigned long Pages;                 /* the loader's handle of the mapping */
    int State;
} WK_LIBRARY;

/* What the loader gives. Allocate gives a zeroed block that is never freed
 * (a library's record); Read returns the whole file's bytes (freed by Free)
 * or 0, and sets *probe to the result of opening the file. WK_LIB_FOUND
 * without bytes means the file was not read whole (empty, over the limit,
 * no pool or a short read). Exceptions is nonzero for an image record 0007's
 * check refuses. Map maps, relocates and links bytes, loading the libraries
 * it imports at depth, and returns 0 with the count of names it could not
 * link, or a failure.
 * Unmap gives a mapping back; Initialize calls a DllInitialize and returns its
 * status; Log writes one line about a library. */
typedef struct {
    void *(*Allocate)(void *context, unsigned long bytes);
    unsigned char *(*Read)(void *context, const char *path, unsigned long limit, unsigned long *size, int *probe);
    void (*Free)(void *context, unsigned char *bytes);
    int (*Exceptions)(void *context, const unsigned char *bytes, unsigned long size);
    long (*Map)(void *context, const unsigned char *bytes, unsigned long size, unsigned depth,
        unsigned char **base, unsigned long *mappedSize, unsigned long *pages, unsigned long *missing);
    void (*Unmap)(void *context, unsigned long pages);
    long (*Initialize)(void *context, const WK_LIBRARY *library, void *routine);
    void (*Log)(void *context, const char *library, const char *what);
} WK_LIB_CALLS;

static __inline int WkLibLower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static __inline int WkLibSameName(const char *a, const char *b)
{
    while (*a && WkLibLower((unsigned char)*a) == WkLibLower((unsigned char)*b)) ++a, ++b;
    return WkLibLower((unsigned char)*a) == WkLibLower((unsigned char)*b);
}

/* A name as an import descriptor gives it, taken as a file name in the folder
 * only: printable ASCII, no path, drive or wild card, not "." or "..", and
 * shorter than WK_LIB_NAME_CHARS. */
static __inline int WkLibNameValid(const char *name)
{
    unsigned long n;
    int dots = 1;
    for (n = 0; name[n]; ++n) {
        unsigned char c = (unsigned char)name[n];
        if (n + 1 >= WK_LIB_NAME_CHARS || c <= ' ' || c >= 0x7F) return 0;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            return 0;
        if (c != '.') dots = 0;
    }
    return n && !dots;
}

/* WINWDM's own folder, with its closing backslash, into out: the folder of the
 * file the StaticVxD value names (the installer writes it as the folder it
 * installed to, followed by WINWDM.386), else the Windows folder's WINWDM.
 * staticVxd may be 0. 0 when out is too small, else the length. */
static __inline unsigned long WkLibFolder(char *out, unsigned long capacity, const char *staticVxd, const char *windows)
{
    unsigned long n = 0, cut = 0, i;
    if (staticVxd) {
        for (i = 0; staticVxd[i]; ++i) {
            unsigned char c = (unsigned char)staticVxd[i];
            if (c < ' ' || c >= 0x7F) { cut = 0; break; }
            if (c == '\\') cut = i + 1;
        }
        /* A drive and a folder at least: "C:\" and a bare name are not taken. */
        if (cut > 3 && staticVxd[1] == ':' && cut < capacity) {
            for (i = 0; i < cut; ++i) out[i] = staticVxd[i];
            out[cut] = 0;
            return cut;
        }
    }
    for (i = 0; windows[i]; ++i) if (n + 1 < capacity) out[n++] = windows[i]; else return 0;
    if (n && out[n - 1] != '\\') { if (n + 1 < capacity) out[n++] = '\\'; else return 0; }
    for (i = 0; "WINWDM\\"[i]; ++i) if (n + 1 < capacity) out[n++] = "WINWDM\\"[i]; else return 0;
    out[n] = 0;
    return n;
}

static __inline unsigned long WkLibGet32(const unsigned char *p)
{
    return p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}
static __inline unsigned long WkLibGet16(const unsigned char *p) { return p[0] | ((unsigned long)p[1] << 8); }

/* Whether the NUL-terminated string at rva lies inside the image. */
static __inline int WkLibStringInside(const unsigned char *base, unsigned long size, unsigned long rva)
{
    for (; rva < size; ++rva) if (!base[rva]) return 1;
    return 0;
}

/* A routine of a mapped library by name, or by ordinal when byOrdinal; 0 when
 * it has none. A name is compared as NT's loader compares it, case and all.
 * An export forwarded to another module is not given: *forwarded is set. */
static __inline void *WkLibExport(const unsigned char *base, unsigned long size, const char *name,
    unsigned ordinal, int byOrdinal, int *forwarded)
{
    unsigned long header, directory, directorySize, functions, names, ordinals, count, nameCount, first, index, rva, i;
    *forwarded = 0;
    if (size < 0x40 || WkLibGet16(base) != 0x5A4D) return 0;
    header = WkLibGet32(base + 0x3C);
    /* Signature, file header (20 bytes) and the 32-bit optional header up to
     * its export directory entry (96 + 8 bytes). */
    if (header > size || size - header < 24 + 104 || WkLibGet32(base + header) != 0x00004550UL) return 0;
    if (WkLibGet16(base + header + 24) != 0x10B || WkLibGet32(base + header + 24 + 92) < 1) return 0;
    directory = WkLibGet32(base + header + 24 + 96);
    directorySize = WkLibGet32(base + header + 24 + 100);
    if (!directory || directory > size || size - directory < 40) return 0;
    first = WkLibGet32(base + directory + 16);
    count = WkLibGet32(base + directory + 20);
    nameCount = WkLibGet32(base + directory + 24);
    functions = WkLibGet32(base + directory + 28);
    names = WkLibGet32(base + directory + 32);
    ordinals = WkLibGet32(base + directory + 36);
    if (count > size / 4 || functions > size || size - functions < count * 4) return 0;
    if (byOrdinal) {
        if (ordinal < first) return 0;
        index = ordinal - first;
    } else {
        if (nameCount > size / 4 || names > size || size - names < nameCount * 4 ||
            ordinals > size || size - ordinals < nameCount * 2) return 0;
        index = count;
        for (i = 0; i < nameCount; ++i) {
            unsigned long at = WkLibGet32(base + names + i * 4), k = 0;
            if (!WkLibStringInside(base, size, at)) continue;
            while (name[k] && name[k] == (char)base[at + k]) ++k;
            if (!name[k] && !base[at + k]) { index = WkLibGet16(base + ordinals + i * 2); break; }
        }
    }
    if (index >= count) return 0;
    rva = WkLibGet32(base + functions + index * 4);
    if (!rva || rva >= size) return 0;
    if (rva >= directory && rva - directory < directorySize) { *forwarded = 1; return 0; }
    return (void *)(base + rva);
}

#define WK_LIB_FOLDERS 3                 /* folders a library is looked for in, at most */

/* A folder of the Windows folder, with its closing backslash, into out:
 * windows, a backslash where it has none, then sub (as "SYSTEM\\"). 0 when out
 * is too small or windows is empty, else the length. */
static __inline unsigned long WkLibSystemFolder(char *out, unsigned long capacity, const char *windows, const char *sub)
{
    unsigned long n = 0, i;
    if (!windows || !windows[0]) return 0;
    for (i = 0; windows[i]; ++i) if (n + 1 < capacity) out[n++] = windows[i]; else return 0;
    if (out[n - 1] != '\\') { if (n + 1 < capacity) out[n++] = '\\'; else return 0; }
    for (i = 0; sub[i]; ++i) if (n + 1 < capacity) out[n++] = sub[i]; else return 0;
    out[n] = 0;
    return n;
}

/* The folders an import of name is looked for in, in order, into list,
 * ended by 0 (design record 0024, question 144): usbd.sys in the system's
 * SYSTEM32\DRIVERS, then SYSTEM, where the USB supplement's copy and
 * rdc-usb-windows's are installed, then WINWDM's own folder; every other
 * library in WINWDM's own folder alone (design record 0020, section 3.3: a
 * hidclass.sys of the system's stays with its own loader). An empty folder is
 * left out. The count of folders listed. */
static __inline unsigned WkLibFolders(const char *name, const char *own, const char *drivers, const char *system,
    const char *list[WK_LIB_FOLDERS + 1])
{
    unsigned n = 0;
    if (WkLibSameName(name, "usbd.sys")) {
        if (drivers && drivers[0]) list[n++] = drivers;
        if (system && system[0]) list[n++] = system;
    }
    if (own && own[0]) list[n++] = own;
    list[n] = 0;
    return n;
}

static __inline WK_LIBRARY *WkLibFind(WK_LIBRARY *list, const char *name)
{
    for (; list; list = list->Next) if (WkLibSameName(list->Name, name)) return list;
    return 0;
}

static __inline void WkLibCopy(char *out, unsigned long capacity, unsigned long *used, const char *text)
{
    while (*text && *used + 1 < capacity) out[(*used)++] = *text++;
    out[*used] = 0;
}

/* The library an import of name is linked to, loaded if need be, or 0: then
 * every name of it is missing for the importer. folders lists where its file
 * is looked for, in order, ended by 0 (WkLibFolders): only a folder where the
 * file is absent passes to the next; the first file found is the one used,
 * and one found but not read whole, or read and refused, is not passed over
 * for the next folder's (record 0024, question 143's rule on the VMM
 * backend). Libraries are loaded by one
 * thread only, stage 2's Plug and Play thread; elsewhere (mayLoad 0, the
 * first stage) one already loaded is given and none is loaded, and nothing is
 * recorded. A library that is being loaded is an import cycle: it is not
 * given, so the library that imports it is refused. Refusals and searches
 * that find no file are cached for the session and reported once. */
static __inline WK_LIBRARY *WkLibLoadFrom(WK_LIBRARY **list, const char *name, const char *const *folders,
    unsigned depth, int mayLoad, const WK_LIB_CALLS *calls, void *context)
{
    WK_LIBRARY *library = WkLibFind(*list, name);
    char path[WK_LIB_PATH_CHARS];
    unsigned long size = 0, missing = 0, used = 0, length, i, f;
    unsigned char *bytes = 0;
    int fits = 1, probe = WK_LIB_NOT_FOUND;
    void *routine;
    int forwarded;
    long status;
    if (library) {
        if (library->State == WK_LIB_READY) return library;
        if (library->State == WK_LIB_LOADING) calls->Log(context, library->Name, "imported again while it is loaded (a cycle): its names are not linked");
        return 0;
    }
    if (!mayLoad) { calls->Log(context, name, "not loaded yet: loaded only for a driver stage 2 starts"); return 0; }
    if (!WkLibNameValid(name)) { calls->Log(context, "", "an import's module name is not a file name: not looked for"); return 0; }
    if (!folders || !folders[0] || !folders[0][0]) { calls->Log(context, name, "WINWDM's folder is not known: not looked for"); return 0; }
    if (depth >= WK_LIB_DEPTH) { calls->Log(context, name, "nested too deep: not loaded"); return 0; }
    library = calls->Allocate(context, sizeof(*library));
    if (!library) { calls->Log(context, name, "no memory to load it"); return 0; }
    for (i = 0; name[i]; ++i) library->Name[i] = name[i];
    library->Name[i] = 0;
    /* Every folder's path must fit, so that which folders are looked in does
     * not depend on the length of one. */
    for (f = 0; f < WK_LIB_FOLDERS && folders[f]; ++f) {
        const char *p;
        length = i;
        for (p = folders[f]; *p; ++p) ++length;
        if (length + 1 > sizeof(path)) fits = 0;
    }
    library->Base = 0;
    library->Size = library->Pages = 0;
    /* In the list before anything waits, so that a cycle, or a second
     * loader meanwhile, finds it. */
    library->State = fits ? WK_LIB_LOADING : WK_LIB_REFUSED;
    library->Next = *list;
    *list = library;
    if (library->State == WK_LIB_REFUSED) { calls->Log(context, name, "its path is too long: refused"); return 0; }
    for (f = 0; !bytes && probe == WK_LIB_NOT_FOUND && f < WK_LIB_FOLDERS && folders[f]; ++f) {
        used = 0;
        WkLibCopy(path, sizeof(path), &used, folders[f]);
        WkLibCopy(path, sizeof(path), &used, name);
        bytes = calls->Read(context, path, WK_LIB_FILE_LIMIT, &size, &probe);
    }
    if (!bytes) {
        library->State = probe == WK_LIB_NOT_FOUND ? WK_LIB_ABSENT : WK_LIB_REFUSED;
        if (probe == WK_LIB_OPEN_FAILED) calls->Log(context, name, "could not open its file: refused");
        else if (probe == WK_LIB_FOUND && folders[1]) calls->Log(context, name, "found and not read whole (empty, too large or a short read): refused");
        else if (probe == WK_LIB_NOT_FOUND && WkLibSameName(name, "usbd.sys"))
            calls->Log(context, name, f > 1 ? "not found in any of its folders" : "not found in WINWDM's folder");
        else calls->Log(context, name, f > 1 ? "not found in any of its folders: refused"
                                             : "not found or not read in WINWDM's folder: refused");
        return 0;
    }
    if (folders[1]) {
        /* Which of its folders gave it, where it has more than one. */
        char line[WK_LIB_PATH_CHARS + 16];
        unsigned long n = 0;
        WkLibCopy(line, sizeof(line), &n, "read from ");
        WkLibCopy(line, sizeof(line), &n, path);
        calls->Log(context, name, line);
    }
    if (calls->Exceptions(context, bytes, size)) {
        calls->Free(context, bytes);
        library->State = WK_LIB_REFUSED;
        calls->Log(context, name, "uses structured exceptions: refused");
        return 0;
    }
    status = calls->Map(context, bytes, size, depth + 1, &library->Base, &library->Size, &library->Pages, &missing);
    calls->Free(context, bytes);
    if (WK_LIB_FAILED(status) || missing) {
        if (!WK_LIB_FAILED(status)) calls->Unmap(context, library->Pages);
        library->Base = 0;
        library->State = WK_LIB_REFUSED;
        calls->Log(context, name, WK_LIB_FAILED(status) ? "not a valid image: refused" : "has names it imports that cannot be linked: refused");
        return 0;
    }
    routine = WkLibExport(library->Base, library->Size, "DllInitialize", 0, 0, &forwarded);
    if (forwarded) {
        /* None of its code has run: the mapping is given back. */
        calls->Unmap(context, library->Pages);
        library->Base = 0;
        library->State = WK_LIB_REFUSED;
        calls->Log(context, name, "its DllInitialize is forwarded to another module: refused");
        return 0;
    }
    if (routine) {
        status = calls->Initialize(context, library, routine);
        if (WK_LIB_FAILED(status)) {
            /* Its code has run: the mapping is kept, the library is not used. */
            library->State = WK_LIB_REFUSED;
            calls->Log(context, name, "DllInitialize failed: refused");
            return 0;
        }
    }
    library->State = WK_LIB_READY;
    calls->Log(context, name, routine ? "loaded, DllInitialize succeeded" : "loaded, no DllInitialize");
    return library;
}

/* A library looked for in one folder alone, WINWDM's own (record 0020). */
static __inline WK_LIBRARY *WkLibLoad(WK_LIBRARY **list, const char *name, const char *folder, unsigned depth,
    int mayLoad, const WK_LIB_CALLS *calls, void *context)
{
    const char *folders[2];
    folders[0] = folder;
    folders[1] = 0;
    return WkLibLoadFrom(list, name, folders, depth, mayLoad, calls, context);
}

#endif
