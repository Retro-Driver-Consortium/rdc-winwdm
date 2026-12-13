/* The 98 Second Edition and Me routed stubs' shared pieces: the Net instance
 * key, the companion's name and alias, the validated companion extent and the
 * registry path forms NTKERN accepts. Design record 0044, section 3.2.1, and
 * record 0119, section 4.1. Included by wkn51.c (WKN51R.SYS) and wkn6load9x.c
 * (WKN6R.SYS); the includer provides WkN51NativeProbe, WkN51DosCompanion and
 * the NT kernel declarations.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN9XROUTE_H
#define WINWDM_WKN9XROUTE_H

/* The companion's two exports mark the original image it carries. Accept
 * the extent only when all of [start, end) lies inside one loaded section
 * of the companion (as the VxD reads it from the loader's handle), it is at
 * most 16 MiB, and it begins with an MZ header whose e_lfanew names a PE
 * signature and COFF header inside the extent. Only the validated extent is
 * given to WkPbImageSize and WkPbBind, which check the rest of the format. */
static int companionImage(PVOID lease, PUCHAR *file, PULONG size)
{
    ULONG_PTR start = (ULONG_PTR)WkN51NativeProbe(WK51_IMAGE_START, lease, NULL);
    ULONG_PTR end = (ULONG_PTR)WkN51NativeProbe(WK51_IMAGE_END, lease, NULL);
    ULONG_PTR bytes, available;
    const UCHAR *header = (const UCHAR *)start;
    ULONG pe;
    if (!start || end <= start) return 0;
    bytes = end - start;
    if (bytes < 0x40 || bytes > 16UL * 1024 * 1024) return 0;
    available = (ULONG_PTR)WkN51NativeProbe(WK51_IMAGE_SECTION_BYTES, lease, (const char *)start);
    if (bytes > available) return 0;
    /* PE format, as in pebind.c: the DOS header gives the file offset
     * of the signature and COFF header. The binder checks the rest. */
    if (header[0] != 'M' || header[1] != 'Z') return 0;
    pe = (ULONG)header[0x3c] | (ULONG)header[0x3d] << 8 |
         (ULONG)header[0x3e] << 16 | (ULONG)header[0x3f] << 24;
    if (pe < 0x40 || pe > bytes || bytes - pe < 24) return 0;
    if (header[pe] != 'P' || header[pe + 1] != 'E' ||
        header[pe + 2] || header[pe + 3]) return 0;
    *file = (PUCHAR)start;
    *size = (ULONG)bytes;
    return 1;
}
static int netInstance(PUNICODE_STRING path, PWSTR canonical)
{
    static const char netClass[] = "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\Net\\";
    unsigned i, j, start, chars, root = sizeof(netClass) - 1;
    if (!path || !path->Buffer || path->Length % sizeof(WCHAR)) return 0;
    chars = path->Length / sizeof(WCHAR);
    if (chars > root + 4 || chars < root + 4 - 18) return 0;
    start = root + 4 - chars;
    if (start != 0 && start != 1 && start != 17 && start != 18) return 0;
    for (i = 0; i < root - start; ++i) {
        WCHAR a = path->Buffer[i], b = netClass[start + i];
        if (a >= L'A' && a <= L'Z') a += L'a' - L'A';
        if (b >= L'A' && b <= L'Z') b += L'a' - L'A';
        if (a != b) return 0;
    }
    for (; i < chars; ++i)
        if (path->Buffer[i] < L'0' || path->Buffer[i] > L'9') return 0;
    for (j = 0; j < root; ++j) canonical[j] = netClass[j];
    for (; j < root + 4; ++j) canonical[j] = path->Buffer[j - start];
    canonical[j] = 0;
    return 1;
}

static int companionAlias(const WCHAR *value, unsigned n, char *name)
{
    unsigned i;
    char leaf[13];
    if (n < 6 || n > sizeof(leaf) || value[n - 1]) return 0;
    for (i = 0; i < n - 1; ++i) {
        if (value[i] > 127) return 0;
        leaf[i] = (char)value[i];
    }
    if (!WkN51DosCompanion(leaf, n - 1)) return 0;
    leaf[n - 1] = 0;
    { unsigned k; for (k = 0; k < n; ++k) name[k] = leaf[k]; }
    return 1;
}

static int selectCompanionAlias(NTSTATUS status, const KEY_VALUE_PARTIAL_INFORMATION *value,
                                ULONG returned, ULONG capacity, char *name)
{
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return 1;
    return NT_SUCCESS(status) && returned <= capacity && returned >= header &&
        value->Type == REG_SZ && !(value->DataLength % sizeof(WCHAR)) &&
        value->DataLength <= returned - header &&
        companionAlias((const WCHAR *)value->Data, value->DataLength / sizeof(WCHAR), name);
}

/* NTKERN accepts registry paths in more than one form. */
static const unsigned registryKeyStarts[] = { 0, 17, 18 }; /* machine, \root, root */

static BOOLEAN tryOtherPath(NTSTATUS status)
{
    return (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND ||
        status == STATUS_OBJECT_PATH_SYNTAX_BAD || status == STATUS_INVALID_PARAMETER);
}

#endif
