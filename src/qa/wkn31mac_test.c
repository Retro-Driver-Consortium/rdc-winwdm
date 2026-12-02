/* Host test of the NT 3.1 MAC and its NT helpers: lock ownership and
 * saved IRQL through filter callbacks, failed opens, requests and gathers.
 * No NDIS spin lock fake is supplied: a dependency fails the link.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WKT_NT31
#include "wkntrnt.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { printf("FAIL %d %s\n", __LINE__, #c); ++failures; } } while (0)
static KIRQL irql;
static int held, allocations, failOpen, completed;
static WKT_STATUS deleteStatus;

NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access, PFILE_OBJECT *file, PDEVICE_OBJECT *device);
#include "../ndis/wkntrnt.c"
#include "../ndis/wkn31mac.c"

VOID KeInitializeSpinLock(PKSPIN_LOCK l) { *l = 0; }
VOID KeAcquireSpinLock(PKSPIN_LOCK l, PKIRQL old)
{
    CHECK(!*l);
    CHECK(irql <= DISPATCH_LEVEL);
    *old = irql;
    irql = DISPATCH_LEVEL;
    *l = 1;
    ++held;
}
VOID KeReleaseSpinLock(PKSPIN_LOCK l, KIRQL old)
{
    CHECK(*l == 1 && irql == DISPATCH_LEVEL);
    *l = 0;
    --held;
    irql = old;
}
BOOLEAN KeCancelTimer(PKTIMER t) { (void)t; return TRUE; }
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE m, BOOLEAN a, PLARGE_INTEGER i)
{ (void)m; (void)a; (void)i; CHECK(irql == 0); return 0; }
ULONG DbgPrint(const char *f, ...) { (void)f; return 0; }
NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING n, ACCESS_MASK a, PFILE_OBJECT *f, PDEVICE_OBJECT *d)
{ (void)n; (void)a; (void)f; (void)d; return STATUS_UNSUCCESSFUL; }
VOID ObDereferenceObject(PVOID p) { (void)p; }

WKN_U32 WKT_API NdisAllocateMemory(WKN_PTR *p, unsigned n, unsigned f, WKN_U32 lo, long hi)
{ (void)f; (void)lo; (void)hi; *p = calloc(1, n); if (*p) ++allocations; return *p ? WKN_SUCCESS : WKN_RESOURCES; }
void WKT_API NdisFreeMemory(WKN_PTR p, unsigned n, unsigned f) { (void)n; (void)f; free(p); --allocations; }
void WKT_API NdisOpenConfiguration(WKT_STATUS *s, WKT_HANDLE *h, WKT_HANDLE c) { (void)h; (void)c; *s = WKN_FAILURE; }
void WKT_API NdisCloseConfiguration(WKT_HANDLE h) { (void)h; }
void WKT_API NdisReadConfiguration(WKT_STATUS *s, WKT_CONFIG_PARAMETER **p, WKT_HANDLE h, WKN_USTRING *k, int t)
{ (void)p; (void)h; (void)k; (void)t; *s = WKN_FAILURE; }
typedef struct BUFFER { struct BUFFER *Next; UCHAR Data; } BUFFER;
void WKT_API NdisQueryBuffer(WKT_BUFFER b, WKN_PTR *p, unsigned *n) { *p = &((BUFFER *)b)->Data; *n = 1; }
void WKT_API NdisSetTimer(WKN_NDIS_TIMER *t, unsigned ms) { (void)t; (void)ms; }
void WKT_API NdisInitializeTimer(WKN_NDIS_TIMER *t, WKN_PTR f, WKN_PTR c) { (void)t; (void)f; (void)c; }
void WKT_API NdisInitializeWrapper(WKT_HANDLE *w, WKN_PTR a, WKN_PTR b, WKN_PTR c) { (void)w; (void)a; (void)b; (void)c; }
void WKT_API NdisTerminateWrapper(WKT_HANDLE w, WKN_PTR s) { (void)w; (void)s; }
void WKT_API NdisRegisterMac(WKT_STATUS *s, WKT_HANDLE *m, WKT_HANDLE w, WKT_HANDLE c, WKT_MAC_CHARS *ch, unsigned n)
{ (void)m; (void)w; (void)c; (void)ch; (void)n; *s = WKN_FAILURE; }
WKT_STATUS WKT_API NdisRegisterAdapter(WKT_HANDLE *h, WKT_HANDLE m, WKT_HANDLE c, WKT_HANDLE f, WKN_USTRING *n, WKN_PTR i)
{ (void)h; (void)m; (void)c; (void)f; (void)n; (void)i; return WKN_SUCCESS; }
WKT_STATUS WKT_API NdisDeregisterAdapter(WKT_HANDLE h) { (void)h; return WKN_SUCCESS; }
void WKT_API NdisCompleteCloseAdapter(WKT_HANDLE c, WKT_STATUS s)
{
    ADAPTER *a = c;
    CHECK(!a->FilterLock.SpinLock && irql == DISPATCH_LEVEL);
    CHECK(s == WKN_SUCCESS);
    /* A protocol may re-enter while closeAction has dropped the lock. */
    WktNtAcquireLock(&a->FilterLock);
    WktNtReleaseLock(&a->FilterLock);
    ++completed;
}
WKN_U8 WKT_API EthCreateFilter(unsigned n, WKT_ADDRESS_CHANGE a, WKT_FILTER_CHANGE f, WKT_DEFERRED_CLOSE c,
    WKN_U8 *addr, WKN_SPIN_LOCK *l, WKN_PTR *out)
{ (void)n; (void)a; (void)f; (void)c; (void)addr; (void)l; (void)out; return 1; }
void WKT_API EthDeleteFilter(WKN_PTR f) { (void)f; }
WKN_U8 WKT_API EthNoteFilterOpenAdapter(WKN_PTR f, WKT_HANDLE o, WKT_HANDLE c, WKT_HANDLE *h)
{ (void)f; (void)c; CHECK(held == 1 && irql == DISPATCH_LEVEL); *h = o; return !failOpen; }
WKT_STATUS WKT_API EthDeleteFilterOpenAdapter(WKN_PTR f, WKT_HANDLE h, WKT_REQUEST *r)
{ (void)f; (void)h; (void)r; CHECK(held == 1 && irql == DISPATCH_LEVEL); return deleteStatus; }
WKT_STATUS WKT_API EthFilterAdjust(WKN_PTR f, WKT_HANDLE h, WKT_REQUEST *r, unsigned v, WKN_U8 s)
{ (void)f; (void)h; (void)r; (void)v; (void)s; CHECK(held == 1 && irql == DISPATCH_LEVEL); return deleteStatus; }
WKT_STATUS WKT_API EthChangeFilterAddresses(WKN_PTR f, WKT_HANDLE h, WKT_REQUEST *r, unsigned n, char (*a)[6], WKN_U8 s)
{ (void)f; (void)h; (void)r; (void)n; (void)a; (void)s; CHECK(held == 1 && irql == DISPATCH_LEVEL); return deleteStatus; }
void WKT_API EthFilterIndicateReceive(WKN_PTR f, WKT_HANDLE r, char *a, WKN_PTR h, unsigned hs, WKN_PTR l, unsigned ls, unsigned ps)
{ (void)f; (void)r; (void)a; (void)h; (void)hs; (void)l; (void)ls; (void)ps; }
void WKT_API EthFilterIndicateReceiveComplete(WKN_PTR f) { (void)f; }

void WkTrInit(WKT *t, const WKT_SYS *s, int id, unsigned ma, unsigned mi) { (void)t; (void)s; (void)id; (void)ma; (void)mi; }
WKT_STATUS WkTrStart(WKT *t, int h, unsigned n, unsigned w) { (void)t; (void)h; (void)n; (void)w; return WKN_FAILURE; }
void WkTrOpen(WKT *t) { (void)t; }
void WkTrStop(WKT *t) { (void)t; }
void WkTrDrain(WKT *t) { (void)t; }
WKT_STATUS WkTrQuery(WKT *t, WKN_U32 o, void *b, WKN_U32 n, WKN_U32 *w, WKN_U32 *need)
{ (void)t; (void)o; (void)b; (void)n; (void)w; (void)need; return 0; }
WKT_STATUS WkTrSet(WKT *t, WKN_U32 o, const void *b, WKN_U32 n, WKN_U32 *r, WKN_U32 *need)
{ (void)t; (void)o; (void)b; (void)n; (void)r; (void)need; return 0; }
WKT_STATUS WkTrReset(WKT *t) { (void)t; return 0; }
static void *cancelledBinding, *sentBinding;
static unsigned cancels;
void WkTrCancelBinding(WKT *t, void *binding)
{
    WKT_NT *a = (WKT_NT *)t;
    CHECK(a->Lock.SpinLock == 0 && held == 1 && irql == DISPATCH_LEVEL);
    cancelledBinding = binding;
    ++cancels;
}
WKT_STATUS WkTrSend(WKT *t, const WKN_PIECE *p, unsigned n, void *binding)
{
    WKT_NT *a = (WKT_NT *)t;
    int levels = binding ? 2 : 1;
    sentBinding = binding;
    CHECK(a->GatherLock.SpinLock && held == levels && irql == DISPATCH_LEVEL);
    CHECK(n == 1 && p->Length == WKT_PIECES + 1);
    WktNtLock(a);
    CHECK(held == levels + 1);
    WktNtUnlock(a);
    CHECK(irql == DISPATCH_LEVEL);
    return deleteStatus;
}
unsigned WkTrTransfer(WKT *t, unsigned o, unsigned char *b, unsigned n) { (void)t; (void)o; (void)b; return n; }
const unsigned char *WkImageBase(const unsigned char *p) { (void)p; return NULL; }
unsigned long WkImageSize(const unsigned char *p) { (void)p; return 0; }
int WkImageRelocate(unsigned char *p, unsigned long n, unsigned long d) { (void)p; (void)n; (void)d; return 0; }

static void paths(KIRQL entry)
{
    ADAPTER a;
    WKT_STATUS error;
    WKT_HANDLE binding, other;
    WKT_REQUEST r;
    unsigned selected, i;
    int media = 0;
    UCHAR data[6] = {1, 0, 0, 0, 0, 0};
    BUFFER buffers[WKT_PIECES + 1];
    WKN_PACKET packet;
    memset(&a, 0, sizeof(a));
    cancels = 0;
    irql = entry;
    KeInitializeSpinLock((PKSPIN_LOCK)&a.FilterLock.SpinLock);
    KeInitializeSpinLock((PKSPIN_LOCK)&a.Nt.Lock.SpinLock);
    KeInitializeSpinLock((PKSPIN_LOCK)&a.Nt.GatherLock.SpinLock);
    failOpen = 1;
    CHECK(openAdapter(&error, &binding, &selected, &media, 1, &a, &a, 0, NULL) == WKN_RESOURCES);
    CHECK(!held && irql == entry && !allocations);
    failOpen = 0;
    CHECK(openAdapter(&error, &binding, &selected, &media, 1, &a, &a, 0, NULL) == WKN_SUCCESS);
    CHECK(!held && irql == entry && allocations == 1);
    memset(&r, 0, sizeof(r));
    r.InformationBuffer = data;
    for (i = 0; i < 2; ++i) {
        r.Oid = i ? WKT_OID_802_3_MULTICAST_LIST : WKT_OID_GEN_CURRENT_PACKET_FILTER;
        r.RequestType = WKT_REQUEST_SET;
        r.InformationBufferLength = i ? 6 : 4;
        deleteStatus = WKN_FAILURE;
        CHECK(request(binding, &r) == WKN_FAILURE);
        deleteStatus = WKN_SUCCESS;
        CHECK(request(binding, &r) == WKN_SUCCESS);
        r.RequestType = 0;
        r.InformationBufferLength = 0;
        CHECK(request(binding, &r) == WKT_INVALID_LENGTH);
        r.InformationBufferLength = sizeof(data);
        CHECK(request(binding, &r) == WKN_SUCCESS);
        CHECK(!held && irql == entry);
    }
    deleteStatus = WKN_FAILURE;
    CHECK(closeAdapter(binding) == WKN_FAILURE);
    CHECK(a.Opens == binding && !held && irql == entry && !cancels);
    deleteStatus = WKN_SUCCESS;
    CHECK(closeAdapter(binding) == WKN_SUCCESS);
    CHECK(cancels == 1 && cancelledBinding == binding);
    CHECK(!a.Opens && !allocations && !held && irql == entry);
    CHECK(openAdapter(&error, &binding, &selected, &media, 1, &a, &a, 0, NULL) == WKN_SUCCESS);
    deleteStatus = WKT_CLOSING_INDICATING;
    CHECK(closeAdapter(binding) == WKN_PENDING);
    CHECK(cancels == 2 && cancelledBinding == binding);
    /* The filter library calls closeAction with its lock acquired at DPC. */
    irql = DISPATCH_LEVEL;
    WktNtAcquireLock(&a.FilterLock);
    closeAction(binding);
    CHECK(a.FilterLock.SpinLock && held == 1 && irql == DISPATCH_LEVEL);
    WktNtReleaseLock(&a.FilterLock);
    CHECK(!held && !allocations && irql == DISPATCH_LEVEL);
    irql = entry;
    memset(&packet, 0, sizeof(packet));
    for (i = 0; i < WKT_PIECES + 1; ++i) {
        buffers[i].Next = i == WKT_PIECES ? NULL : &buffers[i + 1];
        buffers[i].Data = (UCHAR)i;
    }
    packet.Private.Head = buffers;
    deleteStatus = WKN_FAILURE;
    CHECK(WktNtSendPacket(&a.Nt, &packet, NULL) == WKN_FAILURE);
    CHECK(!held && irql == entry);
    deleteStatus = WKN_SUCCESS;
    CHECK(WktNtSendPacket(&a.Nt, &packet, NULL) == WKN_SUCCESS);
    CHECK(!held && irql == entry);
    CHECK(openAdapter(&error, &binding, &selected, &media, 1, &a, &a, 0, NULL) == WKN_SUCCESS);
    CHECK(openAdapter(&error, &other, &selected, &media, 1, &a, &a, 0, NULL) == WKN_SUCCESS);
    CHECK(send(binding, &packet) == WKN_SUCCESS && sentBinding == binding);
    CHECK(send(other, &packet) == WKN_SUCCESS && sentBinding == other);
    CHECK(closeAdapter(binding) == WKN_SUCCESS && cancelledBinding == binding);
    CHECK(send(other, &packet) == WKN_SUCCESS && sentBinding == other);
    CHECK(closeAdapter(other) == WKN_SUCCESS && cancelledBinding == other);
    CHECK(!held && !allocations && irql == entry);
}

int main(void)
{
    paths(0);
    paths(DISPATCH_LEVEL);
    CHECK(completed == 2);
    irql = 0;
    CHECK(addAdapter(NULL, NULL, NULL) == WKN_ADAPTER_NOT_FOUND);
    CHECK(!allocations && !held && irql == 0);
    printf("wkn31mac_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
