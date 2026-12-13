/* The gateway of WINWDM.386 (design record 0029): the controls a Win32
 * program sends to \\.\WDMKIT on Windows 95 to reach a WDM driver that
 * WINWDM.386's second stage hosts, and their structures. Plain C types only,
 * so that a Win32 compiler and the VxD both take it.
 *
 * A program opens \\.\WDMKIT, sends WK_GATE_VERSION (refused: a WINWDM.386
 * without the gateway), then WK_GATE_OPEN with the name it would pass to
 * CreateFile on Windows 98 after \\.\ ; every later control on that handle
 * not of device type 8337h is the device's own. WK_GATE_CLOSE, then
 * CloseHandle, finish. docs/using/vmm-gateway.md says more.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WDM_KIT_GATE_H
#define WDM_KIT_GATE_H

/* Device type 8337h, METHOD_BUFFERED, FILE_ANY_ACCESS, after the kit's own
 * controls of include/protocol.h (WK_IOCTL + 800h). */
#define WK_GATE_DEVICE_TYPE   0x8337UL
#define WK_GATE_BASE          0x83372800UL
#define WK_GATE_VERSION       (WK_GATE_BASE + 0x00UL)
#define WK_GATE_OPEN          (WK_GATE_BASE + 0x04UL)
#define WK_GATE_CLOSE         (WK_GATE_BASE + 0x08UL)
#define WK_GATE_INTERFACES    (WK_GATE_BASE + 0x0CUL)
#define WK_GATE_NODES         (WK_GATE_BASE + 0x10UL)
#define WK_GATE_REMOVE        (WK_GATE_BASE + 0x14UL)

#define WK_GATE_LEVEL         1UL           /* WK_GATE_INFO.Version */
#define WK_GATE_MAX_BUFFER    0x40000UL     /* 256 KB each way (question 184) */
#define WK_GATE_MAX_REQUESTS  8UL           /* opens and controls at once (question 185) */
#define WK_GATE_MAX_HANDLES   64UL          /* handle slots, opening to closed (section 3.7) */
#define WK_GATE_NAME_CHARS    512UL         /* longest name WK_GATE_OPEN takes (section 3.2) */
#define WK_GATE_ID_CHARS      200UL         /* a device id, with its NUL */
#define WK_GATE_TIMEOUT_MS    30000UL       /* a control cancelled after this (question 186) */

/* Access bits of WK_GATE_OPEN_REQUEST.Access, as CreateFile's; the
 * generic ones are turned into the file rights (section 3.2). */
#define WK_GATE_GENERIC_READ  0x80000000UL
#define WK_GATE_GENERIC_WRITE 0x40000000UL
#define WK_GATE_GENERIC_EXECUTE 0x20000000UL
#define WK_GATE_GENERIC_ALL   0x10000000UL
#define WK_GATE_READ_DATA     0x00000001UL
#define WK_GATE_WRITE_DATA    0x00000002UL

/* WK_GATE_INTERFACES_REQUEST.Flags: the disabled ones too, as
 * DEVICE_INTERFACE_INCLUDE_NONACTIVE. */
#define WK_GATE_INCLUDE_NONACTIVE 0x00000001UL

/* WK_GATE_NODE.State */
#define WK_GATE_NODE_NOT_STARTED 0UL
#define WK_GATE_NODE_STARTED     1UL
#define WK_GATE_NODE_STOPPED     2UL
#define WK_GATE_NODE_FAILED      3UL
/* WK_GATE_NODE.Flags. CAPS (design record 0034, section 3.3): bits 8 to 17
 * hold the device's capability word, the CM_DEVCAP_ bits of cfgmgr32.h
 * (src/include/wkdevcap.h), from its stack's last answer to
 * IRP_MN_QUERY_CAPABILITIES; clear when the stack did not answer, and from a
 * WINWDM.386 that predates the word. */
#define WK_GATE_NODE_REMOVABLE   0x00000001UL
#define WK_GATE_NODE_CAPS        0x00000002UL
#define WK_GATE_NODE_DEVCAP_SHIFT 8
#define WK_GATE_NODE_DEVCAP_MASK 0x000003FFUL
#define WK_GATE_NODE_DEVCAP(flags) (((flags) >> WK_GATE_NODE_DEVCAP_SHIFT) & WK_GATE_NODE_DEVCAP_MASK)

typedef struct {
    unsigned long Version;                  /* WK_GATE_LEVEL */
    unsigned long MaxBuffer;
    unsigned long MaxRequests;
    unsigned long MaxHandles;
} WK_GATE_INFO;

/* The name follows Access and is ended by a NUL within the input's length:
 * a link name ("HCD0") or an interface's string from WK_GATE_INTERFACES. */
typedef struct {
    unsigned long Access;
    char Name[1];
} WK_GATE_OPEN_REQUEST;

typedef struct {
    unsigned long Data1;                    /* a GUID, as the Win32 headers lay it out */
    unsigned short Data2, Data3;
    unsigned char Data4[8];
    unsigned long Flags;
} WK_GATE_INTERFACES_REQUEST;

typedef struct {
    unsigned long State;
    unsigned long Flags;
    char DeviceId[WK_GATE_ID_CHARS];        /* HKLM\Enum\<DeviceId> */
    char ParentId[WK_GATE_ID_CHARS];        /* "" when stage 2 does not host the parent */
} WK_GATE_NODE;

/* Count records follow when Needed bytes fit the output; otherwise only
 * these two, with ERROR_MORE_DATA. */
typedef struct {
    unsigned long Count;
    unsigned long Needed;
} WK_GATE_NODES_REPLY;

/* Record 0053. Fixed-width wire fields, including on a 64-bit test host.
 * Signed 64-bit scalars travel as two little-endian words. */
#define WK_GATE_VIDEO_VERSION      (WK_GATE_BASE + 0x18UL)
#define WK_GATE_VIDEO_OPEN_FILTER  (WK_GATE_BASE + 0x1CUL)
#define WK_GATE_VIDEO_OPEN_PIN     (WK_GATE_BASE + 0x20UL)
#define WK_GATE_VIDEO_PROPERTY     (WK_GATE_BASE + 0x24UL)
#define WK_GATE_VIDEO_SUBMIT       (WK_GATE_BASE + 0x28UL)
#define WK_GATE_VIDEO_WAIT         (WK_GATE_BASE + 0x2CUL)
#define WK_GATE_VIDEO_DRAIN        (WK_GATE_BASE + 0x30UL)
#define WK_GATE_VIDEO_CANCEL       (WK_GATE_BASE + 0x34UL)
#define WK_GATE_VIDEO_RELEASE      (WK_GATE_BASE + 0x38UL)

#define WK_GATE_VIDEO_LEVEL        2U
#define WK_GATE_VIDEO_CAPTURE      1U
#define WK_GATE_VIDEO_MAX_CONNECT  4096U
#define WK_GATE_VIDEO_MAX_HEADERS  4U
#define WK_GATE_VIDEO_MAX_FRAME    1048576U
#define WK_GATE_VIDEO_MAX_REQUEST  2097152U
#define WK_GATE_VIDEO_MAX_LIVE     4194304U
#define WK_GATE_VIDEO_MAX_READS    7U
#define WK_GATE_VIDEO_MAX_WAIT     60000U

typedef unsigned int WK_GATE_U32;

typedef struct {
    WK_GATE_U32 Version, Capabilities, MaxControlBytes, MaxHeaders, MaxFrameBytes;
    WK_GATE_U32 MaxRequestFrameBytes, MaxLiveFrameBytes, MaxReadRequests, MaxWaitMs;
} WK_GATE_VIDEO_INFO;

#define WK_GATE_VIDEO_CAPABLE(info, bytes) \
    ((bytes) == sizeof(WK_GATE_VIDEO_INFO) && (info).Version == WK_GATE_VIDEO_LEVEL && \
     ((info).Capabilities & WK_GATE_VIDEO_CAPTURE))

typedef struct { WK_GATE_U32 Version, Bytes; } WK_GATE_VIDEO_HEADER;
typedef struct { WK_GATE_U32 Slot, GenerationLow, GenerationHigh; } WK_GATE_TOKEN;

/* Record 0029, section 3.13. The counted UTF-16 name (including binary
 * data) immediately follows the fixed header. */
#define WK_GATE_BINDING              (WK_GATE_BASE + 0x3CUL)
#define WK_GATE_OPEN_RELATIVE        (WK_GATE_BASE + 0x40UL)
#define WK_GATE_MAX_RELATIVE_NAME    (WK_GATE_VIDEO_MAX_CONNECT + 2U * 64U)

typedef struct {
    WK_GATE_U32 Access;
    WK_GATE_TOKEN Parent;
    WK_GATE_U32 NameBytes;
} WK_GATE_OPEN_RELATIVE_REQUEST;

typedef struct {
    WK_GATE_VIDEO_HEADER Header;
    WK_GATE_U32 Access, NameBytes;
} WK_GATE_FILTER_IN;

typedef struct {
    WK_GATE_VIDEO_HEADER Header;
    WK_GATE_TOKEN Filter;
    WK_GATE_U32 Access, ConnectBytes;
} WK_GATE_PIN_IN;

typedef struct {
    WK_GATE_VIDEO_HEADER Header;
    WK_GATE_TOKEN Binding;
    WK_GATE_U32 PropertyBytes, DataBytes;
} WK_GATE_PROPERTY_IN;

typedef struct {
    WK_GATE_VIDEO_HEADER Header;
    WK_GATE_TOKEN Pin;
    WK_GATE_U32 HeaderKind, Count;
} WK_GATE_SUBMIT_IN;

typedef struct {
    WK_GATE_VIDEO_HEADER Header;
    WK_GATE_TOKEN Pin, Read;
} WK_GATE_READ_IN;

typedef struct {
    WK_GATE_READ_IN Request;
    WK_GATE_U32 WaitMs;
} WK_GATE_WAIT_IN;

typedef struct {
    WK_GATE_READ_IN Request;
    WK_GATE_U32 HeaderIndex, Offset, Length;
} WK_GATE_DRAIN_IN;

typedef struct {
    WK_GATE_READ_IN Request;
    WK_GATE_U32 Disposition;
} WK_GATE_RELEASE_IN;

typedef struct {
    WK_GATE_U32 DataUsed, TypeSpecificFlags, OptionsFlags;
    WK_GATE_U32 PresentationTime[2], Numerator, Denominator, Duration[2];
    WK_GATE_U32 FrameFlags, PictureNumber[2], DropCount[2];
} WK_GATE_SAMPLE;

typedef struct {
    WK_GATE_U32 Count;
    WK_GATE_SAMPLE Samples[WK_GATE_VIDEO_MAX_HEADERS];
} WK_GATE_WAIT_OUT;

#endif
