"""Run the rate converter's host tests against altered copies of the code they guard.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Each alteration undoes one rule of design record 0181, section 4.5 (phase
C1), and must fail the check that guards that rule:

- in mmdrv/wavepcm.c, qa/wavepcm_test.c, built as make check builds it
  (src/mk/gui.mk): with the host's own types, and with the Win16 build's
  types and a 16-bit int ("int16"). An alteration named for the int16
  build only must also pass the host build, so that it is the 16-bit
  build that catches it. A failed check prints "FAIL <check> (line N)".
- in mmdrv/wdmwav16.c, qa/winmm95_test.c with qa/winmm95_win16.c, whose
  checks are assertions: the check named is the function whose assertion
  fails.
- in the software mixer and mixer driver of WDMWAV16.DRV (wavmix16.h,
  wavmxd16.h, wkmxd.h; sections 5.2 to 5.4 and 7), the same test's
  qa/winmm95_mix.h, by the same names.
- in WINWDM.386's audio service (kernel/vxd_audio.c; sections 5.1 and
  5.2), qa/winmm95_ks_test.c, by the same names.
- in the settings both WINWDM.386 and WDMHOST.SYS apply
  (include/wkaudpol.h) and WINWDM.386's reading of them and its mixer
  class (kernel/vxd_pnp.c), the media test of qa/vmm_pnplife_test.c,
  whose failed check prints its own text.
- in mmdrv/wdmwave.c, qa/wavemidi_test.c's fillRender tests ("fill"),
  which build only for Win32: they run when WK_W32_CC names a Win32 C
  compiler (MinGW-w64's gcc), and are reported as not run otherwise.

The unaltered sources pass; an altered copy that does not compile fails
the suite. wavepcm.c is also held to types of spelled-out width, as
qa/wkmix_alter.py holds the mixer core, so that defining int as short
reaches every value it holds.

    python3 -I -B qa/wavepcm_alter.py selftest
"""

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
PCM = "mmdrv/wavepcm.c"
W16 = "mmdrv/wdmwav16.c"
W32 = "mmdrv/wdmwave.c"

# (label, check that must fail, build: "both" or "int16", old, new)
PCM_ALTERATIONS = (
    ("the phase not carried across calls", "split", "both",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n    if (r->Drain) {",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n    r->Phase &= 0xffff0000UL;\n    if (r->Drain) {"),
    ("a lone held frame dropped across calls", "split", "both",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n    if (r->Drain) {",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n    if (r->Have == 1) r->Have = 0;\n    if (r->Drain) {"),
    ("the step's remainder not carried", "drift", "both",
     "    r->Step = ratio(from, to, &r->Rem);", "    r->Step = ratio(from, to, &r->Rem);\n    r->Rem = 0;"),
    ("the carried remainder not added to the phase", "drift", "both",
     "        r->Acc -= r->To - r->Rem;\n        ++r->Phase;", "        r->Acc -= r->To - r->Rem;"),
    ("the interpolation not rounded", "reference", "both",
     "(WK_PCM_S32)(r->Phase >> 1) + 16384L;", "(WK_PCM_S32)(r->Phase >> 1);"),
    ("a filter's sum held in 31 bits", "magnitudes", "both",
     "        o[0] = saturate(quotient(left, sum));",
     "        o[0] = saturate(quotient((WK_PCM_S32)((WK_PCM_U32)left << 1) / 2, sum));"),
    ("the phase's low bit dropped", "reference", "both",
     "    if (r->Phase & 1) t += d >> 1;\n", ""),
    ("the remainder's half unit left out of the weight", "reference", "both",
     "    if (r->Acc >= r->To - r->Acc) t += d >> 2;\n", ""),
    ("the difference held in an int", "reference", "int16",
     "    WK_PCM_S32 d = b - a;\n    WK_PCM_S32 t = d * (WK_PCM_S32)(r->Phase >> 1) + 16384L;",
     "    int d = (int)(b - a);\n    WK_PCM_S32 t = d * (WK_PCM_S32)(r->Phase >> 1) + 16384L;"),
    ("an 8-bit sample widened off centre", "reference", "both",
     "        out[0] = ((WK_PCM_S32)p[0] - 128) * 256;", "        out[0] = ((WK_PCM_S32)p[0] - 127) * 256;"),
    ("mono written as the left sample", "formats", "both",
     "        else ((short *)p)[0] = (short)((in[0] + in[1]) / 2);", "        else ((short *)p)[0] = (short)in[0];"),
    ("a passthrough that interpolates", "passthrough", "both",
     "    r->Direct = from == to;", "    r->Direct = 0;"),
    ("a direct frame not counted", "output count", "both",
     "            used += readFrame(src + used, sf, f);\n            ++r->Read;\n            emit(",
     "            used += readFrame(src + used, sf, f);\n            emit("),
    ("the direct converter ignoring the volume", "volume", "both",
     "            emit(dst + made, df, f, volume);", "            emit(dst + made, df, f, 0xffffffffUL);"),
    ("the held frames credited as played", "held", "both",
     "    return r->Read - WkPcmHeld(r);", "    return r->Read;"),
    ("a held frame not counted", "held", "both",
     "    return (WK_PCM_U32)r->Have - whole;", "    return (WK_PCM_U32)r->Have - whole - 1;"),
    ("the drain one frame short", "final frame", "both",
     "    while (WkPcmHeld(r) && made + df->nBlockAlign <= dstBytes) {",
     "    while (WkPcmHeld(r) && (r->Have == 1 || r->Phase < 65536UL) && made + df->nBlockAlign <= dstBytes) {"),
    ("a drain that always writes a frame", "drain past input", "both",
     "    r->Drain = 1;\n",
     "    r->Drain = 1;\n    if (!WkPcmHeld(r) && dstBytes >= df->nBlockAlign) {\n"
     "        WK_PCM_S32 o[2];\n        o[0] = r->B[0];\n        o[1] = r->B[1];\n"
     "        emit(dst, df, o, volume);\n        made = df->nBlockAlign;\n    }\n"),
    ("a drain that resets when its packet is full", "drain split", "both",
     "        advance(r);\n    }\n    return made;\n}",
     "        advance(r);\n    }\n    if (WkPcmHeld(r)) r->Have = 0;\n    return made;\n}"),
    ("a draining converter that takes input", "draining", "both",
     "    if (r->Drain) {\n        *srcBytes = 0;\n        return 0;\n    }\n", ""),
    ("the held frames of a filter lost across calls", "split", "both",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n    if (r->Drain) {",
     "    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;\n"
     "    if (r->Quality != WK_PCM_GOOD) memset(r->Past, 0, sizeof(r->Past));\n    if (r->Drain) {"),
    ("the sum not normalised converting down", "unity", "both",
     "    if (sum == 16384) {", "    if (1) {"),
    ("an off-by-one phase row", "reference", "both",
     "    WK_PCM_U32 base = r->Read - r->Have, x = (r->Phase * r->Scale) >> 16, distance;",
     "    WK_PCM_U32 base = r->Read - r->Have, x = ((r->Phase * r->Scale) >> 16) + 512, distance;"),
    ("the two sides reading different rows", "reference", "both",
     "        x = (x + (1UL << (BETTER_SHIFT - 1))) & ~((1UL << BETTER_SHIFT) - 1);\n", "        x = x;\n"),
    ("the filter not stretched converting down", "alias", "both",
     "        if (r->Scale < 32768UL) r->Scale = 32768UL;", "        r->Scale = 65536UL;"),
    ("the coefficient not interpolated between rows", "reference", "both",
     "                c = (short)(best[at] + ((WkPcmProduct(step, (short)(distance & 255)) + 128) >> 8));",
     "                c = (short)(best[at] + 0 * step);"),
    ("no saturation", "reference", "both",
     "    if (v > 32767) return 32767;\n    if (v < -32768L) return -32768L;\n", ""),
    ("a product held in an int", "reference", "int16",
     "                left += WkPcmProduct(c, frame[0]);",
     "                int product = (int)WkPcmProduct(c, frame[0]);\n                left += product;"),
    ("a filter's frames not read yet taken as read", "reference", "both",
     "            if (!side || i < r->Have) {", "            if (1) {"),
    ("a drain that does not mark the converter", "draining", "both",
     "    r->Drain = 1;\n", ""),
)

# (label, function whose assertion must fail, old, new)
W16_ALTERATIONS = (
    ("a converted packet credited with the bytes it read", "waveConversion",
     "    f->Credit += (WkPcmDone(r) - done) * s->Client.nBlockAlign;\n    return made;",
     "    f->Credit += (r->Read - done) * s->Client.nBlockAlign;\n    return made;"),
    ("a converted buffer finished when it is consumed", "finalFrame",
     "           (WK_PCM_S32)(s->Retired - s->Head->End) >= 0)",
     "           (s->Direction == WK_AUDIO_WAVE_OUT || (WK_PCM_S32)(s->Retired - s->Head->End) >= 0))"),
    ("no drain at the last buffer", "waveConversion",
     "            if (!b->Next) made += (UINT)WkPcmDrain(", "            if (0) made += (UINT)WkPcmDrain("),
    ("the drain not resumed in the next packet", "waveConversion",
     "        if (!b && !s->Convert.Drain) break;", "        if (!b) break;"),
    ("the drained frames not credited", "finalFrame",
     "            f->Credit += (WkPcmDone(r) - done) * s->Client.nBlockAlign;\n            resetConverter(s);",
     "            resetConverter(s);"),
    ("the converter's history kept after its drain", "waveConversion",
     "            resetConverter(s);\n            done = 0;",
     "            r->Drain = 0;"),
    ("frames with no output counted before the audio in flight", "emptyPacket",
     "        } else if (s->Count) {", "        } else if (0) {"),
    ("the byte counts kept across a reset", "resetCounts",
     "    if (all) s->Added = s->Retired = 0;\n", "    if (all) s->Retired = 0;\n"),
)

MIX = "mmdrv/wavmix16.h"
MXD = "mmdrv/wavmxd16.h"
LINES = "mmdrv/wkmxd.h"
# (label, function of qa/winmm95_mix.h whose assertion must fail, file, old, new)
MIX_ALTERATIONS = (
    ("the volume applied twice", "combinations", W16,
     "            WkMixScale(io->Data, made, s->Pin.wBitsPerSample, s->Pin.nChannels, &gain);\n",
     "            WkMixScale(io->Data, made, s->Pin.wBitsPerSample, s->Pin.nChannels, &gain);\n" * 2),
    ("the volume applied with Volume Control off", "combinations", W16,
     "    if (volumeControl) WkMixGain(", "    if (1) WkMixGain("),
    ("a sum without the client's gain", "combinations", MIX,
     "        streamGain(s, &gain);\n", "        gain.Left = gain.Right = WK_MIX_UNITY;\n"),
    ("a mixed client's bytes counted when they are mixed", "summed", MIX,
     "                part->Bytes = m->Fills[i].Credit;",
     "                creditPlayed(&streams[i], m->Fills[i].Credit);\n                part->Bytes = 0;"),
    ("only one buffer of a client in a packet", "summed", MIX,
     "&m->Mix, f, TRUE)", "&m->Mix, f, FALSE)"),
    ("the position moving while paused", "paused", W16,
     "    if (s->Holding) { *at = s->Hold; return; }\n", ""),
    ("the tail counted twice after a pause", "paused", MIX,
     "        WkWaveSubtract(&s->Skipped, &s->Hold);", "        memset(&s->Skipped, 0, sizeof(s->Skipped));"),
    ("the transport not paused with its last client", "paused", MIX,
     "    if (attached < m->Clients) run = TRUE;", "    run = TRUE;"),
    ("a reset that cancels another client's audio", "resets", MIX,
     "    if (m->Count && !othersQueued(m, s)) {", "    if (m->Count || othersQueued(m, s)) {"),
    ("a reset that leaves its audio queued", "resets", MIX,
     "    if (m->Count && !othersQueued(m, s)) {", "    if (0 && !othersQueued(m, s)) {"),
    ("packets of before a reset still counted", "resets", MIX,
     "    ++s->Epoch;\n    s->Running = TRUE;", "    s->Running = TRUE;"),
    ("the transport not run again after a cancel", "resets", MIX,
     "        m->Running = FALSE;            /* a cancel stops the pin */\n", ""),
    ("the rate changed while audio is queued", "rateChange", MIX,
     "    UINT answer = m->Count ? WK_AUDIO_OK : changeRate(m);", "    UINT answer = changeRate(m);"),
    ("the rate changed under a client that holds audio", "rateChange", MIX,
     "        if (s->Convert.Drain || WkPcmHeld(&s->Convert)) return WK_AUDIO_OK;\n", ""),
    ("the clients' converters not reset at a new rate", "rateChange", MIX,
     "                streams[i].Pin = m->Mix;\n                resetConverter(&streams[i]);", "                ;"),
    ("a refusal that is not of the format withdrawing the offer", "refusals", MIX,
     "    if (answer == WK_AUDIO_BAD_FORMAT) out->Offered = FALSE;", "    out->Offered = FALSE;"),
    ("a refusal of every format not withdrawing the offer", "refusals", MIX,
     "    if (answer == WK_AUDIO_BAD_FORMAT) out->Offered = FALSE;\n", ""),
    ("a pin of several streams mixed under value 1", "refusals", W16,
     "(softwareMixer == 1 && io.Info.PossibleCount == 1)", "softwareMixer == 1"),
    ("a refused packet's converters not put back", "queueAnswers", MIX,
     "                if (m->Fills[i].Taken) streams[i].Convert = m->Fills[i].Before;", "                ;"),
    ("a transport whose close is BUSY dropped", "queueAnswers", MIX,
     "    if (m->Id && !gone(mixerControl(m, WK_VXD_AUDIO_CLOSE, 0))) {",
     "    if (m->Id && !gone(mixerControl(m, WK_VXD_AUDIO_CLOSE, 0)) && 0) {"),
    ("the quality setting not used", "queueAnswers", W16,
     "    s->Quality = quality;\n", "    s->Quality = 0;\n"),
    ("a message that does not wait for the transport's call", "contention", W16,
     "    result = settleClient(s, user);\n", "    result = s->Mixer && 0 ? settleClient(s, user) : MMSYSERR_NOERROR;\n"),
    ("a volume by handle that sets the device's", "combinations", MXD,
     "    if (set) s->Level = param;", "    if (set) s->Out->Level.Wave = (WK_AUDIO_U32)param;"),
    ("a changed level not saved", "mixerDriver", MXD,
     "    answer = pm(WK_VXD_AUDIO_SAVE_LEVELS, &save.R);", "    answer = WK_AUDIO_OK;"),
    ("a mute that sets the volume too", "mixerDriver", LINES,
     "        change->Mask = 2;", "        change->Mask = 3;"),
    ("the handles not told of a change", "mixerDriver", MXD,
     "        if (sameDevice(&mixerHandles[i], out)) mixerHandles[i].Controls |= controls;", "        ;"),
    ("a target matched by its device ID", "mixerDriver", LINES,
     "    case 4:\n        if (", "    case 4:\n        if (line->Target.dwDeviceID != d->Device || "),
    ("a mixer handle used after its class is disabled", "mixerDriver", MXD,
     "    if (handleStale(h)) return MMSYSERR_NOTENABLED;\n", ""),
    ("two outputs of one name", "mixerDriver", W16,
     "    for (number = 2; nameTaken(set, index, name); ++number) {", "    for (number = 2; 0 && nameTaken(set, index, name); ++number) {"),
    ("a long name not cut for its number", "names", W16,
     "        if (at + count + 1 > MAXPNAMELEN - 1) at = MAXPNAMELEN - 2 - count;\n",
     "        if (at + count + 1 > MAXPNAMELEN - 1) at = MAXPNAMELEN - 4 - count;\n"),
    ("a disable that leaves the transport to nobody", "removal", MIX,
     "    if (m->State == MIXER_OPEN && m->Clients && m->Presentation->Enabled && m->Shown == m->Presentation->Epoch) {",
     "    if (m->State == MIXER_OPEN && m->Clients) {"),
    ("a transport kept through a disable and an enable", "pumpOnce", MIX,
     " && m->Presentation->Enabled && m->Shown == m->Presentation->Epoch) {", " && m->Presentation->Enabled) {"),
    ("a direct stream kept through a disable and an enable", "removal", W16,
     "    if (s->Presentation->Enabled && s->Shown != s->Presentation->Epoch) s->Failed = TRUE;\n", ""),
    ("a write taken by a stream of before a disable", "removal", W16,
     "s->Failed || s->Shown != s->Presentation->Epoch) return", "s->Failed) return"),
    ("a transport that goes with the program that opened it", "play", W16, "GMEM_FIXED | GMEM_SHARE | ", "GMEM_FIXED | "),
    ("a transport left to no pump", "openAt", MIX, "            dropMixer(m);\n            if (mixerOf(out)) return", "            m->Busy = FALSE;\n            if (mixerOf(out)) return"),
    ("two saves at once", "saveOrder", MXD,
     "    while (out->Saving)\n        if (!waitTurn(start)) return MMSYSERR_ALLOCATED;\n", "    (void)start;\n"),
    ("an open that joins a transport of before a disable", "removal", MIX,
     " && m->State == MIXER_OPEN && m->Shown == epoch) {", " && m->State == MIXER_OPEN) {"),
    ("a reset's buffers given again", "resetYields", MIX, " && !s->Draining && ", " && "),
    ("an open that takes a pump that ends", "pumpEnding", W16,
     "        if (task && taskStarted && !ending) {", "        if (task && taskStarted) {"),
    ("a failed save told as done", "saveFails", MXD, "    return status(answer);\n}\n\n/* waveOutGetVolume",
     "    return MMSYSERR_NOERROR;\n}\n\n/* waveOutGetVolume"),
    ("a level the VxD has not got in force", "saveFails", MXD,
     "    if (answer != WK_AUDIO_OK && answer != WK_AUDIO_IO_ERROR) return answer;\n", ""),
    ("the same value set again not saved", "saveFails", MXD, "    if (!controls && !out->Unsaved) return", "    if (!controls) return"),
    ("no other try to save", "saveFails", MXD, "            if (set->Out[i].Unsaved && !set->Out[i].Saving) {", "            if (0) {"),
    ("a level kept from the output's other set", "saveFails", MXD, "            if (sameName(set->Out[i].Key, out->Key)) {",
     "            if (&set->Out[i] == out) {"),
    ("one output's level given to another", "mixerDriver", MXD, "            if (sameName(set->Out[i].Key, out->Key)) {", "            if (1) {"),
    ("a level set while a set is loaded lost", "saveFails", W16, "    if (changes != levelChanges) goto again;\n",
     "    if (0 && changes != levelChanges) goto again;\n"),
    ("a stream opened from a callback without its program", "ownerCalls", W16, "    if (pump) calledBack = o;\n", ""),
    ("a program's token gone with its first handle", "ownerCalls", W16, "        ++calledBack->Refs;\n", ""),
    ("the driver ended with a close owed", "freeOwed", W16, "            if (closesOwed()) {\n                runPump();\n                return 0;\n            }\n", ""),
    ("a program that has ended served on", "ownerEnds", W16, "    return (s->Refused || s->FromPump) && hasLeft(s->Owner);", "    return s->FromPump && hasLeft(s->Owner);"),
    ("a callback's stream left open by WinMM served on", "ownerUncalled", W16,
     "    return (s->Refused || s->FromPump) && hasLeft(s->Owner);", "    return s->Refused && hasLeft(s->Owner);"),
    ("a callback's mixer handle left open by WinMM told on", "ownerUncalled", MXD,
     "        if (h->FromPump && hasLeft(h->Owner)) { mixerClose16(h); continue; }\n", ""),
    ("a level not written taken for a saved one", "saveFails", W16,
     "        out->Unsaved = io.Info.LevelsValid == WK_AUDIO_LEVELS_UNWRITTEN;\n", ""),
    ("a reset's refusal forgotten", "ownerEnds", W16, "    if (action == MSG_RESET || action == MSG_CLOSE) s->Refused = TRUE;\n", ""),
    ("the stream of a program that has ended left open", "ownerEnds", W16,
     "        if (closeStream(s) != MMSYSERR_NOERROR) s->Busy = FALSE;", "        s->Busy = FALSE;"),
    ("a close of such a stream not tried again", "ownerEnds", W16,
     "        if (closeStream(s) != MMSYSERR_NOERROR) s->Busy = FALSE;", "        closeStream(s);"),
    ("a buffer written meanwhile taken with the packet", "lateWrite", W16,
     "    if (f->Last) {\n        for (b = s->Head; b != f->Last; b = b->Next) b->Used = b->Length;\n        b->Used = b->Length;\n    }\n",
     "    for (b = s->Head; b && b != f->Cursor; b = b->Next) b->Used = b->Length;\n"),
    ("a pin whose close failed forgotten", "owedClose", MIX,
     "        dropMixer(m);\n        return MMSYSERR_NOTENABLED;", "        mixerControl(m, WK_VXD_AUDIO_CLOSE, 0);\n        freeMixer(m);\n        return MMSYSERR_NOTENABLED;"),
    ("a refused format's pin forgotten", "owedClose", MIX,
     "        if (gone(mixerControl(m, WK_VXD_AUDIO_CLOSE, 0))) m->Id = 0;", "        mixerControl(m, WK_VXD_AUDIO_CLOSE, 0);\n        m->Id = 0;"),
    ("a pump that ends with a close owed", "owedClose", W16, "    if (!handles && !opening && !closesOwed()) stopPump();",
     "    if (!handles && !opening) stopPump();"),
    ("no pump for a close owed", "owedClose", W16, "                if (closesOwed()) runPump();\n", ""),
    ("a mixer handle told before its open has succeeded", "mixerOpening", MXD, "    h->Opening = TRUE;\n",
     "    h->Opening = TRUE;\n    h->Owner = owner;\n    h->Presentation = c;\n    h->Epoch = c->Epoch;\n    h->Outputs = c->Outputs;\n    h->Device = dev;\n    h->Id = 1;\n"),
    ("a stale mixer handle told of a change", "mixerOpening", MXD,
     "        if (handleStale(h)) { h->Line = FALSE; h->Controls = 0; }\n", ""),
    ("a mono output's levels shown as stereo", "mixerDriver", W16, "if (!set || !probeOutputs(c, set)) {",
     "if (!set || (c->Number == WK_AUDIO_WAVE_OUT && !probeOutputs(c, set))) {"),
    ("the size asked given back as the size written", "mixerDriver", LINES,
     "    l.cbStruct = sizeof(l);", "    l.cbStruct = line->cbStruct;"),
)

AUDIO = "kernel/vxd_audio.c"
KS_ALTERATIONS = (
    ("a transport above 48,000 Hz", "transport", "    return !a->Transport || f->Rate <= WK_AUDIO_TRANSPORT_RATE;",
     "    return !!a || !!f;"),
    ("a refusal of the format told for a pin in use", "transport",
     "    if (possible != WK_AUDIO_COUNT_UNKNOWN && current >= possible) return WK_AUDIO_BUSY;\n", ""),
    ("another failure told as the format's", "transport",
     "    return a->Other || possible == WK_AUDIO_COUNT_UNKNOWN ?", "    return !a || possible == WK_AUDIO_COUNT_UNKNOWN ?"),
    ("a format's refusal told without the pin's counts", "transport",
     "    return a->Other || possible == WK_AUDIO_COUNT_UNKNOWN ?", "    return a->Other ?"),
    ("an unknown stream kind accepted", "transport",
     "    if (r->State > WK_AUDIO_TRANSPORT || (r->State && r->Direction != WK_AUDIO_WAVE_OUT)) return WK_AUDIO_INVALID;\n", ""),
    ("another output's levels taken", "pinInformation", "    if (error == WK_ERROR_SUCCESS && i == bytes) {", "    if (error == WK_ERROR_SUCCESS) {"),
    ("levels of another type taken", "pinInformation", "type == WK_REG_BINARY && ", ""),
    ("a damaged record taken for none", "pinInformation", "    if (damaged) {", "    if (0) {"),
    ("a record without its Id taken for none", "pinInformation",
     "    } else damaged = error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_MORE_DATA ||", "    } else damaged = error == WK_ERROR_MORE_DATA ||"),
    ("a changed Id taken for another output's", "pinInformation", "    return i == 8;\n", "    return i <= 8;\n"),
    ("an Id that does not end taken for another output's", "pinInformation", "    if (i + 1 != bytes) return FALSE;\n",
     "    if (i + 1 != bytes) return TRUE;\n"),
    ("levels in force lost with the driver", "pinInformation", "            if (!entry->Known) {", "            if (1) {"),
    ("a save told to have failed that was not taken", "pinInformation",
     "        if (!entry) result = WK_AUDIO_NO_MEMORY;", "        if (!entry) result = WK_AUDIO_IO_ERROR;"),
    ("levels whose save failed not saved later", "pinInformation",
     "                if (entry->Dirty) entry->Dirty = !saveLevels(key, text, bytes, &entry->Level);\n", ""),
    ("levels not written told as saved", "pinInformation",
     "entry->Dirty ? WK_AUDIO_LEVELS_UNWRITTEN : TRUE;", "TRUE;"),
    ("a device without an ID at full level", "pinInformation",
     "    } else if (result == WK_AUDIO_OK) result = WK_AUDIO_STALE;", "    } else result = WK_AUDIO_BAD_FORMAT;"),
    ("a dropped pin asked for its counts", "pinInformation", "    if (dropped(a)) return FALSE;\n    if (!NT_SUCCESS(getPin(",
     "    if (0 && dropped(a)) return FALSE;\n    if (!NT_SUCCESS(getPin("),
    ("a pin dropped at its refusal told as another failure", "transport",
     "    if (!instances(a, filter, pin, &possible, &current)) return WK_AUDIO_STALE;", "    instances(a, filter, pin, &possible, &current);"),
    ("an unknown mute bit taken", "pinInformation",
     "    return !(level->Mute & ~(WK_AUDIO_MUTE_MASTER | WK_AUDIO_MUTE_WAVE));", "    return level->Mute != 1000;"),
    ("a level of an unknown mute bit saved", "pinInformation",
     "    if (operation == WK_VXD_AUDIO_SAVE_LEVELS && !levelsValid(data)) return WK_AUDIO_INVALID;\n", ""),
    ("the mixer class refused a format", "transport",
     "operation == WK_VXD_AUDIO_FORMAT && r->Direction == WK_AUDIO_WAVE_OUT ? WkPnpMediaLevelPin(r) : WkPnpMediaPin(r);",
     "WkPnpMediaPin(r);"),
    ("the pin number left out of the key's text", "pinInformation",
     "    for (; divisor; divisor /= 10) text[n++]", "    for (; divisor > 1; divisor /= 10) text[n++]"),
    ("a key not inverted at the end", "pinInformation", "    crc = ~crc;\n", ""),
    ("the levels refused to the mixer class alone", "pinInformation",
     "requestFilter(WkPnpMediaLevelPin(r), r,", "requestFilter(WkPnpMediaPin(r), r,"),
)

POLICY = "include/wkaudpol.h"
PNP = "kernel/vxd_pnp.c"
# (label, text of the check that must fail, path, old, new)
PNP_ALTERATIONS = (
    ("a setting out of range used", "policy->VolumeControl == 1", POLICY, " && value <= WkAudioSettingLast(setting);", ";"),
    ("Best refused to a 486", "policy->Quality == 2", POLICY, "return WK_AUDIO_BEST_OFFERED;", "return WK_AUDIO_BEST_OFFERED && signature >= 0x500;"),
    ("the settings read again at each look", "WkPnpAudioPolicy()->SoftwareMixer == 2", PNP,
     "    if (!audioPolicyRead) readAudioPolicy();", "    readAudioPolicy();"),
    ("a reply buffer too small written", "!WkAudioPolicyControl(&control)", PNP, "p->OutBytes < bytes || ", ""),
    ("the mixer class refused", "WkPnpMediaCall(WK_VXD_AUDIO_CAPS, &io.R) == WK_AUDIO_STALE", PNP,
     "    if (d > WK_AUDIO_MIXER_CLASS) return WK_AUDIO_INVALID;", "    if (d >= WK_AUDIO_DIRECTIONS) return WK_AUDIO_INVALID;"),
    ("the wave class admitted by the mixer class", "!WkPnpMediaPin(&io.R)", PNP,
     "mediaPin(r, 1UL << r->Direction) : NULL;", "mediaPin(r, (1UL << r->Direction) | (1UL << WK_AUDIO_MIXER_CLASS)) : NULL;"),
    ("no mixer driver registered", "mediaRegQuery(key, name", PNP, '"SubClasses", "wave,midi,mixer") &&', '"SubClasses", "wave,midi") &&'),
)

# (label, check that must fail, old, new)
W32_ALTERATIONS = (
    ("no same-format copy", "copy",
     "    BOOL copy = s->Volume == 0xffffffffUL && ", "    BOOL copy = FALSE && "),
    ("a copy at any volume", "copy",
     "    BOOL copy = s->Volume == 0xffffffffUL && ", "    BOOL copy = "),
    ("no drain at the last header", "held",
     "            if (!s->Fill)\n                made += WkPcmDrain(", "            if (0)\n                made += WkPcmDrain("),
    ("the drain not resumed in the next packet", "drain",
     "    if (s->Rs.Drain) made = WkPcmDrain(", "    if (0) made = WkPcmDrain("),
    ("the worker not filling a pending drain", "drain",
     "    return s->Fill || s->Rs.Drain;", "    return s->Fill != NULL;"),
    ("a converted packet credited with the frames it read", "held",
     "    k->ClientBytes = credit + (WkPcmDone(&s->Rs) - done) * s->Client.nBlockAlign;",
     "    k->ClientBytes = credit + (s->Rs.Read - done) * s->Client.nBlockAlign;"),
    ("the drained frames not credited", "drain",
     "            credit += (WkPcmDone(&s->Rs) - done) * s->Client.nBlockAlign;\n            resetRender(s);",
     "            resetRender(s);"),
    ("a drain that ends in another quality", "short",
     "s->Device.nSamplesPerSec, s->Quality);", "s->Device.nSamplesPerSec, s->Rs.Read ? 0 : s->Quality);"),
    ("the converter not reset after the drain", "drain",
     "            resetRender(s);\n            done = 0;",
     "            s->Rs.Drain = 0;"),
    ("a loop's header returned before its last pass", "loop",
     "h == s->Fill || h == s->LoopStart || ", "h == s->Fill || "),
    ("a header returned when it is consumed", "loop",
     "h == s->LoopStart || (LONG)((DWORD)s->ClientDone - (DWORD)h->reserved) < 0))", "h == s->LoopStart))"),
    ("an empty packet's bytes done before the audio in flight", "empty",
     "    if (s->Count) s->Packet[(s->First + s->Count - 1) % PACKETS].ClientBytes += k->ClientBytes;\n    else ", "    "),
    ("a request retired before an older one", "order",
     "            PACKET *k = &s->Packet[s->First];\n            DWORD n;\n            if (WaitForSingleObject(k->Ov.hEvent, 0)",
     "            PACKET *k = &s->Packet[(s->First + s->Count - 1) % PACKETS];\n            DWORD n;\n"
     "            if (WaitForSingleObject(k->Ov.hEvent, 0)"),
    ("the padding counted as client audio", "position",
     "            return bytes + (share < k->ClientBytes ? share : k->ClientBytes);",
     "            return bytes + share;"),
    ("a retired request's padding not counted as played", "position",
     "                if (!k->Failed) s->DeviceDone += k->Bytes;", "                if (0) s->DeviceDone += k->Bytes;"),
    ("a packet the driver still owns used again", "stuck",
     "            s->Stuck = TRUE;\n", "            if (1) continue;\n"),
    ("a refused request given time in the position", "refused",
     "        if (k->Failed) { bytes += k->ClientBytes; continue; }\n", ""),
    ("the pin run at a restart with nothing accepted", "restart",
     "            case CMD_RESTART:                              /* below, once a request is queued */\n",
     "            case CMD_RESTART:\n                setState(s->Pin, KSSTATE_RUN); state = KSSTATE_RUN;\n"),
    ("the pin run on refused requests alone", "refused",
     "            for (i = 0; i < s->Count && s->Packet[(s->First + i) % PACKETS].Failed; ++i) ;", "            i = 0;"),
)

# (label, old, new) in mmdrv/wavepcmt.h, which qa/wavepcm_tables.py must reject.
TABLES = ("a table entry changed", "    14330, 14366,", "    14330, 14367,")

# (label, old, new): an alteration the width rule must reject.
WIDTHS = (
    ("a bare unsigned counter", "    unsigned short bit;\n", "    unsigned bit;\n"),
    ("an int result", "static unsigned short readFrame(", "static int readFrame("),
)
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
BARE = re.compile(r"\bint\b|\b(?:un)?signed\b(?!\s+(?:char|short|long)\b)")


def widths(source):
    """The lines of source that hold a value in a type of unstated width."""
    code = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), source)
    return [code.count("\n", 0, m.start()) + 1 for m in BARE.finditer(code)]


FLAGS = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2"]
BUILDS = {
    "host": ([], []),
    # As src/mk/gui.mk builds wavepcm16_test: the converter with a 16-bit int.
    "int16": (["-m32", "-DWK_PCM_LONG_TYPES", "-Dint=short"], ["-m32", "-DWK_PCM_LONG_TYPES", "-DWK_PCM_TEST_INT16"]),
}


def changed(source, old, new):
    old = old.replace("\n", "\r\n") if "\r\n" in source else old
    new = new.replace("\n", "\r\n") if "\r\n" in source else new
    if source.count(old) != 1:
        raise AssertionError("the alteration's text is not found once: %r" % old)
    return source.replace(old, new)


def compile_c(cc, args, what):
    run = subprocess.run(cc + args, text=True, capture_output=True)
    if run.returncode:
        raise AssertionError("%s does not compile: %s" % (what, run.stderr[-2000:]))


def tree(root, name, files, altered):
    """A copy of the sources files under root/name, altered[path] in place of path."""
    work = root / name
    if not set(altered) <= set(files):
        raise AssertionError("%s: altered files not in its tree: %s" % (name, sorted(altered)))
    for path in files:
        target = work / path
        target.parent.mkdir(parents=True, exist_ok=True)
        if path in altered:
            target.write_text(altered[path], encoding="ascii", newline="")
        else:
            target.write_bytes((SRC / path).read_bytes())
    return work


def run(argv, timeout=300):
    try:
        done = subprocess.run(argv, text=True, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return -1, "timed out"
    return done.returncode, done.stdout + done.stderr


def pcm_build(cc, root, objects, build, source):
    """wavepcm_test of one build over source as wavepcm.c: (exit code, output)."""
    core_flags, test_flags = BUILDS[build]
    work = tree(root, "pcm-" + build, ["mmdrv/wavepcm.h", "mmdrv/wavepcmt.h"], {})
    core = work / PCM
    core.write_text(source, encoding="ascii", newline="")
    obj = work / "wavepcm.o"
    compile_c(cc, FLAGS + core_flags + ["-c", str(core), "-o", str(obj)], "the altered " + PCM)
    binary = work / "wavepcm_test"
    compile_c(cc, FLAGS + test_flags + [objects[build], str(obj), "-lm", "-o", str(binary)], "wavepcm_test")
    return run([str(binary)])


W16_FILES = ["qa/winmm95_test.c", "qa/winmm95_win16.c", "qa/winmm95_win16.h", W16, PCM, "mmdrv/wavepcm.h", "mmdrv/wavepcmt.h",
             "mmdrv/wavepos.h", "mmdrv/midibytes.h", "mmdrv/winmm16.h", "kernel/vxd_audio_pm.h",
             "include/wk_audio.h", "include/protocol.h", MIX, MXD, LINES, "mmdrv/wkmix.c", "mmdrv/wkmix.h",
             "qa/winmm95_mix.h"]


def w16_build(cc, root, altered):
    """winmm95_test over altered[path] in place of path: (exit code, output)."""
    work = tree(root, "w16", W16_FILES, altered)
    binary = work / "winmm95_test"
    compile_c(cc, ["-I" + str(work / "include")] + FLAGS +
              [str(work / "qa/winmm95_test.c"), str(work / "qa/winmm95_win16.c"), str(work / PCM),
               str(work / "mmdrv/wkmix.c"), "-o", str(binary)],
              "winmm95_test")
    return run([str(binary)])


def ks_build(cc, root, source):
    """winmm95_ks_test over source as vxd_audio.c: (exit code, output)."""
    work = tree(root, "ks", ["qa/winmm95_ks_test.c", AUDIO], {AUDIO: source})
    binary = work / "winmm95_ks_test"
    compile_c(cc, ["-I" + str(SRC / d) for d in ("include", "qa/vmm_pnplife_host", "kernel", "qa")] + ["-fshort-wchar"] +
              FLAGS + [str(work / "qa/winmm95_ks_test.c"), "-o", str(binary)], "winmm95_ks_test")
    return run([str(binary)])


PNP_OTHERS = ["qa/vmm_pnplife_test.c", "kernel/vxd_cm95.c", "kernel/vxd_seh.c", "kernel/wdmnotify.c", "kernel/vxd_pnpid.c",
              "kernel/vxd_hio.c", "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c",
              "qa/vmm_sched_model.c"]


def pnp_build(cc, root, objects, altered):
    """vmm_pnplife_test over altered[path] in place of path: (exit code, output)."""
    work = tree(root, "pnp", [PNP, POLICY], altered)
    binary = work / "vmm_pnplife_test"
    include = ["-I" + str(d) for d in (work / "include", work / "kernel", SRC / "kernel", SRC / "include", SRC / "qa/vmm_pnplife_host")]
    compile_c(cc, ["-DWK_HOST_TEST", "-std=c11"] + include + FLAGS[1:] + [str(work / PNP)] + objects + ["-o", str(binary)],
              "vmm_pnplife_test")
    return run([str(binary)])


def pnp_objects(cc, root):
    """The other sources of vmm_pnplife_test, compiled once."""
    made = []
    for path in PNP_OTHERS:
        made.append(str(root / ("pnp-" + Path(path).stem + ".o")))
        compile_c(cc, ["-DWK_HOST_TEST", "-std=c11"] + ["-I" + str(SRC / d) for d in ("kernel", "include", "qa/vmm_pnplife_host")] +
                  FLAGS[1:] + ["-c", str(SRC / path), "-o", made[-1]], path)
    return made


NT = "mmdrv/wavemix_nt.h"
# (label, check that must fail, path, old, new)
NT_ALTERATIONS = (
    ("a thread with no reference to the DLL", "references", W32, "    held = load(path + name);", "    held = self;"),
    ("a reference kept when no thread is made", "references", NT, "    releaseSelf(held);\n    if (!ok)", "    if (!ok)"),
    ("a reference kept at the thread's end", "references", W32, "    if (leave) leave", "    if (0 && leave) leave"),
    ("the worker's thread made without a reference", "references", W32, "ownThread(&held, worker, s, &s->ThreadId);", "CreateThread(NULL, 0, worker, s, 0, &s->ThreadId);"),
    ("the driver's end waiting for a notifier", "chained", NT, "WaitForSingleObject((*link)->Thread, 0) != WAIT_OBJECT_0; link", "(*link)->Id == GetCurrentThreadId(); link"),
    ("a reference taken within a lock", "locks", NT, "    held = holdSelf();\n    EnterCriticalSection(&mixLock);\n", "    EnterCriticalSection(&mixLock);\n    held = holdSelf();\n"),
    ("a stream opened with no worker", "references", W32, "        freeStream(s);\n        return MMSYSERR_NOMEM;\n", "        return MMSYSERR_NOERROR;\n"),
    ("a DLL of the same name taken for this one", "references", W32, "releaseSelf(held); held = load(path); }", "releaseSelf(held); }"),
    ("a level of its own at each enumeration", "kept", "mmdrv/wavemix_nt.h", "    if (!k && (k = ", "    if ((k = "),
    ("every output at one level", "kept", "mmdrv/wavemix_nt.h", " || lstrcmpi(k->Kind, ep->Kind)", ""),
    ("names told apart by their beginnings", "kept", W32, "whole = (whole ^", "whole = 0 * (whole ^"),
    ("a stream with no level of its own", "memory", W32, "!keptVolume(ep)) return MMSYSERR_NOMEM;", "!keptVolume(ep)) ep->Kept = keptVolume(&outs[0]);"),
    ("a stream's own level taken for the device's", "forms", NT, "    } else if (s) {\n        if (set) s->Level = *set;",
     "    } else if (s && !set) {\n        if (set) s->Level = *set;"),
    ("the gain applied twice", "gain", W32, "    s->Volume = capture || policy.VolumeControl ? 0xffffffffUL : ep->Kept->Volume;",
     "    s->Volume = capture ? 0xffffffffUL : policy.VolumeControl ? 0x40004000UL : ep->Kept->Volume;"),
    ("the gain left out", "gain", W32, "                scalePacket(s, k->Data, bytes);\n", "                if (0) scalePacket(s, k->Data, bytes);\n"),
    ("a mono program given to the mixer in mono", "mono", W32, "ep->MaxChannels >= 2 ? 2 : client->nChannels, client->wBitsPerSample",
     "client->nChannels, client->wBitsPerSample"),
    ("left and right offered by a mono output", "caps", W32, "(outs[id].MaxChannels >= 2 ? WAVECAPS_LRVOLUME : 0)", "WAVECAPS_LRVOLUME"),
    ("a direct pin kept in the program's format", "direct", W32, "            if (*onMixer || !memcmp(&first, device, sizeof(first))) return pin;",
     "            return pin;"),
    ("a mixer client's position from its requests", "held", W32, "            bytes = s->OnMixer ? pos.PlayOffset / s->Device.nBlockAlign * s->Client.nBlockAlign :\n"
     "                                 renderPosition(s, pos.PlayOffset);", "            bytes = renderPosition(s, pos.PlayOffset);"),
    ("a mixer client's last request padded", "held", W32, "bytes < s->PacketBytes && !s->Fill && !s->OnMixer", "bytes < s->PacketBytes && !s->Fill"),
    ("a stream deaf to other programs", "follows", W32, "        if (watchDue(&s->Watch)) streamLevels(s);\n", ""),
    ("no reading while the host takes no wait", "follows", NT, "return GetTickCount() - w->Polled >= WATCH_POLL_MS;", "return FALSE;"),
    ("an output's name given twice", "names", W32, "            k = -1;                    /* the new name against every other again */\n", ""),
    ("a change of the wave line not told", "told", NT, "        else if (h->Last.Changes != n->Changes) {", "        else if (0) {"),
    ("one output's change told to another's handle", "told", NT, "        const WH_MIXER_STATE *n = &now[h->Device];",
     "        const WH_MIXER_STATE *n = &now[h->Device ? 0 : 2];"),
    ("the notifier waiting for itself", "closing", NT, "        if (n->Id == GetCurrentThreadId()) { n->Next = ending; ending = n; n = NULL; }\n", ""),
    ("the first of two ending notifiers forgotten", "chained", NT, "{ n->Next = ending; ending = n;", "{ n->Next = NULL; ending = n;"),
    ("a mixer that must be open to be asked", "number", NT, "    return mixerRequest(h ? h->Device : id,",
     "    if (!h) return MMSYSERR_INVALHANDLE;\n    return mixerRequest(h ? h->Device : id,"),
    ("a mono output's second level heard", "mono", NT, "    if (s->Ep.MaxChannels < 2) gain.Right = gain.Left;\n", ""),
    ("a close that waits for a callback without end", "left", W32, "WaitForSingleObject(s->Thread, CLOSE_WAIT_MS)", "WaitForSingleObject(s->Thread, INFINITE)"),
    ("a stream nobody frees", "left", W32, "    if (InterlockedExchange(&s->Left, 1)) freeStream(s);\n", "    InterlockedExchange(&s->Left, 1);\n"),
    ("a notifier left behind", "handles", W32, "        reapNotifiers();\n        return 1;", "        return 1;"),
)

NT_FILES = ["qa/wavemix_nt_test.c", W32, NT, PCM, "mmdrv/wavepcm.h", "mmdrv/wavepcmt.h", "mmdrv/wavemidi_nt.h", "mmdrv/wavemidi_bytes.h",
            "mmdrv/wkmix.c", "mmdrv/wkmix.h", LINES, "include/wkmixio.h", "include/wkaudpol.h"]


def nt_build(cc, root, altered):
    """wavemix_nt_test over altered[path] in place of path: (exit code, output)."""
    work = tree(root, "nt", NT_FILES, altered)
    binary = work / "wavemix_nt_test.exe"
    compile_c(cc, ["-I" + str(work / "include"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", str(work / "qa/wavemix_nt_test.c"),
                   str(work / PCM), str(work / "mmdrv/wkmix.c"), "-Wl,--image-base=0x400000,--disable-dynamicbase", "-o", str(binary)],
              "wavemix_nt_test")
    # The driver takes pointers in DWORDs: without large addresses every one fits, on x64 too.
    image = bytearray(binary.read_bytes())
    at = int.from_bytes(image[60:64], "little") + 22
    image[at] &= ~0x20 & 0xff
    binary.write_bytes(bytes(image))
    return run([str(binary)], 60)


W32_FILES = ["qa/wavemidi_test.c"] + NT_FILES[1:]


def w32_build(cc, root, source):
    """wavemidi_test fill over source as wdmwave.c: (exit code, output)."""
    work = tree(root, "w32", W32_FILES, {W32: source})
    binary = work / "wavemidi_test.exe"
    compile_c(cc, ["-I" + str(work / "include"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                   str(work / "qa/wavemidi_test.c"), str(work / PCM), str(work / "mmdrv/wkmix.c"), "-o", str(binary)], "wavemidi_test")
    return run([str(binary), "fill"])


def expect_check(label, code, output, check):
    if code != 1:
        raise AssertionError("%s: exited %d, not 1, its failed-check status: %s" % (label, code, output[-2000:]))
    if "FAIL %s (line " % check not in output:
        raise AssertionError("%s: failed elsewhere, not in %r: %s" % (label, check, output[-2000:]))


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    w32cc = shlex.split(os.environ.get("WK_W32_CC", ""))
    pcm = (SRC / PCM).read_text(encoding="ascii")
    w32 = (SRC / W32).read_text(encoding="ascii")
    caught = 0
    for name in (PCM, "mmdrv/wavepcm.h"):
        lines = widths((SRC / name).read_text(encoding="ascii"))
        if lines:
            raise AssertionError("control: %s holds a value in a type of unstated width at lines %s" % (name, lines))
    for label, old, new in WIDTHS:
        if not widths(changed(pcm, old, new)):
            raise AssertionError(label + ": the width rule passed")
        caught += 1
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        label, old, new = TABLES
        work = tree(root, "tables", ["qa/wavepcm_tables.py", "mmdrv/wavepcmt.h"], {})
        script = [sys.executable, "-I", "-B", str(work / "qa/wavepcm_tables.py"), "selftest"]
        code, output = run(script)
        if code:
            raise AssertionError("control: the tables are not as generated: %s" % output)
        table = work / "mmdrv/wavepcmt.h"
        table.write_text(changed(table.read_text(encoding="ascii"), old, new), encoding="ascii")
        code, output = run(script)
        if not code or "wavepcmt.h is not what this script writes" not in output:
            raise AssertionError("%s: %s" % (label, output))
        caught += 1
        objects = {}
        for build, (_, test_flags) in BUILDS.items():
            obj = root / ("%s-wavepcm_test.o" % build)
            compile_c(cc, FLAGS + test_flags + ["-c", str(SRC / "qa/wavepcm_test.c"), "-o", str(obj)], "wavepcm_test.c")
            objects[build] = str(obj)
        for build in BUILDS:
            code, output = pcm_build(cc, root, objects, build, pcm)
            if code:
                raise AssertionError("control: the %s build failed on the unaltered source: %s" % (build, output))
        for label, check, where, old, new in PCM_ALTERATIONS:
            altered = changed(pcm, old, new)
            for build in (("int16",) if where == "int16" else BUILDS):
                code, output = pcm_build(cc, root, objects, build, altered)
                expect_check("%s (%s build)" % (label, build), code, output, check)
            if where == "int16":
                code, output = pcm_build(cc, root, objects, "host", altered)
                if code:
                    raise AssertionError("%s: the host build failed too, so the 16-bit build is not what catches it: %s"
                                         % (label, output[-2000:]))
            caught += 1
        code, output = w16_build(cc, root, {})
        if code:
            raise AssertionError("control: winmm95_test failed on the unaltered source: %s" % output[-2000:])
        for label, function, path, old, new in [(l, f, W16, o, n) for l, f, o, n in W16_ALTERATIONS] + list(MIX_ALTERATIONS):
            source = (SRC / path).read_text(encoding="ascii")
            code, output = w16_build(cc, root, {path: changed(source, old, new)})
            if code == 0:
                raise AssertionError("%s: winmm95_test passed" % label)
            if " %s: Assertion" % function not in output:
                raise AssertionError("%s: failed elsewhere, not in %s: %s" % (label, function, output[-2000:]))
            caught += 1
        audio = (SRC / AUDIO).read_text(encoding="ascii")
        code, output = ks_build(cc, root, audio)
        if code:
            raise AssertionError("control: winmm95_ks_test failed on the unaltered source: %s" % output[-2000:])
        for label, function, old, new in KS_ALTERATIONS:
            code, output = ks_build(cc, root, changed(audio, old, new))
            if not code or " %s: Assertion" % function not in output:
                raise AssertionError("%s: exited %d, not failed in %s: %s" % (label, code, function, output[-2000:]))
            caught += 1
        objects = pnp_objects(cc, root)
        code, output = pnp_build(cc, root, objects, {})
        if code:
            raise AssertionError("control: vmm_pnplife_test failed on the unaltered sources: %s" % output[-2000:])
        for label, check, path, old, new in PNP_ALTERATIONS:
            source = (SRC / path).read_text(encoding="ascii")
            code, output = pnp_build(cc, root, objects, {path: changed(source, old, new)})
            if not code or not any(check in line for line in output.splitlines() if line.startswith("FAIL")):
                raise AssertionError("%s: exited %d, not failed in %r: %s" % (label, code, check, output[-2000:]))
            caught += 1
        if w32cc:
            code, output = w32_build(w32cc, root, w32)
            if code:
                raise AssertionError("control: wavemidi_test fill failed on the unaltered source: %s" % output[-2000:])
            for label, check, old, new in W32_ALTERATIONS:
                code, output = w32_build(w32cc, root, changed(w32, old, new))
                expect_check(label, code, output, check)
                caught += 1
            code, output = nt_build(w32cc, root, {})
            if code:
                raise AssertionError("control: wavemix_nt_test failed on the unaltered sources: %s" % output[-2000:])
            for label, check, path, old, new in NT_ALTERATIONS:
                code, output = nt_build(w32cc, root, {path: changed((SRC / path).read_text(encoding="ascii"), old, new)})
                expect_check(label, code, output, check)
                caught += 1
            print("wavepcm_alter: controls passed, %d alterations rejected" % caught)
        else:
            for label, check, old, new in W32_ALTERATIONS:
                changed(w32, old, new)
            for label, check, path, old, new in NT_ALTERATIONS:
                changed((SRC / path).read_text(encoding="ascii"), old, new)
            print("wavepcm_alter: controls passed, %d alterations rejected; the %d of %s not run (no WK_W32_CC)"
                  % (caught, len(W32_ALTERATIONS) + len(NT_ALTERATIONS), W32))


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    selftest()
