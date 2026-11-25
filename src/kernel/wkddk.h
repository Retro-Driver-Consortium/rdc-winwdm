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

#endif
