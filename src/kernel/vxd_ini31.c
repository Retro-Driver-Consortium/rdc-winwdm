/*
 * The settings of the Windows 3.x platform as a registry in memory (design
 * record 0009, section 3.4). VMM 3.x has no registry; the platform reads the
 * Entry lines of its SYSTEM.INI section at Device_Init and gives each to
 * WkIni31AddLine. Keys and values live in the pool; a write changes them in
 * memory only and is lost at the restart.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_ini31.h"

#define ERROR_INVALID_HANDLE_     6L
#define ERROR_NOT_ENOUGH_MEMORY_  8L
#define ERROR_INVALID_PARAMETER_  87L

#define NAME_CHARS 256                 /* a name and its terminator */
#define HANDLES 64
#define HANDLE_BASE 0x1000UL           /* below the predefined keys' 8000000xh */

typedef struct WK_INI_VALUE {
    struct WK_INI_VALUE *Next;
    ULONG Type, Bytes;
    char Name[NAME_CHARS];
    UCHAR *Data;
} WK_INI_VALUE;

typedef struct WK_INI_KEY {
    struct WK_INI_KEY *Parent, *Child, *Next;
    WK_INI_VALUE *Values;
    char Name[NAME_CHARS];
} WK_INI_KEY;

static WK_INI_KEY roots[6];            /* by the predefined key's low digit */
/* A slot stays taken until its handle is closed; a key deleted under an
 * open handle leaves the slot taken with no key (a tombstone), so that its
 * number is not given again while the owner still holds it. */
static struct { BOOLEAN Used; WK_INI_KEY *Key; } handles[HANDLES];

/* ------------------------------------------------------------- helpers */

static ULONG len(PCSTR s) { ULONG n = 0; while (s[n]) ++n; return n; }

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* The registry compares names without case. */
static BOOLEAN sameName(PCSTR a, PCSTR b, ULONG n)
{
    ULONG i;
    for (i = 0; i < n; ++i)
        if (lower(a[i]) != lower(b[i])) return FALSE;
    return b[n] == 0;
}

static VOID copyName(char *to, PCSTR from, ULONG n)
{
    ULONG i;
    for (i = 0; i < n; ++i) to[i] = from[i];
    to[n] = 0;
}

static WK_INI_KEY *keyOf(WK_HKEY key)
{
    if (key >= WK_HKEY_CLASSES_ROOT && key <= WK_HKEY_CURRENT_CONFIG && key != 0x80000004UL)
        return &roots[key - WK_HKEY_CLASSES_ROOT];
    if (key >= HANDLE_BASE && key < HANDLE_BASE + HANDLES) return handles[key - HANDLE_BASE].Key;
    return NULL;
}

static LONG newHandle(WK_INI_KEY *key, WK_HKEY *result)
{
    ULONG i;
    for (i = 0; i < HANDLES; ++i)
        if (!handles[i].Used) {
            handles[i].Used = TRUE;
            handles[i].Key = key;
            *result = HANDLE_BASE + i;
            return WK_ERROR_SUCCESS;
        }
    return ERROR_NOT_ENOUGH_MEMORY_;
}

static WK_INI_KEY *childNamed(WK_INI_KEY *key, PCSTR name, ULONG n)
{
    WK_INI_KEY *c;
    for (c = key->Child; c; c = c->Next)
        if (sameName(name, c->Name, n)) return c;
    return NULL;
}

static VOID freeTree(WK_INI_KEY *key);

/* A key made by walk taken out again with what is under it. */
static VOID undo(WK_INI_KEY *made)
{
    WK_INI_KEY **at;
    if (!made) return;
    for (at = &made->Parent->Child; *at != made; at = &(*at)->Next) ;
    *at = made->Next;
    made->Next = NULL;
    freeTree(made);
}

/* Walks a path of names separated by backslashes; with create, makes the
 * keys that are missing, appended after their siblings so that enumeration
 * keeps the order of the lines, and gives the first key it made in *made
 * (NULL when none), so that a caller that fails later can undo it. Every
 * name is checked before anything is made. NULL when a key is missing, a
 * name is too long, or memory runs out (*memory set then; nothing is left
 * made). */
static WK_INI_KEY *walk(WK_INI_KEY *key, PCSTR path, ULONG pathChars, BOOLEAN create, BOOLEAN *memory,
    WK_INI_KEY **made)
{
    ULONG at = 0, run = 0;
    WK_INI_KEY *first = NULL;
    *memory = FALSE;
    if (made) *made = NULL;
    for (at = 0; at < pathChars; ++at) {
        run = path[at] == '\\' ? 0 : run + 1;
        if (run >= NAME_CHARS) return NULL;
    }
    at = 0;
    while (key && at < pathChars) {
        ULONG start = at, n;
        WK_INI_KEY *next;
        while (at < pathChars && path[at] != '\\') ++at;
        n = at - start;
        if (at < pathChars) ++at;
        if (!n) continue;
        next = childNamed(key, path + start, n);
        if (!next && create) {
            WK_INI_KEY **tail = &key->Child;
            next = WkPoolAllocate(sizeof(*next));
            if (!next) { *memory = TRUE; undo(first); return NULL; }
            copyName(next->Name, path + start, n);
            next->Parent = key;
            while (*tail) tail = &(*tail)->Next;
            *tail = next;
            if (!first) first = next;
        }
        key = next;
    }
    if (made) *made = first;
    return key;
}

static WK_INI_VALUE *valueNamed(WK_INI_KEY *key, PCSTR name)
{
    WK_INI_VALUE *v;
    ULONG n = name ? len(name) : 0;
    for (v = key->Values; v; v = v->Next)
        if (sameName(name ? name : "", v->Name, n)) return v;
    return NULL;
}

static LONG setValue(WK_INI_KEY *key, PCSTR name, ULONG nameChars, ULONG type, const VOID *data, ULONG bytes)
{
    WK_INI_VALUE *v, **tail;
    UCHAR *copy = NULL;
    ULONG i;
    if (nameChars >= NAME_CHARS) return ERROR_INVALID_PARAMETER_;
    if (bytes) {
        copy = WkPoolAllocate(bytes);
        if (!copy) return ERROR_NOT_ENOUGH_MEMORY_;
        for (i = 0; i < bytes; ++i) copy[i] = ((const UCHAR *)data)[i];
    }
    for (v = key->Values; v; v = v->Next)
        if (sameName(name, v->Name, nameChars)) break;
    if (!v) {
        v = WkPoolAllocate(sizeof(*v));
        if (!v) { if (copy) WkPoolFree(copy); return ERROR_NOT_ENOUGH_MEMORY_; }
        copyName(v->Name, name, nameChars);
        for (tail = &key->Values; *tail; tail = &(*tail)->Next) ;
        *tail = v;
    } else if (v->Data) {
        WkPoolFree(v->Data);
    }
    v->Type = type;
    v->Bytes = bytes;
    v->Data = copy;
    return WK_ERROR_SUCCESS;
}

static VOID freeValues(WK_INI_KEY *key)
{
    while (key->Values) {
        WK_INI_VALUE *v = key->Values;
        key->Values = v->Next;
        if (v->Data) WkPoolFree(v->Data);
        WkPoolFree(v);
    }
}

static BOOLEAN within(WK_INI_KEY *key, WK_INI_KEY *top)
{
    for (; key; key = key->Parent)
        if (key == top) return TRUE;
    return FALSE;
}

/* A key and its subkeys freed; handles to any of them become invalid. */
static VOID freeTree(WK_INI_KEY *key)
{
    ULONG i;
    for (i = 0; i < HANDLES; ++i)
        if (handles[i].Key && within(handles[i].Key, key)) handles[i].Key = NULL;
    while (key->Child) {
        WK_INI_KEY *c = key->Child;
        key->Child = c->Next;
        c->Next = NULL;
        freeTree(c);
    }
    freeValues(key);
    WkPoolFree(key);
}

static int hexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* --------------------------------------------------------------- lines */

BOOLEAN WkIni31AddLine(PCSTR line)
{
    ULONG n = len(line), eq = 0, slash, colon, i, type, bytes = 0, dword = 0;
    PCSTR data;
    UCHAR stack[4], *buffer = stack, *pooled = NULL;
    WK_INI_KEY *key, *made;
    BOOLEAN memory, ok;
    while (eq < n && line[eq] != '=') ++eq;
    if (eq == n) return FALSE;
    slash = eq;
    while (slash > 0 && line[slash - 1] != '\\') --slash;
    colon = eq + 1;
    while (colon < n && line[colon] != ':') ++colon;
    if (colon == n) return FALSE;
    data = line + colon + 1;
    /* sameName(text, word, n) holds when the n characters of text are word. */
    if (sameName(line + eq + 1, "sz", colon - eq - 1)) {
        type = WK_INI31_TYPE_SZ;
        bytes = len(data) + 1;
        buffer = (UCHAR *)data;
    } else if (sameName(line + eq + 1, "dword", colon - eq - 1)) {
        ULONG digits = len(data);
        if (!digits || digits > 8) return FALSE;
        for (i = 0; i < digits; ++i) {
            int d = hexDigit(data[i]);
            if (d < 0) return FALSE;
            dword = dword << 4 | (ULONG)d;
        }
        type = WK_INI31_TYPE_DWORD;
        bytes = 4;
        for (i = 0; i < 4; ++i) stack[i] = (UCHAR)(dword >> (8 * i));
    } else if (sameName(line + eq + 1, "binary", colon - eq - 1)) {
        type = WK_INI31_TYPE_BINARY;
        /* Counted first, then decoded into the pool: no length limit but the line's. */
        for (i = 0; data[i]; ) {
            if (data[i] == ',' || data[i] == ' ') { ++i; continue; }
            if (hexDigit(data[i]) < 0 || !data[i + 1] || hexDigit(data[i + 1]) < 0) return FALSE;
            ++bytes;
            i += 2;
        }
        if (bytes) {
            pooled = WkPoolAllocate(bytes);
            if (!pooled) return FALSE;
            buffer = pooled;
        }
        for (i = 0, bytes = 0; data[i]; ) {
            if (data[i] == ',' || data[i] == ' ') { ++i; continue; }
            buffer[bytes++] = (UCHAR)(hexDigit(data[i]) << 4 | hexDigit(data[i + 1]));
            i += 2;
        }
    } else {
        return FALSE;
    }
    ok = FALSE;
    if (eq - slash < NAME_CHARS) {
        key = walk(&roots[WK_HKEY_LOCAL_MACHINE - WK_HKEY_CLASSES_ROOT], line, slash ? slash - 1 : 0, TRUE,
            &memory, &made);
        if (key) {
            ok = setValue(key, line + slash, eq - slash, type, buffer, bytes) == WK_ERROR_SUCCESS;
            if (!ok) undo(made);       /* nothing changed when a line is refused */
        }
    }
    if (pooled) WkPoolFree(pooled);
    return ok;
}

VOID WkIni31Reset(VOID)
{
    ULONG r, i;
    for (i = 0; i < HANDLES; ++i) { handles[i].Used = FALSE; handles[i].Key = NULL; }
    for (r = 0; r < sizeof(roots) / sizeof(roots[0]); ++r) {
        while (roots[r].Child) {
            WK_INI_KEY *c = roots[r].Child;
            roots[r].Child = c->Next;
            c->Next = NULL;
            freeTree(c);
        }
        freeValues(&roots[r]);
    }
}

/* ------------------------------------------------------------ registry */

static LONG openOrCreate(WK_HKEY parent, PCSTR subkey, WK_HKEY *result, BOOLEAN create)
{
    WK_INI_KEY *key = keyOf(parent), *made = NULL;
    BOOLEAN memory = FALSE;
    LONG r;
    if (!result) return ERROR_INVALID_PARAMETER_;
    *result = 0;
    if (!key) return ERROR_INVALID_HANDLE_;
    if (subkey) key = walk(key, subkey, len(subkey), create, &memory, &made);
    if (!key) return memory ? ERROR_NOT_ENOUGH_MEMORY_ : WK_ERROR_FILE_NOT_FOUND;
    r = newHandle(key, result);
    if (r != WK_ERROR_SUCCESS) undo(made);
    return r;
}

LONG WkIni31RegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result) { return openOrCreate(parent, subkey, result, FALSE); }
LONG WkIni31RegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result) { return openOrCreate(parent, subkey, result, TRUE); }

LONG WkIni31RegCloseKey(WK_HKEY key)
{
    if (key >= HANDLE_BASE && key < HANDLE_BASE + HANDLES && handles[key - HANDLE_BASE].Used) {
        handles[key - HANDLE_BASE].Used = FALSE;   /* a tombstone's slot is free again only now */
        handles[key - HANDLE_BASE].Key = NULL;
        return WK_ERROR_SUCCESS;
    }
    return keyOf(key) ? WK_ERROR_SUCCESS : ERROR_INVALID_HANDLE_;
}

static LONG giveData(const WK_INI_VALUE *v, PULONG type, PVOID data, PULONG bytes)
{
    ULONG i;
    if (type) *type = v->Type;
    if (!bytes) return data ? ERROR_INVALID_PARAMETER_ : WK_ERROR_SUCCESS;
    if (data && *bytes < v->Bytes) { *bytes = v->Bytes; return WK_ERROR_MORE_DATA; }
    if (data) for (i = 0; i < v->Bytes; ++i) ((UCHAR *)data)[i] = v->Data[i];
    *bytes = v->Bytes;
    return WK_ERROR_SUCCESS;
}

LONG WkIni31RegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    WK_INI_KEY *k = keyOf(key);
    WK_INI_VALUE *v;
    if (!k) return ERROR_INVALID_HANDLE_;
    v = valueNamed(k, name);
    if (!v) return WK_ERROR_FILE_NOT_FOUND;
    return giveData(v, type, data, bytes);
}

LONG WkIni31RegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    WK_INI_KEY *k = keyOf(key);
    if (!k) return ERROR_INVALID_HANDLE_;
    if (bytes && !data) return ERROR_INVALID_PARAMETER_;
    return setValue(k, name ? name : "", name ? len(name) : 0, type, data, bytes);
}

LONG WkIni31RegDeleteValue(WK_HKEY key, PCSTR name)
{
    WK_INI_KEY *k = keyOf(key);
    WK_INI_VALUE **at;
    if (!k) return ERROR_INVALID_HANDLE_;
    for (at = &k->Values; *at; at = &(*at)->Next)
        if (sameName(name ? name : "", (*at)->Name, name ? len(name) : 0)) {
            WK_INI_VALUE *v = *at;
            *at = v->Next;
            if (v->Data) WkPoolFree(v->Data);
            WkPoolFree(v);
            return WK_ERROR_SUCCESS;
        }
    return WK_ERROR_FILE_NOT_FOUND;
}

LONG WkIni31RegDeleteKey(WK_HKEY parent, PCSTR subkey)
{
    WK_INI_KEY *p = keyOf(parent), *key, **at;
    BOOLEAN memory;
    if (!p) return ERROR_INVALID_HANDLE_;
    if (!subkey || !subkey[0]) return ERROR_INVALID_PARAMETER_;
    key = walk(p, subkey, len(subkey), FALSE, &memory, NULL);
    if (!key || !key->Parent) return WK_ERROR_FILE_NOT_FOUND;
    for (at = &key->Parent->Child; *at != key; at = &(*at)->Next) ;
    *at = key->Next;
    key->Next = NULL;
    freeTree(key);
    return WK_ERROR_SUCCESS;
}

LONG WkIni31RegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    WK_INI_KEY *k = keyOf(key), *c;
    ULONG n;
    if (!k) return ERROR_INVALID_HANDLE_;
    for (c = k->Child; c && index; c = c->Next) --index;
    if (!c) return WK_ERROR_NO_MORE_ITEMS;
    n = len(c->Name);
    if (!name || chars <= n) return WK_ERROR_MORE_DATA;
    copyName(name, c->Name, n);
    return WK_ERROR_SUCCESS;
}

LONG WkIni31RegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars,
    PULONG type, PVOID data, PULONG bytes)
{
    WK_INI_KEY *k = keyOf(key);
    WK_INI_VALUE *v;
    ULONG n;
    if (!k) return ERROR_INVALID_HANDLE_;
    if (!name || !nameChars) return ERROR_INVALID_PARAMETER_;
    for (v = k->Values; v && index; v = v->Next) --index;
    if (!v) return WK_ERROR_NO_MORE_ITEMS;
    n = len(v->Name);
    if (*nameChars <= n) { *nameChars = n + 1; return WK_ERROR_MORE_DATA; }
    copyName(name, v->Name, n);
    *nameChars = n;
    return giveData(v, type, data, bytes);
}
