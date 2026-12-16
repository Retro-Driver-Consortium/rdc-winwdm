/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_LAUNCHER_H
#define WK_SETUP_LAUNCHER_H

#include <string.h>

enum WkSetupMachine {
    WK_SETUP_X86,
    WK_SETUP_AMD64,
    WK_SETUP_OTHER_WOW64
};

static int WkSetupHasSwitch(const char *tail, const char *option)
{
    const char *match = option;
    unsigned slashes = 0;
    int quoted = 0;

    while (*tail) {
        char ch = *tail++;
        if (ch == '"' && !(slashes & 1)) {
            if (quoted && *tail == '"') {
                ++tail;
                match = NULL;
            } else {
                quoted = !quoted;
            }
        } else if (!quoted && (ch == ' ' || ch == '\t')) {
            if (match && !*match)
                return 1;
            match = option;
        } else if (match) {
            match = *match && ch == *match ? match + 1 : NULL;
        }
        slashes = ch == '\\' ? slashes + 1 : 0;
    }
    return !quoted && match && !*match;
}

static const char *WkSetupFolder(unsigned long version, enum WkSetupMachine machine)
{
    unsigned major = version & 0xff;
    unsigned minor = (version >> 8) & 0xff;

    /* GetVersion sets bit 31 on both Win32s and Windows 9x.
     * Win32s reports a major version below 4. */
    if (version & 0x80000000UL) {
        if (major == 4 && minor == 0)
            return "95";
        if (major == 4 && (minor == 10 || minor == 90))
            return "98-me";
    } else {
        if (major == 3 && (minor == 10 || minor == 50 || minor == 51))
            return "nt3-4";
        if (major == 4 && minor == 0)
            return "nt3-4\\nt4";
        if (major == 5 && minor == 0)
            return "nt-x86";
        if (major == 5 && (minor == 1 || minor == 2) && machine == WK_SETUP_X86)
            return "nt-x86";
        if (major == 5 && minor == 2 && machine == WK_SETUP_AMD64)
            return "nt-x64";
    }
    return NULL;
}

static int WkSetupRefusal(const char *edition, const char *tail,
                          const char **message)
{
    *message = NULL;
    if (!edition)
        *message = "This Setup supports Windows 95, Windows 98 First and "
                   "Second Edition, Windows Me, Windows NT 3.1, 3.50, "
                   "3.51 and 4.0, Windows 2000, and Windows XP and "
                   "Server 2003 on x86 and x64.";
    else if (!strcmp(edition, "nt-x64"))
        *message = "This kit has no Setup for this Windows.";
    else
        return 0;

    /* NSIS uses the case-sensitive /S switch. */
    if (WkSetupHasSwitch(tail, "/S"))
        *message = NULL;
    return 2;
}

static int WkSetupPaths(const char *module, const char *edition, char *folder,
                        char *child, size_t cap)
{
    static const char leaf[] = "\\SETUP.EXE";
    const char *separator = strrchr(module, '\\');
    size_t prefix, editionLength, folderLength;

    if (!separator)
        return 0;
    prefix = separator - module + 1;
    editionLength = strlen(edition);
    folderLength = prefix + editionLength;
    if (folderLength + sizeof(leaf) > cap)
        return 0;
    memcpy(folder, module, prefix);
    memcpy(folder + prefix, edition, editionLength + 1);
    memcpy(child, folder, folderLength);
    memcpy(child + folderLength, leaf, sizeof(leaf));
    return 1;
}

static int WkSetupCommand(const char *line, const char *child, char *command,
                          size_t cap)
{
    size_t pathLength = strlen(child);
    size_t tailLength;
    int quoted = 0;
    int quoteChild = strchr(child, ' ') != NULL || strchr(child, '\t') != NULL;

    /* Use the runtime's argv[0] quoting rule, keeping even the
     * whitespace after the executable name in the forwarded tail. */
    while (*line == ' ' || *line == '\t')
        ++line;
    while (*line && (quoted || (*line != ' ' && *line != '\t'))) {
        if (*line == '"')
            quoted = !quoted;
        ++line;
    }
    tailLength = strlen(line);
    if (pathLength + tailLength + (quoteChild ? 3 : 1) > cap)
        return 0;
    if (quoteChild)
        *command++ = '"';
    memcpy(command, child, pathLength);
    command += pathLength;
    if (quoteChild)
        *command++ = '"';
    memcpy(command, line, tailLength + 1);
    return 1;
}

#endif
