/* Legacy controller objects (design record 0063, section 3.11).
 *
 * Included after devqueue.c. The 2000 DDK's ntddk.h and wdm.h define
 * CONTROLLER_OBJECT, WAIT_CONTEXT_BLOCK and the ControllerControl ABI.
 * The device supplies its wait block, so enqueueing cannot fail for want
 * of memory. The caller must serialize requests from the same device.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static PCONTROLLER_OBJECT NTAPI wkCreateController(ULONG size)
{
    PCONTROLLER_OBJECT controller;
    ULONG bytes;

    if (size > (ULONG)0xffffffffUL - sizeof(*controller))
        return NULL;
    bytes = sizeof(*controller) + size;
    controller = controllerAllocate(bytes);
    if (!controller)
        return NULL;
    controller->Type = IO_TYPE_CONTROLLER;
    controller->Size = (CSHORT)bytes;
    controller->ControllerExtension = controller + 1;
    keInitializeDeviceQueue(&controller->DeviceWaitQueue);
    return controller;
}

static VOID NTAPI wkDeleteController(PCONTROLLER_OBJECT controller)
{
    /* Deletion releases the allocation. Drivers finish queued operations
     * before teardown; deletion itself does not dispatch a callback. */
    controllerFree(controller);
}

static VOID NTAPI wkFreeController(PCONTROLLER_OBJECT controller)
{
    PKDEVICE_QUEUE_ENTRY entry;
    while ((entry = keRemoveDeviceQueue(&controller->DeviceWaitQueue)) != NULL) {
        PDEVICE_OBJECT device = CONTAINING_RECORD(entry, DEVICE_OBJECT, Queue.Wcb.WaitQueueEntry);
        PWAIT_CONTEXT_BLOCK wait = &device->Queue.Wcb;

        /* Only DeallocateObject hands off a controller. The map-register
         * return value is for adapter callbacks, and this callback has no
         * map-register base. */
        if (wait->DeviceRoutine(device, device->CurrentIrp, NULL,
                                wait->DeviceContext) != DeallocateObject)
            return;
    }
}

static VOID NTAPI wkAllocateController(PCONTROLLER_OBJECT controller,
    PDEVICE_OBJECT device, PDRIVER_CONTROL routine, PVOID context)
{
    PWAIT_CONTEXT_BLOCK wait = &device->Queue.Wcb;
    wait->DeviceRoutine = routine;
    wait->DeviceContext = context;
    if (!keInsertDeviceQueue(&controller->DeviceWaitQueue, &wait->WaitQueueEntry)
        && routine(device, device->CurrentIrp, NULL, context) == DeallocateObject)
        wkFreeController(controller);
}
