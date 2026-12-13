/* Private protocol between the section 11 WKSTRM fixture and STRMTEST.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_STREAM_SECTION11_H
#define WK_STREAM_SECTION11_H

#define WKST_SET {0xfb452ed1, 0xc880, 0x4c38, {0xa8, 0x83, 0x57, 0x4b, 0x53, 0x54, 0x31, 0x31}}
#define WKST_ECHO CTL_CODE(FILE_DEVICE_UNKNOWN, 0xAF0, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKST_REFUSE CTL_CODE(FILE_DEVICE_UNKNOWN, 0xAF1, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKST_UNHANDLED CTL_CODE(FILE_DEVICE_UNKNOWN, 0xAF2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKST_TOKEN 0x57585354UL
#define WKST_PIN_REPLY 0x5354524dUL
#define WKST_DEVICE_REPLY 0x44455643UL
#define WKST_FORMAT_SAMPLE 0x515UL
#define WKST_FORMAT_EXTRA 8
#define WKST_CALLBACKS 5
#define WKST_POWER_CASES 4
enum { WkstLow = 1, WkstLowToHigh, WkstHigh, WkstDispatch, WkstLastLow };

typedef struct {
    ULONG Connected, Dirql;
    ULONG Priority[WKST_CALLBACKS];  /* callback ID in the high byte, IRQL in the low byte */
    ULONG PriorityCount;
    ULONG PinUnhandled, DeviceUnhandled, FormatFallback, FormatSmall;
    ULONG PowerDone;
    struct {
        ULONG DownStatus, UpStatus, DownSeen, UpSeen;
    } Power[WKST_POWER_CASES];
} WKST_REPORT;

#endif
