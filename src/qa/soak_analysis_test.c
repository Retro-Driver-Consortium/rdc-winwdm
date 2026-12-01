/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "soak_analysis.h"
#include "qa_number.h"
#include <assert.h>
#include <math.h>
#include <string.h>

int main(void)
{
    static unsigned char pcm[48000 * 4];
    SOAK_WINDOW w;
    unsigned long n;
    unsigned i, tail[2] = {0, 0};
    SoakTone(pcm, 24000, 0, 48000, 16, 2, 997);
    SoakTone(pcm + 24000 * 4, 24000, 24000, 48000, 16, 2, 997);
    w = SoakAnalyze(pcm, 48000, 16, 2, 997, tail);
    assert(w.milliHz == 997000 && SoakWindowPass(w, 48000, 997));
    memset(pcm + 31111 * 4, 0, 96 * 4);
    w = SoakAnalyze(pcm, 48000, 16, 2, 997, tail);
    assert(w.zeroFrames >= 96 && !SoakWindowPass(w, 48000, 997));
    SoakTone(pcm, 11025, 0, 11025, 8, 1, 1147);
    w = SoakAnalyze(pcm, 11025, 8, 1, 997, tail);
    assert(w.milliHz == 1147000 && !SoakWindowPass(w, 11025, 997));
    memset(pcm, 128, 11025);
    w = SoakAnalyze(pcm, 11025, 8, 1, 997, tail);
    assert(w.milliHz == 0 && w.zeroFrames == 11025);
    tail[0] = 0;
    SoakTone(pcm, 48000, 0, 48000, 16, 1, 997);
    memset(pcm + (48000 - 30) * 2, 0, 60);
    w = SoakAnalyze(pcm, 48000, 16, 1, 997, tail);
    assert(w.zeroFrames <= 48 && tail[0] >= 30);
    SoakTone(pcm, 48000, 0, 48000, 16, 1, 997);
    memset(pcm, 0, 60);
    w = SoakAnalyze(pcm, 48000, 16, 1, 997, tail);
    assert(w.zeroFrames >= 60 && !SoakWindowPass(w, 48000, 997));
    tail[0] = 0;
    for (i = 0; i < 11025; ++i)
        pcm[i] = (unsigned char)(128 + 31 * sin(6.283185307179586 * 997.35 * i / 11025));
    w = SoakAnalyze(pcm, 11025, 8, 1, 997, tail);
    assert(w.milliHz >= 997300 && w.milliHz <= 997400 && SoakWindowPass(w, 11025, 997));
    assert(QaNumber("600", 1, 3600, &n) && n == 600);
    assert(!QaNumber("600junk", 1, 3600, &n));
    assert(!QaNumber("-1", 1, 3600, &n));
    assert(!QaNumber("4294967896", 1, 3600, &n));
    assert(SoakByteRate(192000, 192000, 1004));
    assert(!SoakByteRate(192000, 192000, 1006));
    return 0;
}
