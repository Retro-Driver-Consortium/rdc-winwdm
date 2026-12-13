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
/* Keeps a driver while it has a registration. */
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver);
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver);
#ifdef WK_HOST
/* Pins the callback image between admission and the end of rundown. */
PVOID WkSvcCallEnter(PDRIVER_OBJECT driver);
VOID WkSvcCallLeave(PVOID token);
#endif
#endif
