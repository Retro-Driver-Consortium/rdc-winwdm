/* What Info's Audio page shows and does, on Windows 95 and NT 3.1 to 4.0
 * (design record 0170, section 14): from what was read to the state of each
 * control and line. Pure, for the host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDIO_PAGE_H
#define WK_AUDIO_PAGE_H

#include "wkaudpol.h"

typedef struct {
    int installed;                      /* hosted audio is there */
    int writable;                       /* its key opens for writing */
    int runner;                         /* HOSTCTL.EXE can be run */
    int running;                        /* it is, for an Apply */
    int answered;                       /* the driver told the values in use */
    WK_AUDIO_POLICY use;
    unsigned long values[WK_AUDIO_SETTINGS];    /* in the registry, as the driver takes them */
} WkAudioRead;

typedef struct {
    int controls, best, apply;          /* enabled */
    int volume, mixer, quality;         /* the boxes' ticks and the choice */
    const char *mixerLabel;
    const char *use[WK_AUDIO_SETTINGS]; /* the value in use where it differs, or NULL */
    const char *note, *bestNote;        /* "" when there is nothing to say */
} WkAudioShown;

void WkAudioShow(const WkAudioRead *read, WkAudioShown *shown);
/* What Apply asks for: a ticked mixer box keeps a 2 that was read. */
void WkAudioWanted(const WkAudioRead *read, int volume, int mixer, int quality, unsigned long values[WK_AUDIO_SETTINGS]);
/* HOSTCTL's command line; 0 when it does not fit. */
int WkAudioCommand(char *out, unsigned capacity, const char *hostctl, const unsigned long values[WK_AUDIO_SETTINGS]);

#endif
