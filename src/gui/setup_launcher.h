/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_LAUNCHER_H
#define WK_SETUP_LAUNCHER_H

#include <string.h>

static const char *WkSetupEdition(unsigned long version)
{
    unsigned major = version & 0xff;
    unsigned minor = (version >> 8) & 0xff;

    /* GetVersion sets bit 31 on both Win32s and Windows 9x.
     * Win32s reports a major version below 4. */
    if (version & 0x80000000UL) {
        if (major == 4 && (minor == 0 || minor == 10 || minor == 90))
            return "DESKTOP";
    } else {
        if (major == 3 && (minor == 10 || minor == 50 || minor == 51))
            return "NT3";
        if ((major == 4 || major == 5) && minor == 0)
            return "DESKTOP";
    }
    return NULL;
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
