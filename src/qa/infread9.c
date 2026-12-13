/*
 * INFREAD9.EXE: the parse-only reading of RDC INF Converter's output
 * on Windows 98 SE and Me (design record 0111, section 12). The 9x setup
 * engine's own INF reader, SETUPX.DLL, lists what it would install from one
 * INF, with no device and no driver loaded:
 *
 *     INFREAD9 <inf path> <report path>
 *
 * writes to the report the INF's class, then the class driver list SETUPX
 * builds from that INF alone on a class-only device information block
 * (DI_ENUMSINGLEINF, the INF's path in atDriverPath, DiBuildClassDrvList:
 * the system's own models selection), and for each driver its install
 * section's CopyFiles and AddReg lines and the lines of each file list
 * those name, read with SETUPX's INF parser (IpOpen, IpFindFirstLine,
 * IpGetStringField). Nothing is installed or copied. A Win16 program, as
 * SETUPX is a 16-bit DLL; it has no console, so the report is a file.
 * Exit 0 when at least one driver is listed and every line was read, 1
 * when none is listed, 2 on an error: one the parser reports other than a
 * section's end or a key's absence, a file list a line names that is not
 * there, or a report that could not be written in full.
 *
 * SETUPX is looked up at run time, so the image imports only from KERNEL
 * and USER. The DEVICE_INFO and DRIVER_NODE layouts and the flag value
 * are the Windows 95 DDK's INC16/SETUPX.H (docs/legal-provenance.md). A
 * QA program; not in the kit.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <string.h>
#include "wkrt.h"

#define DI_ENUMSINGLEINF 0x00010000L
/* SETUPX.H's _ERR_IP values (IP_ERROR + n) the reader expects. */
#define ERR_IP_SECT_NOT_FOUND 109
#define ERR_IP_END_OF_SECTION 110
#define ERR_IP_LINE_NOT_FOUND 112
#define FIELD_CAP 260

/* Windows 95 DDK INC16/SETUPX.H: DRIVER_NODE and DEVICE_INFO. */
#pragma pack(push, 1)
typedef struct driverNode {
    struct driverNode FAR *Next;
    UINT Rank, InfType;
    unsigned InfDate;
    LPSTR Description, SectionName;
    UINT InfFileName, MfgName, ProviderName;
    DWORD Flags, PrivateData;
    LPSTR DrvDescription, HardwareID, CompatIDs;
} DRIVER_NODE;

typedef struct deviceInfo {
    UINT Size;
    struct deviceInfo FAR *Next;
    char Description[256];
    DWORD Devnode, RegKey;
    char RegSubkey[256];
    char ClassName[32];
    DWORD Flags;
    HWND Parent;
    DRIVER_NODE FAR *CompatDrvList, FAR *ClassDrvList, FAR *SelectedDriver;
    UINT DriverPath, TempInfFile;
    /* the rest of the structure is not read */
} DEVICE_INFO;
#pragma pack(pop)

typedef UINT (FAR PASCAL *CREATE_INFO)(DEVICE_INFO FAR * FAR *, LPCSTR, DWORD, DWORD, LPCSTR, LPCSTR, HWND);
typedef UINT (FAR PASCAL *DEVICE_CALL)(DEVICE_INFO FAR *);
typedef UINT (FAR PASCAL *IP_OPEN)(LPCSTR, UINT FAR *);
typedef UINT (FAR PASCAL *IP_CLOSE)(UINT);
typedef UINT (FAR PASCAL *IP_FIRST)(UINT, LPCSTR, LPCSTR, void FAR * FAR *);
typedef UINT (FAR PASCAL *IP_NEXT)(UINT, void FAR * FAR *);
typedef UINT (FAR PASCAL *IP_NEXT_MATCH)(UINT, LPCSTR, void FAR * FAR *);
typedef UINT (FAR PASCAL *IP_COUNT)(UINT, void FAR *, int FAR *);
typedef UINT (FAR PASCAL *IP_STRING)(UINT, void FAR *, int, LPSTR, int, int FAR *);

static CREATE_INFO createInfo;
static DEVICE_CALL buildClassList, destroyList;
static IP_OPEN ipOpen;
static IP_CLOSE ipClose;
static IP_FIRST ipFirst;
static IP_NEXT ipNext;
static IP_NEXT_MATCH ipNextMatch;
static IP_COUNT ipCount;
static IP_STRING ipString;
static FILE *report;
/* Set when some part of the listing could not be read. */
static int incomplete;

static void fault(const char *what, const char *name, UINT rc)
{
    fprintf(report, "error: %s %s (%u)\n", what, name, rc);
    incomplete = 1;
}

/* The end of a section or no (further) line with the key: not an error. */
static int ended(UINT rc)
{
    return rc == ERR_IP_END_OF_SECTION || rc == ERR_IP_LINE_NOT_FOUND;
}

static void farText(const char *label, LPCSTR text)
{
    char buffer[FIELD_CAP];
    if (text)
        lstrcpyn(buffer, text, sizeof(buffer));
    else
        buffer[0] = 0;
    fprintf(report, "%s%s\n", label, buffer);
}

static void atomText(const char *label, UINT atom)
{
    char buffer[FIELD_CAP];
    if (!atom || !GlobalGetAtomName((ATOM)atom, buffer, sizeof(buffer)))
        sprintf(buffer, "(atom %u)", atom);
    fprintf(report, "%s%s\n", label, buffer);
}

/* A multi-string (each ID ends with a NUL, the list with a second one) or
 * a single string. */
static void idList(const char *label, LPCSTR ids)
{
    char buffer[FIELD_CAP];
    fputs(label, report);
    while (ids && *ids) {
        lstrcpyn(buffer, ids, sizeof(buffer));
        fprintf(report, " %s", buffer);
        ids += lstrlen(ids) + 1;
    }
    fputs("\n", report);
}

static int field(UINT inf, void FAR *line, int index, char *out)
{
    int used = 0;
    out[0] = 0;
    return ipString(inf, line, index, out, FIELD_CAP, &used) == 0;
}

static int fieldCount(UINT inf, void FAR *line, const char *section)
{
    int count = 0;
    UINT rc = ipCount(inf, line, &count);
    if (rc != 0) {
        fault("IpGetFieldCount failed in", section, rc);
        return -1;
    }
    return count;
}

static int readField(UINT inf, void FAR *line, int index, char *out, const char *section)
{
    int used = 0;
    UINT rc;
    out[0] = 0;
    if ((rc = ipString(inf, line, index, out, FIELD_CAP, &used)) != 0) {
        fault("IpGetStringField failed in", section, rc);
        strcpy(out, "?");
        return 0;
    }
    return 1;
}

/* Every field of a line, key first, as SETUPX parses them. */
static void lineFields(UINT inf, void FAR *line, const char *indent, const char *section)
{
    char text[FIELD_CAP];
    int count = fieldCount(inf, line, section), i;
    fputs(indent, report);
    for (i = 0; i <= count; ++i) {
        readField(inf, line, i, text, section);
        fprintf(report, i ? ",%s" : "%s =", text);
    }
    fputs("\n", report);
}

/* The lines of the install section named KEY (CopyFiles or AddReg), and
 * for each section such a line names, that section's lines; for CopyFiles
 * an @file entry is one file. */
static void sectionLists(UINT inf, LPCSTR section, const char *key, unsigned *listed)
{
    void FAR *line, FAR *item;
    char name[FIELD_CAP];
    int count, i;
    UINT rc = ipFirst(inf, section, key, &line), next;
    while (rc == 0) {
        fprintf(report, "  %s:", key);
        count = fieldCount(inf, line, section);
        for (i = 1; i <= count; ++i) {
            readField(inf, line, i, name, section);
            fprintf(report, " %s", name);
        }
        fputs("\n", report);
        for (i = 1; i <= count; ++i) {
            if (!readField(inf, line, i, name, section) || !name[0])
                continue;
            if (name[0] == '@') {
                fprintf(report, "    file: %s\n", name + 1);
                ++*listed;
                continue;
            }
            fprintf(report, "    [%s]\n", name);
            next = ipFirst(inf, name, NULL, &item);
            while (next == 0) {
                lineFields(inf, item, "      ", name);
                if (key[0] == 'C')
                    ++*listed;
                next = ipNext(inf, &item);
            }
            /* An empty list ends at once; a list not there is an error. */
            if (next == ERR_IP_SECT_NOT_FOUND)
                fault("the INF has no section", name, next);
            else if (!ended(next))
                fault("could not read section", name, next);
        }
        rc = ipNextMatch(inf, key, &line);
    }
    /* The parser may keep no empty section: an install section with no
     * lines and one not there read alike, and neither lists a file. */
    if (rc == ERR_IP_SECT_NOT_FOUND)
        fprintf(report, "  [%s] has no lines\n", section);
    else if (!ended(rc))
        fault("could not read install section", section, rc);
}

static FARPROC entry(HINSTANCE module, const char *name)
{
    FARPROC p = GetProcAddress(module, name);
    if (!p)
        fprintf(report, "error: SETUPX.DLL exports no %s\n", name);
    return p;
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR args, int show)
{
    static char line[2 * FIELD_CAP], className[FIELD_CAP];
    char *path, *out, *space;
    HINSTANCE setup;
    DEVICE_INFO FAR *info = NULL;
    DRIVER_NODE FAR *node;
    UINT inf = 0, rc, atom = 0;
    void FAR *versionLine;
    unsigned drivers = 0, listed;
    int result = 2;
    (void)app; (void)previous; (void)show;
    lstrcpyn(line, args, sizeof(line));
    path = line;
    while (*path == ' ')
        ++path;
    space = strchr(path, ' ');
    if (!space)
        return 2;
    *space = 0;
    out = space + 1;
    while (*out == ' ')
        ++out;
    if (!*path || !*out || strchr(out, ' '))
        return 2;
    report = fopen(out, "w");
    if (!report)
        return 2;
    fprintf(report, "INF: %s\n", path);
    setup = LoadLibrary("SETUPX.DLL");
    if ((UINT)setup < 32) {
        fprintf(report, "error: SETUPX.DLL is not available (%u)\n", (UINT)setup);
        fclose(report);
        return 2;
    }
    createInfo = (CREATE_INFO)entry(setup, "DICREATEDEVICEINFO");
    buildClassList = (DEVICE_CALL)entry(setup, "DIBUILDCLASSDRVLIST");
    destroyList = (DEVICE_CALL)entry(setup, "DIDESTROYDEVICEINFOLIST");
    ipOpen = (IP_OPEN)entry(setup, "IPOPEN");
    ipClose = (IP_CLOSE)entry(setup, "IPCLOSE");
    ipFirst = (IP_FIRST)entry(setup, "IPFINDFIRSTLINE");
    ipNext = (IP_NEXT)entry(setup, "IPFINDNEXTLINE");
    ipNextMatch = (IP_NEXT_MATCH)entry(setup, "IPFINDNEXTMATCHLINE");
    ipCount = (IP_COUNT)entry(setup, "IPGETFIELDCOUNT");
    ipString = (IP_STRING)entry(setup, "IPGETSTRINGFIELD");
    if (!createInfo || !buildClassList || !destroyList || !ipOpen || !ipClose || !ipFirst ||
        !ipNext || !ipNextMatch || !ipCount || !ipString)
        goto done;
    if ((rc = ipOpen(path, &inf)) != 0) {
        fprintf(report, "error: IpOpen failed (%u)\n", rc);
        inf = 0;
        goto done;
    }
    if ((rc = ipFirst(inf, "Version", "Class", &versionLine)) != 0 ||
        !field(inf, versionLine, 1, className)) {
        fprintf(report, "error: the INF names no class (%u)\n", rc);
        goto done;
    }
    fprintf(report, "Class: %s\n", className);
    if ((rc = createInfo(&info, NULL, 0, 0, NULL, className, NULL)) != 0 || !info) {
        fprintf(report, "error: DiCreateDeviceInfo failed (%u)\n", rc);
        info = NULL;
        goto done;
    }
    atom = GlobalAddAtom(path);
    if (!atom) {
        fputs("error: GlobalAddAtom failed\n", report);
        goto done;
    }
    info->DriverPath = atom;
    info->Flags |= DI_ENUMSINGLEINF;
    if ((rc = buildClassList(info)) != 0) {
        fprintf(report, "error: DiBuildClassDrvList failed (%u)\n", rc);
        goto done;
    }
    for (node = info->ClassDrvList; node; node = node->Next) {
        fprintf(report, "Driver %u: ", drivers++);
        farText("", node->Description);
        atomText("  Manufacturer: ", node->MfgName);
        atomText("  Provider: ", node->ProviderName);
        farText("  Description: ", node->DrvDescription);
        atomText("  INF: ", node->InfFileName);
        farText("  Section: ", node->SectionName);
        idList("  Hardware ID:", node->HardwareID);
        idList("  Compatible IDs:", node->CompatIDs);
        fprintf(report, "  Rank: %u  Flags: 0x%08lX\n", node->Rank, node->Flags);
        listed = 0;
        if (node->SectionName) {
            sectionLists(inf, node->SectionName, "CopyFiles", &listed);
            sectionLists(inf, node->SectionName, "AddReg", &listed);
        }
        fprintf(report, "    files listed: %u\n", listed);
    }
    fprintf(report, "Drivers: %u\n", drivers);
    result = incomplete ? 2 : drivers ? 0 : 1;
    if (incomplete)
        fputs("error: the listing is incomplete\n", report);
done:
    /* Once the block holds the atom it is left to SETUPX, whose release
     * of atDriverPath SETUPX.H does not describe; a QA run in a disposable
     * guest leaks at most one atom. */
    if (info)
        destroyList(info);
    else if (atom)
        GlobalDeleteAtom((ATOM)atom);
    if (inf)
        ipClose(inf);
    FreeLibrary(setup);
    /* A report not written in full is no reading. */
    if (ferror(report))
        result = 2;
    if (fclose(report) != 0)
        result = 2;
    return result;
}
