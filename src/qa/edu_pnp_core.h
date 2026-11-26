/* The logic of WKEDUPNP.SYS, the Plug and Play test driver that takes the QEMU
 * edu device's registers, interrupt and DMA from the translated resources of
 * its IRP_MN_START_DEVICE (design record 0009, section 5.4). It touches
 * nothing but through the operations below: edu_pnp.c gives the WDM calls
 * of the image, the host test (edu_pnp_test.c) a model of the device.
 * Include ntddk.h, or the host test's stand-in, first.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_EDU_PNP_CORE_H
#define WINWDM_EDU_PNP_CORE_H

/* The interrupt service routine the core hands to Connect; its two
 * arguments are the PKINTERRUPT and the context, as KSERVICE_ROUTINE's. */
typedef BOOLEAN (NTAPI *WK_EDUPNP_ISR)(PVOID interrupt, PVOID context);

typedef struct _WK_EDUPNP_OPS {
    PVOID Context;
    /* MmMapIoSpace and MmUnmapIoSpace of the memory resource. */
    PVOID (*Map)(PVOID context, PHYSICAL_ADDRESS start, ULONG length);
    VOID (*Unmap)(PVOID context, PVOID registers, ULONG length);
    ULONG (*Read)(PVOID context, PVOID registers, ULONG offset);
    VOID (*Write)(PVOID context, PVOID registers, ULONG offset, ULONG value);
    /* PCI bus mastering on (read back, off again if it did not take), or off: the
     * command register with its bus master bit clear. Off reports whether it is. */
    NTSTATUS (*Master)(PVOID context, BOOLEAN enable);
    /* A common buffer of the adapter, its address as the device sees it. */
    NTSTATUS (*Allocate)(PVOID context, ULONG length, PVOID *address, ULONG *bus);
    VOID (*Free)(PVOID context);
    /* The interrupt the translated resource names, level and vector as it gives them. */
    NTSTATUS (*Connect)(PVOID context, ULONG vector, ULONG level, KAFFINITY affinity, BOOLEAN shared,
        BOOLEAN latched, WK_EDUPNP_ISR routine, PVOID isrContext, PVOID *handle);
    VOID (*Disconnect)(PVOID context, PVOID handle);
    /* About 10 milliseconds. */
    VOID (*Delay)(PVOID context);
    VOID (*Report)(PVOID context, const char *label, ULONG value);
} WK_EDUPNP_OPS;

/* Takes the first memory and the first interrupt resource of the translated
 * list, runs a DMA round trip and the device's two interrupt causes, and
 * returns STATUS_SUCCESS when each passed. Everything it took is given back
 * but a common buffer the device may still write (after a DMA that did not
 * finish, when mastering could not be enabled, or when it was not shown off): Free gives
 * it back, which the owner does only once mastering is shown off. */
NTSTATUS WkEduPnpRun(const WK_EDUPNP_OPS *ops, PCM_RESOURCE_LIST translated);

#endif
