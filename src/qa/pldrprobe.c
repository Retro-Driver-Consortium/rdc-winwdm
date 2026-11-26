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
 *  - the Init_Order of WINWDM's own descriptor, as the image holds it;
 *  - _PELDR_GetModuleHandle of "ntoskrnl.exe", "NTOSKRNL.EXE" and "hal.dll",
 *    and _PELDR_GetProcAddress on each handle found (a reading at 708fa60
 *    on 98 Second Edition found no handle for any of the three);
 *  - _PELDR_LoadModule of WKPRBSYS.SYS (qa/pldrprobe_img.c), which imports
 *    one name of each VxD that registers names under ntoskrnl.exe or
 *    hal.dll on all three systems (rdc-usb-windows'
 *    docs/gap-analysis/wdm9x.csv), and the address each was bound to;
 *  - _PELDR_AddExportTable of a table of one new name under each of
 *    ntoskrnl.exe (WkProbeName), hal.dll (KeFlushWriteBuffer, which the
 *    three systems register under ntoskrnl.exe only) and ndis.sys
 *    (WkProbeNdisName), and of a table of a name the system has (IofCallDriver
 *    under ntoskrnl.exe, KeQueryPerformanceCounter under hal.dll, each a
 *    forwarder to the system's routine) with a second new name;
 *  - _PELDR_LoadModule of WKPRBIMP.SYS, which imports the three new names
 *    and the two duplicates: whether it binds, which address each name was
 *    bound to (the test table's or the system's), and the magic value each
 *    new name's routine returns when the image calls it; the image freed;
 *  - _PELDR_RemoveExportTable of each table, then both images loaded again:
 *    WKPRBIMP.SYS refused or not, WKPRBSYS.SYS bound to the same addresses
 *    as before or not;
 *  - _PELDR_GetModuleHandle of the WDM drivers the three bases carry in
 *    SYSTEM32\DRIVERS (the USB stack's, PCI.SYS where one exists, the HID,
 *    streaming, audio and WMI ones) and of ndis.sys, with one ndis.sys name
 *    (NdisAllocateMemory) looked up: whether drivers NTKERN.VXD loads are
 *    loaded yet at each point.
 * The rig puts both test images in the Windows SYSTEM folder, C:\WINDOWS
 * on the three bases.
 *
 * The services are cdecl with their arguments on the stack (Windows 98
 * DDK, inc/win98/VXDLDR.H: service numbers 7, 8, 0Ah, 0Bh, 0Ch, 0Dh and 0Eh
 * of device 27h); vxd.asm's thunks call them. The export table list argument is 0,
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
long WK_CDECL WkPeldrLoadModule(ULONG *module, const char *file, ULONG list);
ULONG WK_CDECL WkPeldrGetEntryPoint(ULONG module);
long WK_CDECL WkPeldrFreeModule(ULONG module, ULONG list);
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
 * still reaches the system's routine (its address as WKPRBSYS.SYS was
 * bound to it). */
static ULONG ntRoutine, halRoutine;
static __declspec(naked) void ntForward(void) { __asm { jmp dword ptr [ntRoutine] } }
static __declspec(naked) void halForward(void) { __asm { jmp dword ptr [halRoutine] } }
/* The test names WKPRBIMP.SYS calls, each its own magic value. */
#define MAGIC_NT 0x57500001UL
#define MAGIC_HAL 0x57500002UL
#define MAGIC_NDIS 0x57500003UL
static ULONG WK_CDECL probeNt(void) { return MAGIC_NT; }
static ULONG WK_CDECL probeHal(void) { return MAGIC_HAL; }
static ULONG WK_CDECL probeNdis(void) { return MAGIC_NDIS; }
/* The second new name of each duplicate table: never called, only listed. */
static ULONG newMarks[2];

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
    if (rc) *table = 0;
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

/* ------------------------------------------------------ the test images */

#define WK_PRB_KEY 0x5750524FUL        /* qa/pldrprobe_img.c */
typedef long (__stdcall *PRB_ENTRY)(ULONG *out, ULONG key);

static const char sysImage[] = "C:\\WINDOWS\\SYSTEM\\WKPRBSYS.SYS";
static const char impImage[] = "C:\\WINDOWS\\SYSTEM\\WKPRBIMP.SYS";

/* An image loaded, its entry called with the key, freed. Returns the load's
 * result; out holds what the entry wrote (zero where it wrote nothing). */
static long loadRun(const char *file, const char *when, ULONG *out, ULONG count)
{
    ULONG hl = 0, i;
    PRB_ENTRY entry;
    long rc;
    for (i = 0; i < count; ++i) out[i] = 0;
    rc = WkPeldrLoadModule(&hl, file, 0);
    head();
    text("LoadModule ");
    text(when);
    put(' ');
    text(file);
    text(" rc ");
    dec(rc);
    text(" module ");
    hex(hl);
    eol();
    if (rc || !hl) return rc ? rc : -1;
    entry = (PRB_ENTRY)WkPeldrGetEntryPoint(hl);
    head();
    text("GetEntryPoint ");
    text(when);
    text(" = ");
    hex((ULONG)entry);
    eol();
    if (entry) entry(out, WK_PRB_KEY);
    head();
    text("FreeModule ");
    text(when);
    text(" rc ");
    dec(WkPeldrFreeModule(hl, 0));
    eol();
    return 0;
}

static const char *const sysNames[9] = {
    "ntoskrnl.exe IofCallDriver (ntkern)", "ntoskrnl.exe KeInitializeDpc (vmm)",
    "ntoskrnl.exe KeQuerySystemTime (vtd)", "ntoskrnl.exe KeCancelTimer (vwin32)",
    "ntoskrnl.exe KeSaveFloatingPointState (vmcpd)", "ntoskrnl.exe MmPageEntireDriver (vxdldr)",
    "hal.dll KfAcquireSpinLock (ntkern)", "hal.dll KeGetCurrentIrql (vmm)",
    "hal.dll KeQueryPerformanceCounter (vtd)"
};

/* WKPRBSYS.SYS: one name of each provider, bound or not; before is the
 * first reading's addresses, to say whether a later one is the same. */
static void systemNames(const char *when, ULONG *got, const ULONG *before)
{
    ULONG i;
    long rc = loadRun(sysImage, when, got, 9);
    for (i = 0; i < 9; ++i) {
        head();
        text("bound ");
        text(when);
        put(' ');
        text(sysNames[i]);
        text(" = ");
        if (rc) text("not bound");
        else hex(got[i]);
        if (!rc && before) text(got[i] == before[i] ? " same-as-before" : " differs-from-before");
        eol();
    }
}

static void testNames(const char *when)
{
    ULONG got[8];
    static const char *const what[5] = {
        "ntoskrnl.exe WkProbeName", "hal.dll KeFlushWriteBuffer", "ndis.sys WkProbeNdisName",
        "ntoskrnl.exe IofCallDriver", "hal.dll KeQueryPerformanceCounter"
    };
    ULONG test[5], system[5], i;
    long rc = loadRun(impImage, when, got, 8);
    test[0] = (ULONG)probeNt;
    test[1] = (ULONG)probeHal;
    test[2] = (ULONG)probeNdis;
    test[3] = (ULONG)ntForward;
    test[4] = (ULONG)halForward;
    system[0] = system[1] = system[2] = 0;
    system[3] = ntRoutine;
    system[4] = halRoutine;
    for (i = 0; i < 5; ++i) {
        head();
        text("bound ");
        text(when);
        put(' ');
        text(what[i]);
        text(" = ");
        if (rc) {
            text("not bound");
        } else {
            hex(got[i]);
            text(got[i] == test[i] ? " test-table" : got[i] && got[i] == system[i] ? " system" : " other");
        }
        eol();
    }
    if (!rc) {
        head();
        text("called ");
        text(when);
        text(" WkProbeName ");
        hex(got[5]);
        text(got[5] == MAGIC_NT ? " magic" : " not-magic");
        text(" KeFlushWriteBuffer ");
        hex(got[6]);
        text(got[6] == MAGIC_HAL ? " magic" : " not-magic");
        text(" WkProbeNdisName ");
        hex(got[7]);
        text(got[7] == MAGIC_NDIS ? " magic" : " not-magic");
        eol();
    }
}

static const USHORT ord1[1] = { 0 }, ord2[2] = { 0, 1 };

/* The tables, the image bound against them, the tables removed and both
 * images loaded again. The names of each table are in ascending order, as
 * a PE export directory's are. */
static void registration(void)
{
    ULONG before[9], after[9];
    ULONG tNt = 0, tHal = 0, tNdis = 0, dNt = 0, dHal = 0;
    const char *nNt[1], *nHal[1], *nNdis[1], *dupNt[2], *dupHal[2];
    void *aNt[1], *aHal[1], *aNdis[1], *aDupNt[2], *aDupHal[2];
    systemNames("before", before, 0);
    ntRoutine = before[0];
    halRoutine = before[8];
    nNt[0] = "WkProbeName";
    aNt[0] = (void *)probeNt;
    nHal[0] = "KeFlushWriteBuffer";
    aHal[0] = (void *)probeHal;
    nNdis[0] = "WkProbeNdisName";
    aNdis[0] = (void *)probeNdis;
    add(&tNt, "ntoskrnl.exe", "WkProbeName", 1, nNt, ord1, aNt);
    add(&tHal, "hal.dll", "KeFlushWriteBuffer", 1, nHal, ord1, aHal);
    add(&tNdis, "ndis.sys", "WkProbeNdisName", 1, nNdis, ord1, aNdis);
    if (ntRoutine) {
        dupNt[0] = "IofCallDriver";
        dupNt[1] = "WkProbeName2";
        aDupNt[0] = (void *)ntForward;
        aDupNt[1] = &newMarks[0];
        add(&dNt, "ntoskrnl.exe", "duplicate IofCallDriver and WkProbeName2", 2, dupNt, ord2, aDupNt);
    }
    if (halRoutine) {
        dupHal[0] = "KeQueryPerformanceCounter";
        dupHal[1] = "WkProbeHalName";
        aDupHal[0] = (void *)halForward;
        aDupHal[1] = &newMarks[1];
        add(&dHal, "hal.dll", "duplicate KeQueryPerformanceCounter and WkProbeHalName", 2, dupHal, ord2, aDupHal);
    }
    if (!ntRoutine || !halRoutine) {
        head();
        text("AddExportTable duplicate not asked where the system name was not bound before");
        eol();
    }
    testNames("after-add");
    removeTable(tNt, "ntoskrnl.exe", "WkProbeName");
    removeTable(tHal, "hal.dll", "KeFlushWriteBuffer");
    removeTable(tNdis, "ndis.sys", "WkProbeNdisName");
    if (dNt) removeTable(dNt, "ntoskrnl.exe", "duplicate");
    if (dHal) removeTable(dHal, "hal.dll", "duplicate");
    testNames("after-remove");
    systemNames("after-remove", after, before);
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
    lookup(nt, "ntoskrnl.exe", "IofCallDriver", "ntkern");
    lookup(nt, "ntoskrnl.exe", "KeInitializeDpc", "vmm");
    lookup(nt, "ntoskrnl.exe", "KeQueryRuntimeThread", "none");
    lookup(ntUpper, "NTOSKRNL.EXE", "IofCallDriver", "ntkern");
    lookup(hal, "hal.dll", "KeQueryPerformanceCounter", "vtd");
    lookup(hal, "hal.dll", "KeFlushWriteBuffer", "none under hal.dll");
    registration();
    loaded();
    module("ntoskrnl.exe");
    module("hal.dll");
    head();
    text("done");
    eol();
    if (phase != 1) text("PELDRPROBE end\r\n");
}
