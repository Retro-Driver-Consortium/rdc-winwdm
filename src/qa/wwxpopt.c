/* Guest test driver of design record 0186 (the Windows 95 file-open options):
 * the same image runs hosted by WINWDM.386 on Windows 95 RTM and OSR2 and
 * natively on NT 4.0 on a FAT drive, the reference. Each case prints its
 * status, Information or size, and what Windows 95 and NT are expected to
 * give (record 0186, section 7.3: the list "Expected to match NT" and the
 * list "Deliberate limits"); a case whose two expectations agree counts
 * towards the failures line, and so does every fixture that could not be
 * made or removed: no case is passed over in silence. Reading 3 holds a file
 * open while wwxpopt.bat, run in the guest by the rig, tries to rename it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

static ULONG failures, limits95, limitsNt;

#define ANY 0xFFFFFFFFUL
#define ROOT L"\\DosDevices\\C:\\"
#define SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

/* A result against its two expectations; ANY when a system's answer is
 * not fixed. One both systems share counts in failures, one that is Windows
 * 95's or NT's alone in that leg's own count: a leg passes with failures and
 * its own count 0. */
static VOID report(const char *what, ULONG got, ULONG want95, ULONG wantNt)
{
    DbgPrint("WWXPOPT: %s got %08lx want95 %08lx wantNT %08lx\r\n", what, got, want95, wantNt);
    if (want95 == wantNt) {
        if (want95 != ANY && got != want95) ++failures;
        return;
    }
    if (want95 != ANY && got != want95) ++limits95;
    if (wantNt != ANY && got != wantNt) ++limitsNt;
}

/* A step the cases rest on: failed, it counts whatever the system. */
static BOOLEAN needed(const char *what, PCWSTR path, NTSTATUS status)
{
    if (NT_SUCCESS(status)) return TRUE;
    ++failures;
    DbgPrint("WWXPOPT: FIXTURE %s %ws %08lx\r\n", what, path, status);
    return FALSE;
}

static VOID second(VOID)
{
    LARGE_INTEGER wait;
    wait.QuadPart = -10000000;
    KeDelayExecutionThread(KernelMode, FALSE, &wait);
}

static NTSTATUS openFile(PHANDLE file, PCWSTR path, ACCESS_MASK access, ULONG attributes, ULONG share,
    ULONG disposition, ULONG options, PIO_STATUS_BLOCK io)
{
    OBJECT_ATTRIBUTES object;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&object, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    io->Information = 0xdead;
    return ZwCreateFile(file, access, &object, io, NULL, attributes, share, disposition, options, NULL, 0);
}

/* What an open by the name answers, sharing everything. */
static NTSTATUS lookup(PCWSTR path)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    NTSTATUS status = openFile(&file, path, FILE_READ_ATTRIBUTES, 0, SHARE_ALL, FILE_OPEN, 0, &io);
    if (NT_SUCCESS(status)) ZwClose(file);
    return status;
}

/* Whether the name is answered as not found within five seconds: Windows
 * 95's close and delete are queued to the worker. Any other failure (a
 * sharing violation, a pending delete) is not a proof and is waited out. */
static NTSTATUS goneStatus(PCWSTR path)
{
    ULONG i;
    NTSTATUS status = lookup(path);
    for (i = 0; i < 5 && status != STATUS_OBJECT_NAME_NOT_FOUND; ++i) {
        second();
        status = lookup(path);
    }
    return status;
}

/* A fixture of an earlier run removed, or never there; proven by its name. */
static BOOLEAN removeFile(PCWSTR path)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    FILE_DISPOSITION_INFORMATION disposition;
    NTSTATUS status = openFile(&file, path, DELETE | SYNCHRONIZE, 0, SHARE_ALL, FILE_OPEN,
                               FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, &io);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return TRUE;
    if (!needed("remove: open", path, status)) return FALSE;
    disposition.DeleteFile = TRUE;
    status = ZwSetInformationFile(file, &io, &disposition, sizeof(disposition), FileDispositionInformation);
    ZwClose(file);
    if (!needed("remove: disposition", path, status)) return FALSE;
    status = goneStatus(path);
    return needed("remove: still there", path, status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS :
                  NT_SUCCESS(status) ? STATUS_OBJECT_NAME_COLLISION : status);
}

/* A new file of the given bytes, closed; the name's earlier file removed. */
static BOOLEAN makeFile(PCWSTR path, const char *bytes, ULONG length)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    NTSTATUS status;
    if (!removeFile(path)) return FALSE;
    status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, FILE_ATTRIBUTE_NORMAL, 0, FILE_CREATE,
                      FILE_SYNCHRONOUS_IO_NONALERT, &io);
    if (!needed("make", path, status)) return FALSE;
    at.QuadPart = 0;
    status = ZwWriteFile(file, NULL, NULL, NULL, &io, (PVOID)bytes, length, &at, NULL);
    if (NT_SUCCESS(status) && io.Information != length) status = STATUS_UNSUCCESSFUL;
    ZwClose(file);
    return needed("write", path, status);
}

static ULONG sizeOf(HANDLE file)
{
    IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION standard;
    if (!NT_SUCCESS(ZwQueryInformationFile(file, &io, &standard, sizeof(standard), FileStandardInformation))) return ANY;
    return standard.EndOfFile.LowPart;
}

static ULONG sizeOfPath(PCWSTR path)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    ULONG size;
    if (!NT_SUCCESS(openFile(&file, path, GENERIC_READ, 0, SHARE_ALL, FILE_OPEN, 0, &io))) return ANY;
    size = sizeOf(file);
    ZwClose(file);
    return size;
}

static ULONG attributesOf(PCWSTR path)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    FILE_BASIC_INFORMATION basic;
    ULONG attributes = ANY;
    if (!NT_SUCCESS(openFile(&file, path, FILE_READ_ATTRIBUTES, 0, SHARE_ALL, FILE_OPEN, 0, &io))) return ANY;
    if (NT_SUCCESS(ZwQueryInformationFile(file, &io, &basic, sizeof(basic), FileBasicInformation))) attributes = basic.FileAttributes;
    ZwClose(file);
    return attributes;
}

/* 1 the file is hidden, 0 it is not, ANY its attributes were not read. */
static ULONG hiddenAt(PCWSTR path)
{
    ULONG attributes = attributesOf(path);
    return attributes == ANY ? ANY : (ULONG)((attributes & FILE_ATTRIBUTE_HIDDEN) != 0);
}

/* The position the file object keeps, for a handle that may not ask it. */
static ULONG positionOf(HANDLE handle)
{
    PFILE_OBJECT object;
    ULONG position;
    if (!NT_SUCCESS(ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, (PVOID *)&object, NULL))) return ANY;
    position = object->CurrentByteOffset.LowPart;
    ObDereferenceObject(object);
    return position;
}

static VOID supersede(VOID)
{
    static const WCHAR path[] = ROOT L"WWXOSUP.TXT", missing[] = ROOT L"WWXOSUPN.TXT";
    HANDLE file, other;
    IO_STATUS_BLOCK io;
    NTSTATUS status;
    if (makeFile(path, "old data", 8)) {
        status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE, FILE_ATTRIBUTE_NORMAL, 0, FILE_SUPERSEDE, 0, &io);
        report("supersede existing status", status, STATUS_SUCCESS, STATUS_SUCCESS);
        report("supersede existing information", (ULONG)io.Information, FILE_SUPERSEDED, FILE_SUPERSEDED);
        if (NT_SUCCESS(status)) { report("supersede existing size", sizeOf(file), 0, 0); ZwClose(file); }
    }
    if (removeFile(missing)) {
        status = openFile(&file, missing, GENERIC_READ | GENERIC_WRITE, FILE_ATTRIBUTE_NORMAL, 0, FILE_SUPERSEDE, 0, &io);
        report("supersede missing status", status, STATUS_SUCCESS, STATUS_SUCCESS);
        report("supersede missing information", (ULONG)io.Information, FILE_CREATED, FILE_CREATED);
        if (NT_SUCCESS(status)) ZwClose(file);
    }
    /* Deliberate limits: no write access; attributes of a replaced file. */
    if (makeFile(path, "old data", 8)) {
        status = openFile(&file, path, GENERIC_READ, FILE_ATTRIBUTE_NORMAL, 0, FILE_SUPERSEDE, 0, &io);
        report("limit: supersede without write access", status, STATUS_ACCESS_DENIED, STATUS_SUCCESS);
        if (NT_SUCCESS(status)) ZwClose(file);
    }
    if (makeFile(path, "old data", 8)) {
        status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE, FILE_ATTRIBUTE_HIDDEN, 0, FILE_SUPERSEDE, 0, &io);
        report("supersede asking hidden", status, STATUS_SUCCESS, STATUS_SUCCESS);
        if (NT_SUCCESS(status)) ZwClose(file);
        report("limit: attributes after a replace (hidden asked)", attributesOf(path), ANY, ANY);
    }
    /* A sharer that denies writing; the same supersede once it is closed. */
    if (makeFile(path, "old data", 8)) {
        status = openFile(&file, path, GENERIC_READ, 0, FILE_SHARE_READ, FILE_OPEN, 0, &io);
        if (needed("the sharer denying writes", path, status)) {
            status = openFile(&other, path, GENERIC_READ | GENERIC_WRITE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SUPERSEDE, 0, &io);
            report("supersede against a sharer denying writes", status, STATUS_SHARING_VIOLATION, STATUS_SHARING_VIOLATION);
            if (NT_SUCCESS(status)) ZwClose(other);
            report("the file after the refused supersede: size", sizeOf(file), 8, 8);
            ZwClose(file);
            status = openFile(&other, path, GENERIC_READ | GENERIC_WRITE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SUPERSEDE, 0, &io);
            report("the same supersede after the sharer's close", status, STATUS_SUCCESS, STATUS_SUCCESS);
            if (NT_SUCCESS(status)) ZwClose(other);
        }
    }
}

static VOID deleteOnClose(VOID)
{
    static const WCHAR path[] = ROOT L"WWXODOC.TXT";
    HANDLE file;
    IO_STATUS_BLOCK io;
    NTSTATUS status;
    FILE_DISPOSITION_INFORMATION disposition;
    if (!makeFile(path, "temp", 4)) return;
    status = openFile(&file, path, GENERIC_READ, 0, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE, &io);
    report("delete on close without DELETE", status, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER);
    if (NT_SUCCESS(status)) ZwClose(file);
    report("the file before the delete on close", lookup(path), STATUS_SUCCESS, STATUS_SUCCESS);
    status = openFile(&file, path, GENERIC_READ | DELETE, 0, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE, &io);
    report("delete on close open", status, STATUS_SUCCESS, STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) return;
    disposition.DeleteFile = FALSE;
    status = ZwSetInformationFile(file, &io, &disposition, sizeof(disposition), FileDispositionInformation);
    report("delete on close: disposition of FALSE", status, STATUS_SUCCESS, STATUS_SUCCESS);
    ZwClose(file);
    report("delete on close: the name after the close", goneStatus(path), STATUS_OBJECT_NAME_NOT_FOUND, STATUS_OBJECT_NAME_NOT_FOUND);
}

static VOID uncached(VOID)
{
    static const WCHAR path[] = ROOT L"WWXOUNC.TXT";
    static ULONG data[256], back[256];      /* aligned for NT's AlignmentRequirement */
    HANDLE file, cached;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    NTSTATUS status;
    ULONG k, same;
    for (k = 0; k < 256; ++k) data[k] = 0x57580186 + k * 0x01010101;
    if (!removeFile(path)) return;
    status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_CREATE,
                      FILE_NO_INTERMEDIATE_BUFFERING | FILE_SYNCHRONOUS_IO_NONALERT, &io);
    report("uncached open", status, STATUS_SUCCESS, STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) return;
    at.QuadPart = 0;
    status = ZwWriteFile(file, NULL, NULL, NULL, &io, data, 100, &at, NULL);
    report("uncached write of 100 bytes", status, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER);
    status = ZwWriteFile(file, NULL, NULL, NULL, &io, data, 512, &at, NULL);
    report("uncached write of 512 bytes", status, STATUS_SUCCESS, STATUS_SUCCESS);
    report("uncached write of 512 bytes: moved", (ULONG)io.Information, 512, 512);
    at.QuadPart = 100;
    status = ZwReadFile(file, NULL, NULL, NULL, &io, back, 512, &at, NULL);
    report("uncached read at 100", status, STATUS_INVALID_PARAMETER, STATUS_INVALID_PARAMETER);
    /* A cached handle beside it, sharing what the uncached one holds. */
    status = openFile(&cached, path, GENERIC_READ | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, &io);
    report("cached open beside the uncached handle", status, STATUS_SUCCESS, STATUS_SUCCESS);
    if (NT_SUCCESS(status)) {
        RtlZeroMemory(back, sizeof(back));
        at.QuadPart = 0;
        status = ZwReadFile(cached, NULL, NULL, NULL, &io, back, 512, &at, NULL);
        report("cached read of the uncached write", status, STATUS_SUCCESS, STATUS_SUCCESS);
        report("cached read: bytes", (ULONG)io.Information, 512, 512);
        for (k = 0, same = 0; k < 128; ++k) if (back[k] == data[k]) same += 4;
        report("cached read: bytes that match", same, 512, 512);
        ZwClose(cached);
    }
    ZwClose(file);
}

static VOID zeroLength(VOID)
{
    static const WCHAR path[] = ROOT L"WWXOZERO.TXT";
    HANDLE file;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    NTSTATUS status;
    char byte = 'x';
    if (!makeFile(path, "hello", 5)) return;
    status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, &io);
    if (needed("zero-length: open", path, status)) {
        at.QuadPart = 2;
        report("zero-length write at 2", ZwWriteFile(file, NULL, NULL, NULL, &io, &byte, 0, &at, NULL), STATUS_SUCCESS, STATUS_SUCCESS);
        report("zero-length write at 2: position", positionOf(file), 2, 2);
        at.QuadPart = 100;
        report("zero-length write past the end", ZwWriteFile(file, NULL, NULL, NULL, &io, &byte, 0, &at, NULL), STATUS_SUCCESS, STATUS_SUCCESS);
        report("zero-length write past the end: position", positionOf(file), 100, 100);
        at.HighPart = -1;
        at.LowPart = FILE_WRITE_TO_END_OF_FILE;
        report("zero-length write at the end", ZwWriteFile(file, NULL, NULL, NULL, &io, &byte, 0, &at, NULL), STATUS_SUCCESS, STATUS_SUCCESS);
        report("zero-length write at the end: position", positionOf(file), 5, 5);
        report("zero-length writes: size", sizeOf(file), 5, 5);
        ZwClose(file);
    }
    status = openFile(&file, path, FILE_APPEND_DATA | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_SYNCHRONOUS_IO_NONALERT, &io);
    if (needed("zero-length: append-only open", path, status)) {
        at.QuadPart = 0;
        report("zero-length write, append only", ZwWriteFile(file, NULL, NULL, NULL, &io, &byte, 0, &at, NULL), STATUS_SUCCESS, STATUS_SUCCESS);
        report("zero-length write, append only: position", positionOf(file), 5, 5);
        ZwClose(file);
    }
    report("zero-length writes: size after", sizeOfPath(path), 5, 5);
    /* The uncached offsets' rule on a write of no bytes, the size 5 not a
     * whole sector: a stated answer of record 0186, section 4.6; NT's read. */
    status = openFile(&file, path, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_NO_INTERMEDIATE_BUFFERING | FILE_SYNCHRONOUS_IO_NONALERT, &io);
    if (needed("zero-length: uncached open", path, status)) {
        at.HighPart = -1;
        at.LowPart = FILE_WRITE_TO_END_OF_FILE;
        report("uncached zero-length write at an unaligned end", ZwWriteFile(file, NULL, NULL, NULL, &io, &byte, 0, &at, NULL),
               STATUS_INVALID_PARAMETER, ANY);
        report("uncached zero-length write at an unaligned end: position", positionOf(file), 0, ANY);
        ZwClose(file);
    }
}

/* SYSTEM under the Windows folder: there on Windows 95 and on NT, whatever
 * the folder's name. A name asked in it is answered "path not found" when
 * the folder is missing, "name not found" when only the name is. */
static VOID directories(VOID)
{
    static const WCHAR folder[] = L"\\SystemRoot\\SYSTEM", inside[] = L"\\SystemRoot\\SYSTEM\\WWXONONE.TXT";
    HANDLE file;
    IO_STATUS_BLOCK io;
    NTSTATUS status = lookup(inside);
    report("the folder of the directory cases", status, STATUS_OBJECT_NAME_NOT_FOUND, STATUS_OBJECT_NAME_NOT_FOUND);
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) return;
    status = openFile(&file, folder, FILE_READ_ATTRIBUTES | SYNCHRONIZE, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                      FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, &io);
    report("limit: directory open", status, STATUS_NOT_SUPPORTED, STATUS_SUCCESS);
    if (NT_SUCCESS(status)) ZwClose(file);
    status = openFile(&file, folder, GENERIC_READ, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_NON_DIRECTORY_FILE, &io);
    report("limit: non-directory open of a directory", status, ANY, STATUS_FILE_IS_A_DIRECTORY);
    if (NT_SUCCESS(status)) { ++failures; ZwClose(file); }
}

/* Reading 3 (question Q4): whether the path of a file held open can be given
 * to another file, and which file a set through the handle then reaches.
 * wwxpopt.bat works on these names; each outcome is a file of its own. */
static const WCHAR held[] = ROOT L"WWXOHELD.TXT", moved[] = ROOT L"WWXOMOVE.TXT";
static const WCHAR go[] = ROOT L"WWXOGO.TXT", released[] = ROOT L"WWXOREL.TXT";
static const WCHAR refusedFlag[] = ROOT L"WWXOREN0.TXT", madeFlag[] = ROOT L"WWXOREN1.TXT";
static const WCHAR noReplacement[] = ROOT L"WWXOREP0.TXT", replacement[] = ROOT L"WWXOREP1.TXT";
static const WCHAR flag[] = ROOT L"WWXOFLAG.TXT", controlFlag[] = ROOT L"WWXOCTF.TXT";
static const WCHAR controlRefused[] = ROOT L"WWXOCTL0.TXT", controlMade[] = ROOT L"WWXOCTL1.TXT";

static BOOLEAN there(PCWSTR path) { return (BOOLEAN)NT_SUCCESS(lookup(path)); }
static BOOLEAN absent(PCWSTR path) { return (BOOLEAN)(lookup(path) == STATUS_OBJECT_NAME_NOT_FOUND); }

static BOOLEAN waitFor(const char *what, PCWSTR path, ULONG seconds)
{
    ULONG i;
    for (i = 0; i < seconds; ++i) {
        if (there(path)) return TRUE;
        second();
    }
    return needed(what, path, STATUS_IO_TIMEOUT);
}

/* The reading while the file is held: 1 the rename was made, a replacement
 * put in its place and the set reached the held file under its new name, 2
 * the same and the set reached the replacement, 0 the rename was refused and nothing changed, -1 no
 * reading (counted). The batch's word is held against the names themselves. */
static int rebindingHeld(HANDLE file)
{
    IO_STATUS_BLOCK io;
    FILE_BASIC_INFORMATION basic;
    NTSTATUS status;
    BOOLEAN made, refused;
    ULONG atOld, atNew, before;
    if (!waitFor("reading 3: no answer of wwxpopt.bat", flag, 180)) return -1;
    /* One marker there and the other surely not: an open that fails for
     * another reason proves neither. */
    made = (BOOLEAN)(there(madeFlag) && absent(refusedFlag));
    refused = (BOOLEAN)(there(refusedFlag) && absent(madeFlag));
    DbgPrint("WWXPOPT: reading 3: rename made %u refused %u, replacement made %u not made %u\r\n", made, refused,
             there(replacement), there(noReplacement));
    if (made == refused ||
        (refused && (sizeOfPath(held) != 8 || !absent(moved) || !absent(replacement) || !absent(noReplacement))) ||
        (made && (sizeOfPath(moved) != 8 || sizeOfPath(held) != 13 || !there(replacement) || !absent(noReplacement)))) {
        ++failures;
        DbgPrint("WWXPOPT: reading 3: the outcomes and the names disagree: size at the old name %08lx, at the new %08lx\r\n",
                 sizeOfPath(held), sizeOfPath(moved));
        return -1;
    }
    before = attributesOf(held);
    if (before == ANY) { needed("reading 3: attributes before the set", held, STATUS_UNSUCCESSFUL); return -1; }
    RtlZeroMemory(&basic, sizeof(basic));
    basic.FileAttributes = FILE_ATTRIBUTE_HIDDEN;
    status = ZwSetInformationFile(file, &io, &basic, sizeof(basic), FileBasicInformation);
    /* A Windows 95 may refuse the attributes of a file that is open; made or
     * refused, which file it reached is judged below. */
    report("reading 3: set through the held handle", status, ANY, STATUS_SUCCESS);
    if (refused && status == STATUS_ACCESS_DENIED) {
        /* Neither a rename nor the set: no other file can be reached. What a
         * time alone gives is logged. */
        report("reading 3: attributes changed by the refused set", attributesOf(held) != before, 0, 0);
        RtlZeroMemory(&basic, sizeof(basic));
        KeQuerySystemTime(&basic.LastWriteTime);
        report("reading 3: a time set through the held handle",
               ZwSetInformationFile(file, &io, &basic, sizeof(basic), FileBasicInformation), ANY, STATUS_SUCCESS);
        return 0;
    }
    if (!NT_SUCCESS(status)) { ++failures; return -1; }
    atOld = hiddenAt(held);
    atNew = made ? hiddenAt(moved) : 0;
    report("reading 3: hidden at the old name", atOld, ANY, ANY);
    report("reading 3: hidden at the new name", atNew, ANY, ANY);
    /* Exactly one file has the set, and both were read. */
    if (atOld > 1 || atNew > 1 || atOld + atNew != 1) {
        ++failures;
        DbgPrint("WWXPOPT: reading 3: which file the set reached is not known\r\n");
        return -1;
    }
    if (refused) {
        /* Shown again: a command prompt's rename does not see a hidden file. */
        basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        if (!needed("reading 3: attributes put back", held,
                    ZwSetInformationFile(file, &io, &basic, sizeof(basic), FileBasicInformation))) return -1;
    }
    return !made ? 0 : atNew ? 1 : 2;
}

/* -1 when any step failed. */
static int rebindingRead(VOID)
{
    static const PCWSTR names[] = { go, released, flag, controlFlag, refusedFlag, madeFlag, noReplacement, replacement,
                                    controlRefused, controlMade, moved };
    HANDLE file, again;
    IO_STATUS_BLOCK io;
    ULONG i, before = failures;
    NTSTATUS status;
    int result;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) if (!removeFile(names[i])) return -1;
    if (!makeFile(held, "original", 8)) return -1;
    status = openFile(&file, held, GENERIC_READ | GENERIC_WRITE, 0, SHARE_ALL, FILE_OPEN, 0, &io);
    if (!needed("reading 3: hold", held, status)) return -1;
    if (!makeFile(go, "go", 2)) { ZwClose(file); return -1; }
    DbgPrint("WWXPOPT: holding C:\\WWXOHELD.TXT; run wwxpopt.bat\r\n");
    result = rebindingHeld(file);
    /* Before the close: no batch may start on a released file. */
    status = removeFile(go) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    ZwClose(file);
    if (!NT_SUCCESS(status)) return -1;
    /* The close done: an open that shares nothing is let in. */
    status = openFile(&again, result > 0 ? moved : held, GENERIC_READ | GENERIC_WRITE, 0, 0, FILE_OPEN, 0, &io);
    if (needed("reading 3: the released file opened alone", held, status)) ZwClose(again);
    else result = -1;
    /* The positive control: the rename refused while the file was held is
     * made once it is not, so the hold is what refused it. */
    if (result == 0 && !makeFile(released, "released", 8)) result = -1;
    if (result == 0) {
        DbgPrint("WWXPOPT: released; run wwxpopt.bat control\r\n");
        if (!waitFor("reading 3: no answer to the control", controlFlag, 180)) result = -1;
        else {
            report("reading 3: control: the rename after the release", there(controlMade) && absent(controlRefused), 1, 1);
            report("reading 3: control: size at the new name", sizeOfPath(moved), 8, 8);
            report("reading 3: control: the old name", lookup(held), STATUS_OBJECT_NAME_NOT_FOUND, STATUS_OBJECT_NAME_NOT_FOUND);
        }
    }
    return failures != before ? -1 : result;
}

static VOID rebinding(VOID)
{
    int result = rebindingRead();
    /* NT lets the open file be renamed, and the set reaches it; on Windows
     * 95 each outcome is an answer to Q4. */
    if (result >= 0) report("reading 3: outcome", (ULONG)result, ANY, 1);
    DbgPrint("WWXPOPT: reading 3 result: %s\r\n",
             result == 0 ? "the rename of the open file is refused, and made after its release" :
             result == 1 ? "the open file's path was given to another file, the set reached the open file" :
             result == 2 ? "the open file's path was given to another file, the set reached that other file" : "NO READING");
}

static VOID NTAPI run(PVOID context)
{
    (void)context;
    DbgPrint("WWXPOPT: thread started\r\n");
    supersede();
    deleteOnClose();
    uncached();
    zeroLength();
    directories();
    rebinding();
    DbgPrint("WWXPOPT: failures=%lu limits95=%lu limitsNt=%lu\r\n", failures, limits95, limitsNt);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE thread;
    PDEVICE_OBJECT keeper;
    NTSTATUS status;
    (void)registry;
    /* File calls on Windows 95 are made in a WINWDM thread, not in
     * DriverEntry; a device keeps the image resident (as WWXPFIL). */
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &keeper);
    if (!NT_SUCCESS(status)) { DbgPrint("WWXPOPT: device %08lx\r\nWWXPOPT: failures=1\r\n", status); return status; }
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, run, NULL);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(keeper);
        DbgPrint("WWXPOPT: thread %08lx\r\nWWXPOPT: failures=1\r\n", status);
        return status;
    }
    ZwClose(thread);
    return STATUS_SUCCESS;
}
