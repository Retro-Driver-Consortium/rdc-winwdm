/* Names the kernel sources take from a DDK later than the Windows 2000 DDK,
 * which the MSVC build compiles against (design record 0028, section 6):
 * each defined here only when the DDK has not, with the value WDK 7.1 gives
 * it (inc/ddk/wdm.h). Included after the DDK's own headers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DDK_H
#define WK_DDK_H

/* The 2000 DDK's ntddk.h carries every name of its wdm.h but does not mark
 * wdm.h as read; a later #include <wdm.h> (portcls.h has one) would declare
 * every type again. Marked read here once ntddk.h is in. */
#if defined(_MSC_VER) && defined(_NTDDK_) && !defined(_WDMDDK_)
#define _WDMDDK_
#endif

/* ks.h declares its GUIDs as DEFINE_GUIDEX gives them, EXTERN_C const
 * CDECL GUID; only the user-mode windef.h defines CDECL. On data the
 * convention means nothing (MSVC ignores it, warning C4229), so empty. */
#if defined(_MSC_VER) && !defined(CDECL)
#define CDECL
#endif

/* The 2000 DDK's ntddk.h sets POOL_TAGGING and maps ExAllocatePool and
 * ExAllocatePoolWithQuota to their tagged forms, which the import lists do
 * not hold; the untagged routines, as MinGW's DDK calls them. */
#if defined(_MSC_VER) && defined(POOL_TAGGING)
#undef ExAllocatePool
#undef ExAllocatePoolWithQuota
#endif

/* MinGW's DDK clears the lock inline; the Windows 2000 DDK imports the
 * routine, which the import lists do not hold. A zero lock is unlocked. */
#if defined(_MSC_VER)
#undef KeInitializeSpinLock
#define KeInitializeSpinLock(lock) ((void)(*(lock) = 0))
#endif

/* A message-signalled interrupt's flag (Windows Vista's), which PcNewInterruptSync refuses. */
#ifndef CM_RESOURCE_INTERRUPT_MESSAGE
#define CM_RESOURCE_INTERRUPT_MESSAGE 2
#endif

#ifndef STATUS_CONTINUE_COMPLETION
#define STATUS_CONTINUE_COMPLETION STATUS_SUCCESS
#endif

/* The names the driver host takes from later DDKs (WDK 7.1's inc/ddk/wdm.h
 * and inc/api/ntstatus.h), for the 2000 DDK. */
#ifndef STATUS_DEBUGGER_INACTIVE
#define STATUS_DEBUGGER_INACTIVE ((NTSTATUS)0xC0000354L)
#endif
#ifndef STATUS_FILE_TOO_LARGE
#define STATUS_FILE_TOO_LARGE ((NTSTATUS)0xC0000904L)
#endif
#ifndef CmResourceTypeMemoryLarge
#define CmResourceTypeMemoryLarge 7
#endif
#ifndef POWER_SYSTEM_MAXIMUM
#define POWER_SYSTEM_MAXIMUM 7
#endif
#if defined(_MSC_VER)
/* Two values of DEVICE_REGISTRY_PROPERTY after the 2000 DDK's last. */
#define DevicePropertyInstallState ((DEVICE_REGISTRY_PROPERTY)0x12)
#define DevicePropertyRemovalPolicy ((DEVICE_REGISTRY_PROPERTY)0x13)
#endif
#if (defined(_MSC_VER) && !defined(WK_WDK71)) || defined(WK_XP_QUEUE_HOST_TEST)
/* WDK 7.1's wdm.h already declares the XP queued spin lock types. */
typedef struct _KSPIN_LOCK_QUEUE {
    struct _KSPIN_LOCK_QUEUE * volatile Next;
    PKSPIN_LOCK volatile Lock;
} KSPIN_LOCK_QUEUE, *PKSPIN_LOCK_QUEUE;
typedef struct _KLOCK_QUEUE_HANDLE {
    KSPIN_LOCK_QUEUE LockQueue;
    KIRQL OldIrql;
} KLOCK_QUEUE_HANDLE, *PKLOCK_QUEUE_HANDLE;
#endif
#if defined(_MSC_VER)
/* An S-list's entry, as WDK 7.1 names it on x86. */
#define SLIST_ENTRY SINGLE_LIST_ENTRY
#define _SLIST_ENTRY _SINGLE_LIST_ENTRY
#define PSLIST_ENTRY PSINGLE_LIST_ENTRY
#endif

#endif
