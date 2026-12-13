/* Host test of WKNDIS3.SYS's registration (src/ndis/wkn3mini.c, design
 * record 0030, section 3.7): the translator's DriverEntry built for the
 * build host over fakes of the system's NDIS names, recording the
 * characteristics it hands NdisMRegisterMiniport.
 *
 * The miniport registers no interrupt (NdisMRegisterInterrupt is never
 * called), so the system's NDIS has no interrupt object for it, and NT 4.0's
 * NDIS.SYS calls KeSynchronizeExecution on that object around a reset or a
 * halt for every non-NULL DisableInterruptHandler and EnableInterruptHandler.
 * A miniport with no interrupt must therefore leave those two NULL, and the
 * ISR and HandleInterrupt handlers with them. The test fails on a non-NULL
 * interrupt handler while no interrupt has been registered.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkntrnt.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static WKT_MINIPORT_CHARS chars;
static unsigned charsLength;
static int interruptsRegistered;         /* NdisMRegisterInterrupt: the translator has no call of it */
static int wrappersTerminated;
static WKT_HANDLE nativeHandle, adapterContext;
static WKN_MINIPORT_TIMER *drainTimer, *discoveryTimer;
static unsigned queriesCompleted, setsCompleted, timerSets;
static unsigned discoverySets, discoveryExpires, drainCancels, discoveryCancels;
static int pendingOid;
static int forwardedSet;
static unsigned long forwardStatus;

/* The NDIS names wkn3mini.c imports. */
void WKT_API NdisInitializeWrapper(WKT_HANDLE *w, WKN_PTR a, WKN_PTR b, WKN_PTR c) { (void)a; (void)b; (void)c; *w = &chars; }
void WKT_API NdisTerminateWrapper(WKT_HANDLE w, WKN_PTR s) { (void)w; (void)s; ++wrappersTerminated; }
WKT_STATUS WKT_API NdisMRegisterMiniport(WKT_HANDLE w, WKT_MINIPORT_CHARS *c, unsigned length)
{ (void)w; chars = *c; charsLength = length; return WKN_SUCCESS; }
WKN_U32 WKT_API NdisMRegisterInterrupt(void) { ++interruptsRegistered; return 0; }
void WKT_API NdisAllocateSpinLock(WKN_SPIN_LOCK *l) { (void)l; }
void WKT_API NdisFreeSpinLock(WKN_SPIN_LOCK *l) { (void)l; }
void WKT_API NdisMSetAttributes(WKT_HANDLE h, WKT_HANDLE c, WKN_U8 b, int t)
{ CHECK(h == nativeHandle); (void)b; (void)t; adapterContext = c; }
void WKT_API NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, WKT_HANDLE h, WKN_PTR f, WKN_PTR c)
{
    CHECK(h == nativeHandle && c == adapterContext && f);
    CHECK(t && t != drainTimer && !discoveryTimer);
    if (!t || t == drainTimer || discoveryTimer) return;
    if (!drainTimer) drainTimer = t;
    else discoveryTimer = t;
    t->MiniportTimerFunction = f;
    t->MiniportTimerContext = c;
}

void WKT_API NdisMCancelTimer(WKN_MINIPORT_TIMER *t, WKN_U8 *c)
{
    CHECK(t == drainTimer || t == discoveryTimer);
    if (t == drainTimer) ++drainCancels;
    if (t == discoveryTimer) ++discoveryCancels;
    *c = 0;
}

void WKT_API NdisSetTimer(WKN_NDIS_TIMER *t, unsigned ms)
{
    if (t == (WKN_NDIS_TIMER *)drainTimer) {
        CHECK(!ms);
        ++timerSets;
    } else {
        CHECK(t == (WKN_NDIS_TIMER *)discoveryTimer && ms == WKT_OID_DISCOVERY_MS);
        ++discoverySets;
    }
}

static void fireTimer(WKN_MINIPORT_TIMER *timer)
{
    void (WKT_API *routine)(PVOID, PVOID, PVOID, PVOID) = timer->MiniportTimerFunction;
    routine(NULL, timer->MiniportTimerContext, NULL, NULL);
}
void WKT_API NdisMIndicateStatus(WKT_HANDLE h, WKT_STATUS s, WKN_PTR b, unsigned n) { (void)h; (void)s; (void)b; (void)n; }
void WKT_API NdisMIndicateStatusComplete(WKT_HANDLE h) { (void)h; }
void WKT_API NdisMSendResourcesAvailable(WKT_HANDLE h) { (void)h; }
void WKT_API NdisMQueryInformationComplete(WKT_HANDLE h, WKT_STATUS s)
{ CHECK(h == nativeHandle && s == forwardStatus); ++queriesCompleted; }
void WKT_API NdisMSetInformationComplete(WKT_HANDLE h, WKT_STATUS s)
{ CHECK(h == nativeHandle && s == forwardStatus); ++setsCompleted; }
void WKT_API NdisMResetComplete(WKT_HANDLE h, WKT_STATUS s, WKN_U8 a) { (void)h; (void)s; (void)a; }
void WKT_API EthFilterDprIndicateReceive(WKN_PTR f, WKT_HANDLE r, char *a, WKN_PTR h, unsigned hs, WKN_PTR l, unsigned ls, unsigned ps)
{ (void)f; (void)r; (void)a; (void)h; (void)hs; (void)l; (void)ls; (void)ps; }
void WKT_API EthFilterDprIndicateReceiveComplete(WKN_PTR f) { (void)f; }
void __cdecl NdisWriteErrorLogEntry(WKT_HANDLE h, WKN_U32 code, WKN_U32 count, ...) { (void)h; (void)code; (void)count; }

/* The shared part and the NT helpers. The core state machine has its own fixture. */
void WkTrInit(WKT *t, const WKT_SYS *s, int id, unsigned major, unsigned minor) { t->Sys = s; (void)id; (void)major; (void)minor; }
WKT_STATUS WkTrStart(WKT *t, int hasNumber, unsigned number, unsigned wait) { (void)t; (void)hasNumber; (void)number; (void)wait; return 0; }
void WkTrOpen(WKT *t)
{
    CHECK(t->Oids && t->Oids->DiscoveryTimer);
    if (t->Oids && t->Oids->DiscoveryTimer) t->Oids->DiscoveryTimer(t->Sys->Context);
}
void WkTrStop(WKT *t) { (void)t; }
void WkTrOidDiscoveryTimeout(WKT *t)
{
    CHECK(t->Sys->Context == adapterContext);
    ++discoveryExpires;
}
void WkTrDrain(WKT *t)
{
    if (pendingOid) {
        pendingOid = 0;
        t->Oids->Complete(t->Sys->Context, forwardedSet, forwardStatus);
    }
}
WKT_STATUS WkTrQuery(WKT *t, WKN_U32 oid, void *b, WKN_U32 n, WKN_U32 *w, WKN_U32 *needed)
{ (void)t; (void)b; (void)n; (void)w; (void)needed; return oid ? WKN_NOT_SUPPORTED : WKN_SUCCESS; }
WKT_STATUS WkTrSet(WKT *t, WKN_U32 oid, const void *b, WKN_U32 n, WKN_U32 *r, WKN_U32 *needed)
{ (void)t; (void)b; (void)n; (void)r; (void)needed; return oid ? WKN_NOT_SUPPORTED : WKN_SUCCESS; }
WKT_STATUS WkTrForwardOid(WKT *t, int set, WKN_U32 oid, void *b, WKN_U32 n, WKN_U32 *w, WKN_U32 *needed)
{
    CHECK(t->Oids && oid == 1 && b && n == 4 && w && needed);
    if (pendingOid) return WKN_RESOURCES;
    pendingOid = 1;
    forwardedSet = set;
    t->Sys->Kick(t->Sys->Context);
    return WKN_PENDING;
}
WKT_STATUS WkTrReset(WKT *t) { (void)t; return 0; }
void WktNtSettings(WKT_HANDLE c, int askVersion, WKT_SETTINGS *s) { (void)c; (void)askVersion; memset(s, 0, sizeof(*s)); }
PVOID WktNtAllocate(ULONG n) { return calloc(1, n); }
void WktNtFree(PVOID p, ULONG n) { free(p); (void)n; }
WKT_STATUS WktNtSendPacket(WKT_NT *n, WKN_PACKET *p, void *binding) { (void)n; (void)p; (void)binding; return 0; }
WKT_STATUS WktNtTransfer(WKT_NT *n, WKN_PACKET *p, unsigned o, unsigned b, unsigned *t)
{ (void)n; (void)p; (void)o; (void)b; (void)t; return 0; }
void WktNtLock(void *c) { (void)c; }
void WktNtUnlock(void *c) { (void)c; }
const WKN_HOST_INTERFACE *WktNtFindHost(void *c) { (void)c; return NULL; }
void WktNtReleaseHost(void *c) { (void)c; }
void WktNtSleep(void *c, unsigned ms) { (void)c; (void)ms; }

ULONG DbgPrint(const char *format, ...) { (void)format; return 0; }

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

int main(void)
{
    WKT_STATUS (WKT_API *initialize)(WKT_STATUS *, unsigned *, int *, unsigned, WKT_HANDLE, WKT_HANDLE);
    WKT_STATUS (WKT_API *query)(PVOID, WKN_U32, PVOID, WKN_U32, WKN_U32 *, WKN_U32 *);
    WKT_STATUS (WKT_API *set)(PVOID, WKN_U32, PVOID, WKN_U32, WKN_U32 *, WKN_U32 *);
    WKT_STATUS error;
    WKN_U32 done, needed;
    unsigned selected;
    int ethernet = 0;
    char buffer[4];
    CHECK(DriverEntry(NULL, NULL) == 0);
    CHECK(charsLength == sizeof(WKT_MINIPORT_CHARS));
    CHECK(chars.MajorNdisVersion == 3 && chars.MinorNdisVersion == 0);
    CHECK(chars.HaltHandler && chars.InitializeHandler && chars.QueryInformationHandler && chars.ResetHandler &&
          chars.SendHandler && chars.SetInformationHandler && chars.TransferDataHandler && chars.CheckForHangHandler);
    /* No interrupt registered: no handler of one may be given to the system's NDIS. */
    if (interruptsRegistered == 0) {
        CHECK(chars.DisableInterruptHandler == NULL);
        CHECK(chars.EnableInterruptHandler == NULL);
        CHECK(chars.HandleInterruptHandler == NULL);
        CHECK(chars.ISRHandler == NULL);
    }
    CHECK(wrappersTerminated == 0);
    initialize = chars.InitializeHandler;
    query = chars.QueryInformationHandler;
    set = chars.SetInformationHandler;
    nativeHandle = &ethernet;
    CHECK(initialize(&error, &selected, &ethernet, 1, nativeHandle, NULL) == WKN_SUCCESS);
    CHECK(adapterContext && drainTimer && discoveryTimer && !error && !selected);
    CHECK(discoverySets == 1 && !timerSets && !discoveryExpires);
    if (discoveryTimer) fireTimer(discoveryTimer);
    CHECK(discoveryExpires == 1 && !queriesCompleted && !setsCompleted);
    CHECK(query(adapterContext, 0, buffer, 4, &done, &needed) == WKN_SUCCESS);
    CHECK(query(adapterContext, 1, buffer, 4, &done, &needed) == WKN_PENDING);
    CHECK(!queriesCompleted && !setsCompleted && timerSets == 1);
    forwardStatus = WKT_INVALID_LENGTH;
    fireTimer(drainTimer);
    CHECK(queriesCompleted == 1 && !setsCompleted);
    CHECK(set(adapterContext, 1, buffer, 4, &done, &needed) == WKN_PENDING);
    CHECK(timerSets == 2);
    forwardStatus = WKN_SUCCESS;
    fireTimer(drainTimer);
    fireTimer(drainTimer);
    CHECK(queriesCompleted == 1 && setsCompleted == 1);
    CHECK(drainCancels == 0 && discoveryCancels == 0);
    ((void (WKT_API *)(PVOID))chars.HaltHandler)(adapterContext);
    CHECK(drainCancels == 1 && discoveryCancels == 1);
    free(adapterContext);
    printf("wkn3mini_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
