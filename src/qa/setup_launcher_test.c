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
        { VERSION(0, 5, 1, 2600UL), NULL },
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

int main(void)
{
    CheckVersions();
    puts("setup_launcher_test: version routing passed");
    CheckLaunch();
    puts("setup_launcher_test: paths and command-line passthrough passed");
    return 0;
}
