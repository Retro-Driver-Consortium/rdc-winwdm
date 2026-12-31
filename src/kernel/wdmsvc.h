/* WDM services whose answer is the same on both backends (design record
 * 0005, section 3.3), and what each backend gives them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMSVC_H
#define WINWDM_WDMSVC_H

#include "wdmrtl.h"

/* Ends with { 0, 0 }. */
extern const WK_RTL_EXPORT WkSvcExports[];

/* Supplied by each backend, beside WkRtlAllocate, whose memory may be paged:
 * memory that is never paged, for what is touched under WkSvcLock. WkSvcFree
 * takes either. */
PVOID WkSvcAllocate(ULONG bytes);
VOID WkSvcFree(PVOID block);
/* KeQueryTimeIncrement: the clock's period in 100 ns units. */
ULONG WkSvcTimeIncrement(VOID);
/* Serializes the instance numbers and the registrations (wdmnotify.c). A
 * spin lock: nothing paged is touched under it, a caller's memory included. */
KIRQL WkSvcLock(VOID);
PVOID NTAPI WkPoRegisterSystemState(PVOID handle, ULONG flags);
VOID NTAPI WkPoUnregisterSystemState(PVOID handle);
VOID WkSvcUnlock(KIRQL old);
/* IoGetDeviceProperty for DevicePropertyDeviceDescription; a short buffer
 * gives STATUS_BUFFER_TOO_SMALL and the bytes needed. */
NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed);
/* The dword after the counter a driver is given holds the busy periods its
 * device is in (record 0218). The driver host changes it at any IRQL, by
 * interlocked steps; while it is above 0 the tick leaves the counter alone. */
#define WK_IDLE_BUSY 1
/* Idle detection (wdmpower.c; design record 0185, section 1): the two
 * backends' own. The standalone 1.20 image has the rest of wdmpower.c only,
 * and a host test asks for it by the name. */
#if !defined(WK_PO_IDLE) && !defined(WK_HOST_TEST) && (defined(WK_HOST) || defined(WK_VMM))
#define WK_PO_IDLE
#endif
#ifdef WK_PO_IDLE
PULONG NTAPI WkPoRegisterDeviceForIdleDetection(PDEVICE_OBJECT device, ULONG conservation,
    ULONG performance, DEVICE_POWER_STATE state);
VOID WkPoIdleForget(PDEVICE_OBJECT device);
VOID WkPoIdleTick(VOID);
VOID WkPoIdleOpen(VOID);
VOID WkPoIdleClose(VOID);
VOID WkPoIdleRun(VOID);
/* What each backend gives them. The first four are called under WkSvcLock:
 * they take no lock that is held where WkSvcLock is taken, and let go of no
 * reference whose last release would take it. */
ULONG WkSvcIncrement(volatile ULONG *cell);     /* the exact result */
BOOLEAN WkSvcDeviceRefused(PDEVICE_OBJECT device);
DEVICE_POWER_STATE WkSvcDevicePowerState(PDEVICE_OBJECT device);    /* PowerDeviceUnspecified: not known */
NTSTATUS WkSvcRequestPower(PDEVICE_OBJECT device, DEVICE_POWER_STATE state);
VOID WkSvcIdleWake(VOID);
#define WK_IDLE_FOREVER 0xffffffffUL
VOID WkSvcIdleWait(ULONG milliseconds);         /* for the wake, or as long */
ULONG WkSvcIdleClock(VOID);                     /* milliseconds, wrapping */
VOID WkSvcIdleStart(VOID);                      /* the thread; without one, detection stays off */
#endif
/* Keeps a driver while it has a registration. */
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver);
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver);
#ifdef WK_HOST
/* Pins the callback image between admission and the end of rundown. */
PVOID WkSvcCallEnter(PDRIVER_OBJECT driver);
VOID WkSvcCallLeave(PVOID token);
#endif
#endif
