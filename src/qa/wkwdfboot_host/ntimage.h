/* PE32+ layout stand-ins for the WDK 7.1 ntimage.h fields read by the test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFBOOT_HOST_NTIMAGE_H
#define WINWDM_WKWDFBOOT_HOST_NTIMAGE_H
#define IMAGE_DOS_SIGNATURE 0x5a4d
#define IMAGE_NT_SIGNATURE 0x4550
#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define IMAGE_NT_OPTIONAL_HDR64_MAGIC 0x20b
#define IMAGE_DIRECTORY_ENTRY_EXCEPTION 3

typedef struct { USHORT e_magic; UCHAR Unused[58]; LONG e_lfanew; } IMAGE_DOS_HEADER;
typedef struct { ULONG VirtualAddress, Size; } IMAGE_DATA_DIRECTORY;
typedef struct { ULONG BeginAddress, EndAddress, UnwindInfoAddress; } IMAGE_RUNTIME_FUNCTION_ENTRY;
typedef struct {
    ULONG Signature;
    struct { USHORT Machine; UCHAR Unused[14]; USHORT SizeOfOptionalHeader, Flags; } FileHeader;
    struct {
        USHORT Magic;
        UCHAR Unused[106];
        ULONG NumberOfRvaAndSizes;
        IMAGE_DATA_DIRECTORY DataDirectory[16];
    } OptionalHeader;
} IMAGE_NT_HEADERS64;
#endif
