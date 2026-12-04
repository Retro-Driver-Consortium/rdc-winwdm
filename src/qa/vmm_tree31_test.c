/* Host test of the Windows 3.x device tree (src/kernel/vxd_tree31.c, design
 * record 0009, sections 3.3 and 3.5): a model configuration space walked
 * (two buses behind bridges, a multifunction device, BARs of each kind, a
 * 64-bit BAR with a high half and without, I/O above FFFFh); nodes only for
 * the hardware IDs the settings name; the BARs and the command register as
 * they were after every probe, decoding off while a BAR is probed, a
 * refused BAR failing the start; every image read before the first start
 * and none after, each read once; the images served to the reads of
 * loadImage and freed at the close; a child reported, started from a
 * preloaded image, and removed with its parent; the hardware and software
 * keys as Windows 95 relates them; twenty images and each allocation of the
 * start refused in turn; usbd.sys, named by Preload, found through the
 * loader's folders for it (vxd_modlib.h; design record 0024).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "vxd_tree31.h"
#include "vxd_ini31.h"
#include "vxd_modlib.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ------------------------------------------------------- stand-ins */

static long outstanding;
static long allocations, failAllocation = -1;   /* the allocation refused, counted from 0 */
PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p;
    if (allocations++ == failAllocation) return NULL;
    p = calloc(1, bytes ? bytes : 1);
    if (p) ++outstanding;
    return p;
}
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }
static char logText[8192];
VOID WkPlatDebug(PCSTR text) { if (strlen(logText) + strlen(text) < sizeof(logText)) strcat(logText, text); }
const char *WkWindowsDirectory(void) { return "C:\\WINDOWS\\"; }
const WK_TREE *WkTree;

/* The platform's registry over the settings, as vxd_plat31.c routes it on VMM 3.x. */
LONG WkPlatRegOpenKey(WK_HKEY p, PCSTR s, WK_HKEY *r) { return WkIni31RegOpenKey(p, s, r); }
LONG WkPlatRegCreateKey(WK_HKEY p, PCSTR s, WK_HKEY *r) { return WkIni31RegCreateKey(p, s, r); }
LONG WkPlatRegCloseKey(WK_HKEY k) { return WkIni31RegCloseKey(k); }
LONG WkPlatRegQueryValue(WK_HKEY k, PCSTR n, PULONG t, PVOID d, PULONG b) { return WkIni31RegQueryValue(k, n, t, d, b); }
LONG WkPlatRegSetValue(WK_HKEY k, PCSTR n, ULONG t, const VOID *d, ULONG b) { return WkIni31RegSetValue(k, n, t, d, b); }
LONG WkPlatRegEnumKey(WK_HKEY k, ULONG i, PSTR n, ULONG c) { return WkIni31RegEnumKey(k, i, n, c); }

/* The model configuration space: each function's 256 bytes, the writable
 * bits of each BAR (0 where none is implemented). */
typedef struct {
    ULONG Bus, Dev, Fn;
    UCHAR Cfg[256];
    ULONG Writable[6], Fixed[6];       /* the bits a write changes, the rest */
} FN;
static FN fns[16];
static int fnCount, probedWhileDecoding, barWrites;

static FN *fnAt(ULONG b, ULONG d, ULONG f)
{
    int i;
    for (i = 0; i < fnCount; ++i) if (fns[i].Bus == b && fns[i].Dev == d && fns[i].Fn == f) return &fns[i];
    return NULL;
}
static ULONG get(FN *f, ULONG o, ULONG w) { ULONG v = 0; memcpy(&v, f->Cfg + o, w); return v; }
static void put(FN *f, ULONG o, ULONG w, ULONG v) { memcpy(f->Cfg + o, &v, w); }
ULONG WkPciRead(ULONG bus, ULONG device, ULONG function, ULONG offset, PVOID buffer, ULONG length)
{
    FN *f = fnAt(bus, device, function);
    if (!f) { memset(buffer, 0xFF, length); return length; }
    memcpy(buffer, f->Cfg + offset, length);
    return length;
}
ULONG WkPciWrite(ULONG bus, ULONG device, ULONG function, ULONG offset, const VOID *buffer, ULONG length)
{
    FN *f = fnAt(bus, device, function);
    ULONG v = 0;
    if (!f) return 0;
    memcpy(&v, buffer, length);
    if (offset >= 0x10 && offset < 0x28 && length == 4) {
        ULONG i = (offset - 0x10) / 4;
        ++barWrites;
        if (get(f, 0x04, 2) & 3) ++probedWhileDecoding;
        put(f, offset, 4, (v & f->Writable[i]) | f->Fixed[i]);
        return length;
    }
    memcpy(f->Cfg + offset, buffer, length);
    return length;
}

static FN *addFn(ULONG b, ULONG d, ULONG f, ULONG vendor, ULONG device, ULONG header)
{
    FN *x = &fns[fnCount++];
    memset(x, 0, sizeof(*x));
    x->Bus = b; x->Dev = d; x->Fn = f;
    put(x, 0x00, 2, vendor);
    put(x, 0x02, 2, device);
    put(x, 0x04, 2, 0x0007);           /* I/O, memory, bus master on */
    put(x, 0x0E, 1, header);
    return x;
}
static void bar(FN *x, ULONG i, ULONG value, ULONG writable) { put(x, 0x10 + 4 * i, 4, value); x->Writable[i] = writable; x->Fixed[i] = value & ~writable; }

/* MS-DOS names: case is not significant. */
static int sameName(const char *a, const char *b)
{
    while (*a && toupper((unsigned char)*a) == toupper((unsigned char)*b)) ++a, ++b;
    return !*a && !*b;
}
static int hasName(const char *path, const char *file)
{
    size_t p = strlen(path), f = strlen(file);
    return p >= f && sameName(path + p - f, file);
}

/* The images on the model disk. */
typedef struct { const char *Path; ULONG Size; } FILEON;
static const FILEON disk[] = {
    { "C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", 5000 },
    { "C:\\WINDOWS\\SYSTEM\\WKAUD.SYS", 300 },
    { "C:\\WINDOWS\\SYSTEM\\WKCHILD.SYS", 1200 },
    { "C:\\WINDOWS\\SYSTEM\\BAD.SYS", 100 },
    { "C:\\WINDOWS\\SYSTEM\\USBD.SYS", 6144 },
};
static char readsDone[8][64];
static int readCount, readsAtFirstNew = -1;
static BOOLEAN readFile(PCSTR path, PUCHAR *bytes, PULONG size)
{
    unsigned i, j;
    if (readCount < 8) strncpy(readsDone[readCount], path, 63);
    ++readCount;
    for (i = 0; i < sizeof(disk) / sizeof(disk[0]); ++i)
        if (sameName(disk[i].Path, path)) {
            *bytes = WkPoolAllocate(disk[i].Size);
            if (!*bytes) return FALSE;
            for (j = 0; j < disk[i].Size; ++j) (*bytes)[j] = (UCHAR)(i * 31 + j);
            *size = disk[i].Size;
            return TRUE;
        }
    /* IMGnn.SYS: 100 bytes of nn each. */
    i = (unsigned)strlen(path);
    if (i > 9 && !strncmp(path + i - 9, "IMG", 3)) {
        *bytes = WkPoolAllocate(100);
        if (!*bytes) return FALSE;
        memset(*bytes, (path[i - 6] - '0') * 10 + (path[i - 5] - '0'), 100);
        *size = 100;
        return TRUE;
    }
    return FALSE;
}
static int readOf(const char *file)
{
    int i, n = 0;
    for (i = 0; i < readCount && i < 8; ++i) n += hasName(readsDone[i], file);
    return n;
}

/* The Plug and Play manager, as far as the tree sees it: WkPnpNewDevnode's
 * calls (vxd_pnp.c), the handler's CONFIG_START asking for the resources,
 * and loadImage's reads. */
typedef struct {
    WK_DEVNODE Devnode;
    char Id[200], Driver[64];
    WK_CMCONFIG Config;
    int Started, ImageBytes;
} MNODE;
static MNODE mnodes[16];
static int mcount;
static WK_CONFIGRET __cdecl handler(unsigned long function, unsigned long sub, WK_DEVNODE devnode,
    unsigned long ref, unsigned long flags)
{
    MNODE *m = &mnodes[ref];
    (void)sub; (void)flags;
    CHECK(m->Devnode == devnode);
    if (function != WK_CONFIG_START) return WK_CR_DEFAULT;
    CHECK(WkTree->GetAllocLogConf(&m->Config, devnode, 0) == WK_CR_SUCCESS);
    ++m->Started;
    return WK_CR_SUCCESS;
}
static void loadImage(MNODE *m)
{
    char path[260];
    ULONG h, size, done = 0, n;
    unsigned char buffer[700];
    snprintf(path, sizeof(path), "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\%s", m->Driver);
    CHECK(WkTree31ImageOpen(path) == 0);
    snprintf(path, sizeof(path), "C:\\WINDOWS\\SYSTEM\\%s", m->Driver);
    h = WkTree31ImageOpen(path);
    if (!h) return;
    size = WkTree31ImageSize(h);
    while (done < size && (n = WkTree31ImageRead(h, done, buffer, sizeof(buffer))) != 0) {
        CHECK(buffer[0] == (UCHAR)(done + (strstr(path, "EDU") ? 0 : strstr(path, "AUD") ? 31 : 62)));
        done += n;
    }
    CHECK(WkTree31ImageRead(h, size, buffer, 1) == 0);
    WkTree31ImageClose(h);
    m->ImageBytes = (int)done;
}
WK_CONFIGRET WkPnpNewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    MNODE *m = &mnodes[mcount];
    unsigned long bytes = sizeof(m->Driver), status = 0, problem = 0;
    CHECK(loadType == WK_DLVXD_LOAD_DRIVER);
    if (readsAtFirstNew < 0) readsAtFirstNew = readCount;
    CHECK(WkTree->GetDeviceID(devnode, m->Id, sizeof(m->Id), 0) == WK_CR_SUCCESS);
    if (WkTree->ReadRegistryValue(devnode, NULL, "NTMPDriver", 1, m->Driver, &bytes, WK_CM_REGISTRY_SOFTWARE) != WK_CR_SUCCESS)
        return WK_CR_FAILURE;
    CHECK(WkTree->GetDevNodeStatus(&status, &problem, devnode, 0) == WK_CR_SUCCESS && !(status & WK_DN_DRIVER_LOADED));
    m->Devnode = devnode;
    ++mcount;
    CHECK(WkTree->RegisterDeviceDriver(devnode, handler, (unsigned long)(m - mnodes), 3) == WK_CR_SUCCESS);
    return WK_CR_SUCCESS;
}
static MNODE *mnodeOf(const char *id)
{
    int i;
    for (i = 0; i < mcount; ++i) if (!strcmp(mnodes[i].Id, id)) return &mnodes[i];
    return NULL;
}

/* A hosted bus driver's enumeration: one child, and a grandchild under it. */
static WK_DEVNODE childDevnode, grandchildDevnode;
static WK_CONFIGRET __cdecl enumerate(unsigned long function, unsigned long sub, WK_DEVNODE child,
    WK_DEVNODE parent, unsigned long flags)
{
    static const char ids[] = "WDMQA\\CHILD";
    (void)sub; (void)child; (void)flags;
    if (function != WK_CONFIG_ENUMERATE) return WK_CR_DEFAULT;
    CHECK(WkTree->CreateDevNode(&childDevnode, "WDMQA\\CHILD\\0000", parent, 0) == WK_CR_SUCCESS);
    CHECK(WkTree->WriteRegistryValue(childDevnode, NULL, "HardwareID", 1, ids, sizeof(ids), WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS);
    CHECK(WkTree->CreateDevNode(&grandchildDevnode, "WDMQA\\GRAND\\0000", childDevnode, 0) == WK_CR_SUCCESS);
    return WK_CR_SUCCESS;
}

static const char *lines[] = {
    /* bus 2, device 5: named by its longest ID */
    "Enum\\PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00\\Driver=sz:WDMQA\\0000",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:WKEDU.SYS",
    /* bus 0, device 2: function 0 by VEN&DEV, function 1 by VEN&DEV&REV, one image */
    "Enum\\PCI\\VEN_8086&DEV_2415\\BUS_00&DEV_02&FUNC_00\\Driver=sz:MEDIA\\0000",
    "Enum\\PCI\\VEN_8086&DEV_2416&REV_02\\BUS_00&DEV_02&FUNC_01\\Driver=sz:MEDIA\\0001",
    "System\\CurrentControlSet\\Services\\Class\\MEDIA\\0000\\NTMPDriver=sz:WKAUD.SYS",
    "System\\CurrentControlSet\\Services\\Class\\MEDIA\\0001\\NTMPDriver=sz:wkaud.sys",
    /* bus 0, device 3: a 64-bit BAR above 4 GB; device 6: I/O above FFFFh */
    "Enum\\PCI\\VEN_1B36&DEV_0005\\BUS_00&DEV_03&FUNC_00\\Driver=sz:BAD\\0000",
    "Enum\\PCI\\VEN_1B36&DEV_0006\\BUS_00&DEV_06&FUNC_00\\Driver=sz:BAD\\0001",
    "System\\CurrentControlSet\\Services\\Class\\BAD\\0000\\NTMPDriver=sz:BAD.SYS",
    "System\\CurrentControlSet\\Services\\Class\\BAD\\0001\\NTMPDriver=sz:BAD.SYS",
    /* a function named whose image is not on the disk */
    "Enum\\PCI\\VEN_1AF4&DEV_1000\\BUS_00&DEV_07&FUNC_00\\Driver=sz:NET\\0000",
    "System\\CurrentControlSet\\Services\\Class\\NET\\0000\\NTMPDriver=sz:GONE.SYS",
    /* a key for a function that is not there */
    "Enum\\PCI\\VEN_DEAD&DEV_BEEF\\BUS_00&DEV_09&FUNC_00\\Driver=sz:NONE\\0000",
    /* the child's driver, read at the start through Preload */
    "Preload\\0\\NTMPDriver=sz:WKCHILD.SYS",
    "Enum\\WDMQA\\CHILD\\0000\\Driver=sz:WDMQA\\0001",
    "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0001\\NTMPDriver=sz:WKCHILD.SYS",
};

int main(void)
{
    FN *host, *bridge, *bridge2, *edu, *mf0, *mf1, *bad64, *badio, *net, *plain;
    UCHAR before[16][256];
    MNODE *m;
    WK_DEVNODE d;
    char key[240], value[64];
    unsigned long bytes, status, problem;
    unsigned i;
    int reads;

    for (i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) CHECK(WkIni31AddLine(lines[i]));

    host = addFn(0, 0, 0, 0x8086, 0x1237, 0);
    bridge = addFn(0, 1, 0, 0x8086, 0x244E, 1);
    put(bridge, 0x19, 1, 1); put(bridge, 0x1A, 1, 2);
    bridge2 = addFn(1, 0, 0, 0x8086, 0x244E, 1);
    put(bridge2, 0x19, 1, 2); put(bridge2, 0x1A, 1, 2);
    edu = addFn(2, 5, 0, 0x1234, 0x11E8, 0);
    put(edu, 0x08, 1, 0x10); put(edu, 0x2C, 4, 0x11001AF4);
    bar(edu, 0, 0xFEB00000, 0xFFF00000);             /* 1 MB memory */
    bar(edu, 1, 0x0000C001, 0xFFFFFFE0);             /* 32 ports */
    bar(edu, 2, 0xFD000004 | 8, 0xFFFFC000);          /* 64-bit prefetchable, 16 KB */
    bar(edu, 3, 0x00000000, 0xFFFFFFFF);             /* its high half, zero */
    put(edu, 0x3C, 1, 11); put(edu, 0x3D, 1, 1);
    mf0 = addFn(0, 2, 0, 0x8086, 0x2415, 0x80);
    bar(mf0, 0, 0x0000D001, 0x0000FF00);             /* 256 ports, the upper half not decoded */
    put(mf0, 0x3C, 1, 5); put(mf0, 0x3D, 1, 1);
    mf1 = addFn(0, 2, 1, 0x8086, 0x2416, 0);
    put(mf1, 0x08, 1, 0x02);
    bar(mf1, 0, 0xFEA00000, 0xFFFFF000);
    bad64 = addFn(0, 3, 0, 0x1B36, 0x0005, 0);
    bar(bad64, 0, 0x00000004, 0xFFFFF000);
    bar(bad64, 1, 0x00000001, 0xFFFFFFFF);           /* the high half: above 4 GB */
    badio = addFn(0, 6, 0, 0x1B36, 0x0006, 0);
    bar(badio, 0, 0x00010001, 0xFFFFFF00);
    net = addFn(0, 7, 0, 0x1AF4, 0x1000, 0);
    plain = addFn(0, 4, 0, 0x10EC, 0x8139, 0);        /* not named */
    bar(plain, 0, 0x0000E001, 0xFFFFFF00);
    (void)host; (void)net;
    for (i = 0; i < (unsigned)fnCount; ++i) memcpy(before[i], fns[i].Cfg, 256);

    WkTree = NULL;
    WkTree31Start(readFile);
    CHECK(WkTree == &WkTree31);

    /* The configuration space as it was, the probes made with decoding off. */
    for (i = 0; i < (unsigned)fnCount; ++i) { CHECK(!memcmp(before[i], fns[i].Cfg, 256)); if (memcmp(before[i], fns[i].Cfg, 256)) { int o; for (o = 0; o < 256; ++o) if (before[i][o] != fns[i].Cfg[o]) printf("fn %u offset %02x: %02x now %02x\n", i, o, before[i][o], fns[i].Cfg[o]); } }
    CHECK(probedWhileDecoding == 0 && barWrites > 0);
    CHECK(get(plain, 0x10, 4) == 0xE001);

    /* The images: each read once, before the first node was given; none
     * for the refused functions; the one not on the disk tried. */
    CHECK(readsAtFirstNew == readCount);
    CHECK(readOf("WKEDU.SYS") == 1 && readOf("WKAUD.SYS") == 1 && readOf("WKCHILD.SYS") == 1);
    CHECK(readOf("GONE.SYS") == 1 && readOf("BAD.SYS") == 0 && readCount == 4);
    reads = readCount;

    /* Nodes only for the named functions; the refused ones not given. */
    CHECK(mcount == 4);
    m = mnodeOf("PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00");
    CHECK(m && m->Started == 1 && !strcmp(m->Driver, "WKEDU.SYS"));
    if (m) {
        CHECK(m->Config.wNumMemWindows == 2 && m->Config.dMemBase[0] == 0xFEB00000 && m->Config.dMemLength[0] == 0x100000);
        CHECK(m->Config.dMemBase[1] == 0xFD000000 && m->Config.dMemLength[1] == 0x4000 && m->Config.wMemAttrib[1] == WK_FMD_PREF);
        CHECK(m->Config.wNumIOPorts == 1 && m->Config.wIOPortBase[0] == 0xC000 && m->Config.wIOPortLength[0] == 32);
        CHECK(m->Config.wNumIRQs == 1 && m->Config.bIRQRegisters[0] == 11);
    }
    m = mnodeOf("PCI\\VEN_8086&DEV_2415\\BUS_00&DEV_02&FUNC_00");
    CHECK(m && m->Started == 1 && m->Config.wNumIOPorts == 1 && m->Config.wIOPortBase[0] == 0xD000
        && m->Config.wIOPortLength[0] == 256 && m->Config.bIRQRegisters[0] == 5);
    m = mnodeOf("PCI\\VEN_8086&DEV_2416&REV_02\\BUS_00&DEV_02&FUNC_01");
    CHECK(m && m->Started == 1 && m->Config.wNumMemWindows == 1 && m->Config.dMemLength[0] == 0x1000 && m->Config.wNumIRQs == 0);
    m = mnodeOf("PCI\\VEN_1AF4&DEV_1000\\BUS_00&DEV_07&FUNC_00");
    CHECK(m && m->Started == 1 && !strcmp(m->Driver, "GONE.SYS"));
    CHECK(!mnodeOf("PCI\\VEN_1B36&DEV_0005\\BUS_00&DEV_03&FUNC_00") && !mnodeOf("PCI\\VEN_1B36&DEV_0006\\BUS_00&DEV_06&FUNC_00"));
    CHECK(strstr(logText, "a 64-bit BAR above 4 GB") && strstr(logText, "an I/O BAR above FFFFh"));
    CHECK(WkTree->LocateDevNode(&d, "PCI\\VEN_1B36&DEV_0005\\BUS_00&DEV_03&FUNC_00", 0) == WK_CR_SUCCESS);
    CHECK(WkTree->GetDevNodeStatus(&status, &problem, d, 0) == WK_CR_SUCCESS
        && (status & WK_DN_HAS_PROBLEM) && problem == WK_CM_PROB_FAILED_START && !(status & WK_DN_STARTED));
    CHECK(WkTree->LocateDevNode(&d, "PCI\\VEN_DEAD&DEV_BEEF\\BUS_00&DEV_09&FUNC_00", 0) == 0x0D);

    /* The keys as Windows 95 relates them: the hardware key's Driver names
     * the software key, which DriverEntry and IoOpenDeviceRegistryKey get. */
    m = mnodeOf("PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00");
    if (m) {
        CHECK(WkTree->GetDevNodeKey(m->Devnode, NULL, key, sizeof(key), WK_CM_REGISTRY_SOFTWARE) == WK_CR_SUCCESS
            && !strcmp(key, "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000"));
        bytes = sizeof(value);
        CHECK(WkTree->ReadRegistryValue(m->Devnode, NULL, "Driver", 1, value, &bytes, WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS
            && !strcmp(value, "WDMQA\\0000"));
        CHECK(WkTree->GetDevNodeKey(m->Devnode, "Parameters", key, sizeof(key), WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS
            && !strcmp(key, "Enum\\PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00\\Parameters"));
        CHECK(WkTree->GetDevNodeKey(m->Devnode, NULL, key, 10, WK_CM_REGISTRY_SOFTWARE) == WK_CR_BUFFER_SMALL);
        bytes = 4;
        CHECK(WkTree->ReadRegistryValue(m->Devnode, NULL, "NTMPDriver", 1, value, &bytes, WK_CM_REGISTRY_SOFTWARE) == WK_CR_BUFFER_SMALL);
        bytes = sizeof(value);
        CHECK(WkTree->ReadRegistryValue(m->Devnode, NULL, "NTMPDriver", 4, value, &bytes, WK_CM_REGISTRY_SOFTWARE) == WK_CR_FAILURE);
        CHECK(WkTree->GetDevNodeStatus(&status, &problem, m->Devnode, 0) == WK_CR_SUCCESS
            && (status & (WK_DN_DRIVER_LOADED | WK_DN_STARTED)) == (WK_DN_DRIVER_LOADED | WK_DN_STARTED) && !problem);
    }

    /* loadImage's reads: SYSTEM32\DRIVERS opens nothing, SYSTEM the bytes
     * read; the close frees them and a second open finds nothing. */
    for (i = 0; i < (unsigned)mcount; ++i) loadImage(&mnodes[i]);
    m = mnodeOf("PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00");
    CHECK(m && m->ImageBytes == 5000);
    m = mnodeOf("PCI\\VEN_8086&DEV_2415\\BUS_00&DEV_02&FUNC_00");
    CHECK(m && m->ImageBytes == 300);
    m = mnodeOf("PCI\\VEN_8086&DEV_2416&REV_02\\BUS_00&DEV_02&FUNC_01");
    CHECK(m && m->ImageBytes == 0);   /* taken by the first; loadImage keeps its copy (R3) */
    m = mnodeOf("PCI\\VEN_1AF4&DEV_1000\\BUS_00&DEV_07&FUNC_00");
    CHECK(m && m->ImageBytes == 0);
    CHECK(WkTree31ImageOpen("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS") == 0);
    CHECK(WkTree31ImageOpen("C:\\WINDOWS\\SYSTEM\\BAD.SYS") == 0);
    CHECK(WkTree31ImageSize(99) == 0 && WkTree31ImageRead(0, 0, value, 1) == 0);

    /* A child reported by the hosted bus driver: made under its parent,
     * given to the manager, started from the image of Preload; no read. */
    m = mnodeOf("PCI\\VEN_1234&DEV_11E8&SUBSYS_11001AF4&REV_10\\BUS_02&DEV_05&FUNC_00");
    if (m) {
        CHECK(WkTree->RegisterEnumerator(m->Devnode, enumerate, 0) == WK_CR_SUCCESS);
        CHECK(WkTree->ReenumerateDevNode(m->Devnode, 0) == WK_CR_SUCCESS);
        CHECK(WkTree->CreateDevNode(&d, "WDMQA\\CHILD\\0000", m->Devnode, 0) == 0x10 && d == childDevnode);
    }
    CHECK(readCount == reads);
    m = mnodeOf("WDMQA\\CHILD\\0000");
    CHECK(m && m->Started == 1 && !strcmp(m->Driver, "WKCHILD.SYS") && m->Config.wNumMemWindows == 0);
    if (m) { loadImage(m); CHECK(m->ImageBytes == 1200); }
    CHECK(!mnodeOf("WDMQA\\GRAND\\0000"));   /* no Driver for it in the settings */
    bytes = sizeof(value);
    CHECK(WkTree->ReadRegistryValue(childDevnode, NULL, "HardwareID", 1, value, &bytes, WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS
        && !strcmp(value, "WDMQA\\CHILD"));
    /* Removed with its subtree. */
    CHECK(WkTree->RemoveSubTree(childDevnode, 0) == WK_CR_SUCCESS);
    CHECK(WkTree->LocateDevNode(&d, "WDMQA\\CHILD\\0000", 0) == 0x0D && WkTree->LocateDevNode(&d, "WDMQA\\GRAND\\0000", 0) == 0x0D);
    CHECK(WkTree->GetDeviceID(childDevnode, value, sizeof(value), 0) == WK_CR_INVALID_DEVNODE);

    /* System_Exit: the nodes and the bytes not taken (GONE.SYS was never
     * read; the second media function took nothing) freed, the tree back. */
    WkTree31Reset();
    CHECK(WkTree == NULL);
    WkIni31Reset();
    CHECK(outstanding == 0);

    /* Twenty images named by Preload, two of them twice: each read once,
     * all before the first start, each served under its own handle. */
    {
        char line[96], path[64];
        unsigned char b;
        ULONG handles[20];
        int k;
        long baseline, f;
        int short1 = 0, complete = 0;
        CHECK(WkIni31AddLine(lines[0]) && WkIni31AddLine(lines[1]));   /* bus 2, device 5, WKEDU.SYS */
        for (k = 0; k < 22; ++k) {
            snprintf(line, sizeof(line), "Preload\\%d\\NTMPDriver=sz:IMG%02d.SYS", k, k % 20);
            CHECK(WkIni31AddLine(line));
        }
        baseline = outstanding;
        readCount = 0; mcount = 0; readsAtFirstNew = -1;
        WkTree31Start(readFile);
        CHECK(readCount == 21 && readsAtFirstNew == 21 && mcount == 1);
        for (k = 0; k < 20; ++k) {
            snprintf(path, sizeof(path), "C:\\WINDOWS\\SYSTEM\\IMG%02d.SYS", k);
            handles[k] = WkTree31ImageOpen(path);
            CHECK(handles[k] && WkTree31ImageSize(handles[k]) == 100);
            CHECK(WkTree31ImageRead(handles[k], 99, &b, 1) == 1 && b == k);
        }
        for (k = 0; k < 20; ++k) WkTree31ImageClose(handles[k]);
        WkTree31Reset();
        CHECK(outstanding == baseline);

        /* Each allocation of the start refused in turn: the start goes on,
         * every read still before the first start, nothing left after the
         * reset; a refused image entry leaves only that image unread. */
        for (f = 0; ; ++f) {
            readCount = 0; mcount = 0; readsAtFirstNew = -1;
            allocations = 0; failAllocation = f;
            WkTree31Start(readFile);
            failAllocation = -1;
            CHECK(readsAtFirstNew < 0 || readsAtFirstNew == readCount);
            if (readCount == 20) ++short1;
            WkTree31Reset();
            CHECK(outstanding == baseline);
            if (allocations <= f) { complete = readCount == 21; break; }
        }
        CHECK(short1 > 0 && complete);
    }
    WkIni31Reset();
    CHECK(outstanding == 0);

    /* usbd.sys on Windows 3.x (design record 0024; docs/using/win3x-driver-
     * host.md): no file is read after the start, so a library is there only
     * when a Preload key names it and it is in SYSTEM. The folders the loader
     * lists for an import of usbd.sys (vxd_modlib.h, by the import's own
     * case) then find it in SYSTEM, SYSTEM32\DRIVERS opening nothing; one no
     * Preload key names is found in no folder. */
    {
        char drivers[WK_LIB_PATH_CHARS], system[WK_LIB_PATH_CHARS], path[WK_LIB_PATH_CHARS];
        const char *folders[WK_LIB_FOLDERS + 1];
        ULONG h;
        CHECK(WkLibSystemFolder(drivers, sizeof(drivers), WkWindowsDirectory(), "SYSTEM32\\DRIVERS\\") != 0);
        CHECK(WkLibSystemFolder(system, sizeof(system), WkWindowsDirectory(), "SYSTEM\\") != 0);
        CHECK(WkLibFolders("usbd.sys", "C:\\WINDOWS\\WINWDM\\", drivers, system, folders) == 3);
        readCount = 0; mcount = 0; readsAtFirstNew = -1;
        WkTree31Start(readFile);
        CHECK(readOf("USBD.SYS") == 0);
        for (i = 0; folders[i]; ++i) {
            snprintf(path, sizeof(path), "%susbd.sys", folders[i]);
            CHECK(WkTree31ImageOpen(path) == 0);
        }
        WkTree31Reset();
        CHECK(WkIni31AddLine("Preload\\0\\NTMPDriver=sz:USBD.SYS"));
        readCount = 0; mcount = 0; readsAtFirstNew = -1;
        WkTree31Start(readFile);
        CHECK(readOf("USBD.SYS") == 1 && readCount == 1);
        snprintf(path, sizeof(path), "%susbd.sys", folders[0]);
        CHECK(WkTree31ImageOpen(path) == 0);
        snprintf(path, sizeof(path), "%susbd.sys", folders[1]);
        h = WkTree31ImageOpen(path);
        CHECK(h != 0 && WkTree31ImageSize(h) == 6144);
        WkTree31ImageClose(h);
        CHECK(WkTree31ImageOpen(path) == 0);
        WkTree31Reset();
        WkIni31Reset();
        CHECK(outstanding == 0);
    }

    if (failures) { printf("%d of %d tree checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the Windows 3.x device tree: a model configuration space of two buses behind "
           "bridges walked, nodes only for the named hardware IDs, BARs and the command register as they were "
           "after every probe, a 64-bit BAR above 4 GB and I/O above FFFFh refusing the start, every image read "
           "once before the first start and none after, the images served to loadImage's reads and freed, a child "
           "started from a preloaded image and removed with its subtree, the hardware and software keys as "
           "Windows 95 relates them, twenty images of Preload each read once and served, each allocation of the start "
           "refused in turn with nothing left after the reset, usbd.sys named by Preload found in SYSTEM through the "
           "loader's folders for it and, unnamed, in none.\n", checks);
    return 0;
}
