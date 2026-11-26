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
#define WK_GATE_NAME_CHARS    320UL         /* longest name WK_GATE_OPEN takes (section 3.2) */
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

#endif
