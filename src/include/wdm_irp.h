#ifndef WINWDM_IRP_H
#define WINWDM_IRP_H
/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif
#define IoReuseIrp WkIoReuseIrp
#ifdef __cplusplus
extern "C" {
#endif
VOID NTAPI IoReuseIrp(PIRP irp, NTSTATUS status);
VOID NTAPI WkIoInitializeAllocatedIrp(PIRP irp, USHORT size, CCHAR count);
#ifdef __cplusplus
}
#endif
#endif
