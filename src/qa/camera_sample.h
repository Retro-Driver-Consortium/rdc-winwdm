/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef CAMERA_SAMPLE_H
#define CAMERA_SAMPLE_H

typedef struct {
    unsigned long seconds, width, height, fps;
} CAMERA_OPTIONS;

typedef struct {
    unsigned long frames, previous, gaps, elapsed;
    int unordered;
} CAMERA_STATS;

int CameraArgument(CAMERA_OPTIONS *options, const char *name, const char *value);
int CameraOptions(CAMERA_OPTIONS *options);
unsigned CameraBits(unsigned long width);
int CameraDecode(const unsigned char *data, unsigned long bytes, const CAMERA_OPTIONS *options,
                 unsigned long *number);
int CameraSelectFormat(void *videoInfo, unsigned long size, int videoInfo2,
                       const void *rangeFields, unsigned long rangeSize, const CAMERA_OPTIONS *options);
int CameraTrack(CAMERA_STATS *stats, unsigned long number, unsigned bits);
int CameraFrame(CAMERA_STATS *stats, const CAMERA_OPTIONS *options, const unsigned char *data,
                unsigned long bytes, unsigned long ms);
int CameraVerdict(const CAMERA_STATS *stats, const CAMERA_OPTIONS *options, int captured);
#endif
