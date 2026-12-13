/* Preserve the adopted image name across the target's unload.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if !defined(WKW120_TEST) && !defined(WKS600_TEST)
#include <ntddk.h>
#endif
#include "wkstubreg.h"

/* The service path is counted and its buffer only lives through DriverEntry.
 * Save the absolute Parameters path for use after the target unloads. */
BOOLEAN WkStubSavePath(WK_STUB_REGISTRY *registry, PUNICODE_STRING path)
{
    static const WCHAR suffix[] = L"\\Parameters";
    unsigned i, count;

    if (!path || !path->Buffer || !path->Length ||
        path->Length % sizeof(WCHAR) ||
        path->Length > sizeof(registry->Parameters) - sizeof(suffix))
        return FALSE;

    count = path->Length / sizeof(WCHAR);
    for (i = 0; i < count; ++i) registry->Parameters[i] = path->Buffer[i];
    for (i = 0; i < sizeof(suffix) / sizeof(WCHAR); ++i)
        registry->Parameters[count + i] = suffix[i];
    return TRUE;
}

/* DriverUnload runs at PASSIVE_LEVEL. Some targets delete Parameters during
 * their cleanup. Open read-only first so a present value needs no write access.
 * See the Windows 2000 DDK ntddk.h for the Zw registry calls and access masks. */
VOID WkStubRestoreImage(WK_STUB_REGISTRY *registry, const char *stub)
{
    ULONG buffer[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) +
                  WK_STUB_NAME_BYTES + sizeof(ULONG) - 1) / sizeof(ULONG)];
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING path, valueName, image;
    ULONG returned, bytes;
    HANDLE key;
    NTSTATUS status;

    /* Nothing was read at load: there is no name to put back. */
    if (!registry->Name[0] || !registry->Parameters[0]) return;
    RtlInitUnicodeString(&path, registry->Parameters);
    RtlInitUnicodeString(&valueName, L"WkW120Image");
    RtlInitUnicodeString(&image, registry->Name);
    bytes = image.Length + sizeof(WCHAR);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &oa);
    if (NT_SUCCESS(status)) {
        status = ZwQueryValueKey(key, &valueName, KeyValuePartialInformation,
                                 buffer, sizeof(buffer), &returned);
        ZwClose(key);
        /* A value present, the stub's own or one Setup or HOSTCTL wrote since
         * the load, is kept: only a value the target's cleanup removed is put
         * back (record 0099, item 9). */
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW ||
            status == STATUS_BUFFER_TOO_SMALL) return;
        if (status != STATUS_OBJECT_NAME_NOT_FOUND) goto failed;
    } else if (status != STATUS_OBJECT_NAME_NOT_FOUND && status != STATUS_OBJECT_PATH_NOT_FOUND) {
        goto failed;
    }

    status = ZwCreateKey(&key, KEY_SET_VALUE, &oa, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (NT_SUCCESS(status)) {
        status = ZwSetValueKey(key, &valueName, 0, REG_SZ, registry->Name, bytes);
        ZwClose(key);
        if (NT_SUCCESS(status)) {
            DbgPrint("%s: restored Parameters\\WkW120Image\n", stub);
            return;
        }
    }

failed:
    DbgPrint("%s: could not restore Parameters\\WkW120Image NTSTATUS=0x%08lx\n",
             stub, (ULONG)status);
}
