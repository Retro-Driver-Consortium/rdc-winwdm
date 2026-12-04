/* Host test of WKNDIS95.SYS, the translator for Windows 95 (src/ndis/wkn95.c,
 * design record 0030, sections 3.5 to 3.9; questions 266 to 271): the
 * translator built for the build host over a fake of what Windows 95 gives
 * it (NDIS.VXD's NDIS names, the VMM's Get_DDB, CONFIGMG's device tree) and
 * a fake host interface. One processor, as Windows 95 has: the host's
 * callbacks come from the test outside the system's NDIS, and the fake NDIS
 * fails any call of it made there, or made with the translator's lock held;
 * the translator's timer is fired by the test as NDIS fires it.
 *
 * Checks: the NDIS 3.0 registration; the node's address read from its id;
 * the host found by WINWDM's descriptor, refused without its signature,
 * version or Find; the node's address read from its configuration's
 * WkNdisAddress (counted with or without its NUL), a malformed or absent
 * value falling back to the only adapter the tree's WKNDIS\ADAPTER nodes
 * name, refused with two adapters' nodes and no value, the configuration
 * written never; the adapter found by the node's address and claimed
 * exactly by its number; sends
 * copied and completed to the system only from the timer and in the order
 * given, a full table refused for resources and released by a completion, a
 * send the host refuses failed at once; requests passed and completed from
 * the timer, the driver version answered as NDIS 3.0, MAC options cut to
 * NDIS 3.1's bits; frames indicated whole from the timer with their
 * transfers, dropped when the timer is behind; statuses filtered for NDIS
 * 3.1; resets passed, one in progress answered done; a withdrawn adapter's
 * sends and requests failed; the halt releasing the claim and completing
 * every send still out, in order; memory given back.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkn95.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

unsigned long DriverEntry(void *driver, void *registryPath);
unsigned Wkn95TestDropped(const void *context);

/* ------------------------------------------------------------ the fake NDIS.VXD */

static int inNdis;                       /* in a handler or the timer: the system's context */
static int locked;
static int ndisOutside;                  /* NDIS called from outside its context, or locked */
static void ndisCall(void) { if (!inNdis || locked) ++ndisOutside; }

static W95CHARS chars;
static unsigned charsLength;
static WKN_MINIPORT_BLOCK block;
static int filter;                       /* what EthDB points at */
static void *timerFn, *timerCtx;
static int timerArmed, timerSets;
static int haltInTimerSet;
static void halt(void);
static int cancelMisses;                 /* the cancel does not stop a firing already on its way */
static long allocations;
static unsigned errorLogs;
static unsigned long lastErrorCode, lastErrorValue;

void NdisInitializeWrapper(W95HANDLE *w, void *a, void *b, void *c) { (void)a; (void)b; (void)c; *w = &chars; }
void NdisTerminateWrapper(W95HANDLE w, void *s) { (void)w; (void)s; }
W95STATUS NdisMRegisterMiniport(W95HANDLE w, W95CHARS *c, unsigned length)
{
    (void)w;
    chars = *c;
    charsLength = length;
    return WKN_SUCCESS;
}
static void *attributesContext;
void NdisMSetAttributes(W95HANDLE h, void *ctx, W95BOOL busMaster, int type) { (void)h; (void)busMaster; (void)type; attributesContext = ctx; }
static int interruptsRegistered;
W95STATUS NdisMRegisterInterrupt(void) { ++interruptsRegistered; return 1; }
static int failAllocate;
W95STATUS NdisAllocateMemory(void **p, unsigned length, unsigned flags, WKN_U32 lo, long hi)
{
    (void)flags; (void)lo; (void)hi;
    if (failAllocate) return WKN_RESOURCES;
    *p = malloc(length);
    memset(*p, 0xCD, length);
    ++allocations;
    return WKN_SUCCESS;
}
void NdisFreeMemory(void *p, unsigned length, unsigned flags) { (void)flags; memset(p, 0xDD, length); free(p); --allocations; }

/* The configuration NDIS.VXD opens: the software key of the node this
 * initialization is for (configNode), which reads and is never written, as
 * Windows 95 OSR2's NDIS.VXD was read to do (design record 0030, section
 * 3.8). Value: WkNdisAddress as WINWDM.386 writes it, NULL or "" for none. */
#define NODES 8
typedef struct { const char *Id; int Parent; const char *Value; } FNODE;
static FNODE tree[NODES];
static unsigned treeCount;
static int configNode = -1, configOpen, configReads, configFails;
static int valueCountsNul;               /* the string's length counts its NUL */
static W95PARAMETER readParameter;
static unsigned short readBuffer[40];
void NdisOpenConfiguration(W95STATUS *s, W95HANDLE *h, W95HANDLE wrapperContext)
{
    CHECK(!configOpen);
    *s = !configFails && wrapperContext == (W95HANDLE)&tree ? WKN_SUCCESS : WKN_FAILURE;
    *h = (W95HANDLE)&configNode;
    if (*s == WKN_SUCCESS) configOpen = 1;
}
void NdisReadConfiguration(W95STATUS *s, W95PARAMETER **v, W95HANDLE h, W95STRING *k, int type)
{
    char key[40];
    const char *value;
    unsigned i;
    CHECK(configOpen && h == (W95HANDLE)&configNode && type == W95_PARAMETER_STRING);
    ++configReads;
    for (i = 0; i < k->Length / 2 && i < 39; ++i) key[i] = (char)((unsigned short *)k->Buffer)[i];
    key[i] = 0;
    *s = WKN_FAILURE;
    value = configNode >= 0 ? tree[configNode].Value : NULL;
    if (strcmp(key, "WkNdisAddress") || !value || !value[0]) return;
    memset(readBuffer, 0xEE, sizeof(readBuffer));
    for (i = 0; value[i] && i < 39; ++i) readBuffer[i] = (unsigned char)value[i];
    readBuffer[i] = 0;
    readParameter.ParameterType = W95_PARAMETER_STRING;
    readParameter.ParameterData.StringData.Length = (unsigned short)((i + (valueCountsNul ? 1 : 0)) * 2);
    readParameter.ParameterData.StringData.MaximumLength = (unsigned short)(i * 2 + 2);
    readParameter.ParameterData.StringData.Buffer = readBuffer;
    *v = &readParameter;
    *s = WKN_SUCCESS;
}
void NdisCloseConfiguration(W95HANDLE h)
{
    CHECK(configOpen && h == (W95HANDLE)&configNode);
    configOpen = 0;
    memset(readBuffer, 0xEE, sizeof(readBuffer));   /* NDIS's to take back */
}
void NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, W95HANDLE h, void *fn, void *ctx) { (void)t; (void)h; timerFn = fn; timerCtx = ctx; timerArmed = 0; }
void NdisSetTimer(WKN_NDIS_TIMER *t, unsigned ms)
{
    (void)t;
    CHECK(ms == 0 && !locked && !timerArmed);
    timerArmed = 1;
    ++timerSets;
    if (haltInTimerSet) {
        CHECK(inNdis);
        haltInTimerSet = 0;
        halt();
        inNdis = 1;
    }
}
void NdisMCancelTimer(WKN_MINIPORT_TIMER *t, W95BOOL *c) { (void)t; if (cancelMisses) { *c = 0; return; } *c = (W95BOOL)timerArmed; timerArmed = 0; }

/* What the system was given, in order. */
enum { G_SEND = 1, G_QUERY, G_SET, G_RESET, G_RX, G_RXDONE, G_STATUS, G_STATUSDONE, G_RESOURCES };
typedef struct { int Kind; void *Packet; W95STATUS Status; unsigned Length; unsigned char Byte; } GIVEN;
static GIVEN given[256];
static unsigned givenCount;
static void give(int kind, void *p, W95STATUS s, unsigned length, unsigned char b)
{
    ndisCall();
    if (givenCount < 256) { given[givenCount].Kind = kind; given[givenCount].Packet = p; given[givenCount].Status = s; given[givenCount].Length = length; given[givenCount].Byte = b; ++givenCount; }
}
void NdisMSendComplete(W95HANDLE h, WKN_PACKET *p, W95STATUS s) { CHECK(h == &block); give(G_SEND, p, s, 0, 0); }
void NdisMSendResourcesAvailable(W95HANDLE h) { CHECK(h == &block); give(G_RESOURCES, 0, 0, 0, 0); }
void NdisMQueryInformationComplete(W95HANDLE h, W95STATUS s) { CHECK(h == &block); give(G_QUERY, 0, s, 0, 0); }
void NdisMSetInformationComplete(W95HANDLE h, W95STATUS s) { CHECK(h == &block); give(G_SET, 0, s, 0, 0); }
void NdisMResetComplete(W95HANDLE h, W95STATUS s, W95BOOL addressing) { CHECK(h == &block && !addressing); give(G_RESET, 0, s, 0, 0); }
static unsigned givenAtHalt;             /* what the system had been given when a halt inside a status returned */
static int haltInStatus;                 /* the halt comes during a status indication */
void NdisMIndicateStatus(W95HANDLE h, W95STATUS s, void *b, unsigned l)
{
    (void)b; CHECK(h == &block); give(G_STATUS, 0, s, l, 0);
    if (haltInStatus) {
        haltInStatus = 0;
        halt();
        givenAtHalt = givenCount;
        inNdis = 1;
    }
}
static int haltInDone;                   /* the halt comes inside the completion of a batch the timer's function gives: 1 receive, 2 status */
static void haltFrom(int which)
{
    if (haltInDone != which) return;
    haltInDone = 0;
    inNdis = 0;
    halt();
    givenAtHalt = givenCount;
    inNdis = 1;
}
void NdisMIndicateStatusComplete(W95HANDLE h) { CHECK(h == &block); give(G_STATUSDONE, 0, 0, 0, 0); haltFrom(2); }

/* A fake NDIS_BUFFER: Next first, as both NT's MDL and Windows 95's buffer
 * have it. */
typedef struct FBUF { struct FBUF *Next; unsigned char *Va; unsigned Length; } FBUF;
void NdisQueryBuffer(void *b, void **va, unsigned *length) { *va = ((FBUF *)b)->Va; *length = ((FBUF *)b)->Length; }

/* The protocol's transfer during an indication (NdisTransferData). */
static unsigned transferOffset, transferBytes;
static unsigned char transferred[2000];
static unsigned transferCount;
void EthFilterDprIndicateReceive(void *f, W95HANDLE ctx, char *address, void *header, unsigned headerSize,
    void *lookahead, unsigned lookaheadSize, unsigned packetSize)
{
    unsigned char *h = header;
    CHECK(f == &filter && headerSize == 14 && lookaheadSize == packetSize && (unsigned char *)lookahead == h + 14);
    CHECK(address == header);
    give(G_RX, 0, 0, packetSize, h[14]);
    if (transferBytes) {
        WKN_PACKET p;
        FBUF b[2];
        unsigned done = 0;
        W95STATUS s;
        memset(&p, 0, sizeof(p));
        memset(transferred, 0, sizeof(transferred));
        b[0].Next = &b[1]; b[0].Va = transferred; b[0].Length = 7;
        b[1].Next = NULL; b[1].Va = transferred + 7; b[1].Length = sizeof(transferred) - 7;
        p.Private.Head = &b[0];
        s = ((W95STATUS (*)(WKN_PACKET *, unsigned *, void *, W95HANDLE, unsigned, unsigned))chars.TransferDataHandler)(
            &p, &done, attributesContext, ctx, transferOffset, transferBytes);
        CHECK(s == WKN_SUCCESS);
        transferCount = done;
    }
}
static unsigned repostReceives;
static int completeStatusInReceiveDone;
static void queueFrame(unsigned byte);
static void statusComplete(void);
void EthFilterDprIndicateReceiveComplete(void *f)
{
    int sets = timerSets;
    CHECK(f == &filter);
    give(G_RXDONE, 0, 0, 0, 0);
    if (repostReceives || completeStatusInReceiveDone) {
        inNdis = 0;
        if (repostReceives) {
            --repostReceives;
            queueFrame(90);
            queueFrame(91);
        }
        if (completeStatusInReceiveDone) {
            completeStatusInReceiveDone = 0;
            statusComplete();
        }
        CHECK(timerSets == sets && !timerArmed);
        inNdis = 1;
    }
    haltFrom(1);
}
void NdisWriteErrorLogEntry(W95HANDLE h, unsigned long code, unsigned long count, ...)
{
    va_list v;
    (void)h;
    va_start(v, count);
    lastErrorValue = count ? va_arg(v, unsigned long) : 0;
    va_end(v);
    lastErrorCode = code;
    ++errorLogs;
}

/* ------------------------------------------------------------ the fake VMM and CONFIGMG */

static unsigned vmmVersion = 0x400;
static unsigned char ddb[0x50];
static int haveDdb = 1;
static WKN_ANCHOR anchor;
unsigned Wkn95VmmVersion(void) { return vmmVersion; }
void *Wkn95GetDdb(const char *name) { CHECK(!memcmp(name, "WDMKIT  ", 8)); return haveDdb ? ddb : NULL; }
unsigned long Wkn95Lock(void) { CHECK(!locked); locked = 1; return 0x200; }
void Wkn95Unlock(unsigned long flags) { CHECK(locked && flags == 0x200); locked = 0; }

/* Devnode n + 1 is tree[n]; root is tree[0]. "None" is CR_NO_SUCH_DEVNODE,
 * as CONFIGMG answers; cmFail makes one service fail (CR_FAILURE) for one
 * devnode: 'c' child, 's' sibling, 'p' parent, 'i' device id. */
static char cmFail;
static W95DEVNODE cmFailNode;
static int cmFails(char op, W95DEVNODE dn) { return cmFail == op && cmFailNode == dn; }
static unsigned long cmBad(W95DEVNODE dn) { return dn < 1 || dn > treeCount; }
unsigned long Wkn95CmLocate(W95DEVNODE *dn, const char *id, unsigned long f) { (void)f; CHECK(!id); *dn = 1; return 0; }
unsigned long Wkn95CmParent(W95DEVNODE *p, W95DEVNODE dn, unsigned long f)
{
    (void)f;
    if (cmFails('p', dn)) return 0x13;
    if (cmBad(dn)) return 0x05;
    if (tree[dn - 1].Parent < 0) return 0x0D;
    *p = (W95DEVNODE)tree[dn - 1].Parent + 1;
    return 0;
}
unsigned long Wkn95CmChild(W95DEVNODE *c, W95DEVNODE dn, unsigned long f)
{
    unsigned i;
    (void)f;
    if (cmFails('c', dn)) return 0x13;
    for (i = 0; i < treeCount; ++i) if (tree[i].Parent == (int)dn - 1) { *c = i + 1; return 0; }
    return 0x0D;
}
unsigned long Wkn95CmSibling(W95DEVNODE *s, W95DEVNODE dn, unsigned long f)
{
    unsigned i;
    (void)f;
    if (cmFails('s', dn)) return 0x13;
    if (cmBad(dn)) return 0x05;
    if (tree[dn - 1].Parent < 0) return 0x0D;
    for (i = dn; i < treeCount; ++i) if (tree[i].Parent == tree[dn - 1].Parent) { *s = i + 1; return 0; }
    return 0x0D;
}
unsigned long Wkn95CmDeviceId(W95DEVNODE dn, char *b, unsigned long length, unsigned long f)
{
    (void)f;
    if (cmFails('i', dn)) return 0x13;
    if (cmBad(dn) || strlen(tree[dn - 1].Id) >= length) return 0x1A;
    strcpy(b, tree[dn - 1].Id);
    return 0;
}

/* ------------------------------------------------------------ the fake host */

static unsigned char nodeAddress[2][6] = { { 0x02, 0x00, 0x4C, 0x4F, 0x4F, 0x50 }, { 0x52, 0x54, 0x00, 0xAB, 0xCD, 0xEF } };
static WKN_CLIENT client;
static void queueFrame(unsigned byte)
{
    unsigned char frame[60] = {0};
    frame[14] = (unsigned char)byte;
    client.Receive(client.Context, frame, sizeof(frame));
}

static void statusComplete(void) { client.StatusComplete(client.Context); }
static int claimed, claimInstance, claimExact, claimHasNumber, released;
static unsigned claimNumber, findCalls;
static unsigned long findAnswer = WKN_SUCCESS, claimAnswer = WKN_SUCCESS;
static unsigned char foundAddress[6];
static unsigned long hFind(const unsigned char a[6], unsigned *number)
{
    ++findCalls;
    memcpy(foundAddress, a, 6);
    if (findAnswer == WKN_SUCCESS) *number = !memcmp(a, nodeAddress[1], 6) ? 7 : 3;
    return findAnswer;
}
/* Instances the host keeps a record of, as hostClaim keeps one for a claim
 * that fails; at most 8 (WKN_MAX_INSTANCES). */
static int reserved[8];
static int reserve(int instance)
{
    int i;
    for (i = 0; i < 8; ++i) if (reserved[i] == instance) return 1;
    for (i = 0; i < 8; ++i) if (!reserved[i]) { reserved[i] = instance; return 1; }
    return 0;
}
static unsigned long hClaim(int instance, int hasNumber, unsigned number, int exact, const WKN_CLIENT *c, void **adapter)
{
    claimInstance = instance; claimHasNumber = hasNumber; claimNumber = number; claimExact = exact;
    if (!reserve(instance)) return WKN_RESOURCES;
    if (claimAnswer != WKN_SUCCESS) return claimAnswer;
    client = *c;
    claimed = 1;
    *adapter = (void *)0x1234;
    return WKN_SUCCESS;
}
static void hRelease(int instance)
{
    int i;
    CHECK(instance == claimInstance && inNdis);
    for (i = 0; i < 8; ++i) if (reserved[i] == instance) reserved[i] = 0;
    released = 1;
    claimed = 0;
}
static unsigned long hReleaseAborted(int instance)
{
    hRelease(instance);
    return WKN_REQUEST_ABORTED;
}
static unsigned long sendAnswer = WKN_PENDING;
static unsigned char sentFrame[16][1600];
static unsigned sentLength[16], sentCount;
static void *sendCookie[128];
static unsigned sendCookies;
static unsigned long hSend(void *adapter, const WKN_PIECE *p, unsigned count, void *cookie)
{
    unsigned n;
    CHECK(adapter == (void *)0x1234 && !locked);
    if (sendAnswer != WKN_PENDING) return sendAnswer;
    n = WkNdisCopyFrame(sentFrame[sentCount % 16], sizeof(sentFrame[0]), p, count);
    sentLength[sentCount % 16] = n;
    ++sentCount;
    if (sendCookies < 128) sendCookie[sendCookies++] = cookie;
    return WKN_PENDING;
}
static unsigned long requestAnswer = WKN_PENDING;
static unsigned requests;
static void *requestCookie, *requestBuffer;
static unsigned long hRequest(void *adapter, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed, void *cookie)
{
    (void)set; (void)oid; (void)length;
    CHECK(adapter == (void *)0x1234);
    ++requests;
    requestCookie = cookie;
    requestBuffer = buffer;
    *done = 4; *needed = 0;
    return requestAnswer;
}
static unsigned long resetAnswer = WKN_PENDING;
static unsigned resets;
static unsigned long hReset(void *adapter) { CHECK(adapter == (void *)0x1234); ++resets; return resetAnswer; }
static WKN_HOST_INTERFACE table = { sizeof(WKN_HOST_INTERFACE), hClaim, hRelease, hRequest, hSend, hReset, hFind, 0, 0, 0 };

/* ------------------------------------------------------------ helpers */

static void fire(void)
{
    if (!timerArmed) return;
    timerArmed = 0;
    inNdis = 1;
    ((void (*)(void *, void *, void *, void *))timerFn)(NULL, timerCtx, NULL, NULL);
    inNdis = 0;
}

static void freshTree(void)
{
    memset(tree, 0, sizeof(tree));
    tree[0].Id = "HTREE\\ROOT\\0"; tree[0].Parent = -1;
    tree[1].Id = "ROOT\\PCI\\0000"; tree[1].Parent = 0;
    tree[2].Id = "USB\\VID_0B95&PID_7720\\5&1"; tree[2].Parent = 1;
    tree[3].Id = "WKNDIS\\ADAPTER\\02004C4F4F50"; tree[3].Parent = 2;
    tree[4].Id = "USB\\VID_0BDA&PID_8152\\5&2"; tree[4].Parent = 1;
    tree[5].Id = "WKNDIS\\ADAPTER\\8A74049E&525400ABCDEF"; tree[5].Parent = 4;   /* qualified, as WINWDM.386 makes it */
    tree[3].Value = "02004C4F4F50";
    tree[5].Value = "525400abcdef";
    tree[6].Id = "ROOT\\NET\\0000"; tree[6].Parent = 0;
    treeCount = 7;
}

static void freshWorld(void)
{
    WKN_ANCHOR *p = &anchor;
    freshTree();
    memset(&block, 0, sizeof(block));
    block.EthDB = &filter;
    anchor.Signature = WKN_SIGNATURE;
    anchor.Version = WKN_VERSION;
    anchor.Table = &table;
    table.Size = sizeof(WKN_HOST_INTERFACE);
    table.ReleaseWithSendStatus = NULL;
    memset(ddb, 0, sizeof(ddb));
    memcpy(ddb + 0x2C, &p, sizeof(p));
    haveDdb = 1; vmmVersion = 0x400; failAllocate = 0;
    configNode = 5; configFails = 0; valueCountsNul = 0; configReads = 0; cmFail = 0; cmFailNode = 0;
    findAnswer = claimAnswer = WKN_SUCCESS;
    sendAnswer = requestAnswer = resetAnswer = WKN_PENDING;
    claimed = released = 0; findCalls = 0; errorLogs = 0; givenCount = 0; sentCount = 0; sendCookies = 0;
    requests = resets = 0; timerArmed = 0; timerSets = 0; transferBytes = 0; cancelMisses = 0; haltInStatus = 0;
    haltInTimerSet = haltInDone = completeStatusInReceiveDone = 0;
    repostReceives = 0;
}

static W95STATUS initialize(void)
{
    int media[2] = { 1, 0 };             /* token ring, then 802.3 */
    unsigned selected = 99;
    W95STATUS open = 1, s;
    inNdis = 1;
    s = ((W95STATUS (*)(W95STATUS *, unsigned *, int *, unsigned, W95HANDLE, W95HANDLE))chars.InitializeHandler)(
        &open, &selected, media, 2, &block, (W95HANDLE)&tree);
    inNdis = 0;
    if (s == WKN_SUCCESS) CHECK(selected == 1 && open == 0);
    return s;
}

static void halt(void)
{
    inNdis = 1;
    ((void (*)(void *))chars.HaltHandler)(attributesContext);
    inNdis = 0;
}

static W95STATUS send(WKN_PACKET *p)
{
    W95STATUS s;
    inNdis = 1;
    s = ((W95STATUS (*)(void *, WKN_PACKET *, unsigned))chars.SendHandler)(attributesContext, p, 0);
    inNdis = 0;
    return s;
}

static W95STATUS query(int set, unsigned long oid, void *b, unsigned long length, unsigned long *done, unsigned long *needed)
{
    W95STATUS s;
    inNdis = 1;
    s = ((W95STATUS (*)(void *, unsigned long, void *, unsigned long, unsigned long *, unsigned long *))
        (set ? chars.SetInformationHandler : chars.QueryInformationHandler))(attributesContext, oid, b, length, done, needed);
    inNdis = 0;
    return s;
}

/* ------------------------------------------------------------ the checks */

static void registration(void)
{
    CHECK(DriverEntry((void *)1, (void *)2) == WKN_SUCCESS);
    CHECK(charsLength == sizeof(W95CHARS));
    CHECK(chars.MajorNdisVersion == 3 && chars.MinorNdisVersion == 0);
    CHECK(chars.CheckForHangHandler && chars.HaltHandler && chars.InitializeHandler && chars.QueryInformationHandler &&
          chars.ReconfigureHandler && chars.ResetHandler && chars.SendHandler && chars.SetInformationHandler &&
          chars.TransferDataHandler);
    /* No interrupt is registered, so none of its handlers may be given to the system's NDIS. */
    CHECK(interruptsRegistered == 0);
    CHECK(!chars.DisableInterruptHandler && !chars.EnableInterruptHandler && !chars.HandleInterruptHandler && !chars.ISRHandler);
}

static void pure(void)
{
    unsigned char a[6];
    CHECK(Wkn95NodeAddress("WKNDIS\\ADAPTER\\02004C4F4F50", a) && a[0] == 0x02 && a[5] == 0x50);
    CHECK(Wkn95NodeAddress("wkndis\\adapter\\525400abcdef", a) && a[3] == 0xAB && a[5] == 0xEF);
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\02004C4F4F5", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\02004C4F4F500", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\02004C4F4G50", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTERS\\02004C4F4F50", a));
    CHECK(!Wkn95NodeAddress("USB\\VID_0B95&PID_7720\\5&1", a));
    /* qualified by WINWDM.386's hash of the parent */
    CHECK(Wkn95NodeAddress("WKNDIS\\ADAPTER\\8A74049E&525400123456", a) && a[0] == 0x52 && a[5] == 0x56);
    CHECK(Wkn95NodeAddress("wkndis\\adapter\\8a74049e&525400abcdef", a) && a[3] == 0xAB);
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\8A74049G&525400123456", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\8A7404&525400123456", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\8A74049E&52540012345", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\8A74049E", a));
    CHECK(!Wkn95NodeAddress("WKNDIS\\ADAPTER\\", a));
    CHECK(Wkn95TextAddress("525400123456", a) && a[2] == 0x00 && a[5] == 0x56);
    CHECK(!Wkn95TextAddress("5254001234", a) && !Wkn95TextAddress("5254001234567", a) && !Wkn95TextAddress("52540012345Z", a));
    CHECK(Wkn95MacOptions(0x8000038FUL | 0x10) == 0x0F);
    CHECK(Wkn95MacOptions(0x8UL) == 0x0D);
    CHECK(Wkn95Status(WKN_ADAPTER_REMOVED) == WKN_FAILURE && Wkn95Status(WKN_REQUEST_ABORTED) == WKN_REQUEST_ABORTED);
}

/* An initialization expected to claim: halted only when it did, so that a
 * failed one is reported, not halted. */
static int claimedThen(void)
{
    W95STATUS s = initialize();
    CHECK(s == WKN_SUCCESS);
    return s == WKN_SUCCESS;
}

static void initializeFailures(void)
{
    int media[1] = { 1 };
    unsigned selected;
    W95STATUS open, s;
    long before = allocations;
    freshWorld();
    inNdis = 1;
    s = ((W95STATUS (*)(W95STATUS *, unsigned *, int *, unsigned, W95HANDLE, W95HANDLE))chars.InitializeHandler)(
        &open, &selected, media, 1, &block, (W95HANDLE)&tree);
    inNdis = 0;
    CHECK(s == W95_UNSUPPORTED_MEDIA);
    freshWorld(); haveDdb = 0;
    CHECK(initialize() == WKN_FAILURE && errorLogs == 1 && lastErrorCode == W95_ERROR_DRIVER_FAILURE);
    freshWorld(); vmmVersion = 0x30A;
    CHECK(initialize() == WKN_FAILURE);
    freshWorld(); anchor.Signature = 0;
    CHECK(initialize() == WKN_FAILURE);
    freshWorld(); anchor.Version = 1;
    CHECK(initialize() == WKN_FAILURE);
    freshWorld(); table.Size = WKN_HOST_BASE_SIZE - sizeof(void *);
    CHECK(initialize() == WKN_FAILURE && !findCalls);
    /* no value (a node of another device's key) and two adapters' nodes: none claimed */
    freshWorld(); configNode = 4;
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorCode == W95_ERROR_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls);
    CHECK(configReads == 1 && !configOpen);
    /* a malformed value, two adapters' nodes: none claimed */
    freshWorld(); tree[5].Value = "525400ABCDE";
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls);
    freshWorld(); tree[5].Value = "525400ABCDEF0";
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls);
    /* the configuration not opened, two adapters' nodes: none claimed */
    freshWorld(); configFails = 1;
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls && !configOpen);
    /* no value, and a walk CONFIGMG cut short (which could hide the other
     * adapter's node): none claimed, whichever service failed and where */
    {
        static const struct { char Op; W95DEVNODE Node; } cut[] = {
            { 'c', 2 }, { 's', 3 }, { 'p', 4 }, { 'i', 5 }, { 'c', 1 }, { 's', 5 }, { 'p', 6 }
        };
        unsigned i;
        for (i = 0; i < sizeof(cut) / sizeof(cut[0]); ++i) {
            freshWorld(); tree[5].Value = ""; tree[3].Id = "ROOT\\NET\\0001";
            cmFail = cut[i].Op; cmFailNode = cut[i].Node;
            CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls && !claimed);
        }
        /* the same failure with the value there: not walked, claimed */
        freshWorld(); cmFail = 'c'; cmFailNode = 2;
        if (claimedThen()) {
            CHECK(!memcmp(foundAddress, nodeAddress[1], 6));
            halt();
        }
    }
    /* no WKNDIS\ADAPTER node at all, and no value */
    freshWorld(); tree[5].Value = ""; tree[3].Id = "ROOT\\NET\\0001"; tree[5].Id = "ROOT\\NET\\0002";
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 2 && !findCalls);
    freshWorld(); findAnswer = WKN_ADAPTER_NOT_FOUND;
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 3);
    freshWorld(); claimAnswer = WKN_ADAPTER_NOT_FOUND;
    CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 4 && released);
    /* failed claims, more than the host has instances, leave none held */
    {
        int i;
        for (i = 0; i < 12; ++i) CHECK(initialize() == WKN_ADAPTER_NOT_FOUND && lastErrorValue == 4);
        claimAnswer = WKN_SUCCESS;
        CHECK(initialize() == WKN_SUCCESS);
        halt();
        for (i = 0; i < 8; ++i) CHECK(!reserved[i]);
    }
    freshWorld(); failAllocate = 1;
    CHECK(initialize() == WKN_RESOURCES);
    CHECK(allocations == before);
}

static void initializeFound(void)
{
    freshWorld();
    /* each node's value names its own adapter, the other node beside it */
    configNode = 3;
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[0], 6) && claimHasNumber && claimNumber == 3 && claimExact);
        CHECK(configReads == 1 && !configOpen);
        halt();
        CHECK(released);
    }
    freshWorld();
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[1], 6) && claimNumber == 7 && claimExact && claimInstance > 0);
        CHECK(!timerArmed && !ndisOutside && !configOpen);
        halt();
    }
    /* the value's length counting its NUL */
    freshWorld(); valueCountsNul = 1;
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[1], 6));
        halt();
    }
    /* no value (installed and started without a restart), one adapter's
     * node in the tree: that adapter, taken from the qualified id */
    freshWorld(); tree[5].Value = ""; tree[3].Id = "ROOT\\NET\\0001";
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[1], 6) && claimExact);
        halt();
    }
    /* no value, two nodes of one adapter (a stopped adapter's node beside
     * its new one): that adapter */
    freshWorld(); tree[5].Value = ""; tree[3].Id = "WKNDIS\\ADAPTER\\525400ABCDEF";
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[1], 6));
        halt();
    }
    /* a malformed value, one adapter's node: that node */
    freshWorld(); tree[5].Value = "XYZ"; tree[3].Id = "ROOT\\NET\\0001";
    if (claimedThen()) {
        CHECK(!memcmp(foundAddress, nodeAddress[1], 6));
        halt();
    }
}

static unsigned char payload[8][100];
static FBUF bufs[80][2];
static WKN_PACKET packets[80];
static WKN_PACKET *packet(unsigned i)
{
    memset(&packets[i], 0, sizeof(packets[i]));
    memset(payload[i % 8], (int)(0x40 + i), sizeof(payload[0]));
    bufs[i][0].Next = &bufs[i][1]; bufs[i][0].Va = payload[i % 8]; bufs[i][0].Length = 14;
    bufs[i][1].Next = NULL; bufs[i][1].Va = payload[i % 8] + 14; bufs[i][1].Length = 46;
    packets[i].Private.Head = &bufs[i][0];
    return &packets[i];
}

static void sends(void)
{
    unsigned i;
    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    for (i = 0; i < 3; ++i) CHECK(send(packet(i)) == WKN_PENDING);
    CHECK(sentCount == 3 && sentLength[0] == 60 && sentFrame[1][0] == 0x41 && sentFrame[1][59] == 0x41);
    /* completed by the host out of order, from outside the system's NDIS */
    client.SendDone(client.Context, sendCookie[1], WKN_SUCCESS);
    client.SendDone(client.Context, sendCookie[2], WKN_ADAPTER_REMOVED);
    CHECK(givenCount == 0 && timerArmed);
    fire();
    CHECK(givenCount == 0);              /* the first is not done: nothing yet */
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    fire();
    CHECK(givenCount == 3 && given[0].Packet == &packets[0] && given[1].Packet == &packets[1] && given[2].Packet == &packets[2]);
    CHECK(given[2].Status == WKN_FAILURE && given[0].Status == WKN_SUCCESS);
    /* a full table: refused for resources, released by a completion */
    givenCount = 0; sendCookies = 0;
    for (i = 0; i < 64; ++i) CHECK(send(packet(i)) == WKN_PENDING);
    CHECK(send(packet(64)) == WKN_RESOURCES);
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    fire();
    CHECK(givenCount == 2 && given[0].Kind == G_SEND && given[1].Kind == G_RESOURCES);
    for (i = 1; i < 64; ++i) client.SendDone(client.Context, sendCookie[i], WKN_SUCCESS);
    fire();
    CHECK(givenCount == 65);
    /* refused by the host at once: failed, the slot taken back */
    sendAnswer = WKN_RESOURCES;
    CHECK(send(packet(70)) == WKN_FAILURE);
    sendAnswer = WKN_PENDING; sendCookies = 0; givenCount = 0;
    CHECK(send(packet(71)) == WKN_PENDING);
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    fire();
    CHECK(givenCount == 1 && given[0].Packet == &packets[71]);
    CHECK(!ndisOutside);
    halt();
}

static void requestsAndResets(void)
{
    unsigned long done = 99, needed = 99, v = 0;
    unsigned short version = 0;
    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    /* the driver version is the translator's: NDIS 3.0 */
    CHECK(query(0, W95_OID_DRIVER_VERSION, &version, 2, &done, &needed) == WKN_SUCCESS && version == 0x0300 && done == 2 && !requests);
    CHECK(query(0, W95_OID_DRIVER_VERSION, &version, 1, &done, &needed) != WKN_SUCCESS && needed == 2);
    /* a query pending, its answer written by the host, completed from the timer */
    CHECK(query(0, W95_OID_MAC_OPTIONS, &v, 4, &done, &needed) == WKN_PENDING && requests == 1);
    v = 0x8000008FUL;                    /* the host writes the miniport's answer */
    client.RequestDone(client.Context, requestCookie, WKN_SUCCESS, 4, 0);
    CHECK(givenCount == 0);
    fire();
    CHECK(givenCount == 1 && given[0].Kind == G_QUERY && given[0].Status == WKN_SUCCESS && done == 4 && v == 0x0F);
    /* a set, completed with its status */
    givenCount = 0;
    CHECK(query(1, 0x0001010EUL, &v, 4, &done, &needed) == WKN_PENDING);
    client.RequestDone(client.Context, requestCookie, WKN_ADAPTER_REMOVED, 0, 0);
    fire();
    CHECK(givenCount == 1 && given[0].Kind == G_SET && given[0].Status == WKN_FAILURE);
    /* answered by the host at once */
    requestAnswer = WKN_SUCCESS;
    CHECK(query(0, 0x00010107UL, &v, 4, &done, &needed) == WKN_SUCCESS && done == 4);
    /* a stale completion of an earlier request is ignored */
    givenCount = 0;
    client.RequestDone(client.Context, (void *)1, WKN_SUCCESS, 0, 0);
    fire();
    CHECK(givenCount == 0);
    /* resets */
    {
        W95BOOL addressing = 1;
        W95STATUS s;
        inNdis = 1;
        s = ((W95STATUS (*)(W95BOOL *, void *))chars.ResetHandler)(&addressing, attributesContext);
        inNdis = 0;
        CHECK(s == WKN_PENDING && !addressing && resets == 1);
        client.ResetDone(client.Context, WKN_SUCCESS);
        fire();
        CHECK(givenCount == 1 && given[0].Kind == G_RESET && given[0].Status == WKN_SUCCESS);
        resetAnswer = WKN_RESET_IN_PROGRESS;
        inNdis = 1;
        s = ((W95STATUS (*)(W95BOOL *, void *))chars.ResetHandler)(&addressing, attributesContext);
        inNdis = 0;
        CHECK(s == WKN_SUCCESS);
        inNdis = 1;
        CHECK(!((W95BOOL (*)(void *))chars.CheckForHangHandler)(attributesContext));
        inNdis = 0;
    }
    /* withdrawn: sends and requests failed */
    client.Withdrawn(client.Context);
    CHECK(send(packet(0)) == WKN_FAILURE);
    CHECK(query(0, 0x00010107UL, &v, 4, &done, &needed) == WKN_FAILURE);
    CHECK(!ndisOutside);
    halt();
}

static void receives(void)
{
    unsigned char frame[100];
    unsigned i;
    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    for (i = 0; i < sizeof(frame); ++i) frame[i] = (unsigned char)i;
    transferOffset = 10; transferBytes = 20;
    client.Receive(client.Context, frame, sizeof(frame));
    CHECK(givenCount == 0);
    fire();
    CHECK(givenCount == 2 && given[0].Kind == G_RX && given[0].Length == 86 && given[0].Byte == 14 && given[1].Kind == G_RXDONE);
    /* the transfer: from the byte after the header, at its offset */
    CHECK(transferCount == 20 && transferred[0] == 24 && transferred[6] == 30 && transferred[7] == 31 && transferred[19] == 43);
    /* past the end: only what the frame has */
    givenCount = 0; transferOffset = 80; transferBytes = 50;
    client.Receive(client.Context, frame, sizeof(frame));
    fire();
    CHECK(transferCount == 6 && transferred[5] == 99);
    transferBytes = 0;
    /* runts and frames longer than an Ethernet frame are not taken */
    givenCount = 0;
    client.Receive(client.Context, frame, 13);
    fire();
    CHECK(givenCount == 0);
    /* the timer behind: sixteen frames waiting, the seventeenth lost */
    CHECK(Wkn95TestDropped(client.Context) == 0);
    for (i = 0; i < 17; ++i) queueFrame(i);
    CHECK(Wkn95TestDropped(client.Context) == 1);
    {
        int sets = timerSets;
        for (i = 0; i < 8; ++i) {
            unsigned at = 3 * i;
            CHECK(timerArmed);
            fire();
            CHECK(givenCount == at + 3 && given[at].Kind == G_RX && given[at].Byte == 2 * i &&
                given[at + 1].Kind == G_RX && given[at + 1].Byte == 2 * i + 1 && given[at + 2].Kind == G_RXDONE);
        }
        CHECK(!timerArmed && timerSets == sets + 7);
        fire();
        CHECK(givenCount == 24);
    }
    /* no filter yet: nothing indicated */
    givenCount = 0;
    block.EthDB = NULL;
    client.Receive(client.Context, frame, 60);
    fire();
    CHECK(givenCount == 0);
    block.EthDB = &filter;
    /* statuses: NDIS 3.1 has no media connect */
    client.Status(client.Context, WKN_MEDIA_CONNECT, NULL, 0);
    client.Status(client.Context, WKN_RESET_START, NULL, 0);
    client.StatusComplete(client.Context);
    fire();
    CHECK(givenCount == 2 && given[0].Kind == G_STATUS && given[0].Status == WKN_RESET_START && given[1].Kind == G_STATUSDONE);
    CHECK(!ndisOutside);
    halt();
}

static void receiveBatches(void)
{
    unsigned long value = 0, done = 0, needed = 0;
    unsigned i;
    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    CHECK(send(packet(0)) == WKN_PENDING);
    CHECK(query(0, 0x00010107UL, &value, 4, &done, &needed) == WKN_PENDING);
    queueFrame(1);
    queueFrame(2);
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    client.Status(client.Context, WKN_RESET_START, NULL, 0);
    client.RequestDone(client.Context, requestCookie, WKN_SUCCESS, 4, 0);
    queueFrame(3);
    client.Withdrawn(client.Context);
    CHECK(timerSets == 1);
    fire();
    CHECK(givenCount == 3 && given[0].Kind == G_RX && given[0].Byte == 1 &&
        given[1].Kind == G_RX && given[1].Byte == 2 && given[2].Kind == G_RXDONE);
    CHECK(timerArmed && timerSets == 2);
    fire();
    CHECK(givenCount == 8 && given[3].Kind == G_SEND && given[4].Kind == G_STATUS &&
        given[5].Kind == G_QUERY && done == 4 && !needed && given[6].Kind == G_RX &&
        given[6].Byte == 3 && given[7].Kind == G_RXDONE);
    CHECK(!timerArmed && timerSets == 2);
    halt();

    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    queueFrame(1);
    queueFrame(2);
    completeStatusInReceiveDone = 1;
    fire();
    CHECK(givenCount == 4 && given[2].Kind == G_RXDONE && given[3].Kind == G_STATUSDONE);
    CHECK(!timerArmed && timerSets == 1);
    halt();

    freshWorld();
    CHECK(initialize() == WKN_SUCCESS);
    for (i = 0; i < 64; ++i) CHECK(send(packet(i)) == WKN_PENDING);
    CHECK(send(packet(64)) == WKN_RESOURCES);
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    queueFrame(1);
    queueFrame(2);
    client.Status(client.Context, WKN_RESET_START, NULL, 0);
    client.StatusComplete(client.Context);
    queueFrame(3);
    queueFrame(4);
    client.Status(client.Context, WKN_RESET_END, NULL, 0);
    client.StatusComplete(client.Context);
    repostReceives = 3;
    fire();
    CHECK(givenCount == 5 && given[0].Kind == G_SEND && given[1].Kind == G_RX &&
        given[2].Kind == G_RX && given[3].Kind == G_RXDONE && given[4].Kind == G_RESOURCES);
    CHECK(timerArmed && timerSets == 2);
    fire();
    CHECK(givenCount == 9 && given[5].Kind == G_STATUS && given[5].Status == WKN_RESET_START &&
        given[6].Kind == G_RX && given[7].Kind == G_RX && given[8].Kind == G_RXDONE);
    CHECK(timerArmed && timerSets == 3);
    fire();
    CHECK(givenCount == 14 && given[9].Kind == G_STATUS && given[9].Status == WKN_RESET_END &&
        given[10].Kind == G_RX && given[11].Kind == G_RX && given[12].Kind == G_RXDONE && given[13].Kind == G_STATUSDONE);
    CHECK(timerArmed && timerSets == 4);
    fire();
    fire();
    CHECK(givenCount == 20 && !timerArmed && timerSets == 5);
    CHECK(!ndisOutside);
    halt();
}

static void halting(void)
{
    long before;
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    CHECK(send(packet(0)) == WKN_PENDING && send(packet(1)) == WKN_PENDING && send(packet(2)) == WKN_PENDING);
    /* the second completed by the host and not yet given; the others still out */
    client.SendDone(client.Context, sendCookie[1], WKN_SUCCESS);
    CHECK(timerArmed);
    halt();
    CHECK(released && !timerArmed);
    CHECK(givenCount == 3 && given[0].Packet == &packets[0] && given[0].Status == WKN_FAILURE &&
          given[1].Packet == &packets[1] && given[1].Status == WKN_SUCCESS && given[2].Packet == &packets[2] &&
          given[2].Status == WKN_FAILURE);
    CHECK(allocations == before);
    CHECK(!ndisOutside);

    freshWorld();
    before = allocations;
    table.ReleaseWithSendStatus = hReleaseAborted;
    CHECK(initialize() == WKN_SUCCESS);
    CHECK(send(packet(0)) == WKN_PENDING && send(packet(1)) == WKN_PENDING);
    client.SendDone(client.Context, sendCookie[0], WKN_SUCCESS);
    halt();
    CHECK(released && !timerArmed && allocations == before);
    CHECK(givenCount == 2 && given[0].Status == WKN_SUCCESS && given[1].Status == WKN_REQUEST_ABORTED);

    /* Nothing set at the halt and the cancel stopping nothing: the record freed. */
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    fire();
    CHECK(!timerArmed);
    cancelMisses = 1;
    halt();
    CHECK(released && allocations == before);

    /* Halt with a follow-up queued, both with and without cancellation. */
    {
        int missed;
        for (missed = 0; missed <= 1; ++missed) {
            unsigned i;
            freshWorld();
            before = allocations;
            CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
            for (i = 0; i < 6; ++i) queueFrame(i);
            fire();
            CHECK(timerArmed && timerSets == 2 && givenCount == 3);
            cancelMisses = missed;
            halt();
            CHECK(released && allocations == before + missed && timerArmed == missed);
            CHECK(givenCount == 8 && given[7].Kind == G_RXDONE);
            for (i = 0; i < 4; ++i)
                CHECK(given[3 + i].Kind == G_RX && given[3 + i].Byte == i + 2);
            fire();
            CHECK(givenCount == 8 && timerSets == 2 && !timerArmed);
        }
    }

    /* The halt while the timer's function runs (question 285): nothing
     * set, but the record kept for the function still in it. */
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    client.Status(client.Context, WKN_RESET_START, 0, 0);
    CHECK(timerArmed);
    cancelMisses = 1;
    haltInStatus = 1;
    fire();
    CHECK(released && !haltInStatus && allocations == before + 1);
    CHECK(!ndisOutside);

    /* A halt reached by NdisSetTimer during the re-arm keeps the record. */
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    queueFrame(0);
    queueFrame(1);
    queueFrame(2);
    haltInTimerSet = 1;
    fire();
    CHECK(released && !haltInTimerSet && !timerArmed && allocations == before + 1);
    CHECK(timerSets == 2 && givenCount == 5 && given[3].Kind == G_RX && given[3].Byte == 2 &&
        given[4].Kind == G_RXDONE);
    CHECK(!ndisOutside);

    /* The halt inside a status the timer's function gives after a frame: the
     * function gives nothing more once the halt has returned, no completion
     * of the frame's batch and no status completion. */
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    {
        unsigned char frame[60];
        memset(frame, 0, sizeof(frame));
        transferBytes = 0;
        client.Receive(client.Context, frame, sizeof(frame));
    }
    client.Status(client.Context, WKN_RESET_START, 0, 0);
    client.StatusComplete(client.Context);
    CHECK(timerArmed);
    cancelMisses = 1;
    haltInStatus = 1;
    givenAtHalt = 0;
    fire();
    CHECK(released && !haltInStatus && allocations == before + 1);
    CHECK(givenAtHalt >= 2 && givenCount == givenAtHalt);
    CHECK(!ndisOutside);

    /* Halt inside receive completion drains the remaining frames once. */
    freshWorld();
    before = allocations;
    CHECK(initialize() == WKN_SUCCESS && allocations == before + 1);
    {
        unsigned i;
        for (i = 0; i < 6; ++i) queueFrame(i);
    }
    client.StatusComplete(client.Context);
    haltInDone = 1;
    givenAtHalt = 0;
    fire();
    CHECK(released && !haltInDone && allocations == before + 1);
    CHECK(givenAtHalt == 8 && givenCount == 8 && !timerArmed && timerSets == 1);
    CHECK(given[2].Kind == G_RXDONE && given[3].Kind == G_RX && given[3].Byte == 2 &&
        given[4].Kind == G_RX && given[4].Byte == 3 && given[5].Kind == G_RX && given[5].Byte == 4 &&
        given[6].Kind == G_RX && given[6].Byte == 5 && given[7].Kind == G_RXDONE);
    CHECK(!ndisOutside);
}

int main(void)
{
    registration();
    pure();
    initializeFailures();
    initializeFound();
    sends();
    requestsAndResets();
    receives();
    receiveBatches();
    halting();
    printf("wkn95_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
