/* wkwpapipe.h - the pipe client of the Wi-Fi windows (wkwpapipe.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAPIPE_H
#define WINWDM_WKWPAPIPE_H

/* Sends command to the service's pipe and reads its reply (at most capacity
 * bytes, *bytes of them), the pipe's owner LocalSystem; FALSE with the last
 * error set (ERROR_ACCESS_DENIED where the calls or the owner are not right). */
BOOL pipeRequest(const char *command, char *reply, DWORD capacity, DWORD *bytes);

#endif
