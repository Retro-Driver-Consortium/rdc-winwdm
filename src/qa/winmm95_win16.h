/* Win16 types and WinMM values used by the native dispatch fixture.
 * Values follow Windows 95 DDK MMEDIA/INC/MMSYSTEM.H and INC16/MMDDK.H.
 * DWORD is widened here to carry native pointers through Win16 message slots.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>

typedef uintptr_t DWORD;
typedef unsigned short WORD, UINT;
typedef unsigned char BYTE;
typedef int BOOL;
typedef intptr_t LPARAM, LRESULT;
typedef UINT WPARAM;
typedef void VOID, *HANDLE, *HINSTANCE, *HWND, *HTASK, *HGLOBAL, *LPVOID;
typedef BYTE *LPBYTE;
#define CALLBACK
#define FAR
#define PASCAL
#define __loadds
#define TRUE 1
#define FALSE 0
#define FP_SEG(p) (p)
#define FP_OFF(p) 0
#define HIWORD(p) ((UINT)((p) >> 16))
#define GMEM_FIXED 0
#define GMEM_ZEROINIT 0x40
#define GMEM_SHARE 0x2000
#define WS_POPUP 0x80000000UL
#define WM_CLOSE 0x10
#define WM_TIMER 0x113

enum { DRV_LOAD = 1, DRV_ENABLE, DRV_OPEN, DRV_CLOSE, DRV_DISABLE, DRV_FREE, DRV_INSTALL, DRV_REMOVE };
enum { DRVM_INIT = 0x64, DRVM_EXIT, DRVM_DISABLE, DRVM_ENABLE };
enum {
    WOM_OPEN = 0x3bb, WOM_CLOSE, WOM_DONE, WIM_OPEN, WIM_CLOSE, WIM_DATA,
    MIM_OPEN, MIM_CLOSE, MIM_DATA, MIM_LONGDATA, MIM_ERROR, MIM_LONGERROR,
    MOM_OPEN, MOM_CLOSE, MOM_DONE
};
enum {
    MMSYSERR_NOERROR, MMSYSERR_ERROR, MMSYSERR_BADDEVICEID, MMSYSERR_NOTENABLED,
    MMSYSERR_ALLOCATED, MMSYSERR_INVALHANDLE, MMSYSERR_NODRIVER, MMSYSERR_NOMEM,
    MMSYSERR_NOTSUPPORTED, MMSYSERR_BADERRNUM, MMSYSERR_INVALFLAG, MMSYSERR_INVALPARAM
};
enum { WAVERR_BADFORMAT = 32, WAVERR_STILLPLAYING, WAVERR_UNPREPARED };
enum { WK_MIDIERR_UNPREPARED = 64, WK_MIDIERR_STILLPLAYING };
enum { WHDR_DONE = 1, WHDR_PREPARED = 2, WHDR_BEGINLOOP = 4, WHDR_ENDLOOP = 8, WHDR_INQUEUE = 16 };
enum { MHDR_DONE = 1, MHDR_PREPARED = 2, MHDR_INQUEUE = 4 };
enum { WAVE_FORMAT_PCM = 1, WAVE_FORMAT_QUERY = 1, MIDI_IO_COOKED = 2, MOD_MIDIPORT = 1 };
enum { TIME_MS = 1, TIME_SAMPLES = 2, TIME_BYTES = 4, MAXPNAMELEN = 32 };
enum {
    WAVE_FORMAT_1M08 = 0x001, WAVE_FORMAT_1S08 = 0x002, WAVE_FORMAT_1M16 = 0x004, WAVE_FORMAT_1S16 = 0x008,
    WAVE_FORMAT_2M08 = 0x010, WAVE_FORMAT_2S08 = 0x020, WAVE_FORMAT_2M16 = 0x040, WAVE_FORMAT_2S16 = 0x080,
    WAVE_FORMAT_4M08 = 0x100, WAVE_FORMAT_4S08 = 0x200, WAVE_FORMAT_4M16 = 0x400, WAVE_FORMAT_4S16 = 0x800
};

enum { WAVECAPS_VOLUME = 4, WAVECAPS_LRVOLUME = 8 };

#define WK_MXD_HOST_TYPES              /* wkmxd.h: 32-bit fields where long has 64 */

#define CAPS_FIELDS WORD wMid, wPid; UINT vDriverVersion; char szPname[MAXPNAMELEN];
#define WAVE_FIELDS CAPS_FIELDS uint32_t dwFormats; WORD wChannels;
typedef struct { WAVE_FIELDS } WAVEINCAPS;
typedef struct { WAVE_FIELDS uint32_t dwSupport; } WAVEOUTCAPS;
typedef struct { CAPS_FIELDS } MIDIINCAPS;
typedef struct { CAPS_FIELDS WORD wTechnology, wVoices, wNotes, wChannelMask; uint32_t dwSupport; } MIDIOUTCAPS;
#undef WAVE_FIELDS
#undef CAPS_FIELDS

typedef struct {
    char *lpData;
    DWORD dwBufferLength, dwBytesRecorded, dwFlags;
} WAVEHDR, MIDIHDR, *LPWAVEHDR, *LPMIDIHDR;
typedef struct {
    UINT wType;
    union { DWORD sample, ms, cb; } u;
} MMTIME, *LPMMTIME;

typedef struct { DWORD Size; LPVOID Caps; } WK_CAPS16;
typedef struct {
    HANDLE Handle;
    const void *Format;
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
typedef struct {
    HANDLE Handle;
    LPVOID Reserved;
    DWORD Callback, Instance;
    DWORD Devnode;
} WK_MIXER_OPEN16;
typedef struct {
    LRESULT (*lpfnWndProc)(HWND, UINT, WPARAM, LPARAM);
    HINSTANCE hInstance;
    const char *lpszClassName;
} WNDCLASS;
typedef struct { int unused; } MSG;
typedef void (*WK_TASKPROC)(DWORD);

static HGLOBAL GlobalAlloc(UINT, UINT);
static void *GlobalLock(HGLOBAL);
static void GlobalFree(HGLOBAL);
static UINT pm(UINT, WK_AUDIO_REQUEST *);
static BOOL DriverCallback(DWORD, UINT, HANDLE, UINT, DWORD, DWORD, DWORD);
static void KillTimer(HWND, UINT);
static void PostQuitMessage(int);
static LRESULT DefWindowProc(HWND, UINT, WPARAM, LPARAM);
static HWND CreateWindow(const char *, const char *, DWORD, int, int, int, int,
                         HWND, HANDLE, HINSTANCE, LPVOID);
static UINT SetTimer(HWND, UINT, UINT, LPVOID);
static int GetMessage(MSG *, HWND, UINT, UINT);
static void DispatchMessage(const MSG *);
static void DestroyWindow(HWND);
static UINT mmTaskCreate(WK_TASKPROC, HTASK *, DWORD);
static void DirectedYield(HTASK task);
static void mmTaskYield(void);
static BOOL IsTask(HTASK task);
static BOOL PostMessage(HWND, UINT, WPARAM, LPARAM);
static HTASK GetCurrentTask(void);
static DWORD GetTickCount(void);
static HINSTANCE LoadLibrary(const char *);
static void FreeLibrary(HINSTANCE);
static BOOL RegisterClass(const WNDCLASS *);
static void UnregisterClass(const char *, HINSTANCE);
