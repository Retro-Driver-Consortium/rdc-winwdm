"""Check that the file host test catches its named faults: the EOF bound of
design record 0072 and the file-open options of record 0186.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import tempfile
from pathlib import Path

from wdxp_step1_alter import SRC, check

TEST = "vmm_file_test.c"
HELPERS = ("kernel/vxd_hio.c", "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")
SCHED_HELPERS = ("kernel/vxd_hio.c", "kernel/vxd_obj.c", "kernel/vxd_file.c", "host/hmathc.c")
OBJ_HELPERS = ("kernel/vxd_hio.c", "kernel/vxd_sched.c", "kernel/vxd_file.c", "host/hmathc.c")

# Record 0186: (case, source, old, new, the check that must fail).
CASES = (
    ("a registry call in an event's pass made in the pass", "vxd_file.c",
     "return WkSchedInEventPass() && !WkPnpShutdownBegun()", "return 0 && WkSchedInEventPass() && !WkPnpShutdownBegun()",
     "!jobDone && eventProbes == 0"),
    ("a registry call given to the worker after shutdown begins", "vxd_file.c",
     "return WkSchedInEventPass() && !WkPnpShutdownBegun()", "return WkSchedInEventPass()",
     "jobDone && eventProbes == 1 && eventRefused == 2"),
    ("a caller's pass taken for an event's", "vxd_file.c",
     "return WkSchedInEventPass() && !WkPnpShutdownBegun()", "return !WkPnpShutdownBegun()",
     "eventProbes == 0 && eventRefused == 1"),
    ("a foreign thread in an event's pass taken for the hosted one", "vxd_sched.c",
     "return inPass && eventPass && dispatcherThread() != NULL;", "return inPass && eventPass && current != NULL;",
     "!WkSchedInEventPass()"),
    ("a call given to the worker with a floating-point pair open", "vxd_sched.c",
     "dispatcherThread() != NULL && !WkFpuDepth && !dpcBarrier;", "dispatcherThread() != NULL && !dpcBarrier;",
     "jobDone"),
    ("a foreign thread waits for the worker", "vxd_file.c",
     "WkIrql != PASSIVE_LEVEL || !WkSchedCallerHosted()) return FALSE;", "WkIrql != PASSIVE_LEVEL || !WkSchedInThread()) return FALSE;",
     "a foreign thread waits for the worker"),
    ("a caller's drain loses what follows a file request", "vxd_file.c",
     "if (before) before->Next = request->Next;", "if (before) before->Next = NULL;",
     "eventProbes == probes + 2"),
    ("a caller above PASSIVE_LEVEL makes the calls that wait", "vxd_sched.c",
     "if (!eventPass && WkSchedCallerServe && old == PASSIVE_LEVEL)", "if (!eventPass && WkSchedCallerServe)",
     "eventProbes == probes"),
    ("a caller inside a floating-point pair makes the calls that wait", "vxd_sched.c",
     "    if (WkFpuDepth) {\n        ++WkFpuPassRefusals;",
     "    if (WkFpuDepth) {\n        if (WkSchedCallerServe) WkSchedCallerServe();\n        ++WkFpuPassRefusals;",
     "eventProbes == probes"),
    ("Kernel32_Shutdown leaves the calls that wait", "vxd_file.c",
     "!WK_FPU_OPEN() && !WkSchedInPass()) serveNative();", "!WK_FPU_OPEN() && !WkSchedInPass() && 0) serveNative();",
     "eventProbes == probes + 1"),
    ("a call given to the worker after Kernel32_Shutdown", "vxd_file.c",
     "workerState != WORKER_RUNNING || nativeClosed ||", "workerState != WORKER_RUNNING ||",
     "eventRefused == refused + 1"),
    ("supersede answers FILE_OVERWRITTEN", "vxd_file.c",
     "case FILE_SUPERSEDE: return (taken & 0xFFFF) == ACTION_CREATED ? FILE_CREATED : FILE_SUPERSEDED;",
     "case FILE_SUPERSEDE: return (taken & 0xFFFF) == ACTION_CREATED ? FILE_CREATED : FILE_OVERWRITTEN;",
     "iosb.Information == FILE_SUPERSEDED"),
    ("supersede without its write rule", "vxd_file.c",
     "disposition == FILE_SUPERSEDE) &&", "disposition == 99) &&",
     "FILE_SUPERSEDE, 0, &iosb) == STATUS_ACCESS_DENIED"),
    ("a reserved slot found by a lookup of any kind", "vxd_obj.c",
     "entry->Kind && entry->Kind != WK_HANDLE_RESERVED && (!kind", "entry->Kind && (!kind",
     "!WkHandleLookup(r, 0, &value)"),
    ("a reserved slot freed by ZwClose", "vxd_obj.c",
     "if (!entry->Kind || entry->Kind == WK_HANDLE_RESERVED) {", "if (!entry->Kind) {",
     "zwClose(r) == STATUS_INVALID_HANDLE"),
    ("delete on close not carried to the close", "vxd_file.c",
     "close->Delete = file->File.DeletePending || file->DeleteOnClose;",
     "close->Delete = file->File.DeletePending;",
     "deletedFiles == deleted0 + 1"),
    ("a disposition of FALSE cancels delete on close", "vxd_file.c",
     "file->File.DeletePending = ((FILE_DISPOSITION_INFORMATION *)information)->DeleteFile;",
     "file->DeleteOnClose = file->File.DeletePending = ((FILE_DISPOSITION_INFORMATION *)information)->DeleteFile;",
     "deletedFiles == deleted0 + 1"),
    ("R0_NO_CACHE not put in DH", "vxd_file.c",
     "if (options & FILE_NO_INTERMEDIATE_BUFFERING) registers->Edx |= R0_NO_CACHE;",
     "if (options & 0) registers->Edx |= R0_NO_CACHE;",
     "(lastAction & 0xFF00) == 0x0100"),
    ("the sector rule on the length left out", "vxd_file.c",
     "if (length % sector) return STATUS_INVALID_PARAMETER;", "if (length % sector && 0) return STATUS_INVALID_PARAMETER;",
     "data, 100, &at, NULL) == STATUS_INVALID_PARAMETER"),
    ("the resolved current offset not checked", "vxd_file.c",
     "if (current) return file->File.CurrentByteOffset.QuadPart % sector ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;",
     "if (current) return STATUS_SUCCESS;",
     "data, 512, NULL, NULL) == STATUS_INVALID_PARAMETER"),
    ("an end write at an unaligned end not refused", "vxd_file.c",
     "else if (request->Sector && size.Eax % request->Sector) {", "else if (request->Sector && 0) {",
     "STATUS_INVALID_PARAMETER && files[f].Size == 700"),
    ("the create checks on the mapped access", "vxd_file.c",
     "!createOptionsValid(access, disposition, options)", "!createOptionsValid(g, disposition, options)",
     "GENERIC_ALL, 0, FILE_OPEN_IF, FILE_DELETE_ON_CLOSE"),
    ("a directory option with an overwrite allowed", "vxd_file.c",
     "if (disposition != FILE_CREATE && disposition != FILE_OPEN && disposition != FILE_OPEN_IF) return FALSE;",
     "if (disposition != FILE_CREATE && disposition != FILE_OPEN && disposition != FILE_OPEN_IF && 0) return FALSE;",
     "FILE_OVERWRITE_IF, FILE_DIRECTORY_FILE, &iosb) == STATUS_INVALID_PARAMETER"),
    ("a zero-length write passed to IFSMgr", "vxd_file.c",
     "if (write && !length) {", "if (write && !length && 0) {",
     "zeroCountWrites == zeros"),
    ("a zero-length end write leaves the position", "vxd_file.c",
     "            *at = registers.Eax;\n", "",
     "position.CurrentByteOffset.QuadPart == 5"),
    ("a removable drive given the sector rule", "vxd_file.c",
     "(dos.Eax & 0xFFFF) == 1)", "((dos.Eax & 0xFFFF) == 1 || !(dos.Eax & 0xFFFF)))",
     "spaceCalls == 0 && (lastAction & 0x0100)"),
    ("a hosted position set without the sector rule", "vxd_file.c",
     "WkFilePositionValid(position.QuadPart, file->File.Flags, sectorOf(file))",
     "WkFilePositionValid(position.QuadPart, file->File.Flags, file->System ? sectorOf(file) : 0)",
     "fileObjectOf(h)->CurrentByteOffset.QuadPart == 516"),
    ("a hosted uncached transfer without IRP_NOCACHE", "vxd_file.c",
     "if (file->File.Flags & FO_NO_INTERMEDIATE_BUFFERING) irp->Flags |= IRP_NOCACHE;",
     "if (file->File.Flags & 0) irp->Flags |= IRP_NOCACHE;",
     "(seenIrpFlags & IRP_NOCACHE)"),
    ("the drive free space refuses taken as an answer", "vxd_file.c",
     "(space.Eax & 0xFFFF) == DOS_NO_DRIVE || ", "",
     "== STATUS_UNSUCCESSFUL"),
    ("a sector of no bytes taken", "vxd_file.c",
     " || !(space.Ecx & 0xFFFF)", "",
     "== STATUS_UNSUCCESSFUL"),
    ("attributes set by path on any drive", "vxd_file.c",
     "request->Carry = !localFixedDrive(driveOf((const char *)(ULONG_PTR)request->Call.Esi));",
     "request->Carry = 0;",
     "sizeof(one), FileBasicInformation) == STATUS_NOT_SUPPORTED"),
    ("attributes set by path nowhere", "vxd_file.c",
     "request->Carry = !localFixedDrive(driveOf((const char *)(ULONG_PTR)request->Call.Esi));",
     "request->Carry = 1;",
     "sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && attributeCount == 4"),
    ("the refused attribute set logged every time", "vxd_file.c",
     "refusalLogged = TRUE;", "refusalLogged = FALSE;",
     "(strstr(lastLog, \"set only on a local hard disk\") != NULL) == (i == 0)"),
    ("a zero-length end write at an unaligned end accepted", "vxd_file.c",
     "if (sector && registers.Eax % sector) return STATUS_INVALID_PARAMETER;", "",
     "data, 0, &at, NULL) == STATUS_INVALID_PARAMETER && files[f].Size == 700"),
    ("a published slot cancelled", "vxd_obj.c",
     "if (entry && entry->Kind == WK_HANDLE_RESERVED) {\n        entry->Kind = 0;",
     "if (entry) {\n        entry->Kind = 0;",
     "WkHandleLookup(again, WK_HANDLE_OBJECT, &value) && value == (ULONG_PTR)body"),
)


def selftest():
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "include"), "-I" + str(SRC / "qa/vmm_file_host")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "system file read control", "vxd_file.c", None, None, TEST, flags, helpers=HELPERS)
        check(directory, "system file read skips size query", "vxd_file.c",
              "if (!write && length) {\n        /* Bound the request",
              "if (FALSE) {\n        /* Bound the request",
              TEST, flags, helpers=HELPERS,
              failure="calls == before + (cases[i].Moved ? 2 : 1) && readLength == cases[i].Moved")
        for case, source, old, new, failure in CASES:
            helpers = {"vxd_obj.c": OBJ_HELPERS, "vxd_sched.c": SCHED_HELPERS}.get(source, HELPERS)
            check(directory, case, source, old, new, TEST, flags, helpers=helpers, failure=failure)
    print("vmm_file_alter: skipped file size query and %d faults of records 0021 and 0186 caught" % len(CASES))


if __name__ == "__main__":
    selftest()
