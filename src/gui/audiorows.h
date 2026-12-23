/* Where the controls and lines of the WDM audio settings go, in Setup's page
 * and in Info's (design records 0170, section 14, and 0181, section 10).
 * Pure, for the host test (qa/audiopage_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDIO_ROWS_H
#define WK_AUDIO_ROWS_H

#define WK_AUDIO_QUALITIES 3

/* Heights measured by the caller; a line that is not shown has 0. */
typedef struct {
    int row;                            /* a text line of the system font */
    int box, radio;                     /* a check box, a radio button */
    int volumeUse, mixerUse, qualityUse;
    int note;                           /* the group's first line */
    int hint;                           /* the line below the last radio button */
} WkAudioHeights;

typedef struct {
    int volume, volumeUse, mixer, mixerUse;
    int group, note, radio[WK_AUDIO_QUALITIES], hint, qualityUse;
    int bottom;                         /* the group box ends here */
} WkAudioRows;

/* A group box's title is drawn a few pixels below the box's top (NT 3.1), so
 * the first line in it starts half a line further down than the title's
 * height. */
static void WkAudioPlaceRows(int top, int gap, const WkAudioHeights *h, WkAudioRows *r)
{
    int i;
    r->volume = top; top += h->box;
    r->volumeUse = top; top += h->volumeUse;
    r->mixer = top; top += h->box;
    r->mixerUse = top; top += h->mixerUse + gap;
    r->group = top; top += h->row + (h->row + 1) / 2;
    r->note = top; top += h->note + gap / 2;
    for (i = 0; i < WK_AUDIO_QUALITIES; ++i) { r->radio[i] = top; top += h->radio; }
    r->hint = top; top += h->hint;
    r->qualityUse = top; top += h->qualityUse;
    r->bottom = top + (gap + 1) / 2 + 2;
}

/* The last quality's words are wider than the group on a 640x480 screen, and
 * NT 3.1's buttons have one line. The button takes them up to the bracket;
 * the rest is returned, for the line below it. */
static const char *WkAudioHint(const char *label, char *button, unsigned capacity)
{
    unsigned i = 0;
    while (label[i] && label[i] != '(' && i + 1 < capacity) { button[i] = label[i]; ++i; }
    while (i && button[i - 1] == ' ') --i;
    button[i] = 0;
    while (*label && *label != '(') ++label;
    return label;
}

/* Below the button's words, not below its circle. */
#define WK_AUDIO_HINT_INDENT(row) (((row) + 1) / 2 * 2)

/* Setup's page: its heights, and the space between its parts, less on a
 * 640x480 screen (compact). note and hint are measured. */
static void WkAudioSetupHeights(int row, int note, int hint, WkAudioHeights *h)
{
    h->row = row;
    h->box = row + 4;
    h->radio = row + 2;
    h->volumeUse = h->mixerUse = h->qualityUse = 0;
    h->note = note;
    h->hint = hint;
}

static int WkAudioSetupPad(int row, int compact)
{
    return compact ? (row + 1) / 2 : row;
}

#endif
