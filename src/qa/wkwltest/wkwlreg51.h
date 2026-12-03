/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define WKWL_SURPRISE_REMOVE_OK 0x80 /* XP DDK's NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */

static ULONG registrationAttributes;

static NDIS_STATUS registerMiniport51(NDIS_HANDLE wrapper, WKWL_CHARS51 *chars, UINT version)
{
    NDIS_STATUS st;

    registrationAttributes = WKWL_SURPRISE_REMOVE_OK;
    chars->V50.MinorNdisVersion = 1;
    st = NdisMRegisterMiniport(wrapper, &chars->V50, sizeof(*chars));
    say("register 5.1", (ULONG)st);

    /* The 2000 stub reports 5.0 but accepts 5.1. On 98 SE and Me the
     * native 5.0 NDIS owns registration and calls no 5.1 handlers
     * (record 0044, sections 3.2, 3.3 and 3.7). */
    if (st != NDIS_STATUS_SUCCESS && version == 0x00050000U) {
        registrationAttributes = 0;
        chars->V50.MinorNdisVersion = 0;
        st = NdisMRegisterMiniport(wrapper, &chars->V50, sizeof(chars->V50));
        say("register 5.0", (ULONG)st);
    }
    return st;
}

/* The 5.0 characteristics have no shutdown slot (record 0044, sections
 * 3.2 and 3.7). Use the 2000 DDK's separate registration only on fallback. */
static void registerFallbackShutdown(NDIS_HANDLE handle, NDIS_HANDLE context,
                                     ADAPTER_SHUTDOWN_HANDLER handler)
{
    if (registrationAttributes == 0) {
        NdisMRegisterAdapterShutdownHandler(handle, context, handler);
        say("shutdown handler registered", 0);
    }
}

static void deregisterFallbackShutdown(NDIS_HANDLE handle)
{
    if (registrationAttributes == 0) NdisMDeregisterAdapterShutdownHandler(handle);
}
