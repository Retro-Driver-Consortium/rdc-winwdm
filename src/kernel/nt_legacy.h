/* All x86 NT releases export the original stdcall names. Later DDK inline
 * aliases select fastcall entry points which the early kernels do not export. */
#ifndef WK_NT_LEGACY_H
#define WK_NT_LEGACY_H
#ifdef _MSC_VER
/* The Windows 2000 DDK has no ntifs.h; the one name used from it is
 * declared below (design record 0028, section 6). */
#include <ntddk.h>
#else
#include <ntifs.h>
#endif
#include "wkcc.h"
#include "wkddk.h"
#undef IoCallDriver
#undef IoCompleteRequest
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
#undef ObDereferenceObject
#undef IoSetCancelRoutine
NTKERNELAPI NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT device, PIRP irp);
NTKERNELAPI VOID NTAPI IoCompleteRequest(PIRP irp, CCHAR boost);
NTHALAPI VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL oldIrql);
NTHALAPI VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL oldIrql);
NTKERNELAPI LONG_PTR NTAPI ObDereferenceObject(PVOID object);
NTSYSAPI NTSTATUS NTAPI NtWaitForSingleObject(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout);
#ifdef _MSC_VER
/* MinGW's DDK clears the lock inline; the Windows 2000 DDK imports the
 * routine, which the import lists do not hold. A zero lock is unlocked. */
#undef KeInitializeSpinLock
#define KeInitializeSpinLock(lock) ((void)(*(lock) = 0))
#endif
#define IoSetCancelRoutine(irp,routine) ((PDRIVER_CANCEL)WK_XCHG_PTR(&(irp)->CancelRoutine,(routine)))
#endif
