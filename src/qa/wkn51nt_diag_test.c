/* Native Windows 2000 WKN51 control over fake NDIS 5.0.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WK51_NT_DIAG_TEST
#define main wkn51_fixture
#include "wkn51_test.c"
#undef main

static DEVICE_OBJECT controls[2];
static WKN_MINIPORT_BLOCK blocks[2];
static PUNICODE_STRING savedName, savedLink;
static unsigned attempts, created, retired;
static int wrapper, denyRegister, authorized, subjectLocked;
static GENERIC_MAPPING fileMapping = {FILE_GENERIC_READ};

KIRQL KeGetCurrentIrql(void) { return locked || highIrql ? 2 : PASSIVE_LEVEL; }
ULONGLONG KeQueryInterruptTime(void) { return 10000; }
VOID KeInitializeMutex(KMUTEX *m, ULONG level)
{ (void)level; CHECK(!pthread_mutex_init(m, NULL)); }
LONG KeReleaseMutex(KMUTEX *m, BOOLEAN wait)
{ CHECK(!locked && !wait && !pthread_mutex_unlock(m)); return 0; }
VOID IoCompleteRequest(PIRP irp, int boost)
{ callback(); CHECK(boost == IO_NO_INCREMENT && !irp->Completions++); }
PGENERIC_MAPPING IoGetFileObjectGenericMapping(void) { return &fileMapping; }
VOID RtlMapGenericMask(PACCESS_MASK desired, PGENERIC_MAPPING mapping)
{
    callback();
    if (*desired & GENERIC_READ) *desired = (*desired & ~GENERIC_READ) | mapping->Read;
}
VOID SeLockSubjectContext(int *subject)
{ callback(); CHECK(subject && !subjectLocked); subjectLocked = 1; }
VOID SeUnlockSubjectContext(int *subject)
{ callback(); CHECK(subject && subjectLocked); subjectLocked = 0; }
BOOLEAN SeAccessCheck(PSECURITY_DESCRIPTOR sd, int *subject, BOOLEAN lockedSubject,
    ACCESS_MASK desired, ACCESS_MASK previous, PVOID privileges, PGENERIC_MAPPING mapping,
    int mode, PACCESS_MASK granted, NTSTATUS *status)
{
    callback();
    CHECK(sd == &diagSecurity && subject && lockedSubject && subjectLocked && !previous && !privileges &&
        mapping == &fileMapping && mode == UserMode && desired == FILE_GENERIC_READ);
    *granted = authorized ? desired : 0;
    *status = authorized ? STATUS_SUCCESS : STATUS_ACCESS_DENIED;
    return authorized != 0;
}

static ULONG WK51_API testRegisterDevice(PVOID context, PUNICODE_STRING name,
    PUNICODE_STRING link, PDRIVER_DISPATCH *entries, PDEVICE_OBJECT *device, PVOID *handle)
{
    static const WCHAR first[] = L"\\Device\\WKN51DIAG0";
    static const WCHAR next[] = L"\\Device\\WKN51DIAG1";
    callback();
    CHECK(context == &wrapper && entries == diagFunctions);
    ++attempts;
    if (denyRegister) return WK51_RESOURCES;
    if (!memcmp(name->Buffer, first, sizeof(first))) return (ULONG)STATUS_OBJECT_NAME_COLLISION;
    CHECK(!memcmp(name->Buffer, next, sizeof(next)) && created < 2);
    savedName = name;
    savedLink = link;
    *device = *handle = &controls[created++];
    return WK51_OK;
}

static ULONG WK51_API testDeregisterDevice(PVOID handle)
{
    static const WCHAR name[] = L"\\Device\\WKN51DIAG1";
    static const WCHAR link[] = L"\\DosDevices\\WKN51DIAG1";
    callback();
    CHECK(retired < created && handle == &controls[retired++]);
    CHECK(savedName == &diagName && savedLink == &diagLink);
    CHECK(!memcmp(savedName->Buffer, name, sizeof(name)) &&
        !memcmp(savedLink->Buffer, link, sizeof(link)));
    return WK51_OK;
}

static ULONG WK51_API start(PULONG error, unsigned *selected, unsigned *media,
    unsigned count, PVOID handle, PVOID configuration)
{
    (void)error; (void)selected; (void)media; (void)count; (void)configuration;
    Wk51Attributes(handle, handle, 0, 0, 0);
    return initializeFail ? WK51_FAILURE : WK51_OK;
}

static VOID WK51_API stop(PVOID handle)
{
    CHECK(handle == &blocks[0] || handle == &blocks[1]);
}

static NTSTATUS dispatchControl(PDEVICE_OBJECT device, UCHAR major, PFILE_OBJECT file,
    PIO_SECURITY_CONTEXT security, PVOID buffer, ULONG bytes, ULONG information)
{
    IRP irp = {0};
    NTSTATUS status;
    irp.RequestorMode = UserMode;
    irp.Stack.MajorFunction = major;
    irp.Stack.FileObject = file;
    if (major == IRP_MJ_CREATE) irp.Stack.Parameters.Create.SecurityContext = security;
    if (major == IRP_MJ_DEVICE_CONTROL) {
        irp.AssociatedIrp.SystemBuffer = buffer;
        irp.Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_WK51_NDIS_SNAPSHOT;
        irp.Stack.Parameters.DeviceIoControl.InputBufferLength = sizeof(WK_DIAG_REQUEST);
        irp.Stack.Parameters.DeviceIoControl.OutputBufferLength = bytes;
    }
    status = diagFunctions[major](device, &irp);
    CHECK(!locked && irp.Completions == 1 && irp.IoStatus.Status == status &&
        irp.IoStatus.Information == information);
    return status;
}

int main(void)
{
    WK51_CHARS c = sample();
    ACCESS_STATE subject = {0};
    IO_SECURITY_CONTEXT read = {GENERIC_READ, &subject}, noSubject = {GENERIC_READ, NULL};
    FILE_OBJECT file = {0};
    WK_DIAG_REQUEST request = {sizeof(request), WK_DIAG_VERSION};
    WK_DIAG_REPLY reply;
    ULONG error;
    unsigned selected, media;

    failFast = 1;
    c.InitializeHandler = start;
    c.HaltHandler = stop;
    c.PnPEventNotifyHandler = NULL;
    c.AdapterShutdownHandler = NULL;
    Wk51Start(&object);
    CHECK(Wk51Register(&wrapper, &c, sizeof(c)) == WK51_OK);

    initializeFail = 1;
    denyRegister = 1;
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &blocks[0], NULL) == WK51_FAILURE);
    CHECK(!diagUsers && !created && !allocations);
    initializeFail = 0;
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &blocks[0], NULL) == WK51_OK);
    CHECK(diagUsers == 1 && !created);

    denyRegister = 0;
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &blocks[1], NULL) == WK51_OK);
    CHECK(attempts == 4 && created == 1 && diagUsers == 2);
    CHECK(!object.MajorFunction[IRP_MJ_CREATE] && !object.MajorFunction[IRP_MJ_DEVICE_CONTROL]);
    CHECK(dispatchControl(&controls[0], IRP_MJ_CREATE, &file, NULL, NULL, 0, 0) == STATUS_ACCESS_DENIED);
    CHECK(dispatchControl(&controls[0], IRP_MJ_CREATE, &file, &noSubject, NULL, 0, 0) == STATUS_ACCESS_DENIED);
    CHECK(dispatchControl(&controls[0], IRP_MJ_CREATE, &file, &read, NULL, 0, 0) == STATUS_ACCESS_DENIED);
    authorized = 1;
    CHECK(dispatchControl(&controls[0], IRP_MJ_CREATE, &file, &read, NULL, 0, FILE_OPENED) == STATUS_SUCCESS);
    memcpy(&reply, &request, sizeof(request));
    CHECK(dispatchControl(&controls[0], IRP_MJ_DEVICE_CONTROL, &file, NULL, &reply, sizeof(reply) - 1, 0) ==
        STATUS_BUFFER_TOO_SMALL);
    CHECK(dispatchControl(&controls[0], IRP_MJ_DEVICE_CONTROL, &file, NULL, &reply, sizeof(reply), sizeof(reply)) ==
        STATUS_SUCCESS);
    CHECK(reply.Count == 2 && reply.Rows[0].Lifecycle == WK_DIAG_RUNNING &&
        reply.Rows[1].Lifecycle == WK_DIAG_RUNNING);

    registered.HaltHandler(&blocks[0]);
    CHECK(!retired && diagUsers == 1);
    registered.HaltHandler(&blocks[1]);
    CHECK(retired == 1 && !diagUsers && !allocations);
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &blocks[0], NULL) == WK51_OK);
    CHECK(created == 2);
    CHECK(dispatchControl(&controls[1], IRP_MJ_DEVICE_CONTROL, &file, NULL, &reply, sizeof(reply), 0) ==
        STATUS_ACCESS_DENIED);
    CHECK(dispatchControl(&controls[0], IRP_MJ_CLOSE, &file, NULL, NULL, 0, 0) == STATUS_SUCCESS);
    registered.HaltHandler(&blocks[0]);
    CHECK(retired == 2 && !diagUsers && !allocations);
    puts("wkn51nt_diag_test: registration retry, classified opens and last halt passed");
    return failures != 0;
}
