/* The hosted audio settings in the registry (design record 0181, section
 * 10), for HOSTCTL and the NT Setup: all of what is asked written, or none.
 * The registry is reached through three calls, so that the host test has its
 * own; those of Windows take an open key, context being a HKEY *.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDREG_H
#define WK_AUDREG_H

#include "wkaudpol.h"

typedef struct {
    int There;                          /* the value exists */
    unsigned long Type, Bytes, Data;    /* Data only of a DWORD */
    unsigned char Raw[256];             /* a longer value is refused by read */
} HcAudioValue;

typedef struct {
    void *context;
    int (*read)(void *context, const char *name, HcAudioValue *value);
    int (*write)(void *context, const char *name, unsigned long data);
    /* Puts back what read gave, whatever its type was. */
    int (*restore)(void *context, const char *name, const HcAudioValue *value);
} HcAudioStore;

/* Part: a write failed, and so did putting back an earlier one. */
enum { HC_AUDIO_OK, HC_AUDIO_FAILED, HC_AUDIO_INVALID, HC_AUDIO_PART };

/* Writes what was asked and nothing else. When one write fails, the values
 * already written are put back as they were. */
static int HcAudioSet(const HcAudioStore *store, const int asked[WK_AUDIO_SETTINGS], const unsigned long values[WK_AUDIO_SETTINGS])
{
    HcAudioValue before[WK_AUDIO_SETTINGS];
    unsigned s;
    int result = HC_AUDIO_FAILED;
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s)
        if (asked[s] && !store->read(store->context, WkAudioSettingName(s), &before[s])) return HC_AUDIO_FAILED;
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s)
        if (asked[s] && !store->write(store->context, WkAudioSettingName(s), values[s])) {
            while (s--)
                if (asked[s] && !store->restore(store->context, WkAudioSettingName(s), &before[s])) result = HC_AUDIO_PART;
            return result;
        }
    return HC_AUDIO_OK;
}

/* What the driver takes a value as at its next start. */
static unsigned long HcAudioTaken(unsigned setting, const HcAudioValue *v, int *invalid)
{
    return WkAudioSettingValue(setting, v->There, (WK_POLICY_U32)v->Type, (WK_POLICY_U32)v->Bytes, (WK_POLICY_U32)v->Data, invalid);
}

#if defined(_WIN32) || defined(WK_AUDREG_FAKE)
static int wkAudioRead(void *context, const char *name, HcAudioValue *v)
{
    DWORD bytes = sizeof(v->Raw), type = 0;
    LONG error;
    memset(v, 0, sizeof(*v));
    error = RegQueryValueExA(*(HKEY *)context, name, NULL, &type, v->Raw, &bytes);
    if (error == ERROR_FILE_NOT_FOUND) return 1;
    if (error != ERROR_SUCCESS) return 0;
    v->There = 1;
    v->Type = type;
    v->Bytes = bytes;
    if (bytes == 4) memcpy(&v->Data, v->Raw, 4);
    return 1;
}

static int wkAudioWrite(void *context, const char *name, unsigned long data)
{
    DWORD value = data;
    return RegSetValueExA(*(HKEY *)context, name, 0, REG_DWORD, (const BYTE *)&value, sizeof(value)) == ERROR_SUCCESS;
}

static int wkAudioRestore(void *context, const char *name, const HcAudioValue *v)
{
    LONG error;
    if (v->There) return RegSetValueExA(*(HKEY *)context, name, 0, v->Type, v->Raw, v->Bytes) == ERROR_SUCCESS;
    error = RegDeleteValueA(*(HKEY *)context, name);
    return error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND;
}

static void wkAudioStore(HcAudioStore *store, HKEY *key)
{
    store->context = key;
    store->read = wkAudioRead;
    store->write = wkAudioWrite;
    store->restore = wkAudioRestore;
}
#endif

#endif
