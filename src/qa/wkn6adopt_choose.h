/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef WK_N6_ADOPT_CHOOSE_H
#define WK_N6_ADOPT_CHOOSE_H

#define WK_N6_STACK_TOP_MIN 0x10U
#define WK_N6_VERSION_ROOM_MIN 0x0400U
/* About 1.5 times the deepest measured step (13584 bytes). */
#define WK_N6_CALLER_ROOM_MIN 0x5000U

static int wkN6CallerHasRoom(unsigned short entry, unsigned short top, unsigned minimum)
{
    return top >= WK_N6_STACK_TOP_MIN && top < entry &&
        (unsigned)(entry - top) >= minimum;
}

static int wkN6ChooseCallerStack(int registryOk, int isMeString, unsigned short getVersionHiword)
{
    return registryOk ? isMeString != 0 : getVersionHiword == 0x0800U;
}

/* A Network control panel commit sends NDI_INSTALL for an installed
 * adapter with no selected driver (record 0135). The class key keeps an
 * adoption across it when NTMPDriver and DeviceVxDs both name the same
 * private stub: WK6RNNNN.SYS (NDIS 6) or WK51NNNN.SYS (NDIS 5). */
static int wkN6Lower(int ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

static int wkN6SameText(const char *a, const char *b)
{
    while (*a && wkN6Lower(*a) == wkN6Lower(*b)) ++a, ++b;
    return !*a && !*b;
}

static int wkN6PrivateStub(const char *leaf)
{
    unsigned i;
    if (wkN6Lower(leaf[0]) != 'w' || wkN6Lower(leaf[1]) != 'k') return 0;
    if ((leaf[2] != '6' || wkN6Lower(leaf[3]) != 'r') && (leaf[2] != '5' || leaf[3] != '1')) return 0;
    for (i = 4; i < 8; ++i)
        if (leaf[i] < '0' || leaf[i] > '9') return 0;
    return wkN6SameText(leaf + 8, ".sys");
}

/* A binding value the removal shortcut may leave to the default: a plain
 * SYS leaf as HOSTCTL's hcNetImage reads one (letters, digits, '-', '_'
 * and single inner dots, ending ".sys"), that is neither a private stub
 * nor a private template (WKN6R.SYS, WKN51R.SYS). */
static int wkN6PlainImage(const char *name)
{
    unsigned i, n = 0;
    while (name[n]) ++n;
    if (n < 5 || n > 255 || !wkN6SameText(name + n - 4, ".sys")) return 0;
    for (i = 0; i < n; ++i) {
        int c = wkN6Lower(name[i]);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') continue;
        if (c != '.' || !i || name[i - 1] == '.') return 0;
    }
    return !wkN6PrivateStub(name) && !wkN6SameText(name, "wkn6r.sys") && !wkN6SameText(name, "wkn51r.sys");
}

/* The class-key check of the hook (wkn6adopt16.c keyState). */
enum { WK_N6_KEY_UNKNOWN = -1, WK_N6_KEY_CLEAN, WK_N6_KEY_ADOPTED };

/* A state value's read: absent (2) is clean; read, or longer than the
 * buffer (234), is an adoption's; any other error is unknown. */
static int wkN6ValueState(unsigned long rc)
{
    return rc == 2 ? WK_N6_KEY_CLEAN : rc == 0 || rc == 234 ? WK_N6_KEY_ADOPTED : WK_N6_KEY_UNKNOWN;
}

/* Fold one check into the key's state: an adoption wins over an unknown,
 * an unknown over clean. */
static int wkN6KeyFold(int state, int found)
{
    if (state == WK_N6_KEY_ADOPTED || found == WK_N6_KEY_ADOPTED) return WK_N6_KEY_ADOPTED;
    return state == WK_N6_KEY_UNKNOWN || found == WK_N6_KEY_UNKNOWN ? WK_N6_KEY_UNKNOWN : WK_N6_KEY_CLEAN;
}

/* The helper's in-place decision (wkn6adopt32.c wkN6InPlace). KNOWN: the
 * TIB bounds hold ESP and ROOM is the free stack; NEED the deep chain's
 * need. IMAGE: the process image was read; RUNDLL and MSGSRV name it. */
static int wkN6InPlaceChoice(int known, unsigned long room, unsigned long need, int image,
                             int rundll, int msgsrv)
{
    if (known && room < need) return 0;
    if (!image) return 0;
    return msgsrv || (known && !rundll);
}

static int wkN6AdoptedBinding(const char *driver, const char *vxds)
{
    return wkN6PrivateStub(driver) && wkN6SameText(driver, vxds);
}

/* The adoption is still this key's: its scheme's cleanup record is
 * present and, on a device with an Enum identity (KNOWN), the Driver link
 * names the stub's Net number (DIGITS, NULL when it does not link to a
 * Net key). Without an identity the HNDI's own class key is trusted. */
static int wkN6KeepOwned(const char *driver, const char *vxds, int record, int known, const char *digits)
{
    unsigned i;
    if (!wkN6AdoptedBinding(driver, vxds) || !record) return 0;
    if (!known) return 1;
    if (!digits) return 0;
    for (i = 0; i < 4; ++i)
        if (driver[4 + i] != digits[i]) return 0;
    return 1;
}

/* After the default reinstall: 1 when a kept value must be written back. */
static int wkN6KeepValue(int readOk, const char *saved, const char *now)
{
    return !readOk || !wkN6SameText(saved, now);
}

#ifdef WK_N6_STACKPROBE
#define WK_N6_PROBE_MARGIN 64U

static unsigned short wkN6ProbeBound(unsigned short entry, unsigned short caller,
                                      unsigned short top, unsigned short bottom,
                                      unsigned short limit)
{
    /* The Me install thunk can leave pStackBot unset. */
    if (!bottom) bottom = limit;
    if (top < WK_N6_STACK_TOP_MIN || top >= entry ||
        (unsigned)(entry - top) <= WK_N6_PROBE_MARGIN || entry >= caller ||
        caller > bottom || bottom > limit) return 0;
    return bottom;
}
#endif

#endif
