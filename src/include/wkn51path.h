/* The 9x adoption command and stub agree on a DOS companion leaf.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK51_PATH_H
#define WK51_PATH_H

static int WkN51DosCompanion(const char *name, unsigned length)
{
    unsigned i, stem;
    if (length < 5 || length > 12) return 0;
    stem = length - 4;
    if (name[stem] != '.' || (name[stem + 1] | 32) != 's' ||
        (name[stem + 2] | 32) != 'y' || (name[stem + 3] | 32) != 's') return 0;
    for (i = 0; i < stem; ++i) {
        int c = name[i], lower = c | 32;
        if ((lower < 'a' || lower > 'z') && (c < '0' || c > '9') &&
            c != '_' && c != '-' && c != '~') return 0;
    }
    return 1;
}

#endif
