/* The kernel names src/kernel/usbd_legacy.c and src/kernel/usbd_w7.c take,
 * for their host tests (qa/usbd_legacy_test.c, qa/usbd_w7_test.c): the build
 * host's types and allocator.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_QA_USBD_NTDDK_H
#define WK_QA_USBD_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NTAPI
typedef void VOID;
typedef void *PVOID;
typedef char CHAR;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef uint16_t USHORT, *PUSHORT;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR;
typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef size_t SIZE_T;
typedef LONG NTSTATUS;
typedef ULONG ACCESS_MASK, *PULONG;
typedef uint16_t WCHAR, *PWSTR;
typedef const WCHAR *PCWSTR;
typedef void *HANDLE, **PHANDLE;
typedef struct _DEVICE_OBJECT { int placeholder; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct {
    USHORT Length, MaximumLength;
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef enum { KeyValueBasicInformation, KeyValueFullInformation, KeyValuePartialInformation } KEY_VALUE_INFORMATION_CLASS;
typedef struct {
    ULONG TitleIndex, Type, DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION;

typedef UCHAR KIRQL;
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
KIRQL KeGetCurrentIrql(VOID);

#define NT_SUCCESS(status) ((status) >= 0)
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000d)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xc0000010)
#define STATUS_NO_MEMORY ((NTSTATUS)0xc0000017)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184)
#define PLUGPLAY_REGKEY_DEVICE 1
#define KEY_QUERY_VALUE 1
#define RtlCopyMemory(p, s, n) memcpy((p), (s), (n))
NTSTATUS NTAPI ZwQueryValueKey(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
NTSTATUS NTAPI ZwClose(HANDLE key);
VOID NTAPI RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR source);
NTSTATUS NTAPI IoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key);
#define TRUE 1
#define FALSE 0
#define FIELD_OFFSET(type, field) ((LONG)offsetof(type, field))
#define RtlZeroMemory(p, n) memset((p), 0, (n))
PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes);
VOID ExFreePool(PVOID block);
PVOID ExAllocatePoolWithTag(POOL_TYPE pool, size_t bytes, ULONG tag);
#endif
