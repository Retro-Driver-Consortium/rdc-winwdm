/* The host's services the PortCls of src/host/pc*.c calls, given by the WDM
 * kernel's own routines, for the Windows 95 PORTCLS.SYS (design record 0025,
 * section 3.6). Each does what the driver host's routine of the same name
 * does, with the kernel's Plug and Play routines in place of the host's: the
 * device's properties, keys and interfaces are asked of the PDO through
 * IoGetDeviceProperty, IoOpenDeviceRegistryKey and IoRegisterDeviceInterface.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "portcls_wdm.h"

/* The host's log is its own (src/host/hlog.c: the debug port and a ring its
 * control device returns); the library keeps none. */
void WhLog(const char *format, ...)
{
    (void)format;
}

PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    PVOID p = ExAllocatePool(pool, bytes ? bytes : 1);
    if (p) WhZero(p, bytes);
    return p;
}

void WhFree(PVOID block) { if (block) ExFreePool(block); }

void WhZero(PVOID block, SIZE_T bytes)
{
    PUCHAR p = block;
    while (bytes--) *p++ = 0;
}

void WhCopy(PVOID to, const VOID *from, SIZE_T bytes)
{
    PUCHAR d = to;
    const UCHAR *s = from;
    if (d < s) while (bytes--) *d++ = *s++;
    else if (d > s) { d += bytes; s += bytes; while (bytes--) *--d = *--s; }
}

void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity)
{
    SIZE_T i = 0;
    if (!capacity) return;
    while (from && from[i] && i + 1 < capacity) { to[i] = from[i]; ++i; }
    to[i] = 0;
}

LONG WhInterlockedAdd(volatile LONG *value, LONG add)
{
    return WK_ADD_FETCH(value, add);
}

static NTSTATUS NTAPI syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT event;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, syncDone, &event, TRUE, TRUE, TRUE);
    if (IoCallDriver(device, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

static BOOLEAN sameName(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return FALSE;
        if (!x) return TRUE;
    }
}

/* The one name pcadapter.c asks the host for, which NT 3.1 to 4.0 lack and
 * WINWDM.386 gives; any other is not known here. */
PVOID WhResolveImport(const char *module, const char *name)
{
    if (module && name && sameName(module, "ntoskrnl.exe") && sameName(name, "IoAttachDeviceToDeviceStack"))
        return (PVOID)IoAttachDeviceToDeviceStack;
    return NULL;
}

/* pcevent.c asks for the event and semaphore object types, to check a
 * handle's object; none is given, and pcevent.c then passes no type, as it
 * does where the host has no answer. WINWDM.386's ObReferenceObjectByHandle
 * does not read the type (vxd_obj.c, obReferenceObjectByHandle). */
PVOID WhSystemRoutine(const char *name)
{
    (void)name;
    return NULL;
}

NTSTATUS NTAPI WhIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    return IoCreateDevice(driver, extension, name, type, characteristics, exclusive, device);
}

/* The host defers a deletion under an attached device (src/host/hbus.c);
 * the kernel's own IoDeleteDevice keeps no record to forget. */
VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device)
{
    IoDeleteDevice(device);
}

NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
    ULONG length, PVOID buffer, PULONG result)
{
    return IoGetDeviceProperty(device, property, length, buffer, result);
}

NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *category,
    PUNICODE_STRING reference, PUNICODE_STRING link)
{
    return IoRegisterDeviceInterface(pdo, category, reference, link);
}

NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    return IoSetDeviceInterfaceState(link, enable);
}

/* The hardware key is the device's key, the other the driver's (software) key. */
NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    *key = NULL;
    if (!device) return STATUS_INVALID_DEVICE_REQUEST;
    return IoOpenDeviceRegistryKey(device, hardware ? PLUGPLAY_REGKEY_DEVICE : PLUGPLAY_REGKEY_DRIVER,
                                   access ? access : KEY_ALL_ACCESS, key);
}

PDMA_ADAPTER WhGetDmaAdapter(PDEVICE_OBJECT device, PDEVICE_DESCRIPTION description, PULONG mapRegisters)
{
    if (!device) return NULL;
    return IoGetDmaAdapter(device, description, mapRegisters);
}
