/* NT 3.1 to 4.0 hosted KMDF route (record 0101, sections 9 and 11).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hkmdfroute.h"
#include "h600pure.h"
#include "../rt/rtsha256.h"

typedef struct {
    ULONG Size;
    UCHAR Hash[32];
} WH_KMDF_IMAGE;

int WhKmdfBootRoute = WK_WDF_MICROSOFT;  /* NT 3.x defaults to Microsoft before capture. */
static WH_KMDF_IMAGE images[2];
static WCHAR folder[WH_KMDF_PATH_CAPACITY];
static const WCHAR libraryLeaf[] = L"\\WDF01000.SYS";

static NTSTATUS imageInfo(HANDLE key, const WCHAR *sizeName, const WCHAR *hashName,
                           WH_KMDF_IMAGE *image)
{
    ULONG bytes;
    NTSTATUS status = WkWdfReadValue(key, sizeName, REG_DWORD, &image->Size, sizeof(image->Size),
                                     &bytes);
    if (!NT_SUCCESS(status)) return status;
    if (bytes != sizeof(image->Size) || !image->Size || image->Size > WK_WDF_FILE_LIMIT)
        return STATUS_INVALID_PARAMETER;
    status = WkWdfReadValue(key, hashName, REG_BINARY, image->Hash, sizeof(image->Hash), &bytes);
    return NT_SUCCESS(status) && bytes != sizeof(image->Hash) ? STATUS_INVALID_PARAMETER : status;
}

static NTSTATUS captureOwn(const WK_WDF_BOOT *boot)
{
    static const WCHAR dos[] = L"\\??\\";
    static const WCHAR legacyDos[] = L"\\DosDevices\\";
    static const WCHAR buildSegment[] = L"\\KMDF\\";
    WCHAR kitRoot[sizeof(folder) / sizeof(folder[0])];
    HANDLE root, build;
    ULONG chars, pathChars, prefixChars;
    NTSTATUS status = WkWdfOpenKey(NULL, WK_WDFLDR_ROOT, KEY_READ, &root);
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfReadKitRoot(root, kitRoot, sizeof(kitRoot) / sizeof(kitRoot[0]));
    if (NT_SUCCESS(status)) {
        PCWSTR prefix = L"", path = kitRoot;
        /* WKWDFX records the drive path using NT 4.0's DOS namespace. */
        if (WhNtVersion < 0x0400 &&
            RtlCompareMemory(kitRoot, dos, sizeof(dos) - sizeof(WCHAR)) ==
                sizeof(dos) - sizeof(WCHAR)) {
            prefix = legacyDos;
            path += sizeof(dos) / sizeof(WCHAR) - 1;
        }
        prefixChars = (ULONG)WhWcsLen(prefix);
        pathChars = (ULONG)WhWcsLen(path);
        chars = prefixChars + pathChars;
        if (!chars) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            if ((pathChars ? path[pathChars - 1] : prefix[prefixChars - 1]) == L'\\') --chars;
            /* The captured folder must leave room for either image in the load path. */
            if (chars + WhWcsLen(buildSegment) + WhWcsLen(boot->Build) +
                sizeof(libraryLeaf) / sizeof(libraryLeaf[0]) > WH_KMDF_PATH_CAPACITY) {
                status = STATUS_NAME_TOO_LONG;
            } else {
                WhWcsCopy(folder, prefix, WH_KMDF_PATH_CAPACITY);
                WhWcsAppend(folder, path, WH_KMDF_PATH_CAPACITY);
                folder[chars] = 0;
                WhWcsAppend(folder, buildSegment, WH_KMDF_PATH_CAPACITY);
                WhWcsAppend(folder, boot->Build, WH_KMDF_PATH_CAPACITY);
            }
        }
    }
    if (NT_SUCCESS(status)) status = WkWdfOpenBuild(root, boot->Build, &build);
    if (NT_SUCCESS(status)) {
        status = imageInfo(build, L"WdfLdrSize", L"WdfLdrSha256", &images[0]);
        if (NT_SUCCESS(status))
            status = imageInfo(build, L"Wdf01000Size", L"Wdf01000Sha256", &images[1]);
        ZwClose(build);
    }
    ZwClose(root);
    return status;
}

VOID WhKmdfRouteStart(VOID)
{
    WK_WDF_BOOT boot;
    NTSTATUS status;

    if (WhNtVersion < 0x0310 || WhNtVersion > 0x0400) return;
    if (WhNtVersion < 0x0400) {
        HANDLE root;
        /* Leave an unconfigured NT 3.x system on its existing route. */
        status = WkWdfOpenKey(NULL, WK_WDFLDR_ROOT, KEY_READ, &root);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
            return;
        if (NT_SUCCESS(status)) ZwClose(root);
    }
    boot.Route = WK_WDF_INVALID;
    status = WkWdfPublishBoot(NULL);
    if (NT_SUCCESS(status)) status = WkWdfReadBoot(&boot);
    if (NT_SUCCESS(status) && boot.Route == WK_WDF_OWN) status = captureOwn(&boot);
    WhKmdfBootRoute = WhKmdfCapturedRoute(WhNtVersion, NT_SUCCESS(status), boot.Route);
    if (!NT_SUCCESS(status)) WhLog("host: KMDF boot route refused (%08x)\n", status);
}

NTSTATUS WhKmdfOwnPath(BOOLEAN library, PWSTR path, ULONG capacity)
{
    PCWSTR leaf = library ? libraryLeaf : L"\\WDFLDR.SYS";
    if (WhKmdfBootRoute != WK_WDF_OWN) return STATUS_DEVICE_NOT_READY;
    if (WhWcsLen(folder) + WhWcsLen(leaf) >= capacity) return STATUS_NAME_TOO_LONG;
    WhWcsCopy(path, folder, capacity);
    WhWcsAppend(path, leaf, capacity);
    return STATUS_SUCCESS;
}

NTSTATUS WhKmdfOwnVerify(BOOLEAN library, const VOID *file, ULONG size)
{
    const WH_KMDF_IMAGE *image = &images[library ? 1 : 0];
    UCHAR hash[32];
    if (size == image->Size) {
        WkSha256(file, size, hash);
        if (RtlCompareMemory(hash, image->Hash, sizeof(hash)) == sizeof(hash))
            return STATUS_SUCCESS;
    }
    return (NTSTATUS)0xc0000428L;    /* STATUS_INVALID_IMAGE_HASH */
}
