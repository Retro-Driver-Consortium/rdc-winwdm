/* Host test of the NT host's table walk (src/host/hregnt.h, design record
 * 0066): the battery of qrv_vectors.h runs over a small in-memory registry
 * and every line it produces is compared with what the system's own
 * RtlQueryRegistryValues gave on the guests (docs/testing/evidence/
 * qrv-nt40-native.txt and qrv-nt351-native.txt: the lines of the guest
 * probe's phase N). Vectors where the system faulted or where the answer
 * belongs to the guest's own hive are listed in skip[] with the reason.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qrv_vectors.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ------------------------------------------- primitives hregnt.h needs */
static long outstanding;
static PVOID regAlloc(SIZE_T bytes) { PVOID p = calloc(1, bytes ? bytes : 1); if (p) ++outstanding; return p; }
static VOID regFree(PVOID p) { if (p) { --outstanding; free(p); } }
static VOID regCopy(PVOID d, const VOID *s, ULONG n) { memcpy(d, s, n); }
static ULONG regLength(PCWSTR t) { ULONG n = 0; if (t) while (n < 0x8000 && t[n]) ++n; return n; }
static NTSTATUS regString(PCWSTR t, PUNICODE_STRING out)
{
    ULONG n = regLength(t);
    out->Buffer = (PWSTR)t; out->Length = (USHORT)(n * 2); out->MaximumLength = out->Length;
    return STATUS_SUCCESS;
}
#define WK_REG_NONE 0
#define WK_REG_SZ 1
#define WK_REG_EXPAND_SZ 2
#define WK_REG_MULTI_SZ 7
static BOOLEAN regIsString(ULONG t) { return t == 1 || t == 2 || t == 7; }

typedef struct { WCHAR name[96]; ULONG type, bytes; UCHAR data[128]; int live; } VAL;
typedef struct { WCHAR path[160]; VAL v[16]; int live; } KEY;
static KEY keys[16];
static unsigned growReads;

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int sameText(const WCHAR *a, const WCHAR *b, ULONG n)
{
    ULONG i;
    for (i = 0; i < n; ++i) if (lower(a[i]) != lower(b[i])) return 0;
    return 1;
}
static int keyOf(HANDLE h)
{
    ULONG_PTR v = (ULONG_PTR)h;
    return v && v % 4 == 0 && v / 4 <= 16 && keys[v / 4 - 1].live ? (int)(v / 4 - 1) : -1;
}
static void join(WCHAR *out, const WCHAR *a, const WCHAR *b)
{
    ULONG n = 0, i;
    for (i = 0; a && a[i]; ++i) out[n++] = a[i];
    if (a && b && a[0] && b[0] && b[0] != 0x5c) out[n++] = 0x5c;
    for (i = 0; b && b[i]; ++i) out[n++] = b[i];
    out[n] = 0;
}
static int find(const WCHAR *path)
{
    int i;
    for (i = 0; i < 16; ++i)
        if (keys[i].live && regLength(keys[i].path) == regLength(path) && sameText(keys[i].path, path, regLength(path))) return i;
    return -1;
}
static const WCHAR *const rootNames[] = {
    u"\\Registry\\Machine\\System\\CurrentControlSet\\Services",
    u"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\EventLog",
    u"\\Registry\\Machine\\System\\CurrentControlSet\\Control",
    u"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Session Manager",
    u"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion",
    u"\\Registry\\Machine\\Hardware\\DeviceMap"
};
static NTSTATUS regOpenRelative(ULONG relative, PCWSTR path, BOOLEAN create, PHANDLE result)
{
    WCHAR full[200];
    int k;
    static const int rootOf[] = { -1, 0, 2, 4, 5 };
    ULONG base = relative & ~(RTL_REGISTRY_OPTIONAL | RTL_REGISTRY_HANDLE);
    (void)create;
    if (relative & RTL_REGISTRY_HANDLE) {
        if (keyOf((HANDLE)path) < 0) return STATUS_INVALID_HANDLE;
        *result = (HANDLE)path;
        return STATUS_SUCCESS;
    }
    /* RTL_REGISTRY_USER is the guest's own hive: not modelled. */
    if (base >= 5) return base == 5 ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_INVALID_PARAMETER;
    join(full, rootOf[base] < 0 ? u"" : rootNames[rootOf[base]], path);
    k = find(full);
    if (k < 0) return STATUS_OBJECT_NAME_NOT_FOUND;
    *result = (HANDLE)(ULONG_PTR)((k + 1) * 4);
    return STATUS_SUCCESS;
}
static NTSTATUS regZwOpenKey(PHANDLE out, ACCESS_MASK access, POBJECT_ATTRIBUTES at)
{
    WCHAR full[200], name[96];
    int k, parent = at->RootDirectory ? keyOf(at->RootDirectory) : -1;
    ULONG n = at->ObjectName->Length / 2;
    (void)access;
    memcpy(name, at->ObjectName->Buffer, n * 2);
    name[n] = 0;
    join(full, parent >= 0 ? keys[parent].path : u"", name);
    k = find(full);
    if (k < 0) return STATUS_OBJECT_NAME_NOT_FOUND;
    *out = (HANDLE)(ULONG_PTR)((k + 1) * 4);
    return STATUS_SUCCESS;
}
static VOID regClose(HANDLE h) { (void)h; }
static VAL *valueByName(KEY *k, const WCHAR *name, ULONG n)
{
    int i;
    for (i = 0; i < 16; ++i)
        if (k->v[i].live && regLength(k->v[i].name) == n && sameText(k->v[i].name, name, n)) return &k->v[i];
    return NULL;
}
static NTSTATUS fill(VAL *v, KEY_VALUE_FULL_INFORMATION *info, ULONG length, PULONG result)
{
    ULONG nameBytes = regLength(v->name) * 2, offset = (20 + nameBytes + 7) & ~7UL, need;
    BOOLEAN grew = info && growReads;
    if (grew) { --growReads; v->data[v->bytes++] = 'x'; }
    need = v->bytes ? offset + v->bytes : 20 + nameBytes; /* as the system's reply is sized for an empty value */
    *result = need;
    if (length < need) return grew && (growReads & 1) ? STATUS_BUFFER_OVERFLOW : STATUS_BUFFER_TOO_SMALL;
    info->TitleIndex = 0xa5a5a5a5UL;
    info->Type = v->type;
    info->DataOffset = offset;
    info->DataLength = v->bytes;
    info->NameLength = nameBytes;
    memcpy(info->Name, v->name, nameBytes);
    if (v->bytes) memcpy((UCHAR *)info + offset, v->data, v->bytes);
    return STATUS_SUCCESS;
}
static NTSTATUS regZwQueryValueKey(HANDLE h, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buf, ULONG length, PULONG result)
{
    int k = keyOf(h);
    VAL *v;
    (void)kind;
    if (k < 0) return STATUS_INVALID_HANDLE;
    v = valueByName(&keys[k], name->Buffer, name->Length / 2);
    return v ? fill(v, buf, length, result) : STATUS_OBJECT_NAME_NOT_FOUND;
}
static NTSTATUS regZwEnumerateValueKey(HANDLE h, ULONG index, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buf, ULONG length, PULONG result)
{
    int k = keyOf(h), i;
    (void)kind;
    if (k < 0) return STATUS_INVALID_HANDLE;
    for (i = 0; i < 16; ++i)
        if (keys[k].v[i].live && !index--) return fill(&keys[k].v[i], buf, length, result);
    return STATUS_NO_MORE_ENTRIES;
}
static NTSTATUS regZwDeleteValueKey(HANDLE h, PUNICODE_STRING name)
{
    int k = keyOf(h);
    VAL *v = k < 0 ? NULL : valueByName(&keys[k], name->Buffer, name->Length / 2);
    if (!v) return STATUS_OBJECT_NAME_NOT_FOUND;
    v->live = 0;
    return STATUS_SUCCESS;
}
static ULONG WhNtVersion = 0x0400; /* the system the recorded lines came from */
#include "../host/hregnt.h"

/* ---------------------------------------- the battery's registry ops */
static NTSTATUS opCreate(PCWSTR path, PHANDLE out, PULONG disposition)
{
    int k = find(path);
    if (k >= 0) {
        *disposition = REG_OPENED_EXISTING_KEY;
    } else {
        for (k = 0; k < 16 && keys[k].live; ++k) {}
        if (k == 16) return STATUS_INSUFFICIENT_RESOURCES;
        memset(&keys[k], 0, sizeof(keys[k]));
        memcpy(keys[k].path, path, (regLength(path) + 1) * 2);
        keys[k].live = 1;
        *disposition = REG_CREATED_NEW_KEY;
    }
    *out = (HANDLE)(ULONG_PTR)((k + 1) * 4);
    return STATUS_SUCCESS;
}
static NTSTATUS opOpen(PCWSTR path, PHANDLE out)
{
    int k = find(path);
    if (k < 0) return STATUS_OBJECT_NAME_NOT_FOUND;
    *out = (HANDLE)(ULONG_PTR)((k + 1) * 4);
    return STATUS_SUCCESS;
}
static NTSTATUS opSet(HANDLE h, PCWSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    int k = keyOf(h), i;
    VAL *v;
    if (k < 0) return STATUS_INVALID_HANDLE;
    v = valueByName(&keys[k], name, regLength(name));
    for (i = 0; !v && i < 16; ++i) if (!keys[k].v[i].live) v = &keys[k].v[i];
    if (!v) return STATUS_INSUFFICIENT_RESOURCES;
    memset(v, 0, sizeof(*v));
    memcpy(v->name, name, (regLength(name) + 1) * 2);
    v->type = type;
    v->bytes = bytes;
    memcpy(v->data, data, bytes);
    v->live = 1;
    return STATUS_SUCCESS;
}
static NTSTATUS opEnumerate(HANDLE h, ULONG index, KEY_VALUE_BASIC_INFORMATION *info, ULONG bytes)
{
    int k = keyOf(h), i;
    (void)bytes;
    for (i = 0; k >= 0 && i < 16; ++i)
        if (keys[k].v[i].live && !index--) {
            ULONG n = regLength(keys[k].v[i].name);
            info->NameLength = n * 2;
            memcpy(info->Name, keys[k].v[i].name, n * 2);
            return STATUS_SUCCESS;
        }
    return STATUS_NO_MORE_ENTRIES;
}
static NTSTATUS opDelete(HANDLE h)
{
    int k = keyOf(h);
    if (k < 0) return STATUS_INVALID_HANDLE;
    keys[k].live = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS opClose(HANDLE h) { (void)h; return STATUS_SUCCESS; }
static VOID opFree(PVOID p) { regFree(p); }
static NTSTATUS opException(VOID) { return STATUS_SUCCESS; }

/* ------------------------------------------------ the recorded lines */
#define MAXLINES 600
static char got[MAXLINES][QRV_LINE];
static ULONG gotId[MAXLINES];
static int gotCount;
static VOID opSink(PVOID context, ULONG id, const char *line)
{
    (void)context;
    if (gotCount < MAXLINES) {
        strncpy(got[gotCount], line, QRV_LINE - 1);
        gotId[gotCount++] = id;
    }
}

/* Vectors whose reference lines are not matched, and why. */
static const ULONG skip[] = {
    29,                                          /* RTL_REGISTRY_USER: the guest's own hive */
    50, 51, 52, 53, 56, 74, 75, 76, 77, 82, 83,  /* the system faulted: a NULL string default, or expansion */
    120, 121, 122, 126, 127, 128, 129            /* likewise, and the NULL table */
};
static int skipped(ULONG id)
{
    size_t i;
    for (i = 0; i < sizeof(skip) / sizeof(skip[0]); ++i) if (skip[i] == id) return 1;
    return 0;
}

static ULONG idOfLine(const char *l)
{
    if ((l[0] == 'C' || l[0] == 'D' || l[0] == 'P') && l[1] == ' ') return (ULONG)atoi(l + 2);
    if (l[0] == 'V') return (ULONG)atoi(l + 1);
    return 0;
}

static char want[MAXLINES][512];
static ULONG wantId[MAXLINES];

static void compare(const char *golden)
{
    FILE *f = fopen(golden, "rb");
    char line[512];
    int wantCount = 0, w, g, mismatches = 0, compared = 0;
    ULONG id;
    if (!f) { printf("FAIL cannot open %s\n", golden); ++failures; return; }
    while (wantCount < MAXLINES && fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!n) continue;
        strcpy(want[wantCount], line);
        wantId[wantCount++] = idOfLine(line);
    }
    fclose(f);
    for (id = 1; id <= QRV_VECTOR_COUNT; ++id) {
        int nw = 0, ng = 0, ok = 1;
        if (skipped(id)) continue;
        for (w = 0; w < wantCount; ++w) if (wantId[w] == id) ++nw;
        for (g = 0; g < gotCount; ++g) if (gotId[g] == id) ++ng;
        compared += nw;
        if (nw != ng) {
            ok = 0;
        } else {
            int wi = 0, gi = 0;
            for (;;) {
                size_t len;
                while (wi < wantCount && wantId[wi] != id) ++wi;
                while (gi < gotCount && gotId[gi] != id) ++gi;
                if (wi >= wantCount) break;
                /* the evidence file cuts a line at 150 characters */
                len = strlen(want[wi]);
                /* a shorter line must match whole; a cut one, in its first 150 characters */
                if (len < 150 ? strcmp(want[wi], got[gi]) : strncmp(want[wi], got[gi], 150)) { ok = 0; break; }
                ++wi;
                ++gi;
            }
        }
        if (!ok && mismatches++ < 12) {
            printf("MISMATCH vector %lu\n", (unsigned long)id);
            for (w = 0; w < wantCount; ++w) if (wantId[w] == id) printf("  want %s\n", want[w]);
            for (g = 0; g < gotCount; ++g) if (gotId[g] == id) printf("  got  %.150s\n", got[g]);
        }
    }
    CHECK(mismatches == 0);
    CHECK(compared > 150);
    printf("%s: %d reference lines compared, %d vectors differ\n", golden, compared, mismatches);
}

static ULONG completedRun;
static NTSTATUS runBattery(void)
{
    QRV_OPS ops;
    static QRV_WORK work;
    ULONG disposition;
    HANDLE h;
    int i;
    memset(&ops, 0, sizeof(ops));
    ops.Query = ntRtlQueryRegistryValues;
    ops.Sink = opSink;
    ops.Create = opCreate;
    ops.Open = opOpen;
    ops.Set = opSet;
    ops.Enumerate = opEnumerate;
    ops.Delete = opDelete;
    ops.Close = opClose;
    ops.Free = opFree;
    ops.Exception = opException;
    memset(keys, 0, sizeof(keys));
    gotCount = 0;
    for (i = 0; i < 6; ++i) opCreate(rootNames[i], &h, &disposition);
    return qrvRun(&ops, NULL, &work, &completedRun);
}

/* One system's recorded lines: the walk's version rules set, the battery run, the lines compared. */
static void reading(const char *golden, ULONG version)
{
    int i;
    WhNtVersion = version;
    CHECK(runBattery() == STATUS_SUCCESS);
    CHECK(completedRun == QRV_VECTOR_COUNT);
    for (i = 6; i < 16; ++i) CHECK(!keys[i].live);
    CHECK(outstanding == 0);
    compare(golden);
}

static void growingValue(void)
{
    HANDLE key = (HANDLE)(ULONG_PTR)4;
    VAL *stored = &keys[0].v[0];
    NTQ_VALUE value;
    keys[0].live = stored->live = 1;
    stored->name[0] = 'N';
    stored->type = 3; /* REG_BINARY */
    stored->bytes = 1;
    growReads = 2;
    CHECK(ntqRead(key, u"N", 0, &value) == STATUS_SUCCESS);
    CHECK(value.Bytes == 3 && memcmp(value.Data, "\0xx", 3) == 0);
    ntqFree(&value);
    growReads = 1;
    CHECK(ntqRead(key, NULL, 0, &value) == STATUS_SUCCESS);
    CHECK(value.Bytes == 4 && memcmp(value.Data, "\0xxx", 4) == 0);
    ntqFree(&value);
    growReads = NTQ_READ_RETRIES + 2;
    CHECK(ntqRead(key, u"N", 0, &value) == STATUS_UNSUCCESSFUL);
    CHECK(growReads == 1 && outstanding == 0);
    growReads = 0;
}

static void emptyMultiValue(void)
{
    HANDLE key = NULL;
    ULONG disposition;
    WCHAR data = 0xffff;
    UNICODE_STRING target = { 0, sizeof(data), &data };
    RTL_QUERY_REGISTRY_TABLE table[2] = { 0 };

    CHECK(opCreate(u"EmptyMulti", &key, &disposition) == STATUS_SUCCESS);
    CHECK(opSet(key, u"Empty", WK_REG_MULTI_SZ, &data, 0) == STATUS_SUCCESS);
    table[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_NOEXPAND;
    table[0].Name = u"Empty";
    table[0].EntryContext = &target;
    CHECK(ntRtlQueryRegistryValues(RTL_REGISTRY_HANDLE, (PCWSTR)key, table, NULL, NULL) == STATUS_SUCCESS);
    CHECK(data == 0);
    CHECK(opDelete(key) == STATUS_SUCCESS);
    CHECK(outstanding == 0);
}

static void longEnvironmentEntry(void)
{
    static WCHAR environment[0x8010];
    PWSTR expanded;
    ULONG i, bytes;
    environment[0] = 'N';
    environment[1] = '=';
    for (i = 2; i < 0x7fff; ++i) environment[i] = 'x';
    expanded = ntqExpand(environment, u"%n%", 4 * sizeof(WCHAR), &bytes);
    CHECK(expanded && bytes == 0x7ffe * sizeof(WCHAR) &&
          expanded[0] == 'x' && expanded[0x7ffc] == 'x' && expanded[0x7ffd] == 0);
    regFree(expanded);

    environment[0x7fff] = 'x';
    expanded = ntqExpand(environment, u"%n%", 4 * sizeof(WCHAR), &bytes);
    CHECK(!expanded);
    regFree(expanded);

    /* A false match inside a long unrelated entry must never be used. */
    environment[0] = 'X';
    environment[0x8000] = 'x';
    memcpy(environment + 0x8001, u"N=wrong", sizeof(u"N=wrong"));
    expanded = ntqExpand(environment, u"%n%", 4 * sizeof(WCHAR), &bytes);
    CHECK(!expanded);
    regFree(expanded);
    CHECK(outstanding == 0);
}

int main(int argc, char **argv)
{
    growingValue();
    emptyMultiValue();
    longEnvironmentEntry();
    if (argc == 2 && strcmp(argv[1], "--skip-fixtures") == 0) {
        puts("SKIP ntreg fixtures (--skip-fixtures)");
    } else if (argc > 1) {
        int i;
        for (i = 1; i < argc; ++i) reading(argv[i], strstr(argv[i], "351") ? 0x0351 : 0x0400);
    } else {
        /* make runs in src: the recorded lines of each system that has them */
        static const char *const defaults[] = { "../docs/testing/evidence/qrv-nt40-native.txt",
            "../docs/testing/evidence/qrv-nt351-native.txt" };
        static const ULONG versions[] = { 0x0400, 0x0351 };
        int i;
        for (i = 0; i < 2; ++i) reading(defaults[i], versions[i]);
    }
    printf("%s: %d ntreg checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
