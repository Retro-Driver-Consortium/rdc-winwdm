/* Stand-in WDM declarations for the host tests of the small units
 * kernel/irp.c, kernel/vxd_worker.c and kernel/ks_property.c. Only the names
 * those modules use are declared, with the DDK's field names; sizes are the
 * host's, which the logic under test does not depend on. Written in C90 so
 * that the suites also build under a strict C90 host compiler.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_UNITS_NTDDK_H
#define WINWDM_QA_UNITS_NTDDK_H
#include <stddef.h>
#include <string.h>

#define NTAPI
#define FASTCALL
#define NTKERNELAPI
#define NTHALAPI
#define NTSYSAPI
#define DECLSPEC_IMPORT
#define IN
#define OUT
#define OPTIONAL

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR;
typedef const char *PCSTR;
typedef short CSHORT;
typedef unsigned short USHORT, *PUSHORT, WCHAR, *PWSTR, *PWCH;
typedef unsigned int ULONG, *PULONG;
typedef int LONG, *PLONG, NTSTATUS;
typedef unsigned long ULONG_PTR;
typedef long LONG_PTR;
typedef ULONG_PTR KSPIN_LOCK, *PKSPIN_LOCK;
typedef ULONG_PTR SIZE_T, *PSIZE_T;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;
typedef enum { NonPagedPool, PagedPool } POOL_TYPE;

typedef ULONG ACCESS_MASK;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { PUNICODE_STRING ObjectName; } OBJECT_ATTRIBUTES;
typedef enum { KeyValuePartialInformation = 2 } KEY_VALUE_INFORMATION_CLASS;
typedef struct { ULONG TitleIndex, Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;

#define FIELD_OFFSET(type, field) offsetof(type, field)
#define KEY_QUERY_VALUE 1
#define REG_SZ 1
#define InitializeObjectAttributes(attrs, name, flags, root, sd) ((attrs)->ObjectName = (name))
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003AL)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)

void RtlInitUnicodeString(PUNICODE_STRING, const WCHAR *);
PVOID ExAllocatePool(POOL_TYPE, SIZE_T);
VOID ExFreePool(PVOID);
NTSTATUS ZwOpenKey(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);
NTSTATUS ZwClose(HANDLE);

typedef struct { ULONG LowPart; LONG HighPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _FILE_OBJECT;
struct _IRP;
struct _IO_REMOVE_LOCK;
typedef struct _DEVICE_OBJECT DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct _DRIVER_OBJECT DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct _FILE_OBJECT FILE_OBJECT, *PFILE_OBJECT;
typedef struct _IRP IRP, *PIRP;
typedef struct _IO_REMOVE_LOCK IO_REMOVE_LOCK, *PIO_REMOVE_LOCK;
typedef VOID (*PDRIVER_CANCEL)(PDEVICE_OBJECT device, PIRP irp);
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(PDEVICE_OBJECT device, PIRP irp, PVOID context);

/* The parts of the stack location the three units read. */
typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction;
    UCHAR MinorFunction;
    UCHAR Flags;
    UCHAR Control;
    union {
        struct {
            ULONG OutputBufferLength;
            ULONG InputBufferLength;
            ULONG IoControlCode;
            PVOID Type3InputBuffer;
        } DeviceIoControl;
    } Parameters;
    PDEVICE_OBJECT DeviceObject;
    PFILE_OBJECT FileObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

/* The parts of the packet the three units read or write. */
struct _IRP {
    CSHORT Type;
    USHORT Size;
    ULONG Flags;
    IO_STATUS_BLOCK IoStatus;
    UCHAR PendingReturned;
    CCHAR StackCount;
    CCHAR CurrentLocation;
    BOOLEAN Cancel;
    KIRQL CancelIrql;
    UCHAR AllocationFlags;
    volatile PDRIVER_CANCEL CancelRoutine;
    struct {
        struct {
            PIO_STACK_LOCATION CurrentStackLocation;
        } Overlay;
    } Tail;
};

#define IO_TYPE_IRP 6
#define IRP_ASSOCIATED_IRP 0x08
#define SL_INVOKE_ON_CANCEL 0x20
#define SL_INVOKE_ON_SUCCESS 0x40
#define SL_INVOKE_ON_ERROR 0x80

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_INTEGER_OVERFLOW ((NTSTATUS)0xC0000095L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_INVALID_BUFFER_SIZE ((NTSTATUS)0xC0000206L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023L)
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define STATUS_NOT_FOUND ((NTSTATUS)0xC0000225L)
#define NT_SUCCESS(status) ((NTSTATUS)(status) >= 0)
#define MAXULONG 0xFFFFFFFFUL
#define TRUE 1
#define FALSE 0

#define RtlCopyMemory(destination, source, bytes) memcpy((destination), (source), (bytes))
#define RtlZeroMemory(destination, bytes) memset((destination), 0, (bytes))
#define IoSizeOfIrp(count) ((USHORT)(sizeof(IRP) + (unsigned)(count) * sizeof(IO_STACK_LOCATION)))
#define IoGetCurrentIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation)

#if defined(__GNUC__)
#define WK_QA_UNUSED __attribute__((unused))
#else
#define WK_QA_UNUSED
#endif
static WK_QA_UNUSED PDRIVER_CANCEL WkQaSetCancelRoutine(PIRP irp, PDRIVER_CANCEL routine)
{
    PDRIVER_CANCEL old = irp->CancelRoutine;
    irp->CancelRoutine = routine;
    return old;
}
#define IoSetCancelRoutine(irp, routine) WkQaSetCancelRoutine((irp), (routine))

/* kernel/irp.c reinitializes the packet through this routine; the NT kernel
 * and the VMM adapter (kernel/vxd_io.c) supply the real one, and the test
 * supplies its own. */
VOID NTAPI IoInitializeIrp(PIRP irp, USHORT size, CCHAR count);
PIRP NTAPI IoAllocateIrp(CCHAR count, BOOLEAN quota);
PIRP NTAPI IoMakeAssociatedIrp(PIRP master, CCHAR count);
VOID NTAPI IoFreeIrp(PIRP irp);
NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT device, PIRP irp);
VOID NTAPI IoCompleteRequest(PIRP irp, CCHAR boost);
VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old);
VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old);

/* The kernel and half routines kernel/vxd_worker.c implements for the VMM. */
VOID NTAPI KeInitializeSpinLock(PKSPIN_LOCK lock);
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock);
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL oldIrql);
VOID NTAPI IoAcquireCancelSpinLock(PKIRQL oldIrql);
VOID NTAPI IoReleaseCancelSpinLock(KIRQL oldIrql);
BOOLEAN NTAPI IoCancelIrp(PIRP irp);

#endif
