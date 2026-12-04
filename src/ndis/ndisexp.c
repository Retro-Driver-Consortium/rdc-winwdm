/* Reading loaded NDIS.VXD export registrations (design record 0070).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ndisexp.h"
#include <limits.h>

#if UINT_MAX != 0xffffffffu
#error The NDIS export decoder requires 32-bit unsigned integers.
#endif

enum {
    HANDLE, MODULE, FUNCTIONS, NAMES, BASE, NAME_ARRAY, ORDINAL_ARRAY,
    ADDRESS_ARRAY, LIST, ARGUMENTS
};

typedef struct {
    const WKN_EXP_OBJECT *Objects;
    unsigned ObjectCount;
    WKN_EXP_READ Read;
    void *Context;
    WKN_EXP_ENTRY *Entries;
    unsigned Capacity;
    unsigned Count;
    unsigned Highest;
    unsigned LayerBase;
    unsigned StringLimit;
    unsigned FunctionLimit;
    WKN_EXP_RESULT *Result;
} IMAGE;

static unsigned word(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned dword(const unsigned char *p)
{
    return word(p) | (word(p + 2) << 16);
}

static unsigned available(const IMAGE *image, unsigned address)
{
    unsigned i, offset;
    for (i = 0; i < image->ObjectCount; ++i) {
        if (address < image->Objects[i].Start) continue;
        offset = address - image->Objects[i].Start;
        if (offset < image->Objects[i].Length)
            return image->Objects[i].Length - offset;
    }
    return 0;
}

static WKN_EXP_STATUS stringAt(const IMAGE *image, unsigned address, const char **out)
{
    unsigned i, length;
    const unsigned char *p;

    length = available(image, address);
    if (!address || !length) return WKN_EXP_POINTER;
    if (image->StringLimit && length > image->StringLimit) length = image->StringLimit;
    for (i = 0; i < length; ++i) {
        p = image->Read(image->Context, address + i, 1);
        if (!p) return WKN_EXP_UNREADABLE;
        if (!*p) {
            /* Borrow the string only after finding its in-object end. */
            p = image->Read(image->Context, address, i + 1);
            if (!p) return WKN_EXP_UNREADABLE;
            *out = (const char *)p;
            return WKN_EXP_OK;
        }
    }
    return WKN_EXP_POINTER;
}

static WKN_EXP_STATUS arrayAt(const IMAGE *image, unsigned address,
    unsigned count, unsigned width, const unsigned char **out)
{
    if (count > available(image, address) / width) return WKN_EXP_TABLE;
    *out = count ? image->Read(image->Context, address, count * width) : 0;
    return count && !*out ? WKN_EXP_UNREADABLE : WKN_EXP_OK;
}

static int ndisModule(const char *name)
{
    static const char module[] = "ndis.sys";
    unsigned i;
    char c;
    for (i = 0; i < sizeof(module); ++i) {
        c = name[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        if (c != module[i]) return 0;
    }
    return 1;
}

typedef struct {
    unsigned Args[ARGUMENTS];
    unsigned RawArgs[ARGUMENTS];
    int HasPushes;
    int RawAmbiguous;
    int HasPointers;
    int Ambiguous;
} CALL;

static int pointersInside(const IMAGE *image, const unsigned *args)
{
    return args[HANDLE] && available(image, args[HANDLE]) &&
        args[MODULE] && available(image, args[MODULE]) &&
        args[NAME_ARRAY] && available(image, args[NAME_ARRAY]) &&
        args[ORDINAL_ARRAY] && available(image, args[ORDINAL_ARRAY]) &&
        args[ADDRESS_ARRAY] && available(image, args[ADDRESS_ARRAY]) &&
        (!args[LIST] || available(image, args[LIST]));
}

/* An immediate can contain an opcode byte. Try both widths at each of the
 * nine positions. In the loaded image, bounds take the place of the offline
 * reader's fixup checks. Distinct in-range readings are ambiguous. */
static void readPushes(const IMAGE *image, const unsigned char *code, unsigned at,
    unsigned first, unsigned n, unsigned *args, CALL *call)
{
    unsigned i, value;

    if (call->Ambiguous) return;
    if (n == ARGUMENTS) {
        if (!call->HasPushes) {
            for (i = 0; i < ARGUMENTS; ++i) call->RawArgs[i] = args[i];
            call->HasPushes = 1;
        } else {
            for (i = 0; i < ARGUMENTS; ++i)
                if (call->RawArgs[i] != args[i]) call->RawAmbiguous = 1;
        }
        if (!pointersInside(image, args)) return;
        if (call->HasPointers) {
            for (i = 0; i < ARGUMENTS; ++i)
                if (call->Args[i] != args[i]) call->Ambiguous = 1;
        } else {
            for (i = 0; i < ARGUMENTS; ++i) call->Args[i] = args[i];
            call->HasPointers = 1;
        }
        return;
    }
    if (at - first >= 5 && code[at - 5] == 0x68) {
        args[n] = dword(code + at - 4);
        readPushes(image, code, at - 5, first, n + 1, args, call);
    }
    if (at - first >= 2 && code[at - 2] == 0x6a) {
        value = code[at - 1];
        args[n] = value < 0x80 ? value : value | 0xffffff00u;
        readPushes(image, code, at - 2, first, n + 1, args, call);
    }
}

/* Both terminators were checked against their object bounds by stringAt. */
static int compareNames(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static WKN_EXP_STATUS keepEntry(IMAGE *image, const char *name, unsigned ordinal,
    unsigned address)
{
    unsigned i;
    int order;
    if (image->Count == image->Capacity) return WKN_EXP_CAPACITY;
    for (i = image->Count; i; --i) {
        order = compareNames(image->Entries[i - 1].Name, name);
        if (!order) return WKN_EXP_DUPLICATE;
        if (order < 0) break;
        image->Entries[i] = image->Entries[i - 1];
    }
    image->Entries[i].Name = name;
    image->Entries[i].Ordinal = ordinal;
    image->Entries[i].Address = address;
    ++image->Count;
    if (ordinal > image->Highest) image->Highest = ordinal;
    return WKN_EXP_OK;
}

static WKN_EXP_STATUS readNdisTable(IMAGE *image, const unsigned *args)
{
    const char *name;
    const unsigned char *names, *ordinals, *addresses;
    unsigned i, index, ordinal, address, layerBase;
    WKN_EXP_STATUS status;

    if (args[NAMES] > args[FUNCTIONS]) return WKN_EXP_TABLE;
    if (image->FunctionLimit && args[FUNCTIONS] > image->FunctionLimit) return WKN_EXP_CAPACITY;
    if (args[FUNCTIONS] > UINT_MAX - args[BASE]) return WKN_EXP_ORDINAL;
    layerBase = args[BASE] + args[FUNCTIONS];
    status = arrayAt(image, args[NAME_ARRAY], args[NAMES], 4, &names);
    if (status != WKN_EXP_OK) return status;
    status = arrayAt(image, args[ORDINAL_ARRAY], args[NAMES], 2, &ordinals);
    if (status != WKN_EXP_OK) return status;
    status = arrayAt(image, args[ADDRESS_ARRAY], args[FUNCTIONS], 4, &addresses);
    if (status != WKN_EXP_OK) return status;

    for (i = 0; i < args[FUNCTIONS]; ++i) {
        address = dword(addresses + 4 * i);
        if (!address || !available(image, address)) return WKN_EXP_POINTER;
    }
    /* VXDLDR.H (design record 0044, section 2) gives USHORT indexes into
     * the function array. Add the table's base to get public ordinals. */
    for (i = 0; i < args[NAMES]; ++i) {
        index = word(ordinals + 2 * i);
        if (index >= args[FUNCTIONS]) return WKN_EXP_ORDINAL;
        ordinal = args[BASE] + index;
        status = stringAt(image, dword(names + 4 * i), &name);
        if (status != WKN_EXP_OK) return status;
        address = dword(addresses + 4 * index);
        status = keepEntry(image, name, ordinal, address);
        if (status != WKN_EXP_OK) return status;
    }
    if (layerBase > image->LayerBase) image->LayerBase = layerBase;
    return WKN_EXP_OK;
}

static WKN_EXP_STATUS readTable(IMAGE *image, const unsigned *args)
{
    const char *name;
    WKN_EXP_STATUS status = stringAt(image, args[MODULE], &name);
    if (status != WKN_EXP_OK || !ndisModule(name)) return status;
    return readNdisTable(image, args);
}

static void decodeCall(const IMAGE *image, const unsigned char *code, unsigned site, CALL *call)
{
    unsigned args[ARGUMENTS];
    call->HasPushes = call->RawAmbiguous = call->HasPointers = call->Ambiguous = 0;
    readPushes(image, code, site, site > 64 ? site - 64 : 0, 0, args, call);
}

static WKN_EXP_STATUS scanCode(IMAGE *image, const WKN_EXP_OBJECT *object)
{
    static const unsigned char service[] = { 0xcd, 0x20, 0x0c, 0, 0x27, 0 };
    const unsigned char *code;
    unsigned site, i;
    CALL call;
    WKN_EXP_STATUS status;

    if (object->Length < sizeof(service)) return WKN_EXP_OK;
    code = image->Read(image->Context, object->Start, object->Length);
    if (!code) return WKN_EXP_UNREADABLE;
    for (site = 0; site <= object->Length - sizeof(service); ++site) {
        for (i = 0; i < sizeof(service) && code[site + i] == service[i]; ++i) {}
        if (i != sizeof(service)) continue;
        ++image->Result->ScanHits;
        decodeCall(image, code, site, &call);
        if (!call.HasPushes || call.Ambiguous) return WKN_EXP_PUSHES;
        if (!call.HasPointers) return WKN_EXP_POINTER;
        status = readTable(image, call.Args);
        if (status != WKN_EXP_OK) return status;
        ++image->Result->AcceptedCalls;
    }
    return WKN_EXP_OK;
}

static int validObjects(const WKN_EXP_OBJECT *objects, unsigned count)
{
    unsigned i, j, start, last, other;
    for (i = 0; i < count; ++i) {
        if (!objects[i].Length) continue;
        start = objects[i].Start;
        if (objects[i].Length - 1 > UINT_MAX - start) return 0;
        last = start + (objects[i].Length - 1);
        for (j = 0; j < i; ++j) {
            if (!objects[j].Length) continue;
            other = objects[j].Start;
            if (other <= last && (other >= start || start - other < objects[j].Length))
                return 0;
        }
    }
    return 1;
}

static unsigned hashEntries(const WKN_EXP_ENTRY *entries, unsigned count)
{
    unsigned i, j, ordinal, hash = 2166136261u;
    const unsigned char *name;

    for (i = 0; i < count; ++i) {
        name = (const unsigned char *)entries[i].Name;
        do {
            hash = (hash ^ *name) * 16777619u;
        } while (*name++);
        ordinal = entries[i].Ordinal;
        for (j = 0; j < 4; ++j) {
            hash = (hash ^ (ordinal & 0xffu)) * 16777619u;
            ordinal >>= 8;
        }
    }
    return hash;
}

WKN_EXP_STATUS WkNdisReadExports(const WKN_EXP_OBJECT *objects, unsigned objectCount,
    WKN_EXP_READ read, void *context, WKN_EXP_ENTRY *entries, unsigned capacity,
    WKN_EXP_RESULT *result)
{
    IMAGE image;
    unsigned i;
    WKN_EXP_STATUS status;

    result->Count = result->HighestOrdinal = result->LayerBase = 0;
    result->ScanHits = result->AcceptedCalls = result->Hash = 0;
    if (!validObjects(objects, objectCount)) return WKN_EXP_OBJECTS;
    image.Objects = objects;
    image.ObjectCount = objectCount;
    image.Read = read;
    image.Context = context;
    image.Entries = entries;
    image.Capacity = capacity;
    image.Count = image.Highest = image.LayerBase = 0;
    image.StringLimit = image.FunctionLimit = 0;
    image.Result = result;

    for (i = 0; i < objectCount; ++i) {
        if (!objects[i].Code) continue;
        status = scanCode(&image, &objects[i]);
        if (status != WKN_EXP_OK) return status;
    }
    if (!image.Count) return WKN_EXP_NO_EXPORTS;
    result->Count = image.Count;
    result->HighestOrdinal = image.Highest;
    result->LayerBase = image.LayerBase;
    result->Hash = hashEntries(entries, image.Count);
    return WKN_EXP_OK;
}

static void startInspection(IMAGE *image, const WKN_EXP_OBJECT *object,
    WKN_EXP_READ read, void *context, WKN_EXP_ENTRY *entries, unsigned capacity,
    WKN_EXP_CALL_REPORT *report)
{
    unsigned i;
    image->Objects = object;
    image->ObjectCount = 1;
    image->Read = read;
    image->Context = context;
    image->Entries = entries;
    image->Capacity = capacity;
    image->Count = image->Highest = image->LayerBase = 0;
    /* The hook can receive arbitrary data at critical init. Bound the work
     * even if all the pages of a malformed string or table are readable. */
    image->StringLimit = 128;
    image->FunctionLimit = 4096;
    for (i = 0; i < ARGUMENTS; ++i) report->Args[i] = 0;
    report->Module = 0;
    report->Ndis = 0;
    report->Table.Count = report->Table.HighestOrdinal = report->Table.LayerBase = 0;
    report->Table.ScanHits = report->Table.AcceptedCalls = report->Table.Hash = 0;
}

static WKN_EXP_STATUS inspectTable(IMAGE *image, const unsigned *args,
    WKN_EXP_CALL_REPORT *report)
{
    unsigned i;
    WKN_EXP_STATUS status;

    for (i = 0; i < ARGUMENTS; ++i) report->Args[i] = args[i];
    status = stringAt(image, args[MODULE], &report->Module);
    if (status != WKN_EXP_OK) return status;
    report->Ndis = ndisModule(report->Module);
    if (!report->Ndis) return WKN_EXP_OK;
    status = readNdisTable(image, args);
    if (status != WKN_EXP_OK) return status;
    report->Table.Count = image->Count;
    report->Table.HighestOrdinal = image->Highest;
    report->Table.LayerBase = image->LayerBase;
    report->Table.Hash = hashEntries(image->Entries, image->Count);
    return WKN_EXP_OK;
}

WKN_EXP_STATUS WkNdisInspectCall(const WKN_EXP_OBJECT *object, unsigned site,
    WKN_EXP_READ read, void *context, WKN_EXP_ENTRY *entries, unsigned capacity,
    WKN_EXP_CALL_REPORT *report)
{
    IMAGE image;
    CALL call;
    const unsigned char *code;
    unsigned length;

    startInspection(&image, object, read, context, entries, capacity, report);
    if (!object || !object->Code || !validObjects(object, 1) || site < object->Start ||
        site - object->Start >= object->Length) return WKN_EXP_OBJECTS;
    length = site - object->Start;
    if (!length) return WKN_EXP_PUSHES;
    if (length > 64) length = 64;
    code = read(context, site - length, length);
    if (!code) return WKN_EXP_UNREADABLE;
    decodeCall(&image, code, length, &call);
    if (call.Ambiguous || !call.HasPushes) return WKN_EXP_PUSHES;
    if (!call.HasPointers) {
        /* Retain a unique reading for diagnostics, even if a pointer lies
         * outside the synthetic object. No out-of-object pointer is read. */
        unsigned i;
        if (!call.RawAmbiguous) {
            for (i = 0; i < ARGUMENTS; ++i) report->Args[i] = call.RawArgs[i];
            if (stringAt(&image, call.RawArgs[MODULE], &report->Module) == WKN_EXP_OK)
                report->Ndis = ndisModule(report->Module);
        }
        return WKN_EXP_POINTER;
    }
    return inspectTable(&image, call.Args, report);
}

WKN_EXP_STATUS WkNdisInspectArgs(const unsigned *args, WKN_EXP_READ read,
    void *context, WKN_EXP_ENTRY *entries, unsigned capacity, WKN_EXP_CALL_REPORT *report)
{
    static const WKN_EXP_OBJECT linear = { 1, UINT_MAX, 0 };
    IMAGE image;
    startInspection(&image, &linear, read, context, entries, capacity, report);
    return inspectTable(&image, args, report);
}
