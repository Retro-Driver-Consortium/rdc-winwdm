/* Host test of WKNWPAP.SYS, the supplicant's door on Windows 2000 (src/ndis/
 * wknwpap.c, design record 0036, section 3.3): the protocol driver built for
 * the build host with -DWKN_DOOR_PROTOCOL over the test kernel
 * (qa/wkndis_kern.c) and a model of the system's NDIS. The model keeps the
 * registered characteristics, opens and closes a binding to one 802.11
 * adapter, and answers NdisRequest and NdisSend at once, pending for the
 * test to complete, or completing inside the call on the same processor, as
 * a deserialized miniport may; the protocol's operations come from a DPC
 * with no lock held, so an inside completion must not deadlock.
 *
 * Each scenario runs in a process of its own under many seeds; a scenario
 * fails on a broken check, a fault, a deadlock or a wait past a virtual
 * minute.
 *
 * Usage: wknwpap_test [seeds [scenario]]
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include "ndis.h"
#include "wkndis_kern.h"
#include "../include/wknwpaif.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define T_OID_PERMANENT 0x01010101UL
#define T_OID_CURRENT   0x01010102UL
#define T_OID_VENDOR    0x0001010DUL
#define T_OID_FILTER    0x0001010EUL
#define T_OID_LOOKAHEAD 0x0001010FUL
#define T_OID_BSSID     0x0D010101UL
#define T_OID_SSID      0x0D010102UL
#define T_OID_AUTH      0x0D010118UL
#define T_OID_ADD_KEY   0x0D01011DUL
#define T_EAPOL         0x888E

enum { MODE_NOW, MODE_PEND, MODE_INSIDE };

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

/* The one protocol NdisRegisterProtocol kept. */
static NDIS_PROTOCOL_CHARACTERISTICS chars;
static PDRIVER_OBJECT driver;
static PDEVICE_OBJECT doorDevice;
static long basePool, baseMdl, baseDevice;

/* The model's 802.11 miniport and how the system's NDIS behaves for it. */
static unsigned char mac[6];
static const unsigned char wifiAp[6] = { 0x00, 0x0C, 0x41, 0x11, 0x22, 0x33 };
static int wireless;
static int openFails, openPends, closePends;
static int reqMode, sendMode;
static char mlog[256];                   /* 'F' a frame given, 'K' a key set given */
static unsigned mlogged;
static unsigned modelRequests, modelSends, modelCloses;
static ULONG modelFilter, modelLookahead, auth;
static int lastSendLoopback, modelReqOut;
static NDIS_HANDLE openContext;

typedef struct PREQ { struct PREQ *Next; NDIS_HANDLE Handle; PNDIS_REQUEST Req; NDIS_STATUS Status; } PREQ;
static PREQ *preqHead, *preqTail;
typedef struct PSEND { struct PSEND *Next; NDIS_HANDLE Handle; PNDIS_PACKET Packet; } PSEND;
static PSEND *psendHead, *psendTail;

static struct { int Pending; NDIS_HANDLE Context; } pendOpen;
static struct { int Pending; NDIS_HANDLE Handle; } pendClose;

static void mnote(char c) { if (mlogged < sizeof(mlog) - 1) mlog[mlogged++] = c; }

static void modelBindAdd(NDIS_HANDLE ctx)
{
    if (openContext) kern_fail("a second binding opened at once");
    openContext = ctx;
}

static void modelBindRemove(NDIS_HANDLE ctx)
{
    KCHECK(openContext == ctx);
    openContext = NULL;
}

static NDIS_HANDLE modelContext(void) { return openContext; }

/* The miniport's answer to an OID, as wkndis_test.c's wifiRequest does. */
static NDIS_STATUS answerRequest(int set, ULONG oid, PVOID buffer, ULONG length, PULONG done, PULONG needed)
{
    static const char name[] = "Test 802.11 adapter";
    *needed = 0;
    *done = 0;
    if (!set) {
        if (oid == T_OID_PERMANENT || oid == T_OID_CURRENT) {
            if (length < 6) { *needed = 6; return NDIS_STATUS_FAILURE; }
            memcpy(buffer, mac, 6);
            *done = 6;
        } else if (oid == T_OID_VENDOR) {
            ULONG n = length < sizeof(name) ? length : sizeof(name);
            memcpy(buffer, name, n);
            *done = n;
        } else if (oid == T_OID_BSSID) {
            if (!wireless) return NDIS_STATUS_NOT_SUPPORTED;
            if (length < 6) return NDIS_STATUS_FAILURE;
            memcpy(buffer, wifiAp, 6);
            *done = 6;
        } else if (oid == T_OID_SSID) {
            if (!wireless) return NDIS_STATUS_NOT_SUPPORTED;
            if (length < 36) return NDIS_STATUS_FAILURE;
            memset(buffer, 0x53, 36);
            *done = 36;
        } else if (oid == T_OID_AUTH) {
            if (length < 4) return NDIS_STATUS_FAILURE;
            memcpy(buffer, &auth, 4);
            *done = 4;
        } else {
            return NDIS_STATUS_NOT_SUPPORTED;
        }
        return NDIS_STATUS_SUCCESS;
    }
    if (oid == T_OID_ADD_KEY) mnote('K');
    if (oid == T_OID_AUTH && length >= 4) memcpy(&auth, buffer, 4);
    if (oid == T_OID_FILTER && length >= 4) modelFilter = *(unsigned int *)buffer;
    if (oid == T_OID_LOOKAHEAD && length >= 4) modelLookahead = *(unsigned int *)buffer;
    *done = length;
    return NDIS_STATUS_SUCCESS;
}

/* A pending open and close complete from another processor, as the system's
 * NDIS does. */
static void openCompleter(void *x)
{
    NDIS_HANDLE ctx = pendOpen.Context;
    (void)x;
    kern_sleep(1);
    modelBindAdd(ctx);
    pendOpen.Pending = 0;
    chars.OpenAdapterCompleteHandler(ctx, NDIS_STATUS_SUCCESS, 0);
}

static void closeCompleter(void *x)
{
    NDIS_HANDLE h = pendClose.Handle;
    (void)x;
    kern_sleep(1);
    modelBindRemove(h);
    pendClose.Pending = 0;
    chars.CloseAdapterCompleteHandler(h, NDIS_STATUS_SUCCESS);
}

/* ------------------------------------------------------------ the system's NDIS */

VOID NdisRegisterProtocol(PNDIS_STATUS Status, PNDIS_HANDLE NdisProtocolHandle,
    PNDIS_PROTOCOL_CHARACTERISTICS ProtocolCharacteristics, UINT CharacteristicsLength)
{
    (void)CharacteristicsLength;
    chars = *ProtocolCharacteristics;
    *NdisProtocolHandle = (NDIS_HANDLE)(ULONG_PTR)1;
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisOpenAdapter(PNDIS_STATUS Status, PNDIS_STATUS OpenErrorStatus, PNDIS_HANDLE NdisBindingHandle,
    PUINT SelectedMediumIndex, PNDIS_MEDIUM MediumArray, UINT MediumArraySize, NDIS_HANDLE NdisProtocolHandle,
    NDIS_HANDLE ProtocolBindingContext, PNDIS_STRING AdapterName, UINT OpenOptions, PVOID AddressingInformation)
{
    (void)NdisProtocolHandle; (void)AdapterName; (void)OpenOptions; (void)AddressingInformation;
    KCHECK(MediumArraySize >= 1 && MediumArray[0] == NdisMedium802_3);
    *NdisBindingHandle = ProtocolBindingContext;
    if (SelectedMediumIndex) *SelectedMediumIndex = 0;
    if (OpenErrorStatus) *OpenErrorStatus = 0;
    if (openFails) { *Status = NDIS_STATUS_FAILURE; return; }
    if (openPends) {
        pendOpen.Context = ProtocolBindingContext;
        pendOpen.Pending = 1;
        *Status = NDIS_STATUS_PENDING;
        kern_spawn(openCompleter, NULL, "open");
        return;
    }
    modelBindAdd(ProtocolBindingContext);
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisCloseAdapter(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle)
{
    ++modelCloses;
    if (closePends) {
        pendClose.Handle = NdisBindingHandle;
        pendClose.Pending = 1;
        *Status = NDIS_STATUS_PENDING;
        kern_spawn(closeCompleter, NULL, "close");
        return;
    }
    modelBindRemove(NdisBindingHandle);
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisRequest(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle, PNDIS_REQUEST Req)
{
    NDIS_STATUS s;
    ULONG done, needed, oid, length;
    PVOID buffer;
    int set = Req->RequestType == NdisRequestSetInformation;
    if (openContext != NdisBindingHandle) { *Status = NDIS_STATUS_ADAPTER_REMOVED; return; }
    if (modelReqOut) kern_fail("a second request given while one is out");
    modelReqOut = 1;
    ++modelRequests;
    if (set) {
        oid = Req->DATA.SET_INFORMATION.Oid;
        buffer = Req->DATA.SET_INFORMATION.InformationBuffer;
        length = Req->DATA.SET_INFORMATION.InformationBufferLength;
    } else {
        oid = Req->DATA.QUERY_INFORMATION.Oid;
        buffer = Req->DATA.QUERY_INFORMATION.InformationBuffer;
        length = Req->DATA.QUERY_INFORMATION.InformationBufferLength;
    }
    s = answerRequest(set, oid, buffer, length, &done, &needed);
    if (set) {
        Req->DATA.SET_INFORMATION.BytesRead = done;
        Req->DATA.SET_INFORMATION.BytesNeeded = needed;
    } else {
        Req->DATA.QUERY_INFORMATION.BytesWritten = done;
        Req->DATA.QUERY_INFORMATION.BytesNeeded = needed;
    }
    if (reqMode == MODE_INSIDE) {
        *Status = NDIS_STATUS_PENDING;
        modelReqOut = 0;
        chars.RequestCompleteHandler(NdisBindingHandle, Req, s);
        return;
    }
    if (reqMode == MODE_PEND) {
        PREQ *p = calloc(1, sizeof(*p));
        p->Handle = NdisBindingHandle;
        p->Req = Req;
        p->Status = s;
        if (preqTail) preqTail->Next = p; else preqHead = p;
        preqTail = p;
        *Status = NDIS_STATUS_PENDING;
        return;
    }
    modelReqOut = 0;
    *Status = s;
}

VOID NdisSend(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle, PNDIS_PACKET Packet)
{
    if (openContext != NdisBindingHandle) { *Status = NDIS_STATUS_ADAPTER_REMOVED; return; }
    ++modelSends;
    lastSendLoopback = (Packet->Private.Flags & NDIS_FLAGS_DONT_LOOPBACK) != 0;
    mnote('F');
    if (sendMode == MODE_INSIDE) {
        *Status = NDIS_STATUS_PENDING;
        chars.SendCompleteHandler(NdisBindingHandle, Packet, NDIS_STATUS_SUCCESS);
        return;
    }
    if (sendMode == MODE_PEND) {
        PSEND *p = calloc(1, sizeof(*p));
        p->Handle = NdisBindingHandle;
        p->Packet = Packet;
        if (psendTail) psendTail->Next = p; else psendHead = p;
        psendTail = p;
        *Status = NDIS_STATUS_PENDING;
        return;
    }
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisAllocatePacketPool(PNDIS_STATUS Status, PNDIS_HANDLE PoolHandle, UINT NumberOfDescriptors,
    UINT ProtocolReservedLength)
{
    (void)NumberOfDescriptors; (void)ProtocolReservedLength;
    *PoolHandle = ExAllocatePoolWithTag(NonPagedPool, 16, 0x504C4F4F);
    *Status = *PoolHandle ? NDIS_STATUS_SUCCESS : NDIS_STATUS_RESOURCES;
}

VOID NdisAllocatePacket(PNDIS_STATUS Status, PNDIS_PACKET *Packet, NDIS_HANDLE PoolHandle)
{
    PNDIS_PACKET p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), 0x504B5450);
    (void)PoolHandle;
    if (!p) { *Packet = NULL; *Status = NDIS_STATUS_RESOURCES; return; }
    memset(p, 0, sizeof(*p));
    *Packet = p;
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisFreePacket(PNDIS_PACKET Packet) { ExFreePool(Packet); }

VOID NdisAllocateBufferPool(PNDIS_STATUS Status, PNDIS_HANDLE PoolHandle, UINT NumberOfDescriptors)
{
    (void)NumberOfDescriptors;
    *PoolHandle = ExAllocatePoolWithTag(NonPagedPool, 16, 0x46425542);
    *Status = *PoolHandle ? NDIS_STATUS_SUCCESS : NDIS_STATUS_RESOURCES;
}

VOID NdisAllocateBuffer(PNDIS_STATUS Status, PNDIS_BUFFER *Buffer, NDIS_HANDLE PoolHandle, PVOID VirtualAddress,
    UINT Length)
{
    PMDL m = IoAllocateMdl(VirtualAddress, Length, FALSE, FALSE, NULL);
    (void)PoolHandle;
    if (!m) { *Buffer = NULL; *Status = NDIS_STATUS_RESOURCES; return; }
    MmBuildMdlForNonPagedPool(m);
    *Buffer = m;
    *Status = NDIS_STATUS_SUCCESS;
}

VOID NdisFreeBuffer(PNDIS_BUFFER Buffer) { IoFreeMdl(Buffer); }
VOID NdisFreeBufferPool(NDIS_HANDLE PoolHandle) { ExFreePool(PoolHandle); }
VOID NdisFreePacketPool(NDIS_HANDLE PoolHandle) { ExFreePool(PoolHandle); }

VOID NdisChainBufferAtFront(PNDIS_PACKET Packet, PNDIS_BUFFER Buffer)
{
    Packet->Private.Head = Packet->Private.Tail = Buffer;
    Packet->Private.Count = 1;
    Packet->Private.TotalLength = Buffer->ByteCount;
}

VOID NdisSetPacketFlags(PNDIS_PACKET Packet, UINT Flags) { Packet->Private.Flags |= Flags; }

/* ------------------------------------------------------------ the door's controls */

typedef struct { WKN_WPA_OID_REQUEST H; unsigned char Data[64]; } DOID;
typedef struct { WKN_WPA_OID_REPLY H; unsigned char Data[64]; } DOIDR;
typedef struct { WKN_WPA_SEND_REQUEST H; unsigned char Frame[64]; } DSEND;
typedef struct { WKN_WPA_EVENT H; unsigned char Data[WKN_WPA_MAX_FRAME]; } DEVENT;

static ULONG dctl(PFILE_OBJECT f, ULONG code, const void *in, ULONG inLength, void *out, ULONG outLength)
{
    ULONG_PTR info = 0;
    NTSTATUS s = kern_ioctl(doorDevice, f, code, in, inLength, out, outLength, &info);
    if (!NT_SUCCESS(s)) kern_fail("control %08lx failed %08x", (unsigned long)code, (unsigned)s);
    KCHECK(info >= sizeof(WKN_WPA_REPLY));
    return ((WKN_WPA_REPLY *)out)->Result;
}

static PFILE_OBJECT dopen(void)
{
    PFILE_OBJECT f = kern_file();
    KCHECK(kern_open(doorDevice, f, UserMode) == STATUS_SUCCESS);
    return f;
}

static void dclose(PFILE_OBJECT f)
{
    KCHECK(kern_cleanup(doorDevice, f) == STATUS_SUCCESS);
    KCHECK(kern_close(doorDevice, f) == STATUS_SUCCESS);
    KCHECK(f->FsContext == NULL);
    free(f);
}

/* A session on adapter 0: the control handle in *control, the event handle
 * in *events; its token. */
static ULONG dsession(PFILE_OBJECT *control, PFILE_OBJECT *events)
{
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY r;
    WKN_WPA_ATTACH_REQUEST at;
    WKN_WPA_REPLY ar;
    *control = dopen();
    *events = dopen();
    o.Adapter = 0;
    KCHECK(dctl(*control, WKN_WPA_OPEN, &o, sizeof(o), &r, sizeof(r)) == WKN_WPA_OK);
    KCHECK(r.Token != 0 && !memcmp(r.Current, mac, 6) && !memcmp(r.Permanent, mac, 6));
    at.Token = r.Token;
    KCHECK(dctl(*events, WKN_WPA_ATTACH, &at, sizeof(at), &ar, sizeof(ar)) == WKN_WPA_OK && ar.Epoch == 1);
    return r.Token;
}

static ULONG dquery(PFILE_OBJECT f, ULONG epoch, ULONG oid, ULONG length, DOIDR *r)
{
    DOID q;
    memset(&q, 0, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Oid = oid;
    q.H.Length = length;
    return dctl(f, WKN_WPA_QUERY, &q, sizeof(q.H), r, sizeof(r->H) + length);
}

static PIRP dqueryStart(PFILE_OBJECT f, ULONG epoch, ULONG oid, ULONG length)
{
    DOID q;
    memset(&q, 0, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Oid = oid;
    q.H.Length = length;
    return kern_ioctl_start(doorDevice, f, WKN_WPA_QUERY, &q, sizeof(q.H), sizeof(WKN_WPA_OID_REPLY) + length);
}

static ULONG dqueryEnd(PIRP irp, DOIDR *r)
{
    ULONG_PTR info;
    KCHECK(kern_ioctl_end(irp, r, sizeof(*r), &info) == STATUS_SUCCESS && info >= sizeof(WKN_WPA_REPLY));
    return r->H.Reply.Result;
}

static PIRP dsetStart(PFILE_OBJECT f, ULONG epoch, ULONG oid, unsigned char tag)
{
    DOID q;
    memset(&q, tag, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Oid = oid;
    q.H.Length = 32;
    q.H.Reserved = 0;
    return kern_ioctl_start(doorDevice, f, WKN_WPA_SET, &q, sizeof(q.H) + 32, sizeof(WKN_WPA_OID_REPLY));
}

static ULONG dsetEnd(PIRP irp, WKN_WPA_OID_REPLY *r)
{
    ULONG_PTR info;
    KCHECK(kern_ioctl_end(irp, r, sizeof(*r), &info) == STATUS_SUCCESS && info >= sizeof(WKN_WPA_REPLY));
    return r->Reply.Result;
}

/* An EAPOL frame from the adapter's address; its sequence in *sequence. */
static ULONG dsend(PFILE_OBJECT f, ULONG epoch, unsigned char tag, ULONG *sequence)
{
    DSEND q;
    WKN_WPA_SEND_REPLY r;
    ULONG result;
    memset(&q, tag, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Length = 60;
    memcpy(q.Frame, wifiAp, 6);
    memcpy(q.Frame + 6, mac, 6);
    q.Frame[12] = 0x88;
    q.Frame[13] = 0x8E;
    result = dctl(f, WKN_WPA_SEND, &q, sizeof(q.H) + 60, &r, sizeof(r));
    if (sequence) *sequence = r.Sequence;
    return result;
}

static ULONG dwait(PFILE_OBJECT events, DEVENT *e)
{
    return dctl(events, WKN_WPA_WAIT, NULL, 0, e, sizeof(*e));
}

/* Waits for the next event that is not "none", up to tries waits. */
static ULONG dnext(PFILE_OBJECT events, DEVENT *e, unsigned tries)
{
    ULONG r = WKN_WPA_NONE;
    while (tries-- && (r = dwait(events, e)) == WKN_WPA_NONE) ;
    return r;
}

/* The miniport indicates a frame of this type through the protocol's receive
 * handler: whole in the look-ahead, or one byte short. */
static NDIS_STATUS modelReceive(int type, unsigned char tag, int whole)
{
    unsigned char h[14], la[60];
    UINT packetSize = 46;
    memset(h, 0, sizeof(h));
    memcpy(h, mac, 6);
    memcpy(h + 6, wifiAp, 6);
    h[12] = (unsigned char)(type >> 8);
    h[13] = (unsigned char)type;
    memset(la, tag, sizeof(la));
    return chars.ReceiveHandler(modelContext(), NULL, h, 14, la, whole ? packetSize : packetSize - 1, packetSize);
}

/* ------------------------------------------------------------ the rig */

static void wifiDefaults(void)
{
    static const unsigned char m[6] = { 0x02, 0x00, 0x4C, 0x4F, 0x4F, 0x50 };
    memcpy(mac, m, 6);
    wireless = 1;
}

static void modelDefaults(void)
{
    openFails = openPends = closePends = 0;
    reqMode = MODE_NOW;
    sendMode = MODE_NOW;
    mlogged = 0;
    memset(mlog, 0, sizeof(mlog));
    modelRequests = modelSends = modelCloses = 0;
    modelFilter = modelLookahead = 0;
    modelReqOut = 0;
    lastSendLoopback = 0;
    auth = 0;
    preqHead = preqTail = NULL;
    psendHead = psendTail = NULL;
    openContext = NULL;
    pendOpen.Pending = 0;
    pendClose.Pending = 0;
}

static void modelStart(void)
{
    driver = kern_make_driver();
    KCHECK(DriverEntry(driver, NULL) == STATUS_SUCCESS);
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    KCHECK(doorDevice != NULL);
    basePool = kern_outstanding(KM_POOL);
    baseMdl = kern_outstanding(KM_MDL);
    baseDevice = kern_outstanding(KM_DEVICE);
}

static void modelBind(void)
{
    NDIS_STATUS s;
    NDIS_STRING name;
    RtlInitUnicodeString(&name, L"adapter0");
    chars.BindAdapterHandler(&s, NULL, &name, NULL, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
}

static void unbinderBody(void *x)
{
    NDIS_STATUS s;
    (void)x;
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
}

static void modelCompleteSend(NDIS_STATUS status)
{
    PSEND *p = psendHead;
    KCHECK(p != NULL);
    psendHead = p->Next;
    if (!psendHead) psendTail = NULL;
    chars.SendCompleteHandler(p->Handle, p->Packet, status);
    free(p);
}

static void modelCompleteRequest(void)
{
    PREQ *p = preqHead;
    KCHECK(p != NULL);
    preqHead = p->Next;
    if (!preqHead) preqTail = NULL;
    modelReqOut = 0;
    chars.RequestCompleteHandler(p->Handle, p->Req, p->Status);
    free(p);
}

static void noLeaks(void)
{
    kern_quiesce();
    if (kern_outstanding(KM_POOL) != basePool) kern_fail("%ld pool blocks left over", kern_outstanding(KM_POOL) - basePool);
    if (kern_outstanding(KM_MDL) != baseMdl) kern_fail("%ld MDLs left over", kern_outstanding(KM_MDL) - baseMdl);
    if (kern_outstanding(KM_DEVICE) != baseDevice) kern_fail("%ld device allocations left over", kern_outstanding(KM_DEVICE) - baseDevice);
}

/* ------------------------------------------------------------ scenarios */

/* DriverEntry; a binding on 802.3, its permanent address read, its look-ahead
 * and filter set, the door's List; an adapter answering no 802.11 OID not
 * bound and its open closed; an open that fails. */
static void sBind(void *x)
{
    NDIS_STATUS bindStatus;
    NDIS_STRING name;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
    PFILE_OBJECT f;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    KCHECK(kern_link("\\DosDevices\\WKNWPA") && !strcmp(kern_link("\\DosDevices\\WKNWPA"), "\\Device\\WkNdisWpa"));
    openPends = 1;
    RtlInitUnicodeString(&name, L"adapter0");
    chars.BindAdapterHandler(&bindStatus, NULL, &name, NULL, NULL);
    KCHECK(bindStatus == NDIS_STATUS_SUCCESS);
    KCHECK(modelLookahead == 512 && modelFilter == 1);
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(list.H.Total == 1 && list.H.Count == 1 && list.A[0].Wireless == WKN_WPA_YES);
    KCHECK(!memcmp(list.A[0].Permanent, mac, 6) && !memcmp(list.A[0].Current, mac, 6));
    KCHECK(!strcmp(list.A[0].Description, "Test 802.11 adapter"));
    dclose(f);
    {
        NDIS_STATUS s;
        chars.UnbindAdapterHandler(&s, modelContext(), NULL);
        KCHECK(s == NDIS_STATUS_SUCCESS);
    }
    KCHECK(modelCloses == 1);
    wireless = 0;
    openPends = 0;
    RtlInitUnicodeString(&name, L"adapter0");
    chars.BindAdapterHandler(&bindStatus, NULL, &name, NULL, NULL);
    KCHECK(bindStatus == NDIS_STATUS_NOT_SUPPORTED);
    KCHECK(modelCloses == 2 && openContext == NULL);
    wireless = 1;
    openFails = 1;
    RtlInitUnicodeString(&name, L"adapter0");
    chars.BindAdapterHandler(&bindStatus, NULL, &name, NULL, NULL);
    KCHECK(bindStatus == NDIS_STATUS_FAILURE);
    KCHECK(openContext == NULL && modelCloses == 2);
    noLeaks();
}

/* A session: a query and a set, a refused OID never reaching the model, a
 * frame sent marked DONT_LOOPBACK, a frame received whole in the look-ahead
 * given to the Wait, another type and one not whole not taken. */
static void sControls(void *x)
{
    PFILE_OBJECT control, events;
    DOIDR qr;
    WKN_WPA_OID_REPLY sr;
    DEVENT e;
    ULONG seq, requests;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS && qr.H.Reply.NdisStatus == NDIS_STATUS_SUCCESS);
    KCHECK(qr.H.Done == 6 && !memcmp(qr.Data, wifiAp, 6) && qr.H.Reply.Epoch == 1);
    requests = modelRequests;
    KCHECK(dquery(control, 1, T_OID_ADD_KEY, 32, &qr) == WKN_WPA_REFUSED);
    KCHECK(dquery(control, 1, T_OID_FILTER, 4, &qr) == WKN_WPA_REFUSED);
    KCHECK(modelRequests == requests);
    KCHECK(dsetEnd(dsetStart(control, 1, T_OID_AUTH, 0), &sr) == WKN_WPA_NDIS && sr.Reply.NdisStatus == NDIS_STATUS_SUCCESS);
    KCHECK(dsend(control, 1, 0x31, &seq) == WKN_WPA_OK && seq == 1);
    for (i = 0; i < 1000 && modelSends < 1; ++i) kern_sleep(1);
    KCHECK(modelSends == 1 && lastSendLoopback == 1);
    KCHECK(modelReceive(T_EAPOL, 0x42, 1) == NDIS_STATUS_SUCCESS);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_FRAME && e.H.Length == 60 && e.Data[14] == 0x42);
    KCHECK(modelReceive(0x0800, 0x43, 1) == NDIS_STATUS_NOT_ACCEPTED);
    KCHECK(dwait(events, &e) == WKN_WPA_NONE);
    KCHECK(modelReceive(T_EAPOL, 0x44, 0) == NDIS_STATUS_NOT_ACCEPTED);
    KCHECK(dwait(events, &e) == WKN_WPA_NONE);
    dclose(events);
    dclose(control);
    noLeaks();
}

/* A send and a request completed inside NdisSend and NdisRequest on the same
 * processor: no deadlock, each answered once. */
static void sInside(void *x)
{
    PFILE_OBJECT control, events;
    DOIDR qr;
    ULONG seq;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    reqMode = MODE_INSIDE;
    sendMode = MODE_INSIDE;
    KCHECK(dsend(control, 1, 0x31, &seq) == WKN_WPA_OK && seq == 1);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS && qr.H.Done == 6 && !memcmp(qr.Data, wifiAp, 6));
    for (i = 0; i < 1000 && modelSends < 1; ++i) kern_sleep(1);
    KCHECK(modelSends == 1 && mlogged == 1 && mlog[0] == 'F');
    KCHECK(preqHead == NULL && psendHead == NULL);
    dclose(events);
    dclose(control);
    noLeaks();
}

/* The send fence: a key set held behind a pending frame, given once it
 * completes; a frame failing spoils the epoch and its key set never reaches
 * the model. */
static void sFence(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    PIRP key, key2;
    ULONG seq;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    sendMode = MODE_PEND;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK && seq == 1);
    for (i = 0; i < 1000 && !psendHead; ++i) kern_sleep(1);
    KCHECK(psendHead != NULL);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x77);
    for (i = 0; i < 50; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key) && strchr(mlog, 'K') == NULL);
    modelCompleteSend(NDIS_STATUS_SUCCESS);
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_NDIS && sr.Reply.NdisStatus == NDIS_STATUS_SUCCESS);
    KCHECK(!strcmp(mlog, "FK"));
    KCHECK(dsend(control, 1, 0x06, &seq) == WKN_WPA_OK && seq == 2);
    for (i = 0; i < 1000 && !psendHead; ++i) kern_sleep(1);
    key2 = dsetStart(control, 1, T_OID_ADD_KEY, 0x78);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key2));
    modelCompleteSend(NDIS_STATUS_FAILURE);
    KCHECK(dsetEnd(key2, &sr) == WKN_WPA_EARLIER_FAILED);
    KCHECK(!strcmp(mlog, "FKF"));
    dclose(events);
    dclose(control);
    noLeaks();
}

/* A reset's start and end around the controls; a failed reset's end closed
 * until an unbinding and a new binding of the same address. */
static void sReset(void *x)
{
    PFILE_OBJECT control, events;
    DOIDR qr;
    DEVENT e;
    ULONG failure;
    int t;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    chars.StatusHandler(modelContext(), NDIS_STATUS_RESET_START, NULL, 0);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_RESETTING);
    chars.StatusHandler(modelContext(), NDIS_STATUS_RESET_END, NULL, 0);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS);
    chars.StatusHandler(modelContext(), NDIS_STATUS_RESET_START, NULL, 0);
    failure = NDIS_STATUS_FAILURE;
    chars.StatusHandler(modelContext(), NDIS_STATUS_RESET_END, &failure, 4);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_RESETTING);
    t = kern_spawn(unbinderBody, NULL, "unbind");
    while (!kern_done(t)) kern_sleep(1);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE && (e.H.State & WKN_WPA_STATE_WITHDRAWN));
    modelBind();
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE && (e.H.State & WKN_WPA_STATE_RETURNED));
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS);
    dclose(events);
    dclose(control);
    noLeaks();
}

/* An unbinding with a request and a frame still out: it waits for their
 * completions, then closes; the session told of the withdrawal. */
static void sUnbind(void *x)
{
    PFILE_OBJECT control, events;
    DOIDR qr;
    DEVENT e;
    ULONG seq;
    PIRP qirp;
    unsigned i;
    int t;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    reqMode = MODE_PEND;
    sendMode = MODE_PEND;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK && seq == 1);
    qirp = dqueryStart(control, 1, T_OID_BSSID, 6);
    for (i = 0; i < 1000 && (!psendHead || !preqHead); ++i) kern_sleep(1);
    KCHECK(psendHead != NULL && preqHead != NULL);
    KCHECK(!kern_ioctl_done(qirp));
    t = kern_spawn(unbinderBody, NULL, "unbind");
    kern_sleep(5);
    KCHECK(!kern_done(t) && modelCloses == 0);
    modelCompleteSend(NDIS_STATUS_SUCCESS);
    kern_sleep(5);
    KCHECK(!kern_done(t) && modelCloses == 0);   /* the request is still out: not closed yet */
    modelCompleteRequest();
    while (!kern_done(t)) kern_sleep(1);
    /* Closed once, after both, and nothing of the binding left in the model. */
    KCHECK(modelCloses == 1 && openContext == NULL && modelReqOut == 0);
    KCHECK(!preqHead && !preqTail && !psendHead && !psendTail);
    KCHECK(dqueryEnd(qirp, &qr) == WKN_WPA_NDIS);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE && (e.H.State & WKN_WPA_STATE_WITHDRAWN));
    dclose(events);
    dclose(control);
    noLeaks();
}

/* A key set pending in the model when the control handle is cleaned up:
 * answered "ended" once the model completes it. */
static void sLate(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    PIRP key;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    reqMode = MODE_PEND;
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x55);
    for (i = 0; i < 1000 && !preqHead; ++i) kern_sleep(1);
    KCHECK(preqHead != NULL && !kern_ioctl_done(key));
    KCHECK(kern_cleanup(doorDevice, control) == STATUS_SUCCESS);
    KCHECK(!kern_ioctl_done(key));
    modelCompleteRequest();
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_ENDED);
    KCHECK(kern_close(doorDevice, control) == STATUS_SUCCESS);
    free(control);
    dclose(events);
    noLeaks();
}

/* Two requests queued, given to the miniport one at a time (the system's
 * NDIS orders one binding's requests). */
static void sRequestOrder(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    PIRP key, key2;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    modelBind();
    dsession(&control, &events);
    reqMode = MODE_PEND;
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x55);
    key2 = dsetStart(control, 1, T_OID_ADD_KEY, 0x56);
    for (i = 0; i < 1000 && !preqHead; ++i) kern_sleep(1);
    KCHECK(preqHead != NULL && preqHead->Next == NULL);
    KCHECK(!kern_ioctl_done(key2));
    modelCompleteRequest();
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_NDIS);
    for (i = 0; i < 1000 && !preqHead; ++i) kern_sleep(1);
    KCHECK(preqHead != NULL && preqHead->Next == NULL);
    modelCompleteRequest();
    KCHECK(dsetEnd(key2, &sr) == WKN_WPA_NDIS);
    dclose(events);
    dclose(control);
    noLeaks();
}

/* ------------------------------------------------------------ the runner */

typedef struct { const char *Name; void (*Body)(void *); unsigned Preempt, Seeds; } SCENARIO;

static const SCENARIO scenarios[] = {
    { "bind", sBind, 20, 4 },
    { "controls", sControls, 20, 4 },
    { "inside-call", sInside, 20, 4 },
    { "fence", sFence, 20, 4 },
    { "reset", sReset, 20, 4 },
    { "unbind", sUnbind, 20, 4 },
    { "late-completion", sLate, 20, 4 },
    { "request-order", sRequestOrder, 20, 4 },
};

int main(int argc, char **argv)
{
    unsigned seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 24;
    const char *only = argc > 2 ? argv[2] : NULL;
    unsigned i, total = 0, failedScenarios = 0;
    for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); ++i) {
        const SCENARIO *s = &scenarios[i];
        unsigned n = s->Seeds ? s->Seeds : seeds, seed, failed = 0, first = 0;
        if (only && strcmp(only, s->Name)) continue;
        for (seed = 1; seed <= n; ++seed) {
            pid_t pid;
            int status = 0;
            fflush(stdout);
            pid = fork();
            if (pid == 0) {
                alarm(60);
                kern_start(seed, s->Preempt, 2);
                kern_spawn(s->Body, NULL, s->Name);
                kern_run();
                _exit(0);
            }
            waitpid(pid, &status, 0);
            ++total;
            if (!WIFEXITED(status) || WEXITSTATUS(status)) {
                if (!failed++) first = seed;
                if (WIFSIGNALED(status)) fprintf(stderr, "  %s seed %u: signal %d (a fault or the time limit)\n", s->Name, seed, WTERMSIG(status));
            }
        }
        if (failed) { ++failedScenarios; printf("FAIL %s: %u of %u seeds (first %u)\n", s->Name, failed, n, first); }
        else printf("ok   %s: %u seeds\n", s->Name, n);
    }
    printf("%s: wknwpap_test: %u scenario runs, %u scenarios failing\n", failedScenarios ? "FAIL" : "PASS", total, failedScenarios);
    return failedScenarios ? 1 : 0;
}
