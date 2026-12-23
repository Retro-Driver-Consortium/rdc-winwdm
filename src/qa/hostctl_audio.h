/* The words of HOSTCTL audio set (design record 0181, section 10.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_AUDIO_H
#define HOSTCTL_AUDIO_H

#include "../include/wkaudreg.h"

static const char *const hcAudioWords[WK_AUDIO_SETTINGS] = { "volumecontrol", "softwaremixer", "quality" };

/* "name=N" with one digit, in range; each name at most once. */
static int HcAudioParse(int count, char **words, int asked[WK_AUDIO_SETTINGS], unsigned long values[WK_AUDIO_SETTINGS])
{
    int i, n;
    unsigned s;
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s) asked[s] = 0;
    if (count < 1) return HC_AUDIO_INVALID;
    for (i = 0; i < count; ++i) {
        const char *w = words[i];
        for (s = 0; s < WK_AUDIO_SETTINGS; ++s) {
            const char *name = hcAudioWords[s];
            for (n = 0; name[n] && (w[n] | 32) == name[n]; ++n) ;
            if (!name[n] && w[n] == '=') break;
        }
        if (s == WK_AUDIO_SETTINGS || asked[s] || w[n + 1] < '0' || w[n + 1] > '9' || w[n + 2] ||
            (unsigned long)(w[n + 1] - '0') > WkAudioSettingLast(s)) return HC_AUDIO_INVALID;
        asked[s] = 1;
        values[s] = (unsigned long)(w[n + 1] - '0');
    }
    return HC_AUDIO_OK;
}

#endif
