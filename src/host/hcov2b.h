/* WDM 6.00 strings, resource descriptors and S-list query on legacy NT.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2B_H
#define WH_COV2B_H

NTSTATUS NTAPI WhCov2RtlUTF8ToUnicodeN(WCHAR *target, ULONG capacity, PULONG actual,
    const char *source, ULONG bytes);
NTSTATUS NTAPI WhCov2RtlUnicodeToUTF8N(char *target, ULONG capacity, PULONG actual,
    const WCHAR *source, ULONG bytes);
NTSTATUS NTAPI WhCov2RtlCmEncodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR desc,
    UCHAR type, ULONGLONG length, ULONGLONG start);
ULONGLONG NTAPI WhCov2RtlCmDecodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR desc,
    PULONGLONG start);
NTSTATUS NTAPI WhCov2RtlIoEncodeMemIoResource(PIO_RESOURCE_DESCRIPTOR desc,
    UCHAR type, ULONGLONG length, ULONGLONG alignment, ULONGLONG minimum, ULONGLONG maximum);
ULONGLONG NTAPI WhCov2RtlIoDecodeMemIoResource(PIO_RESOURCE_DESCRIPTOR desc,
    PULONGLONG alignment, PULONGLONG minimum, PULONGLONG maximum);
NTSTATUS NTAPI WhCov2RtlFindClosestEncodableLength(ULONGLONG length, PULONGLONG result);
PSLIST_ENTRY NTAPI WhCov2FirstEntrySList(PSLIST_HEADER head);

#endif
