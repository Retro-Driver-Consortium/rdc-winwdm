/* Route C loader interface, design record 0085.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6SYS_H
#define WINWDM_WKN6SYS_H

#include <ntddk.h>
#include "ndis6abi.h"
#include "../kernel/pebind.h"

#ifdef WKN6_TRACE
void WkN6SysTrace(const char *text);
void WkN6SysTraceValue(const char *label, ULONG value);
ULONG WkN6SysTraceTickMs(void);
#endif

/* Record 0118: one line of the layer's hardware code on the debug console
 * the rig captures, in every build; any IRQL. */
void WkN6SysDebugLine(const char *text);

extern const WKPB_ENTRY WkN6Exports[];
extern const unsigned long WkN6ExportsCount;

/* Call at PASSIVE_LEVEL around the loader's lifetime. The work device
 * remains live until after every vendor image has been withdrawn. */
WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT workDevice);
/* FALSE leaves a native registration live. Retain the image and work
 * device and call again after the native control device can be deleted. */
int WkN6SysStop(void);
VOID WkN6SysReadSetup(void);

/* Pass the image's named NDIS.SYS imports before binding. The native
 * resolver supplies common names and remains live for the duration of bind. */
int WkN6SysSelectResolver(const char *const *names, unsigned count,
    const WKPB_RESOLVER *native, WKPB_RESOLVER *resolver);

/* Always report DriverEntry's result before publishing the DriverObject
 * to PnP or freeing the vendor image after a failed entry. */
VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT object, NTSTATUS status);

#ifdef WK_W120_THREAD_ROUTE_0150
int WkN6Sys9xRoute0150Bound(void);
#endif

#ifdef WKN6_ROUTE_9X
/* WKN6R.SYS (design record 0119): the loader (wkn6load9x.c) gives the glue
 * the SYSTEM.INI level text WKN51.VXD read (NULL: no setting) and its
 * debug-port line writer, "label" followed by the value in hex. */
const char *WkN6Sys9xLevelText(void);
/* The first Net instance's DriverDesc: one static per loaded WKN6R stub, held until its drivers are withdrawn. */
const char *WkN6Sys9xDriverDescription(void);
PCWSTR WkN6Sys9xDriverInstanceName(void);
void WkN6Sys9xTrace(const char *label, ULONG value);
void WkN6Sys9xTracePair(const char *first, ULONG one, const char *second, ULONG two);
BOOLEAN NTAPI WkN6Sys9xInsertPrivateDpc(PKDPC dpc, PVOID first, PVOID second);
/* Record 0119, amendment "Stall polls at PASSIVE_LEVEL": the loader's stall
 * form, and its wait held off while quiet is set (the image's shutdown). */
void WkN6Sys9xStall(ULONG microseconds);
void WkN6Sys9xStallQuiet(int quiet);
/* Record 0119, section 4.7: WKN51.VXD calls the listener with a Net-class
 * devnode's CONFIG_ function and subfunction before NDIS.VXD's handler
 * (CONFIGMG.H); the devnode of a physical device object is NTKERN's. */
typedef VOID (NTAPI *WKN6_9X_REMOVAL)(ULONG node, ULONG function, ULONG sub);
ULONG WkN6Sys9xDevNode(PDEVICE_OBJECT pdo);
int WkN6Sys9xSeRegistration(void);
int WkN6Sys9xNativeRwLock(void);
int WkN6Sys9xSePages(void);
int WkN6Sys9xTryPool(POOL_TYPE pool, SIZE_T size, PVOID *result);
int WkN6Sys9xTryFree(PVOID address);
#ifdef WKN6_PAGEWATCH
/* DIAGNOSTIC trace build (wkn6rpages.h): the page-route blocks' page
 * entries read again at the layer's entries. decision: 'A' given out,
 * 'E' a free entered, 'R' kept by the reserve, 'H' held, 'P' the page
 * route's, 'X' refused, 'N' passed to the native free. */
void WkN6Sys9xWatchNote(const char *what, PVOID address, PVOID pc, ULONG decision);
void WkN6Sys9xPageWatch(const char *where, PVOID pc);
#define SYS9X_WATCH_NOTE(what, address, pc, decision) \
    WkN6Sys9xWatchNote(what, (PVOID)(address), (PVOID)(pc), (ULONG)(decision))
#define SYS9X_PAGE_WATCH(where, pc) WkN6Sys9xPageWatch(where, (PVOID)(pc))
/* The caller's return address, from a function's first stack parameter. */
#if defined(__GNUC__)
#define SYS9X_WATCH_CALLER(first) ((void)&(first), __builtin_return_address(0))
#else
#define SYS9X_WATCH_CALLER(first) (((PVOID *)&(first))[-1])
#endif
#else
#define SYS9X_WATCH_NOTE(what, address, pc, decision) ((void)0)
#define SYS9X_PAGE_WATCH(where, pc) ((void)0)
#define SYS9X_WATCH_CALLER(first) NULL
#endif
/* The route's record of the blocks it gives out (wkn6rlive.h). */
void WkN6Sys9xLivePrepare(void);
void WkN6Sys9xLiveAdd(PVOID address, int kind);
/* LiveAdd's kind for a request of size bytes: 1, 0 bytes asked (served as
 * 1); 2, a page or more (its address kept after the free, wkn6rlive.h). */
#define WkN6Sys9xLiveKind(size) ((!(size) ? 1 : 0) | ((size) >= 0x1000 ? 2 : 0))
void WkN6Sys9xZeroReport(void);
/* The reserve behind the other allocation entries (record 0134). */
void WkN6Sys9xReservePrepare(void);
PVOID WkN6Sys9xReserveFallback(SIZE_T bytes);
int WkN6Sys9xReserveFree(PVOID address, int live);
/* Frees held while the vendor's MiniportInitializeEx runs (record 0134):
 * 1 when the free was taken and will be made, by free, when it returns. */
typedef VOID (*WKN6_SYS9X_HELD_FREE)(PVOID address, ULONG_PTR one, ULONG_PTR two);
int WkN6Sys9xHoldFree(WKN6_SYS9X_HELD_FREE free, PVOID address, ULONG_PTR one, ULONG_PTR two);
/* 1: a free of address is held; a second free of it must reach nothing. */
int WkN6Sys9xHeld(PVOID address);
int WkN6Sys9xLiveTake(PVOID address);
/* VMM's heap faults on a request of 0 bytes (its bucket is (size-1)>>4);
 * Windows' pool serves one. The route asks for 1 byte instead. */
#define WkN6Sys9xPoolBytes(size) ((size) ? (size) : 1)
ULONG WkN6Sys9xRouteDevNode(PDEVICE_OBJECT pdo);
typedef int (NTAPI *WKN6_9X_SE_REMOVAL)(ULONG node, ULONG function, ULONG sub);
ULONG WkN6Sys9xRouteSeDevNode(PDEVICE_OBJECT pdo, WKN6_9X_SE_REMOVAL listener);
void WkN6Sys9xDropDevNode(ULONG node);
int WkN6Sys9xListenRemoval(WKN6_9X_REMOVAL listener, ULONG node);
#endif
/* The loader's own entries (the system's dispatch from before the vendor's entry and an AddDevice that
 * refuses), set before the vendor's entry runs: a withdrawal that follows the system's unload of the
 * driver, the vendor's unload having run, puts these in rather than the vendor's, since the loader may
 * already have returned from its unload (withdrawal pending) and nothing else would replace them. */
VOID WkN6SysSetRetiredEntries(PDRIVER_DISPATCH const *dispatch, PDRIVER_ADD_DEVICE addDevice);
#ifndef SYS9X_PAGE_WATCH
/* Builds without the 98 family's page route. */
#define SYS9X_WATCH_NOTE(what, address, pc, decision) ((void)0)
#define SYS9X_PAGE_WATCH(where, pc) ((void)0)
#define SYS9X_WATCH_CALLER(first) NULL
#endif

#endif
