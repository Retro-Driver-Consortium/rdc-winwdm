/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDIO_H
#define WK_AUDIO_H

#include "protocol.h"

#if defined(_WIN32) || defined(__WINDOWS__) || defined(WK_VMM)
typedef unsigned long WK_AUDIO_U32;
#else
#include <stdint.h>
typedef uint32_t WK_AUDIO_U32;
#endif

#define WK_AUDIO_VERSION 3
#define WK_AUDIO_MAX_DATA 8192
#define WK_AUDIO_MAX_PINS 128

enum {
    WK_AUDIO_WAVE_OUT, WK_AUDIO_WAVE_IN, WK_AUDIO_MIDI_OUT, WK_AUDIO_MIDI_IN,
    WK_AUDIO_DIRECTIONS,
    /* A class for INIT, EXIT and CAPS only (record 0181, section 5.1): the
     * mixer driver's, whose devices are the wave output pins. */
    WK_AUDIO_MIXER_CLASS = WK_AUDIO_DIRECTIONS
};
enum {
    WK_AUDIO_OK, WK_AUDIO_INVALID, WK_AUDIO_UNAVAILABLE, WK_AUDIO_STALE,
    WK_AUDIO_BAD_FORMAT, WK_AUDIO_NO_MEMORY, WK_AUDIO_BUSY, WK_AUDIO_EMPTY,
    WK_AUDIO_IO_ERROR
};
enum { WK_AUDIO_STOP = 0, WK_AUDIO_PAUSE = 2, WK_AUDIO_RUN = 3 };
/* State of a FORMAT or OPEN request: the pin is the software mixer's
 * transport, so no rate above WK_AUDIO_TRANSPORT_RATE is taken, and a
 * refusal for the format alone (WK_AUDIO_BAD_FORMAT) is told from a pin in
 * use (WK_AUDIO_BUSY) and any other failure (WK_AUDIO_IO_ERROR). */
#define WK_AUDIO_TRANSPORT 1
#define WK_AUDIO_TRANSPORT_RATE 48000UL

typedef struct {
    unsigned short Version;
    unsigned short Size;
} WK_AUDIO_HEADER;

typedef struct {
    WK_AUDIO_U32 Rate;
    unsigned short Channels;
    unsigned short Bits;
} WK_AUDIO_PCM;

typedef struct {
    WK_AUDIO_U32 Instance;
    WK_AUDIO_U32 Generation;
    WK_AUDIO_U32 Pin;
    char Name[32];
} WK_AUDIO_PIN;

typedef struct {
    WK_AUDIO_HEADER Header;
    WK_AUDIO_U32 Direction;
    WK_AUDIO_U32 Devnode;
    WK_AUDIO_U32 Stream;
    WK_AUDIO_PIN Pin;
    WK_AUDIO_PCM Client;
    WK_AUDIO_PCM Device;
    WK_AUDIO_U32 State;
    WK_AUDIO_U32 Offset;
    WK_AUDIO_U32 Length;
    WK_AUDIO_U32 Packet;
    WK_AUDIO_U32 TimeMs;
} WK_AUDIO_REQUEST;

/* The saved levels of a wave output (record 0181, section 4.3), the Level
 * value of its key: levels as WODM_SETVOLUME's DWORD. */
#define WK_AUDIO_MUTE_MASTER 1UL
#define WK_AUDIO_MUTE_WAVE 2UL
typedef struct {
    WK_AUDIO_U32 Master, Wave, Mute;
} WK_AUDIO_LEVEL;

/* The data of WK_VXD_AUDIO_PIN_INFO's reply. */
#define WK_AUDIO_COUNT_UNKNOWN 0xffffffffUL
#define WK_AUDIO_LEVELS_UNWRITTEN 2          /* in force, and not in their record yet */
typedef struct {
    WK_AUDIO_U32 PossibleCount, CurrentCount;    /* KSPROPERTY_PIN_CINSTANCES, or WK_AUDIO_COUNT_UNKNOWN */
    WK_AUDIO_U32 VolumeControl, SoftwareMixer;   /* the settings in force (wkaudpol.h) */
    WK_AUDIO_U32 Quality, BestAllowed;
    char Key[12];                                /* the levels' key: eight hexadecimal digits */
    WK_AUDIO_U32 LevelsValid;                    /* 0 none, 1, or WK_AUDIO_LEVELS_UNWRITTEN */
    WK_AUDIO_LEVEL Levels;
} WK_AUDIO_PIN_INFO;

typedef char WkAudioHeaderSize[sizeof(WK_AUDIO_HEADER) == 4 ? 1 : -1];
typedef char WkAudioRequestSize[sizeof(WK_AUDIO_REQUEST) == 96 ? 1 : -1];
typedef char WkAudioPinInfoSize[sizeof(WK_AUDIO_PIN_INFO) == 52 ? 1 : -1];

#endif
