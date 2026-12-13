/* What the driver host's PortCls (src/host/pc*.c) takes from the host, given
 * by the WDM kernel's own routines, for the Windows 95 PORTCLS.SYS: the host's
 * PortCls built as a library that WINWDM.386 loads (design record 0025,
 * section 3.6). pcint.h includes this in place of host.h when WK_PCLIB is
 * defined. The DDK's own forms of the spin lock, IRQL, IoCallDriver and
 * IoCompleteRequest routines are kept (KfAcquireSpinLock, IofCallDriver and
 * the others), which WINWDM.386 gives, not nt_legacy.h's stdcall forms, which
 * it does not.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINWDM_PORTCLS_WDM_H
#define WINWDM_PORTCLS_WDM_H

#define _KSDDK_
#include <ntddk.h>
#include <stdarg.h>
#include <limits.h>
#include "wkcc.h"
#include "wkddk.h"

/* The cancel routine exchanged in place, as nt_legacy.h has it: the DDK's
 * form imports InterlockedExchange. */
#undef IoSetCancelRoutine
#define IoSetCancelRoutine(irp,routine) ((PDRIVER_CANCEL)WK_XCHG_PTR(&(irp)->CancelRoutine,(routine)))

typedef struct {
    const char *Name;
    PVOID Address;
} WH_EXPORT;

/* src/kernel/portcls_wdm.c */
void WhLog(const char *format, ...);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
void WhFree(PVOID block);
void WhZero(PVOID block, SIZE_T bytes);
void WhCopy(PVOID to, const VOID *from, SIZE_T bytes);
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
LONG WhInterlockedAdd(volatile LONG *value, LONG add);
NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp);
/* The NT host marks its calls and waits outside it (record 0098); this
 * library has no host lock to mark, so they are the kernel's own. */
#define WhCallDriver IoCallDriver
#define WhWaitForSingleObject KeWaitForSingleObject
PVOID WhResolveImport(const char *module, const char *name);
PVOID WhSystemRoutine(const char *name);
NTSTATUS NTAPI WhIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device);
NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
    ULONG length, PVOID buffer, PULONG result);
NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *category,
    PUNICODE_STRING reference, PUNICODE_STRING link);
NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable);
NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key);
PDMA_ADAPTER WhGetDmaAdapter(PDEVICE_OBJECT device, PDEVICE_DESCRIPTION description, PULONG mapRegisters);

#endif
