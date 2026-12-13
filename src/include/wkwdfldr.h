/* The own KMDF loader's interface to the route that hosts it (design record
 * 0101, sections 7 and 9). The library WDF01000.SYS and any class library are
 * loaded by ZwLoadDriver on a service. The hosted routes owe recognition of
 * the private WkWdf01000 service. On NT 3.1 to 4.0 step 6 also owes a call
 * to the mapped loader's DllInitialize before exposing its exports. A route
 * that maps the images itself (the adopted-driver stub of records 0087 and
 * 0088, and WDMHOST.SYS on NT 3.1 to 4.0 at every WDM level, record 0101 section 9)
 * hands the loader a table through WdfLdrQueryInterface
 * with the interface type below, and the loader then never calls
 * ZwLoadDriver.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFLDR_H
#define WINWDM_WKWDFLDR_H

/* What the route owes the loader when it maps the pair itself (the
 * adopted-driver stub on 2000 to Vista, records 0087 and 0088):
 *  1. one instance of WDFLDR.SYS per mapped copy, initialized through
 *     DriverEntry or DllInitialize before exposing its exports; the loader's
 *     state is that image's own, so two mappings never share a list;
 *  2. the host table given through WdfLdrQueryInterface after initialization
 *     and before any client binds;
 *  3. every image LoadImage maps (the library, a class library) gets its
 *     wdfldr.sys imports bound to the exports of this same instance. Its
 *     DriverEntry may run on any thread and must finish registration before
 *     LoadImage returns. A load must not synchronously bind the service it
 *     is loading. UnloadImage, like the provider's teardown callbacks, must
 *     not bind the service being retired or wait synchronously for a thread
 *     that does: a bind on the retiring thread itself is refused, one on
 *     another thread waits for the teardown to end;
 *  4. a failed LoadImage leaves nothing mapped; UnloadImage runs the image's
 *     DriverUnload and frees its mapping and driver object, and is called
 *     once the loader has decommissioned the library (no client left) and
 *     never while one is bound. On the 98-family cold route (0101, step 7),
 *     the serialized host claims an already verified and privately mapped
 *     WkWdf01000 with no file access. If a failed load may still be
 *     reachable, the host closes admission and retains both maps, objects
 *     and provider leases through shutdown.
 * The loader stays resident. The route keeps its mapped loader resident
 * too, so each client and provider can continue to call its exports.
 *
 * For table loads the host retains each provider image through its token
 * until UnloadImage, or through shutdown when that callback is absent.
 * For native loads and standalone library or class registrations the
 * system retains the image. The loader holds a file reference to the
 * provider's own named control device for the lifetime of the registration
 * where the reference operation is supported. With no name or no supported
 * reference operation, the provider must be resident: its service must
 * never be stopped or unloaded while registered. The loader itself has
 * no ZwUnloadDriver call. */
/* The kit's registry names (draft names, record 0101 question 786). The
 * loader reads nothing under Microsoft's Control\Wdf key and never names
 * Microsoft's Wdf01000 service. Under the root, as Microsoft's layout has it:
 *   Kmdf\<Component>\Versions\<major>   value Service (REG_SZ): the service
 *                                       name of the library for that major
 *   Kmdf\<Class>\Versions\<cmajor>\<bmajor>   value Service, a class library
 *   Kmdf\Diagnostics                    values DbgPrintOn, VerboseLogging,
 *                                       TraceEntry (REG_DWORD)
 * A missing key or value selects the default. The library default is WkWdf<major, two digits>000
 * (WkWdf01000); the class default is Wk<class><cmajor, two
 * digits><bmajor, two digits>. Services are keys of the kit's own under
 * Services\ (ImagePath names the file in the kit's folder). Wk is also
 * the reserved prefix for private overrides. Service is a REG_SZ value
 * (REG_EXPAND_SZ is refused, never expanded) holding a single name with
 * that prefix (case insensitive), up to 96 characters, of ASCII letters,
 * digits, underscore, hyphen and period. Registration accepts the same bare
 * name or the path a driver's entry point receives:
 * \Registry\Machine\System\CurrentControlSet\Services\<name> or
 * \Registry\Machine\System\ControlSetnnn\Services\<name>. */
#define WK_WDFLDR_ROOT    L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkWdf"
#define WK_WDFLDR_SERVICES L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\"
#define WK_WDFLDR_LIBRARY_PREFIX L"WkWdf"
#define WK_WDFLDR_LIBRARY_SUFFIX L"000"
#define WK_WDFLDR_CLASS_PREFIX   L"Wk"

/* WdfLdrQueryInterface, interface type GUID_WK_WDFLDR_HOST
 * {030f3f9a-fb9c-4e93-98c3-f3a736872336}: unlike Microsoft's three types, the
 * caller supplies the table (the loader copies it); nothing is returned.
 * InterfaceSize must be at least sizeof(WK_WDFLDR_HOST_INTERFACE). A second
 * call with the same callbacks succeeds. A different table is refused
 * while the installed table owns a load or mapping. LoadImage is required. */
typedef NTSTATUS (NTAPI *WK_WDFLDR_HOST_LOAD)(PUNICODE_STRING ServicePath, PVOID *Handle);

typedef struct _WK_WDFLDR_HOST {
    /* Maps or claims the image of the service named by ServicePath (a registry path
     * under Services\) and runs its DriverEntry before returning; the library
     * calls WdfRegisterLibrary, a class library WdfRegisterClassLibrary, from
     * it, on whichever thread runs it, before LoadImage returns.
     * *Handle is the route's token for the image. */
    WK_WDFLDR_HOST_LOAD LoadImage;
    /* Runs the image's unload and removes it. NULL where the route keeps its
     * images until the system ends. In that case providers stay
     * registered after their last client. */
    VOID (NTAPI *UnloadImage)(PUNICODE_STRING ServicePath, PVOID Handle);
} WK_WDFLDR_HOST, *PWK_WDFLDR_HOST;

/* The interface type as an initialiser, for a route that fills the table
 * (this header needs ntddk.h or wdm.h before it, for NTSTATUS, GUID and
 * PUNICODE_STRING): static const GUID g = WK_WDFLDR_HOST_GUID_INIT; */
#define WK_WDFLDR_HOST_GUID_INIT     { 0x030f3f9a, 0xfb9c, 0x4e93, { 0x98, 0xc3, 0xf3, 0xa7, 0x36, 0x87, 0x23, 0x36 } }

typedef struct _WK_WDFLDR_HOST_INTERFACE {
    const GUID *InterfaceType;      /* the WDF_INTERFACE_HEADER: type, size */
    ULONG InterfaceSize;
    WK_WDFLDR_HOST Host;
} WK_WDFLDR_HOST_INTERFACE, *PWK_WDFLDR_HOST_INTERFACE;

/* Private read-only confirmation after the first hosted client bind. The
 * status describes the reserved provider and its opaque token, independent
 * of the first client's registration or version check. */
#define WK_WDFLDR_HOST_CHECK_GUID_INIT { 0x3c2875ae, 0x17fd, 0x4828, { 0x92, 0xc6, 0xb3, 0x58, 0x64, 0x4b, 0x73, 0xc1 } }
typedef struct _WK_WDFLDR_HOST_CHECK {
    const GUID *InterfaceType;
    ULONG InterfaceSize;
    PVOID Token;
    WK_WDFLDR_HOST_LOAD LoadImage;
} WK_WDFLDR_HOST_CHECK;

#endif
