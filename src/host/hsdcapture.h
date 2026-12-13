/* NT security descriptor capture (design record 0107).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HSDCAPTURE_H
#define WH_HSDCAPTURE_H

#include "hsacl.h"

#define WH_SD_DACL_PRESENT 0x0004

typedef struct {
    NTSTATUS (*Read)(PVOID, PVOID, const VOID *, ULONG, ULONG);
    PVOID (*Allocate)(PVOID, ULONG);
    VOID (*Free)(PVOID, PVOID);
    PVOID Context;
    BOOLEAN Kernel;
} WH_SD_CAPTURE;

static __inline ULONG WhSdWord(const UCHAR *bytes)
{
    return bytes[0] | ((ULONG)bytes[1] << 8);
}

static __inline BOOLEAN WhSdValidSid(const UCHAR *sid, ULONG bytes)
{
    return bytes >= 8 && (sid[0] & 0xf) == 1 && sid[1] <= 15 && 8UL + 4UL * sid[1] <= bytes;
}

static __inline BOOLEAN WhSdValidAcl(const UCHAR *acl, ULONG bytes)
{
    ULONG offset = 8, i, count;
    if (bytes < 8 || (bytes & 1) || acl[0] < 2 || acl[0] > 4 || WhSdWord(acl + 2) != bytes)
        return 0;
    count = WhSdWord(acl + 4);
    for (i = 0; i < count; ++i) {
        const UCHAR *ace = acl + offset;
        ULONG length, sidOffset = 0;
        if (bytes - offset < 4) return 0;
        length = WhSdWord(ace + 2);
        if (length < 4 || length > bytes - offset || (length & 1)) return 0;
        if (ace[0] <= 3) {
            sidOffset = 8;
            if (length & 3) return 0;
        } else if (ace[0] == 5 || ace[0] == 6) {
            if (acl[0] < 4 || length < 12 || (length & 3)) return 0;
            sidOffset = 12 + ((ace[8] & 1) ? 16 : 0) + ((ace[8] & 2) ? 16 : 0);
        }
        if (sidOffset && (sidOffset >= length || ace[sidOffset] != 1 ||
                          !WhSdValidSid(ace + sidOffset, length - sidOffset)))
            return 0;
        offset += length;
    }
    return 1;
}

static __inline NTSTATUS WhCaptureDescriptor(const WH_SD_CAPTURE *ops, PSECURITY_DESCRIPTOR source,
                                             BOOLEAN borrow, PSECURITY_DESCRIPTOR *output)
{
    union {
        WH_SD_HEADER Header;
        WH_SD_RELATIVE Relative;
        WH_SD_ABSOLUTE Absolute;
    } input;
    const VOID *parts[4];
    ULONG offsets[4], sizes[4], relative[4];
    ULONG i, step, form = 0, bytes = sizeof(WH_SD_RELATIVE);
    ULONG alignment = ops->Kernel ? 1 : 4;
    WH_SD_RELATIVE *copy;
    NTSTATUS status;

    if (!source) {
        *output = 0;
        return STATUS_SUCCESS;
    }
    /* Native NT 3.51 and 4.0 return a kernel caller's descriptor when no
     * capture is requested, without reading its revision. */
    if (borrow && ops->Kernel) {
        *output = source;
        return STATUS_SUCCESS;
    }
    /* Both descriptor layouts have the same size on x86. Host tests also
     * exercise this code on machines with wider absolute pointers. */
    if (!ops->Kernel || sizeof(input.Absolute) != sizeof(input.Relative)) {
        status = ops->Read(ops->Context, &input.Header, source, sizeof(input.Header), alignment);
        if (!NT_SUCCESS(status)) return status;
        if (!ops->Kernel && input.Header.Revision != SECURITY_DESCRIPTOR_REVISION)
            return STATUS_UNKNOWN_REVISION;
        form = input.Header.Control & WH_SD_SELF_RELATIVE;
    }

    status = ops->Read(ops->Context, &input, source,
                       form ? sizeof(input.Relative) : sizeof(input.Absolute), alignment);
    if (!NT_SUCCESS(status)) return status;
    if (input.Header.Revision != SECURITY_DESCRIPTOR_REVISION) return STATUS_UNKNOWN_REVISION;
    if (!ops->Kernel && (ULONG)(input.Header.Control & WH_SD_SELF_RELATIVE) != form)
        return STATUS_INVALID_SECURITY_DESCR;

    if (input.Header.Control & WH_SD_SELF_RELATIVE) {
        relative[0] = input.Relative.Owner;
        relative[1] = input.Relative.Group;
        relative[2] = input.Relative.Sacl;
        relative[3] = input.Relative.Dacl;
    } else {
        parts[0] = input.Absolute.Owner;
        parts[1] = input.Absolute.Group;
        parts[2] = input.Absolute.Sacl;
        parts[3] = input.Absolute.Dacl;
    }
    for (step = 0; step < 4; ++step) {
        UCHAR header[8];
        ULONG_PTR address = (ULONG_PTR)source;

        /* Native NT lays out the kernel copy as SACL, DACL, owner, group. */
        i = ops->Kernel ? (step + 2) & 3 : step;
        sizes[i] = offsets[i] = 0;
        if ((i == 2 && !(input.Header.Control & WH_SD_SACL_PRESENT)) ||
            (i == 3 && !(input.Header.Control & WH_SD_DACL_PRESENT))) continue;
        if (input.Header.Control & WH_SD_SELF_RELATIVE) {
            ULONG offset = relative[i];
            if (!offset) continue;
            if (!ops->Kernel && (offset < sizeof(input.Relative) || address + offset < address))
                return i < 2 ? STATUS_INVALID_SID : STATUS_INVALID_ACL;
            parts[i] = (const VOID *)(address + offset);
        }
        if (!parts[i]) continue;
        if (ops->Kernel) {
            /* The native kernel path uses the length fields alone. */
            const UCHAR *part = parts[i];
            status = ops->Read(ops->Context, header, part + (i < 2 ? 1 : 2), i < 2 ? 1 : 2, 1);
            if (!NT_SUCCESS(status)) return status;
            sizes[i] = i < 2 ? 8UL + 4UL * header[0] : WhSdWord(header);
        } else {
            status = ops->Read(ops->Context, header, parts[i], sizeof(header), alignment);
            if (!NT_SUCCESS(status)) return status;
            if (i < 2) {
                sizes[i] = 8 + 4 * header[1];
                if (!WhSdValidSid(header, sizes[i])) return STATUS_INVALID_SID;
            } else {
                sizes[i] = WhSdWord(header + 2);
                if (sizes[i] < sizeof(header)) return STATUS_INVALID_ACL;
            }
        }
        offsets[i] = bytes;
        bytes += (sizes[i] + 3) & ~3UL;
    }

    copy = ops->Allocate(ops->Context, bytes);
    if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
    copy->Header = input.Header;
    copy->Header.Control |= WH_SD_SELF_RELATIVE;
    /* Native NT 3.51 and 4.0 store the resolved component pointers over
     * the captured header, so a field whose component is not copied is 0. */
    copy->Owner = offsets[0];
    copy->Group = offsets[1];
    copy->Sacl = offsets[2];
    copy->Dacl = offsets[3];
    for (step = 0; step < 4; ++step) {
        UCHAR *component;

        i = ops->Kernel ? (step + 2) & 3 : step;
        if (!sizes[i]) continue;
        component = (UCHAR *)copy + offsets[i];
        status = ops->Read(ops->Context, component, parts[i], sizes[i], alignment);
        if (!NT_SUCCESS(status)) break;
        if (ops->Kernel) continue;
        /* Validate owned bytes so a mutable user buffer cannot extend a
         * SID or an ACE beyond the allocation after the first read. */
        if (i < 2 && (!WhSdValidSid(component, sizes[i]) || 8UL + 4UL * component[1] != sizes[i]))
            status = STATUS_INVALID_SID;
        if (i >= 2 && !WhSdValidAcl(component, sizes[i])) status = STATUS_INVALID_ACL;
        if (!NT_SUCCESS(status)) break;
    }

    if (!NT_SUCCESS(status)) {
        ops->Free(ops->Context, copy);
        return status;
    }
    *output = copy;
    return STATUS_SUCCESS;
}

#endif
