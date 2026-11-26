/* wpaprog_stub.c - link stand-in for the supplicant library until it is merged.
 * Used only by program build checks; never part of a release.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpa.h"

int WkWpaStart(const char *configName, const char *logPath)
{
    (void)configName;
    (void)logPath;
    return WKWPA_ERR_INIT;
}

int WkWpaCommand(const char *command, char *reply, unsigned long capacity,
                 unsigned long *length)
{
    static const char fail[] = "FAIL";
    unsigned long i;
    (void)command;
    if (length) *length = 4;
    if (capacity) {
        for (i = 0; i < 4 && i < capacity - 1; ++i) reply[i] = fail[i];
        reply[i] = 0;
    }
    return WKWPA_ERR_STATE;
}

void WkWpaSetMonitor(WkWpaMonitor monitor, void *context)
{
    (void)monitor;
    (void)context;
}

unsigned long WkWpaInfo(void)
{
    return WKWPA_INFO_NO_DOOR;
}

void WkWpaStop(void)
{
}

int WkWpaPmk(const char *passphrase, const unsigned char *ssid,
             unsigned long ssidLength, unsigned char pmk[32])
{
    (void)passphrase;
    (void)ssid;
    (void)ssidLength;
    (void)pmk;
    return WKWPA_ERR_BAD_KEY;
}
