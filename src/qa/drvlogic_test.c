/* Host test of gui/drvlogic.c: the converter's plan, HOSTCTL's answers and
 * the places of Info's Drivers page (design record 0197).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../gui/drvlogic.c"

static int checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static const char plan[] =
    "plan=1\r\ntarget=nt351-x86\r\nresult=1\r\nneeds=kmdf\r\n"
    "model=One\tx86/one.sys\tdev.inf\tdev.inf|M|12\tPCI\\VEN_1&DEV_1\tFirst device\r\n"
    "model=One\tx86/one.sys\tdev.inf\tdev.inf|M|14\tPCI\\VEN_1&DEV_3\tThird\r\n"
    "model=\t\tdev.inf\tdev.inf|M|15\tPCI\\VEN_1&DEV_4\tNo driver\r\n"
    "model=Two\tHOSTED/two.sys\tdev.inf\tdev.inf|M|13\tPCI\\VEN_1&DEV_2\t\r\n"
    "missing=ntoskrnl.exe!One\r\nmissing=hal.dll!Two\r\n";

static void told(WkDrvResult *r, const char *text, char *out, int took, int install)
{
    WkResultRead(r, text);
    if (install) WkInstallText(out, WK_DRV_TEXT, r, took);
    else WkUninstallText(out, WK_DRV_TEXT, r);
}

int main(void)
{
    static WkPlan p;
    static WkDrvResult r;
    static const char *const reasons[] = { "rights", "setup", "busy", "inf", "missing", "installed", "version", "restart", "file",
        "files", "usb", "hostoff", "hostother", "host", "copy", "sound", "write", "left", "none", "convert", "cabinet", "notool", "nostart" };
    char out[WK_DRV_TEXT], text[400];
    WkHostedRow row;
    WkDrvRows rows;
    unsigned i;
    int height, screen;

    CHECK(!WkPlanRead(&p, plan, "nt4-x86"));
    CHECK(!WkPlanRead(&p, "", "nt351-x86"));
    CHECK(!WkPlanRead(&p, "plan=2\r\ntarget=nt351-x86\r\n", "nt351-x86"));
    CHECK(WkPlanRead(&p, plan, "nt351-x86") && p.count == 2 && p.kmdf && !p.net && !p.more);
    CHECK(!strcmp(p.driver[0].service, "One") && !strcmp(p.driver[0].file, "x86/one.sys") && !strcmp(p.driver[0].inf, "dev.inf") &&
          !strcmp(p.driver[0].title, "First device") && p.driver[0].models == 2);
    CHECK(!strcmp(p.driver[1].service, "Two") && !*p.driver[1].title && p.driver[1].models == 1);
    CHECK(!strcmp(p.missing, "ntoskrnl.exe!One, hal.dll!Two"));
    CHECK(p.bare == 1 && !WkPlanWhole(&p) && !WkPlanIsOnly(&p, &p.driver[0]));
    {
        static WkPlan q;
        static const char one[] = "plan=1\r\ntarget=nt4-x86\r\nmodel=ONE\tHOSTED/one.sys\tdev.inf\tdev.inf|M|12\tA\tT\r\n"
            "model=One\tHOSTED/one.sys\tdev.inf\tdev.inf|M|14\tB\tT\r\n";
        char longer[400];
        CHECK(WkPlanRead(&q, one, "nt4-x86") && WkPlanWhole(&q) && WkPlanIsOnly(&q, &p.driver[0]) && !WkPlanIsOnly(&q, &p.driver[1]));
        strcpy(longer, one);
        strcat(longer, "model=One\tHOSTED/one.sys\tdev.inf\tdev.inf|M|15\tC\tT\r\n");
        CHECK(WkPlanRead(&q, longer, "nt4-x86") && WkPlanWhole(&q) && !WkPlanIsOnly(&q, &p.driver[0]));
        {   /* names alike in all that is kept of them */
            char alike[1200], name[131];
            memset(name, 'n', 130);
            name[130] = 0;
            sprintf(alike, "%smodel=Long\tHOSTED/l.sys\tdev.inf\tdev.inf|M|1\tT\t%sA\r\nmodel=Long\tHOSTED/l.sys\tdev.inf\tdev.inf|M|2\tT\t%sB\r\n",
                    one, name, name);
            CHECK(WkPlanRead(&q, alike, "nt4-x86") && q.count == 2 && q.driver[1].models == 2 && q.driver[1].mixed);
        }
        strcat(longer, "model=\t\tdev.inf\tdev.inf|M|16\tD\tT\r\n");
        CHECK(WkPlanRead(&q, longer, "nt4-x86") && q.count == 1 && !WkPlanWhole(&q));
    }
    *out = 0;
    CHECK(WkPlanModels(out, sizeof(out), &p, 0) && !strcmp(out, "\"/model:dev.inf|M|12\" \"/model:dev.inf|M|14\""));
    *out = 0;
    CHECK(!WkPlanModels(out, 30, &p, 0));
    CHECK(p.driver[0].mixed && !p.driver[1].mixed);
    WkPlanTitles(&p, "x PCI\\VEN_1&DEV_3&REV_1");
    CHECK(!strcmp(p.driver[0].title, "Third") && !*p.driver[1].title);
    WkPlanTitles(&p, "");
    CHECK(!*p.driver[0].title);
    strcpy(p.driver[0].title, "First device");
    CHECK(WkPlanPresent(&p, 0, "  2 started One pci\\ven_1&dev_3&subsys_0 [x]") && !WkPlanPresent(&p, 1, "PCI\\VEN_1&DEV_") &&
          !WkPlanPresent(&p, 1, ""));
    CHECK(!strcmp(WkPlanTarget(0x0a03), "nt31-x86") && !strcmp(WkPlanTarget(0x3203), "nt35-x86") &&
          !strcmp(WkPlanTarget(0x3303), "nt351-x86") && !strcmp(WkPlanTarget(4), "nt4-x86") && !*WkPlanTarget(5) &&
          !*WkPlanTarget(0xc0000004UL));

    *out = 0;
    CHECK(WkDrvArgument(out, sizeof(out), "C:\\My & drivers\\a.sys") && WkDrvArgument(out, sizeof(out), "b") &&
          !strcmp(out, "\"C:\\My & drivers\\a.sys\" \"b\""));
    CHECK(!WkDrvArgument(out, sizeof(out), "a\"b") && !WkDrvArgument(out, sizeof(out), "C:\\") && !WkDrvArgument(out, 12, "b"));
    *out = 0;
    CHECK(!WkDrvAdd(out, 4, "abcdef", NULL) && !strcmp(out, "abc"));

    CHECK(!WkInstallCommand(out, sizeof(out), "C:\\W & D\\HOSTCTL.EXE", "C:\\my out", &p.driver[0], "C:\\R.TXT") &&
          !strcmp(out, "\"C:\\W & D\\HOSTCTL.EXE\" install \"One\" \"C:\\my out\\x86\\one.sys\" /inf \"C:\\my out\\dev.inf\" "
                       "/record /title \"First device\" /result \"C:\\R.TXT\""));
    strcpy(p.driver[1].title, "A \"good\" one\\\\");
    CHECK(!WkInstallCommand(out, sizeof(out), "H", "C:\\", &p.driver[1], "R") && strstr(out, "\"A 'good' one\"") &&
          strstr(out, "\"C:\\HOSTED\\two.sys\""));
    CHECK(!strcmp(WkInstallCommand(out, 60, "H", "C:\\", &p.driver[1], "R"), "files"));
    strcpy(p.driver[1].file, "*x.cab");
    CHECK(!strcmp(WkInstallCommand(out, sizeof(out), "H", "C:", &p.driver[1], "R"), "cabinet"));
    *p.driver[1].file = 0;
    CHECK(!strcmp(WkInstallCommand(out, sizeof(out), "H", "C:", &p.driver[1], "R"), "missing"));

    told(&r, "outcome=done\nstate=restart\nsound=connected\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_DONE_RESTART));
    told(&r, "outcome=done\r\nstate=running\r\nsound=connected\r\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_DONE_SOUND));
    told(&r, "outcome=done\nstate=running\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_DONE_RUNNING));
    told(&r, "outcome=done\nstate=running\nsound=left\nother=ltmdm.drv\n", out, -1, 1);
    CHECK(!strcmp(r.other, "ltmdm.drv") && strstr(out, WKT_DONE_RUNNING) && strstr(out, WKT_OTHER_KEPT));
    told(&r, "outcome=done\nstate=nodevice\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_DONE_NO_DEVICE));
    told(&r, "outcome=done\nstate=notstarted\nerror=31\n", out, 0, 1);
    CHECK(strstr(out, "error 31") != NULL);
    told(&r, "outcome=done\nstate=restart\nsound=failed\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_SOUND_FAILED));
    told(&r, "", out, 0, 1);
    CHECK(!strcmp(out, WKT_NO_ANSWER));
    told(&r, "outcome=unknown\nreason=write\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_NOT_SAVED));
    told(&r, "outcome=done\r\nstate=restart\r\nmissing=a.bin\r\nmissing=b.dat\r\nelsewhere=c.dll\r\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_DONE_RESTART "\r\nThe file a.bin is missing from the driver's folder.\r\nThe file b.dat is missing from the driver's folder."));
    for (i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        sprintf(text, "outcome=refused\nreason=%s\nname=HDA.SYS\nerror=5\nleft=A.DAT\nleft=B.DAT\n", reasons[i]);
        told(&r, text, out, 0, 1);
        CHECK(!strncmp(out, "The driver was not installed. ", 30) && strlen(out) > 40 && !strchr(out, '|') && !strstr(out, "report of HOSTCTL"));
        CHECK(!!strstr(out, "HDA.SYS") == (!strcmp(reasons[i], "missing") || !strcmp(reasons[i], "file") || !strcmp(reasons[i], "copy")));
        CHECK(!!strstr(out, "error 5") == (!strcmp(reasons[i], "host") || !strcmp(reasons[i], "write") || !strcmp(reasons[i], "nostart")));
    }
    told(&r, "outcome=unfinished\nreason=left\nleft=A.DAT\nleft=B.DAT\n", out, 0, 0);
    CHECK(strstr(out, "A.DAT, B.DAT.") && strstr(out, "Choose Uninstall again"));
    told(&r, "outcome=done\nstate=restart\nkept=A.DAT\n", out, 0, 0);
    CHECK(!strncmp(out, WKT_GONE_RESTART, strlen(WKT_GONE_RESTART)) && strstr(out, "A.DAT"));
    told(&r, "outcome=done\n", out, 0, 0);
    CHECK(!strcmp(out, WKT_GONE));
    told(&r, "outcome=unfinished\nreason=write\nerror=5\nkept=A.DAT\n", out, 0, 0);
    CHECK(!strncmp(out, WKT_UNINSTALL_NOT_SAVED, strlen(WKT_UNINSTALL_NOT_SAVED)) && strstr(out, "A.DAT") && !strstr(out, "turned off"));
    told(&r, "outcome=unfinished\nreason=write\nerror=5\nleft=B.DAT\n", out, 0, 0);
    CHECK(strstr(out, "could not be deleted: B.DAT.") != NULL);
    told(&r, "outcome=unfinished\nreason=write\nerror=5\n", out, 0, 1);
    CHECK(!strcmp(out, WKT_NOT_SAVED));
    for (i = 0; i < 5; ++i) {
        static const char *const outcomes[] = { "done", "refused", "unfinished", "unknown", "undone" };
        unsigned long code;
        for (code = 0; code < 5; ++code) {
            sprintf(text, "outcome=%s\n", outcomes[i]);
            WkResultRead(&r, text);
            WkResultCheck(&r, code);
            CHECK(!!*r.outcome == (i == 0 ? code == 0 || code == 3 : i == 1 ? code == 2 : code == 1));
        }
    }
    told(&r, "outcome=refused\nreason=usb\n", out, 0, 0);
    CHECK(!strncmp(out, "The driver was not uninstalled. ", 32));

    memset(&row, 0, sizeof(row));
    CHECK(!strcmp(WkDriverState(NULL, 1, 1), WKT_UNFINISHED));
    row.imageFile = 1;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_RESTART));
    row.hasStatus = 1;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_RUNNING) && !strcmp(WkDriverState(&row, 1, 0), WKT_RESTART));
    row.status = 0xC000000EUL;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_NO_DEVICE));
    row.status = 0xC0000001UL;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_FAILED));
    row.imageFile = 2;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_NO_FILE));
    row.disabled = 1;
    CHECK(!strcmp(WkDriverState(&row, 1, 1), WKT_UNFINISHED) && !strcmp(WkDriverState(&row, 0, 1), WKT_OFF));

    /* The window of gui.c, 25 lines or what a 480 line screen has, its title
     * and tabs above, its buttons below. */
    for (height = 12; height <= 24; ++height) {
        int gap = (height + 1) / 2, footer, top;
        screen = height * 25 < 480 - height - 7 - 24 ? height * 25 : 480 - height - 7 - 24;
        screen -= height + 4;                                   /* the menu */
        footer = screen - (height + 10) - gap * 2 - 2;
        top = height + height * 3 / 2 + gap + height + 10 + gap + height + gap / 2;
        WkListRows(&rows, top, footer, height);
        CHECK(rows.listTop == top && rows.listHeight >= height + 4 && rows.listTop + rows.listHeight + gap <= rows.detailsTop);
        CHECK(rows.detailsHeight >= 2 * height && rows.detailsTop + rows.detailsHeight + gap <= rows.buttonTop);
        CHECK(rows.buttonTop + rows.buttonHeight + gap <= footer);
        if (height <= 16) CHECK(rows.listHeight >= 4 * height && rows.detailsHeight >= 4 * height);
        WkPlanRows(&rows, height + height * 3 / 2 + height, footer, height, 1);
        CHECK(rows.listTop + rows.listHeight + gap <= rows.detailsTop && rows.detailsHeight >= 3 * height &&
              rows.detailsTop + rows.detailsHeight + gap <= footer);
    }
    printf("drvlogic_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
