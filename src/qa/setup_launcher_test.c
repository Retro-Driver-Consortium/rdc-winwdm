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
        enum WkSetupMachine machine;
        const char *edition;
    } cases[] = {
        { VERSION(0, 3, 10, 528UL), WK_SETUP_X86, "nt3-4" },
        { VERSION(0, 3, 50, 807UL), WK_SETUP_X86, "nt3-4" },
        { VERSION(0, 3, 51, 1057UL), WK_SETUP_X86, "nt3-4" },
        { VERSION(0, 4, 0, 1381UL), WK_SETUP_X86, "nt3-4\\nt4" },
        { VERSION(0, 5, 0, 2195UL), WK_SETUP_X86, "nt-x86" },
        { VERSION(0, 5, 1, 2600UL), WK_SETUP_X86, "nt-x86" },
        { VERSION(0, 5, 1, 2600UL), WK_SETUP_AMD64, NULL },
        { VERSION(0, 5, 2, 3790UL), WK_SETUP_X86, "nt-x86" },
        { VERSION(0, 5, 2, 3790UL), WK_SETUP_AMD64, "nt-x64" },
        { VERSION(0, 5, 2, 3790UL), WK_SETUP_OTHER_WOW64, NULL },
        { VERSION(0, 5, 3, 0UL), WK_SETUP_X86, NULL },
        { VERSION(0, 6, 0, 6000UL), WK_SETUP_X86, NULL },
        { VERSION(0, 6, 2, 9200UL), WK_SETUP_X86, NULL },
        { VERSION(0, 10, 0, 19045UL), WK_SETUP_X86, NULL },
        { VERSION(0x80000000UL, 4, 0, 950UL), WK_SETUP_X86, "95" },
        { VERSION(0x80000000UL, 4, 0, 1111UL), WK_SETUP_X86, "95" },
        { VERSION(0x80000000UL, 4, 10, 1998UL), WK_SETUP_X86, "98-me" },
        { VERSION(0x80000000UL, 4, 10, 2222UL), WK_SETUP_X86, "98-me" },
        { VERSION(0x80000000UL, 4, 90, 3000UL), WK_SETUP_X86, "98-me" },
        { VERSION(0x80000000UL, 3, 10, 0UL), WK_SETUP_X86, NULL },
        { VERSION(0x80000000UL, 4, 1, 0UL), WK_SETUP_X86, NULL },
        { VERSION(0, 3, 0, 0UL), WK_SETUP_X86, NULL }
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const char *edition = WkSetupFolder(cases[i].version, cases[i].machine);
        if (cases[i].edition)
            assert(edition && !strcmp(edition, cases[i].edition));
        else
            assert(!edition);
    }
}

static void CheckLaunch(void)
{
    static const char plain[] = "C:\\nt3-4\\SETUP.EXE";
    static const char expected[] = "\"C:\\My Kit\\nt-x86\\SETUP.EXE\"";
    static const char odd[] = " \t /S \"\" \"a\\\"b\"  \"unclosed\t ";
    char folder[260], child[260], command[260], line[260];

    assert(WkSetupPaths("C:\\Kit\\SETUP.EXE", "nt3-4\\nt4",
                        folder, child, sizeof(child)));
    assert(strcmp(child, "C:\\Kit\\nt3-4\\nt4\\SETUP.EXE") == 0);
    assert(WkSetupPaths("C:\\SETUP.EXE", "nt3-4", folder, child, sizeof(child)));
    assert(!strcmp(folder, "C:\\nt3-4"));
    assert(!strcmp(child, plain));
    assert(WkSetupCommand("SETUP.EXE", child, command, sizeof(plain)));
    assert(!strcmp(command, plain));
    assert(!WkSetupCommand("SETUP.EXE", child, command, sizeof(plain) - 1));
    strcpy(line, "C:\\SETUP.EXE");
    strcat(line, odd);
    assert(WkSetupCommand(line, child, command, sizeof(command)));
    assert(!strncmp(command, plain, sizeof(plain) - 1));
    assert(!strcmp(command + sizeof(plain) - 1, odd));
    assert(!WkSetupPaths("SETUP.EXE", "nt3-4", folder, child, sizeof(child)));
    assert(!WkSetupPaths("C:\\SETUP.EXE", "nt3-4", folder, child,
                         sizeof(plain) - 1));

    assert(WkSetupPaths("C:\\My Kit\\SETUP.EXE", "nt-x86", folder, child,
                        sizeof("C:\\My Kit\\nt-x86\\SETUP.EXE")));
    assert(!strcmp(folder, "C:\\My Kit\\nt-x86"));
    assert(!strcmp(child, "C:\\My Kit\\nt-x86\\SETUP.EXE"));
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

    assert(WkSetupCommand("SETUP.EXE", "C:\\My\tKit\\nt3-4\\SETUP.EXE",
                          command, sizeof(command)));
    assert(!strcmp(command, "\"C:\\My\tKit\\nt3-4\\SETUP.EXE\""));
}

static void CheckRefusals(void)
{
    unsigned long nt52 = VERSION(0, 5, 2, 3790UL);
    const char *message;
    const char *edition = WkSetupFolder(nt52, WK_SETUP_AMD64);

    /* XP x64 and Server 2003 x64 both report NT 5.2. Exercise the
     * refusal used when the x86-only kit has no matching child. */
    assert(edition && !strcmp(edition, "nt-x64"));
    assert(WkSetupRefusal(edition, "", &message) == 2);
    assert(message && !strcmp(message, "This kit has no Setup for this Windows."));
    assert(WkSetupRefusal(edition, " /S", &message) == 2 && !message);
    assert(WkSetupRefusal(edition, " /WDM120 \"/S\"", &message) == 2 && !message);
    assert(WkSetupRefusal(edition, " /SOMETHING", &message) == 2 && message);
    assert(WkSetupRefusal(edition, " /D=\"C:\\Path /S\"", &message) == 2 && message);

    edition = WkSetupFolder(nt52, WK_SETUP_X86);
    assert(edition && WkSetupRefusal(edition, " /S", &message) == 0 && !message);

    edition = WkSetupFolder(nt52, WK_SETUP_OTHER_WOW64);
    assert(!edition);
    assert(WkSetupRefusal(edition, "", &message) == 2);
    assert(message && strstr(message, "Windows XP and Server 2003 on x86 and x64"));
    assert(WkSetupRefusal(edition, " /S", &message) == 2 && !message);
}

int main(void)
{
    CheckVersions();
    puts("setup_launcher_test: version routing passed");
    CheckLaunch();
    puts("setup_launcher_test: paths and command-line passthrough passed");
    CheckRefusals();
    puts("setup_launcher_test: refusals passed");
    return 0;
}
