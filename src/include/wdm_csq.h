#ifndef WK_WDM_CSQ_H
#define WK_WDM_CSQ_H

/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif

#ifndef IO_TYPE_CSQ_IRP_CONTEXT
/* A DDK older than Windows XP's (the Windows 2000 DDK) declares no
 * cancel-safe queue. The layouts are WDK 7.1's (inc/ddk/wdm.h); its callback
 * types carry no convention and are stdcall under the DDK's /Gz. */
#define IO_TYPE_CSQ_IRP_CONTEXT 1
#define IO_TYPE_CSQ             2
#define IO_TYPE_CSQ_EX          3
typedef struct _IO_CSQ IO_CSQ, *PIO_CSQ;
typedef struct _IO_CSQ_IRP_CONTEXT {
    ULONG Type;
    PIRP Irp;
    PIO_CSQ Csq;
} IO_CSQ_IRP_CONTEXT, *PIO_CSQ_IRP_CONTEXT;
typedef VOID (NTAPI *PIO_CSQ_INSERT_IRP)(struct _IO_CSQ *Csq, PIRP Irp);
typedef NTSTATUS (NTAPI *PIO_CSQ_INSERT_IRP_EX)(struct _IO_CSQ *Csq, PIRP Irp, PVOID InsertContext);
typedef VOID (NTAPI *PIO_CSQ_REMOVE_IRP)(PIO_CSQ Csq, PIRP Irp);
typedef PIRP (NTAPI *PIO_CSQ_PEEK_NEXT_IRP)(PIO_CSQ Csq, PIRP Irp, PVOID PeekContext);
typedef VOID (NTAPI *PIO_CSQ_ACQUIRE_LOCK)(PIO_CSQ Csq, PKIRQL Irql);
typedef VOID (NTAPI *PIO_CSQ_RELEASE_LOCK)(PIO_CSQ Csq, KIRQL Irql);
typedef VOID (NTAPI *PIO_CSQ_COMPLETE_CANCELED_IRP)(PIO_CSQ Csq, PIRP Irp);
struct _IO_CSQ {
    ULONG Type;
    PIO_CSQ_INSERT_IRP CsqInsertIrp;
    PIO_CSQ_REMOVE_IRP CsqRemoveIrp;
    PIO_CSQ_PEEK_NEXT_IRP CsqPeekNextIrp;
    PIO_CSQ_ACQUIRE_LOCK CsqAcquireLock;
    PIO_CSQ_RELEASE_LOCK CsqReleaseLock;
    PIO_CSQ_COMPLETE_CANCELED_IRP CsqCompleteCanceledIrp;
    PVOID ReservePointer;
};
#endif

/* Use native IO_CSQ and IRP layouts while linking the six routines locally. */
#define IoCsqInitialize    WkIoCsqInitialize
#define IoCsqInitializeEx  WkIoCsqInitializeEx
#define IoCsqInsertIrp     WkIoCsqInsertIrp
#define IoCsqInsertIrpEx   WkIoCsqInsertIrpEx
#define IoCsqRemoveIrp     WkIoCsqRemoveIrp
#define IoCsqRemoveNextIrp WkIoCsqRemoveNextIrp

#ifdef __cplusplus
extern "C" {
#endif
NTSTATUS NTAPI IoCsqInitialize(PIO_CSQ, PIO_CSQ_INSERT_IRP, PIO_CSQ_REMOVE_IRP,
    PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK, PIO_CSQ_RELEASE_LOCK,
    PIO_CSQ_COMPLETE_CANCELED_IRP);
NTSTATUS NTAPI IoCsqInitializeEx(PIO_CSQ, PIO_CSQ_INSERT_IRP_EX, PIO_CSQ_REMOVE_IRP,
    PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK, PIO_CSQ_RELEASE_LOCK,
    PIO_CSQ_COMPLETE_CANCELED_IRP);
VOID NTAPI IoCsqInsertIrp(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT);
NTSTATUS NTAPI IoCsqInsertIrpEx(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT, PVOID);
PIRP NTAPI IoCsqRemoveIrp(PIO_CSQ, PIO_CSQ_IRP_CONTEXT);
PIRP NTAPI IoCsqRemoveNextIrp(PIO_CSQ, PVOID);
#ifdef __cplusplus
}
#endif
#endif
