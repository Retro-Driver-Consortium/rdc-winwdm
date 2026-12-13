/* Candidate selection for legacy NT hosts with no IoAssignResources.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HRESSELECT_H
#define WINWDM_HRESSELECT_H

#define WH_RES_GROUPS 16
#define WH_RES_CHOICES 256
#define WH_RES_TRIES 4096

/* XP DDK ntddk.h IO_RESOURCE_REQUIREMENTS_LIST. A preferred, default or
 * alternative descriptor offers a candidate for the preceding resource. */
typedef struct {
    const IO_RESOURCE_DESCRIPTOR *First;
    const IO_RESOURCE_DESCRIPTOR *End;
    const IO_RESOURCE_DESCRIPTOR *Choice;
    ULONG Start, Limit, Step;
} WH_RES_CHOICE;

static BOOLEAN WhResBounds(const IO_RESOURCE_DESCRIPTOR *d, PULONG start, PULONG limit, PULONG step)
{
    const PHYSICAL_ADDRESS *min, *max;
    ULONG length, align, end, low;
    switch (d->Type) {
    case CmResourceTypeMemory:
        min = &d->u.Memory.MinimumAddress;
        max = &d->u.Memory.MaximumAddress;
        length = d->u.Memory.Length;
        align = d->u.Memory.Alignment;
        break;
    case CmResourceTypePort:
        min = &d->u.Port.MinimumAddress;
        max = &d->u.Port.MaximumAddress;
        length = d->u.Port.Length;
        align = d->u.Port.Alignment;
        break;
    case CmResourceTypeInterrupt:
        *start = d->u.Interrupt.MinimumVector;
        *limit = d->u.Interrupt.MaximumVector;
        *step = 1;
        return *start <= *limit && *limit <= 15;
    case CmResourceTypeDma:
        *start = d->u.Dma.MinimumChannel;
        *limit = d->u.Dma.MaximumChannel;
        *step = 1;
        return *start <= *limit && *limit <= 7;
    default:
        return FALSE;
    }
    if (min->HighPart || max->HighPart || !length || !align || (align & (align - 1))) return FALSE;
    low = min->LowPart;
    end = max->LowPart;
    if (d->Type == CmResourceTypePort && end > 0xffff) end = 0xffff;
    if ((align - 1) > (0xffffffffUL - low) || length - 1 > end) return FALSE;
    *start = (low + align - 1) & ~(align - 1);
    *limit = end - (length - 1);
    *step = align;
    return *start <= *limit;
}

static BOOLEAN WhResTakeChoice(WH_RES_CHOICE *group)
{
    while (group->Choice != group->End) {
        if (WhResBounds(group->Choice, &group->Start, &group->Limit, &group->Step)) return TRUE;
        ++group->Choice;
    }
    return FALSE;
}

static BOOLEAN WhResNextChoice(WH_RES_CHOICE *group)
{
    if (group->Step <= group->Limit - group->Start) {
        group->Start += group->Step;
        return TRUE;
    }
    ++group->Choice;
    return WhResTakeChoice(group);
}

static VOID WhResDescribe(CM_PARTIAL_RESOURCE_DESCRIPTOR *out, const WH_RES_CHOICE *group)
{
    const IO_RESOURCE_DESCRIPTOR *d = group->Choice;
    out->Type = d->Type;
    out->ShareDisposition = d->ShareDisposition;
    out->Flags = d->Flags;
    switch (d->Type) {
    case CmResourceTypePort:
        out->u.Port.Start.LowPart = group->Start;
        out->u.Port.Length = d->u.Port.Length;
        break;
    case CmResourceTypeMemory:
        out->u.Memory.Start.LowPart = group->Start;
        out->u.Memory.Length = d->u.Memory.Length;
        break;
    case CmResourceTypeInterrupt:
        out->u.Interrupt.Level = group->Start;
        out->u.Interrupt.Vector = group->Start;
        out->u.Interrupt.Affinity = ~(KAFFINITY)0;
        break;
    case CmResourceTypeDma:
        out->u.Dma.Channel = group->Start;
        break;
    }
}

static BOOLEAN WhResRequirements(const IO_RESOURCE_REQUIREMENTS_LIST *requirements)
{
    const UCHAR *next;
    ULONG bytes, i, j;
    const ULONG head = offsetof(IO_RESOURCE_REQUIREMENTS_LIST, List);
    const ULONG listHead = offsetof(IO_RESOURCE_LIST, Descriptors);
    if (requirements->ListSize < head || !requirements->AlternativeLists ||
        requirements->AlternativeLists > WH_RES_CHOICES)
        return FALSE;
    bytes = requirements->ListSize - head;
    next = (const UCHAR *)requirements + head;
    for (i = 0; i < requirements->AlternativeLists; ++i) {
        const IO_RESOURCE_LIST *list = (const IO_RESOURCE_LIST *)next;
        if (bytes < listHead || list->Version != 1 || !list->Revision || !list->Count ||
            list->Count > WH_RES_CHOICES || list->Count > (bytes - listHead) / sizeof(IO_RESOURCE_DESCRIPTOR))
            return FALSE;
        for (j = 0; j < list->Count; ++j) {
            const IO_RESOURCE_DESCRIPTOR *d = &list->Descriptors[j];
            if ((d->Option & ~(IO_RESOURCE_PREFERRED | IO_RESOURCE_DEFAULT | IO_RESOURCE_ALTERNATIVE)) ||
                (!j && (d->Option & IO_RESOURCE_ALTERNATIVE)) ||
                d->ShareDisposition > CmResourceShareShared)
                return FALSE;
        }
        j = listHead + list->Count * sizeof(IO_RESOURCE_DESCRIPTOR);
        next += j;
        bytes -= j;
    }
    return TRUE;
}

static NTSTATUS WhResSelect(const IO_RESOURCE_REQUIREMENTS_LIST *requirements, PCM_RESOURCE_LIST out,
    WH_RES_REPORT admit, PVOID context)
{
    const IO_RESOURCE_LIST *list = requirements->List;
    WH_RES_CHOICE group[WH_RES_GROUPS];
    ULONG alternative, groups, i, count, bytes;
    BOOLEAN exhausted = FALSE;
    CM_PARTIAL_RESOURCE_LIST *partial = &out->List[0].PartialResourceList;
    NTSTATUS last = STATUS_NOT_SUPPORTED;
    BOOLEAN conflict, valid;
    if (!WhResRequirements(requirements)) return STATUS_INVALID_PARAMETER;
    out->Count = 1;
    out->List[0].InterfaceType = requirements->InterfaceType;
    out->List[0].BusNumber = requirements->BusNumber;
    partial->Version = partial->Revision = 1;
    for (alternative = 0; alternative < requirements->AlternativeLists; ++alternative) {
        const IO_RESOURCE_DESCRIPTOR *d = list->Descriptors, *end = d + list->Count;
        ULONG attempts = 0;
        list = (const IO_RESOURCE_LIST *)end;
        valid = TRUE;
        for (groups = 0; d != end && groups < WH_RES_GROUPS; ++groups) {
            group[groups].Choice = group[groups].First = d++;
            while (d != end && (d->Option & IO_RESOURCE_ALTERNATIVE)) ++d;
            group[groups].End = d;
            if (!WhResTakeChoice(&group[groups])) {
                valid = FALSE;
                break;
            }
        }
        if (d != end || !valid) continue;
        partial->Count = groups;
        bytes = offsetof(CM_RESOURCE_LIST, List) +
            offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) +
            groups * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
        do {
            if (++attempts > WH_RES_TRIES) {
                exhausted = TRUE;
                break;
            }
            for (i = 0; i < groups; ++i) {
                PCM_PARTIAL_RESOURCE_DESCRIPTOR target = &partial->PartialDescriptors[i];
                UCHAR *p = (UCHAR *)target;
                for (count = 0; count < sizeof(*target); ++count) p[count] = 0;
                WhResDescribe(target, &group[i]);
            }
            last = WhResReport(admit, context, out, bytes, &conflict);
            if (last != STATUS_CONFLICTING_ADDRESSES) return last;
            i = groups;
            while (i && !WhResNextChoice(&group[i - 1])) --i;
            if (i) {
                for (count = i; count < groups; ++count) {
                    group[count].Choice = group[count].First;
                    WhResTakeChoice(&group[count]);
                }
            }
        } while (i);
    }
    return exhausted ? STATUS_INSUFFICIENT_RESOURCES : last;
}

#endif
