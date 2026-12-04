/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaws.h"
WSAEVENT WkWpaSocketCreate(void) { return WSA_INVALID_EVENT; }
int WkWpaSocketSelect(SOCKET socket, WSAEVENT event, long mask)
{ (void) socket; (void) event; (void) mask; return SOCKET_ERROR; }
BOOL WkWpaSocketClose(WSAEVENT event) { (void) event; return FALSE; }
int WkWpaSocketEnum(SOCKET socket, WSAEVENT event, LPWSANETWORKEVENTS events)
{ (void) socket; (void) event; (void) events; return SOCKET_ERROR; }
int WkWpaSocketError(void) { return WSAEOPNOTSUPP; }

/* Text conversion only, no Winsock library or socket initialization. */
char *WkWpaInetNtoa(struct in_addr address)
{
    static char text[16];
    const unsigned char *bytes = (const unsigned char *) &address.s_addr;
    char *out = text;
    unsigned i, value;
    for (i = 0; i < 4; ++i) {
        value = bytes[i];
        if (value >= 100) *out++ = (char) ('0' + value / 100);
        if (value >= 10) *out++ = (char) ('0' + (value / 10) % 10);
        *out++ = (char) ('0' + value % 10);
        *out++ = i == 3 ? 0 : '.';
    }
    return text;
}
