/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "soak_analysis.h"
#include <math.h>

#define TAU 6.28318530717958647692

void SoakTone(unsigned char *data, unsigned frames, unsigned long first,
              unsigned rate, unsigned bits, unsigned channels, unsigned hz)
{
    unsigned i, ch;
    /* Integer-Hz tones repeat exactly each second, including at buffer joins. */
    for (i = 0; i < frames; ++i) {
        double wave = sin(TAU * hz * ((first + i) % rate) / rate);
        for (ch = 0; ch < channels; ++ch) {
            if (bits == 16) {
                unsigned code = (unsigned)(int)(8000 * wave);
                *data++ = (unsigned char)code;
                *data++ = (unsigned char)(code >> 8);
            } else *data++ = (unsigned char)(128 + 31 * wave);
        }
    }
}

static int sample(const unsigned char *p, unsigned bytes)
{
    int v;
    if (bytes == 1) return (int)p[0] - 128;
    v = p[0] | (p[1] << 8);
    return v < 32768 ? v : v - 65536;
}

static double power(const unsigned char *p, unsigned count, unsigned bytes,
                    unsigned step, double hz)
{
    double a = 0, b = 0, k = 2 * sin(TAU * hz / count + TAU / 4);
    unsigned i;
    for (i = 0; i < count; ++i) {
        double next = sample(p + i * step, bytes) + k * a - b;
        b = a;
        a = next;
    }
    return a * a + b * b - k * a * b;
}

SOAK_WINDOW SoakAnalyze(const unsigned char *pcm, unsigned rate, unsigned bits,
                        unsigned channels, unsigned hz, unsigned tail[2])
{
    SOAK_WINDOW answer = {0, 0};
    unsigned bytes = bits / 8, step = bytes * channels, c, i, center;
    double bestPower = 0;
    for (c = 0; c < channels; ++c) {
        const unsigned char *p = pcm + c * bytes;
        unsigned zeros = tail[c], crossings = 0, best = 0;
        double peak = 0;
        int previous = 0;
        for (i = 0; i < rate; ++i) {
            int v = sample(p + i * step, bytes);
            if (!v) {
                if (++zeros > answer.zeroFrames) answer.zeroFrames = zeros;
            } else {
                zeros = 0;
                if (v > 0 && previous < 0) ++crossings;
                previous = v;
            }
        }
        /* Keep a zero run alive across the analysis window boundary. */
        tail[c] = zeros;
        /* Scan around both the requested tone and the PCM crossing estimate,
         * so a tone several bins off still has a measured frequency. */
        for (center = 0; center < 2; ++center) {
            int middle = center ? (int)crossings : (int)hz, bin;
            for (bin = middle - 3; bin <= middle + 3; ++bin) {
                double strength;
                if (bin <= 0 || bin >= (int)(rate / 2)) continue;
                strength = power(p, rate, bytes, step, bin);
                if (strength > peak) {
                    best = bin;
                    peak = strength;
                }
            }
        }
        if (peak > bestPower) {
            double left = power(p, rate, bytes, step, best - 0.5);
            double right = power(p, rate, bytes, step, best + 0.5);
            double low = left > right ? best - 0.5 : best;
            double bestHz = best;
            for (i = 0; i <= 10; ++i) {
                double freq = low + i * 0.05;
                double strength = power(p, rate, bytes, step, freq);
                if (strength > peak) {
                    peak = strength;
                    bestHz = freq;
                }
            }
            bestPower = peak;
            answer.milliHz = (unsigned long)(bestHz * 1000 + 0.5);
        }
    }
    return answer;
}

int SoakByteRate(unsigned long bytes, unsigned long perSecond, unsigned long ms)
{
    double expected = (double)perSecond * ms / 1000;
    return ms && bytes >= expected * 0.995 && bytes <= expected * 1.005;
}

int SoakWindowPass(SOAK_WINDOW window, unsigned rate, unsigned hz)
{
    return window.milliHz >= 1000UL * hz - 500 && window.milliHz <= 1000UL * hz + 500 &&
           window.zeroFrames * 1000.0 <= rate;
}
