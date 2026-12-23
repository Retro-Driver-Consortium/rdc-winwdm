/* Kernel fallbacks used by hosted driver frameworks.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "h600pure.h"
#include "../kernel/wdxpversion.h"

NTSTATUS NTAPI WhRtlGetVersion600(WK_XP_VERSION *version);

/* KMDF can use the ordinary queue for its registration. Legacy NT has
 * no post-file-system shutdown queue to offer other drivers. */
static NTSTATUS NTAPI ioRegisterLastChanceShutdownNotification(PDEVICE_OBJECT device)
{
    return IoRegisterShutdownNotification(device);
}

typedef NTSTATUS (NTAPI *WH_MB_TO_UNICODE)(PWCHAR, ULONG, PULONG, const CHAR *, ULONG);
typedef NTSTATUS (NTAPI *WH_ANSI_TO_UNICODE)(PUNICODE_STRING, PANSI_STRING, BOOLEAN);

static WCHAR NTAPI rtlAnsiCharToUnicodeChar(PUCHAR *source)
{
    WH_MB_TO_UNICODE convert = (WH_MB_TO_UNICODE)WhSystemRoutine("RtlMultiByteToUnicodeN");
    const BOOLEAN *multibyte = WhSystemData("NlsMbCodePageTag", sizeof(BOOLEAN));
    const USHORT *const *leadTable = WhSystemData("NlsLeadByteInfo", sizeof(PVOID));
    PUCHAR input = *source;
    ULONG length = 1;
    WCHAR result[2] = {0, 0};
    /* The Windows 2000 DDK's ANSI NLS tables index the lead offset by byte. */
    if (multibyte && *multibyte && leadTable && *leadTable && (*leadTable)[input[0]]) length = 2;
    *source += length;
    if (convert)
        convert(result, sizeof(WCHAR), NULL, (const CHAR *)input, length);
    else {
        /* NT 3.1 and 3.50 export the string conversion using the same ACP. */
        WH_ANSI_TO_UNICODE ansiConvert = (WH_ANSI_TO_UNICODE)WhSystemRoutine("RtlAnsiStringToUnicodeString");
        ANSI_STRING ansi;
        UNICODE_STRING unicode;
        ansi.Buffer = (PCHAR)input;
        ansi.Length = ansi.MaximumLength = (USHORT)length;
        unicode.Buffer = result;
        unicode.Length = 0;
        unicode.MaximumLength = sizeof(result);
        if (ansiConvert) ansiConvert(&unicode, &ansi, FALSE);
    }
    return result[0];
}

static VOID NTAPI keRevertToUserAffinityThread(VOID)
{
    WhAffinityRestore(0);
}

/* On a uniprocessor there is only one destination. A multiprocessor HAL
 * without KeSetTargetProcessorDpc supplies no way to select another queue. */
static VOID NTAPI keSetTargetProcessorDpc(PRKDPC dpc, CCHAR number)
{
    (void)dpc;
    (void)number;
}

PVOID WhSingleTargetDpc(void)
{
    KAFFINITY active = WhActiveProcessorMask(NULL);
    return Wh600KmdfImportAllowed(TRUE, TRUE, active, active ? 0 : (int)WhProcessorCount(NULL)) ? (PVOID)keSetTargetProcessorDpc : NULL;
}

/* The tag tracker can record allocations without a stack (record 0123). */
static USHORT NTAPI rtlCaptureStackBackTrace(ULONG skip, ULONG count, PVOID *frames, PULONG hash)
{
    (void)skip;
    (void)count;
    (void)frames;
    return WhKmdfEmptyStackCapture(hash);
}

/* A fallback here is private to the image loaded for a verified KMDF service. */
PVOID WhKmdfImportFallback(const char *module, const char *name, BOOLEAN verified)
{
    KAFFINITY active = 0;
    BOOLEAN targetsDpc;

    if (WhStrICmp(module, "ntoskrnl.exe")) return NULL;
    if (!WhStrICmp(name, "RtlCaptureStackBackTrace"))
        return verified ? (PVOID)rtlCaptureStackBackTrace : NULL;
    targetsDpc = !WhStrICmp(name, "KeSetTargetProcessorDpc");
    if (!targetsDpc && WhStrICmp(name, "IoRegisterLastChanceShutdownNotification")) return NULL;
    if (verified && targetsDpc) active = WhActiveProcessorMask(NULL);
    if (!Wh600KmdfImportAllowed(verified, targetsDpc, active, 0)) return NULL;
    return targetsDpc ? (PVOID)keSetTargetProcessorDpc : (PVOID)ioRegisterLastChanceShutdownNotification;
}

/* An exported bugcheck argument array is absent on the older kernels. */
static ULONG bugCheckData[5];

const WH_EXPORT WhKernelFallbackWdf[] = {
    { "RtlAnsiCharToUnicodeChar", (PVOID)rtlAnsiCharToUnicodeChar },
    { "KeRevertToUserAffinityThread", (PVOID)keRevertToUserAffinityThread },
    { "PoGetSystemWake", (PVOID)poGetSystemWake },
    { "RtlGetVersion", (PVOID)WhRtlGetVersion600 },
    { "ZwQuerySystemInformation", (PVOID)WhQueryHostedSystemInformation },
    { "KiBugCheckData", (PVOID)bugCheckData },
    { NULL, NULL }
};
