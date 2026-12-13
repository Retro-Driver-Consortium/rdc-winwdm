/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_WKW69T_RESOURCE_H
#define WK_WKW69T_RESOURCE_H

typedef VOID (NTAPI *WK_PROBE_SET_OWNER)(PERESOURCE, PVOID, ULONG);
typedef BOOLEAN (NTAPI *WK_PROBE_HELD_EXCLUSIVE)(PERESOURCE);
typedef VOID (FASTCALL *WK_PROBE_RELEASE)(PERESOURCE);
typedef VOID (NTAPI *WK_PROBE_RELEASE_FOR)(PERESOURCE, ULONG_PTR);

static BOOLEAN WkProbeResourceOwner(PERESOURCE resource, ULONG_PTR owner,
    WK_PROBE_SET_OWNER setOwner, WK_PROBE_HELD_EXCLUSIVE exclusive,
    WK_PROBE_RELEASE release, WK_PROBE_RELEASE_FOR releaseFor, BOOLEAN legacy)
{
    BOOLEAN held;
    setOwner(resource, (PVOID)owner, 0);
    held = exclusive(resource);
    if (held) release(resource);
    else releaseFor(resource, owner);
    /* NTKERN has no owner-pointer setter or release by owner. Its
     * resource must stay acquired by the calling thread. On WINWDM the
     * tagged pointer must take ownership and be used to release it. */
    return held == legacy;
}

#endif
