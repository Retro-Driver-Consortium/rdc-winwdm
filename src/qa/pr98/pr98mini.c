/* PR98MINI.SYS, the probe miniport of reading R2 (design record 0113,
 * sections 3.5, 3.8 and 7). Test code only.
 *
 * An NDIS 5.0 deserialized miniport, BINARY_COMPATIBLE (the 2000 DDK's x86
 * default), loaded by NDIS.VXD for the bus probe's child node PR98\CHILD
 * (Net class, DevLoader *ndis). Its InitializeHandler logs:
 *  - NdisMGetDeviceProperty's physical, functional and next device objects,
 *    to compare with the child device object PR98BUS.SYS logged;
 *  - IoGetDeviceObjectPointer on \Device\Pr98Bus, its status and the device
 *    object, to compare with the bus probe's named device.
 * It answers the general and 802.3 queries a protocol asks, logs every OID
 * NDIS.VXD queries or sets (OID_PNP_SET_POWER among them, for R6), and has
 * no hardware: its link reports disconnected.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ndis.h>
#define PR98_TRACE_BODY
#include "pr98.h"

#define TAG "MINI"

static NDIS_HANDLE wrapper, adapter;
static UCHAR address[6] = { 0x02, 0x98, 0x00, 0x00, 0x00, 0x01 };
static ULONG filter, lookahead = 1500;

static const NDIS_OID supported[] = {
    OID_GEN_SUPPORTED_LIST, OID_GEN_HARDWARE_STATUS, OID_GEN_MEDIA_SUPPORTED, OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_MAXIMUM_FRAME_SIZE, OID_GEN_LINK_SPEED, OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE, OID_GEN_TRANSMIT_BLOCK_SIZE, OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION, OID_GEN_CURRENT_PACKET_FILTER, OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_DRIVER_VERSION,
    OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_MAC_OPTIONS, OID_GEN_MEDIA_CONNECT_STATUS, OID_GEN_MAXIMUM_SEND_PACKETS,
    OID_GEN_XMIT_OK, OID_GEN_RCV_OK, OID_GEN_XMIT_ERROR, OID_GEN_RCV_ERROR, OID_GEN_RCV_NO_BUFFER,
    OID_802_3_PERMANENT_ADDRESS, OID_802_3_CURRENT_ADDRESS, OID_802_3_MULTICAST_LIST, OID_802_3_MAXIMUM_LIST_SIZE,
};

static NDIS_STATUS NTAPI initialize(PNDIS_STATUS openError, PUINT selected, PNDIS_MEDIUM media, UINT count,
                                    NDIS_HANDLE handle, NDIS_HANDLE configuration)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL, next = NULL, bus = NULL;
    PFILE_OBJECT file = NULL;
    UNICODE_STRING name;
    NTSTATUS status;
    UINT i;
    (void)openError;
    (void)configuration;
    for (i = 0; i < count && media[i] != NdisMedium802_3; ++i) {}
    if (i == count) return NDIS_STATUS_UNSUPPORTED_MEDIA;
    *selected = i;
    adapter = handle;
    NdisMSetAttributesEx(handle, (NDIS_HANDLE)1, 0, NDIS_ATTRIBUTE_DESERIALIZE, NdisInterfaceInternal);
    NdisMGetDeviceProperty(handle, &pdo, &fdo, &next, NULL, NULL);
    pr98Line(TAG, "NdisMGetDeviceProperty physical", (ULONG)pdo);
    pr98Line(TAG, "  functional", (ULONG)fdo);
    pr98Line(TAG, "  next", (ULONG)next);
    RtlInitUnicodeString(&name, L"\\Device\\Pr98Bus");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &bus);
    pr98Line(TAG, "IoGetDeviceObjectPointer status", (ULONG)status);
    pr98Line(TAG, "  device", (ULONG)bus);
    if (NT_SUCCESS(status)) ObDereferenceObject(file);
    pr98Put("PR98 MINI initialized\r\n");
    return NDIS_STATUS_SUCCESS;
}

static VOID NTAPI halt(NDIS_HANDLE context)
{
    (void)context;
    pr98Put("PR98 MINI halt\r\n");
}

static NDIS_STATUS NTAPI reset(PBOOLEAN addressing, NDIS_HANDLE context)
{
    (void)context;
    *addressing = FALSE;
    pr98Put("PR98 MINI reset\r\n");
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS answer(PVOID buffer, ULONG length, PULONG written, PULONG needed, const void *data, ULONG size)
{
    if (length < size) {
        *needed = size;
        return NDIS_STATUS_INVALID_LENGTH;
    }
    NdisMoveMemory(buffer, (PVOID)data, size);
    *written = size;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS NTAPI query(NDIS_HANDLE context, NDIS_OID oid, PVOID buffer, ULONG length, PULONG written,
                               PULONG needed)
{
    ULONG v = 0;
    USHORT version = 0x0500;
    static const char vendor[] = "PR98 probe";
    (void)context;
    pr98Line(TAG, "query oid", oid);
    switch (oid) {
    case OID_GEN_SUPPORTED_LIST: return answer(buffer, length, written, needed, supported, sizeof(supported));
    case OID_GEN_MEDIA_SUPPORTED:
    case OID_GEN_MEDIA_IN_USE: v = NdisMedium802_3; break;
    case OID_GEN_HARDWARE_STATUS: v = NdisHardwareStatusReady; break;
    case OID_GEN_MAXIMUM_LOOKAHEAD:
    case OID_GEN_MAXIMUM_FRAME_SIZE: v = 1500; break;
    case OID_GEN_CURRENT_LOOKAHEAD: v = lookahead; break;
    case OID_GEN_MAXIMUM_TOTAL_SIZE:
    case OID_GEN_TRANSMIT_BLOCK_SIZE:
    case OID_GEN_RECEIVE_BLOCK_SIZE: v = 1514; break;
    case OID_GEN_TRANSMIT_BUFFER_SPACE:
    case OID_GEN_RECEIVE_BUFFER_SPACE: v = 16 * 1514; break;
    case OID_GEN_LINK_SPEED: v = 1000000; break;
    case OID_GEN_VENDOR_ID: v = 0x00FFFFFF; break;
    case OID_GEN_VENDOR_DESCRIPTION: return answer(buffer, length, written, needed, vendor, sizeof(vendor));
    case OID_GEN_DRIVER_VERSION: return answer(buffer, length, written, needed, &version, sizeof(version));
    case OID_GEN_CURRENT_PACKET_FILTER: v = filter; break;
    case OID_GEN_MAC_OPTIONS:
        v = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
        break;
    case OID_GEN_MEDIA_CONNECT_STATUS: v = NdisMediaStateDisconnected; break;
    case OID_GEN_MAXIMUM_SEND_PACKETS: v = 16; break;
    case OID_GEN_XMIT_OK: case OID_GEN_RCV_OK: case OID_GEN_XMIT_ERROR:
    case OID_GEN_RCV_ERROR: case OID_GEN_RCV_NO_BUFFER: v = 0; break;
    case OID_802_3_PERMANENT_ADDRESS:
    case OID_802_3_CURRENT_ADDRESS: return answer(buffer, length, written, needed, address, 6);
    case OID_802_3_MULTICAST_LIST: *written = 0; return NDIS_STATUS_SUCCESS;
    case OID_802_3_MAXIMUM_LIST_SIZE: v = 32; break;
    default:
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    return answer(buffer, length, written, needed, &v, sizeof(v));
}

static NDIS_STATUS NTAPI set(NDIS_HANDLE context, NDIS_OID oid, PVOID buffer, ULONG length, PULONG read,
                             PULONG needed)
{
    (void)context;
    pr98Line(TAG, "set oid", oid);
    *read = length;
    *needed = 0;
    switch (oid) {
    case OID_GEN_CURRENT_PACKET_FILTER:
        if (length < 4) return NDIS_STATUS_INVALID_LENGTH;
        filter = *(PULONG)buffer;
        return NDIS_STATUS_SUCCESS;
    case OID_GEN_CURRENT_LOOKAHEAD:
        if (length < 4) return NDIS_STATUS_INVALID_LENGTH;
        lookahead = *(PULONG)buffer;
        return NDIS_STATUS_SUCCESS;
    case OID_802_3_MULTICAST_LIST:
        return NDIS_STATUS_SUCCESS;
    case OID_PNP_SET_POWER:
        pr98Line(TAG, "  set power state", length >= 4 ? *(PULONG)buffer : 0xFFFFFFFFUL);
        return NDIS_STATUS_SUCCESS;
    default:
        return NDIS_STATUS_NOT_SUPPORTED;
    }
}

static VOID NTAPI sendPackets(NDIS_HANDLE context, PPNDIS_PACKET packets, UINT count)
{
    UINT i;
    (void)context;
    for (i = 0; i < count; ++i) NdisMSendComplete(adapter, packets[i], NDIS_STATUS_SUCCESS);
}

static NDIS_STATUS NTAPI transferData(PNDIS_PACKET packet, PUINT transferred, NDIS_HANDLE context,
                                      NDIS_HANDLE receive, UINT offset, UINT bytes)
{
    (void)packet; (void)context; (void)receive; (void)offset; (void)bytes;
    *transferred = 0;
    return NDIS_STATUS_FAILURE;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_MINIPORT_CHARACTERISTICS c;
    NDIS_STATUS status;
    NdisMInitializeWrapper(&wrapper, driver, path, NULL);
    NdisZeroMemory(&c, sizeof(c));
    c.MajorNdisVersion = 5;
    c.MinorNdisVersion = 0;
    c.InitializeHandler = initialize;
    c.HaltHandler = halt;
    c.QueryInformationHandler = query;
    c.SetInformationHandler = set;
    c.ResetHandler = reset;
    c.SendPacketsHandler = sendPackets;
    c.TransferDataHandler = transferData;
    status = NdisMRegisterMiniport(wrapper, &c, sizeof(c));
    pr98Line(TAG, "NdisMRegisterMiniport status", status);
    if (status != NDIS_STATUS_SUCCESS) NdisTerminateWrapper(wrapper, NULL);
    return status;
}
