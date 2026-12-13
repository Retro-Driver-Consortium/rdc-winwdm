/* Layout oracle for WDK 7.1 and WDK 10 NDIS declarations. Values are
 * extracted with the Windows x86 and x64 record layouts. Revision sizes
 * stop at the final field and can exclude trailing structure padding.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../ndis/ndis6abi.h"

#ifdef WKN6_LAYOUT_X86
#define ABI(x86, x64) (x86)
#else
#define ABI(x86, x64) (x64)
#endif

#define ASSERT_NAME_(line) wkn6_assert_##line
#define ASSERT_NAME(line) ASSERT_NAME_(line)
#define ASSERT(expr) typedef char ASSERT_NAME(__LINE__)[(expr) ? 1 : -1]
#define SIZE(x86, x64) ASSERT(sizeof(T) == ABI(x86, x64))
#define ALIGN_NAME_(line) wkn6_alignment_##line
#define ALIGN_NAME(line) ALIGN_NAME_(line)
#define ALIGN(x86, x64) \
    typedef struct { char pad; T value; } ASSERT_NAME(__LINE__); \
    typedef char ALIGN_NAME(__LINE__)[ \
        offsetof(ASSERT_NAME(__LINE__), value) == ABI(x86, x64) ? 1 : -1]
#define AT(field, x86, x64) ASSERT(offsetof(T, field) == ABI(x86, x64))
#define OID_AT(arm, field, x86, x64) \
    ASSERT(offsetof(T, Data) + offsetof(arm, field) == ABI(x86, x64))

ASSERT(sizeof(WKN6_PTR) == ABI(4, 8));

#define T WKN6_OBJECT_HEADER
SIZE(4, 4);
ALIGN(2, 2);
AT(Type, 0, 0);
AT(Revision, 1, 1);
AT(Size, 2, 2);
#undef T

#define T WKN6_NET_BUFFER
SIZE(96, 176);
ALIGN(8, 16);
AT(Next, 0, 0);
AT(CurrentMdl, 4, 8);
AT(CurrentMdlOffset, 8, 16);
AT(DataLength, 12, 24);
AT(MdlChain, 16, 32);
AT(DataOffset, 20, 40);
AT(ChecksumBias, 24, 48);
AT(Reserved, 26, 50);
AT(NdisPoolHandle, 28, 56);
AT(NdisReserved, 32, 64);
AT(ProtocolReserved, 40, 80);
AT(MiniportReserved, 64, 128);
AT(DataPhysicalAddress, 80, 160);
AT(SharedMemoryOrScatterGather, 88, 168);
#undef T

#define T WKN6_NET_BUFFER_LIST_CONTEXT
SIZE(8, 16);
ALIGN(8, 16);
AT(Next, 0, 0);
AT(Size, 4, 8);
AT(Offset, 6, 10);
#undef T

#define T WKN6_NET_BUFFER_LIST
SIZE(192, 368);
ALIGN(8, 16);
AT(Next, 0, 0);
AT(FirstNetBuffer, 4, 8);
AT(Context, 8, 16);
AT(ParentNetBufferList, 12, 24);
AT(NdisPoolHandle, 16, 32);
AT(NdisReserved, 24, 48);
AT(ProtocolReserved, 32, 64);
AT(MiniportReserved, 48, 96);
AT(Scratch, 56, 112);
AT(SourceHandle, 60, 120);
AT(NblFlags, 64, 128);
AT(ChildRefCount, 68, 132);
AT(Flags, 72, 136);
AT(Status, 76, 140);
AT(NetBufferListInfo, 80, 144);
AT(NetBufferListInfo[26], 184, 352);
ASSERT(sizeof(((T *)0)->NetBufferListInfo) / sizeof(WKN6_PTR) == 27);
#undef T

#define T WKN6_NET_BUFFER_LIST_POOL_PARAMETERS
SIZE(16, 16);
ALIGN(4, 4);
AT(Header, 0, 0);
AT(ProtocolId, 4, 4);
AT(AllocateNetBuffer, 5, 5);
AT(ContextSize, 6, 6);
AT(PoolTag, 8, 8);
AT(DataSize, 12, 12);
#undef T

#define T WKN6_OID_REQUEST
SIZE(152, 248);
ALIGN(4, 8);
AT(Header, 0, 0);
AT(RequestType, 4, 4);
AT(PortNumber, 8, 8);
AT(Timeout, 12, 12);
AT(RequestId, 16, 16);
AT(RequestHandle, 20, 24);
OID_AT(WKN6_OID_QUERY, Oid, 24, 32);
OID_AT(WKN6_OID_QUERY, InformationBuffer, 28, 40);
OID_AT(WKN6_OID_QUERY, InformationBufferLength, 32, 48);
OID_AT(WKN6_OID_QUERY, BytesWritten, 36, 52);
OID_AT(WKN6_OID_QUERY, BytesNeeded, 40, 56);
OID_AT(WKN6_OID_SET, Oid, 24, 32);
OID_AT(WKN6_OID_SET, InformationBuffer, 28, 40);
OID_AT(WKN6_OID_SET, InformationBufferLength, 32, 48);
OID_AT(WKN6_OID_SET, BytesRead, 36, 52);
OID_AT(WKN6_OID_SET, BytesNeeded, 40, 56);
OID_AT(WKN6_OID_METHOD, Oid, 24, 32);
OID_AT(WKN6_OID_METHOD, InformationBuffer, 28, 40);
OID_AT(WKN6_OID_METHOD, InputBufferLength, 32, 48);
OID_AT(WKN6_OID_METHOD, OutputBufferLength, 36, 52);
OID_AT(WKN6_OID_METHOD, MethodId, 40, 56);
OID_AT(WKN6_OID_METHOD, BytesWritten, 44, 60);
OID_AT(WKN6_OID_METHOD, BytesRead, 48, 64);
OID_AT(WKN6_OID_METHOD, BytesNeeded, 52, 68);
AT(NdisReserved, 56, 72);
AT(MiniportReserved, 120, 200);
AT(SourceReserved, 128, 216);
AT(SupportedRevision, 136, 232);
AT(Reserved2, 138, 234);
AT(SwitchId, 140, 236);
AT(VPortId, 144, 240);
AT(Flags, 148, 244);
#undef T

#define T WKN6_MINIPORT_DRIVER_CHARACTERISTICS
SIZE(84, 160);
ALIGN(4, 8);
AT(Header, 0, 0);
AT(MajorNdisVersion, 4, 4);
AT(MinorNdisVersion, 5, 5);
AT(MajorDriverVersion, 6, 6);
AT(MinorDriverVersion, 7, 7);
AT(Flags, 8, 8);
AT(SetOptionsHandler, 12, 16);
AT(InitializeHandlerEx, 16, 24);
AT(HaltHandlerEx, 20, 32);
AT(UnloadHandler, 24, 40);
AT(PauseHandler, 28, 48);
AT(RestartHandler, 32, 56);
AT(OidRequestHandler, 36, 64);
AT(SendNetBufferListsHandler, 40, 72);
AT(ReturnNetBufferListsHandler, 44, 80);
AT(CancelSendHandler, 48, 88);
AT(CheckForHangHandlerEx, 52, 96);
AT(ResetHandlerEx, 56, 104);
AT(DevicePnPEventNotifyHandler, 60, 112);
AT(ShutdownHandlerEx, 64, 120);
AT(CancelOidRequestHandler, 68, 128);
AT(DirectOidRequestHandler, 72, 136);
AT(CancelDirectOidRequestHandler, 76, 144);
AT(SynchronousOidRequestHandler, 80, 152);
#undef T

#define T WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES
SIZE(20, 32);
ALIGN(4, 8);
AT(Header, 0, 0);
AT(MiniportAdapterContext, 4, 8);
AT(AttributeFlags, 8, 16);
AT(CheckForHangTimeInSeconds, 12, 20);
AT(InterfaceType, 16, 24);
#undef T

#define T WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES
SIZE(208, 224);
ALIGN(8, 8);
AT(Header, 0, 0);
AT(MediaType, 8, 8);
AT(MtuSize, 16, 16);
AT(MaxXmitLinkSpeed, 24, 24);
AT(XmitLinkSpeed, 32, 32);
AT(MaxRcvLinkSpeed, 40, 40);
AT(RcvLinkSpeed, 48, 48);
AT(MediaConnectState, 56, 56);
AT(MediaDuplexState, 60, 60);
AT(LookaheadSize, 64, 64);
AT(PowerManagementCapabilities, 68, 72);
AT(MacOptions, 72, 80);
AT(SupportedPacketFilters, 76, 84);
AT(MaxMulticastListSize, 80, 88);
AT(MacAddressLength, 84, 92);
AT(PermanentMacAddress, 86, 94);
AT(CurrentMacAddress, 118, 126);
AT(RecvScaleCapabilities, 152, 160);
AT(AccessType, 156, 168);
AT(DirectionType, 160, 172);
AT(ConnectionType, 164, 176);
AT(IfType, 168, 180);
AT(IfConnectorPresent, 170, 182);
AT(SupportedStatistics, 172, 184);
AT(SupportedPauseFunctions, 176, 188);
AT(DataBackFillSize, 180, 192);
AT(ContextBackFillSize, 184, 196);
AT(SupportedOidList, 188, 200);
AT(SupportedOidListLength, 192, 208);
AT(AutoNegotiationFlags, 196, 212);
AT(PowerManagementCapabilitiesEx, 200, 216);
#undef T

#define T WKN6_STATUS_INDICATION
SIZE(68, 112);
ALIGN(4, 8);
AT(Header, 0, 0);
AT(SourceHandle, 4, 8);
AT(PortNumber, 8, 16);
AT(StatusCode, 12, 20);
AT(Flags, 16, 24);
AT(DestinationHandle, 20, 32);
AT(RequestId, 24, 40);
AT(StatusBuffer, 28, 48);
AT(StatusBufferSize, 32, 56);
AT(Guid, 36, 60);
AT(NdisReserved, 52, 80);
#undef T

#define T WKN6_LINK_STATE
SIZE(40, 40);
ALIGN(8, 8);
AT(Header, 0, 0);
AT(MediaConnectState, 4, 4);
AT(MediaDuplexState, 8, 8);
AT(XmitLinkSpeed, 16, 16);
AT(RcvLinkSpeed, 24, 24);
AT(PauseFunctions, 32, 32);
AT(AutoNegotiationFlags, 36, 36);
#undef T

#define T WKN6_STATISTICS_INFO
SIZE(152, 152);
ALIGN(8, 8);
AT(SupportedStatistics, 4, 4);
AT(InDiscards, 8, 8);
AT(InErrors, 16, 16);
AT(InUnicastPackets, 32, 32);
AT(InMulticastPackets, 40, 40);
AT(InBroadcastPackets, 48, 48);
AT(OutUnicastPackets, 64, 64);
AT(OutMulticastPackets, 72, 72);
AT(OutBroadcastPackets, 80, 80);
AT(OutErrors, 88, 88);
AT(OutBroadcastOctets, 144, 144);
#undef T

#define T WKN6_LINK_PARAMETERS
SIZE(32, 32);
ALIGN(8, 8);
AT(MediaDuplexState, 4, 4);
AT(XmitLinkSpeed, 8, 8);
AT(RcvLinkSpeed, 16, 16);
AT(PauseFunctions, 24, 24);
AT(AutoNegotiationFlags, 28, 28);
#undef T

#define T WKN6_INTERRUPT_MODERATION_PARAMETERS
SIZE(12, 12);
ALIGN(4, 4);
AT(Flags, 4, 4);
AT(InterruptModeration, 8, 8);
#undef T

ASSERT(WKN6_SIZE_STATISTICS_1 == 152);
ASSERT(WKN6_SIZE_LINK_PARAMETERS_1 == 32);
ASSERT(WKN6_SIZE_INTERRUPT_MODERATION_1 == 12);
ASSERT(WKN6_SIZE_CHARACTERISTICS_1 == ABI(72, 136));
ASSERT(WKN6_SIZE_CHARACTERISTICS_2 == ABI(80, 152));
ASSERT(WKN6_SIZE_CHARACTERISTICS_3 == ABI(84, 160));
ASSERT(WKN6_SIZE_REGISTRATION_1 == ABI(20, 28));
ASSERT(WKN6_SIZE_REGISTRATION_2 == ABI(20, 28));
ASSERT(WKN6_SIZE_PM_1 == 52);
ASSERT(WKN6_SIZE_PM_2 == 60);
ASSERT(WKN6_SIZE_SS_1 == ABI(16, 24));
ASSERT(WKN6_SIZE_HW_ASSIST_1 == ABI(8, 16));
ASSERT(WKN6_SIZE_HW_ASSIST_2 == ABI(24, 48));
ASSERT(WKN6_SIZE_HW_ASSIST_3 == ABI(40, 80));
ASSERT(WKN6_SIZE_HW_ASSIST_4 == ABI(48, 96));
ASSERT(WKN6_SIZE_NDK_1 == ABI(12, 16));
ASSERT(WKN6_SIZE_PACKET_DIRECT_1 == 9);
ASSERT(WKN6_SIZE_GENERAL_1 == ABI(200, 216));
ASSERT(WKN6_SIZE_GENERAL_2 == ABI(204, 224));
ASSERT(WKN6_SIZE_OID_REQUEST_1 == ABI(140, 236));
ASSERT(WKN6_SIZE_OID_REQUEST_2 == ABI(152, 248));
ASSERT(WKN6_SIZE_STATUS_INDICATION_1 == ABI(68, 112));
ASSERT(WKN6_SIZE_LINK_STATE_1 == ABI(40, 40));
ASSERT(WKN6_SIZE_NBL_POOL_PARAMETERS_1 == ABI(16, 16));
ASSERT(WKN6_INFO_CANCEL_ID == 5);
ASSERT(WKN6_INFO_COUNT == 27);

#define T WKN6_PM_CAPABILITIES
AT(SupportedWakeUpEvents, 52, 52);
AT(MediaSpecificWakeUpEvents, 56, 56);
#undef T

#define T WKN6_SS_CHARACTERISTICS
SIZE(16, 24);
AT(Header, 0, 0);
AT(Flags, 4, 4);
AT(IdleNotificationHandler, 8, 8);
AT(CancelIdleNotificationHandler, 12, 16);
#undef T

#define T WKN6_HARDWARE_ASSIST_ATTRIBUTES
AT(HardwareSriovCapabilities, 24, 48);
AT(HardwareQosCapabilities, 32, 64);
AT(HardwareGftOffloadCapabilities, 40, 80);
#undef T

#define T WKN6_NDK_ATTRIBUTES
AT(Enabled, 4, 4);
AT(Capabilities, 8, 8);
#undef T

#define T WKN6_PACKET_DIRECT_ATTRIBUTES
AT(Flags, 4, 4);
AT(DmaAddressWidth, 8, 8);
#undef T

#if defined(_MSC_VER) && _MSC_VER < 1300
/* Layout assertions alone do not exercise MSVC 6 code generation. */
void WkN6LayoutAccess(WKN6_NET_BUFFER_LIST *list, WKN6_NET_BUFFER_LIST_CONTEXT *context,
    WKN6_NET_BUFFER *buffer, WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *general)
{
    WKN6_NET_BUFFER_LIST local;
    local.NdisReserved[0] = context->Next;
    list->FirstNetBuffer = buffer;
    list->NdisReserved[0] = local.NdisReserved[0];
    buffer->DataPhysicalAddress = general->MaxXmitLinkSpeed;
}
#endif

#ifndef WKN6_LAYOUT_X86
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ndis/ndis6pure.h"
#include "../include/wkvercap.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
static unsigned checks;
#define CHECK(e) do { \
    ++checks; \
    if (!(e)) { fprintf(stderr, "ndis6_pure_test.c:%d: %s\n", __LINE__, #e); exit(1); } \
} while (0)

static void checkRegistration(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    unsigned i, notes;
    WKN6_U8 marker;
    static const size_t required[] = {
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, InitializeHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, HaltHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, UnloadHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, PauseHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, RestartHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, OidRequestHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, SendNetBufferListsHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, ReturnNetBufferListsHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelSendHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, DevicePnPEventNotifyHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, ShutdownHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelOidRequestHandler)
    };
    static const struct {
        unsigned Major, Minor, Revision, Size;
        WKN6_STATUS Status;
    } versions[] = {
        {6, 0, 1, WKN6_SIZE_CHARACTERISTICS_1, WKN6_STATUS_SUCCESS},
        {6, 0, 1, WKN6_SIZE_CHARACTERISTICS_1 + 10, WKN6_STATUS_SUCCESS},
        {6, 1, 1, WKN6_SIZE_CHARACTERISTICS_1, WKN6_STATUS_SUCCESS},
        {6, 1, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_SUCCESS},
        {6, 1, 2, WKN6_SIZE_CHARACTERISTICS_2 - 1, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 20, 1, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 20, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_SUCCESS},
        {6, 2, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_VERSION},
        {6, 21, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_VERSION},
        {6, 29, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_VERSION},
        {6, 30, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_SUCCESS},
        {6, 40, 2, WKN6_SIZE_CHARACTERISTICS_2 + 17, WKN6_STATUS_SUCCESS},
        {6, 50, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_SUCCESS},
        {6, 60, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_SUCCESS},
        {6, 79, 3, WKN6_SIZE_CHARACTERISTICS_3, WKN6_STATUS_BAD_VERSION},
        {6, 80, 3, WKN6_SIZE_CHARACTERISTICS_3, WKN6_STATUS_SUCCESS},
        {6, 89, 3, WKN6_SIZE_CHARACTERISTICS_3 + 8, WKN6_STATUS_SUCCESS},
        {6, 89, 3, WKN6_SIZE_CHARACTERISTICS_3 - 1, WKN6_STATUS_SUCCESS},
        {6, 90, 3, WKN6_SIZE_CHARACTERISTICS_3, WKN6_STATUS_BAD_VERSION},
        {6, 0, 2, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 20, 3, WKN6_SIZE_CHARACTERISTICS_3, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 20, 4, WKN6_SIZE_CHARACTERISTICS_3, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 30, 1, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_CHARACTERISTICS},
        {5, 1, 1, WKN6_SIZE_CHARACTERISTICS_1, WKN6_STATUS_BAD_VERSION},
        {6, 0, 0, WKN6_SIZE_CHARACTERISTICS_1, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 1, 3, WKN6_SIZE_CHARACTERISTICS_2, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 0, 1, WKN6_SIZE_CHARACTERISTICS_1 - 1, WKN6_STATUS_BAD_CHARACTERISTICS},
        {6, 20, 2, WKN6_SIZE_CHARACTERISTICS_2 - 1, WKN6_STATUS_BAD_CHARACTERISTICS}
    };
    static const struct {
        int Found;
        WKN6_U32 Type, Size, Value, Level, Notes, Api;
    } caps[] = {
        {0, 0, 0, 0, 0x614, 0, 0x60014},
        {1, 4, 4, 0x614, 0x614, 0, 0x60014},
        {1, 4, 4, 0x600, 0x600, WKVC_NOTE_LOWERED, 0x60000},
        {1, 4, 4, 0x601, 0x601, WKVC_NOTE_LOWERED, 0x60001},
        {1, 4, 4, 0x620, 0x614, WKVC_NOTE_NOT_UNDERSTOOD, 0x60014},
        {1, 4, 4, 0x501, 0x614, WKVC_NOTE_NOT_UNDERSTOOD, 0x60014},
        {1, 4, 3, 0x600, 0x614, WKVC_NOTE_NOT_UNDERSTOOD, 0x60014},
        {1, 1, 4, 0x601, 0x614, WKVC_NOTE_NOT_UNDERSTOOD, 0x60014}
    };
    static const struct {
        const char *Text;
        unsigned Value, Notes;
    } ini[] = {
        {NULL, 0x614, 0}, {"6.20", 0x614, 0}, {"0x614", 0x614, 0},
        {" 6.1\t", 0x601, WKVC_NOTE_LOWERED}, {"\t0X0600 ", 0x600, WKVC_NOTE_LOWERED},
        {"6.0", 0x600, WKVC_NOTE_LOWERED}, {"", 0x614, WKVC_NOTE_NOT_UNDERSTOOD},
        {"6.0oops", 0x614, WKVC_NOTE_NOT_UNDERSTOOD}, {"0x", 0x614, WKVC_NOTE_NOT_UNDERSTOOD},
        {"0x000000600", 0x614, WKVC_NOTE_NOT_UNDERSTOOD}, {"6.30", 0x614, WKVC_NOTE_NOT_UNDERSTOOD}
    };
    memset(&c, 0, sizeof(c));
    c.Header.Type = WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS;
    for (i = 0; i < COUNT(required); ++i)
        *(WKN6_PTR *)((WKN6_U8 *)&c + required[i]) = &marker;
    c.DirectOidRequestHandler = c.CancelDirectOidRequestHandler = &marker;
    c.Flags = WKN6_WDM_DRIVER;
    for (i = 0; i < COUNT(versions); ++i) {
        c.Header.Revision = versions[i].Revision;
        c.Header.Size = versions[i].Size;
        c.MajorNdisVersion = versions[i].Major;
        c.MinorNdisVersion = versions[i].Minor;
        CHECK(WkN6CheckCharacteristics(&c, NULL) == versions[i].Status);
    }
    CHECK(!WkN6CharacteristicsSize(0) && !WkN6CharacteristicsSize(4));
    for (i = 30; i <= 89; ++i) {
        static const unsigned sizes[] = { WKN6_SIZE_CHARACTERISTICS_2 - 1,
            WKN6_SIZE_CHARACTERISTICS_2, WKN6_SIZE_CHARACTERISTICS_3 - 1,
            WKN6_SIZE_CHARACTERISTICS_3 };
        unsigned j, revision;
        c.MinorNdisVersion = (WKN6_U8)i;
        for (revision = 2; revision <= 4; ++revision) {
            c.Header.Revision = (WKN6_U8)revision;
            for (j = 0; j < COUNT(sizes); ++j) {
                WKN6_U8 effective = 0xff;
                unsigned minor = i == 89 && (j == 1 || j == 2) ? 70 : i;
                WKN6_STATUS expected = WKN6_STATUS_SUCCESS;
                if (i < 80 && i != 30 && i != 40 && i != 50 && i != 60 && i != 70)
                    expected = WKN6_STATUS_BAD_VERSION;
                else if (!j || (minor >= 80 && (revision < 3 || j < 3)))
                    expected = WKN6_STATUS_BAD_CHARACTERISTICS;
                c.Header.Size = sizes[j];
                CHECK(WkN6CheckCharacteristics(&c, &effective) == expected);
                if (expected == WKN6_STATUS_SUCCESS) CHECK(effective == minor);
            }
        }
    }
    c.CancelDirectOidRequestHandler = NULL;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.DirectOidRequestHandler = NULL;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 30;
    c.Header.Revision = 2;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 89;
    c.Header.Revision = 3;
    c.DirectOidRequestHandler = c.CancelDirectOidRequestHandler = &marker;
    c.SynchronousOidRequestHandler = &marker;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_SUCCESS);
    c.Header.Revision = 2;
    c.MinorNdisVersion = 20;
    c.Header.Size = WKN6_SIZE_CHARACTERISTICS_2;
    c.Header.Type = WKN6_OBJECT_DEFAULT;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(WkN6CheckCharacteristics(NULL, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.Header.Type = WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS;
    for (i = 0; i < COUNT(required); ++i) {
        WKN6_PTR *entry = (WKN6_PTR *)((WKN6_U8 *)&c + required[i]);
        *entry = NULL;
        CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
        *entry = &marker;
    }
    c.CheckForHangHandlerEx = &marker;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.ResetHandlerEx = &marker;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_SUCCESS);
    c.Flags = WKN6_INTERMEDIATE_DRIVER;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.Flags = 0;
    c.CancelDirectOidRequestHandler = NULL;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.DirectOidRequestHandler = NULL;
    /* Neither handler: accepted at 6.20 (the Windows 7 NDIS accepts the RTL8157 vendor driver's record
     * without them); from 6.30 the shared rule still asks for both. */
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_SUCCESS);
    c.MinorNdisVersion = 30;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 1;
    CHECK(WkN6CheckCharacteristics(&c, NULL) == WKN6_STATUS_SUCCESS);
    for (i = 0; i < COUNT(caps); ++i) {
        unsigned level = WkN6ReportedLevel(caps[i].Found, caps[i].Type, caps[i].Size,
            caps[i].Value, &notes);
        CHECK(level == caps[i].Level && notes == caps[i].Notes);
        CHECK(WkN6GetVersion(level) == caps[i].Api);
    }
    for (i = 0; i < COUNT(ini); ++i) {
        CHECK(WkN6ReportedLevelIni(ini[i].Text, &notes) == ini[i].Value);
        CHECK(notes == ini[i].Notes);
    }
}

static void checkState(void)
{
    WKN6_ADAPTER_STATE a;
    WKN6_U32 halt;
    WKN6_OID_REQUEST q = {0}, other = {0};
    int addressing = -1;

    WkN6StateInit(&a);
    CHECK(a.State == WKN6_INITIALIZING);
    CHECK(WkN6SendAcquire(&a) == WKN6_STATUS_PAUSED);
    CHECK(WkN6ReceiveAcquire(&a) == WKN6_RX_REFUSE);
    CHECK(WkN6OidBegin(&a, &q) == WKN6_STATUS_FAILURE);
    CHECK(WkN6ResetBegin(&a) == WKN6_STATUS_FAILURE);
    CHECK(!WkN6PauseBegin(&a) && !WkN6PauseComplete(&a));
    CHECK(!WkN6RestartBegin(&a) && !WkN6RestartComplete(&a, WKN6_STATUS_SUCCESS));
    CHECK(WkN6InitDone(&a) && a.State == WKN6_PAUSED);
    CHECK(!WkN6InitDone(&a));
    CHECK(WkN6OidBegin(&a, &q) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6OidBegin(&a, &other) == WKN6_STATUS_RESOURCES);
    CHECK(!WkN6OidComplete(&a, &other, WKN6_STATUS_SUCCESS));
    CHECK(!WkN6OidComplete(&a, &q, WKN6_STATUS_PENDING));
    CHECK(WkN6RestartBegin(&a) && a.State == WKN6_RESTARTING);
    CHECK(WkN6ReceiveAcquire(&a) == WKN6_RX_HOLD);
    CHECK(WkN6SendAcquire(&a) == WKN6_STATUS_PAUSED);
    CHECK(!WkN6RestartComplete(&a, WKN6_STATUS_PENDING));
    CHECK(WkN6RestartComplete(&a, WKN6_STATUS_FAILURE) && a.State == WKN6_PAUSED);
    CHECK(!WkN6RestartBegin(&a));
    CHECK(WkN6ReceiveRelease(&a));
    CHECK(WkN6RestartBegin(&a));
    CHECK(WkN6RestartComplete(&a, WKN6_STATUS_SUCCESS) && a.State == WKN6_RUNNING);
    CHECK(WkN6OidComplete(&a, &q, WKN6_STATUS_FAILURE));
    other.RequestType = WKN6_REQUEST_METHOD;
    CHECK(WkN6OidBegin(&a, &other) == WKN6_STATUS_NOT_SUPPORTED);

    CHECK(WkN6ResetBegin(&a) == WKN6_STATUS_SUCCESS && a.State == WKN6_RUNNING);
    CHECK(WkN6ResetBegin(&a) == WKN6_STATUS_RESET_IN_PROGRESS);
    CHECK(!WkN6ResetComplete(&a, WKN6_STATUS_PENDING, 1, &addressing) && addressing == -1);
    CHECK(WkN6SendAcquire(&a) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6ReceiveAcquire(&a) == WKN6_RX_INDICATE);
    CHECK(!WkN6Halt(&a, WKN6_STOP_DISABLED, &halt));
    CHECK(WkN6PauseBegin(&a) && a.State == WKN6_PAUSING);
    CHECK(WkN6OidBegin(&a, &q) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6SendAcquire(&a) == WKN6_STATUS_PAUSED);
    CHECK(WkN6ReceiveAcquire(&a) == WKN6_RX_INDICATE);
    CHECK(WkN6PauseComplete(&a) && a.State == WKN6_PAUSING);
    CHECK(!WkN6PauseComplete(&a));
    CHECK(WkN6ReceiveRelease(&a) && a.State == WKN6_PAUSING);
    CHECK(WkN6SendRelease(&a) && a.State == WKN6_PAUSING);
    CHECK(WkN6ReceiveRelease(&a) && a.State == WKN6_PAUSED);
    CHECK(!WkN6ReceiveRelease(&a) && !WkN6SendRelease(&a));
    CHECK(WkN6ReceiveAcquire(&a) == WKN6_RX_REFUSE);
    CHECK(WkN6Halt(&a, WKN6_STOP_DISABLED, &halt) && halt == WKN6_HALT_DISABLED);
    CHECK(!WkN6HaltDrained(&a));
    CHECK(WkN6ResetComplete(&a, WKN6_STATUS_SUCCESS, 1, &addressing) && addressing);
    CHECK(!WkN6ResetComplete(&a, WKN6_STATUS_SUCCESS, 0, &addressing));
    CHECK(!WkN6HaltDrained(&a));
    CHECK(WkN6OidComplete(&a, &q, WKN6_STATUS_REQUEST_ABORTED));
    CHECK(WkN6HaltDrained(&a));

    WkN6StateInit(&a);
    CHECK(!WkN6Halt(&a, WKN6_STOP_SURPRISE, &halt) && !WkN6HaltDrained(&a));
    CHECK(WkN6Halt(&a, WKN6_STOP_INIT_FAILED, &halt) && halt == WKN6_HALT_INIT_FAILED);
    CHECK(!WkN6Halt(&a, WKN6_STOP_SURPRISE, &halt));
    WkN6StateInit(&a);
    CHECK(WkN6InitDone(&a));
    CHECK(WkN6Halt(&a, WKN6_STOP_DEINITIALIZED, &halt) && halt == WKN6_HALT_DEINITIALIZED);
    WkN6StateInit(&a);
    CHECK(WkN6InitDone(&a) && WkN6RestartBegin(&a));
    CHECK(WkN6Halt(&a, WKN6_STOP_SURPRISE, &halt) && halt == WKN6_HALT_SURPRISE_REMOVED);
    CHECK(!WkN6HaltDrained(&a));
    CHECK(WkN6RestartComplete(&a, WKN6_STATUS_FAILURE) && WkN6HaltDrained(&a));
    WkN6StateInit(&a);
    CHECK(WkN6InitDone(&a) && WkN6RestartBegin(&a) && WkN6RestartComplete(&a, WKN6_STATUS_SUCCESS));
    CHECK(WkN6PauseBegin(&a) && WkN6Halt(&a, WKN6_STOP_SURPRISE, &halt));
    CHECK(!WkN6HaltDrained(&a));
    CHECK(WkN6PauseComplete(&a) && WkN6HaltDrained(&a));
}

typedef struct TEST_MDL {
    struct TEST_MDL *Next;
    const WKN6_U8 *Data;
    WKN6_U32 Length;
    int Live;
} TEST_MDL;

typedef struct TEST_IO {
    TEST_MDL Pool[8];
    WKN6_U8 Backfill[16];
    unsigned Allocated, Freed, Returned, Adds, Claims;
    int Fail, PrependExtra;
    WKN6_NET_BUFFER_LIST *Last;
    WKN6_U32 Flags;
} TEST_IO;

static int describeMdl(void *context, WKN6_PTR handle, WKN6_PTR *next,
    const WKN6_U8 **data, WKN6_U32 *length)
{
    const TEST_MDL *mdl = handle;
    (void)context;
    if (!mdl->Live) return 0;
    *next = mdl->Next;
    *length = mdl->Length;
    if (!data) return 1;
    *data = mdl->Data;
    return 1;
}

static WKN6_PTR makeMdl(void *context, WKN6_U8 *data, WKN6_U32 length)
{
    TEST_IO *io = context;
    unsigned i;
    if (io->Fail) return NULL;
    for (i = 0; i < COUNT(io->Pool); ++i) {
        TEST_MDL *mdl = &io->Pool[i];
        if (mdl->Live) continue;
        mdl->Live = 1;
        mdl->Next = NULL;
        mdl->Data = data;
        mdl->Length = length;
        ++io->Allocated;
        return mdl;
    }
    return NULL;
}

static WKN6_PTR partialMdl(void *context, WKN6_PTR handle, WKN6_U32 offset, WKN6_U32 length)
{
    TEST_MDL *mdl = handle;
    CHECK(mdl->Live && offset <= mdl->Length && length <= mdl->Length - offset);
    return makeMdl(context, (WKN6_U8 *)mdl->Data + offset, length);
}

static WKN6_PTR prependMdl(void *context, WKN6_U32 length, WKN6_PTR next)
{
    TEST_IO *io = context;
    TEST_MDL *mdl;
    length += io->PrependExtra;
    if (length > sizeof(io->Backfill)) return NULL;
    mdl = makeMdl(io, io->Backfill, length);
    if (mdl) mdl->Next = next;
    return mdl;
}

static int isRetreated(void *context, WKN6_PTR handle)
{
    TEST_IO *io = context;
    TEST_MDL *mdl = handle;
    return mdl->Live && mdl->Data == io->Backfill;
}

static void freeMdl(void *context, WKN6_PTR handle)
{
    TEST_IO *io = context;
    TEST_MDL *mdl = handle;
    unsigned i;
    for (i = 0; i < COUNT(io->Pool); ++i) if (mdl == &io->Pool[i]) break;
    CHECK(i < COUNT(io->Pool) && mdl->Live);
    mdl->Live = 0;
    ++io->Freed;
}

static WKN6_I32 addRef(void *context, volatile WKN6_I32 *value, WKN6_I32 delta)
{
    TEST_IO *io = context;
    ++io->Adds;
    *value += delta;
    CHECK(*value >= 0);
    return *value;
}

static int claim(void *context, volatile WKN6_I32 *value)
{
    TEST_IO *io = context;
    ++io->Claims;
    CHECK(*value == 0 || *value == 1);
    if (!*value) return 0;
    *value = 0;
    return 1;
}

static void returnList(void *context, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    TEST_IO *io = context;
    ++io->Returned;
    io->Last = list;
    io->Flags = flags;
}

static void checkBuffers(void)
{
    TEST_IO io = {0};
    WKN6_MDL_OPS mdl = { &io, describeMdl, makeMdl, partialMdl, prependMdl, isRetreated, freeMdl };
    WKN6_RX_OPS rx = { &mdl, &io, addRef, claim, returnList };
    WKN6_U8 data[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, copy[16], otherCopy[16];
    TEST_MDL tail = { NULL, data + 4, 6, 1 }, empty = { &tail, NULL, 0, 1 };
    TEST_MDL head = { &empty, data, 4, 1 };
    WKN6_NET_BUFFER a = {0}, b = {0};
    WKN6_NET_BUFFER_LIST list = {0}, foreign = {0}, *chain, *next;
    WKN6_BLOCK blocks[2], *block;
    WKN6_POOL pool;
    WKN6_SEND_PACKET sends[3] = {{0}};
    WKN6_PIECE pieces[] = {{ data + 2, 2 }, { data + 4, 4 }};
    WKN6_RX_LIST owner;
    WKN6_RX_PACKET packets[2] = {{0}};
    WKN6_PTR packet;
    WKN6_STATUS status;
    unsigned i;

    CHECK(WkN6NetBufferWindow(&a, &mdl, &head, 2, 7));
    CHECK(a.CurrentMdl == &head && a.CurrentMdlOffset == 2 && a.DataOffset == 2 && a.DataLength == 7);
    CHECK(!WkN6NetBufferWindow(&a, &mdl, &head, 4, 7));
    CHECK(!WkN6NetBufferWindow(&a, &mdl, &head, 1, (WKN6_U32)-1));
    tail.Next = &empty;
    CHECK(!WkN6NetBufferWindow(&a, &mdl, &head, 0, 2));
    tail.Next = NULL;
    CHECK(WkN6AdvanceNetBufferDataStart(&a, &mdl, 3, 0) == WKN6_STATUS_SUCCESS);
    CHECK(a.MdlChain == &head && a.CurrentMdl == &tail && a.CurrentMdlOffset == 1);
    CHECK(a.DataOffset == 5 && a.DataLength == 4);
    CHECK(WkN6AdvanceNetBufferDataStart(&a, &mdl, 5, 0) == WKN6_STATUS_INVALID_LENGTH);
    CHECK(WkN6RetreatNetBufferDataStart(&a, &mdl, 2, 10) == WKN6_STATUS_SUCCESS);
    CHECK(a.CurrentMdlOffset == 3 && a.DataLength == 6 && a.CurrentMdl == &head);
    io.Fail = 1;
    CHECK(WkN6RetreatNetBufferDataStart(&a, &mdl, 5, 4) == WKN6_STATUS_RESOURCES);
    CHECK(a.MdlChain == &head && a.DataOffset == 3 && a.DataLength == 6);
    io.Fail = 0;
    mdl.IsRetreated = NULL;
    CHECK(WkN6RetreatNetBufferDataStart(&a, &mdl, 5, 4) == WKN6_STATUS_SUCCESS);
    mdl.IsRetreated = isRetreated;
    CHECK(a.CurrentMdl != &head && a.CurrentMdlOffset == 4 && a.DataLength == 11);
    CHECK(((TEST_MDL *)a.MdlChain)->Next == &head);
    CHECK(WkN6AdvanceNetBufferDataStart(&a, &mdl, 7, 1) == WKN6_STATUS_SUCCESS);
    CHECK(a.MdlChain == &head && a.DataOffset == 5 && a.DataLength == 4);
    CHECK(a.CurrentMdl == &tail && a.CurrentMdlOffset == 1 && head.Live && empty.Live);
    CHECK(io.Allocated == 1 && io.Freed == 1);
    io.PrependExtra = 3;
    CHECK(WkN6RetreatNetBufferDataStart(&a, &mdl, 7, 4) == WKN6_STATUS_SUCCESS);
    CHECK(a.CurrentMdl == a.MdlChain && a.DataOffset == 7 &&
        a.CurrentMdlOffset == 7 && a.DataLength == 11);
    CHECK(WkN6AdvanceNetBufferDataStart(&a, &mdl, 7, 1) == WKN6_STATUS_SUCCESS);
    CHECK(a.MdlChain == &head && a.DataOffset == 5 && a.DataLength == 4);
    io.PrependExtra = -1;
    CHECK(WkN6RetreatNetBufferDataStart(&a, &mdl, 7, 4) == WKN6_STATUS_INVALID_LENGTH);
    CHECK(a.MdlChain == &head && a.DataOffset == 5 && a.DataLength == 4);
    CHECK(io.Allocated == 3 && io.Freed == 3);
    CHECK(WkN6AdvanceNetBufferDataStart(&a, &mdl, 4, 0) == WKN6_STATUS_SUCCESS);
    CHECK(!a.DataLength && a.CurrentMdl == &tail && a.CurrentMdlOffset == 5);
    CHECK(WkN6NetBufferWindow(&a, &mdl, &head, 10, 0) && !a.CurrentMdl);

    WkN6PoolInit(&pool, blocks, COUNT(blocks));
    block = WkN6PoolAlloc(&pool, copy);
    CHECK(block && block->List.Context == copy && block->List.FirstNetBuffer == &block->Buffer);
    CHECK(block->List.NdisPoolHandle == &pool && block->Buffer.NdisPoolHandle == &pool);
    CHECK(WkN6PoolLeaks(&pool) == 1 && !WkN6PoolFree(&pool, &foreign));
    CHECK(WkN6PoolFree(&pool, &block->List) && !WkN6PoolFree(&pool, &block->List));
    for (i = 0; i < COUNT(sends); ++i) {
        sends[i].MdlChain = &head;
        sends[i].DataOffset = 2;
        sends[i].DataLength = 6;
        sends[i].Packet = &sends[i];
        sends[i].CancelId = &blocks[i % COUNT(blocks)];
        sends[i].Context = &a;
    }
    chain = WkN6TranslateSends(&pool, &mdl, sends, COUNT(sends), &pool, 0);
    CHECK(chain && chain->SourceHandle == &pool && chain->Context == &a && chain->Status == 0);
    CHECK(chain->NetBufferListInfo[WKN6_INFO_CANCEL_ID] == sends[0].CancelId);
    CHECK(!chain->NetBufferListInfo[WKN6_INFO_CHECKSUM] && !chain->NetBufferListInfo[WKN6_INFO_VLAN]);
    CHECK(((WKN6_NET_BUFFER *)chain->FirstNetBuffer)->CurrentMdl == &head);
    CHECK(((WKN6_NET_BUFFER *)chain->FirstNetBuffer)->CurrentMdlOffset == 2);
    CHECK(sends[0].Status == WKN6_STATUS_PENDING && sends[1].Status == WKN6_STATUS_PENDING);
    CHECK(sends[2].Status == WKN6_STATUS_RESOURCES && WkN6PoolLeaks(&pool) == 2);
    CHECK(!WkN6PoolFree(&pool, chain));
    next = chain->Next;
    CHECK(next && !next->Next);
    next->Status = WKN6_STATUS_PAUSED;
    CHECK(WkN6CompleteSend(&pool, &mdl, next, &packet, &status));
    CHECK(packet == &sends[1] && status == WKN6_STATUS_RESOURCES);
    CHECK(!WkN6CompleteSend(&pool, &mdl, next, &packet, &status));
    chain->Status = WKN6_STATUS_INVALID_DATA;
    CHECK(WkN6CompleteSend(&pool, &mdl, chain, &packet, &status));
    CHECK(packet == &sends[0] && status == WKN6_STATUS_FAILURE);
    CHECK(WkN6SendStatus(WKN6_STATUS_REQUEST_ABORTED) == WKN6_STATUS_REQUEST_ABORTED);
    CHECK(WkN6SendStatus(0xc023000cU) == WKN6_STATUS_REQUEST_ABORTED);
    CHECK(WkN6SendStatus(WKN6_STATUS_RESOURCES) == WKN6_STATUS_RESOURCES);
    CHECK(io.Freed == 3 && pool.Peak == 2 && pool.Misses == 1);
    sends[0].Pieces = pieces;
    sends[0].PieceCount = COUNT(pieces);
    sends[0].CopyBuffer = copy;
    sends[0].CopyCapacity = 5;
    CHECK(!WkN6TranslateSends(&pool, &mdl, sends, 1, &pool, 1));
    sends[0].CopyCapacity = sizeof(copy);
    sends[0].DataLength = 7;
    CHECK(!WkN6TranslateSends(&pool, &mdl, sends, 1, &pool, 1));
    sends[0].DataLength = 6;
    chain = WkN6TranslateSends(&pool, &mdl, sends, 1, &pool, 1);
    CHECK(chain && !memcmp(copy, data + 2, 6));
    CHECK(((WKN6_NET_BUFFER *)chain->FirstNetBuffer)->CurrentMdl != &head);
    CHECK(!((WKN6_NET_BUFFER *)chain->FirstNetBuffer)->DataOffset);
    CHECK(WkN6CompleteSend(&pool, &mdl, chain, &packet, &status));
    CHECK(packet == &sends[0] && status == WKN6_STATUS_SUCCESS);
    CHECK(!WkN6PoolLeaks(&pool) && pool.Allocations == pool.Frees && io.Allocated == io.Freed);

    CHECK(WkN6NetBufferWindow(&a, &mdl, &head, 1, 2));
    CHECK(WkN6NetBufferWindow(&b, &mdl, &head, 3, 5));
    a.Next = &b;
    list.FirstNetBuffer = &a;
    packets[0].CopyBuffer = copy;
    packets[0].CopyCapacity = sizeof(copy);
    packets[1].CopyBuffer = otherCopy;
    packets[1].CopyCapacity = sizeof(otherCopy);
    CHECK(WkN6TranslateReceive(&owner, &rx, &list, 0, 0, 0, packets, 2) == 2);
    CHECK(owner.References == 3 && packets[0].Length == 2 && packets[1].Length == 5);
    CHECK(((TEST_MDL *)packets[0].Mdl)->Length == 2 && ((TEST_MDL *)packets[0].Mdl)->Data == data + 1);
    CHECK(((TEST_MDL *)packets[1].Mdl)->Data == otherCopy && !memcmp(otherCopy, data + 3, 5));
    CHECK(head.Data == data && head.Length == 4 && head.Next == &empty);
    CHECK(WkN6ReturnPacket(&packets[1], 0) && !io.Returned);
    CHECK(!WkN6ReturnPacket(&packets[1], 0));
    WkN6FinishReceive(&owner, 0);
    WkN6FinishReceive(&owner, 0);
    CHECK(!io.Returned && owner.References == 1);
    CHECK(WkN6ReturnPacket(&packets[0], WKN6_RETURN_DISPATCH_LEVEL));
    CHECK(io.Returned == 1 && io.Last == &list && io.Flags == WKN6_RETURN_DISPATCH_LEVEL);

    CHECK(WkN6TranslateReceive(&owner, &rx, &list, WKN6_RECEIVE_RESOURCES, 0, 0, packets, 2) == 2);
    CHECK(packets[0].Status == WKN6_STATUS_RESOURCES && packets[1].Status == WKN6_STATUS_RESOURCES);
    CHECK(((TEST_MDL *)packets[0].Mdl)->Data == copy && !memcmp(copy, data + 1, 2));
    CHECK(WkN6ReturnPacket(&packets[0], 0));
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 1 && !owner.References && !packets[1].Live);
    CHECK(!WkN6ReturnPacket(&packets[1], 0) && io.Allocated == io.Freed);

    CHECK(WkN6TranslateReceive(&owner, &rx, &list, 0, 1, 4, packets, 2) == 1);
    CHECK(((TEST_MDL *)packets[0].Mdl)->Data == copy && packets[0].Status == WKN6_STATUS_SUCCESS);
    CHECK(WkN6ReturnPacket(&packets[0], 0) && io.Returned == 1);
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 2);
    CHECK(WkN6TranslateReceive(&owner, &rx, &list, 0, 0, 0, packets, 1) == 1);
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 2 && WkN6ReturnPacket(&packets[0], 0) && io.Returned == 3);
    io.Fail = 1;
    CHECK(!WkN6TranslateReceive(&owner, &rx, &list, 0, 0, 0, packets, 2));
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 4 && io.Allocated == io.Freed);
    io.Fail = 0;
    b.Next = &a;
    CHECK(!WkN6TranslateReceive(&owner, &rx, &list, 0, 0, 0, packets, 2));
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 5);
    b.Next = NULL;
    a.CurrentMdlOffset = 3;
    packets[0].CopyCapacity = 4;
    CHECK(!WkN6TranslateReceive(&owner, &rx, &list, 0, 0, 0, packets, 2));
    WkN6FinishReceive(&owner, 0);
    CHECK(io.Returned == 6 && io.Allocated == io.Freed && io.Adds && io.Claims);
}

#define VENDOR_OID 0xff010201U
#define REJECTED_OID 0xff010202U

typedef struct FAKE_MINIPORT {
    WKN6_OID_REQUEST *Pending;
    WKN6_U32 Order[16];
    unsigned Count;
    WKN6_STATUS SetStatus;
} FAKE_MINIPORT;

static WKN6_STATUS fakeOid(FAKE_MINIPORT *miniport, WKN6_OID_REQUEST *r)
{
    static const struct {
        WKN6_U32 Oid, Type;
        WKN6_STATUS Status;
    } handlers[] = {
        { VENDOR_OID, WKN6_REQUEST_QUERY, WKN6_STATUS_PENDING },
        { REJECTED_OID, WKN6_REQUEST_QUERY, WKN6_STATUS_INVALID_OID },
        { WKN6_OID_GEN_STATISTICS, WKN6_REQUEST_QUERY_STATS, WKN6_STATUS_PENDING },
        { WKN6_OID_GEN_CURRENT_PACKET_FILTER, WKN6_REQUEST_SET, WKN6_STATUS_SUCCESS },
        { WKN6_OID_802_3_MULTICAST_LIST, WKN6_REQUEST_SET, WKN6_STATUS_SUCCESS },
        { WKN6_OID_GEN_CURRENT_LOOKAHEAD, WKN6_REQUEST_SET, WKN6_STATUS_SUCCESS },
        { WKN6_OID_GEN_LINK_PARAMETERS, WKN6_REQUEST_SET, WKN6_STATUS_NOT_SUPPORTED },
        { WKN6_OID_GEN_INTERRUPT_MODERATION, WKN6_REQUEST_SET, WKN6_STATUS_SUCCESS }
    };
    WKN6_U32 oid = r->RequestType == WKN6_REQUEST_SET ? r->Data.Set.Oid : r->Data.Query.Oid;
    unsigned i;

    CHECK(r->Header.Type == WKN6_OBJECT_OID_REQUEST && r->Header.Revision == 1);
    CHECK(r->Header.Size == WKN6_SIZE_OID_REQUEST_1 && r->RequestId == r && !r->PortNumber);
    CHECK(!miniport->Pending && miniport->Count < COUNT(miniport->Order));
    miniport->Order[miniport->Count++] = oid;
    for (i = 0; i < COUNT(handlers); ++i) {
        WKN6_STATUS status;
        if (handlers[i].Oid != oid) continue;
        CHECK(r->RequestType == handlers[i].Type);
        status = handlers[i].Status;
        if (status == WKN6_STATUS_PENDING) miniport->Pending = r;
        if (r->RequestType == WKN6_REQUEST_SET) {
            if (miniport->SetStatus) return miniport->SetStatus;
            if (status == WKN6_STATUS_SUCCESS) r->Data.Set.BytesRead = r->Data.Set.InformationBufferLength;
        }
        return status;
    }
    return WKN6_STATUS_INVALID_OID;
}

static void request(WKN6_OID_REQUEST *r, WKN6_U32 kind, WKN6_U32 oid,
    void *buffer, WKN6_U32 bytes)
{
    memset(r, 0, sizeof(*r));
    r->RequestType = kind;
    if (kind == WKN6_REQUEST_SET) {
        r->Data.Set.Oid = oid;
        r->Data.Set.InformationBuffer = buffer;
        r->Data.Set.InformationBufferLength = bytes;
    } else {
        r->Data.Query.Oid = oid;
        r->Data.Query.InformationBuffer = buffer;
        r->Data.Query.InformationBufferLength = bytes;
    }
}

static void checkOids(void)
{
    static const WKN6_U32 imageOids[] = {
        VENDOR_OID, WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_STATISTICS,
        WKN6_OID_GEN_INTERRUPT_MODERATION, WKN6_OID_PNP_SET_POWER,
        0x0101010a, 0xfc01020d, 0x00010203, 0x0001021f, VENDOR_OID,
        REJECTED_OID, WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE, 0x0002021b
    };
    static const struct {
        WKN6_U32 Oid, Value;
    } local[] = {
        { WKN6_OID_GEN_HARDWARE_STATUS, 0 }, { WKN6_OID_GEN_MEDIA_SUPPORTED, 0 },
        { WKN6_OID_GEN_MEDIA_IN_USE, 0 }, { WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, 300 },
        { WKN6_OID_GEN_CURRENT_LOOKAHEAD, 300 }, { WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, 1500 },
        { WKN6_OID_GEN_LINK_SPEED, 25000000 }, { WKN6_OID_GEN_TRANSMIT_BUFFER_SPACE, 6056 },
        { WKN6_OID_GEN_RECEIVE_BUFFER_SPACE, 12112 }, { WKN6_OID_GEN_TRANSMIT_BLOCK_SIZE, 1514 },
        { WKN6_OID_GEN_RECEIVE_BLOCK_SIZE, 1514 }, { WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE, 1514 },
        { WKN6_OID_GEN_MAC_OPTIONS, 0x13f }, { WKN6_OID_GEN_MEDIA_CONNECT_STATUS, 1 },
        { WKN6_OID_GEN_VENDOR_DRIVER_VERSION, 0x10203 }, { WKN6_OID_GEN_CURRENT_PACKET_FILTER, 0 },
        { WKN6_OID_802_3_MAXIMUM_LIST_SIZE, 2 }, { WKN6_OID_802_3_RCV_ERROR_ALIGNMENT, 0 },
        { WKN6_OID_802_3_XMIT_ONE_COLLISION, 0 }, { WKN6_OID_802_3_XMIT_MORE_COLLISIONS, 0 }
    };
    static const WKN6_U32 hidden[] = {
        WKN6_OID_PNP_CAPABILITIES, WKN6_OID_PNP_QUERY_POWER, WKN6_OID_PNP_SET_POWER,
        WKN6_OID_PNP_ENABLE_WAKE_UP, WKN6_OID_PNP_ADD_WAKE_UP_PATTERN,
        WKN6_OID_PNP_REMOVE_WAKE_UP_PATTERN, WKN6_OID_PNP_WAKE_UP_PATTERN_LIST,
        WKN6_OID_PNP_WAKE_UP_OK, WKN6_OID_PNP_WAKE_UP_ERROR, WKN6_OID_GEN_STATISTICS,
        WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_INTERRUPT_MODERATION,
        0x0101010a, 0xfc01020d, 0x00010203, 0x0001021f, 0x0002021b, 0xff00ff00
    };
    static const struct {
        WKN6_U32 Oid, Expected;
    } statistics[] = {
        {WKN6_OID_GEN_XMIT_OK, 14}, {WKN6_OID_GEN_RCV_OK, 29},
        {WKN6_OID_GEN_XMIT_ERROR, 0}, {WKN6_OID_GEN_RCV_ERROR, 7}
    };
    WKN6_OID_ATTRIBUTES attrs = {0};
    WKN6_OID_VALUES values;
    WKN6_LINK link = {0};
    WKN6_ADAPTER_STATE a;
    WKN6_OID_REQUEST r, other = {0};
    WKN6_OID_TRANSACTION tx;
    WKN6_REPLAY replay = {0};
    WKN6_STATUS status;
    FAKE_MINIPORT fake = {0};
    WKN6_U32 out[40], value;
    WKN6_U64 wide;
    WKN6_U8 multicast[12], addr[] = {1, 2, 3, 4, 5, 6};
    unsigned i, j, bytes;
    const void *expected;

    attrs.Mtu = 1500;
    attrs.Lookahead = 300;
    attrs.MaxMulticast = 2;
    attrs.MacOptions = 0xffffffffU;
    attrs.SupportedFilters = 0xf;
    attrs.TxSpace = 6056;
    attrs.RxSpace = 12112;
    attrs.DriverVersion = 0x10203;
    attrs.MaxXmitSpeed = 2500000000ULL;
    attrs.Permanent[0] = 0x12;
    attrs.Permanent[1] = 0x34;
    attrs.Permanent[2] = 0x56;
    attrs.Current[0] = 2;
    attrs.Description = "USB Ethernet";
    attrs.ImageOids = imageOids;
    attrs.ImageOidCount = COUNT(imageOids);
    link.MediaStatus = 1;
    link.XmitSpeed = WKN6_LINK_SPEED_UNKNOWN;
    WkN6OidValuesInit(&values, &attrs, multicast, sizeof(multicast));
    WkN6StateInit(&a);
    CHECK(WkN6InitDone(&a));

    for (i = 0; i < COUNT(local); ++i) {
        value = (WKN6_U32)-1;
        request(&r, WKN6_REQUEST_QUERY, local[i].Oid, &value, sizeof(value));
        CHECK(!WkN6OidAnswer(&attrs, &link, &values, WKN6_RUNNING, &r, &tx, &status));
        CHECK(status == WKN6_STATUS_SUCCESS && value == local[i].Value);
        CHECK(r.Data.Query.BytesWritten == sizeof(value) && !r.Data.Query.BytesNeeded);
    }
    request(&r, WKN6_REQUEST_QUERY, WKN6_OID_GEN_HARDWARE_STATUS, &value, sizeof(value));
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, WKN6_PAUSED, &r, &tx, &status));
    CHECK(status == 0 && value == 4);
    for (i = 0; i < 6; ++i) {
        static const WKN6_U32 oids[] = {
            WKN6_OID_GEN_VENDOR_ID, WKN6_OID_GEN_VENDOR_DESCRIPTION, WKN6_OID_GEN_DRIVER_VERSION,
            WKN6_OID_802_3_PERMANENT_ADDRESS, WKN6_OID_802_3_CURRENT_ADDRESS,
            WKN6_OID_802_3_MULTICAST_LIST
        };
        static const WKN6_U8 oui[] = {0x12, 0x34, 0x56, 0};
        static const WKN6_U16 version = 0x0500;
        switch (i) {
        case 0: expected = oui; bytes = sizeof(oui); break;
        case 1: expected = attrs.Description; bytes = (unsigned)strlen(attrs.Description) + 1; break;
        case 2: expected = &version; bytes = sizeof(version); break;
        case 3: expected = attrs.Permanent; bytes = sizeof(attrs.Permanent); break;
        case 4: expected = attrs.Current; bytes = sizeof(attrs.Current); break;
        default: expected = multicast; bytes = 0; break;
        }
        request(&r, WKN6_REQUEST_QUERY, oids[i], out, sizeof(out));
        CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
        CHECK(status == 0 && r.Data.Query.BytesWritten == bytes && !memcmp(out, expected, bytes));
    }
    link.XmitSpeed = 123456789012ULL;
    request(&r, WKN6_REQUEST_QUERY, WKN6_OID_GEN_LINK_SPEED, &value, sizeof(value));
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(value == 1234567890U);
    link.XmitSpeed = 500000000000ULL;
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(value == (WKN6_U32)-1);

    request(&r, WKN6_REQUEST_QUERY, WKN6_OID_GEN_SUPPORTED_LIST, out, 3);
    out[0] = (WKN6_U32)-1;
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(status == WKN6_STATUS_BUFFER_TOO_SHORT && !r.Data.Query.BytesWritten && out[0] == (WKN6_U32)-1);
    CHECK(r.Data.Query.BytesNeeded == 34 * sizeof(value));
    r.Data.Query.InformationBufferLength = sizeof(out);
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(status == 0 && r.Data.Query.BytesWritten == 34 * sizeof(value));
    CHECK(out[0] == WKN6_OID_GEN_SUPPORTED_LIST && out[32] == VENDOR_OID && out[33] == REJECTED_OID);
    for (i = 0; i < COUNT(hidden); ++i) {
        for (j = 0; j < 34; ++j) CHECK(out[j] != hidden[i]);
        request(&r, WKN6_REQUEST_QUERY, hidden[i], &value, sizeof(value));
        CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
        CHECK(status == WKN6_STATUS_NOT_SUPPORTED && !r.Data.Query.BytesWritten);
    }
    request(&r, WKN6_REQUEST_SET, WKN6_OID_PNP_SET_POWER, &value, sizeof(value));
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_NOT_SUPPORTED);
    request(&r, WKN6_REQUEST_SET, WKN6_OID_802_3_CURRENT_ADDRESS, addr, sizeof(addr));
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_NOT_SUPPORTED);
    request(&r, WKN6_REQUEST_METHOD, WKN6_OID_GEN_LINK_SPEED, &value, sizeof(value));
    r.Data.Method.BytesNeeded = r.Data.Method.BytesRead = r.Data.Method.BytesWritten = 42;
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!r.Data.Method.BytesNeeded && !r.Data.Method.BytesRead && !r.Data.Method.BytesWritten);
    request(&r, WKN6_REQUEST_QUERY, VENDOR_OID, &value, sizeof(value));
    r.PortNumber = 1;
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_NOT_SUPPORTED);
    r.PortNumber = 0;
    CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(WkN6OidBegin(&a, &tx.ImageRequest) == WKN6_STATUS_SUCCESS);
    CHECK(fakeOid(&fake, &tx.ImageRequest) == WKN6_STATUS_PENDING);
    CHECK(WkN6OidBegin(&a, &other) == WKN6_STATUS_RESOURCES);
    CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_PENDING) == WKN6_STATUS_PENDING);
    *(WKN6_U32 *)fake.Pending->Data.Query.InformationBuffer = 73;
    fake.Pending->Data.Query.BytesWritten = sizeof(value);
    CHECK(WkN6OidComplete(&a, fake.Pending, WKN6_STATUS_SUCCESS));
    fake.Pending = NULL;
    CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_SUCCESS);
    CHECK(value == 73 && r.Data.Query.BytesWritten == sizeof(value));
    tx.ImageRequest.Data.Query.BytesWritten = sizeof(value) + 1;
    CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_INVALID_DATA);

    request(&r, WKN6_REQUEST_QUERY, REJECTED_OID, &value, sizeof(value));
    CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    status = fakeOid(&fake, &tx.ImageRequest);
    CHECK(WkN6OidFinish(&values, &r, &tx, status) == WKN6_STATUS_INVALID_OID);
    fake.Count = 0;
    for (i = 0; i < COUNT(statistics); ++i) {
        request(&r, WKN6_REQUEST_QUERY_STATS, statistics[i].Oid, &value, sizeof(value));
        CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
        CHECK(fakeOid(&fake, &tx.ImageRequest) == WKN6_STATUS_PENDING);
        CHECK(fake.Pending->Data.Query.InformationBuffer == &tx.Statistics);
        tx.Statistics.SupportedStatistics = WKN6_STATS_OUT_UNICAST_PACKETS |
            WKN6_STATS_OUT_MULTICAST_PACKETS | WKN6_STATS_IN_UNICAST_PACKETS |
            WKN6_STATS_IN_BROADCAST_PACKETS | WKN6_STATS_IN_ERRORS | WKN6_STATS_IN_DISCARDS;
        tx.Statistics.OutUnicastPackets = 0x10000000bULL;
        tx.Statistics.OutMulticastPackets = 3;
        tx.Statistics.OutBroadcastPackets = 91;
        tx.Statistics.InUnicastPackets = 17;
        tx.Statistics.InBroadcastPackets = 12;
        tx.Statistics.OutErrors = 93;
        tx.Statistics.InErrors = 0x100000007ULL;
        tx.Statistics.InDiscards = 0x10000000cULL;
        fake.Pending->Data.Query.BytesWritten = WKN6_SIZE_STATISTICS_1 - 1;
        CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_INVALID_DATA);
        fake.Pending->Data.Query.BytesWritten = WKN6_SIZE_STATISTICS_1;
        fake.Pending = NULL;
        CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_SUCCESS);
        CHECK(value == statistics[i].Expected && r.Data.Query.BytesWritten == sizeof(value));
        value = 99;
        CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_NOT_SUPPORTED) == WKN6_STATUS_SUCCESS);
        CHECK(!value && r.Data.Query.BytesWritten == sizeof(value));
    }
    for (i = 0; i < 2; ++i) {
        static const WKN6_U32 advertised = WKN6_OID_GEN_RCV_NO_BUFFER;
        attrs.ImageOids = i ? &advertised : imageOids;
        attrs.ImageOidCount = i ? 1 : COUNT(imageOids);
        for (j = 0; j <= sizeof(wide); ++j) {
            request(&r, WKN6_REQUEST_QUERY_STATS, WKN6_OID_GEN_RCV_NO_BUFFER, &wide, j);
            wide = 99;
            if (j < sizeof(value)) {
                CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
                CHECK(status == WKN6_STATUS_BUFFER_TOO_SHORT && r.Data.Query.BytesNeeded == sizeof(wide));
                CHECK(!r.Data.Query.BytesWritten && wide == 99);
                continue;
            }
            CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
            CHECK(status == WKN6_STATUS_PENDING &&
                tx.ImageRequest.Data.Query.Oid == WKN6_OID_GEN_STATISTICS);
            CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_NOT_SUPPORTED) ==
                WKN6_STATUS_NOT_SUPPORTED && !r.Data.Query.BytesWritten && wide == 99);
            tx.Statistics.InDiscards = 0x20000000cULL;
            tx.Statistics.InErrors = 0x100000007ULL;
            tx.ImageRequest.Data.Query.BytesWritten = WKN6_SIZE_STATISTICS_1;
            CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_SUCCESS);
            if (j == sizeof(wide)) {
                CHECK(wide == 0x100000005ULL && r.Data.Query.BytesWritten == sizeof(wide));
            } else {
                WKN6_U32 narrow;
                memcpy(&narrow, &wide, sizeof(narrow));
                CHECK(narrow == 5 && r.Data.Query.BytesWritten == sizeof(narrow));
            }
        }
    }
    attrs.ImageOids = imageOids;
    attrs.ImageOidCount = COUNT(imageOids);

    for (i = 0; i < 2; ++i) {
        request(&r, WKN6_REQUEST_QUERY_STATS, statistics[i].Oid, &wide, sizeof(wide));
        CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
        tx.Statistics.SupportedStatistics = WKN6_STATS_OUT_UNICAST_PACKETS |
            WKN6_STATS_OUT_MULTICAST_PACKETS | WKN6_STATS_IN_UNICAST_PACKETS |
            WKN6_STATS_IN_BROADCAST_PACKETS;
        tx.Statistics.OutUnicastPackets = 0xffffffffULL;
        tx.Statistics.OutMulticastPackets = 15;
        tx.Statistics.InUnicastPackets = 0x100000011ULL;
        tx.Statistics.InBroadcastPackets = 12;
        tx.ImageRequest.Data.Query.BytesWritten = WKN6_SIZE_STATISTICS_1;
        CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_SUCCESS) == WKN6_STATUS_SUCCESS);
        CHECK(wide == 0x100000000ULL + statistics[i].Expected &&
            r.Data.Query.BytesWritten == sizeof(wide) && !r.Data.Query.BytesNeeded);
        CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_NOT_SUPPORTED) == WKN6_STATUS_SUCCESS);
        CHECK(!wide && r.Data.Query.BytesWritten == sizeof(wide));

        for (j = 0; j < 8; ++j) {
            request(&r, WKN6_REQUEST_QUERY_STATS, statistics[i].Oid, out, j);
            out[0] = out[1] = (WKN6_U32)-1;
            if (j < 4) {
                CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
                CHECK(status == WKN6_STATUS_BUFFER_TOO_SHORT && r.Data.Query.BytesNeeded == 8 &&
                    !r.Data.Query.BytesWritten && out[0] == (WKN6_U32)-1);
            } else {
                CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
                CHECK(WkN6OidFinish(&values, &r, &tx, WKN6_STATUS_NOT_SUPPORTED) == WKN6_STATUS_SUCCESS);
                CHECK(!out[0] && out[1] == (WKN6_U32)-1 &&
                    r.Data.Query.BytesWritten == 4 && !r.Data.Query.BytesNeeded);
            }
        }
    }
    request(&r, WKN6_REQUEST_SET, WKN6_OID_GEN_CURRENT_PACKET_FILTER, &value, 2);
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(status == WKN6_STATUS_INVALID_LENGTH && r.Data.Set.BytesNeeded == 4 && !r.Data.Set.BytesRead);
    value = 0x100;
    r.Data.Set.InformationBufferLength = sizeof(value);
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(status == WKN6_STATUS_NOT_SUPPORTED);
    value = 3;
    CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    fake.SetStatus = WKN6_STATUS_FAILURE;
    CHECK(WkN6OidFinish(&values, &r, &tx, fakeOid(&fake, &tx.ImageRequest)) == WKN6_STATUS_FAILURE);
    CHECK(!values.Filter);
    fake.SetStatus = 0;
    CHECK(WkN6OidFinish(&values, &r, &tx, fakeOid(&fake, &tx.ImageRequest)) == WKN6_STATUS_SUCCESS);
    CHECK(values.Filter == 3 && r.Data.Set.BytesRead == 4);
    request(&r, WKN6_REQUEST_SET, WKN6_OID_802_3_MULTICAST_LIST, addr, sizeof(addr) - 1);
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_INVALID_LENGTH);
    r.Data.Set.InformationBufferLength = 18;
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == 0xc0010009U);
    r.Data.Set.InformationBufferLength = sizeof(addr);
    CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(WkN6OidFinish(&values, &r, &tx, fakeOid(&fake, &tx.ImageRequest)) == WKN6_STATUS_SUCCESS);
    CHECK(values.MulticastBytes == sizeof(addr) && !memcmp(values.Multicast, addr, sizeof(addr)));
    value = attrs.Lookahead + 1;
    request(&r, WKN6_REQUEST_SET, WKN6_OID_GEN_CURRENT_LOOKAHEAD, &value, sizeof(value));
    CHECK(!WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status) && status == WKN6_STATUS_INVALID_DATA);
    value = 128;
    CHECK(WkN6OidAnswer(&attrs, &link, &values, a.State, &r, &tx, &status));
    CHECK(WkN6OidFinish(&values, &r, &tx, fakeOid(&fake, &tx.ImageRequest)) == WKN6_STATUS_SUCCESS);
    CHECK(values.Lookahead == 128);

    fake.Count = 0;
    while (WkN6ReplayNext(&replay, &attrs, &values, &link, 1, &r)) {
        if (fake.Count == 0) CHECK(!*(WKN6_U32 *)r.Data.Set.InformationBuffer);
        if (fake.Count == 1) CHECK(!r.Data.Set.InformationBufferLength && !r.Data.Set.InformationBuffer);
        if (fake.Count == 2) CHECK(((WKN6_LINK_PARAMETERS *)r.Data.Set.InformationBuffer)->XmitLinkSpeed == link.XmitSpeed);
        if (fake.Count == 3) CHECK(((WKN6_INTERRUPT_MODERATION_PARAMETERS *)r.Data.Set.InformationBuffer)->InterruptModeration == 3);
        CHECK(WkN6OidBegin(&a, &r) == WKN6_STATUS_SUCCESS);
        status = fakeOid(&fake, &r);
        CHECK(status == (fake.Count == 3 ? WKN6_STATUS_NOT_SUPPORTED : WKN6_STATUS_SUCCESS));
        CHECK(WkN6OidComplete(&a, &r, status));
    }
    CHECK(fake.Count == 4 && fake.Order[0] == WKN6_OID_GEN_CURRENT_PACKET_FILTER);
    CHECK(fake.Order[1] == WKN6_OID_802_3_MULTICAST_LIST && fake.Order[2] == WKN6_OID_GEN_LINK_PARAMETERS);
    CHECK(fake.Order[3] == WKN6_OID_GEN_INTERRUPT_MODERATION);
    fake.Count = replay.Step = 0;
    while (WkN6ReplayNext(&replay, &attrs, &values, &link, 0, &r)) {
        if (fake.Count == 0) CHECK(*(WKN6_U32 *)r.Data.Set.InformationBuffer == 3);
        if (fake.Count == 1) CHECK(r.Data.Set.InformationBufferLength == sizeof(addr) &&
            !memcmp(r.Data.Set.InformationBuffer, addr, sizeof(addr)));
        if (fake.Count == 2) CHECK(*(WKN6_U32 *)r.Data.Set.InformationBuffer == 128);
        CHECK(fakeOid(&fake, &r) == WKN6_STATUS_SUCCESS);
    }
    CHECK(fake.Count == 3 && fake.Order[2] == WKN6_OID_GEN_CURRENT_LOOKAHEAD);
    attrs.ImageOidCount = 0;
    replay.Step = 0;
    CHECK(WkN6ReplayNext(&replay, &attrs, &values, &link, 1, &r));
    CHECK(WkN6ReplayNext(&replay, &attrs, &values, &link, 1, &r));
    CHECK(!WkN6ReplayNext(&replay, &attrs, &values, &link, 1, &r));
}

static void checkStatus(void)
{
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES attrs = {0};
    WKN6_STATUS_INDICATION ind = {0};
    WKN6_LINK_STATE state = {0};
    WKN6_LINK link;
    WKN6_STATUS_RESULT result;
    WKN6_U32 scalar = 20000;
    struct {
        WKN6_OBJECT_HEADER Header;
        WKN6_U32 Status, Flags;
    } oper = {{WKN6_OBJECT_DEFAULT, 1, 12}, 2, 1};

    attrs.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
    attrs.Header.Revision = 1;
    attrs.Header.Size = WKN6_SIZE_GENERAL_1;
    attrs.MacAddressLength = 6;
    attrs.MediaConnectState = WKN6_MEDIA_CONNECTED;
    attrs.XmitLinkSpeed = 10000000;
    CHECK(WkN6LinkInit(&link, &attrs) && !link.MediaStatus && link.XmitSpeed == 10000000);
    attrs.Header.Revision = 2;
    CHECK(!WkN6LinkInit(&link, &attrs));
    attrs.Header.Size = WKN6_SIZE_GENERAL_2;
    attrs.MediaType = 16;
    CHECK(!WkN6LinkInit(&link, &attrs));
    attrs.MediaType = WKN6_MEDIUM_802_3;
    attrs.MediaConnectState = WKN6_MEDIA_UNKNOWN;
    CHECK(WkN6LinkInit(&link, &attrs) && link.MediaStatus == 1);

    ind.Header.Type = WKN6_OBJECT_STATUS_INDICATION;
    ind.Header.Revision = 1;
    ind.Header.Size = WKN6_SIZE_STATUS_INDICATION_1;
    ind.StatusCode = WKN6_STATUS_LINK_STATE;
    ind.StatusBuffer = &state;
    ind.StatusBufferSize = sizeof(state);
    state.Header.Type = WKN6_OBJECT_DEFAULT;
    state.Header.Revision = 1;
    state.Header.Size = WKN6_SIZE_LINK_STATE_1;
    state.MediaConnectState = WKN6_MEDIA_CONNECTED;
    state.XmitLinkSpeed = 1000000000;
    state.RcvLinkSpeed = 2000000000;
    state.MediaDuplexState = 2;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_PASS && result.Code == WKN6_STATUS_MEDIA_CONNECT && result.Complete);
    CHECK(link.Connect == WKN6_MEDIA_CONNECTED && !link.MediaStatus && link.Duplex == 2);
    CHECK(link.XmitSpeed == 1000000000 && link.RcvSpeed == 2000000000);
    state.XmitLinkSpeed = 2500000000ULL;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_PASS && result.Complete &&
        result.Code == WKN6_STATUS_LINK_SPEED_CHANGE && result.Speed100 == 25000000 &&
        link.XmitSpeed == 2500000000ULL);
    state.MediaConnectState = WKN6_MEDIA_UNKNOWN;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_RECORD && link.Connect == WKN6_MEDIA_CONNECTED);
    state.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    ind.PortNumber = 1;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP);
    ind.PortNumber = 0;
    ind.DestinationHandle = &link;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP);
    ind.DestinationHandle = NULL;
    --ind.StatusBufferSize;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP);
    ++ind.StatusBufferSize;
    ++state.Header.Size;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP && !link.MediaStatus);
    --state.Header.Size;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_PASS && result.Code == WKN6_STATUS_MEDIA_DISCONNECT && result.Complete);
    CHECK(link.MediaStatus == 1);
    ind.StatusCode = WKN6_STATUS_LINK_SPEED_CHANGE;
    ind.StatusBuffer = &scalar;
    ind.StatusBufferSize = sizeof(scalar);
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_PASS && result.Speed100 == scalar && link.XmitSpeed == 2000000);
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_RECORD);
    scalar = 0xffffffffU;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_PASS &&
        link.XmitSpeed == 429496729500ULL && link.RcvSpeed == link.XmitSpeed);
    ind.StatusCode = WKN6_STATUS_PACKET_FILTER;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_RECORD && link.IndicatedFilter == scalar);
    ind.StatusCode = WKN6_STATUS_OPER_STATUS;
    ind.StatusBuffer = &oper;
    ind.StatusBufferSize = sizeof(oper);
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_RECORD);
    CHECK(link.OperStatus == 2 && link.OperStatusFlags == 1);
    ind.StatusBuffer = NULL;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP);
    ind.StatusCode = WKN6_STATUS_RESET_START;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_RECORD && result.Code == WKN6_STATUS_RESET_START && !result.Complete);
    ind.StatusCode = WKN6_STATUS_RESET_END;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_RECORD && result.Code == WKN6_STATUS_RESET_END && !result.Complete);
    ind.StatusCode = 0x400100ffU;
    result = WkN6MapStatus(&link, &ind);
    CHECK(result.Action == WKN6_STATUS_DROP && result.Code == ind.StatusCode && !result.Complete);
    --ind.Header.Size;
    CHECK(WkN6MapStatus(&link, &ind).Action == WKN6_STATUS_DROP);
}

static void checkPnpIrps(void)
{
    int startSeen = 0;
    CHECK(WkN6PnpIrpAction(0, 1, 0, &startSeen) == WKN6_PNP_IRP_SKIP && !startSeen);
    CHECK(WkN6PnpIrpAction(1, 1, 1, &startSeen) == WKN6_PNP_IRP_REJECT && !startSeen);
    CHECK(WkN6PnpIrpAction(0, 0, 1, &startSeen) == WKN6_PNP_IRP_REJECT && !startSeen);
    CHECK(WkN6PnpIrpAction(0, 1, 1, NULL) == WKN6_PNP_IRP_CALL && !startSeen);
    startSeen = 1;
    CHECK(WkN6PnpIrpAction(0, 1, 1, NULL) == WKN6_PNP_IRP_CALL && startSeen);  /* a filter IRP ignores a start already seen */
    startSeen = 0;
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_CALL && startSeen);
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_REJECT);
    WkN6PnpStartResult(&startSeen, 0);  /* handler failed */
    CHECK(!startSeen);
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_CALL && startSeen);
    WkN6PnpStartResult(&startSeen, 1);  /* handler succeeded, lower stack still owns the IRP */
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_REJECT && startSeen);
    WkN6PnpStartResult(&startSeen, 0);  /* lower stack failed */
    CHECK(!startSeen);
    WkN6PnpStartResult(&startSeen, 0);  /* post-failure stop */
    CHECK(WkN6PnpIrpAction(1, 1, 1, &startSeen) == WKN6_PNP_IRP_REJECT && !startSeen);
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_CALL && startSeen);
    WkN6PnpStartResult(&startSeen, 1);  /* lower stack succeeded */
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_REJECT && startSeen);
    WkN6PnpStartResult(&startSeen, 0);  /* ordinary stop */
    CHECK(WkN6PnpIrpAction(0, 1, 1, &startSeen) == WKN6_PNP_IRP_CALL && startSeen);
    CHECK(WkN6PnpIrpStatus(WKN6_STATUS_SUCCESS) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6PnpIrpStatus(WKN6_STATUS_RESOURCES) == WKN6_STATUS_RESOURCES);
    CHECK(WkN6PnpIrpStatus(WKN6_STATUS_FAILURE) == WKN6_STATUS_FAILURE);
    CHECK(WkN6PnpIrpStatus(WKN6_STATUS_PENDING) == WKN6_STATUS_FAILURE);
    CHECK(WkN6PnpIrpStatus(WKN6_STATUS_INVALID_DATA) == WKN6_STATUS_FAILURE);
}

static void checkOidRevisions(void)
{
    WKN6_OID_REQUEST request = {0};
    request.Header.Type = WKN6_OBJECT_OID_REQUEST;
    request.SupportedRevision = 1;
    WkN6SetOidRequestRevision(&request, 30);
    CHECK(request.Header.Revision == 1 && request.Header.Size == WKN6_SIZE_OID_REQUEST_1);
    WkN6SetOidRequestRevision(&request, 49);
    CHECK(request.Header.Revision == 1 && request.Header.Size == WKN6_SIZE_OID_REQUEST_1);
    request.SwitchId = request.VPortId = request.Flags = 0xffffffffU;
    WkN6SetOidRequestRevision(&request, 50);
    CHECK(request.Header.Revision == 2 && request.Header.Size == WKN6_SIZE_OID_REQUEST_2);
    CHECK(!request.SwitchId && !request.VPortId && !request.Flags && request.SupportedRevision == 1);
    WkN6SetOidRequestRevision(&request, 49);
    CHECK(request.Header.Revision == 1 && request.Header.Size == WKN6_SIZE_OID_REQUEST_1);
}

int main(void)
{
    checkRegistration();
    checkOidRevisions();
    checkState();
    checkPnpIrps();
    checkBuffers();
    checkOids();
    checkStatus();
    puts("ndis6 ABI: 240 layout assertions passed on x86 and x64");
    printf("ndis6 pure: %u behavior checks passed\n", checks);
    return 0;
}
#endif
