/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Runs the BCrypt contract (cng_contract.c) on the built RDCCNG.SYS itself,
 * on the build host (design record 0116, section 6): the host tests compile
 * its sources with another compiler and cannot show what MSVC 6.0 made of
 * them. The image is mapped here as a loader maps it (Windows relocates no
 * image that is not a DLL for a program), its two pool routines are bound to
 * the process heap, and each BCrypt name is called through its export. The object of
 * wkcngalg.c the image was linked from is linked here too, for the SHA-1
 * lengths no call can reach in a short run. Built and run by build_msvc.py's group class.
 *
 *   cng_image_test IMAGE
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wkcngalg.h"
#include "cng_expect.h"

typedef LONG ST;
typedef void *P;
typedef const unsigned short *W;
typedef ULONG U;

static BYTE *image;
static int held, raised, wrong;

VOID __stdcall CngSay(const char *line) { puts(line); wrong += cngValueWrong(line); }
VOID __stdcall CngRaise(VOID) { raised = 1; }
VOID __stdcall CngLower(VOID) { raised = 0; }
ULONG __stdcall CngContract(VOID);

static P __stdcall allocate(int type, U bytes)
{
    (void)type;
    if (raised) { ++wrong; printf("FAIL memory taken at DISPATCH_LEVEL\n"); }
    ++held;
    return HeapAlloc(GetProcessHeap(), 0, bytes);
}

static VOID __stdcall release(P block) { --held; HeapFree(GetProcessHeap(), 0, block); }

static IMAGE_NT_HEADERS *headers(BYTE *base)
{
    return (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
}

static BYTE *directory(int which)
{
    DWORD rva = headers(image)->OptionalHeader.DataDirectory[which].VirtualAddress;
    return rva ? image + rva : NULL;
}

static FARPROC entry(const char *name)
{
    IMAGE_EXPORT_DIRECTORY *d = (IMAGE_EXPORT_DIRECTORY *)directory(IMAGE_DIRECTORY_ENTRY_EXPORT);
    DWORD i, *names = d ? (DWORD *)(image + (DWORD)d->AddressOfNames) : NULL;
    for (i = 0; d && i < d->NumberOfNames; ++i)
        if (!strcmp((char *)image + names[i], name))
            return (FARPROC)(image + ((DWORD *)(image + (DWORD)d->AddressOfFunctions))
                                         [((WORD *)(image + (DWORD)d->AddressOfNameOrdinals))[i]]);
    printf("FAIL no export %s\n", name);
    ExitProcess(2);
    return NULL;
}

#define FORWARD(name, types, names) ST __stdcall name types { return ((ST (__stdcall *) types)entry(#name)) names; }
FORWARD(BCryptOpenAlgorithmProvider, (P *a, W b, W c, U d), (a, b, c, d))
FORWARD(BCryptCloseAlgorithmProvider, (P a, U b), (a, b))
FORWARD(BCryptGetProperty, (P a, W b, P c, U d, U *e, U f), (a, b, c, d, e, f))
FORWARD(BCryptSetProperty, (P a, W b, P c, U d, U e), (a, b, c, d, e))
FORWARD(BCryptGenerateSymmetricKey, (P a, P *b, P c, U d, P e, U f, U g), (a, b, c, d, e, f, g))
FORWARD(BCryptDestroyKey, (P a), (a))
FORWARD(BCryptEncrypt, (P a, P b, U c, P d, P e, U f, P g, U h, U *i, U j), (a, b, c, d, e, f, g, h, i, j))
FORWARD(BCryptDecrypt, (P a, P b, U c, P d, P e, U f, P g, U h, U *i, U j), (a, b, c, d, e, f, g, h, i, j))
FORWARD(BCryptCreateHash, (P a, P *b, P c, U d, P e, U f, U g), (a, b, c, d, e, f, g))
FORWARD(BCryptHashData, (P a, P b, U c, U d), (a, b, c, d))
FORWARD(BCryptFinishHash, (P a, P b, U c, U d), (a, b, c, d))
FORWARD(BCryptDestroyHash, (P a), (a))

/* The two imports, by name; any other fails the run. */
static int bindImports(void)
{
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)directory(IMAGE_DIRECTORY_ENTRY_IMPORT);
    int bound = 0;
    for (; d && d->Name; ++d) {
        DWORD *names = (DWORD *)(image + (DWORD)d->OriginalFirstThunk), *slots = (DWORD *)(image + (DWORD)d->FirstThunk);
        for (; *names; ++names, ++slots, ++bound) {
            const char *name = (const char *)image + *names + 2;
            *slots = !strcmp(name, "ExAllocatePool") ? (DWORD)allocate : !strcmp(name, "ExFreePool") ? (DWORD)release : 0;
            if (!*slots) { printf("FAIL import %s\n", name); return 0; }
        }
    }
    return bound == 2;
}

/* The headers and sections at their addresses, and the base relocations. */
static int mapImage(const char *path)
{
    HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0, i, delta;
    BYTE *raw, *r, *end;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *section;
    if (file == INVALID_HANDLE_VALUE) return 0;
    size = GetFileSize(file, NULL);
    raw = (BYTE *)HeapAlloc(GetProcessHeap(), 0, size);
    if (!raw || !ReadFile(file, raw, size, &got, NULL) || got != size) return 0;
    CloseHandle(file);
    nt = headers(raw);
    image = (BYTE *)VirtualAlloc(NULL, nt->OptionalHeader.SizeOfImage, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!image) return 0;
    memcpy(image, raw, nt->OptionalHeader.SizeOfHeaders);
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy(image + section[i].VirtualAddress, raw + section[i].PointerToRawData, section[i].SizeOfRawData);
    delta = (DWORD)image - nt->OptionalHeader.ImageBase;
    r = directory(IMAGE_DIRECTORY_ENTRY_BASERELOC);
    if (!r) return 0;
    end = r + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].Size;
    while (r < end) {
        IMAGE_BASE_RELOCATION *page = (IMAGE_BASE_RELOCATION *)r;
        WORD *item = (WORD *)(page + 1);
        if (!page->SizeOfBlock) break;
        for (; (BYTE *)item < r + page->SizeOfBlock; ++item)
            if (*item >> 12 == IMAGE_REL_BASED_HIGHLOW) *(DWORD *)(image + page->VirtualAddress + (*item & 0xfff)) += delta;
            else if (*item >> 12 != IMAGE_REL_BASED_ABSOLUTE) return 0;
        r += page->SizeOfBlock;
    }
    HeapFree(GetProcessHeap(), 0, raw);
    return 1;
}

int __cdecl main(int argc, char **argv)
{
    ULONG failed;
    if (argc != 2) return 2;
    if (!mapImage(argv[1])) { printf("FAIL %s not mapped\n", argv[1]); return 2; }
    if (!bindImports()) { printf("FAIL its imports were not bound\n"); return 2; }
    failed = CngContract();
    wrong += cngValuesMissing() + cngLengthsWrong();
    if (held) { ++wrong; printf("FAIL %d blocks still held\n", held); }
    printf("cng_image_test: %lu checks failed, %d other failures\n", failed, wrong);
    return failed || wrong;
}
