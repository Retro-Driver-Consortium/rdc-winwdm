/* Info's Audio page as a function of what was read (design record 0170,
 * section 14).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <string.h>
#include "audiopage.h"

static const char mixerText[] = "Software &mixer (several programs can play at once)";
static const char mixerEvery[] = "Software &mixer (several programs can play at once) (every sound device)";

void WkAudioShow(const WkAudioRead *read, WkAudioShown *shown)
{
    static const char *const switched[] = { "Off", "On", "On, every sound device" };
    static const char *const qualities[] = { "Good", "Better", "Best" };
    unsigned long use[WK_AUDIO_SETTINGS];
    unsigned s;
    memset(shown, 0, sizeof(*shown));
    shown->volume = read->values[WK_AUDIO_SETTING_VOLUME] != 0;
    shown->mixer = read->values[WK_AUDIO_SETTING_MIXER] != 0;
    shown->quality = (int)read->values[WK_AUDIO_SETTING_QUALITY];
    shown->mixerLabel = read->values[WK_AUDIO_SETTING_MIXER] == 2 ? mixerEvery : mixerText;
    shown->note = shown->bestNote = "";
    shown->controls = read->installed && read->writable && read->runner && !read->running;
    shown->apply = shown->controls;
    shown->best = shown->controls && WK_AUDIO_BEST_OFFERED;
    if (!read->installed) {
        shown->note = "WDM audio is not installed on this computer.";
        return;
    }
    if (!read->writable) shown->note = "Administrator rights are required to change the audio settings.";
    else if (!read->runner) shown->note = "Info cannot run HOSTCTL.EXE here. Use HOSTCTL audio set to change the settings.";
    else if (!read->answered) shown->note = "The audio driver is not running. The values in use are known after Windows restarts.";
    if (!read->answered) return;
    use[WK_AUDIO_SETTING_VOLUME] = read->use.VolumeControl;
    use[WK_AUDIO_SETTING_MIXER] = read->use.SoftwareMixer;
    use[WK_AUDIO_SETTING_QUALITY] = read->use.Quality;
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s)
        if (use[s] != read->values[s] && use[s] <= WkAudioSettingLast(s))
            shown->use[s] = s == WK_AUDIO_SETTING_QUALITY ? qualities[use[s]] : switched[use[s]];
}

void WkAudioWanted(const WkAudioRead *read, int volume, int mixer, int quality, unsigned long values[WK_AUDIO_SETTINGS])
{
    values[WK_AUDIO_SETTING_VOLUME] = volume != 0;
    values[WK_AUDIO_SETTING_MIXER] = !mixer ? 0 : read->values[WK_AUDIO_SETTING_MIXER] == 2 ? 2 : 1;
    values[WK_AUDIO_SETTING_QUALITY] = (unsigned long)quality;
}

int WkAudioCommand(char *out, unsigned capacity, const char *hostctl, const unsigned long values[WK_AUDIO_SETTINGS])
{
    static const char *const words[WK_AUDIO_SETTINGS] = { " volumecontrol=", " softwaremixer=", " quality=" };
    size_t length = strlen(hostctl);
    unsigned s;
    if (length + sizeof("\"\" audio set volumecontrol=0 softwaremixer=0 quality=0") > capacity) return 0;
    out[0] = '"';
    strcpy(out + 1, hostctl);
    strcat(out, "\" audio set");
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s) {
        strcat(out, words[s]);
        length = strlen(out);
        out[length] = (char)('0' + values[s]);
        out[length + 1] = 0;
    }
    return 1;
}
