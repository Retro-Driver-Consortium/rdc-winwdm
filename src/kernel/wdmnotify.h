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
/* With prime the registration is held, and notices wait for it, until
 * WkNotifyPrimed: between, WkNotifyExisting tells it of what there is. */
NTSTATUS WkNotifyAdd(ULONG category, const GUID *interfaceClass, PVOID target, PFILE_OBJECT file,
    PDRIVER_OBJECT driver, WK_NOTIFY_CALL call, PVOID context, BOOLEAN prime, PVOID *entry);
VOID WkNotifyExisting(PVOID entry, const GUID *interfaceClass, PUNICODE_STRING link);
VOID WkNotifyPrimed(PVOID entry);
NTSTATUS WkNotifyRemove(PVOID entry);
NTSTATUS WkNotifyRemoveEx(PVOID entry);
/* A number later than every registration's and event's before it. */
ULONG WkNotifySequence(VOID);

/* Interfaces' changes, told in order to the registrations of their class made
 * before them. All memory is taken by WkNoticePrepare, before the interface
 * is enabled (NULL: the enabling is refused); then the arrival, or
 * WkNoticeDiscard, and later the removal, cannot fail. owner is the device's
 * node; an arrival is held until WkNoticeStarted(owner) when the device has
 * not started, and goes with WkNoticeDrop(owner). TRUE when there is something
 * for WkNoticeTell, which the backend calls in a thread of its own, and again
 * after a while when it returns FALSE. The backend serializes a change with a
 * registration that lists what exists, so that each interface is told once.
 * Links given to WkNoticeRemoval and WkNoticeHeld are in memory that is never
 * paged. */
struct _WK_NOTICE *WkNoticePrepare(const GUID *interfaceClass, PUNICODE_STRING link);
VOID WkNoticeDiscard(struct _WK_NOTICE *notice);
BOOLEAN WkNoticeArrival(struct _WK_NOTICE *notice, PVOID owner, BOOLEAN started);
BOOLEAN WkNoticeRemoval(PUNICODE_STRING link);
BOOLEAN WkNoticeHeld(PUNICODE_STRING link);
BOOLEAN WkNoticeStarted(PVOID owner);
VOID WkNoticeDrop(PVOID owner);
BOOLEAN WkNoticeTell(VOID);
enum { WK_TARGET_QUERY_REMOVE, WK_TARGET_CANCELLED, WK_TARGET_COMPLETE };
/* The first refusal of a WK_TARGET_QUERY_REMOVE, when those asked have been
 * told of the cancellation; else success. WK_TARGET_CANCELLED reaches those
 * told of a query only. */
NTSTATUS WkNotifyTarget(PVOID target, ULONG event);
/* A driver's own event; refused when it is one of the three above. */
NTSTATUS WkNotifyCustom(PVOID target, PVOID structure);
/* A change of the hardware profile, told to every registration for them, on
 * one thread and in the order the events came (design record 0185, section
 * 4.3). A query's refusal goes to refused, its driver held for the call, and
 * stops nothing: Windows 95 is not told of it. WK_PROFILE_LOST stands for
 * events that were lost: what was asked before it is closed as cancelled. */
enum { WK_PROFILE_QUERY = 1, WK_PROFILE_CHANGED, WK_PROFILE_CANCELLED, WK_PROFILE_LOST };
typedef VOID (*WK_PROFILE_REFUSED)(PDRIVER_OBJECT driver, NTSTATUS status);
VOID WkNotifyProfile(ULONG event, WK_PROFILE_REFUSED refused);
/* WkNotifyCustom's checks of the structure alone, which take no lock: up to
 * DISPATCH_LEVEL on memory that is never paged. */
NTSTATUS WkNotifyCustomCheck(PVOID structure);
#endif
