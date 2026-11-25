#ifndef WINWDM_VMM_EVENT_H
#define WINWDM_VMM_EVENT_H
/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif

/* Single-waiter, one-shot completion for resident VMM objects. */
void WkInitVmmEvent(PKEVENT event);
void WkSignalVmmEvent(PKEVENT event);
void WkWaitVmmEvent(PKEVENT event);
#endif
