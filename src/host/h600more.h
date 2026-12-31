/* The small WDM 6.00 names of record 0218, exact on NT 3.1 to 4.0.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_600_MORE_H
#define WH_600_MORE_H

VOID Wh600MoreInit(VOID);

/* Rundown protection. The driver's EX_RUNDOWN_REF is one pointer-sized cell
 * (WDK 7.1 wdm.h), the cache-aware form one such cell too. */
VOID FASTCALL Wh600RundownInitialize(PVOID rundown);
BOOLEAN FASTCALL Wh600RundownAcquire(PVOID rundown);
BOOLEAN FASTCALL Wh600RundownAcquireEx(PVOID rundown, ULONG count);
VOID FASTCALL Wh600RundownRelease(PVOID rundown);
VOID FASTCALL Wh600RundownReleaseEx(PVOID rundown, ULONG count);
VOID FASTCALL Wh600RundownCompleted(PVOID rundown);
VOID FASTCALL Wh600RundownWait(PVOID rundown);

typedef PVOID (NTAPI *WH600_TAGGED_POOL)(POOL_TYPE, SIZE_T, ULONG);
PVOID Wh600RundownAllocate(WH600_TAGGED_POOL allocate, ULONG type, ULONG tag);

/* Names that hand their arguments to a routine the host gives a hosted driver
 * under another name. Wh600ForwardReady finds that routine and keeps it, so
 * that a call at DISPATCH_LEVEL looks nothing up; without it, or for a name
 * that is not one of these, it is FALSE and the name is not supplied. */
typedef PVOID (*WH600_LOOKUP)(const char *name);
BOOLEAN Wh600ForwardReady(const char *name, WH600_LOOKUP lookup);

/* The tag of the Ob names marks a reference for the reference trace of
 * Windows 7's debugger, which these systems do not have. */
NTSTATUS NTAPI Wh600ReferenceByHandleTag(HANDLE handle, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    ULONG tag, PVOID *object, PVOID information);
NTSTATUS NTAPI Wh600ReferenceByPointerTag(PVOID object, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    ULONG tag);
LONG_PTR FASTCALL Wh600ReferenceTag(PVOID object, ULONG tag);
LONG_PTR FASTCALL Wh600DereferenceTag(PVOID object, ULONG tag);

BOOLEAN NTAPI Wh600AllApcsDisabled(VOID);
VOID FASTCALL Wh600AcquireMutexUnsafe(PVOID mutex);
VOID FASTCALL Wh600ReleaseMutexUnsafe(PVOID mutex);
KIRQL FASTCALL Wh600AcquireLockForDpc(PKSPIN_LOCK lock);
VOID FASTCALL Wh600ReleaseLockForDpc(PKSPIN_LOCK lock, KIRQL old);
VOID FASTCALL Wh600AcquireQueuedLockForDpc(PKSPIN_LOCK lock, PVOID handle);
VOID FASTCALL Wh600ReleaseQueuedLockForDpc(PVOID handle);

/* A number of items whose array would not fit in the address space. */
BOOLEAN Wh600PcwTooMany(ULONG count, ULONG bytes);
NTSTATUS NTAPI Wh600PcwAddInstance(PVOID buffer, PVOID name, ULONG id, ULONG count, PVOID data);
ULONG Wh600TextBytes(PCWSTR text);

NTSTATUS NTAPI Wh600CreatePowerRequest(PVOID *request, PDEVICE_OBJECT device, PVOID reason);
NTSTATUS NTAPI Wh600SetPowerRequest(PVOID request, ULONG type);
NTSTATUS NTAPI Wh600ClearPowerRequest(PVOID request, ULONG type);
VOID NTAPI Wh600DeletePowerRequest(PVOID request);

/* ExInterlockedFlushSList as Wh600ForwardReady found it. */
PVOID Wh600FlushList(VOID);
BOOLEAN NTAPI Wh600CoalescableTimer(PVOID timer, LARGE_INTEGER due, ULONG period, ULONG tolerance, PVOID dpc);

/* The processors of an interrupt: those it was connected for that run.
 * A mask of 0 is an interrupt the host did not connect. */
NTSTATUS Wh600InterruptAffinity(KAFFINITY connected, KAFFINITY active, KAFFINITY *mask);

/* The case rules of Windows 7. */
WCHAR NTAPI Wh600DowncaseChar(WCHAR c);
LONG NTAPI Wh600CompareStrings(const WCHAR *a, SIZE_T na, const WCHAR *b, SIZE_T nb, BOOLEAN ignoreCase);

/* KdChangeOption for a kernel whose debugger is or is not enabled. */
NTSTATUS Wh600KdOption(BOOLEAN debugger, ULONG option, ULONG inBytes, const VOID *in, ULONG outBytes,
    const VOID *out);
/* KdDebuggerNotPresent as the kernel keeps it, from its two variables; the
 * second can be missing. */
BOOLEAN Wh600NoDebugger(const volatile BOOLEAN *enabled, const volatile BOOLEAN *absent);
ULONG Wh600WithinLimits(ULONG_PTR low, ULONG_PTR high, ULONG_PTR start, SIZE_T bytes);

NTSTATUS NTAPI Wh600RegisterContainer(ULONG kind, PVOID callback, const VOID *information, ULONG bytes, PVOID *registration);
VOID NTAPI Wh600UnregisterContainer(PVOID registration);
NTSTATUS NTAPI Wh600ContainerInformation(ULONG kind, PVOID container, PVOID buffer, ULONG bytes);

/* XSTATE_SAVE and KFLOATING_SAVE both have 32 bytes on x86. */
NTSTATUS NTAPI Wh600SaveExtendedState(ULONGLONG mask, PVOID save);
VOID NTAPI Wh600RestoreExtendedState(PVOID save);


#endif
