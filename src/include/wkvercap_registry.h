/* Native stub registry lookup for WdmApproximate.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKVERCAP_REGISTRY_H
#define WKVERCAP_REGISTRY_H

/* The SYSTEM hive is available to boot-time drivers. Only an absent key
 * or value permits the legacy SOFTWARE lookup. Report a malformed value
 * as present so that the caller's option rule can record it. */
static int WkVerCapReadApproximate(ULONG *type, ULONG *bytes, ULONG *value)
{
    static const WCHAR *const paths[] = {
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit",
        L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
    };
    ULONG buffer[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)) /
                 sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING path, name;
    HANDLE key;
    ULONG returned;
    NTSTATUS status;
    unsigned i;
    const UCHAR *data;

    *type = *bytes = *value = 0;
    RtlInitUnicodeString(&name, L"WdmApproximate");
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        RtlInitUnicodeString(&path, paths[i]);
        InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        status = ZwOpenKey(&key, KEY_READ, &oa);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
            continue;
        if (!NT_SUCCESS(status)) return 0;

        status = ZwQueryValueKey(key, &name, KeyValuePartialInformation,
                                 buffer, sizeof(buffer), &returned);
        ZwClose(key);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) continue;
        if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) return 1;
        if (!NT_SUCCESS(status)) return 0;
        if (returned == sizeof(buffer) && info->DataLength == sizeof(ULONG)) {
            *type = info->Type;
            *bytes = info->DataLength;
            data = (const UCHAR *)buffer + FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
            *value = (ULONG)data[0] | (ULONG)data[1] << 8 |
                     (ULONG)data[2] << 16 | (ULONG)data[3] << 24;
        }
        return 1;
    }
    return 0;
}

#endif
