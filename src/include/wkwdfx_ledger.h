/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWDFX_LEDGER_H
#define WKWDFX_LEDGER_H

#define WKWDFX_LEDGER_VERSION 1
#define WKWDFX_LEDGER_PATH 260

/* Registry location written by WKWDFX before modifying the installed pair. */
#define WKWDFX_PENDING_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
#define WKWDFX_PENDING_NAME "KmdfPending"

/* NT setup and recovery share the protected image registration. */
#define WKWDFX_NT_KEY "System\\CurrentControlSet\\Control\\WkWdf\\Microsoft"
#define WKWDFX_NT_KEY_W L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkWdf\\Microsoft"
#define WKWDFX_FILES_NAME "KmdfFiles"
#define WKWDFX_NT_LIB_ENTRY_NAME "MicrosoftLibEntryRva"
#define WKWDFX_NT_LIB_SIZE_NAME "MicrosoftLibImageSize"
#define WKWDFX_NT_LIB_HASH_NAME "MicrosoftLibSha256"
#define WKWDFX_NT_ENTRY_NAME "MicrosoftLdrEntryRva"
#define WKWDFX_NT_SIZE_NAME "MicrosoftLdrImageSize"
#define WKWDFX_NT_HASH_NAME "MicrosoftLdrSha256"
#define WKWDFX_WIDE_NAME_INNER(name) L##name
#define WKWDFX_WIDE_NAME(name) WKWDFX_WIDE_NAME_INNER(name)

/* Binary KmdfFiles, shared by WKWDFX and the 9x VxD. An owned record is
 * followed by a NUL-terminated owner id of at most 27 bytes; a reader accepts
 * a size of at least sizeof(WkwdfxLedger). */
typedef struct {
    unsigned char version, made_dir;
    unsigned char owner[2];
    unsigned char installed[2][32], original[2][32];
    char dir[WKWDFX_LEDGER_PATH];
} WkwdfxLedger;

#endif
