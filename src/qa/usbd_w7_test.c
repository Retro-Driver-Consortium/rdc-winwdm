/* Host test of Windows 7's four usbd.sys routines, src/kernel/usbd_w7.c
 * (design record 0089, section 3b), against the shared cases of
 * qa/usbd_w7_vectors.h: Windows 7's x86 usbd.sys's own answers, the file
 * carried byte for byte from rdc-usb-windows (tests/host/usbd_w7_vectors.h,
 * its design record 0024, section 3.4), whose rdcu_usbd.c the same cases
 * hold. Built twice: with WK_HOST, the NT host's (host/hksusb.c), and
 * without, the kernel's own (WKN6.SYS all four, WKW120.SYS the same code's
 * Validate and GetRegistryKeyValue alone), with ndis/wkn6usbd.c's name table; the VMM backend's build is held to the same cases by
 * qa/vmm_usbd_test.c.
 *
 * The pool fills its blocks with 0xA5 and fails its nth allocation, as the
 * harness that read Windows 7's file did; each configuration's last byte
 * sits at a guard page, so that a read past the buffer stops the test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "../kernel/usbd_w7.h"
#include "usbd_w7_vectors.h"
#ifdef __unix__
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifndef WK_HOST
PVOID WkN6UsbdOwn(const char *name);
#endif

static int checks, failures;
static unsigned allocations, failAt, live;
static POOL_TYPE lastPool;
static ULONG lastTag;
static int tagged, badPool;
static POOL_TYPE wantPool;
#ifdef WK_HOST
#define WANT_TAGGED 0   /* the NT host's pool takes no tag */
#else
#define WANT_TAGGED 1
#endif

#define CHECK(what, cond) do { ++checks; if (!(cond)) { ++failures; printf("FAIL: %s\n", what); } } while (0)

static PVOID poolGet(POOL_TYPE pool, size_t bytes)
{
    PVOID block;
    lastPool = pool;
    if (pool != wantPool) badPool = 1;
    if (++allocations == failAt) return NULL;
    block = malloc(bytes ? bytes : 1);
    if (!block) return NULL;
    memset(block, 0xA5, bytes);
    ++live;
    return block;
}

PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes)
{
    tagged = 0;
    return poolGet(pool, bytes);
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, size_t bytes, ULONG tag)
{
    tagged = 1;
    lastTag = tag;
    return poolGet(pool, bytes);
}

VOID ExFreePool(PVOID block)
{
    if (!block) {
        badPool = 1;
        return;
    }
    --live;
    free(block);
}

#define KEY ((HANDLE)0x4B4559)
#define PDO ((PDEVICE_OBJECT)0x9D0)
static const USBDV_REG *regNow;
static unsigned queryCalls, opens, closes, badArgs;
static ULONG queryLength;
static WCHAR probeName[] = { 'R', 'd', 'c', 'u', 'P', 'r', 'o', 'b', 'e', 0 };

VOID NTAPI RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR source)
{
    USHORT n = 0;
    while (source && source[n]) ++n;
    string->Buffer = (PWSTR)source;
    string->Length = (USHORT)(n * sizeof(WCHAR));
    string->MaximumLength = source ? (USHORT)(string->Length + sizeof(WCHAR)) : 0;
}

NTSTATUS NTAPI ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer,
                               ULONG length, PULONG needed)
{
    unsigned long got = 0;
    NTSTATUS status;
    if (key != KEY || kind != KeyValueFullInformation || name->Buffer != probeName || name->Length != 18 ||
        lastPool != PagedPool || tagged != WANT_TAGGED || (tagged && lastTag != 0x44425355UL))
        ++badArgs;
    ++queryCalls;
    queryLength = length;
    status = (NTSTATUS)usbdv_query(regNow, (unsigned char *)buffer, length, &got);
    *needed = (ULONG)got;
    return status;
}

static NTSTATUS openKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
    ++opens;
    /* Windows 7's: the driver key, STANDARD_RIGHTS_ALL. */
    if (device != PDO || type != 2 || access != 0x001F0000UL) ++badArgs;
    if (regNow->Pdo == 2) return (NTSTATUS)0xC0000034L;
    *key = KEY;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI IoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
#ifdef WK_HOST
    ++badArgs;   /* the host opens through its own routine */
#endif
    return openKey(device, type, access, key);
}

NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key);
NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
#ifndef WK_HOST
    ++badArgs;
#endif
    return openKey(device, type, access, key);
}

NTSTATUS NTAPI ZwClose(HANDLE key)
{
    ++closes;
    if (key != KEY) ++badArgs;
    return STATUS_SUCCESS;
}

/* The descriptor with its last byte before a page the process may not read. */
static PUCHAR guarded(const UCHAR *bytes, unsigned count)
{
#ifdef __unix__
    static PUCHAR pages;
    static long size;
    if (!pages) {
        size = sysconf(_SC_PAGESIZE);
        pages = mmap(NULL, (size_t)size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (pages == MAP_FAILED || mprotect(pages + size, (size_t)size, PROT_NONE) != 0) {
            printf("FAIL: no guard page\n");
            exit(1);
        }
    }
    memcpy(pages + size - count, bytes, count);
    return pages + size - count;
#else
    static UCHAR buffer[4096];
    memcpy(buffer + sizeof(buffer) - count, bytes, count);
    return buffer + sizeof(buffer) - count;
#endif
}

static void validateCases(void)
{
    int i, bad = 0;
    for (i = 0; i < USBDV_VALIDATE_COUNT; ++i) {
        const USBDV_VALIDATE *v = &usbdv_validate[i];
        PUCHAR b = guarded(usbdv_bytes + v->First, v->Count);
        UCHAR sentinel;
        PUCHAR at = &sentinel;
        NTSTATUS status;
        long offset;
        allocations = live = 0;
        failAt = v->FailAlloc;
        lastPool = PagedPool;
        wantPool = NonPagedPool;
        badPool = 0;
        tagged = !WANT_TAGGED;   /* an allocation must set it */
        status = WkUsbdValidateConfigurationDescriptor((v->Flags & 1) ? NULL : b, v->BufferLength, v->Level,
                                                       (v->Flags & 2) ? NULL : &at, 0x31337);
        offset = at == &sentinel ? -2 : at == NULL ? -1 : (long)(at - b);
        if ((unsigned long)(ULONG)status != v->Status || offset != v->Offset || live != 0 || badPool ||
            (allocations && (tagged != WANT_TAGGED || (tagged && lastTag != 0x31337)))) {
            printf("  Validate case %d: 0x%08lX at %ld, Windows 7 0x%08lX at %ld\n", i,
                   (unsigned long)(ULONG)status, offset, v->Status, v->Offset);
            ++bad;
        }
    }
    CHECK("Validate answers as Windows 7's usbd.sys on every shared case", bad == 0);
}

static void registryCases(void)
{
    int i, bad = 0;
    for (i = 0; i < USBDV_REG_COUNT; ++i) {
        const USBDV_REG *r = &usbdv_reg[i];
        UCHAR data[24];
        NTSTATUS status;
        regNow = r;
        queryCalls = opens = closes = badArgs = 0;
        queryLength = 0;
        allocations = live = 0;
        failAt = r->FailAlloc;
        wantPool = PagedPool;
        badPool = 0;
        tagged = !WANT_TAGGED;
        memset(data, 0xCC, sizeof(data));
        if (r->Pdo)
            status = WkUsbdGetPdoRegistryParameter(PDO, data, (ULONG)r->DataLength, probeName,
                                                   (ULONG)r->KeyNameLength);
        else
            status = WkUsbdGetRegistryKeyValue(KEY, probeName, (ULONG)r->KeyNameLength, data,
                                               (ULONG)r->DataLength);
        if ((unsigned long)(ULONG)status != r->Status || queryLength != r->QueryLength || queryCalls != r->QueryCalls ||
            memcmp(data, r->Data, sizeof(data)) != 0 || badArgs || live || badPool || opens != (r->Pdo != 0) ||
            closes != (r->Pdo == 1)) {
            printf("  registry case %d: 0x%08lX, Windows 7 0x%08lX\n", i, (unsigned long)(ULONG)status, r->Status);
            ++bad;
        }
    }
    CHECK("the registry routines answer as Windows 7's usbd.sys on every shared case", bad == 0);
}

static void busTime(void)
{
    ULONG frame = 0x5A5A5A5AUL;
    CHECK("QueryBusTime answers STATUS_NOT_SUPPORTED", (ULONG)WkUsbdQueryBusTime(PDO, &frame) == 0xC00000BBUL);
    CHECK("QueryBusTime leaves CurrentFrame as it was", frame == 0x5A5A5A5AUL);
    CHECK("QueryBusTime with NULL arguments too", (ULONG)WkUsbdQueryBusTime(NULL, NULL) == 0xC00000BBUL);
}

/* Validate's blocks take the caller's tag, "UsbN" where it gives none, as Windows 7's. */
static void validateTag(void)
{
    static const UCHAR config[] = { 9, 2, 18, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 0, 3, 0, 0, 0 };
    PUCHAR at = NULL;
    allocations = live = 0;
    failAt = 0;
    wantPool = NonPagedPool;
    badPool = 0;
    lastTag = 1;
    tagged = !WANT_TAGGED;
    CHECK("Validate level 2 succeeds", WkUsbdValidateConfigurationDescriptor((PVOID)config, sizeof(config), 2,
                                                                           &at, 0) == STATUS_SUCCESS && !at);
    CHECK("Validate's two blocks", allocations == 2 && live == 0 && !badPool && tagged == WANT_TAGGED);
    CHECK("Validate's tag for 0", !WANT_TAGGED || lastTag == 0x4E627355UL);
    lastTag = 1;
    badPool = 0;
    tagged = !WANT_TAGGED;
    at = (PUCHAR)config;
    CHECK("Validate level 3 succeeds", WkUsbdValidateConfigurationDescriptor((PVOID)config, sizeof(config), 3,
                                                                           &at, 0x55667788UL) == STATUS_SUCCESS &&
          !at && live == 0 && allocations == 4 && !badPool && tagged == WANT_TAGGED);
    CHECK("Validate's tag as given", !WANT_TAGGED || lastTag == 0x55667788UL);
}

#ifndef WK_HOST
/* WKN6.SYS's table: the four by their undecorated names, nothing else. */
static void wkn6Names(void)
{
    CHECK("WKN6 Validate", WkN6UsbdOwn("USBD_ValidateConfigurationDescriptor") ==
          (PVOID)WkUsbdValidateConfigurationDescriptor);
    CHECK("WKN6 GetRegistryKeyValue", WkN6UsbdOwn("USBD_GetRegistryKeyValue") == (PVOID)WkUsbdGetRegistryKeyValue);
    CHECK("WKN6 GetPdoRegistryParameter", WkN6UsbdOwn("USBD_GetPdoRegistryParameter") ==
          (PVOID)WkUsbdGetPdoRegistryParameter);
    CHECK("WKN6 QueryBusTime", WkN6UsbdOwn("USBD_QueryBusTime") == (PVOID)WkUsbdQueryBusTime);
    CHECK("WKN6 no other name", WkN6UsbdOwn("USBD_GetUSBDIVersion") == NULL);
    CHECK("WKN6 no prefix", WkN6UsbdOwn("USBD_QueryBusTim") == NULL && WkN6UsbdOwn("USBD_QueryBusTimeX") == NULL);
    CHECK("WKN6 no decorated name", WkN6UsbdOwn("_USBD_QueryBusTime@8") == NULL);
    CHECK("WKN6 no NULL name", WkN6UsbdOwn(NULL) == NULL);
}
#endif

int main(void)
{
    validateCases();
    registryCases();
    busTime();
    validateTag();
#ifndef WK_HOST
    wkn6Names();
#endif
    if (failures) {
        printf("FAIL: %d of %d checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d checks, %d Validate and %d registry cases of Windows 7's usbd.sys\n", checks,
           USBDV_VALIDATE_COUNT, USBDV_REG_COUNT);
    return 0;
}
