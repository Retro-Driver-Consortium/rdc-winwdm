/* WDFLDR.SYS, the own KMDF loader (design record 0101, sections 3, 7 and 9):
 * types and the internal routines of wdfldr.c.
 *
 * PROJECT:     ReactOS WdfLdr driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     WdfLdr driver - types
 * COPYRIGHT:   Copyright 2019 Max Korostil <mrmks04@yandex.ru>
 *              Copyright 2021 Victor Perevertkin <victor.perevertkin@reactos.org>
 *              Copyright 2024 Justin Miller <justin.miller@reactos.org>
 *
 * Adapted from ReactOS 0.4.16's sdk/lib/drivers/wdf/wdfldr (wdfldr.c,
 * library.c, class.c, registry.c, common.c, wdfloader.h) for MSVC 6.0 and
 * every system rdc-winwdm supports.
 * Changes: Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001
 * and yeokm1. SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_KMDF_WDFLDR_H
#define WINWDM_KMDF_WDFLDR_H

#ifdef WDFLDR_TEST
#include "wdfldr_host.h"
#else
#include <ntddk.h>
#endif
#include "wkwdfldr.h"
#include "wdfbind.h"

#ifndef STATUS_OBJECT_TYPE_MISMATCH
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xC0000024L)
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#endif
#ifndef STATUS_OBJECT_PATH_NOT_FOUND
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003AL)
#endif
#ifndef STATUS_INSUFFICIENT_RESOURCES
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#endif
#ifndef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0x200L
#endif
#ifndef STATUS_NAME_TOO_LONG
#define STATUS_NAME_TOO_LONG ((NTSTATUS)0xC0000106L)
#endif
#ifndef STATUS_DRIVER_INTERNAL_ERROR
#define STATUS_DRIVER_INTERNAL_ERROR ((NTSTATUS)0xC0000183L)
#endif
#ifndef STATUS_INVALID_DEVICE_STATE
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184L)
#endif
#ifndef STATUS_NOINTERFACE
#define STATUS_NOINTERFACE ((NTSTATUS)0xC00002B9L)
#endif
#ifndef STATUS_INTEGER_OVERFLOW
#define STATUS_INTEGER_OVERFLOW ((NTSTATUS)0xC0000095L)
#endif

/* The structures of the bind contract (Microsoft's fxldr.h and the class
 * bind header describe them; the layouts below are the x86 ones, checked in
 * wdfldr.c). */
typedef ULONG WDF_MAJOR_VERSION;
typedef ULONG WDF_MINOR_VERSION;
typedef ULONG WDF_BUILD_NUMBER;
struct _WDF_COMPONENT_GLOBALS;
typedef struct _WDF_COMPONENT_GLOBALS *PWDF_COMPONENT_GLOBALS;

typedef struct _WDF_VERSION {
    WDF_MAJOR_VERSION Major;
    WDF_MINOR_VERSION Minor;
    WDF_BUILD_NUMBER Build;
} WDF_VERSION;

typedef VOID (*WDFFUNC)(VOID);

typedef struct _WDF_BIND_INFO {
    ULONG Size;
    PWCHAR Component;
    WDF_VERSION Version;
    ULONG FuncCount;
    WDFFUNC *FuncTable;
    PVOID Module;                   /* the loader's: the library */
} WDF_BIND_INFO, *PWDF_BIND_INFO;

/* The form of the release the own framework is built from (commit d9c6040
 * of Microsoft's source, record 0101): two fields. Its library checks Size
 * against sizeof(CLIENT_INFO) and refuses a structure of any other size as
 * invalid (the three-field form, with a DriverObject, is a later release's). */
typedef struct _CLIENT_INFO {
    ULONG Size;
    PUNICODE_STRING RegistryPath;
} CLIENT_INFO, *PCLIENT_INFO;

typedef NTSTATUS (*PFNLIBRARYCOMMISSION)(VOID);
typedef NTSTATUS (*PFNLIBRARYDECOMMISSION)(VOID);
typedef NTSTATUS (*PFNLIBRARYREGISTERCLIENT)(PWDF_BIND_INFO Info,
    PWDF_COMPONENT_GLOBALS *ComponentGlobals, PVOID *Context);
typedef NTSTATUS (*PFNLIBRARYUNREGISTERCLIENT)(PWDF_BIND_INFO Info,
    PWDF_COMPONENT_GLOBALS ComponentGlobals);

typedef struct _WDF_LIBRARY_INFO {
    ULONG Size;
    PFNLIBRARYCOMMISSION LibraryCommission;
    PFNLIBRARYDECOMMISSION LibraryDecommission;
    PFNLIBRARYREGISTERCLIENT LibraryRegisterClient;
    PFNLIBRARYUNREGISTERCLIENT LibraryUnregisterClient;
    WDF_VERSION Version;
} WDF_LIBRARY_INFO, *PWDF_LIBRARY_INFO;

typedef struct _WDF_CLASS_VERSION {
    ULONG Major;
    ULONG Minor;
    ULONG Build;
} WDF_CLASS_VERSION;

struct _WDF_CLASS_BIND_INFO;
typedef struct _WDF_CLASS_BIND_INFO *PWDF_CLASS_BIND_INFO;
typedef NTSTATUS (NTAPI *PFN_WDF_VERSION_BIND_CLASS)(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS Globals, PWDF_CLASS_BIND_INFO ClassBindInfo);
typedef NTSTATUS (NTAPI *PFN_CLIENT_BIND_CLASS)(PFN_WDF_VERSION_BIND_CLASS BindFunction,
    PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS Globals,
    PWDF_CLASS_BIND_INFO ClassBindInfo);
typedef VOID (NTAPI *PFN_WDF_VERSION_UNBIND_CLASS)(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS Globals, PWDF_CLASS_BIND_INFO ClassBindInfo);
typedef VOID (NTAPI *PFN_CLIENT_UNBIND_CLASS)(PFN_WDF_VERSION_UNBIND_CLASS UnbindFunction,
    PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS Globals,
    PWDF_CLASS_BIND_INFO ClassBindInfo);

typedef struct _WDF_CLASS_BIND_INFO {
    ULONG Size;
    PWCHAR ClassName;
    WDF_CLASS_VERSION Version;
    WDFFUNC *FunctionTable;
    ULONG FunctionTableCount;
    PVOID ClassBinding;
    PFN_CLIENT_BIND_CLASS ClientBindClass;
    PFN_CLIENT_UNBIND_CLASS ClientUnbindClass;
    PVOID ClassModule;              /* the loader's: the class */
} WDF_CLASS_BIND_INFO;

typedef NTSTATUS (NTAPI *PFN_CLASS_LIBRARY_INIT)(VOID);
typedef VOID (NTAPI *PFN_CLASS_LIBRARY_DEINIT)(VOID);
typedef NTSTATUS (NTAPI *PFN_CLASS_LIBRARY_BIND_CLIENT)(PWDF_CLASS_BIND_INFO ClassBindInfo,
    PWDF_COMPONENT_GLOBALS *Globals);
typedef VOID (NTAPI *PFN_CLASS_LIBRARY_UNBIND_CLIENT)(PWDF_CLASS_BIND_INFO ClassBindInfo,
    PWDF_COMPONENT_GLOBALS *Globals);

typedef struct _WDF_CLASS_LIBRARY_INFO {
    ULONG Size;
    WDF_CLASS_VERSION Version;
    PFN_CLASS_LIBRARY_INIT ClassLibraryInitialize;
    PFN_CLASS_LIBRARY_DEINIT ClassLibraryDeinitialize;
    PFN_CLASS_LIBRARY_BIND_CLIENT ClassLibraryBindClient;
    PFN_CLASS_LIBRARY_UNBIND_CLIENT ClassLibraryUnbindClient;
} WDF_CLASS_LIBRARY_INFO, *PWDF_CLASS_LIBRARY_INFO;

typedef NTSTATUS (NTAPI *PWDF_LDR_DIAGNOSTICS_VALUE_BY_NAME_AS_ULONG)(
    PUNICODE_STRING ValueName, PULONG Value);
typedef NTSTATUS (NTAPI *PWDF_REGISTER_LIBRARY)(PWDF_LIBRARY_INFO LibraryInfo,
    PUNICODE_STRING ServicePath, PCUNICODE_STRING LibraryDeviceName);
typedef NTSTATUS (NTAPI *PWDF_VERSION_BIND)(PDRIVER_OBJECT DriverObject,
    PUNICODE_STRING RegistryPath, PWDF_BIND_INFO Info, PWDF_COMPONENT_GLOBALS *Globals);
typedef NTSTATUS (NTAPI *PWDF_VERSION_UNBIND)(PUNICODE_STRING RegistryPath,
    PWDF_BIND_INFO Info, PWDF_COMPONENT_GLOBALS Globals);

/* The three interface types of WdfLdrQueryInterface (the header the caller
 * fills: the type, the size). */
typedef struct _WDF_INTERFACE_HEADER {
    const GUID *InterfaceType;
    ULONG InterfaceSize;
} WDF_INTERFACE_HEADER, *PWDF_INTERFACE_HEADER;

typedef struct _WDF_LOADER_INTERFACE {
    WDF_INTERFACE_HEADER Header;
    PWDF_REGISTER_LIBRARY RegisterLibrary;
    PWDF_VERSION_BIND VersionBind;
    PWDF_VERSION_UNBIND VersionUnbind;
    PWDF_LDR_DIAGNOSTICS_VALUE_BY_NAME_AS_ULONG DiagnosticsValueByNameAsULONG;
} WDF_LOADER_INTERFACE, *PWDF_LOADER_INTERFACE;

typedef struct _WDF_LOADER_INTERFACE_DIAGNOSTIC {
    WDF_INTERFACE_HEADER Header;
    PWDF_LDR_DIAGNOSTICS_VALUE_BY_NAME_AS_ULONG DiagnosticsValueByNameAsULONG;
} WDF_LOADER_INTERFACE_DIAGNOSTIC, *PWDF_LOADER_INTERFACE_DIAGNOSTIC;

typedef NTSTATUS (NTAPI *PWDF_CLASS_BIND)(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS Globals, PWDF_CLASS_BIND_INFO ClassBindInfo);
typedef VOID (NTAPI *PWDF_CLASS_UNBIND)(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS Globals, PWDF_CLASS_BIND_INFO ClassBindInfo);

typedef struct _WDF_LOADER_INTERFACE_CLASS_BIND {
    WDF_INTERFACE_HEADER Header;
    PWDF_CLASS_BIND ClassBind;
    PWDF_CLASS_UNBIND ClassUnbind;
} WDF_LOADER_INTERFACE_CLASS_BIND, *PWDF_LOADER_INTERFACE_CLASS_BIND;

/* The loader's records. A service path is kept inside its record. */
#define WK_PATH_MAX 192             /* WCHARs of a service or key path */
#define WK_NAME_MAX 64              /* WCHARs of a component or class name */
#define WK_VALUE_MAX 96             /* WCHARs of a Service value */
#define WDFLDR_TAG 'LfdW'

/* Loading covers the route's load or a standalone registration. A failed
 * result stays listed until every waiter has consumed it. Retiring excludes
 * new registration and bind while teardown is outside the mutex. Owner is
 * the thread running the load or the teardown, Registrar the one running a
 * registration's callback: neither ever waits on Loaded.
 * A thread refused the mutex after an unlocked call leaves its flags set
 * and its waiter counted, so the record is never freed (wdfldr.c, WkRelock). */
typedef struct _WK_IMAGE {
    KEVENT Loaded;
    PVOID Owner;
    PVOID Registrar;                /* the thread running commission or class initialization */
    ULONG Waiters;
    NTSTATUS Result;
    NTSTATUS LoadStatus;
    BOOLEAN Loading;
    BOOLEAN Registering;
    BOOLEAN Retiring;
    BOOLEAN Pinned;
    BOOLEAN Unlisted;
    BOOLEAN Hosted;
    PVOID Handle;
    PFILE_OBJECT ProviderFile;
} WK_IMAGE;

struct _WK_LIBRARY;
typedef struct _WK_CLIENT {
    LIST_ENTRY Link;                /* the global client list */
    PWDF_BIND_INFO Info;
    struct _WK_LIBRARY *Library;
    PWDF_COMPONENT_GLOBALS Globals;
    ULONG ClassCount;
    BOOLEAN Busy;
    char Name[64];
} WK_CLIENT, *PWK_CLIENT;

/* A dropped record waits on this list, under the mutex, for its provider
 * reference to be released and its memory freed after the mutex (WkUnlock).
 * WK_LIBRARY and WK_CLASS begin with the same two members. */
typedef struct _WK_DROPPED {
    LIST_ENTRY Link;
    PFILE_OBJECT DropFile;
} WK_DROPPED, *PWK_DROPPED;

typedef struct _WK_LIBRARY {
    LIST_ENTRY Link;                /* the global library list */
    PFILE_OBJECT DropFile;          /* set when the record is dropped */
    LIST_ENTRY Classes;
    ULONG ClientCount;
    ULONG Major;
    PWDF_LIBRARY_INFO Info;
    WK_IMAGE Image;
    UNICODE_STRING Service;
    WCHAR ServiceBuf[WK_PATH_MAX];
} WK_LIBRARY, *PWK_LIBRARY;

typedef struct _WK_CLASS {
    LIST_ENTRY Link;                /* WK_LIBRARY.Classes */
    PFILE_OBJECT DropFile;          /* set when the record is dropped */
    LIST_ENTRY Clients;
    PWK_LIBRARY Library;
    ULONG ClientCount;
    PWDF_CLASS_LIBRARY_INFO Info;
    WK_IMAGE Image;
    UNICODE_STRING Service;
    WCHAR ServiceBuf[WK_PATH_MAX];
} WK_CLASS, *PWK_CLASS;

typedef struct _WK_CLASS_CLIENT {
    LIST_ENTRY Link;                /* WK_CLASS.Clients */
    PWDF_CLASS_BIND_INFO Bind;
    PWK_CLIENT Owner;
    PWDF_COMPONENT_GLOBALS Globals;
} WK_CLASS_CLIENT, *PWK_CLASS_CLIENT;

/* Loader exports. */
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING RegistryPath);
NTSTATUS NTAPI WdfVersionBind(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath,
    PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS *ComponentGlobals);
NTSTATUS NTAPI WdfVersionUnbind(PUNICODE_STRING RegistryPath, PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS ComponentGlobals);
NTSTATUS NTAPI WdfVersionBindClass(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS ClientGlobals, PWDF_CLASS_BIND_INFO ClassBindInfo);
VOID NTAPI WdfVersionUnbindClass(PWDF_BIND_INFO BindInfo,
    PWDF_COMPONENT_GLOBALS Globals, PWDF_CLASS_BIND_INFO ClassBindInfo);
NTSTATUS NTAPI WdfRegisterLibrary(PWDF_LIBRARY_INFO LibraryInfo,
    PUNICODE_STRING ServicePath, PCUNICODE_STRING LibraryDeviceName);
NTSTATUS NTAPI WdfRegisterClassLibrary(PWDF_CLASS_LIBRARY_INFO ClassLibInfo,
    PUNICODE_STRING SourceString, PUNICODE_STRING ObjectName);
NTSTATUS NTAPI WdfLdrQueryInterface(PWDF_INTERFACE_HEADER LoaderInterface);
NTSTATUS NTAPI WdfLdrDiagnosticsValueByNameAsULONG(PUNICODE_STRING ValueName, PULONG Value);

#endif
