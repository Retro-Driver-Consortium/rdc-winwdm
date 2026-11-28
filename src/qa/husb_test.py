# Host test of the USB transfer dispatch in husb.c.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


def transfer_source(text):
    # Compile the actual bridge code over the IRP and WINUSB model.
    sections = (
        ("#define UC_CALL", "typedef struct {\n    ULONG Kind, Number;"),
        ("static const WINUSB_DEV_IF *usbIf;", "static PFILE_OBJECT usbFile;"),
        ("/* The host's state of a WINUSB device", "static WH_USBDEV *usbHosted"),
        ("#define PIPE_TAG", "static USBD_PIPE_HANDLE pipeHandle"),
        ("static int pipeEndpoint", "static WH_DRIVER *driverOf"),
        ("static PVOID urbBuffer", "/* endpoint 0: wraps Control"),
        ("/* a bulk / interrupt transfer through Submit;", "/* The descriptor and status reads"),
    )
    return "\n".join(text[text.index(start):text.index(end, text.index(start))]
                     for start, end in sections)


def selftest():
    src = Path(__file__).resolve().parents[1]
    build = src / "build"
    build.mkdir(exist_ok=True)
    bridge = transfer_source((src / "host/husb.c").read_text(encoding="ascii"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        tmp = Path(tmp)
        (tmp / "husb_under_test.h").write_text(bridge, encoding="ascii")
        binary = tmp / "husb_test"
        subprocess.run([*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                        "-I", str(tmp), str(src / "qa/husb_test.c"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=60)


if __name__ == "__main__":
    selftest()
