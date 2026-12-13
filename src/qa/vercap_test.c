/* Host test of the maximum reported level (design record 0006, section 13):
 * src/include/wkvercap.h, the pure part the driver host, the VMM backend
 * and WKNDIS.SYS share. The cap names a level of its kind; it only lowers
 * what a host reports, never raises it above what is implemented; a value
 * that is no level, or above what is implemented, is ignored and said so.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../include/wkvercap.h"

static int failures, checks;

#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static void testLevels(void)
{
    CHECK(WkVerCapIsLevel(WKVC_WDM, 0x100) && WkVerCapIsLevel(WKVC_WDM, 0x110) && WkVerCapIsLevel(WKVC_WDM, 0x120));
    CHECK(!WkVerCapIsLevel(WKVC_WDM, 0) && WkVerCapIsLevel(WKVC_WDM, 0x105) && !WkVerCapIsLevel(WKVC_WDM, 0x130));
    CHECK(!WkVerCapIsLevel(WKVC_WDM, 0x500) && WkVerCapIsLevel(WKVC_WDM, 0x600) && !WkVerCapIsLevel(WKVC_WDM, 0x1100));
    CHECK(WkVerCapIsLevel(WKVC_NDIS, 0x500) && WkVerCapIsLevel(WKVC_NDIS, 0x501));
    /* Nothing is below the NDIS host's 5.0: NDIS 4.0 and 3.0 are no cap. */
    CHECK(!WkVerCapIsLevel(WKVC_NDIS, 0x400) && !WkVerCapIsLevel(WKVC_NDIS, 0x300) && !WkVerCapIsLevel(WKVC_NDIS, 0x502));
    CHECK(!WkVerCapIsLevel(WKVC_NDIS, 0x100) && !WkVerCapIsLevel(WKVC_NDIS, 0x110));
    CHECK(!strcmp(WkVerCapName(WKVC_WDM, 0x100), "1.0") && !strcmp(WkVerCapName(WKVC_WDM, 0x110), "1.10"));
    CHECK(!strcmp(WkVerCapName(WKVC_WDM, 0x120), "1.20") && !strcmp(WkVerCapName(WKVC_WDM, 0x105), "1.05"));
    CHECK(!strcmp(WkVerCapName(WKVC_NDIS, 0x500), "5.0") && !strcmp(WkVerCapName(WKVC_NDIS, 0x501), "5.1"));
    CHECK(!strcmp(WkVerCapName(WKVC_NDIS, 0x400), "?"));
    CHECK(!strcmp(WkVerCapName(WKVC_WDM, 0x600), "6.00"));
    CHECK(WkVerCapNdis6Level(0x600) == 0x600 && WkVerCapNdis6Level(0x601) == 0x601);
    CHECK(WkVerCapNdis6Level(0x614) == 0x614 && !strcmp(WkVerCapName(WKVC_NDIS, 0x614), "6.20"));
    CHECK(!WkVerCapNdis6Level(0x501) && !WkVerCapNdis6Level(0x615) && !WkVerCapNdis6Level(0x60014));
    CHECK(WkVerCapNdisApi(0x614) == 0x00060014);
}

static unsigned long parse(unsigned kind, const char *text, int *ok)
{
    unsigned long v = 0xdeadUL;
    *ok = WkVerCapParseText(kind, text, &v);
    if (!*ok && v != 0xdeadUL) *ok = -1;       /* a failed parse must not touch the value */
    return v;
}

static void testText(void)
{
    int ok;
    CHECK(parse(WKVC_WDM, "1.0", &ok) == 0x100 && ok == 1);
    CHECK(parse(WKVC_WDM, "1.10", &ok) == 0x110 && ok == 1);
    CHECK(parse(WKVC_WDM, "1.20", &ok) == 0x120 && ok == 1);
    CHECK(parse(WKVC_WDM, "  1.10 \t", &ok) == 0x110 && ok == 1);
    CHECK(parse(WKVC_WDM, "0x110", &ok) == 0x110 && ok == 1);
    CHECK(parse(WKVC_WDM, "0X100", &ok) == 0x100 && ok == 1);
    CHECK(parse(WKVC_WDM, " 0x120 ", &ok) == 0x120 && ok == 1);
    CHECK(parse(WKVC_NDIS, "5.0", &ok) == 0x500 && ok == 1);
    CHECK(parse(WKVC_NDIS, "5.1", &ok) == 0x501 && ok == 1);
    CHECK(parse(WKVC_NDIS, "0x501", &ok) == 0x501 && ok == 1);
    CHECK(parse(WKVC_NDIS, "6.20", &ok) == 0x614 && ok == 1);
    CHECK(parse(WKVC_NDIS, "0x614", &ok) == 0x614 && ok == 1);
    parse(WKVC_NDIS, "6.21", &ok); CHECK(ok == 0);
    /* What is not a level of the kind. */
    parse(WKVC_WDM, "", &ok);              CHECK(ok == 0);
    parse(WKVC_WDM, "   ", &ok);           CHECK(ok == 0);
    parse(WKVC_WDM, "1.1", &ok);           CHECK(ok == 0);
    CHECK(parse(WKVC_WDM, "1.00", &ok) == 0x100 && ok == 1);
    CHECK(parse(WKVC_WDM, "1.05", &ok) == 0x105 && ok == 1);
    parse(WKVC_WDM, "1.000", &ok);         CHECK(ok == 0);
    parse(WKVC_WDM, "1.10x", &ok);         CHECK(ok == 0);
    parse(WKVC_WDM, "1.10 1.0", &ok);      CHECK(ok == 0);
    parse(WKVC_WDM, "2.0", &ok);           CHECK(ok == 0);
    CHECK(parse(WKVC_WDM, "6.00", &ok) == 0x600 && ok == 1);
    CHECK(parse(WKVC_WDM, "0x600", &ok) == 0x600 && ok == 1);
    parse(WKVC_WDM, "6.0", &ok);           CHECK(ok == 0);
    parse(WKVC_WDM, "5.0", &ok);           CHECK(ok == 0);
    parse(WKVC_WDM, "0x", &ok);            CHECK(ok == 0);
    CHECK(parse(WKVC_WDM, "0x105", &ok) == 0x105 && ok == 1);
    parse(WKVC_WDM, "0x110z", &ok);        CHECK(ok == 0);
    parse(WKVC_WDM, "0x00000000110", &ok); CHECK(ok == 0);
    parse(WKVC_WDM, "0x000000110", &ok);   CHECK(ok == 0);   /* more than 8 digits, even with a level in them */
    parse(WKVC_WDM, "0x100000110", &ok);   CHECK(ok == 0);   /* 9 digits: no wrap to 0x110 */
    parse(WKVC_WDM, "272", &ok);           CHECK(ok == 0);
    parse(WKVC_NDIS, "1.10", &ok);         CHECK(ok == 0);
    parse(WKVC_NDIS, "4.0", &ok);          CHECK(ok == 0);
    parse(WKVC_NDIS, "3.0", &ok);          CHECK(ok == 0);
    parse(WKVC_NDIS, "5.2", &ok);          CHECK(ok == 0);
    parse(WKVC_NDIS, "0x400", &ok);        CHECK(ok == 0);
    CHECK(!WkVerCapParseText(WKVC_WDM, NULL, (unsigned long[1]){ 0 }));
}

static void testApply(void)
{
    unsigned notes;
    /* No setting: what is implemented. */
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 0, 0, &notes) == 0x110 && notes == 0);
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 0, 0x100, &notes) == 0x110 && notes == 0);
    /* Lower: in force. */
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x100, &notes) == 0x100 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapApply(WKVC_WDM, 0x120, 1, 0x110, &notes) == 0x110 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapApply(WKVC_WDM, 0x120, 1, 0x100, &notes) == 0x100 && notes == WKVC_NOTE_LOWERED);
    /* The same level: nothing to say. */
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x110, &notes) == 0x110 && notes == 0);
    CHECK(WkVerCapApply(WKVC_WDM, 0x100, 1, 0x100, &notes) == 0x100 && notes == 0);
    /* Never raised: above what is implemented is ignored and noted. */
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x120, &notes) == 0x110 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapApply(WKVC_WDM, 0x100, 1, 0x110, &notes) == 0x100 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapApply(WKVC_WDM, 0x100, 1, 0x120, &notes) == 0x100 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x105, &notes) == 0x105 && notes == WKVC_NOTE_LOWERED);
    /* Not a level: ignored and noted, whatever its size. */
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0, &notes) == 0x110 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0xffffffffUL, &notes) == 0x110 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x500, &notes) == 0x110 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapApply(WKVC_WDM, 0x110, 1, 0x10110, &notes) == 0x110 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    /* NDIS: 5.1 implemented, capped at 5.0; 5.0 implemented, 5.1 asked; below 5.0 is no level. */
    CHECK(WkVerCapApply(WKVC_NDIS, 0x501, 1, 0x500, &notes) == 0x500 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapApply(WKVC_NDIS, 0x501, 1, 0x501, &notes) == 0x501 && notes == 0);
    CHECK(WkVerCapApply(WKVC_NDIS, 0x500, 1, 0x501, &notes) == 0x500 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapApply(WKVC_NDIS, 0x500, 1, 0x500, &notes) == 0x500 && notes == 0);
    CHECK(WkVerCapApply(WKVC_NDIS, 0x500, 1, 0x400, &notes) == 0x500 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapApply(WKVC_NDIS, 0x501, 1, 0x110, &notes) == 0x501 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    /* The result is never above what is implemented, for any value. */
    {
        unsigned long v;
        unsigned kind, implemented;
        for (kind = 0; kind < 2; ++kind)
            for (implemented = kind ? 0x500u : 0x100u; implemented <= (kind ? 0x501u : 0x600u); ++implemented) {
                if (!WkVerCapIsLevel(kind, implemented)) continue;
                for (v = 0; v < 0x2000; ++v) CHECK(WkVerCapApply(kind, implemented, 1, v, &notes) <= implemented);
            }
    }
}

static void testFromText(void)
{
    unsigned notes;
    CHECK(WkVerCapFromText(WKVC_WDM, 0x600, "1.20", &notes) == 0x120 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x120, "6.00", &notes) == 0x120 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, NULL, &notes) == 0x100 && notes == 0);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x110, "1.0", &notes) == 0x100 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, "1.0", &notes) == 0x100 && notes == 0);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, "1.10", &notes) == 0x100 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, "0x120", &notes) == 0x100 && notes == WKVC_NOTE_ABOVE);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, "banana", &notes) == 0x100 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapFromText(WKVC_WDM, 0x100, "", &notes) == 0x100 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapFromText(WKVC_NDIS, 0x501, "5.0", &notes) == 0x500 && notes == WKVC_NOTE_LOWERED);
    CHECK(WkVerCapFromText(WKVC_NDIS, 0x501, "4.0", &notes) == 0x501 && notes == WKVC_NOTE_NOT_UNDERSTOOD);
}

static void testApi(void)
{
    /* NdisGetVersion answers major in the high word, minor in the low. */
    CHECK(WkVerCapNdisApi(0x500) == 0x00050000UL && WkVerCapNdisApi(0x501) == 0x00050001UL);
    CHECK(WkVerCapNdisApi(0x400) == 0x00040000UL && WkVerCapNdisApi(0x300) == 0x00030000UL);
}

static void testAllows(void)
{
    /* A miniport registers major.minor; one above what is reported is refused. */
    CHECK(WkVerCapAllows(5, 0, 0x500) && WkVerCapAllows(5, 0, 0x501));
    CHECK(!WkVerCapAllows(5, 1, 0x500) && WkVerCapAllows(5, 1, 0x501));
    CHECK(WkVerCapAllows(4, 0, 0x500) && WkVerCapAllows(3, 0, 0x500));
    CHECK(!WkVerCapAllows(6, 0, 0x501) && !WkVerCapAllows(5, 2, 0x501));
    /* WDM: IoIsWdmVersionAvailable's (1, 0x10) against 1.0. */
    CHECK(WkVerCapAllows(1, 0, 0x100) && !WkVerCapAllows(1, 0x10, 0x100) && WkVerCapAllows(1, 0x10, 0x110));
    CHECK(!WkVerCapAllows(1, 0x20, 0x110) && WkVerCapAllows(0, 0xff, 0x100));
}


static void testOptIn(void)
{
    unsigned n;
    CHECK(!WkVerCapOptIn(0, 0, 0, 1, &n) && !n);
    CHECK(!WkVerCapOptIn(1, 4, 4, 0, &n) && !n);
    /* The v1.3 Boolean: 1 is on (the value 1, not a level), 2 is not understood. */
    CHECK(WkVerCapOptIn(1, 4, 4, 1, &n) == 1 && !n);
    CHECK(!WkVerCapOptIn(1, 4, 4, 2, &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptIn(1, 4, 4, 3, &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptIn(1, 1, 4, 1, &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptIn(1, 4, 3, 1, &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptIn(1, 4, 8, 1, &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapOptInText("on") == 1 && WkVerCapOptInText("off") == 0);
    CHECK(WkVerCapOptInText(0) == -1 && WkVerCapOptInText("") == -1);
    CHECK(WkVerCapOptInText("1") == -1 && WkVerCapOptInText("onward") == -1);
    CHECK(WkVerCapOptInText("OFF") == -1 && WkVerCapOptInText(" on") == -1);
}

static void testOptInLevel(void)
{
    unsigned n;
    CHECK(WkVerCapOptInLevel(0, 4, 4, 2, &n) == 0 && !n);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 0, &n) == 0 && !n);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 1, &n) == 0x120u && !n);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 2, &n) == 0x600u && !n);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 3, &n) == 0 && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapOptInLevel(1, 1, 4, 2, &n) == 0 && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapOptInLevel(1, 4, 3, 2, &n) == 0 && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WkVerCapOptInLevel(1, 4, 8, 2, &n) == 0 && n == WKVC_NOTE_NOT_UNDERSTOOD);
    /* 6.00 is in the shared set (Windows 95's ceiling); the NT host keeps its
     * WdmMaxLevel set apart (htree_test, hostctl_test). */
    CHECK(WkVerCapIsLevel(WKVC_WDM, 0x600u));
    CHECK(WkVerCapAllows(6, 0, 0x600u) && !WkVerCapAllows(6, 1, 0x600u));
}

static void testOptInIni(void)
{
    unsigned n;
    /* Missing is the default, no note; the digits alone opt in or keep it off. */
    CHECK(!WkVerCapOptInIni(0, &n) && !n);
    CHECK(WkVerCapOptInIni("1", &n) == 1 && !n);
    CHECK(!WkVerCapOptInIni("0", &n) && !n);
    /* Any other text is 0, said so: HOSTCTL's words are not the profile's forms. */
    CHECK(!WkVerCapOptInIni("", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("2", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("3", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("10", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("on", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("off", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni(" 1", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIni("1 ", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
}

/* The Windows 95 reader with the 6.00 choice (record 0083, section 4). */
static void testOptInIniLevel(void)
{
    unsigned n;
    CHECK(!WkVerCapOptInIniLevel(0, &n) && !n);
    CHECK(!WkVerCapOptInIniLevel("0", &n) && !n);
    CHECK(WkVerCapOptInIniLevel("1", &n) == 0x120 && !n);
    CHECK(WkVerCapOptInIniLevel("2", &n) == 0x600 && !n);
    CHECK(!WkVerCapOptInIniLevel("", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIniLevel("3", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIniLevel("10", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIniLevel("on", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIniLevel(" 2", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(!WkVerCapOptInIniLevel("2 ", &n) && n == WKVC_NOTE_NOT_UNDERSTOOD);
}

int main(void)
{
    testOptIn();
    testOptInLevel();
    testOptInIni();
    testOptInIniLevel();
    testLevels();
    testText();
    testApply();
    testFromText();
    testApi();
    testAllows();
    if (failures) { printf("vercap: %d failure(s)\n", failures); return 1; }
    printf("Maximum reported level: %d checks of the levels of each kind, the text forms, the cap that only\n"
           "lowers (never raises, ignores what is no level or is above what is implemented) and the version test passed.\n", checks);
    return 0;
}
