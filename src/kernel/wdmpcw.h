/* The performance counter library of Windows 7's kernel (PcwRegister,
 * PcwUnregister, PcwCreateInstance, PcwCloseInstance) for hosted kernel
 * images, on systems that have no performance-counter consumer (design
 * record 0086, amendment 8).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMPCW_H
#define WK_WDMPCW_H

#include <stddef.h>

/* The includer supplies, for memory that is never paged and a lock that
 * may be taken at or below DISPATCH_LEVEL:
 *   WK_PCW_ALLOC(bytes), WK_PCW_FREE(block),
 *   WK_PCW_LOCK_T, WK_PCW_LOCK() giving a WK_PCW_LOCK_T, WK_PCW_UNLOCK(token).
 *
 * On Windows 7 a registration and its instances are read only when a
 * consumer (perflib) enumerates or collects the counter set: the callback is
 * invoked and the data blocks are read then, and at no other time. These
 * systems have no consumer, so this is Windows 7's behaviour when nothing
 * reads the counter set: the calls validate and succeed as documented, the
 * table keeps what a later call needs, and no callback is ever invoked and no
 * data block ever read. The documented results (learn.microsoft.com,
 * PcwRegister and PcwCreateInstance):
 *   PcwRegister: STATUS_INVALID_PARAMETER_2 for a Version other than
 *   PCW_VERSION_1 (0x100) or a Name whose Length is 0 or odd;
 *   STATUS_NO_MEMORY; else STATUS_SUCCESS. It captures its input.
 *   PcwCreateInstance: STATUS_INVALID_PARAMETER_4 for a Count the
 *   registration cannot use, STATUS_INVALID_BUFFER_SIZE for a data block
 *   shorter than a counter's Offset + Size in it; else STATUS_SUCCESS.
 * Where Windows would fault (a null pointer argument), the form refuses with
 * STATUS_INVALID_PARAMETER_n for that argument; a handle the table does not
 * hold given to PcwCloseInstance or PcwUnregister is ignored
 * (docs/using/approximate-apis.md). PcwUnregister closes the registration's
 * remaining instances, whose blocks the documentation says stay in use until
 * PcwCloseInstance or PcwUnregister. */

/* WDK 7.1 wdm.h: PCW_COUNTER_DESCRIPTOR, PCW_DATA, PCW_REGISTRATION_INFORMATION
 * and UNICODE_STRING, in their natural layout on x86 and x64. */
typedef struct { unsigned short Id, StructIndex, Offset, Size; } WK_PCW_COUNTER;
typedef struct { const void *Data; unsigned int Size; } WK_PCW_DATA;
typedef struct { unsigned short Length, MaximumLength; void *Buffer; } WK_PCW_STRING;
typedef struct {
    unsigned int Version;
    const WK_PCW_STRING *Name;
    unsigned int CounterCount;
    const WK_PCW_COUNTER *Counters;
    void *Callback;
    void *CallbackContext;
} WK_PCW_INFO;

#define WK_PCW_VERSION_1 0x0100U
#define WK_PCW_SUCCESS 0L
#define WK_PCW_NO_MEMORY ((long)0xC0000017L)
#define WK_PCW_INVALID_PARAMETER_1 ((long)0xC00000EFL)
#define WK_PCW_INVALID_PARAMETER_2 ((long)0xC00000F0L)
#define WK_PCW_INVALID_PARAMETER_3 ((long)0xC00000F1L)
#define WK_PCW_INVALID_PARAMETER_4 ((long)0xC00000F2L)
#define WK_PCW_INVALID_PARAMETER_5 ((long)0xC00000F3L)
#define WK_PCW_INVALID_BUFFER_SIZE ((long)0xC0000206L)

typedef struct WK_PCW_INSTANCE {
    struct WK_PCW_INSTANCE *Next;
} WK_PCW_INSTANCE;

/* A registration keeps, of its input, what PcwCreateInstance checks: the
 * number of data blocks its counters use and each block's least size. */
typedef struct WK_PCW_REGISTRATION {
    struct WK_PCW_REGISTRATION *Next;
    WK_PCW_INSTANCE *Instances;
    unsigned long Blocks;
    unsigned long MinimumSize[1];
} WK_PCW_REGISTRATION;

static WK_PCW_REGISTRATION *wkPcwRegistrations;

/* Under the lock: the link that holds the registration, or NULL. */
static WK_PCW_REGISTRATION **wkPcwFind(const void *registration)
{
    WK_PCW_REGISTRATION **link = &wkPcwRegistrations;
    while (*link && *link != registration) link = &(*link)->Next;
    return *link ? link : NULL;
}

static long wkPcwRegister(void **registration, const WK_PCW_INFO *info)
{
    WK_PCW_REGISTRATION *r;
    WK_PCW_LOCK_T token;
    unsigned long blocks = 0, i, end;
    if (!registration) return WK_PCW_INVALID_PARAMETER_1;
    if (!info || info->Version != WK_PCW_VERSION_1 || !info->Name || !info->Name->Length ||
            (info->Name->Length & 1) || !info->Name->Buffer || (info->CounterCount && !info->Counters))
        return WK_PCW_INVALID_PARAMETER_2;
    for (i = 0; i < info->CounterCount; ++i)
        if (info->Counters[i].StructIndex + 1UL > blocks) blocks = info->Counters[i].StructIndex + 1UL;
    /* At most 65536 blocks: the size cannot overflow. */
    r = (WK_PCW_REGISTRATION *)WK_PCW_ALLOC((unsigned long)(offsetof(WK_PCW_REGISTRATION, MinimumSize) +
        (blocks ? blocks : 1) * sizeof(unsigned long)));
    if (!r) return WK_PCW_NO_MEMORY;
    r->Instances = NULL;
    r->Blocks = blocks;
    for (i = 0; i < blocks; ++i) r->MinimumSize[i] = 0;
    for (i = 0; i < info->CounterCount; ++i) {
        end = (unsigned long)info->Counters[i].Offset + info->Counters[i].Size;
        if (end > r->MinimumSize[info->Counters[i].StructIndex])
            r->MinimumSize[info->Counters[i].StructIndex] = end;
    }
    token = WK_PCW_LOCK();
    r->Next = wkPcwRegistrations;
    wkPcwRegistrations = r;
    WK_PCW_UNLOCK(token);
    *registration = r;
    return WK_PCW_SUCCESS;
}

static void wkPcwUnregister(void *registration)
{
    WK_PCW_REGISTRATION **link, *r = NULL;
    WK_PCW_INSTANCE *instances = NULL, *next;
    WK_PCW_LOCK_T token = WK_PCW_LOCK();
    link = wkPcwFind(registration);
    if (link) {
        r = *link;
        *link = r->Next;
        instances = r->Instances;
    }
    WK_PCW_UNLOCK(token);
    if (!r) return;
    for (; instances; instances = next) {
        next = instances->Next;
        WK_PCW_FREE(instances);
    }
    WK_PCW_FREE(r);
}

static long wkPcwCreateInstance(void **instance, void *registration, const WK_PCW_STRING *name,
    unsigned long count, const WK_PCW_DATA *data)
{
    WK_PCW_REGISTRATION **link;
    WK_PCW_INSTANCE *made;
    WK_PCW_LOCK_T token;
    unsigned long blocks, i, minimumSize;
    if (!instance) return WK_PCW_INVALID_PARAMETER_1;
    token = WK_PCW_LOCK();
    link = wkPcwFind(registration);
    if (!link) {
        WK_PCW_UNLOCK(token);
        return WK_PCW_INVALID_PARAMETER_2;
    }
    blocks = (*link)->Blocks;
    WK_PCW_UNLOCK(token);
    if (!name) return WK_PCW_INVALID_PARAMETER_3;
    if (count < blocks) return WK_PCW_INVALID_PARAMETER_4;
    if (count && !data) return WK_PCW_INVALID_PARAMETER_5;
    /* Unregister can free the registration after unlock. Copy each block's
     * limits under the lock, then read the possibly paged caller array. */
    /* Blocks and MinimumSize never change, so the locked lookup only guards against a freed registration. */
    for (i = 0; i < blocks; ++i) {
        token = WK_PCW_LOCK();
        link = wkPcwFind(registration);
        if (!link) {
            WK_PCW_UNLOCK(token);
            return WK_PCW_INVALID_PARAMETER_2;
        }
        blocks = (*link)->Blocks;
        minimumSize = i < blocks ? (*link)->MinimumSize[i] : 0;
        WK_PCW_UNLOCK(token);
        if (i >= blocks) break;
        if (count < blocks) return WK_PCW_INVALID_PARAMETER_4;
        if (data[i].Size < minimumSize) return WK_PCW_INVALID_BUFFER_SIZE;
    }
    made = (WK_PCW_INSTANCE *)WK_PCW_ALLOC((unsigned long)sizeof(*made));
    if (!made) return WK_PCW_NO_MEMORY;
    token = WK_PCW_LOCK();
    link = wkPcwFind(registration);
    if (!link) {
        WK_PCW_UNLOCK(token);
        WK_PCW_FREE(made);
        return WK_PCW_INVALID_PARAMETER_2;
    }
    made->Next = (*link)->Instances;
    (*link)->Instances = made;
    WK_PCW_UNLOCK(token);
    *instance = made;
    return WK_PCW_SUCCESS;
}

static void wkPcwCloseInstance(void *instance)
{
    WK_PCW_REGISTRATION *r;
    WK_PCW_INSTANCE **link, *found = NULL;
    WK_PCW_LOCK_T token = WK_PCW_LOCK();
    for (r = wkPcwRegistrations; r && !found; r = r->Next)
        for (link = &r->Instances; *link; link = &(*link)->Next)
            if (*link == instance) {
                found = *link;
                *link = found->Next;
                break;
            }
    WK_PCW_UNLOCK(token);
    if (found) WK_PCW_FREE(found);
}

#endif
