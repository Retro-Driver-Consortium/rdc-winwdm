"""Verify that section tests reject altered lifetime, view and virtual memory rules.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))

from wdxp_step1_alter import SRC, check


def main():
    test = "vmm_section_test.c"
    flags = ["-DWK_HOST_TEST", "-DWK_PE_HOST_TEST",
             "-I" + str(SRC / "qa/vmm_mem_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        view = "vxd_section.c"
        view_helpers = ("kernel/vxd_imagesection.c",)
        check(directory, "section view control", view, None, None, test, flags,
              helpers=view_helpers)
        check(directory, "cross-namespace unmap", view,
              "if ((*link)->Session == session && offset < (*link)->Count * SECTION_PAGE)",
              "if (session != (*link)->Session && offset < (*link)->Count * SECTION_PAGE)",
              test, flags, helpers=view_helpers,
              failure="unmapSystem(session) == STATUS_NOT_MAPPED_VIEW")
        check(directory, "reject zero-sized views", view,
              "if (*bytes > section->Count * SECTION_PAGE)",
              "if (!*bytes || *bytes > section->Count * SECTION_PAGE)",
              test, flags, helpers=view_helpers,
              failure="mapSession(object, &session, &bytes) == STATUS_SUCCESS")
        check(directory, "accept relock after retirement", "vxd_imagesection.c",
              "found = !image->Retiring && retain(image, section);",
              "found = retain(image, section);", test, flags,
              helpers=("kernel/vxd_section.c",), failure="debugCount == debug + 2")
        check(directory, "release retiring image in the unlocker", "vxd_imagesection.c",
              "WvExQueueWorkItem(&release->Release, DelayedWorkQueue);",
              "releaseImage(release);", test, flags,
              helpers=("kernel/vxd_section.c",), failure="!releasedImage && pendingImageRelease")
        check(directory, "missing virtual memory export", view,
              '"ZwAllocateVirtualMemory"', '"ZwAllocateVirtualMemoryAltered"',
              test, flags, helpers=view_helpers, failure="allocate && release")
        check(directory, "decommit leaves nonzero pages", view,
              "*word++ = 0;", "*word++ = 0xff;", test, flags, helpers=view_helpers,
              failure="allBytesEqual(region + 4096, 8192, 0)")
        check(directory, "decommit clears all remaining pages under one mask", view,
              "SIZE_T count = SECTION_PAGE / sizeof(*word);",
              "SIZE_T count = remaining / sizeof(*word);", test, flags, helpers=view_helpers,
              failure="decommitRestores >= 3 ? 0 : 0xa5")
        check(directory, "decommit clears pages after release", view,
              "if (!link || (ULONG_PTR)*link != regionAddress || (*link)->Generation != generation) {",
              "if (!remaining && (!link || (ULONG_PTR)*link != regionAddress || (*link)->Generation != generation)) {",
              test, flags, helpers=view_helpers,
              failure="allBytesEqual(region + 8192, 4096, 0xa5)")
        check(directory, "release leaks region pages", view,
              "WkPlatFreePages(region->Handle);", "(void)region->Handle;", test, flags,
              helpers=view_helpers, failure="livePages == 1 && liveBlocks == 1")
        check(directory, "release refuses a whole region by size", view,
              "*bytes > whole || *bytes <= whole - SECTION_PAGE",
              "*bytes != 0 || *bytes <= whole - SECTION_PAGE",
              test, flags, helpers=view_helpers, failure="== cases[i].status")
        check(directory, "release allows a partial region", view,
              "*bytes > whole || *bytes <= whole - SECTION_PAGE", "*bytes > whole",
              test, flags, helpers=view_helpers, failure="== cases[i].status")
        check(directory, "free uses the wrong status for an unallocated address", view,
              "status = STATUS_MEMORY_NOT_ALLOCATED;", "status = STATUS_UNABLE_TO_FREE_VM;",
              test, flags, helpers=view_helpers,
              failure="MEM_DECOMMIT) == STATUS_MEMORY_NOT_ALLOCATED")
        check(directory, "decommit ignores the region generation", view,
              "(*link)->Generation != generation", "((void)generation, FALSE)",
              test, flags, helpers=view_helpers,
              failure="allBytesEqual(replacement, 8192, 0x5a)")
        check(directory, "commit accepts PAGE_NOACCESS", view,
              "!(protect == VM_NOACCESS && !(allocationType & VM_COMMIT))",
              "protect != VM_NOACCESS", test, flags, helpers=view_helpers,
              failure="MEM_COMMIT, PAGE_NOACCESS) == STATUS_INVALID_PAGE_PROTECTION")
    print("vmm_section_alter: section views, retirement and virtual memory checked")


if __name__ == "__main__":
    main()
