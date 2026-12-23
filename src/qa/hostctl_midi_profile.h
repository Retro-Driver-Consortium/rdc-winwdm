/* HOSTCTL's SYSTEM.INI profile mapping for Drivers32 (record 0049).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
static const char midiProfileFile[] = "system.ini";
static const char midiProfileSection[] = "Drivers32";

static int midiProfileRead(void *context, const char *name, char *value, unsigned capacity)
{
    unsigned long count, error;
    (void)context;
    SetLastError(ERROR_SUCCESS);
    count = GetPrivateProfileString(midiProfileSection, name, "", value, capacity, midiProfileFile);
    if (!count) {
        error = GetLastError();
        return error == ERROR_SUCCESS || error == ERROR_FILE_NOT_FOUND;
    }
    if (count < capacity - 1) return 1;
    if (strcmp(name, HC_MIDI_SLOT) && strcmp(name, HC_MIXER_SLOT)) return 0;
    /* A truncated marker is longer than any owned slot name. */
    value[0] = '?';
    value[1] = 0;
    return 1;
}

static int midiProfileWrite(void *context, const char *name, const char *value)
{
    (void)context;
    return WritePrivateProfileString(midiProfileSection, name, value, midiProfileFile);
}
