/* PC timer channel 2 and speaker gate (design record 0063, section 3.11).
 * Included with the backend's interrupt and byte port primitives.
 * The XP SP3 x86 HAL disables the speaker before checking the quotient;
 * even rejection stops a previous tone. Its 16-bit check accepts a zero
 * quotient, which the timer takes as a count of 65536.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WK_PIT_CONTROL 0x43
#define WK_PIT_CHANNEL_2 0x42
#define WK_SPEAKER_PORT 0x61
#define WK_SPEAKER_ENABLE 0x03
#define WK_PIT_CHANNEL_2_SQUARE_WAVE 0xb6
#define WK_XP_BEEP_CLOCK 1193167UL

static BOOLEAN NTAPI wkHalMakeBeep(ULONG frequency)
{
    ULONG token = beepDisable();
    UCHAR speaker = beepRead(WK_SPEAKER_PORT);
    BOOLEAN success = TRUE;

    beepWrite(WK_SPEAKER_PORT, (UCHAR)(speaker & ~WK_SPEAKER_ENABLE));
    if (frequency) {
        ULONG divisor = WK_XP_BEEP_CLOCK / frequency;
        if (divisor > 0xffffUL) {
            success = FALSE;
        } else {
            beepWrite(WK_PIT_CONTROL, WK_PIT_CHANNEL_2_SQUARE_WAVE);
            beepWrite(WK_PIT_CHANNEL_2, (UCHAR)divisor);
            beepWrite(WK_PIT_CHANNEL_2, (UCHAR)(divisor >> 8));
            speaker = beepRead(WK_SPEAKER_PORT);
            beepWrite(WK_SPEAKER_PORT, (UCHAR)(speaker | WK_SPEAKER_ENABLE));
        }
    }
    beepRestore(token);
    return success;
}

