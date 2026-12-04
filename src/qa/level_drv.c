/* WKLVLA.SYS, WKLVLB.SYS and WKLVLIB.SYS: the override of the WDM level a
 * hosted image is told (design record 0006, section 10). One source, three
 * images:
 *
 *   WK_LEVEL_LIB      WKLVLIB.SYS, a library (export driver) whose
 *                     WkLevelAsk answers IoIsWdmVersionAvailable through
 *                     its own import
 *   WK_LEVEL_NAME     WKLVLA.SYS or WKLVLB.SYS: a driver with no device that
 *                     imports WkLevelAsk, and prints from DriverEntry and
 *                     again two seconds later, from a system worker
 *
 * Each line goes through DbgPrint, which the host copies to its log:
 *
 *   wklvl <name> <when>: own 1.0=<0|1> 1.10=<0|1> 1.20=<0|1>
 *       routine 1.0=.. 1.10=.. 1.20=.. library 1.0=.. 1.10=.. 1.20=.. usbdi <hex>
 *
 * "own" is the image's import, "routine" what MmGetSystemRoutineAddress
 * gives (the system-wide answer), "library" the answers WKLVLIB.SYS gives.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"

typedef BOOLEAN (NTAPI *IS_AVAILABLE)(UCHAR, UCHAR);

/* Three answers as one number: bit 0 for 1.0, bit 1 for 1.10, bit 2 for 1.20. */
static ULONG answers(IS_AVAILABLE ask)
{
    if (!ask) return 8;                /* no routine */
    return (ask(1, 0) ? 1u : 0u) | (ask(1, 0x10) ? 2u : 0u) | (ask(1, 0x20) ? 4u : 0u);
}

#ifdef WK_LEVEL_LIB

/* MSVC exports a stdcall name decorated (_Name@N) for __declspec(dllexport);
 * the MSVC build exports these by a .def under the names GNU ld gives them
 * (src/installer/build_msvc.py), so nothing is marked here. */
#ifdef _MSC_VER
#define WK_EXPORT
#else
#define WK_EXPORT __declspec(dllexport)
#endif

WK_EXPORT ULONG NTAPI WkLevelAsk(VOID)
{
    return answers(IoIsWdmVersionAvailable);
}

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    (void)path;
    DbgPrint("wklvl library: own %u\n", answers(IoIsWdmVersionAvailable));
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver; (void)path;
    return STATUS_SUCCESS;
}

#else

#ifdef _MSC_VER
/* The Windows 2000 DDK has no usb.h; usbdi.h holds what it declares. */
#include <usbdi.h>
#else
#include <usb.h>
#endif
#include <usbdlib.h>

__declspec(dllimport) ULONG NTAPI WkLevelAsk(VOID);

static KTIMER timer;
static KDPC dpc;
static WORK_QUEUE_ITEM work;

static VOID report(PCSTR when)
{
    UNICODE_STRING name;
    USBD_VERSION_INFORMATION usb;
    ULONG own = answers(IoIsWdmVersionAvailable), routine, library = WkLevelAsk();
    RtlInitUnicodeString(&name, L"IoIsWdmVersionAvailable");
    routine = answers((IS_AVAILABLE)MmGetSystemRoutineAddress(&name));
    RtlZeroMemory(&usb, sizeof(usb));
    USBD_GetUSBDIVersion(&usb);
    DbgPrint("wklvl %s %s: own 1.0=%u 1.10=%u 1.20=%u routine 1.0=%u 1.10=%u 1.20=%u library 1.0=%u 1.10=%u 1.20=%u usbdi %x\n",
             WK_LEVEL_NAME, when, own & 1, own >> 1 & 1, own >> 2 & 1, routine & 1, routine >> 1 & 1, routine >> 2 & 1,
             library & 1, library >> 1 & 1, library >> 2 & 1, usb.USBDI_Version);
}

static VOID NTAPI worker(PVOID context)
{
    (void)context;
    report("later");
}

/* MmGetSystemRoutineAddress is for PASSIVE_LEVEL: the DPC hands over. */
static VOID NTAPI later(PKDPC d, PVOID context, PVOID a, PVOID b)
{
    (void)d; (void)context; (void)a; (void)b;
    ExQueueWorkItem(&work, DelayedWorkQueue);
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
    KeCancelTimer(&timer);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    LARGE_INTEGER due;
    (void)path;
    driver->DriverUnload = unload;
    report("DriverEntry");
    KeInitializeTimer(&timer);
    KeInitializeDpc(&dpc, later, NULL);
    ExInitializeWorkItem(&work, worker, NULL);
    due.QuadPart = -WK_S64C(20000000);        /* 2 s */
    KeSetTimer(&timer, due, &dpc);
    return STATUS_SUCCESS;
}

#endif
