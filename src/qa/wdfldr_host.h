/* Kernel stand-ins for the host test of WDFLDR.SYS (src/kmdf/ldr/wdfldr.c):
 * the NT types and list routines, a recursive mutex, pool, a registry of fake
 * keys (every path opened is recorded) and DbgPrint into a buffer. Compiled
 * with -fshort-wchar so that L"" strings are 16-bit as the driver's are.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WDFLDR_HOST_H
#define WINWDM_QA_WDFLDR_HOST_H
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>

#define NTAPI
#define IN
#define VOID void
typedef void *PVOID, *HANDLE, **PHANDLE;
typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned short USHORT, WCHAR, *PWCHAR, *PWSTR;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG;
typedef int32_t NTSTATUS;
#define TRUE 1
#define FALSE 0
#define NULL_HANDLE ((HANDLE)0)

typedef struct _GUID { uint32_t Data1; uint16_t Data2; uint16_t Data3; uint8_t Data4[8]; } GUID;

typedef struct _UNICODE_STRING { USHORT Length; USHORT MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
typedef struct _FILE_OBJECT *PFILE_OBJECT;
typedef struct _DEVICE_OBJECT *PDEVICE_OBJECT;
#define FILE_READ_ATTRIBUTES 0x80
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)

typedef struct _DRIVER_OBJECT {
    void (*DriverUnload)(struct _DRIVER_OBJECT *);
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
#define CONTAINING_RECORD(address, type, field) ((type *)((char *)(address) - offsetof(type, field)))
#define InitializeListHead(h) ((h)->Flink = (h)->Blink = (h))
#define IsListEmpty(h) ((h)->Flink == (h))
#define InsertTailList(h, e) do { PLIST_ENTRY b_ = (h)->Blink; (e)->Flink = (h); (e)->Blink = b_; b_->Flink = (e); (h)->Blink = (e); } while (0)
#define RemoveEntryList(e) do { (e)->Blink->Flink = (e)->Flink; (e)->Flink->Blink = (e)->Blink; } while (0)

#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_ABANDONED_WAIT_0 ((NTSTATUS)0x80)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_INVALID_BUFFER_SIZE ((NTSTATUS)0xC0000206L)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_DWORD 4
#define KEY_QUERY_VALUE 1
#define OBJ_CASE_INSENSITIVE 0x40
#define NonPagedPool 0
#define Executive 0
#define KernelMode 0
#define PASSIVE_LEVEL 0
#define NotificationEvent 0

typedef struct _OBJECT_ATTRIBUTES {
    ULONG Length; HANDLE RootDirectory; PUNICODE_STRING ObjectName; ULONG Attributes; PVOID A, B;
} OBJECT_ATTRIBUTES;
#define InitializeObjectAttributes(p, n, a, r, s) do { (p)->Length = sizeof(*(p)); (p)->RootDirectory = (r); (p)->ObjectName = (n); (p)->Attributes = (a); (p)->A = 0; (p)->B = 0; } while (0)

typedef enum { KeyValuePartialInformation = 2 } KEY_VALUE_INFORMATION_CLASS;
typedef struct _KEY_VALUE_PARTIAL_INFORMATION {
    ULONG TitleIndex; ULONG Type; ULONG DataLength; UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;

typedef struct _KMUTEX {
    pthread_mutex_t Lock;
    pthread_t Owner;
    unsigned Depth;
} KMUTEX;

typedef struct _KEVENT { int Signaled; } KEVENT;

/* The harness (wdfldr_test.c) defines these. */
UCHAR KeGetCurrentIrql(void);
PVOID KeGetCurrentThread(void);
VOID KeInitializeEvent(KEVENT *event, int type, BOOLEAN state);
LONG KeSetEvent(KEVENT *event, int increment, BOOLEAN wait);
VOID KeInitializeMutex(KMUTEX *m, ULONG level);
NTSTATUS KeWaitForSingleObject(PVOID o, int reason, int mode, BOOLEAN alertable, PVOID timeout);
LONG KeReleaseMutex(KMUTEX *m, BOOLEAN wait);
PVOID ExAllocatePoolWithTag(int type, size_t size, ULONG tag);
VOID ExFreePool(PVOID p);
VOID RtlInitUnicodeString(PUNICODE_STRING d, const WCHAR *s);
NTSTATUS ZwOpenKey(PHANDLE h, ULONG access, OBJECT_ATTRIBUTES *oa);
NTSTATUS ZwQueryValueKey(HANDLE h, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS c, PVOID info, ULONG len, PULONG out);
NTSTATUS ZwClose(HANDLE h);
NTSTATUS ZwLoadDriver(PUNICODE_STRING service);
NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ULONG access,
                                 PFILE_OBJECT *file, PDEVICE_OBJECT *device);
LONG ObDereferenceObject(PVOID object);
ULONG DbgPrint(const char *fmt, ...);

#endif
