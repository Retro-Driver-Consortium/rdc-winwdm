/* WKN51 boot diagnostics (design record 0070, section 5).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkw120vxd.h"
#include "../ndis/ndisexp.h"
#include <limits.h>
#include <stdarg.h>

unsigned WK_CDECL WkN51ProbeCopyPageTable(unsigned, unsigned, unsigned *, unsigned);
unsigned WK_CDECL WkN51ProbeGetDdb(unsigned);
int WK_CDECL WkN51ProbeHook(void);
int WK_CDECL WkN51ProbeUnhook(void);
int WK_CDECL WkN51HookDevLoader(void);
int WK_CDECL WkN51UnhookDevLoader(void);
void WK_CDECL WkN51Publish(int early);
int WK_CDECL WkN51HookLoadModule(void);
int WK_CDECL WkN51HookLoadModuleEx(void);
int WK_CDECL WkN51HookLoadModule2(void);
int WK_CDECL WkN51HookGetProc(void);
unsigned WK_CDECL WkN51ProbeInitState(void);
unsigned WK_CDECL WkN51ProbeMask(void);
void WK_CDECL WkN51ProbeRestore(unsigned);
void *WK_CDECL WkW120HeapAllocate(unsigned long, unsigned long);
void WK_CDECL WkW120HeapFree(void *, unsigned long);
void WK_CDECL WkW120Debug(const char *);
long WK_CDECL WkW120RegOpenKey(unsigned long, const char *, unsigned long *);
long WK_CDECL WkW120RegQueryValueEx(unsigned long, const char *, unsigned long *,
    unsigned long *, void *, unsigned long *);
long WK_CDECL WkW120RegCloseKey(unsigned long);

#ifdef WK_N51_VXD_TEST
const unsigned char *WK_CDECL WkN51ProbeAddress(unsigned address, unsigned length);
#else
static const unsigned char *WkN51ProbeAddress(unsigned address, unsigned length)
{
    (void)length;
    return (const unsigned char *)(unsigned long)address;
}
#endif

/* VMM.INC (Windows 98 DDK): VxD_Desc_Block offsets, P_PRES and page shift. */
enum {
    DDB_NEXT = 0, DDB_ID = 6, DDB_NAME = 12, DDB_ORDER = 20,
    DDB_CONTROL = 24, DDB_SERVICES = 48, DDB_BYTES = 52,
    PAGE_SHIFT = 12, PAGE_BYTES = 1 << PAGE_SHIFT,
    PAGE_LIMIT = (8 * 1024 * 1024) / PAGE_BYTES,
    HIT_LIMIT = 64, DDB_LIMIT = 256
};

static const unsigned char signature[] = { 0xcd, 0x20, 0x0c, 0, 0x27, 0 };

typedef struct {
    unsigned Site;
    unsigned Count;
    unsigned Hash;
} TABLE_HASH;

typedef struct {
    unsigned Seen;
    unsigned Count;
    int Incomplete;
    TABLE_HASH Tables[HIT_LIMIT];
} READING;

typedef struct {
    WKN_EXP_OBJECT Object;
    unsigned char *Bytes;
} SNAPSHOT;

typedef struct {
    unsigned State, Frame, Caller;
    int Readable;
    WKN_EXP_STATUS Status;
    WKN_EXP_CALL_REPORT Report;
} HOOK_CALL;

static int enabled, observing, loaderEnabled, earlyEnabled, devLoaderHooked;
/* The VxD links its data resident, including uninitialised static storage. */
static READING scanReading, hookReading;
static WKN_EXP_ENTRY entries[512];
/* The hook's pointers can expire before our Device_Init. Pack the copies
 * into a resident buffer so each name uses only the bytes it needs. */
static char nativeNames[16 * 1024];
static unsigned short nativeOffsets[sizeof(entries) / sizeof(entries[0])];
typedef struct {
    unsigned Count, Bytes, Base, Tables;
    int Incomplete;
} NATIVE_READING;

static NATIVE_READING native, pending;
static unsigned pendingFrame;
static int captureApply, applyReady;

static void hexDword(char *out, unsigned value)
{
    static const char hex[] = "0123456789abcdef";
    unsigned shift;

    for (shift = 32; shift;) *out++ = hex[(value >> (shift -= 4)) & 15];
    *out = 0;
}

static void probeLog(const char *format, ...)
{
    static const char prefix[] = "WKN51-PROBE ";
    char line[384], *out = line;
    const char *s;
    char number[9];
    va_list args;

    for (s = prefix; *s; ++s) *out++ = *s;
    va_start(args, format);
    while (*format && out < line + sizeof(line) - 3) {
        if (*format != '%') {
            *out++ = *format++;
            continue;
        }
        ++format;
        if (*format++ == 'x') {
            hexDword(number, va_arg(args, unsigned));
            for (s = number; *s && out < line + sizeof(line) - 3;) *out++ = *s++;
        } else {
            s = va_arg(args, const char *);
            while (*s && out < line + sizeof(line) - 3) {
                *out++ = (char)((unsigned char)*s >= 32 && (unsigned char)*s <= 126 && *s != '"' ? *s : '.');
                ++s;
            }
        }
    }
    va_end(args);
    *out++ = '\r';
    *out++ = '\n';
    *out = 0;
    WkW120Debug(line);
}

static unsigned dword(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int pagePresent(unsigned page)
{
    unsigned entry = 0;
    return WkN51ProbeCopyPageTable(page, 1, &entry, 0) && (entry & 1);
}

/* The scan takes a snapshot a page at a time. The hook borrows names only
 * within its observer. Keep interrupts masked from the PTE check through
 * the read so the uniprocessor VMM cannot switch contexts in between. */
static const unsigned char *liveRead(void *context, unsigned address, unsigned length)
{
    unsigned page, last;
    (void)context;
    if (!address || !length || length - 1 > UINT_MAX - address) return 0;
    page = address >> PAGE_SHIFT;
    last = (address + (length - 1)) >> PAGE_SHIFT;
    for (; page <= last; ++page)
        if (!pagePresent(page)) return 0;
    return WkN51ProbeAddress(address, length);
}

static int copyChecked(unsigned char *out, unsigned address, unsigned length)
{
    unsigned i, flags = WkN51ProbeMask();
    const volatile unsigned char *p = liveRead(0, address, length);
    if (p)
        for (i = 0; i < length; ++i) out[i] = p[i];
    WkN51ProbeRestore(flags);
    return p != 0;
}

static void pageRun(const char *label, unsigned address, WKN_EXP_OBJECT *run)
{
    unsigned page = address >> PAGE_SHIFT, first = page, last = page;
    run->Length = 0;
    run->Start = 0;
    run->Code = 1;
    if (!page || !pagePresent(page)) {
        probeLog("run %s unavailable anchor=%x", label, address);
        return;
    }
    while (first > 1 && page - first < PAGE_LIMIT && pagePresent(first - 1)) --first;
    while (last < (UINT_MAX >> PAGE_SHIFT) && last - page < PAGE_LIMIT &&
        pagePresent(last + 1)) ++last;
    run->Start = first << PAGE_SHIFT;
    run->Length = (last - first + 1) << PAGE_SHIFT;
    probeLog("run %s start=%x end=%x", label, run->Start, (last << PAGE_SHIFT) | (PAGE_BYTES - 1));
}

static const unsigned char *snapshotRead(void *context, unsigned address, unsigned length)
{
    const SNAPSHOT *snapshot = context;
    unsigned offset = address - snapshot->Object.Start;
    if (address < snapshot->Object.Start || offset >= snapshot->Object.Length ||
        length > snapshot->Object.Length - offset) return 0;
    return snapshot->Bytes + offset;
}

static const char *statusName(WKN_EXP_STATUS status)
{
    static const char *const names[] = {
        "accepted", "no-exports", "bounds", "unreadable", "pushes",
        "pointer", "table", "ordinal", "duplicate", "capacity"
    };
    return names[status];
}

static void recordTable(const char *source, unsigned site, WKN_EXP_STATUS status,
    const WKN_EXP_CALL_REPORT *report, READING *reading)
{
    unsigned i;
    TABLE_HASH *table;
    if (!report->Ndis) return;
    reading->Seen = 1;
    if (status != WKN_EXP_OK) {
        reading->Incomplete = 1;
        return;
    }
    probeLog("%s ndis.sys site=%x count=%x highest=%x base=%x hash=%x", source, site,
        report->Table.Count, report->Table.HighestOrdinal, report->Table.LayerBase, report->Table.Hash);
    /* Two capped runs can overlap. Count the same scan call site once. */
    if (reading == &scanReading)
        for (i = 0; i < reading->Count; ++i)
            if (reading->Tables[i].Site == site) return;
    if (reading->Count == HIT_LIMIT) {
        reading->Incomplete = 1;
        return;
    }
    table = &reading->Tables[reading->Count++];
    table->Site = site;
    table->Hash = report->Table.Hash;
    table->Count = report->Table.Count;
}

static void scanRun(const char *label, SNAPSHOT *snapshot)
{
    WKN_EXP_CALL_REPORT report;
    WKN_EXP_STATUS status;
    unsigned offset, i, site, hits = 0;
    unsigned length = snapshot->Object.Length;
    if (!length) return;
    snapshot->Bytes = WkW120HeapAllocate(length, 1);
    if (!snapshot->Bytes) {
        scanReading.Incomplete = 1;
        probeLog("scan %s unavailable reason=allocation", label);
        return;
    }
    for (offset = 0; offset < length; offset += PAGE_BYTES) {
        if (!copyChecked(snapshot->Bytes + offset, snapshot->Object.Start + offset, PAGE_BYTES)) {
            scanReading.Incomplete = 1;
            probeLog("scan %s unavailable reason=page address=%x", label, snapshot->Object.Start + offset);
            goto release;
        }
    }
    for (offset = 0; offset <= length - sizeof(signature); ++offset) {
        for (i = 0; i < sizeof(signature) && snapshot->Bytes[offset + i] == signature[i]; ++i) {}
        if (i != sizeof(signature)) continue;
        if (++hits > HIT_LIMIT) continue;
        site = snapshot->Object.Start + offset;
        status = WkNdisInspectCall(&snapshot->Object, site, snapshotRead, snapshot,
            entries, sizeof(entries) / sizeof(entries[0]), &report);
        probeLog("scan %s hit=%x status=%s module=\"%s\" functions=%x names=%x base=%x",
            label, site, statusName(status), report.Module ? report.Module : "?",
            report.Args[WKN_EXP_FUNCTIONS], report.Args[WKN_EXP_NAMES], report.Args[WKN_EXP_BASE]);
        recordTable("scan", site, status, &report, &scanReading);
    }
    if (hits > HIT_LIMIT) scanReading.Incomplete = 1;
    probeLog("scan %s hits=%x logged=%x", label, hits, hits < HIT_LIMIT ? hits : (unsigned)HIT_LIMIT);
release:
    WkW120HeapFree(snapshot->Bytes, 0);
}

static void scanNdis(void)
{
    unsigned char ddb[DDB_BYTES];
    char name[9];
    unsigned address = WkN51ProbeGetDdb(0x28), next = address, control, i, j;
    SNAPSHOT ddbRun, controlRun;
    if (!copyChecked(ddb, address, sizeof(ddb))) {
        probeLog("Get_DDB id=00000028 ddb=%x unavailable", address);
        return;
    }
    control = dword(ddb + DDB_CONTROL);
    probeLog("Get_DDB id=00000028 ddb=%x order=%x next=%x control=%x services=%x",
        address, dword(ddb + DDB_ORDER), dword(ddb + DDB_NEXT), control, dword(ddb + DDB_SERVICES));
    for (i = 0; next && i < DDB_LIMIT; ++i) {
        if (i && !copyChecked(ddb, next, sizeof(ddb))) {
            probeLog("chain stopped ddb=%x reason=unreadable", next);
            break;
        }
        for (j = 0; j < 8; ++j) name[j] = (char)(ddb[DDB_NAME + j] ? ddb[DDB_NAME + j] : ' ');
        name[8] = 0;
        probeLog("chain id=%x name=\"%s\" ddb=%x order=%x control=%x",
            ddb[DDB_ID] | ((unsigned)ddb[DDB_ID + 1] << 8), name,
            next, dword(ddb + DDB_ORDER), dword(ddb + DDB_CONTROL));
        next = dword(ddb + DDB_NEXT);
    }
    if (next && i == DDB_LIMIT) probeLog("chain stopped ddb=%x reason=limit", next);
    pageRun("ddb", address, &ddbRun.Object);
    pageRun("control", control, &controlRun.Object);
    scanRun("ddb", &ddbRun);
    if (ddbRun.Object.Start != controlRun.Object.Start || ddbRun.Object.Length != controlRun.Object.Length)
        scanRun("control", &controlRun);
}

static void logHook(const HOOK_CALL *call)
{
    const unsigned *args = call->Report.Args;
    unsigned state = call->State, caller;
    WKN_EXP_STATUS status;
    const char *phase;

    /* VMM.H SYSSTATE_* thresholds delimit the three boot broadcasts. */
    if (state < 0x10000000u) phase = "Sys_Critical_Init";
    else if (state < 0x20000000u) phase = "Device_Init";
    else if (state < 0x40000000u) phase = "Init_Complete";
    else phase = "after-Init_Complete";
    if (!call->Readable) {
        hookReading.Incomplete = 1;
        probeLog("hook phase=%s state=%x frame=%x status=unreadable", phase, state, call->Frame);
        return;
    }
    caller = call->Caller;
    status = call->Status;
    probeLog("hook phase=%s state=%x caller=%x status=%s module=\"%s\" handle=%x functions=%x names=%x base=%x",
        phase, state, caller, statusName(status), call->Report.Module ? call->Report.Module : "?",
        args[WKN_EXP_HANDLE], args[WKN_EXP_FUNCTIONS], args[WKN_EXP_NAMES], args[WKN_EXP_BASE]);
    probeLog("hook caller=%x module-address=%x name-array=%x ordinal-array=%x address-array=%x list=%x",
        caller, args[WKN_EXP_MODULE], args[WKN_EXP_NAME_ARRAY], args[WKN_EXP_ORDINAL_ARRAY],
        args[WKN_EXP_ADDRESS_ARRAY], args[WKN_EXP_LIST]);
    recordTable("hook", caller, status, &call->Report, &hookReading);
}

static int hasName(const char *name, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        const char *a = nativeNames + nativeOffsets[i], *b = name;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) return 1;
    }
    return 0;
}

int WK_CDECL WkN51FullLookupHas(const char *name)
{
    return hasName(name, native.Count);
}

/* Append beyond the committed snapshot so failure can discard the new
 * names and ordinal range without touching an earlier successful table. */
static int stageTable(const HOOK_CALL *call)
{
    const WKN_EXP_RESULT *table = &call->Report.Table;
    unsigned i;

    /* An unreadable module name could belong to another NDIS table. */
    if (!call->Readable || !call->Report.Module) return 0;
    if (!call->Report.Ndis) return 1;
    if (call->Status != WKN_EXP_OK || pending.Tables == HIT_LIMIT ||
        table->Count > sizeof(nativeOffsets) / sizeof(nativeOffsets[0]) - pending.Count)
        return 0;
    for (i = 0; i < table->Count; ++i) {
        const char *name = entries[i].Name;
        if (hasName(name, pending.Count)) return 0;
        nativeOffsets[pending.Count] = (unsigned short)pending.Bytes;
        do {
            if (pending.Bytes == sizeof(nativeNames)) return 0;
            nativeNames[pending.Bytes++] = *name;
        } while (*name++);
        ++pending.Count;
    }
    if (table->LayerBase > pending.Base) pending.Base = table->LayerBase;
    ++pending.Tables;
    return 1;
}

unsigned WK_CDECL WkN51FullLookupBase(void)
{
    return applyReady ? native.Base : 0;
}

void WK_CDECL WkN51FullLookupReport(unsigned count)
{
    probeLog("full lookup system=%x selected=%x highest=%x", native.Count, count, native.Base - 1);
}

/* Read the arguments while the registration still owns its input buffers. */
void WK_CDECL WkN51ProbeObserve(unsigned frame)
{
    HOOK_CALL call;
    const unsigned char *stack;
    unsigned flags, i, args[WKN_EXP_ARGUMENTS];

    if (!observing) return;
    flags = WkN51ProbeMask();
    if (pendingFrame) {
        /* Nested calls share the capture buffers. Refuse the full lookup. */
        native.Incomplete = 1;
        WkN51ProbeRestore(flags);
        return;
    }
    call.State = WkN51ProbeInitState();
    call.Frame = frame;
    stack = liveRead(0, frame, 4 + sizeof(args));
    call.Readable = stack != 0;
    if (stack) {
        call.Caller = dword(stack);
        for (i = 0; i < WKN_EXP_ARGUMENTS; ++i) args[i] = dword(stack + 4 + 4 * i);
        call.Status = WkNdisInspectArgs(args, liveRead, 0, entries,
            sizeof(entries) / sizeof(entries[0]), &call.Report);
    }
    logHook(&call);
    if (captureApply && !native.Incomplete) {
        pendingFrame = frame;
        pending = native;
        pending.Incomplete = !stageTable(&call);
    }
    WkN51ProbeRestore(flags);
}

void WK_CDECL WkN51ProbeComplete(unsigned frame, long status)
{
    unsigned flags = WkN51ProbeMask();
    if (pendingFrame && pendingFrame == frame) {
        if (status == 0 && !native.Incomplete) native = pending;
        pendingFrame = 0;
    }
    WkN51ProbeRestore(flags);
}

static const char *hashAgreement(void)
{
    unsigned i, j;
    unsigned char matched[HIT_LIMIT];
    if (!scanReading.Count || !hookReading.Count || scanReading.Incomplete || hookReading.Incomplete)
        return "unavailable";
    if (scanReading.Count != hookReading.Count) return "disagree";
    for (j = 0; j < hookReading.Count; ++j) matched[j] = 0;
    for (i = 0; i < scanReading.Count; ++i) {
        for (j = 0; j < hookReading.Count; ++j)
            if (!matched[j] && scanReading.Tables[i].Count == hookReading.Tables[j].Count &&
                scanReading.Tables[i].Hash == hookReading.Tables[j].Hash) break;
        if (j == hookReading.Count) return "disagree";
        matched[j] = 1;
    }
    return "agree";
}

/* Windows 98 SE DDK VXDLDR.H: PE service ordinals and image errors. */
enum {
    LOAD_MODULE = 0x07, GET_PROC_ADDRESS = 0x0b,
    LOAD_MODULE_EX = 0x11, LOAD_MODULE_2 = 0x12,
    UNDEFINED_IMPORT = -9, UNDEFINED_DLL = -12,
    LOADER_NAME_BYTES = 260
};

static void loaderString(char *out, unsigned address, unsigned bytes)
{
    unsigned copied = 0, i, chunk;
    const unsigned char *p;

    if (bytes >= LOADER_NAME_BYTES) bytes = LOADER_NAME_BYTES - 1;
    while (copied < bytes) {
        chunk = PAGE_BYTES - (address & (PAGE_BYTES - 1));
        if (chunk > bytes - copied) chunk = bytes - copied;
        p = liveRead(0, address, chunk);
        if (!p) break;
        for (i = 0; i < chunk; ++i) {
            out[copied++] = (char)p[i];
            if (!p[i]) return;
        }
        if (chunk > UINT_MAX - address) break;
        address += chunk;
    }
    out[copied] = 0;
}

void WK_CDECL WkN51LoaderObserve(unsigned service, unsigned result, unsigned frame)
{
    const unsigned char *stack;
    const char *kind, *missing = 0;
    unsigned flags, nameAddress, sizeOffset = 0;
    char name[LOADER_NAME_BYTES];

    if (!loaderEnabled || (service == GET_PROC_ADDRESS && result)) return;
    flags = WkN51ProbeMask();
    stack = liveRead(0, frame, service == LOAD_MODULE_2 ? 36 : 12);
    nameAddress = stack ? dword(stack + 8) : 0;
    name[0] = 0;
    if (service != GET_PROC_ADDRESS || nameAddress > 0xffff)
        loaderString(name, nameAddress, sizeof(name));
    if (service == GET_PROC_ADDRESS) {
        probeLog("loader GetProcAddress status=%x handle=%x lookup=%x name=\"%s\"",
            result, stack ? dword(stack + 4) : 0, nameAddress, name[0] ? name : "?");
    } else {
        if (service == LOAD_MODULE) kind = "LoadModule";
        else if (service == LOAD_MODULE_EX) kind = "LoadModuleEx";
        else kind = "LoadModule2";
        if (result == (unsigned)UNDEFINED_IMPORT) {
            missing = "import";
            sizeOffset = 24;
        } else if (result == (unsigned)UNDEFINED_DLL) {
            missing = "dll";
            sizeOffset = 16;
        }
        probeLog("loader %s status=%x image=\"%s\"", kind, result, name[0] ? name : "?");
        if (stack && service == LOAD_MODULE_2 && sizeOffset) {
            loaderString(name, dword(stack + sizeOffset + 4), dword(stack + sizeOffset));
            if (name[0]) probeLog("loader %s missing-%s=\"%s\"", kind, missing, name);
        }
    }
    WkN51ProbeRestore(flags);
}

static void installLoaderTrace(void)
{
    loaderEnabled = 1;
    probeLog("loader LoadModule hook install=%s", WkN51HookLoadModule() ? "ok" : "failed");
    probeLog("loader LoadModuleEx hook install=%s", WkN51HookLoadModuleEx() ? "ok" : "failed");
    probeLog("loader LoadModule2 hook install=%s", WkN51HookLoadModule2() ? "ok" : "failed");
    probeLog("loader GetProcAddress hook install=%s", WkN51HookGetProc() ? "ok" : "failed");
}

/* CONFIGMG.H _CONFIGMG_Register_DevLoader(PVMMDDB, ULONG). */
void WK_CDECL WkN51ObserveDevLoader(unsigned frame)
{
    unsigned char stack[8], ddb[DDB_NAME + 8];
    char name[9];
    unsigned i, id;

    if (!loaderEnabled && !earlyEnabled) return;
    if (!copyChecked(stack, frame, sizeof(stack)) ||
        !copyChecked(ddb, dword(stack + 4), sizeof(ddb))) {
        if (loaderEnabled) probeLog("Register_DevLoader ddb=?");
        return;
    }
    id = ddb[DDB_ID] | ((unsigned)ddb[DDB_ID + 1] << 8);
    for (i = 0; i < 8; ++i) name[i] = (char)ddb[DDB_NAME + i];
    while (i && (name[i - 1] == ' ' || !name[i - 1])) --i;
    name[i] = 0;
    if (loaderEnabled) probeLog("Register_DevLoader ddb=%s", name);
    if (earlyEnabled && id == 0x28 && i == 4 &&
        name[0] == 'N' && name[1] == 'D' && name[2] == 'I' && name[3] == 'S')
        WkN51Publish(1);
}

static void installDevLoaderHook(void)
{
    if (!devLoaderHooked) {
        devLoaderHooked = WkN51HookDevLoader();
        probeLog("Register_DevLoader hook install=%s", devLoaderHooked ? "ok" : "failed");
    }
}

static int probeGate(unsigned message, int *trace, int *early, int *apply)
{
    static const char keyName[] = "System\\CurrentControlSet\\Services\\VxD\\WKN51";
    unsigned long key = 0, type = 0, size = 4;
    unsigned long traceType = 0, traceSize = 4;
    unsigned long earlyType = 0, earlySize = 4;
    unsigned value = 0, traceValue = 0, earlyValue = 0;
    long earlyStatus;
    long openStatus, queryStatus, closeStatus, traceStatus;
    char query[9] = "skip", close[9] = "skip", data[9] = "none";
    int gate = 0;

    *trace = *apply = 0;
    *early = !message;
    openStatus = WkW120RegOpenKey(0x80000002UL, keyName, &key);
    if (openStatus == 0 && key) {
        queryStatus = WkW120RegQueryValueEx(key, "FullLookupProbe", 0, &type, &value, &size);
        traceStatus = WkW120RegQueryValueEx(key, "LoaderTrace", 0,
            &traceType, &traceValue, &traceSize);
        if (!message) {
            earlyStatus = WkW120RegQueryValueEx(key, "EarlyPublish", 0,
                &earlyType, &earlyValue, &earlySize);
            *early = !(earlyStatus == 0 && earlyType == 4 && earlySize == 4 && earlyValue == 0);
        }
        if (queryStatus == 0) {
            if (type == 4 && size == 4) hexDword(data, value);
            gate = type == 4 && size == 4 && value == 1;
        }
        if (gate) {
            unsigned long applyType = 0, applySize = 4;
            unsigned applyValue = 0;
            *apply = WkW120RegQueryValueEx(key, "FullLookupApply", 0, &applyType,
                &applyValue, &applySize) == 0 &&
                applyType == 4 && applySize == 4 && applyValue == 1;
        }
        closeStatus = WkW120RegCloseKey(key);
        *trace = traceStatus == 0 && closeStatus == 0 &&
            traceType == 4 && traceSize == 4 && traceValue == 1;
        hexDword(query, (unsigned)queryStatus);
        hexDword(close, (unsigned)closeStatus);
        if (!(queryStatus == 0 && closeStatus == 0)) gate = *apply = 0;
    }
    probeLog("gate msg=%s read=%x/%s/%s value=%s", message ? "1" : "0",
        (unsigned)openStatus, query, close, data);
    return gate;
}

void WK_CDECL WkN51ProbeTrace(unsigned message, unsigned *count)
{
    if (*count >= 64) return;
    ++*count;
    probeLog("control msg=%x", message);
}

void WK_CDECL WkN51ProbeControl(unsigned message)
{
    int removed, trace, early, apply;

    WkN51RegistrationControl(message);
    if (message == 0) {              /* Sys_Critical_Init */
        enabled = probeGate(message, &trace, &early, &captureApply);
        applyReady = 0;
        native.Count = native.Bytes = native.Base = native.Tables = pendingFrame = 0;
        native.Incomplete = 0;

#ifdef WK_N51_VXD_TEST
        /* The harness simulates multiple boots in one process. */
        loaderEnabled = devLoaderHooked = 0;
#endif
        /* Applying the captured native table needs the Device_Init reading. */
        earlyEnabled = early && !captureApply;
        if (trace) installLoaderTrace();
        if (trace || earlyEnabled) installDevLoaderHook();
        scanReading.Seen = scanReading.Count = scanReading.Incomplete = 0;
        hookReading.Seen = hookReading.Count = hookReading.Incomplete = 0;
        if (enabled) {
            observing = WkN51ProbeHook();
            probeLog("hook install=%s", observing ? "ok" : "failed");
        }
    } else if (message == 1) {       /* Device_Init */
        earlyEnabled = 0;
        enabled = probeGate(message, &trace, &early, &apply);
        if (trace && !loaderEnabled) installLoaderTrace();
        if (devLoaderHooked && !loaderEnabled) {
            removed = WkN51UnhookDevLoader();
            if (removed) devLoaderHooked = 0;
            probeLog("Register_DevLoader hook remove=%s", removed ? "ok" : "pass-through");
        }
        if (observing) {
            observing = 0;
            removed = WkN51ProbeUnhook();
            if (enabled) probeLog("hook remove=%s", removed ? "ok" : "pass-through");
        }
        if (enabled) scanNdis();
        applyReady = apply && captureApply && !native.Incomplete && !pendingFrame && native.Base;
        if (apply && !applyReady) probeLog("full lookup was not available");
    } else if (enabled && message == 2) { /* Init_Complete */
        probeLog("hook saw ndis.sys: %s", hookReading.Seen ? "yes" : "no");
        probeLog("summary scan=%s hook=%s hashes=%s", scanReading.Seen ? "yes" : "no",
            hookReading.Seen ? "yes" : "no", hashAgreement());
    }
}
