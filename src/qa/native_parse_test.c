/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../gui/nativeparse.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEADER "RDC WinWDM diagnostic report\r\nFormat=1\r\n"
#define EVENTS "[Event log rings]\r\n"
#define SNAP "[Install/config snapshot]\r\n"

static char input[WK_INFO_REPORT_CAP + 1], out[WK_INFO_FULL_CAP], format[11];

static void expect(const char *text)
{
    assert(strstr(out, text));
}

static WkInfoReport *parse(const char *source, WkInfoParseResult expected)
{
    WkInfoReport *report;
    size_t length = strlen(source);
    if (source != input) memcpy(input, source, length);
    assert(WkInfoParse(input, length, malloc, &report, format) == expected);
    return report;
}

static void parsing(void)
{
    WkInfoReport *r;
    parse("RDC WinWDM diagnostic report \r\nFormat=1\r\n" EVENTS SNAP, WK_INFO_INVALID);
    parse("Format=1\r\n" EVENTS SNAP, WK_INFO_INVALID);
    parse("RDC WinWDM diagnostic report\r\nFormat=1.0\r\n" EVENTS SNAP, WK_INFO_INVALID);
    parse("RDC WinWDM diagnostic report\r\nFormat=12\r\n" EVENTS SNAP, WK_INFO_UNSUPPORTED);
    assert(!strcmp(format, "12"));
    parse(HEADER EVENTS, WK_INFO_INVALID);
    parse(HEADER SNAP EVENTS, WK_INFO_INVALID);
    parse(HEADER EVENTS EVENTS SNAP, WK_INFO_INVALID);
    parse(HEADER EVENTS "bare\n" SNAP, WK_INFO_INVALID);
    parse(HEADER EVENTS "bare\r" SNAP, WK_INFO_INVALID);
    parse(HEADER EVENTS SNAP "nonprintable:\x80\r\n", WK_INFO_INVALID);
    parse(HEADER EVENTS SNAP "WdmKit.Wdm120Supplement=1", WK_INFO_INVALID);
    memcpy(input, HEADER EVENTS SNAP, strlen(HEADER EVENTS SNAP));
    memset(input + strlen(HEADER EVENTS SNAP), 'a', 1300);
    strcpy(input + strlen(HEADER EVENTS SNAP) + 1300, "\r\n");
    parse(input, WK_INFO_INVALID);
    memset(input, 'a', WK_INFO_REPORT_CAP + 1);
    assert(WkInfoParse(input, WK_INFO_REPORT_CAP + 1, malloc, &r, format) == WK_INFO_INVALID);
    strcpy(input, HEADER EVENTS SNAP);
    {
        size_t used = strlen(input);
        while (used + 3 < WK_INFO_REPORT_CAP) {
            memcpy(input + used, "x\r\n", 3);
            used += 3;
        }
        memset(input + used, 'x', WK_INFO_REPORT_CAP - used);
        assert(WkInfoParse(input, WK_INFO_REPORT_CAP, malloc, &r, format) == WK_INFO_INVALID);
    }
    r = parse(HEADER EVENTS SNAP, WK_INFO_VALID);
    WkInfoRelease(r, free);
}

static void views(void)
{
    const char *fixture =
        HEADER "CollectorVersion=1.4\r\nSystemVersion=NT 5.2.3790 x64\r\n\r\n"
        EVENTS "WKW120.Status=not available: not applicable\r\n"
        "WINWDM.LOG.Event.0=oldest\r\nWINWDM.LOG.Event.9=newest\r\nWINWDM.LOG.Count=2\r\n"
        "WINWDM.OLD.Status=not available: source missing\r\n"
        SNAP "WdmKit.Control.WdmMaxLevel=288\r\n"
        "WdmKit.Wdm120Supplement=1\r\nWdmKit.Wdm600Files=1\r\n"
        "WDM.Adoption.1.File=OWN.SYS\r\nWDM.Adoption.1.Binding=current\r\n"
        "WDM.Adoption.1.Version=1.2.3.4\r\n"
        "WDM.Adoption.1.Kmdf=1\r\nWDM.Adoption.1.Framework=own\r\n"
        "WDM.Adoption.2.File=own.sys\r\nWDM.Adoption.2.Binding=current\r\n"
        "WDM.Adoption.3.File=STALE.SYS\r\nWDM.Adoption.3.Binding=stale or pending\r\n"
        "WDM.Adoption.3.Kmdf=1\r\nWDM.Adoption.3.Framework=own\r\n"
        "WDM.Adoption.153.Binding=current\r\n"
        "WDM.Adoption.153.File=WDMAPP.SYS\r\nWDM.Adoption.153.Kmdf=1\r\nWDM.Adoption.153.Framework=microsoft\r\n"
        "KMDF.KitVersion=1.11\r\nKMDF.Ownership=not available: access denied\r\n"
        "KMDF.Route=own\r\nKMDF.Boot.Decision=microsoft\r\nKMDF.PendingRoute=own\r\n"
        "KMDF.Boot.Framework=own\r\nKMDF.Boot.Loader.File=WDFLDR.SYS\r\n"
        "KMDF.Configured.Library.Sha256=abcdef\r\n"
        "WINWDM-SETUP.LOG.Line.2=Setup entry\r\n"
        "WINWDM-SETUP.LOG.Line.3.Fake=IGNORE\r\n"
        "KMDF.Boot.DecisionExtra=IGNORE\r\n";
    WkInfoReport *r = parse(fixture, WK_INFO_VALID);
    unsigned tab;
    WkInfoComponents(r, WK_INFO_NT5, out, sizeof(out));
    expect("The own KMDF framework is installed.");
    expect("The WDM 1.20 supplement is installed.");
    expect("The WDM 6.00 files are installed.");
    for (tab = 0; tab < WK_INFO_VIEWS; ++tab) {
        WkInfoRender(r, WK_INFO_NT5, (WkInfoView)tab, out, sizeof(out));
        expect("Run RDC WinWDM Info as an administrator to see the unavailable details.");
        assert(!strstr(out, "IGNORE"));
        switch (tab) {
        case WK_INFO_SUMMARY:
            expect("Kit version: 1.4");
            expect("Configured levels and components");
            expect("WdmKit.Control.WdmMaxLevel: 1.20");
            expect("Adopted drivers: 2");
            expect("Available log: WINWDM.LOG");
            assert(!strstr(out, "STALE.SYS"));
            break;
        case WK_INFO_DRIVERS:
            expect("OWN.SYS\r\nWDM.Adoption.1: WDM 1.20 driver");
            expect("WDM.Adoption.2: WDM 1.20 driver");
            expect("Version: 1.2.3.4");
            expect("installed, not adopted yet");
            expect("WDMAPP.SYS");
            expect("WDM 1.20 supplement");
            break;
        case WK_INFO_KMDF:
            expect("Used by:\r\nOWN.SYS\r\n");
            expect("KMDF.Ownership: not available: access denied");
            expect("KMDF.Boot.Decision: microsoft");
            expect("KMDF.Boot.Framework: own");
            expect("KMDF.Boot.Loader.File: WDFLDR.SYS");
            expect("KMDF.Configured.Library.Sha256: abcdef");
            expect("Pending route for the next boot: own");
            expect("Microsoft's framework is used");
            assert(!strstr(out, "STALE.SYS") && !strstr(out, "WDMAPP.SYS"));
            break;
        case WK_INFO_LOGS:
            expect("WINWDM.LOG.Event.0: oldest\r\nWINWDM.LOG.Event.9: newest");
            expect("WINWDM.OLD.Status: not available: source missing");
            expect("WINWDM-SETUP.LOG.Line.2: Setup entry");
            expect("Setup logs come from your own %TEMP%");
            break;
        }
    }
    WkInfoRelease(r, free);
}

static void unknownReportRows(void)
{
#define WDM_ROWS "WDM.Adoption.0.File=KEEP.SYS\r\nWDM.Adoption.0.Binding=current\r\n"
    const char *clean = HEADER EVENTS SNAP WDM_ROWS;
    const char *extra = HEADER EVENTS
        "[Unknown section]\r\n"
        "WINWDM.LOG.Event.0=ignored outside its section\r\n"
        SNAP WDM_ROWS
        "WdmKit.Control.Unknown=1\r\n"
        "Unknown.Adoption.0.File=OTHER.SYS\r\n"
        "Unknown.Adoption.0.Binding=current\r\n"
        "Unknown.LOG.Line.19=other entry\r\n";
#undef WDM_ROWS
    char extraInput[2048], extraOut[2048];
    static const WkInfoSystem systems[] = {
        WK_INFO_98FE, WK_INFO_98SE, WK_INFO_ME, WK_INFO_2000, WK_INFO_NT5
    };
    WkInfoReport *r = parse(clean, WK_INFO_VALID), *old;
    unsigned i, tab;

    assert(strlen(extra) < sizeof(extraInput));
    strcpy(extraInput, extra);
    assert(WkInfoParse(extraInput, strlen(extraInput), malloc, &old, format) == WK_INFO_VALID);
    for (i = 0; i < sizeof(systems) / sizeof(systems[0]); ++i) {
        WkInfoComponents(r, systems[i], out, sizeof(out));
        WkInfoComponents(old, systems[i], extraOut, sizeof(extraOut));
        assert(!strcmp(out, extraOut));
        for (tab = 0; tab < WK_INFO_VIEWS; ++tab) {
            WkInfoRender(r, systems[i], (WkInfoView)tab, out, sizeof(out));
            WkInfoRender(old, systems[i], (WkInfoView)tab, extraOut, sizeof(extraOut));
            assert(!strcmp(out, extraOut));
        }
    }
    WkInfoRelease(old, free);
    WkInfoRelease(r, free);
}

static void adoptionAccessDenied(void)
{
    WkInfoReport *r = parse(HEADER EVENTS SNAP "NTServices.Status=not available: access denied\r\n",
                            WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_NT5, WK_INFO_DRIVERS, out, sizeof(out));
    expect("Run RDC WinWDM Info as an administrator to see the unavailable details.");
    WkInfoRelease(r, free);
}

static void kmdfOmissions(void)
{
    WkInfoReport *r = parse(HEADER EVENTS SNAP
                            "WDM.Adoption.0.Binding=current\r\n"
                            "WDM.Adoption.0.File=UNREAD.SYS\r\n"
                            "WDM.Adoption.0.Kmdf=not available: read failed\r\n"
                            "WDM.Adoption.1.Binding=current\r\n"
                            "WDM.Adoption.1.File=NOROUTE.SYS\r\n"
                            "WDM.Adoption.1.Kmdf=1\r\n"
                            "WDM.Adoption.1.Framework=not available: source missing\r\n",
                            WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_NT5, WK_INFO_KMDF, out, sizeof(out));
    expect("Used by:\r\nNone.\r\n");
    expect("UNREAD.SYS: not available: read failed\r\nNOROUTE.SYS: not available: source missing\r\n");
    WkInfoRelease(r, free);
}

static void systems(void)
{
    static const struct {
        int nineX;
        unsigned major, minor, build;
        WkInfoSystem view;
    } cases[] = {
        {1,4,0,950,WK_INFO_OLD}, {1,4,0,1111,WK_INFO_OLD},
        {0,3,10,511,WK_INFO_OLD}, {0,3,50,807,WK_INFO_OLD},
        {0,3,51,1057,WK_INFO_OLD}, {0,4,0,1381,WK_INFO_OLD},
        {1,4,10,1998,WK_INFO_98FE}, {1,4,10,2222,WK_INFO_98SE},
        {1,4,90,3000,WK_INFO_ME}, {0,5,0,2195,WK_INFO_2000},
        {0,5,1,2600,WK_INFO_NT5}, {0,5,2,3790,WK_INFO_NT5}
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        assert(WkInfoChoose(cases[i].nineX, cases[i].major, cases[i].minor, cases[i].build) == cases[i].view);
    assert(WkInfoNineX(WK_INFO_98FE) && WkInfoNineX(WK_INFO_98SE) && WkInfoNineX(WK_INFO_ME));
    assert(!WkInfoNineX(WK_INFO_OLD) && !WkInfoNineX(WK_INFO_2000) && !WkInfoNineX(WK_INFO_NT5));
}

static void firstEdition(void)
{
    WkInfoReport *r = parse(HEADER EVENTS "WKW120.Event.0=ring event\r\n"
                            "WKW120.Status=not available: not installed\r\n"
                            SNAP, WK_INFO_VALID);
    WkInfoComponents(r, WK_INFO_98FE, out, sizeof(out));
    expect("Windows 98 First Edition runs WDM drivers itself. No optional component is installed.");
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_KMDF, out, sizeof(out));
    expect("KMDF framework (optional) was not installed by Setup.");
    assert(!strstr(out, "not offered"));
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_DRIVERS, out, sizeof(out));
    assert(!strcmp(out, "None.\r\n"));
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_LOGS, out, sizeof(out));
    assert(!strstr(out, "ring event"));
    expect("not available: not installed");
    WkInfoRelease(r, free);
    r = parse(HEADER EVENTS "WKW120.Event.0=ring event\r\n" SNAP
              "WdmKit.Wdm120Supplement=1\r\n", WK_INFO_VALID);
    WkInfoComponents(r, WK_INFO_98FE, out, sizeof(out));
    expect("WDM 1.20 supplement is installed");
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_LOGS, out, sizeof(out));
    expect("WKW120.Event.0: ring event");
    WkInfoRelease(r, free);
    /* The own route installed by Setup on First Edition (record 0179). */
    r = parse(HEADER EVENTS SNAP "WdmKit.Wdm120Supplement=1\r\nWdmKit.Wdm600Files=1\r\n"
              "KMDF.Route=own\r\nKMDF.Boot.Decision=own\r\n", WK_INFO_VALID);
    WkInfoComponents(r, WK_INFO_98FE, out, sizeof(out));
    expect("Windows 98 First Edition runs WDM drivers itself.");
    expect("The own KMDF framework is installed.");
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_KMDF, out, sizeof(out));
    assert(!strstr(out, "not offered") && !strstr(out, "was not installed by Setup"));
    expect("KMDF.Route: own");
    WkInfoRelease(r, free);
}

/* Record 0180, section 3.5: on Windows 98 and Me the route is own or off,
 * Microsoft's pair has a line of its own and is never the framework in use
 * nor Setup's installation. */
static void legacyKmdfLines(void)
{
    static const struct {
        const char *legacy, *line;
    } cases[] = {
        {"removable", "Microsoft's KMDF files from an earlier kit are present and not used. "
                      "Setup can remove them and reports the result.\r\n"},
        {"extraction", "An interrupted extraction of Microsoft's KMDF files is pending. "
                       "Setup recovers it and reports the result.\r\n"},
        {"kept", "Microsoft's KMDF files are present and not used. Setup does not remove them.\r\n"},
        {"not available: read failed", "KMDF.Legacy: not available: read failed\r\n"}
    };
    static const WkInfoSystem systems9x[] = {WK_INFO_98FE, WK_INFO_98SE, WK_INFO_ME};
    char text[512];
    WkInfoReport *r;
    unsigned i, j;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        for (j = 0; j < sizeof(systems9x) / sizeof(systems9x[0]); ++j) {
            snprintf(text, sizeof(text), HEADER EVENTS SNAP "KMDF.Ownership=recorded\r\n"
                     "KMDF.Route=off\r\nKMDF.Legacy=%s\r\n", cases[i].legacy);
            r = parse(text, WK_INFO_VALID);
            WkInfoRender(r, systems9x[j], WK_INFO_KMDF, out, sizeof(out));
            expect(cases[i].line);
            expect("KMDF.Route: off");
            assert(!strstr(out, "Microsoft's framework is used") && !strstr(out, "installed by Setup"));
            WkInfoRelease(r, free);
        }
    }
    /* Each line only for its own value: a removable pair says nothing of an
     * extraction, and a kept one nothing of Setup removing it. */
    r = parse(HEADER EVENTS SNAP "KMDF.Route=off\r\nKMDF.Legacy=removable\r\n", WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_98SE, WK_INFO_KMDF, out, sizeof(out));
    assert(!strstr(out, "extraction") && !strstr(out, "does not remove"));
    WkInfoRelease(r, free);
    r = parse(HEADER EVENTS SNAP "KMDF.Route=off\r\nKMDF.Legacy=kept\r\n", WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_ME, WK_INFO_KMDF, out, sizeof(out));
    assert(!strstr(out, "Setup can remove") && !strstr(out, "Setup recovers"));
    WkInfoRelease(r, free);
    /* A report with a Microsoft route and recorded ownership (an earlier
     * collector) still says neither on 98 and Me. */
    r = parse(HEADER EVENTS SNAP "KMDF.Ownership=recorded\r\nKMDF.Route=microsoft\r\n", WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_98SE, WK_INFO_KMDF, out, sizeof(out));
    assert(!strstr(out, "Microsoft's framework is used") && !strstr(out, "installed by Setup"));
    WkInfoRender(r, WK_INFO_NT5, WK_INFO_KMDF, out, sizeof(out));
    expect("Microsoft's framework is used");
    expect("KMDF ownership: installed by Setup");
    WkInfoRelease(r, free);
    /* No legacy line when there is nothing of the pair. */
    r = parse(HEADER EVENTS SNAP "KMDF.Route=off\r\n", WK_INFO_VALID);
    WkInfoRender(r, WK_INFO_98FE, WK_INFO_KMDF, out, sizeof(out));
    assert(!strstr(out, "Microsoft's KMDF files"));
    WkInfoRelease(r, free);
}

static void cap(void)
{
    static const char notice[] = "For the full report, run HOSTCTL log collect REPORT.TXT.\r\n\r\n";
    static const char *const oldest[] = {
        "summary-entry-0000", "DRIVER0000.SYS",
        "kmdf-entry-0000", "start-of-log-entry-0000"
    };
    char *p = input;
    WkInfoReport *r;
    unsigned i;
    p += sprintf(p, HEADER EVENTS);
    for (i = 0; i < 1200; ++i)
        p += sprintf(p, "WINWDM.LOG.Event.%u=start-of-log-entry-%04u-end-of-log-entry\r\n", i, i);
    p += sprintf(p, SNAP);
    for (i = 0; i < 1200; ++i) {
        p += sprintf(p, "WdmKit.Control.WdmMaxLevel=summary-entry-%04u-for-the-display-limit-fixture\r\n", i);
        p += sprintf(p, "WDM.Adoption.%u.File=DRIVER%04u.SYS\r\nWDM.Adoption.%u.Binding=stale or pending\r\n", i, i, i);
        p += sprintf(p, "KMDF.Boot.Decision=kmdf-entry-%04u-for-the-display-limit-fixture\r\n", i);
    }
    assert((size_t)(p - input) < WK_INFO_REPORT_CAP);
    r = parse(input, WK_INFO_VALID);
    for (i = 0; i < WK_INFO_VIEWS; ++i) {
        const char *q;
        WkInfoRender(r, WK_INFO_ME, (WkInfoView)i, out, 3 * WK_INFO_9X_CAP);
        assert(strlen(out) < WK_INFO_9X_CAP);
        assert(!strncmp(out, notice, sizeof(notice) - 1));
        expect("1199");
        assert(!strstr(out, oldest[i]));
        for (q = out; *q; ++q)
            if (*q == '\n') assert(q != out && q[-1] == '\r');
    }
    WkInfoRender(r, WK_INFO_2000, WK_INFO_LOGS, out, sizeof(out));
    expect("start-of-log-entry-0000-end-of-log-entry");
    expect("start-of-log-entry-1199-end-of-log-entry");
    WkInfoRelease(r, free);
}

int main(void)
{
    parsing();
    views();
    unknownReportRows();
    adoptionAccessDenied();
    kmdfOmissions();
    systems();
    firstEdition();
    legacyKmdfLines();
    cap();
    puts("native Info report tests passed");
    return 0;
}
