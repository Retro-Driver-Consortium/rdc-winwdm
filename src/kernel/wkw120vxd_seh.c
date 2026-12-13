/* NTKERN's control and CONFIGMG entries on 98 FE and 98 SE (design record
 * 0039, section 3.6; docs/testing/wdm-98-boot-exceptions.md, sections 2 to
 * 4.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "wkcc.h"
#include <stddef.h>

/* CONFIGMG.H: CMCONFIGHANDLER and CMENUMHANDLER have the same x86 ABI. */
typedef unsigned (WK_CDECL *WK_CM_HANDLER)(unsigned, unsigned, unsigned,
                                          unsigned, unsigned);
typedef void (WK_CDECL *WK_CONTROL)(void);
typedef struct WK_SEH_SCOPE {
    struct WK_SEH_SCOPE *Next;
    unsigned Thread;
} WK_SEH_SCOPE;

#ifdef _MSC_VER
WK_STATIC_ASSERT(sizeof(WK_SEH_SCOPE) == 8); /* wkw120vxd.asm's stack scope */
#endif

/* One resident thunk per slot in wkw120vxd.asm. */
#define WK_SEH_SLOTS 8
extern WK_CM_HANDLER const WkW120SehThunks[WK_SEH_SLOTS];
WK_CM_HANDLER WkW120SehTargets[WK_SEH_SLOTS] = { 0 };
WK_CONTROL WkW120SehOriginal = 0;
WK_CONTROL volatile *WK_CDECL WkW120SehControlSlot(void);
void WK_CDECL WkW120SehControl(void);
unsigned WK_CDECL WkW120SehThread(void);
unsigned WK_CDECL WkW120SehMask(void);
void WK_CDECL WkW120SehRestore(unsigned flags);
int WK_CDECL WkW120SehHookDriver(void);
int WK_CDECL WkW120SehHookEnumerator(void);
void WK_CDECL WkW120Debug(const char *text);

static WK_SEH_SCOPE *wkSehActive;
static int wkSehInstallAttempted, wkSehMismatchReported, wkSehFullReported;

/* Windows 2000 DDK ntddk.h, x86 CONTEXT through SegCs and EFlags;
 * only that prefix is needed. The 98 SE and Me VMM supply 10017h on
 * fault dispatch (CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS), and 10007h
 * on a software raise. See docs/testing/wdm-98-boot-exceptions.md,
 * section 3. */
typedef struct WK_SEH_CONTEXT {
    unsigned ContextFlags;
    unsigned BeforeSegCs[46];
    unsigned SegCs;
    unsigned EFlags;
} WK_SEH_CONTEXT;
WK_STATIC_ASSERT(offsetof(WK_SEH_CONTEXT, SegCs) == 0xbc);
WK_STATIC_ASSERT(offsetof(WK_SEH_CONTEXT, EFlags) == 0xc0);

#define WK_SEH_FAULT_CONTEXT 0x10017U
#define WK_SEH_IF 0x200U
#define WK_SEH_VM 0x20000U
#define WK_SEH_UNWIND 0x66U /* Unwinding, exit, target and collided unwind. */

typedef int (WK_CDECL *WK_SEH_HANDLER)(void *, void *, const WK_SEH_CONTEXT *, void *);
void *WK_CDECL WkW120SehNativeHandler(void);
unsigned WK_CDECL WkW120SehEnable(void);
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list);

static WK_SEH_HANDLER wkSehNative;
static int wkSehHandlerAttempted;

static int WK_CDECL wkSehHandler(void *record, void *frame,
                                 const WK_SEH_CONTEXT *context, void *dispatcher)
{
    unsigned entryFlags = WK_SEH_IF;
    int disposition;

    /* docs/testing/wdm-98-boot-exceptions.md, sections 3 and 4.1: wait
     * until a WDM frame is dispatched,
     * after the VMM's early fault handling (including its page-fault path).
     * Hook_VMM_Fault has no documented contract here for enabling IF.
     * NTKERN jumps directly to a selected __except block, so enable IF
     * before the native filter runs. If the handler returns, the VMM
     * resumes dispatch with its entry IF and owns the eventual IRETD. */
    if (context && context->ContextFlags == WK_SEH_FAULT_CONTEXT &&
        !(context->SegCs & 3U) && (context->EFlags & (WK_SEH_IF | WK_SEH_VM)) == WK_SEH_IF &&
        !(((const unsigned *)record)[1] & WK_SEH_UNWIND))
        entryFlags = WkW120SehEnable();
    disposition = wkSehNative(record, frame, context, dispatcher);
    if (!(entryFlags & WK_SEH_IF)) WkW120SehMask();
    return disposition;
}

void WK_CDECL WkW120SehInstallHandler(void)
{
    static unsigned long table;
    static const char *names[] = { "_except_handler3" };
    static unsigned short ordinals[] = { 0 };
    static void *addresses[] = { (void *)wkSehHandler };

    if (wkSehHandlerAttempted) return;
    wkSehHandlerAttempted = 1;

    /* Record 0039, section 2: the PE loader binds the last table's name.
     * Resolve the original before publication so the wrapper cannot bind
     * to itself. Use a high base to leave native ordinal imports alone. */
    wkSehNative = (WK_SEH_HANDLER)WkW120SehNativeHandler();
    if (!wkSehNative || WkW120PeldrAddExportTable(&table, "ntoskrnl.exe", 1, 1,
                                                0x1000, names, ordinals, addresses, 0))
        WkW120Debug("WKW120: native exception handler wrapper unavailable\r\n");
}

void WK_CDECL WkW120SehInstall(void)
{
    WK_CONTROL volatile *slot;
    WK_CONTROL original;
    unsigned flags;
    int driverHook, enumHook;

    if (wkSehInstallAttempted) return;
    wkSehInstallAttempted = 1;
    slot = WkW120SehControlSlot();
    if (!slot || !(original = *slot)) {
        WkW120Debug("WKW120: NTKERN control procedure unavailable\r\n");
        return;
    }

    /* Publish the previous entry before making the wrapper reachable.
     * Mask interrupts for the recheck and write on the single VMM CPU. */
    flags = WkW120SehMask();
    if (*slot != original) {
        WkW120SehRestore(flags);
        WkW120Debug("WKW120: NTKERN control procedure changed\r\n");
        return;
    }
    WkW120SehOriginal = original;
    *slot = WkW120SehControl;
    WkW120SehRestore(flags);

    WkW120Debug("WKW120: NTKERN control wrapper installed\r\n");
    driverHook = WkW120SehHookDriver();
    enumHook = WkW120SehHookEnumerator();
    if (!driverHook || !enumHook)
        WkW120Debug("WKW120: NTKERN CONFIGMG service hook unavailable\r\n");
}

static void wkSehHex(char *out, unsigned selector)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned i;
    for (i = 0; i < 4; ++i)
        out[i] = hex[(selector >> (12 - 4*i)) & 15];
}

void WK_CDECL WkW120SehEnter(WK_SEH_SCOPE *scope, unsigned oldFs, unsigned newFs)
{
    unsigned flags;
    int report;

    scope->Thread = WkW120SehThread();
    flags = WkW120SehMask();
    scope->Next = wkSehActive;
    wkSehActive = scope;
    report = oldFs != newFs && !wkSehMismatchReported;
    if (report) wkSehMismatchReported = 1;
    WkW120SehRestore(flags);

    if (report) {
        char line[sizeof("WKW120: NTKERN entered with FS 0000h; thread selector 0000h loaded\r\n")];
        const char *text = "WKW120: NTKERN entered with FS 0000h; thread selector 0000h loaded\r\n";
        unsigned i;
        for (i = 0; i < sizeof(line); ++i) line[i] = text[i];
        wkSehHex(line + sizeof("WKW120: NTKERN entered with FS ") - 1, oldFs);
        wkSehHex(line + sizeof("WKW120: NTKERN entered with FS 0000h; thread selector ") - 1, newFs);
        WkW120Debug(line);
    }
}

void WK_CDECL WkW120SehLeave(WK_SEH_SCOPE *scope)
{
    unsigned flags = WkW120SehMask();
    WK_SEH_SCOPE **link = &wkSehActive;

    /* A suspended wrapper on another thread can outlive this return. */
    while (*link != scope) link = &(*link)->Next;
    *link = scope->Next;
    WkW120SehRestore(flags);
}

WK_CM_HANDLER WK_CDECL WkW120SehSelect(WK_CM_HANDLER handler)
{
    WK_SEH_SCOPE *scope;
    unsigned i, thread, flags;
    int report;

    if (!handler) return handler;
    thread = WkW120SehThread();
    flags = WkW120SehMask();
    for (i = 0; i < WK_SEH_SLOTS && WkW120SehTargets[i]; ++i) {
        if (WkW120SehTargets[i] == handler || WkW120SehThunks[i] == handler) {
            WkW120SehRestore(flags);
            return WkW120SehThunks[i];
        }
    }

    /* A new address belongs to NTKERN when this thread is inside one of
     * its wrapped entries. A previously seen address keeps its thunk. */
    for (scope = wkSehActive; scope && scope->Thread != thread; scope = scope->Next) {}
    report = 0;
    if (scope) {
        if (i < WK_SEH_SLOTS) {
            WkW120SehTargets[i] = handler;
            handler = WkW120SehThunks[i];
        } else if (!wkSehFullReported) {
            wkSehFullReported = 1;
            report = 1;
        }
    }
    WkW120SehRestore(flags);
    if (report) WkW120Debug("WKW120: NTKERN CONFIGMG callback table full\r\n");
    return handler;
}
