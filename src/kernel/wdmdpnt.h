/* NT registry adapter shared by WDMHOST and the 98-family supplement.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMDPNT_H
#define WK_WDMDPNT_H

#include <stddef.h>
#include "wdmdpfilter.h"

static void wkDpUnicode(PUNICODE_STRING name, WCHAR *buffer, const char *text)
{
    unsigned i;
    for (i = 0; text[i]; ++i) buffer[i] = (unsigned char)text[i];
    buffer[i] = 0;
    name->Length = (USHORT)(i * sizeof(WCHAR));
    name->MaximumLength = (USHORT)(name->Length + sizeof(WCHAR));
    name->Buffer = buffer;
}

/* XP DDK ntddk.h: ZwQueryValueKey / KeyValuePartialInformation. */
static void wkDpNtRead(void *key, const char *text, volatile ULONG *mask)
{
    WCHAR nameBuffer[32];
    UNICODE_STRING name;
    KEY_VALUE_PARTIAL_INFORMATION local, *info = &local;
    ULONG used, capacity = sizeof(local);
    const ULONG header = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);
    NTSTATUS status;

    wkDpUnicode(&name, nameBuffer, text);
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, info, capacity, &used);
    if ((status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW) &&
        used > capacity) {
        capacity = used;
        info = ExAllocatePool(PagedPool, capacity);
        if (!info) return;
        status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, info, capacity, &used);
    }
    if (NT_SUCCESS(status) && used >= header && used <= capacity &&
        info->DataLength <= used - header)
        wkDpCopyValue(mask, info->Data, info->DataLength);
    if (info != &local) ExFreePool(info);
}

static void wkDpNtInitialize(volatile ULONG *masks, volatile ULONG *global)
{
    static const char path[] = "\\Registry\\Machine\\" WK_DP_KEY;
    WCHAR pathBuffer[sizeof(path)];
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;

    wkDpUnicode(&name, pathBuffer, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        wkDpReadMasks(masks, global, wkDpNtRead, key);
        ZwClose(key);
    }
}
#endif
