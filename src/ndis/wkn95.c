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
#define W95_RECEIVE_BATCH 2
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
    unsigned StatusPrefix;               /* queued events through the last status covered */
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

int Wkn95TextAddress(const char *text, unsigned char address[6])
{
    unsigned i;
    unsigned char out[6];
    for (i = 0; i < 6; ++i) {
        int h = hexValue(text[2 * i]), l = h < 0 ? -1 : hexValue(text[2 * i + 1]);
        if (h < 0 || l < 0) return 0;
        out[i] = (unsigned char)(h * 16 + l);
    }
    if (text[12]) return 0;
    copy(address, out, 6);
    return 1;
}

int Wkn95NodeAddress(const char *id, unsigned char address[6])
{
    static const char prefix[] = "WKNDIS\\ADAPTER\\";
    unsigned i;
    for (i = 0; prefix[i]; ++i) {
        char c = id[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != prefix[i]) return 0;
    }
    id += i;
    /* WINWDM.386 qualifies an instance id with its parent's hash, eight
     * hexadecimal digits and '&' (kernel/vxd_pnpid.c, WkPnpChildDevnodeId),
     * since the child does not say its id is unique. */
    for (i = 0; i < 8 && hexValue(id[i]) >= 0; ++i) ;
    if (i == 8 && id[8] == '&') id += 9;
    return Wkn95TextAddress(id, address);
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

/* Called with the lock held. A running pass checks for work before it leaves. */
static int armIdleTimer(W95A *a)
{
    if (a->Halted || a->TimerArmed || a->TimerRunning) return 0;
    return a->TimerArmed = 1;
}

/* Queues an event and sets the timer if idle; the caller holds
 * nothing. FALSE when there is no room (never, by W95_EVENTS, but checked). */
static int post(W95A *a, unsigned char kind, unsigned index, W95STATUS status, unsigned long done, unsigned long needed)
{
    unsigned long flags = Wkn95Lock();
    int arm, ok = 0;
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
    arm = armIdleTimer(a);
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
    unsigned prefix = a->EventCount;
    int arm;
    while (prefix && a->Event[(a->EventHead + prefix - 1) % W95_EVENTS].Kind != EV_STATUS)
        --prefix;
    a->StatusPrefix = prefix;
    a->StatusDone = 1;
    arm = armIdleTimer(a);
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

static void completeSendsInOrder(W95A *a, int timer)
{
    for (;;) {
        W95SEND *s;
        WKN_PACKET *p;
        W95STATUS status;
        unsigned long flags = Wkn95Lock();
        s = &a->Send[a->SendHead];
        if ((timer && a->Halted) || !a->SendCount || s->State != SEND_DONE) {
            Wkn95Unlock(flags);
            return;
        }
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
    unsigned receives = 0;
    int indicated = 0, notice;
    unsigned long flags;
    void *filter;
    for (;;) {
        W95EVENT e;
        flags = Wkn95Lock();
        if (timer && a->Halted) { Wkn95Unlock(flags); return; }
        if (!a->EventCount) { Wkn95Unlock(flags); break; }
        e = a->Event[a->EventHead];
        a->EventHead = (a->EventHead + 1) % W95_EVENTS;
        --a->EventCount;
        if (a->StatusPrefix) --a->StatusPrefix;
        if (e.Kind == EV_SEND && e.Index < W95_SENDS && a->Send[e.Index].State == SEND_GIVEN) {
            a->Send[e.Index].State = SEND_DONE;
            a->Send[e.Index].Status = e.Status;
        }
        Wkn95Unlock(flags);
        switch (e.Kind) {
        case EV_SEND:
            completeSendsInOrder(a, timer);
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
                indicated = 1;
            }
            flags = Wkn95Lock();
            a->FrameBusy[e.Index] = 0;
            Wkn95Unlock(flags);
            ++receives;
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
        if (timer && receives == W95_RECEIVE_BATCH) break;
    }
    if (timer && a->Halted) return;
    if (indicated && (filter = ((WKN_MINIPORT_BLOCK *)a->Handle)->EthDB) != 0)
        EthFilterDprIndicateReceiveComplete(filter);

    flags = Wkn95Lock();
    notice = !a->Halted && a->StatusDone && !a->StatusPrefix;
    if (notice) a->StatusDone = 0;
    Wkn95Unlock(flags);
    if (notice) NdisMIndicateStatusComplete(a->Handle);

    flags = Wkn95Lock();
    notice = !a->Halted && a->Starved && a->SendCount < W95_SENDS;
    if (notice) a->Starved = 0;
    Wkn95Unlock(flags);
    if (notice) NdisMSendResourcesAvailable(a->Handle);
}

static void W95API timerFunction(void *system1, void *context, void *system2, void *system3)
{
    W95A *a = context;
    unsigned long flags = Wkn95Lock();
    int halted;
    (void)system1; (void)system2; (void)system3;
    a->TimerArmed = 0;
    halted = a->Halted;
    if (!halted) a->TimerRunning = 1;
    Wkn95Unlock(flags);
    if (halted) return;                  /* a firing the halt's cancel did not stop: its record kept, nothing given */
    drain(a, 1);
    flags = Wkn95Lock();
    if (!a->Halted && !a->TimerArmed &&
        (a->EventCount || a->StatusDone || (a->Starved && a->SendCount < W95_SENDS))) {
        a->TimerArmed = 1;
        Wkn95Unlock(flags);
        /* The zero-delay firing is deferred (record 0061). Halt can still
         * reach this pass through NdisSetTimer, so keep TimerRunning set. */
        NdisSetTimer((WKN_NDIS_TIMER *)&a->Timer, 0);
        flags = Wkn95Lock();
    }
    a->TimerRunning = 0;
    Wkn95Unlock(flags);
}

#ifdef WKN95_HOST_TEST
unsigned Wkn95TestDropped(const void *context)
{
    const W95A *a = context;
    return a->Dropped;
}
#endif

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

/* The address of the one adapter the WKNDIS\ADAPTER nodes of CONFIGMG's
 * tree name: 1 and *address set when every such node names the same
 * address (a stopped adapter's node may wait beside its new one, of the
 * same id), 0 when there is none or two addresses. */
static int onlyNode(unsigned char address[6])
{
    W95DEVNODE root, dn, next;
    unsigned matches = 0, visits = 0;
    unsigned long r;
    char id[200];
    /* Only a whole walk is trusted: a node CONFIGMG failed to give could be
     * the other adapter's, so any answer but CR_NO_SUCH_DEVNODE's "none"
     * ends the walk with nothing found. */
    if (Wkn95CmLocate(&root, 0, 0) != W95_CR_SUCCESS) return 0;
    dn = root;
    for (;;) {
        unsigned char at[6];
        zero(id, sizeof(id));
        if (Wkn95CmDeviceId(dn, id, sizeof(id) - 1, 0) != W95_CR_SUCCESS) return 0;
        if (Wkn95NodeAddress(id, at)) {
            unsigned i;
            for (i = 0; matches && i < 6 && at[i] == address[i]; ++i) ;
            if (matches && i < 6) return 0;
            ++matches;
            copy(address, at, 6);
        }
        if (++visits > 4096) return 0;   /* a tree that never ends: nothing trusted */
        r = Wkn95CmChild(&next, dn, 0);
        if (r == W95_CR_SUCCESS) { dn = next; continue; }
        if (r != W95_CR_NO_SUCH_DEVNODE) return 0;
        for (;;) {
            if (dn == root) return matches > 0;
            r = Wkn95CmSibling(&next, dn, 0);
            if (r == W95_CR_SUCCESS) { dn = next; break; }
            if (r != W95_CR_NO_SUCH_DEVNODE || Wkn95CmParent(&next, dn, 0) != W95_CR_SUCCESS) return 0;
            dn = next;
        }
    }
}

/* The value WkNdisAddress of the instance's configuration, which NDIS.VXD
 * reads from the node's software key: 1 and *address set when it is there
 * as twelve hexadecimal digits. */
static int configuredAddress(W95HANDLE wrapperContext, unsigned char address[6])
{
    static const unsigned short keyword[] = { 'W','k','N','d','i','s','A','d','d','r','e','s','s',0 };
    W95HANDLE configuration = 0;
    W95PARAMETER *value = 0;
    W95STRING k;
    W95STATUS s = WKN_FAILURE;
    char text[13];
    int found = 0;
    NdisOpenConfiguration(&s, &configuration, wrapperContext);
    if (s != WKN_SUCCESS) return 0;
    k.Length = (unsigned short)(sizeof(keyword) - 2);
    k.MaximumLength = (unsigned short)sizeof(keyword);
    k.Buffer = (void *)keyword;
    NdisReadConfiguration(&s, &value, configuration, &k, W95_PARAMETER_STRING);
    /* The value is NDIS's until the configuration is closed: read first. */
    if (s == WKN_SUCCESS && value && value->ParameterType == W95_PARAMETER_STRING) {
        const W95STRING *v = &value->ParameterData.StringData;
        unsigned i, n = v->Length / 2;
        /* A counted string, its NUL not counted, as OSR2's NDIS.VXD gives
         * DriverDesc; a NUL counted is taken too. */
        if (n == 13 && v->Buffer && !((const unsigned short *)v->Buffer)[12]) n = 12;
        if (n == 12 && v->Buffer) {
            for (i = 0; i < 12; ++i) {
                unsigned short c = ((const unsigned short *)v->Buffer)[i];
                text[i] = c < 128 ? (char)c : '?';
            }
            text[12] = 0;
            found = Wkn95TextAddress(text, address);
        }
    }
    NdisCloseConfiguration(configuration);
    return found;
}

/* Which node the system initializes this instance for (question 520): the
 * address WINWDM.386 writes into an installed WKNDIS\ADAPTER node's
 * software key (kernel/vxd_pnp.c, WkPnpEnumHandler), read from the
 * instance's configuration; where it is not there (a node installed and
 * started without a restart, its value not yet written), the address of the
 * only adapter the tree's WKNDIS\ADAPTER nodes name. 0 when neither gives
 * one: with two adapters' nodes, no value means no claim. */
static int nodeOf(W95HANDLE wrapperContext, unsigned char address[6])
{
    return configuredAddress(wrapperContext, address) || onlyNode(address);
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
    if (!nodeOf(wrapperContext, address)) reason = 2;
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
    W95STATUS sendStatus = WKN_FAILURE;
    unsigned long flags;
    int keep;
    /* No callback after this; the completions of what is still in the
     * host are dropped there. This translator retires those original
     * packets with the status from Release (question 270, task 6.13). */
    if (a->Host->Size >= sizeof(WKN_HOST_INTERFACE) && a->Host->ReleaseWithSendStatus)
        sendStatus = a->Host->ReleaseWithSendStatus(a->Instance);
    else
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
            if (s->State == SEND_GIVEN) { s->State = SEND_DONE; s->Status = sendStatus; }
        }
    }
    Wkn95Unlock(flags);
    completeSendsInOrder(a, 0);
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
    /* No interrupt is registered, so the four interrupt handlers stay NULL:
     * an NDIS that finds a Disable or Enable handler synchronizes it with
     * the miniport's interrupt object, which does not exist (record 0030,
     * section 3.7). */
    c.HaltHandler = (void *)mpHalt;
    c.InitializeHandler = (void *)mpInitialize;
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
