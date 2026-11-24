/* Plug and Play notification on both backends (wdmnotify.c; design record
 * 0005, section 3.7): registrations and their calls. A target is the Plug
 * and Play manager's node, opaque here.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMNOTIFY_H
#define WINWDM_WDMNOTIFY_H

typedef NTSTATUS (NTAPI *WK_NOTIFY_CALL)(PVOID structure, PVOID context);
#define WK_NOTIFY_PROFILE   1                 /* IO_NOTIFICATION_EVENT_CATEGORY's values */
#define WK_NOTIFY_INTERFACE 2
#define WK_NOTIFY_TARGET    3
NTSTATUS WkNotifyAdd(ULONG category, const GUID *interfaceClass, PVOID target, PFILE_OBJECT file,
    PDRIVER_OBJECT driver, WK_NOTIFY_CALL call, PVOID context, PVOID *entry);
NTSTATUS WkNotifyRemove(PVOID entry);
/* A number later than every registration's and event's before it. */
ULONG WkNotifySequence(VOID);
/* An interface enabled or disabled at sequence, to the registrations of its
 * class made before that; with only, to that registration alone. */
VOID WkNotifyInterface(PVOID only, const GUID *interfaceClass, PUNICODE_STRING link, BOOLEAN arrival, ULONG sequence);
enum { WK_TARGET_QUERY_REMOVE, WK_TARGET_CANCELLED, WK_TARGET_COMPLETE };
/* The first refusal of a WK_TARGET_QUERY_REMOVE, when those asked have been
 * told of the cancellation; else success. WK_TARGET_CANCELLED reaches those
 * told of a query only. */
NTSTATUS WkNotifyTarget(PVOID target, ULONG event);
/* A driver's own event; refused when it is one of the three above. */
NTSTATUS WkNotifyCustom(PVOID target, PVOID structure);
#endif
