#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run DESKTOP Setup's own KMDF pair for Windows 95
(src/installer/setup_kmdf98.nsh, its Windows 95 insertion; design record
0123, section 5) with the registry moved under HKCU and the kit's folder in
a scratch tree: installation, repeats, every interruption point, upgrade,
the preconditions, an earlier kit's Route = microsoft and removal.

The 98 family's harness (setup_kmdf98_test.py) supplies the registry rig;
this one compiles the Windows 95 values (KMDF95.NSH) and holds Setup to
what WINWDM.386 reads (src/kernel/vxd_libinit.h): the metadata's four
values only, no service key, no library registration, the route own.

Build on Windows with a compiler. Use --build DIR to prepare a portable
test bundle, --run DIR on a Windows test machine, or --compile-only to
check compilation without executing the installers."""

import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
# Beside this file in a bundle (--build), else in src/qa (make runs a copy in src/build).
_K98 = next(path for path in (HERE / "setup_kmdf98_test.py", HERE.parent / "qa" / "setup_kmdf98_test.py")
            if path.is_file())
_spec = importlib.util.spec_from_file_location("setup_kmdf98_test", _K98)
k98 = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(k98)

SRC = k98.SRC
INSTALLER = k98.INSTALLER
BASE = "Software\\WinwdmK95Test" + k98.TOKEN
KIT = BASE + "\\Kit"
VXD = BASE + "\\Vxd"
CONTROL = BASE + "\\System\\CurrentControlSet\\Control\\WkWdf"
SERVICE = BASE + "\\System\\CurrentControlSet\\Services\\WkWdf01000"
MS_VERSIONS = BASE + "\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"
MS_SERVICE = BASE + "\\System\\CurrentControlSet\\Services\\Wdf01000"
FILES = k98.FILES
OLD_FILES = k98.OLD_FILES
IDENT = "K95TEST1"
# Points 2 to 7 of an installation; 5 is Windows 95's place of the 98
# family's service key and library registration.
POINTS = range(2, 8)
REFRESH_POINTS = (3, 4, 5, 6, 7, *range(10, 21))
STOPS = (1, *POINTS, *REFRESH_POINTS, 41, 42)

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "KMDF 95 test"
OutFile "k95.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WinVer.nsh"
!include "Sections.nsh"
!define ARP "Kit"
!define KMDF98_HROOT HKCU
!define KMDF98_HROOT_HANDLE 0x80000001
!define KMDF98_PREFIX "Software\WinwdmK95Test\"
!define KMDF95_VXD_KEY "Software\WinwdmK95Test\Vxd"
!define KMDF98_WININIT "$EXEDIR\WININIT.INI"
!define KMDF98_ASIDE "$EXEDIR"
!define KMDF98_LOG "$EXEDIR\setup.log"
!define KMDF98_TEST_STOP
!define KMDF_OWN_95
@LOCKED@
!include "KMDF95.NSH"
!define KMDF95_LOADER "WDFLDR.SYS"
!define KMDF95_LIBRARY "WDF01000.SYS"
Var KmdfResult
Var KmdfOwnRecord
Var KmdfLegacyActive
Var KmdfLegacyPrior
Var KmdfLegacyFound
Var KmdfLegacyUnwanted
Var KmdfInstalled
Var KmdfRequested
Var KmdfRemoveRequested
Var KmdfOwnArch
Var Kmdf98Version
Var Approximate
Var LevelSystem
Var KmdfExplicit
Var Kmdf98Record
Var Kmdf98Error
Var Kmdf98Made
Var Kmdf98Why
Var Kmdf98Pending
Var Kmdf98Stop
Var TestOp
Var SetupFlushStatus
@FLUSH@
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!define WININIT_WAIT 300
!include "setup_wininit.nsh"
!insertmacro WininitCopyFunction ""
!insertmacro WininitCopyFunction "un."
!include "setup_kmdf98.nsh"
Function AppendSetupLog
  Exch $0
  Push $1
  FileOpen $1 "$EXEDIR\setup.log" a
  FileSeek $1 0 END
  FileWrite $1 "$0$\r$\n"
  FileClose $1
  Pop $1
  Pop $0
FunctionEnd
Function un.AppendSetupLog
  Pop $0
FunctionEnd
Function .onInit
  ${GetParameters} $0
  StrCpy $LevelSystem "WIN95"
  ${GetOptions} $0 "/OP=" $TestOp
  ${GetOptions} $0 "/STOP=" $Kmdf98Stop
  ${GetOptions} $0 "/EXPLICIT=" $KmdfExplicit
  ${GetOptions} $0 "/CUT=" $Kmdf98Cut
  ${GetOptions} $0 "/FAULT=" $Kmdf98Fault
  ReadRegStr $INSTDIR HKCU "Software\WinwdmK95Test\Kit" "InstallLocation"
FunctionEnd
Section "-kmdf" SecKmdf
SectionEnd
Section "-wdm120" SecWdm120
SectionEnd
; An earlier kit's Microsoft pair (setup_kmdf_legacy_test.py has its cases):
; no record of one here, so the helper never runs.
!define KMDF_HELPER "WDFLDR.SYS"
!define KMDF_HELPER_SHA256 none
!insertmacro KmdfSha256Function "un."
!include "setup_redist.nsh"
!include "setup_kmdf_legacy.nsh"
Section
  StrCpy $Kmdf98Error ""
  ${If} $TestOp == "remove"
    Call Kmdf98Remove
  ${ElseIf} $TestOp == "uninstall"
    ; The uninstaller's part: the removal, then what it keeps past the kit's key.
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 +2
      Call Kmdf98KeepLeftover
  ${ElseIf} $TestOp == "destination"
    Call CheckInstallDestination
  ${ElseIf} $TestOp == "leftonly"
    ; What a fresh Setup finds in the kit folder (CheckInstallDestination).
    Call Kmdf98LeftOnly
    StrCpy $KmdfResult $0
  ${ElseIf} $TestOp == "preflight"
    Call Kmdf95Preflight
  ${Else}
    ; (as the base section has read it, KmdfLegacyGate)
    Call KmdfLegacyRead
    Call Kmdf95Install
  ${EndIf}
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "$KmdfResult|$Kmdf98Error"
  IfRebootFlag 0 +2
    FileWrite $0 "|restart"
  FileClose $0
SectionEnd
Function .onInstSuccess
  Call Kmdf98RestartAsked
FunctionEnd
Section "-un"
  WriteUninstaller "$EXEDIR\unused.exe"
SectionEnd
@UNINSTALL@
; Desktop Setup's own check of a first installation's folder, as it stands.
!define KMDF_OWN_PAIR
!define L95
Var RepairInstall
Var UpgradeFrom
Var ReceiptVersion
Var RecoveredHost
Function ReadDesktopReceipt
  StrCpy $R0 ""
FunctionEnd
Function CheckLegacySetup
  StrCpy $0 0
FunctionEnd
Function OnlyLegacyCngStage
  StrCpy $0 0
FunctionEnd
@DESTINATION@
'''


def nsh(ident, files=FILES):
    lines = ["!define KMDF95_BUILD " + ident]
    for leaf, short in (("WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "LIB")):
        data = files[leaf]
        lines += ["!define KMDF95_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF95_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper())]
    return "\r\n".join(lines) + "\r\n"


def compile_program(makensis, scratch):
    for leaf, data in FILES.items():
        (scratch / leaf).write_bytes(data)
    for name in ("setup_sha256.nsh", "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_redist.nsh",
                 "setup_wininit.nsh"):
        k98.copied(name, scratch / name)
    (scratch / "KMDF95.NSH").write_text(nsh(IDENT).replace("\r\n", "\n"), encoding="ascii", newline="\r\n")
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    locked = [line for line in kmdf.splitlines()
              if line.startswith(("!define KMDF_LOCKED ", "!define KMDF_RESTART ", "!define KMDF_UNINSTALL_RESTART ",
                               "!define KMDF_LEGACY_UNMARKED "))]
    assert len(locked) == 4
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    flush = desktop[desktop.index("!macro FlushSetupPath "):desktop.index("!macro FlushSetupVolume ")] + k98.drive(CONTROL)
    program = PROGRAM.replace("@LOCKED@", "\n".join(locked)).replace("@FLUSH@", flush)
    program = program.replace("@UNINSTALL@", k98.uninstall_part(desktop))
    start = desktop.index("; A kit that carries the own KMDF of Windows 95, 98 FE, SE or Me (KMDF_OWN_95\n")
    ready = "  destination_ready:\n!endif\n"
    gate = desktop[start:desktop.index(ready, start) + len(ready)] + "  StrCpy $KmdfResult ready\nFunctionEnd\n"
    for old, new in (('StrCpy $INSTDIR "$WINDIR\\WINWDM"', "; (the harness's folder)"),
                     ('ReadRegStr $0 HKLM "${ARP}" "UninstallString"', 'StrCpy $0 ""'),
                     ('"${KIT_VERSION}$\\r$\\n"', '"none"')):
        assert gate.count(old) == 1, old
        gate = gate.replace(old, new)
    assert "HKLM" not in gate, gate
    vxd = desktop[desktop.index("Function ${prefix}IsVxd\n"):]
    gate = vxd[:vxd.index("FunctionEnd\n") + len("FunctionEnd\n")].replace("${prefix}", "") + gate
    program = program.replace("@DESTINATION@", gate)
    program = k98.keyed(program, "WinwdmK95Test", scratch)
    (scratch / "k95.nsi").write_text(program, encoding="ascii", newline="\r\n")
    subprocess.run([makensis, "/V2", "k95.nsi"], cwd=scratch, check=True,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    # The previous build's Setup (k98.OLD_ID, its own images), beside it.
    old = scratch / "old"
    old.mkdir(exist_ok=True)
    for leaf, data in k98.OLD_BYTES.items():
        (old / leaf).write_bytes(data)
    for name in ("setup_sha256.nsh", "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_redist.nsh",
                 "setup_wininit.nsh"):
        k98.copied(name, old / name)
    (old / "KMDF95.NSH").write_text(nsh(k98.OLD_ID, files=k98.OLD_BYTES).replace("\r\n", "\n"),
                                    encoding="ascii", newline="\r\n")
    (old / "k95.nsi").write_text(program.replace('OutFile "k95.exe"', 'OutFile "..\\k95old.exe"'),
                                 encoding="ascii", newline="\r\n")
    subprocess.run([makensis, "/V2", "k95.nsi"], cwd=old, check=True,
                   creationflags=subprocess.CREATE_NO_WINDOW)


class Rig(k98.Rig):
    def __init__(self, scratch, kit):
        super().__init__(scratch, kit)
        self.ident = IDENT

    def drop(self, path=BASE):
        super().drop(path)

    def registry(self, path=BASE, times=False):
        return super().registry(path, times)

    def set_kind(self, path, name, data, kind):
        key = self.key(path, True)
        self.reg.SetValueEx(key, name, 0, kind, data)
        key.Close()

    def relocate(self, folder):
        super().relocate(folder)
        self.set(VXD, "StaticVxD", str(folder) + "\\WINWDM.386")

    def reset(self, location=None):
        self.clear_wininit()
        self.drop()
        shutil.rmtree(self.kit, ignore_errors=True)
        self.kit.mkdir()
        location = location or str(self.kit)
        self.set(KIT, "InstallLocation", location)
        self.set(VXD, "StaticVxD", location + "\\WINWDM.386")

    def microsoft(self):
        """Microsoft's pair as WKWDFX registers and lays it (record 0084)."""
        self.set(MS_VERSIONS, "Service", "Wdf01000")
        self.set(MS_SERVICE, "ImagePath", str(self.kit / "WKWDF" / "WDF01000.SYS"))
        folder = self.kit / "WKWDF"
        folder.mkdir(exist_ok=True)
        for leaf in FILES:
            (folder / leaf).write_bytes(b"microsoft " + leaf.encode("ascii"))

    exe = "k95.exe"
    old_exe = "k95old.exe"
    control = CONTROL
    kitkey = KIT

    def refresh_fixture(self, registry_damage=False):
        self.reset()
        assert self.run(restart=True) == "|"
        for leaf, data in OLD_FILES.items():
            (self.folder() / leaf).write_bytes(data)
        if registry_damage:
            self.set(CONTROL + "\\Builds\\" + self.ident, "WdfLdrSize", 1)

    def failed_refresh(self, stop):
        assert self.run(stop=stop, restart=False).startswith("Setup could not refresh")
        assert self.value(KIT, "Kmdf98Setup") == "installed"
        # A failed commit puts the selection back (stops 36 and 99 write it).
        assert self.value(CONTROL, "Route") == "own" and self.value(CONTROL, "ActiveBuild") == self.ident, stop
        for leaf, data in FILES.items():
            assert (self.folder() / leaf).read_bytes() in (OLD_FILES[leaf], data), (stop, leaf)
        assert self.run() == "|"
        self.installed()
        assert set(self.files()) == set(FILES)

    def installed(self):
        ident = self.ident
        assert self.value(KIT, "Kmdf98Setup") == "installed"
        assert self.value(KIT, "Kmdf98Build") == ident
        assert self.value(KIT, "Kmdf98Created") == 0, self.value(KIT, "Kmdf98Created")
        assert self.value(CONTROL, "Route") == "own" and self.value(CONTROL, "ActiveBuild") == ident
        builds = CONTROL + "\\Builds\\" + ident
        values = self.registry(builds)[builds][0]
        # WINWDM.386's four values and no other (record 0123, section 3.1).
        assert set(values) == {"WdfLdrSize", "Wdf01000Size", "WdfLdrSha256", "Wdf01000Sha256"}, values
        assert values["WdfLdrSize"] == (len(FILES["WDFLDR.SYS"]), self.reg.REG_DWORD)
        assert values["Wdf01000Size"] == (len(FILES["WDF01000.SYS"]), self.reg.REG_DWORD)
        assert values["WdfLdrSha256"] == (hashlib.sha256(FILES["WDFLDR.SYS"]).digest(), self.reg.REG_BINARY)
        assert values["Wdf01000Sha256"] == (hashlib.sha256(FILES["WDF01000.SYS"]).digest(), self.reg.REG_BINARY)
        assert self.key(SERVICE) is None and self.key(CONTROL + "\\Kmdf") is None
        for leaf, data in FILES.items():
            assert (self.folder() / leaf).read_bytes() == data, leaf

    def clean(self):
        self.finish_removal()
        for name in ("Kmdf98Setup", "Kmdf98Build", "Kmdf98Created", "KmdfRegistrationMissing",
                     "Kmdf98Next", "Kmdf98Retired"):
            assert self.value(KIT, name) is None, name
        assert self.key(CONTROL) is None, "Control\\WkWdf left"
        assert self.key(SERVICE) is None
        assert not (self.kit / "KMDF").exists()

    def log(self):
        path = self.scratch / "setup.log"
        return path.read_text(encoding="ascii") if path.exists() else ""


def cases(rig):
    count = 0
    log = rig.scratch / "setup.log"
    # A fresh install, a repeat, removal.
    rig.reset()
    log.unlink(missing_ok=True)
    assert rig.run(restart=True) == "|"
    rig.installed()
    assert "KMDF: configured route own, build %s;" % IDENT in rig.log()
    files, registry = rig.files(), rig.registry(times=True)
    log.unlink()
    assert rig.run(restart=False) == "|"
    assert rig.files() == files and rig.registry(times=True) == registry
    assert "KMDF: configured route own, build %s;" % IDENT in rig.log()
    assert rig.run("remove") == "|"
    rig.clean()
    count += 3
    rig.reset()
    count += k98.saved_first(rig, KIT)
    count += k98.cut_cases(rig, "95", KIT, CONTROL)
    # The base section's alternate VxD name: the loader takes the folder of
    # either (vxd_modlib.h, WkLibFolder).
    rig.reset()
    rig.set(VXD, "StaticVxD", str(rig.kit) + "\\WINWDMB.386")
    # (A StaticVxD of another type than REG_SZ is the loader's fallback, not
    # this folder: refused.)
    saved = rig.registry(VXD)
    rig.set_kind(VXD, "StaticVxD", str(rig.kit) + "\\WINWDM.386", rig.reg.REG_EXPAND_SZ)
    out = rig.run()
    assert out.startswith("The own KMDF for Windows 95 was not installed: WINWDM.386 is not registered"), out
    rig.set(VXD, "StaticVxD", str(rig.kit) + "\\WINWDMB.386")
    assert rig.registry(VXD) == saved
    assert rig.run(restart=True) == "|"
    rig.installed()
    assert rig.run("remove") == "|"
    count += 1
    # A long-name folder is WINWDM.386's as much as an 8.3 one.
    rig.reset(location=str(rig.kit / "Program Files (x86)" / "RDC WinWDM"))
    (rig.kit / "Program Files (x86)" / "RDC WinWDM").mkdir(parents=True)
    rig.kit, kit = rig.kit / "Program Files (x86)" / "RDC WinWDM", rig.kit
    try:
        assert rig.run(restart=True) == "|"
        rig.installed()
        assert rig.run("remove") == "|"
        rig.finish_removal()
        assert not (rig.kit / "KMDF").exists()
    finally:
        rig.kit = kit
    count += 1
    # A first Setup over what a full uninstall left, before and after the
    # restart, through desktop Setup's own check; over anything else refused.
    rig.reset()
    assert rig.run() == "|"
    rig.uninstall()
    assert rig.run("destination") == "ready|"
    rig.restart()
    assert rig.folder().is_dir() and rig.run("destination") == "ready|"
    (rig.kit / "OTHER.TXT").write_bytes(b"other")
    assert rig.run_code("destination") == 2
    count += 1
    # A kit folder known by its long name and by its 8.3 alias keeps one
    # cleanup record: uninstalled under one spelling with its queue write
    # lost, a Setup under the other takes it over.
    import ctypes
    for alias_first in (False, True):
        rig.reset()
        folder = rig.kit / "Long Kit Folder"
        folder.mkdir()
        buffer = ctypes.create_unicode_buffer(300)
        assert ctypes.windll.kernel32.GetShortPathNameW(str(folder), buffer, 300)
        spellings = [folder, Path(buffer.value)]
        assert str(spellings[1]) != str(folder), "8.3 names are off on this volume"
        if alias_first:
            spellings.reverse()
        rig.kit, kit = spellings[0], rig.kit
        try:
            rig.relocate(spellings[0])
            assert rig.run() == "|"
            rig.uninstall(46)
            assert not rig.pending()
            rig.relocate(spellings[1])
            rig.kit = spellings[1]
            assert rig.run() == "|", alias_first
            rig.installed()
            assert rig.run("remove") == "|"
            rig.clean()
        finally:
            rig.kit = kit
        count += 1
    # A short-path NUL= entry for an image that is gone, under a long kit
    # folder (the build's folder gone too): refused before any write.
    rig.reset()
    folder = rig.kit / "Long Kit Folder"
    folder.mkdir()
    rig.kit, kit = folder, rig.kit
    try:
        rig.relocate(folder)
        rig.queue_short(rig.folder() / "WDFLDR.SYS")
        assert not any(str(rig.folder()).lower() in path for path in rig.pending())
        before = rig.registry()
        assert "Restart Windows, then run Setup again." in rig.run()
        assert rig.run("preflight").endswith("run Setup again.")
        assert rig.registry() == before and not rig.folder().exists()
        rig.clear_wininit()
        assert rig.run() == "|"
        rig.installed()
    finally:
        rig.kit = kit
    count += 1
    # A move of an image, or of another file into its place, named by its long
    # and its short path under a long kit folder.
    for line in ("%s.BAK=%s", "%s=C:\\OTHER.SYS", "C:\\BACKUP.SYS=%s"):
        for short in (False, True):
            rig.reset()
            folder = rig.kit / "Long Kit Folder"
            folder.mkdir()
            alias = ctypes.create_unicode_buffer(300)
            assert ctypes.windll.kernel32.GetShortPathNameW(str(folder), alias, 300)
            assert alias.value.lower() != str(folder).lower(), "8.3 names are off on this volume"
            rig.kit, kit = folder, rig.kit
            try:
                rig.relocate(folder)
                image = rig.folder() / "WDF01000.SYS"
                if short:
                    image = Path(alias.value) / image.relative_to(folder)
                k98.moved_image(rig, line, str(image))
            finally:
                rig.kit = kit
            count += 1
    # Every interruption point: a rerun completes it, a removal cleans it.
    for point in POINTS:
        for then in ("install", "remove"):
            rig.reset()
            rig.run(stop=point)
            assert rig.value(KIT, "Kmdf98Setup") == "pending"
            assert rig.run(then) == "|"
            if then == "install":
                rig.installed()
                assert rig.run("remove") == "|"
            rig.clean()
            count += 1
    # A refresh cut anywhere keeps a whole file under each name, or its held
    # copy; the next run finishes it.
    for point in REFRESH_POINTS:
        for then in ("install", "remove"):
            rig.refresh_fixture(registry_damage=point in (4, 5, 6, 7, 17, 18, 19))
            rig.run(stop=point)
            assert rig.value(KIT, "Kmdf98Setup") == "installed"
            for leaf, data in FILES.items():
                live = rig.folder() / leaf
                if live.exists():
                    assert live.read_bytes() in (OLD_FILES[leaf], data), (point, leaf)
                else:
                    assert live.with_suffix(".O15").read_bytes() == OLD_FILES[leaf]
            if point in (10, 12, 14, 15):
                leaf = "WDFLDR" if point in (10, 14) else "WDF01000"
                (rig.folder() / (leaf + ".N16")).write_bytes(b"partial")
            assert rig.run(then) == "|"
            if then == "install":
                rig.installed()
                assert set(rig.files()) == set(FILES)
                assert rig.run(restart=False) == "|"
                assert rig.run("remove") == "|"
            rig.clean()
            count += 1
    for stop in range(30, 36):
        rig.refresh_fixture()
        rig.failed_refresh(stop)
        rig.reset()
        assert rig.run(stop=stop, restart=False).startswith("Setup could not install")
        rig.clean()
        count += 2
    for stop in (36, 99):
        rig.refresh_fixture(registry_damage=True)
        rig.failed_refresh(stop)
        count += 1
    # An absent Route or an absent or changed digest fails and rolls back.
    for stop, value in ((99, "Route"), (98, "WdfLdrSha256"), (97, "WdfLdrSha256")):
        rig.reset()
        out = rig.run(stop=stop)
        assert out.startswith("Setup could not register the own KMDF for Windows 95"), out
        assert f"{value} did not read back" in out, out
        rig.clean()
        count += 1
    # A repair: a deleted file comes back.
    rig.reset()
    rig.run()
    (rig.folder() / "WDFLDR.SYS").unlink()
    assert rig.run() == "|"
    rig.installed()
    count += 1
    # Upgrade from another build: published before the replaced build is
    # retired (k98.upgrade_cases).
    def old_fixture():
        rig.reset()
        old = rig.kit / "KMDF" / k98.OLD_ID
        old.mkdir(parents=True)
        for leaf, data in k98.OLD_BYTES.items():
            (old / leaf).write_bytes(data)
        for name, data in (("Kmdf98Setup", "installed"), ("Kmdf98Build", k98.OLD_ID), ("Kmdf98Created", 0)):
            rig.set(KIT, name, data)
        rig.metadata(k98.OLD_ID, extra=False, files=k98.OLD_BYTES)
        rig.set(CONTROL, "ActiveBuild", k98.OLD_ID)
        rig.set(CONTROL, "Route", "own")
    count += k98.upgrade_cases(rig, KIT, CONTROL, old_fixture, rig.installed, extra=False)
    # The incoming build's key or folder is foreign beside a record too.
    for plant in ("key", "folder"):
        old_fixture()
        if plant == "key":
            rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)
        else:
            rig.folder().mkdir(parents=True)
            (rig.folder() / "WDFLDR.SYS").write_bytes(b"other")
        assert rig.run().startswith("The own KMDF for Windows 95 was not installed: a KMDF selection"), plant
        assert rig.value(KIT, "Kmdf98Build") == k98.OLD_ID and rig.value(KIT, "Kmdf98Next") is None
        count += 1
    count += k98.legacy_cases(rig, KIT, CONTROL, rig.installed)
    # Microsoft's pair as WKWDFX laid and registered it is not Setup's to
    # change here: the own route is installed beside it and removed again.
    rig.reset()
    rig.microsoft()
    rig.set(CONTROL, "Route", "microsoft")
    others = [rig.registry(path) for path in (MS_VERSIONS, MS_SERVICE)]
    pair = {leaf: (rig.kit / "WKWDF" / leaf).read_bytes() for leaf in FILES}
    for op, check in (("install", rig.installed), ("remove", rig.clean)):
        assert rig.run(op) == "|"
        check()
        assert [rig.registry(path) for path in (MS_VERSIONS, MS_SERVICE)] == others, op
        assert {leaf: (rig.kit / "WKWDF" / leaf).read_bytes() for leaf in FILES} == pair, op
    count += 1
    # Preconditions: refused with a switch, left out by default; no change.
    long_folder = "C:\\" + "\\".join(["Folder" + "x" * 20] * 9)
    refusals = [
        ("static vxd", {}, lambda: rig.set(VXD, "StaticVxD", "C:\\OTHER\\WINWDM.386")),
        ("no static vxd", {}, lambda: rig.drop(VXD)),
        ("static vxd below", {}, lambda: rig.set(VXD, "StaticVxD", str(rig.kit) + "\\SUB\\WINWDM.386")),
        ("root", dict(location="C:"), None),
        ("trailing backslash", dict(location=str(rig.kit) + "\\"), None),
        ("not ascii", dict(location=str(rig.kit.parent / "KIT\u00e9")), None),
        ("too long", dict(location=long_folder), None),
        ("route", {}, lambda: rig.set(CONTROL, "Route", "other")),
        ("microsoft beside a build", {}, lambda: (rig.set(CONTROL, "Route", "microsoft"),
                                                  rig.set(CONTROL, "ActiveBuild", "K2222222"))),
        ("own route", {}, lambda: rig.set(CONTROL, "Route", "own")),
        ("active", {}, lambda: rig.set(CONTROL, "ActiveBuild", "K2222222")),
        ("builds", {}, lambda: rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)),
        ("folder", {}, lambda: (rig.folder().mkdir(parents=True),
                                (rig.folder() / "WDF01000.SYS").write_bytes(b"other"))),
        # A staging name Setup would rename or delete is not Setup's either.
        ("staging", {}, lambda: (rig.folder().mkdir(parents=True),
                                 (rig.folder() / "WDFLDR.O15").write_bytes(b"other"))),
    ]
    for label, reset, action in refusals:
        for explicit in (1, 0):
            rig.reset(**reset)
            if action:
                action()
            result = rig.run(explicit=explicit)
            reason = result.split("|", 1)[1]
            assert reason, label
            assert result.startswith("The own KMDF for Windows 95 was not installed") == (bool(explicit) or "microsoft" in label), label
            assert rig.value(KIT, "Kmdf98Setup") is None, label
            if label not in ("folder", "staging"):
                assert not rig.folder().exists(), label
            count += 1
    # The record's own route and build may be absent or ours; another is foreign.
    rig.reset()
    rig.run()
    rig.set(CONTROL, "Route", "other")
    assert rig.run().startswith("The own KMDF for Windows 95 was not installed")
    assert rig.value(CONTROL, "Route") == "other"
    rig.set(CONTROL, "Route", "own")
    count += 1
    # A Route the record does not own is kept: no build of ours beside it.
    rig.reset()
    rig.run()
    rig.set(CONTROL, "ActiveBuild", "K2222222")
    rig.set(CONTROL, "Route", "own")
    assert rig.run("remove") == "|"
    assert rig.value(CONTROL, "Route") == "own" and rig.value(CONTROL, "ActiveBuild") == "K2222222"
    rig.finish_removal()
    assert rig.value(CONTROL, "Route") == "own" and rig.value(CONTROL, "ActiveBuild") == "K2222222"
    assert rig.value(KIT, "Kmdf98Setup") is None and not rig.folder().exists()
    count += 1
    # A file in use changes nothing: removal never deletes an image itself.
    rig.reset()
    rig.run()
    handle = open(rig.folder() / "WDF01000.SYS", "rb")
    try:
        assert rig.run("remove") == "|"
        assert rig.value(KIT, "Kmdf98Setup") == "retired" and rig.queued(rig.folder() / "WDF01000.SYS")
    finally:
        handle.close()
    rig.clean()
    count += 1
    return count


def run_bundle(scratch):
    if not (scratch / "k95.exe").is_file():
        raise FileNotFoundError(scratch / "k95.exe")
    anchor = Path(tempfile.gettempdir()).anchor
    kit = Path(anchor) / ("K95" + secrets.token_hex(3)[:5].upper())
    kit.mkdir()
    rig = Rig(scratch, kit)
    try:
        count = cases(rig)
        print("setup_kmdf95_test: %d runtime cases passed" % count)
    except Exception:
        rig.report()
        raise
    finally:
        rig.drop()
        shutil.rmtree(kit, ignore_errors=True)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--compile-only", action="store_true")
    mode.add_argument("--build", type=Path)
    mode.add_argument("--run", type=Path)
    args = parser.parse_args()
    if os.name != "nt":
        print("setup_kmdf95_test: needs Windows, skipped")
        return 0
    if args.run is not None:
        return run_bundle(args.run.resolve())
    makensis = shutil.which("makensis")
    if not makensis:
        print("setup_kmdf95_test: needs the compiler to build, skipped")
        return 1 if args.compile_only or args.build is not None else 0
    if args.build is not None:
        scratch = args.build.resolve()
        scratch.mkdir(parents=True, exist_ok=True)
        compile_program(makensis, scratch)
        shutil.copyfile(__file__, scratch / "setup_kmdf95_test.py")
        shutil.copyfile(_K98, scratch / "setup_kmdf98_test.py")
        print("setup_kmdf95_test: compiled")
        return 0
    with tempfile.TemporaryDirectory(prefix="kmdf95-setup-") as path:
        scratch = Path(path)
        compile_program(makensis, scratch)
        if args.compile_only:
            print("setup_kmdf95_test: compiled")
            return 0
        return run_bundle(scratch)


if __name__ == "__main__":
    sys.exit(main())
