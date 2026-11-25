#ifndef WINWDM_RESIDENT_H
#define WINWDM_RESIDENT_H
/* The Windows 2000 DDK's wdm.h and ntddk.h declare the same types and
 * cannot both be included; its ntddk.h carries every WDM name. */
#ifndef _NTDDK_
#include <wdm.h>
#endif

BOOLEAN WkStartResidentPool(void);
VOID WkStopResidentPool(void);
PVOID WkResidentAllocate(SIZE_T bytes);
VOID WkResidentFree(PVOID address);
#endif
