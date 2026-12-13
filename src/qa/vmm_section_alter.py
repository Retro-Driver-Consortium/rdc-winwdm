"""Verify that the owned section tests reject altered lifetime and view rules.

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
    print("vmm_section_alter: view namespace, zero view size and section retirement checked")


if __name__ == "__main__":
    main()
