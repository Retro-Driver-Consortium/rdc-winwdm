/* The audio requests of WDMHOST.SYS's control device (design record 0181,
 * section 6.4): the levels of the hosted wave outputs, which every process
 * shares, and the settings in force. Shared by the host, WDMWAVE.DLL,
 * HOSTCTL, Info and the host tests; the caller has CTL_CODE defined.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_MIXIO_H
#define WK_MIXIO_H

#include "wkaudpol.h"

#define WH_IOCTL_MIXER_GET CTL_CODE(0x22, 0x912, 0, 0)
#define WH_IOCTL_MIXER_SET CTL_CODE(0x22, 0x913, 0, 0)
#define WH_IOCTL_MIXER_WAIT CTL_CODE(0x22, 0x914, 0, 0)
#define WH_IOCTL_AUDIO_POLICY CTL_CODE(0x22, 0x915, 0, 0)

/* An output: the number of its key under Interfaces, and its pin. */
typedef struct {
    WK_POLICY_U32 Interface, Pin;
} WH_MIXER_ENDPOINT;

/* The answer of GET and SET. Generation is raised by every change to any
 * output; Changes by each first open and last close of this one's streams. */
typedef struct {
    WK_POLICY_U32 Version, Generation;
    WK_POLICY_U32 Master, Wave, Mute;  /* Mute: WH_MIXER_MUTE_* */
    WK_POLICY_U32 Active, Changes;
} WH_MIXER_STATE;

#define WH_MIXER_VERSION 1
#define WH_MIXER_MUTE_MASTER 1
#define WH_MIXER_MUTE_WAVE 2

/* Only the fields that Mask names change. A stream names its output with
 * WH_MIXER_LINE_STREAM on a handle of its own, and counts as open until that
 * handle is closed. */
typedef struct {
    WK_POLICY_U32 Interface, Pin, Line, Mask, Volume, Mute;
} WH_MIXER_SET;

#define WH_MIXER_LINE_MASTER 1
#define WH_MIXER_LINE_WAVE 2
#define WH_MIXER_LINE_STREAM 3
#define WH_MIXER_MASK_VOLUME 1
#define WH_MIXER_MASK_MUTE 2

/* WAIT: in, the generation the caller has; out, once it is another. */
typedef struct {
    WK_POLICY_U32 Generation;
} WH_MIXER_WAIT;

#endif
