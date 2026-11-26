/* Host test of WKW120.VXD's platform adapter (src/kernel/wkw120vxd_plat.c;
 * design records 0039, section 3.5, and 0041, section 6), with the VMM's
 * and VXDLDR's thunks replaced: the heap asked for zeroed memory
 * (HEAPZEROINIT), the paths built under <Windows>\SYSTEM\WKW120\ with or
 * without the directory's trailing backslash, the library loaded with
 * PELDR_LOADFLAG_KEEP_INIT as _PELDR_LoadModuleEx's last argument, a
 * detector refused with -9 taken as absent, and nothing loaded at all when
 * the Windows directory is unknown, empty or too long.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *configDir;
static unsigned long heapFlags, loadFlags, loadList;
static char loaded[300];
static int loads, loadExs, frees;
static long loadAnswer;

#include "../kernel/wkw120vxd.h"
void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags)
{ heapFlags = flags; return calloc(1, bytes); }
void WK_CDECL WkW120HeapFree(void *address, unsigned long flags) { (void)flags; free(address); }
long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file, unsigned long list, unsigned long flags)
{ ++loadExs; strcpy(loaded, file); loadList = list; loadFlags = flags; *module = 1; return 0; }
long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list)
{ (void)list; ++loads; strcpy(loaded, file); *module = 2; return loadAnswer; }
long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list) { (void)module; (void)list; ++frees; return 0; }
void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{ (void)module; (void)name; (void)list; return 0; }
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{ (void)table; (void)module; (void)functions; (void)names; (void)ordinalBase; (void)nameList; (void)ordinals; (void)addresses; (void)list; return 0; }
long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list) { (void)table; (void)list; return 0; }
const char *WK_CDECL WkW120ConfigDirectory(void) { return configDir; }
void WK_CDECL WkW120Debug(const char *text) { (void)text; }
const WKW120_ENTRY WkW120Entries[1];
const unsigned short WkW120EntryCount = 0;
void WK_CDECL WkW120VxdRun(const WKW120_LOADER *loader, const WKW120_ENTRY *entries, unsigned short count)
{ (void)loader; (void)entries; (void)count; }

#define WkW120VxdDeviceInit WkW120VxdDeviceInitUnderTest
#include "../kernel/wkw120vxd_plat.c"

static void fresh(const char *dir)
{
    configDir = dir;
    wkFolderReady = 0; wkFolderOk = 0;
    loads = loadExs = frees = 0; loaded[0] = 0; loadAnswer = 0;
}

int main(void)
{
    unsigned long module = 0;
    void *p;
    static char longDir[300];

    p = wkAllocate(0, 16);
    CHECK(p && heapFlags == 1);
    wkFree(0, p);

    fresh("C:\\WINDOWS");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && module == 1);
    CHECK(!strcmp(loaded, "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"));
    CHECK(loadFlags == 4 && loadList == 0);
    fresh("C:\\WIN98\\");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0);
    CHECK(!strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKW120.SYS"));
    loadAnswer = -9;
    CHECK(wkDetect(0, 42) == 0 && !strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKD00042.SYS") && frees == 0);
    loadAnswer = 0;
    CHECK(wkDetect(0, 7) == 1 && frees == 1);
    loadAnswer = -2;
    CHECK(wkDetect(0, 7) == 1 && frees == 1);

    fresh(NULL);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == 1 && loads == 0);
    fresh("");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    memset(longDir, 'A', 250); longDir[250] = 0;
    fresh(longDir);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == 1 && loads == 0);

    if (failures) { printf("FAIL: %d of %d WKW120.VXD adapter checks\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.VXD adapter checks: zeroed heap, the paths under SYSTEM\\WKW120 with and without\n"
        "the directory's backslash, KEEP_INIT as the last argument, a detector refused as absent, and nothing\n"
        "loaded when the Windows directory is unknown, empty or too long.\n", checks);
    return 0;
}
