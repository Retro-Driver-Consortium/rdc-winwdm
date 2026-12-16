/* The driver host and VMM backend share these WDM level checks so a cap
 * can only lower the level reported by a host. The caller logs rejected
 * settings. A level encodes the major and minor versions in the high and
 * low bytes respectively.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKVERCAP_H
#define WINWDM_WKVERCAP_H

#define WKVC_WDM  0u

/* What was made of a setting (flags). */
#define WKVC_NOTE_NOT_UNDERSTOOD 1u    /* not a level of its kind: ignored */
#define WKVC_NOTE_ABOVE          2u    /* a level above what is implemented: ignored */
#define WKVC_NOTE_LOWERED        4u    /* in force, below what is implemented */

/* Whether value is one of the levels a cap can name for kind. */
static __inline int WkVerCapIsLevel(unsigned kind, unsigned long value)
{
    return kind == WKVC_WDM && (value == 0x100UL || value == 0x105UL || value == 0x110UL ||
        value == 0x120UL || value == 0x600UL);
}

/* The level as text, "1.10" and so on; "?" for a value that is no level. */
static __inline const char *WkVerCapName(unsigned kind, unsigned long level)
{
    if (!WkVerCapIsLevel(kind, level)) return "?";
    return level == 0x100UL ? "1.0" : level == 0x105UL ? "1.05" : level == 0x110UL ? "1.10" :
        level == 0x120UL ? "1.20" : "6.00";
}

/* Accept the displayed WDM level or its hexadecimal registry value. */
static __inline int WkVerCapParseText(unsigned kind, const char *text, unsigned long *value)
{
    unsigned long v = 0, candidate;
    unsigned digits = 0, i;
    if (!text) return 0;
    while (*text == ' ' || *text == '\t') ++text;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text += 2;
        while (digits < 9) {
            char c = text[digits];
            unsigned d;
            if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a') + 10u;
            else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A') + 10u;
            else break;
            v = (v << 4) | d;
            ++digits;
        }
        if (!digits || digits > 8) return 0;
        for (i = digits; text[i] == ' ' || text[i] == '\t'; ++i) ;
        if (text[i]) return 0;
    } else {
        for (candidate = 0x100UL; candidate <= 0x600UL;
             candidate = candidate == 0x120UL ? 0x600UL : candidate + 1) {
            const char *name, *p = text;
            if (!WkVerCapIsLevel(kind, candidate)) continue;
            for (name = WkVerCapName(kind, candidate); *name && *p == *name; ++name, ++p) ;
            if (*name) continue;
            if (candidate == 0x100UL && *p == '0') ++p;
            while (*p == ' ' || *p == '\t') ++p;
            if (*p) continue;
            v = candidate;
            digits = 1;
            break;
        }
        if (!digits) return 0;
    }
    if (!WkVerCapIsLevel(kind, v)) return 0;
    *value = v;
    return 1;
}

/* What a host reports with the setting in force: implemented, the highest
 * level it implements, lowered to the setting when there is one, valid and
 * below it. have says the setting is there; value is its number (a registry
 * DWORD, or WkVerCapParseText's result, with parsed 0 for a text that was
 * not a level, as WkVerCapFromText gives it). *notes says what was made of
 * it. A setting that is not a level, or above implemented, changes nothing:
 * a level is reported only once implemented. */
static __inline unsigned WkVerCapApply(unsigned kind, unsigned implemented, int have, unsigned long value,
    unsigned *notes)
{
    *notes = 0;
    if (!have) return implemented;
    if (!WkVerCapIsLevel(kind, value)) { *notes = WKVC_NOTE_NOT_UNDERSTOOD; return implemented; }
    if (value > implemented) { *notes = WKVC_NOTE_ABOVE; return implemented; }
    if (value < implemented) { *notes = WKVC_NOTE_LOWERED; return (unsigned)value; }
    return implemented;
}

/* The same for a SYSTEM.INI text: text NULL is no setting. */
static __inline unsigned WkVerCapFromText(unsigned kind, unsigned implemented, const char *text, unsigned *notes)
{
    unsigned long value = 0;
    int ok;
    if (!text) { *notes = 0; return implemented; }
    ok = WkVerCapParseText(kind, text, &value);
    return WkVerCapApply(kind, implemented, 1, ok ? value : 0UL, notes);
}

/* Whether a version asked for, major.minor, is within what is reported. */
static __inline int WkVerCapAllows(unsigned major, unsigned minor, unsigned reported)
{
    return (major << 8 | (minor & 0xffu)) <= reported;
}

/* The registry DWORD forms: 0 (or missing) is the default, 1 is 1.20 and,
 * where the reader offers it, 2 is 6.00 (record 0083, section 4). */
static __inline int WkVerCapOptInValue(unsigned long value)
{
    return value == 2 ? 0x600 : value == 1 ? 0x120 : 0;
}

static __inline int WkVerCapOptInRegistry(int found, unsigned long type, unsigned long bytes,
    unsigned long value, unsigned long maximum, unsigned *notes)
{
    *notes = 0;
    if (!found) return 0;
    if (type != 4 || bytes != 4 || value > maximum) {
        *notes = WKVC_NOTE_NOT_UNDERSTOOD;
        return 0;
    }
    return WkVerCapOptInValue(value);
}

/* WdmApproximate (record 0040, 5.2): only DWORD 0 and 1 are understood.
 * Missing is the default; malformed values are ignored with a note. */
static __inline int WkVerCapOptIn(int found, unsigned long type, unsigned long bytes,
    unsigned long value, unsigned *notes)
{
    return WkVerCapOptInRegistry(found, type, bytes, value, 1, notes) != 0;
}

/* WDMHOST offers two opt-in levels with the same DWORD validation. */
static __inline unsigned WkVerCapOptInLevel(int found, unsigned long type, unsigned long bytes,
    unsigned long value, unsigned *notes)
{
    if (found && type == 4 && bytes == 4 && value == 2) {
        *notes = 0;
        return 0x600u;
    }
    return WkVerCapOptIn(found, type, bytes, value, notes) ? 0x120u : 0;
}

/* WdmApproximate in SYSTEM.INI (record 0042, section 3.1): the text "1"
 * opts in, no entry and "0" are the default, any other text is ignored
 * with a note. Unlike WkVerCapOptInText (HOSTCTL's on and off), it takes
 * the profile's own forms, the digits alone. */
static __inline int WkVerCapOptInIni(const char *text, unsigned *notes)
{
    *notes = 0;
    if (!text) return 0;
    if (text[0] == '1' && !text[1]) return 1;
    if (text[0] == '0' && !text[1]) return 0;
    *notes = WKVC_NOTE_NOT_UNDERSTOOD;
    return 0;
}

/* The Windows 95 SYSTEM.INI reader with the 6.00 choice (record 0083,
 * section 4): "0", "1" or "2" give 0, 0x120 or 0x600; any other text is
 * ignored with a note. */
static __inline int WkVerCapOptInIniLevel(const char *text, unsigned *notes)
{
    *notes = 0;
    if (!text) return 0;
    if (text[0] >= '0' && text[0] <= '2' && !text[1])
        return WkVerCapOptInValue((unsigned long)(text[0] - '0'));
    *notes = WKVC_NOTE_NOT_UNDERSTOOD;
    return 0;
}

/* HOSTCTL's strict argument form: -1 is invalid, 0 off, 1 on. */
static __inline int WkVerCapOptInText(const char *text)
{
    if (!text) return -1;
    if (text[0] == 'o' && text[1] == 'n' && !text[2]) return 1;
    if (text[0] == 'o' && text[1] == 'f' && text[2] == 'f' && !text[3]) return 0;
    return -1;
}

#endif
