#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compile and run the DESKTOP Setup policy with simulated system identities."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"

# Outcomes are the resolved version strings and packed values, plus the plan
# and selected component flags. None means .onInit rejected the request.
CASES = [
    ("WIN95", "", ("1.00", "5.1", "0x100", "0x501", "0|0|0|0")),
    ("WIN95R2", "/WDM=1.05 /WDM120 /NDISLEVEL=5.0 /NDIS",
     ("1.05", "5.0", "0x105", "0x500", "1|1|0|0")),
    ("WIN95", "/WDM=1.10", None),
    ("WIN95", "/WDM120 /WDM=1.20", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("NT4", "/WDM=1.05", ("1.05", "5.1", "0x105", "0x501", "0|0|0|0")),
    ("NT4SP3", "", ("1.10", "5.1", "0x110", "0x501", "0|0|0|0")),
    ("NT4SP3", "/WDM=1.20", None),
    ("NT4SP3", "/WDM=1.20 /WDM120", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("NT4", "/NDISLEVEL=5.0", None),
    ("NT4", "/NDIS /NDISLEVEL=5.0 /NDISLEVEL=5.1", None),
    ("NT4", "/WDM=1.30", None),
    ("NT4", "/WDM=6.0", None),
    ("NT4", "/WDM=", None),
    ("NT4", "/WDM=1.00 /WDM=1.30", None),
    ("WIN98", "", ("1.00", "", "0x100", "", "0|0|0|0")),
    ("WIN98", "/WDM=1.20", None),
    ("WIN98", "/NDIS /NDISLEVEL=5.0", None),
    ("WIN98", "/NDIS", None),
    ("WIN98", "/WPA", ("1.00", "", "0x100", "", "1|0|1|0")),
    ("WIN98", "/NDIS /WPA", None),
    ("WIN98SE", "", ("1.00", "5.0", "0x100", "0x500", "0|0|0|0")),
    ("WIN98SE", "/NDIS", ("1.00", "5.0", "0x100", "0x500", "1|1|0|0")),
    ("WIN98SE", "/WPA", ("1.00", "5.0", "0x100", "0x500", "1|0|1|0")),
    ("WIN98SE", "/NDISLEVEL=5.0", None),
    ("WIN98SE", "/NDIS /NDISLEVEL=5.1", None),
    ("WINME", "", ("1.05", "5.0", "0x105", "0x500", "0|0|0|0")),
    ("WINME", "/WPA", ("1.05", "5.0", "0x105", "0x500", "1|0|1|0")),
    ("WINME", "/WDM=1.20", None),
    ("WINME", "/NDISLEVEL=5.0", None),
    ("WIN2000", "/WDM=1.10 /NDISLEVEL=5.0", None),
    ("WIN2000", "/WPA", ("1.10", "5.0", "0x110", "0x500", "1|0|1|0")),
    ("WIN2000", "/WDM=1.20", ("1.20", "5.0", "0x120", "0x500", "1|0|0|1")),
    ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.0", ("1.10", "5.0", "0x110", "0x500", "1|1|0|0")),
    ("WIN2000", "/NDIS /NDISLEVEL=5.1", None),
]

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "DESKTOP policy test"
OutFile "plan.exe"
RequestExecutionLevel user
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!include "setup_levels.nsh"
!define WITH_NDIS
!define WITH_WPA
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
Var NativeAddon
Var Ndis51Service
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section /o "NDIS" SecNdis
SectionEnd
Section /o "WPA" SecWpa
SectionEnd
Section /o "WDM 1.20" SecWdm120
SectionEnd
Section
  Call PlanNativeAddon
  StrCpy $1 0
  StrCpy $2 0
  StrCpy $3 0
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $1 1
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecWpa}
    StrCpy $2 1
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecWdm120}
    StrCpy $3 1
  ${EndIf}
  FileOpen $0 "$EXEDIR\plan.txt" w
  FileWrite $0 "$Target|$NdisLevel|$WdmValue|$NdisValue|$NativeAddon|$1|$2|$3"
  FileClose $0
SectionEnd
'''


def function(source, name):
    match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", source, re.M | re.S)
    if match is None:
        raise RuntimeError("Missing DESKTOP function " + name)
    return match.group()


def policy_program():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    # Substitute the system probe. Avoid scanning live adapters, registry
    # entries and payload files during the test. Keep .onInit's policy calls.
    init = function(source, ".onInit")
    probe = "Call DetectLevelSystem"
    if probe not in init:
        raise RuntimeError("Missing DESKTOP system probe")
    program = PROGRAM + init.replace(probe, "Call TestSystem")
    program += '''
Function TestSystem
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTOS=" $LevelSystem
  !insertmacro LoadLevelPolicy
FunctionEnd

Function WpaDetect
FunctionEnd
'''
    for name in ("ConfigureLevelComponents", "ApplyLevelComponents",
                 "RefreshNdisAvailability", "PlanNativeAddon", "WpaOption"):
        program += function(source, name)
    return program + "!insertmacro LevelFunctions\n"


def on_windows(makensis):
    with tempfile.TemporaryDirectory(prefix="desktop-policy-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        for name in ("setup_levels.nsh", "setup_level_data.nsh"):
            shutil.copyfile(INSTALLER / name, scratch / name)
        (scratch / "plan.nsi").write_text(policy_program(), encoding="ascii")
        subprocess.run([makensis, "/V2", "plan.nsi"], cwd=scratch, env=environment, check=True)
        output = scratch / "plan.txt"
        for system, switches, expected in CASES:
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = output.read_text(encoding="ascii") if output.is_file() else None
            want = (2, None) if expected is None else (0, "|".join(expected))
            if (run.returncode, result) != want:
                raise RuntimeError(f"{system} {switches}: got {(run.returncode, result)}, expected {want}")
        print(f"DESKTOP Setup policy: {len(CASES)} runtime cases passed")


def main():
    if os.name == "nt":
        makensis = shutil.which(os.environ.get("MAKENSIS", "makensis"))
        if makensis:
            on_windows(makensis)
            return 0
    elif sys.platform == "linux":
        # Run the test with native Windows Python under WSL, so both NSIS
        # and the compiled policy program use ordinary Windows paths.
        python = shutil.which("python.exe")
        wslpath = shutil.which("wslpath")
        if python and wslpath and shutil.which("makensis.exe"):
            script = subprocess.check_output([wslpath, "-w", str(Path(__file__).resolve())], text=True).strip()
            return subprocess.run([python, "-B", script]).returncode
    print("DESKTOP Setup policy: skipped (requires Windows makensis and Windows execution)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
