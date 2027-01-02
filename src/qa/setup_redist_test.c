/* gui/setup_redist.h: every Windows by every request by every state, against
 * the rules of design record 0220 written down a second time.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "../gui/setup_redist.h"

#define V(a, b) WK_RD_KIT_NUMBER(a, b, 0, 0)
#define OWN V(1, 11)            /* 1.11.0.0 */
static unsigned long checks;
static int failures;
#define CHECK(c) do { ++checks; if (!(c) && ++failures < 20) printf("FAIL %d: %s (%s)\n", __LINE__, #c, context); } while (0)
static char context[300];

static void versions(void)
{
    static const struct { const char *text; unsigned version; } rows[] = {
        { "1.9", V(1, 9) }, { "1.10", V(1, 10) }, { "1.5", V(1, 5) }, { "2.0", 0 }, { "1.11", 0 }, { "0.9", V(0, 9) }, { "1.10.0.0", V(1, 10) }, { "1.4", V(1, 4) },
        { "1.11.0.0", OWN }, { "1.11.0.1", OWN + 1 }, { "1.11.1.0", OWN + 256 }, { "1.255.255.255", 0x1ffffffu },
        { "1.11.0", 0 }, { "1.11.0.", 0 }, { "1.11.0.0.0", 0 }, { "1.11.0.256", 0 }, { "1.11.0.0a", 0 }, { "1.11..0", 0 },
        { "", 0 }, { "1", 0 }, { "1.", 0 }, { ".5", 0 }, { "1.5a", 0 }, { "1.5.1", 0 }, { "v1.5", 0 }, { "1.99999", 0 }
    };
    static const struct { unsigned long version; unsigned build; int system; } windows[] = {
        { 0xC0000004UL, 0, WK_RD_95 }, { 0xC0000A04UL, 1998, WK_RD_98 }, { 0xC0000A04UL, 2222, WK_RD_98SE },
        { 0xC0005A04UL, 3000, WK_RD_ME }, { 0x80000A03UL, 0, -1 }, { 0x00000A03UL, 0, WK_RD_NT3 },
        { 0x00003203UL, 0, WK_RD_NT3 }, { 0x04213303UL, 0, WK_RD_NT3 }, { 0x05650004UL, 0, WK_RD_NT4 },
        { 0x08930005UL, 0, WK_RD_2000 }, { 0x0A280105UL, 0, WK_RD_XP }, { 0x0ECE0205UL, 0, WK_RD_2003 },
        { 0x17700006UL, 0, WK_RD_LATER }, { 0x23F00206UL, 0, WK_RD_LATER }, { 0x0000000AUL, 0, WK_RD_LATER }
    };
    unsigned i;
    strcpy(context, "versions");
    for (i = 0; i < sizeof(rows) / sizeof(*rows); ++i) CHECK(WkRdVersion(rows[i].text, 20) == rows[i].version);
    CHECK(WkRdVersion("1.10\r\nplaced", 4) == V(1, 10) && WkRdVersion("1.11.0.0\r\n", 8) == OWN);
    for (i = 0; i < sizeof(windows) / sizeof(*windows); ++i)
        CHECK(WkRdSystem(windows[i].version, windows[i].build) == windows[i].system);
}

/* Stands for WkRdPlace: one folder has a short name of its own. */
static int same(const char *a, const char *b)
{
    static const char brief[] = "C:\\PROGRA~1\\DRIVER~1", full[] = "C:\\Program Files\\Driver Kit";
    if (!strcmp(a, brief)) a = full;
    return strlen(a) == strlen(b) && WkRdSame(a, b, strlen(a));
}

static void parses(void)
{
    WK_RD_REQUEST r;
    static const char *const others[] = { "", " ", "/S", "/S /REDIST:1", "/REDISTX", "\"/REDIST x\"", "\"/REDIST /STATUS", "REDIST" };
    static const char *const wrong[] = {
        "/REDIST /S", "/S /REDIST", "/STATUS /redist", "/REDIST /REDIST", "/REDIST /WDM", "/REDIST /WDM=", "/REDIST /WDM=1.30", "/REDIST /WDM=1.1",
        "/REDIST /WDM=1.10 /WDM=1.10", "/REDIST /KMDF /KMDF", "/REDIST /KMDF=1.9", "/REDIST /ACCEPTMSLICENSE",
        "/REDIST /REPORT=", "/REDIST /REPORT=\"\"", "/REDIST /REPORT=a /REPORT=b", "/REDIST /REPORT=\"C:\\a",
        "\"/REDIST", "/REDIST /WDM120", "/REDIST /D=C:\\X", "/REDIST x", "/REDIST /STATUSES" };
    char longer[700];
    unsigned i;
    for (i = 0; i < sizeof(others) / sizeof(*others); ++i) { strcpy(context, others[i]); CHECK(WkRdParse(others[i], &r) == 0); }
    for (i = 0; i < sizeof(wrong) / sizeof(*wrong); ++i) { strcpy(context, wrong[i]); CHECK(WkRdParse(wrong[i], &r) == -1); }
    strcpy(context, "parse");
    CHECK(WkRdParse("  /redist\t", &r) == 1 && r.wdm == 0x100 && !r.status && !r.kmdf && !r.sound && !r.report[0]);
    CHECK(WkRdParse("/REDIST /WDM=6.0 /KMDF /SOUND /STATUS /REPORT=\"C:\\My Files\\r.txt\"", &r) == 1 && r.wdm == 0x600 &&
          r.kmdf && r.sound && r.status && !strcmp(r.report, "C:\\My Files\\r.txt"));
    CHECK(WkRdParse("/REDIST \"/REPORT=C:\\My Files\\r.txt\" /WDM=1.05", &r) == 1 && r.wdm == 0x105 &&
          !strcmp(r.report, "C:\\My Files\\r.txt"));
    strcpy(longer, "/REDIST /REPORT=");
    memset(longer + 16, 'a', 259); longer[16 + 259] = 0;
    CHECK(WkRdParse(longer, &r) == 1 && strlen(r.report) == 259);
    memset(longer + 16, 'a', 260); longer[16 + 260] = 0;
    CHECK(WkRdParse(longer, &r) == -1);
    memset(longer + 16, 'a', 600); longer[16 + 600] = 0;
    CHECK(WkRdParse(longer, &r) == -1);
}

static int has(const char *command, const char *word) { return strstr(command, word) != NULL; }

/* The state a Setup that does as told leaves. */
static void run(const WK_RD_REQUEST *q, WK_RD_STATE *s, const char *command)
{
    static const struct { const char *word; unsigned level; } levels[] = {
        { "/WDM=1.05", 0x105 }, { "/WDM=1.10", 0x110 }, { "/WDM=1.20", 0x120 }, { "/WDM=6.00", 0x600 } };
    unsigned i;
    (void)q;
    for (i = 0; i < 4; ++i) if (has(command, levels[i].word)) s->level = levels[i].level;
    if (has(command, "/KMDF=own")) s->kmdf = WK_RD_KMDF_RDC;
    if (has(command, "/SOUND95=on")) s->sound = 1;
    s->installed = OWN;
    s->unfinished = 0;
}

static void everything(void)
{
    static const unsigned asked[] = { 0x100, 0x105, 0x110, 0x120, 0x600 }, kits[] = { 0, V(1, 4), V(1, 5), V(1, 9), V(1, 10), OWN, OWN + 1 };
    static const unsigned levels[] = { 0, 0x100, 0x105, 0x110, 0x120, 0x600 };
    int system, a, kit, level, bits;
    for (system = 0; system < WK_RD_SYSTEMS; ++system)
    for (a = 0; a < 5; ++a)
    for (kit = 0; kit < (int)(sizeof(kits) / sizeof(*kits)); ++kit)
    for (level = 0; level < 6; ++level)
    for (bits = 0; bits < 4096; ++bits) {
        WK_RD_REQUEST q;
        WK_RD_STATE s, after;
        char command[WK_RD_COMMAND];
        const char *why;
        unsigned native = wkRdSystems[system].native, had;
        int code, answer;
        memset(&q, 0, sizeof(q));
        memset(&s, 0, sizeof(s));
        q.wdm = asked[a];
        q.kmdf = bits & 1; q.sound = bits >> 1 & 1;
        s.system = system;
        s.installed = kits[kit];
        s.level = levels[level];
        s.kmdf = bits >> 2 & 3; s.legacy = bits >> 9 & 1; s.sound = bits >> 4 & 1; s.unknown = bits >> 5 & 1; s.unfinished = bits >> 6 & 1;
        s.wizard = bits >> 7 & 1; s.restart = bits >> 8 & 1;
        s.disabled = bits >> 10 & 1;
        if (bits >> 11) s.limit = s.level;      /* a setting made by hand keeps it there */
        if (s.disabled && (!s.installed || !s.level || (system != WK_RD_NT3 && system != WK_RD_NT4))) continue;
        if (bits >> 11 && (!s.installed || !s.level || (system != WK_RD_95 && system != WK_RD_NT3 && system != WK_RD_NT4))) continue;
        if (s.legacy && (!s.installed || s.system > WK_RD_ME)) continue;
        if (!s.installed && (s.level || s.kmdf || s.sound || s.wizard)) continue;
        if (s.level && s.level <= native) continue;                     /* the kit records no such level */
        if (s.wizard && system != WK_RD_NT3 && system != WK_RD_NT4) continue;
        code = WkRdDecide(&q, &s, OWN, command, &why);
        sprintf(context, "Windows %s /WDM=%x kmdf %d sound %d; kit %u level %x kmdf %d sound %d unknown %d cut %d wizard %d restart %d: %d %s",
                wkRdSystems[system].name, q.wdm, q.kmdf, q.sound, s.installed, s.level, s.kmdf, s.sound, s.unknown,
                s.unfinished, s.wizard, s.restart, code, command);
        CHECK(code >= -1 && code <= WK_RD_BUSY);
        CHECK(!has(command, "1.9") && !has(command, "LICENSE") && !has(command, "none") && !has(command, "REMOVE"));
        CHECK(strlen(command) < sizeof(command) && !strncmp(command, "/S", 2));
        /* Windows has it, or is too new: nothing is ever run. */
        CHECK((code == WK_RD_NOTHING) == (system == WK_RD_LATER || (!q.kmdf && q.wdm <= native)));
        CHECK(code != WK_RD_NOT_AVAILABLE);     /* every level has a higher one on offer today */
        if (code == WK_RD_NOTHING) continue;
        had = s.level ? s.level : wkRdSystems[system].base;
        if (code == WK_RD_READY || code == WK_RD_RESTART) {
            CHECK(s.installed >= OWN && !s.unknown && !s.unfinished && !s.disabled && had >= q.wdm);
            CHECK(!q.kmdf || s.kmdf == WK_RD_KMDF_RDC || (s.kmdf == WK_RD_KMDF_MS111 && (native || had == 0x600)));
            CHECK(!q.sound || system != WK_RD_95 || s.sound);
            CHECK((code == WK_RD_RESTART) == s.restart);
        }
        if (code == WK_RD_BLOCKED)
            CHECK(s.unknown || (s.installed && s.installed < V(1, 5)) || s.installed > OWN || s.legacy || s.disabled ||
                  (s.limit && had < q.wdm) || (s.limit && q.kmdf && s.kmdf == WK_RD_KMDF_MS111 && had < 0x600) ||
                  (q.kmdf && (s.kmdf == WK_RD_KMDF_MS19 || (s.wizard && system == WK_RD_NT4))));
        /* An uninstall that waits for the restart would take a new kit's files. */
        CHECK((code == WK_RD_BUSY) == (!s.installed && !s.unfinished && !s.unknown && s.restart));
        if (code >= 0) {                        /* every reason has its place in the report */
            WK_RD_RESULT result = { "1.11.0.0", "", "nt3-4\\nt4", 1, 1, 0xffffffffUL };
            struct { char text[WK_RD_REPORT_SIZE], behind[64]; } report;
            memset(&report, 0x7e, sizeof(report));
            result.why = why;
            WkRdReport(report.text, code, &s, &s, &result);
            CHECK(strlen(report.text) < 600 && strstr(report.text, why) && report.behind[0] == 0x7e && strstr(report.text, "End=1\r\n"));
        }
        CHECK(WkRdStatus(code) == (code < 0 ? WK_RD_NEEDED : code));
        CHECK(code == WK_RD_READY || *why || code < 0);
        if (code >= 0) continue;
        /* A run: never over a newer kit, one that is too old or not known. */
        CHECK(s.installed <= OWN && (!s.installed || s.installed >= V(1, 5)) && !s.unknown);
        /* Only what is missing is asked for, and a level only upwards. */
        CHECK(!has(command, "/KMDF") || (q.kmdf && s.kmdf == WK_RD_KMDF_NONE));
        CHECK(!has(command, "/SOUND95") || (q.sound && system == WK_RD_95 && !s.sound));
        CHECK(!s.limit || !has(command, "/WDM"));       /* Setup could not raise it */
        CHECK(!s.disabled);
        after = s;
        run(&q, &after, command);
        CHECK(!has(command, "/WDM=") || after.level > had);
        CHECK(has(command, "/WDM120") == (has(command, "/WDM=") && !native && after.level >= (system == WK_RD_95 ? 0x105u : 0x120u)));
        CHECK(!s.legacy);
        CHECK((after.level ? after.level : wkRdSystems[system].base) >= q.wdm);
        CHECK(!q.kmdf || after.kmdf != WK_RD_KMDF_MS111 || native || after.level == 0x600);
        CHECK(!q.kmdf || !wkRdSystems[system].own600 || after.kmdf == WK_RD_KMDF_MS111 || after.level == 0x600);
        /* The answers after it. */
        answer = WkRdAfter(&q, &after, OWN, WK_RD_CHILD_DONE, &why);
        CHECK(answer == (s.restart ? WK_RD_RESTART : WK_RD_READY));
        CHECK(WkRdAfter(&q, &after, OWN, WK_RD_CHILD_RESTART, &why) == WK_RD_RESTART);
        CHECK(WkRdAfter(&q, &after, OWN, WK_RD_CHILD_BUSY, &why) == WK_RD_BUSY && *why);
        CHECK(WkRdAfter(&q, &after, OWN, WK_RD_CHILD_BLOCKED, &why) == WK_RD_BLOCKED && *why);
        CHECK(WkRdAfter(&q, &after, OWN, 2, &why) == WK_RD_FAILED && WkRdAfter(&q, &after, OWN, 1, &why) == WK_RD_FAILED &&
              WkRdAfter(&q, &after, OWN, 3, &why) == WK_RD_FAILED && WkRdAfter(&q, &after, OWN, 0xC0000005UL, &why) == WK_RD_FAILED);
        /* And a second call finds it done. */
        CHECK(WkRdDecide(&q, &after, OWN, command, &why) == (s.restart ? WK_RD_RESTART : WK_RD_READY));
        after.unfinished = 1;
        CHECK(WkRdAfter(&q, &after, OWN, WK_RD_CHILD_DONE, &why) == WK_RD_FAILED);
        after.unfinished = 0;
        after.installed = s.installed;
        if (s.installed != OWN) CHECK(WkRdAfter(&q, &after, OWN, WK_RD_CHILD_DONE, &why) == WK_RD_FAILED);
    }
    /* A setting of the user's that Setup kept. */
    {
        WK_RD_REQUEST q = { 0x600, 0, 0, 0, "" };
        WK_RD_STATE s = { WK_RD_NT4, OWN, 0, 0, 0, 0x110, 0, 0, 0, 0, 0, 0 };
        const char *why;
        strcpy(context, "kept setting");
        CHECK(WkRdAfter(&q, &s, OWN, WK_RD_CHILD_DONE, &why) == WK_RD_BLOCKED && *why);
        CHECK(WkRdAfter(&q, &s, OWN, WK_RD_CHILD_RESTART, &why) == WK_RD_BUSY && *why);
        s.restart = 1;
        CHECK(WkRdAfter(&q, &s, OWN, WK_RD_CHILD_DONE, &why) == WK_RD_BUSY);
    }
    {
        WK_RD_REQUEST q = { 0x105, 0, 0, 0, "" };
        WK_RD_STATE s = { WK_RD_98SE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        char command[WK_RD_COMMAND];
        const char *why;
        strcpy(context, "the next higher level");
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == -1 && !strcmp(command, "/S /WDM=1.20"));
        s.system = WK_RD_95;
        q.wdm = 0x600; q.kmdf = q.sound = 1;
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == -1 && !strcmp(command, "/S /WDM120 /WDM=6.00 /KMDF=own /SOUND95=on"));
        q.wdm = 0x100; q.kmdf = q.sound = 0;
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == -1 && !strcmp(command, "/S"));
        q.wdm = 0x105;                      /* 95's own is 1.00: all above it is approximate there */
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == -1 && !strcmp(command, "/S /WDM120 /WDM=1.05"));
        s.system = WK_RD_NT4;
        q.wdm = 0x110; s.level = 0x105; s.installed = OWN;
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == -1 && !strcmp(command, "/S /WDM=1.10"));
        q.kmdf = 1; s.level = 0x600; s.kmdf = WK_RD_KMDF_OTHER;
        CHECK(WkRdDecide(&q, &s, OWN, command, &why) == WK_RD_BLOCKED);
    }
}

static unsigned receipt(const char *text, int *placed) { return WkRdReceipt(text, strlen(text), placed); }

static void files(void)
{
    int placed;
    strcpy(context, "files");
    CHECK(receipt("1.10\r\nplaced\r\n", &placed) == V(1, 10) && placed);
    CHECK(receipt("1.9\r\nplaced\r\n1\r\nW=1.00\r\nP=pending\r\nP=placed\r\nW=1.10\r\n", &placed) == V(1, 9) && placed);
    CHECK(receipt("1.9\r\nplaced\r\n1\r\nP=pending\r\n", &placed) == V(1, 9) && !placed);
    /* A line feed alone comes before each line that Setup adds (AppendDesktopReceipt). */
    CHECK(receipt("1.10\r\npending\r\n\r\n\nW=1.00\r\n\nP=placed\r\n", &placed) == V(1, 10) && placed);
    CHECK(receipt("1.10\r\nplaced\r\n\r\n\nP=pending\r\n\nP=pla", &placed) == V(1, 10) && !placed);
    CHECK(!receipt("1.10\nplaced\n", &placed) && !receipt("\n1.10\r\nplaced\r\n", &placed));
    CHECK(receipt("1.9\r\npending\r\n", &placed) == V(1, 9) && !placed);
    CHECK(receipt("1.9\r\npending\r\nP=plac", &placed) == V(1, 9) && !placed);    /* cut in its last line */
    CHECK(!receipt("1.9\r\n", &placed) && !receipt("", &placed) && !receipt("1.9", &placed));
    CHECK(!receipt("x\r\nplaced\r\n", &placed) && !receipt("1.9\r\nother\r\n", &placed));
#define PENDING(t) WkRdPending(t, sizeof(t) - 1, "C:\\WINDOWS", "C:\\WINDOWS\\WINWDM", same)
#define PENDING2(t) WkRdPending(t, sizeof(t) - 1, "C:\\WINDOWS", "C:\\Program Files\\Driver Kit", same)
    CHECK(PENDING("[rename]\r\nC:\\WINDOWS\\WINWDM.RST=C:\\WINDOWS\\WINWDM.RSN\r\n"));
    CHECK(PENDING("[Rename]\r\nNUL=C:\\TEMP\\A.TMP\r\nNUL=c:\\windows\\winwdm\\KS.SYS\r\n"));
    CHECK(PENDING("[rename]\r\nC:\\WINDOWS\\WINWDM\\KS.SYS=C:\\WINDOWS\\WINWDM\\KS.N16"));
    CHECK(!PENDING("[rename]\r\nNUL=C:\\TEMP\\A.TMP\r\n") && !PENDING("") && !PENDING("[rename]"));
    CHECK(!PENDING("[other]\r\nNUL=C:\\WINDOWS\\WINWDM\\KS.SYS\r\n"));
    CHECK(!PENDING("[rename]\r\nNUL=C:\\A\r\n[other]\r\nNUL=C:\\WINDOWS\\WINWDM\\KS.SYS\r\n"));
    CHECK(!PENDING("[rename]\r\n;NUL=C:\\WINDOWS\\WINWDM\\KS.SYS\r\nNUL=C:\\WINDOWS\\WINWDM2\\KS.SYS\r\n"));
    /* A folder or a mark of the same name elsewhere is not the kit's. */
    CHECK(!PENDING("[rename]\r\nNUL=C:\\WINDOWS\\WINWDM\\..\\OTHER\\OLD.SYS\r\nNUL=C:\\WINDOWS\\WINWDM\\..\r\nNUL=C:\\WINDOWS\\WINWDM\\.\\A\\..\\..\\X\r\nNUL=C:\\..\\..\r\n"));
    CHECK(PENDING("[rename]\r\nNUL=C:\\WINDOWS\\OTHER\\..\\WINWDM\\OLD.SYS\r\n") && PENDING("[rename]\r\nNUL=C:\\WINDOWS\\.\\WINWDM\\A..\\B\r\n") &&
          PENDING("[rename]\r\nNUL=C:\\WINDOWS\\OTHER\\\\..\\WINWDM\\\\OLD.SYS\r\n") &&
          !PENDING("[rename]\r\nNUL=C:\\WINDOWS\\WINWDM\\\\..\\OLD.SYS\r\n") &&
          PENDING("[rename]\r\nNUL=C:\\..\\WINDOWS\\TEMP\\..\\WINWDM.RSN\r\n"));
    CHECK(!PENDING("[rename]\r\nNUL=C:\\ARCHIVE\\WINWDM\\OLD.SYS\r\nC:\\A.SYS=D:\\WINWDM\\A.SYS\r\nNUL=C:\\TEMP\\WINWDM.RSN\r\n"));
    CHECK(!PENDING("[rename]\r\nNUL=C:\\WINDOWS\\WINWDM.RSN.OLD\r\nNUL=C:\\OLD\\WINDOWS\\WINWDM\\KS.SYS\r\nNUL\r\n=\r\n"));
    /* Either side, the folder itself, and blanks around a name. */
    CHECK(PENDING("[rename]\r\nC:\\WINDOWS\\WINWDM\\KS.SYS=C:\\TEMP\\KS.SYS") && PENDING("[rename]\nC:\\TEMP\\KS.SYS=C:\\WINDOWS\\WINWDM\\KS.SYS"));
    CHECK(PENDING("[rename]\r\nNUL = C:\\WINDOWS\\WINWDM \r\n") && PENDING("[rename]\r\n C:\\WINDOWS\\WINWDM\\KMDF\\B\\WDFLDR.SYS = NUL\r\n"));
    /* The short name of a folder of another name. */
    CHECK(PENDING2("[rename]\r\nNUL=C:\\PROGRA~1\\DRIVER~1\\KS.SYS\r\n") && PENDING2("[rename]\r\nNUL=c:\\program files\\driver kit\\KS.SYS\r\n"));
    CHECK(!PENDING2("[rename]\r\nNUL=C:\\PROGRA~1\\DRIVER~2\\KS.SYS\r\nNUL=C:\\WINDOWS\\WINWDM\\KS.SYS\r\n"));
    CHECK(PENDING2("[rename]\r\nC:\\WINDOWS\\WINWDM.RST=C:\\WINDOWS\\WINWDM.RSN\r\n"));
}

static void reports(void)
{
    WK_RD_STATE before = { WK_RD_95, V(1, 8), 0, 0, 0, 0x110, 0, 0, 0, 0, 0, 0 }, now = { WK_RD_95, OWN, 0, 0, 0, 0x600, 0, WK_RD_KMDF_RDC, 1, 1, 0, 0 };
    WK_RD_RESULT answer = { "1.11.0.0", "", NULL, 1, 1, 10 };
    char text[WK_RD_REPORT_SIZE];
    int code, system;
    strcpy(context, "report");
    WkRdReport(text, WK_RD_RESTART, &before, &now, &answer);
    CHECK(!strcmp(text, "Report=1\r\nSetup=1.11.0.0\r\nWindows=95\r\nResult=1\r\nName=RESTART\r\nReason=\r\nBefore=1.8\r\n"
                        "Installed=1.11.0.0\r\nChanged=1\r\nNative=none\r\nWDM=6.00\r\nKMDF=rdc\r\nSound=1\r\nRestart=1\r\n"
                        "SetupExit=10\r\nEnd=1\r\n"));
    memset(&before, 0, sizeof(before));
    memset(&answer, 0, sizeof(answer));
    before.system = WK_RD_2003;
    now = before;
    answer.own = "1.11.0.0";
    answer.why = "SETUP.EXE in the folder";
    answer.folder = "nt-x64";
    WkRdReport(text, WK_RD_BAD_CALL, &before, &now, &answer);
    CHECK(!strcmp(text, "Report=1\r\nSetup=1.11.0.0\r\nWindows=2003\r\nResult=7\r\nName=BAD_CALL\r\n"
                        "Reason=SETUP.EXE in the folder nt-x64.\r\nBefore=unknown\r\nInstalled=unknown\r\nChanged=0\r\n"
                        "Native=1.30\r\nWDM=unknown\r\nKMDF=unknown\r\nSound=unknown\r\nRestart=0\r\nSetupExit=\r\nEnd=1\r\n"));
    answer.read = 1;
    WkRdReport(text, WK_RD_NEEDED, &before, &now, &answer);
    CHECK(has(text, "Before=none\r\nInstalled=none\r\n") && has(text, "WDM=none\r\nKMDF=none\r\nSound=1\r\n"));
    now.unfinished = 1;
    WkRdReport(text, WK_RD_NEEDED, &now, &now, &answer);
    CHECK(has(text, "Before=unknown\r\nInstalled=unknown\r\n"));
    /* The longest there can be fits. */
    answer.why = "RDC WinWDM was installed with nt3-4\\SETUP.EXE, which has no KMDF framework for Windows NT 4.0. and more";
    answer.ran = 1;
    answer.exitCode = 0xffffffffUL;
    now.unfinished = 0; now.installed = 99999999u; now.level = 0x600; now.kmdf = WK_RD_KMDF_MS111;
    for (system = 0; system < WK_RD_SYSTEMS; ++system)
        for (code = 0; code <= WK_RD_NEEDED; ++code) {
            now.system = system;
            WkRdReport(text, code, &now, &now, &answer);
            CHECK(strlen(text) < sizeof(text) - 200 && has(text, "SetupExit=4294967295\r\nEnd=1\r\n"));
        }
}

int main(void)
{
    reports();
    versions();
    parses();
    everything();
    files();
    if (failures) { printf("setup_redist_test: %d of %lu checks failed\n", failures, checks); return 1; }
    printf("setup_redist_test: %lu checks passed\n", checks);
    return 0;
}
