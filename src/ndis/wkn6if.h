/* NDIS interface registry, design record 0085, section 13.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Included by wkn6core.c so each route shares its own lock and allocator.
 * WDK 7.1 ndis.h and ifdef.h declare the interface calls at PASSIVE_LEVEL.
 */

typedef struct WK6_IF_PROVIDER {
    struct WK6_IF_PROVIDER *Next;
    WK6_IF_PROVIDER_CHARACTERISTICS Chars;
    PVOID Context;
    unsigned Interfaces;
} WK6_IF_PROVIDER;

typedef struct WK6_IF_LUID_INDEX {
    struct WK6_IF_LUID_INDEX *Next;
    WKN6_U32 Index;
    WKN6_U16 Type;
    BOOLEAN Registered;
} WK6_IF_LUID_INDEX;

typedef struct WK6_IF_ENTRY {
    struct WK6_IF_ENTRY *Next;
    WK6_IF_PROVIDER *Provider;
    WK6_IF_LUID_INDEX *Reservation;
    PVOID Context;
    WK6_NET_LUID Luid;
    WKN6_U32 Index;
} WK6_IF_ENTRY;

typedef struct WK6_IF_STACK_ENTRY {
    struct WK6_IF_STACK_ENTRY *Next;
    WKN6_U32 Higher, Lower;
} WK6_IF_STACK_ENTRY;

#define WK6_LUID_INDEX_LIMIT 0x01000000U
#define WK6_IF_NOT_FOUND 0xC0000034U   /* STATUS_OBJECT_NAME_NOT_FOUND */
#define WK6_IF_COLLISION 0xC0000035U   /* STATUS_OBJECT_NAME_COLLISION */

static WK6_IF_PROVIDER *ifProviders;
static WK6_IF_LUID_INDEX *ifLuidIndices;
static WK6_IF_ENTRY *ifEntries;
static WK6_IF_STACK_ENTRY *ifStack;

static WK6_IF_PROVIDER **ifProviderLink(PVOID handle)
{
    WK6_IF_PROVIDER **link = &ifProviders;
    while (*link && *link != handle) link = &(*link)->Next;
    return link;
}

/* Keeping reservations ordered by type and index finds the lowest free
 * index without scanning the unallocated part of the 24-bit space. */
static WK6_IF_LUID_INDEX **ifLuidLink(WKN6_U16 type, WKN6_U32 index)
{
    WK6_IF_LUID_INDEX **link = &ifLuidIndices;
    while (*link && ((*link)->Type < type ||
        ((*link)->Type == type && (*link)->Index < index)))
        link = &(*link)->Next;
    return link;
}

static WK6_IF_ENTRY **ifIndexLink(WKN6_U32 index)
{
    WK6_IF_ENTRY **link = &ifEntries;
    while (*link && (*link)->Index < index) link = &(*link)->Next;
    return link;
}

static WK6_IF_STACK_ENTRY **ifStackLink(WKN6_U32 higher, WKN6_U32 lower)
{
    WK6_IF_STACK_ENTRY **link = &ifStack;
    while (*link && ((*link)->Higher != higher || (*link)->Lower != lower))
        link = &(*link)->Next;
    return link;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfRegisterProvider(
    WK6_IF_PROVIDER_CHARACTERISTICS *chars, PVOID context, PVOID *handle)
{
    WK6_IF_PROVIDER *provider;
    KIRQL irql;
    if (!chars || !handle || chars->Header.Type != WKN6_OBJECT_DEFAULT ||
        !valid(&chars->Header, 1, sizeof(*chars)) ||
        !chars->QueryObjectHandler || !chars->SetObjectHandler)
        return WKN6_STATUS_INVALID_PARAMETER;
    provider = allocate(sizeof(*provider));
    if (!provider) return WKN6_STATUS_RESOURCES;
    copyBytes(&provider->Chars, chars, sizeof(*chars));
    provider->Context = context;
    initLockOnce();
    Wk6Lock(&irql);
    provider->Next = ifProviders;
    ifProviders = provider;
    *handle = provider;
    Wk6Unlock(irql);
    return WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY VOID WK6_API NdisIfDeregisterProvider(PVOID handle)
{
    WK6_IF_PROVIDER **link, *provider = NULL;
    KIRQL irql;
    initLockOnce();
    Wk6Lock(&irql);
    link = ifProviderLink(handle);
    /* Callers deregister their interfaces before deregistering the provider. */
    if (*link && !(*link)->Interfaces) {
        provider = *link;
        *link = provider->Next;
    }
    Wk6Unlock(irql);
    release(provider);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfAllocateNetLuidIndex(WKN6_U16 type, WKN6_U32 *index)
{
    WK6_IF_LUID_INDEX **link, *entry;
    WKN6_U32 next = 0;
    KIRQL irql;
    if (!type || !index) return WKN6_STATUS_INVALID_PARAMETER;
    entry = allocate(sizeof(*entry));
    if (!entry) return WKN6_STATUS_RESOURCES;
    initLockOnce();
    Wk6Lock(&irql);
    link = ifLuidLink(type, 0);
    while (*link && (*link)->Type == type && (*link)->Index == next) {
        link = &(*link)->Next;
        ++next;
    }
    if (next == WK6_LUID_INDEX_LIMIT) {
        Wk6Unlock(irql);
        release(entry);
        return WKN6_STATUS_RESOURCES;
    }
    entry->Type = type;
    entry->Index = next;
    entry->Next = *link;
    *link = entry;
    *index = next;
    Wk6Unlock(irql);
    return WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfFreeNetLuidIndex(WKN6_U16 type, WKN6_U32 index)
{
    WK6_IF_LUID_INDEX **link, *entry;
    KIRQL irql;
    if (!type || index >= WK6_LUID_INDEX_LIMIT) return WKN6_STATUS_INVALID_PARAMETER;
    initLockOnce();
    Wk6Lock(&irql);
    link = ifLuidLink(type, index);
    entry = *link;
    if (!entry || entry->Type != type || entry->Index != index || entry->Registered) {
        Wk6Unlock(irql);
        return WKN6_STATUS_INVALID_PARAMETER;
    }
    *link = entry->Next;
    Wk6Unlock(irql);
    release(entry);
    return WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfRegisterInterface(PVOID handle, WK6_NET_LUID luid,
    PVOID context, struct _NET_IF_INFORMATION *info, WKN6_U32 *index)
{
    const WKN6_OBJECT_HEADER *h = (const WKN6_OBJECT_HEADER *)info;
    WKN6_U16 type = (WKN6_U16)(luid.Value >> 48);
    WKN6_U32 luidIndex = (WKN6_U32)(luid.Value >> 24) & (WK6_LUID_INDEX_LIMIT - 1);
    WK6_IF_ENTRY **link, *entry;
    WK6_IF_PROVIDER *provider;
    WK6_IF_LUID_INDEX *reservation;
    WKN6_U32 next = 1;
    WKN6_STATUS status = WKN6_STATUS_INVALID_PARAMETER;
    KIRQL irql;

    /* The revision-1 WDK 7.1 NET_IF_INFORMATION prefix is 96 bytes on
     * both architectures. There is no consumer of the variable fields. */
    if (!h || !index || !type || (luid.Value & 0xffffffU) || h->Type != WKN6_OBJECT_DEFAULT ||
        !valid(h, 1, 96))
        return status;
    entry = allocate(sizeof(*entry));
    if (!entry) return WKN6_STATUS_RESOURCES;
    initLockOnce();
    Wk6Lock(&irql);
    provider = *ifProviderLink(handle);
    reservation = *ifLuidLink(type, luidIndex);
    if (provider && reservation && reservation->Type == type && reservation->Index == luidIndex) {
        status = WK6_IF_COLLISION;
        if (!reservation->Registered) {
            link = &ifEntries;
            while (*link && (*link)->Index == next) {
                link = &(*link)->Next;
                ++next;
            }
            status = WKN6_STATUS_RESOURCES;
            if (next) {
                entry->Provider = provider;
                entry->Reservation = reservation;
                entry->Context = context;
                entry->Luid = luid;
                entry->Index = next;
                entry->Next = *link;
                *link = entry;
                ++provider->Interfaces;
                reservation->Registered = TRUE;
                *index = next;
                status = WKN6_STATUS_SUCCESS;
            }
        }
    }
    Wk6Unlock(irql);
    if (status != WKN6_STATUS_SUCCESS) release(entry);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisIfDeregisterInterface(WKN6_U32 index)
{
    WK6_IF_ENTRY **link, *entry;
    WK6_IF_STACK_ENTRY **edge, *item, *removed = NULL;
    KIRQL irql;
    initLockOnce();
    Wk6Lock(&irql);
    link = ifIndexLink(index);
    entry = *link;
    if (!entry || entry->Index != index) {
        Wk6Unlock(irql);
        return;
    }
    *link = entry->Next;
    --entry->Provider->Interfaces;
    entry->Reservation->Registered = FALSE;
    edge = &ifStack;
    while ((item = *edge) != NULL) {
        if (item->Higher == index || item->Lower == index) {
            *edge = item->Next;
            item->Next = removed;
            removed = item;
        } else edge = &item->Next;
    }
    Wk6Unlock(irql);
    while (removed) {
        item = removed;
        removed = item->Next;
        release(item);
    }
    release(entry);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfGetInterfaceIndexFromNetLuid(WK6_NET_LUID luid, WKN6_U32 *index)
{
    WK6_IF_ENTRY *entry;
    WKN6_STATUS status = WK6_IF_NOT_FOUND;
    KIRQL irql;
    if (!index) return WKN6_STATUS_INVALID_PARAMETER;
    initLockOnce();
    Wk6Lock(&irql);
    for (entry = ifEntries; entry && entry->Luid.Value != luid.Value; entry = entry->Next) {}
    if (entry) {
        *index = entry->Index;
        status = WKN6_STATUS_SUCCESS;
    }
    Wk6Unlock(irql);
    return status;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfGetNetLuidFromInterfaceIndex(WKN6_U32 index, WK6_NET_LUID *luid)
{
    WK6_IF_ENTRY *entry;
    WKN6_STATUS status = WK6_IF_NOT_FOUND;
    KIRQL irql;
    if (!luid) return WKN6_STATUS_INVALID_PARAMETER;
    initLockOnce();
    Wk6Lock(&irql);
    entry = *ifIndexLink(index);
    if (entry && entry->Index == index) {
        *luid = entry->Luid;
        status = WKN6_STATUS_SUCCESS;
    }
    Wk6Unlock(irql);
    return status;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisIfAddIfStackEntry(WKN6_U32 higher, WKN6_U32 lower)
{
    WK6_IF_STACK_ENTRY *item;
    WK6_IF_ENTRY *upper, *under;
    WKN6_STATUS status = WK6_IF_NOT_FOUND;
    KIRQL irql;
    if (!higher || !lower || higher == lower) return WKN6_STATUS_INVALID_PARAMETER;
    item = allocate(sizeof(*item));
    if (!item) return WKN6_STATUS_RESOURCES;
    initLockOnce();
    Wk6Lock(&irql);
    upper = *ifIndexLink(higher);
    under = *ifIndexLink(lower);
    if (upper && upper->Index == higher && under && under->Index == lower) {
        status = WK6_IF_COLLISION;
        if (!*ifStackLink(higher, lower)) {
            item->Higher = higher;
            item->Lower = lower;
            item->Next = ifStack;
            ifStack = item;
            status = WKN6_STATUS_SUCCESS;
        }
    }
    Wk6Unlock(irql);
    if (status != WKN6_STATUS_SUCCESS) release(item);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisIfDeleteIfStackEntry(WKN6_U32 higher, WKN6_U32 lower)
{
    WK6_IF_STACK_ENTRY **link, *item;
    KIRQL irql;
    initLockOnce();
    Wk6Lock(&irql);
    link = ifStackLink(higher, lower);
    item = *link;
    if (item) *link = item->Next;
    Wk6Unlock(irql);
    release(item);
}

WK6_LIBRARY VOID Wk6FreeInterfaces(VOID)
{
    WK6_IF_ENTRY *entry;
    WK6_IF_PROVIDER *provider;
    WK6_IF_LUID_INDEX *reservation;
    WK6_IF_STACK_ENTRY *item;
    KIRQL irql;
    initLockOnce();
    Wk6Lock(&irql);
    entry = ifEntries;
    provider = ifProviders;
    reservation = ifLuidIndices;
    item = ifStack;
    ifEntries = NULL;
    ifProviders = NULL;
    ifLuidIndices = NULL;
    ifStack = NULL;
    Wk6Unlock(irql);
    while (entry) {
        WK6_IF_ENTRY *next = entry->Next;
        release(entry);
        entry = next;
    }
    while (provider) {
        WK6_IF_PROVIDER *next = provider->Next;
        release(provider);
        provider = next;
    }
    while (reservation) {
        WK6_IF_LUID_INDEX *next = reservation->Next;
        release(reservation);
        reservation = next;
    }
    while (item) {
        WK6_IF_STACK_ENTRY *next = item->Next;
        release(item);
        item = next;
    }
}
