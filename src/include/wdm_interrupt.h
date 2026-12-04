#ifndef WINWDM_INTERRUPT_H
#define WINWDM_INTERRUPT_H

/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif

/* Native x86 NT with a translated hardware interrupt. Include after the DDK.
 * The caller owns the device and keeps its ISR and context resident. */
#ifndef CONNECT_FULLY_SPECIFIED
/* A DDK older than Windows Vista's (the Windows 2000 DDK) declares none of
 * these. The layouts are WDK 7.1's (inc/ddk/wdm.h), the fully specified form
 * only: the only one this library takes, and the largest of the union. */
#define CONNECT_FULLY_SPECIFIED 0x1
#define CONNECT_MESSAGE_BASED 0x3
typedef struct _IO_CONNECT_INTERRUPT_FULLY_SPECIFIED_PARAMETERS {
    PDEVICE_OBJECT PhysicalDeviceObject;
    PKINTERRUPT *InterruptObject;
    PKSERVICE_ROUTINE ServiceRoutine;
    PVOID ServiceContext;
    PKSPIN_LOCK SpinLock;
    KIRQL SynchronizeIrql;
    BOOLEAN FloatingSave;
    BOOLEAN ShareVector;
    ULONG Vector;
    KIRQL Irql;
    KINTERRUPT_MODE InterruptMode;
    KAFFINITY ProcessorEnableMask;
    USHORT Group;
} IO_CONNECT_INTERRUPT_FULLY_SPECIFIED_PARAMETERS, *PIO_CONNECT_INTERRUPT_FULLY_SPECIFIED_PARAMETERS;
typedef struct _IO_CONNECT_INTERRUPT_PARAMETERS {
    ULONG Version;
    union {
        IO_CONNECT_INTERRUPT_FULLY_SPECIFIED_PARAMETERS FullySpecified;
    };
} IO_CONNECT_INTERRUPT_PARAMETERS, *PIO_CONNECT_INTERRUPT_PARAMETERS;
typedef struct _IO_DISCONNECT_INTERRUPT_PARAMETERS {
    ULONG Version;
    union {
        PVOID Generic;
        PKINTERRUPT InterruptObject;
        PVOID InterruptMessageTable;
    } ConnectionContext;
} IO_DISCONNECT_INTERRUPT_PARAMETERS, *PIO_DISCONNECT_INTERRUPT_PARAMETERS;
#endif

#undef IoConnectInterruptEx
#undef IoDisconnectInterruptEx
#define IoConnectInterruptEx WkIoConnectInterruptEx
#define IoDisconnectInterruptEx WkIoDisconnectInterruptEx

#ifdef __cplusplus
extern "C" {
#endif
NTSTATUS NTAPI IoConnectInterruptEx(PIO_CONNECT_INTERRUPT_PARAMETERS parameters);
VOID NTAPI IoDisconnectInterruptEx(PIO_DISCONNECT_INTERRUPT_PARAMETERS parameters);
#ifdef __cplusplus
}
#endif
#endif
