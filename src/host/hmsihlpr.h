/* MSI4HLPR interface facts and pure core, design record 0046.
 * Layout from msi4nt.h's MSI4HLPR protocol, independently declared here.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HMSIHLPR_H
#define WINWDM_HMSIHLPR_H
#include "../kernel/wkcc.h"

#define WK_MSIHLPR_DEVICE_NAME L"\\Device\\Msi4Hlpr"
#define WK_MSIHLPR_IOCTL_QUERY 0x00222344U
#define WK_MSIHLPR_MAGIC 0x34484C50U
#define WK_MSIHLPR_VERSION 1U

typedef struct {
    unsigned int Size, Magic, Version, Reserved;
} WK_MSIHLPR_QUERY;
typedef struct {
    unsigned int Size, Magic, Version, Reserved;
    void *FindRoutine;
} WK_MSIHLPR_REPLY;
typedef char WkMsiHlprWordSize[(sizeof(unsigned int) == 4) ? 1 : -1];

/* Buffer lengths are checked before reading; the local copy also permits
 * an unaligned buffer. Never write a partial reply on a failed query. */
static __inline unsigned int WhMsiQuery(void *buffer, unsigned long input,
    unsigned long output, int kernel, void *find, unsigned long *bytes)
{
    WK_MSIHLPR_QUERY query;
    WK_MSIHLPR_REPLY reply;
    unsigned long i;
    *bytes = 0;
    if (!kernel || !buffer || input != sizeof(query) || output < sizeof(reply))
        return 0xC000000DU; /* STATUS_INVALID_PARAMETER */
    for (i = 0; i < sizeof(query); ++i)
        ((unsigned char *)&query)[i] = ((unsigned char *)buffer)[i];
    if (query.Size != sizeof(query) || query.Reserved)
        return 0xC000000DU;
    if (query.Magic != WK_MSIHLPR_MAGIC || query.Version != WK_MSIHLPR_VERSION)
        return 0xC0000059U; /* STATUS_REVISION_MISMATCH */
    for (i = 0; i < sizeof(reply); ++i) ((unsigned char *)&reply)[i] = 0;
    reply.Size = sizeof(reply);
    reply.Magic = WK_MSIHLPR_MAGIC;
    reply.Version = WK_MSIHLPR_VERSION;
    reply.FindRoutine = find;
    for (i = 0; i < sizeof(reply); ++i)
        ((unsigned char *)buffer)[i] = ((unsigned char *)&reply)[i];
    *bytes = sizeof(reply);
    return 0;
}

/* DDK IRP_MJ_CREATE=0, CLOSE=2, INTERNAL_DEVICE_CONTROL=15.
 * Ordinary device controls never expose the kernel pointer. */
static __inline unsigned int WhMsiRequest(unsigned int major, unsigned long code,
    void *buffer, unsigned long input, unsigned long output, int kernel,
    void *find, unsigned long *bytes)
{
    *bytes = 0;
    if (major == 0 || major == 2) return 0;
    if (major != 15 || code != WK_MSIHLPR_IOCTL_QUERY) return 0xC0000010U;
    return WhMsiQuery(buffer, input, output, kernel, find, bytes);
}

/* RDC's x86 V2 channel, independently laid out from rdc-usb-windows
 * src/wdm/xhci_hlpr.h (design record 0046, section 9). */
#define WK_RDCHLPR_DEVICE_NAME L"\\Device\\RdcuHelper"
#define WK_RDCHLPR_IOCTL_QUERY 0x0022240BU
#define WK_RDCHLPR_MAGIC 0x504C4858U
#define WK_RDCHLPR_V20_SIZE 0x34U
#define WK_RDCHLPR_V21_SIZE 0x38U
#define WK_RDCHLPR_VERSION 0x02010000U
#define WK_RDCHLPR_SVC_ROUTINE 4U

typedef struct {
    unsigned int Size;
    unsigned short CallerMajor, CallerMinor;
    unsigned int CallerVersion, CallerWants;
} WK_RDCHLPR_CALLER;
typedef struct {
    unsigned int Magic;
    unsigned short HelperMajor, HelperMinor;
    unsigned int HelperVersion, Returned, Services, Flags;
    /* The addresses on the wire are x86 words, including in native tests. */
    unsigned int ConnectEx, DisconnectEx, SetTimerResolution, FindRoutine;
} WK_RDCHLPR_REPLY;
WK_STATIC_ASSERT(sizeof(WK_RDCHLPR_CALLER) == 0x10);
WK_STATIC_ASSERT(sizeof(WK_RDCHLPR_CALLER) + sizeof(WK_RDCHLPR_REPLY) == WK_RDCHLPR_V21_SIZE);

static __inline unsigned int WhRdcRequest(unsigned int major, unsigned long code,
    void *buffer, unsigned long input, unsigned long output, int kernel,
    unsigned int find, unsigned long *bytes)
{
    WK_RDCHLPR_CALLER caller;
    WK_RDCHLPR_REPLY reply;
    unsigned char *block = (unsigned char *)buffer;
    unsigned int end, i;

    *bytes = 0;
    if (major == 0 || major == 2) return 0;
    if (major != 15 || code != WK_RDCHLPR_IOCTL_QUERY) return 0xC0000010U;
    if (!kernel || !block || input != output) return 0xC000000DU; /* STATUS_INVALID_PARAMETER */
    if (input < WK_RDCHLPR_V20_SIZE) return 0xC0000023U; /* STATUS_BUFFER_TOO_SMALL */
    for (i = 0; i < sizeof(caller); ++i) ((unsigned char *)&caller)[i] = block[i];
    if (caller.Size != input) return 0xC000000DU;
    if (caller.CallerMajor != 2) return 0xC0000059U; /* STATUS_REVISION_MISMATCH */

    end = caller.Size < WK_RDCHLPR_V21_SIZE ? caller.Size : WK_RDCHLPR_V21_SIZE;
    reply.Magic = WK_RDCHLPR_MAGIC;
    reply.HelperMajor = 2;
    reply.HelperMinor = 1;
    reply.HelperVersion = WK_RDCHLPR_VERSION;
    reply.Returned = end;
    reply.Services = 0;
    reply.Flags = 0;
    reply.ConnectEx = 0;
    reply.DisconnectEx = 0;
    reply.SetTimerResolution = 0;
    reply.FindRoutine = 0;
    if (end == WK_RDCHLPR_V21_SIZE && find) {
        reply.Services = WK_RDCHLPR_SVC_ROUTINE;
        reply.FindRoutine = find;
    }
    for (i = 0; i < end - sizeof(caller); ++i)
        block[sizeof(caller) + i] = ((const unsigned char *)&reply)[i];
    *bytes = end;
    return 0;
}

/* A name already owned by another provider is not a host load failure. */
static __inline int WhMsiSkipCreate(unsigned int status)
{
    return status == 0xC0000035U; /* STATUS_OBJECT_NAME_COLLISION */
}

typedef void *(*WK_MSIHLPR_RESOLVE)(const char *name);
/* Preserve hkernel.c's hosted fallback conversion, including byte casts,
 * odd byte lengths, embedded NULs and truncation. MaximumLength was unused.
 * A trailing NUL in the counted input is stripped by the C string result. */
static __inline void *WhMsiHostedLookup(const unsigned short *name, unsigned long length,
    WK_MSIHLPR_RESOLVE resolve)
{
    char text[64]; /* WH_MAX_NAME, held by the system adapter. */
    unsigned long i;
    for (i = 0; i < length / 2u && i + 1 < sizeof(text); ++i) text[i] = (char)name[i];
    text[i] = 0;
    return resolve(text);
}

/* No truncation or lossy Unicode conversion can alias another export.
 * IRQL is tested by the caller before reading the descriptor itself. */
static __inline void *WhMsiLookup(const unsigned short *name, unsigned long length,
    unsigned long maximum, unsigned int irql, WK_MSIHLPR_RESOLVE resolve)
{
    char text[64]; /* WH_MAX_NAME, held by the system adapter. */
    unsigned long i, count = length / 2;
    if (irql != 0 || !name || !length || (length & 1) || length > maximum || count >= sizeof(text))
        return 0;
    for (i = 0; i < count; ++i) {
        if (!name[i] || name[i] > 127) return 0;
        text[i] = (char)name[i];
    }
    text[count] = 0;
    return resolve(text);
}

#ifdef WINWDM_HOST_H
NTSTATUS WhMsiCreate(PDRIVER_OBJECT driver);
VOID WhMsiDelete(VOID);
VOID WhMsiReady(VOID);
BOOLEAN WhMsiDevice(PDEVICE_OBJECT device);
NTSTATUS WhMsiDispatch(PDEVICE_OBJECT device, PIRP irp);
PVOID NTAPI WhMsiFindRoutine(PUNICODE_STRING name);
PVOID NTAPI WhMsiHostedRoutine(PUNICODE_STRING name);
#endif
#endif
