/*
 * kmdf_bind_host.h - host stand-ins for the KMDF library's bind code.
 *
 * The bind routines themselves are not written here: qa/kmdf_bind_extract.py
 * copies them, and the structures and constants they use, unchanged from the
 * imported framework source into build/kmdf_bind_lib.h and .cpp (design
 * record 0101, section 11, step 1). This header gives only what those
 * routines call or name from the rest of the framework and the kernel.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef RDC_KMDF_BIND_HOST_H
#define RDC_KMDF_BIND_HOST_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>

typedef void VOID, *PVOID;
typedef uint8_t UCHAR, BOOLEAN;
typedef uint16_t USHORT;
typedef uint32_t ULONG, *PULONG, ACCESS_MASK;
typedef int32_t NTSTATUS;
typedef char CHAR, *PCHAR;
typedef wchar_t WCHAR, *PWCHAR, *PWSTR, *PWCH;
typedef void *HANDLE;

typedef struct _UNICODE_STRING {
    USHORT Length, MaximumLength;
    PWCH Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

typedef struct _DRIVER_OBJECT DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct _LIBRARY_MODULE *PLIBRARY_MODULE;
typedef VOID (*WDFFUNC)(VOID);
typedef ULONG WDF_MAJOR_VERSION, WDF_MINOR_VERSION, WDF_BUILD_NUMBER;

typedef struct _WDF_DRIVER_GLOBALS {
    ULONG Placeholder;
} WDF_DRIVER_GLOBALS, *PWDF_DRIVER_GLOBALS;

class HOST_DRIVER {
public:
    void DeleteObject();
};

/* The fields the extracted library callbacks touch. */
typedef struct _FX_DRIVER_GLOBALS {
    ULONG FxEnhancedVerifierOptions;
    struct _WDF_BIND_INFO *WdfBindInfo;
    WDF_DRIVER_GLOBALS Public;
    HOST_DRIVER *Driver;
} FX_DRIVER_GLOBALS, *PFX_DRIVER_GLOBALS;

typedef NTSTATUS (*PFNLIBRARYCOMMISSION)(VOID);
typedef NTSTATUS (*PFNLIBRARYDECOMMISSION)(VOID);
typedef NTSTATUS (*PFNLIBRARYREGISTERCLIENT)(struct _WDF_BIND_INFO *,
                                             PWDF_DRIVER_GLOBALS *, PVOID *);
typedef NTSTATUS (*PFNLIBRARYUNREGISTERCLIENT)(struct _WDF_BIND_INFO *,
                                               PWDF_DRIVER_GLOBALS);

/* Annotations and compiler forms of the WDK the copied code carries. */
#define __in
#define __in_opt
#define __inout
#define __out
#define __deref_out
#define __deref_inout
#define __field_bcount(x)
#define _In_
#define _Must_inspect_result_
#define __assume(x) ((void)0)
#define __inline inline

#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(status) ((NTSTATUS)(status) >= 0)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xC0000024L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define KEY_READ 0x20019
#define RTL_NUMBER_OF(a) (sizeof(a) / sizeof((a)[0]))
#define RtlZeroMemory(d, n) memset((d), 0, (n))
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))
#define DECLARE_CONST_UNICODE_STRING(name, text) \
    const UNICODE_STRING name = { sizeof(text) - sizeof(WCHAR), sizeof(text), (PWCH)(text) }

/* The event-log message code of the framework's message file (a stand-in value). */
#define WDFVER_MINOR_VERSION_NOT_SUPPORTED ((NTSTATUS)0xC0200001L)

/* Debug output and break-in are off on the host. */
#define __Print(x) do { } while (0)
#define ASSERT(x) do { if (!(x)) HostAssertFailed(#x, __FILE__, __LINE__); } while (0)
#define KD_DEBUGGER_ENABLED 0
#define KD_DEBUGGER_NOT_PRESENT 1
extern ULONG WdfLdrDbgPrintOn;

void HostAssertFailed(const char *text, const char *file, int line);
void DbgBreakPoint(void);
void RtlInitUnicodeString(PUNICODE_STRING target, const WCHAR *source);
NTSTATUS RtlStringCchPrintfW(PWSTR buffer, size_t count, const WCHAR *format, ...);
VOID GetNameFromPath(PCUNICODE_STRING path, PUNICODE_STRING name);
VOID ReportDdiFunctionCountMismatch(PCUNICODE_STRING serviceName, ULONG actual,
                                    ULONG expected);
VOID LibraryLogEvent(PDRIVER_OBJECT driver, NTSTATUS code, NTSTATUS finalStatus,
                     PWSTR insertion, PVOID raw, USHORT rawLength);
PWDF_DRIVER_GLOBALS FxAllocateDriverGlobals(VOID);
PFX_DRIVER_GLOBALS GetFxDriverGlobals(PWDF_DRIVER_GLOBALS globals);
VOID LockVerifierSection(PFX_DRIVER_GLOBALS globals, PCUNICODE_STRING path);
VOID EventRegisterMicrosoft_Windows_DriverFrameworks_KernelMode_Performance(VOID);
extern HANDLE Microsoft_Windows_DriverFrameworks_KernelMode_PerformanceHandle;

struct HOST_LIBRARY_GLOBALS {
    PDRIVER_OBJECT DriverObject;
    BOOLEAN InternalTracingInitialized;
};
extern HOST_LIBRARY_GLOBALS FxLibraryGlobals;

struct HOST_OS_VERSION {
    ULONG dwMajorVersion;
    ULONG dwMinorVersion;
};
typedef NTSTATUS (*PFN_RTL_GET_VERSION)(HOST_OS_VERSION *);
extern HOST_OS_VERSION gOsVersion;

NTSTATUS FxLibraryGlobalsCommission(void);
VOID FxLibraryGlobalsDecommission(void);
VOID RegisterTelemetryProvider(void);
VOID UnregisterTelemetryProvider(void);
NTSTATUS FxTraceInitialize(void);
VOID TraceUninitialize(void);
PFN_RTL_GET_VERSION MmGetSystemRoutineAddress(PUNICODE_STRING name);
VOID GetTriageInfo(void);
VOID EventUnregisterMicrosoft_Windows_DriverFrameworks_KernelMode_Performance(void);
VOID FxDestroy(PFX_DRIVER_GLOBALS globals);
VOID FxIFRStop(PFX_DRIVER_GLOBALS globals);
VOID UnlockVerifierSection(PFX_DRIVER_GLOBALS globals);
VOID FxFreeDriverGlobals(PWDF_DRIVER_GLOBALS globals);

/* The registry helpers GetEnhancedVerifierOptions uses (FxRegKey, FxAutoRegKey). */
class FxRegKey {
public:
    static NTSTATUS _OpenKey(HANDLE root, PCUNICODE_STRING path, HANDLE *key,
                             ACCESS_MASK access);
    static NTSTATUS _QueryULong(HANDLE key, PCUNICODE_STRING name, PULONG value);
    static VOID _Close(HANDLE key);
};

class FxAutoRegKey {
public:
    FxAutoRegKey() : m_Key(NULL) { }
    ~FxAutoRegKey() { if (m_Key != NULL) FxRegKey::_Close(m_Key); }
    HANDLE m_Key;
};

#endif
