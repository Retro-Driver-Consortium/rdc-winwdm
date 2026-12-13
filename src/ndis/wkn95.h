/* WKNDIS95.SYS, the translator for Windows 95 (design record 0030, sections
 * 3.5 to 3.9; roadmap task 6.3): an NDIS 3.0 miniport of the NT image
 * format, loaded by Windows 95's NDIS.VXD for the device node WKNDIS.SYS
 * reports for each ready adapter (wkndisnode.c), presenting that adapter of
 * WKNDIS.SYS's to the system's NDIS through the host interface
 * (wkndisif.h).
 *
 * It imports NDIS.SYS alone: the NDIS 3.0 names Windows 95's NDIS.VXD gives
 * an image of the NT format, declared here as this repository's own (the
 * types are wkndisabi.h's and plain C), each with the stdcall convention of
 * NDIS 3.1 and the NT images. What Windows 95 gives no NDIS name for, the
 * VMM's Get_DDB and CONFIGMG's device tree, it calls through the VMM's
 * dynamic links (wkn95vmm.asm). The host test builds wkn95.c over a fake
 * NDIS, a fake host and a fake device tree (qa/wkn95_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN95_H
#define WINWDM_WKN95_H

#include "wkndisabi.h"
#include "wkndisif.h"

#if defined(_MSC_VER)
#define W95API __stdcall
#define W95CDECL __cdecl
#else
#define W95API
#define W95CDECL
#endif

typedef unsigned long W95STATUS;
typedef void *W95HANDLE;
typedef unsigned char W95BOOL;

#if (defined(W95_NDIS_INTERRUPT) && W95_NDIS_INTERRUPT) || defined(WKN95_HOST_TEST)
/* Caller-owned NDIS_MINIPORT_INTERRUPT storage (NDIS.H). The OSR2
 * wrapper accesses through offset 4Dh (record 0091). Keep extra space
 * for the native wrapper, and align it as a DWORD. */
typedef struct { WKN_U32 Storage[32]; } W95INTERRUPT;
#define W95_INTERRUPT_LEVEL 0            /* NdisInterruptLevelSensitive (ndis.h) */
#endif

/* NDIS 3.0's status values not in ndispure.h (the Windows 95 DDK's
 * inc32/ndis.h, docs/references/README.md, "NDIS"). */
#define W95_NOT_ACCEPTED         0x00010003UL
#define W95_UNSUPPORTED_MEDIA    0xC0010019UL
#define W95_ERROR_ADAPTER_NOT_FOUND 0xAA000004UL   /* NDIS_ERROR_CODE_ADAPTER_NOT_FOUND */
#define W95_ERROR_DRIVER_FAILURE    0xAA000006UL   /* NDIS_ERROR_CODE_DRIVER_FAILURE */

/* The OIDs the translator answers or adjusts (same header). */
#define W95_OID_DRIVER_VERSION 0x00010110UL
#define W95_OID_MAC_OPTIONS    0x00010113UL
/* NDIS 3.1's MAC option bits: copy look-ahead 1, receive serialized 2,
 * transfers do not pend 4, no loopback 8; no other is defined there. */
#define W95_MAC_OPTIONS_31     0x0000000FUL
#define W95_MAC_OPTIONS_OURS   0x00000005UL

/* NDIS_STRING on the NT image interface: a counted string of 16-bit
 * characters. */
typedef WKN_USTRING W95STRING;
typedef struct {
    int ParameterType;                   /* NdisParameterInteger 0, HexInteger 1, String 2 */
    union { unsigned long IntegerData; W95STRING StringData; } ParameterData;
} W95PARAMETER;
#define W95_PARAMETER_STRING 2

/* NDIS 3.0's miniport characteristics: the first 0x3C bytes of NDIS 5.0's
 * (WKN_CHARS30_SIZE). */
typedef struct {
    unsigned char MajorNdisVersion, MinorNdisVersion;
    unsigned short Filler;
    unsigned Reserved;
    void *CheckForHangHandler, *DisableInterruptHandler, *EnableInterruptHandler, *HaltHandler,
        *HandleInterruptHandler, *InitializeHandler, *ISRHandler, *QueryInformationHandler,
        *ReconfigureHandler, *ResetHandler, *SendHandler, *SetInformationHandler, *TransferDataHandler;
} W95CHARS;

/* ------------------------------------------------------------ NDIS.SYS, as NDIS.VXD gives it */

void W95API NdisInitializeWrapper(W95HANDLE *wrapper, void *system1, void *system2, void *system3);
void W95API NdisTerminateWrapper(W95HANDLE wrapper, void *system);
W95STATUS W95API NdisMRegisterMiniport(W95HANDLE wrapper, W95CHARS *chars, unsigned length);
void W95API NdisMSetAttributes(W95HANDLE handle, void *context, W95BOOL busMaster, int adapterType);
W95STATUS W95API NdisAllocateMemory(void **address, unsigned length, unsigned flags, WKN_U32 highestLow, long highestHigh);
void W95API NdisFreeMemory(void *address, unsigned length, unsigned flags);
void W95API NdisOpenConfiguration(W95STATUS *status, W95HANDLE *configuration, W95HANDLE wrapperContext);
void W95API NdisReadConfiguration(W95STATUS *status, W95PARAMETER **value, W95HANDLE configuration, W95STRING *keyword, int type);
void W95API NdisCloseConfiguration(W95HANDLE configuration);
void W95API NdisMInitializeTimer(WKN_MINIPORT_TIMER *timer, W95HANDLE handle, void *function, void *context);
void W95API NdisSetTimer(WKN_NDIS_TIMER *timer, unsigned ms);
void W95API NdisMCancelTimer(WKN_MINIPORT_TIMER *timer, W95BOOL *cancelled);
#if (defined(W95_NDIS_INTERRUPT) && W95_NDIS_INTERRUPT) || defined(WKN95_HOST_TEST)
void W95API NdisMDeregisterInterrupt(W95INTERRUPT *interrupt);
#endif
void W95API NdisMSendComplete(W95HANDLE handle, WKN_PACKET *packet, W95STATUS status);
void W95API NdisMSendResourcesAvailable(W95HANDLE handle);
void W95API NdisMQueryInformationComplete(W95HANDLE handle, W95STATUS status);
void W95API NdisMSetInformationComplete(W95HANDLE handle, W95STATUS status);
void W95API NdisMResetComplete(W95HANDLE handle, W95STATUS status, W95BOOL addressingReset);
void W95API NdisMIndicateStatus(W95HANDLE handle, W95STATUS status, void *buffer, unsigned length);
void W95API NdisMIndicateStatusComplete(W95HANDLE handle);
void W95API EthFilterDprIndicateReceive(void *filter, W95HANDLE receiveContext, char *address, void *header,
    unsigned headerSize, void *lookahead, unsigned lookaheadSize, unsigned packetSize);
void W95API EthFilterDprIndicateReceiveComplete(void *filter);
void W95API NdisQueryBuffer(void *buffer, void **address, unsigned *length);
void W95CDECL NdisWriteErrorLogEntry(W95HANDLE handle, unsigned long code, unsigned long count, ...);

/* ------------------------------------------------------------ what the VMM gives (wkn95vmm.asm) */

typedef unsigned long W95DEVNODE;
#define W95_CR_SUCCESS 0UL
#define W95_CR_NO_SUCH_DEVNODE 0x0DUL    /* no child, sibling or parent (CONFIGMG.H) */

/* Get_VMM_Version's AH.AL; Get_DDB of an eight-character name, 0 when none. */
unsigned W95CDECL Wkn95VmmVersion(void);
void *W95CDECL Wkn95GetDdb(const char *name);
/* CONFIGMG (CONFIGMG.H's prototypes, cdecl). */
unsigned long W95CDECL Wkn95CmLocate(W95DEVNODE *devnode, const char *id, unsigned long flags);
unsigned long W95CDECL Wkn95CmParent(W95DEVNODE *parent, W95DEVNODE devnode, unsigned long flags);
unsigned long W95CDECL Wkn95CmChild(W95DEVNODE *child, W95DEVNODE devnode, unsigned long flags);
unsigned long W95CDECL Wkn95CmSibling(W95DEVNODE *sibling, W95DEVNODE devnode, unsigned long flags);
unsigned long W95CDECL Wkn95CmDeviceId(W95DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags);
/* Native registration wrapped to preserve the caller's interrupt state. */
#if (defined(W95_NDIS_INTERRUPT) && W95_NDIS_INTERRUPT) || defined(WKN95_HOST_TEST)
W95STATUS W95API Wkn95RegisterInterrupt(W95INTERRUPT *interrupt, W95HANDLE handle, unsigned vector,
    unsigned level, W95BOOL requestIsr, W95BOOL shared, int mode);
#endif
/* Interrupts off on the one processor of Windows 95, and back as they were. */
unsigned long W95CDECL Wkn95Lock(void);
void W95CDECL Wkn95Unlock(unsigned long flags);

/* ------------------------------------------------------------ the translator's pure parts */

/* An address written as twelve hexadecimal digits, in either case, and
 * nothing after: 1 and address set, or 0. */
int Wkn95TextAddress(const char *text, unsigned char address[6]);
/* The same address from the counted string NdisReadConfiguration gives for
 * WkNdisAddress, of length bytes (design record 0030, section 3.8, question
 * 990): 16-bit characters, 24 bytes or 26 with a NUL counted (Windows 95
 * OSR2's NDIS.VXD), or 8-bit characters, 13 bytes with the NUL counted
 * (Windows 95 retail's); an even length is never taken as 8-bit characters.
 * 1 and address set, or 0. No byte past length is read. */
int Wkn95ValueAddress(const void *buffer, unsigned length, unsigned char address[6]);
/* The permanent address of a node's device id, WKNDIS\ADAPTER\ and twelve
 * hexadecimal digits (wkndisnode.c), in either case, the digits qualified or
 * not by WINWDM.386's eight digits of the parent's hash and '&'
 * (kernel/vxd_pnpid.c, WkPnpChildDevnodeId): 1 and address set, or 0. */
int Wkn95NodeAddress(const char *id, unsigned char address[6]);
/* OID_GEN_MAC_OPTIONS as the system's NDIS 3.1 is given it: the miniport's
 * bits that NDIS 3.1 defines, with copy look-ahead and transfers that do not
 * pend, which the translator's indications and transfers are. */
unsigned long Wkn95MacOptions(unsigned long fromMiniport);
/* A status of the host as NDIS 3.1 is given it: the adapter's removal, which
 * NDIS 3.1 does not define, as a failure; any other unchanged. */
W95STATUS Wkn95Status(unsigned long host);

#endif
