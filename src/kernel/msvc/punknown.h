/* The kernel-mode IUnknown that portcls.h includes, for the MSVC build: the
 * Windows 2000 DDK as kept unpacked has no punknown.h (design record 0028,
 * section 6). Declared as WDK 7.1's inc/ddk/punknown.h declares it, its
 * IID_IUnknown with C0 in the third byte of Data4, as that header spells it
 * (portcls.c and pcmisc.c take both spellings). Only the MSVC build searches
 * this folder.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef _UNKNOWN_H_
#define _UNKNOWN_H_

#include <wdm.h>
#include <windef.h>
#define COM_NO_WINDOWS_H
#include <basetyps.h>
#ifdef PUT_GUIDS_HERE
#include <initguid.h>
#endif

DEFINE_GUID(IID_IUnknown, 0x00000000, 0x0000, 0x0000, 0x00, 0x00, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x46);

#undef INTERFACE
#define INTERFACE IUnknown
DECLARE_INTERFACE(IUnknown)
{
    STDMETHOD_(NTSTATUS, QueryInterface)(THIS_ REFIID, PVOID *) PURE;
    STDMETHOD_(ULONG, AddRef)(THIS) PURE;
    STDMETHOD_(ULONG, Release)(THIS) PURE;
};
#undef INTERFACE
typedef IUnknown *PUNKNOWN;

typedef HRESULT (*PFNCREATEINSTANCE)(PUNKNOWN *Unknown, REFCLSID ClassId, PUNKNOWN OuterUnknown, POOL_TYPE PoolType);

#endif
