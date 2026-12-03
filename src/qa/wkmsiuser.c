/* Native name-open check for the helper devices, design record 0046.
 * MSIQ.EXE always exits 0. Read the printed status lines for the results.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* x86 NTDDK.H interface for NtOpenFile (ZwOpenFile in kernel mode).
 * Declare the three native structures locally to use the VC6 Win32 SDK. */
typedef struct {
    USHORT Length, MaximumLength;
    PWSTR Buffer;
} NATIVE_STRING;
typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    NATIVE_STRING *ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService;
} NATIVE_ATTRIBUTES;
typedef struct {
    LONG Status;
    ULONG Information;
} NATIVE_IO_STATUS;
typedef LONG (WINAPI *OPEN_FILE)(PHANDLE, ACCESS_MASK, NATIVE_ATTRIBUTES *,
    NATIVE_IO_STATUS *, ULONG, ULONG);

static void report(const char *name, ULONG status)
{
    char line[64];
    const char *prefix = "MSIQ: ";
    const char *middle = " status 0x";
    const char *digits = "0123456789abcdef";
    char *end = line;
    DWORD written;
    int shift;

    while (*prefix) *end++ = *prefix++;
    while (*name) *end++ = *name++;
    while (*middle) *end++ = *middle++;
    for (shift = 28; shift >= 0; shift -= 4) *end++ = digits[(status >> shift) & 15];
    *end++ = '\r';
    *end++ = '\n';
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, (DWORD)(end - line), &written, NULL);
}

static void openName(OPEN_FILE openFile, const char *label, WCHAR *path, USHORT size)
{
    NATIVE_STRING name;
    NATIVE_ATTRIBUTES attributes;
    NATIVE_IO_STATUS io;
    HANDLE file;
    LONG status = (LONG)0xC000007AUL; /* STATUS_PROCEDURE_NOT_FOUND */

    name.Length = size - sizeof(WCHAR);
    name.MaximumLength = size;
    name.Buffer = path;
    attributes.Length = sizeof(attributes);
    attributes.RootDirectory = NULL;
    attributes.ObjectName = &name;
    attributes.Attributes = 0x40; /* OBJ_CASE_INSENSITIVE */
    attributes.SecurityDescriptor = NULL;
    attributes.SecurityQualityOfService = NULL;
    if (openFile) {
        status = openFile(&file, FILE_READ_ATTRIBUTES, &attributes, &io,
            FILE_SHARE_READ | FILE_SHARE_WRITE, 0);
        if (status >= 0) CloseHandle(file);
    }
    report(label, status);
}

void __cdecl msiqEntry(void)
{
    static WCHAR msi[] = L"\\Device\\Msi4Hlpr";
    static WCHAR rdc[] = L"\\Device\\RdcuHelper";
    static WCHAR control[] = L"\\Device\\WdmHost";
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    OPEN_FILE openFile = ntdll ? (OPEN_FILE)GetProcAddress(ntdll, "NtOpenFile") : NULL;

    openName(openFile, "Msi4Hlpr", msi, sizeof(msi));
    openName(openFile, "RdcuHelper", rdc, sizeof(rdc));
    openName(openFile, "WdmHost", control, sizeof(control));
    ExitProcess(0);
}
