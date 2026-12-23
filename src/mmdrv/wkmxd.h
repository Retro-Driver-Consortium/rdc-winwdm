/* The lines and controls of the hosted mixer driver (design record 0181,
 * section 7), one definition for WDMWAV16.DRV's and WDMWAVE.DLL's
 * mxdMessage: the structures as each system passes them, and the answers
 * to the line, control and value requests over a wave output's levels. The
 * caller stores a changed value and tells the open handles.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_MXD_H
#define WK_MXD_H

#include <string.h>

/* Layouts of the Windows 95 DDK's MMSYSTEM.H (its 16-bit branch: char
 * names, a 16-bit VERSION) and of the Win32 mmsystem.h's Unicode forms,
 * which NT's WinMM passes its drivers. WKMX_ANSI selects the first. */
#ifdef WKMX_ANSI
typedef char WKMX_CHAR;
typedef unsigned short WKMX_VERSION;
#else
typedef unsigned short WKMX_CHAR;
typedef unsigned long WKMX_VERSION;
#endif
#ifdef WK_MXD_HOST_TYPES               /* a host test whose long has 64 bits */
#include <stdint.h>
typedef uint32_t WKMX_U32;
#else
typedef unsigned long WKMX_U32;
#endif

#pragma pack(push, 1)
typedef struct {
    unsigned short wMid, wPid;
    WKMX_VERSION vDriverVersion;
    WKMX_CHAR szPname[32];
    WKMX_U32 fdwSupport, cDestinations;
} WKMX_CAPS;

typedef struct {
    WKMX_U32 cbStruct, dwDestination, dwSource, dwLineID, fdwLine, dwUser, dwComponentType;
    WKMX_U32 cChannels, cConnections, cControls;
    WKMX_CHAR szShortName[16], szName[64];
    struct {
        WKMX_U32 dwType, dwDeviceID;
        unsigned short wMid, wPid;
        WKMX_VERSION vDriverVersion;
        WKMX_CHAR szPname[32];
    } Target;
} WKMX_LINE;

typedef struct {
    WKMX_U32 cbStruct, dwControlID, dwControlType, fdwControl, cMultipleItems;
    WKMX_CHAR szShortName[16], szName[64];
    WKMX_U32 Bounds[6];                /* dwMinimum, dwMaximum */
    WKMX_U32 Metrics[6];               /* cSteps */
} WKMX_CONTROL;

typedef struct {
    WKMX_U32 cbStruct, dwLineID, dwControl; /* the control's ID or type */
    WKMX_U32 cControls, cbmxctrl;
    WKMX_CONTROL *pamxctrl;
} WKMX_LINECONTROLS;

typedef struct {
    WKMX_U32 cbStruct, dwControlID, cChannels, cMultipleItems, cbDetails;
    void *paDetails;
} WKMX_DETAILS;
#pragma pack(pop)

/* Results: MMSYSERR_* and MIXERR_* (mmsystem.h). */
#define WKMX_OK 0
#define WKMX_NOTSUPPORTED 8
#define WKMX_INVALPARAM 11
#define WKMX_INVALLINE 1024
#define WKMX_INVALCONTROL 1025
#define WKMX_INVALVALUE 1026

/* Messages and callbacks. */
#define WKMX_GETNUMDEVS 1
#define WKMX_GETDEVCAPS 2
#define WKMX_OPEN 3
#define WKMX_CLOSE 4
#define WKMX_GETLINEINFO 5
#define WKMX_GETLINECONTROLS 6
#define WKMX_GETCONTROLDETAILS 7
#define WKMX_SETCONTROLDETAILS 8
#define WKMX_LINE_CHANGE 0x3d0          /* MM_MIXM_LINE_CHANGE */
#define WKMX_CONTROL_CHANGE 0x3d1       /* MM_MIXM_CONTROL_CHANGE */

/* Line and control IDs, the same for every device and start. */
#define WKMX_DESTINATION 0x00000000UL
#define WKMX_SOURCE 0x00010000UL
#define WKMX_CONTROLS 4                 /* 1 and 2 the destination's volume and mute, 3 and 4 the wave line's */

#define WKMX_DST_SPEAKERS 4UL
#define WKMX_SRC_WAVEOUT 0x1008UL
#define WKMX_LINEF_ACTIVE 1UL
#define WKMX_LINEF_SOURCE 0x80000000UL
#define WKMX_TARGET_WAVEOUT 1UL
#define WKMX_TYPE_VOLUME 0x50030001UL
#define WKMX_TYPE_MUTE 0x20010002UL
#define WKMX_CONTROLF_UNIFORM 1UL
#define WKMX_STEPS 64

/* What a mixer device answers from: its wave output. */
typedef struct {
    WKMX_CHAR Name[32];                 /* the wave device's name, as its caps give it */
    unsigned short Mid, Pid, Version;   /* and its identity */
    WKMX_U32 Device;                    /* its index in the driver */
    unsigned short Channels;            /* 1 or 2 */
    unsigned short Active;              /* a stream of it is open */
    WKMX_U32 Master, Wave, Mute;        /* WODM_SETVOLUME's levels; mute bit 0 master, bit 1 wave */
} WKMX_DEVICE;

static WKMX_U32 WkMxLevel(const WKMX_DEVICE *d, WKMX_U32 control)
{
    return control > 2 ? d->Wave : d->Master;
}

static void WkMxText(WKMX_CHAR *out, const char *in)
{
    while ((*out++ = (WKMX_CHAR)*in++) != 0) ;
}

static void WkMxCaps(const WKMX_DEVICE *d, WKMX_CAPS *c)
{
    memset(c, 0, sizeof(*c));
    c->wMid = d->Mid;
    c->wPid = d->Pid;
    c->vDriverVersion = d->Version;
    memcpy(c->szPname, d->Name, sizeof(c->szPname));
    c->cDestinations = 1;
}

/* MIXER_GETLINEINFOF_*: the line asked for by destination, source, ID,
 * component type or target. A line's own target fields name its wave
 * device; the device ID of the caller's target is not compared (SDK,
 * MIXERLINE). */
static unsigned WkMxLineInfo(const WKMX_DEVICE *d, WKMX_LINE *line, WKMX_U32 flags)
{
    WKMX_LINE l;
    int source;
    if (!line || line->cbStruct < sizeof(*line)) return WKMX_INVALPARAM;
    switch (flags & 15) {
    case 0: if (line->dwDestination) return WKMX_INVALLINE; source = 0; break;
    case 1: if (line->dwDestination || line->dwSource) return WKMX_INVALLINE; source = 1; break;
    case 2:
        if (line->dwLineID != WKMX_DESTINATION && line->dwLineID != WKMX_SOURCE) return WKMX_INVALLINE;
        source = line->dwLineID == WKMX_SOURCE;
        break;
    case 3:
        if (line->dwComponentType != WKMX_DST_SPEAKERS && line->dwComponentType != WKMX_SRC_WAVEOUT)
            return WKMX_INVALLINE;
        source = line->dwComponentType == WKMX_SRC_WAVEOUT;
        break;
    case 4:
        if (line->Target.dwType != WKMX_TARGET_WAVEOUT || line->Target.wMid != d->Mid || line->Target.wPid != d->Pid ||
            line->Target.vDriverVersion != d->Version) return WKMX_INVALLINE;
        for (source = 0; source < 32 && line->Target.szPname[source] == d->Name[source] && d->Name[source]; ++source) ;
        if (source == 32 || line->Target.szPname[source] != d->Name[source]) return WKMX_INVALLINE;
        source = 1;
        break;
    default: return WKMX_NOTSUPPORTED;
    }
    memset(&l, 0, sizeof(l));
    l.cbStruct = sizeof(l);
    l.cChannels = d->Channels;
    l.cControls = 2;
    if (source) {
        l.dwLineID = WKMX_SOURCE;
        l.fdwLine = WKMX_LINEF_SOURCE | (d->Active ? WKMX_LINEF_ACTIVE : 0);
        l.dwComponentType = WKMX_SRC_WAVEOUT;
        WkMxText(l.szShortName, "Wave");
        WkMxText(l.szName, "Wave");
        l.Target.dwType = WKMX_TARGET_WAVEOUT;
        l.Target.dwDeviceID = d->Device;
        l.Target.wMid = d->Mid;
        l.Target.wPid = d->Pid;
        l.Target.vDriverVersion = d->Version;
        memcpy(l.Target.szPname, d->Name, sizeof(l.Target.szPname));
    } else {
        l.dwSource = 0xffffffffUL;      /* a destination, as the DDK's mixer answers */
        l.fdwLine = WKMX_LINEF_ACTIVE;
        l.dwComponentType = WKMX_DST_SPEAKERS;
        l.cConnections = 1;
        WkMxText(l.szShortName, "Volume");
        WkMxText(l.szName, "Volume Control");
    }
    memcpy(line, &l, sizeof(l));
    return WKMX_OK;
}

static void WkMxControl(WKMX_CONTROL *c, WKMX_U32 id)
{
    static const char *const names[] = { "Volume", "Mute", "Wave Volume", "Wave Mute" };
    memset(c, 0, sizeof(*c));
    c->cbStruct = sizeof(*c);
    c->dwControlID = id;
    WkMxText(c->szShortName, id & 1 ? "Volume" : "Mute");
    WkMxText(c->szName, names[id - 1]);
    if (id & 1) {
        c->dwControlType = WKMX_TYPE_VOLUME;
        c->Bounds[1] = 65535UL;
        c->Metrics[0] = WKMX_STEPS;
    } else {
        c->dwControlType = WKMX_TYPE_MUTE;
        c->fdwControl = WKMX_CONTROLF_UNIFORM;
        c->Bounds[1] = 1;
    }
}

/* MIXER_GETLINECONTROLSF_ALL, ONEBYID and ONEBYTYPE. A mono output's
 * volume is one value for the line, so its control is uniform too. */
static unsigned WkMxLineControls(const WKMX_DEVICE *d, WKMX_LINECONTROLS *q, WKMX_U32 flags)
{
    WKMX_CONTROL c;
    WKMX_U32 first, id;
    if (!q || q->cbStruct < sizeof(*q) || !q->pamxctrl || q->cbmxctrl < sizeof(c)) return WKMX_INVALPARAM;
    if ((flags & 15) == 1) {
        /* By the control's ID, whatever the line field holds. */
        if (!q->dwControl || q->dwControl > WKMX_CONTROLS) return WKMX_INVALCONTROL;
        first = id = q->dwControl;
        q->dwLineID = id > 2 ? WKMX_SOURCE : WKMX_DESTINATION;
    } else {
        if (q->dwLineID != WKMX_DESTINATION && q->dwLineID != WKMX_SOURCE) return WKMX_INVALLINE;
        first = q->dwLineID == WKMX_SOURCE ? 3 : 1;
        if ((flags & 15) == 0) {
            if (q->cControls < 2) return WKMX_INVALPARAM;
            id = first + 1;
        } else if ((flags & 15) == 2) {
            if (q->dwControl == WKMX_TYPE_MUTE) ++first;
            else if (q->dwControl != WKMX_TYPE_VOLUME) return WKMX_INVALCONTROL;
            id = first;
        } else return WKMX_NOTSUPPORTED;
    }
    q->cControls = id - first + 1;
    for (; first <= id; ++first) {
        WkMxControl(&c, first);
        if (d->Channels == 1) c.fdwControl |= WKMX_CONTROLF_UNIFORM;
        memcpy((char *)q->pamxctrl + (unsigned)(q->cControls - 1 - (id - first)) * (unsigned)q->cbmxctrl, &c, sizeof(c));
    }
    return WKMX_OK;
}

static unsigned WkMxDetailsValid(const WKMX_DEVICE *d, const WKMX_DETAILS *q, WKMX_U32 flags)
{
    if (!q || q->cbStruct < sizeof(*q)) return WKMX_INVALPARAM;
    if (flags & 15) return WKMX_NOTSUPPORTED;    /* list texts, custom controls */
    if (!q->dwControlID || q->dwControlID > WKMX_CONTROLS) return WKMX_INVALCONTROL;
    if (!q->paDetails || q->cMultipleItems || q->cbDetails < sizeof(WKMX_U32) || !q->cChannels ||
        q->cChannels > (q->dwControlID & 1 ? d->Channels : 1U)) return WKMX_INVALPARAM;
    return WKMX_OK;
}

static WKMX_U32 *WkMxDetail(const WKMX_DETAILS *q, unsigned channel)
{
    return (WKMX_U32 *)((char *)q->paDetails + channel * (unsigned)q->cbDetails);
}

/* One value for both channels gives the larger; a mono output has the low
 * word alone. */
static unsigned WkMxGetDetails(const WKMX_DEVICE *d, const WKMX_DETAILS *q, WKMX_U32 flags)
{
    WKMX_U32 left, right;
    unsigned result = WkMxDetailsValid(d, q, flags);
    if (result != WKMX_OK) return result;
    if (!(q->dwControlID & 1)) {
        *WkMxDetail(q, 0) = (d->Mute >> (q->dwControlID > 2)) & 1;
        return WKMX_OK;
    }
    left = WkMxLevel(d, q->dwControlID) & 0xffffUL;
    right = WkMxLevel(d, q->dwControlID) >> 16;
    if (q->cChannels == 2) *WkMxDetail(q, 1) = right;
    else if (d->Channels == 2 && right > left) left = right;
    *WkMxDetail(q, 0) = left;
    return WKMX_OK;
}

/* What a request sets: one level or one mute bit, the other left alone. */
typedef struct {
    WKMX_U32 Line;                      /* 1 the master, 2 the wave line */
    WKMX_U32 Mask;                      /* bit 0 the volume, bit 1 the mute */
    WKMX_U32 Volume, Mute;
} WKMX_CHANGE;

static unsigned WkMxSetDetails(const WKMX_DEVICE *d, const WKMX_DETAILS *q, WKMX_U32 flags, WKMX_CHANGE *change)
{
    WKMX_U32 left, right;
    unsigned result = WkMxDetailsValid(d, q, flags);
    if (result != WKMX_OK) return result;
    memset(change, 0, sizeof(*change));
    change->Line = q->dwControlID > 2 ? 2 : 1;
    left = *WkMxDetail(q, 0);
    if (!(q->dwControlID & 1)) {
        change->Mask = 2;
        change->Mute = left != 0;
        return WKMX_OK;
    }
    right = q->cChannels == 2 ? *WkMxDetail(q, 1) : left;
    if (left > 65535UL || right > 65535UL) return WKMX_INVALVALUE;
    /* A mono output's high word is kept as it was set. */
    if (d->Channels == 1) right = WkMxLevel(d, q->dwControlID) >> 16;
    change->Mask = 1;
    change->Volume = left | (right << 16);
    return WKMX_OK;
}

#endif
