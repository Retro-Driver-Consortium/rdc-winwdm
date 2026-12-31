/* ExEventObjectType and ExSemaphoreObjectType where the kernel does not
 * export them (design record 0185, section 2): the kernel's own types, read
 * from objects the host has just made, on the kernel images hobjtypepure.h
 * lists, and verified by what ObReferenceObjectByHandle then answers. On
 * another kernel the cells stay NULL, a type that is not checked.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hobjtypepure.h"

/* What the two names give a driver: the address of a cell, as the kernel's
 * own exports do. */
POBJECT_TYPE WhEventType, WhSemaphoreType, WhKeyType;

ULONG WhKernelServiceIndex(const char *stub, UCHAR arguments);
VOID WhWriteServiceStub(UCHAR *stub, ULONG index, UCHAR arguments);

typedef NTSTATUS (NTAPI *CREATE_EVENT)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, EVENT_TYPE, BOOLEAN);
typedef NTSTATUS (NTAPI *CREATE_SEMAPHORE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, LONG, LONG);
#define STUB_BYTES 16
#define SEMAPHORE_ARGUMENTS 0x14
static UCHAR *stubCode;

static unsigned long typeIndex(const char *stub, unsigned char arguments) { return WhKernelServiceIndex(stub, arguments); }
static char *typeExport(const char *name) { return (char *)WhSystemRoutine(name); }
static int typeCell(unsigned long rva, char **value)
{
    char **cell = WhKernelDataAt(rva, sizeof(*cell));
    if (cell) *value = *cell;
    return cell != NULL;
}
/* The caller is a thread of the system process, so NT 3.1's NtCreateEvent,
 * which it exports alone, takes the kernel's addresses. */
static long typeCreateEvent(void **handle)
{
    CREATE_EVENT create = (CREATE_EVENT)WhSystemRoutine("ZwCreateEvent");
    if (!create) create = (CREATE_EVENT)WhSystemRoutine("NtCreateEvent");
    return create ? create((PHANDLE)handle, EVENT_ALL_ACCESS, NULL, NotificationEvent, FALSE) : STATUS_PROCEDURE_NOT_FOUND;
}
static int typeStubMake(unsigned long index)
{
    /* The nonpaged pool of these kernels is executable (record 0105). */
    stubCode = WhAlloc(NonPagedPool, STUB_BYTES);
    if (stubCode) WhWriteServiceStub(stubCode, index, SEMAPHORE_ARGUMENTS);
    return stubCode != NULL;
}
static long typeStubCall(void **handle, long count, long maximum)
{
    return ((CREATE_SEMAPHORE)(PVOID)stubCode)((PHANDLE)handle, STANDARD_RIGHTS_REQUIRED | SYNCHRONIZE | 3, NULL, count, maximum);
}
static void typeStubFree(void) { WhFree(stubCode); stubCode = NULL; }
static long typeReference(void *handle, void *type, void **body)
{
    return ObReferenceObjectByHandle(handle, 0, type, KernelMode, body, NULL);
}
static void typeRelease(void *body) { ObDereferenceObject(body); }
static void typeClose(void *handle) { ZwClose(handle); }
static long typeState(void *body) { return KeReadStateSemaphore(body); }
static long typeRaise(void *body) { return KeReleaseSemaphore(body, 0, 1, FALSE); }
static void typeSay(const char *what) { WhLog("host: %s\n", what); }

/* The registry's root for the machine is there on every system. */
static void keyTypeInit(const WH_TYPE_ROW *row)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    WH_TYPE_OPS ops;
    HANDLE key;
    if (WhSystemRoutine("CmKeyObjectType")) return;
    RtlInitUnicodeString(&name, L"\\Registry\\Machine");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &attributes))) return;
    ops.CreateEvent = typeCreateEvent;
    ops.Reference = typeReference;
    ops.Release = typeRelease;
    ops.Close = typeClose;
    WhKeyType = WhKeyTypeFind(&ops, row, key);
    ZwClose(key);
    WhLog("host: object types: key %p\n", WhKeyType);
}

/* At the host's start, at PASSIVE_LEVEL, before any hosted image is loaded. */
VOID WhObjectTypesInit(VOID)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    PIMAGE_NT_HEADERS nt = kernel ? WhImageHeaders(kernel->Base) : NULL;
    const WH_TYPE_ROW *row;
    POBJECT_TYPE *own;
    WH_TYPE_OPS ops;
    void *event, *semaphore;
    if (!nt) return;
    row = WhTypeRow(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum, nt->OptionalHeader.SizeOfImage);
    keyTypeInit(row);
    if (WhSystemRoutine("ExEventObjectType") && WhSystemRoutine("ExSemaphoreObjectType")) return;
    own = (POBJECT_TYPE *)WhSystemRoutine("ExEventObjectType");
    ops.Index = typeIndex;
    ops.Export = typeExport;
    ops.Base = (char *)kernel->Base;
    ops.Cell = typeCell;
    ops.CreateEvent = typeCreateEvent;
    ops.StubMake = typeStubMake;
    ops.StubCall = typeStubCall;
    ops.StubFree = typeStubFree;
    ops.Reference = typeReference;
    ops.Release = typeRelease;
    ops.Close = typeClose;
    ops.State = typeState;
    ops.Raise = typeRaise;
    ops.FileType = *IoFileObjectType;
    ops.EventType = own ? *own : NULL;
    ops.Say = typeSay;
    WhTypesFind(&ops, row, &event, &semaphore);
    WhEventType = event;
    WhSemaphoreType = semaphore;
    if (row) WhLog("host: object types: event %p, semaphore %p\n", event, semaphore);
}
