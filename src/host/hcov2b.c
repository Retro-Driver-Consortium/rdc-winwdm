/* Legacy NT WDM 6.00 forms. ABI, layout and flags: WDK 7.1 inc/ddk/wdm.h
 * and lib/win7/i386/ntoskrnl.lib. Return paths: wdm-600-nt-readings.md.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_COV2B_TEST
#include "../qa/hcov2b_host.h"
#else
#include "host.h"
#endif
#include "hcov2b.h"
#include "../kernel/wkcc.h"

WK_STATIC_ASSERT(FIELD_OFFSET(CM_PARTIAL_RESOURCE_DESCRIPTOR, u) == 4);
WK_STATIC_ASSERT(sizeof(((PCM_PARTIAL_RESOURCE_DESCRIPTOR)0)->u.Memory) == 12);
WK_STATIC_ASSERT(FIELD_OFFSET(IO_RESOURCE_DESCRIPTOR, u) == 8);
WK_STATIC_ASSERT(sizeof(((PIO_RESOURCE_DESCRIPTOR)0)->u.Memory) == 24);
WK_STATIC_ASSERT(FIELD_OFFSET(SLIST_HEADER, Next) == 0);
WK_STATIC_ASSERT(sizeof(SLIST_HEADER) == 8);

#ifndef CM_RESOURCE_MEMORY_LARGE
#define CM_RESOURCE_MEMORY_LARGE 0x0e00
#define CM_RESOURCE_MEMORY_LARGE_40 0x0200
#define CM_RESOURCE_MEMORY_LARGE_48 0x0400
#define CM_RESOURCE_MEMORY_LARGE_64 0x0800
#endif

/* Windows consumes an out-of-range second byte if it is a continuation,
 * but leaves a non-continuation byte for the next scalar. */
static ULONG decodeScalar(const UCHAR **source, ULONG *bytes, NTSTATUS *status)
{
    ULONG lead = *(*source)++, value, remaining;
    ULONG low = 0x80, high = 0xbf;

    --*bytes;
    if (lead < 0x80) return lead;
    if (lead >= 0xc2 && lead <= 0xdf) {
        remaining = 1;
        value = lead & 31;
    } else if (lead >= 0xe0 && lead <= 0xef) {
        remaining = 2;
        value = lead & 15;
        if (lead == 0xe0) low = 0xa0;
        if (lead == 0xed) high = 0x9f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
        remaining = 3;
        value = lead & 7;
        if (lead == 0xf0) low = 0x90;
        if (lead == 0xf4) high = 0x8f;
    } else {
        goto malformed;
    }
    do {
        ULONG next;
        if (!*bytes) goto malformed;
        next = **source;
        if (next < 0x80 || next > 0xbf) goto malformed;
        ++*source;
        --*bytes;
        if (next < low || next > high) goto malformed;
        value = (value << 6) | (next & 63);
        low = 0x80;
        high = 0xbf;
    } while (--remaining);
    return value;

malformed:
    *status = STATUS_SOME_NOT_MAPPED;
    return 0xfffd;
}

/* WDK 7.1 limits both conversions to PASSIVE_LEVEL. */
NTSTATUS NTAPI WhCov2RtlUTF8ToUnicodeN(WCHAR *target, ULONG capacity, PULONG actual,
    const char *source, ULONG bytes)
{
    const UCHAR *input = (const UCHAR *)source;
    ULONG written = 0;
    NTSTATUS status = STATUS_SUCCESS;

    if (!source) return STATUS_INVALID_PARAMETER_4;
    if (!target && !actual) return STATUS_INVALID_PARAMETER;
    capacity = target ? capacity & ~1UL : (ULONG)-2;
    while (bytes) {
        ULONG value = decodeScalar(&input, &bytes, &status);
        if (capacity == written) { status = STATUS_BUFFER_TOO_SMALL; break; }
        if (value > 0xffff) {
            value -= 0x10000;
            if (target) target[written / 2] = (WCHAR)(0xd800 | (value >> 10));
            written += 2;
            /* The Windows 7 decoder can leave just the high surrogate. */
            if (capacity == written) { status = STATUS_BUFFER_TOO_SMALL; break; }
            value = 0xdc00 | (value & 1023);
        }
        if (target) target[written / 2] = (WCHAR)value;
        written += 2;
    }
    if (actual) *actual = written;
    return status;
}

NTSTATUS NTAPI WhCov2RtlUnicodeToUTF8N(char *target, ULONG capacity, PULONG actual,
    const WCHAR *source, ULONG bytes)
{
    static const UCHAR lead[] = { 0, 0, 0xc0, 0xe0, 0xf0 };
    ULONG written = 0;
    NTSTATUS status = STATUS_SUCCESS;

    if (!source) return STATUS_INVALID_PARAMETER_4;
    /* Windows 7 rejects a sizing call without a count and its conversion
     * path writes the count unconditionally. Reject NULL before converting. */
    if (!actual) return STATUS_INVALID_PARAMETER;
    if (target && (bytes & 1)) return STATUS_INVALID_PARAMETER_5;
    if (!target) capacity = (ULONG)-1;
    bytes &= ~1UL;
    while (bytes) {
        ULONG value = *source++;
        ULONG count, i;
        bytes -= 2;
        if (value >= 0xd800 && value <= 0xdfff) {
            if (value < 0xdc00 && bytes && *source >= 0xdc00 && *source <= 0xdfff) {
                value = 0x10000 + ((value - 0xd800) << 10) + (*source++ - 0xdc00);
                bytes -= 2;
            } else {
                status = STATUS_SOME_NOT_MAPPED;
                value = 0xfffd;
            }
        }
        count = value < 0x80 ? 1 : value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
        if (count > capacity - written) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        if (target) {
            for (i = count; i > 1; --i) {
                target[written + i - 1] = (char)(0x80 | (value & 63));
                value >>= 6;
            }
            target[written] = (char)(lead[count] | value);
        }
        written += count;
    }
    *actual = written;
    return status;
}

#define RESOURCE_MAX_32 WK_U64C(0xffffffff)
#define RESOURCE_MAX_40 (RESOURCE_MAX_32 << 8)
#define RESOURCE_MAX_48 (RESOURCE_MAX_32 << 16)
#define RESOURCE_MAX_64 (RESOURCE_MAX_32 << 32)

static unsigned resourceShift(ULONGLONG length, USHORT *flag)
{
    if (length <= RESOURCE_MAX_40) {
        *flag = CM_RESOURCE_MEMORY_LARGE_40;
        return 8;
    }
    if (length <= RESOURCE_MAX_48) {
        *flag = CM_RESOURCE_MEMORY_LARGE_48;
        return 16;
    }
    *flag = CM_RESOURCE_MEMORY_LARGE_64;
    return 32;
}

static ULONGLONG decodeResourceField(UCHAR type, USHORT flags, ULONG value)
{
    if (type == CmResourceTypeMemory || type == CmResourceTypePort) return value;
    if (flags & CM_RESOURCE_MEMORY_LARGE_40) return (ULONGLONG)value << 8;
    if (flags & CM_RESOURCE_MEMORY_LARGE_48) return (ULONGLONG)value << 16;
    if (flags & CM_RESOURCE_MEMORY_LARGE_64) return (ULONGLONG)value << 32;
    return 0;
}

NTSTATUS NTAPI WhCov2RtlCmEncodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR desc,
    UCHAR type, ULONGLONG length, ULONGLONG start)
{
    ULONG encoded = (ULONG)length;
    if (type == CmResourceTypePort) {
        if (length > RESOURCE_MAX_32) return STATUS_INVALID_PARAMETER;
    } else if (type == CmResourceTypeMemory || type == CmResourceTypeMemoryLarge) {
        desc->Flags &= (USHORT)~CM_RESOURCE_MEMORY_LARGE;
        /* Windows writes the address and clears the size flags even if
         * the subsequent length check fails. */
        desc->u.Memory.Start.QuadPart = (LONGLONG)start;
        type = CmResourceTypeMemory;
        if (length > RESOURCE_MAX_32) {
            USHORT flag;
            unsigned shift = resourceShift(length, &flag);
            encoded = (ULONG)(length >> shift);
            if (((ULONGLONG)encoded << shift) != length) return STATUS_UNSUCCESSFUL;
            desc->Flags |= flag;
            type = CmResourceTypeMemoryLarge;
        }
    } else {
        return STATUS_INVALID_PARAMETER;
    }
    desc->Type = type;
    desc->u.Memory.Start.QuadPart = (LONGLONG)start;
    desc->u.Memory.Length = encoded;
    return STATUS_SUCCESS;
}

ULONGLONG NTAPI WhCov2RtlCmDecodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR desc,
    PULONGLONG start)
{
    ULONGLONG length = decodeResourceField(desc->Type, desc->Flags, desc->u.Memory.Length);
    if (start) *start = (ULONGLONG)desc->u.Memory.Start.QuadPart;
    return length;
}

NTSTATUS NTAPI WhCov2RtlIoEncodeMemIoResource(PIO_RESOURCE_DESCRIPTOR desc,
    UCHAR type, ULONGLONG length, ULONGLONG alignment, ULONGLONG minimum, ULONGLONG maximum)
{
    if (type == CmResourceTypePort) {
        if (length > RESOURCE_MAX_32 || alignment > RESOURCE_MAX_32)
            return STATUS_INVALID_PARAMETER;
    } else if (type != CmResourceTypeMemory && type != CmResourceTypeMemoryLarge) {
        return STATUS_INVALID_PARAMETER;
    }
    desc->u.Memory.MinimumAddress.QuadPart = (LONGLONG)minimum;
    desc->u.Memory.MaximumAddress.QuadPart = (LONGLONG)maximum;
    if (type != CmResourceTypePort) {
        desc->Flags &= (USHORT)~CM_RESOURCE_MEMORY_LARGE;
        type = CmResourceTypeMemory;
        if (length > RESOURCE_MAX_32 || alignment > RESOURCE_MAX_32) {
            USHORT flag;
            unsigned shift = resourceShift(length, &flag);
            ULONGLONG maximumField = RESOURCE_MAX_32 << shift;
            ULONGLONG lowMask = (WK_U64C(1) << shift) - 1;
            if (length > maximumField || (length & lowMask) || alignment > maximumField)
                return STATUS_UNSUCCESSFUL;
            /* A larger alignment must still be a multiple of the input
             * alignment. Doubling preserves that and finds the first fit. */
            while (alignment & lowMask) {
                if (alignment > (maximumField >> 1)) return STATUS_UNSUCCESSFUL;
                alignment <<= 1;
            }
            length >>= shift;
            alignment >>= shift;
            desc->Flags |= flag;
            type = CmResourceTypeMemoryLarge;
        }
    }
    desc->Type = type;
    desc->u.Memory.Length = (ULONG)length;
    desc->u.Memory.Alignment = (ULONG)alignment;
    return STATUS_SUCCESS;
}

ULONGLONG NTAPI WhCov2RtlIoDecodeMemIoResource(PIO_RESOURCE_DESCRIPTOR desc,
    PULONGLONG alignment, PULONGLONG minimum, PULONGLONG maximum)
{
    ULONGLONG length = decodeResourceField(desc->Type, desc->Flags, desc->u.Memory.Length);
    if (alignment) *alignment = decodeResourceField(desc->Type, desc->Flags, desc->u.Memory.Alignment);
    if (minimum) *minimum = (ULONGLONG)desc->u.Memory.MinimumAddress.QuadPart;
    if (maximum) *maximum = (ULONGLONG)desc->u.Memory.MaximumAddress.QuadPart;
    return length;
}

NTSTATUS NTAPI WhCov2RtlFindClosestEncodableLength(ULONGLONG length, PULONGLONG result)
{
    if (length > RESOURCE_MAX_64) {
        *result = 0;
        return STATUS_UNSUCCESSFUL;
    }
    if (length > RESOURCE_MAX_32) {
        USHORT flag;
        unsigned shift = resourceShift(length, &flag);
        ULONGLONG mask = (WK_U64C(1) << shift) - 1;
        length = (length + mask) & ~mask;
    }
    *result = length;
    return STATUS_SUCCESS;
}

PSLIST_ENTRY NTAPI WhCov2FirstEntrySList(PSLIST_HEADER head)
{
    /* The low dword of the aligned x86 header is the pointer. A single
     * load works with both native and hosted writers, with no entry access. */
    return ((volatile SLIST_HEADER *)head)->Next.Next;
}
