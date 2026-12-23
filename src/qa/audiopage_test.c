/* Host test of Info's Audio page (gui/audiopage.c; design record 0170,
 * section 14). Exit 1 names the check that failed; qa/audiopage_alter.py
 * runs it over altered copies.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "audiopage.h"

static const char *name;
static int failed;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s (line %d)\n", name, __LINE__); failed = 1; } } while (0)

static WkAudioRead usual(void)
{
    static const WK_AUDIO_POLICY use = { WK_AUDIO_POLICY_VERSION, 1, 1, 0, 0, 1 };
    WkAudioRead r;
    memset(&r, 0, sizeof(r));
    r.installed = r.writable = r.runner = r.answered = 1;
    r.use = use;
    r.values[0] = r.values[1] = 1;
    return r;
}

static void values(void)
{
    WkAudioRead r = usual();
    WkAudioShown s;
    name = "values";
    WkAudioShow(&r, &s);
    CHECK(s.controls && s.best && s.apply && s.volume && s.mixer && s.quality == 0);
    CHECK(!s.use[0] && !s.use[1] && !s.use[2] && !*s.note && !*s.bestNote);
    CHECK(!strstr(s.mixerLabel, "every"));
    r.values[0] = 0; r.values[1] = 2; r.values[2] = 1;
    WkAudioShow(&r, &s);
    CHECK(!s.volume && s.mixer && s.quality == 1 && strstr(s.mixerLabel, "(every sound device)"));
    CHECK(s.use[0] && !strcmp(s.use[0], "On") && !strcmp(s.use[1], "On") && !strcmp(s.use[2], "Good"));
    r.use.VolumeControl = 0; r.use.SoftwareMixer = 2;
    r.values[0] = 1; r.values[1] = 0;
    WkAudioShow(&r, &s);
    CHECK(!s.mixer && !strcmp(s.use[0], "Off") && !strcmp(s.use[1], "On, every sound device"));
}

static void best(void)
{
    WkAudioRead r = usual();
    WkAudioShown s;
    name = "best";
    r.values[2] = 2;
    r.use.QualitySetting = 2; r.use.Quality = 1; r.use.BestAllowed = 0;
    WkAudioShow(&r, &s);
    CHECK(s.controls && s.best && s.quality == 2 && !*s.bestNote && s.use[2] && !strcmp(s.use[2], "Better"));
    r.answered = 0;
    WkAudioShow(&r, &s);
    CHECK(s.best && !*s.bestNote && !s.use[2] && strstr(s.note, "not running"));
}

static void refused(void)
{
    static const char *const notes[] = { "not installed", "Administrator rights", "HOSTCTL audio set", "" };
    unsigned i;
    name = "refused";
    for (i = 0; i < 4; ++i) {
        WkAudioRead r = usual();
        WkAudioShown s;
        *(i == 0 ? &r.installed : i == 1 ? &r.writable : i == 2 ? &r.runner : &r.running) = i == 3;
        WkAudioShow(&r, &s);
        CHECK(!s.controls && !s.best && !s.apply && strstr(s.note, notes[i]) && (i != 3 || !*s.note));
        CHECK(s.volume && s.mixer);
    }
}

static void command(void)
{
    WkAudioRead r = usual();
    unsigned long v[WK_AUDIO_SETTINGS];
    char out[96];
    static const char want[] = "\"C:\\WINNT\\WINWDM\\HOSTCTL.EXE\" audio set volumecontrol=1 softwaremixer=2 quality=2";
    name = "command";
    WkAudioWanted(&r, 1, 1, 2, v);
    CHECK(v[0] == 1 && v[1] == 1 && v[2] == 2);
    WkAudioWanted(&r, 0, 0, 1, v);
    CHECK(v[0] == 0 && v[1] == 0 && v[2] == 1);
    r.values[1] = 2;
    WkAudioWanted(&r, 1, 0, 0, v);
    CHECK(v[1] == 0);
    WkAudioWanted(&r, 1, 1, 2, v);
    memset(out, 'x', sizeof(out));
    CHECK(WkAudioCommand(out, sizeof(want), "C:\\WINNT\\WINWDM\\HOSTCTL.EXE", v) && !strcmp(out, want));
    CHECK(out[sizeof(want)] == 'x' && !WkAudioCommand(out, sizeof(want) - 1, "C:\\WINNT\\WINWDM\\HOSTCTL.EXE", v));
}

int main(void)
{
    values();
    best();
    refused();
    command();
    if (!failed) puts("Info's Audio page passed");
    return failed;
}
