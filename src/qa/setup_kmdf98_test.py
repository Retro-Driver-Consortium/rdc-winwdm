#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run DESKTOP Setup's own KMDF cold payload for Windows 98 SE and
Me (src/installer/setup_kmdf98.nsh, design record 0146) with the registry
moved under HKCU and the kit's folder in a scratch tree: installation,
repeats, every interruption point, upgrade, the preconditions and removal.

Windows with makensis only. It runs silent installer programs, so lanes run it
once at the cut (--compile-only compiles without running)."""

import hashlib
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
BASE = "Software\\WinwdmK98Test"
KIT = BASE + "\\Kit"
CONTROL = BASE + "\\System\\CurrentControlSet\\Control\\WkWdf"
SERVICE = BASE + "\\System\\CurrentControlSet\\Services\\WkWdf01000"
VERSIONS = CONTROL + "\\Kmdf\\KmdfLibrary\\Versions\\1"
FILES = {"WDFLDR.SYS": b"loader " * 300, "WDF01000.SYS": b"framework " * 900, "WKDPROV.SYS": b"detector " * 40}
VXD = b"cold vxd " * 100
POINTS = range(2, 8)

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "KMDF 98 test"
OutFile "k98.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WinVer.nsh"
!define ARP "Kit"
!define KMDF98_HROOT HKCU
!define KMDF98_HROOT_HANDLE 0x80000001
!define KMDF98_PREFIX "Software\WinwdmK98Test\"
!define KMDF98_VXD_PATH "$EXEDIR\WKW120.VXD"
!define KMDF98_TEST_STOP
!define KMDF_OWN_98
@LOCKED@
!include "KMDF98.NSH"
!define KMDF98_LOADER "WDFLDR.SYS"
!define KMDF98_LIBRARY "WDF01000.SYS"
!define KMDF98_PROVIDER "WKDPROV.SYS"
Var KmdfResult
Var KmdfExplicit
Var Kmdf98Record
Var Kmdf98Error
Var Kmdf98Made
Var Kmdf98Why
Var Kmdf98Stop
Var TestOp
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!include "setup_kmdf98.nsh"
Function AppendSetupLog
  Exch $0
  Push $1
  FileOpen $1 "$EXEDIR\setup.log" a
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
  ${GetOptions} $0 "/OP=" $TestOp
  ${GetOptions} $0 "/STOP=" $Kmdf98Stop
  ${GetOptions} $0 "/EXPLICIT=" $KmdfExplicit
  ReadRegStr $INSTDIR HKCU "Software\WinwdmK98Test\Kit" "InstallLocation"
FunctionEnd
Section
  StrCpy $Kmdf98Error ""
  ${If} $TestOp == "remove"
    Call Kmdf98Remove
  ${Else}
    Call Kmdf98Install
  ${EndIf}
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "$KmdfResult|$Kmdf98Error"
  ${If} $Kmdf98Why != ""
    IfRebootFlag 0 +2
      FileWrite $0 "|restart"
  ${EndIf}
  FileClose $0
SectionEnd
Section "-un"
  WriteUninstaller "$EXEDIR\unused.exe"
SectionEnd
Section "Uninstall"
  Call un.Kmdf98Remove
SectionEnd
'''


def nsh(ident, entry=4096, image=8192):
    lines = ["!define KMDF98_BUILD " + ident]
    for leaf, short in (("WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "LIB"), ("WKDPROV.SYS", "PROV")):
        data = FILES[leaf]
        lines += ["!define KMDF98_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF98_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper())]
    for short in ("LDR", "LIB"):
        lines += ["!define KMDF98_%s_ENTRY %d" % (short, entry), "!define KMDF98_%s_IMAGE %d" % (short, image)]
    lines += ["!define KMDF98_VXD_SIZE %d" % len(VXD),
              "!define KMDF98_VXD_SHA " + hashlib.sha256(VXD).hexdigest().upper()]
    return "\r\n".join(lines) + "\r\n"


class Rig:
    def __init__(self, makensis, scratch, kit):
        import winreg
        self.reg = winreg
        self.scratch, self.kit = scratch, kit
        for leaf, data in FILES.items():
            (scratch / leaf).write_bytes(data)
        for name in ("setup_sha256.nsh", "setup_kmdf98.nsh"):
            shutil.copyfile(INSTALLER / name, scratch / name)
        (scratch / "KMDF98.NSH").write_text(nsh("K98TEST1"), encoding="ascii")
        kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
        locked = [line for line in kmdf.splitlines() if line.startswith("!define KMDF_LOCKED ")]
        assert len(locked) == 1
        (scratch / "k98.nsi").write_text(PROGRAM.replace("@LOCKED@", locked[0]), encoding="ascii")
        subprocess.run([makensis, "/V2", "k98.nsi"], cwd=scratch, check=True,
                       creationflags=subprocess.CREATE_NO_WINDOW)
        self.ident = "K98TEST1"

    def key(self, path, create=False):
        reg = self.reg
        try:
            if create:
                return reg.CreateKeyEx(reg.HKEY_CURRENT_USER, path, 0, reg.KEY_ALL_ACCESS)
            return reg.OpenKey(reg.HKEY_CURRENT_USER, path, 0, reg.KEY_ALL_ACCESS)
        except FileNotFoundError:
            return None

    def value(self, path, name):
        key = self.key(path)
        if key is None:
            return None
        try:
            return self.reg.QueryValueEx(key, name)[0]
        except FileNotFoundError:
            return None
        finally:
            key.Close()

    def set(self, path, name, data):
        key = self.key(path, True)
        kind = self.reg.REG_DWORD if isinstance(data, int) else self.reg.REG_SZ
        self.reg.SetValueEx(key, name, 0, kind, data)
        key.Close()

    def drop(self, path=BASE):
        key = self.key(path)
        if key is None:
            return
        while True:
            try:
                child = self.reg.EnumKey(key, 0)
            except OSError:
                break
            self.drop(path + "\\" + child)
        key.Close()
        self.reg.DeleteKey(self.reg.HKEY_CURRENT_USER, path)

    def reset(self, location=None, approximate=2):
        self.drop()
        shutil.rmtree(self.kit, ignore_errors=True)
        self.kit.mkdir()
        self.set(KIT, "Wdm120Supplement", 1)
        self.set(KIT, "Wdm600Files", 1)
        self.set(KIT, "WdmApproximate", approximate)
        self.set(KIT, "InstallLocation", location or str(self.kit))
        (self.scratch / "WKW120.VXD").write_bytes(VXD)

    def run(self, op="install", stop=None, explicit=1):
        result = self.scratch / "result.txt"
        result.unlink(missing_ok=True)
        args = [str(self.scratch / "k98.exe"), "/S", "/OP=" + op, "/EXPLICIT=%d" % explicit]
        if stop is not None:
            args.append("/STOP=%d" % stop)
        code = subprocess.run(args, cwd=self.scratch, timeout=60,
                              creationflags=subprocess.CREATE_NO_WINDOW).returncode
        if stop in POINTS:
            assert code == 9 and not result.exists(), ("stop", stop, code)
            return None
        return result.read_text(encoding="ascii")

    def folder(self, ident=None):
        return self.kit / "KMDF" / (ident or self.ident)

    def installed(self, made=3):
        ident = self.ident
        assert self.value(KIT, "Kmdf98Setup") == "installed"
        assert self.value(KIT, "Kmdf98Build") == ident
        assert self.value(KIT, "Kmdf98Created") == made, self.value(KIT, "Kmdf98Created")
        assert self.value(CONTROL, "Route") == "own" and self.value(CONTROL, "ActiveBuild") == ident
        builds = CONTROL + "\\Builds\\" + ident
        assert self.value(builds, "WdfLdrSize") == len(FILES["WDFLDR.SYS"])
        assert self.value(builds, "Wdf01000Sha256") == hashlib.sha256(FILES["WDF01000.SYS"]).digest()
        assert self.value(builds, "Wdf01000EntryRva") == 4096
        assert self.value(builds, "WdfLdrImageSize") == 8192
        assert self.key(SERVICE) is not None
        assert self.value(VERSIONS, "Service") == "WkWdf01000"
        for leaf, data in FILES.items():
            assert (self.folder() / leaf).read_bytes() == data, leaf

    def clean(self, keep_service=False):
        for name in ("Kmdf98Setup", "Kmdf98Build", "Kmdf98Created", "KmdfRegistrationMissing"):
            assert self.value(KIT, name) is None, name
        if keep_service:
            assert self.value(VERSIONS, "Service") == "WkWdf01000"
        else:
            assert self.key(CONTROL) is None, "Control\\WkWdf left"
        assert self.key(SERVICE) is None
        assert not (self.kit / "KMDF").exists()

    def untouched(self):
        for name in ("Kmdf98Setup", "Kmdf98Build", "Kmdf98Created"):
            assert self.value(KIT, name) is None, name
        assert not self.folder().exists()


def cases(rig):
    count = 0
    # A fresh install, a repeat, removal.
    rig.reset()
    assert rig.run() == "|"
    rig.installed()
    assert rig.run() == "|"
    rig.installed()
    rig.set(KIT, "KmdfRegistrationMissing", 1)
    assert rig.run("remove") == "|"
    rig.clean()
    count += 3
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
    # An absent Route or an absent or changed digest must fail and roll back.
    for stop, value in ((99, "Route"), (98, "WdfLdrSha256"), (97, "WdfLdrSha256")):
        rig.reset()
        log_path = rig.scratch / "setup.log"
        log_path.unlink(missing_ok=True)
        out = rig.run(stop=stop)
        assert out.startswith("Setup could not register the own KMDF for Windows 98"), out
        assert f"{value} did not read back" in out and out.endswith("|"), out
        rig.clean()
        log = log_path.read_text(encoding="ascii")
        assert f"registration failed: {value} did not read back" in log
        digest = f"KMDF: digest {value} not confirmed"
        digest_lines = [line for line in log.splitlines() if line.startswith(digest)]
        if stop == 98:
            assert digest_lines == [f"{digest} (bytes differ)"], digest_lines
        elif stop == 97:
            assert len(digest_lines) == 1 and digest_lines[0].startswith(
                f"{digest} (API error 2, type "), digest_lines
        count += 1
    # A repair: a deleted file comes back.
    rig.reset()
    rig.run()
    (rig.folder() / "WKDPROV.SYS").unlink()
    assert rig.run() == "|"
    rig.installed()
    count += 1
    # Upgrade from another ID, also interrupted between removal and install.
    for stop in (None, 1):
        rig.reset()
        old = rig.kit / "KMDF" / "K1111111"
        old.mkdir(parents=True)
        for leaf, data in FILES.items():
            (old / leaf).write_bytes(data)
        for name, data in (("Kmdf98Setup", "installed"), ("Kmdf98Build", "K1111111"), ("Kmdf98Created", 3)):
            rig.set(KIT, name, data)
        rig.set(CONTROL + "\\Builds\\K1111111", "WdfLdrSize", 1)
        rig.set(CONTROL, "ActiveBuild", "K1111111")
        rig.set(CONTROL, "Route", "own")
        rig.set(VERSIONS, "Service", "WkWdf01000")
        rig.key(SERVICE, True).Close()
        if stop:
            rig.run(stop=stop)
            assert not old.exists() and rig.value(KIT, "Kmdf98Build") is None
            assert rig.value(CONTROL, "Route") is None
        assert rig.run() == "|"
        rig.installed()
        assert not old.exists() and rig.key(CONTROL + "\\Builds\\K1111111") is None
        count += 1
    # Preconditions: refused with /KMDF=own, left out by default; no change.
    refusals = [
        ("approximate", dict(approximate=1), None),
        ("long folder", dict(location=str(rig.kit.parent / "Program Files")), None),
        ("trailing backslash", dict(location=str(rig.kit) + "\\"), None),
        ("device", dict(location=str(rig.kit.parent / "CON")), None),
        ("extension", dict(location=str(rig.kit.parent / "KIT.ABCD")), None),
        ("too long", dict(location="C:\\" + "\\".join(["ABCDEFGH"] * 23)), None),
        ("vxd", {}, lambda: (rig.scratch / "WKW120.VXD").write_bytes(VXD + b"x")),
        ("route", {}, lambda: rig.set(CONTROL, "Route", "microsoft")),
        ("active", {}, lambda: rig.set(CONTROL, "ActiveBuild", "K2222222")),
        ("builds", {}, lambda: rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)),
        ("folder", {}, lambda: rig.folder().mkdir(parents=True)),
        ("library", {}, lambda: rig.set(VERSIONS, "Service", "Other")),
        ("supplement", {}, lambda: rig.set(KIT, "Wdm600Files", 0)),
    ]
    for label, reset, action in refusals:
        for explicit in (1, 0):
            rig.reset(**reset)
            if action:
                action()
            result = rig.run(explicit=explicit)
            reason = result.split("|", 1)[1]
            assert reason, label
            assert result.startswith("The own KMDF for Windows 98 was not installed") == bool(explicit), label
            assert rig.value(KIT, "Kmdf98Setup") is None and rig.value(CONTROL, "ActiveBuild") in (None, "K2222222"), label
            if label != "folder":
                assert not rig.folder().exists(), label
            count += 1
    # An existing Service value of WkWdf01000 is kept by removal.
    rig.reset()
    rig.set(VERSIONS, "Service", "WkWdf01000")
    assert rig.run() == "|"
    rig.installed(made=1)
    assert rig.run("remove") == "|"
    rig.clean(keep_service=True)
    count += 1
    # A locked file keeps the record; nothing is left to a restart.
    rig.reset()
    rig.run()
    handle = open(rig.folder() / "WDF01000.SYS", "rb")
    try:
        result = rig.run("remove")
    finally:
        handle.close()
    assert result.startswith("A KMDF file that Setup placed is in use"), result
    assert rig.value(KIT, "Kmdf98Setup") == "installed"
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    return count


def main():
    makensis = shutil.which("makensis")
    if os.name != "nt" or not makensis:
        print("setup_kmdf98_test: needs Windows and makensis, skipped")
        return 0
    anchor = Path(tempfile.gettempdir()).anchor
    scratch = Path(tempfile.mkdtemp(prefix="kmdf98-setup-"))
    kit = Path(anchor) / ("K98" + secrets.token_hex(3)[:5].upper())
    rig = None
    compile_only = sys.argv[1:] == ["--compile-only"]
    try:
        rig = Rig(makensis, scratch, kit)
        if compile_only:
            print("setup_kmdf98_test: compiled")
            return 0
        count = cases(rig)
        print("setup_kmdf98_test: %d runtime cases passed" % count)
        return 0
    finally:
        if not compile_only:
            if rig is not None:
                rig.drop()
            shutil.rmtree(kit, ignore_errors=True)
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
