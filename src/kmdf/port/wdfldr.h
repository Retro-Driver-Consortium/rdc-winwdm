/*
 * wdfldr.h - the loader contract is declared in the framework fxldr.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

typedef ULONG WDF_MAJOR_VERSION;
typedef ULONG WDF_MINOR_VERSION;
typedef ULONG WDF_BUILD_NUMBER;
typedef PVOID WDF_COMPONENT_GLOBALS, *PWDF_COMPONENT_GLOBALS;
typedef struct _WDF_CLASS_BIND_INFO *PWDF_CLASS_BIND_INFO;

typedef NTSTATUS (NTAPI *PWDF_LDR_DIAGNOSTICS_VALUE_BY_NAME_AS_ULONG)(
    PUNICODE_STRING, PULONG);

typedef struct _WDF_BIND_INFO *PWDF_BIND_INFO;

typedef struct _WDF_CLASS_LIBRARY_INFO *PWDF_CLASS_LIBRARY_INFO;
typedef struct _WDF_INTERFACE_HEADER {
    const GUID *InterfaceType;
    ULONG InterfaceSize;
} WDF_INTERFACE_HEADER, *PWDF_INTERFACE_HEADER;

NTSTATUS NTAPI WdfRegisterClassLibrary(PWDF_CLASS_LIBRARY_INFO,
                                       PUNICODE_STRING, PUNICODE_STRING);
NTSTATUS NTAPI WdfLdrDiagnosticsValueByNameAsULONG(PUNICODE_STRING, PULONG);
