/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The file names this project's own loaders (WDMHOST.SYS, the VMM
 * backend's loader) give for an imported module: a stand-in that only
 * those loaders open takes an rdc-prefixed name, the loaders open it for
 * the module's import name, and the import name itself is the fallback
 * (maintainers: "Should it be rdccng.sys. try to have rdc prefix where
 * feasible."; AGENTS.md, "Names"). Stand-ins meant for Windows' own loader
 * keep the Windows name and are not listed. A new stand-in adds a row;
 * the stand-ins written before this table keep their names unless the
 * maintainers decide otherwise (AGENTS.md, "Names").
 */
#ifndef WK_ALIAS_H
#define WK_ALIAS_H

typedef struct WK_FILE_ALIAS {
    const char *Import;                 /* the module name as an image imports it, lower case */
    const char *File;                   /* the file opened first; Import is the fallback */
} WK_FILE_ALIAS;

static const WK_FILE_ALIAS WkFileAliases[] = {
    { "cng.sys", "rdccng.sys" },        /* design record 0116 */
};

/* Whether name, by any case, is the lower-case table name want. */
static __inline int WkAliasSame(const char *name, const char *want)
{
    for (; *name && *want; ++name, ++want) {
        char c = *name >= 'A' && *name <= 'Z' ? (char)(*name + 32) : *name;
        if (c != *want) return 0;
    }
    return !*name && !*want;
}

/* The rdc-prefixed file for an import name (by any case), or 0 when the
 * import has none and is opened by its own name alone. */
static __inline const char *WkAliasFile(const char *import)
{
    unsigned i;
    for (i = 0; i < sizeof(WkFileAliases) / sizeof(WkFileAliases[0]); ++i)
        if (WkAliasSame(import, WkFileAliases[i].Import)) return WkFileAliases[i].File;
    return 0;
}

/* The other name of an aliased pair, by either name (any case): the
 * rdc-prefixed file for the import name, the import name for that file;
 * 0 for a name in no pair. The loaders hold one provider for both names. */
static __inline const char *WkAliasPartner(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(WkFileAliases) / sizeof(WkFileAliases[0]); ++i) {
        if (WkAliasSame(name, WkFileAliases[i].Import)) return WkFileAliases[i].File;
        if (WkAliasSame(name, WkFileAliases[i].File)) return WkFileAliases[i].Import;
    }
    return 0;
}

#endif
