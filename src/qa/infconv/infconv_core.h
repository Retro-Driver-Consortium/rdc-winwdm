/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef INFCONV_CORE_H
#define INFCONV_CORE_H
#include <stddef.h>

/* S10: the end of a /devices description of a model line the INF has
 * commented out (draft wording). */
#define INFCONV_COMMENTED_ROW " (commented out in the INF)"

typedef struct {
    const char *id, *name;
    unsigned major, minor, build, x64_minor;
    int x64, nt;
} InfConvTarget;

extern const InfConvTarget InfConvTargets[];
extern const size_t InfConvTargetCount;

typedef struct {
    unsigned short module;
    /* One class code per generated profile, in the header's column order. */
    const char *name, *profiles;
} InfConvName;

typedef struct {
    const char *name;
    unsigned profiles;
} InfConvModule;

typedef struct {
    const InfConvModule *modules;
    size_t module_count;
    /* Sort module names case-insensitively and rows by module ID, then name. */
    const InfConvName *names;
    size_t name_count;
} InfConvCatalog;

typedef int (*InfConvVisit)(void *arg, const char *name, int folder);

/* The running system as INFCONV.LOG records it. platform: 1 the 9x
 * family, 2 NT. language: the user default language ID; codepage: the
 * ANSI code page. extra: a service pack text or NULL. */
typedef struct {
    unsigned long major, minor, build;
    unsigned platform, language, codepage;
    int x64;
    const char *extra;
} InfConvSystem;

/* The tool's version, and the build string a build sets with
 * -DINFCONV_BUILD="..." (INFCONV.LOG's first line). */
extern const char InfConvVersion[];
extern const char InfConvBuild[];

typedef struct {
    void *context;
    /* read: 1 file, 0 absent, -1 read error. Release successful reads
     * with release. list visits immediate children and fails if a visitor
     * fails. write creates a new file exclusively and cleans up its own
     * partial write on failure. Paths use native ANSI bytes and '/' or '\'. */
    int (*read)(void *, const char *, const unsigned char **, size_t *);
    void (*release)(void *, const unsigned char *);
    int (*write)(void *, const char *, const void *, size_t);
    int (*list)(void *, const char *, InfConvVisit, void *);
    int (*mkdir)(void *, const char *);
    /* exists: 1 present, 0 absent, -1 query failed. remove undoes only
     * a file or empty folder this run created. */
    int (*exists)(void *, const char *);
    int (*remove)(void *, const char *, int folder);
    /* Resolve absolute paths including existing aliases and links, even
     * when the last components do not exist. Return malloc-owned storage.
     * The front end must prevent link substitution during writes. */
    char *(*absolute)(void *, const char *);
    /* Return the running target ID, or NULL on an unsupported system.
     * retail/OSR2 both use "w95"; build distinguishes them. */
    const char *(*system)(void *, int *x64, unsigned long *build);
    /* Optional: 1 exported, 0 absent in a known module, -1 unavailable.
     * Ordinals are requested as "#123". Only called for the running NT. */
    int (*exports)(void *, const char *module, const char *name);
    /* Optional language ID for localized string-token lookup (e.g. 0409). */
    unsigned (*language)(void *);
    /* Same contract for both calls: report the byte size excluding NUL
     * and whether substitution was needed. With dst == NULL, size only. */
    int (*ansi)(void *, const unsigned short *, size_t, char *dst,
                size_t capacity, size_t *size, int *loss);
    void (*output)(void *, const char *);
    const InfConvCatalog *catalog; /* NULL uses the shipped catalog. */
    /* Optional: fill the running system's details for INFCONV.LOG; return
     * 1 when filled. NULL logs only what system gives. */
    int (*sysinfo)(void *, InfConvSystem *);
    /* Optional: an INF read as ANSI bytes of the running system's code
     * page, to UTF-16 (MultiByteToWideChar). With dst == NULL, count only.
     * NULL decodes as Windows-1252. */
    int (*unicode)(void *, const char *, size_t, unsigned short *dst,
                   size_t capacity, size_t *count);
    /* Optional: hold a folder the run is about to write into, so that it
     * cannot be renamed, deleted or replaced by a link (nor can the folders
     * above it) until unpin. 1 held and a plain folder, 0 not a plain
     * folder (a link, junction, mount point or file), -1 query failed.
     * The core checks the held folder's resolved path itself as well;
     * without pin that check alone stands. */
    int (*pin)(void *, const char *folder);
    /* Optional: release every held folder. Called once per run: on failure
     * after the run's own files are removed and before its folders are,
     * since a held folder cannot be removed. */
    void (*unpin)(void *);
    /* Optional: read a leaf in the running system's native drivers directory.
     * Pass NULL for both outputs to check only whether the file exists.
     * 1 file, 0 absent, -1 error. Release successful reads with release. */
    int (*driver)(void *, const char *leaf, const unsigned char **, size_t *);
    /* Optional: compare service names and ImagePath leaves case-insensitively.
     * 1 if another service names leaf, 0 if none, -1 if the services cannot
     * be read. NULL means no other user. */
    int (*image_user)(void *, const char *leaf, const char *service);
} InfConvIO;

/* argv[0] is the program. On return, *missing is NULL or an owned CRLF
 * text block; release it with InfConvFree. Passing missing == NULL is OK. */
int InfConvRun(int argc, const char *const *argv, const InfConvIO *io,
               char **missing);
void InfConvFree(char *text);

/* The window's output folder field: 1 when it holds a folder the user
 * picked or typed (not empty and not the last default the window filled
 * in), which a change of target or bitness then keeps; 0 when the default
 * is to follow the choices. */
int InfConvKeepOut(const char *now, const char *last_default);

#endif
