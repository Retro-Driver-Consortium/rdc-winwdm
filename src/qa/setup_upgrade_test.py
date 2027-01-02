#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Explorer Setup upgrade cuts in a scratch directory and private HKCU keys.

Use --build DIR to compile a portable bundle, --run DIR to execute it on
a Windows test machine, or --compile-only to check compilation (the default).
"""

import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
PROGRAMS = {leaf: (f"new {leaf}\n" * 11).encode("ascii")
            for leaf in ("HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE", "INFO.EXE")}
UNINSTALLER = "UNINST.EXE"
# The driver files (and the programs beside them) an upgrade replaces, by the
# file's place in the kit, and the two of them HOSTCTL puts in the system's
# folder as well. NT 4.0's WINWDM.SYS comes in four levels.
DRIVERS = {
    "WINNT4": ("HOST/WDMHOST.SYS", "HOST/STREAM.SYS", "HOST/WAVETEST.EXE", "HOST/WDMWAVE.DLL", "NTSVC.EXE"),
    "WIN95": ("KS.SYS", "STREAM.SYS", "PORTCLS.SYS", "AUDIO/WDMWAV16.DRV"),
    "WIN98": (),
}
CLASS_DRIVERS = DRIVERS["WIN95"][:3]     # Those Windows 95 swaps at its next start.
WINMM_COPY = DRIVERS["WIN95"][3]
WINMM95 = r"Software\WdmKit\Winmm95"
SYSTEM_DRIVERS = ("WDMHOST.SYS", "STREAM.SYS")
# The names Setup takes beside them (record 0177, section 6.3), and what stands
# in the test programs for the WDMHOST.SYS of a released kit.
SYSTEM_STAGES = {"WDMHOST.SYS": "RDCWDMH.N16", "STREAM.SYS": "RDCSTRM.N16"}
SYSTEM_SIDE = "RDCWDMH.SYS"
RELEASED_HOST = b"a released host"
BASE_DRIVER = "WINWDM.SYS"
RECEIPT = "DESKTOP.VER"
# The public kits this Setup upgrades (record 0177, section 3), and its own version.
NEW_VERSION = re.search(r'(?m)^!define KIT_VERSION "([0-9.]+)"', (INSTALLER / "kit_version.nsh").read_text(encoding="ascii"))[1]
RELEASES = tuple(version for version in ("1.5", "1.6", "1.7", "1.8", "1.9", "1.10") if version != NEW_VERSION)
RECEIPT_ROWS = b"\r\nplaced\r\n1\r\nW=1.00\r\nP=pending\r\nP=placed\r\nW=1.10\r\n"
NEW_RECEIPT = NEW_VERSION.encode("ascii") + b"\r\nplaced\r\n1\r\nW=1.10\r\n"
VXD_NAMES = ("WINWDM.386", "WINWDMB.386")
LEVELS = ("100", "105", "110", "120")
NEW_VXDS = {level: (f"new Windows 95 image {level}\n" * 21).encode("ascii") for level in LEVELS}
NEW_BASE = {level: (f"new NT base driver {level}\n" * 17).encode("ascii") for level in LEVELS}


def new_driver(leaf):
    return (f"new driver {Path(leaf).name}\n" * 13).encode("ascii")


ARP = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
VXD = r"System\CurrentControlSet\Services\VxD\WDMKIT"
KITKEY = r"System\CurrentControlSet\Services\WdmKit"
KEY_PREFIX = r"Software\WinwdmUpgradeTest-"
LOG = "WINWDM-SETUP.LOG"
LOCK = "WinwdmUpgradeTest-Kit-Setup"
COMPILER = "makensis"
SUITE = "upgrade.exe"

STAGED, STAGE_FLUSHED, STAGE_COMPARED, NT_MOVE, RENAME_GAP, PUBLISHED, HELD_REMOVED = range(1, 8)
NT_RETRY_MOVED, NT_RETRY_FLUSHED = 8, 9
VXD_WHOLE = 10
VXD_POINTS = (STAGED, STAGE_FLUSHED, STAGE_COMPARED, VXD_WHOLE, *range(13, 17))
VXD_COMMIT = 14
PREFLIGHT, COMPONENTS = 17, 18
QUEUED = 19
SYSTEM_MADE, SYSTEM_PLACED = 35, 36
RECEIPT_WRITTEN, RECEIPT_FLUSHED, VERSION_READY, VERSION_WRITTEN, VERSION_FLUSHED = range(20, 25)

PROGRAM = r'''Unicode false
!pragma warning error 6000
SetCompressor zlib
SetDateSave off
Name "Explorer Setup upgrade test"
OutFile "@EXE@"
RequestExecutionLevel user
SilentInstall silent
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"
!include "setup_level_data.nsh"
!include "kit_version.nsh"
!define L95
!define LNT4
!define UPGRADE_TEST_STOP
!define UPGRADE_HROOT_HANDLE 0x80000001
!define UPGRADE95_HROOT HKCU
!define UPGRADE_HROOT HKCU
!define UPGRADE_PREFIX "@PREFIX@$TestId\"
!define UPGRADE_WINDOWS "$EXEDIR"
!define UPGRADE_SYSTEM "$EXEDIR\System"
!define ARP "@PREFIX@$TestId\@ARP@"
!define HOSTKEY "@PREFIX@$TestId\System\Host"
!define KITKEY "@PREFIX@$TestId\@KITKEY@"
!define WDMREPORTKEY "@PREFIX@$TestId\System\Wdm"
!define W120VXD "@PREFIX@$TestId\System\Wkw120"
!define W120SIDE "$EXEDIR\WINWDM\WKW120S.VXD"
!define VXD "@VXD@"
!define WINMM95 "@PREFIX@$TestId\@WINMM95@"
!define WINMM95_DRIVER "WDMWAV16.DRV"
!define WINMM95_OLD "WKWAVOLD.DRV"
!define WINMM95_PRESENTATIONS "${WINMM95}\Presentations"
!define KIT_DISPLAY_NAME "RDC WinWDM"
!define DESKTOP_RECEIPT "DESKTOP.VER"
@VARS@
@MACROS@
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."
!define REDIST_LOCK "@LOCK@"
!include "setup_redist.nsh"
!define WININIT_WAIT 300
!include "setup_wininit.nsh"
!insertmacro WininitCopyFunction ""
!insertmacro WininitCopyFunction "un."
!include "setup_upgrade.nsh"
!define CONVERTER_HERE "$EXEDIR\Media"
!include "setup_converter.nsh"
!include "setup_upgrade95.nsh"
@VXD_FUNCTION@
@FUNCTIONS@
Function .onInit
  ${GetParameters} $0
  ${GetOptions} $0 "/ID=" $TestId
  StrCmp $TestId "" 0 +3
    SetErrorLevel 2
    Abort
  ${GetOptions} $0 "/OS=" $LevelSystem
  ${GetOptions} $0 "/STOP=" $UpgradeTestStop
  ${GetOptions} $0 "/FILE=" $UpgradeTestFile
  ${GetOptions} $0 "/FAULT=" $UpgradeTestFault
  ${If} $LevelSystem != "WINNT4"
    StrCpy $UpgradeTest9x 1
    StrCpy $Wdm9x 1
  ${EndIf}
  !insertmacro RedistRead
  ReadEnvStr $1 "RDCWINWDM_REDIST"
  StrCmp $1 "" +3
    SetErrorLevel 97
    Abort
  ${GetParameters} $0
  ; These values normally come from the other Setup sections.
  StrCpy $Approximate ""
  StrCpy $KeptBaseRegistration ""
  StrCpy $Kmdf98Why ""
  StrCpy $NativeWdm ""
  StrCpy $UpgradeReceiptWdm ""
  StrCpy $Wdm120Placed ""
  StrCpy $Wdm600Machine ""
  StrCpy $Wdm95RegistrationStarted ""
  StrCpy $WdmNtAddon ""
  StrCpy $WdmValue 0x100
  StrCpy $DefaultWdm "1.00"
  StrCpy $INSTDIR "$EXEDIR\WINWDM"
FunctionEnd

Section "-Upgrade files"
  Call ReadMaintenance
  FileOpen $0 "$EXEDIR\mode.txt" w
  FileWrite $0 "$UpgradeFrom|$Maintenance|$RepairInstall"
  FileClose $0
  ${If} $UpgradeFrom == ""
  ${AndIf} $Maintenance != 1
    SetErrorLevel 2
    Abort
  ${EndIf}
  Call CheckWdm95Choice
@BASE@
  Call RefreshDesktopTools
  IfErrors maintenance_failed
  Call RefreshKitDrivers
  IfErrors maintenance_failed
  ; What the helper did with the last one, STREAM.SYS.
  FileOpen $0 "$EXEDIR\made.txt" w
  FileWrite $0 "$SystemMade"
  FileClose $0
  ${If} ${RebootFlag}
    FileOpen $0 "$EXEDIR\restart.txt" w
    FileClose $0
  ${EndIf}
  Return
  maintenance_failed:
    Call MaintenanceFailed
SectionEnd

Section "-Component result"
  !insertmacro UpgradePoint 18
  ${If} $UpgradeTestFault == "component"
    StrCpy $SetupComponentFailed 1
  ${EndIf}
SectionEnd

@VERSION@

Function un.onInit
  ${GetParameters} $0
  ${GetOptions} $0 "/ID=" $TestId
  ${GetOptions} $0 "/OS=" $LevelSystem
  ${If} $LevelSystem != "WINNT4"
    StrCpy $UpgradeTest9x 1
  ${EndIf}
FunctionEnd

; Of the uninstaller the part for the system's folder alone.
Section "Uninstall"
  SetErrorLevel 0
  !insertmacro RemoveHostStages ""
SectionEnd
'''


def block(source, start, end):
    match = re.search(r"^" + re.escape(start) + r"[ \t]*\n.*?^" + re.escape(end) + "$",
                      source, re.M | re.S)
    if match is None:
        raise ValueError(f"missing {start}")
    return match[0] + "\n"


def function(source, name):
    return block(source, "Function " + name, "FunctionEnd")


def macro(source, name):
    declaration, = re.findall(r"^!macro " + name + r"(?: [^\n]*)?$", source, re.M)
    return block(source, declaration, "!macroend")


def replace_one(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"expected one source match for {old!r}")
    return source.replace(old, new, 1)


def point(number):
    return f"  !insertmacro UpgradePoint {number}\n"


def isolated(source):
    return (source.replace("HKLM", "HKCU").replace("0x80000002", "0x80000001")
            .replace("$WINDIR", "$EXEDIR").replace("$TEMP", "$EXEDIR")
            .replace("$SYSDIR", "$EXEDIR\\System")
            .replace("${VXD}", "${UPGRADE95_KEY}")
            .replace("${IsWinNT4}", '$LevelSystem == "WINNT4"')
            .replace("${IsNT}", "$UpgradeTest9x != 1")
            .replace("../build/", "payload\\").replace("payload\\NT3/", "payload\\NT3\\")
            .replace("payload\\WIN95/", "payload\\WIN95\\"))


def removal_source(desktop, upgrade):
    uninstall = block(desktop, 'Section "Uninstall"', "SectionEnd")
    for leaf in VXD_NAMES:
        assert f'StrCmp $0 "$INSTDIR\\{leaf}"' in uninstall, leaf
        assert f'Delete /REBOOTOK "$INSTDIR\\{leaf}"' in uninstall, leaf
    for leaf in (*PROGRAMS, UNINSTALLER, RECEIPT, *VXD_NAMES):
        stages = macro(upgrade, "RemoveUpgradeStages")
        # Windows loads the two VxDs: what gives them up deletes them itself (DropVxd).
        assert (f'"$INSTDIR\\{Path(leaf).stem}"' in stages) != (leaf in VXD_NAMES), leaf
        assert leaf not in VXD_NAMES or f'"$INSTDIR\\{Path(leaf).stem}.N16"' in stages, leaf
    assert '!insertmacro RemoveUpgradeStages "/REBOOTOK"' in uninstall
    assert r'!insertmacro RemoveUpgradePair "/REBOOTOK" "$INSTDIR\HOST\HOSTCTL"' in uninstall
    for leaf in DRIVERS["WINNT4"][:4]:
        stem = Path(leaf).stem
        assert f'"$INSTDIR\\HOST\\{stem}"' in macro(upgrade, "RemoveHostStages"), leaf
    assert r'!insertmacro RemoveUpgradePair "" "$INSTDIR\AUDIO\WDMWAV16"' in uninstall
    for suffix in ("N16", "O15"):
        assert f'Delete ${{switches}} "${{stem}}.{suffix}"' in macro(upgrade, "RemoveUpgradePair")
    print("setup_upgrade_test: removal source checks passed")


def prepare_sources(desktop):
    macros = "".join(macro(desktop, name) for name in (
        "KitQueryDWORD", "KitQueryStr", "KitReadValue", "ReadInstalledLevel",
        "FlushSetupPath", "FlushSetupHandle", "FlushSetupVolume", "FlushHiveVolume", "FlushSetupKey",
        "CheckSetupValue9x", "FlushSetupDrive9x",
        "MatchWdm95Ceiling"))
    # A volume opens for an administrator only: the flush is taken as made, and
    # failed by the fault of that name.
    volume = macro(desktop, "FlushSetupVolume")
    macros = replace_one(macros, volume, "!macro FlushSetupVolume path failure\n"
                         "  !insertmacro UpgradeFault volume ${failure}\n!macroend\n")
    functions = "".join(function(desktop, name) for name in (
        "SystemHostOwned", "CheckSystemNames", "ReadMaintenance", "ReadInstallRecordState", "ReadDesktopReceipt", "SameFiles", "SameFilesByByte",
        "AppendSetupLog", "un.AppendSetupLog", "MaintenanceFailed", "RefreshDesktopTools", "RefreshKitDrivers",
        "CheckWdm95Choice", "ReadWdm95Ceiling", "CheckRegistry9x", "Recover98Supplement",
        "Supplement98Current", "Supplement98First", "Supplement98Step", "Supplement98Ours", "Report98Left", "PlaceVxd"))
    functions += macro(desktop, "Discard98SupplementFunction") + '!insertmacro Discard98SupplementFunction ""\n'
    # The flush of the drive is read in setup_supplement98_test.py; here it is taken as made.
    flush = block(desktop, "Function ${prefix}FlushDrive9x", "FunctionEnd")
    drive = replace_one(macro(desktop, "Drive9xFunctions"), flush,
                        "Function ${prefix}FlushDrive9x\n  Pop $R5\n  Push 1\nFunctionEnd\n")
    functions += drive + '!insertmacro Drive9xFunctions ""\n'
    winmm95 = (INSTALLER / "winmm95.nsh").read_text(encoding="ascii")
    for name in ("WINMM95_NEW", "WINMM95_PART"):
        line, = re.findall(r"(?m)^!define " + name + r" .+$", winmm95)
        functions += line + "\n"
    for name in ("Winmm95Same", "Winmm95Stamp", "Winmm95Named", "Winmm95Placed", "Winmm95Unqueue", "Winmm95Retire"):
        functions += macro(winmm95, name) + f'!insertmacro {name} ""\n'
    # Setup queues with Rename /REBOOTOK, which on the test machine would queue
    # for that machine's own start: the line is written here instead.
    functions += replace_one(function(winmm95, "Winmm95Replace"),
                             '  Rename /REBOOTOK "$INSTDIR\\${WINMM95_NEW}" "$SYSDIR\\${WINMM95_DRIVER}"\n',
                             '  WriteINIStr "$WINDIR\\WININIT.INI" "rename" "$0" "$1"\n')
    functions += function(winmm95, "Winmm95Withdraw")
    functions += function(winmm95, "Winmm95Refresh") + function(winmm95, "Winmm95Rollback")
    flush = macro(desktop, "RegistryFlushFunction").replace(
        '!insertmacro FlushSetupKey "', '!insertmacro FlushSetupKey "${UPGRADE_PREFIX}')
    functions += flush + '!insertmacro RegistryFlushFunction ""\n'
    receipt = function(desktop, "PublishDesktopReceipt")
    receipt = replace_one(receipt, '  !insertmacro FlushSetupPath "$UpgradeStage" failed\n',
                          point(RECEIPT_WRITTEN) +
                          '  !insertmacro UpgradeFault receipt-flush failed\n'
                          '  !insertmacro FlushSetupPath "$UpgradeStage" failed\n' +
                          point(RECEIPT_FLUSHED))
    functions += receipt
    version = block(desktop, 'Section "-Publish kit version"', "SectionEnd")
    publish = (
        '      WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"\n'
        '      IfErrors version_failed\n'
        '      !insertmacro FlushSetupKey "${ARP}" version_not_stored\n')
    version = replace_one(version, publish, point(VERSION_READY) +
                          '      !insertmacro UpgradeFault version-write version_failed\n' +
                          publish.replace('      !insertmacro FlushSetupKey', point(VERSION_WRITTEN) +
                                          '      !insertmacro UpgradeFault version-flush version_not_stored\n'
                                          '      !insertmacro FlushSetupKey') +
                          point(VERSION_FLUSHED))
    version += replace_one(block(desktop, 'Section "-Registry durability"', "SectionEnd"),
                           '  Call CheckRegistry9x\n',
                           '  Call CheckRegistry9x\n'
                           '  ${If} $UpgradeTestFault == "durability"\n'
                           '    StrCpy $RegistryFlushBad "test"\n'
                           '  ${EndIf}\n')
    base = block(desktop, 'Section "-WINWDM base"', "SectionEnd")
    start = base.index('  ${If} $UpgradeFrom != ""\n', base.index('  Call CheckWdm95Choice\n'))
    end = base.index('      Call Upgrade95Vxd\n', start)
    end = base.index('!endif\n', end) + len('!endif\n')
    base = base[start:end]
    base = replace_one(base, '    Call PreflightUpgrade\n',
                       '    Call PreflightUpgrade\n' + point(PREFLIGHT))
    vxd_line, = re.findall(r'^  !insertmacro Upgrade95Function .+$', desktop, re.M)
    base_line, = re.findall(r'^!insertmacro RefreshBaseDriverFunction .+$', desktop, re.M)
    vxd_line += "\n" + base_line
    return macros, functions, version, base, vxd_line


def write_text(path, data):
    path.write_text(data, encoding="ascii", newline="\r\n")


def compile_program(makensis, scratch, exe, upgrade, upgrade95, extracted):
    macros, functions, version, base, vxd_line = map(isolated, extracted)
    program = PROGRAM
    for name, data in (
            ("EXE", exe), ("LOCK", LOCK), ("PREFIX", KEY_PREFIX), ("ARP", ARP), ("KITKEY", KITKEY), ("VXD", VXD), ("WINMM95", WINMM95),
            ("MACROS", macros), ("FUNCTIONS", functions), ("VERSION", version),
            ("BASE", base), ("VXD_FUNCTION", vxd_line)):
        program = program.replace("@" + name + "@", data)
    assert (upgrade + upgrade95).count("$SYSDIR") == 1, "the upgrade scripts name the system folder as UPGRADE_SYSTEM"
    code = re.sub(r"(?m);[^\n]*", "", program)
    variables = set(re.findall(r"\$([A-Za-z]\w+)\b(?!\$\{)", code))
    redist = (INSTALLER / "setup_redist.nsh").read_text(encoding="ascii")
    wininit = (INSTALLER / "setup_wininit.nsh").read_text(encoding="ascii")
    declared = set(re.findall(r"(?m)^\s*Var (\w+)$", upgrade + upgrade95 + redist + wininit))
    variables -= declared | {"EXEDIR", "INSTDIR", "TEMP", "PLUGINSDIR", *("R" + str(i) for i in range(10))}
    program = program.replace("@VARS@", "\n".join("Var " + name for name in sorted(variables)))
    upgrade = replace_one(upgrade, re.search(r'!define RELEASED_WDMHOST_17 "([^"]+)"', upgrade)[1],
                          f"{len(RELEASED_HOST)}:{hashlib.sha256(RELEASED_HOST).hexdigest().upper()}")
    removal = macro(upgrade, "RemoveHostStages")
    upgrade = replace_one(upgrade, removal, replace_one(removal, "${IsWinNT4}", '$LevelSystem == "WINNT4"'))
    write_text(scratch / "setup_upgrade.nsh", upgrade)
    write_text(scratch / "setup_upgrade95.nsh", upgrade95)
    write_text(scratch / "test.nsi", program)
    subprocess.run([makensis, "/V2", f'/X!addincludedir "{INSTALLER}"', "test.nsi"],
                   cwd=scratch, check=True, stdout=sys.stdout, stderr=sys.stderr,
                   creationflags=subprocess.CREATE_NO_WINDOW)


OLD_SETUPS = {version: SRC.parent / "releases" / ("rdc-winwdm-" + version) / "95" / "SETUP.EXE" for version in RELEASES}
OLD_NT4_SETUPS = {version: SRC.parent / "releases" / ("rdc-winwdm-" + version) / "nt3-4" / "nt4" / "SETUP.EXE"
                  for version in RELEASES}


def extractor_path():
    return shutil.which("7z") or shutil.which("7zz")


def need(missing, what):
    """Name every missing input at once, before any work."""
    if missing:
        raise SystemExit("setup_upgrade_test: missing for %s: %s" % (what, ", ".join(missing)))


def check_build_inputs():
    files = [*OLD_SETUPS.values(), *OLD_NT4_SETUPS.values(), *(INSTALLER / leaf for leaf in (
        "desktop.nsi", "setup_upgrade.nsh", "setup_upgrade95.nsh", "setup_level_data.nsh", "kit_version.nsh",
        "setup_sha256.nsh", "winmm95.nsh"))]
    need([str(path) for path in files if not path.is_file()] +
         ([] if extractor_path() else ["7z or 7zz on PATH (extracts the public Windows 95 VxDs)"]), "--build")


def check_run_inputs(bundle):
    files = [*(bundle / "old" / version / f"W{level}.{kind}" for version in RELEASES for level in LEVELS for kind in ("386", "SYS")),
             *(bundle / name for name in (SUITE, *MUTANTS))]
    need([str(path) for path in files if not path.is_file()], "--run (made by --build)")


def old_vxds(scratch, upgrade95):
    extractor = extractor_path()
    for version, setup in OLD_SETUPS.items():
        output = scratch / "old" / version
        subprocess.run([extractor, "e", "-y", "-o" + str(output), str(setup),
                        *(f"-ir!W{level}.386" for level in LEVELS)],
                       cwd=scratch, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       creationflags=subprocess.CREATE_NO_WINDOW)
        # Setup knows a released image by its size and its three level bytes.
        release = version.replace(".", "")
        size, *places = (int(re.search(rf"(?m)^!define UPGRADE95_{name}_{release} (\d+)$", upgrade95)[1])
                         for name in ("SIZE", "LEVEL1", "LEVEL2", "LEVEL3"))
        images = [(output / f"W{level}.386").read_bytes() for level in LEVELS]
        values = " ".join('"' + " ".join(str(data[place]) for place in places) + '"' for data in images)
        if f"  !insertmacro Upgrade95Level {release} {values}\n" not in upgrade95:
            raise ValueError(f"the public {version} VxDs disagree with Setup's level bytes")
        for level, data in zip(LEVELS, images):
            # IsVxd of desktop.nsi looks for the module name no further than this.
            header = int.from_bytes(data[60:64], "little")
            names = int.from_bytes(data[header + 0x58:header + 0x5c], "little")
            if header > 3000 or names > 1000 or data[header + names:header + names + 7] != b"\6WDMKIT":
                raise ValueError(f"Setup would not know public {version} W{level}.386 as a VxD of the kit")
            other = bytearray(images[0])
            # The first two are the low bytes of addresses; in 1.10 the last
            # level's carries into the byte after.
            for place in (*places, places[0] + 1, places[1] + 1):
                other[place] = data[place]
            if len(data) != size or other != data:
                raise ValueError(f"public {version} W{level}.386 differs in more than the level bytes")
    return scratch / "old"


def old_base_drivers(scratch, upgrade):
    """NT 4.0's WINWDM.SYS of each release: one size, the level in two bytes."""
    size, *places = (int(re.search(rf"(?m)^!define UPGRADENT_{name} (\d+)$", upgrade)[1])
                     for name in ("SIZE", "LEVEL1", "LEVEL2"))
    for version, setup in OLD_NT4_SETUPS.items():
        output = scratch / "old" / version
        subprocess.run([extractor_path(), "e", "-y", "-o" + str(output), str(setup),
                        *(f"-ir!W{level}.SYS" for level in LEVELS)],
                       cwd=scratch, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       creationflags=subprocess.CREATE_NO_WINDOW)
        for level in LEVELS:
            data = (output / f"W{level}.SYS").read_bytes()
            values = " ".join(str(data[place]) for place in places)
            if len(data) != size or f'"$1 $2" == "{values}"\n      StrCpy $5 W{level}\n' not in upgrade:
                raise ValueError(f"the public {version} W{level}.SYS disagrees with Setup's level bytes")


CONVERTER = ("INFCONV.EXE", "INFCONVC.EXE")


def converter_id(version=NEW_VERSION, **other):
    """INFCONV.ID, as release.py writes it."""
    rows = [f"RDC INF Converter {version}"]
    for leaf in CONVERTER:
        data = other.get(leaf.partition(".")[0], PROGRAMS[leaf])
        rows.append(f"{leaf} {len(data)}:{hashlib.sha256(data).hexdigest().upper()}")
    return "".join(row + "\r\n" for row in rows).encode("ascii")


def prepare_payload(scratch):
    payload = scratch / "payload"
    (payload / "NT3").mkdir(parents=True)
    for leaf, data in PROGRAMS.items():
        if leaf in CONVERTER:
            continue                    # no part of any Setup
        (payload / ("NT3" if leaf == "INFO.EXE" else ".") / leaf).write_bytes(data)
    for level, data in NEW_VXDS.items():
        (payload / f"W{level}.386").write_bytes(data)
    for level, data in NEW_BASE.items():
        (payload / "NT3" / f"W{level}.SYS").write_bytes(data)
    (payload / "WIN95").mkdir()
    for leaf in {leaf for leaves in DRIVERS.values() for leaf in leaves}:
        name = Path(leaf).name
        folder = "WIN95" if name in ("PORTCLS.SYS", "KS.SYS", "WDMWAV16.DRV") else "NT3" if name == "NTSVC.EXE" else "."
        (payload / folder / name).write_bytes(new_driver(leaf))


def compile_bundle(makensis, scratch, bundle):
    desktop, upgrade, upgrade95 = (
        (INSTALLER / leaf).read_text(encoding="ascii")
        for leaf in ("desktop.nsi", "setup_upgrade.nsh", "setup_upgrade95.nsh"))
    removal_source(desktop, upgrade)
    extracted = prepare_sources(desktop)
    old = old_vxds(scratch, upgrade95)
    old_base_drivers(scratch, upgrade)
    prepare_payload(scratch)
    compile_program(makensis, scratch, SUITE, upgrade, upgrade95, extracted)
    for exe, parts in mutations(upgrade, upgrade95, extracted):
        compile_program(makensis, scratch, exe, *parts)
    if bundle is not None:
        for version in RELEASES:
            (bundle / "old" / version).mkdir(parents=True, exist_ok=True)
            for name in (f"W{level}.{kind}" for level in LEVELS for kind in ("386", "SYS")):
                shutil.copyfile(old / version / name, bundle / "old" / version / name)
        for name in (SUITE, *MUTANTS):
            shutil.copyfile(scratch / name, bundle / name)
        shutil.copyfile(__file__, bundle / Path(__file__).name)
    print(f"setup_upgrade_test: compiled {1 + len(MUTANTS)} programs; verified {8 * len(RELEASES)} public drivers")



class Rig:
    def __init__(self, scratch, bundle, version):
        import winreg

        self.reg = winreg
        self.scratch = scratch
        self.kit = scratch / "WINWDM"
        self.ident = secrets.token_hex(8)
        self.base = KEY_PREFIX + self.ident
        self.old_version = version
        self.old_receipt = version.encode("ascii") + RECEIPT_ROWS
        self.old_vxds = {level: (bundle / "old" / version / f"W{level}.386").read_bytes() for level in LEVELS}
        self.old_base = {level: (bundle / "old" / version / f"W{level}.SYS").read_bytes() for level in LEVELS}
        self.inherit = False
        self.env = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        for name in (SUITE, *MUTANTS):
            shutil.copyfile(bundle / name, scratch / name)
        (scratch / "corrupt.bin").write_bytes(bytes(len(PROGRAMS["HOSTCTL.EXE"])))

    def key(self, path, create=False):
        reg = self.reg
        if create:
            return reg.CreateKeyEx(reg.HKEY_CURRENT_USER, path, 0, reg.KEY_ALL_ACCESS)
        return reg.OpenKey(reg.HKEY_CURRENT_USER, path, 0, reg.KEY_ALL_ACCESS)

    def set(self, key, name, value, kind=None):
        with self.key(self.base + "\\" + key, create=True) as handle:
            self.reg.SetValueEx(handle, name, 0, kind or self.reg.REG_SZ, value)

    def value(self, key, name):
        try:
            with self.key(self.base + "\\" + key) as handle:
                return self.reg.QueryValueEx(handle, name)[0]
        except FileNotFoundError:
            return None

    def drop(self, path=None):
        path = path or self.base
        try:
            with self.key(path) as handle:
                for _ in range(self.reg.QueryInfoKey(handle)[0]):
                    self.drop(path + "\\" + self.reg.EnumKey(handle, 0))
            self.reg.DeleteKey(self.reg.HKEY_CURRENT_USER, path)
        except FileNotFoundError:
            pass

    def bytes(self, name):
        path = self.kit / name
        return path.read_bytes() if path.is_file() else None

    def put(self, name, data):
        path = self.kit / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def converter(self, folder="Media", drop=(), **files):
        """The converter beside Setup: whole, without the files of drop, with other bytes for those named."""
        media = self.scratch / "Media"
        if media.exists():
            shutil.rmtree(media)
        for leaf in (*CONVERTER, "INFCONV.ID"):
            (self.scratch / leaf).unlink(missing_ok=True)
        media.mkdir()
        contents = {**{leaf: PROGRAMS[leaf] for leaf in CONVERTER}, "INFCONV.ID": converter_id()}
        contents.update({name.replace("_", "."): data for name, data in files.items()})
        for leaf, data in contents.items():
            if leaf not in drop:
                (self.scratch / folder / leaf).write_bytes(data)

    def reset(self, system="WIN98", active=VXD_NAMES[0], level="110", new=False):
        self.drop()
        if self.kit.exists():
            if self.kit.resolve().parent != self.scratch:
                raise ValueError("kit directory escaped the test scratch tree")
            shutil.rmtree(self.kit)
        self.kit.mkdir()
        self.converter()
        (self.scratch / "SYSTEM.INI").unlink(missing_ok=True)
        (self.scratch / "WININIT.INI").unlink(missing_ok=True)
        self.system = system
        self.active = active if system == "WIN95" else None
        self.inactive = next(name for name in VXD_NAMES if name != active)
        self.level = level
        self.expected_system = {leaf: new_driver(leaf) for leaf in SYSTEM_DRIVERS}
        fields = {"DisplayName": "RDC WinWDM", "DisplayVersion": self.old_version,
                  "InstallLocation": str(self.kit),
                  "UninstallString": f'"{self.kit / UNINSTALLER}"'}
        for name, data in fields.items():
            self.set(ARP, name, data)
        # The type the service manager gives it.
        self.set(KITKEY, "ImagePath", r"\SystemRoot\WINWDM\WINWDM.SYS", self.reg.REG_EXPAND_SZ)
        self.old_programs = {
            **{leaf: f"old {leaf}\n".encode("ascii") for leaf in PROGRAMS},
            UNINSTALLER: b"old uninstaller",
        }
        if system == "WINNT4":
            self.old_programs["HOST/HOSTCTL.EXE"] = self.old_programs["HOSTCTL.EXE"]
            self.old_programs[BASE_DRIVER] = self.old_base[level]
        for leaf in DRIVERS[system]:
            self.old_programs[leaf] = f"old driver {Path(leaf).name}".encode("ascii")
        folder = self.scratch / "System"
        if folder.exists():
            shutil.rmtree(folder)
        if system == "WINNT4":
            (folder / "drivers").mkdir(parents=True)
            for leaf in SYSTEM_DRIVERS:
                (folder / "drivers" / leaf).write_bytes(new_driver(leaf) if new else self.old_programs["HOST/" + leaf])
        for leaf, data in (self.new_programs() if new else self.old_programs).items():
            self.put(leaf, data)
        self.put(RECEIPT, self.old_receipt)
        if self.active is not None:
            self.old_vxd = self.old_vxds[level]
            self.put(self.active, self.old_vxd)
            self.old_inactive = self.old_vxds["105" if level != "105" else "100"]
            self.put(self.inactive, self.old_inactive)
            self.set(VXD, "StaticVxD", str(self.kit / self.active))
            # A conflicting recorded level makes it possible to detect a missed hash.
            self.recorded_level("100" if level == "120" else "120")

    def system_drivers(self):
        """The two files in the system's DRIVERS folder, by name."""
        folder = self.scratch / "System" / "drivers"
        return {path.name: path.read_bytes() for path in sorted(folder.iterdir())} if folder.is_dir() else {}

    def queue(self):
        """WININIT.INI's [rename] lines, in their order: (to, from)."""
        ini = self.scratch / "WININIT.INI"
        lines = ini.read_text(encoding="mbcs").splitlines() if ini.exists() else []
        return [tuple(line.split("=", 1)) for line in lines if "=" in line]

    def start_windows(self):
        """Windows 95 starts: it carries the lines out before the VxD loads."""
        for to, source in self.queue():
            assert Path(source).exists(), (to, source)
            Path(source).replace(to)
        (self.scratch / "WININIT.INI").unlink(missing_ok=True)

    def recorded_level(self, level):
        (self.scratch / "SYSTEM.INI").write_bytes(f"[WINWDM]\r\nWdmMaxLevel={level[0]}.{level[1:]}\r\n".encode("ascii"))

    def invoke(self, *, exe=SUITE, point=None, leaf="", fault="", code=0, mode=None):
        for name in ("mode.txt", "restart.txt", LOG):
            (self.scratch / name).unlink(missing_ok=True)
        args = [str(self.scratch / exe), "/S", "/ID=" + self.ident, "/OS=" + self.system]
        if point is not None:
            args.append(f"/STOP={point}")
            code = 9
        if leaf:
            args.append("/FILE=" + leaf.replace("/", "\\"))
        if fault:
            args.append("/FAULT=" + fault)
        result = subprocess.run(args, cwd=self.scratch, env=self.env, timeout=120, close_fds=not self.inherit,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        context = (exe, self.system, point, leaf, fault)
        assert result.returncode == code, (context, result.returncode, code, self.log())
        out = (self.scratch / "mode.txt").read_text(encoding="ascii").split("|")
        assert len(out) == 3 and out[0] == (self.old_version if mode is None else mode), (context, out, mode)
        return out[1:]

    def remove(self):
        """The uninstaller's part for the system's folder, the HOST folder still there."""
        program = self.scratch / "remove.exe"
        shutil.copyfile(self.kit / UNINSTALLER, program)
        result = subprocess.run([str(program), "/S", "/ID=" + self.ident, "/OS=" + self.system, f"_?={self.kit}"],
                                cwd=self.scratch, env=self.env, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)
        assert result.returncode == 0, ("uninstaller", result.returncode)

    def log(self):
        path = self.scratch / LOG
        return path.read_text(encoding="mbcs") if path.exists() else ""

    def snapshot(self, times=False):
        result = {}
        for path in sorted(self.kit.rglob("*")):
            name = path.relative_to(self.kit).as_posix()
            if path.is_file():
                data = path.read_bytes()
                if times:
                    metadata = path.stat()
                    created = getattr(metadata, "st_birthtime_ns", metadata.st_ctime_ns)
                    data = (data, metadata.st_mtime_ns, created)
                result[name] = data
            else:
                result[name] = None
        return result

    def registry(self, path=None):
        path = path or self.base
        with self.key(path) as handle:
            children, values, _ = self.reg.QueryInfoKey(handle)
            tree = {path: sorted(self.reg.EnumValue(handle, i) for i in range(values))}
            for index in range(children):
                tree.update(self.registry(path + "\\" + self.reg.EnumKey(handle, index)))
            return tree

    def new_programs(self):
        files = {**PROGRAMS, UNINSTALLER: self.uninstaller}
        if self.system == "WINNT4":
            files["HOST/HOSTCTL.EXE"] = PROGRAMS["HOSTCTL.EXE"]
            files[BASE_DRIVER] = NEW_BASE[self.level]
        files.update((leaf, new_driver(leaf)) for leaf in DRIVERS[self.system])
        return files

    def display_version(self):
        return self.value(ARP, "DisplayVersion")

    def registered_image(self):
        active = self.value(VXD, "StaticVxD")
        for name in VXD_NAMES:
            if active == str(self.kit / name):
                return name, self.bytes(name)
        return None, None

    def whole_programs(self, point, leaf):
        for name, new in self.new_programs().items():
            data = self.bytes(name)
            old = self.old_programs[name]
            if point == RENAME_GAP and leaf == name:
                assert data is None, (leaf, point)
                assert self.bytes(staged_name(name, "O15")) == old, leaf
                assert self.bytes(staged_name(name, "N16")) == new, leaf
            else:
                assert data in (old, new), (leaf, point, name)
        if leaf != UNINSTALLER:
            assert self.bytes(UNINSTALLER) == self.uninstaller, "uninstaller must be published first"

    def completed(self, receipt=NEW_RECEIPT, version=NEW_VERSION):
        """The finished kit, once Windows has started."""
        self.start_windows()
        assert self.display_version() == version, (self.system, self.display_version(), version)
        expected = {**self.new_programs(), RECEIPT: receipt}
        if self.system == "WINNT4":
            expected["HOST"] = None
            if self.system_drivers() or self.expected_system:
                assert self.system_drivers() == self.expected_system, "the system's drivers differ from the expected ones"
        if self.active is not None:
            expected["AUDIO"] = None
            expected[self.active] = self.old_vxd
            expected[self.inactive] = NEW_VXDS[self.level]
            assert self.registered_image() == (self.inactive, NEW_VXDS[self.level])
        found = self.snapshot()
        assert found == expected, ("finished kit differs", self.system, sorted(
            name for name in found.keys() | expected.keys() if found.get(name, 0) != expected.get(name, 0)))

    def complete_and_repeat(self, receipt=NEW_RECEIPT):
        # After a cut Windows has started again.
        self.start_windows()
        self.invoke()
        if self.system == "WIN95":
            # Until the next start the running VxD keeps its class drivers.
            for leaf in CLASS_DRIVERS:
                live, staged = self.bytes(leaf), self.bytes(staged_name(leaf, "N16"))
                assert (live, staged) in ((self.old_programs[leaf], new_driver(leaf)), (new_driver(leaf), None)), leaf
            self.invoke(mode="")
            self.start_windows()
        self.completed(receipt)
        files, registry = self.snapshot(times=True), self.registry()
        restart = self.scratch / "restart.txt"
        assert self.system == "WIN95" or restart.exists() == (self.system != "WIN98"), (self.system, "restart")
        self.invoke(mode="")
        assert not restart.exists(), "maintenance that changed nothing asks for a restart"
        assert self.snapshot(times=True) == files, "maintenance changed the files or their times"
        assert self.registry() == registry, "maintenance changed the registry"


def staged_name(leaf, extension):
    return Path(leaf).with_suffix("." + extension).as_posix()


@contextmanager
def locked(path, share=0):
    import ctypes
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    create = kernel.CreateFileW
    create.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                       wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE)
    create.restype = wintypes.HANDLE
    close = kernel.CloseHandle
    close.argtypes = (wintypes.HANDLE,)
    close.restype = wintypes.BOOL
    # An exclusive handle covers rename/delete as well as a second open; with
    # share 1 others can read the file and not delete it.
    handle = create(str(path), 0x80000000, share, None, 3, 0, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield
    finally:
        close(handle)


def program_cuts(rig):
    for system in ("WINNT4", "WIN98"):
        move = NT_MOVE if system == "WINNT4" else RENAME_GAP
        rig.reset(system)
        files = tuple(rig.new_programs())
        for leaf in files:
            for stop in (STAGED, STAGE_FLUSHED, STAGE_COMPARED, move, PUBLISHED, HELD_REMOVED):
                rig.reset(system)
                rig.invoke(point=stop, leaf=leaf)
                rig.whole_programs(stop, leaf)
                assert rig.bytes(RECEIPT) == rig.old_receipt
                assert rig.display_version() == rig.old_version
                rig.complete_and_repeat()
        if system == "WINNT4":
            for stop in (NT_RETRY_MOVED, NT_RETRY_FLUSHED):
                rig.reset(system)
                rig.invoke(point=stop, leaf="HOSTCTL.EXE", fault="nt-fallback")
                rig.whole_programs(stop, "HOSTCTL.EXE")
                assert rig.bytes("HOSTCTL.EXE") == PROGRAMS["HOSTCTL.EXE"]
                assert rig.display_version() == rig.old_version
                rig.complete_and_repeat()
    print("setup_upgrade_test: NT move, retry and 9x program cuts passed")


def winmm_copies(rig):
    """The kit's copies of the WinMM drivers are the new kit's after an
    upgrade. One that was on stays on, and Windows replaces the system's copy
    at its next start; one that was not on is left as it is (record 0181,
    section 14)."""
    system = rig.scratch / "System" / "WDMWAV16.DRV"
    dword = 4
    for values, placed, after, left in (
            ({}, False, {}, False),                                     # Never turned on.
            ({"Owned": 1, "Enabled": 1}, True, {"Owned": 1, "Enabled": 1}, True),
            ({"Owned": 1, "Refresh": 1}, True, {"Owned": 1}, True),     # A run cut after that, with an earlier run's mark.
            ({"Staged": 1}, True, {}, False),                           # A cut /Winmm95Test run.
            ({"Enabled": 0}, False, {"Enabled": 0}, False)):            # Turned off by the user.
        for stop in (None, STAGED, RENAME_GAP, PUBLISHED):
            rig.reset("WIN95")
            system.parent.mkdir(exist_ok=True)
            old = rig.old_programs[WINMM_COPY]
            if placed:
                system.write_bytes(old)
            for name, value in values.items():
                rig.set(WINMM95, name, value, dword)
            if stop is not None:
                rig.invoke(point=stop, leaf=WINMM_COPY)
                assert rig.display_version() == rig.old_version
            rig.complete_and_repeat()
            found = {name: rig.value(WINMM95, name) for name in ("Owned", "Enabled", "Refresh", "Staged", "Backup")}
            # The kit copy is refreshed after the queue, with the earlier driver
            # still in place: the mark stays until a run finds the new one.
            marked = {"Refresh": 1} if values.get("Enabled") == 1 and stop is None else {}
            assert {name: value for name, value in found.items() if value is not None} == {**after, **marked}, (
                values, stop, found)
            kept = new_driver(WINMM_COPY) if values.get("Enabled") == 1 else old
            assert system.exists() == left and (not left or system.read_bytes() == kept), (values, stop)
    for stop in (STAGED, PUBLISHED):
        rig.reset("WINNT4")
        rig.invoke(point=stop, leaf="HOST/WDMWAVE.DLL")
        rig.whole_programs(stop, "HOST/WDMWAVE.DLL")
        rig.complete_and_repeat()
    print("setup_upgrade_test: the kit's copies of the WinMM drivers passed")


def receipt_cuts(rig):
    for stage in (False, True):
        leaf, full = ("DESKTOP.N16", NEW_RECEIPT) if stage else (RECEIPT, rig.old_receipt)
        for length in range(len(full) + 1):
            rig.reset(new=True)
            prefix = full[:length]
            rig.put(leaf, prefix)
            rig.set(ARP, "HostService", "1")
            if stage:
                expected = NEW_RECEIPT
            else:
                # Recover the complete rows that survived the live-file cut.
                rows = prefix.rsplit(b"\r\n", 1)[0].split(b"\r\n") if b"\r\n" in prefix else []
                last_w = next((row for row in reversed(rows) if row.startswith(b"W=")), b"")
                expected = NEW_RECEIPT.split(b"W=", 1)[0] + (last_w + b"\r\n" if last_w else b"")
            rig.complete_and_repeat(expected)
    for length in range(len(NEW_RECEIPT) + 1):
        rig.reset(new=True)
        (rig.kit / RECEIPT).rename(rig.kit / "DESKTOP.O15")
        rig.put("DESKTOP.N16", NEW_RECEIPT[:length])
        rig.complete_and_repeat()
    rig.reset(new=True)
    (rig.kit / RECEIPT).unlink()
    rig.complete_and_repeat(NEW_VERSION.encode("ascii") + b"\r\nplaced\r\n\r\n")
    print("setup_upgrade_test: every byte of the live and staged receipt and the rename gap passed")


def vxd_cuts(rig):
    for active in VXD_NAMES:
        for stop in VXD_POINTS:
            rig.reset("WIN95", active=active)
            rig.invoke(point=stop, leaf=rig.inactive)
            if VXD_POINTS.index(stop) < VXD_POINTS.index(VXD_COMMIT):
                assert rig.registered_image() == (active, rig.old_vxd), ("pre-commit", active, stop)
            else:
                assert rig.registered_image() == (rig.inactive, NEW_VXDS[rig.level]), (active, stop)
            assert rig.bytes(active) == rig.old_vxd, ("old image", active, stop)
            inactive = rig.bytes(rig.inactive)
            # Under a name that Windows loads there is never a part of a file.
            assert inactive == (rig.old_inactive if VXD_POINTS.index(stop) <= VXD_POINTS.index(VXD_WHOLE)
                                else NEW_VXDS[rig.level]), (active, stop)
            assert rig.bytes(UNINSTALLER) == rig.uninstaller
            assert rig.display_version() == rig.old_version
            rig.complete_and_repeat()
        for level in LEVELS:
            rig.reset("WIN95", active, level)
            rig.complete_and_repeat()
        rig.reset("WIN95", active, "105")
        rig.old_vxd = b"unknown VxD bytes"
        rig.put(active, rig.old_vxd)
        rig.recorded_level("105")
        rig.invoke()
        assert "unrecognized bytes; using the recorded WDM level" in rig.log()
        rig.completed()
    print("setup_upgrade_test: both StaticVxD slots, all cut points and four levels passed")


@contextmanager
def starter(rig, handed, name=LOCK):
    """The environment that SETUP.EXE /REDIST gives a Setup: its mutex by the handle the Setup inherits; or
    only the variable, as a Setup finds it that something else started below it; or another mutex."""
    import ctypes
    from ctypes import wintypes

    class Attributes(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("descriptor", wintypes.LPVOID), ("inherit", wintypes.BOOL)]

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateMutexW.argtypes = (ctypes.POINTER(Attributes), wintypes.BOOL, wintypes.LPCWSTR)
    kernel.CreateMutexW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    attributes = Attributes(ctypes.sizeof(Attributes), None, handed)
    lock = kernel.CreateMutexW(ctypes.byref(attributes), False, name)
    assert lock
    rig.env["RDCWINWDM_REDIST"] = str(lock)
    rig.inherit = handed
    try:
        yield
    finally:
        rig.inherit = False
        del rig.env["RDCWINWDM_REDIST"]
        kernel.CloseHandle(lock)


def converter_beside(rig):
    """RDC INF Converter from beside Setup (record 0219)."""
    old = {leaf: f"old {leaf}\n".encode("ascii") for leaf in CONVERTER}
    new = {leaf: PROGRAMS[leaf] for leaf in CONVERTER}

    def ends(want, *log):
        rig.invoke()
        for leaf in CONVERTER:
            assert rig.bytes(leaf) == want[leaf], (leaf, rig.bytes(leaf))
            for extension in ("N16", "O15"):
                assert not (rig.kit / staged_name(leaf, extension)).exists()
        for line in log:
            assert line in rig.log(), (line, rig.log())
        if not log:
            assert "RDC INF Converter" not in rig.log(), rig.log()
        # The rest is this kit's either way.
        assert rig.bytes("HOSTCTL.EXE") == PROGRAMS["HOSTCTL.EXE"] and rig.display_version() == NEW_VERSION

    for system in ("WIN98", "WINNT4"):
        rig.reset(system)
        ends(new)
        rig.reset(system)
        rig.converter(folder=".")                  # nt3-4 above nt3-4\nt4
        ends(new, "Media: INFCONV.ID is missing")
        rig.reset(system)                          # a CD's files are read-only
        for path in (rig.scratch / "Media").iterdir():
            path.chmod(stat.S_IREAD)
        ends(new)
        for path in (rig.scratch / "Media").iterdir():
            path.chmod(stat.S_IREAD | stat.S_IWRITE)
        cut = PROGRAMS["INFCONV.EXE"][:-1]
        for case, why in (({"drop": ("INFCONV.EXE", "INFCONVC.EXE", "INFCONV.ID")}, "INFCONV.ID is missing"),
                          ({"drop": ("INFCONV.EXE",)}, "INFCONV.EXE could not be copied"),
                          ({"drop": ("INFCONVC.EXE",)}, "INFCONVC.EXE could not be copied"),
                          ({"INFCONV_EXE": cut}, "INFCONV.EXE is not the one that INFCONV.ID names"),
                          ({"INFCONVC_EXE": b"X" + PROGRAMS["INFCONVC.EXE"][1:]},
                           "INFCONVC.EXE is not the one that INFCONV.ID names"),
                          ({"INFCONV_ID": converter_id() + b"X"}, "INFCONV.ID holds more than it should"),
                          ({"INFCONV_ID": converter_id("1.4")}, "INFCONV.ID is not that of RDC WinWDM"),
                          ({"INFCONV_ID": converter_id()[:-5]}, "INFCONVC.EXE is not the one that INFCONV.ID names"),
                          ({"INFCONV_ID": b""}, "INFCONV.ID is not that of RDC WinWDM")):
            rig.reset(system)
            rig.converter(**case)
            ends(old, why, "RDC INF Converter was not updated")
        # Nothing there to keep.
        rig.reset(system)
        rig.converter(drop=("INFCONV.ID",))
        for leaf in CONVERTER:
            (rig.kit / leaf).unlink()
        ends({leaf: None for leaf in CONVERTER}, "RDC INF Converter was not installed")
    # One that is running: Setup stops before its first change, in a repair too,
    # and where it can only put back what a cut run moved aside.
    def refused(leaf, held):
        with locked(rig.kit / held, 1):
            before = rig.snapshot(times=True), rig.registry()
            rig.invoke(code=2, mode=mode)
            assert (rig.snapshot(times=True), rig.registry()) == before, (leaf, held)
            assert f"Close the program using {rig.kit / leaf} and run Setup again." in rig.log(), rig.log()
            # Its caller's variable counts with the caller's mutex alone.
            for handed, name, code in ((True, LOCK, 5), (False, LOCK, 2), (True, None, 2)):
                with starter(rig, handed, name):
                    rig.invoke(code=code, mode=mode)

    for system in ("WIN98", "WINNT4"):
        for leaf in CONVERTER:
            mode = None
            rig.reset(system)
            refused(leaf, leaf)
            rig.converter(drop=("INFCONV.ID",))    # it stays as it is, and the rest is upgraded
            with locked(rig.kit / leaf, 1):
                ends(old, "RDC INF Converter was not updated")
            mode = ""
            rig.reset(system)
            rig.complete_and_repeat()
            with locked(rig.kit / leaf, 1):
                rig.invoke(mode="")                # the same program: nothing to replace
            rig.put(leaf, b"another build's")
            refused(leaf, leaf)
            rig.invoke(mode="")
            assert rig.bytes(leaf) == new[leaf]
            aside = staged_name(leaf, "O15")
            (rig.kit / leaf).rename(rig.kit / aside)
            rig.converter(drop=("INFCONV.ID",))
            refused(leaf, aside)
            rig.invoke(mode="")
            assert rig.bytes(leaf) == new[leaf] and rig.bytes(aside) is None
    # A run that was cut in the replacement, and Setup then without the converter.
    for leaf in CONVERTER:
        for point in (STAGED, STAGE_COMPARED, RENAME_GAP, PUBLISHED):
            rig.reset()
            rig.invoke(point=point, leaf=leaf)
            rig.converter(drop=("INFCONV.ID",))
            want = {name: rig.bytes(name) or old[name] for name in CONVERTER}
            ends(want, "RDC INF Converter was not updated")
            assert all(want[name] in (old[name], new[name]) for name in CONVERTER)


def display_version_last(rig):
    for system in ("WIN95", "WIN98"):
        rig.reset(system)
        rig.invoke(point=PREFLIGHT)
        assert rig.display_version() == rig.old_version
        rig.complete_and_repeat()
        for stop in (COMPONENTS, RECEIPT_WRITTEN, RECEIPT_FLUSHED, RENAME_GAP, PUBLISHED,
                     HELD_REMOVED, VERSION_READY, VERSION_WRITTEN, VERSION_FLUSHED):
            rig.reset(system)
            rig.invoke(point=stop, leaf="" if stop == COMPONENTS else RECEIPT)
            rig.start_windows()
            for name, data in rig.new_programs().items():
                assert rig.bytes(name) == data, (system, stop, name)
            if system == "WIN95":
                assert rig.registered_image() == (rig.inactive, NEW_VXDS[rig.level])
            if stop == RENAME_GAP:
                assert rig.bytes(RECEIPT) is None
                assert rig.bytes("DESKTOP.O15") == rig.old_receipt
                assert rig.bytes("DESKTOP.N16") == NEW_RECEIPT
            if stop >= VERSION_READY:
                rig.completed(version=rig.old_version if stop == VERSION_READY else NEW_VERSION)
            if stop < VERSION_WRITTEN:
                assert rig.display_version() == rig.old_version, (system, stop)
                rig.complete_and_repeat()
            else:
                files, registry = rig.snapshot(times=True), rig.registry()
                rig.invoke(mode="")
                assert (rig.snapshot(times=True), rig.registry()) == (files, registry)
        for fault in ("component", "receipt-flush", "version-write", "version-flush",
                      "durability"):
            rig.reset(system)
            rig.invoke(leaf=RECEIPT, fault=fault, code=2)
            assert rig.display_version() == rig.old_version, (system, fault)
            assert rig.bytes(RECEIPT) == (NEW_RECEIPT if fault.startswith(("version", "durability")) else rig.old_receipt)
            rig.complete_and_repeat()
    print("setup_upgrade_test: DisplayVersion is last on Windows 95 and 98")


def unfinished_earlier_upgrade(rig):
    """An upgrade between two earlier kits that never finished: the version is
    the older one's, the receipt and the files the newer one's."""
    if len(RELEASES) < 2:
        return
    newer = RELEASES[1]
    for system, active in (("WIN95", VXD_NAMES[0]), ("WIN95", VXD_NAMES[1]), ("WIN98", VXD_NAMES[0]), ("WINNT4", VXD_NAMES[0])):
        rig.reset(system, active=active)
        rig.set(ARP, "DisplayVersion", RELEASES[0])
        rig.put(RECEIPT, newer.encode("ascii") + RECEIPT_ROWS)
        # Half of its programs are the newer kit's already.
        for leaf in list(PROGRAMS)[:2]:
            rig.put(leaf, b"the newer kit's " + leaf.encode("ascii"))
        rig.invoke(mode=RELEASES[0])
        rig.completed()
    print("setup_upgrade_test: an unfinished upgrade between two earlier kits passed")


def driver_cuts(rig):
    """The driver files: NT 4.0's levels, the two in the system's folder with
    and without Setup's mark, and the cuts and failures of each."""
    for level in LEVELS:
        rig.reset("WINNT4", level=level)
        rig.complete_and_repeat()
    for stop in (STAGED, STAGE_FLUSHED, STAGE_COMPARED, NT_MOVE, PUBLISHED, HELD_REMOVED, SYSTEM_MADE, SYSTEM_PLACED):
        for leaf in SYSTEM_DRIVERS:
            rig.reset("WINNT4")
            rig.invoke(point=stop, leaf="System/drivers/" + leaf)
            data = rig.system_drivers()[leaf]
            old = rig.old_programs["HOST/" + leaf]
            assert data == (new_driver(leaf) if stop in (PUBLISHED, HELD_REMOVED) else old), (stop, leaf)
            staged = rig.system_drivers().get(SYSTEM_STAGES[leaf])
            assert staged == (None if stop in (PUBLISHED, HELD_REMOVED, SYSTEM_MADE) else new_driver(leaf)), (stop, leaf)
            assert rig.bytes("HOST/" + leaf) == old, "the kit's old copy must outlive the system's"
            assert rig.display_version() == rig.old_version
            rig.complete_and_repeat()
    for leaf in CLASS_DRIVERS:
        for stop in (STAGED, STAGE_FLUSHED, STAGE_COMPARED, QUEUED):
            rig.reset("WIN95")
            rig.invoke(point=stop, leaf=leaf)
            assert rig.bytes(leaf) == rig.old_programs[leaf], "a class driver is there and whole at every cut"
            assert bool(rig.queue()) == (stop == QUEUED or leaf != CLASS_DRIVERS[0]), (leaf, stop)
            assert rig.registered_image()[0] == rig.inactive, "the VxD goes before its class drivers"
            assert rig.display_version() == rig.old_version
            if stop == QUEUED:
                # Setup again with no start of Windows between (on 9x the
                # preflight asks for that start first; this host is NT).
                queued = rig.queue()
                rig.invoke()
                assert rig.queue()[:len(queued)] == queued and len(rig.queue()) == len(CLASS_DRIVERS)
                rig.completed()
                continue
            rig.complete_and_repeat()
        rig.reset("WIN95")
        rig.invoke(leaf=leaf, fault="queue", code=2)
        assert rig.bytes(leaf) == rig.old_programs[leaf] and rig.display_version() == rig.old_version
        rig.complete_and_repeat()
        rig.reset("WIN95")
        (rig.kit / leaf).unlink()
        rig.complete_and_repeat()
    for leaf in SYSTEM_DRIVERS:
        path = rig.scratch / "System" / "drivers" / leaf
        rig.reset("WINNT4")
        path.write_bytes(b"another's " + leaf.encode("ascii"))
        rig.expected_system[leaf] = path.read_bytes()
        rig.complete_and_repeat()
        rig.reset("WINNT4")
        path.unlink()
        del rig.expected_system[leaf]
        rig.complete_and_repeat()
        for fault in ("move", "place"):
            rig.reset("WINNT4")
            rig.invoke(leaf="System/drivers/" + leaf, fault=fault, code=2)
            assert path.read_bytes() == rig.old_programs["HOST/" + leaf], (leaf, fault)
            rig.complete_and_repeat()
        for fault in ("flush", "move"):
            rig.reset("WINNT4")
            rig.invoke(leaf="System/drivers/" + leaf, fault=fault, code=2)
            assert rig.system_drivers().get(SYSTEM_STAGES[leaf]) == new_driver(leaf), "the whole stage stays"
        rig.reset("WINNT4")
        rig.invoke(leaf="System/drivers/" + leaf, fault="move", code=2)
        assert path.read_bytes() == rig.old_programs["HOST/" + leaf] and rig.display_version() == rig.old_version
        rig.complete_and_repeat()
    # Setup's mark on the host service: an altered image is put right.
    # The mark says nothing once the service names another file.
    host = rig.scratch / "System" / "drivers" / "WDMHOST.SYS"
    for image, ours in ((r"\SystemRoot\System32\drivers\WDMHOST.SYS", True), (r"\??\C:\OTHER\WDMHOST.SYS", False)):
        rig.reset("WINNT4")
        rig.set(ARP, "HostService", "1")
        rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
        host.write_bytes(b"altered")
        # What was there under the name stays beside it (issue 0035).
        rig.expected_system["WDMHOST.B01" if ours else "WDMHOST.SYS"] = b"altered"
        rig.invoke()
        assert ("It is kept as" in rig.log()) == ours
        rig.completed(NEW_RECEIPT)
        if ours:
            # The same bytes again are kept already; others get the next name.
            for data, name in ((b"altered", "WDMHOST.B01"), (b"another", "WDMHOST.B02"), (b"another", "WDMHOST.B02")):
                host.write_bytes(data)
                rig.expected_system[name] = data
                rig.invoke(mode="")
                rig.completed(NEW_RECEIPT)
            rig.remove()
            assert host.with_name("WDMHOST.B01").read_bytes() == b"altered"
            # No name is left: nothing is changed.
            rig.reset("WINNT4")
            rig.set(ARP, "HostService", "1")
            rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
            host.write_bytes(b"altered")
            for number in range(1, 100):
                host.with_name("WDMHOST.B%02u" % number).write_bytes(b"%u" % number)
            rig.invoke(code=2)
            assert host.read_bytes() == b"altered" and rig.display_version() == rig.old_version
            for number in range(1, 100):
                host.with_name("WDMHOST.B%02u" % number).unlink()
    # A cut move lost the file: Setup's mark, or the staged copy, says whose it was.
    for image, ours, mark in ((r"\SystemRoot\System32\drivers\WDMHOST.SYS", True, True),
                              (r"\SystemRoot\System32\drivers\WDMHOST.SYS", True, False),
                              (r"\??\C:\OTHER\WDMHOST.SYS", False, True)):
        rig.reset("WINNT4")
        if mark:
            rig.set(ARP, "HostService", "1")
        rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
        host.unlink()
        if not ours:
            del rig.expected_system["WDMHOST.SYS"]
        rig.complete_and_repeat(*((NEW_RECEIPT,) if mark else ()))
    for leaf, stage in SYSTEM_STAGES.items():
        for data in (new_driver(leaf), b"old driver " + leaf.encode("ascii"), RELEASED_HOST):
            for fault in (None, "place"):
                rig.reset("WINNT4")
                host.with_name(leaf).unlink()
                host.with_name(stage).write_bytes(data)
                if fault and data != new_driver(leaf):
                    rig.invoke(leaf="System/drivers/" + leaf, fault=fault, code=2)
                    assert host.with_name(leaf).read_bytes() == data, "a lost driver is back before a new one is made"
                rig.complete_and_repeat()
    # A host with Start 0: at every cut the service names a whole file, also
    # when FAT lost the name in the move; the next run gives it its own back.
    # The names are those NT finds a boot driver by.
    image, side = (r"System32\drivers" + "\\" + name for name in ("WDMHOST.SYS", "RDCWDMH.SYS"))
    copy = host.with_name(SYSTEM_SIDE)
    for stop in (*range(1, 5), 6, 7, 31, 32, 33, 34, SYSTEM_MADE, SYSTEM_PLACED):
        for lost in (False, True):
            rig.reset("WINNT4")
            rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
            rig.set(r"System\Host", "Start", 0, rig.reg.REG_DWORD)
            rig.invoke(point=stop, leaf="System/drivers/WDMHOST.SYS")
            named = rig.value(r"System\Host", "ImagePath")
            assert named in (image, side) and (named == side) == (stop in (1, 2, 3, 4, 6, 7, 32, 33)), (stop, named)
            data = (copy if named == side else host).read_bytes()
            assert stop != SYSTEM_MADE or not copy.exists(), "the copy has its name when it is whole"
            assert data == new_driver("WDMHOST.SYS") or (stop in (31, SYSTEM_MADE, SYSTEM_PLACED) and data == rig.old_programs["HOST/WDMHOST.SYS"]), stop
            if lost:
                if named != side:
                    continue
                host.unlink()
            if named == side:
                # Last Known Good may name the copy Windows started from: the next run deletes it.
                rig.start_windows()
                rig.invoke()
                assert rig.value(r"System\Host", "ImagePath") == image and copy.exists(), stop
                assert host.read_bytes() == new_driver("WDMHOST.SYS"), stop
                rig.invoke(mode="")
                rig.completed()
            else:
                rig.complete_and_repeat()
            assert rig.value(r"System\Host", "ImagePath") == image and not copy.exists(), stop
    # The volume cannot be flushed: the service keeps its own file.
    rig.reset("WINNT4")
    rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
    rig.set(r"System\Host", "Start", 0, rig.reg.REG_DWORD)
    rig.invoke(leaf="System/drivers/WDMHOST.SYS", fault="volume", code=2)
    assert rig.value(r"System\Host", "ImagePath") == image and rig.display_version() == rig.old_version
    assert host.read_bytes() == rig.old_programs["HOST/WDMHOST.SYS"]
    rig.complete_and_repeat()
    assert not copy.exists()
    # By HOSTCTL's name Windows did not start through it: the file alone is replaced.
    plain = r"\SystemRoot\System32\drivers\WDMHOST.SYS"
    rig.reset("WINNT4")
    rig.set(r"System\Host", "ImagePath", plain, rig.reg.REG_EXPAND_SZ)
    rig.set(r"System\Host", "Start", 0, rig.reg.REG_DWORD)
    rig.invoke(point=STAGED, leaf="System/drivers/WDMHOST.SYS")
    assert rig.value(r"System\Host", "ImagePath") == plain and not copy.exists()
    rig.complete_and_repeat()
    assert rig.value(r"System\Host", "ImagePath") == plain
    # Setup's mark holds with the boot driver's name too.
    rig.reset("WINNT4")
    rig.set(ARP, "HostService", "1")
    rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
    host.write_bytes(b"altered")
    rig.expected_system["WDMHOST.B01"] = b"altered"
    rig.complete_and_repeat(NEW_RECEIPT)
    # A driver that cannot be read is no other's: the kit's copy stays too.
    for leaf in SYSTEM_DRIVERS:
        rig.reset("WINNT4")
        with locked(rig.scratch / "System" / "drivers" / leaf):
            rig.invoke(code=2)
        assert rig.bytes("HOST/" + leaf) == rig.old_programs["HOST/" + leaf] and rig.display_version() == rig.old_version
        rig.complete_and_repeat()
    # Another program's staged file of the plain name.
    rig.reset("WINNT4")
    foreign = host.with_name("STREAM.N16")
    foreign.write_bytes(b"another's")
    rig.expected_system["STREAM.N16"] = b"another's"
    rig.complete_and_repeat()
    # An unknown WINWDM.SYS: the recorded level decides.
    rig.reset("WINNT4", level="100")
    rig.put(BASE_DRIVER, b"unknown driver bytes")
    rig.invoke()
    assert "WINWDM.SYS has unrecognized bytes" in rig.log()
    assert rig.bytes(BASE_DRIVER) == NEW_BASE["100"]
    print("setup_upgrade_test: NT 4.0 and Windows 95 driver files, system copies and levels passed")


def system_names(rig):
    """Setup's three names in the system's DRIVERS folder with a file of another
    program: refused before anything is changed where Setup needs the name, and
    left where it does not and by the uninstaller."""
    folder = rig.scratch / "System" / "drivers"
    image = r"System32\drivers\WDMHOST.SYS"

    def boot_host():
        rig.reset("WINNT4")
        rig.set(r"System\Host", "ImagePath", image, rig.reg.REG_EXPAND_SZ)
        rig.set(r"System\Host", "Start", 0, rig.reg.REG_DWORD)

    for name, leaf in (*((stage, leaf) for leaf, stage in SYSTEM_STAGES.items()), (SYSTEM_SIDE, "WDMHOST.SYS")):
        for data in (b"another's", b"", new_driver(leaf)[:20]):
            boot_host()
            (folder / name).write_bytes(data)
            before = rig.snapshot(times=True), rig.registry(), rig.system_drivers()
            rig.invoke(code=2)
            assert (rig.snapshot(times=True), rig.registry(), rig.system_drivers()) == before, (name, data)
            assert "another program's file" in rig.log()
            (folder / name).unlink()
            rig.complete_and_repeat()
            # The driver is this kit's already: Setup does not need the name.
            boot_host()
            (folder / leaf).write_bytes(new_driver(leaf))
            (folder / name).write_bytes(data)
            rig.expected_system[name] = data
            rig.complete_and_repeat()
            rig.remove()
            assert (folder / name).read_bytes() == data, (name, data)
        for data in (new_driver(leaf), RELEASED_HOST):
            boot_host()
            rig.complete_and_repeat()
            (folder / name).write_bytes(data)
            rig.remove()
            assert rig.system_drivers() == rig.expected_system, ("the uninstaller removes the kit's own", name, data)
        # One that is held stays: nothing is left to delete it later.
        (folder / name).write_bytes(new_driver(leaf))
        with locked(folder / name, 1):
            rig.remove()
            assert (folder / name).read_bytes() == new_driver(leaf), name
    # Never the copy the service names.
    boot_host()
    rig.complete_and_repeat()
    (folder / SYSTEM_SIDE).write_bytes(new_driver("WDMHOST.SYS"))
    rig.set(r"System\Host", "ImagePath", r"System32\drivers" + "\\" + SYSTEM_SIDE, rig.reg.REG_EXPAND_SZ)
    rig.remove()
    assert (folder / SYSTEM_SIDE).exists()
    # A driver that Setup leaves or that is not there needs no name; a lost one
    # that the service names does.
    for leaf, stage in SYSTEM_STAGES.items():
        for live in (b"another's driver", None):
            rig.reset("WINNT4")
            rig.expected_system[stage] = b"another's"
            (folder / stage).write_bytes(b"another's")
            if live is None:
                (folder / leaf).unlink()
                del rig.expected_system[leaf]
            else:
                (folder / leaf).write_bytes(live)
                rig.expected_system[leaf] = live
            rig.complete_and_repeat()
    boot_host()
    (folder / "WDMHOST.SYS").unlink()
    (folder / SYSTEM_STAGES["WDMHOST.SYS"]).write_bytes(b"another's")
    before = rig.snapshot(times=True), rig.registry(), rig.system_drivers()
    rig.invoke(code=2)
    assert (rig.snapshot(times=True), rig.registry(), rig.system_drivers()) == before
    # What a repair's rollback goes by: made by this run, or a stage put back,
    # also when a new image went over that one.
    for lost, made in ((None, "1"), (new_driver("STREAM.SYS"), "0"), (RELEASED_HOST, "0")):
        rig.reset("WINNT4")
        if lost is not None:
            (folder / "STREAM.SYS").unlink()
            (folder / SYSTEM_STAGES["STREAM.SYS"]).write_bytes(lost)
        rig.invoke()
        assert (rig.scratch / "made.txt").read_text(encoding="ascii") == made, (lost, made)
        rig.completed()
    # A lost STREAM.SYS is not put back for a file that is not the kit's.
    rig.reset("WINNT4")
    (folder / "STREAM.SYS").unlink()
    (folder / SYSTEM_STAGES["STREAM.SYS"]).write_bytes(b"part")
    del rig.expected_system["STREAM.SYS"]
    rig.expected_system[SYSTEM_STAGES["STREAM.SYS"]] = b"part"
    rig.complete_and_repeat()
    print("setup_upgrade_test: other programs' files under Setup's names in DRIVERS passed")


def refused_and_damaged(rig):
    for missing_uninstaller in (False, True):
        # Another program's file, and a value that is not text.
        for foreign in (str(rig.scratch / "FOREIGN.386"), 1):
            rig.reset("WIN95")
            if missing_uninstaller:
                (rig.kit / UNINSTALLER).unlink()
            with rig.key(rig.base + "\\" + VXD) as key:
                rig.reg.DeleteValue(key, "StaticVxD")
            rig.set(VXD, "StaticVxD", foreign, rig.reg.REG_DWORD if foreign == 1 else None)
            before = rig.snapshot(times=True), rig.registry()
            rig.invoke(code=2)
            assert (rig.snapshot(times=True), rig.registry()) == before
    # A cut in Uninstall leaves the record without the value: it is written
    # again, for the first name where its file is this kit's, else for a file
    # put in place under the other, whichever of the two was registered.
    for active in VXD_NAMES:
        for first in ("old", "new", "gone"):
            # Nothing is staged, so nothing of that flushed, where the file is this kit's already.
            for fault in ("", "vxd-write") if first == "new" else ("", "flush", "vxd-write"):
                rig.reset("WIN95", active)
                with rig.key(rig.base + "\\" + VXD) as key:
                    rig.reg.DeleteValue(key, "StaticVxD")
                    if active == VXD_NAMES[1]:  # the key is there, with another value
                        rig.reg.SetValueEx(key, "Other", 0, rig.reg.REG_SZ, "1")
                level = {data: name for name, data in rig.old_vxds.items()}[rig.bytes(VXD_NAMES[0])]
                if first == "new":
                    rig.put(VXD_NAMES[0], NEW_VXDS[level])
                elif first == "gone":
                    (rig.kit / VXD_NAMES[0]).unlink()
                    rig.recorded_level(level)
                if fault:
                    rig.invoke(leaf=VXD_NAMES[first != "new"], fault=fault, code=2)
                    assert rig.display_version() == rig.old_version
                rig.invoke()
                name, data = rig.registered_image()
                assert (name, data) == (VXD_NAMES[first != "new"], NEW_VXDS[level]), (active, first, fault, name)
                assert rig.display_version() == NEW_VERSION
    for active in VXD_NAMES:
        rig.reset("WIN95", active)
        with locked(rig.kit / rig.inactive):
            rig.invoke(code=2)
            assert "Restart Windows and run Setup again" in rig.log()
        assert rig.registered_image() == (active, rig.old_vxd)
        assert rig.display_version() == rig.old_version
        rig.complete_and_repeat()
    for fault in ("flush", "vxd-write"):
        rig.reset("WIN95")
        rig.invoke(leaf=rig.inactive, fault=fault, code=2)
        assert rig.registered_image() == (rig.active, rig.old_vxd)
        assert rig.display_version() == rig.old_version
        rig.complete_and_repeat()

    leaf = "HOSTCTL.EXE"
    stage = rig.kit / staged_name(leaf, "N16")
    rig.reset()
    stage.mkdir()
    rig.invoke(leaf=leaf, code=2)
    assert stage.is_dir() and rig.bytes(leaf) == rig.old_programs[leaf]
    assert rig.display_version() == rig.old_version
    stage.rmdir()
    rig.complete_and_repeat()

    rig.reset()
    before = rig.snapshot(times=True), rig.registry()
    with locked(rig.kit / leaf):
        rig.invoke(code=2)
        assert "Close the program using" in rig.log()
    assert (rig.snapshot(times=True), rig.registry()) == before

    for system, fault in (("WINNT4", "flush"), ("WINNT4", "move"), ("WIN98", "compare"),
                          ("WIN98", "rename")):
        rig.reset(system)
        rig.invoke(leaf=leaf, fault=fault, code=2)
        assert rig.bytes(leaf) == rig.old_programs[leaf], (system, fault)
        assert not (rig.kit / staged_name(leaf, "O15")).exists()
        assert rig.display_version() == rig.old_version
        rig.complete_and_repeat()

    rig.reset()
    rig.put(stage.name, b"x" * len(PROGRAMS[leaf]))
    rig.complete_and_repeat()
    for name, data in rig.new_programs().items():
        rig.reset(new=True)
        rig.put(name, bytes([data[0] ^ 1]) + data[1:])
        rig.complete_and_repeat()

    for length in (None, 0, 1, len(rig.uninstaller) // 2, len(rig.uninstaller) - 1):
        rig.reset()
        if length is None:
            (rig.kit / UNINSTALLER).unlink()
        else:
            rig.put(UNINSTALLER, rig.uninstaller[:length])
        rig.complete_and_repeat()
    print("setup_upgrade_test: refusal, failed I/O and damaged-file cases passed")


def interrupted_swap(rig, system="WIN98", exe=SUITE, supplement=True):
    """A 98/Me supplement swap cut off after its first rename, then an upgrade
    whose uninstaller step fails: the supplement must be back all the same."""
    rig.reset(system)
    if supplement:
        rig.set(ARP, "Wdm120Supplement", 1, rig.reg.REG_DWORD)
    system_dir = rig.scratch / "System"
    if system_dir.exists():
        shutil.rmtree(system_dir)
    kept = system_dir / "WKW120.OLD"
    kept.mkdir(parents=True)
    for leaf in ("WKW120.VXD", "WKW120.SYS"):
        (kept / leaf).write_bytes(b"installed " + leaf.encode("ascii"))
    rig.invoke(exe=exe, leaf=UNINSTALLER, fault="flush", code=2)
    assert rig.display_version() == rig.old_version, system
    return (system_dir / "WKW120" / "WKW120.VXD").is_file() and not kept.exists()


def supplement_recovery(rig):
    assert interrupted_swap(rig), "an interrupted supplement swap was not put back before the failed step"
    # Not on NT 4.0: the supplement is a 98 and Me part.
    assert not interrupted_swap(rig, "WINNT4"), "NT 4.0 touched a 98 supplement folder"
    # Nor on 98 without the supplement chosen.
    assert not interrupted_swap(rig, supplement=False), "98 without the supplement touched its folder"
    shutil.rmtree(rig.scratch / "System")
    print("setup_upgrade_test: an interrupted 98 supplement swap is put back before any step that can fail")



MUTANTS = (
    "version-before-receipt.exe",
    "vxd-switch-before-stage.exe",
    "vxd-delete-old.exe",
    "uninstaller-late.exe",
    "stage-unverified.exe",
    "rename-without-restore.exe",
    "recover-late.exe",
    "system-name-any.exe",
    "system-name-late.exe",
    "system-made-in-place.exe",
    "system-lost-dropped.exe",
    "system-name-unneeded.exe",
)
RECOVER = ("  ${If} $Maintenance == 1\n  ${AndIf} $Wdm9x == 1\n  ${AndIf} $InstalledWdm120 == 1\n"
           "    Call Recover98Supplement\n  ${EndIf}\n")


def mutations(upgrade, upgrade95, extracted):
    macros, functions, version, base, vxd_line = extracted
    write_version = '    WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"\n'
    early_version = replace_one(version, "    Call PublishDesktopReceipt\n",
                                write_version + "    Call PublishDesktopReceipt\n")
    yield MUTANTS[0], (upgrade, upgrade95, (macros, functions, early_version, base, vxd_line))

    stage = '  StrCpy $UpgradeStage "$5.N16"\n  Call UpgradeStageFile\n'
    write_vxd = '  WriteRegStr ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" "StaticVxD" "$UpgradeLive"\n'
    fast_switch = replace_one(upgrade95, stage, write_vxd + stage)
    yield MUTANTS[1], (upgrade, fast_switch, extracted)

    active = "  StrCpy $Upgrade95Active $UpgradeLive\n"
    delete_old = replace_one(upgrade95, active, '  Delete "$Upgrade95Active"\n' + active)
    yield MUTANTS[2], (upgrade, delete_old, extracted)

    uninstaller = "    Call UpgradeUninstaller\n    IfErrors maintenance_failed\n"
    late_base = replace_one(base, uninstaller, "")
    tools = function(functions, "RefreshDesktopTools")
    late_tools = replace_one(tools, "  Return\n",
                             "  Call UpgradeUninstaller\n  IfErrors tools_failed\n  Return\n")
    late_functions = replace_one(functions, tools, late_tools)
    yield MUTANTS[3], (upgrade, upgrade95, (macros, late_functions, version, late_base, vxd_line))

    verified = "  Call SameFiles\n  IfErrors failed\n" + point(STAGE_COMPARED)
    yield MUTANTS[4], (replace_one(upgrade, verified, point(STAGE_COMPARED)), upgrade95, extracted)

    restore = '    Rename "$UpgradeHeld" "$UpgradeLive"\n'
    yield MUTANTS[5], (replace_one(upgrade, restore, ""), upgrade95, extracted)

    # 1.6 before the fix: recovery after the steps that can abort.
    yield MUTANTS[6], (upgrade, upgrade95, (macros, functions, version,
                                            replace_one(base, RECOVER, "") + RECOVER, vxd_line))

    # Any file under one of the names in the system's folder taken for the kit's.
    yield MUTANTS[7], (replace_one(upgrade, "  other:\n  StrCpy $SystemFound 0\n", "  other:\n  StrCpy $SystemFound 1\n"),
                       upgrade95, extracted)
    # The names not looked at before the first change.
    yield MUTANTS[8], (upgrade, upgrade95, (macros, functions, version,
                                            replace_one(base, "      Call CheckSystemNames\n", ""), vxd_line))
    # Written under its name in the system's folder.
    yield MUTANTS[9], (replace_one(upgrade, 't "$UpgradeWitness", t "$INSTDIR\\HOST\\WDMHOST.N16", i 1)',
                                   't "$UpgradeWitness", t "$SystemName", i 1)'), upgrade95, extracted)
    # The stage of a lost driver deleted before the driver is back.
    yield MUTANTS[10], (replace_one(upgrade, '  ${If} $SystemFound == 1\n  ${AndIfNot} ${FileExists} "$UpgradeLive"\n',
                                    '  ${If} $SystemFound == 2\n'), upgrade95, extracted)
    # A name asked for that the refresh does not need.
    yield MUTANTS[11], (replace_one(upgrade, "  StrCmp $SystemFound 1 0 names_${stem}\n", ""), upgrade95, extracted)


def mutation_cases(rig):
    exe = MUTANTS[0]
    rig.reset()
    rig.invoke(exe=exe, point=RECEIPT_FLUSHED, leaf=RECEIPT)
    assert rig.bytes(RECEIPT) == rig.old_receipt
    assert rig.display_version() != rig.old_version, f"DisplayVersion cut missed {exe}"

    exe = MUTANTS[1]
    rig.reset("WIN95")
    rig.invoke(exe=exe, point=STAGED, leaf=rig.inactive)
    assert rig.registered_image() != (rig.active, rig.old_vxd), f"pre-commit VxD cut missed {exe}"

    exe = MUTANTS[2]
    rig.reset("WIN95")
    rig.invoke(exe=exe, point=16, leaf=rig.inactive)
    assert rig.registered_image() == (rig.inactive, NEW_VXDS[rig.level])
    assert rig.bytes(rig.active) != rig.old_vxd, f"old VxD retention cut missed {exe}"

    exe = MUTANTS[3]
    rig.reset()
    rig.invoke(exe=exe, point=STAGED, leaf="HOSTCTL.EXE")
    assert rig.bytes(UNINSTALLER) == rig.old_programs[UNINSTALLER], f"uninstaller order cut missed {exe}"

    exe = MUTANTS[4]
    rig.reset()
    rig.invoke(exe=exe, leaf="HOSTCTL.EXE", fault="compare")
    assert rig.bytes("HOSTCTL.EXE") == (rig.scratch / "corrupt.bin").read_bytes(), f"compare case missed {exe}"

    exe = MUTANTS[5]
    rig.reset()
    rig.invoke(exe=exe, leaf="HOSTCTL.EXE", fault="rename", code=2)
    assert rig.bytes("HOSTCTL.EXE") is None, f"rename failure case missed {exe}"
    assert rig.bytes("HOSTCTL.O15") == rig.old_programs["HOSTCTL.EXE"]

    exe = MUTANTS[6]
    assert not interrupted_swap(rig, exe=exe), f"late supplement recovery missed {exe}"
    shutil.rmtree(rig.scratch / "System")

    folder = rig.scratch / "System" / "drivers"
    stage = folder / SYSTEM_STAGES["WDMHOST.SYS"]
    exe = MUTANTS[7]
    rig.reset("WINNT4")
    stage.write_bytes(b"another's")
    rig.invoke(exe=exe)
    assert not stage.exists(), f"a foreign stage missed {exe}"

    exe = MUTANTS[8]
    rig.reset("WINNT4")
    stage.write_bytes(b"another's")
    rig.invoke(exe=exe, code=2)
    assert stage.read_bytes() == b"another's"
    assert rig.bytes("HOSTCTL.EXE") != rig.old_programs["HOSTCTL.EXE"], f"the late refusal missed {exe}"

    exe = MUTANTS[9]
    rig.reset("WINNT4")
    rig.invoke(exe=exe, point=SYSTEM_MADE, leaf="System/drivers/WDMHOST.SYS")
    assert stage.exists(), f"the cut before the name missed {exe}"

    exe = MUTANTS[10]
    rig.reset("WINNT4")
    (folder / "WDMHOST.SYS").unlink()
    stage.write_bytes(RELEASED_HOST)
    rig.set(r"System\Host", "ImagePath", r"\SystemRoot\System32\drivers\WDMHOST.SYS", rig.reg.REG_EXPAND_SZ)
    rig.invoke(exe=exe, leaf="System/drivers/WDMHOST.SYS", fault="place", code=2)
    assert not (folder / "WDMHOST.SYS").exists() and not stage.exists(), f"the lost driver missed {exe}"

    exe = MUTANTS[11]
    rig.reset("WINNT4")
    (folder / "WDMHOST.SYS").write_bytes(b"another's driver")
    stage.write_bytes(b"another's")
    rig.invoke(exe=exe, code=2)
    assert "another program's file" in rig.log(), f"the unneeded name missed {exe}"
    print(f"setup_upgrade_test: {len(MUTANTS)} mutations caught")


def run_bundle(bundle, scratch, mutate_only):
    check_run_inputs(bundle)
    for version in RELEASES:
        print(f"setup_upgrade_test: upgrading {version} to {NEW_VERSION}")
        with tempfile.TemporaryDirectory(prefix="setup-upgrade-run-", dir=scratch) as directory:
            rig = Rig(Path(directory).resolve(), bundle, version)
            try:
                rig.reset()
                rig.invoke()
                rig.uninstaller = rig.bytes(UNINSTALLER)
                assert rig.uninstaller is not None and rig.uninstaller.startswith(b"MZ")
                rig.completed()
                if not mutate_only:
                    program_cuts(rig)
                    driver_cuts(rig)
                    system_names(rig)
                    winmm_copies(rig)
                    receipt_cuts(rig)
                    vxd_cuts(rig)
                    converter_beside(rig)
                    display_version_last(rig)
                    refused_and_damaged(rig)
                    unfinished_earlier_upgrade(rig)
                    supplement_recovery(rig)
                mutation_cases(rig)
            finally:
                rig.drop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--compile-only", action="store_true")
    modes.add_argument("--build", type=Path)
    modes.add_argument("--run", type=Path)
    parser.add_argument("--mutate", action="store_true", help="run just the mutation probes with --run")
    args = parser.parse_args()
    if args.mutate and args.run is None:
        parser.error("--mutate requires --run")
    if os.name != "nt":
        print("setup_upgrade_test: needs Windows, skipped")
        return 0
    scratch = os.environ.get("WINWDM_POLICY_SCRATCH")
    if args.run is not None:
        run_bundle(args.run.resolve(), scratch, args.mutate)
        return 0
    makensis = shutil.which(os.environ.get("MAKENSIS", COMPILER))
    if not makensis:
        parser.error("makensis is required to build the test")
    check_build_inputs()
    with tempfile.TemporaryDirectory(prefix="setup-upgrade-build-", dir=scratch) as directory:
        compile_bundle(makensis, Path(directory), args.build)
    return 0


if __name__ == "__main__":
    sys.exit(main())

