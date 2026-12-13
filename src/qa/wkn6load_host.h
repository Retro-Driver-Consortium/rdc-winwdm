/* Host declarations for the Route C loader test.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6LOAD_HOST_H
#define WINWDM_WKN6LOAD_HOST_H

#include <ntddk.h>
#include <string.h>

#define NTSYSAPI
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_READ 0x20019
#define GENERIC_READ 0x80000000UL
#define FILE_NON_DIRECTORY_FILE 0x40
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5)
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xc000036b)
#define RtlCopyMemory memcpy
#define RtlZeroMemory(p, n) memset((p), 0, (n))

#ifdef WKN6_NDIS50
#ifndef WKN6_XP_TABLE
static PVOID lookupWdmName(const char *module, const char *name);
#define WKN6_KERNEL_LOOKUP lookupWdmName
#endif
#else
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name);
VOID RtlFreeUnicodeString(PUNICODE_STRING name);
#endif
#ifdef WKN6_LOAD_CARRIER
/* The names of the carrier path (design record 0121), WDK 7.1 wdm.h and ntddk.h forms. */
typedef uint64_t ULONG64, *PULONG64;
#define DELETE 0x00010000L
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_WRITE 0x00000002
#define FILE_SHARE_DELETE 0x00000004
#define FILE_OVERWRITE_IF 0x00000005
#define REG_OPTION_VOLATILE 0x00000001
#define FileDispositionInformation ((FILE_INFORMATION_CLASS)13)
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xc000010e)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003a)
#define FILE_CREATE 0x00000002
#define FILE_WRITE_THROUGH 0x00000002
#define FILE_OVERWRITE 0x00000004
#define REG_CREATED_NEW_KEY 1
#define REG_OPENED_EXISTING_KEY 2
typedef struct { BOOLEAN DeleteFile; } FILE_DISPOSITION_INFORMATION;
typedef struct { LARGE_INTEGER EndOfFile; } FILE_END_OF_FILE_INFORMATION;
#define FileEndOfFileInformation ((FILE_INFORMATION_CLASS)20)
NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, ULONG index, PUNICODE_STRING cls,
    ULONG options, PULONG disposition);
NTSTATUS ZwDeleteKey(HANDLE key);
NTSTATUS ZwLoadDriver(PUNICODE_STRING key);
NTSTATUS ZwUnloadDriver(PUNICODE_STRING key);
NTSTATUS ZwWriteFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key);
NTSTATUS ZwSetInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind);
#define STATUS_CANNOT_DELETE ((NTSTATUS)0xc0000121)
static PVOID lookupFunction(ULONG64 pc, PULONG64 base);
#define WKN6_LOOKUP_FUNCTION lookupFunction
static NTSTATUS referenceDriver(PUNICODE_STRING name, PDRIVER_OBJECT *object);
#define WKN6_REFERENCE_DRIVER referenceDriver
#endif
static NTSTATUS callVendor(PUCHAR entry, PDRIVER_OBJECT object, PUNICODE_STRING path);
static void writeDebugPort(PUCHAR port, UCHAR byte);

#define WKN6_CALL_ENTRY callVendor
#define WRITE_PORT_UCHAR writeDebugPort

#endif
