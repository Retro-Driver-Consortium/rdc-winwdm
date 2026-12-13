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
#include "../ndis/wknwpa.h"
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
#define T_OID_MAX_LOOKAHEAD 0x00010105UL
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
static ULONG modelFilter, auth;
static UINT modelLookahead, modelMaxLookahead, modelLookaheadSet;
static UINT modelLookaheadReply, modelLookaheadReplyBytes;
static NDIS_STATUS modelLookaheadQueryStatus;
static int lastSendLoopback, modelReqOut;
static NDIS_HANDLE openContext;
static NDIS_HANDLE openContext2;         /* a second binding, while allowSecond */
static int allowSecond, currentFails;
static int queryReportsOversize, checkWireKey;
/* 32-byte header including the padding before KeyRSC, then 16 key bytes. */
static const unsigned char wireKey[] = {
    48, 0, 0, 0, 0, 0, 0, 0xc0, 16, 0, 0, 0,
    0, 0x0c, 0x41, 0x11, 0x22, 0x33, 0, 0, 0, 0, 0, 0,
    1, 2, 3, 4, 5, 6, 7, 8,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
};
void WkNdisDoorTestSerial(ULONG next);

typedef struct PREQ { struct PREQ *Next; NDIS_HANDLE Handle; PNDIS_REQUEST Req; NDIS_STATUS Status; } PREQ;
static PREQ *preqHead, *preqTail;
typedef struct PSEND { struct PSEND *Next; NDIS_HANDLE Handle; PNDIS_PACKET Packet; } PSEND;
static PSEND *psendHead, *psendTail;

static struct { int Pending; NDIS_HANDLE Context; } pendOpen;
static struct { int Pending; NDIS_HANDLE Handle; } pendClose;

static void mnote(char c) { if (mlogged < sizeof(mlog) - 1) mlog[mlogged++] = c; }

static void modelBindAdd(NDIS_HANDLE ctx)
{
    if (openContext && allowSecond && !openContext2) { openContext2 = ctx; return; }
    if (openContext) kern_fail("a second binding opened at once");
    openContext = ctx;
}

static void modelBindRemove(NDIS_HANDLE ctx)
{
    if (openContext2 && openContext2 == ctx) { openContext2 = NULL; return; }
    KCHECK(openContext == ctx);
    openContext = NULL;
}

static NDIS_HANDLE modelContext(void) { return openContext; }
static int modelOpen(NDIS_HANDLE h) { return h && (h == openContext || h == openContext2); }

/* The miniport's answer to an OID, as wkndis_test.c's wifiRequest does. */
static NDIS_STATUS answerRequest(int set, ULONG oid, PVOID buffer, ULONG length, PULONG done, PULONG needed)
{
    static const char name[] = "Test 802.11 adapter";
    *needed = 0;
    *done = 0;
    if (!set) {
        if (oid == T_OID_PERMANENT || oid == T_OID_CURRENT) {
            if (oid == T_OID_CURRENT && currentFails) return NDIS_STATUS_FAILURE;
            if (length < 6) { *needed = 6; return NDIS_STATUS_FAILURE; }
            memcpy(buffer, mac, 6);
            *done = 6;
        } else if (oid == T_OID_MAX_LOOKAHEAD) {
            KCHECK(length == sizeof(modelLookaheadReply));
            memcpy(buffer, &modelLookaheadReply, modelLookaheadReplyBytes);
            *done = modelLookaheadReplyBytes;
            return modelLookaheadQueryStatus;
        } else if (oid == T_OID_VENDOR) {
            ULONG n = length < sizeof(name) ? length : sizeof(name);
            memcpy(buffer, name, n);
            *done = n;
        } else if (oid == T_OID_BSSID) {
            if (!wireless) return NDIS_STATUS_NOT_SUPPORTED;
            if (length < 6) return NDIS_STATUS_FAILURE;
            memcpy(buffer, wifiAp, 6);
            *done = queryReportsOversize ? 0xffffffffU : 6;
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
    if (oid == T_OID_ADD_KEY) {
        KCHECK(((ULONG_PTR)buffer & 7) == 0);
        if (checkWireKey) {
            KCHECK(length == sizeof(wireKey));
            KCHECK(!memcmp(buffer, wireKey, sizeof(wireKey)));
        }
        mnote('K');
    }
    if (oid == T_OID_AUTH && length >= 4) memcpy(&auth, buffer, 4);
    if (oid == T_OID_FILTER && length >= 4) modelFilter = *(unsigned int *)buffer;
    if (oid == T_OID_LOOKAHEAD) {
        UINT value;
        if (length != sizeof(value)) {
            *needed = sizeof(value);
            return WKN_INVALID_LENGTH;
        }
        memcpy(&value, buffer, sizeof(value));
        modelLookaheadSet = value;
        if (value > modelMaxLookahead) return WKN_INVALID_LENGTH;
        modelLookahead = value;
    }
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
    KCHECK(CharacteristicsLength == sizeof(chars));
    KCHECK(ProtocolCharacteristics->MajorNdisVersion == 5 && ProtocolCharacteristics->MinorNdisVersion == 0);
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
    if (!modelOpen(NdisBindingHandle)) { *Status = NDIS_STATUS_ADAPTER_REMOVED; return; }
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
    KCHECK((ULONG_PTR)NdisBindingHandle > UINT32_MAX);
    KCHECK((ULONG_PTR)Req > UINT32_MAX && (ULONG_PTR)buffer > UINT32_MAX);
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
    if (!modelOpen(NdisBindingHandle)) { *Status = NDIS_STATUS_ADAPTER_REMOVED; return; }
    KCHECK((ULONG_PTR)NdisBindingHandle > UINT32_MAX);
    KCHECK((ULONG_PTR)Packet->ProtocolReserved[0] > UINT32_MAX);
    KCHECK(Packet->Private.Head && Packet->Private.Head == Packet->Private.Tail);
    KCHECK(Packet->Private.Count == 1 && Packet->Private.TotalLength == Packet->Private.Head->ByteCount);
    KCHECK((ULONG_PTR)MmGetMdlVirtualAddress(Packet->Private.Head) > UINT32_MAX);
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
    (void)NumberOfDescriptors;
    KCHECK(ProtocolReservedLength == sizeof(((NDIS_PACKET *)0)->ProtocolReserved));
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
static ULONG dsessionOn(PFILE_OBJECT *control, PFILE_OBJECT *events, ULONG adapter);
static ULONG dsession(PFILE_OBJECT *control, PFILE_OBJECT *events)
{
    return dsessionOn(control, events, 0);
}
static ULONG dsessionOn(PFILE_OBJECT *control, PFILE_OBJECT *events, ULONG adapter)
{
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY r;
    WKN_WPA_ATTACH_REQUEST at;
    WKN_WPA_REPLY ar;
    *control = dopen();
    *events = dopen();
    o.Adapter = adapter;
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
    modelFilter = modelLookahead = modelLookaheadSet = 0;
    modelMaxLookahead = modelLookaheadReply = 1500;
    modelLookaheadReplyBytes = sizeof(modelLookaheadReply);
    modelLookaheadQueryStatus = NDIS_STATUS_SUCCESS;
    modelReqOut = 0;
    lastSendLoopback = 0;
    auth = 0;
    preqHead = preqTail = NULL;
    psendHead = psendTail = NULL;
    openContext = NULL;
    openContext2 = NULL;
    allowSecond = currentFails = 0;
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

/* NDIS 5.0 can enforce a separate maximum when it handles the set. */
static void sLookahead(void *x)
{
    static const struct {
        UINT Reply, Bytes, SetMaximum, Requested;
        NDIS_STATUS QueryStatus, BindStatus;
    } cases[] = {
        { 128, 4, 128, 128, NDIS_STATUS_SUCCESS, NDIS_STATUS_SUCCESS },
        { 512, 4, 512, 512, NDIS_STATUS_SUCCESS, NDIS_STATUS_SUCCESS },
        { 1500, 4, 1500, 512, NDIS_STATUS_SUCCESS, NDIS_STATUS_SUCCESS },
        { 0, 4, 512, 512, NDIS_STATUS_SUCCESS, NDIS_STATUS_SUCCESS },
        { 0, 4, 0, 512, NDIS_STATUS_SUCCESS, WKN_INVALID_LENGTH },
        { 128, 4, 512, 512, NDIS_STATUS_FAILURE, NDIS_STATUS_SUCCESS },
        { 128, 4, 128, 512, NDIS_STATUS_FAILURE, WKN_INVALID_LENGTH },
        { 128, 3, 512, 512, NDIS_STATUS_SUCCESS, NDIS_STATUS_SUCCESS },
        { 128, 3, 128, 512, NDIS_STATUS_SUCCESS, WKN_INVALID_LENGTH }
    };
    NDIS_STATUS status;
    NDIS_STRING name;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
    PFILE_OBJECT f;
    unsigned i;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    RtlInitUnicodeString(&name, L"adapter0");
    f = dopen();
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        unsigned closes = modelCloses;
        modelLookaheadReply = cases[i].Reply;
        modelLookaheadReplyBytes = cases[i].Bytes;
        modelLookaheadQueryStatus = cases[i].QueryStatus;
        modelMaxLookahead = cases[i].SetMaximum;
        modelLookahead = modelLookaheadSet = modelFilter = 0;
        chars.BindAdapterHandler(&status, NULL, &name, NULL, NULL);
        KCHECK(modelLookaheadSet == cases[i].Requested);
        KCHECK(status == cases[i].BindStatus);
        KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
        if (status == NDIS_STATUS_SUCCESS) {
            KCHECK(modelLookahead == cases[i].Requested && modelFilter == 1);
            KCHECK(list.H.Total == 1 && list.H.Count == 1);
            chars.UnbindAdapterHandler(&status, modelContext(), NULL);
            KCHECK(status == NDIS_STATUS_SUCCESS);
        } else {
            KCHECK(modelLookahead == 0 && modelFilter == 0);
            KCHECK(list.H.Total == 0 && list.H.Count == 0);
        }
        KCHECK(modelContext() == NULL && modelCloses == closes + 1);
    }
    dclose(f);
    noLeaks();
}

/* BINDING (record 0036, section 3.11): a binding named \Device\{GUID}
 * answers that GUID; one named otherwise answers REFUSED; a number not
 * listed NO_ADAPTER; a short output buffer is refused as a parameter; after
 * the unbinding the number is not answered. */
static void sBinding(void *x)
{
    NDIS_STATUS s;
    NDIS_STRING name;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
    WKN_WPA_BINDING_REQUEST req;
    WKN_WPA_BINDING_REPLY reply;
    PFILE_OBJECT f;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    RtlInitUnicodeString(&name, L"\\Device\\{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}");
    chars.BindAdapterHandler(&s, NULL, &name, NULL, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Count == 1);
    req.Adapter = list.A[0].Number;
    memset(&reply, 0x55, sizeof(reply));
    KCHECK(dctl(f, WKN_WPA_BINDING, &req, sizeof(req), &reply, sizeof(reply)) == WKN_WPA_OK);
    KCHECK(!strcmp(reply.Name, "{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}"));
    req.Adapter = list.A[0].Number + 7;
    KCHECK(dctl(f, WKN_WPA_BINDING, &req, sizeof(req), &reply, sizeof(reply)) == WKN_WPA_NO_ADAPTER);
    req.Adapter = list.A[0].Number;
    {
        ULONG_PTR info = 0;
        KCHECK(!NT_SUCCESS(kern_ioctl(doorDevice, f, WKN_WPA_BINDING, &req, sizeof(req), &reply,
                                      sizeof(WKN_WPA_REPLY), &info)));
    }
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    KCHECK(dctl(f, WKN_WPA_BINDING, &req, sizeof(req), &reply, sizeof(reply)) == WKN_WPA_NO_ADAPTER);
    RtlInitUnicodeString(&name, L"adapter0");
    chars.BindAdapterHandler(&s, NULL, &name, NULL, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Count == 1);
    req.Adapter = list.A[0].Number;
    KCHECK(dctl(f, WKN_WPA_BINDING, &req, sizeof(req), &reply, sizeof(reply)) == WKN_WPA_REFUSED);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    dclose(f);
    noLeaks();
}

/* HOLDING and RESUME (record 0036, section 3.11): a held session's adapter
 * withdrawn and given back to another binding of the same permanent address
 * (another card's GUID): HOLDING names the new binding and says it is held;
 * a frame and a set are refused before the client resumes, even before it
 * has read the return's event; RESUME with the old binding's generation is
 * refused, with the new one admitted, and writes pass again; a session that
 * never asked HOLDING is not held at a return, but is held when it first asks
 * on a binding other than the one it opened. */
static void bindAs(const wchar_t *name)
{
    NDIS_STATUS s;
    NDIS_STRING n;
    RtlInitUnicodeString(&n, name);
    chars.BindAdapterHandler(&s, NULL, &n, NULL, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
}
static void sHolding(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_HOLDING_REPLY h1, h2;
    WKN_WPA_RESUME_REQUEST rq;
    WKN_WPA_REPLY rr;
    WKN_WPA_OID_REPLY sr;
    DEVENT e;
    ULONG seq;
    NDIS_STATUS s;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    dsession(&control, &events);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h1, sizeof(h1)) == WKN_WPA_OK);
    KCHECK(h1.Generation != 0 && !(h1.Flags & WKN_WPA_HOLDING_HELD));
    KCHECK(!strcmp(h1.Name, "{11111111-2222-3333-4444-555555555555}") && !memcmp(h1.Current, mac, 6));
    KCHECK(dctl(events, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_WRONG_HANDLE);
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK);
    /* withdrawn: no binding to name */
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_WITHDRAWN);
    /* given back to another card of the same permanent address */
    bindAs(L"\\Device\\{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}");
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_OK);
    KCHECK(h2.Generation != 0 && h2.Generation != h1.Generation && (h2.Flags & WKN_WPA_HOLDING_HELD));
    KCHECK(!strcmp(h2.Name, "{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}"));
    /* held: nothing written, the return's event not yet read */
    KCHECK(dsend(control, h2.Reply.Epoch, 0x05, &seq) == WKN_WPA_WITHDRAWN);
    KCHECK(dsetEnd(dsetStart(control, h2.Reply.Epoch, T_OID_AUTH, 0x06), &sr) == WKN_WPA_WITHDRAWN);
    KCHECK(!strchr(mlog, 'K'));
    /* the old binding's generation does not resume it */
    rq.Generation = h1.Generation;
    KCHECK(dctl(control, WKN_WPA_RESUME, &rq, sizeof(rq), &rr, sizeof(rr)) == WKN_WPA_WITHDRAWN);
    rq.Generation = 0;
    KCHECK(dctl(control, WKN_WPA_RESUME, &rq, sizeof(rq), &rr, sizeof(rr)) == WKN_WPA_WITHDRAWN);
    KCHECK(dsend(control, h2.Reply.Epoch, 0x05, &seq) == WKN_WPA_WITHDRAWN);
    rq.Generation = h2.Generation;
    KCHECK(dctl(control, WKN_WPA_RESUME, &rq, sizeof(rq), &rr, sizeof(rr)) == WKN_WPA_OK);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_OK && !(h2.Flags & WKN_WPA_HOLDING_HELD));
    KCHECK(dsend(control, h2.Reply.Epoch, 0x05, &seq) == WKN_WPA_OK);
    (void)dnext(events, &e, 3);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    /* a session that never asked HOLDING is not held at a return */
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    {
        struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
        PFILE_OBJECT f = dopen();
        KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Count == 1);
        dclose(f);
        dsessionOn(&control, &events, list.A[0].Number);
    }
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK);
    {
        WKN_WPA_REPLY ep;
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &ep, sizeof(ep)) == WKN_WPA_OK);
        KCHECK(dsend(control, ep.Epoch, 0x07, &seq) == WKN_WPA_OK);
        /* asked first after it was given back another binding than the one
         * it opened: held then, as a return after asking holds it */
        KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_OK);
        KCHECK(h2.Flags & WKN_WPA_HOLDING_HELD);
        KCHECK(dsend(control, ep.Epoch, 0x08, &seq) == WKN_WPA_WITHDRAWN);
    }
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    noLeaks();
}

/* A set queued behind a frame when the adapter is withdrawn, and the session
 * given back to another binding of the same address (another card) while the
 * old binding waits for that frame: the frame's completion releases the set,
 * which reaches neither binding, the session being held and the set admitted
 * on the old binding. */
static void sHeldQueue(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_HOLDING_REPLY h;
    WKN_WPA_OID_REPLY sr;
    PIRP key;
    ULONG seq;
    NDIS_STATUS s;
    unsigned i;
    int t;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    dsession(&control, &events);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h, sizeof(h)) == WKN_WPA_OK);
    sendMode = MODE_PEND;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK);
    for (i = 0; i < 1000 && !psendHead; ++i) kern_sleep(1);
    KCHECK(psendHead != NULL);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x77);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key));
    t = kern_spawn(unbinderBody, NULL, "unbind");
    for (i = 0; i < 1000 && !(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h, sizeof(h)) == WKN_WPA_WITHDRAWN); ++i)
        kern_sleep(1);
    allowSecond = 1;
    bindAs(L"\\Device\\{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}");
    KCHECK(openContext2 != NULL);
    modelCompleteSend(NDIS_STATUS_SUCCESS);
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_WITHDRAWN);
    KCHECK(!strchr(mlog, 'K'));
    while (!kern_done(t)) kern_sleep(1);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, openContext2, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    noLeaks();
}

/* The same for a session that never asked HOLDING, so never held: the set,
 * admitted on the old binding, still reaches neither. */
static void sQueueSerial(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    DEVENT e;
    PIRP key;
    ULONG seq;
    NDIS_STATUS s;
    unsigned i;
    int t;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    dsession(&control, &events);
    sendMode = MODE_PEND;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK);
    for (i = 0; i < 1000 && !psendHead; ++i) kern_sleep(1);
    KCHECK(psendHead != NULL);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x77);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key));
    t = kern_spawn(unbinderBody, NULL, "unbind");
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE && (e.H.State & WKN_WPA_STATE_WITHDRAWN));
    allowSecond = 1;
    bindAs(L"\\Device\\{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}");
    KCHECK(openContext2 != NULL);
    modelCompleteSend(NDIS_STATUS_SUCCESS);
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_WITHDRAWN);
    KCHECK(!strchr(mlog, 'K'));
    while (!kern_done(t)) kern_sleep(1);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, openContext2, NULL);
    KCHECK(s == NDIS_STATUS_SUCCESS);
    noLeaks();
}

/* A return whose current address is not known yet: HOLDING and RESUME
 * answer PROBING and the session stays held; HOLDING itself asks the address
 * again, so once the miniport answers, the next HOLDING names it, with no
 * List in between, and RESUME admits the session. */
static void sProbing(void *x)
{
    PFILE_OBJECT control, events;
    WKN_WPA_HOLDING_REPLY h1, h2;
    WKN_WPA_RESUME_REQUEST rq;
    WKN_WPA_REPLY rr;
    ULONG seq, asked;
    NDIS_STATUS s;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    dsession(&control, &events);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h1, sizeof(h1)) == WKN_WPA_OK);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    currentFails = 1;
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_PROBING);
    rq.Generation = h1.Generation + 1;             /* the serial the new binding was given */
    KCHECK(dctl(control, WKN_WPA_RESUME, &rq, sizeof(rq), &rr, sizeof(rr)) == WKN_WPA_PROBING);
    KCHECK(dsend(control, 1, 0x05, &seq) == WKN_WPA_WITHDRAWN);
    currentFails = 0;
    asked = modelRequests;
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h2, sizeof(h2)) == WKN_WPA_OK);
    KCHECK(modelRequests > asked);                 /* the address asked by HOLDING itself */
    KCHECK(dsend(control, 1, 0x05, &seq) == WKN_WPA_WITHDRAWN);   /* held until RESUME */
    KCHECK(h2.Generation == rq.Generation && (h2.Flags & WKN_WPA_HOLDING_HELD) && !memcmp(h2.Current, mac, 6));
    KCHECK(dctl(control, WKN_WPA_RESUME, &rq, sizeof(rq), &rr, sizeof(rr)) == WKN_WPA_OK);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    noLeaks();
}

/* The binding serials: the last one is given, never 0, and none after it is
 * (no binding published once they run out). */
static void sSerials(void *x)
{
    PFILE_OBJECT control, events, f;
    WKN_WPA_HOLDING_REPLY h;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
    NDIS_STATUS s;
    (void)x;
    wifiDefaults();
    modelDefaults();
    modelStart();
    WkNdisDoorTestSerial(0xFFFFFFFEUL);
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    dsession(&control, &events);
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h, sizeof(h)) == WKN_WPA_OK && h.Generation == 0xFFFFFFFFUL);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    KCHECK(dctl(control, WKN_WPA_HOLDING, NULL, 0, &h, sizeof(h)) == WKN_WPA_WITHDRAWN);
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Count == 0);
    dclose(f);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&s, modelContext(), NULL);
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

/* This client uses the 32-bit ABI's byte offsets instead of C structs
 * shared with the driver. All pointers in the driver and the model are
 * native 64-bit pointers. */
static ULONG wireRead(const unsigned char *p)
{
    return (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24);
}

static void wireWrite(unsigned char *p, ULONG v)
{
    unsigned i;
    for (i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}

enum {
    IO_LIST = 0x83392400U, IO_OPEN = 0x83392404U, IO_ATTACH = 0x83392408U,
    IO_QUERY = 0x8339240CU, IO_SET = 0x83392410U, IO_SEND = 0x83392414U,
    IO_WAIT = 0x83392418U, IO_EPOCH = 0x8339241CU, IO_BINDING = 0x83392420U,
    IO_HOLDING = 0x83392424U, IO_RESUME = 0x83392428U
};

#define WIRE_WAIT_CAP 1562

static void wireEnd(PIRP irp, unsigned char *out, ULONG cap, NTSTATUS status, ULONG size)
{
    ULONG_PTR info;
    ULONG i;
    memset(out, 0xCC, WIRE_WAIT_CAP + 8);
    KCHECK(kern_ioctl_end(irp, out + 4, cap, &info) == status);
    if (info != size) kern_fail("wire reply: capacity %u, expected %u bytes, got %zu (result %u)",
        cap, size, (size_t)info, wireRead(out + 4));
    for (i = 0; i < 4; ++i) KCHECK(out[i] == 0xCC);
    for (i = size + 4; i < WIRE_WAIT_CAP + 8; ++i) KCHECK(out[i] == 0xCC);
    if (size) {
        KCHECK(size >= 16 && wireRead(out + 4 + 12) == 0);
    }
}

static unsigned char *wireCall(PFILE_OBJECT f, ULONG code, const void *in, ULONG len,
    unsigned char *out, ULONG cap, NTSTATUS status, ULONG size)
{
    wireEnd(kern_ioctl_start(doorDevice, f, code, in, len, cap), out, cap, status, size);
    return out + 4;
}

static void sWire(void *x)
{
    static const char firstGuid[] = "{11111111-2222-3333-4444-555555555555}";
    static const char returnGuid[] = "{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}";
    static const struct { ULONG code, in, out; } headers[] = {
        { IO_LIST, 0, 32 }, { IO_OPEN, 4, 32 }, { IO_ATTACH, 4, 16 },
        { IO_QUERY, 16, 24 }, { IO_SET, 16, 24 }, { IO_SEND, 8, 24 },
        { IO_WAIT, 0, 48 }, { IO_EPOCH, 0, 16 }, { IO_BINDING, 4, 56 },
        { IO_HOLDING, 0, 76 }, { IO_RESUME, 4, 16 }
    };
    unsigned char output[WIRE_WAIT_CAP + 8], in[64] = {0}, indication[520];
    unsigned char *out;
    PFILE_OBJECT control, events;
    ULONG generation, returned, epoch;
    NDIS_STATUS status;
    PIRP irp;
    unsigned i;
    (void)x;

    KCHECK(sizeof(PVOID) == 8 && sizeof(ULONG) == 4 && sizeof(ULONG_PTR) == 8);
    wifiDefaults();
    modelDefaults();
    modelStart();
    bindAs(L"\\Device\\{11111111-2222-3333-4444-555555555555}");
    control = dopen();
    events = dopen();

    for (i = 0; i < sizeof(headers) / sizeof(headers[0]); ++i) {
        ULONG code = headers[i].code, len = headers[i].in, cap = headers[i].out;
        wireCall(control, code, in, len, output, cap - 1, STATUS_INVALID_PARAMETER, 0);
        if (len) wireCall(control, code, in, len - 1, output, cap, STATUS_INVALID_PARAMETER, 0);
    }
    wireCall(control, IO_RESUME + 4, in, 4, output, 16, STATUS_INVALID_PARAMETER, 0);
    wireCall(events, IO_WAIT, in, 0, output, WIRE_WAIT_CAP - 1, STATUS_INVALID_PARAMETER, 0);

    allowSecond = 1;
    mac[5] ^= 1;
    bindAs(L"\\Device\\{BBBBBBBB-BBBB-CCCC-DDDD-EEEEEEEEEEEE}");
    mac[5] ^= 1;
    /* A second adapter just misses the advertised capacity, then fits. */
    out = wireCall(control, IO_LIST, in, 0, output, 335, STATUS_SUCCESS, 184);
    KCHECK(wireRead(out + 20) == 2 && wireRead(out + 24) == 1);
    out = wireCall(control, IO_LIST, in, 0, output, 336, STATUS_SUCCESS, 336);
    KCHECK(wireRead(out) == 0 && wireRead(out + 16) == 1 && wireRead(out + 24) == 2);
    KCHECK(wireRead(out + 32) == 0 && wireRead(out + 184) == 1);
    KCHECK(!memcmp(out + 44, mac, 6) && out[201] == (unsigned char)(mac[5] ^ 1));
    chars.UnbindAdapterHandler(&status, openContext2, NULL);
    KCHECK(status == NDIS_STATUS_SUCCESS);

    out = wireCall(control, IO_BINDING, in, 4, output, 56, STATUS_SUCCESS, 56);
    KCHECK(wireRead(out) == 0 && !memcmp(out + 16, firstGuid, sizeof(firstGuid)));
    out = wireCall(control, IO_OPEN, in, 4, output, 32, STATUS_SUCCESS, 32);
    KCHECK(wireRead(out) == 0 && wireRead(out + 8) == 1 && wireRead(out + 16) != 0);
    KCHECK(!memcmp(out + 20, mac, 6) && !memcmp(out + 26, mac, 6));
    wireWrite(in, wireRead(out + 16));
    out = wireCall(events, IO_ATTACH, in, 4, output, 16, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == 0 && wireRead(out + 8) == 1);

    wireWrite(in, 1);
    wireWrite(in + 4, T_OID_BSSID);
    wireWrite(in + 8, 0x10001);
    irp = kern_ioctl_start(doorDevice, control, IO_QUERY, in, 16, 24 + 0x10001);
    wireEnd(irp, output, WIRE_WAIT_CAP, STATUS_SUCCESS, 16);
    KCHECK(wireRead(output + 4) == WKN_WPA_BAD_REQUEST);
    wireWrite(in + 8, 0x10000);
    irp = kern_ioctl_start(doorDevice, control, IO_QUERY, in, 16, 24 + 0x10000);
    wireEnd(irp, output, WIRE_WAIT_CAP, STATUS_SUCCESS, 30);
    KCHECK(wireRead(output + 4) == WKN_WPA_NDIS && !memcmp(output + 28, wifiAp, 6));
    wireWrite(in + 8, 6);
    out = wireCall(control, IO_QUERY, in, 16, output, 29, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_BAD_REQUEST);
    queryReportsOversize = 1;
    out = wireCall(control, IO_QUERY, in, 16, output, 30, STATUS_SUCCESS, 30);
    KCHECK(wireRead(out) == WKN_WPA_NDIS && wireRead(out + 4) == 0);
    KCHECK(wireRead(out + 16) == 0xffffffffU && !memcmp(out + 24, wifiAp, 6));
    queryReportsOversize = 0;

    wireWrite(in + 4, T_OID_ADD_KEY);
    out = wireCall(control, IO_QUERY, in, 16, output, 30, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_REFUSED);
    wireWrite(in + 8, sizeof(wireKey));
    memcpy(in + 16, wireKey, sizeof(wireKey));
    out = wireCall(control, IO_SET, in, 16 + sizeof(wireKey) - 1, output, 24, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_BAD_REQUEST);
    checkWireKey = 1;
    reqMode = MODE_PEND;
    irp = kern_ioctl_start(doorDevice, control, IO_SET, in, 16 + sizeof(wireKey), 24);
    while (!preqHead) kern_sleep(1);
    KCHECK(!kern_ioctl_done(irp));
    modelCompleteRequest();
    wireEnd(irp, output, 24, STATUS_SUCCESS, 24);
    KCHECK(wireRead(output + 4) == WKN_WPA_NDIS && wireRead(output + 20) == sizeof(wireKey));
    reqMode = MODE_NOW;
    checkWireKey = 0;

    wireWrite(in + 4, 14);
    memcpy(in + 8, wifiAp, 6);
    memcpy(in + 14, mac, 6);
    in[20] = 0x88;
    in[21] = 0x8E;
    out = wireCall(control, IO_SEND, in, 21, output, 24, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_BAD_REQUEST);
    sendMode = MODE_PEND;
    out = wireCall(control, IO_SEND, in, 22, output, 24, STATUS_SUCCESS, 24);
    KCHECK(wireRead(out) == 0 && wireRead(out + 16) == 1);
    while (!psendHead) kern_sleep(1);
    KCHECK(kern_outstanding(KM_MDL) == baseMdl + 1);
    KCHECK(!memcmp(MmGetMdlVirtualAddress(psendHead->Packet->Private.Head), in + 8, 14));
    modelCompleteSend(NDIS_STATUS_SUCCESS);
    KCHECK(kern_outstanding(KM_MDL) == baseMdl);
    sendMode = MODE_NOW;
    out = wireCall(control, IO_SEND, in, 22, output, 24, STATUS_SUCCESS, 24);
    KCHECK(wireRead(out) == 0 && wireRead(out + 16) == 2);
    kern_quiesce();
    KCHECK(kern_outstanding(KM_MDL) == baseMdl);

    /* Drain any latched initial state, then cancel a wait and complete a
     * second wait with a truncated native status indication. */
    irp = kern_ioctl_start(doorDevice, events, IO_WAIT, in, 0, WIRE_WAIT_CAP);
    if (kern_ioctl_done(irp)) {
        wireEnd(irp, output, WIRE_WAIT_CAP, STATUS_SUCCESS, 48);
        irp = kern_ioctl_start(doorDevice, events, IO_WAIT, in, 0, WIRE_WAIT_CAP);
    }
    KCHECK(!kern_ioctl_done(irp));
    kern_cancel(irp);
    wireEnd(irp, output, WIRE_WAIT_CAP, (NTSTATUS)0xc0000120U, 0);
    irp = kern_ioctl_start(doorDevice, events, IO_WAIT, in, 0, WIRE_WAIT_CAP);
    KCHECK(!kern_ioctl_done(irp));
    memset(indication, 0x5A, sizeof(indication));
    chars.StatusHandler(modelContext(), 0x40010012U, indication, sizeof(indication));
    wireEnd(irp, output, WIRE_WAIT_CAP, STATUS_SUCCESS, 560);
    out = output + 4;
    KCHECK(wireRead(out) == 0 && wireRead(out + 16) == WKN_WPA_EVENT_STATUS);
    KCHECK(wireRead(out + 32) == 0x40010012U && wireRead(out + 36) == 512 && wireRead(out + 40) == 1);
    KCHECK(!memcmp(out + 48, indication, 512));

    out = wireCall(control, IO_EPOCH, in, 0, output, 16, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == 0 && wireRead(out + 8) == 2);
    out = wireCall(control, IO_HOLDING, in, 0, output, 76, STATUS_SUCCESS, 76);
    KCHECK(wireRead(out) == 0 && !memcmp(out + 36, firstGuid, sizeof(firstGuid)));
    generation = wireRead(out + 20);
    chars.UnbindAdapterHandler(&status, modelContext(), NULL);
    KCHECK(status == NDIS_STATUS_SUCCESS);
    out = wireCall(control, IO_HOLDING, in, 0, output, 76, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_WITHDRAWN);
    bindAs(L"\\Device\\{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}");
    out = wireCall(control, IO_HOLDING, in, 0, output, 76, STATUS_SUCCESS, 76);
    epoch = wireRead(out + 8);
    returned = wireRead(out + 20);
    KCHECK(wireRead(out) == 0 && returned && returned != generation && (wireRead(out + 24) & 1));
    KCHECK(!memcmp(out + 28, mac, 6) && !memcmp(out + 36, returnGuid, sizeof(returnGuid)));
    wireWrite(in, epoch);
    out = wireCall(control, IO_SEND, in, 22, output, 24, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_WITHDRAWN);
    wireWrite(in, generation);
    out = wireCall(control, IO_RESUME, in, 4, output, 16, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == WKN_WPA_WITHDRAWN);
    wireWrite(in, returned);
    out = wireCall(control, IO_RESUME, in, 4, output, 16, STATUS_SUCCESS, 16);
    KCHECK(wireRead(out) == 0);
    wireWrite(in, epoch);
    out = wireCall(control, IO_SEND, in, 22, output, 24, STATUS_SUCCESS, 24);
    KCHECK(wireRead(out) == 0);
    dclose(events);
    dclose(control);
    chars.UnbindAdapterHandler(&status, modelContext(), NULL);
    KCHECK(status == NDIS_STATUS_SUCCESS);
    noLeaks();
}


/* ------------------------------------------------------------ the runner */

typedef struct { const char *Name; void (*Body)(void *); unsigned Preempt, Seeds; } SCENARIO;

static const SCENARIO scenarios[] = {
    { "bind", sBind, 20, 4 },
    { "lookahead", sLookahead, 20, 4 },
    { "binding", sBinding, 20, 4 },
    { "holding", sHolding, 20, 4 },
    { "held-queue", sHeldQueue, 20, 4 },
    { "queue-serial", sQueueSerial, 20, 4 },
    { "probing", sProbing, 20, 4 },
    { "serials", sSerials, 20, 4 },
    { "controls", sControls, 20, 4 },
    { "wow64-wire", sWire, 20, 4 },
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
