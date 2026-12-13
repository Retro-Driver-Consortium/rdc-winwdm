/* NT registry and I/O stand-ins for the KMDF boot and election host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFBOOT_HOST_H
#define WINWDM_WKWDFBOOT_HOST_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define NTAPI
#define NTSYSAPI
#define VOID void
#define TRUE 1
#define FALSE 0
typedef int NTSTATUS, BOOLEAN, KEVENT;
typedef uint32_t ULONG, *PULONG, ACCESS_MASK;
typedef int32_t LONG;
typedef uint64_t ULONG64, *PULONG64;
typedef uintptr_t ULONG_PTR;
typedef unsigned short USHORT;
typedef unsigned char UCHAR;
typedef wchar_t WCHAR, *PWSTR;
typedef const WCHAR *PCWSTR;
typedef const char *PCSTR;
typedef void *PVOID, *HANDLE, **PHANDLE;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { HANDLE Root; PUNICODE_STRING Name; } OBJECT_ATTRIBUTES;
typedef struct { ULONG Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;
typedef KEY_VALUE_PARTIAL_INFORMATION *PKEY_VALUE_PARTIAL_INFORMATION;
typedef struct { long long QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct {
    union { NTSTATUS Status; PVOID Pointer; };
    ULONG_PTR Information;
} IO_STATUS_BLOCK;
typedef struct { int unused; } GUID;
typedef struct { int unused; } *PFILE_OBJECT, *PDEVICE_OBJECT, *PIRP;

#define NT_SUCCESS(status) ((status) >= 0)
enum {
    STATUS_SUCCESS = 0, STATUS_PENDING = 1, STATUS_IMAGE_ALREADY_LOADED = -1,
    STATUS_OBJECT_NAME_NOT_FOUND = -2, STATUS_OBJECT_PATH_NOT_FOUND = -3,
    STATUS_BUFFER_TOO_SMALL = -4, STATUS_BUFFER_OVERFLOW = -5, STATUS_INVALID_PARAMETER = -6,
    STATUS_IO_TIMEOUT = -7, STATUS_INSUFFICIENT_RESOURCES = -8, STATUS_INVALID_DEVICE_STATE = -9,
    STATUS_DEVICE_NOT_READY = -10, STATUS_ACCESS_DENIED = -11
};
enum {
    KeyValuePartialInformation, REG_SZ, REG_OPTION_VOLATILE, REG_OPTION_NON_VOLATILE,
    REG_CREATED_NEW_KEY, REG_OPENED_EXISTING_KEY, KEY_READ, KEY_WRITE, FILE_READ_DATA,
    NotificationEvent, Executive, KernelMode, PASSIVE_LEVEL
};

#define FIELD_OFFSET(t, field) offsetof(t, field)
#define RtlCopyMemory memcpy
size_t RtlCompareMemory(const void *, const void *, size_t);
#define RtlZeroMemory(p, n) memset((p), 0, (n))
#define KEY_CREATE_SUB_KEY 4
#define KEY_SET_VALUE 2
#define REG_DWORD 4
typedef struct _DRIVER_OBJECT {
    VOID (NTAPI *DriverUnload)(struct _DRIVER_OBJECT *);
} DRIVER_OBJECT, *PDRIVER_OBJECT;
#ifdef WK_WDF_PUBLISH_BOOT
void DbgPrint(const char *, ...);
#else
#define DbgPrint(...) ((void)0)
#endif
#define InitializeObjectAttributes(out, name, flags, root, sd) \
    do { (out)->Root = (root); (out)->Name = (name); } while (0)

void RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text);
int RtlEqualUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN fold);
NTSTATUS ZwOpenKey(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS ZwCreateKey(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES *, ULONG, PVOID, ULONG, PULONG);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, int, PVOID, ULONG, PULONG);
NTSTATUS ZwSetValueKey(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
NTSTATUS ZwDeleteValueKey(HANDLE, PUNICODE_STRING);
NTSTATUS ZwFlushKey(HANDLE);
void ZwClose(HANDLE);
NTSTATUS KeDelayExecutionThread(int, BOOLEAN, PLARGE_INTEGER);
int KeGetCurrentIrql(void);
NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING, ACCESS_MASK, PFILE_OBJECT *, PDEVICE_OBJECT *);
void KeInitializeEvent(KEVENT *, int, BOOLEAN);
PIRP IoBuildDeviceIoControlRequest(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PVOID, ULONG,
                                  BOOLEAN, KEVENT *, IO_STATUS_BLOCK *);
NTSTATUS IoCallDriver(PDEVICE_OBJECT, PIRP);
NTSTATUS KeWaitForSingleObject(KEVENT *, int, int, BOOLEAN, PLARGE_INTEGER);
void ObDereferenceObject(PFILE_OBJECT);
#endif
