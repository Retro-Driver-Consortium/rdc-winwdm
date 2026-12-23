/* WDMWAVE.DLL's part of the shared levels, the mixer clients and the mixer
 * driver on NT 3.1 to 4.0 (design record 0181, sections 6.4 and 7).
 * Included by wdmwave.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WAVEMIX_NT_H
#define WK_WAVEMIX_NT_H

#define WATCH_POLL_MS 250              /* levels read this often where the host takes no WAIT */

static const GUID mixClientSet = WK_MIX_CLIENT_SET;
static void enumerate(void);

/* ----------------------------------------------------------- the host */

static HANDLE openControl(DWORD flags)
{
    return CreateFile("\\\\.\\WDMHOST", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, flags, NULL);
}

/* One request on a handle opened with or without FILE_FLAG_OVERLAPPED. */
static BOOL hostRequest(HANDLE h, DWORD code, void *in, DWORD inBytes, void *out, DWORD outBytes)
{
    OVERLAPPED ov;
    DWORD got = 0;
    BOOL ok;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    ok = DeviceIoControl(h, code, in, inBytes, out, outBytes, &got, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &got, TRUE);
    CloseHandle(ov.hEvent);
    return ok && got == outBytes;
}

/* The settings the host read at its start. Without a host that answers,
 * nothing of record 0181 is in force but the Good conversion. */
static void readPolicy(void)
{
    WK_AUDIO_POLICY p;
    memset(&policy, 0, sizeof(policy));
    if (control == INVALID_HANDLE_VALUE) control = openControl(0);
    if (control != INVALID_HANDLE_VALUE && hostRequest(control, WH_IOCTL_AUDIO_POLICY, NULL, 0, &p, sizeof(p)) &&
        p.Version == WK_AUDIO_POLICY_VERSION) policy = p;
}

static BOOL getLevels(HANDLE h, const ENDPOINT *ep, WH_MIXER_STATE *state)
{
    WH_MIXER_ENDPOINT e;
    e.Interface = ep->Interface;
    e.Pin = ep->Pin;
    return hostRequest(h, WH_IOCTL_MIXER_GET, &e, sizeof(e), state, sizeof(*state)) && state->Version == WH_MIXER_VERSION;
}

static BOOL changeLevels(HANDLE h, const ENDPOINT *ep, ULONG line, ULONG mask, ULONG volume, ULONG mute, WH_MIXER_STATE *state)
{
    WH_MIXER_SET set;
    set.Interface = ep->Interface;
    set.Pin = ep->Pin;
    set.Line = line;
    set.Mask = mask;
    set.Volume = volume;
    set.Mute = mute;
    return hostRequest(h, WH_IOCTL_MIXER_SET, &set, sizeof(set), state, sizeof(*state));
}

/* ------------------------------------------- a change of any level awaited */

static void watchOpen(WATCH *w)
{
    memset(w, 0, sizeof(*w));
    w->Control = openControl(FILE_FLAG_OVERLAPPED);
    w->Ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
}

/* Waits for a generation other than the one of the levels last read, so a
 * change made since that reading ends the wait at once. */
static void watchArm(WATCH *w, ULONG generation)
{
    DWORD got;
    if (w->Control == INVALID_HANDLE_VALUE || w->Pending) return;
    w->Wait.Generation = generation;
    ResetEvent(w->Ov.hEvent);
    w->Pending = DeviceIoControl(w->Control, WH_IOCTL_MIXER_WAIT, &w->Wait, sizeof(w->Wait), &w->Wait, sizeof(w->Wait), &got, &w->Ov) ||
                 GetLastError() == ERROR_IO_PENDING;
    w->Polled = GetTickCount();
}

/* TRUE when the levels are to be read again: the wait ended, or none is
 * taken by the host and the time has come. */
static BOOL watchDue(WATCH *w)
{
    if (!w->Control || w->Control == INVALID_HANDLE_VALUE) return FALSE;
    if (!w->Pending) return GetTickCount() - w->Polled >= WATCH_POLL_MS;
    if (WaitForSingleObject(w->Ov.hEvent, 0) != WAIT_OBJECT_0) return FALSE;
    w->Pending = FALSE;
    return TRUE;
}

/* The handle's close ends its wait (NT 3.1 has no CancelIo), whose request
 * is over before its memory is. */
static void watchClose(WATCH *w)
{
    if (w->Control != INVALID_HANDLE_VALUE) CloseHandle(w->Control);
    if (w->Pending) WaitForSingleObject(w->Ov.hEvent, INFINITE);
    if (w->Ov.hEvent) CloseHandle(w->Ov.hEvent);
    w->Control = INVALID_HANDLE_VALUE;
    w->Pending = FALSE;
    w->Ov.hEvent = NULL;
}

/* ------------------------------------------------------ a stream's levels */

static void streamLevels(STREAM *s)
{
    WH_MIXER_STATE state;
    if (getLevels(s->Watch.Control, &s->Ep, &state)) {
        s->Master = state.Master;
        s->Wave = state.Wave;
        s->Mute = state.Mute;
        s->Generation = state.Generation;
        watchArm(&s->Watch, s->Generation);
    } else s->Watch.Polled = GetTickCount();       /* asked again (watchDue) */
}

/* The worker's own handle also makes the wave line active for as long as
 * the stream, or its process, lives. */
static void streamLevelsOpen(STREAM *s)
{
    WH_MIXER_STATE state;
    s->Master = s->Wave = 0xffffffffUL;
    s->Watch.Control = INVALID_HANDLE_VALUE;
    if (s->Capture || !policy.VolumeControl) return;
    /* Silent until the levels are known: the saved ones may be low. */
    s->Master = s->Wave = 0;
    watchOpen(&s->Watch);
    if (s->Watch.Control == INVALID_HANDLE_VALUE) return;
    changeLevels(s->Watch.Control, &s->Ep, WH_MIXER_LINE_STREAM, 0, 0, 0, &state);
    streamLevels(s);
}

/* The one gain of a packet, whoever mixes it afterwards. */
static void scalePacket(STREAM *s, BYTE *data, ULONG bytes)
{
    WK_MIX_GAIN gain;
    if (!policy.VolumeControl) return;
    WkMixGain(s->Master, s->Wave, s->Level, s->Mute, &gain);
    /* A mono output has one value, the low word; its stereo programs are
     * folded only later, in the host. */
    if (s->Ep.MaxChannels < 2) gain.Right = gain.Left;
    WkMixScale(data, bytes, s->Device.wBitsPerSample, s->Device.nChannels, &gain);
}

/* With VolumeControl 0, the process's own levels: one for each kind of output
 * it has seen (driver, name and pin), until the driver is unloaded. A place
 * in outs is another output's after a new enumeration, and a device with no
 * instance ID of its own then has a new interface number; so outputs of one
 * kind share their level, and none comes back at another. */
typedef struct KEPT {
    struct KEPT *Next;
    ULONG Pin;
    DWORD Volume;
    char Kind[sizeof(outs[0].Kind)];
} KEPT;
static KEPT *kept;

/* An output's; NULL without memory for it, and then there is no stream and
 * no level to set or tell until there is some. */
static KEPT *keptVolume(ENDPOINT *ep)
{
    KEPT *k = ep->Kept;
    if (k) return k;
    EnterCriticalSection(&enumLock);
    for (k = kept; k && (k->Pin != ep->Pin || lstrcmpi(k->Kind, ep->Kind)); k = k->Next) ;
    if (!k && (k = (KEPT *)GlobalAlloc(GPTR, sizeof(*k))) != NULL) {
        k->Pin = ep->Pin;
        k->Volume = 0xffffffffUL;
        lstrcpy(k->Kind, ep->Kind);
        k->Next = kept;
        kept = k;
    }
    ep->Kept = k;
    LeaveCriticalSection(&enumLock);
    return k;
}

static void forgetVolumes(void)
{
    while (kept) {
        KEPT *k = kept;
        kept = k->Next;
        GlobalFree((HGLOBAL)k);
    }
}

/* WODM_GETVOLUME, or WODM_SETVOLUME with set: of a device (s NULL), the
 * level every program shares, or of a stream, its own. With VolumeControl 0
 * each process has its own level of a device, as before record 0181. */
static DWORD outputVolume(UINT id, STREAM *s, const DWORD *set, DWORD *out)
{
    WH_MIXER_STATE state;
    if ((int)id >= nOut) return MMSYSERR_BADDEVICEID;
    if (!set && !out) return MMSYSERR_INVALPARAM;
    if (!policy.VolumeControl) {
        KEPT *k = keptVolume(&outs[id]);
        if (!k) return MMSYSERR_NOMEM;
        if (!set) *out = k->Volume;
        else {
            k->Volume = *set;
            if (s) s->Volume = *set;
        }
    } else if (s) {
        if (set) s->Level = *set;
        else *out = s->Level;
    } else {
        if (set ? !changeLevels(control, &outs[id], WH_MIXER_LINE_WAVE, WH_MIXER_MASK_VOLUME, *set, 0, &state)
                : !getLevels(control, &outs[id], &state)) return MMSYSERR_NOTENABLED;
        if (!set) *out = state.Wave;
    }
    return MMSYSERR_NOERROR;
}

/* ------------------------------------------------------- the mixer driver */

typedef struct { HANDLE hmx; void *pReserved0; DWORD dwCallback, dwInstance; } MIXERDESC;

typedef struct MIXHANDLE {
    struct MIXHANDLE *Next;
    UINT Device;
    HANDLE Handle;
    DWORD Callback, Instance, Flags;
    WH_MIXER_STATE Last;               /* what the program has been told */
} MIXHANDLE;

typedef struct NOTIFIER {
    struct NOTIFIER *Next;
    HANDLE Thread, Stop;
    DWORD Id;
} NOTIFIER;

static CRITICAL_SECTION mixLock;       /* the two below; never held in a callback */
static MIXHANDLE *mixHandles;
static NOTIFIER *notifier, *ending;    /* ending: those told to stop from their own callback */

static void describeOutput(UINT id, const WH_MIXER_STATE *state, WKMX_DEVICE *d)
{
    int i;
    memset(d, 0, sizeof(*d));
    for (i = 0; outs[id].Shown[i]; ++i) d->Name[i] = (BYTE)outs[id].Shown[i];
    d->Mid = 0xffff;
    d->Pid = 1;
    d->Version = 0x0100;
    d->Device = id;
    d->Channels = outs[id].MaxChannels >= 2 ? 2 : 1;
    d->Active = state->Active != 0;
    d->Master = state->Master;
    d->Wave = state->Wave;
    d->Mute = state->Mute;
}

/* Tells one handle one change; FALSE when there is none to tell. The lock
 * is left for the callback, which may close any handle. */
static BOOL tellOne(const WH_MIXER_STATE *now)
{
    MIXHANDLE *h, copy;
    DWORD message = WKMX_CONTROL_CHANGE, param = 0;
    EnterCriticalSection(&mixLock);
    for (h = mixHandles; h && !param; h = h->Next) {
        const WH_MIXER_STATE *n = &now[h->Device];
        if (!n->Version) continue;
        if (h->Last.Master != n->Master) { h->Last.Master = n->Master; param = 1; }
        else if ((h->Last.Mute ^ n->Mute) & WH_MIXER_MUTE_MASTER) { h->Last.Mute ^= WH_MIXER_MUTE_MASTER; param = 2; }
        else if (h->Last.Wave != n->Wave) { h->Last.Wave = n->Wave; param = 3; }
        else if ((h->Last.Mute ^ n->Mute) & WH_MIXER_MUTE_WAVE) { h->Last.Mute ^= WH_MIXER_MUTE_WAVE; param = 4; }
        else if (h->Last.Changes != n->Changes) {
            h->Last.Changes = n->Changes;
            message = WKMX_LINE_CHANGE;
            param = WKMX_SOURCE;
        }
        if (param) copy = *h;
    }
    LeaveCriticalSection(&mixLock);
    if (!param) return FALSE;
    if (driverCallback && copy.Callback)
        driverCallback(copy.Callback, HIWORD(copy.Flags), copy.Handle, message, copy.Instance, param, 0);
    return TRUE;
}

/* The levels of every output with an open handle, all of one generation. */
static BOOL readAll(HANDLE h, WH_MIXER_STATE *now, ULONG *generation)
{
    BOOL used[MAXDEV], whole;
    MIXHANDLE *m;
    int i, tries;
    for (tries = 0; tries < 16; ++tries) {
        memset(used, 0, sizeof(used));
        memset(now, 0, MAXDEV * sizeof(*now));
        EnterCriticalSection(&mixLock);
        for (m = mixHandles; m; m = m->Next) used[m->Device] = TRUE;
        LeaveCriticalSection(&mixLock);
        whole = TRUE;
        *generation = 0;
        for (i = 0; i < MAXDEV; ++i) {
            if (!used[i]) continue;
            if (!getLevels(h, &outs[i], &now[i])) { memset(&now[i], 0, sizeof(now[i])); continue; }
            if (*generation && now[i].Generation != *generation) whole = FALSE;
            *generation = now[i].Generation;
        }
        if (whole) return *generation != 0;
    }
    return FALSE;
}

static DWORD WINAPI notify(LPVOID context)
{
    NOTIFIER *n = context;
    WATCH w;
    WH_MIXER_STATE now[MAXDEV];
    ULONG generation;
    HANDLE waits[2];
    watchOpen(&w);
    waits[0] = n->Stop;
    waits[1] = w.Ov.hEvent;
    while (WaitForSingleObject(n->Stop, 0) != WAIT_OBJECT_0) {
        if (w.Control == INVALID_HANDLE_VALUE) { WaitForSingleObject(n->Stop, INFINITE); break; }
        if (readAll(w.Control, now, &generation)) {
            while (WaitForSingleObject(n->Stop, 0) != WAIT_OBJECT_0 && tellOne(now)) ;
            if (WaitForSingleObject(n->Stop, 0) == WAIT_OBJECT_0) break;
            watchArm(&w, generation);
        } else w.Polled = GetTickCount();
        while (!watchDue(&w))
            if (WaitForMultipleObjects(w.Pending ? 2 : 1, waits, FALSE, WATCH_POLL_MS) == WAIT_OBJECT_0) goto stopped;
    }
stopped:
    watchClose(&w);
    return 0;
}

static void freeNotifier(NOTIFIER *n)
{
    WaitForSingleObject(n->Thread, INFINITE);
    CloseHandle(n->Thread);
    CloseHandle(n->Stop);
    GlobalFree((HGLOBAL)n);
}

/* The notifiers that were told to stop from inside their own callback and
 * have ended since. Nothing is waited for: WinMM comes here within the
 * loader's lock, which a thread needs to end, and each holds the DLL. */
static void reapNotifiers(void)
{
    NOTIFIER **link, *n;
    do {
        EnterCriticalSection(&mixLock);
        for (link = &ending; *link && WaitForSingleObject((*link)->Thread, 0) != WAIT_OBJECT_0; link = &(*link)->Next) ;
        n = *link;
        if (n) *link = n->Next;
        LeaveCriticalSection(&mixLock);
        if (n) freeNotifier(n);
    } while (n);
}

/* The DLL goes, so no thread of it runs any more, or only the one that is
 * here: nothing to wait for. */
static void forgetNotifiers(void)
{
    NOTIFIER *n;
    while ((n = ending) != NULL) {
        ending = n->Next;
        CloseHandle(n->Thread);
        CloseHandle(n->Stop);
        GlobalFree((HGLOBAL)n);
    }
}

/* Ends the notifier when no handle is left, or all of it for DRV_FREE. */
static void stopNotifier(void)
{
    NOTIFIER *n = NULL;
    EnterCriticalSection(&mixLock);
    if (!mixHandles && notifier) {
        n = notifier;
        notifier = NULL;
        SetEvent(n->Stop);
        if (n->Id == GetCurrentThreadId()) { n->Next = ending; ending = n; n = NULL; }
    }
    LeaveCriticalSection(&mixLock);
    if (n) freeNotifier(n);
}

static DWORD openMixer(UINT id, MIXHANDLE **out, const MIXERDESC *desc, DWORD flags)
{
    MIXHANDLE *h;
    HMODULE held;
    BOOL ok = TRUE;
    reapNotifiers();
    h = (MIXHANDLE *)GlobalAlloc(GPTR, sizeof(*h));
    if (!h) return MMSYSERR_NOMEM;
    h->Device = id;
    h->Handle = desc->hmx;
    h->Callback = desc->dwCallback;
    h->Instance = desc->dwInstance;
    h->Flags = flags;
    if (!getLevels(control, &outs[id], &h->Last)) { GlobalFree((HGLOBAL)h); return MMSYSERR_NOTENABLED; }
    held = holdSelf();
    EnterCriticalSection(&mixLock);
    h->Next = mixHandles;
    mixHandles = h;
    if (!notifier) {
        notifier = (NOTIFIER *)GlobalAlloc(GPTR, sizeof(*notifier));
        if (notifier) {
            notifier->Stop = CreateEvent(NULL, TRUE, FALSE, NULL);
            if (notifier->Stop) notifier->Thread = ownThread(&held, notify, notifier, &notifier->Id);
            if (!notifier->Thread) {
                if (notifier->Stop) CloseHandle(notifier->Stop);
                GlobalFree((HGLOBAL)notifier);
                notifier = NULL;
            }
        }
        if (!notifier) { mixHandles = h->Next; ok = FALSE; }
    }
    LeaveCriticalSection(&mixLock);
    releaseSelf(held);
    if (!ok) { GlobalFree((HGLOBAL)h); return MMSYSERR_NOMEM; }
    *out = h;
    return MMSYSERR_NOERROR;
}

static DWORD closeMixer(MIXHANDLE *h)
{
    MIXHANDLE **link;
    EnterCriticalSection(&mixLock);
    for (link = &mixHandles; *link && *link != h; link = &(*link)->Next) ;
    if (*link) *link = h->Next;
    LeaveCriticalSection(&mixLock);
    GlobalFree((HGLOBAL)h);
    stopNotifier();
    return MMSYSERR_NOERROR;
}

/* The line, control and value requests, of an open handle's output or, for
 * a program that names the mixer by its number, of that one. */
static DWORD mixerRequest(UINT id, UINT message, void *p, DWORD flags)
{
    WH_MIXER_STATE state;
    WKMX_DEVICE d;
    WKMX_CHANGE change;
    DWORD result;
    if ((int)id >= nOut) return MMSYSERR_BADDEVICEID;
    if (!p) return MMSYSERR_INVALPARAM;
    if (!getLevels(control, &outs[id], &state)) return MMSYSERR_NOTENABLED;
    describeOutput(id, &state, &d);
    switch (message) {
    case WKMX_GETLINEINFO: return WkMxLineInfo(&d, p, flags);
    case WKMX_GETLINECONTROLS: return WkMxLineControls(&d, p, flags);
    case WKMX_GETCONTROLDETAILS: return WkMxGetDetails(&d, p, flags);
    }
    result = WkMxSetDetails(&d, p, flags, &change);
    if (result == MMSYSERR_NOERROR &&
        !changeLevels(control, &outs[id], change.Line, change.Mask, change.Volume, change.Mute, &state))
        result = MMSYSERR_NOTENABLED;
    return result;
}

static DWORD mixerCaps(UINT id, void *out, DWORD size)
{
    WH_MIXER_STATE state;
    WKMX_DEVICE d;
    WKMX_CAPS caps;
    memset(&state, 0, sizeof(state));
    describeOutput(id, &state, &d);
    WkMxCaps(&d, &caps);
    memcpy(out, &caps, size < sizeof(caps) ? size : sizeof(caps));
    return MMSYSERR_NOERROR;
}

DWORD APIENTRY mxdMessage(UINT id, UINT message, DWORD user, DWORD p1, DWORD p2)
{
    MIXHANDLE *h = (MIXHANDLE *)user;
    DWORD result;
    enumerate();
    if (message == WKMX_GETNUMDEVS) return policy.VolumeControl ? (DWORD)nOut : 0;
    if (!policy.VolumeControl) return MMSYSERR_NOTSUPPORTED;
    if (message == WKMX_GETDEVCAPS || message == WKMX_OPEN) {
        if ((int)id >= nOut) return MMSYSERR_BADDEVICEID;
        if (!p1) return MMSYSERR_INVALPARAM;
        if (message == WKMX_GETDEVCAPS) return mixerCaps(id, (void *)p1, p2);
        if (!user) return MMSYSERR_INVALPARAM;
        result = openMixer(id, &h, (const MIXERDESC *)p1, p2);
        if (result == MMSYSERR_NOERROR) *(DWORD *)user = (DWORD)h;
        return result;
    }
    if (message < WKMX_CLOSE || message > WKMX_SETCONTROLDETAILS) return MMSYSERR_NOTSUPPORTED;
    if (message == WKMX_CLOSE) return h ? closeMixer(h) : MMSYSERR_INVALHANDLE;
    return mixerRequest(h ? h->Device : id, message, (void *)p1, p2);
}

#endif
