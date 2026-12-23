/* Win16 multimedia driver boundary from Windows 95 DDK INC16/MMDDK.H.
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WINMM16_H
#define WK_WINMM16_H
#include <windows.h>
#include <mmsystem.h>

#define DRVM_INIT  0x64
#define DRVM_EXIT  0x65
#define DRVM_DISABLE 0x66
#define DRVM_ENABLE  0x67

/* MDEVICECAPSEX, passed to GETDEVCAPS in dwParam1. */
typedef struct {
    DWORD Size;
    LPVOID Caps;
} WK_CAPS16;

typedef struct {
    HANDLE Handle;
    const void FAR *Format;
    DWORD Callback, Instance;
    UINT Mapped;
    DWORD Devnode;
} WK_WAVE_OPEN16;

typedef struct {
    HANDLE Handle;
    DWORD Callback, Instance;
    WORD Reserved;
    DWORD Devnode;
} WK_MIDI_OPEN16;

/* MIXEROPENDESC (Windows 95 DDK, INC16/MMDDK.H). */
typedef struct {
    HANDLE Handle;
    LPVOID Reserved;
    DWORD Callback, Instance;
    DWORD Devnode;
} WK_MIXER_OPEN16;

#define MIDI_IO_COOKED 2
#define WK_MIDIERR_UNPREPARED (MIDIERR_BASE + 0)
#define WK_MIDIERR_STILLPLAYING (MIDIERR_BASE + 1)

typedef void (CALLBACK *WK_TASKPROC)(DWORD);
UINT WINAPI mmTaskCreate(WK_TASKPROC, HTASK FAR *, DWORD);
void WINAPI mmTaskYield(void);
BOOL WINAPI DriverCallback(DWORD, UINT, HANDLE, UINT, DWORD, DWORD, DWORD);

#endif
