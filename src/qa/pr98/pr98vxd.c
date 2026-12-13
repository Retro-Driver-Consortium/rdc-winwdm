/* PR98.VXD, the trace-only probe VxD of reading R1 (design record 0113,
 * sections 3.2 and 7). Test code only.
 *
 * Device_Init, in order, each step logged to the debug console:
 *  1. one detector image per kernel name of section 2 (PRD01.SYS to
 *     PRD11.SYS, each importing one name and exporting its address cell):
 *     bound means the name is published, and the bound address is compared
 *     with WKW120.SYS's export of the same name to name the provider;
 *     PELDR_ERR_IMAGE_UNDEFINEDIMPORT means absent; any other answer ends
 *     the pass;
 *  2. PR98LIB.SYS, loaded resident, gives an implementation of each absent
 *     name; one table per module (ntoskrnl.exe, hal.dll) of the absent
 *     names only is registered with _PELDR_AddExportTable;
 *  3. WKNDIS.SYS, the production host image, is loaded resident with
 *     _PELDR_LoadModuleEx and PELDR_LOADFLAG_KEEP_INIT, as section 3.2
 *     loads it; the answer says whether its whole import set binds.
 * Init_Complete: each probe node of the run is located; one that has a
 * problem gets CM_Setup_DevNode with CM_SETUP_DEVNODE_READY (section 3.2,
 * step 4), its status logged before and after.
 * Init_Complete first reads PR98IMG.SYS with IFSMgr ring-0 file I/O (at
 * Device_Init that read did not return on 98 SE), for the stub probe.
 * Sys_Critical_Init arms FailOnce, so that the stub probe's first entry fails
 * and the retry is exercised on every start.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define PR98_TRACE_BODY
#include "pr98.h"

long __cdecl Pr98LoadModuleEx(unsigned long *module, const char *file, unsigned long list, unsigned long flags);
long __cdecl Pr98LoadModule(unsigned long *module, const char *file, unsigned long list);
unsigned long __cdecl Pr98GetModuleHandle(const char *name);
long __cdecl Pr98FreeModule(unsigned long module, unsigned long list);
void *__cdecl Pr98GetProcAddress(unsigned long module, const char *name, unsigned long list);
long __cdecl Pr98AddExportTable(unsigned long *table, const char *module, unsigned long functions,
    unsigned long names, unsigned long base, const char **nameList, const unsigned short *ordinals,
    void **addresses, unsigned long list);
unsigned long __cdecl Pr98LocateDevNode(unsigned long *node, const char *id, unsigned long flags);
unsigned long __cdecl Pr98SetupDevNode(unsigned long node, unsigned long flags);
unsigned long __cdecl Pr98GetDevNodeStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags);
unsigned long __cdecl Pr98Now(void);
long __cdecl Pr98ReadFile(const char *path, void *buffer, unsigned long size);

#define KEEP_INIT 4UL                   /* VXDLDR.H, PELDR_LOADFLAG_KEEP_INIT */
#define UNDEFINED_IMPORT (-9L)          /* VXDLDR.H, PELDR_ERR_IMAGE_UNDEFINEDIMPORT */
#define DN_HAS_PROBLEM 0x400UL          /* CONFIGMG.H */
#define SETUP_READY 0UL                 /* CONFIGMG.H, CM_SETUP_DEVNODE_READY */
#define DIR "C:\\WINDOWS\\SYSTEM\\PR98\\"
#define TAG "VXD"

PR98_STATE Pr98State = { PR98_TAG, PR98_PHASE_NONE, Pr98Now, 0, 0, 0, 0, 0, 0, 0 };
static unsigned char imageBytes[0x8000];

typedef struct {
    const char *Module;
    const char *Name;
    const char *Implementation;         /* PR98LIB.SYS's export */
} NAME_ROW;

/* Section 2's eleven names, in the order of the detectors PRD01 to PRD11. */
static const NAME_ROW rows[] = {
    { "hal.dll", "HalGetBusDataByOffset", "Pr98HalGetBusDataByOffset" },
    { "ntoskrnl.exe", "ExInterlockedAddLargeInteger", "Pr98ExInterlockedAddLargeInteger" },
    { "ntoskrnl.exe", "ExInterlockedAddUlong", "Pr98ExInterlockedAddUlong" },
    { "ntoskrnl.exe", "ExInterlockedInsertHeadList", "Pr98ExInterlockedInsertHeadList" },
    { "ntoskrnl.exe", "ExInterlockedInsertTailList", "Pr98ExInterlockedInsertTailList" },
    { "ntoskrnl.exe", "ExInterlockedRemoveHeadList", "Pr98ExInterlockedRemoveHeadList" },
    { "ntoskrnl.exe", "KeGetRecommendedSharedDataAlignment", "Pr98KeGetRecommendedSharedDataAlignment" },
    { "ntoskrnl.exe", "KeNumberProcessors", "Pr98KeNumberProcessors" },
    { "ntoskrnl.exe", "MmMapLockedPagesSpecifyCache", "Pr98MmMapLockedPagesSpecifyCache" },
    { "ntoskrnl.exe", "RtlUpcaseUnicodeString", "Pr98RtlUpcaseUnicodeString" },
    { "ntoskrnl.exe", "SeSinglePrivilegeCheck", "Pr98SeSinglePrivilegeCheck" },
};
#define NAME_COUNT (sizeof(rows) / sizeof(rows[0]))

/* The nodes of the run (the rig seeds both PCI forms; one is the system's). */
static const char *const nodes[] = {
    "PCI\\VEN_1B36&DEV_0005&SUBSYS_11001AF4&REV_00\\BUS_00&DEV_06&FUNC_00",
    "PCI\\VEN_1B36&DEV_0005\\BUS_00&DEV_06&FUNC_00",
    "ROOT\\*PR98ANC\\0000",
    "PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_00&DEV_05&FUNC_00",
    "PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_00&DEV_09&FUNC_00",
};

static int present[NAME_COUNT];
/* The registered tables point into these for the life of the system. */
static const char *tableNames[2][NAME_COUNT];
static unsigned short tableOrdinals[2][NAME_COUNT];
static void *tableAddresses[2][NAME_COUNT];

static void stamp(const char *what)
{
    pr98Line(TAG, what, Pr98Now());
}

static void path(char *out, const char *file)
{
    const char *p = DIR;
    while (*p) *out++ = *p++;
    while ((*out++ = *file++) != 0) {}
}

static int detect(void)
{
    unsigned long w120 = Pr98GetModuleHandle("WKW120.SYS");
    unsigned i;
    pr98Line(TAG, "WKW120.SYS handle", w120);
    for (i = 0; i < NAME_COUNT; ++i) {
        char file[64], name[12] = "PRD00.SYS";
        unsigned long module = 0;
        long rc;
        name[3] = (char)('0' + (i + 1) / 10);
        name[4] = (char)('0' + (i + 1) % 10);
        path(file, name);
        rc = Pr98LoadModule(&module, file, 0);
        if (rc == 0 && module) {
            void **cell = (void **)Pr98GetProcAddress(module, "WkDetectedImport", 0);
            void *bound = cell ? *cell : 0;
            void *w = w120 ? Pr98GetProcAddress(w120, rows[i].Name, 0) : 0;
            present[i] = 1;
            pr98Text(TAG, "present", rows[i].Name);
            pr98Line(TAG, "  bound address", (unsigned long)bound);
            pr98Text(TAG, "  provider", w && w == bound ? "WKW120.SYS" : "system");
            Pr98FreeModule(module, 0);
        } else if (rc == UNDEFINED_IMPORT) {
            pr98Text(TAG, "absent", rows[i].Name);
        } else {
            pr98Text(TAG, "detector error for", rows[i].Name);
            pr98Line(TAG, "  rc", (unsigned long)rc);
            return 0;
        }
    }
    return 1;
}

/* Module names compared by text: the build pools no strings. */
static int same(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static int publish(void)
{
    static const char *const modules[2] = { "hal.dll", "ntoskrnl.exe" };
    unsigned long lib = 0, table;
    char file[64];
    unsigned m, i;
    long rc;
    path(file, "PR98LIB.SYS");
    rc = Pr98LoadModuleEx(&lib, file, 0, KEEP_INIT);
    pr98Line(TAG, "PR98LIB.SYS load rc", (unsigned long)rc);
    if (rc != 0 || !lib) return 0;
    for (m = 0; m < 2; ++m) {
        unsigned long n = 0;
        for (i = 0; i < NAME_COUNT; ++i) {
            void *address;
            if (present[i] || !same(rows[i].Module, modules[m])) continue;
            address = Pr98GetProcAddress(lib, rows[i].Implementation, 0);
            if (!address) {
                pr98Text(TAG, "library lacks", rows[i].Implementation);
                return 0;
            }
            tableNames[m][n] = rows[i].Name;
            tableOrdinals[m][n] = (unsigned short)n;
            tableAddresses[m][n] = address;
            ++n;
        }
        if (!n) continue;
        table = 0;
        rc = Pr98AddExportTable(&table, modules[m], n, n, 1, tableNames[m], tableOrdinals[m],
                                tableAddresses[m], 0);
        pr98Text(TAG, "table for", modules[m]);
        pr98Line(TAG, "  names", n);
        pr98Line(TAG, "  rc", (unsigned long)rc);
        if (rc != 0) return 0;
        Pr98State.TableNames += n;
    }
    return 1;
}

static void loadHost(void)
{
    unsigned long host = 0;
    char file[64];
    path(file, "WKNDIS.SYS");
    stamp("WKNDIS.SYS load start ms");
    Pr98State.HostLoad = Pr98LoadModuleEx(&host, file, 0, KEEP_INIT);
    pr98Line(TAG, "WKNDIS.SYS load rc", (unsigned long)Pr98State.HostLoad);
    if (Pr98State.HostLoad == 0 && host) {
        pr98Line(TAG, "  DllInitialize", (unsigned long)Pr98GetProcAddress(host, "DllInitialize", 0));
        pr98Line(TAG, "  WkNdisNodes", (unsigned long)Pr98GetProcAddress(host, "WkNdisNodes", 0));
        pr98Line(TAG, "  NdisMRegisterMiniport", (unsigned long)Pr98GetProcAddress(host, "NdisMRegisterMiniport", 0));
    }
}

static void retry(void)
{
    unsigned i;
    for (i = 0; i < sizeof(nodes) / sizeof(nodes[0]); ++i) {
        unsigned long node = 0, status = 0, problem = 0, rc, attempt;
        rc = Pr98LocateDevNode(&node, nodes[i], 0);
        if (rc != 0 || !node) continue;
        Pr98GetDevNodeStatus(&status, &problem, node, 0);
        pr98Text(TAG, "node", nodes[i]);
        pr98Line(TAG, "  status", status);
        pr98Line(TAG, "  problem", problem);
        for (attempt = 0; attempt < 3 && (status & DN_HAS_PROBLEM); ++attempt) {
            ++Pr98State.RetryCalls;
            rc = Pr98SetupDevNode(node, SETUP_READY);
            pr98Line(TAG, "  CM_Setup_DevNode rc", rc);
            status = problem = 0;
            Pr98GetDevNodeStatus(&status, &problem, node, 0);
            pr98Line(TAG, "  status after", status);
            pr98Line(TAG, "  problem after", problem);
        }
    }
}

void __cdecl Pr98Control(unsigned long message)
{
    switch (message) {
    case 0:                             /* Sys_Critical_Init */
        Pr98State.Phase = PR98_PHASE_CRITICAL;
        Pr98State.FailOnce = 3;          /* bit 0 the PCI stub, bit 1 the anchor */
        stamp("Sys_Critical_Init ms");
        break;
    case 1:                             /* Device_Init */
        Pr98State.Phase = PR98_PHASE_DEVICE_INIT;
        stamp("Device_Init start ms");
        if (detect() && publish()) loadHost();
        else pr98Put("PR98 VXD pass ended early\r\n");
        stamp("Device_Init end ms");
        Pr98State.Phase = PR98_PHASE_DEVICE_DONE;
        break;
    case 2:                             /* Init_Complete */
        Pr98State.Phase = PR98_PHASE_INIT_COMPLETE;
        stamp("Init_Complete start ms");
        pr98Line(TAG, "stub entries so far", Pr98State.StubEntries);
        {
            char file[64];
            long n;
            path(file, "PR98IMG.SYS");
            n = Pr98ReadFile(file, imageBytes, sizeof(imageBytes));
            pr98Line(TAG, "PR98IMG.SYS read by IFSMgr ring-0 I/O, bytes", (unsigned long)n);
            if (n > 0) {
                Pr98State.Image = imageBytes;
                Pr98State.ImageSize = (unsigned long)n;
            }
        }
        retry();
        stamp("Init_Complete end ms");
        break;
    case 0x31:                          /* Kernel32_Initialized */
        stamp("Kernel32_Initialized ms");
        pr98Line(TAG, "stub entries", Pr98State.StubEntries);
        break;
    default:
        break;
    }
}
