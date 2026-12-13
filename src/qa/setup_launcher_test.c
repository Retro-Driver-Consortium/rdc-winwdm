/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include "../gui/setup_launcher.h"

#define VERSION(platform, major, minor, build) \
    ((platform) | (major) | ((minor) << 8) | ((build) << 16))

static void CheckVersions(void)
{
    static const struct {
        unsigned long version;
        const char *edition;
    } cases[] = {
        { VERSION(0, 3, 10, 528UL), "NT3" },
        { VERSION(0, 3, 50, 807UL), "NT3" },
        { VERSION(0, 3, 51, 1057UL), "NT3" },
        { VERSION(0, 4, 0, 1381UL), "DESKTOP" },
        { VERSION(0, 5, 0, 2195UL), "DESKTOP" },
        { VERSION(0, 5, 1, 2600UL), "DESKTOP" },
        { VERSION(0, 5, 2, 3790UL), "DESKTOP" },
        { VERSION(0, 5, 3, 0UL), NULL },
        { VERSION(0, 6, 0, 6000UL), NULL },
        { VERSION(0, 6, 2, 9200UL), NULL },
        { VERSION(0, 10, 0, 19045UL), NULL },
        { VERSION(0x80000000UL, 4, 0, 950UL), "DESKTOP" },
        { VERSION(0x80000000UL, 4, 0, 1111UL), "DESKTOP" },
        { VERSION(0x80000000UL, 4, 10, 1998UL), "DESKTOP" },
        { VERSION(0x80000000UL, 4, 10, 2222UL), "DESKTOP" },
        { VERSION(0x80000000UL, 4, 90, 3000UL), "DESKTOP" },
        { VERSION(0x80000000UL, 3, 10, 0UL), NULL },
        { VERSION(0x80000000UL, 4, 1, 0UL), NULL },
        { VERSION(0, 3, 0, 0UL), NULL }
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const char *edition = WkSetupEdition(cases[i].version);
        if (cases[i].edition)
            assert(edition && !strcmp(edition, cases[i].edition));
        else
            assert(!edition);
    }
}

static void CheckWpaPath(void)
{
    char folder[260], child[260];
    /* XP runs DESKTOP Setup, which runs the WPA child when chosen (design
     * record 0111, section 15). */
    assert(WkSetupPaths("C:\\Kit\\SETUP.EXE", WkSetupEdition(VERSION(0, 5, 1, 2600UL)),
                        folder, child, sizeof(child)));
    assert(!strcmp(folder, "C:\\Kit\\DESKTOP"));
    assert(!strcmp(child, "C:\\Kit\\DESKTOP\\SETUP.EXE"));
    /* Windows 2000's NDIS 6.20 request still goes to the child itself. */
    assert(WkSetupPaths("C:\\Kit\\SETUP.EXE",
                        WkSetupEditionForCommand(VERSION(0, 5, 0, 2195UL), " /S /NDISLEVEL=6.20"),
                        folder, child, sizeof(child)));
    assert(!strcmp(child, "C:\\Kit\\DESKTOP\\WPA\\SETUP.EXE"));
}

static void CheckLaunch(void)
{
    static const char plain[] = "C:\\NT3\\SETUP.EXE";
    static const char expected[] = "\"C:\\My Kit\\DESKTOP\\SETUP.EXE\"";
    static const char odd[] = " \t /S \"\" \"a\\\"b\"  \"unclosed\t ";
    char folder[260], child[260], command[260], line[260];

    assert(WkSetupPaths("C:\\SETUP.EXE", "NT3", folder, child, sizeof(child)));
    assert(!strcmp(folder, "C:\\NT3"));
    assert(!strcmp(child, plain));
    assert(WkSetupCommand("SETUP.EXE", child, command, sizeof(plain)));
    assert(!strcmp(command, plain));
    assert(!WkSetupCommand("SETUP.EXE", child, command, sizeof(plain) - 1));
    strcpy(line, "C:\\SETUP.EXE");
    strcat(line, odd);
    assert(WkSetupCommand(line, child, command, sizeof(command)));
    assert(!strncmp(command, plain, sizeof(plain) - 1));
    assert(!strcmp(command + sizeof(plain) - 1, odd));
    assert(!WkSetupPaths("SETUP.EXE", "NT3", folder, child, sizeof(child)));
    assert(!WkSetupPaths("C:\\SETUP.EXE", "NT3", folder, child,
                         sizeof(plain) - 1));

    assert(WkSetupPaths("C:\\My Kit\\SETUP.EXE", "DESKTOP", folder, child,
                        sizeof("C:\\My Kit\\DESKTOP\\SETUP.EXE")));
    assert(!strcmp(folder, "C:\\My Kit\\DESKTOP"));
    assert(!strcmp(child, "C:\\My Kit\\DESKTOP\\SETUP.EXE"));
    assert(WkSetupCommand("SETUP.EXE", child, command, sizeof(expected)));
    assert(!strcmp(command, expected));
    assert(!WkSetupCommand("SETUP.EXE", child, command, sizeof(expected) - 1));
    assert(WkSetupCommand("", child, command, sizeof(command)));
    assert(!strcmp(command, expected));

    strcpy(line, "  \"C:\\My Kit\"\\SETUP.EXE");
    strcat(line, odd);
    assert(WkSetupCommand(line, child, command, sizeof(command)));
    assert(!strncmp(command, expected, sizeof(expected) - 1));
    assert(!strcmp(command + sizeof(expected) - 1, odd));

    assert(WkSetupCommand("SETUP.EXE", "C:\\My\tKit\\NT3\\SETUP.EXE",
                          command, sizeof(command)));
    assert(!strcmp(command, "\"C:\\My\tKit\\NT3\\SETUP.EXE\""));
}

static void CheckWpaLevelRequests(void)
{
    static const char *const tails[] = {
        " /S /NDISLEVEL=6.20",
        " /S /WPA \"/ndislevel=6.20\"",
        " /NDISLEVEL=5.0 /WPA",
        " /S /NDISLEVEL=5.1",
        " /NDIS6",
        " /NDIS620",
        " /S /WPA /NDIS51=SERVICE",
        " /S /WPA",
        /* The child's unattended NDIS 6.20 removal, which DESKTOP Setup
         * hands to the child (design record 0111, section 15). */
        " /S /WKN6UNINSTALL",
        " /WKN6UNINSTALL /S"
    };
    static const char module[] = "C:\\My Kit\\SETUP.EXE";
    static const char expected[] = "\"C:\\My Kit\\DESKTOP\\SETUP.EXE\"";
    char folder[260], child[260], line[260], command[260];
    unsigned minor;
    size_t i;

    /* XP and Server 2003: every tail goes unchanged to DESKTOP Setup, which
     * passes the child's switches on to it. */
    for (minor = 1; minor <= 2; ++minor) {
        const char *edition = WkSetupEditionForCommand(VERSION(0, 5, minor, 0UL), tails[0]);
        assert(edition && !strcmp(edition, "DESKTOP"));
        edition = WkSetupEdition(VERSION(0, 5, minor, 0UL));
        assert(edition && WkSetupPaths(module, edition, folder, child, sizeof(child)));
        for (i = 0; i < sizeof(tails) / sizeof(tails[0]); ++i) {
            strcpy(line, "\"");
            strcat(line, module);
            strcat(line, "\"");
            strcat(line, tails[i]);
            assert(WkSetupCommand(line, child, command, sizeof(command)));
            assert(!strncmp(command, expected, sizeof(expected) - 1));
            assert(!strcmp(command + sizeof(expected) - 1, tails[i]));
        }
    }
}

static void CheckWindows2000LevelRouting(void)
{
    unsigned long win2000 = VERSION(0, 5, 0, 2195UL);

    assert(!strcmp(WkSetupEditionForCommand(win2000, " /S /NDISLEVEL=6.20"), "DESKTOP\\WPA"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " /S \"/ndislevel=6.20\""), "DESKTOP\\WPA"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " /NDISLEVEL=6.20 "), "DESKTOP\\WPA"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " \"/NDISLEVEL=6.20\"\"x\""), "DESKTOP"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " \"/D=x\"\"y\" /NDISLEVEL=6.20"), "DESKTOP\\WPA"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " /S /NDIS /NDISLEVEL=5.1"), "DESKTOP"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " /NDISLEVEL=6.20x"), "DESKTOP"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " \"/D=C:\\Path /NDISLEVEL=6.20\""), "DESKTOP"));
    assert(!strcmp(WkSetupEditionForCommand(win2000, " \"/NDISLEVEL=6.20"), "DESKTOP"));
    assert(!strcmp(WkSetupEditionForCommand(VERSION(0, 4, 0, 1381UL),
                                           " /S /NDISLEVEL=6.20"), "DESKTOP"));
    /* The removal switch does not route Windows 2000 to the child. */
    assert(!strcmp(WkSetupEditionForCommand(win2000, " /S /WKN6UNINSTALL"), "DESKTOP"));
}

int main(void)
{
    CheckVersions();
    puts("setup_launcher_test: version routing passed");
    CheckWpaPath();
    CheckWpaLevelRequests();
    CheckWindows2000LevelRouting();
    CheckLaunch();
    puts("setup_launcher_test: paths and command-line passthrough passed");
    return 0;
}
