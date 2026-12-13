/* Windows 98 family guest probe: IoAttachDeviceToDeviceStackSafe.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9ATTSF"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__IoAttachDeviceToDeviceStackSafe)(PDEVICE_OBJECT,
    PDEVICE_OBJECT, PDEVICE_OBJECT *);

static VOID CheckDeletePending(PDEVICE_OBJECT upper, PDEVICE_OBJECT lower)
{
    PDEVICE_OBJECT published = upper;
    NTSTATUS status;

    upper->StackSize = 1;
    upper->AlignmentRequirement = 3;
    upper->SectorSize = 0;

    /* NTKERN allocates the device object and its extension together.
     * Hold an object reference across IoDeleteDevice so the pending
     * delete can be tested even after its I/O reference is dropped. */
    ObReferenceObject(lower);
    IoDeleteDevice(lower);
    status = _imp__IoAttachDeviceToDeviceStackSafe(upper, lower, &published);
    CHECK(status == STATUS_NO_SUCH_DEVICE);
    CHECK(!published && !lower->AttachedDevice && !upper->AttachedDevice);
    CHECK(upper->StackSize == 1 && upper->AlignmentRequirement == 3 &&
          upper->SectorSize == 0);
    if (lower->AttachedDevice == upper) {
        /* These unpublished test devices have no dispatchers. Undo the
         * supplement's writes without asking NTKERN to detach a deleted
         * object. The reference above still owns the lower object. */
        lower->AttachedDevice = NULL;
        upper->StackSize = 1;
        upper->AlignmentRequirement = 3;
        upper->SectorSize = 0;
    }
    ObDereferenceObject(lower);
}

static VOID ProbeDeletePending(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT lower = NULL, upper = NULL;
    NTSTATUS status;

    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &lower);
    CHECK(NT_SUCCESS(status));
    if (!NT_SUCCESS(status))
        return;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &upper);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        lower->Flags &= ~DO_DEVICE_INITIALIZING;
        CheckDeletePending(upper, lower);
        IoDeleteDevice(upper);
    } else {
        IoDeleteDevice(lower);
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PDEVICE_OBJECT lower = NULL, upper = NULL, published = NULL;
    NTSTATUS status;

    (void)registry;
    BEGIN();
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &lower);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &upper);
        CHECK(NT_SUCCESS(status));
    }
    if (upper) {
        lower->Flags &= ~DO_DEVICE_INITIALIZING;
        lower->StackSize = 3;
        lower->AlignmentRequirement = 15UL;
        lower->SectorSize = 512;

        status = _imp__IoAttachDeviceToDeviceStackSafe(upper, lower, &published);
        CHECK(status == STATUS_SUCCESS);
        CHECK(published == lower && lower->AttachedDevice == upper);
        CHECK(upper->StackSize == 4 && upper->AlignmentRequirement == 15UL &&
              upper->SectorSize == 512);
        if (lower->AttachedDevice == upper)
            IoDetachDevice(lower);
        CHECK(lower->AttachedDevice == NULL);

        /* Make the already attached top initializing, while the base is ready. */
        if (IoAttachDeviceToDeviceStack(upper, lower) == lower) {
            PDEVICE_OBJECT third = NULL;
            upper->Flags |= DO_DEVICE_INITIALIZING;
            status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &third);
            CHECK(NT_SUCCESS(status));
            if (NT_SUCCESS(status)) {
                published = lower;
                status = _imp__IoAttachDeviceToDeviceStackSafe(third, lower, &published);
                CHECK(status == STATUS_NO_SUCH_DEVICE);
                CHECK(published == NULL && lower->AttachedDevice == upper &&
                      upper->AttachedDevice == NULL);
                if (upper->AttachedDevice == third)
                    IoDetachDevice(upper);
                IoDeleteDevice(third);
            }
            IoDetachDevice(lower);
        } else {
            CHECK(FALSE);
        }
        /* The delete case runs on this pair once it is detached again (the
         * sequence read on all three systems). A fresh pair made after this
         * pair's deletion stopped 98 FE after the delete-pending checks
         * (twice, in an earlier form of the probe), so it is only the
         * fallback for a stack that did not come apart, never skipping it. */
        CHECK(lower->AttachedDevice == NULL && upper->AttachedDevice == NULL);
        if (!lower->AttachedDevice && !upper->AttachedDevice) {
            CheckDeletePending(upper, lower);
            lower = NULL;
            IoDeleteDevice(upper);
        } else {
            /* First a device left above upper (the third device of the
             * initializing-top case), then upper from lower. */
            if (upper->AttachedDevice)
                IoDetachDevice(upper);
            if (lower->AttachedDevice == upper)
                IoDetachDevice(lower);
            IoDeleteDevice(upper);
            IoDeleteDevice(lower);
            lower = NULL;
            ProbeDeletePending(driver);
        }
    } else if (lower) {
        IoDeleteDevice(lower);
        lower = NULL;
        ProbeDeletePending(driver);
    }
    FINISH();
}

