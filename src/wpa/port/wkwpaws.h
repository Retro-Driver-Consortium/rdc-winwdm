/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAWS_H
#define WINWDM_WKWPAWS_H
#include <winsock2.h>
#include <windows.h>
/* Force-include only for eloop_win.c, after the system declarations. */
WSAEVENT WkWpaSocketCreate(void);
int WkWpaSocketSelect(SOCKET socket, WSAEVENT event, long mask);
BOOL WkWpaSocketClose(WSAEVENT event);
int WkWpaSocketEnum(SOCKET socket, WSAEVENT event, LPWSANETWORKEVENTS events);
int WkWpaSocketError(void);
#define WSACreateEvent WkWpaSocketCreate
#define WSAEventSelect WkWpaSocketSelect
#define WSACloseEvent WkWpaSocketClose
#define WSAEnumNetworkEvents WkWpaSocketEnum
#define WSAGetLastError WkWpaSocketError
/* The GUI and service stop through their own entry points. The upstream
 * callback uses cdecl where Windows expects WINAPI, and outlives term_event. */
#define SetConsoleCtrlHandler(handler, add) ((void)(handler), (void)(add), TRUE)
#endif
