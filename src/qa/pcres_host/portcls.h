/* Stand-in PortCls declarations for the host test of
 * kernel/portcls_resources.c: IResourceList with its methods in the order of
 * the DDK's portcls.h, and the two constructors.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_PCRES_PORTCLS_H
#define WINWDM_QA_PCRES_PORTCLS_H

typedef struct { ULONG Data1; USHORT Data2, Data3; UCHAR Data4[8]; } GUID;
typedef const GUID *REFIID;
#define IsEqualGUID(a, b) (!memcmp((a), (b), sizeof(GUID)))

typedef struct IResourceList IResourceList, *PRESOURCELIST;
typedef PVOID PUNKNOWN;
typedef struct {
    NTSTATUS (NTAPI *QueryInterface)(IResourceList *, REFIID, PVOID *);
    ULONG (NTAPI *AddRef)(IResourceList *);
    ULONG (NTAPI *Release)(IResourceList *);
    ULONG (NTAPI *NumberOfEntries)(IResourceList *);
    ULONG (NTAPI *NumberOfEntriesOfType)(IResourceList *, CM_RESOURCE_TYPE);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR (NTAPI *FindTranslatedEntry)(IResourceList *, CM_RESOURCE_TYPE, ULONG);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR (NTAPI *FindUntranslatedEntry)(IResourceList *, CM_RESOURCE_TYPE, ULONG);
    NTSTATUS (NTAPI *AddEntry)(IResourceList *, PCM_PARTIAL_RESOURCE_DESCRIPTOR, PCM_PARTIAL_RESOURCE_DESCRIPTOR);
    NTSTATUS (NTAPI *AddEntryFromParent)(IResourceList *, IResourceList *, CM_RESOURCE_TYPE, ULONG);
    PCM_RESOURCE_LIST (NTAPI *TranslatedList)(IResourceList *);
    PCM_RESOURCE_LIST (NTAPI *UntranslatedList)(IResourceList *);
} IResourceListVtbl;
struct IResourceList { IResourceListVtbl *lpVtbl; };

NTSTATUS NTAPI PcNewResourceList(PRESOURCELIST *out, PUNKNOWN outer, POOL_TYPE pool,
                                 PCM_RESOURCE_LIST cooked, PCM_RESOURCE_LIST original);
NTSTATUS NTAPI PcNewResourceSublist(PRESOURCELIST *out, PUNKNOWN outer, POOL_TYPE pool,
                                    PRESOURCELIST parent, ULONG capacity);
#endif
