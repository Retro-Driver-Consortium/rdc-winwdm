/* Windows 7's four usbd.sys routines, USBD_ValidateConfigurationDescriptor,
 * USBD_GetRegistryKeyValue, USBD_GetPdoRegistryParameter and
 * USBD_QueryBusTime, as rdc-winwdm answers them where the running usbd.sys
 * has none (design record 0089, section 3b): the NT host's table
 * (host/hksusb.c), the VMM backend's USBD.SYS (kernel/usbd_legacy.c), the
 * 98-family alias of WKW120.SYS (kernel/wkw120vxd_plat.c) and WKN6.SYS
 * (ndis/wkn6usbd.c). Each answers as Windows 7's x86 usbd.sys, file version
 * 6.1.7600.16385, its quirks kept: rdc-usb-windows' design record 0024,
 * section 3.4, names each and why, and its rdcu_usbd.c is the same code. The
 * cases and Windows 7's answers are qa/usbd_w7_vectors.h, carried byte for
 * byte in both repositories; the two implementations must stay identical.
 *
 * Builds: WK_VMM (the VMM backend: the kernel routines looked up, its pool),
 * WK_HOST (the NT host: its own IoOpenDeviceRegistryKey), else the system's
 * kernel (WKW120.SYS, WKN6.SYS). WK_USBD_W7_TWO builds the two routines the
 * 98 family's usbd.sys lacks alone, so that WKW120.SYS imports nothing new.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>
#if defined(WK_HOST) || defined(WK_VMM) || defined(WK_W120) || !defined(_MSC_VER)
/* The 2000 DDK's names (WKN6.SYS's XP and x64 builds take WDK 7.1's, which wkddk.h would declare again). */
#include "wkddk.h"
#endif
#include "usbd_w7.h"
#ifdef WK_VMM
#include "vxd_host.h"
#endif

/* wdm.h: PLUGPLAY_REGKEY_DRIVER and STANDARD_RIGHTS_ALL, which Windows 7's
 * open asks for; the bytes before KEY_VALUE_FULL_INFORMATION's name that
 * Windows 7 allows for (0x18) and DataOffset's place in it (8). */
#define W7_REGKEY_DRIVER 2
#define W7_RIGHTS_ALL 0x001F0000UL
#define W7_FULL_BYTES 0x18
#define W7_DATA_OFFSET 8
/* Windows 7's pool tags: the registry buffer's, "USBD" in memory, and
 * Validate's when its caller gives none, "UsbN"; no caller sees either. */
#define W7_TAG 0x44425355UL
#define W7_VALIDATE_TAG 0x4E627355UL

#define W7_INTEGER_OVERFLOW ((NTSTATUS)0xC0000095L)
#define W7_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define W7_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
/* WDK 7.1's usb.h: the USBD_STATUS values Validate answers. */
#define W7_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC0001000L)
#define W7_BUFFER_TOO_SMALL ((NTSTATUS)0xC0003000L)
#define W7_BAD_DESCRIPTOR ((NTSTATUS)0xC0100000L)
#define W7_BAD_DESCRIPTOR_BLEN ((NTSTATUS)0xC0100001L)
#define W7_BAD_DESCRIPTOR_TYPE ((NTSTATUS)0xC0100002L)
#define W7_BAD_INTERFACE_DESCRIPTOR ((NTSTATUS)0xC0100003L)
#define W7_BAD_ENDPOINT_DESCRIPTOR ((NTSTATUS)0xC0100004L)
#define W7_BAD_IAD ((NTSTATUS)0xC0100005L)
#define W7_BAD_CONFIG_DESC_LENGTH ((NTSTATUS)0xC0100006L)
#define W7_BAD_NUMBER_OF_INTERFACES ((NTSTATUS)0xC0100007L)
#define W7_BAD_NUMBER_OF_ENDPOINTS ((NTSTATUS)0xC0100008L)
#define W7_BAD_ENDPOINT_ADDRESS ((NTSTATUS)0xC0100009L)

/* USB 2.0, chapter 9, and its Interface Association ECN. */
#define W7_CONFIGURATION_BYTES 9
#define W7_TYPE_CONFIGURATION 2
#define W7_TYPE_INTERFACE 4
#define W7_TYPE_ENDPOINT 5
#define W7_TYPE_IAD 0x0B

#ifdef WK_VMM
/* The kernel routines the VMM backend looks up. */
typedef NTSTATUS (NTAPI *W7_OPEN)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE);
typedef NTSTATUS (NTAPI *W7_QUERY)(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
typedef NTSTATUS (NTAPI *W7_CLOSE)(HANDLE);
typedef VOID (NTAPI *W7_INIT_STRING)(PUNICODE_STRING, PCWSTR);
#endif

#ifdef WK_HOST
NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key);
#endif

/* Memory: nonpaged for Validate's two blocks, paged for the registry buffer,
 * as Windows 7 takes them; the VMM's pool serves both. IRQL: Validate's at
 * <= DISPATCH_LEVEL, the paged one at PASSIVE_LEVEL; no lock held. */
static PVOID w7Alloc(POOL_TYPE type, ULONG bytes, ULONG tag)
{
#if defined(WK_VMM)
    (void)type;
    (void)tag;
    return WkPoolAllocate(bytes);
#elif defined(WK_HOST)
    (void)tag;
    return ExAllocatePool(type, bytes);
#else
    return ExAllocatePoolWithTag(type, bytes, tag);
#endif
}

static VOID w7Free(PVOID block)
{
#ifdef WK_VMM
    WkPoolFree(block);
#else
    ExFreePool(block);
#endif
}

/* RtlInitUnicodeString of the name, then ZwQueryValueKey of
 * KeyValueFullInformation, as Windows 7's file calls them; the VMM backend
 * looks both up, and answers STATUS_NOT_SUPPORTED where it has none.
 * IRQL: PASSIVE_LEVEL; no lock held. */
static NTSTATUS w7QueryFull(HANDLE key, PWSTR name, PVOID buffer, ULONG length, PULONG result)
{
    UNICODE_STRING text;
#ifdef WK_VMM
    W7_INIT_STRING init = (W7_INIT_STRING)WkLoaderLookup("ntoskrnl.exe", "RtlInitUnicodeString");
    W7_QUERY query = (W7_QUERY)WkLoaderLookup("ntoskrnl.exe", "ZwQueryValueKey");
    if (!init || !query) return W7_NOT_SUPPORTED;
    init(&text, name);
    return query(key, &text, KeyValueFullInformation, buffer, length, result);
#else
    RtlInitUnicodeString(&text, name);
    return ZwQueryValueKey(key, &text, KeyValueFullInformation, buffer, length, result);
#endif
}

/* The value keyName names under handle: KeyValueFullInformation into a paged
 * buffer of 0x18 + keyNameLength + dataLength bytes, then dataLength bytes
 * from the information's DataOffset into data, whatever the value's own
 * length. Kept from Windows 7: a sum that wraps answers
 * STATUS_INTEGER_OVERFLOW; a buffer the pool refuses answers STATUS_SUCCESS,
 * data untouched; any status of the query that is not an error copies;
 * keyNameLength is taken as given, not measured from the name.
 *
 * IRQL: PASSIVE_LEVEL; no lock held. */
NTSTATUS NTAPI WkUsbdGetRegistryKeyValue(HANDLE handle, PWSTR keyName, ULONG keyNameLength, PVOID data,
                                         ULONG dataLength)
{
    ULONG bytes = W7_FULL_BYTES + keyNameLength;
    ULONG got = 0, from, i;
    PUCHAR info;
    NTSTATUS status;

    if (bytes < keyNameLength) return W7_INTEGER_OVERFLOW;
    if (bytes + dataLength < bytes) return W7_INTEGER_OVERFLOW;
    bytes += dataLength;
    info = (PUCHAR)w7Alloc(PagedPool, bytes, W7_TAG);
    if (!info) return STATUS_SUCCESS;
    status = w7QueryFull(handle, keyName, info, bytes, &got);
    if (status >= 0) {
        from = (ULONG)info[W7_DATA_OFFSET] | ((ULONG)info[W7_DATA_OFFSET + 1] << 8) |
               ((ULONG)info[W7_DATA_OFFSET + 2] << 16) | ((ULONG)info[W7_DATA_OFFSET + 3] << 24);
        for (i = 0; i < dataLength; ++i) ((PUCHAR)data)[i] = info[from + i];
    }
    w7Free(info);
    return status;
}

/* Validate's walk state of levels 2 and 3: 0x204 bytes from the nonpaged
 * pool, as Windows 7's file takes. */
typedef struct W7_VSTATE {
    UCHAR Number;               /* the interface number now */
    UCHAR Alternate;            /* its alternate setting now */
    UCHAR AlternateSeen[256];   /* the settings of that number seen */
    UCHAR EndpointSeen[256];    /* the endpoint addresses of the setting */
    UCHAR EndpointsWanted;      /* bNumEndpoints of the setting */
    UCHAR EndpointsSeen;        /* its endpoints counted, modulo 256 */
} W7_VSTATE;

/* IRQL: any; no lock held or needed. */
static VOID w7Zero(PUCHAR p, ULONG n)
{
    while (n-- != 0) *p++ = 0;
}

static ULONG w7Total(const UCHAR *cfg)
{
    return (ULONG)cfg[2] | ((ULONG)cfg[3] << 8);
}

/* The descriptors after the configuration's own, levels 2 and 3; *at is the
 * byte a failure names. Kept from Windows 7: the walk ends at a bLength of 0;
 * the last setting's endpoint count is never held to its bNumEndpoints; an
 * interface association's bLength must be 8 at level 2 too.
 *
 * IRQL: <= DISPATCH_LEVEL, the descriptor resident; no lock held or needed. */
static NTSTATUS w7Walk(PUCHAR cfg, USHORT level, W7_VSTATE *s, PUCHAR numberSeen, PUCHAR *at)
{
    PUCHAR end = cfg + w7Total(cfg);
    PUCHAR p = cfg + W7_CONFIGURATION_BYTES;
    int first = 1;
    ULONG interfaces = 0;
    UCHAR len, number, alternate;

    while (p < end) {
        *at = p;
        if ((ULONG_PTR)(end - p) < 2) return W7_BAD_DESCRIPTOR;
        len = p[0];
        if ((ULONG_PTR)len > (ULONG_PTR)(end - p)) return W7_BAD_DESCRIPTOR_BLEN;
        if (p[1] == W7_TYPE_INTERFACE) {
            if (len < 9 || (len != 9 && level >= 3)) return W7_BAD_DESCRIPTOR_BLEN;
            number = p[2];
            alternate = p[3];
            if (first) {
                if (alternate != 0) {
                    *at = p + 3;
                    return W7_BAD_INTERFACE_DESCRIPTOR;
                }
                interfaces++;
                s->Number = number;
                s->Alternate = 0;
                s->AlternateSeen[0] = 1;
                first = 0;
                s->EndpointsWanted = p[4];
                s->EndpointsSeen = 0;
                numberSeen[number] = 1;
            } else {
                if (number == s->Number) {
                    /* Another setting of the interface now. */
                    if (s->AlternateSeen[alternate] == 1 || (s->Alternate >= alternate && level >= 3)) {
                        *at = p + 3;
                        return W7_BAD_INTERFACE_DESCRIPTOR;
                    }
                } else {
                    /* A number seen before, or, at level 3, one lower than the interface now. */
                    if (numberSeen[number] == 1 || (s->Number > number && level >= 3)) {
                        *at = p + 2;
                        return W7_BAD_INTERFACE_DESCRIPTOR;
                    }
                    if (alternate != 0) {
                        *at = p + 3;
                        return W7_BAD_INTERFACE_DESCRIPTOR;
                    }
                    interfaces++;
                    numberSeen[number] = 1;
                    s->Number = number;
                    w7Zero(s->AlternateSeen, sizeof(s->AlternateSeen));
                }
                /* The setting before this one, held to its bNumEndpoints. */
                if (s->EndpointsSeen != s->EndpointsWanted && level >= 3) return W7_BAD_NUMBER_OF_ENDPOINTS;
                w7Zero(s->EndpointSeen, sizeof(s->EndpointSeen));
                s->EndpointsSeen = 0;
                s->EndpointsWanted = p[4];
                s->AlternateSeen[alternate] = 1;
                s->Alternate = alternate;
            }
        } else if (p[1] == W7_TYPE_ENDPOINT) {
            if (len < 7 || (len != 7 && level >= 3)) return W7_BAD_DESCRIPTOR_BLEN;
            if (first) return W7_BAD_ENDPOINT_DESCRIPTOR;
            if (s->EndpointSeen[p[2]] != 0) {
                *at = p + 2;
                return W7_BAD_ENDPOINT_ADDRESS;
            }
            s->EndpointSeen[p[2]] = 1;
            s->EndpointsSeen++;
        } else if (p[1] == W7_TYPE_IAD) {
            /* bFirstInterface (2) and bInterfaceCount (3). */
            if (len != 8 || (ULONG)p[2] + (ULONG)p[3] > 0x100 || p[3] > cfg[4] || p[3] == 0)
                return W7_BAD_IAD;
        }
        if (len == 0) break;
        p += len;
    }
    if ((USHORT)interfaces != (USHORT)cfg[4]) {
        *at = cfg;
        return W7_BAD_NUMBER_OF_INTERFACES;
    }
    return STATUS_SUCCESS;
}

/* A configuration descriptor checked at level (WDK 7.1's usbdlib.h: 1 the
 * header, 2 the walk, 3 the walk with the lengths, endpoint counts and order
 * of the USB specification). On a failure *offset is the byte that failed,
 * on success NULL. Kept from Windows 7: a NULL configDesc or offset answers
 * STATUS_INVALID_PARAMETER, and a bufferLength under 9
 * USBD_STATUS_BUFFER_TOO_SMALL, both with *offset not written; level 0 is
 * level 1, a level above 3 level 3; a configuration with no interface is not
 * walked; tag is the two blocks' pool tag, "UsbN" for 0 (the VMM's and the
 * NT host's pools take none).
 *
 * IRQL: <= DISPATCH_LEVEL, the descriptor resident; no lock held or needed. */
NTSTATUS NTAPI WkUsbdValidateConfigurationDescriptor(PVOID configDesc, ULONG bufferLength, USHORT level,
                                                     PUCHAR *offset, ULONG tag)
{
    PUCHAR cfg = (PUCHAR)configDesc;
    PUCHAR at = cfg;
    PUCHAR numberSeen;
    W7_VSTATE *s;
    ULONG total;
    NTSTATUS status;

    if (!cfg || !offset) return W7_INVALID_PARAMETER;
    if (bufferLength < W7_CONFIGURATION_BYTES) return W7_BUFFER_TOO_SMALL;
    if (cfg[0] < W7_CONFIGURATION_BYTES) {
        *offset = cfg;
        return W7_BAD_DESCRIPTOR_BLEN;
    }
    if (cfg[1] != W7_TYPE_CONFIGURATION) {
        *offset = cfg + 1;
        return W7_BAD_DESCRIPTOR_TYPE;
    }
    total = w7Total(cfg);
    if (total > bufferLength || total < ((ULONG)cfg[4] + 1) * W7_CONFIGURATION_BYTES) {
        *offset = cfg + 2;
        return W7_BAD_CONFIG_DESC_LENGTH;
    }
    if (level <= 1 || cfg[4] == 0) {
        *offset = NULL;
        return STATUS_SUCCESS;
    }
    if (!tag) tag = W7_VALIDATE_TAG;
    s = (W7_VSTATE *)w7Alloc(NonPagedPool, (ULONG)sizeof(W7_VSTATE), tag);
    if (!s) {
        *offset = cfg;
        return W7_INSUFFICIENT_RESOURCES;
    }
    numberSeen = (PUCHAR)w7Alloc(NonPagedPool, 256, tag);
    if (!numberSeen) {
        w7Free(s);
        *offset = cfg;
        return W7_INSUFFICIENT_RESOURCES;
    }
    w7Zero((PUCHAR)s, (ULONG)sizeof(W7_VSTATE));
    w7Zero(numberSeen, 256);
    status = w7Walk(cfg, level, s, numberSeen, &at);
    w7Free(s);
    w7Free(numberSeen);
    *offset = status < 0 ? at : NULL;
    return status;
}

#ifndef WK_USBD_W7_TWO
/* Windows 7's file answers STATUS_NOT_SUPPORTED and leaves currentFrame as
 * it was; so does this one (URB_FUNCTION_GET_CURRENT_FRAME_NUMBER is the
 * documented way to the frame). IRQL: any; no lock held or needed. */
NTSTATUS NTAPI WkUsbdQueryBusTime(PDEVICE_OBJECT rootHubPdo, PULONG currentFrame)
{
    (void)rootHubPdo;
    (void)currentFrame;
    return W7_NOT_SUPPORTED;
}

/* The value keyName names under the device's driver key: Windows 7 opens
 * PLUGPLAY_REGKEY_DRIVER with STANDARD_RIGHTS_ALL, not the device key. The
 * open's status where it fails, else WkUsbdGetRegistryKeyValue's, the key
 * closed. The VMM backend answers STATUS_NOT_SUPPORTED where it has no
 * IoOpenDeviceRegistryKey or ZwClose.
 *
 * IRQL: PASSIVE_LEVEL; no lock held. */
NTSTATUS NTAPI WkUsbdGetPdoRegistryParameter(PDEVICE_OBJECT pdo, PVOID parameter, ULONG parameterLength,
                                             PWSTR keyName, ULONG keyNameLength)
{
    HANDLE key = NULL;
    NTSTATUS status;
#ifdef WK_VMM
    W7_OPEN w7Open = (W7_OPEN)WkLoaderLookup("ntoskrnl.exe", "IoOpenDeviceRegistryKey");
    W7_CLOSE w7Close = (W7_CLOSE)WkLoaderLookup("ntoskrnl.exe", "ZwClose");
    if (!w7Open || !w7Close) return W7_NOT_SUPPORTED;
#elif defined(WK_HOST)
#define w7Open WhIoOpenDeviceRegistryKey
#define w7Close ZwClose
#else
#define w7Open IoOpenDeviceRegistryKey
#define w7Close ZwClose
#endif

    status = w7Open(pdo, W7_REGKEY_DRIVER, W7_RIGHTS_ALL, &key);
    if (status < 0) return status;
    status = WkUsbdGetRegistryKeyValue(key, keyName, keyNameLength, parameter, parameterLength);
    w7Close(key);
#undef w7Open
#undef w7Close
    return status;
}
#endif
