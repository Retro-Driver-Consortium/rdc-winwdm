/* Kernel stand-ins for the Windows 2000 WDM 1.20 stub's host test (design
 * record 0039, section 8). The stub's own source includes this in place of
 * <ntddk.h>; the test defines the system routines.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKW120STUB_HOST_H
#define WINWDM_QA_WKW120STUB_HOST_H
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __cdecl
#define __cdecl
#endif
#ifndef __declspec
#define __declspec(x)
#endif
#define VOID void
#define NTAPI __stdcall
#define FASTCALL
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL;
typedef unsigned short USHORT;
typedef uint32_t ULONG, *PULONG;              /* 32 bits, as the kit's */
typedef size_t SIZE_T;
typedef long LONG, *PLONG;
typedef int32_t NTSTATUS;
typedef wchar_t WCHAR, *PWSTR;
typedef const WCHAR *PCWSTR;
typedef const char *PCSTR;
typedef ULONG ACCESS_MASK;
typedef struct _GUID GUID;
typedef void *HANDLE, **PHANDLE, *PACCESS_MASK;
#define ULONG_PTR uintptr_t
#define TRUE 1
#define FALSE 0
#define NULL ((void *)0)

typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING, *PCUNICODE_STRING;
typedef struct { USHORT Length, MaximumLength; char *Buffer; } ANSI_STRING;

typedef union _LARGE_INTEGER {
    struct { ULONG LowPart; LONG HighPart; };
    int64_t QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    HANDLE RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
#define InitializeObjectAttributes(p, n, a, r, s) \
    do { (p)->Length = sizeof(OBJECT_ATTRIBUTES); (p)->RootDirectory = (r); (p)->ObjectName = (n); \
         (p)->Attributes = (a); (p)->SecurityDescriptor = (s); (p)->SecurityQualityOfService = NULL; } while (0)

typedef struct _IO_STATUS_BLOCK { NTSTATUS Status; uintptr_t Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef struct _KEY_VALUE_PARTIAL_INFORMATION { ULONG TitleIndex, Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;
typedef struct _FILE_STANDARD_INFORMATION { LARGE_INTEGER AllocationSize, EndOfFile; ULONG NumberOfLinks; BOOLEAN DeletePending, Directory; } FILE_STANDARD_INFORMATION, *PFILE_STANDARD_INFORMATION;
struct DRIVER_OBJECT;
typedef struct { struct DRIVER_OBJECT *DriverObject; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct { UCHAR MinorFunction; } IRP, *PIRP;
typedef void *PCM_RESOURCE_LIST, *PDEVICE_CAPABILITIES;
typedef ULONG DEVICE_POWER_STATE, SYSTEM_POWER_STATE, POWER_ACTION;
typedef uintptr_t KSPIN_LOCK, *PKSPIN_LOCK;
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct DRIVER_OBJECT *, PDEVICE_OBJECT);
typedef NTSTATUS (*PDRIVER_DISPATCH)(PDEVICE_OBJECT, PIRP);
typedef struct { PDRIVER_ADD_DEVICE AddDevice; } DRIVER_EXTENSION;
#define IRP_MN_START_DEVICE 0
#define IRP_MN_REMOVE_DEVICE 2
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define IRP_MJ_PNP 0x1b
#define IoGetCurrentIrpStackLocation(irp) (irp)
typedef struct DRIVER_OBJECT {
    VOID (*DriverUnload)(struct DRIVER_OBJECT *);
    DRIVER_EXTENSION *DriverExtension;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_PNP + 1];
} DRIVER_OBJECT, *PDRIVER_OBJECT;

#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xC000026EL)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003AL)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023U)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define REG_NONE 0
#define REG_SZ 1
#define REG_BINARY 3
#define REG_DWORD 4
#define KeyValuePartialInformation 2
#define FileStandardInformation 5
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_SHARE_READ 0x1
#define FILE_OPEN 0x1
#define FILE_SYNCHRONOUS_IO_NONALERT 0x20
#define FILE_NON_DIRECTORY_FILE 0x40
#define GENERIC_READ 0x80000000
#define SYNCHRONIZE 0x00100000
#define OBJ_CASE_INSENSITIVE 0x40
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define KEY_READ 0x20019
#define REG_OPTION_NON_VOLATILE 0
#define NonPagedPool 0
#define FIELD_OFFSET(t, f) offsetof(t, f)

NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT, PVOID);
NTSTATUS ZwOpenKey(PHANDLE, ULONG, POBJECT_ATTRIBUTES);
NTSTATUS ZwCreateKey(PHANDLE, ULONG, POBJECT_ATTRIBUTES, ULONG, PUNICODE_STRING, ULONG, PULONG);
NTSTATUS ZwSetValueKey(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, ULONG, PVOID, ULONG, PULONG);
NTSTATUS ZwCreateFile(PHANDLE, ULONG, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
#define PASSIVE_LEVEL 0
KIRQL KeGetCurrentIrql(void);
NTSTATUS ZwQueryInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
NTSTATUS ZwReadFile(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
NTSTATUS ZwClose(HANDLE);
PVOID ExAllocatePoolWithTag(ULONG, size_t, ULONG);
VOID ExFreePool(PVOID);
VOID ObReferenceObject(PVOID);
VOID ObDereferenceObject(PVOID);
ULONG DbgPrint(const char *, ...);
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING);
NTSTATUS NTAPI IoWMIRegistrationControl(PDEVICE_OBJECT, ULONG);
VOID RtlInitUnicodeString(PUNICODE_STRING, PCWSTR);
NTSTATUS NTAPI RtlAnsiStringToUnicodeString(PUNICODE_STRING, const ANSI_STRING *, BOOLEAN);
NTSTATUS NTAPI RtlUnicodeStringToAnsiString(ANSI_STRING *, const UNICODE_STRING *, BOOLEAN);
#ifdef WKW120_W600
#define KernelMode 0
LONG InterlockedCompareExchange(PLONG, LONG, LONG);
LONG InterlockedExchange(PLONG, LONG);
NTSTATUS KeDelayExecutionThread(int, BOOLEAN, PLARGE_INTEGER);
typedef VOID (NTAPI *PWORKER_THREAD_ROUTINE)(PVOID);
#endif
#endif
