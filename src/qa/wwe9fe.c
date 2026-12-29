/* Windows 98 family guest probe: the names the first edition takes with the
 * later editions (record 0109, section 12).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9FE"
#include "wwxpe9.h"

extern PCONTROLLER_OBJECT (NTAPI *_imp__IoCreateController)(ULONG);
extern VOID (NTAPI *_imp__IoAllocateController)(PCONTROLLER_OBJECT, PDEVICE_OBJECT, PDRIVER_CONTROL, PVOID);
extern VOID (NTAPI *_imp__IoFreeController)(PCONTROLLER_OBJECT);
extern VOID (NTAPI *_imp__IoDeleteController)(PCONTROLLER_OBJECT);
extern BOOLEAN (NTAPI *_imp__HalMakeBeep)(ULONG);
extern BOOLEAN (NTAPI *_imp__MmIsAddressValid)(PVOID);
extern PVOID (NTAPI *_imp__MmMapVideoDisplay)(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
extern VOID (NTAPI *_imp__MmUnmapVideoDisplay)(PVOID, SIZE_T);
extern BOOLEAN (NTAPI *_imp__PsGetVersion)(PULONG, PULONG, PULONG, PUNICODE_STRING);
extern VOID (NTAPI *_imp__RtlGetCallersAddress)(PVOID *, PVOID *);
extern PVOID *_imp__MmHighestUserAddress;
extern PVOID *_imp__MmSystemRangeStart;
extern ULONG *_imp__MmUserProbeAddress;
extern PBOOLEAN _imp__KdDebuggerEnabled;

static ULONG granted;

static IO_ALLOCATION_ACTION NTAPI control(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    (void)device;
    (void)irp;
    (void)base;
    if (context == &granted) ++granted;
    return KeepObject;
}

/* With a frame of its own, so that the walk starts here. */
#pragma optimize("y", off)
static VOID callers(PVOID *caller, PVOID *outer)
{
    _imp__RtlGetCallersAddress(caller, outer);
}
#pragma optimize("", on)

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PCONTROLLER_OBJECT controller;
    PDEVICE_OBJECT device = NULL;
    PHYSICAL_ADDRESS rom;
    UCHAR *video;
    PVOID caller = NULL, outer = NULL;
    ULONG major = 0, minor = 0, build = 0, local = 0;
    KIRQL irql;

    (void)registry;
    BEGIN();
    controller = _imp__IoCreateController(64);
    CHECK(controller != NULL);
    CHECK(NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device)));
    if (controller && device) {
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        _imp__IoAllocateController(controller, device, control, &granted);
        KeLowerIrql(irql);
        CHECK(granted == 1);
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        _imp__IoFreeController(controller);
        KeLowerIrql(irql);
        CHECK(TRUE);
    }
    if (device) IoDeleteDevice(device);
    if (controller) _imp__IoDeleteController(controller);
    CHECK(_imp__HalMakeBeep(1000));
    CHECK(_imp__HalMakeBeep(0));
    CHECK(_imp__MmIsAddressValid(&local));
    /* Page 0 is the virtual machine's own and present on the 98 family: its
     * answer is logged, and an unmapped page is checked. */
    LOG("zero-valid", _imp__MmIsAddressValid((PVOID)0));
    CHECK(!_imp__MmIsAddressValid((PVOID)0xffffe000UL));
    rom.QuadPart = 0xc0000;
    video = _imp__MmMapVideoDisplay(rom, 0x1000, MmNonCached);
    CHECK(video != NULL);
    if (video) {
        CHECK(video[0] == 0x55 && video[1] == 0xaa);
        _imp__MmUnmapVideoDisplay(video, 0x1000);
    }
    _imp__PsGetVersion(&major, &minor, &build, NULL);
    LOG("major", major);
    LOG("minor", minor);
    LOG("build", build);
    /* The installed version, or with a level option the XP or the Windows 7
     * version the level reports. */
    CHECK((major == 4 && minor == 10 && (build == 1998 || build == 2222)) ||
          (major == 4 && minor == 90 && build == 3000) ||
          (major == 5 && minor == 1 && build == 2600) ||
          (major == 6 && minor == 1 && build == 7601));
    callers(&caller, &outer);
    CHECK((ULONG)caller > (ULONG)DriverEntry && (ULONG)caller < (ULONG)DriverEntry + 0x800);
    LOG("caller", caller);
    LOG("outer", outer);
    LOG("highest", *_imp__MmHighestUserAddress);
    CHECK(*_imp__MmHighestUserAddress == (PVOID)0xbfffffff);
    CHECK(*_imp__MmSystemRangeStart == (PVOID)0xc0000000);
    CHECK(*_imp__MmUserProbeAddress == 0xc0000000UL);
    CHECK(!*_imp__KdDebuggerEnabled);
    FINISH();
}
