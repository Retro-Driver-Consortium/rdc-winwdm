#ifndef WK_QUEUE_H
#define WK_QUEUE_H
/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif
#include "wkddk.h"

NTSTATUS WkStartQueue(PDEVICE_OBJECT device);
VOID WkStopQueue(void);
BOOLEAN WkQueueReady(void);
NTSTATUS WkQueueRemovalProbe(PDEVICE_OBJECT device, PIO_REMOVE_LOCK lifetime);
BOOLEAN WkRemovalProbePassed(void);
NTSTATUS WkQueueRequest(PIRP irp);
VOID WkCleanupRequests(PFILE_OBJECT file);

/* Backend storage stays valid until Stop has joined the worker or withdrawn
 * the VMM event. There is one worker per loaded kit. */
NTSTATUS WkStartWorker(void);
BOOLEAN WkWakeWorker(void);
VOID WkStopWorker(void);
VOID WkDrainRequests(NTSTATUS status);
#endif
