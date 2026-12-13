/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef PCONTROLLER_OBJECT (NTAPI *TEST_CREATE_CONTROLLER)(ULONG);
typedef VOID (NTAPI *TEST_DELETE_CONTROLLER)(PCONTROLLER_OBJECT);
typedef VOID (NTAPI *TEST_ALLOCATE_CONTROLLER)(PCONTROLLER_OBJECT, PDEVICE_OBJECT,
                                              PDRIVER_CONTROL, PVOID);

typedef struct {
    PDEVICE_OBJECT Device;
    PIRP Irp;
    unsigned Index;
    unsigned *Calls;
    IO_ALLOCATION_ACTION Action;
} TEST_CONTROLLER_CONTEXT;

static IO_ALLOCATION_ACTION NTAPI controllerCallback(PDEVICE_OBJECT device, PIRP irp,
                                                     PVOID registers, PVOID context)
{
    TEST_CONTROLLER_CONTEXT *expected = context;
    CHECK(CONTROLLER_TEST_IRQL == DISPATCH_LEVEL);
    CHECK(device == expected->Device && irp == expected->Irp && registers == NULL);
    CHECK((*expected->Calls)++ == expected->Index);
    return expected->Action;
}

static void testController(PVOID (*resolve)(const char *))
{
    TEST_CREATE_CONTROLLER create = (TEST_CREATE_CONTROLLER)resolve("IoCreateController");
    TEST_DELETE_CONTROLLER destroy = (TEST_DELETE_CONTROLLER)resolve("IoDeleteController");
    TEST_DELETE_CONTROLLER release = (TEST_DELETE_CONTROLLER)resolve("IoFreeController");
    TEST_ALLOCATE_CONTROLLER allocate = (TEST_ALLOCATE_CONTROLLER)resolve("IoAllocateController");
    DEVICE_OBJECT devices[4] = {0};
    IRP irps[2] = {0};
    TEST_CONTROLLER_CONTEXT contexts[4];
    PCONTROLLER_OBJECT controller;
    unsigned i, calls = 0;

    CHECK(create && destroy && release && allocate);
    if (!create || !destroy || !release || !allocate)
        return;
    CHECK(!create(31));                  /* Exhausted nonpaged pool. */
    CONTROLLER_TEST_ALLOW_ALLOC();
    CHECK(!create(0xffffffffUL));        /* Header and extension overflow. */
    controller = create(0);
    CHECK(controller && controller->ControllerExtension == controller + 1);
    if (controller)
        destroy(controller);

    controller = create(31);
    CHECK(controller != NULL);
    if (!controller)
        return;
    CHECK(controller->Type == IO_TYPE_CONTROLLER);
    CHECK(controller->Size == sizeof(*controller) + 31);
    CHECK(controller->ControllerExtension == controller + 1);
    for (i = 0; i < 31; ++i)
        CHECK(((PUCHAR)controller->ControllerExtension)[i] == 0);

    for (i = 0; i < 4; ++i) {
        contexts[i].Device = &devices[i];
        contexts[i].Irp = NULL;
        contexts[i].Index = i;
        contexts[i].Calls = &calls;
        contexts[i].Action = DeallocateObject;
    }
    contexts[0].Action = KeepObject;
    contexts[1].Irp = &irps[1];
    contexts[2].Action = DeallocateObjectKeepRegisters;
    devices[1].CurrentIrp = &irps[0];

    CONTROLLER_TEST_SET_IRQL(DISPATCH_LEVEL);
    for (i = 0; i < 4; ++i)
        allocate(controller, &devices[i], controllerCallback, &contexts[i]);
    CHECK(calls == 1 && controller->DeviceWaitQueue.Busy);
    devices[1].CurrentIrp = &irps[1];
    release(controller);
    CHECK(calls == 3 && controller->DeviceWaitQueue.Busy);
    release(controller);
    CHECK(calls == 4 && !controller->DeviceWaitQueue.Busy);

    contexts[0].Index = 4;
    contexts[0].Action = DeallocateObject;
    allocate(controller, &devices[0], controllerCallback, &contexts[0]);
    CHECK(calls == 5 && !controller->DeviceWaitQueue.Busy);

    contexts[0].Index = 5;
    contexts[0].Action = DeallocateObjectKeepRegisters;
    allocate(controller, &devices[0], controllerCallback, &contexts[0]);
    CHECK(calls == 6 && controller->DeviceWaitQueue.Busy);
    allocate(controller, &devices[1], controllerCallback, &contexts[1]);
    CHECK(devices[1].Queue.Wcb.WaitQueueEntry.Inserted);
    CONTROLLER_TEST_SET_IRQL(PASSIVE_LEVEL);
    destroy(controller);
    CHECK(calls == 6 && devices[1].Queue.Wcb.WaitQueueEntry.Inserted);
    CHECK(CONTROLLER_TEST_IRQL == PASSIVE_LEVEL);
}

