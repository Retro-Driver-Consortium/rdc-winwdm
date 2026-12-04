/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "camera_sample.h"
#include "qa_number.h"
#include <string.h>
#include "rtsha256.h"
#ifdef _WIN32
#include "wkrt.h"
#else
#include <stdio.h>
#endif

int CameraArgument(CAMERA_OPTIONS *options, const char *name, const char *value)
{
    if (!strcmp(name, "/seconds")) return QaNumber(value, 1, 3600, &options->seconds);
    if (!strcmp(name, "/width")) return QaNumber(value, 48, 4096, &options->width);
    if (!strcmp(name, "/height")) return QaNumber(value, 8, 4096, &options->height);
    if (!strcmp(name, "/fps")) return QaNumber(value, 1, 120, &options->fps);
    return 0;
}

int CameraOptions(CAMERA_OPTIONS *options)
{
    if (!options->seconds) return 0;
    if (!options->width) options->width = 160;
    if (!options->height) options->height = options->width == 320 ? 240 : 120;
    if (!options->fps) options->fps = options->width == 320 ? 10 : 15;
    return options->width >= 48 && options->width <= 4096 && !(options->width % 16) &&
           options->height >= 8 && options->height <= 4096;
}

unsigned CameraBits(unsigned long width)
{
    unsigned long cells = width / 16;
    return cells < 32 ? (unsigned)cells : 32;
}

int CameraDecode(const unsigned char *data, unsigned long bytes, const CAMERA_OPTIONS *options,
                 unsigned long *number)
{
    unsigned bit, row, x, bits = CameraBits(options->width);
    unsigned long v = 0;
    /* uvcsim's YUY2 cells use studio-range luma, neutral chroma and bit 0 at the left.
     * Narrow modes expose the low bits only. Check all eight rows for a torn marker. */
    if (bytes != options->width * options->height * 2) return 0;
    for (bit = 0; bit < bits; ++bit) {
        const unsigned char *cell = data + bit * 32;
        unsigned char y = cell[0];
        if (y != 16 && y != 235) return 0;
        for (row = 0; row < 8; ++row)
            for (x = 0; x < 32; x += 2)
                if (cell[row * options->width * 2 + x] != y ||
                    cell[row * options->width * 2 + x + 1] != 128) return 0;
        if (y == 235) v |= 1UL << bit;
    }
    *number = v;
    return 1;
}

static unsigned long little32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void put32(unsigned char *p, unsigned long value)
{
    unsigned i;
    for (i = 0; i < 4; ++i, value >>= 8) p[i] = (unsigned char)value;
}

int CameraSelectFormat(void *videoInfo, unsigned long size, int videoInfo2,
                       const void *rangeFields, unsigned long rangeSize, const CAMERA_OPTIONS *options)
{
    unsigned char *p = videoInfo;
    const unsigned char *bitmap, *range = rangeFields;
    unsigned long offset = videoInfo2 ? 72 : 48, height, interval, bitrate;
    unsigned long requested = 10000000UL / options->fps;
    /* Windows 2000 DDK inc/ksmedia.h. AvgTimePerFrame is at 40 in both
     * KS_VIDEOINFOHEADER layouts. In KS_DATARANGE_VIDEO[2], the config
     * caps follow four DWORDs after KSDATARANGE; its intervals are at
     * 104 and 112 in KS_VIDEO_STREAM_CONFIG_CAPS. */
    if (size < offset + 40) return 0;
    bitmap = p + offset;
    height = little32(bitmap + 8);
    if (little32(bitmap) < 40 || little32(bitmap + 4) != options->width ||
        (height != options->height && height != 0xffffffffUL - options->height + 1) ||
        little32(bitmap + 12) != 0x00100001UL || little32(bitmap + 16) != 0x32595559UL)
        return 0;
    interval = little32(p + 40);
    if (little32(p + 44) == 0 && interval >= requested - 1 && interval <= requested + 1) return 1;
    if (rangeSize < 144 + offset + 40 || little32(range + 124) != 0 ||
        requested < little32(range + 120) ||
        (little32(range + 132) == 0 && requested > little32(range + 128))) return 0;
    /* Keep the advertised dimensions and use the requested interval within
     * the caps. The host trace also checks the resulting UVC commit rate. */
    if (options->width * options->height > 0xffffffffUL / (16 * options->fps)) return 0;
    bitrate = options->width * options->height * 16 * options->fps;
    put32(p + 32, bitrate);
    put32(p + 40, requested);
    put32(p + 44, 0);
    return 1;
}

int CameraTrack(CAMERA_STATS *stats, unsigned long number, unsigned bits)
{
    unsigned long mask = bits == 32 ? 0xffffffffUL : (1UL << bits) - 1;
    unsigned long step = (number - stats->previous) & mask;
    if (stats->frames) {
        /* A jump of half the visible range could equally be a reversal. */
        if (!step || step > mask / 2) stats->unordered = 1;
        else stats->gaps += step - 1;
    }
    stats->previous = number;
    ++stats->frames;
    return !stats->unordered;
}

int CameraFrame(CAMERA_STATS *stats, const CAMERA_OPTIONS *options, const unsigned char *data,
                unsigned long bytes, unsigned long ms)
{
    unsigned char digest[32];
    char hex[65];
    static const char digits[] = "0123456789abcdef";
    unsigned i, bits = CameraBits(options->width);
    unsigned long number;
    if (!CameraDecode(data, bytes, options, &number)) {
        printf("CAMERA ERROR invalid-marker guest_ms=%lu bytes=%lu\n", ms, bytes);
        return 0;
    }
    WkSha256(data, bytes, digest);
    for (i = 0; i < sizeof(digest); ++i) {
        hex[2 * i] = digits[digest[i] >> 4];
        hex[2 * i + 1] = digits[digest[i] & 15];
    }
    hex[64] = 0;
    printf("CAMERA FRAME number=%lu bits=%u guest_ms=%lu bytes=%lu sha256=%s\n",
           number, bits, ms, bytes, hex);
    CameraTrack(stats, number, bits);
    return 1;
}

int CameraVerdict(const CAMERA_STATS *stats, const CAMERA_OPTIONS *options, int captured)
{
    unsigned long expected = options->fps * stats->elapsed;
    unsigned long fps = stats->elapsed ? (unsigned long)(1000000.0 * stats->frames / stats->elapsed + 0.5) : 0;
    int ok = captured && stats->elapsed >= options->seconds * 1000 && stats->frames && !stats->unordered &&
             stats->frames * 100000.0 >= 95.0 * expected &&
             stats->gaps * 100.0 <= (double)stats->frames + stats->gaps;
    printf("CAMERA VERDICT %s frames=%lu expected_milliframes=%lu increasing=%u gaps=%lu"
           " rate_millifps=%lu guest_ms=%lu fps=%lu seconds=%lu width=%lu height=%lu\n",
           ok ? "PASS" : "FAIL", stats->frames, expected, !stats->unordered, stats->gaps,
           fps, stats->elapsed, options->fps, options->seconds, options->width, options->height);
    return ok;
}
