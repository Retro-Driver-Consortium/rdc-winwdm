/* WKNDIS95.SYS, the translator for Windows 95 (design record 0030, sections
 * 3.5 to 3.9; questions 266 to 271); see wkn95.h.
 *
 * One instance per device node WKNDIS.SYS reports (one per ready adapter):
 * its initialization finds WKNDIS.SYS by WINWDM's descriptor, finds which
 * node NDIS.VXD initializes it for, and claims exactly that node's adapter.
 * Its handlers pass the system's sends, requests and resets to the host;
 * the host's callbacks, which come from WINWDM's side, only queue what they
 * bring and set the instance's NDIS timer, whose function, run by the
 * system's NDIS as it runs a miniport's timers, gives the system its
 * completions, frames and statuses (question 268). Sends are completed to
 * the system in the order it gave them, as NDIS 3.1 requires of a
 * serialized miniport.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn95.h"

#define W95_SENDS 64                     /* sends given to the host and not yet completed to the system */
#define W95_FRAMES 16                    /* received frames waiting for the timer */
#define W95_STATUSES 8
#define W95_STATUS_BYTES 64
#define W95_EVENTS (W95_SENDS + W95_FRAMES + W95_STATUSES + 8)
#define W95_FRAME_MAX 1536               /* as the host's (wkndis.h, WKN_FRAME_MAX) */
#define W95_HEADER 14                    /* an Ethernet header */
#define W95_PIECES 32
#define DDB_REFERENCE_DATA 0x2C          /* VxD_Desc_Block's DDB_Reference_Data (kernel/vxd_loader.c) */

enum { EV_SEND = 1, EV_REQUEST, EV_RESET, EV_RECEIVE, EV_STATUS };
enum { SEND_FREE, SEND_GIVEN, SEND_DONE };

typedef struct {
    unsigned char Kind;
    unsigned Index;
    W95STATUS Status;
    unsigned long Done, Needed;
} W95EVENT;

typedef struct {
    WKN_PACKET *Packet;
    unsigned char State;
    W95STATUS Status;
} W95SEND;

typedef struct {
    W95HANDLE Handle;                    /* the system's miniport block */
    const WKN_HOST_INTERFACE *Host;
    void *Adapter;                       /* the host's handle of the claimed adapter */
    int Instance;
    WKN_CLIENT Client;
    WKN_MINIPORT_TIMER Timer;
    int TimerArmed;
    int TimerRunning;                    /* its function between entry and return */
    int Halted;                          /* a firing after the halt returns at once */
    volatile int Withdrawn;
    /* Sends, oldest first: a ring of SendCount from SendHead. */
    W95SEND Send[W95_SENDS];
    unsigned SendHead, SendCount;
    int Starved;                         /* a send refused for want of room: tell the system when there is */
    /* The one request NDIS gives a serialized miniport at a time. */
    int RequestPending, RequestSet;
    unsigned long RequestOid;
    void *RequestBuffer;
    unsigned long *RequestDone, *RequestNeeded;
    unsigned RequestGeneration;
    int ResetPending;
    /* What the host's callbacks brought, for the timer. */
    W95EVENT Event[W95_EVENTS];
    unsigned EventHead, EventCount;
    int StatusDone;
    unsigned Dropped;
    unsigned char FrameBusy[W95_FRAMES];
    unsigned FrameLength[W95_FRAMES];
    unsigned char Frame[W95_FRAMES][W95_FRAME_MAX];
    unsigned char StatusBusy[W95_STATUSES];
    unsigned StatusLength[W95_STATUSES];
    unsigned char StatusData[W95_STATUSES][W95_STATUS_BYTES];
} W95A;

/* NDIS 3.0's characteristics are 0x3C bytes on x86 (ndispure.h). */
typedef char w95CharsSize[sizeof(void *) != 4 || sizeof(W95CHARS) == WKN_CHARS30_SIZE ? 1 : -1];

static W95HANDLE wrapper;
static int nextInstance;
static unsigned nextCookie;

static void zero(void *p, unsigned long n) { unsigned char *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, unsigned long n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; }

/* ------------------------------------------------------------ the pure parts */

static int hexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int Wkn95NodeAddress(const char *id, unsigned char address[6])
{
    static const char prefix[] = "WKNDIS\\ADAPTER\\";
    unsigned i;
    unsigned char out[6];
    for (i = 0; prefix[i]; ++i) {
        char c = id[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != prefix[i]) return 0;
    }
    id += i;
    for (i = 0; i < 6; ++i) {
        int h = hexValue(id[2 * i]), l = h < 0 ? -1 : hexValue(id[2 * i + 1]);
        if (h < 0 || l < 0) return 0;
        out[i] = (unsigned char)(h * 16 + l);
    }
    if (id[12]) return 0;
    copy(address, out, 6);
    return 1;
}

unsigned long Wkn95MacOptions(unsigned long fromMiniport)
{
    return (fromMiniport & W95_MAC_OPTIONS_31) | W95_MAC_OPTIONS_OURS;
}

W95STATUS Wkn95Status(unsigned long host)
{
    return host == WKN_ADAPTER_REMOVED ? WKN_FAILURE : (W95STATUS)host;
}

/* ------------------------------------------------------------ what the host's callbacks queue */

/* Queues an event and sets the timer if it is not set; the caller holds
 * nothing. FALSE when there is no room (never, by W95_EVENTS, but checked). */
static int post(W95A *a, unsigned char kind, unsigned index, W95STATUS status, unsigned long done, unsigned long needed)
{
    unsigned long flags = Wkn95Lock();
    int arm = 0, ok = 0;
    if (a->EventCount < W95_EVENTS) {
        W95EVENT *e = &a->Event[(a->EventHead + a->EventCount) % W95_EVENTS];
        e->Kind = kind;
        e->Index = index;
        e->Status = status;
        e->Done = done;
        e->Needed = needed;
        ++a->EventCount;
        ok = 1;
    }
    if (!a->TimerArmed) arm = a->TimerArmed = 1;
    Wkn95Unlock(flags);
    if (arm) NdisSetTimer((WKN_NDIS_TIMER *)&a->Timer, 0);
    return ok;
}

static void clReceive(void *context, const unsigned char *frame, unsigned length)
{
    W95A *a = context;
    unsigned i;
    unsigned long flags;
    if (length < W95_HEADER || length > W95_FRAME_MAX) return;
    flags = Wkn95Lock();
    for (i = 0; i < W95_FRAMES && a->FrameBusy[i]; ++i) ;
    if (i < W95_FRAMES) a->FrameBusy[i] = 1;
    else ++a->Dropped;
    Wkn95Unlock(flags);
    if (i == W95_FRAMES) return;         /* the timer is behind: the frame is lost, as on a busy wire */
    copy(a->Frame[i], frame, length);
    a->FrameLength[i] = length;
    if (!post(a, EV_RECEIVE, i, 0, 0, 0)) a->FrameBusy[i] = 0;
}

static void clStatus(void *context, unsigned long status, const void *buffer, unsigned length)
{
    W95A *a = context;
    unsigned i;
    unsigned long flags;
    /* Windows 95's NDIS is 3.1: no media connect or disconnect (question 210). */
    if (!WkNdisPassStatus(status, 3, 10)) return;
    if (length > W95_STATUS_BYTES) length = W95_STATUS_BYTES;
    flags = Wkn95Lock();
    for (i = 0; i < W95_STATUSES && a->StatusBusy[i]; ++i) ;
    if (i < W95_STATUSES) a->StatusBusy[i] = 1;
    Wkn95Unlock(flags);
    if (i == W95_STATUSES) return;
    if (length) copy(a->StatusData[i], buffer, length);
    a->StatusLength[i] = length;
    if (!post(a, EV_STATUS, i, status, 0, 0)) a->StatusBusy[i] = 0;
}

static void clStatusComplete(void *context)
{
    W95A *a = context;
    unsigned long flags = Wkn95Lock();
    int arm = 0;
    a->StatusDone = 1;
    if (!a->TimerArmed) arm = a->TimerArmed = 1;
    Wkn95Unlock(flags);
    if (arm) NdisSetTimer((WKN_NDIS_TIMER *)&a->Timer, 0);
}

static void clSendDone(void *context, void *cookie, unsigned long status)
{
    post(context, EV_SEND, (unsigned)(unsigned long)cookie - 1, Wkn95Status(status), 0, 0);
}

/* The host has written a query's answer into the system's buffer when this
 * comes (wkndisif.h). */
static void clRequestDone(void *context, void *cookie, unsigned long status, unsigned long done, unsigned long needed)
{
    post(context, EV_REQUEST, (unsigned)(unsigned long)cookie, Wkn95Status(status), done, needed);
}

static void clResetDone(void *context, unsigned long status)
{
    post(context, EV_RESET, 0, Wkn95Status(status), 0, 0);
}

/* The adapter is withdrawn; its node's removal, which halts this instance,
 * follows. Every send and request given has had its completion before this
 * (wkndisif.h). */
static void clWithdrawn(void *context)
{
    ((W95A *)context)->Withdrawn = 1;
}

/* Never comes: a Windows 95 instance's claim is exact (question 212). */
static void clReturned(void *context, void *adapter)
{
    (void)context; (void)adapter;
}

/* ------------------------------------------------------------ the timer: what the system is given */

static void completeSendsInOrder(W95A *a)
{
    for (;;) {
        W95SEND *s;
        WKN_PACKET *p;
        W95STATUS status;
        unsigned long flags = Wkn95Lock();
        s = &a->Send[a->SendHead];
        if (!a->SendCount || s->State != SEND_DONE) { Wkn95Unlock(flags); return; }
        p = s->Packet;
        status = s->Status;
        s->State = SEND_FREE;
        s->Packet = 0;
        a->SendHead = (a->SendHead + 1) % W95_SENDS;
        --a->SendCount;
        Wkn95Unlock(flags);
        NdisMSendComplete(a->Handle, p, status);
    }
}

static void finishRequest(W95A *a, W95STATUS status, unsigned long done, unsigned long needed)
{
    a->RequestPending = 0;
    *a->RequestDone = done;
    *a->RequestNeeded = needed;
    if (!a->RequestSet && status == WKN_SUCCESS && a->RequestOid == W95_OID_MAC_OPTIONS && done >= 4) {
        unsigned long v;
        copy(&v, a->RequestBuffer, 4);
        v = Wkn95MacOptions(v);
        copy(a->RequestBuffer, &v, 4);
    }
    if (a->RequestSet) NdisMSetInformationComplete(a->Handle, status);
    else NdisMQueryInformationComplete(a->Handle, status);
}

/* Takes what the host's callbacks queued, in order, and gives it to the
 * system's NDIS. The timer's pass (timer set) stops giving anything once the
 * halt has run, also when the halt came from inside one of its own calls
 * into the system: the halt's own pass has then given the rest, and the
 * system's block may be gone when the halt returns. */
static void drain(W95A *a, int timer)
{
    int received = 0;
    void *filter;
    for (;;) {
        W95EVENT e;
        int statusDone = 0, resources = 0;
        unsigned long flags;
        if (timer && a->Halted) return;
        flags = Wkn95Lock();
        if (!a->EventCount) {
            statusDone = a->StatusDone;
            a->StatusDone = 0;
            if (a->Starved && a->SendCount < W95_SENDS) { a->Starved = 0; resources = 1; }
            Wkn95Unlock(flags);
            if (timer && a->Halted) return;
            if (received && (filter = ((WKN_MINIPORT_BLOCK *)a->Handle)->EthDB) != 0)
                EthFilterDprIndicateReceiveComplete(filter);
            if (timer && a->Halted) return;
            if (statusDone) NdisMIndicateStatusComplete(a->Handle);
            if (timer && a->Halted) return;
            if (resources) NdisMSendResourcesAvailable(a->Handle);
            return;
        }
        e = a->Event[a->EventHead];
        a->EventHead = (a->EventHead + 1) % W95_EVENTS;
        --a->EventCount;
        if (e.Kind == EV_SEND && e.Index < W95_SENDS && a->Send[e.Index].State == SEND_GIVEN) {
            a->Send[e.Index].State = SEND_DONE;
            a->Send[e.Index].Status = e.Status;
        }
        Wkn95Unlock(flags);
        switch (e.Kind) {
        case EV_SEND:
            completeSendsInOrder(a);
            break;
        case EV_REQUEST:
            if (a->RequestPending && e.Index == a->RequestGeneration) finishRequest(a, e.Status, e.Done, e.Needed);
            break;
        case EV_RESET:
            if (a->ResetPending) {
                a->ResetPending = 0;
                /* The host gave the miniport its addressing settings again
                 * itself (record 0030, section 3.4b): nothing for the system. */
                NdisMResetComplete(a->Handle, e.Status, 0);
            }
            break;
        case EV_RECEIVE:
            /* NdisMEthIndicateReceive, as the NT 3.5 DDK's macro has it: the
             * filter library's indication with the block's EthDB (D8h,
             * wkndisabi.h); the whole frame is the look-ahead. */
            filter = ((WKN_MINIPORT_BLOCK *)a->Handle)->EthDB;
            if (filter) {
                unsigned n = a->FrameLength[e.Index];
                EthFilterDprIndicateReceive(filter, (W95HANDLE)(unsigned long)(e.Index + 1), (char *)a->Frame[e.Index],
                    a->Frame[e.Index], W95_HEADER, a->Frame[e.Index] + W95_HEADER, n - W95_HEADER, n - W95_HEADER);
                received = 1;
            }
            flags = Wkn95Lock();
            a->FrameBusy[e.Index] = 0;
            Wkn95Unlock(flags);
            break;
        case EV_STATUS:
            NdisMIndicateStatus(a->Handle, e.Status, a->StatusLength[e.Index] ? a->StatusData[e.Index] : 0,
                a->StatusLength[e.Index]);
            flags = Wkn95Lock();
            a->StatusBusy[e.Index] = 0;
            Wkn95Unlock(flags);
            break;
        default:
            break;
        }
    }
}

static void W95API timerFunction(void *system1, void *context, void *system2, void *system3)
{
    W95A *a = context;
    unsigned long flags = Wkn95Lock();
    int halted;
    (void)system1; (void)system2; (void)system3;
    a->TimerArmed = 0;                   /* what is queued from here on sets it again */
    halted = a->Halted;
    if (!halted) a->TimerRunning = 1;
    Wkn95Unlock(flags);
    if (halted) return;                  /* a firing the halt's cancel did not stop: its record kept, nothing given */
    drain(a, 1);
    flags = Wkn95Lock();
    a->TimerRunning = 0;
    Wkn95Unlock(flags);
}

/* ------------------------------------------------------------ finding the host and the node */

static const WKN_HOST_INTERFACE *findHost(void)
{
    const unsigned char *ddb;
    const WKN_ANCHOR *anchor;
    /* Get_DDB is a service of VMM 4.0 (kernel/vxd_plat.asm). */
    if (Wkn95VmmVersion() < 0x400) return 0;
    ddb = Wkn95GetDdb("WDMKIT  ");
    if (!ddb) return 0;
    copy((void *)&anchor, ddb + DDB_REFERENCE_DATA, sizeof(anchor));
    if (!anchor || anchor->Signature != WKN_SIGNATURE || anchor->Version != WKN_VERSION || !anchor->Table) return 0;
    /* A host without Find cannot name a node's adapter. */
    if (anchor->Table->Size < (unsigned long)((const char *)&anchor->Table->Find - (const char *)anchor->Table) + sizeof(void *))
        return 0;
    return anchor->Table;
}

static int sameText(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

/* Whether a node's key (software or hardware) holds the instance's mark. */
static int marked(W95DEVNODE dn, const char *mark)
{
    char value[32];
    unsigned long n, branch;
    for (branch = 0; branch < 2; ++branch) {
        n = sizeof(value) - 1;
        if (Wkn95CmReadValue(dn, 0, "WkNdisNode", W95_REG_SZ, value, &n,
                branch ? W95_REGISTRY_HARDWARE : W95_REGISTRY_SOFTWARE) == W95_CR_SUCCESS && n < sizeof(value)) {
            value[n] = 0;
            if (sameText(value, mark)) return 1;
        }
    }
    return 0;
}

/* The WKNDIS\ADAPTER nodes of CONFIGMG's tree whose key holds the mark:
 * their number, the address of the last in *address. */
static unsigned walk(const char *mark, unsigned char address[6])
{
    W95DEVNODE dn, next;
    unsigned matches = 0, visits = 0;
    char id[200];
    if (Wkn95CmLocate(&dn, 0, 0) != W95_CR_SUCCESS) return 0;
    for (;;) {
        unsigned char at[6];
        zero(id, sizeof(id));
        if (Wkn95CmDeviceId(dn, id, sizeof(id) - 1, 0) == W95_CR_SUCCESS && Wkn95NodeAddress(id, at) && marked(dn, mark)) {
            ++matches;
            copy(address, at, 6);
        }
        if (++visits > 4096) return 0;   /* a tree that never ends: nothing trusted */
        if (Wkn95CmChild(&next, dn, 0) == W95_CR_SUCCESS) { dn = next; continue; }
        for (;;) {
            if (Wkn95CmSibling(&next, dn, 0) == W95_CR_SUCCESS) { dn = next; break; }
            if (Wkn95CmParent(&next, dn, 0) != W95_CR_SUCCESS) return matches;
            dn = next;
        }
    }
}

static void writeMark(W95HANDLE configuration, const char *mark, W95STATUS *status)
{
    static const unsigned short keyword[] = { 'W','k','N','d','i','s','N','o','d','e',0 };
    unsigned short wide[32];
    W95STRING k;
    W95PARAMETER v;
    unsigned i;
    for (i = 0; mark[i] && i < 31; ++i) wide[i] = (unsigned char)mark[i];
    wide[i] = 0;
    k.Length = (unsigned short)(sizeof(keyword) - 2);
    k.MaximumLength = (unsigned short)sizeof(keyword);
    k.Buffer = (void *)keyword;
    zero(&v, sizeof(v));
    v.ParameterType = W95_PARAMETER_STRING;
    v.ParameterData.StringData.Length = (unsigned short)(i * 2);
    v.ParameterData.StringData.MaximumLength = (unsigned short)(i * 2 + 2);
    v.ParameterData.StringData.Buffer = wide;
    NdisWriteConfiguration(status, configuration, &k, &v);
}

/* Which node the system initializes this instance for (question 267): a
 * mark of the instance's own written into its configuration, which NDIS.VXD
 * keeps in that node's key, then found among the WKNDIS\ADAPTER nodes; the
 * node's id gives the address. 1 when exactly one node holds the mark. */
static int nodeOf(W95A *a, W95HANDLE wrapperContext, unsigned char address[6])
{
    static const char hex[] = "0123456789ABCDEF";
    char mark[24];
    unsigned long v = (unsigned long)a ^ ((unsigned long)++nextCookie << 20);
    W95HANDLE configuration = 0;
    W95STATUS s = WKN_FAILURE;
    unsigned i, found = 0;
    copy(mark, "WKN95-", 6);
    for (i = 0; i < 8; ++i) mark[6 + i] = hex[(v >> (28 - 4 * i)) & 15];
    mark[14] = '-';
    for (i = 0; i < 4; ++i) mark[15 + i] = hex[(nextCookie >> (12 - 4 * i)) & 15];
    mark[19] = 0;
    NdisOpenConfiguration(&s, &configuration, wrapperContext);
    if (s != WKN_SUCCESS) return 0;
    writeMark(configuration, mark, &s);
    if (s == WKN_SUCCESS) found = walk(mark, address);
    writeMark(configuration, "", &s);    /* no mark left for another boot to find */
    NdisCloseConfiguration(configuration);
    return found == 1;
}

/* ------------------------------------------------------------ the miniport's handlers */

static W95STATUS W95API mpInitialize(W95STATUS *openError, unsigned *selected, int *media, unsigned count,
    W95HANDLE handle, W95HANDLE wrapperContext)
{
    W95A *a;
    unsigned i, number = 0;
    unsigned char address[6];
    unsigned long reason = 0, s;
    const WKN_HOST_INTERFACE *host;
    *openError = 0;
    for (i = 0; i < count && media[i] != 0; ++i) ;   /* NdisMedium802_3 */
    if (i == count) return W95_UNSUPPORTED_MEDIA;
    *selected = i;
    host = findHost();
    if (!host) {
        NdisWriteErrorLogEntry(handle, W95_ERROR_DRIVER_FAILURE, 1, 1UL);
        return WKN_FAILURE;
    }
    if (NdisAllocateMemory((void **)&a, sizeof(*a), 0, 0xFFFFFFFFUL, -1L) != WKN_SUCCESS) return WKN_RESOURCES;
    zero(a, sizeof(*a));
    a->Handle = handle;
    a->Host = host;
    a->Instance = ++nextInstance;
    a->Client.Context = a;
    a->Client.Receive = clReceive;
    a->Client.Status = clStatus;
    a->Client.StatusComplete = clStatusComplete;
    a->Client.SendDone = clSendDone;
    a->Client.RequestDone = clRequestDone;
    a->Client.ResetDone = clResetDone;
    a->Client.Withdrawn = clWithdrawn;
    a->Client.Returned = clReturned;
    NdisMSetAttributes(handle, a, 0, 0);  /* not a bus master; NdisInterfaceInternal */
    /* The timer before the claim: the host's callbacks set it from then on. */
    NdisMInitializeTimer(&a->Timer, handle, (void *)timerFunction, a);
    if (!nodeOf(a, wrapperContext, address)) reason = 2;
    else if (host->Find(address, &number) != WKN_SUCCESS) reason = 3;
    else if ((s = host->Claim(a->Instance, 1, number, 1, &a->Client, &a->Adapter)) != WKN_SUCCESS) reason = 4;
    if (reason) {
        /* A failed claim may still hold the instance's record in the host
         * (wkndis.c, hostClaim): given back, so that failures cannot use up
         * the host's instances. */
        if (reason == 4) host->Release(a->Instance);
        NdisWriteErrorLogEntry(handle, W95_ERROR_ADAPTER_NOT_FOUND, 1, reason);
        NdisFreeMemory(a, sizeof(*a), 0);
        return WKN_ADAPTER_NOT_FOUND;
    }
    return WKN_SUCCESS;
}

static void W95API mpHalt(void *context)
{
    W95A *a = context;
    W95BOOL cancelled = 0;
    unsigned long flags;
    int keep;
    /* No callback after this; the completions of what is still in the
     * host are dropped there and given to the system here, failed
     * (question 270). */
    a->Host->Release(a->Instance);
    flags = Wkn95Lock();
    a->Halted = 1;
    Wkn95Unlock(flags);
    NdisMCancelTimer(&a->Timer, &cancelled);
    /* The timer's function running now (whatever the cancel stopped, a
     * firing set again meanwhile among it), or a firing set that the cancel
     * did not stop, still reaches the record: it is then kept, not freed,
     * as the NT translators keep theirs (record 0030, sections 3.7 and
     * 3.7a; question 285). None running, and the firing set stopped or
     * none set: freed. */
    flags = Wkn95Lock();
    keep = a->TimerRunning || (!cancelled && a->TimerArmed);
    Wkn95Unlock(flags);
    drain(a, 0);
    flags = Wkn95Lock();
    {
        unsigned i;
        for (i = 0; i < a->SendCount; ++i) {
            W95SEND *s = &a->Send[(a->SendHead + i) % W95_SENDS];
            if (s->State == SEND_GIVEN) { s->State = SEND_DONE; s->Status = WKN_FAILURE; }
        }
    }
    Wkn95Unlock(flags);
    completeSendsInOrder(a);
    if (a->RequestPending) finishRequest(a, WKN_FAILURE, 0, 0);
    if (a->ResetPending) { a->ResetPending = 0; NdisMResetComplete(a->Handle, WKN_FAILURE, 0); }
    if (!keep) NdisFreeMemory(a, sizeof(*a), 0);
}

static W95STATUS W95API mpSend(void *context, WKN_PACKET *packet, unsigned flags)
{
    W95A *a = context;
    WKN_PIECE piece[W95_PIECES];
    unsigned n = 0, index, length;
    void *buffer;
    unsigned long lock, s;
    (void)flags;
    if (a->Withdrawn) return WKN_FAILURE;
    for (buffer = packet->Private.Head; buffer; buffer = *(void **)buffer) {   /* NdisGetNextBuffer: Next first */
        void *va;
        if (n == W95_PIECES) return WKN_FAILURE;
        NdisQueryBuffer(buffer, &va, &length);
        piece[n].Data = va;
        piece[n].Length = length;
        ++n;
    }
    lock = Wkn95Lock();
    if (a->SendCount == W95_SENDS) {
        a->Starved = 1;
        Wkn95Unlock(lock);
        return WKN_RESOURCES;            /* given again once a send completes */
    }
    index = (a->SendHead + a->SendCount) % W95_SENDS;
    a->Send[index].Packet = packet;
    a->Send[index].State = SEND_GIVEN;
    ++a->SendCount;
    Wkn95Unlock(lock);
    s = a->Host->Send(a->Adapter, piece, n, (void *)(unsigned long)(index + 1));
    if (s == WKN_PENDING) return WKN_PENDING;
    /* Refused at once: the send is taken back; it was the last given, and
     * the system gives a serialized miniport one send at a time. */
    lock = Wkn95Lock();
    a->Send[index].State = SEND_FREE;
    a->Send[index].Packet = 0;
    --a->SendCount;
    Wkn95Unlock(lock);
    return s == WKN_RESOURCES ? WKN_FAILURE : Wkn95Status(s);
}

static W95STATUS request(W95A *a, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed)
{
    unsigned long d = 0, n = 0, s;
    if (a->Withdrawn) return WKN_FAILURE;
    if (!set && oid == W95_OID_DRIVER_VERSION) {
        /* The translator's own version, NDIS 3.0, not the miniport's. */
        if (length < 2) { *done = 0; *needed = 2; return 0xC0010014UL; }   /* NDIS_STATUS_INVALID_LENGTH */
        ((unsigned char *)buffer)[0] = 0x00;
        ((unsigned char *)buffer)[1] = 0x03;
        *done = 2;
        *needed = 0;
        return WKN_SUCCESS;
    }
    a->RequestPending = 1;
    a->RequestSet = set;
    a->RequestOid = oid;
    a->RequestBuffer = buffer;
    a->RequestDone = done;
    a->RequestNeeded = needed;
    ++a->RequestGeneration;
    s = a->Host->Request(a->Adapter, set, oid, buffer, length, &d, &n, (void *)(unsigned long)a->RequestGeneration);
    if (s == WKN_PENDING) return WKN_PENDING;
    a->RequestPending = 0;
    *done = d;
    *needed = n;
    return Wkn95Status(s);
}

static W95STATUS W95API mpQuery(void *context, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *written, unsigned long *needed)
{
    return request(context, 0, oid, buffer, length, written, needed);
}

static W95STATUS W95API mpSet(void *context, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *read, unsigned long *needed)
{
    return request(context, 1, oid, buffer, length, read, needed);
}

static W95STATUS W95API mpReset(W95BOOL *addressing, void *context)
{
    W95A *a = context;
    unsigned long s;
    *addressing = 0;                     /* the host gives the addressing back itself */
    if (a->Withdrawn) return WKN_FAILURE;
    a->ResetPending = 1;
    s = a->Host->Reset(a->Adapter);
    if (s == WKN_PENDING) return WKN_PENDING;
    a->ResetPending = 0;
    /* One the host already has in the miniport answers for this one
     * (question 269). */
    if (s == WKN_RESET_IN_PROGRESS) return WKN_SUCCESS;
    return Wkn95Status(s);
}

/* The frame being indicated, from its look-ahead's start (the byte after
 * the header) at offset, into the packet's buffers. */
static W95STATUS W95API mpTransfer(WKN_PACKET *packet, unsigned *transferred, void *context, W95HANDLE receiveContext,
    unsigned offset, unsigned bytes)
{
    W95A *a = context;
    unsigned index = (unsigned)(unsigned long)receiveContext - 1, data, have = 0;
    void *buffer;
    *transferred = 0;
    if (index >= W95_FRAMES || !a->FrameBusy[index]) return WKN_FAILURE;
    data = a->FrameLength[index] - W95_HEADER;
    if (offset >= data) return WKN_SUCCESS;
    if (bytes > data - offset) bytes = data - offset;
    for (buffer = packet->Private.Head; buffer && have < bytes; buffer = *(void **)buffer) {
        void *va;
        unsigned length;
        NdisQueryBuffer(buffer, &va, &length);
        if (length > bytes - have) length = bytes - have;
        copy(va, a->Frame[index] + W95_HEADER + offset + have, length);
        have += length;
    }
    *transferred = have;
    return WKN_SUCCESS;
}

/* The host watches the miniport for hangs and resets it (record 0030,
 * section 3.4): never one here. */
static W95BOOL W95API mpCheckForHang(void *context) { (void)context; return 0; }
/* No interrupt is registered: these are never called. */
static void W95API mpInterruptOff(void *context) { (void)context; }
static void W95API mpInterruptOn(void *context) { (void)context; }
static void W95API mpHandleInterrupt(void *context) { (void)context; }
static void W95API mpIsr(W95BOOL *recognized, W95BOOL *queue, void *context)
{
    (void)context;
    *recognized = 0;
    *queue = 0;
}
static W95STATUS W95API mpReconfigure(W95STATUS *openError, void *context, W95HANDLE wrapperContext)
{
    (void)context; (void)wrapperContext;
    *openError = 0;
    return WKN_NOT_SUPPORTED;
}

unsigned long W95API DriverEntry(void *driver, void *registryPath)
{
    W95CHARS c;
    W95STATUS s;
    NdisInitializeWrapper(&wrapper, driver, registryPath, 0);   /* NdisMInitializeWrapper */
    zero(&c, sizeof(c));
    c.MajorNdisVersion = 3;
    c.MinorNdisVersion = 0;
    c.CheckForHangHandler = (void *)mpCheckForHang;
    c.DisableInterruptHandler = (void *)mpInterruptOff;
    c.EnableInterruptHandler = (void *)mpInterruptOn;
    c.HaltHandler = (void *)mpHalt;
    c.HandleInterruptHandler = (void *)mpHandleInterrupt;
    c.InitializeHandler = (void *)mpInitialize;
    c.ISRHandler = (void *)mpIsr;
    c.QueryInformationHandler = (void *)mpQuery;
    c.ReconfigureHandler = (void *)mpReconfigure;
    c.ResetHandler = (void *)mpReset;
    c.SendHandler = (void *)mpSend;
    c.SetInformationHandler = (void *)mpSet;
    c.TransferDataHandler = (void *)mpTransfer;
    s = NdisMRegisterMiniport(wrapper, &c, sizeof(c));
    if (s != WKN_SUCCESS) NdisTerminateWrapper(wrapper, 0);
    return s;
}
