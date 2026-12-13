/* Classified OIDs of the NT miniport translator (record 0030, section 3.7a).
 * OIDs and buffer formats: XP DDK ntddndis.h; the NDIS DDK's miniport
 * query/set handlers and NdisMQuery/SetInformationComplete.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static int translatorOid(unsigned long oid)
{
    unsigned i;
    for (i = 0; i < sizeof(supported) / sizeof(supported[0]); ++i)
        if (supported[i] == oid) return 1;
    return 0;
}

static int proxyOid(unsigned long oid)
{
    /* The native translator has no consumer for the miniport's offload
     * capabilities, private WMI GUIDs or power/wake state. */
    return oid && (oid >> 24) != 0xfd && (oid >> 24) != 0xfc &&
        oid != 0x00010117UL /* OID_GEN_SUPPORTED_GUIDS */ &&
        !translatorOid(oid);
}

static void keepOidList(WKT *t, const unsigned char *data, unsigned long length)
{
    WKT_OIDS *o = t->Oids;
    unsigned long offset;
    o->ListCount = 0;
    if (length > WKT_OID_LIST_BYTES || length % 4) return;
    for (offset = 0; offset < length; offset += 4) {
        unsigned long oid = readUlong(data + offset);
        unsigned i = o->ListCount;
        if (!proxyOid(oid)) continue;
        while (i && o->List[i - 1] > oid) --i;
        if (i && o->List[i - 1] == oid) continue;
        {
            unsigned j;
            for (j = o->ListCount; j > i; --j) o->List[j] = o->List[j - 1];
        }
        o->List[i] = oid;
        ++o->ListCount;
    }
}

static unsigned long querySupportedLocked(WKT *t, const unsigned long *local, unsigned localCount,
    unsigned char *buffer, unsigned long length, unsigned long *done, unsigned long *needed)
{
    unsigned a = 0, b = 0, count = t->Oids ? t->Oids->ListCount : 0;
    unsigned long size = (localCount + count) * 4UL;
    if (length < size) {
        unlock(t);
        *needed = size;
        return WKT_INVALID_LENGTH;
    }
    while (a < localCount || b < count) {
        if (b == count || (a < localCount && local[a] < t->Oids->List[b]))
            put4(buffer, local[a++]);
        else
            put4(buffer, t->Oids->List[b++]);
        buffer += 4;
    }
    unlock(t);
    *done = size;
    return WKN_SUCCESS;
}

static unsigned long oidStatus(unsigned long status, unsigned long length,
    unsigned long *done, unsigned long *needed)
{
    if (*done > length || status == WKN_ADAPTER_REMOVED) {
        *done = *needed = 0;
        if (status != WKN_ADAPTER_REMOVED) return WKN_FAILURE;
    }
    return status;
}

struct WKT_OID_REQUEST {
    WKT_OID_REQUEST *Next;
    size_t Sequence;
    unsigned long Length;
    unsigned char Answered;
    unsigned char Data[1];
};

/* Odd sequence tokens distinguish these requests from aligned slot pointers.
 * An abandoned token and its buffer stay live until the host has let go. */
static WKT_OID_REQUEST **forwardedOidLink(WKT_OIDS *o, size_t sequence)
{
    WKT_OID_REQUEST **link = &o->Requests;
    while (*link && (*link)->Sequence != sequence) link = &(*link)->Next;
    return link;
}

static void freeForwardedOid(WKT_OIDS *o, WKT_OID_REQUEST *r)
{
    o->Free(r, sizeof(*r) + r->Length);
}

static void clearForwardedOidLocked(WKT_OIDS *o)
{
    o->SystemBuffer = 0;
    o->SystemDone = o->SystemNeeded = 0;
    o->Phase = WKT_OID_IDLE;
}

/* A DONE request is already back from the host and can be freed now.
 * The issuer or the late host callback reclaims any other allocation. */
static WKT_OID_REQUEST *abandonForwardedOidLocked(WKT_OIDS *o)
{
    WKT_OID_REQUEST *r = 0;
    if (o && o->Phase != WKT_OID_IDLE) {
        if (o->Phase == WKT_OID_DONE) {
            r = o->Requests;
            o->Requests = r->Next;
        }
        clearForwardedOidLocked(o);
    }
    return r;
}

static void forwardedOidDone(WKT *t, size_t sequence, unsigned long status,
    unsigned long done, unsigned long needed)
{
    WKT_OIDS *o = t->Oids;
    WKT_OID_REQUEST **link, *r, *discard = 0;
    int schedule = 0;
    lock(t);
    link = forwardedOidLink(o, sequence);
    r = *link;
    if (!r || r->Answered) {
        unlock(t);
        return;
    }
    r->Answered = 1;
    if (sequence == o->Sequence && o->Phase != WKT_OID_IDLE) {
        o->Status = oidStatus(status, r->Length, &done, &needed);
        o->Done = done;
        o->Needed = needed;
        if (o->Phase == WKT_OID_PENDING) {
            o->Phase = WKT_OID_DONE;
            schedule = t->Open;
        }
    } else if (sequence != o->Sequence || !o->Issuing) {
        *link = r->Next;
        discard = r;
    }
    unlock(t);
    if (discard) freeForwardedOid(o, discard);
    if (schedule) kick(t);
}

/* The translator lock is held and the current request is DONE. */
static WKT_OID_REQUEST *takeForwardedOidLocked(WKT_OIDS *o, int *set, unsigned long *status)
{
    WKT_OID_REQUEST *r = o->Requests;
    *set = o->Set;
    *status = o->Status;
    o->Requests = r->Next;
    /* Only the serialized miniport callback can publish the current
     * request's bytes and counts to NDIS. */
    if (!*set) copyBytes(o->SystemBuffer, r->Data, o->Done);
    *o->SystemDone = o->Done;
    *o->SystemNeeded = o->Needed;
    clearForwardedOidLocked(o);
    return r;
}

static void completeForwardedOid(WKT *t, WKT_OID_REQUEST *r, int set, unsigned long status)
{
    freeForwardedOid(t->Oids, r);
    t->Oids->Complete(t->Sys->Context, set, status);
}

unsigned long WkTrForwardOid(WKT *t, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed)
{
    WKT_OIDS *o = t->Oids;
    WKT_OID_REQUEST *r;
    unsigned long status, hostDone = 0, hostNeeded = 0;
    size_t sequence;
    unsigned i;
    void *handle;
    void (*freeBuffer)(void *, unsigned long);
    int schedule = 0;
    *done = *needed = 0;
    if (!o || !proxyOid(oid)) return WKN_NOT_SUPPORTED;
    lock(t);
    if (!t->Open || t->State != WKT_BOUND || !t->Handle) {
        unlock(t);
        return WKN_FAILURE;
    }
    for (i = 0; i < o->ListCount && o->List[i] != oid; ++i) {}
    if (i == o->ListCount) {
        unlock(t);
        return WKN_NOT_SUPPORTED;
    }
    if (o->Phase != WKT_OID_IDLE || o->Issuing || length > ~0UL - sizeof(*r)) {
        unlock(t);
        return WKN_RESOURCES;
    }
    do {
        o->Sequence = (o->Sequence + 2) | 1;
    } while (*forwardedOidLink(o, o->Sequence));
    sequence = o->Sequence;
    freeBuffer = o->Free;
    o->Set = (unsigned char)set;
    o->SystemBuffer = buffer;
    o->SystemDone = done;
    o->SystemNeeded = needed;
    o->Issuing = 1;
    o->Phase = WKT_OID_ISSUING;
    unlock(t);

    r = o->Allocate(sizeof(*r) + length);
    if (r) {
        r->Sequence = sequence;
        r->Length = length;
        r->Answered = 0;
        if (!set) zeroBytes(r->Data, length);
    }
    lock(t);
    if (!r || o->Phase == WKT_OID_IDLE || !t->Open || t->State != WKT_BOUND || !t->Handle) {
        status = r ? WKN_FAILURE : WKN_RESOURCES;
        clearForwardedOidLocked(o);
    } else {
        handle = t->Handle;
        if (set) copyBytes(r->Data, buffer, length);
        r->Next = o->Requests;
        o->Requests = r;
        unlock(t);
        status = t->Host->Request(handle, set, oid, r->Data, length, &hostDone, &hostNeeded,
            (void *)sequence);
        lock(t);
        if (o->Phase == WKT_OID_IDLE) {
            if (status != WKN_PENDING || r->Answered) o->Requests = r->Next;
            else r = 0;
            status = WKN_FAILURE;
        } else if (status == WKN_PENDING) {
            o->Phase = r->Answered ? WKT_OID_DONE : WKT_OID_PENDING;
            schedule = r->Answered && t->Open;
            r = 0;
        } else {
            status = oidStatus(status, length, &hostDone, &hostNeeded);
            if (!set) copyBytes(buffer, r->Data, hostDone);
            *done = hostDone;
            *needed = hostNeeded;
            o->Requests = r->Next;
            clearForwardedOidLocked(o);
        }
    }
    o->Issuing = 0;
    unlock(t);
    if (r) freeBuffer(r, sizeof(*r) + r->Length);
    if (schedule) kick(t);
    return status;
}
