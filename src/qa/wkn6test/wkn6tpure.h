/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6TPURE_H
#define WKN6TPURE_H

#define WKN6T_FRAME_MIN 14
#define WKN6T_FRAME_MAX 1514

typedef struct {
    unsigned char Control, ControlEndpoints, Data, DataIdleEndpoints, DataSetting, MacString;
} WKN6T_CDC;

int Wkn6tFindCdc(const unsigned char *config, unsigned length, WKN6T_CDC *cdc);
unsigned Wkn6tWireLength(unsigned length);

#endif
