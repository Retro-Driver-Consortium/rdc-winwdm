/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef SOAK_ANALYSIS_H
#define SOAK_ANALYSIS_H

typedef struct {
    unsigned long milliHz, zeroFrames;
} SOAK_WINDOW;

void SoakTone(unsigned char *data, unsigned frames, unsigned long first,
              unsigned rate, unsigned bits, unsigned channels, unsigned hz);
SOAK_WINDOW SoakAnalyze(const unsigned char *pcm, unsigned rate, unsigned bits,
                        unsigned channels, unsigned hz, unsigned tail[2]);
int SoakByteRate(unsigned long bytes, unsigned long perSecond, unsigned long ms);
int SoakWindowPass(SOAK_WINDOW window, unsigned rate, unsigned hz);
#endif
