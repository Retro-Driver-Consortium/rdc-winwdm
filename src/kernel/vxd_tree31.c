/*
 * The device tree of the Windows 3.x platform (design record 0009, sections
 * 3.3 and 3.5), in place of CONFIGMG's: the PCI functions found by the
 * configuration access of vxd_pci.c whose hardware ID has a hardware key in
 * the settings that names a driver, their resources as the BIOS left them,
 * the children a hosted bus driver reports, and the keys of section 3.4.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_tree31.h"

/* CONFIGRET values the tree answers beside vxd_vmm.h's (the Windows 98 SE
 * DDK's CFGMGR32.H, the values CONFIGMG's services return). */
#define CR_NO_SUCH_DEVNODE      0x0000000DUL
#define CR_ALREADY_SUCH_DEVNODE 0x00000010UL

#define ID_CHARS  200
#define KEY_CHARS 240
#define HANDLE_BASE 0x31000000UL       /* devnode numbers, never 0 */
#define MAX_IMAGE_BYTES (8UL * 1024 * 1024)   /* as loadImage reads */

typedef struct T31NODE {
    struct T31NODE *Next, *Parent;
    WK_DEVNODE Handle;
    char Id[ID_CHARS];
    char HwKey[KEY_CHARS];             /* "Enum\" and the device ID */
    WK_CMCONFIG Config;
    BOOLEAN Refused;                   /* a resource the platform cannot use */
    BOOLEAN Given;                     /* given to the manager */
    unsigned long Status;
    WK_CMCONFIGHANDLER Handler;
    unsigned long RefData;
    WK_CMENUMHANDLER Enumerator;
} T31NODE;

typedef struct T31IMAGE {
    struct T31IMAGE *Next;
    ULONG Number;                      /* its handle, from 1 */
    char File[64];                     /* the NTMPDriver value, as named */
    PUCHAR Bytes;
    ULONG Size;
    BOOLEAN Open;
} T31IMAGE;

static T31NODE *nodes;
static ULONG nodeNumbers;
static T31IMAGE *images;               /* in the order wanted */
static ULONG imageCount;
static const WK_TREE *before;          /* the tree in use before the start */

/* ------------------------------------------------------------ strings */

static ULONG len(const char *s) { ULONG n = 0; while (s[n]) ++n; return n; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static BOOLEAN same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return !*a && !*b;
}
static VOID zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static VOID copyBytes(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
/* Appends; FALSE, leaving out the rest, when it does not fit. */
static BOOLEAN add(char *out, ULONG size, const char *text)
{
    ULONG n = len(out);
    while (*text && n + 1 < size) out[n++] = *text++;
    out[n] = 0;
    return !*text;
}
static BOOLEAN addHex(char *out, ULONG size, ULONG value, ULONG digits)
{
    static const char hex[] = "0123456789ABCDEF";
    char t[9];
    ULONG i;
    for (i = 0; i < digits; ++i) t[i] = hex[(value >> (4 * (digits - 1 - i))) & 15];
    t[digits] = 0;
    return add(out, size, t);
}
static VOID logLine(const char *subject, const char *message, const char *driver)
{
    WkPlatDebug("WINWDM tree: ");
    WkPlatDebugPort(subject);
    if (driver) {
        WkPlatDebugPair(message, "named a driver");
        WkPlatDebugPort(driver);
    } else {
        WkPlatDebugPair(message, message + 2);   /* Every message starts with ": ". */
    }
    WkPlatDebug("\r\n");
}

/* ------------------------------------------------------------- keys */

static T31NODE *nodeOf(WK_DEVNODE handle)
{
    T31NODE *n;
    for (n = nodes; n; n = n->Next) if (n->Handle == handle) return n;
    return NULL;
}

static LONG readKey(PCSTR path, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    WK_HKEY key;
    LONG r = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (r != WK_ERROR_SUCCESS) return r;
    r = WkPlatRegQueryValue(key, name, type, data, bytes);
    WkPlatRegCloseKey(key);
    return r;
}

/* A string value, terminated, or FALSE. */
static BOOLEAN readText(PCSTR path, PCSTR name, char *out, ULONG size)
{
    ULONG type = 0, bytes = size - 1;
    zero(out, size);
    return readKey(path, name, &type, out, &bytes) == WK_ERROR_SUCCESS && type == 1 /* REG_SZ */ && out[0];
}

/* The node's key: hardware "Enum\<id>", software the key under
 * Services\Class that the hardware key's Driver names (section 3.4). */
static BOOLEAN keyOf(T31NODE *node, unsigned long flags, PCSTR subkey, char *out, ULONG size)
{
    char driver[KEY_CHARS];
    out[0] = 0;
    if (flags & WK_CM_REGISTRY_SOFTWARE) {
        if (!readText(node->HwKey, "Driver", driver, sizeof(driver))) return FALSE;
        if (!add(out, size, "System\\CurrentControlSet\\Services\\Class\\") || !add(out, size, driver)) return FALSE;
    } else if (!add(out, size, node->HwKey)) {
        return FALSE;
    }
    if (subkey && subkey[0] && (!add(out, size, "\\") || !add(out, size, subkey))) return FALSE;
    return TRUE;
}

/* ------------------------------------------------- the WK_TREE members */

static WK_CONFIGRET WK_CDECL locateDevNode(WK_DEVNODE *devnode, const char *id, unsigned long flags)
{
    T31NODE *n;
    (void)flags;
    *devnode = 0;
    for (n = nodes; n; n = n->Next)
        if (same(n->Id, id)) { *devnode = n->Handle; return WK_CR_SUCCESS; }
    return CR_NO_SUCH_DEVNODE;
}

static WK_CONFIGRET WK_CDECL getDeviceID(WK_DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    if (len(n->Id) + 1 > length) return WK_CR_BUFFER_SMALL;
    copyBytes(buffer, n->Id, len(n->Id) + 1);
    return WK_CR_SUCCESS;
}

static T31NODE *newNode(const char *id, T31NODE *parent)
{
    T31NODE *n;
    if (len(id) + 1 > ID_CHARS || len(id) + 6 > KEY_CHARS) return NULL;
    n = WkPoolAllocate(sizeof(*n));
    if (!n) return NULL;
    copyBytes(n->Id, id, len(id) + 1);
    add(n->HwKey, sizeof(n->HwKey), "Enum\\");
    add(n->HwKey, sizeof(n->HwKey), id);
    n->Parent = parent;
    n->Handle = HANDLE_BASE + ++nodeNumbers;
    n->Next = nodes;
    nodes = n;
    return n;
}

static WK_CONFIGRET WK_CDECL createDevNode(WK_DEVNODE *devnode, const char *id, WK_DEVNODE parent, unsigned long flags)
{
    T31NODE *p = nodeOf(parent), *n;
    (void)flags;
    if (!p) return WK_CR_INVALID_DEVNODE;
    if (locateDevNode(devnode, id, 0) == WK_CR_SUCCESS) return CR_ALREADY_SUCH_DEVNODE;
    n = newNode(id, p);
    if (!n) return WK_CR_OUT_OF_MEMORY;
    *devnode = n->Handle;
    return WK_CR_SUCCESS;
}

/* The manager has removed its own nodes of the subtree before it calls
 * this (vxd_pnp.c, removeNode); the tree forgets them, children first. */
static WK_CONFIGRET WK_CDECL removeSubTree(WK_DEVNODE devnode, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode), **link;
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    for (;;) {
        T31NODE *c;
        for (c = nodes; c && c->Parent != n; c = c->Next) { }
        if (!c) break;
        removeSubTree(c->Handle, 0);
    }
    for (link = &nodes; *link; link = &(*link)->Next)
        if (*link == n) { *link = n->Next; break; }
    WkPoolFree(n);
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL registerDeviceDriver(WK_DEVNODE devnode, WK_CMCONFIGHANDLER handler,
    unsigned long refData, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    n->Handler = handler;
    n->RefData = refData;
    n->Status |= WK_DN_DRIVER_LOADED;
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL registerEnumerator(WK_DEVNODE devnode, WK_CMENUMHANDLER handler, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    n->Enumerator = handler;
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL getAllocLogConf(WK_CMCONFIG *config, WK_DEVNODE devnode, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    (void)flags;
    zero(config, sizeof(*config));
    if (!n) return WK_CR_INVALID_DEVNODE;
    copyBytes(config, &n->Config, sizeof(*config));
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL readRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, void *buffer, unsigned long *length, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    char path[KEY_CHARS];
    ULONG found = 0, bytes;
    LONG r;
    if (!n) return WK_CR_INVALID_DEVNODE;
    if (!keyOf(n, flags, subkey, path, sizeof(path))) return WK_CR_NO_SUCH_VALUE;
    bytes = (ULONG)*length;
    r = readKey(path, name, &found, buffer, &bytes);
    *length = bytes;
    if (r == WK_ERROR_MORE_DATA) return WK_CR_BUFFER_SMALL;
    if (r != WK_ERROR_SUCCESS) return WK_CR_NO_SUCH_VALUE;
    return found == type ? WK_CR_SUCCESS : WK_CR_FAILURE;
}

static WK_CONFIGRET WK_CDECL writeRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, const void *buffer, unsigned long length, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    char path[KEY_CHARS];
    WK_HKEY key;
    LONG r;
    if (!n) return WK_CR_INVALID_DEVNODE;
    if (!keyOf(n, flags, subkey, path, sizeof(path))) return WK_CR_FAILURE;
    if (WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) return WK_CR_FAILURE;
    r = WkPlatRegSetValue(key, name, (ULONG)type, buffer, (ULONG)length);
    WkPlatRegCloseKey(key);
    return r == WK_ERROR_SUCCESS ? WK_CR_SUCCESS : WK_CR_FAILURE;
}

static WK_CONFIGRET WK_CDECL getDevNodeKey(WK_DEVNODE devnode, const char *subkey, char *buffer,
    unsigned long length, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    char path[KEY_CHARS];
    if (!n) return WK_CR_INVALID_DEVNODE;
    if (!keyOf(n, flags, subkey, path, sizeof(path))) return WK_CR_NO_SUCH_VALUE;
    if (len(path) + 1 > length) return WK_CR_BUFFER_SMALL;
    copyBytes(buffer, path, len(path) + 1);
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL getDevNodeStatus(unsigned long *status, unsigned long *problem,
    WK_DEVNODE devnode, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode);
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    *status = n->Status | (n->Refused ? WK_DN_HAS_PROBLEM : 0);
    *problem = n->Refused ? WK_CM_PROB_FAILED_START : 0;
    return WK_CR_SUCCESS;
}

static VOID give(T31NODE *n);

/* CONFIGMG's reenumeration: the enumerator called, then each child it made
 * that the settings give a driver handed to the manager as a new devnode. */
static WK_CONFIGRET WK_CDECL reenumerateDevNode(WK_DEVNODE devnode, unsigned long flags)
{
    T31NODE *n = nodeOf(devnode), *c;
    (void)flags;
    if (!n) return WK_CR_INVALID_DEVNODE;
    if (n->Enumerator) n->Enumerator(WK_CONFIG_ENUMERATE, 0, 0, devnode, 0);
    for (c = nodes; c; c = c->Next)
        if (c->Parent == n && !c->Given) give(c);
    return WK_CR_SUCCESS;
}

/* Windows 3.x has no Win32 program to ask for a removal (record 0029,
 * section 3.11): refused. */
static WK_CONFIGRET WK_CDECL queryRemoveSubTree(WK_DEVNODE devnode, unsigned long flags)
{
    (void)devnode; (void)flags;
    return WK_CR_FAILURE;
}

const WK_TREE WkTree31 = {
    locateDevNode,
    getDeviceID,
    createDevNode,
    removeSubTree,
    registerDeviceDriver,
    registerEnumerator,
    getAllocLogConf,
    readRegistryValue,
    writeRegistryValue,
    getDevNodeKey,
    getDevNodeStatus,
    reenumerateDevNode,
    queryRemoveSubTree,
    NULL,
    0,
    NULL,
    NULL,
    NULL,
};

/* --------------------------------------------- handing a node over */

/* As CONFIGMG does for a devnode whose driver is WINWDM.386: the new
 * devnode to the manager, then CONFIG_START to the handler it registered.
 * A node with no Driver, or a refused one, is not given. */
static VOID give(T31NODE *n)
{
    char driver[KEY_CHARS];
    WK_CONFIGRET r;
    if (n->Given) return;
    n->Given = TRUE;
    if (!readText(n->HwKey, "Driver", driver, sizeof(driver))) return;
    if (n->Refused) {
        logLine(n->Id, ": not started: a resource the platform cannot use", NULL);
        return;
    }
    r = WkPnpNewDevnode(n->Handle, WK_DLVXD_LOAD_DRIVER);
    if (r != WK_CR_SUCCESS || !n->Handler) {
        logLine(n->Id, ": not taken by the Plug and Play manager", NULL);
        return;
    }
    if (n->Handler(WK_CONFIG_START, 0, n->Handle, n->RefData, 0) == WK_CR_SUCCESS)
        n->Status |= WK_DN_STARTED;
}

/* -------------------------------------------------------- the walk */

static ULONG cfg(ULONG bus, ULONG dev, ULONG fn, ULONG offset, ULONG width)
{
    ULONG v = 0;
    WkPciRead(bus, dev, fn, offset, &v, width);
    return v;
}
static VOID cfgWrite(ULONG bus, ULONG dev, ULONG fn, ULONG offset, ULONG width, ULONG v)
{
    WkPciWrite(bus, dev, fn, offset, &v, width);
}

/* Sizes one BAR by the write-ones probe; the BAR written back as it was.
 * *size 0 when it is not implemented. */
static ULONG probe(ULONG bus, ULONG dev, ULONG fn, ULONG offset, PULONG size)
{
    ULONG was = cfg(bus, dev, fn, offset, 4), mask;
    cfgWrite(bus, dev, fn, offset, 4, 0xFFFFFFFFUL);
    mask = cfg(bus, dev, fn, offset, 4);
    cfgWrite(bus, dev, fn, offset, 4, was);
    *size = mask;
    return was;
}

/* The BARs as the BIOS left them (section 3.3), with memory and I/O
 * decoding off during the probe and the command register written back. A
 * BAR above 4 GB, a 64-bit BAR with a high half, or I/O above FFFFh refuses
 * the node. */
static VOID resources(T31NODE *n, ULONG bus, ULONG dev, ULONG fn, ULONG bars)
{
    WK_CMCONFIG *c = &n->Config;
    ULONG command = cfg(bus, dev, fn, 0x04, 2), i, line, pin;
    cfgWrite(bus, dev, fn, 0x04, 2, command & ~3UL);
    for (i = 0; i < bars; ++i) {
        ULONG offset = 0x10 + 4 * i, mask, was = probe(bus, dev, fn, offset, &mask), size;
        if (!mask || mask == 0xFFFFFFFFUL) continue;
        if (was & 1) {                                        /* I/O */
            ULONG base = was & ~3UL, m = mask & ~3UL;
            if (!(m & 0xFFFF0000UL)) m |= 0xFFFF0000UL;
            size = ~m + 1;
            if (!base) continue;
            if (base > 0xFFFFUL || base + size - 1 > 0xFFFFUL) { n->Refused = TRUE; logLine(n->Id, ": an I/O BAR above FFFFh", NULL); continue; }
            if (c->wNumIOPorts < WK_MAX_IO_PORTS) {
                c->wIOPortBase[c->wNumIOPorts] = (unsigned short)base;
                c->wIOPortLength[c->wNumIOPorts] = (unsigned short)size;
                ++c->wNumIOPorts;
            }
        } else {                                              /* memory */
            ULONG base = was & ~15UL, kind = (was >> 1) & 3;
            size = ~(mask & ~15UL) + 1;
            if (kind == 2) {                                  /* 64-bit: the high half */
                ULONG highMask, high = probe(bus, dev, fn, offset + 4, &highMask);
                ++i;
                if (high) { n->Refused = TRUE; logLine(n->Id, ": a 64-bit BAR above 4 GB", NULL); continue; }
                if (!(mask & ~15UL)) { n->Refused = TRUE; logLine(n->Id, ": a 64-bit BAR of 4 GB or more", NULL); continue; }
            }
            if (!base) continue;
            if (!size || base + (size - 1) < base) { n->Refused = TRUE; logLine(n->Id, ": a memory BAR above 4 GB", NULL); continue; }
            if (c->wNumMemWindows < WK_MAX_MEM_REGISTERS) {
                c->dMemBase[c->wNumMemWindows] = base;
                c->dMemLength[c->wNumMemWindows] = size;
                c->wMemAttrib[c->wNumMemWindows] = (unsigned short)((was & 8) ? WK_FMD_PREF : 0);
                ++c->wNumMemWindows;
            }
        }
    }
    cfgWrite(bus, dev, fn, 0x04, 2, command);
    line = cfg(bus, dev, fn, 0x3C, 1);
    pin = cfg(bus, dev, fn, 0x3D, 1);
    if (pin && line && line < 16) {
        c->wNumIRQs = 1;
        c->bIRQRegisters[0] = (unsigned char)line;
        c->bIRQAttrib[0] = WK_FIRQD_SHARE | WK_FIRQD_LEVEL;
    }
}

/* The hardware IDs of a function, longest first, as Windows 95 forms them,
 * and the instance BUS_bb&DEV_dd&FUNC_ff that WkPnpParsePciInstance reads. */
static VOID function(ULONG bus, ULONG dev, ULONG fn, ULONG header)
{
    ULONG id = cfg(bus, dev, fn, 0x00, 4), rev = cfg(bus, dev, fn, 0x08, 1);
    ULONG subsys = header == 0 ? cfg(bus, dev, fn, 0x2C, 4) : 0, form;
    char key[KEY_CHARS], driver[KEY_CHARS], device[ID_CHARS];
    for (form = 0; form < 4; ++form) {
        T31NODE *n;
        if (header != 0 && form < 2) continue;                /* no subsystem */
        device[0] = 0;
        add(device, sizeof(device), "PCI\\VEN_");
        addHex(device, sizeof(device), id & 0xFFFF, 4);
        add(device, sizeof(device), "&DEV_");
        addHex(device, sizeof(device), id >> 16, 4);
        if (form < 2) { add(device, sizeof(device), "&SUBSYS_"); addHex(device, sizeof(device), subsys, 8); }
        if (form == 0 || form == 2) { add(device, sizeof(device), "&REV_"); addHex(device, sizeof(device), rev, 2); }
        add(device, sizeof(device), "\\BUS_");
        addHex(device, sizeof(device), bus, 2);
        add(device, sizeof(device), "&DEV_");
        addHex(device, sizeof(device), dev, 2);
        add(device, sizeof(device), "&FUNC_");
        addHex(device, sizeof(device), fn, 2);
        key[0] = 0;
        add(key, sizeof(key), "Enum\\");
        add(key, sizeof(key), device);
        if (!readText(key, "Driver", driver, sizeof(driver))) continue;
        n = newNode(device, NULL);
        if (!n) { logLine(device, ": no memory for the node", NULL); return; }
        resources(n, bus, dev, fn, header == 0 ? 6 : header == 1 ? 2 : 0);
        logLine(device, ": named, driver ", driver);
        return;
    }
}

/* Configuration mechanism 1, every bus up to the highest a bridge names. */
static VOID walk(VOID)
{
    ULONG bus, dev, fn, last = 0;
    for (bus = 0; bus <= last; ++bus)
        for (dev = 0; dev < 32; ++dev)
            for (fn = 0; fn < 8; ++fn) {
                ULONG vendor = cfg(bus, dev, fn, 0x00, 2), header;
                if (vendor == 0xFFFF || vendor == 0) { if (!fn) break; continue; }
                header = cfg(bus, dev, fn, 0x0E, 1);
                if ((header & 0x7F) == 1) {
                    ULONG subordinate = cfg(bus, dev, fn, 0x1A, 1);
                    if (subordinate > last && subordinate <= 255) last = subordinate;
                }
                function(bus, dev, fn, header & 0x7F);
                if (!fn && !(header & 0x80)) break;           /* one function */
            }
}

/* ------------------------------------------------------- the images */

static BOOLEAN imagePath(const char *file, char *out, ULONG size)
{
    out[0] = 0;
    return add(out, size, WkWindowsDirectory()) && add(out, size, "SYSTEM\\") && add(out, size, file);
}

static VOID want(const char *file, WK_TREE31_READ read)
{
    char path[260];
    T31IMAGE *image, **link;
    if (!file[0] || len(file) + 1 > sizeof(image->File)) return;
    for (link = &images; *link; link = &(*link)->Next) if (same((*link)->File, file)) return;
    image = WkPoolAllocate(sizeof(*image));
    if (!image) { logLine(file, ": no memory to read it", NULL); return; }
    image->Number = ++imageCount;
    *link = image;
    copyBytes(image->File, file, len(file) + 1);
    if (!imagePath(file, path, sizeof(path)) || !read(path, &image->Bytes, &image->Size)) {
        image->Bytes = NULL;
        image->Size = 0;
        logLine(path, ": not read", NULL);
        return;
    }
    if (image->Size > MAX_IMAGE_BYTES) {
        WkPoolFree(image->Bytes);
        image->Bytes = NULL;
        image->Size = 0;
        logLine(path, ": larger than an image is read", NULL);
        return;
    }
    logLine(path, ": read", NULL);
}

/* Every image the nodes' software keys and the Preload keys name. */
static VOID preload(WK_TREE31_READ read)
{
    T31NODE *n;
    char path[KEY_CHARS], file[64], name[32];
    WK_HKEY key;
    ULONG i;
    for (n = nodes; n; n = n->Next)
        if (!n->Refused && keyOf(n, WK_CM_REGISTRY_SOFTWARE, NULL, path, sizeof(path))
            && readText(path, "NTMPDriver", file, sizeof(file)))
            want(file, read);
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "Preload", &key) != WK_ERROR_SUCCESS) return;
    for (i = 0; WkPlatRegEnumKey(key, i, name, sizeof(name)) == WK_ERROR_SUCCESS; ++i) {
        path[0] = 0;
        add(path, sizeof(path), "Preload\\");
        if (add(path, sizeof(path), name) && readText(path, "NTMPDriver", file, sizeof(file))) want(file, read);
    }
    WkPlatRegCloseKey(key);
}

VOID WkTree31Start(WK_TREE31_READ read)
{
    T31NODE *n;
    if (WkTree != &WkTree31) before = WkTree;
    WkTree = &WkTree31;
    walk();
    preload(read);                     /* before any start (section 3.5, step 2) */
    for (;;) {                         /* the nodes of the walk, in the order found */
        T31NODE *first = NULL;
        for (n = nodes; n; n = n->Next) if (!n->Given && !n->Parent) first = n;
        if (!first) break;
        give(first);
    }
}

ULONG WkTree31ImageOpen(PCSTR path)
{
    char want[260];
    T31IMAGE *image;
    for (image = images; image; image = image->Next)
        if (image->Bytes && !image->Open && imagePath(image->File, want, sizeof(want)) && same(want, path)) {
            image->Open = TRUE;
            return image->Number;
        }
    return 0;
}

static T31IMAGE *imageOf(ULONG handle)
{
    T31IMAGE *image;
    for (image = images; image; image = image->Next)
        if (image->Number == handle) return image->Open ? image : NULL;
    return NULL;
}

ULONG WkTree31ImageSize(ULONG handle)
{
    T31IMAGE *image = imageOf(handle);
    return image ? image->Size : 0;
}

ULONG WkTree31ImageRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes)
{
    T31IMAGE *image = imageOf(handle);
    if (!image || position >= image->Size) return 0;
    if (bytes > image->Size - position) bytes = image->Size - position;
    copyBytes(buffer, image->Bytes + position, bytes);
    return bytes;
}

/* loadImage keeps its own copy and keeps the image for the session
 * (record 0004, section 3.15, R3): the bytes read go at the close. */
VOID WkTree31ImageClose(ULONG handle)
{
    T31IMAGE *image = imageOf(handle);
    if (!image) return;
    WkPoolFree(image->Bytes);
    image->Bytes = NULL;
    image->Open = FALSE;
}

VOID WkTree31Reset(VOID)
{
    while (nodes) {
        T31NODE *n = nodes;
        nodes = n->Next;
        WkPoolFree(n);
    }
    while (images) {
        T31IMAGE *image = images;
        images = image->Next;
        WkPoolFree(image->Bytes);
        WkPoolFree(image);
    }
    imageCount = 0;
    nodeNumbers = 0;
    if (WkTree == &WkTree31) WkTree = before;
}
