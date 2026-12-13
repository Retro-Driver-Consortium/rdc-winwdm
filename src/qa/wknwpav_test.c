/* Host test of WKNWPA.VXD over model NDIS.VXD and VMM services.
 * Explicit events and time-outs let a pending caller be inspected before
 * completion, withdrawal, or its program's close.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include "wknwpav.h"
#include "ndispure.h"

static int checks, failures;
static pthread_mutex_t report = PTHREAD_MUTEX_INITIALIZER;
#define CHECK(c) do { int good_ = !!(c); pthread_mutex_lock(&report); ++checks; \
    if (!good_) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } \
    pthread_mutex_unlock(&report); } while (0)
#ifdef WKNWPA_TRACE
static char trace_output[4096];
static size_t trace_length;
static int capture_trace;

void WKV_CDECL WkvTraceWrite(const char *line)
{
    size_t length = strlen(line);
    if (!capture_trace) return;
    CHECK(length < sizeof(trace_output) - trace_length);
    if (length < sizeof(trace_output) - trace_length) {
        memcpy(trace_output + trace_length, line, length + 1);
        trace_length += length;
    }
}
#endif

static pthread_mutex_t door = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t model = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static __thread int locked;
static WKV_PROTOCOL proto;
static int registrations, due, refuse_timer, heap_live, packet_live, buffer_live;
static int request_mode, send_mode, open_pending, close_pending, wireless = 1;
static unsigned long refuse_set;   /* a set of this OID answered NOT_SUPPORTED */
#define OID_GEN_MAXIMUM_LOOKAHEAD 0x00010105UL
#define OID_GEN_CURRENT_LOOKAHEAD 0x0001010FUL
#define NDIS_STATUS_INVALID_LENGTH 0xC0010014UL
static unsigned long max_lookahead = 512, lookahead_asked;
static unsigned long max_lookahead_bytes = 4;
static WKV_STATUS max_lookahead_status;
static int fail_current;           /* OID_802_3_CURRENT_ADDRESS answered with a failure */
static int pool_fail, pools_live;  /* pool_fail 1: the packet pool refused, 2: the buffer pool, 3: the registration */
static int req_count, send_count, close_count, bind_count, unbind_count;
static WKV_STATUS bind_status, unbind_status;
static unsigned char permanent[6] = {2, 1, 2, 3, 4, 5};
static unsigned char current[6] = {2, 6, 7, 8, 9, 10};
/* A model binding stays distinct even when the door reuses its slot. */
typedef struct { void *context; int closed; } BIND;
static BIND binds[32];
static int nbinds;
typedef struct { int live, tokens, signals, waiting; pthread_cond_t cond; } SEM;
static SEM sems[256];
static unsigned long nsem;
static int pause_signal, signal_paused, resume_signal;
/* hold_tokens: a signal is counted but its token kept back until release_tokens, so that
 * the drain finishes before any caller it woke runs. */
static int hold_tokens, held[256];
typedef struct { int live, fired; unsigned long ms; void *reference; } TIMER;
static TIMER timers[256];
static unsigned long ntimer;
typedef struct { void *p; int live, kind; } ALLOCATION;
static ALLOCATION allocations[4096];
static int nallocation;
typedef struct { BIND *b; WKV_REQUEST *r; void *packet; int live; } PENDING;
static PENDING pending[256];
static int npending;
typedef struct { unsigned long oid, type, length; unsigned char bytes[64]; } REQUEST_LOG;
static REQUEST_LOG requests[256];
typedef struct { int send; unsigned long oid; } ACTION;
static ACTION actions[512];
static int action_count;
static unsigned char sent[WKN_WPA_MAX_FRAME];
static unsigned sent_length;
static unsigned long sent_flags;
typedef struct { void *address; unsigned length; } BUFFER;
static void outside(void) { CHECK(!locked); }
static void *allocate(size_t n, int kind)
{
    void *p = calloc(1, n);
    CHECK(p != NULL);
    pthread_mutex_lock(&model);
    CHECK(nallocation < 4096);
    allocations[nallocation++] = (ALLOCATION){p, 1, kind};
    if (kind == 0) ++heap_live;
    if (kind == 1) ++packet_live;
    if (kind == 2) ++buffer_live;
    pthread_mutex_unlock(&model);
    return p;
}
static void release(void *p, int kind)
{
    int i, found = 0;
    pthread_mutex_lock(&model);
    for (i = nallocation - 1; i >= 0; --i)
        if (allocations[i].p == p && allocations[i].live) {
            CHECK(allocations[i].kind == kind);
            allocations[i].live = 0; found = 1; break;
        }
    CHECK(found);
    if (found) {
        if (kind == 0) --heap_live;
        if (kind == 1) --packet_live;
        if (kind == 2) --buffer_live;
    }
    pthread_mutex_unlock(&model);
    if (found) free(p);
}
unsigned long WkvLock(void)
{
    if (locked) { CHECK(!locked); _exit(1); }
    pthread_mutex_lock(&door); locked = 1; return 0;
}
void WkvUnlock(unsigned long flags)
{
    (void)flags; CHECK(locked); locked = 0; pthread_mutex_unlock(&door);
}
void *WkvHeapAllocate(unsigned long n, unsigned long flags)
{ outside(); CHECK(flags == WKV_HEAPZEROINIT); return allocate(n, 0); }
void WkvHeapFree(void *p, unsigned long flags)
{ outside(); CHECK(flags == 0); release(p, 0); }
unsigned long WkvCreateSemaphore(void)
{
    unsigned long h;
    outside(); pthread_mutex_lock(&model);
    h = ++nsem; CHECK(h < 256); sems[h].live = 1;
    pthread_cond_init(&sems[h].cond, NULL);
    pthread_mutex_unlock(&model); return h;
}
void WkvDestroySemaphore(unsigned long h)
{
    outside(); pthread_mutex_lock(&model);
    CHECK(sems[h].live && !sems[h].waiting && !sems[h].tokens);
    sems[h].live = 0; pthread_cond_destroy(&sems[h].cond);
    pthread_mutex_unlock(&model);
}
void WkvWaitSemaphore(unsigned long h)
{
    outside(); pthread_mutex_lock(&model);
    CHECK(sems[h].live); sems[h].waiting = 1;
    pthread_cond_broadcast(&changed);
    while (!sems[h].tokens) pthread_cond_wait(&sems[h].cond, &model);
    --sems[h].tokens; sems[h].waiting = 0;
    pthread_mutex_unlock(&model);
}
void WkvSignalSemaphore(unsigned long h)
{
    outside(); pthread_mutex_lock(&model);
    if (pause_signal) {
        pause_signal = 0; signal_paused = 1;
        pthread_cond_broadcast(&changed);
        while (!resume_signal) pthread_cond_wait(&changed, &model);
    }
    CHECK(sems[h].live && sems[h].signals == 0 && sems[h].tokens == 0 && !held[h]);
    ++sems[h].signals;
    if (hold_tokens) held[h] = 1;
    else { ++sems[h].tokens; pthread_cond_signal(&sems[h].cond); }
    pthread_mutex_unlock(&model);
}
static void release_tokens(void)
{
    unsigned long h;
    pthread_mutex_lock(&model); hold_tokens = 0;
    for (h = 1; h <= nsem; ++h)
        if (held[h]) { held[h] = 0; ++sems[h].tokens; pthread_cond_signal(&sems[h].cond); }
    pthread_mutex_unlock(&model);
}
void WkvScheduleEvent(void)
{
    pthread_mutex_lock(&model); due = 1; pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&model);
}
unsigned long WkvSetTimeOut(unsigned long ms, void *reference)
{
    unsigned long h;
    outside(); pthread_mutex_lock(&model);
    if (refuse_timer) { pthread_mutex_unlock(&model); return 0; }
    h = ++ntimer; CHECK(h < 256);
    timers[h] = (TIMER){1, 0, ms, reference};
    pthread_cond_broadcast(&changed); pthread_mutex_unlock(&model); return h;
}
void WkvCancelTimeOut(unsigned long h)
{
    pthread_mutex_lock(&model);
    CHECK(h && h <= ntimer && timers[h].live && !timers[h].fired);
    timers[h].live = 0; pthread_mutex_unlock(&model);
}
static void events(void)
{
    int work, limit = 0;
    do {
        pthread_mutex_lock(&model); work = due; due = 0; pthread_mutex_unlock(&model);
        if (work) WkvOnEvent();
        if (++limit > 1000) { CHECK(0); _exit(1); }
    } while (work);
}
static void fire(unsigned long h)
{
    void *reference;
    pthread_mutex_lock(&model);
    CHECK(h && h <= ntimer && timers[h].live && !timers[h].fired);
    reference = timers[h].reference; timers[h].live = 0; timers[h].fired = 1;
    pthread_mutex_unlock(&model); WkvOnTimeOut(reference); events();
}
void NdisRegisterProtocol(WKV_STATUS *s, WKV_HANDLE *p, WKV_PROTOCOL *c, unsigned n)
{
    outside(); CHECK(n == sizeof(*c));
    if (pool_fail == 3) { *s = WKN_FAILURE; return; }
    ++registrations; proto = *c; *s = 0; *p = &proto;
}
void NdisOpenAdapter(WKV_STATUS *s, WKV_STATUS *error, WKV_HANDLE *binding, unsigned *selected,
    unsigned long *media, unsigned count, WKV_HANDLE protocol, WKV_HANDLE context, WKV_STRING *name,
    unsigned options, void *addressing)
{
    BIND *b = &binds[nbinds++];
    outside(); CHECK(count == 1 && media[0] == 0 && protocol == &proto);
    CHECK(name && !options && !addressing); b->context = context;
    *binding = b; *selected = 0; *error = 0; *s = open_pending ? WKN_PENDING : WKN_SUCCESS;
}
void NdisCloseAdapter(WKV_STATUS *s, WKV_HANDLE binding)
{
    BIND *b = binding; int i;
    outside(); pthread_mutex_lock(&model);
    for (i = 0; i < npending; ++i) CHECK(!pending[i].live || pending[i].b != b);
    CHECK(!b->closed); b->closed = 1; ++close_count;
    pthread_mutex_unlock(&model); *s = close_pending ? WKN_PENDING : 0;
}
static WKV_STATUS answer(WKV_REQUEST *r)
{
    const void *bytes = "answer"; unsigned long n = 6;
    if (r->RequestType == WKV_REQUEST_SET) {
        if (r->Oid == OID_GEN_CURRENT_LOOKAHEAD) {
            CHECK(r->InformationBufferLength == 4);
            lookahead_asked = 0;
            memcpy(&lookahead_asked, r->InformationBuffer, 4);
            if (max_lookahead && lookahead_asked > max_lookahead)
                return NDIS_STATUS_INVALID_LENGTH;
        }
        if (r->Oid == refuse_set) return WKN_NOT_SUPPORTED;
        r->BytesDone = r->InformationBufferLength; return 0;
    }
    if (r->Oid == WKN_OID_802_3_PERMANENT_ADDRESS) bytes = permanent;
    else if (r->Oid == WKN_OID_802_3_CURRENT_ADDRESS) {
        if (fail_current) { r->BytesDone = 0; return WKN_FAILURE; }
        bytes = current;
    }
    else if (r->Oid == WKN_OID_GEN_VENDOR_DESCRIPTION) { bytes = "model radio"; n = 12; }
    else if (r->Oid == OID_GEN_MAXIMUM_LOOKAHEAD) {
        CHECK(r->RequestType == WKV_REQUEST_QUERY && r->InformationBufferLength == 4);
        if (max_lookahead_status != WKN_SUCCESS) return max_lookahead_status;
        bytes = &max_lookahead;
        n = max_lookahead_bytes;
    }
    else if (r->Oid == WKN_OID_802_11_BSSID || r->Oid == WKN_OID_802_11_SSID) {
        if (!wireless) { r->BytesDone = 0; return WKN_NOT_SUPPORTED; }
        if (wireless == 2 && r->Oid == WKN_OID_802_11_BSSID) { r->BytesDone = 0; return WKN_FAILURE; }
        if (wireless == 3 && r->Oid == WKN_OID_802_11_BSSID) { r->BytesDone = 0; return WKN_NOT_SUPPORTED; }
        if (wireless == 4) { r->BytesDone = 0; return WKN_RESOURCES; }   /* neither says */
        if (wireless == 5 && r->Oid == WKN_OID_802_11_BSSID)
            return 0xC0010011UL;          /* Native face before association */
        if (r->Oid == WKN_OID_802_11_SSID) {
            memset(r->InformationBuffer, wireless == 5 ? 0 : 0x39, 36);
            r->BytesDone = 36;
            return 0;
        }
    }
    if (n > r->InformationBufferLength) n = r->InformationBufferLength;
    memcpy(r->InformationBuffer, bytes, n); r->BytesDone = n; r->BytesNeeded = 17; return 0;
}
static void save_pending(BIND *b, WKV_REQUEST *r, void *packet)
{
    pending[npending++] = (PENDING){b, r, packet, 1};
    pthread_cond_broadcast(&changed);
}
void NdisRequest(WKV_STATUS *s, WKV_HANDLE binding, WKV_REQUEST *r)
{
    BIND *b = binding; int mode;
    outside(); pthread_mutex_lock(&model);
    CHECK(!b->closed && req_count < 256);
    requests[req_count].oid = r->Oid; requests[req_count].type = r->RequestType;
    requests[req_count].length = r->InformationBufferLength;
    if (r->RequestType == WKV_REQUEST_SET)
        memcpy(requests[req_count].bytes, r->InformationBuffer,
               r->InformationBufferLength < 64 ? r->InformationBufferLength : 64);
    actions[action_count++] = (ACTION){0, r->Oid};
    ++req_count; mode = request_mode;
    if (mode == 1) save_pending(b, r, NULL);
    pthread_mutex_unlock(&model);
    if (mode == 1) *s = WKN_PENDING;
    else { *s = answer(r); if (mode == 2) { proto.RequestComplete(b->context, r, *s); *s = WKN_PENDING; } }
}
void NdisSend(WKV_STATUS *s, WKV_HANDLE binding, void *packet)
{
    BIND *b = binding; BUFFER *buf = *(BUFFER **)packet; int mode;
    outside(); pthread_mutex_lock(&model);
    CHECK(!b->closed); ++send_count; mode = send_mode;
    actions[action_count++] = (ACTION){1, 0};
    sent_length = buf->length; memcpy(sent, buf->address, sent_length);
    sent_flags = *(unsigned long *)((unsigned char *)packet + 24);
    CHECK(sent_flags & 0x80);
    if (mode == 1) save_pending(b, NULL, packet);
    pthread_mutex_unlock(&model);
    *s = mode == 1 ? WKN_PENDING : 0;
    if (mode == 2) { proto.SendComplete(b->context, packet, 0); *s = WKN_PENDING; }
}
void NdisAllocatePacketPool(WKV_STATUS *s, WKV_HANDLE *p, unsigned n, unsigned r)
{
    outside(); CHECK(n == 64 && r == 16);
    if (pool_fail == 1) { *s = WKN_RESOURCES; return; }
    *p = (void *)1; *s = 0; ++pools_live;
}
void NdisAllocateBufferPool(WKV_STATUS *s, WKV_HANDLE *p, unsigned n)
{
    outside(); CHECK(n == 64);
    if (pool_fail == 2) { *s = WKN_RESOURCES; return; }
    *p = (void *)2; *s = 0; ++pools_live;
}
WKV_STATUS NdisFreePacketPool(WKV_HANDLE p) { outside(); CHECK(p == (void *)1); --pools_live; return 0; }
WKV_STATUS NdisFreeBufferPool(WKV_HANDLE p) { outside(); CHECK(p == (void *)2); --pools_live; return 0; }
void NdisAllocatePacket(WKV_STATUS *s, void **p, WKV_HANDLE pool)
{ outside(); CHECK(pool == (void *)1); *p = allocate(128, 1); *(void **)*p = (void *)7; *s = 0; }
/* A packet goes back to its pool with no buffer chained (wknwpav.c's freeOp,
 * as the DDK's packet sample frees its own). */
void NdisFreePacket(void *p) { outside(); CHECK(*(void **)p == NULL); release(p, 1); }
void NdisReinitializePacket(void *p) { outside(); *(void **)p = NULL; }
void NdisAllocateBuffer(WKV_STATUS *s, void **p, WKV_HANDLE pool, void *address, unsigned length)
{
    BUFFER *b; outside(); CHECK(pool == (void *)2); b = allocate(sizeof(*b), 2);
    b->address = address; b->length = length; *p = b; *s = 0;
}
void NdisFreeBuffer(void *p) { outside(); release(p, 2); }
void NdisChainBufferAtFront(void *packet, void *buffer)
{ outside(); CHECK(*(void **)packet == NULL); *(void **)packet = buffer; }
void NdisCompleteBindAdapter(WKV_HANDLE context, WKV_STATUS s, WKV_STATUS error)
{ outside(); CHECK(context && !error); ++bind_count; bind_status = s; }
void NdisCompleteUnbindAdapter(WKV_HANDLE context, WKV_STATUS s)
{ outside(); CHECK(context); ++unbind_count; unbind_status = s; }

/* Controls own their program buffers until join, including after a timeout. */
typedef struct {
    pthread_t thread;
    WKV_DIOC dioc;
    unsigned long error, returned;
    unsigned char in[512], out[WKN_WPA_EVENT_MAX + 512];
    int done;
    unsigned long semaphore, timer;
} CALL;
static void prepare(CALL *c, unsigned long device, unsigned long code, unsigned long in, unsigned long out)
{
    memset(c, 0, sizeof(*c));
    c->dioc.Device = device; c->dioc.Process = 19; c->dioc.IoControlCode = code;
    c->dioc.InBuffer = (unsigned long)c->in; c->dioc.OutBuffer = (unsigned long)c->out;
    c->dioc.InSize = in; c->dioc.OutSize = out; c->dioc.BytesReturned = (unsigned long)&c->returned;
}
static void invoke(CALL *c) { c->error = WkvIoControl(&c->dioc); }
static unsigned long result(CALL *c) { CHECK(c->error == 0); return ((WKN_WPA_REPLY *)c->out)->Result; }
static void *caller(void *p)
{
    CALL *c = p; invoke(c);
    pthread_mutex_lock(&model); c->done = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&model);
    return NULL;
}
static void start(CALL *c)
{
    pthread_mutex_lock(&model); c->semaphore = nsem + 1; c->timer = ntimer + 1; pthread_mutex_unlock(&model);
    CHECK(pthread_create(&c->thread, NULL, caller, c) == 0);
}
static struct timespec deadline(void)
{ struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += 3; return t; }
static void blocked(CALL *c)
{
    struct timespec t = deadline(); int rc = 0;
    pthread_mutex_lock(&model);
    while (!c->done && !(c->semaphore <= nsem && sems[c->semaphore].waiting) && !rc)
        rc = pthread_cond_timedwait(&changed, &model, &t);
    CHECK(!c->done && c->semaphore <= nsem && sems[c->semaphore].waiting);
    CHECK(c->timer <= ntimer && timers[c->timer].live);
    pthread_mutex_unlock(&model);
}
static void join(CALL *c)
{
    struct timespec t = deadline(); int rc;
    events(); rc = pthread_timedjoin_np(c->thread, NULL, &t);
    CHECK(rc == 0);
    if (rc) _exit(1);
}
static void query(CALL *c, unsigned long device, unsigned long epoch, int set)
{
    WKN_WPA_OID_REQUEST *q;
    prepare(c, device, set ? WKN_WPA_SET : WKN_WPA_QUERY,
            sizeof(*q) + (set ? 8 : 0), sizeof(WKN_WPA_OID_REPLY) + 64);
    q = (void *)c->in; q->Epoch = epoch; q->Oid = set ? WKN_OID_802_11_ADD_KEY : WKN_OID_802_11_RSSI;
    q->Length = 8; if (set) memset(q + 1, 0x51, 8);
}
static void send_call(CALL *c, unsigned long epoch)
{
    WKN_WPA_SEND_REQUEST *q; unsigned char *f;
    prepare(c, 1, WKN_WPA_SEND, sizeof(*q) + 60, sizeof(WKN_WPA_SEND_REPLY));
    q = (void *)c->in; q->Epoch = epoch; q->Length = 60; f = (void *)(q + 1);
    memset(f, 0x63, 60); memset(f, 0xff, 6); memcpy(f + 6, current, 6); f[12] = 0x88; f[13] = 0x8e;
}
static void wait_call(CALL *c, unsigned long device)
{ prepare(c, device, WKN_WPA_WAIT, 0, WKN_WPA_EVENT_MAX); }
static unsigned long epoch(void)
{
    CALL c; prepare(&c, 1, WKN_WPA_EPOCH, 0, sizeof(WKN_WPA_REPLY)); invoke(&c);
    CHECK(result(&c) == WKN_WPA_OK); return ((WKN_WPA_REPLY *)c.out)->Epoch;
}
static void close_handle(unsigned long device)
{ CALL c; prepare(&c, device, WKV_DIOC_CLOSEHANDLE, 0, 0); invoke(&c); CHECK(!c.error); events(); }
static unsigned long open_session(unsigned long device, unsigned long number, unsigned long expected)
{
    CALL c; WKN_WPA_OPEN_REPLY *r = (void *)c.out;
    prepare(&c, device, WKN_WPA_OPEN, sizeof(WKN_WPA_OPEN_REQUEST), sizeof(*r));
    ((WKN_WPA_OPEN_REQUEST *)c.in)->Adapter = number; invoke(&c); CHECK(result(&c) == expected);
    if (expected == WKN_WPA_OK) {
        CHECK(r->Reply.Epoch == 1 && r->Token != 0);
        CHECK(!memcmp(r->Current, current, 6) && !memcmp(r->Permanent, permanent, 6));
        return r->Token;
    }
    return 0;
}
static void attach(unsigned long device, unsigned long token, unsigned long expected)
{
    CALL c; prepare(&c, device, WKN_WPA_ATTACH, sizeof(WKN_WPA_ATTACH_REQUEST), sizeof(WKN_WPA_REPLY));
    ((WKN_WPA_ATTACH_REQUEST *)c.in)->Token = token; invoke(&c); CHECK(result(&c) == expected);
}
static BIND *bind_adapter(int pending_open)
{
    WKV_STATUS s; WKV_STRING name = {5, 6, "radio"}; BIND *b;
    int before = bind_count;
    open_pending = pending_open; proto.BindAdapter(&s, (void *)3, &name, NULL, NULL);
    CHECK(s == WKN_PENDING); b = &binds[nbinds - 1];
    if (pending_open) { events(); CHECK(bind_count == before); proto.OpenAdapterComplete(b->context, 0, 0); }
    events(); CHECK(bind_count == before + 1); return b;
}
static void unbind(BIND *b)
{
    WKV_STATUS s; proto.UnbindAdapter(&s, b->context, (void *)4); CHECK(s == WKN_PENDING); events();
}
static void complete_only(int index, WKV_STATUS status)
{
    PENDING p;
    pthread_mutex_lock(&model); CHECK(index < npending && pending[index].live);
    p = pending[index]; pending[index].live = 0; pthread_mutex_unlock(&model);
    if (p.r) { answer(p.r); proto.RequestComplete(p.b->context, p.r, status); }
    else proto.SendComplete(p.b->context, p.packet, status);
}
static void complete(int index, WKV_STATUS status)
{ complete_only(index, status); events(); }
static void list(CALL *c, unsigned room)
{ prepare(c, 9, WKN_WPA_LIST, 0, sizeof(WKN_WPA_LIST_REPLY) + room * sizeof(WKN_WPA_ADAPTER)); invoke(c); CHECK(result(c) == 0); }
static void setup(void) { CHECK(WkvInit()); bind_adapter(0); CHECK(bind_status == 0); attach(2, open_session(1, 0, 0), 0); }
static void clean(void)
{
    unsigned long i;
    events(); CHECK(heap_live == 0 && packet_live == 0 && buffer_live == 0);
    for (i = 1; i <= nsem; ++i) CHECK(!sems[i].live);
    for (i = 1; i <= ntimer; ++i) CHECK(!timers[i].live);
    for (i = 0; i < (unsigned long)npending; ++i) CHECK(!pending[i].live);
}
static void finish_session(void) { close_handle(1); close_handle(2); clean(); }
static void register_test(void)
{
    CHECK(WkvInit()); CHECK(WkvInit()); CHECK(registrations == 1);
    CHECK(proto.MajorNdisVersion == 3 && proto.MinorNdisVersion == 10 && !proto.Reserved);
    CHECK(proto.Name.Length == 6 && proto.Name.MaximumLength == 7 && !strcmp(proto.Name.Buffer, "WKNWPA"));
    CHECK(proto.OpenAdapterComplete && proto.CloseAdapterComplete && proto.SendComplete && proto.TransferDataComplete &&
          proto.ResetComplete && proto.RequestComplete && proto.Receive && proto.ReceiveComplete && proto.Status &&
          proto.StatusComplete && proto.BindAdapter && proto.UnbindAdapter && proto.UnloadProtocol);
    clean();
}
static void bind_wireless(void)
{
    const unsigned long order[] = {0x01010101, 0x0d010101, 0x01010102, 0x1010d,
                                   OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_CURRENT_LOOKAHEAD, 0x1010e};
    enum { REQUESTS_PER_BIND = sizeof(order) / sizeof(order[0]) };
    CALL c; WKN_WPA_LIST_REPLY *r = (void *)c.out; WKN_WPA_ADAPTER *a = (void *)(r + 1); int i, j;
    CHECK(WkvInit());
    for (j = 0; j < 2; ++j) {
        const REQUEST_LOG *log = &requests[j * REQUESTS_PER_BIND];
        bind_adapter(j); CHECK(bind_status == 0 && req_count == REQUESTS_PER_BIND * (j + 1));
        for (i = 0; i < REQUESTS_PER_BIND; ++i) CHECK(log[i].oid == order[i]);
        CHECK(log[4].type == WKV_REQUEST_QUERY && log[4].length == 4);
        CHECK(log[5].type == WKV_REQUEST_SET && log[5].length == 4);
        CHECK(!memcmp(log[5].bytes, "\0\2\0\0", 4));
        CHECK(log[6].type == WKV_REQUEST_SET && !memcmp(log[6].bytes, "\1\0\0\0", 4));
    }
    list(&c, 8); CHECK(r->Count == 2 && r->Total == 2 && r->Level == 1);
    CHECK(a->Wireless == WKN_WPA_YES && !memcmp(a->Permanent, permanent, 6) && !memcmp(a->Current, current, 6));
    CHECK(!strcmp(a->Description, "model radio")); clean();
}
static void bind_not_wireless(void)
{
    CALL c; int before; CHECK(WkvInit()); wireless = 0; bind_adapter(0);
    CHECK(bind_status == WKN_NOT_SUPPORTED && close_count == 1);
    list(&c, 8); CHECK(((WKN_WPA_LIST_REPLY *)c.out)->Total == 0);
    CHECK(req_count == 3 && requests[2].oid == WKN_OID_802_11_SSID); clean();
    /* An inconclusive BSSID must try the SSID, with its full structure. */
    wireless = 2; bind_adapter(0); CHECK(bind_status == 0);
    CHECK(requests[5].oid == WKN_OID_802_11_SSID && requests[5].length == 36); clean();
    /* A BSSID not supported but an SSID answered: an 802.11 adapter. */
    wireless = 3; bind_adapter(0); CHECK(bind_status == 0);
    list(&c, 8); CHECK(((WKN_WPA_LIST_REPLY *)c.out)->Total == 2);
    CHECK(((WKN_WPA_ADAPTER *)(((WKN_WPA_LIST_REPLY *)c.out) + 1))[1].Wireless == WKN_WPA_YES); clean();
    /* A refused look-ahead: frames past the miniport's own are not kept. */
    wireless = 1; refuse_set = OID_GEN_CURRENT_LOOKAHEAD; before = close_count; bind_adapter(0);
    CHECK(bind_status == WKN_NOT_SUPPORTED && close_count == before + 1);
    list(&c, 8); CHECK(((WKN_WPA_LIST_REPLY *)c.out)->Total == 2); refuse_set = 0; clean();
}
static void bind_lookahead(void)
{
    CALL c;
    WKN_WPA_LIST_REPLY *r = (void *)c.out;
    BIND *b;

    CHECK(WkvInit());
    max_lookahead = 256;
    b = bind_adapter(0);
    CHECK(bind_status == WKN_SUCCESS && lookahead_asked == 256);
    list(&c, 8); CHECK(r->Total == 1);
    unbind(b);

    max_lookahead_status = WKN_NOT_SUPPORTED;
    bind_adapter(0);
    CHECK(bind_status == NDIS_STATUS_INVALID_LENGTH && lookahead_asked == 512);
    CHECK(close_count == 2);
    list(&c, 8); CHECK(r->Total == 0);

    max_lookahead_status = WKN_SUCCESS;
    max_lookahead_bytes = 3;
    bind_adapter(0);
    CHECK(bind_status == NDIS_STATUS_INVALID_LENGTH && lookahead_asked == 512);
    CHECK(close_count == 3);

    max_lookahead_bytes = 4;
    max_lookahead = 0;
    b = bind_adapter(0);
    CHECK(bind_status == WKN_SUCCESS && lookahead_asked == 512);
    unbind(b);
    clean();
}
static void open_attach(void)
{
    CALL c; unsigned long token;
    CHECK(WkvInit()); bind_adapter(0); token = open_session(1, 0, 0);
    open_session(3, 0, WKN_WPA_IN_USE); open_session(1, 0, WKN_WPA_WRONG_HANDLE);
    attach(2, token, 0); attach(3, token, WKN_WPA_NO_SESSION);
    query(&c, 2, 1, 0); invoke(&c); CHECK(result(&c) == WKN_WPA_WRONG_HANDLE);
    wait_call(&c, 1); invoke(&c); CHECK(result(&c) == WKN_WPA_WRONG_HANDLE);
    query(&c, 8, 1, 0); invoke(&c); CHECK(result(&c) == WKN_WPA_NO_SESSION);
    query(&c, 1, 1, 0); c.dioc.InSize--; invoke(&c); CHECK(c.error == 87);
    query(&c, 1, 1, 0); c.dioc.OutSize = sizeof(WKN_WPA_OID_REPLY) - 1; invoke(&c); CHECK(c.error == 87);
    prepare(&c, 1, 0x12345678, 0, 100); invoke(&c); CHECK(c.error == 87);
    prepare(&c, 8, WKV_DIOC_OPEN, 0, 0); invoke(&c); CHECK(!c.error);
    finish_session();
}
static void request_modes(void)
{
    CALL c; int mode, before; WKN_WPA_OID_REPLY *r = (void *)c.out;
    setup();
    for (mode = 0; mode < 3; ++mode) {
        request_mode = mode; query(&c, 1, 1, 0); start(&c);
        if (mode == 1) { blocked(&c); complete(npending - 1, 0); }
        join(&c); CHECK(result(&c) == WKN_WPA_NDIS && r->Reply.NdisStatus == 0);
        CHECK(r->Done == 6 && r->Needed == 17 && !memcmp(r + 1, "answer", 6));
        query(&c, 1, 1, 1); start(&c);
        if (mode == 1) {
            blocked(&c); memset(c.in + sizeof(WKN_WPA_OID_REQUEST), 0x99, 8);
            CHECK(!memcmp(pending[npending - 1].r->InformationBuffer, "QQQQQQQQ", 8));
            complete(npending - 1, 0);
        }
        join(&c); CHECK(result(&c) == WKN_WPA_NDIS && r->Done == 8);
        CHECK(!memcmp(requests[req_count - 1].bytes, "QQQQQQQQ", 8));
    }
    before = req_count; query(&c, 1, 1, 0); ((WKN_WPA_OID_REQUEST *)c.in)->Oid = 0x1010e;
    invoke(&c); CHECK(result(&c) == WKN_WPA_REFUSED && req_count == before);
    query(&c, 1, 1, 1); ((WKN_WPA_OID_REQUEST *)c.in)->Length = 9;
    invoke(&c); CHECK(result(&c) == WKN_WPA_BAD_REQUEST && req_count == before);
    query(&c, 1, 1, 0); ((WKN_WPA_OID_REQUEST *)c.in)->Length = WKN_WPA_MAX_OID_DATA + 1;
    invoke(&c); CHECK(result(&c) == WKN_WPA_BAD_REQUEST);
    send_call(&c, 1); start(&c); join(&c); CHECK(result(&c) == WKN_WPA_OK && send_count == 1);
    CHECK(sent_length == 60 && !memcmp(sent, c.in + sizeof(WKN_WPA_SEND_REQUEST), 60));
    finish_session();
}
static void timeout_detached(void)
{
    CALL c; unsigned char saved[sizeof(c.out)]; int base, k;
    setup(); base = heap_live;
    for (k = 0; k < 3; ++k) {
        request_mode = send_mode = 1;
        if (k == 1) send_call(&c, 1); else query(&c, 1, 1, k == 2);
        /* a set waits past the NDIS 6 face's held SSID set; a query or a
         * send keeps the short limit */
        start(&c); blocked(&c);
        CHECK(timers[c.timer].ms == (k == 2 ? WKN_WPA_VXD_SET_TIMEOUT_MS : WKN_WPA_VXD_TIMEOUT_MS));
        fire(c.timer); join(&c); CHECK(result(&c) == WKN_WPA_TIMED_OUT);
        CHECK(heap_live == base + 1); if (k == 1) CHECK(packet_live == 1 && buffer_live == 1);
        memcpy(saved, c.out, sizeof(saved)); complete(npending - 1, 0);
        CHECK(!memcmp(saved, c.out, sizeof(saved))); CHECK(heap_live == base && !packet_live && !buffer_live);
    }
    refuse_timer = 1; query(&c, 1, 1, 0); start(&c); join(&c);
    CHECK(result(&c) == WKN_WPA_TIMED_OUT); complete(npending - 1, 0);
    send_call(&c, 1); start(&c); join(&c); CHECK(result(&c) == WKN_WPA_TIMED_OUT);
    complete(npending - 1, 0); refuse_timer = 0; finish_session();
}
static void fence(void)
{
    CALL s, q; unsigned long e; int before, action_before;
    setup(); action_before = action_count; send_mode = 1; send_call(&s, 1); start(&s); blocked(&s);
    before = req_count; query(&q, 1, 1, 1); start(&q); blocked(&q); CHECK(req_count == before);
    memset(q.in + sizeof(WKN_WPA_OID_REQUEST), 0x99, 8);
    complete(0, 0); join(&s); join(&q);
    CHECK(result(&s) == WKN_WPA_OK && result(&q) == WKN_WPA_NDIS && req_count == before + 1);
    CHECK(!memcmp(requests[before].bytes, "QQQQQQQQ", 8));
    CHECK(action_count == action_before + 2 && actions[action_before].send &&
          !actions[action_before + 1].send && actions[action_before + 1].oid == WKN_OID_802_11_ADD_KEY);
    send_call(&s, 1); start(&s); blocked(&s); complete(1, WKN_FAILURE); join(&s);
    CHECK(result(&s) == WKN_WPA_NDIS); before = req_count;
    query(&q, 1, 1, 1); invoke(&q); CHECK(result(&q) == WKN_WPA_EARLIER_FAILED && req_count == before);
    e = epoch(); query(&q, 1, e, 1); start(&q); join(&q);
    CHECK(result(&q) == WKN_WPA_NDIS && req_count == before + 1); finish_session();
}
/* A set held behind a pending send whose caller timed out is never given:
 * NDIS never saw it, and the program was told it did not go. */
static void abandoned(void)
{
    CALL s, q; int before, base;
    setup(); base = heap_live; send_mode = 1; send_call(&s, 1); start(&s); blocked(&s);
    before = req_count; query(&q, 1, 1, 1); start(&q); blocked(&q);
    fire(q.timer); join(&q); CHECK(result(&q) == WKN_WPA_TIMED_OUT && req_count == before);
    complete(0, 0); join(&s); CHECK(result(&s) == WKN_WPA_OK);
    CHECK(req_count == before && heap_live == base);
    finish_session();
}
/* The caller's time runs out while its set is held, and the send ahead of
 * it settles before the caller has resumed: the set is still not given. */
static void abandoned_late(void)
{
    CALL s, q; int before;
    void *reference;
    setup(); send_mode = 1; send_call(&s, 1); start(&s); blocked(&s);
    before = req_count; query(&q, 1, 1, 1); start(&q); blocked(&q);
    pthread_mutex_lock(&model);
    reference = timers[q.timer].reference; timers[q.timer].live = 0; timers[q.timer].fired = 1;
    pthread_mutex_unlock(&model);
    pthread_mutex_lock(&model); hold_tokens = 1; pthread_mutex_unlock(&model);
    WkvOnTimeOut(reference);                  /* no event run yet: the caller still blocked */
    complete_only(0, 0); events();            /* the drain done, neither caller resumed */
    CHECK(req_count == before);
    release_tokens(); join(&s); join(&q);
    CHECK(result(&q) == WKN_WPA_TIMED_OUT && result(&s) == WKN_WPA_OK && req_count == before);
    finish_session();
}
/* A set NDIS still holds when its caller's time runs out (the NDIS 6 face's
 * held SSID set, record 0115, section 3.4): its late completion touches no
 * caller's buffer or waiter, frees its record once, and leaves the session's
 * next set, the next session's sets and a replaced session alone. Then the
 * reverse order: the completion lands first and the time-out fires before
 * the caller resumes; the caller takes the answer and frees the record. */
static void late_set(void)
{
    CALL c, n; unsigned char saved[sizeof(c.out)]; int base, before, first;
    void *reference;
    setup(); base = heap_live; request_mode = 1;
    /* timed out, a second set given behind it, the first completes late */
    query(&c, 1, 1, 1); start(&c); blocked(&c); first = npending - 1;
    fire(c.timer); join(&c); CHECK(result(&c) == WKN_WPA_TIMED_OUT && heap_live == base + 1);
    memcpy(saved, c.out, sizeof(saved));
    before = req_count; query(&n, 1, 1, 1); start(&n); blocked(&n); CHECK(req_count == before + 1);
    before = heap_live; complete(first, 0);
    CHECK(!memcmp(saved, c.out, sizeof(saved)) && heap_live == before - 1 && !sems[n.semaphore].signals);
    complete(npending - 1, 0); join(&n); CHECK(result(&n) == WKN_WPA_NDIS && heap_live == base);
    /* timed out, the session closed and another opened on the adapter: the
     * late completion is the old session's and changes nothing in the new */
    query(&c, 1, 1, 1); start(&c); blocked(&c); first = npending - 1;
    fire(c.timer); join(&c); CHECK(result(&c) == WKN_WPA_TIMED_OUT);
    close_handle(1); close_handle(2);
    attach(2, open_session(1, 0, 0), 0); base = heap_live - 1;
    complete(first, WKN_FAILURE); CHECK(heap_live == base);
    before = req_count; query(&n, 1, 1, 1); start(&n); blocked(&n); CHECK(req_count == before + 1);
    complete(npending - 1, 0); join(&n); CHECK(result(&n) == WKN_WPA_NDIS && heap_live == base);
    /* the completion first, the time-out before the caller resumes */
    query(&c, 1, 1, 1); start(&c); blocked(&c);
    pthread_mutex_lock(&model);
    reference = timers[c.timer].reference; timers[c.timer].live = 0; timers[c.timer].fired = 1;
    hold_tokens = 1;
    pthread_mutex_unlock(&model);
    complete_only(npending - 1, 0);
    WkvOnTimeOut(reference); events();
    release_tokens(); join(&c);
    CHECK(result(&c) == WKN_WPA_NDIS && ((WKN_WPA_OID_REPLY *)c.out)->Done == 8 && heap_live == base);
    request_mode = 0; finish_session();
}
/* A set released for giving, then a reset (and a failed one) before the
 * event gives it: answered RESETTING, never given. */
static void reset_before_give(void)
{
    CALL s, q; int before, k; unsigned long failure = WKN_FAILURE;
    for (k = 0; k < 2; ++k) {
        if (!k) setup(); else { CHECK(WkvInit()); bind_adapter(0); attach(2, open_session(1, 1, 0), 0); }
        send_mode = 1; send_call(&s, 1); start(&s); blocked(&s);
        before = req_count; query(&q, 1, 1, 1); start(&q); blocked(&q);
        complete_only(npending - 1, 0);
        proto.Status(binds[nbinds - 1].context, WKN_RESET_START, NULL, 0);
        if (k) proto.Status(binds[nbinds - 1].context, WKN_RESET_END, &failure, 4);
        events(); join(&s); join(&q);
        CHECK(result(&q) == WKN_WPA_RESETTING && req_count == before);
        close_handle(1); close_handle(2); unbind(&binds[nbinds - 1]); clean();
    }
}
/* A session given back to a new binding that a reset began on, or failed
 * on, while it bound: the new binding's reset admission holds for it. */
static void return_in_reset(void)
{
    int k;
    CHECK(WkvInit());
    for (k = 0; k < 2; ++k) {
        CALL c, w; BIND *b; WKV_STATUS st; WKV_STRING name = {5, 6, "radio"};
        unsigned long failure = WKN_FAILURE, e; int before;
        b = bind_adapter(0); attach(2, open_session(1, (unsigned long)(2 * k), 0), 0);
        before = unbind_count; unbind(b); CHECK(unbind_count == before + 1);
        /* The new binding's steps held, a reset begun meanwhile. */
        request_mode = 1; before = bind_count;
        proto.BindAdapter(&st, (void *)3, &name, NULL, NULL); CHECK(st == WKN_PENDING); events();
        proto.Status(binds[nbinds - 1].context, WKN_RESET_START, NULL, 0);
        if (k) proto.Status(binds[nbinds - 1].context, WKN_RESET_END, &failure, 4);
        while (bind_count == before) {
            int i, any = 0;
            for (i = npending - 1; i >= 0; --i) if (pending[i].live) { complete(i, 0); any = 1; break; }
            if (!any) break;
        }
        request_mode = 0; CHECK(bind_count == before + 1 && bind_status == 0);
        wait_call(&w, 2); start(&w); join(&w);
        CHECK(((WKN_WPA_EVENT *)w.out)->State & WKN_WPA_STATE_RETURNED);
        CHECK(((WKN_WPA_EVENT *)w.out)->State & WKN_WPA_STATE_RESET_BEGUN);
        if (k) CHECK(((WKN_WPA_EVENT *)w.out)->State & WKN_WPA_STATE_RESET_FAILED);
        e = epoch(); before = req_count;
        query(&c, 1, e, 0); invoke(&c); CHECK(result(&c) == WKN_WPA_RESETTING && req_count == before);
        close_handle(1); close_handle(2); unbind(&binds[nbinds - 1]); clean();
    }
}
/* What a binding could not tell while it bound is asked again: a current
 * address that failed, an 802.11 answer that was neither yes nor no. */
static void reprobe_test(void)
{
    CALL c; WKN_WPA_LIST_REPLY *r = (void *)c.out; WKN_WPA_ADAPTER *a = (void *)(r + 1);
    CHECK(WkvInit()); fail_current = 1; wireless = 4; bind_adapter(0); CHECK(bind_status == 0);
    list(&c, 8); CHECK(r->Total == 1 && a->Wireless == WKN_WPA_UNKNOWN);
    events(); open_session(1, 0, WKN_WPA_NDIS);
    fail_current = 0; wireless = 1;
    /* List does not wait: it answers what is known and asks again. */
    request_mode = 1; list(&c, 8); CHECK(r->Total == 1 && a->Wireless == WKN_WPA_UNKNOWN);
    events(); complete(npending - 1, 0); complete(npending - 1, 0); request_mode = 0;
    list(&c, 8); CHECK(r->Total == 1 && a->Wireless == WKN_WPA_YES && !memcmp(a->Current, current, 6));
    attach(2, open_session(1, 0, 0), 0); finish_session();
}
/* A start that fails part way gives back what it took. */
static void init_failure(void)
{
    int k;
    for (k = 1; k <= 3; ++k) {
        pid_t pid = fork();
        if (!pid) {
            pool_fail = k; CHECK(!WkvInit()); CHECK(pools_live == 0 && registrations == 0);
            _exit(failures ? 1 : 0);
        }
        { int status; waitpid(pid, &status, 0); CHECK(WIFEXITED(status) && !WEXITSTATUS(status)); }
    }
}
/* An unbind while the binding's own steps are still out: the close waits
 * for them, then the bind is completed as failed and the unbind too. */
static void unbind_early(void)
{
    WKV_STATUS s; WKV_STRING name = {5, 6, "radio"}; BIND *b; int before = bind_count, unbinds = unbind_count;
    CHECK(WkvInit()); request_mode = 1; open_pending = 0;
    proto.BindAdapter(&s, (void *)3, &name, NULL, NULL); CHECK(s == WKN_PENDING); b = &binds[nbinds - 1];
    events(); CHECK(npending == 1 && bind_count == before);
    proto.UnbindAdapter(&s, b->context, (void *)4); CHECK(s == WKN_PENDING); events();
    CHECK(!b->closed && bind_count == before);
    complete(0, 0);
    CHECK(b->closed && bind_count == before + 1 && bind_status != 0 && unbind_count == unbinds + 1);
    request_mode = 0; clean();
}
static void *event_once(void *unused)
{ (void)unused; events(); return NULL; }
static void epoch_purge(void)
{
    CALL s, held, old, fresh; unsigned long e; int before; pthread_t worker;
    setup(); send_mode = 1; send_call(&s, 1); start(&s); blocked(&s);
    before = req_count; query(&held, 1, 1, 1); start(&held); blocked(&held);
    e = epoch(); join(&held); CHECK(result(&held) == WKN_WPA_EPOCH_ENDED && req_count == before);
    complete(0, 0); join(&s);
    send_call(&s, e); start(&s); blocked(&s);
    query(&held, 1, e, 1); start(&held); blocked(&held);
    /* Hold the drain outside the door's lock, after the set was queued.
     * Purging it must remove the old epoch's barrier before drain resumes. */
    complete_only(1, 0);
    pthread_mutex_lock(&model); pause_signal = 1; pthread_mutex_unlock(&model);
    CHECK(!pthread_create(&worker, NULL, event_once, NULL));
    {
        struct timespec t = deadline(); int rc = 0;
        pthread_mutex_lock(&model);
        while (!signal_paused && !rc) rc = pthread_cond_timedwait(&changed, &model, &t);
        CHECK(signal_paused); pthread_mutex_unlock(&model);
    }
    e = epoch(); query(&fresh, 1, e, 0); start(&fresh); blocked(&fresh);
    CHECK(req_count == before + 1);
    pthread_mutex_lock(&model); resume_signal = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&model);
    CHECK(!pthread_join(worker, NULL)); join(&s); join(&held); join(&fresh);
    CHECK(result(&held) == WKN_WPA_EPOCH_ENDED && result(&fresh) == WKN_WPA_NDIS);
    request_mode = 1; query(&old, 1, e, 0); start(&old); blocked(&old);
    e = epoch(); before = req_count; query(&fresh, 1, e, 1); start(&fresh); blocked(&fresh);
    CHECK(req_count == before); complete(2, 0); join(&old);
    CHECK(result(&old) == WKN_WPA_EPOCH_ENDED && req_count == before + 1);
    complete(3, 0); join(&fresh); CHECK(result(&fresh) == WKN_WPA_NDIS); finish_session();
}
static void wait_test(void)
{
    CALL c, other; WKN_WPA_EVENT *e = (void *)c.out; unsigned char frame[60];
    setup(); wait_call(&c, 2); start(&c); blocked(&c);
    CHECK(timers[c.timer].ms == WKN_WPA_WAIT_MS); fire(c.timer); join(&c); CHECK(result(&c) == WKN_WPA_NONE);
    wait_call(&c, 2); start(&c); blocked(&c);
    wait_call(&other, 2); invoke(&other); CHECK(result(&other) == WKN_WPA_NONE);
    memset(frame, 0x45, sizeof(frame)); frame[12] = 0x88; frame[13] = 0x8e;
    CHECK(proto.Receive(binds[0].context, NULL, frame, 14, frame + 14, 46, 46) == 0);
    events(); join(&c); CHECK(result(&c) == 0 && e->Kind == WKN_WPA_EVENT_FRAME && e->Length == 60);
    CHECK(!memcmp(e + 1, frame, 60));
    frame[12] = 8; CHECK(proto.Receive(binds[0].context, NULL, frame, 14, frame + 14, 46, 46) == WKV_NOT_ACCEPTED);
    wait_call(&c, 2); start(&c); blocked(&c); fire(c.timer); join(&c); CHECK(result(&c) == WKN_WPA_NONE);
    frame[12] = 0x88; CHECK(proto.Receive(binds[0].context, NULL, frame, 14, frame + 14, 20, 46) == 0);
    wait_call(&c, 2); start(&c); join(&c); CHECK(e->Kind == WKN_WPA_EVENT_STATE && e->LostFrames == 1);
    wait_call(&c, 2); start(&c); blocked(&c);
    proto.Status(binds[0].context, WKN_MEDIA_CONNECT, NULL, 0);
    proto.Status(binds[0].context, WKN_MEDIA_CONNECT, NULL, 0);
    events(); join(&c);
    CHECK(e->Kind == WKN_WPA_EVENT_STATE && (e->State & WKN_WPA_STATE_CONNECTED)); finish_session();
}
static void reset_test(void)
{
    CALL c; WKN_WPA_EVENT *ev = (void *)c.out; unsigned long success = 0, failure = WKN_FAILURE, e; int before;
    setup(); proto.Status(binds[0].context, WKN_RESET_START, NULL, 0);
    query(&c, 1, 1, 0); invoke(&c); CHECK(result(&c) == WKN_WPA_RESETTING);
    proto.Status(binds[0].context, WKN_RESET_END, &success, 4);
    e = epoch(); before = req_count; query(&c, 1, e, 0); start(&c); join(&c);
    CHECK(result(&c) == WKN_WPA_NDIS && req_count == before + 1);
    wait_call(&c, 2); start(&c); join(&c);
    CHECK((ev->State & (WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_RESET_ENDED)) ==
          (WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_RESET_ENDED));
    proto.Status(binds[0].context, WKN_RESET_START, NULL, 0);
    proto.Status(binds[0].context, WKN_RESET_END, &failure, 4);
    query(&c, 1, e, 0); invoke(&c); CHECK(result(&c) == WKN_WPA_RESETTING);
    close_handle(1); close_handle(2); open_session(1, 0, WKN_WPA_RESETTING);
    unbind(&binds[0]); bind_adapter(0); open_session(1, 1, 0); finish_session();
}
static void close_work(void)
{
    CALL w, q, s; unsigned char qo[sizeof(q.out)], so[sizeof(s.out)]; unsigned long token;
    setup(); request_mode = send_mode = 1;
    wait_call(&w, 2); start(&w); blocked(&w);
    query(&q, 1, 1, 0); start(&q); blocked(&q);
    send_call(&s, 1); start(&s); blocked(&s);
    close_handle(1); join(&w); join(&q); join(&s);
    CHECK(result(&w) == WKN_WPA_ENDED && result(&q) == WKN_WPA_ENDED && result(&s) == WKN_WPA_ENDED);
    memcpy(qo, q.out, sizeof(qo)); memcpy(so, s.out, sizeof(so));
    token = open_session(1, 0, 0); CHECK(token > 1); close_handle(2); attach(2, token, 0);
    complete(0, 0); complete(1, 0);
    CHECK(!memcmp(qo, q.out, sizeof(qo)) && !memcmp(so, s.out, sizeof(so)));
    wait_call(&w, 2); start(&w); blocked(&w); close_handle(2); join(&w); CHECK(result(&w) == WKN_WPA_ENDED);
    request_mode = 0; query(&q, 1, 1, 0); start(&q); join(&q); CHECK(result(&q) == WKN_WPA_NDIS);
    finish_session();
}
static void unbind_work(void)
{
    int k;
    CHECK(WkvInit());
    for (k = 0; k < 2; ++k) {
        CALL q, s, w, probe; BIND *b; int first, before; unsigned long number, e;
        request_mode = send_mode = 0; b = bind_adapter(0); number = (unsigned long)(2 * k);
        attach(2, open_session(1, number, 0), 0);
        request_mode = send_mode = 1; first = npending;
        query(&q, 1, 1, 0); start(&q); blocked(&q); send_call(&s, 1); start(&s); blocked(&s);
        close_pending = k; before = close_count; unbind(b); CHECK(close_count == before);
        wait_call(&w, 2); start(&w); join(&w);
        CHECK((((WKN_WPA_EVENT *)w.out)->State & (WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN)) ==
              (WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN));
        e = epoch();
        query(&probe, 1, e, 0); invoke(&probe); CHECK(result(&probe) == WKN_WPA_WITHDRAWN);
        complete(first, 0); join(&q); CHECK(close_count == before);
        CHECK(result(&q) == WKN_WPA_EPOCH_ENDED);
        complete(first + 1, 0); join(&s); CHECK(close_count == before + 1);
        if (k) { CHECK(unbind_count == k); proto.CloseAdapterComplete(b->context, 0); events(); }
        CHECK(unbind_count == k + 1 && unbind_status == 0);
        request_mode = send_mode = 0; close_pending = 0; bind_adapter(0);
        wait_call(&w, 2); start(&w); join(&w); CHECK(((WKN_WPA_EVENT *)w.out)->State & WKN_WPA_STATE_RETURNED);
        e = epoch(); before = req_count; query(&probe, 1, e, 0); start(&probe); join(&probe);
        CHECK(result(&probe) == WKN_WPA_NDIS && req_count == before + 1); finish_session();
    }
}
static int background_stop;
static void *event_worker(void *unused)
{
    (void)unused;
    for (;;) {
        int stop;
        pthread_mutex_lock(&model);
        while (!due && !background_stop) pthread_cond_wait(&changed, &model);
        stop = background_stop; pthread_mutex_unlock(&model);
        if (stop) return NULL;
        events();
    }
}
static void deserialized(void)
{
    pthread_t worker; CALL q, s; int i;
    CHECK(WkvInit()); request_mode = 2; bind_adapter(0); CHECK(bind_status == 0);
    attach(2, open_session(1, 0, 0), 0); send_mode = 2;
    CHECK(!pthread_create(&worker, NULL, event_worker, NULL));
    for (i = 0; i < 20; ++i) {
        query(&q, 1, 1, i & 1); start(&q); join(&q); CHECK(result(&q) == WKN_WPA_NDIS);
        send_call(&s, 1); start(&s); join(&s); CHECK(result(&s) == WKN_WPA_OK && sent_length == 60);
        CHECK(!memcmp(sent, s.in + sizeof(WKN_WPA_SEND_REQUEST), 60));
    }
    pthread_mutex_lock(&model); background_stop = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&model);
    CHECK(!pthread_join(worker, NULL)); finish_session();
}
static void list_order(void)
{
    CALL c; WKN_WPA_LIST_REPLY *r = (void *)c.out; WKN_WPA_ADAPTER *a = (void *)(r + 1); int i;
    CHECK(WkvInit());
    for (i = 0; i < 3; ++i) { permanent[5] = (unsigned char)i; bind_adapter(i & 1); }
    /* Reusing the first slot makes slot order differ from number order. */
    unbind(&binds[0]); permanent[5] = 9; bind_adapter(0);
    list(&c, 8); CHECK(r->Total == 3 && r->Count == 3);
    CHECK(a[0].Number == 1 && a[1].Number == 2 && a[2].Number == 3);
    list(&c, 1); CHECK(r->Total == 3 && r->Count == 1 && a[0].Number == 1);
    CHECK(c.returned == sizeof(*r) + sizeof(*a)); clean();
}

#ifdef WKNWPA_TRACE
static void bind_trace(void)
{
    static const char expected[] =
        "WKNWPAT: register status=00000000\n"
        "WKNWPAT: bind slot=00000000\n"
        "WKNWPAT: open slot=00000000 status=00000103\n"
        "WKNWPAT: open-complete slot=00000000 status=00000000\n"
        "WKNWPAT: step slot=00000000 step=00000000 oid=01010101 status=00000000 bytes=00000006\n"
        "WKNWPAT: step slot=00000000 step=00000001 oid=0d010101 status=c0010011 bytes=00000000\n"
        "WKNWPAT: step slot=00000000 step=00000002 oid=0d010102 status=00000000 bytes=00000024\n"
        "WKNWPAT: step slot=00000000 step=00000003 oid=01010102 status=00000000 bytes=00000006\n"
        "WKNWPAT: step slot=00000000 step=00000004 oid=0001010d status=00000000 bytes=0000000c\n"
        "WKNWPAT: step slot=00000000 step=00000005 oid=00010105 status=00000000 bytes=00000004\n"
        "WKNWPAT: step slot=00000000 step=00000006 oid=0001010f status=00000000 bytes=00000004\n"
        "WKNWPAT: step slot=00000000 step=00000007 oid=0001010e status=00000000 bytes=00000004\n"
        "WKNWPAT: B_LIVE slot=00000000 adapter=00000000\n"
        "WKNWPAT: complete-bind slot=00000000 status=00000000\n"
        "WKNWPAT: list result=00000000 count=00000001 total=00000001\n"
        "WKNWPAT: unbind slot=00000000\n"
        "WKNWPAT: bind slot=00000000\n"
        "WKNWPAT: open slot=00000000 status=00000000\n"
        "WKNWPAT: step slot=00000000 step=00000000 oid=01010101 status=00000000 bytes=00000006\n"
        "WKNWPAT: step slot=00000000 step=00000001 oid=0d010101 status=00000000 bytes=00000006\n"
        "WKNWPAT: step slot=00000000 step=00000003 oid=01010102 status=00000000 bytes=00000006\n"
        "WKNWPAT: step slot=00000000 step=00000004 oid=0001010d status=00000000 bytes=0000000c\n"
        "WKNWPAT: step slot=00000000 step=00000005 oid=00010105 status=00000000 bytes=00000004\n"
        "WKNWPAT: step slot=00000000 step=00000006 oid=0001010f status=c00000bb bytes=00000000\n"
        "WKNWPAT: S_FAIL slot=00000000 step=00000006 status=c00000bb\n"
        "WKNWPAT: complete-bind slot=00000000 status=c00000bb\n"
        "WKNWPAT: list result=00000000 count=00000000 total=00000000\n";
    CALL c;
    BIND *b;

    capture_trace = 1;
    CHECK(WkvInit());
    wireless = 5;
    b = bind_adapter(1);
    CHECK(bind_status == WKN_SUCCESS);
    list(&c, 8);
    unbind(b);
    wireless = 1;
    refuse_set = OID_GEN_CURRENT_LOOKAHEAD;
    bind_adapter(0);
    CHECK(bind_status == WKN_NOT_SUPPORTED);
    list(&c, 8);
    capture_trace = 0;
    CHECK(!strcmp(trace_output, expected));
    clean();
}
#endif

typedef struct { const char *name; void (*run)(void); } SCENARIO;
static const SCENARIO scenarios[] = {
#ifdef WKNWPA_TRACE
    {"bind-trace", bind_trace},
#endif
    {"register", register_test}, {"bind-wireless", bind_wireless}, {"bind-not-wireless", bind_not_wireless},
    {"bind-lookahead", bind_lookahead},
    {"open-attach", open_attach}, {"query-set-at-once-pending-inside", request_modes},
    {"timeout-detached", timeout_detached}, {"fence", fence}, {"epoch-purge", epoch_purge},
    {"wait", wait_test}, {"reset", reset_test}, {"close-with-work-out", close_work},
    {"unbind-with-work-out", unbind_work}, {"deserialized", deserialized}, {"list-order", list_order},
    {"abandoned-held-set", abandoned}, {"unbind-during-bind", unbind_early},
    {"abandoned-before-resume", abandoned_late}, {"late-set-completion", late_set},
    {"reset-before-give", reset_before_give},
    {"init-failure", init_failure}, {"return-in-reset", return_in_reset}, {"reprobe", reprobe_test}
};
int main(void)
{
    unsigned i; int total = 0, failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); ++i) {
        int fd[2], status, counts[2] = {0, 1}; pid_t pid;
        if (pipe(fd)) return 1;
        pid = fork();
        if (!pid) {
            close(fd[0]); alarm(12); scenarios[i].run(); counts[0] = checks; counts[1] = failures;
            if (write(fd[1], counts, sizeof(counts)) != (ssize_t)sizeof(counts)) _exit(1);
            _exit(failures ? 1 : 0);
        }
        close(fd[1]);
        if (pid < 0) return 1;
        if (read(fd[0], counts, sizeof(counts)) != (ssize_t)sizeof(counts)) { counts[0] = 1; counts[1] = 1; }
        close(fd[0]); waitpid(pid, &status, 0);
        if ((!WIFEXITED(status) || WEXITSTATUS(status)) && !counts[1]) ++counts[1];
        printf("%s: %s\n", scenarios[i].name, counts[1] ? "FAIL" : "PASS");
        total += counts[0]; failed += counts[1];
    }
    printf("wknwpav_test: %d checks, %d failures\n", total, failed);
    return failed ? 1 : 0;
}
