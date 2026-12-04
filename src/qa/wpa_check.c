/* WPACHECK - the supplicant library's console probe (design record 0036,
 * section 7, step 4): starts the supplicant, prints its info, runs the
 * WKWPA_ADAPTERS and STATUS commands and stops it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"
#include "wkwpa.h"

int main(void)
{
    static const char *commands[] = { "WKWPA_ADAPTERS", "STATUS" };
    /* Static, not a stack local: Watcom builds this without stack probes and
     * the i386 gate (installer/check_i386.py) rejects a page-sized frame. */
    static char reply[4096];
    unsigned long length;
    unsigned i;
    int result = WkWpaStart(NULL, NULL);
    printf("WkWpaStart: %d\nWkWpaInfo: %08lx\n", result, WkWpaInfo());
    for (i = 0; i < 2; ++i) {
        reply[0] = 0;
        result = WkWpaCommand(commands[i], reply, sizeof(reply), &length);
        printf("%s: %d (%lu bytes)\n%s\n", commands[i], result, length, reply);
    }
    WkWpaStop();
    return 0;
}
