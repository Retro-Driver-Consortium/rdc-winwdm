/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "camera_sample.h"
#include "rtsha256.h"
#include <assert.h>
#include <string.h>

static unsigned char frame[512 * 240 * 2];

static void draw(const CAMERA_OPTIONS *options, unsigned long number)
{
    unsigned long row, pixel;
    memset(frame, 0x6b, sizeof(frame));
    for (row = 0; row < 8; ++row)
        for (pixel = 0; pixel < options->width; ++pixel) {
            unsigned char *p = frame + 2 * (row * options->width + pixel);
            *p = (number & (1UL << (pixel / 16))) ? 235 : 16;
            p[1] = 128;
        }
}

int main(void)
{
    CAMERA_OPTIONS options = {0};
    CAMERA_STATS stats = {0};
    unsigned long value;
    unsigned char digest[32];
    unsigned char header[112] = {0}, range[256] = {0};
    static const unsigned char abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
    };
    static const unsigned char longExample[32] = {
        0x24, 0x8d, 0x6a, 0x61, 0xd2, 0x06, 0x38, 0xb8, 0xe5, 0xc0, 0x26, 0x93, 0x0c, 0x3e, 0x60, 0x39,
        0xa3, 0x3c, 0xe4, 0x59, 0x64, 0xff, 0x21, 0x67, 0xf6, 0xec, 0xed, 0xd4, 0x19, 0xdb, 0x06, 0xc1
    };
    assert(CameraArgument(&options, "/seconds", "120"));
    assert(!CameraArgument(&options, "/seconds", "120.0"));
    assert(!CameraArgument(&options, "/fps", "0"));
    assert(CameraOptions(&options) && options.width == 160 && options.height == 120 && options.fps == 15);
    options.width = 161;
    assert(!CameraOptions(&options));
    options.width = 160;
    draw(&options, 0xf00d07ffUL);
    assert(CameraDecode(frame, 38400, &options, &value) && value == 1023);
    assert(!CameraDecode(frame, 38399, &options, &value));
    frame[7 * 320 + 3] = 0;
    assert(!CameraDecode(frame, 38400, &options, &value));
    assert(CameraTrack(&stats, 1022, 10));
    assert(CameraTrack(&stats, 0, 10) && stats.gaps == 1);
    assert(CameraTrack(&stats, 1, 10));
    assert(!CameraTrack(&stats, 1, 10));
    memset(&stats, 0, sizeof(stats));
    assert(CameraTrack(&stats, 12, 10));
    assert(!CameraTrack(&stats, 11, 10));
    options.width = 320;
    options.height = 240;
    options.fps = 10;
    draw(&options, 0x135abcdeUL);
    assert(CameraDecode(frame, 153600, &options, &value) && value == 0xabcde);
    options.width = 512;
    draw(&options, 0xa505ad37UL);
    assert(CameraDecode(frame, sizeof(frame), &options, &value) && value == 0xa505ad37UL);
    options.width = 320;
    header[40] = 0x40; header[41] = 0x42; header[42] = 0x0f;
    header[72] = 40; header[76] = 0x40; header[77] = 1; header[80] = 240;
    header[84] = 1; header[86] = 16;
    memcpy(header + 88, "YUY2", 4);
    assert(CameraSelectFormat(header, sizeof(header), 1, NULL, 0, &options));
    assert(!CameraSelectFormat(header, sizeof(header) - 1, 1, NULL, 0, &options));
    ++options.fps;
    assert(!CameraSelectFormat(header, sizeof(header), 1, NULL, 0, &options));
    memcpy(range + 128, header + 40, 8);
    range[121] = 0x35; range[122] = 0x0c; /* MinFrameInterval = 800000 */
    assert(CameraSelectFormat(header, sizeof(header), 1, range, sizeof(range), &options));
    assert(CameraSelectFormat(header, sizeof(header), 1, NULL, 0, &options));
    options.fps = 15;
    assert(!CameraSelectFormat(header, sizeof(header), 1, range, sizeof(range), &options));
    WkSha256("abc", 3, digest);
    assert(!memcmp(digest, abc, sizeof(abc)));
    WkSha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, digest);
    assert(!memcmp(digest, longExample, sizeof(longExample)));
    return 0;
}
