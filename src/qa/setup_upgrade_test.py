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
RECEIPT = "DESKTOP.VER"
OLD_RECEIPT = b"1.5\r\nplaced\r\n1\r\nW=1.00\r\nP=pending\r\nP=placed\r\nW=1.10\r\n"
NEW_RECEIPT = b"1.6\r\nplaced\r\n1\r\nW=1.10\r\n"
VXD_NAMES = ("WINWDM.386", "WINWDMB.386")
LEVELS = ("100", "105", "110", "120")
NEW_VXDS = {level: (f"new Windows 95 image {level}\n" * 21).encode("ascii") for level in LEVELS}
ARP = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
VXD = r"System\CurrentControlSet\Services\VxD\WDMKIT"
KITKEY = r"System\CurrentControlSet\Services\WdmKit"
KEY_PREFIX = r"Software\WinwdmUpgradeTest-"
LOG = "WINWDM-SETUP.LOG"
COMPILER = "makensis"
SUITE = "upgrade.exe"

STAGED, STAGE_FLUSHED, STAGE_COMPARED, NT_MOVE, RENAME_GAP, PUBLISHED, HELD_REMOVED = range(1, 8)
NT_RETRY_MOVED, NT_RETRY_FLUSHED = 8, 9
VXD_REMOVED = 10
VXD_POINTS = (VXD_REMOVED, STAGED, STAGE_FLUSHED, STAGE_COMPARED, *range(13, 17))
VXD_COMMIT = 14
PREFLIGHT, COMPONENTS = 17, 18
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
!define UPGRADE_TEST_STOP
!define UPGRADE_HROOT_HANDLE 0x80000001
!define UPGRADE95_HROOT HKCU
!define UPGRADE_PREFIX "@PREFIX@$TestId\"
!define UPGRADE_WINDOWS "$EXEDIR"
!define UPGRADE_SYSTEM "$EXEDIR\System"
!define ARP "@PREFIX@$TestId\@ARP@"
!define HOSTKEY "@PREFIX@$TestId\System\Host"
!define KITKEY "@PREFIX@$TestId\@KITKEY@"
!define WDMREPORTKEY "@PREFIX@$TestId\System\Wdm"
!define W120VXD "@PREFIX@$TestId\System\Wkw120"
!define VXD "@VXD@"
!define KIT_DISPLAY_NAME "RDC WinWDM"
!define DESKTOP_RECEIPT "DESKTOP.VER"
@VARS@
@MACROS@
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!include "setup_upgrade.nsh"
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

Section "Uninstall"
  SetErrorLevel 0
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
            .replace("../build/", "payload\\").replace("payload\\NT3/", "payload\\NT3\\"))


def removal_source(desktop, upgrade):
    uninstall = block(desktop, 'Section "Uninstall"', "SectionEnd")
    for leaf in VXD_NAMES:
        assert f'StrCmp $0 "$INSTDIR\\{leaf}"' in uninstall, leaf
        assert f'Delete /REBOOTOK "$INSTDIR\\{leaf}"' in uninstall, leaf
    for leaf in (*PROGRAMS, UNINSTALLER, RECEIPT, *VXD_NAMES):
        assert f'"$INSTDIR\\{Path(leaf).stem}"' in macro(upgrade, "RemoveUpgradeStages"), leaf
    assert '!insertmacro RemoveUpgradeStages "/REBOOTOK"' in uninstall
    assert r'!insertmacro RemoveUpgradePair "/REBOOTOK" "$INSTDIR\HOST\HOSTCTL"' in uninstall
    for suffix in ("N16", "O15"):
        assert f'Delete ${{switches}} "${{stem}}.{suffix}"' in macro(upgrade, "RemoveUpgradePair")
    print("setup_upgrade_test: removal source checks passed")


def prepare_sources(desktop):
    macros = "".join(macro(desktop, name) for name in (
        "KitQueryDWORD", "KitQueryStr", "KitReadValue", "ReadInstalledLevel",
        "FlushSetupPath", "FlushSetupVolume", "FlushSetupKey", "CheckSetupValue9x",
        "MatchWdm95Ceiling"))
    functions = "".join(function(desktop, name) for name in (
        "ReadMaintenance", "ReadInstallRecordState", "ReadDesktopReceipt", "SameFiles", "SameFilesByByte",
        "AppendSetupLog", "MaintenanceFailed", "RefreshDesktopTools",
        "CheckWdm95Choice", "ReadWdm95Ceiling", "CheckRegistry9x", "Recover98Supplement"))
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
    return macros, functions, version, base, vxd_line


def write_text(path, data):
    path.write_text(data, encoding="ascii", newline="\r\n")


def compile_program(makensis, scratch, exe, upgrade, upgrade95, extracted):
    macros, functions, version, base, vxd_line = map(isolated, extracted)
    program = PROGRAM
    for name, data in (
            ("EXE", exe), ("PREFIX", KEY_PREFIX), ("ARP", ARP), ("KITKEY", KITKEY), ("VXD", VXD),
            ("MACROS", macros), ("FUNCTIONS", functions), ("VERSION", version),
            ("BASE", base), ("VXD_FUNCTION", vxd_line)):
        program = program.replace("@" + name + "@", data)
    code = re.sub(r"(?m);[^\n]*", "", program)
    variables = set(re.findall(r"\$([A-Za-z]\w+)\b(?!\$\{)", code))
    declared = set(re.findall(r"(?m)^\s*Var (\w+)$", upgrade + upgrade95))
    variables -= declared | {"EXEDIR", "INSTDIR", "TEMP", *("R" + str(i) for i in range(10))}
    program = program.replace("@VARS@", "\n".join("Var " + name for name in sorted(variables)))
    write_text(scratch / "setup_upgrade.nsh", upgrade)
    write_text(scratch / "setup_upgrade95.nsh", upgrade95)
    write_text(scratch / "test.nsi", program)
    subprocess.run([makensis, "/V2", f'/X!addincludedir "{INSTALLER}"', "test.nsi"],
                   cwd=scratch, check=True, stdout=sys.stdout, stderr=sys.stderr,
                   creationflags=subprocess.CREATE_NO_WINDOW)


def old_vxds(scratch, upgrade95):
    extractor = shutil.which("7z") or shutil.which("7zz")
    if extractor is None:
        raise ValueError("7z is required to extract the four public 1.5 VxDs")
    setup = SRC.parent / "releases" / "rdc-winwdm-1.5" / "95" / "SETUP.EXE"
    output = scratch / "old"
    subprocess.run([extractor, "e", "-y", "-o" + str(output), str(setup),
                    *(f"-ir!W{level}.386" for level in LEVELS)],
                   cwd=scratch, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    # Setup knows a 1.5 image by its size and its three level bytes.
    size, *places = (int(re.search(r"(?m)^!define UPGRADE95_" + name + r"_15 (\d+)$", upgrade95)[1])
                     for name in ("SIZE", "LEVEL1", "LEVEL2", "LEVEL3"))
    images = [(output / f"W{level}.386").read_bytes() for level in LEVELS]
    for level, data in zip(LEVELS, images):
        values = " ".join(str(data[place]) for place in places)
        if len(data) != size or f'== "{values}"\n      StrCpy $5 W{level}\n' not in upgrade95:
            raise ValueError(f"public W{level}.386 disagrees with Setup's level bytes")
        other = bytearray(images[0])
        for place in places:
            other[place] = data[place]
        if other != data:
            raise ValueError(f"public W{level}.386 differs in more than the level bytes")
    return output


def prepare_payload(scratch):
    payload = scratch / "payload"
    (payload / "NT3").mkdir(parents=True)
    for leaf, data in PROGRAMS.items():
        (payload / ("NT3" if leaf == "INFO.EXE" else ".") / leaf).write_bytes(data)
    for level, data in NEW_VXDS.items():
        (payload / f"W{level}.386").write_bytes(data)


def compile_bundle(makensis, scratch, bundle):
    desktop, upgrade, upgrade95 = (
        (INSTALLER / leaf).read_text(encoding="ascii")
        for leaf in ("desktop.nsi", "setup_upgrade.nsh", "setup_upgrade95.nsh"))
    removal_source(desktop, upgrade)
    extracted = prepare_sources(desktop)
    old = old_vxds(scratch, upgrade95)
    prepare_payload(scratch)
    compile_program(makensis, scratch, SUITE, upgrade, upgrade95, extracted)
    for exe, parts in mutations(upgrade, upgrade95, extracted):
        compile_program(makensis, scratch, exe, *parts)
    if bundle is not None:
        (bundle / "old").mkdir(parents=True, exist_ok=True)
        for level in LEVELS:
            shutil.copyfile(old / f"W{level}.386", bundle / "old" / f"W{level}.386")
        for name in (SUITE, *MUTANTS):
            shutil.copyfile(scratch / name, bundle / name)
        shutil.copyfile(__file__, bundle / Path(__file__).name)
    print(f"setup_upgrade_test: compiled {1 + len(MUTANTS)} programs; verified 4 public VxDs")



class Rig:
    def __init__(self, scratch, bundle):
        import winreg

        self.reg = winreg
        self.scratch = scratch
        self.kit = scratch / "WINWDM"
        self.ident = secrets.token_hex(8)
        self.base = KEY_PREFIX + self.ident
        self.old_vxds = {level: (bundle / "old" / f"W{level}.386").read_bytes() for level in LEVELS}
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

    def reset(self, system="WIN98", active=VXD_NAMES[0], level="110", new=False):
        self.drop()
        if self.kit.exists():
            if self.kit.resolve().parent != self.scratch:
                raise ValueError("kit directory escaped the test scratch tree")
            shutil.rmtree(self.kit)
        self.kit.mkdir()
        (self.scratch / "SYSTEM.INI").unlink(missing_ok=True)
        self.system = system
        self.active = active if system == "WIN95" else None
        self.inactive = next(name for name in VXD_NAMES if name != active)
        self.level = level
        fields = {"DisplayName": "RDC WinWDM", "DisplayVersion": "1.5",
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
        for leaf, data in (self.new_programs() if new else self.old_programs).items():
            self.put(leaf, data)
        self.put(RECEIPT, OLD_RECEIPT)
        if self.active is not None:
            self.old_vxd = self.old_vxds[level]
            self.put(self.active, self.old_vxd)
            self.put(self.inactive, self.old_vxds["105" if level != "105" else "100"])
            self.set(VXD, "StaticVxD", str(self.kit / self.active))
            # A conflicting recorded level makes it possible to detect a missed hash.
            self.recorded_level("100" if level == "120" else "120")

    def recorded_level(self, level):
        (self.scratch / "SYSTEM.INI").write_bytes(f"[WINWDM]\r\nWdmMaxLevel={level[0]}.{level[1:]}\r\n".encode("ascii"))

    def invoke(self, *, exe=SUITE, point=None, leaf="", fault="", code=0, mode="1.5"):
        for name in ("mode.txt", LOG):
            (self.scratch / name).unlink(missing_ok=True)
        args = [str(self.scratch / exe), "/S", "/ID=" + self.ident, "/OS=" + self.system]
        if point is not None:
            args.append(f"/STOP={point}")
            code = 9
        if leaf:
            args.append("/FILE=" + leaf.replace("/", "\\"))
        if fault:
            args.append("/FAULT=" + fault)
        result = subprocess.run(args, cwd=self.scratch, env=self.env, timeout=120,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        context = (exe, self.system, point, leaf, fault)
        assert result.returncode == code, (context, result.returncode, code, self.log())
        out = (self.scratch / "mode.txt").read_text(encoding="ascii").split("|")
        assert len(out) == 3 and out[0] == mode, (context, out, mode)
        return out[1:]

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

    def completed(self, receipt=NEW_RECEIPT, version="1.6"):
        assert self.display_version() == version, (self.system, self.display_version(), version)
        expected = {**self.new_programs(), RECEIPT: receipt}
        if self.system == "WINNT4":
            expected["HOST"] = None
        if self.active is not None:
            expected[self.active] = self.old_vxd
            expected[self.inactive] = NEW_VXDS[self.level]
            assert self.registered_image() == (self.inactive, NEW_VXDS[self.level])
        assert self.snapshot() == expected, "finished kit differs from the expected tree"

    def complete_and_repeat(self, receipt=NEW_RECEIPT):
        self.invoke()
        self.completed(receipt)
        files, registry = self.snapshot(times=True), self.registry()
        self.invoke(mode="")
        assert self.snapshot(times=True) == files, "maintenance changed the files or their times"
        assert self.registry() == registry, "maintenance changed the registry"


def staged_name(leaf, extension):
    return Path(leaf).with_suffix("." + extension).as_posix()


@contextmanager
def locked(path):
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
    # An exclusive handle covers rename/delete as well as a second open.
    handle = create(str(path), 0x80000000, 0, None, 3, 0, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield
    finally:
        close(handle)


def program_cuts(rig):
    for system in ("WINNT4", "WIN98"):
        move = NT_MOVE if system == "WINNT4" else RENAME_GAP
        files = (*PROGRAMS, UNINSTALLER)
        if system == "WINNT4":
            files += ("HOST/HOSTCTL.EXE",)
        for leaf in files:
            for stop in (STAGED, STAGE_FLUSHED, STAGE_COMPARED, move, PUBLISHED, HELD_REMOVED):
                rig.reset(system)
                rig.invoke(point=stop, leaf=leaf)
                rig.whole_programs(stop, leaf)
                assert rig.bytes(RECEIPT) == OLD_RECEIPT
                assert rig.display_version() == "1.5"
                rig.complete_and_repeat()
        if system == "WINNT4":
            for stop in (NT_RETRY_MOVED, NT_RETRY_FLUSHED):
                rig.reset(system)
                rig.invoke(point=stop, leaf="HOSTCTL.EXE", fault="nt-fallback")
                rig.whole_programs(stop, "HOSTCTL.EXE")
                assert rig.bytes("HOSTCTL.EXE") == PROGRAMS["HOSTCTL.EXE"]
                assert rig.display_version() == "1.5"
                rig.complete_and_repeat()
    print("setup_upgrade_test: NT move, retry and 9x program cuts passed")


def receipt_cuts(rig):
    for stage in (False, True):
        leaf, full = ("DESKTOP.N16", NEW_RECEIPT) if stage else (RECEIPT, OLD_RECEIPT)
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
    rig.complete_and_repeat(b"1.6\r\nplaced\r\n\r\n")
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
            assert inactive == (None if stop == VXD_REMOVED else NEW_VXDS[rig.level]), (active, stop)
            assert rig.bytes(UNINSTALLER) == rig.uninstaller
            assert rig.display_version() == "1.5"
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


def display_version_last(rig):
    for system in ("WIN95", "WIN98"):
        rig.reset(system)
        rig.invoke(point=PREFLIGHT)
        assert rig.display_version() == "1.5"
        rig.complete_and_repeat()
        for stop in (COMPONENTS, RECEIPT_WRITTEN, RECEIPT_FLUSHED, RENAME_GAP, PUBLISHED,
                     HELD_REMOVED, VERSION_READY, VERSION_WRITTEN, VERSION_FLUSHED):
            rig.reset(system)
            rig.invoke(point=stop, leaf="" if stop == COMPONENTS else RECEIPT)
            for name, data in rig.new_programs().items():
                assert rig.bytes(name) == data, (system, stop, name)
            if system == "WIN95":
                assert rig.registered_image() == (rig.inactive, NEW_VXDS[rig.level])
            if stop == RENAME_GAP:
                assert rig.bytes(RECEIPT) is None
                assert rig.bytes("DESKTOP.O15") == OLD_RECEIPT
                assert rig.bytes("DESKTOP.N16") == NEW_RECEIPT
            if stop >= VERSION_READY:
                rig.completed(version="1.5" if stop == VERSION_READY else "1.6")
            if stop < VERSION_WRITTEN:
                assert rig.display_version() == "1.5", (system, stop)
                rig.complete_and_repeat()
            else:
                files, registry = rig.snapshot(times=True), rig.registry()
                rig.invoke(mode="")
                assert (rig.snapshot(times=True), rig.registry()) == (files, registry)
        for fault in ("component", "receipt-flush", "version-write", "version-flush",
                      "durability"):
            rig.reset(system)
            rig.invoke(leaf=RECEIPT, fault=fault, code=2)
            assert rig.display_version() == "1.5", (system, fault)
            assert rig.bytes(RECEIPT) == (NEW_RECEIPT if fault.startswith(("version", "durability")) else OLD_RECEIPT)
            rig.complete_and_repeat()
    print("setup_upgrade_test: DisplayVersion is last on Windows 95 and 98")


def refused_and_damaged(rig):
    for missing_uninstaller in (False, True):
        for missing_value in (False, True):
            rig.reset("WIN95")
            if missing_uninstaller:
                (rig.kit / UNINSTALLER).unlink()
            if missing_value:
                with rig.key(rig.base + "\\" + VXD) as key:
                    rig.reg.DeleteValue(key, "StaticVxD")
            else:
                rig.set(VXD, "StaticVxD", str(rig.scratch / "FOREIGN.386"))
            before = rig.snapshot(times=True), rig.registry()
            rig.invoke(code=2)
            assert (rig.snapshot(times=True), rig.registry()) == before
    for active in VXD_NAMES:
        rig.reset("WIN95", active)
        with locked(rig.kit / rig.inactive):
            rig.invoke(code=2)
            assert "Restart Windows and run Setup again" in rig.log()
        assert rig.registered_image() == (active, rig.old_vxd)
        assert rig.display_version() == "1.5"
        rig.complete_and_repeat()
    for fault in ("flush", "vxd-write"):
        rig.reset("WIN95")
        rig.invoke(leaf=rig.inactive, fault=fault, code=2)
        assert rig.registered_image() == (rig.active, rig.old_vxd)
        assert rig.display_version() == "1.5"
        rig.complete_and_repeat()

    leaf = "HOSTCTL.EXE"
    stage = rig.kit / staged_name(leaf, "N16")
    rig.reset()
    stage.mkdir()
    rig.invoke(leaf=leaf, code=2)
    assert stage.is_dir() and rig.bytes(leaf) == rig.old_programs[leaf]
    assert rig.display_version() == "1.5"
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
        assert rig.display_version() == "1.5"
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
    assert rig.display_version() == "1.5", system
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
)
RECOVER = ("  ${If} $Maintenance == 1\n  ${AndIf} $Wdm9x == 1\n  ${AndIf} $InstalledWdm120 == 1\n"
           "    Call Recover98Supplement\n  ${EndIf}\n")


def mutations(upgrade, upgrade95, extracted):
    macros, functions, version, base, vxd_line = extracted
    write_version = '    WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"\n'
    early_version = replace_one(version, "    Call PublishDesktopReceipt\n",
                                write_version + "    Call PublishDesktopReceipt\n")
    yield MUTANTS[0], (upgrade, upgrade95, (macros, functions, early_version, base, vxd_line))

    stage = "  Call UpgradeStageFile\n"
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


def mutation_cases(rig):
    exe = MUTANTS[0]
    rig.reset()
    rig.invoke(exe=exe, point=RECEIPT_FLUSHED, leaf=RECEIPT)
    assert rig.bytes(RECEIPT) == OLD_RECEIPT
    assert rig.display_version() != "1.5", f"DisplayVersion cut missed {exe}"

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
    print(f"setup_upgrade_test: {len(MUTANTS)} mutations caught")


def run_bundle(bundle, scratch, mutate_only):
    with tempfile.TemporaryDirectory(prefix="setup-upgrade-run-", dir=scratch) as directory:
        rig = Rig(Path(directory).resolve(), bundle)
        try:
            rig.reset()
            rig.invoke()
            rig.uninstaller = rig.bytes(UNINSTALLER)
            assert rig.uninstaller is not None and rig.uninstaller.startswith(b"MZ")
            rig.completed()
            if not mutate_only:
                program_cuts(rig)
                receipt_cuts(rig)
                vxd_cuts(rig)
                display_version_last(rig)
                refused_and_damaged(rig)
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
    with tempfile.TemporaryDirectory(prefix="setup-upgrade-build-", dir=scratch) as directory:
        compile_bundle(makensis, Path(directory), args.build)
    return 0


if __name__ == "__main__":
    sys.exit(main())

