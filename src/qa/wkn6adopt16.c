/* Package-scoped NetDi installer (Windows 98 DDK NETDI.H and SETUPX.H).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <windows.h>
#include <netdi.h>
#include "wkn6adopt_abi.h"
#include "wkn6adopt_choose.h"

#define WK_N6_HELPER "\\WKN51\\WKN6A32.DLL"
#define WK_N6_TRACE "\\WKN6ADPT.LOG"
#define WK_N6_TRACE_LIMIT 32768L
#define WK_N6_TRACE_KEY "Software\\WINWDM"
#define WK_N6_TRACE_VALUE "Ndis6AdoptTrace"
enum { WK_N6_FILE_NOT_FOUND = 2, WK_N6_PATH_NOT_FOUND = 3 };

/* The callback runs on its caller's 16-bit stack: SETUPX and NETDI under
 * Device Manager, the Network control panel, a 32-bit caller's thunk or a
 * small Win16 program (8 KB). The default install and removal, with the
 * NetDi messages they send back to the callback, run above the frames the
 * callback keeps live across DefNdiProc, so only the exported function's
 * own frame is live there: every DefNdiProc call is made by WkN6AdoptNdi
 * itself, and the steps before and after it return first. Messages other
 * than install and removal go straight to DefNdiProc. All buffers and the
 * state kept between the steps live in one global block per call. The
 * steps use a private stack on 98 SE and the caller's stack on Me. */
/* Generic Thunk API (see the Win16 USB property-page thunk in the
 * rdc-usb-windows tree, design record 0095). The loader and export lookup
 * take LPCSTR directly. Translate the request before the numeric call. */
typedef DWORD (FAR PASCAL *Load32)(LPCSTR, DWORD, DWORD);
typedef DWORD (FAR PASCAL *Find32)(DWORD, LPCSTR);
typedef DWORD (FAR PASCAL *Free32)(DWORD);
typedef DWORD (FAR PASCAL *Flat32)(LPVOID, UINT);
typedef DWORD (FAR CDECL *Call32)(DWORD, DWORD, DWORD, ...);

/* On 98 SE the helper call used 13584 bytes at install and 11868 at
 * removal. On the old 8 KB caller stack it changed 118 guard bytes at
 * removal, reaching 450 bytes below the floor. Leave 32 KB above the
 * instance header and 512-byte probe guard. */
#define STACK_SIZE 0x8000U
#define STACK_FLOOR 0x210U
#define STACK_BOTTOM (STACK_FLOOR + STACK_SIZE)
#define STACK_BYTES (STACK_BOTTOM + 2UL)
#if STACK_BYTES > 0x10000UL
#error Private stack must fit in one selector
#endif

typedef struct {
    Free32 unload;
    Call32 call;
    DWORD module, proc, flat;
} Helper32;

#ifdef WK_N6_STACKPROBE
/* Test builds only: paint the free stack below the callback and report how
 * deep each step reached and how much room stayed above the stack's floor
 * (the caller's instance data, offsets 0Ah and 0Eh: pStackTop, pStackBot). */
enum {
    PROBE_SETUP, PROBE_REG, PROBE_LOAD, PROBE_LIB, PROBE_CALL,
    PROBE_TRACE, PROBE_UNLOAD, PROBE_DEFAULT, PROBE_OTHER, PROBE_STEPS
};
#define PROBE_FILL 0xA5
#define PROBE_BELOW_MAX 512

typedef struct {
    WORD low, below, distance;
} ProbeStep;

typedef struct {
    WORD valid, selector, top, bottom, entry, frame, painted, room, guardStart, firstBelow;
    ProbeStep steps[PROBE_STEPS];
    BYTE guard[PROBE_BELOW_MAX];
} Probe;
#endif

typedef struct {
    WkN6Request request;        /* first: GlobalAlloc aligns it for the 32-bit helper */
    Helper32 helper;
    LPDEVICE_INFO info;
    DWORD node;
    DWORD priorStartFlag;
    DWORD captured;
    HGLOBAL stackMemory;
    WORD stackSelector;
    WORD entrySP, entryTop;
    HNDI ndi;
    UINT message;
    RETERR undo;
    RETERR result;
    int link;
    int loaded;
    int tracing;
    int callerStack;
    int removeStep;
    int reinstall;              /* 1: pass through; 2: keep an adoption */
    int deferred;               /* 1: the helper said the thread lacks room */
    DWORD stateWhy;             /* keyState's deciding check, for the trace */
    DWORD flags;                /* NDI_INSTALL lParam: NDIF_* */
#ifdef WK_N6_STACKPROBE
    Probe callerProbe, privateProbe;
#endif
    char path[260];
#ifdef WK_N6_STACKPROBE
    /* The fixed fields and both sets of below-floor details take fewer
     * than 700 bytes, including the NUL, even with five-digit WORDs. */
    char line[768];
#else
    char line[112];
#endif
    OFSTRUCT open;
    /* Also holds a cleanup record: at most 65 + 256 bytes (record 0135). */
    char driver[324];
    char identity[256];
    char prior[5];
    char keep[3][128];          /* NTMPDriver, DeviceVxDs, DevLoader */
    int keepState[3];
    unsigned recordSize;
    char record[324];
} Work;

/* The class key values the adoption owns across a reinstall. */
static const char FAR * const keepNames[3] = { "NTMPDriver", "DeviceVxDs", "DevLoader" };

/* What WkN6AdoptNdi does after a preparing step returns. */
enum { STEP_DONE, STEP_DEFAULT, STEP_CAPTURED, STEP_UNDO };

typedef int (__near *StackStep)(Work FAR *);

/* The Win16 SDK declares SwitchStackTo void. In 98 SE and Me KRNL386.EXE
 * (record 0135), it preserves DS, SI and DI and sets BP to the new stack
 * bottom. It pushes zero at [BP-2] and copies this frame's two bytes from
 * old [BP-4] to new [BP-4], skipping old [BP-2]. SwitchStackBack restores
 * the old SS:SP and BP and preserves AX, DX, DS, SI and DI. This frame
 * carries Work in DI:SI across the first switch and the result in SI
 * across the second. */
static int switchAndCall(Work FAR *, WORD, StackStep, WORD, WORD);
#pragma aux switchAndCall = \
    "push bp" "mov bp,sp" "push bx" "push bx" \
    "push dx" "push cx" "push ax" "call SwitchStackTo" \
    "mov ax,si" "mov dx,di" "call word ptr [bp-4]" \
    "mov si,ax" "call SwitchStackBack" "mov ax,si" \
    "mov sp,bp" "pop bp" \
    parm [di si] [dx] [bx] [cx] [ax] value [ax] modify exact [ax bx cx dx si di es];

static int runStep(Work FAR *work, StackStep step)
{
    if (work->callerStack) return step(work);
    return switchAndCall(work, work->stackSelector, step, STACK_BOTTOM, STACK_FLOOR);
}

static int isWindowsMe(Work FAR *work)
{
    HKEY key;
    DWORD type = 0, size = sizeof(work->line);
    char FAR *version = work->line;
    if (!SURegOpenKey(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion", &key)) {
        int registryOk = !SURegQueryValueEx(key, "VersionNumber", NULL, &type, version, &size);
        SURegCloseKey(key);
        if (registryOk)
            return wkN6ChooseCallerStack(1, type == REG_SZ && size >= 5 &&
                size <= sizeof(work->line) && !version[size - 1] &&
                version[0] == '4' && version[1] == '.' && version[2] == '9' && version[3] == '0', 0);
    }
    /* HIWORD: DOS major in the high byte; Me is DOS 8.00 (0135). */
    return wkN6ChooseCallerStack(0, 0, HIWORD(GetVersion()));
}

WORD stackSP(void);
#pragma aux stackSP = "mov ax,sp" value [ax] modify exact [ax];
/* pStackTop in the Win16 stack header (record 0135). */
WORD stackTop(void);
#pragma aux stackTop = "mov ax,ss:[0Ah]" value [ax] modify exact [ax];

static int allocStack(Work FAR *work)
{
    /* KERNEL writes the saved stack and bounds in the zeroed header.
     * The extra word keeps SP (8210h) inside the allocation (8212h). */
    work->stackMemory = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, STACK_BYTES);
    if (!work->stackMemory) return 0;
    /* A fixed Win16 global allocation returns its selector as the handle. */
    work->stackSelector = (WORD)work->stackMemory;
    return 1;
}

/* Stage tracing is for diagnosis and off by default: HKLM\Software\WINWDM
 * value Ndis6AdoptTrace = "1" turns it on. The check and every trace run
 * between the steps, never under DefNdiProc. Each call passes its own block
 * down: a module-static pointer would be shared by every task, and
 * DefNdiProc can yield to another task that enters the callback. */
static int traceWanted(Work FAR *work)
{
    HKEY key;
    DWORD type = 0, size = sizeof(work->line);
    if (SURegOpenKey(HKEY_LOCAL_MACHINE, WK_N6_TRACE_KEY, &key)) return 0;
    if (SURegQueryValueEx(key, WK_N6_TRACE_VALUE, NULL, &type, work->line, &size)) size = 0;
    SURegCloseKey(key);
    return type == REG_SZ && size == 2 && work->line[0] == '1' && !work->line[1];
}

static void writeLine(Work FAR *work, int bytes)
{
    UINT length;
    HFILE file;
    LONG end;
    length = GetWindowsDirectory(work->path, sizeof(work->path));
    if (!length || length + sizeof(WK_N6_TRACE) > sizeof(work->path)) return;
    lstrcat(work->path, WK_N6_TRACE);
    file = OpenFile(work->path, &work->open, OF_WRITE | OF_SHARE_EXCLUSIVE);
    if (file == HFILE_ERROR && work->open.nErrCode == WK_N6_FILE_NOT_FOUND)
        file = OpenFile(work->path, &work->open, OF_CREATE | OF_WRITE | OF_SHARE_EXCLUSIVE);
    if (file == HFILE_ERROR) return;
    end = _llseek(file, 0, 2);
    if (end >= 0 && end + bytes > WK_N6_TRACE_LIMIT)
        end = _llseek(file, 0, 0);
    if (end >= 0 && _lwrite(file, work->line, bytes) == (UINT)bytes) {
        if (!end) _lwrite(file, work->line, 0);
    } else if (end >= 0 && _llseek(file, end, 0) == end) {
        /* Drop a partial record while the file is still exclusively open. */
        _lwrite(file, work->line, 0);
    }
    _lclose(file);
}

#ifdef WK_N6_STACKPROBE
static void probeLap(Probe FAR *probe, int step);
#define PROBE_START(work, first, entry, top) \
    probeStart(&(work)->callerProbe, entry, top, (WORD)(DWORD)(void FAR *)(first) + sizeof(*(first)))
#define PROBE_PRIVATE_START(work) \
    do { if (!(work)->callerStack) probeStart(&(work)->privateProbe, stackSP(), stackTop(), STACK_BOTTOM); } while (0)
/* A lap closes the previous interval. Close OTHER before each measured
 * region and close that region before resuming unclassified work. */
#define PROBE_LAP(work, step) \
    probeLap((work)->callerStack ? &(work)->callerProbe : &(work)->privateProbe, step)
#define PROBE_CALLER_LAP(work, step) probeLap(&(work)->callerProbe, step)
#define PROBE_REPORT(work) runStep(work, probeReport)
#else
#define PROBE_START(work, first, entry, top)
#define PROBE_PRIVATE_START(work)
#define PROBE_LAP(work, step)
#define PROBE_CALLER_LAP(work, step)
#define PROBE_REPORT(work)
#endif

static void trace(Work FAR *work, const char FAR *stage, DWORD result)
{
    if (!work->tracing) return;
    PROBE_LAP(work, PROBE_OTHER);
    writeLine(work, wsprintf(work->line, "%lu msg=%u hndi=%u devnode=%08lX %s rc=%lu\r\n",
                             GetTickCount(), work->message, (UINT)work->ndi, work->node, stage, result));
    PROBE_LAP(work, PROBE_TRACE);
}

/* "<stage> <text>", for the lines the guest rig parses: "headroom <bytes>"
 * and "deferred NNNN". */
static void traceText(Work FAR *work, const char FAR *stage, const char FAR *text)
{
    if (!work->tracing) return;
    PROBE_LAP(work, PROBE_OTHER);
    writeLine(work, wsprintf(work->line, "%lu msg=%u hndi=%u devnode=%08lX %s %s\r\n",
                             GetTickCount(), work->message, (UINT)work->ndi, work->node, stage, text));
    PROBE_LAP(work, PROBE_TRACE);
}

#ifdef WK_N6_STACKPROBE
WORD probeSS(void);
#pragma aux probeSS = "mov ax,ss" value [ax] modify exact [ax];
WORD probeLimit(WORD selector);
#pragma aux probeLimit = "xor ax,ax" "lsl ax,dx" parm [dx] value [ax] modify exact [ax];

static void probePaint(Probe FAR *probe)
{
    volatile BYTE FAR *stack = (volatile BYTE FAR *)MAKELP(probeSS(), 0);
    /* Sampling SP inside this frame makes the reported room conservative. */
    WORD at, sp = stackSP();
    WORD end = sp > WK_N6_PROBE_MARGIN ? sp - WK_N6_PROBE_MARGIN : 0;
    for (at = probe->top; at < end; ++at) stack[at] = PROBE_FILL;
    probe->painted = at;
}

static void probeLap(Probe FAR *probe, int step)
{
    volatile BYTE FAR *stack = (volatile BYTE FAR *)MAKELP(probeSS(), 0);
    ProbeStep FAR *reading = &probe->steps[step];
    WORD at, changed = 0;
    if (!probe->valid) return;
    for (at = probe->top; at < probe->painted && stack[at] == PROBE_FILL; ++at)
        ;
    if (at - probe->top < probe->room) probe->room = at - probe->top;
    if (at < probe->painted && at < reading->low) reading->low = at;
    for (at = probe->guardStart; at < probe->top; ++at) {
        BYTE value = stack[at];
        WORD index = at - probe->guardStart;
        if (value == probe->guard[index]) continue;
        /* Carry the observed bytes into the next lap so a persistent
         * change is charged only to the region that made it. */
        probe->guard[index] = value;
        ++changed;
        if (probe->top - at > reading->distance) reading->distance = probe->top - at;
    }
    if (changed > reading->below) reading->below = changed;
    if (changed && !probe->firstBelow) probe->firstBelow = step + 1;
    probePaint(probe);
}

/* entry: the callback's stack pointer after its prologue; caller: the
 * offset just above the callback's arguments. */
static void probeStart(Probe FAR *probe, WORD entry, WORD top, WORD caller)
{
    WORD selector = probeSS();
    const volatile BYTE FAR *stack = (const volatile BYTE FAR *)MAKELP(selector, 0);
    const WORD FAR *header = (const WORD FAR *)stack;
    WORD limit = probeLimit(selector);
    WORD at, bound;
    int step;
    probe->selector = selector;
    probe->entry = entry;
    probe->frame = caller - entry;
    if (limit < WK_N6_STACK_TOP_MIN) return;
    probe->top = top;
    probe->bottom = header[7];
    bound = wkN6ProbeBound(entry, caller, probe->top, probe->bottom, limit);
    if (!bound) return;
    probe->bottom = bound;
    probe->valid = 1;
    probe->room = 0xFFFF;
    probe->guardStart = probe->top - WK_N6_STACK_TOP_MIN > PROBE_BELOW_MAX ?
        probe->top - PROBE_BELOW_MAX : WK_N6_STACK_TOP_MIN;
    for (at = probe->guardStart; at < probe->top; ++at)
        probe->guard[at - probe->guardStart] = stack[at];
    for (step = 0; step < PROBE_STEPS; ++step) probe->steps[step].low = 0xFFFF;
    probePaint(probe);
}

static const char FAR * const probeNames[] = {
    "setup", "reg", "load", "lib", "call", "trace", "unload", "default", "other"
};

static WORD probeDepth(Probe FAR *probe, int step, WORD origin)
{
    WORD low = probe->steps[step].low;
    return low == 0xFFFF ? 0 : origin - low;
}

static WORD probeSummary(char FAR *line, Probe FAR *probe, const char FAR *prefix)
{
    WORD below = 0, distance = 0, at;
    int step;
    for (step = 0; step < PROBE_STEPS; ++step) {
        ProbeStep FAR *reading = &probe->steps[step];
        if (reading->below > below) below = reading->below;
        if (reading->distance > distance) distance = reading->distance;
    }
    at = wsprintf(line, " %sroom=%u %sbelow=%u %sbelowstep=%s %sbelowdepth=%u",
                  prefix, probe->room, prefix, below, prefix,
                  probe->firstBelow ? probeNames[probe->firstBelow - 1] : "none", prefix, distance);
    for (step = 0; step < PROBE_STEPS; ++step) {
        ProbeStep FAR *reading = &probe->steps[step];
        if (reading->below)
            at += wsprintf(line + at, " %s%sbelow=%u/%u", prefix, probeNames[step],
                           reading->below, reading->distance);
    }
    return at;
}

static int __near probeReport(Work FAR *work)
{
    Probe FAR *caller = &work->callerProbe;
    Probe FAR *p = work->callerStack ? caller : &work->privateProbe;
    WORD at, depth, lib;
    WORD wf;
    DWORD gv;
    int step;
    if (!work->tracing) return STEP_DONE;
    PROBE_LAP(work, PROBE_OTHER);
    gv = GetVersion();
    wf = LOWORD(GetWinFlags());
    if (!caller->valid || !p->valid) {
        if (work->callerStack) {
            writeLine(work, wsprintf(work->line,
                                     "STACK msg=%u unknown ss=%04X entry=%04X top=%04X bottom=%04X pstack=0 gv=%08lX wf=%04X\r\n",
                                     work->message, caller->selector, caller->entry,
                                     caller->top, caller->bottom, gv, wf));
            return STEP_DONE;
        }
        writeLine(work, wsprintf(work->line,
                                 "STACK msg=%u unknown ss=%04X entry=%04X top=%04X bottom=%04X private=%u gv=%08lX wf=%04X\r\n",
                                 work->message, caller->selector, caller->entry,
                                 caller->top, caller->bottom, p->valid, gv, wf));
        return STEP_DONE;
    }
    at = wsprintf(work->line, "STACK msg=%u size=%u caller=%u frame=%u pstack=%u gv=%08lX wf=%04X",
                  work->message, caller->bottom - caller->top,
                  caller->bottom - (caller->entry + caller->frame), caller->frame,
                  work->callerStack ? 0U : STACK_SIZE, gv, wf);
    lib = probeDepth(p, PROBE_LIB, work->callerStack ? caller->entry : p->bottom);
    for (step = 0; step < PROBE_STEPS; ++step) {
        depth = work->callerStack || step == PROBE_DEFAULT ? probeDepth(caller, step, caller->entry) :
            probeDepth(p, step, p->bottom);
        if (step == PROBE_LOAD) {
            /* The whole open also includes the separately lapped LIB call. */
            at += wsprintf(work->line + at, " load=%u lookup=%u", lib > depth ? lib : depth, depth);
        } else {
            at += wsprintf(work->line + at, " %s=%u", probeNames[step], depth);
        }
    }
    at += wsprintf(work->line + at, " dispatch=%u", probeDepth(caller, PROBE_OTHER, caller->entry));
    at += probeSummary(work->line + at, caller, "");
    if (!work->callerStack) at += probeSummary(work->line + at, p, "p");
    at += wsprintf(work->line + at, "\r\n");
    writeLine(work, at);
    return STEP_DONE;
}
#endif

static int copyString(char FAR *out, const char FAR *in, unsigned capacity)
{
    unsigned i;
    if (in)
        for (i = 0; i < capacity; ++i)
            if (!(out[i] = in[i])) return i != 0;
    out[0] = 0;
    return 0;
}

static LPDEVICE_INFO deviceInfo(HNDI ndi)
{
    LPDEVICE_INFO info = NULL;
    /* SETUPX.H defines and validates this DEVICE_INFO layout. */
    if (NdiGetDeviceInfo(ndi, &info) != OK || !info || info->cbSize != sizeof(*info)) return NULL;
    return info;
}

static int hasPrefix(const char FAR *text, const char FAR *lower)
{
    while (*lower) {
        char ch = *text++;
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != *lower++) return 0;
    }
    return 1;
}

static int deviceIdentity(LPDEVICE_INFO info, char FAR *identity)
{
    return info && info->dnDevnode && info->hRegKey == HKEY_LOCAL_MACHINE &&
        copyString(identity, info->szRegSubkey, sizeof(info->szRegSubkey) < 256 ?
                   sizeof(info->szRegSubkey) : 256) && hasPrefix(identity, "enum\\");
}

/* Distinguish an absent Driver value from a foreign binding. Only the
 * former can establish that a later native install created a new link. */
enum { LINK_ERROR = -1, LINK_ABSENT, LINK_NET, LINK_OTHER };

static int netLink(Work FAR *work, const char FAR *identity, char FAR *instance)
{
    char FAR *driver = work->driver;
    HKEY key;
    DWORD type, size = sizeof(work->driver), rc;
    unsigned i;
    rc = SURegOpenKey(HKEY_LOCAL_MACHINE, identity, &key);
    if (rc) return rc == WK_N6_FILE_NOT_FOUND || rc == WK_N6_PATH_NOT_FOUND ? LINK_ABSENT : LINK_ERROR;
    rc = SURegQueryValueEx(key, "Driver", NULL, &type, driver, &size);
    SURegCloseKey(key);
    if (rc == WK_N6_FILE_NOT_FOUND) return LINK_ABSENT;
    if (rc || type != REG_SZ || size < 2 || size > sizeof(work->driver) ||
        driver[size - 1] || lstrlen(driver) != size - 1) return LINK_ERROR;
    if (!hasPrefix(driver, "net\\")) return LINK_OTHER;
    if (size != 9) return LINK_ERROR;
    for (i = 0; i < 4; ++i)
        if (driver[4 + i] < '0' || driver[4 + i] > '9') return LINK_ERROR;
    for (i = 0; i < 4; ++i) instance[i] = driver[4 + i];
    instance[4] = 0;
    return LINK_NET;
}

static int selectedDriver(LPDEVICE_INFO info, WkN6Request FAR *request)
{
    LPDRIVER_NODE selected = info ? info->lpSelectedDriver : NULL;
    UINT length;
    if (!selected) return 0;
    length = GlobalGetAtomName(selected->atInfFileName, request->inf, sizeof(request->inf));
    return length && length < sizeof(request->inf) - 1 &&
        copyString(request->section, selected->lpszSectionName, sizeof(request->section));
}

static int openHelper(Work FAR *work)
{
    Helper32 FAR *helper = &work->helper;
    char FAR *path = work->path;
    UINT length = GetSystemDirectory(path, sizeof(work->path));
    HMODULE kernel = GetModuleHandle("KERNEL");
    Load32 load;
    Find32 find;
    Flat32 flat;
    if (!kernel || !length || length + sizeof(WK_N6_HELPER) > sizeof(work->path)) return 0;
    load = (Load32)GetProcAddress(kernel, "LOADLIBRARYEX32W");
    find = (Find32)GetProcAddress(kernel, "GETPROCADDRESS32W");
    helper->unload = (Free32)GetProcAddress(kernel, "FREELIBRARY32W");
    helper->call = (Call32)GetProcAddress(kernel, "_CALLPROCEX32W");
    flat = (Flat32)GetProcAddress(kernel, "GETVDMPOINTER32W");
    if (!load || !find || !helper->unload || !helper->call || !flat) return 0;
    helper->flat = flat(&work->request, 1);
    if (!helper->flat) return 0;
    lstrcat(path, WK_N6_HELPER);
    PROBE_LAP(work, PROBE_LOAD);
    helper->module = load(path, 0, 0);
    PROBE_LAP(work, PROBE_LIB);
    if (!helper->module) return 0;
    helper->proc = find(helper->module, WK_N6_ENTRY);
    if (helper->proc) return work->loaded = 1;
    helper->unload(helper->module);
    return 0;
}

static DWORD invoke(Work FAR *work, char operation)
{
#ifdef WK_N6_STACKPROBE
    DWORD result;
#endif
    work->request.operation = operation;
#ifdef WK_N6_STACKPROBE
    PROBE_LAP(work, PROBE_OTHER);
    result = work->helper.call(1UL, 0UL, work->helper.proc, work->helper.flat);
    PROBE_LAP(work, PROBE_CALL);
    return result;
#else
    return work->helper.call(1UL, 0UL, work->helper.proc, work->helper.flat);
#endif
}

/* Ask the helper whether this thread may run the deep steps, and trace
 * the room it measured: "headroom <bytes>" (ESP at helper entry less the
 * TIB stack limit), or "headroom unknown" when ESP lies outside the TIB's
 * bounds. The decision itself is the caller (wkn6adopt_abi.h). */
static void route(Work FAR *work)
{
    DWORD answer = invoke(work, WK_N6_ROUTE);
    DWORD room = answer & WK_N6_ROOM_MASK;
    /* A helper that does not know the query (an earlier WKN6A32.DLL
     * answers WK_N6_BAD_REQUEST) gives no valid answer: defer. */
    if (!(answer & WK_N6_ROUTE_VALID)) answer = WK_N6_ROUTE_DEFER | WK_N6_ROOM_UNKNOWN;
    work->deferred = (answer & WK_N6_ROUTE_DEFER) != 0;
    if (room == WK_N6_ROOM_UNKNOWN || !(answer & WK_N6_ROUTE_VALID)) copyString(work->driver, "unknown", 8);
    else wsprintf(work->driver, "%lu", room);
    lstrcat(work->driver, work->deferred ? " defer" : " in place");
    if (answer & WK_N6_ROUTE_RUNDLL) lstrcat(work->driver, " caller=rundll32");
    traceText(work, "headroom", work->driver);
}

/* On a deferral nothing more enters the helper, FREELIBRARY32W included:
 * under RUNDLL32 on 98 SE the 32-bit side runs on the flat alias of this
 * callback's private 16-bit stack, outside the thread's stack bounds, and
 * KERNEL32 raises its stack fault (0x2A0037) when a call made there
 * thunks down to 16-bit code. In retry98-g13 the fault came right after
 * the route trace and before the next step's trace, most likely in
 * FREELIBRARY32W: the 16-bit registry calls that followed had already
 * succeeded earlier in the same call. The helper stays loaded until the
 * process ends. */
static void dropHelper(Work FAR *work)
{
    work->loaded = 0;
}

static void closeHelper(Work FAR *work)
{
    if (work->loaded) {
        PROBE_LAP(work, PROBE_OTHER);
        work->helper.unload(work->helper.module);
        PROBE_LAP(work, PROBE_UNLOAD);
    }
    work->loaded = 0;
}

/* A Network control panel commit (adding a protocol, changing a binding
 * or property) sends NDI_INSTALL for an installed adapter with no selected
 * driver, lParam carrying NDIF_* flags (98 DDK NETDI.H, MYNDI). The missing
 * driver never fails it: a device whose class key holds no adoption passes through to the
 * default handler unchanged. For an adopted one, note the binding values
 * the adoption owns, keep Configuration Manager from starting the device
 * while the INF's AddReg may name the vendor SYS, and write them back
 * afterwards. No file is touched; the stub, companion and cleanup record
 * stay as committed. */
enum { KEEP_ERROR = -1, KEEP_ABSENT, KEEP_READ };

/* A REG_SZ value of the class key, terminated within CAPACITY. */
static int keepRead(HKEY key, const char FAR *name, char FAR *out, unsigned capacity)
{
    DWORD type = 0, size = capacity, rc;
    out[0] = 0;
    rc = SURegQueryValueEx(key, name, NULL, &type, out, &size);
    if (rc == WK_N6_FILE_NOT_FOUND) return KEEP_ABSENT;
    if (rc || type != REG_SZ || !size || size > capacity || out[size - 1] || lstrlen(out) != size - 1) {
        out[0] = 0;
        return KEEP_ERROR;
    }
    return KEEP_READ;
}

/* 1: the adoption is this key's. Its scheme's cleanup record is present
 * (FIRST notes its bytes; the later check requires the same bytes, which
 * release clears) and a device with an Enum identity links to the stub's
 * Net number. 0: it is not, or no longer. KEEP_ERROR: the record could not
 * be read. */
static int keepOwned(Work FAR *work, HKEY key, int first)
{
    DWORD type = 0, size = sizeof(work->driver), rc;
    int known = work->identity[0] != 0, record = 1;
    unsigned i;
    rc = SURegQueryValueEx(key, work->keep[0][2] == '6' ? "WkNdis6Cleanup" : "WkNdis51Cleanup",
                           NULL, &type, work->driver, &size);
    if (rc == WK_N6_FILE_NOT_FOUND) {
        record = 0;
    } else if (rc || type != REG_BINARY || !size || size > sizeof(work->record)) {
        return KEEP_ERROR;
    } else if (first) {
        work->recordSize = (unsigned)size;
        for (i = 0; i < (unsigned)size; ++i) work->record[i] = work->driver[i];
    } else if ((unsigned)size != work->recordSize) {
        record = 0;
    } else {
        for (i = 0; i < (unsigned)size; ++i)
            if (work->record[i] != work->driver[i]) record = 0;
    }
    work->prior[0] = 0;
    if (known) {
        int link = netLink(work, work->identity, work->prior);
        /* Only a confirmed absent or other link means it moved. */
        if (link == LINK_ERROR && record) return KEEP_ERROR;
        if (link != LINK_NET) work->prior[0] = 0;
    }
    return wkN6KeepOwned(work->keep[0], work->keep[1], record, known, work->prior[0] ? work->prior : NULL);
}

/* 1 when either scheme's cleanup record is present or cannot be read:
 * an unreadable binding may then belong to an adoption. */
static int keepAnyRecord(Work FAR *work, HKEY key)
{
    DWORD type, size, rc;
    type = 0, size = sizeof(work->driver);
    rc = SURegQueryValueEx(key, "WkNdis6Cleanup", NULL, &type, work->driver, &size);
    if (rc != WK_N6_FILE_NOT_FOUND) return 1;
    type = 0, size = sizeof(work->driver);
    rc = SURegQueryValueEx(key, "WkNdis51Cleanup", NULL, &type, work->driver, &size);
    return rc != WK_N6_FILE_NOT_FOUND;
}

/* The 98 DDK NETDI.LIB exports NdiRegOpenKey but not NdiRegCloseKey; the
 * key it opens is a registry handle that SURegCloseKey closes. */
static int beginReinstall(Work FAR *work)
{
    LPDEVICE_INFO info = work->info;
    HKEY key;
    int i, owned = 0;
    trace(work, "reinstall", work->flags);
    work->reinstall = 1;
    PROBE_LAP(work, PROBE_OTHER);
    if (!deviceIdentity(info, work->identity)) work->identity[0] = 0;
    if (NdiRegOpenKey(work->ndi, NULL, &key) == OK) {
        for (i = 0; i < 3; ++i)
            work->keepState[i] = keepRead(key, keepNames[i], work->keep[i], sizeof(work->keep[i]));
        if (work->keepState[0] == KEEP_READ && work->keepState[1] == KEEP_READ &&
            wkN6AdoptedBinding(work->keep[0], work->keep[1])) owned = keepOwned(work, key, 1);
        else if ((work->keepState[0] == KEEP_ERROR || work->keepState[1] == KEEP_ERROR) &&
                 keepAnyRecord(work, key)) owned = KEEP_ERROR;
        SURegCloseKey(key);
    }
    PROBE_LAP(work, PROBE_REG);
    if (!owned) {
        trace(work, "pass", 0);
        return STEP_DEFAULT;
    }
    if (owned == KEEP_ERROR || work->keepState[2] == KEEP_ERROR) {
        trace(work, "keep", WK_N6_FAILED);
        work->result = ERR_NDI_REG_API;
        return STEP_DONE;
    }
    work->reinstall = 2;
    if (info) {
        work->priorStartFlag = info->Flags & DI_DONOTCALLCONFIGMG;
        info->Flags |= DI_DONOTCALLCONFIGMG;
    }
    trace(work, "keep call", 0);
    return STEP_DEFAULT;
}

/* Write back every kept value the default changed (removing a DevLoader
 * it added), while the device still may not start, then end the start
 * guard on the record that was guarded and ask for the restart that loads
 * the kept binding. Nothing is written once release has cleared or
 * changed the record or the device links elsewhere. */
static int endReinstall(Work FAR *work)
{
    LPDEVICE_INFO info = work->info;
    HKEY key;
    DWORD restored = 0, failed = 0, rc;
    int i, owned, now;
    trace(work, "default", work->result);
    if (work->reinstall != 2) return STEP_DONE;
    PROBE_LAP(work, PROBE_OTHER);
    if (NdiRegOpenKey(work->ndi, NULL, &key) != OK) {
        failed = 1;
    } else {
        owned = keepOwned(work, key, 0);
        if (owned == KEEP_ERROR) {
            failed = 1;
        } else if (!owned) {
            trace(work, "keep released", 0);
        } else {
            for (i = 0; i < 3; ++i) {
                now = keepRead(key, keepNames[i], work->driver, sizeof(work->driver));
                if (work->keepState[i] != KEEP_READ) {
                    /* Absent before: remove whatever the default added. */
                    if (now == KEEP_ABSENT) continue;
                    rc = SURegDeleteValue(key, keepNames[i]);
                    if (rc && rc != WK_N6_FILE_NOT_FOUND) ++failed;
                    else ++restored;
                    continue;
                }
                if (!wkN6KeepValue(now == KEEP_READ, work->keep[i], work->driver)) continue;
                if (SURegSetValueEx(key, keepNames[i], 0, REG_SZ, (LPBYTE)work->keep[i],
                                    lstrlen(work->keep[i]) + 1)) ++failed;
                else ++restored;
            }
        }
        SURegCloseKey(key);
    }
    PROBE_LAP(work, PROBE_REG);
    trace(work, "keep", failed ? WK_N6_FAILED : restored);
    if (failed && work->result == OK) work->result = ERR_NDI_REG_API;
    /* The caller owns the guarded record across the callback. */
    if (info) info->Flags = (info->Flags & ~DI_DONOTCALLCONFIGMG) | work->priorStartFlag;
    if (work->result == OK) {
        if (info) info->Flags |= DI_NEEDREBOOT;
        rc = NdiNeedReboot(work->ndi, DI_NEEDREBOOT);
        trace(work, "reboot", rc);
        /* Without a device record the call is the only notification. */
        if (rc != OK && !info) work->result = (RETERR)rc;
    }
    return STEP_DONE;
}

/* The HNDI's class key, registry reads only, so neither the removal of a
 * released adapter nor the deferred install needs a helper call for it.
 * KEY_ADOPTED: positive evidence of a Route B adoption on this key, a
 * cleanup record, intent, original binding, image, companion or bound
 * Enum value of either scheme that reads (or is longer than the buffer),
 * or an NTMPDriver or DeviceVxDs naming a private stub or template.
 * KEY_CLEAN: none of those values is present and both binding values are
 * absent or plain SYS leaves. KEY_UNKNOWN: anything else (a key or value
 * that cannot be read, a binding value of another form). The deferred
 * install refuses only KEY_ADOPTED: on Me the device already links to a
 * new Net key when the callback runs. The removal shortcut takes only
 * KEY_CLEAN. stateWhy names the deciding check: 0 clean, 100+n a state
 * value, 200+n a binding value, 300+n a bound Enum value (n its index),
 * plus 1000 when it could not be read; 1999 when neither the HNDI's key
 * nor Net\INSTANCE (the Enum link's number) can be opened. */
enum { KEY_UNKNOWN = WK_N6_KEY_UNKNOWN, KEY_CLEAN = WK_N6_KEY_CLEAN, KEY_ADOPTED = WK_N6_KEY_ADOPTED };
static const char FAR * const stateNames[12] = {
    "WkNdis6Cleanup", "WkNdis6Intent", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs",
    "WkNdis6Image", "WkNdis6Companion",
    "WkNdis51Cleanup", "WkNdis51Intent", "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
    "WkNdis51Image", "WkNdis51Companion"
};

/* Fold one check into the state (wkN6KeyFold) and note the check that
 * decided it. */
static int keyStep(Work FAR *work, int state, int found, DWORD why)
{
    int next = wkN6KeyFold(state, found);
    if (next != state) work->stateWhy = why;
    return next;
}

#define valueState(rc) wkN6ValueState(rc)

static int keyState(Work FAR *work, const char FAR *instance)
{
    HKEY key, ndi;
    DWORD type, size, rc;
    int i, read, found, state = KEY_CLEAN;
    work->stateWhy = 0;
    if (NdiRegOpenKey(work->ndi, NULL, &key) != OK) {
        /* The Enum link's class key, which the native install would write. */
        if (!instance || !instance[0] ||
            !copyString(work->path, "System\\CurrentControlSet\\Services\\Class\\Net\\", sizeof(work->path)) ||
            lstrlen(work->path) + lstrlen(instance) >= (int)sizeof(work->path)) {
            work->stateWhy = 1999;
            return KEY_UNKNOWN;
        }
        lstrcat(work->path, instance);
        if (SURegOpenKey(HKEY_LOCAL_MACHINE, work->path, &key)) {
            work->stateWhy = 1999;
            return KEY_UNKNOWN;
        }
    }
    for (i = 0; i < 12; ++i) {
        type = 0, size = sizeof(work->driver);
        rc = SURegQueryValueEx(key, stateNames[i], NULL, &type, work->driver, &size);
        found = valueState(rc);
        state = keyStep(work, state, found, (found == KEY_UNKNOWN ? 1100 : 100) + i);
    }
    for (i = 0; i < 2; ++i) {
        read = keepRead(key, keepNames[i], work->keep[i], sizeof(work->keep[i]));
        found = read == KEEP_ABSENT ? KEY_CLEAN : read == KEEP_ERROR ? KEY_UNKNOWN :
            wkN6PlainImage(work->keep[i]) ? KEY_CLEAN :
            wkN6PrivateStub(work->keep[i]) || wkN6SameText(work->keep[i], "wkn6r.sys") ||
            wkN6SameText(work->keep[i], "wkn51r.sys") ? KEY_ADOPTED : KEY_UNKNOWN;
        state = keyStep(work, state, found, (found == KEY_UNKNOWN ? 1200 : 200) + i);
    }
    rc = SURegOpenKey(key, "Ndi", &ndi);
    if (!rc) {
        for (i = 0; i < 2; ++i) {
            type = 0, size = sizeof(work->driver);
            rc = SURegQueryValueEx(ndi, i ? "WkN51BoundEnum" : "WkN6BoundEnum", NULL, &type,
                                   work->driver, &size);
            found = valueState(rc);
            state = keyStep(work, state, found, (found == KEY_UNKNOWN ? 1300 : 300) + i);
        }
        SURegCloseKey(ndi);
    } else if (rc != WK_N6_FILE_NOT_FOUND && rc != WK_N6_PATH_NOT_FOUND) {
        state = keyStep(work, state, KEY_UNKNOWN, 1302);
    }
    SURegCloseKey(key);
    return state;
}

/* Install, before the native install: check the selected driver, note the
 * device's prior link, load the helper and keep the provisional native
 * binding from starting (SETUPX.H and DEVINST.DOC let DiInstallDevice
 * publish files and the class key without calling Configuration Manager). */
static int __near beginInstall(Work FAR *work)
{
    LPDEVICE_INFO info = work->info;
    trace(work, "entry", 0);
    if (work->flags & NDIF_REMOVED) {
        trace(work, "pass", work->flags);
        work->reinstall = 1;
        return STEP_DEFAULT;
    }
    PROBE_LAP(work, PROBE_OTHER);
    if (!info || !info->lpSelectedDriver) {
        PROBE_LAP(work, PROBE_REG);
        return beginReinstall(work);
    }
    if (!selectedDriver(info, &work->request)) {
        PROBE_LAP(work, PROBE_REG);
        trace(work, "prepare", WK_N6_BAD_REQUEST);
        work->result = ERR_NDI_INVALID_DEVICE_INFO;
        return STEP_DONE;
    }
    work->link = LINK_ERROR;
    if (deviceIdentity(info, work->identity)) work->link = netLink(work, work->identity, work->prior);
    else work->identity[0] = 0;
    PROBE_LAP(work, PROBE_REG);
    PROBE_LAP(work, PROBE_OTHER);
    if (!openHelper(work)) {
        PROBE_LAP(work, PROBE_LOAD);
        trace(work, "prepare", WK_N6_NO_HELPER);
        work->result = ERR_NDI_ERROR;
        return STEP_DONE;
    }
    PROBE_LAP(work, PROBE_LOAD);
    route(work);
    if (work->deferred) {
        /* No deep step on this thread. An adopted adapter must be released
         * first: the native install would overwrite its binding. */
        dropHelper(work);
        if (work->link == LINK_NET || work->link == LINK_ERROR) {
            int state = keyState(work, work->link == LINK_NET ? work->prior : NULL);
            trace(work, "key state", work->stateWhy);
            if (state == KEY_ADOPTED) {
                traceText(work, "still adopted: release first", work->prior);
                work->result = ERR_NDI_ERROR;
                return STEP_DONE;
            }
        }
    }
    work->priorStartFlag = info->Flags & DI_DONOTCALLCONFIGMG;
    info->Flags |= DI_DONOTCALLCONFIGMG;
    return STEP_DEFAULT;
}

/* Install, after the native install: commit the adoption, or ask for the
 * native removal that undoes it. */
static int __near commitInstall(Work FAR *work)
{
    WkN6Request FAR *request = &work->request;
    LPDEVICE_INFO info;
    DWORD result;
    if (work->reinstall) return endReinstall(work);
    PROBE_LAP(work, PROBE_OTHER);
    info = deviceInfo(work->ndi);
    PROBE_LAP(work, PROBE_SETUP);
    if (info) info->Flags = (info->Flags & ~DI_DONOTCALLCONFIGMG) | work->priorStartFlag;
    trace(work, "default", work->result);
    /* DI_NOVCP: the caller's copy queue places the files after this returns. */
    trace(work, "flags", info ? info->Flags : 0);
    if (work->result != OK) {
        closeHelper(work);
        return STEP_DONE;
    }
    PROBE_LAP(work, PROBE_OTHER);
    if (!deviceIdentity(info, request->identity) || (work->node && info->dnDevnode != work->node) ||
        (work->identity[0] && lstrcmpi(work->identity, request->identity)) ||
        netLink(work, request->identity, request->instance) != LINK_NET) {
        PROBE_LAP(work, PROBE_REG);
        trace(work, "commit", WK_N6_BAD_REQUEST);
        work->result = ERR_NDI_INVALID_DEVICE_INFO;
        closeHelper(work);
        return STEP_DONE;
    }
    PROBE_LAP(work, PROBE_REG);
    work->node = info->dnDevnode;
    if (work->deferred) {
        /* HOSTCTL ndis6 adopt finds the instance by its package value. */
        traceText(work, "deferred", request->instance);
        return STEP_DONE;
    }
    request->fresh = work->link == LINK_ABSENT && !info->lpClassInstallParams;
    result = invoke(work, WK_N6_INSTALL);
    trace(work, "commit", result);
    if (result == WK_N6_OK) {
        info->Flags |= DI_NEEDREBOOT;
        trace(work, "reboot", NdiNeedReboot(work->ndi, DI_NEEDREBOOT));
        closeHelper(work);
        return STEP_DONE;
    }
    work->result = ERR_NDI_ERROR;
    /* DEVINST.DOC specifies no NDI_REMOVE parameters. Use the NetDi
     * default for both DiRemoveDevice and Net class cleanup. */
    if (result == WK_N6_UNDO_NATIVE) return STEP_UNDO;
    closeHelper(work);
    return STEP_DONE;
}

static int __near endUndo(Work FAR *work)
{
    trace(work, "undo", work->undo);
    trace(work, "undo end", invoke(work, WK_N6_END_UNDO));
    closeHelper(work);
    return STEP_DONE;
}

/* Removal, before the native removal: capture the adoption's identity and
 * cleanup bytes while the class key still exists. */
static int __near beginRemove(Work FAR *work)
{
    WkN6Request FAR *request = &work->request;
    trace(work, "entry", 0);
    work->result = ERR_NDI_INVALID_DEVICE_INFO;
    PROBE_LAP(work, PROBE_OTHER);
    if (!deviceIdentity(work->info, request->identity)) {
        PROBE_LAP(work, PROBE_REG);
        return STEP_DONE;
    }
    work->link = netLink(work, request->identity, request->instance);
    PROBE_LAP(work, PROBE_REG);
    if (work->link == LINK_ERROR) return STEP_DONE;
    if (work->link != LINK_NET) return STEP_DEFAULT;
    PROBE_LAP(work, PROBE_OTHER);
    if (keyState(work, request->instance) == KEY_CLEAN) {
        /* Nothing of Route B is left: no helper call. */
        PROBE_LAP(work, PROBE_REG);
        trace(work, "released", 0);
        return STEP_DEFAULT;
    }
    PROBE_LAP(work, PROBE_REG);
    PROBE_LAP(work, PROBE_OTHER);
    if (!openHelper(work)) {
        PROBE_LAP(work, PROBE_LOAD);
        trace(work, "capture", WK_N6_NO_HELPER);
        work->result = ERR_NDI_ERROR;
        return STEP_DONE;
    }
    PROBE_LAP(work, PROBE_LOAD);
    route(work);
    if (work->deferred) {
        /* Nothing more enters the helper here (dropHelper): an adapter
         * with Route B state must be released before it is removed. */
        dropHelper(work);
        traceText(work, "still adopted: release first", work->request.instance);
        work->result = ERR_NDI_ERROR;
        return STEP_DONE;
    }
    trace(work, "capture call", 0);
    work->captured = invoke(work, WK_N6_CAPTURE);
    trace(work, "capture", work->captured);
    work->result = ERR_NDI_ERROR;
    if (work->captured != WK_N6_OK && work->captured != WK_N6_CAPTURED) {
        closeHelper(work);
        trace(work, "done", work->result);
        return STEP_DONE;
    }
    trace(work, "default call", 0);
    return STEP_CAPTURED;
}

/* Removal, after the native removal: cancel a capture the removal did not
 * use, then release the helper. */
static int __near endRemove(Work FAR *work)
{
    trace(work, "default", work->result);
    if (work->result != OK && work->captured == WK_N6_CAPTURED)
        trace(work, "cancel", invoke(work, WK_N6_CANCEL));
    closeHelper(work);
    trace(work, "done", work->result);
    return STEP_DONE;
}

static int __near prepare(Work FAR *work)
{
    WkN6Request FAR *request = &work->request;
    PROBE_PRIVATE_START(work);
    PROBE_LAP(work, PROBE_OTHER);
    work->info = deviceInfo(work->ndi);
    work->node = work->info ? work->info->dnDevnode : 0;
    work->tracing = traceWanted(work);
    PROBE_LAP(work, PROBE_SETUP);
    request->version = WK_N6_ABI_VERSION;
    request->size[0] = sizeof(*request) & 255;
    request->size[1] = sizeof(*request) >> 8;
    return STEP_DONE;
}

BOOL FAR PASCAL WkDllMain(HINSTANCE module)
{
    (void)module;
    return TRUE;
}

UINT FAR PASCAL WEP(UINT ending)
{
    (void)ending;
    return 1;
}

RETERR FAR PASCAL __loadds WkN6AdoptNdi(HNDI ndi, UINT message, WPARAM wp, LPARAM lp)
{
    HGLOBAL memory;
    Work FAR *work;
    RETERR result;
    WORD entry = stackSP();
    if (message != NDI_INSTALL && message != NDI_REMOVE) return DefNdiProc(ndi, message, wp, lp);
    {
        WORD top = stackTop();
        /* The version registry read uses well under 1 KB. Require that
         * much room when the stack top is readable. */
        if (top >= WK_N6_STACK_TOP_MIN && top < entry &&
            !wkN6CallerHasRoom(entry, top, WK_N6_VERSION_ROOM_MIN)) return ERR_NDI_LOW_MEM;
        memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(*work));
        work = memory ? (Work FAR *)GlobalLock(memory) : NULL;
        if (!work) {
            if (memory) GlobalFree(memory);
            return ERR_NDI_LOW_MEM;
        }
        work->entrySP = entry;
        work->entryTop = top;
    }
    work->ndi = ndi;
    work->message = message;
    work->flags = lp;
    work->callerStack = isWindowsMe(work);
    if (work->callerStack && !wkN6CallerHasRoom(work->entrySP, work->entryTop, WK_N6_CALLER_ROOM_MIN)) {
        work->tracing = traceWanted(work);
        trace(work, "caller stack room too small", ERR_NDI_LOW_MEM);
        result = ERR_NDI_LOW_MEM;
        goto freeWork;
    }
    PROBE_START(work, &ndi, work->entrySP, work->entryTop);
    if (!work->callerStack && !allocStack(work)) {
        result = ERR_NDI_LOW_MEM;
        goto freeWork;
    }
    runStep(work, prepare);
    if (message == NDI_REMOVE) {
        work->removeStep = runStep(work, beginRemove);
        if (work->removeStep != STEP_DONE) {
            PROBE_CALLER_LAP(work, PROBE_OTHER);
            work->result = DefNdiProc(ndi, NDI_REMOVE, wp, lp);
            PROBE_CALLER_LAP(work, PROBE_DEFAULT);
            if (work->removeStep == STEP_CAPTURED) runStep(work, endRemove);
        }
    } else {
        if (runStep(work, beginInstall) != STEP_DONE) {
            PROBE_CALLER_LAP(work, PROBE_OTHER);
            work->result = DefNdiProc(ndi, NDI_INSTALL, wp, lp);
            PROBE_CALLER_LAP(work, PROBE_DEFAULT);
            if (runStep(work, commitInstall) == STEP_UNDO) {
                PROBE_CALLER_LAP(work, PROBE_OTHER);
                work->undo = DefNdiProc(ndi, NDI_REMOVE, 0, 0);
                PROBE_CALLER_LAP(work, PROBE_DEFAULT);
                runStep(work, endUndo);
            }
        }
    }
    PROBE_CALLER_LAP(work, PROBE_OTHER);
    PROBE_REPORT(work);
    result = work->result;
    if (work->stackMemory) GlobalFree(work->stackMemory);
freeWork:
    GlobalUnlock(memory);
    GlobalFree(memory);
    return result;
}
