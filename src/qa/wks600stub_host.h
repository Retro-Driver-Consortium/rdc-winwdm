/* Kernel stand-ins for the XP-to-Vista WDM adoption stub's host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKS600STUB_HOST_H
#define WINWDM_QA_WKS600STUB_HOST_H

#include <stddef.h>
#include <stdint.h>

#define VOID void
#define NTAPI
#define FASTCALL
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, KIRQL;
typedef uint16_t USHORT;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, NTSTATUS, *PLONG;
LONG InterlockedIncrement(volatile LONG *value);
LONG InterlockedDecrement(volatile LONG *value);
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR;
typedef size_t SIZE_T;
typedef wchar_t WCHAR, *PWSTR;
typedef const WCHAR *PCWSTR;
typedef const char *PCSTR;
typedef void *HANDLE, **PHANDLE;
typedef struct _DEVICE_OBJECT *PDEVICE_OBJECT;

typedef struct {
    USHORT Length, MaximumLength;
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef union {
    struct {
        ULONG LowPart;
        LONG HighPart;
    };
    int64_t QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

LONG InterlockedCompareExchange(volatile LONG *value, LONG exchange, LONG compare);
LONG InterlockedExchange(volatile LONG *value, LONG exchange);
#define KernelMode 0
NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, PLARGE_INTEGER delay);

typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

#define InitializeObjectAttributes(p, n, a, r, s) \
    do { \
        (p)->Length = sizeof(OBJECT_ATTRIBUTES); \
        (p)->RootDirectory = (r); \
        (p)->ObjectName = (n); \
        (p)->Attributes = (a); \
        (p)->SecurityDescriptor = (s); \
        (p)->SecurityQualityOfService = NULL; \
    } while (0)

typedef struct { ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef struct {
    ULONG TitleIndex, Type, DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;
typedef struct { LARGE_INTEGER EndOfFile; } FILE_STANDARD_INFORMATION;
typedef struct DRIVER_OBJECT {
    VOID (NTAPI *DriverUnload)(struct DRIVER_OBJECT *);
    PVOID Extension;
    int Unloads;
    PVOID DriverStart;                  /* the carrier's (record 0127): its image as the system mapped it */
    ULONG DriverSize;
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef int WORK_QUEUE_TYPE;
typedef struct _WORK_QUEUE_ITEM {
    struct { PVOID Flink, Blink; } List;
    VOID (*WorkerRoutine)(PVOID);
    PVOID Parameter;
} WORK_QUEUE_ITEM;
typedef VOID (NTAPI *PWORKER_THREAD_ROUTINE)(PVOID);

#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xc000007aU)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5U)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001U)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034U)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003aU)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xc0000035U)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009aU)
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xc000026eU)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023U)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005U)
#define TRUE 1
#define FALSE 0
#define REG_SZ 1
#define REG_DWORD 4
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184L)
#define KeyValuePartialInformation 2
#define FileStandardInformation 5
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_SHARE_READ 0x1
#define FILE_OPEN 0x1
#define FILE_SYNCHRONOUS_IO_NONALERT 0x20
#define FILE_NON_DIRECTORY_FILE 0x40
#define GENERIC_READ 0x80000000U
#define SYNCHRONIZE 0x00100000
#define OBJ_CASE_INSENSITIVE 0x40
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define KEY_READ 0x20019
#define REG_OPTION_NON_VOLATILE 0
#define NonPagedPool 0
#define FIELD_OFFSET(t, f) offsetof(t, f)
#define FALSE 0
#define TRUE 1

NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT, PVOID);
NTSTATUS ZwOpenKey(PHANDLE, ULONG, POBJECT_ATTRIBUTES);
NTSTATUS ZwCreateKey(PHANDLE, ULONG, POBJECT_ATTRIBUTES, ULONG, PUNICODE_STRING, ULONG, PULONG);
NTSTATUS ZwSetValueKey(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, ULONG, PVOID, ULONG, PULONG);
NTSTATUS ZwCreateFile(PHANDLE, ULONG, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
                      ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
NTSTATUS ZwQueryInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
NTSTATUS ZwReadFile(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG,
                    PLARGE_INTEGER, PULONG);
NTSTATUS ZwClose(HANDLE);
PVOID ExAllocatePoolWithTag(ULONG, SIZE_T, ULONG);
VOID ExFreePoolWithTag(PVOID, ULONG);
VOID ObReferenceObject(PVOID);
VOID ObDereferenceObject(PVOID);
ULONG DbgPrint(const char *, ...);
PVOID NTAPI MmGetSystemRoutineAddress(PUNICODE_STRING);
VOID RtlInitUnicodeString(PUNICODE_STRING, PCWSTR);

/* The x64 carrier (design record 0127, section 4.1; kernel/wkcarload.c). */
typedef ULONG ACCESS_MASK;
typedef int64_t LONGLONG;
typedef uint64_t ULONG64, *PULONG64;
typedef struct { BOOLEAN DeleteFile; } FILE_DISPOSITION_INFORMATION;
typedef struct { LARGE_INTEGER EndOfFile; } FILE_END_OF_FILE_INFORMATION;
typedef struct {
    ULONG dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    WCHAR szCSDVersion[128];
} RTL_OSVERSIONINFOW, *PRTL_OSVERSIONINFOW;
#define PagedPool 1
#define REG_EXPAND_SZ 2
#define REG_CREATED_NEW_KEY 1
#define REG_OPTION_VOLATILE 1
#define KEY_ALL_ACCESS 0xF003F
#define DELETE 0x00010000
#define GENERIC_WRITE 0x40000000U
#define FILE_CREATE 0x2
#define FILE_WRITE_THROUGH 0x2
#define FileEndOfFileInformation 20
#define FileDispositionInformation 13
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xc000010eU)
#define STATUS_CANNOT_DELETE ((NTSTATUS)0xc0000121U)
NTSTATUS ZwWriteFile(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
NTSTATUS ZwSetInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
NTSTATUS ZwDeleteKey(HANDLE);
NTSTATUS ZwLoadDriver(PUNICODE_STRING);
NTSTATUS ZwUnloadDriver(PUNICODE_STRING);
NTSTATUS RtlGetVersion(PRTL_OSVERSIONINFOW);

#endif
