/* wkwpahost.h - the program-side host of the supplicant, shared by WKWPASVC.EXE
 * (which serves it on its named pipe) and by WKWPA.EXE on Windows 95, 98 and
 * ME (where the window is the supplicant's only holder and calls it directly,
 * record 0036, section 3.6). Win32 code: it keeps the ring of events under a
 * critical section, serves the commands the pipe carries and asks for a new
 * address after a join.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAHOST_H
#define WINWDM_WKWPAHOST_H

#include "wkwpaui.h"

/* WkWpaStart (configuration WKWPA_CONFIG, no debug log), with a monitor
 * installed first that pushes every event line to the ring (and, on
 * "CTRL-EVENT-CONNECTED", wakes the renewal thread). Returns WkWpaStart's
 * result. Once per process. */
int WkHostStart(void);

/* Ends the host. Returns zero if the renewal thread still owns its handles. */
int WkHostStop(void);

/* One command as the pipe or the 9x window brings it: one WkUiCommandAllowed
 * refuses is answered "FAIL" (result WKWPA_OK); "EVENTS <n>" is answered from
 * the ring; "WKWPA_INFO" is answered with WkWpaInfo's bits in decimal (the
 * window of the NT family reads them from the service); every other is given
 * to WkWpaCommand. The reply is NUL-ended in
 * reply (capacity bytes). Returns WkWpaCommand's result for a forwarded
 * command, else WKWPA_OK. */
int WkHostCommand(const char *command, char *reply, unsigned long capacity, unsigned long *length);

/* The whole renewal of addresses, exposed for the host that has no join to wait
 * for: asks every interface of IPHLPAPI's GetInterfaceInfo to renew by
 * IpRenewAddress, the DLL and both functions found at run time. Returns 1
 * when it asked, 0 when it could not (the system has no such DLL or function,
 * in which case the ring holds the line "WKWPA-RENEW-ADVISE", or the list of
 * interfaces could not be read). Not on a hot path: called from the
 * renewal thread only. */
int WkHostRenew(void);

#endif
