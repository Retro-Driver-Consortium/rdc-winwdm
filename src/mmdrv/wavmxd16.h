/* The mixer driver of WDMWAV16.DRV and the wave volume messages (design
 * record 0181, sections 4.3, 5.4 and 7), included by wdmwav16.c. Mixer
 * device N of a devnode is its wave output N, whose levels it sets. The
 * callbacks to open mixer handles are made by the pump's task, so never
 * inside the program that set a control.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WAVMXD16_H
#define WK_WAVMXD16_H

#define MIXER_HANDLES 16

typedef struct {
    DWORD Id;                          /* 0: free, or Opening */
    BOOL Opening;                      /* taken by an open that has yet to succeed */
    OWNER *Owner;
    BOOL FromPump;                     /* as a stream's */
    DIRECTION *Presentation;
    DWORD Epoch;
    OUTPUTS *Outputs;
    UINT Device;
    HANDLE Handle;
    DWORD Callback, Instance;
    UINT Flags;
    UINT Controls;                     /* bits by control ID - 1: changed, not told yet */
    BOOL Line;                         /* the wave line's activity changed */
} MIXER_HANDLE;

static MIXER_HANDLE mixerHandles[MIXER_HANDLES];

static BOOL sameDevice(const MIXER_HANDLE *h, const OUTPUT *out)
{
    return h->Id && &h->Outputs->Out[h->Device] == out;
}

static void lineChanged(const OUTPUT *out)
{
    UINT i;
    for (i = 0; i < MIXER_HANDLES; ++i)
        if (sameDevice(&mixerHandles[i], out)) mixerHandles[i].Line = TRUE;
}

static BOOL handleStale(const MIXER_HANDLE *h)
{
    return !h->Presentation->Enabled || h->Epoch != h->Presentation->Epoch;
}

static UINT mixerClose16(MIXER_HANDLE *h);

/* The pump's task: closes what a program that has ended left open, which
 * WinMM does not (ownerLeft), and tells every open handle what changed since its last
 * pass, a stale one nothing. A callback may close the handle or change a
 * control. */
static void tellMixers(void)
{
    UINT i, control;
    for (i = 0; i < MIXER_HANDLES; ++i) {
        MIXER_HANDLE *h = &mixerHandles[i];
        DWORD id = h->Id;
        if (!id) continue;
        if (h->FromPump && hasLeft(h->Owner)) { mixerClose16(h); continue; }
        if (handleStale(h)) { h->Line = FALSE; h->Controls = 0; }
        if (h->Line) {
            h->Line = FALSE;
            callBack(h->Owner, h->Callback, h->Flags, h->Handle, WKMX_LINE_CHANGE, h->Instance, WKMX_SOURCE, 0);
        }
        for (control = 1; h->Id == id && control <= WKMX_CONTROLS; ++control) {
            UINT bit = 1 << (control - 1);
            if (!(h->Controls & bit)) continue;
            h->Controls &= ~bit;
            if (handleStale(h) || (h->FromPump && hasLeft(h->Owner))) continue;
            callBack(h->Owner, h->Callback, h->Flags, h->Handle, WKMX_CONTROL_CHANGE, h->Instance, control, 0);
        }
    }
}

/* Gives the VxD an output's levels, whose set the caller holds, one change at
 * a time. They come into force, for every set of the output, once the VxD
 * has them, which keeps them past this driver; after an answer that says it
 * has not, the earlier ones hold. Unsaved: it has them, and could not write
 * them. The key is the output's in every set. */
static UINT giveLevels(DWORD devnode, OUTPUT *out, const WK_AUDIO_LEVEL *level)
{
    struct { WK_AUDIO_REQUEST R; WK_AUDIO_LEVEL Level; } save;
    OUTPUTS *set;
    UINT answer, i;
    out->Saving = TRUE;
    request(&save.R, WK_AUDIO_WAVE_OUT, sizeof(save.Level));
    save.R.Devnode = devnode;
    save.R.Pin = out->Pin;
    save.Level = *level;
    answer = pm(WK_VXD_AUDIO_SAVE_LEVELS, &save.R);
    out->Saving = FALSE;
    if (answer != WK_AUDIO_OK && answer != WK_AUDIO_IO_ERROR) return answer;
    ++levelChanges;
    for (set = outputSets; set; set = set->Next)
        for (i = 0; i < set->Count; ++i)
            if (sameName(set->Out[i].Key, out->Key)) {
                set->Out[i].Level = save.Level;
                set->Out[i].Unsaved = answer != WK_AUDIO_OK;
            }
    return answer;
}

#define SAVE_RETRY_MS 5000

/* The pump's task: levels not written yet are tried again. */
static void retrySaves(void)
{
    static DWORD last;
    OUTPUTS *set, *next;
    UINT i;
    if (GetTickCount() - last < SAVE_RETRY_MS) return;
    last = GetTickCount();
    for (set = outputSets; set; set = next) {
        ++set->Refs;
        for (i = 0; i < set->Count; ++i)
            if (set->Out[i].Unsaved && !set->Out[i].Saving) {
                WK_AUDIO_LEVEL level = set->Out[i].Level;
                giveLevels(set->Devnode, &set->Out[i], &level);
            }
        next = set->Next;
        releaseOutputs(set);
    }
}

/* Changes a level or mute and tells the open handles. Audio not queued yet
 * takes it, also when it could only not be written, which the answer tells;
 * the same value set again is written then. */
static UINT changeLevel(DIRECTION *c, OUTPUTS *set, UINT device, const WKMX_CHANGE *change)
{
    OUTPUT *out = &set->Out[device];
    WK_AUDIO_LEVEL level;
    WK_AUDIO_U32 *volume = change->Line == 2 ? &level.Wave : &level.Master;
    WK_AUDIO_U32 mute = change->Line == 2 ? WK_AUDIO_MUTE_WAVE : WK_AUDIO_MUTE_MASTER;
    UINT controls = 0, first = change->Line == 2 ? 2 : 0, i, answer;
    DWORD start = GetTickCount();
    while (out->Saving)
        if (!waitTurn(start)) return MMSYSERR_ALLOCATED;
    level = out->Level;
    if ((change->Mask & 1) && *volume != (WK_AUDIO_U32)change->Volume) {
        *volume = (WK_AUDIO_U32)change->Volume;
        controls |= 1 << first;
    }
    if ((change->Mask & 2) && !(level.Mute & mute) == !!change->Mute) {
        level.Mute ^= mute;
        controls |= 2 << first;
    }
    if (!controls && !out->Unsaved) return MMSYSERR_NOERROR;
    answer = giveLevels(c->Devnode, out, &level);
    if (answer == WK_AUDIO_OK || answer == WK_AUDIO_IO_ERROR)
        for (i = 0; i < MIXER_HANDLES; ++i)
            if (sameDevice(&mixerHandles[i], out)) mixerHandles[i].Controls |= controls;
    return status(answer);
}

/* waveOutGetVolume and waveOutSetVolume by device ID, the wave line's level
 * for every program; by handle, that stream's own (section 4.3). */
static UINT deviceVolume(DIRECTION *c, UINT dev, BOOL set, DWORD param)
{
    OUTPUTS *outputs;
    WKMX_CHANGE change;
    UINT result;
    if (!freeze(c)) return MMSYSERR_NOTENABLED;
    if (!volumeControl) return MMSYSERR_NOTSUPPORTED;
    if (dev >= c->Count) return MMSYSERR_BADDEVICEID;
    if (!set) {
        if (!param) return MMSYSERR_INVALPARAM;
        *(WK_AUDIO_U32 FAR *)param = c->Outputs->Out[dev].Level.Wave;
        return MMSYSERR_NOERROR;
    }
    outputs = c->Outputs;
    ++outputs->Refs;
    memset(&change, 0, sizeof(change));
    change.Line = 2;
    change.Mask = 1;
    change.Volume = (WKMX_U32)param;
    result = changeLevel(c, outputs, dev, &change);
    releaseOutputs(outputs);
    return result;
}

static UINT streamVolume(STREAM *s, BOOL set, DWORD param)
{
    if (!volumeControl) return MMSYSERR_NOTSUPPORTED;
    if (set) s->Level = param;
    else if (!param) return MMSYSERR_INVALPARAM;
    else *(WK_AUDIO_U32 FAR *)param = (WK_AUDIO_U32)s->Level;
    return MMSYSERR_NOERROR;
}

static void describe(const OUTPUTS *set, UINT device, WKMX_DEVICE *d)
{
    const OUTPUT *out = &set->Out[device];
    memset(d, 0, sizeof(*d));
    memcpy(d->Name, out->Name, sizeof(d->Name));
    d->Mid = CAPS_MANUFACTURER;
    d->Pid = CAPS_PRODUCT;
    d->Version = 0x0100;
    d->Device = device;
    d->Channels = outputChannels(out);
    d->Active = out->Active != 0;
    d->Master = out->Level.Master;
    d->Wave = out->Level.Wave;
    d->Mute = out->Level.Mute;
}

static UINT mixerOpen16(DIRECTION *c, UINT dev, DWORD user, const WK_MIXER_OPEN16 FAR *o, DWORD options,
                         OWNER *owner)
{
    MIXER_HANDLE *h;
    OUTPUTS *set;
    DWORD epoch;
    UINT i, answer;
    BOOL ready;
    if (!user) return MMSYSERR_INVALPARAM;
    if (!freeze(c)) return MMSYSERR_NOTENABLED;
    if (!volumeControl || dev >= c->Count) return MMSYSERR_BADDEVICEID;
    for (i = 0; i < MIXER_HANDLES && (mixerHandles[i].Id || mixerHandles[i].Opening); ++i) ;
    if (i == MIXER_HANDLES) return MMSYSERR_ALLOCATED;
    h = &mixerHandles[i];
    /* The pump's start lets other programs run: the record is taken before
     * it, and told of changes only once the open has succeeded. */
    memset(h, 0, sizeof(*h));
    h->Opening = TRUE;
    epoch = c->Epoch;
    set = c->Outputs;
    ++set->Refs;
    ++handles;
    ++c->Handles;
    ++opening;
    ready = startPump();
    --opening;
    answer = MMSYSERR_NOMEM;
    if (!c->Enabled || epoch != c->Epoch) {         /* Disabled while it waited. */
        ready = FALSE;
        answer = MMSYSERR_NOTENABLED;
    }
    h->Opening = FALSE;
    if (!ready) {
        --handles;
        --c->Handles;
        releaseOutputs(set);
        endPump();
        return answer;
    }
    ++owner->Refs;
    h->Owner = owner;
    h->FromPump = onPump();
    h->Presentation = c;
    h->Epoch = epoch;
    h->Outputs = set;
    h->Device = dev;
    h->Handle = o->Handle;
    h->Callback = o->Callback;
    h->Instance = o->Instance;
    h->Flags = HIWORD(options);
    if (++nextSerial == 0x01000000UL) nextSerial = 1;
    h->Id = (nextSerial << 8) | i;
    *(DWORD FAR *)user = h->Id;
    return MMSYSERR_NOERROR;
}

static UINT mixerClose16(MIXER_HANDLE *h)
{
    DIRECTION *c = h->Presentation;
    OUTPUTS *set = h->Outputs;
    disown(h->Owner);
    memset(h, 0, sizeof(*h));
    --handles;
    endPump();
    --c->Handles;
    releaseOutputs(set);
    releaseDirection(c);
    return MMSYSERR_NOERROR;
}

static DWORD mixerMessage16(UINT dev, UINT message, DWORD user, DWORD p1, DWORD p2)
{
    DIRECTION *c;
    MIXER_HANDLE *h;
    WKMX_DEVICE d;
    WKMX_CHANGE change;
    UINT i, result;
    if (freeing) return message == WKMX_GETNUMDEVS ? 0 : MMSYSERR_NOTENABLED;
    if (message >= DRVM_INIT && message <= DRVM_ENABLE) return lifecycle(WK_AUDIO_MIXER_CLASS, message, p2);
    if (message == WKMX_GETNUMDEVS || message == WKMX_GETDEVCAPS || message == WKMX_OPEN) {
        DWORD devnode = message == WKMX_GETNUMDEVS ? p1 : p2, answer;
        if (message == WKMX_OPEN) {
            if (!p1) return MMSYSERR_INVALPARAM;
            devnode = ((const WK_MIXER_OPEN16 FAR *)p1)->Devnode;
        }
        c = direction(WK_AUDIO_MIXER_CLASS, devnode);
        if (!c) return message == WKMX_GETNUMDEVS ? 0 : MMSYSERR_NOTENABLED;
        ++c->Readers;
        if (message == WKMX_OPEN) {
            OWNER *owner = own();
            answer = owner ? mixerOpen16(c, dev, user, (const WK_MIXER_OPEN16 FAR *)p1, p2, owner) : MMSYSERR_NOMEM;
            disown(owner);
        }
        else if (!freeze(c)) answer = message == WKMX_GETNUMDEVS ? 0 : MMSYSERR_NOTENABLED;
        else if (message == WKMX_GETNUMDEVS) answer = volumeControl ? c->Count : 0;
        else if (!volumeControl || dev >= c->Count) answer = MMSYSERR_BADDEVICEID;
        else {
            const WK_CAPS16 FAR *ex = (const WK_CAPS16 FAR *)p1;
            answer = MMSYSERR_INVALPARAM;
            if (ex && ex->Caps) {
                WKMX_CAPS caps;
                describe(c->Outputs, dev, &d);
                WkMxCaps(&d, &caps);
                memcpy(ex->Caps, &caps, ex->Size < sizeof(caps) ? (UINT)ex->Size : sizeof(caps));
                answer = MMSYSERR_NOERROR;
            }
        }
        --c->Readers;
        releaseDirection(c);
        return answer;
    }
    if (message < WKMX_CLOSE || message > WKMX_SETCONTROLDETAILS) return MMSYSERR_NOTSUPPORTED;
    i = (UINT)user & 0xff;
    if (i >= MIXER_HANDLES || !user || mixerHandles[i].Id != user) return MMSYSERR_INVALHANDLE;
    h = &mixerHandles[i];
    if (message == WKMX_CLOSE) return mixerClose16(h);
    c = h->Presentation;
    if (handleStale(h)) return MMSYSERR_NOTENABLED;
    describe(h->Outputs, h->Device, &d);
    switch (message) {
    case WKMX_GETLINEINFO: return WkMxLineInfo(&d, (WKMX_LINE *)p1, (WKMX_U32)p2);
    case WKMX_GETLINECONTROLS: return WkMxLineControls(&d, (WKMX_LINECONTROLS *)p1, (WKMX_U32)p2);
    case WKMX_GETCONTROLDETAILS: return WkMxGetDetails(&d, (const WKMX_DETAILS *)p1, (WKMX_U32)p2);
    }
    result = WkMxSetDetails(&d, (const WKMX_DETAILS *)p1, (WKMX_U32)p2, &change);
    if (result == MMSYSERR_NOERROR) {
        OUTPUTS *set = h->Outputs;
        ++set->Refs;
        ++c->Readers;
        result = changeLevel(c, set, h->Device, &change);
        --c->Readers;
        releaseOutputs(set);
        releaseDirection(c);
    }
    return result;
}

#endif
