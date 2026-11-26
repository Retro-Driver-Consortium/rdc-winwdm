/* The probe of design record 0039, section 5, step 0: what VXDLDR's PE
 * loader does with the export tables registered under a module name, read
 * on Windows 98 first edition, 98 Second Edition and Millennium Edition.
 * Linked only into the test image build/pldrprobe/WINWDM.386 (option
 * WK_PELDR_PROBE; src/mk/v95.mk); no release image holds it.
 *
 * Each answer is one line, "PELDRPROBE ...", on the debug port (E9h, as
 * vxd.asm's debug_out writes) and on COM1; the last is "PELDRPROBE end".
 *
 * Where it runs: WINWDM.386's Device_Init and Init_Complete (vxd.asm), the
 * probe before the kit's own start. The descriptor's Init_Order is
 * 80000000h, UNDEFINED_INIT_ORDER (Windows 98 DDK, VMM.H), later than
 * VXDLDR_INIT_ORDER 16000000h, NTKERN_INIT_ORDER 16200000h and
 * CONFIGMG_INIT_ORDER 16400000h: its Device_Init comes after NTKERN.VXD's
 * and CONFIGMG's. The supplement of record 0039, section 3.1, would run
 * between those two; what this probe reads at Device_Init is therefore
 * what is there once NTKERN.VXD has initialised, and Init_Complete is the
 * second point.
 *
 * What it asks, at each point:
 *  - _PELDR_GetModuleHandle of "ntoskrnl.exe", "NTOSKRNL.EXE" and "hal.dll";
 *  - _PELDR_GetProcAddress on each handle of a name NTKERN.VXD registers
 *    (IofCallDriver), one the VMM registers (KeInitializeDpc), one VTD
 *    registers under hal.dll (KeQueryPerformanceCounter), and names no one
 *    registers (KeQueryRuntimeThread; KeFlushWriteBuffer under hal.dll,
 *    which the three systems register under ntoskrnl.exe only): who
 *    registers each is rdc-usb-windows' docs/gap-analysis/wdm9x.csv;
 *  - _PELDR_AddExportTable of a table of one new name, then of a table of
 *    a name already registered (as forwarders to the system's routine) and
 *    a second new name, under each module; the new names and the duplicate
 *    looked up again (the test table's address, the system's, or none);
 *    _PELDR_RemoveExportTable of each table, and the names looked up once
 *    more;
 *  - the Init_Order of WINWDM's own descriptor, as the image holds it;
 *  - _PELDR_GetModuleHandle of the WDM drivers the three bases carry in
 *    SYSTEM32\DRIVERS (the USB stack's, PCI.SYS where one exists, the HID,
 *    streaming, audio and WMI ones) and of ndis.sys, with one ndis.sys name
 *    (NdisAllocateMemory) looked up: whether drivers NTKERN.VXD loads are
 *    loaded yet at each point.
 *
 * The services are cdecl with their arguments on the stack (Windows 98
 * DDK, inc/win98/VXDLDR.H: service numbers 8, 0Bh, 0Ch and 0Dh of device
 * 27h); vxd.asm's thunks call them. The export table list argument is 0,
 * the system's list, as in that header's declarations.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/wkcc.h"

typedef unsigned long ULONG;
typedef unsigned short USHORT;

ULONG WK_CDECL WkPeldrGetModuleHandle(const char *name);
ULONG WK_CDECL WkPeldrGetProcAddress(ULONG module, const char *name, ULONG list);
long WK_CDECL WkPeldrAddExportTable(ULONG *table, const char *module, ULONG functions, ULONG names,
    ULONG ordinalBase, const char **nameList, const USHORT *ordinals, void **addresses, ULONG list);
long WK_CDECL WkPeldrRemoveExportTable(ULONG table, ULONG list);
void WK_CDECL WkPeldrProbe(ULONG phase);
/* vxd.asm's descriptor (VxD_Desc_Block, Windows 98 DDK VMM.H): DDB_Init_Order
 * at offset 14h, after DDB_Next, the SDK version, the device number, the
 * version bytes, the flags and the eight-byte name. */
extern unsigned char WkDescriptor[];
#define DDB_INIT_ORDER 0x14

#define COM1 0x3f8

/* ------------------------------------------------------------ output */

static void put(char c)
{
    ULONG wait;
    WkCcOutByte(0xe9, (unsigned char)c);
    /* The transmit holding register empty (line status bit 5), waited for
     * a bounded time: a port with no UART reads FFh and is not waited on. */
    for (wait = 0; wait < 100000 && !(WkCcInByte(COM1 + 5) & 0x20); ++wait)
        ;
    WkCcOutByte(COM1, (unsigned char)c);
}

static void text(const char *s)
{
    while (*s) put(*s++);
}

static void hex(ULONG v)
{
    int i;
    text("0x");
    for (i = 28; i >= 0; i -= 4) put("0123456789ABCDEF"[(v >> i) & 15]);
}

static void dec(long v)
{
    char b[12];
    int n = 0;
    ULONG u = v < 0 ? (ULONG)-v : (ULONG)v;
    if (v < 0) put('-');
    do { b[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n) put(b[--n]);
}

static const char *phaseName;

static void head(void)
{
    text("PELDRPROBE ");
    text(phaseName);
    put(' ');
}

static void eol(void)
{
    text("\r\n");
}

/* ------------------------------------------------------- the questions */

/* Forwarders for a duplicate name: if the loader takes the test table's
 * address for a name the system already has, a driver bound in the window
 * still reaches the system's routine. */
static ULONG ntRoutine, halRoutine;
static __declspec(naked) void ntForward(void) { __asm { jmp dword ptr [ntRoutine] } }
static __declspec(naked) void halForward(void) { __asm { jmp dword ptr [halRoutine] } }
/* The new names' addresses: never called, only compared. */
static ULONG newMarks[4];

static ULONG module(const char *name)
{
    ULONG h = WkPeldrGetModuleHandle(name);
    head();
    text("GetModuleHandle ");
    text(name);
    text(" = ");
    hex(h);
    eol();
    return h;
}

static ULONG lookup(ULONG h, const char *moduleName, const char *name, const char *who)
{
    ULONG a = 0;
    head();
    text("GetProcAddress ");
    text(moduleName);
    put(' ');
    text(name);
    text(" (");
    text(who);
    text(") = ");
    if (h) {
        a = WkPeldrGetProcAddress(h, name, 0);
        hex(a);
    } else {
        text("not asked, no module handle");
    }
    eol();
    return a;
}

/* What an address found after a registration is: the test table's, the
 * system's as found before, none, or another. */
static void which(ULONG found, ULONG test, ULONG system)
{
    text(found == 0 ? " none" : found == test ? " test-table" : found == system ? " system" : " other");
}

static void again(const char *moduleName, const char *name, ULONG test, ULONG system, const char *when)
{
    ULONG h = WkPeldrGetModuleHandle(moduleName);
    ULONG a = h ? WkPeldrGetProcAddress(h, name, 0) : 0;
    head();
    text("GetProcAddress ");
    text(when);
    put(' ');
    text(moduleName);
    put(' ');
    text(name);
    text(" handle ");
    hex(h);
    text(" = ");
    hex(a);
    text(" test ");
    hex(test);
    text(" system ");
    hex(system);
    which(a, test, system);
    eol();
}

static long add(ULONG *table, const char *moduleName, const char *what, ULONG count, const char **names,
    const USHORT *ordinals, void **addresses)
{
    long rc;
    *table = 0;
    rc = WkPeldrAddExportTable(table, moduleName, count, count, 0, names, ordinals, addresses, 0);
    head();
    text("AddExportTable ");
    text(moduleName);
    put(' ');
    text(what);
    text(" rc ");
    dec(rc);
    text(" table ");
    hex(*table);
    eol();
    return rc;
}

static void removeTable(ULONG table, const char *moduleName, const char *what)
{
    head();
    text("RemoveExportTable ");
    text(moduleName);
    put(' ');
    text(what);
    text(" rc ");
    if (table) dec(WkPeldrRemoveExportTable(table, 0));
    else text("not asked, no table");
    eol();
}

static const USHORT ord1[1] = { 0 }, ord2[2] = { 0, 1 };

/* One module's registration questions. The names of each table are in
 * ascending order, as a PE export directory's are. */
static void registration(const char *moduleName, const char *newName, const char *dupName, const char *newName2,
    ULONG system, ULONG *mark, void (*forward)(void))
{
    const char *one[1];
    const char *two[2];
    void *oneAddr[1], *twoAddr[2];
    ULONG t1 = 0, t2 = 0;
    one[0] = newName;
    oneAddr[0] = &mark[0];
    add(&t1, moduleName, newName, 1, one, ord1, oneAddr);
    again(moduleName, newName, (ULONG)&mark[0], 0, "after-add");
    if (system) {
        two[0] = dupName;
        two[1] = newName2;
        twoAddr[0] = (void *)forward;
        twoAddr[1] = &mark[1];
        add(&t2, moduleName, "duplicate", 2, two, ord2, twoAddr);
        again(moduleName, dupName, (ULONG)forward, system, "after-add");
        again(moduleName, newName2, (ULONG)&mark[1], 0, "after-add");
    } else {
        head();
        text("AddExportTable ");
        text(moduleName);
        text(" duplicate not asked: ");
        text(dupName);
        text(" not found");
        eol();
    }
    removeTable(t1, moduleName, newName);
    if (t2) removeTable(t2, moduleName, "duplicate");
    again(moduleName, newName, (ULONG)&mark[0], 0, "after-remove");
    if (system) {
        again(moduleName, dupName, (ULONG)forward, system, "after-remove");
        again(moduleName, newName2, (ULONG)&mark[1], 0, "after-remove");
    }
}

/* The WDM drivers the 98 first edition, Second Edition and Millennium
 * Edition bases carry in SYSTEM32\DRIVERS (each base's listing read from
 * its disk; the USB ones on Millennium Edition alone), and PCI.SYS. */
static const char *const drivers[] = {
    "USBD.SYS", "UHCD.SYS", "OPENHCI.SYS", "USBHUB.SYS", "USBCCGP.SYS", "PCI.SYS", "WINACPCI.SYS",
    "HIDCLASS.SYS", "HIDPARSE.SYS", "HIDUSB.SYS", "SWENUM.SYS", "GAMEENUM.SYS", "UPDATE.SYS", "WDMFS.SYS",
    "WMIDRV.SYS", "WMILIB.SYS", "KS.SYS", "STREAM.SYS", "PORTCLS.SYS", "KMIXER.SYS", "SYSAUDIO.SYS",
    "WDMAUD.SYS", "REDBOOK.SYS", "1394BUS.SYS", "OHCI1394.SYS", "TDI.SYS", "TCPIP.SYS"
};

static void loaded(void)
{
    ULONG i, ndis;
    for (i = 0; i < sizeof(drivers) / sizeof(drivers[0]); ++i) module(drivers[i]);
    ndis = module("ndis.sys");
    lookup(ndis, "ndis.sys", "NdisAllocateMemory", "ndis");
}

void WK_CDECL WkPeldrProbe(ULONG phase)
{
    ULONG nt, ntUpper, hal;
    phaseName = phase == 1 ? "device-init" : "init-complete";
    head();
    text("start");
    eol();
    head();
    text("WINWDM Init_Order = ");
    hex(*(ULONG *)(WkDescriptor + DDB_INIT_ORDER));
    eol();
    nt = module("ntoskrnl.exe");
    ntUpper = module("NTOSKRNL.EXE");
    hal = module("hal.dll");
    ntRoutine = lookup(nt, "ntoskrnl.exe", "IofCallDriver", "ntkern");
    lookup(nt, "ntoskrnl.exe", "KeInitializeDpc", "vmm");
    lookup(nt, "ntoskrnl.exe", "KeFlushWriteBuffer", "ntkern");
    lookup(nt, "ntoskrnl.exe", "KeQueryRuntimeThread", "none");
    lookup(nt, "ntoskrnl.exe", "KeQueryPerformanceCounter", "none under ntoskrnl.exe");
    lookup(ntUpper, "NTOSKRNL.EXE", "IofCallDriver", "ntkern");
    halRoutine = lookup(hal, "hal.dll", "KeQueryPerformanceCounter", "vtd");
    lookup(hal, "hal.dll", "KeFlushWriteBuffer", "none under hal.dll");
    lookup(hal, "hal.dll", "IofCallDriver", "none under hal.dll");
    registration("ntoskrnl.exe", "WkProbeName", "IofCallDriver", "WkProbeName2", ntRoutine, &newMarks[0],
        ntForward);
    registration("hal.dll", "KeFlushWriteBuffer", "KeQueryPerformanceCounter", "WkProbeHalName", halRoutine,
        &newMarks[2], halForward);
    loaded();
    module("ntoskrnl.exe");
    module("hal.dll");
    head();
    text("done");
    eol();
    if (phase != 1) text("PELDRPROBE end\r\n");
}
