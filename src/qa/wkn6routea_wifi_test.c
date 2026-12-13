/*
 * Route A with the Native 802.11 face, end to end (design record 0122,
 * section 6.4): WKNDIS6.SYS built with WKN6_NATIVE_WIFI on WKNDIS.SYS, a
 * fake Windows 7 Native 802.11 image as the only hosted miniport, and the
 * supplicant's door of WKNDIS.SYS (src/ndis/wkndwpa.c) over it. The door is
 * made at the wrapper's first adapter (question 976); its List finds the
 * adapter as an 802.11 one; the supplicant's association order through the
 * door reaches the image as the face's DOT11 requests; the image's
 * connection completion reaches the session as connected; an EAPOL message
 * 4 sent through the door holds the pairwise key set behind it (the send
 * fence) until the image completes the frame, and the image then receives
 * the CCMP key-mapping key the face builds; a disassociation reaches the
 * session as a lost association.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis_kern.h"
#include "wkn6core.h"
#include "wkn6routea.h"
#include "wkndisif.h"
#include "../include/wknwpaif.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wifi_fixture.h"

static char fixtureSsid1[8];
static WK_DIAG_TABLE diagTable;

static VOID NTAPI publishDiag(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick)
{
    WkDiagPublish(&diagTable, operation, ticket, row, refreshTick);
}

static void readDiag(WK_DIAG_REPLY *reply)
{
    WK_DIAG_REQUEST request = {sizeof(request), WK_DIAG_VERSION};
    LARGE_INTEGER tick;
    NdisGetSystemUpTimeEx(&tick);
    KCHECK(WkDiagFill(&diagTable, 0, (ULONG)tick.QuadPart, &request, sizeof(request),
        reply, sizeof(*reply)) == WK_DIAG_OK);
}

#define CHECK(test) do { ++checks; KCHECK(test); } while (0)

PVOID NTAPI NdisGetRoutineAddress(PUNICODE_STRING);
const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void);
VOID NTAPI WkNdisRouteARequestReset(PVOID);
VOID NTAPI WkNdisBindDiag(WK_DIAG_PUBLISH);
VOID NTAPI WkNdisPublishRouteDiag(ULONG, WK_DIAG_TICKET *, const WK_DIAG_ROW *, ULONG);
VOID NTAPI WkNdisDeviceDeleted(PVOID);
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostOwns(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
BOOLEAN NTAPI WkNdisHostRetired(PDEVICE_OBJECT, PIRP, NTSTATUS *);
BOOLEAN NTAPI WkNdisDoorOn(PDRIVER_OBJECT);
BOOLEAN NTAPI WkNdisDoorDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
VOID NTAPI Wk6HostedEntryResult(PDRIVER_OBJECT, NTSTATUS);
VOID NTAPI Wk5_WkNdisSetBootLevels(ULONG, ULONG);
NTSTATUS NTAPI Wk5_DllInitialize(PUNICODE_STRING);

/* The 802.11 OIDs and statuses of the conversation (ntddndis.h of WDK 7.1,
 * windot11.h; record 0115's map). */
#define OID_BSSID               0x0D010101U
#define OID_SSID                0x0D010102U
#define OID_INFRASTRUCTURE      0x0D010108U
#define OID_SCAN                0x0D01011AU
#define OID_AUTHENTICATION      0x0D010118U
#define OID_ENCRYPTION          0x0D01011BU
#define OID_ADD_KEY             0x0D01011DU
#define DOT11_SCAN_REQUEST      0x0D01030BU
#define DOT11_RESET_REQUEST     0x0D010310U
#define DOT11_ENUM_BSS_LIST     0x0E010179U
#define DOT11_CONNECT_REQUEST   0x0E010181U
#define DOT11_AUTH_ALGORITHM    0x0E010185U
#define DOT11_UNICAST_CIPHER    0x0E010187U
#define DOT11_KEY_MAPPING_KEY   0x0E01018CU
#define STATUS_SCAN_CONFIRM     0x40030000U
#define STATUS_ASSOC_START      0x40030002U
#define STATUS_ASSOC_DONE       0x40030003U
#define STATUS_CONNECT_START    0x40030004U
#define STATUS_CONNECT_DONE     0x40030005U
#define STATUS_DISASSOCIATION   0x40030008U

static unsigned checks;
static PDRIVER_OBJECT driverObject;
static PVOID driverHandle, adapterHandle;
static UNICODE_STRING path;
static PDEVICE_OBJECT door;
static const UCHAR address[6] = { 0x02, 0x76, 0x12, 0x00, 0x00, 0x09 };
static const UCHAR bssid[6] = { 0x02, 0x76, 0x12, 0x00, 0x00, 0x01 };
static WKN6_U32 log802[256];
static unsigned logged, sends, keyAt, sendAt;
static WKN6_U8 lastKey[128];
static WKN6_U32 lastKeyLength, authAlgorithm, unicastCipher;
static WKN6_NET_BUFFER_LIST *pendingSend;
static int pendSend;
static WKN6_U32 wifiPairs[2][2] = { { 1, 0 }, { 7, 4 } };   /* open/none, RSNA-PSK/CCMP */
static WK6_EXTSTA_ATTRIBUTES wifiExt;
static WK6_NATIVE_WIFI_ATTRIBUTES wifiNative;

static WKN6_OBJECT_HEADER header(unsigned type, unsigned revision, unsigned size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = type;
    h.Revision = revision;
    h.Size = size;
    return h;
}

static VOID put32(WKN6_U8 *p, WKN6_U32 v)
{
    p[0] = (WKN6_U8)v;
    p[1] = (WKN6_U8)(v >> 8);
    p[2] = (WKN6_U8)(v >> 16);
    p[3] = (WKN6_U8)(v >> 24);
}

static WKN6_U32 get32(const WKN6_U8 *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((WKN6_U32)p[3] << 24);
}

static PVOID hostLookup(const char *name)
{
    UNICODE_STRING key;
    WCHAR wide[80];
    unsigned i;
    if (!strcmp(name, "WkNdisRouteA2")) return (PVOID)WkNdisRouteA2;
    if (!strcmp(name, "WkNdisPublishRouteDiag")) return (PVOID)WkNdisPublishRouteDiag;
    /* The backend says it reports deletions before the layer reads the
     * host's names (as wkn6routea_test.c). */
    if (!strcmp(name, "WkNdisHostOwns")) {
        WkNdisDeviceDeleted(NULL);
        kern_delete_report(WkNdisDeviceDeleting, WkNdisDeviceDeleted);
        return (PVOID)WkNdisHostOwns;
    }
    if (!strcmp(name, "WkNdisHostDispatch")) return (PVOID)WkNdisHostDispatch;
    if (!strcmp(name, "WkNdisHostRetired")) return (PVOID)WkNdisHostRetired;
    if (!strcmp(name, "WkNdisDoorOn")) return (PVOID)WkNdisDoorOn;
    if (!strcmp(name, "WkNdisDoorDispatch")) return (PVOID)WkNdisDoorDispatch;
    if (!strcmp(name, "WkNdisRouteARequestReset")) return (PVOID)WkNdisRouteARequestReset;
    CHECK(strlen(name) < sizeof(wide) / sizeof(wide[0]));
    for (i = 0; name[i]; ++i) wide[i] = (WCHAR)name[i];
    wide[i] = 0;
    RtlInitUnicodeString(&key, wide);
    return NdisGetRoutineAddress(&key);
}

/* The test's PFN list models one already mapped page (as wkn6routea_test.c). */
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes);
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes)
{
    size_t offset = (PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(source);
    CHECK(!target->Next && offset + bytes <= source->ByteCount && target->ByteCount == bytes);
    target->MappedSystemVa = (PUCHAR)source->MappedSystemVa + offset;
    target->MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
}

static void settle(void)
{
    unsigned waited;
    kern_quiesce();
    for (waited = 0; kern_work_pending() && waited < 1000; ++waited) {
        kern_sleep(1);
        kern_quiesce();
    }
    CHECK(!kern_work_pending());
}

static int sawOid(WKN6_U32 oid)
{
    unsigned i;
    for (i = 0; i < logged; ++i) if (log802[i] == oid) return (int)i + 1;
    return 0;
}

/* ------------------------------------------------------------ the image */

static WKN6_STATUS WK6_API imageOptions(PVOID driver, PVOID context)
{
    (void)driver;
    CHECK(context == &driverHandle);
    return WKN6_STATUS_SUCCESS;
}

/* the generated network beacon as one DOT11_BYTE_ARRAY of one DOT11_BSS_ENTRY (x86:
 * the BSSID at 16, the BSS type at 24, uBufferLength at 60, the IEs at 64),
 * its RSN element offering PSK and CCMP. */
static WKN6_U32 bssList(WKN6_U8 *b, WKN6_U32 capacity)
{
    WKN6_U8 ies[] = { 0, 7, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0x82,
        48, 20, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 2, 0, 0 };
    memcpy(ies + 2, fixtureSsid1, 7);
    WKN6_U8 *e = b + 12;
    CHECK(capacity >= 12 + 64 + sizeof(ies));
    memset(b, 0, 12 + 64 + sizeof(ies));
    b[0] = 0x80;
    b[1] = 1;
    b[2] = 16;
    put32(b + 4, 64 + sizeof(ies));
    put32(b + 8, 64 + sizeof(ies));
    put32(e + 4, 2437000);
    memcpy(e + 16, bssid, 6);
    put32(e + 24, 1);
    put32(e + 28, (WKN6_U32)-40);
    put32(e + 56, 0x0011);                          /* ESS, privacy */
    put32(e + 60, sizeof(ies));
    memcpy(e + 64, ies, sizeof(ies));
    return 12 + 64 + sizeof(ies);
}

static WKN6_STATUS WK6_API imageOid(PVOID ctx, WKN6_OID_REQUEST *r)
{
    WKN6_U32 oid;
    CHECK(ctx == &adapterHandle && KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (r->RequestType == WKN6_REQUEST_QUERY_STATS) return 0xC0010017U;   /* as the RTL8821CU */
    CHECK(r->RequestType != WKN6_REQUEST_QUERY);     /* the face answers every query itself */
    oid = r->RequestType == WKN6_REQUEST_METHOD ? r->Data.Method.Oid : r->Data.Set.Oid;
    CHECK(logged < sizeof(log802) / sizeof(log802[0]));
    log802[logged++] = oid;
    if (r->RequestType == WKN6_REQUEST_METHOD) {
        WKN6_U8 *buffer = r->Data.Method.InformationBuffer;
        if (oid == DOT11_ENUM_BSS_LIST)
            r->Data.Method.BytesWritten = bssList(buffer, r->Data.Method.OutputBufferLength);
        else if (oid == DOT11_RESET_REQUEST) {
            /* its DOT11_STATUS_INDICATION: DOT11_STATUS_RESET_CONFIRM and the
             * reset's status (record 0115, section 3.4) */
            CHECK(r->Data.Method.OutputBufferLength >= 8);
            put32(buffer, 4);
            put32(buffer + 4, WKN6_STATUS_SUCCESS);
            r->Data.Method.BytesWritten = 8;
        } else
            r->Data.Method.BytesWritten = r->Data.Method.InputBufferLength;
        return WKN6_STATUS_SUCCESS;
    }
    if (oid == DOT11_AUTH_ALGORITHM && r->Data.Set.InformationBufferLength >= 16)
        authAlgorithm = get32((WKN6_U8 *)r->Data.Set.InformationBuffer + 12);
    if (oid == DOT11_UNICAST_CIPHER && r->Data.Set.InformationBufferLength >= 16)
        unicastCipher = get32((WKN6_U8 *)r->Data.Set.InformationBuffer + 12);
    if (oid == DOT11_KEY_MAPPING_KEY) {
        lastKeyLength = r->Data.Set.InformationBufferLength;
        CHECK(lastKeyLength <= sizeof(lastKey));
        memcpy(lastKey, r->Data.Set.InformationBuffer, lastKeyLength);
        keyAt = sends + 1;
    }
    r->Data.Set.BytesRead = r->Data.Set.InformationBufferLength;
    if (oid == 0x0E01019DU) return WKN6_STATUS_NOT_SUPPORTED;   /* SAFE_MODE: best effort */
    return WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS WK6_API imageInitialize(PVOID adapter, PVOID context, WK6_INIT_PARAMETERS *init)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES r;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES g;
    WKN6_U32 oids[] = { DOT11_CONNECT_REQUEST };
    (void)init;
    CHECK(context == &driverHandle && kern_irql() == PASSIVE_LEVEL);
    adapterHandle = adapter;
    memset(&r, 0, sizeof(r));
    r.Header = header(WKN6_OBJECT_ADAPTER_REGISTRATION, 1, WKN6_SIZE_REGISTRATION_1);
    r.MiniportAdapterContext = &adapterHandle;
    r.AttributeFlags = WKN6_SURPRISE_REMOVE_OK;
    r.CheckForHangTimeInSeconds = 0;
    CHECK(NdisMSetMiniportAttributes(adapter, &r.Header) == WKN6_STATUS_SUCCESS);
    memset(&wifiExt, 0, sizeof(wifiExt));
    wifiExt.Header = header(WKN6_OBJECT_DEFAULT, 2, WKN6_THROUGH(WK6_EXTSTA_ATTRIBUTES, pInfraSupportedUcastAlgoPairs));
    wifiExt.uPMKIDCacheSize = 8;
    wifiExt.uInfraNumSupportedUcastAlgoPairs = 2;
    wifiExt.pInfraSupportedUcastAlgoPairs = (const WKN6_U32 (*)[2])wifiPairs;
    memset(&wifiNative, 0, sizeof(wifiNative));
    wifiNative.Header = header(WK6_OBJECT_NATIVE_WIFI, 2, WKN6_THROUGH(WK6_NATIVE_WIFI_ATTRIBUTES, ExtSTAAttributes));
    wifiNative.OpModeCapability = 1 | WK6_OPMODE_EXTSTA;
    wifiNative.ExtSTAAttributes = &wifiExt;
    CHECK(NdisMSetMiniportAttributes(adapter, &wifiNative.Header) == WKN6_STATUS_SUCCESS);
    memset(&g, 0, sizeof(g));
    g.Header = header(WKN6_OBJECT_ADAPTER_GENERAL, 2, WKN6_SIZE_GENERAL_2);
    g.MediaType = 16;                               /* NdisMediumNative802_11 */
    g.MtuSize = 2304;
    g.MacAddressLength = 6;
    memcpy(g.PermanentMacAddress, address, 6);
    memcpy(g.CurrentMacAddress, address, 6);
    g.MaxXmitLinkSpeed = g.MaxRcvLinkSpeed = 54000000;
    g.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    g.LookaheadSize = 128;
    g.MaxMulticastListSize = 8;
    g.SupportedPacketFilters = 15;
    g.SupportedOidList = oids;
    g.SupportedOidListLength = sizeof(oids);
    return NdisMSetMiniportAttributes(adapter, &g.Header);
}

static WKN6_STATUS WK6_API imageRestart(PVOID ctx, WK6_RESTART_PARAMETERS *p) { (void)ctx; (void)p; return WKN6_STATUS_SUCCESS; }
static WKN6_STATUS WK6_API imagePause(PVOID ctx, WK6_PAUSE_PARAMETERS *p) { (void)ctx; (void)p; return WKN6_STATUS_SUCCESS; }
static VOID WK6_API imageHalt(PVOID ctx, WKN6_U32 action) { (void)action; CHECK(ctx == &adapterHandle && !pendingSend); }
static VOID WK6_API imageUnload(PDRIVER_OBJECT object) { (void)object; NdisMDeregisterMiniportDriver(driverHandle); }
static VOID WK6_API imageReturn(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags) { (void)ctx; (void)list; (void)flags; }
static WKN6_STATUS WK6_API imageReset(PVOID ctx, PBOOLEAN addressing) { (void)ctx; *addressing = FALSE; return WKN6_STATUS_SUCCESS; }
static VOID WK6_API imagePnP(PVOID ctx, WK6_DEVICE_PNP_EVENT *event) { (void)ctx; (void)event; }
static VOID WK6_API imageCancel(PVOID ctx, PVOID id) { (void)ctx; (void)id; }
static VOID WK6_API imageShutdown(PVOID ctx, WKN6_U32 action) { (void)ctx; (void)action; }

static void completeSend(void)
{
    WKN6_NET_BUFFER_LIST *list = pendingSend;
    CHECK(list != NULL);
    pendingSend = NULL;
    list->Status = WKN6_STATUS_SUCCESS;
    NdisMSendNetBufferListsComplete(adapterHandle, list, 0);
}

static VOID WK6_API imageSend(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 flags)
{
    (void)port; (void)flags;
    CHECK(ctx == &adapterHandle && !list->Next && !pendingSend);
    ++sends;
    sendAt = logged;
    pendingSend = list;
    if (!pendSend) completeSend();
}

static WKN6_MINIPORT_DRIVER_CHARACTERISTICS characteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    memset(&c, 0, sizeof(c));
    c.Header = header(WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, 2, WKN6_SIZE_CHARACTERISTICS_2);
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = 20;
    c.SetOptionsHandler = (PVOID)imageOptions;
    c.InitializeHandlerEx = (PVOID)imageInitialize;
    c.HaltHandlerEx = (PVOID)imageHalt;
    c.UnloadHandler = (PVOID)imageUnload;
    c.PauseHandler = (PVOID)imagePause;
    c.RestartHandler = (PVOID)imageRestart;
    c.OidRequestHandler = (PVOID)imageOid;
    c.SendNetBufferListsHandler = (PVOID)imageSend;
    c.ReturnNetBufferListsHandler = (PVOID)imageReturn;
    c.CancelSendHandler = (PVOID)imageCancel;
    c.ResetHandlerEx = (PVOID)imageReset;
    c.DevicePnPEventNotifyHandler = (PVOID)imagePnP;
    c.ShutdownHandlerEx = (PVOID)imageShutdown;
    c.CancelOidRequestHandler = (PVOID)imageCancel;
    return c;
}

static VOID dot11Status(WKN6_U32 code, PVOID buffer, WKN6_U32 size)
{
    WKN6_STATUS_INDICATION ind;
    memset(&ind, 0, sizeof(ind));
    ind.Header = header(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
    ind.SourceHandle = adapterHandle;
    ind.StatusCode = code;
    ind.StatusBuffer = buffer;
    ind.StatusBufferSize = size;
    NdisMIndicateStatusEx(adapterHandle, &ind);
}

/* ------------------------------------------------------------ the door */

typedef struct { WKN_WPA_OID_REQUEST H; WKN6_U8 Data[64]; } DOID;
typedef struct { WKN_WPA_EVENT H; WKN6_U8 Data[WKN_WPA_MAX_FRAME]; } DEVENT;

static ULONG dctl(PFILE_OBJECT f, ULONG code, const void *in, ULONG inLength, void *out, ULONG outLength)
{
    ULONG_PTR info = 0;
    CHECK(kern_ioctl(door, f, code, in, inLength, out, outLength, &info) == STATUS_SUCCESS);
    CHECK(info >= sizeof(WKN_WPA_REPLY));
    return ((WKN_WPA_REPLY *)out)->Result;
}

static PFILE_OBJECT dopen(void)
{
    PFILE_OBJECT f = kern_file();
    CHECK(kern_open(door, f, UserMode) == STATUS_SUCCESS);
    return f;
}

static void dclose(PFILE_OBJECT f)
{
    CHECK(kern_cleanup(door, f) == STATUS_SUCCESS && kern_close(door, f) == STATUS_SUCCESS);
    free(f);
}

static DOID oidRequest(ULONG oid, const void *data, ULONG length)
{
    DOID q;
    memset(&q, 0, sizeof(q));
    q.H.Epoch = 1;
    q.H.Oid = oid;
    q.H.Length = length;
    CHECK(length <= sizeof(q.Data));
    memcpy(q.Data, data, length);
    return q;
}

/* A set through the door, answered by the miniport's NDIS status. */
static ULONG dset(PFILE_OBJECT control, ULONG oid, const void *data, ULONG length)
{
    DOID q = oidRequest(oid, data, length);
    WKN_WPA_OID_REPLY r;
    CHECK(dctl(control, WKN_WPA_SET, &q, sizeof(q.H) + length, &r, sizeof(r)) == WKN_WPA_NDIS);
    return r.Reply.NdisStatus;
}

static ULONG dset32(PFILE_OBJECT control, ULONG oid, ULONG value)
{
    return dset(control, oid, &value, sizeof(value));
}

/* The next state event, up to tries waits. */
static int nextState(PFILE_OBJECT events, DEVENT *e, unsigned tries)
{
    while (tries--) {
        ULONG r = dctl(events, WKN_WPA_WAIT, NULL, 0, e, sizeof(*e));
        if (r == WKN_WPA_OK && e->H.Kind == WKN_WPA_EVENT_STATE) return 1;
        CHECK(r == WKN_WPA_OK || r == WKN_WPA_NONE);
    }
    return 0;
}

static void run(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    WK_DIAG_REPLY diag;
    PDRIVER_DISPATCH diagControlEntries[IRP_MJ_MAXIMUM_FUNCTION + 1] = {0};
    WK6_DEVICE_ATTRIBUTES diagControlAttributes = {0};
    UNICODE_STRING diagControlName;
    PDEVICE_OBJECT vendorControl;
    PVOID vendorControlHandle;
    ULONG bssAge;
    WKN6_STATUS (WK6_API *registerDriver)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[2]; } list;
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY orp;
    WKN_WPA_ATTACH_REQUEST at;
    WKN_WPA_REPLY ar;
    struct { WKN_WPA_SEND_REQUEST H; WKN6_U8 Frame[64]; } send;
    WKN_WPA_SEND_REPLY sr;
    WKN_WPA_OID_REPLY kr;
    DOID key;
    DEVENT e;
    PFILE_OBJECT f, control, events;
    PDEVICE_OBJECT pdo;
    PIRP held;
    WKN6_U8 b[128], ssid[36], tk[16];
    ULONG_PTR info;
    unsigned i, before;
    (void)unused;

    kern_host_key("\\Registry\\Machine\\RouteAWifi");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\RouteAWifi");
    CHECK(Wk6BindLowerNames(hostLookup));
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_620, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    WkNdisBindDiag(publishDiag);
    registerDriver = (WKN6_STATUS (WK6_API *)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *))Wk6Lookup("NdisMRegisterMiniportDriver");
    CHECK(registerDriver != NULL);
    driverObject = kern_make_driver();
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    pdo = kern_make_pdo();
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    settle();
    /* The face brought the image up and asked its first scan. */
    CHECK(adapterHandle && ((WK6_ADAPTER *)adapterHandle)->Wifi);
    CHECK(sawOid(DOT11_SCAN_REQUEST));
    readDiag(&diag);
    CHECK(diag.Count == 1 && diag.Rows[0].Provider == WK_DIAG_WKN6);
    CHECK(diag.Rows[0].Lifecycle == WK_DIAG_RUNNING && diag.Rows[0].OidSubmitted > 0);

    RtlInitUnicodeString(&diagControlName, L"\\Device\\RouteAWifiControl");
    diagControlAttributes.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    diagControlAttributes.DeviceName = &diagControlName;
    diagControlAttributes.MajorFunctions = diagControlEntries;
    CHECK(NdisRegisterDeviceEx(driverHandle, &diagControlAttributes,
        &vendorControl, &vendorControlHandle) == WKN6_STATUS_SUCCESS);
    CHECK(kern_named("\\Device\\RouteAWifiControl") == vendorControl);

    /* The door, made at the wrapper's first adapter, lists an 802.11 adapter. */
    door = kern_named("\\Device\\WkNdisWpa");
    CHECK(door != NULL && door->DriverObject == driverObject);
    f = dopen();
    CHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    CHECK(list.H.Total == 1 && list.H.Count == 1 && list.A[0].Wireless == WKN_WPA_YES);
    CHECK(!memcmp(list.A[0].Permanent, address, 6));
    dclose(f);

    /* A session. */
    control = dopen();
    events = dopen();
    o.Adapter = list.A[0].Number;
    CHECK(dctl(control, WKN_WPA_OPEN, &o, sizeof(o), &orp, sizeof(orp)) == WKN_WPA_OK);
    CHECK(!memcmp(orp.Permanent, address, 6));
    at.Token = orp.Token;
    CHECK(dctl(events, WKN_WPA_ATTACH, &at, sizeof(at), &ar, sizeof(ar)) == WKN_WPA_OK);

    /* A scan through the door while the face's first scan is out: completed
     * at once and coalesced, nothing more sent (record 0115, section 3.7);
     * then the image's confirm and the face's BSS list. */
    before = logged;
    CHECK(dset32(control, OID_SCAN, 0) == 0);
    settle();
    CHECK(logged == before && log802[logged - 1] == DOT11_SCAN_REQUEST);
    i = 0;
    dot11Status(STATUS_SCAN_CONFIRM, &i, 4);
    settle();
    CHECK(log802[logged - 1] == DOT11_ENUM_BSS_LIST);
    readDiag(&diag);
    CHECK(diag.Rows[0].Valid & WK_DIAG_BSS_AGE);
    bssAge = diag.Rows[0].BssAgeMs;
    before = logged;
    kern_sleep(40);
    readDiag(&diag);
    CHECK(diag.Rows[0].BssAgeMs > bssAge && logged == before);

    /* The supplicant's association order (record 0036, section 2):
     * infrastructure, WPA2-PSK, AES, then the SSID that starts the join. */
    before = logged;
    CHECK(dset32(control, OID_INFRASTRUCTURE, 1) == 0);
    CHECK(dset32(control, OID_AUTHENTICATION, 7) == 0);
    CHECK(dset32(control, OID_ENCRYPTION, 6) == 0);
    memset(ssid, 0, sizeof(ssid));
    put32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid1, 7);
    CHECK(dset(control, OID_SSID, ssid, sizeof(ssid)) == 0);
    settle();
    CHECK(logged > before && log802[logged - 1] == DOT11_CONNECT_REQUEST);
    CHECK(authAlgorithm == 7 && unicastCipher == 4);   /* RSNA-PSK, CCMP */

    /* The image connects: the session is told it is connected. */
    memset(b, 0, sizeof(b));
    dot11Status(STATUS_CONNECT_START, b, 8);
    b[0] = 0x80;
    b[1] = 1;
    memcpy(b + 4, bssid, 6);
    dot11Status(STATUS_ASSOC_START, b, 48);
    /* The completion names what was negotiated (uStatus 0 at 12; the
     * authentication, unicast and multicast ciphers at 52, 56 and 60):
     * RSNA-PSK and CCMP, as the image reports a WPA2-PSK association. */
    put32(b + 52, 7);
    put32(b + 56, 4);
    put32(b + 60, 4);
    dot11Status(STATUS_ASSOC_DONE, b, 96);
    memset(b + 4, 0, 8);
    dot11Status(STATUS_CONNECT_DONE, b, 8);
    settle();
    CHECK(nextState(events, &e, 20) && (e.H.State & WKN_WPA_STATE_CONNECTED));
    readDiag(&diag);
    CHECK(diag.Rows[0].Association == WK_DIAG_CONNECTED);

    /* Message 4 sent, held by the image; the pairwise key set behind it is
     * held by the door's fence and reaches the image only after the frame. */
    memset(&send, 0, sizeof(send));
    send.H.Epoch = 1;
    send.H.Length = 60;
    memcpy(send.Frame, bssid, 6);
    memcpy(send.Frame + 6, address, 6);
    send.Frame[12] = 0x88;
    send.Frame[13] = 0x8E;
    pendSend = 1;
    CHECK(dctl(control, WKN_WPA_SEND, &send, sizeof(send.H) + 60, &sr, sizeof(sr)) == WKN_WPA_OK);
    settle();
    CHECK(sends == 1 && pendingSend);
    memset(b, 0, sizeof(b));
    put32(b, 32 + 16);                              /* NDIS_802_11_KEY: Length */
    put32(b + 4, 0xC0000000U);                      /* transmit, pairwise, key 0 */
    put32(b + 8, 16);
    memcpy(b + 12, bssid, 6);
    for (i = 0; i < 16; ++i) tk[i] = (WKN6_U8)(0xA0 + i);
    memcpy(b + 32, tk, 16);
    key = oidRequest(OID_ADD_KEY, b, 48);
    held = kern_ioctl_start(door, control, WKN_WPA_SET, &key, sizeof(key.H) + 48, sizeof(kr));
    settle();
    CHECK(!kern_ioctl_done(held) && !keyAt);
    pendSend = 0;
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        completeSend();
        KeLowerIrql(old);
    }
    settle();
    CHECK(kern_ioctl_end(held, &kr, sizeof(kr), &info) == STATUS_SUCCESS);
    CHECK(kr.Reply.Result == WKN_WPA_NDIS && kr.Reply.NdisStatus == 0);
    /* DOT11_CIPHER_KEY_MAPPING_KEY_VALUE after the 12-byte array header:
     * the peer, CCMP, and its DOT11_KEY_ALGO_CCMP (28 bytes: the IV
     * counter, ulCCMPKeyLength 16 at 8, the key at 12). */
    CHECK(keyAt == 2 && lastKeyLength == 12 + 20 + 28);
    CHECK(!memcmp(lastKey + 12, bssid, 6) && get32(lastKey + 12 + 8) == 4);
    CHECK((lastKey[12 + 18] | (lastKey[12 + 19] << 8)) == 28 && get32(lastKey + 12 + 20 + 8) == 16);
    CHECK(!memcmp(lastKey + 12 + 20 + 12, tk, 16));

    /* The image loses the association: the session is told. */
    memset(b, 0, sizeof(b));
    memcpy(b + 4, bssid, 6);
    dot11Status(STATUS_DISASSOCIATION, b, 16);
    settle();
    CHECK(nextState(events, &e, 20) && !(e.H.State & WKN_WPA_STATE_CONNECTED));

    dclose(events);
    dclose(control);
    NdisDeregisterDeviceEx(vendorControlHandle);
    CHECK(!kern_named("\\Device\\RouteAWifiControl"));
    readDiag(&diag);
    CHECK(diag.Count == 1 && diag.Rows[0].Lifecycle == WK_DIAG_RUNNING);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(kern_named("\\Device\\WkNdisWpa") == door);
    readDiag(&diag);
    CHECK(diag.Count == 0);
}

int main(int argc, char **argv)
{
    const char *seed = argc > 1 ? argv[1] : "85";
    WifiFixture(fixtureSsid1, 7, 1);
    kern_start((unsigned)strtoul(seed, NULL, 10), 27, 2);
    kern_spawn(run, NULL, "route-a-wifi");
    kern_run();
    printf("wkn6routea_wifi_test: the door over the face on route A: %u checks passed\n", checks);
    return 0;
}
