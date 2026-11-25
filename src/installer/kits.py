"""kits.py - where the build scripts look for a kit when neither an option nor
its environment variable gives one: the repository's tools folder.

    tools_kit(names, probe)   the first tools/<name> that holds the file probe
                              (a path with '/'), else None
    tools_file(rel)           tools/<rel> when that file exists, else None

build_msvc.py takes MSVC 6.0 from tools/MSVC600 or tools/msvc6, the Windows 2000
DDK from tools/ntddk, the NT 4.0 DDK's ddk folder from tools/nt4ddk, NASM from
tools/nasm/nasm.exe and JWlink from tools/jwlink/jwlink.exe; build_gui.py takes
Open Watcom 2 from tools/watcom. A folder there may be a link. An option or a
set variable wins. scripts/check-kits.py holds every script to this.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.join(ROOT, 'tools')


def tools_kit(names, probe):
    for n in names:
        d = os.path.join(TOOLS, n)
        if os.path.isfile(os.path.join(d, *probe.split('/'))):
            return d
    return None


def tools_file(rel):
    p = os.path.join(TOOLS, *rel.split('/'))
    return p if os.path.isfile(p) else None
