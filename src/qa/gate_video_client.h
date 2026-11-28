/* Win32 capture transport shared by STRMTEST and AVSTEST (record 0053).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_GATE_VIDEO_CLIENT_H
#define WK_GATE_VIDEO_CLIENT_H
#include "../include/wk_gate.h"

typedef struct {
    HANDLE Handle;
    WK_GATE_TOKEN Pin, Read;
} WK_VIDEO_READ_HANDLE;

typedef struct {
    WK_VIDEO_READ_HANDLE Read;
    HANDLE Entered;
    ULONG Count;
    DWORD Error;
} WK_VIDEO_WAIT_CALL;

typedef struct {
    ULONG Size, TypeSpecificFlags;
    struct { LONGLONG Time; ULONG Numerator, Denominator; } PresentationTime;
    LONGLONG Duration;
    ULONG FrameExtent, DataUsed;
    PVOID Data;
    ULONG OptionsFlags;
} WK_VIDEO_HEADER_VIEW;

typedef struct {
    WK_VIDEO_HEADER_VIEW Header;
    ULONG ExtendedHeaderSize, FrameFlags;
    LONGLONG PictureNumber, DropCount;
    HANDLE DirectDraw, Surface;
    RECT DrawRect;
    ULONG Reserved[4];
} WK_VIDEO_HEADER_EX_VIEW;

HANDLE WkVideoGateway(void);
BOOL WkVideoProbe(void);
BOOL WkVideoFind(ULONG *next, const char *selected, char *name);
HANDLE WkVideoOpenFilter(const char *name);
HANDLE WkVideoOpenPin(HANDLE filter, const void *connect, ULONG connectBytes, const void *format, ULONG formatBytes);
BOOL WkVideoClose(HANDLE handle);
BOOL WkVideoBindingToken(HANDLE handle, WK_GATE_TOKEN *token);
DWORD WkVideoCheckFilterBinding(HANDLE caller, const WK_GATE_TOKEN *token);
DWORD WkVideoProperty(HANDLE handle, const void *prop, ULONG propBytes, void *data, ULONG bytes, DWORD *got);
DWORD WkVideoSubmit(HANDLE pin, WK_VIDEO_READ_HANDLE *read, ULONG kind, ULONG count, const ULONG *extents);
DWORD WkVideoPoll(const WK_VIDEO_READ_HANDLE *read, ULONG ms, ULONG count, WK_GATE_WAIT_OUT *result);
DWORD WkVideoFinish(WK_VIDEO_READ_HANDLE *read, ULONG ms, ULONG kind, ULONG count, void *headers, DWORD *got);
DWORD WkVideoCancel(const WK_VIDEO_READ_HANDLE *read);
DWORD WkVideoRelease(WK_VIDEO_READ_HANDLE *read, BOOL accept);
LONG WkVideoStatus(DWORD error);
DWORD WINAPI WkVideoWaitThread(void *context);
#endif
