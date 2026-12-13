/* The pure part of the supplicant's door (design record 0036, section 3.3):
 * see wknwpa.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wknwpa.h"
#include "ndispure.h"

/* Freestanding: no C run time in the drivers (AGENTS.md, "Coding style"). */
static void copyBytes(unsigned char *to, const unsigned char *from, WKN_WPA_ULONG n)
{
    while (n--)
        *to++ = *from++;
}

/* ------------------------------------------------------------ the OIDs */

#define Q 1
#define S 2

/* Section 3.5's two lists: what driver_ndis.c asks, then what the door asks
 * itself or the window shows. */
static const struct { WKN_WPA_ULONG Oid; int Dirs; } passed[] = {
    { WKN_OID_802_11_BSSID_LIST_SCAN, S },
    { WKN_OID_802_11_BSSID_LIST, Q },
    { WKN_OID_802_11_INFRASTRUCTURE_MODE, Q | S },
    { WKN_OID_802_11_AUTHENTICATION_MODE, Q | S },
    { WKN_OID_802_11_ENCRYPTION_STATUS, Q | S },
    { WKN_OID_802_11_PRIVACY_FILTER, S },
    { WKN_OID_802_11_SSID, Q | S },
    { WKN_OID_802_11_BSSID, Q | S },
    { WKN_OID_802_11_ASSOCIATION_INFORMATION, Q },
    { WKN_OID_802_11_ADD_KEY, S },
    { WKN_OID_802_11_REMOVE_KEY, S },
    { WKN_OID_802_11_ADD_WEP, S },
    { WKN_OID_802_11_REMOVE_WEP, S },
    { WKN_OID_802_11_DISASSOCIATE, S },
    { WKN_OID_802_11_CAPABILITY, Q },
    { WKN_OID_802_11_PMKID, Q | S },
    { WKN_OID_802_3_CURRENT_ADDRESS, Q },
    { WKN_OID_GEN_VENDOR_DESCRIPTION, Q },
    { WKN_OID_GEN_MEDIA_CONNECT_STATUS, Q },
    { WKN_OID_802_11_RSSI, Q },
};

int WkWpaOidAllowed(WKN_WPA_ULONG oid, int set)
{
    unsigned i;
    for (i = 0; i < sizeof passed / sizeof passed[0]; ++i)
        if (passed[i].Oid == oid)
            return (passed[i].Dirs & (set ? S : Q)) != 0;
    return 0;
}

int WkWpaBindingGuid(const unsigned short *name, WKN_WPA_ULONG count, char out[WKN_WPA_NAME])
{
    WKN_WPA_ULONG start = 0, i;
    out[0] = 0;
    if (!name)
        return 0;
    for (i = 0; i < count; ++i)
        if (name[i] == '\\')
            start = i + 1;
    if (count - start != WKN_WPA_NAME - 2)
        return 0;
    for (i = 0; i < WKN_WPA_NAME - 2; ++i) {
        unsigned short c = name[start + i];
        int ok;
        if (i == 0) ok = c == '{';
        else if (i == WKN_WPA_NAME - 3) ok = c == '}';
        else if (i == 9 || i == 14 || i == 19 || i == 24) ok = c == '-';
        else ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
        if (!ok) {
            out[0] = 0;
            return 0;
        }
        out[i] = (char)c;
    }
    out[WKN_WPA_NAME - 2] = 0;
    return 1;
}

WKN_WPA_ULONG WkWpaWireless(WKN_WPA_ULONG oid, WKN_WPA_ULONG status, WKN_WPA_ULONG done)
{
    if (status == WKN_SUCCESS) {
        if (oid == WKN_OID_802_11_BSSID && done == 6)
            return WKN_WPA_YES;
        if (oid == WKN_OID_802_11_SSID && done == 36)   /* NDIS_802_11_SSID: a ULONG and 32 bytes */
            return WKN_WPA_YES;
        return WKN_WPA_UNKNOWN;
    }
    if (status == WKN_NOT_SUPPORTED || status == WKN_INVALID_OID)
        return WKN_WPA_NO;
    return WKN_WPA_UNKNOWN;
}

/* ------------------------------------------------------------ frames */

int WkWpaIsEapol(const unsigned char *frame, WKN_WPA_ULONG length)
{
    return length >= WKN_WPA_MIN_FRAME && frame[12] == 0x88 && frame[13] == 0x8E;
}

WKN_WPA_ULONG WkWpaCheckSend(const unsigned char *frame, WKN_WPA_ULONG length, const unsigned char current[6])
{
    unsigned i;
    if (length < WKN_WPA_MIN_FRAME || length > WKN_WPA_MAX_FRAME || !WkWpaIsEapol(frame, length))
        return WKN_WPA_REFUSED;
    for (i = 0; i < 6; ++i)
        if (frame[6 + i] != current[i])
            return WKN_WPA_REFUSED;
    return WKN_WPA_OK;
}

/* ------------------------------------------------------------ the session */

static void clearQueue(WKN_WPA_SESSION *s)
{
    s->QueueFirst = 0;
    s->QueueCount = 0;
}

void WkWpaSessionBegin(WKN_WPA_SESSION *s, WKN_WPA_ULONG token, int connected)
{
    s->Open = 1;
    s->Token = token;
    s->Admission = WKN_WPA_LIVE;
    s->Epoch = 1;
    s->NextSequence = 1;
    s->OpenCount = 0;
    s->Spoiled = 0;
    s->GivenCurrent = 0;
    s->GivenOld = 0;
    s->HeldHead = s->HeldTail = 0;
    s->State = connected ? WKN_WPA_STATE_CONNECTED : 0;
    s->LostFrames = s->LostStatuses = 0;
    s->Changed = 0;
    clearQueue(s);
}

WKN_WPA_REQ *WkWpaSessionEnd(WKN_WPA_SESSION *s)
{
    WKN_WPA_REQ *held = s->HeldHead;
    s->HeldHead = s->HeldTail = 0;
    s->Open = 0;
    s->OpenCount = 0;
    clearQueue(s);
    return held;
}

WKN_WPA_ULONG WkWpaAdmit(const WKN_WPA_SESSION *s)
{
    if (!s->Open)
        return WKN_WPA_ENDED;
    switch (s->Admission) {
    case WKN_WPA_LIVE: return WKN_WPA_OK;
    case WKN_WPA_GONE: return WKN_WPA_WITHDRAWN;
    default: return WKN_WPA_RESETTING;
    }
}

WKN_WPA_ULONG WkWpaSendPut(WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch, WKN_WPA_ULONG *sequence)
{
    if (epoch != s->Epoch)
        return WKN_WPA_EPOCH_ENDED;
    if (s->OpenCount >= WKN_WPA_SENDS_OPEN)
        return WKN_WPA_RESOURCES;
    *sequence = s->NextSequence++;
    s->OpenSends[s->OpenCount++] = *sequence;
    return WKN_WPA_OK;
}

void WkWpaSendSettled(WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch, WKN_WPA_ULONG sequence, int ok)
{
    unsigned i;
    if (!s->Open || epoch != s->Epoch)
        return;
    for (i = 0; i < s->OpenCount; ++i)
        if (s->OpenSends[i] == sequence) {
            s->OpenSends[i] = s->OpenSends[--s->OpenCount];
            if (!ok)
                s->Spoiled = 1;
            return;
        }
}

int WkWpaSendCurrent(const WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch)
{
    return s->Open && epoch == s->Epoch;
}

/* Whether a send numbered below boundary is still open. */
static int sendsBefore(const WKN_WPA_SESSION *s, WKN_WPA_ULONG boundary)
{
    unsigned i;
    for (i = 0; i < s->OpenCount; ++i)
        if (s->OpenSends[i] < boundary)
            return 1;
    return 0;
}

/* What the request at the head may do now: WKN_WPA_OK (give it), a failure,
 * or WKN_WPA_HELD. */
static WKN_WPA_ULONG turnOf(const WKN_WPA_SESSION *s, const WKN_WPA_REQ *r)
{
    if (r->Epoch != s->Epoch)
        return WKN_WPA_EPOCH_ENDED;
    if (r->Set && s->Spoiled)
        return WKN_WPA_EARLIER_FAILED;
    if (s->GivenOld)
        return WKN_WPA_HELD;              /* the old epoch's given requests first */
    if (r->Set && sendsBefore(s, r->Boundary))
        return WKN_WPA_HELD;              /* the fence: a key set behind message 4 */
    return WKN_WPA_OK;
}

WKN_WPA_ULONG WkWpaRequestPut(WKN_WPA_SESSION *s, WKN_WPA_REQ *r, WKN_WPA_ULONG epoch, int set)
{
    WKN_WPA_ULONG result;
    r->Next = 0;
    r->Epoch = epoch;
    r->Boundary = s->NextSequence;
    r->Set = set;
    r->Given = 0;
    if (epoch != s->Epoch)
        return WKN_WPA_EPOCH_ENDED;
    if (set && s->Spoiled)
        return WKN_WPA_EARLIER_FAILED;
    result = s->HeldHead ? WKN_WPA_HELD : turnOf(s, r);
    if (result == WKN_WPA_OK) {
        r->Given = 1;
        ++s->GivenCurrent;
    } else if (result == WKN_WPA_HELD) {
        if (s->HeldTail)
            s->HeldTail->Next = r;
        else
            s->HeldHead = r;
        s->HeldTail = r;
    }
    return result;
}

void WkWpaRequestSettled(WKN_WPA_SESSION *s, WKN_WPA_REQ *r)
{
    if (!r->Given)
        return;
    r->Given = 0;
    if (r->Epoch == s->Epoch && s->Open) {
        if (s->GivenCurrent)
            --s->GivenCurrent;
    } else if (s->GivenOld) {
        --s->GivenOld;
    }
}

int WkWpaRequestCurrent(const WKN_WPA_SESSION *s, const WKN_WPA_REQ *r)
{
    return s->Open && r->Epoch == s->Epoch;
}

WKN_WPA_REQ *WkWpaNextHeld(WKN_WPA_SESSION *s, WKN_WPA_ULONG *result)
{
    WKN_WPA_REQ *r = s->HeldHead;
    WKN_WPA_ULONG turn;
    if (!r)
        return 0;
    turn = turnOf(s, r);
    if (turn == WKN_WPA_HELD)
        return 0;
    s->HeldHead = r->Next;
    if (!s->HeldHead)
        s->HeldTail = 0;
    r->Next = 0;
    if (turn == WKN_WPA_OK) {
        r->Given = 1;
        ++s->GivenCurrent;
    }
    *result = turn;
    return r;
}

WKN_WPA_ULONG WkWpaNewEpoch(WKN_WPA_SESSION *s, WKN_WPA_REQ **failed)
{
    *failed = s->HeldHead;
    s->HeldHead = s->HeldTail = 0;
    s->GivenOld += s->GivenCurrent;
    s->GivenCurrent = 0;
    s->Epoch = (s->Epoch + 1) & 0xFFFFFFFFUL;   /* the controls carry 32 bits */
    if (!s->Epoch)
        s->Epoch = 1;                     /* 0 is "none" in a reply */
    s->NextSequence = 1;
    s->OpenCount = 0;
    s->Spoiled = 0;
    clearQueue(s);
    return s->Epoch;
}

/* ------------------------------------------------------------ the events */

static void latch(WKN_WPA_SESSION *s, WKN_WPA_ULONG bits)
{
    s->State |= bits;
    s->Changed = 1;
}

/* Room for one entry: the slot to fill, or 0 when the queue is full and holds
 * no frame to evict. An evicted frame is a frame lost. */
static WKN_WPA_ENTRY *room(WKN_WPA_SESSION *s)
{
    unsigned i, at;
    if (s->QueueCount < WKN_WPA_QUEUE)
        return &s->Queue[(s->QueueFirst + s->QueueCount++) % WKN_WPA_QUEUE];
    for (i = 0; i < s->QueueCount; ++i) {
        at = (s->QueueFirst + i) % WKN_WPA_QUEUE;
        if (s->Queue[at].Kind == WKN_WPA_EVENT_FRAME)
            break;
    }
    if (i == s->QueueCount)
        return 0;
    /* Close the gap left by the oldest frame, then take the last slot. */
    for (; i + 1 < s->QueueCount; ++i) {
        WKN_WPA_ENTRY *to = &s->Queue[(s->QueueFirst + i) % WKN_WPA_QUEUE];
        const WKN_WPA_ENTRY *from = &s->Queue[(s->QueueFirst + i + 1) % WKN_WPA_QUEUE];
        to->Kind = from->Kind;
        to->Status = from->Status;
        to->Length = from->Length;
        to->Truncated = from->Truncated;
        copyBytes(to->Data, from->Data, from->Length);
    }
    ++s->LostFrames;
    latch(s, WKN_WPA_STATE_ASSOC_LOST);
    return &s->Queue[(s->QueueFirst + s->QueueCount - 1) % WKN_WPA_QUEUE];
}

void WkWpaFrame(WKN_WPA_SESSION *s, const unsigned char *frame, WKN_WPA_ULONG length)
{
    WKN_WPA_ENTRY *e;
    if (!s->Open || length > WKN_WPA_MAX_FRAME || !WkWpaIsEapol(frame, length))
        return;
    e = room(s);
    if (!e) {
        ++s->LostFrames;
        latch(s, WKN_WPA_STATE_ASSOC_LOST);
        return;
    }
    e->Kind = WKN_WPA_EVENT_FRAME;
    e->Status = 0;
    e->Length = length;
    e->Truncated = 0;
    copyBytes(e->Data, frame, length);
}

void WkWpaStatus(WKN_WPA_SESSION *s, WKN_WPA_ULONG status, const void *buffer, WKN_WPA_ULONG length)
{
    WKN_WPA_ENTRY *e;
    WKN_WPA_ULONG kept;
    if (!s->Open)
        return;
    switch (status) {
    case WKN_MEDIA_CONNECT:
        s->State |= WKN_WPA_STATE_CONNECTED;
        latch(s, WKN_WPA_STATE_MEDIA_CHANGED);
        return;
    case WKN_MEDIA_DISCONNECT:
        s->State &= ~WKN_WPA_STATE_CONNECTED;
        latch(s, WKN_WPA_STATE_MEDIA_CHANGED);
        return;
    case WKN_RESET_START:
        WkWpaResetBegun(s);
        return;
    case WKN_RESET_END:
        /* A failed reset is one whose end carries a failure status in its
         * buffer (record 0036, section 3.3, "The protocol's contract"). */
        {
            WKN_WPA_ULONG result = 0;
            if (buffer && length >= 4) {
                const unsigned char *b = buffer;
                result = (WKN_WPA_ULONG)b[0] | ((WKN_WPA_ULONG)b[1] << 8) | ((WKN_WPA_ULONG)b[2] << 16) |
                    ((WKN_WPA_ULONG)b[3] << 24);
            }
            WkWpaResetEnded(s, result == WKN_SUCCESS);
        }
        return;
    }
    e = room(s);
    if (!e) {
        ++s->LostStatuses;
        latch(s, WKN_WPA_STATE_ASSOC_LOST);
        return;
    }
    kept = length > WKN_WPA_MAX_STATUS ? WKN_WPA_MAX_STATUS : length;
    if (!buffer)
        kept = 0;
    e->Kind = WKN_WPA_EVENT_STATUS;
    e->Status = status;
    e->Length = kept;
    e->Truncated = length > kept;
    if (kept)
        copyBytes(e->Data, (const unsigned char *)buffer, kept);
}

void WkWpaWithdrawn(WKN_WPA_SESSION *s)
{
    if (!s->Open)
        return;
    s->Admission = WKN_WPA_GONE;
    s->State &= ~WKN_WPA_STATE_CONNECTED;
    s->State |= WKN_WPA_STATE_WITHDRAWN;
    latch(s, WKN_WPA_STATE_WAS_WITHDRAWN | WKN_WPA_STATE_ASSOC_LOST);
}

void WkWpaReturned(WKN_WPA_SESSION *s, int connected)
{
    if (!s->Open)
        return;
    s->Admission = WKN_WPA_LIVE;
    s->State &= ~(WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_CONNECTED);
    if (connected)
        s->State |= WKN_WPA_STATE_CONNECTED;
    latch(s, WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_ASSOC_LOST);
}

void WkWpaResetBegun(WKN_WPA_SESSION *s)
{
    if (!s->Open)
        return;
    if (s->Admission == WKN_WPA_LIVE)
        s->Admission = WKN_WPA_IN_RESET;
    latch(s, WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_ASSOC_LOST);
}

void WkWpaResetEnded(WKN_WPA_SESSION *s, int ok)
{
    if (!s->Open)
        return;
    if (s->Admission == WKN_WPA_IN_RESET)
        s->Admission = ok ? WKN_WPA_LIVE : WKN_WPA_RESET_DEAD;
    latch(s, ok ? WKN_WPA_STATE_RESET_ENDED : WKN_WPA_STATE_RESET_FAILED);
}

int WkWpaEventReady(const WKN_WPA_SESSION *s)
{
    return !s->Open || s->Changed || s->QueueCount != 0;
}

static void clearEvent(WKN_WPA_EVENT *out)
{
    out->Reply.Result = WKN_WPA_OK;
    out->Reply.NdisStatus = 0;
    out->Reply.Reserved = 0;
    out->Kind = 0;
    out->State = 0;
    out->LostFrames = out->LostStatuses = 0;
    out->Status = 0;
    out->Length = 0;
    out->Truncated = 0;
    out->Reserved = 0;
}

WKN_WPA_ULONG WkWpaTakeEvent(WKN_WPA_SESSION *s, WKN_WPA_EVENT *out, unsigned char *data)
{
    WKN_WPA_ENTRY *e;
    clearEvent(out);
    out->Reply.Epoch = s->Open ? s->Epoch : 0;
    if (!s->Open) {
        out->Reply.Result = WKN_WPA_ENDED;
        return WKN_WPA_ENDED;
    }
    if (s->Changed) {
        out->Kind = WKN_WPA_EVENT_STATE;
        out->State = s->State;
        out->LostFrames = s->LostFrames;
        out->LostStatuses = s->LostStatuses;
        s->State &= ~WKN_WPA_STATE_LATCHED;
        s->LostFrames = s->LostStatuses = 0;
        s->Changed = 0;
        return WKN_WPA_OK;
    }
    if (!s->QueueCount) {
        out->Reply.Result = WKN_WPA_NONE;
        return WKN_WPA_NONE;
    }
    e = &s->Queue[s->QueueFirst];
    s->QueueFirst = (s->QueueFirst + 1) % WKN_WPA_QUEUE;
    --s->QueueCount;
    out->Kind = e->Kind;
    out->Status = e->Status;
    out->Length = e->Length;
    out->Truncated = e->Truncated;
    copyBytes(data, e->Data, e->Length);
    return WKN_WPA_OK;
}

void WkWpaLost(WKN_WPA_SESSION *s, int frame)
{
    if (!s->Open)
        return;
    if (frame)
        ++s->LostFrames;
    else
        ++s->LostStatuses;
    latch(s, WKN_WPA_STATE_ASSOC_LOST);
}
