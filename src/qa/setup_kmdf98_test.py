#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run DESKTOP Setup's own KMDF cold payload for Windows 98 SE and
Me (src/installer/setup_kmdf98.nsh, design record 0146) with the registry
moved under HKCU and the kit's folder in a scratch tree: installation,
repeats, every interruption point, upgrade, the preconditions and removal.

Build on Windows with a compiler. Use --build DIR to prepare a portable
test bundle, --run DIR on a Windows test machine, or --compile-only to
check compilation without executing the installers."""

import argparse
import hashlib
import os
import re
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"


def key_token():
    """A registry key for each build of the programs, which have it compiled
    in: another run on the same machine would clear a shared one. A bundle
    (--build) carries its own to the machine that runs it (--run)."""
    if "--run" in sys.argv[:-1]:
        return (Path(sys.argv[sys.argv.index("--run") + 1]) / "key.txt").read_text(encoding="ascii")
    return secrets.token_hex(4)


def keyed(program, name, scratch):
    (scratch / "key.txt").write_text(TOKEN, encoding="ascii")
    assert name in program
    return program.replace(name, name + TOKEN)


TOKEN = key_token()
BASE = "Software\\WinwdmK98Test" + TOKEN
KIT = BASE + "\\Kit"
CONTROL = BASE + "\\System\\CurrentControlSet\\Control\\WkWdf"
SERVICE = BASE + "\\System\\CurrentControlSet\\Services\\WkWdf01000"
VERSIONS = CONTROL + "\\Kmdf\\KmdfLibrary\\Versions\\1"
FILES = {"WDFLDR.SYS": b"loader " * 300, "WDF01000.SYS": b"framework " * 900}
VXD = b"cold vxd " * 100
# Point 9 lies between the record and the build it names.
POINTS = (9, *range(2, 8))
REFRESH_POINTS = (3, 4, 5, 6, 7, *range(10, 21))
OLD_FILES = {leaf: bytes(len(data)) for leaf, data in FILES.items()}
# The points of an upgrade after its record (1) and after it is published
# (41) and retired (42) stop the process too.
STOPS = (1, *POINTS, *REFRESH_POINTS, 40, 41, 42, 43, 44)
# The cuts inside a failure's rollback (/CUT=); 37 is a fault, not a cut:
# the selection cannot be put back.
CUTS = (50, 51, 52, 53)
# The replaced build's own images: other bytes than the payload's.
OLD_BYTES = {leaf: (b"earlier " * len(data))[:len(data) + 16] for leaf, data in FILES.items()}

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "KMDF 98 test"
OutFile "k98.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WinVer.nsh"
!include "Sections.nsh"
!include "x64.nsh"
!define ARP "Kit"
!define KMDF98_HROOT HKCU
!define KMDF98_HROOT_HANDLE 0x80000001
!define KMDF98_PREFIX "Software\WinwdmK98Test\"
!define KMDF98_VXD_PATH "$EXEDIR\WKW120.VXD"
!define KMDF98_WININIT "$EXEDIR\WININIT.INI"
!define KMDF98_ASIDE "$EXEDIR"
!define KMDF98_LOG "$EXEDIR\setup.log"
!define KMDF98_TEST_STOP
!define KMDF_OWN_98
!define KMDF_OWN_9X
@LOCKED@
!include "KMDF98.NSH"
!define KMDF98_LOADER "WDFLDR.SYS"
!define KMDF98_LIBRARY "WDF01000.SYS"
Var KmdfResult
Var KmdfExplicit
Var Kmdf98Record
Var Kmdf98Error
Var Kmdf98Made
Var Kmdf98Why
Var Kmdf98Pending
Var Kmdf98Version
Var TestVersion
Var Kmdf98Stop
Var TestOp
Var TestSel
Var KmdfRemoveRequested
Var KmdfOwnArch
Var KmdfInstalled
Var LevelSystem
Var KmdfLegacyActive
Var KmdfLegacyPrior
Var KmdfLegacyFound
Var KmdfLegacyUnwanted
Var KmdfAvail
Var KmdfMsAvail
Var KmdfOwnHosted
Var KmdfOwnRecord
Var KmdfRequested
Var KmdfDir
Var KmdfAccepted
Var KmdfLevelVersion
Var KmdfNeedsLevel600
Var KmdfPreviousWdmTarget
Var KmdfPreviousApproximate
Var WdmLevelPageChoice
Var CurrentApproximate
Var DefaultWdm
Var NativeWdm
Var Wdm9x
Var WdmNtAddon
Var Wdm600Machine
Var WdmRequested
Var RepairInstall
Var Target
Var SetupComponentFailed
Var Maintenance
Var Approximate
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
  StrCpy $LevelSystem "WIN98SE"
  ${GetOptions} $0 "/VERSION=" $TestVersion
  StrCmp $TestVersion "" 0 +2
    StrCpy $TestVersion "4.10.2222"
  ${GetOptions} $0 "/OP=" $TestOp
  ${GetOptions} $0 "/STOP=" $Kmdf98Stop
  ${GetOptions} $0 "/EXPLICIT=" $KmdfExplicit
  ${GetOptions} $0 "/CUT=" $Kmdf98Cut
  ${GetOptions} $0 "/FAULT=" $Kmdf98Fault
  ${GetOptions} $0 "/FAULTAT=" $Kmdf98FaultAt
  ${GetOptions} $0 "/SEL=" $TestSel
  ${GetOptions} $0 "/REMOVE=" $KmdfRemoveRequested
  ReadRegStr $INSTDIR HKCU "Software\WinwdmK98Test\Kit" "InstallLocation"
FunctionEnd
; Desktop Setup's KMDF and WDM 1.20 components, for its maintenance order.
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
  ${If} $TestOp == "maintenance"
    ; Desktop Setup's order (desktop.nsi): the base section's removal of
    ; what was deselected, then the KMDF section when it is ticked.
    Call KmdfAvailable
    StrCpy $Approximate 2
    ${If} $TestSel == 0
      !insertmacro UnselectSection ${SecKmdf}
    ${EndIf}
    Call TestMaintenance
    ${If} ${SectionIsSelected} ${SecKmdf}
      Call Kmdf98Install
    ${EndIf}
  ${ElseIf} $TestOp == "default"
    ; An ordinary maintenance run with no KMDF switch: Setup's own reading of
    ; what is installed and its choice, then the maintenance step.
    StrCpy $Maintenance 1
    StrCpy $NativeWdm "native"
    StrCpy $Target "6.00"
    Call KmdfReadInstalled
    Call KmdfConfigure
    StrCpy $Approximate 2
    Call TestMaintenance
    ${If} ${SectionIsSelected} ${SecKmdf}
      Call Kmdf98Install
    ${EndIf}
  ${ElseIf} $TestOp == "remove"
    Call Kmdf98Remove
  ${ElseIf} $TestOp == "uninstall"
    ; The uninstaller's part: the removal, then what it keeps past the kit's key.
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 +2
      Call Kmdf98KeepLeftover
  ${ElseIf} $TestOp == "leftout"
    ; A first installation without KMDF, desktop Setup's own part, with its
    ; own reading of the Windows build.
    Call KmdfAvailable
    !insertmacro UnselectSection ${SecKmdf}
    Call KmdfLeftOut
    StrCpy $KmdfResult "$KmdfResult$SetupComponentFailed"
  ${ElseIf} $TestOp == "leftonly"
    ; What a fresh Setup finds in the kit folder (CheckInstallDestination).
    Call Kmdf98LeftOnly
    StrCpy $KmdfResult $0
  ${ElseIf} $TestOp == "preflight"
    Call Kmdf98Preflight
  ${Else}
    ; (as the base section has read it, KmdfLegacyGate)
    Call KmdfLegacyRead
    Call Kmdf98Install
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
@REMOVE@
; Desktop Setup's stops maintenance with an error (MaintenanceFailed).
Function KmdfMaintenanceResult
  StrCmp $KmdfResult "" maintained
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "aborted:$KmdfResult|"
  FileClose $0
  System::Call 'kernel32::ExitProcess(i 2)'
  maintained:
FunctionEnd
@MAINTENANCE@
'''


def nsh(ident, entry=4096, image=8192, files=FILES):
    lines = ["!define KMDF98_BUILD " + ident]
    for leaf, short in (("WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "LIB")):
        data = files[leaf]
        lines += ["!define KMDF98_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF98_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper())]
    for short in ("LDR", "LIB"):
        lines += ["!define KMDF98_%s_ENTRY %d" % (short, entry), "!define KMDF98_%s_IMAGE %d" % (short, image)]
    lines += ["!define KMDF98_VXD_SIZE %d" % len(VXD),
              "!define KMDF98_VXD_SHA " + hashlib.sha256(VXD).hexdigest().upper()]
    return "\r\n".join(lines) + "\r\n"


def remove_dispatch(prefix):
    """KmdfRemove as it stands, up to the part that stages the NT helper."""
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    text = kmdf.partition("Function ${prefix}KmdfRemove\n")[2].partition("  StrCpy $R8 0\n")[0]
    assert "Kmdf98ReadRecord" in text and "Kmdf98Remove" in text and "HKLM" not in text, text
    # (the decision a removal records first, Setup only)
    mark = kmdf[kmdf.index("!macro KmdfRemoveMark%s\n" % prefix):].partition("!macroend\n")[0] + "!macroend\n"
    return mark + "Function " + prefix + "KmdfRemove\n" + text.replace("${prefix}", prefix) + "FunctionEnd"


def settle_stand_in(prefix):
    """Stands for setup_upgrade.nsh's SettleSystemHive, which flushes on NT 4.0
    only (record 0177): it notes the call beside the program and, as the real
    one does here, changes no register and no error flag."""
    return "\n".join([
        "Function %sSettleSystemHive" % prefix,
        "  Push $0",
        "  Push $1",
        "  StrCpy $1 0",
        "  IfErrors 0 +2",
        "  StrCpy $1 1",
        '  FileOpen $0 "$EXEDIR\\settled.txt" a',
        "  FileSeek $0 0 END",
        '  FileWrite $0 "%sSettleSystemHive$\\r$\\n"' % prefix,
        "  FileClose $0",
        "  ClearErrors",
        "  IntCmp $1 0 +2",
        "  SetErrors",
        "  Pop $1",
        "  Pop $0",
        "FunctionEnd"])


def uninstall_part(desktop):
    """Desktop Setup's uninstall section, its KMDF part as it stands, and its
    un.onUninstFailed, around the harness's own registry and folder."""
    start = desktop.index('  ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"\n  ; An earlier uninstall')
    marker = ('      Call un.Kmdf98KeepLeftover\n      ${If} $KmdfResult != ""\n        Abort "$KmdfResult"\n'
              '      ${EndIf}\n    ${EndIf}\n  ${EndIf}\n')
    block = desktop[start:desktop.index(marker, start) + len(marker)]
    assert block.count('HKLM "${ARP}"') == 1, block
    block = block.replace('HKLM "${ARP}"', '${KMDF98_HROOT} "${KMDF98_KIT}"')
    failed = desktop.partition("Function un.onUninstFailed\n")[2].partition("FunctionEnd")[0]
    assert 'DeleteRegKey HKLM "${W120MARK}"' in failed and "Call un.KmdfUnstage" in failed, failed
    failed = failed.replace('DeleteRegKey HKLM "${W120MARK}"', 'DeleteRegKey ${KMDF98_HROOT} "${W120MARK}"')
    return "\n".join([
        "Var Wdm120Held",
        '!define W120MARK "${KMDF98_PREFIX}Wdm120Busy"',
        "!macro FlushRegistryQuietly prefix",
        "!macroend",
        remove_dispatch("un."),
        "; Evidence that the stop went through un.onUninstFailed.",
        "Function un.KmdfUnstage",
        '  FileOpen $0 "$EXEDIR\\uninstall-failed.txt" w',
        '  FileWrite $0 "$KmdfResult"',
        "  FileClose $0",
        "FunctionEnd",
        "Function un.onInit",
        '  StrCpy $LevelSystem "WIN95"',
        "  ${GetParameters} $0",
        '  ${GetOptions} $0 "/STOP=" $Kmdf98Stop',
        '  ${GetOptions} $0 "/FAULT=" $Kmdf98Fault',
        '  ReadRegStr $INSTDIR ${KMDF98_HROOT} "${KMDF98_KIT}" "InstallLocation"',
        "FunctionEnd",
        'Section "Uninstall"',
        block.rstrip("\n"),
        "  ; Past the KMDF part the kit's key goes with the kit.",
        '  DeleteRegKey ${KMDF98_HROOT} "${KMDF98_KIT}"',
        "SectionEnd",
        settle_stand_in("un."),
        "Function un.onUninstFailed",
        failed.rstrip("\n"),
        "FunctionEnd",
        ""])


# The flush of the drive is Setup's own in setup_supplement98_test.py. Here it notes what is there by then.
DRIVE = r"""!macro FlushSetupDrive9x path failure
  Push $2
  Push $3
  FileOpen $3 "$EXEDIR\drive.txt" a
  FileSeek $3 0 END
  FileWrite $3 "$Kmdf98LdrMove/$Kmdf98LibMove/"
  ReadRegStr $2 HKCU "@CONTROL@" "ActiveBuild"
  FileWrite $3 "$2$\r$\n"
  FileClose $3
  Pop $3
  Pop $2
!macroend
"""


def drive(control):
    return DRIVE.replace("@CONTROL@", control)


def copied(name, target):
    """A part of Setup for the harness. setup_kmdf98.nsh also notes each key it flushes, and whether the
    folder of the new build is there by then."""
    text = (INSTALLER / name).read_bytes()
    if name == "setup_kmdf98.nsh":
        entry = b"Function ${prefix}Kmdf98FlushKey\r\n  Exch $1\r\n"
        assert text.count(entry) == 1
        text = text.replace(entry, entry + b"""  Push $2
  Push $3
  StrCpy $2 "none"
!ifdef KMDF98_BUILD
  IfFileExists "$INSTDIR\\KMDF\\${KMDF98_BUILD}\\*.*" 0 +2
!else
  IfFileExists "$INSTDIR\\KMDF\\${KMDF95_BUILD}\\*.*" 0 +2
!endif
    StrCpy $2 "there"
  FileOpen $3 "$EXEDIR\\flush.txt" a
  FileSeek $3 0 END
  FileWrite $3 "$2 $1$\\r$\\n"
  FileClose $3
  Pop $3
  Pop $2
""".replace(b"\n", b"\r\n"))
    target.write_bytes(text)


def compile_program(makensis, scratch):
    for leaf, data in FILES.items():
        (scratch / leaf).write_bytes(data)
    for name in ("setup_sha256.nsh", "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_redist.nsh",
                 "setup_wininit.nsh"):
        copied(name, scratch / name)
    (scratch / "WKW120.VXD").write_bytes(VXD)
    (scratch / "KMDF98.NSH").write_text(nsh("K98TEST1").replace("\r\n", "\n"),
                                       encoding="ascii", newline="\r\n")
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    locked = [line for line in kmdf.splitlines()
              if line.startswith(("!define KMDF_LOCKED ", "!define KMDF_RESTART ", "!define KMDF_UNINSTALL_RESTART ",
                               "!define KMDF_LEGACY_UNMARKED "))]
    assert len(locked) == 4
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    flush = desktop[desktop.index("!macro FlushSetupPath "):desktop.index("!macro FlushSetupVolume ")] + drive(CONTROL)
    # Desktop Setup's own maintenance step, as it stands, up to the WDM 6.00 part.
    start = desktop.index("Function RemoveDeselectedComponents\n")
    part = desktop[start:desktop.index('  ${If} $InstalledWdm600 != ""', start)] + "FunctionEnd\n"
    assert "HKLM" not in part and part.count("Call Kmdf98ReadRecord") == 2, part
    # What follows that part removes a deselected framework, but for /KMDF=none.
    rest = desktop[start:].split("FunctionEnd\n", 1)[0]
    assert rest.count("""  ${If} $KmdfInstalled != ""
  ${AndIf} $KmdfAvail == 1
  ${AndIf} $KmdfRequested != "none"
  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
    Call KmdfRemove
""") == 1, rest
    part = part.replace("Function RemoveDeselectedComponents", "Function TestMaintenance")
    part = part.replace('HKLM "${ARP}"', '${KMDF98_HROOT} "${KMDF98_KIT}"')
    program = PROGRAM.replace("@LOCKED@", "\n".join(locked)).replace("@FLUSH@", flush)
    leftout = kmdf[kmdf.index("Function KmdfLeftOut\n"):].split("FunctionEnd\n", 1)[0] + "FunctionEnd\n"
    assert leftout.count("HKLM") == 1, leftout
    leftout = leftout.replace('HKLM "${ARP}"', '${KMDF98_HROOT} "${KMDF98_KIT}"')
    assert "HKLM" not in leftout, leftout
    choice = ""
    for name in ("KmdfAvailable", "InvalidKmdf", "ReadKmdfSwitches", "KmdfUpdateLevel600", "KmdfReadInstalled", "KmdfConfigure"):
        choice += "Function " + name + "\n" + kmdf.partition("Function " + name + "\n")[2].partition("\nFunctionEnd\n")[0]
        choice += "\nFunctionEnd\n"
    choice = choice.replace('HKLM "${ARP}"', '${KMDF98_HROOT} "${KMDF98_KIT}"')
    version98 = 'ReadRegStr $Kmdf98Version HKLM "Software\\Microsoft\\Windows\\CurrentVersion" "VersionNumber"'
    assert choice.count(version98) == 1, choice
    choice = choice.replace(version98, "StrCpy $Kmdf98Version $TestVersion")
    # (The boot removal records of 2000 and later stay; no 9x run reads them.)
    assert all("KmdfOwnSetup" in line for line in choice.splitlines() if "HKLM" in line), choice
    program = program.replace("@REMOVE@", remove_dispatch("") + "\n" + choice)
    program = program.replace("@MAINTENANCE@", part + leftout).replace("@UNINSTALL@", uninstall_part(desktop))
    program = keyed(program, "WinwdmK98Test", scratch)
    (scratch / "k98.nsi").write_text(program, encoding="ascii", newline="\r\n")
    subprocess.run([makensis, "/V2", "k98.nsi"], cwd=scratch, check=True,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    # The previous build's Setup (OLD_ID, its own images), beside it.
    old = scratch / "old"
    old.mkdir(exist_ok=True)
    for leaf, data in OLD_BYTES.items():
        (old / leaf).write_bytes(data)
    for name in ("setup_sha256.nsh", "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_redist.nsh",
                 "setup_wininit.nsh"):
        copied(name, old / name)
    (old / "KMDF98.NSH").write_text(nsh(OLD_ID, files=OLD_BYTES).replace("\r\n", "\n"),
                                    encoding="ascii", newline="\r\n")
    (old / "k98.nsi").write_text(program.replace('OutFile "k98.exe"', 'OutFile "..\\k98old.exe"'),
                                 encoding="ascii", newline="\r\n")
    subprocess.run([makensis, "/V2", "k98.nsi"], cwd=old, check=True,
                   creationflags=subprocess.CREATE_NO_WINDOW)


class Rig:
    last = None

    def report(self):
        """The last run's result and the end of Setup's log, for a failed case."""
        log = self.scratch / "setup.log"
        tail = log.read_text(encoding="latin-1").splitlines()[-12:] if log.exists() else []
        print("last result: %r" % self.last, *tail, sep="\n", file=sys.stderr)

    def __init__(self, scratch, kit):
        import winreg
        self.reg = winreg
        self.scratch, self.kit = scratch, kit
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
        try:
            key = self.reg.OpenKey(self.reg.HKEY_CURRENT_USER, path)
        except FileNotFoundError:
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
        self.clear_wininit()
        self.drop()
        shutil.rmtree(self.kit, ignore_errors=True)
        self.kit.mkdir()
        self.set(KIT, "Wdm120Supplement", 1)
        self.set(KIT, "Wdm600Files", 1)
        self.set(KIT, "WdmApproximate", approximate)
        self.set(KIT, "InstallLocation", location or str(self.kit))
        (self.scratch / "WKW120.VXD").write_bytes(VXD)

    exe = "k98.exe"
    old_exe = "k98old.exe"
    control = CONTROL
    kitkey = KIT

    def launch(self, args):
        """Run one Setup or Uninstall with a TEMP of its own. Setups that share one can take each other's
        plug-in folder, and then a System::Call does nothing and leaves its own text behind; a Setup stopped
        part way also never removes its folder."""
        with tempfile.TemporaryDirectory(prefix="temp-", dir=self.scratch, ignore_cleanup_errors=True) as own:
            return subprocess.run(args, cwd=self.scratch, timeout=300, env=dict(os.environ, TEMP=own, TMP=own),
                                  creationflags=subprocess.CREATE_NO_WINDOW).returncode

    def run(self, op="install", stop=None, explicit=1, restart=None, cut=None, exe=None, sel=None,
            remove=None, code=0, fault=None, version=None):
        result = self.scratch / "result.txt"
        result.unlink(missing_ok=True)
        args = [str(self.scratch / (exe or self.exe)), "/S", "/OP=" + op, "/EXPLICIT=%d" % explicit]
        if stop is not None:
            args.append("/STOP=%d" % stop)
        if cut is not None:
            args.append("/CUT=%d" % cut)
        if sel is not None:
            args.append("/SEL=%d" % sel)
        if remove is not None:
            args.append("/REMOVE=%d" % remove)
        if fault is not None:
            args.append("/FAULT=" + fault)
        if version is not None:
            args.append("/VERSION=" + version)
        returned = self.launch(args)
        if stop in STOPS or cut in CUTS:
            assert returned == 9 and not result.exists(), ("stop", stop, returned)
            return None
        assert returned == code, (stop, returned)
        out = self.last = result.read_text(encoding="latin-1")
        reboot = out.endswith("|restart")
        if restart is not None:
            assert reboot == restart, (stop, out)
        return out.removesuffix("|restart")

    def run_code(self, op, fault="", at=None):
        """The exit code of a run that Setup stops itself (Abort)."""
        args = [str(self.scratch / self.exe), "/S", "/OP=" + op, "/EXPLICIT=1", "/FAULT=" + fault]
        if at is not None:
            args.append("/FAULTAT=%d" % at)
        return self.launch(args)

    def wininit(self):
        return self.scratch / "WININIT.INI"

    def clear_wininit(self):
        self.wininit().unlink(missing_ok=True)
        self.wininit().with_suffix(".BAK").unlink(missing_ok=True)

    def pending(self):
        """The paths WININIT.INI's [rename] section deletes (NUL=), lower case."""
        if not self.wininit().exists():
            return set()
        section, paths = None, set()
        for line in self.wininit().read_text(encoding="latin-1").splitlines():
            line = line.strip()
            if line.startswith("["):
                section = line.lower()
            elif section == "[rename]" and line.upper().startswith("NUL="):
                paths.add(line[4:].lower())
        return paths

    def lock_wininit(self):
        """WININIT.INI held open by another program, without sharing."""
        import ctypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.restype = ctypes.c_void_p
        if not self.wininit().exists():
            self.wininit().write_bytes(b"[rename]\r\n")
        handle = kernel.CreateFileW(str(self.wininit()), 0x80000000, 0, None, 3, 0, None)
        assert handle not in (None, ctypes.c_void_p(-1).value), ctypes.get_last_error()
        return lambda: kernel.CloseHandle(ctypes.c_void_p(handle))

    def queue_short(self, path):
        """As Delete /REBOOTOK writes it on Windows 9x: by the short path (the
        nearest folder that is there, by its short name, and the rest)."""
        import ctypes
        path, rest = Path(path), []
        while not path.exists():
            rest.insert(0, path.name)
            path = path.parent
        buffer = ctypes.create_unicode_buffer(300)
        assert ctypes.windll.kernel32.GetShortPathNameW(str(path), buffer, 300)
        self.queue("\\".join([buffer.value, *rest]))

    def queued(self, path):
        return str(path).lower() in self.pending()

    def queue(self, path):
        """As Delete /REBOOTOK writes it."""
        fresh = not self.wininit().exists()
        with open(self.wininit(), "a", encoding="latin-1", newline="") as ini:
            if fresh:
                ini.write("[rename]\r\n")
            ini.write("NUL=%s\r\n" % path)

    def restart(self):
        """Windows starts again: WININIT.INI's [rename] lines are carried out
        in their order (the deletions name images only) and the file becomes
        WININIT.BAK."""
        if self.wininit().exists():
            for path in self.pending():
                assert path.endswith(".sys"), path
            section = None
            for line in self.wininit().read_text(encoding="latin-1").splitlines():
                line = line.strip()
                to, mark, source = line.partition("=")
                if line.startswith("["):
                    section = line.lower()
                elif section == "[rename]" and mark and Path(source).exists():
                    if to.upper() == "NUL":
                        Path(source).unlink()
                    else:
                        Path(source).replace(to)
            self.wininit().with_suffix(".BAK").unlink(missing_ok=True)
            self.wininit().rename(self.wininit().with_suffix(".BAK"))

    def relocate(self, folder):
        """The kit's folder moved to another (a kit installed there)."""
        self.set(self.kitkey, "InstallLocation", str(folder))

    def run_uninstaller(self, stop=None, fault=None):
        """Desktop Setup's uninstall section (its KMDF part) in place: the
        exit code, and what un.onUninstFailed saw if it ran."""
        failed = self.scratch / "uninstall-failed.txt"
        failed.unlink(missing_ok=True)
        settled = self.scratch / "settled.txt"
        settled.unlink(missing_ok=True)
        args = [str(self.scratch / "unused.exe"), "/S"]
        if stop is not None:
            args.append("/STOP=%d" % stop)
        if fault is not None:
            args.append("/FAULT=" + fault)
        args.append("_?=" + str(self.scratch))
        code = self.launch(args)
        if failed.exists():
            assert settled.exists() and "un.SettleSystemHive" in settled.read_text(encoding="latin-1"), \
                "a failed uninstall did not settle the SYSTEM hive"
        return code, failed.read_text(encoding="latin-1") if failed.exists() else None

    def uninstall(self, stop=None):
        """A full uninstall through that section: the removal, the record it
        keeps of its own, and the kit's key gone; later a Setup writes the
        kit's own values again."""
        values = {name: data for name, (data, kind) in self.registry(self.kitkey)[self.kitkey][0].items()
                  if not name.startswith("Kmdf")}
        code, failed = self.run_uninstaller(stop)
        assert code == 0 and failed is None, (code, failed)
        assert self.key(self.kitkey) is None
        for name, data in values.items():
            self.set(self.kitkey, name, data)

    def finish_removal(self):
        """Setup never deletes an image itself: every image a removal left is
        given to the next start; after it a removal takes the rest."""
        kmdf = self.kit / "KMDF"
        if kmdf.exists():
            for image in kmdf.glob("*/*.SYS"):
                assert self.queued(image), image
        if self.value(self.kitkey, "Kmdf98Setup") == "retired":
            self.restart()
            assert self.run("remove") == "|"

    def keep_values(self, path):
        """Make a key's values readable but not writable (lock(path, False) ends it)."""
        self.lock(path, sddl="D:P(D;;DCLCSD;;;WD)(A;;KR;;;WD)(A;;WDRC;;;WD)")

    def lock(self, path, locked=True, sddl=None):
        """Make a key unreadable and undeletable (or as before) for Everyone."""
        import ctypes
        from ctypes import wintypes
        advapi = ctypes.WinDLL("advapi32")
        sd = ctypes.c_void_p()
        text = sddl or "D:P(D;;KRSD;;;WD)(A;;KA;;;WD)" if locked else "D:(A;;KA;;;WD)"
        assert advapi.ConvertStringSecurityDescriptorToSecurityDescriptorW(text, 1, ctypes.byref(sd), None)
        handle = wintypes.HKEY()
        assert advapi.RegOpenKeyExW(wintypes.HKEY(0x80000001), path, 0, 0x40000, ctypes.byref(handle)) == 0
        assert advapi.RegSetKeySecurity(handle, 4, sd) == 0
        advapi.RegCloseKey(handle)
        ctypes.windll.kernel32.LocalFree(sd)

    def registry(self, path=BASE, times=False):
        with self.key(path) as key:
            children, values, changed = self.reg.QueryInfoKey(key)
            data = {}
            for i in range(values):
                name, value, kind = self.reg.EnumValue(key, i)
                data[name] = (value, kind)
            tree = {path: (data, changed if times else None)}
            for i in range(children):
                child = self.reg.EnumKey(key, i)
                tree.update(self.registry(path + "\\" + child, times))
        return tree

    def files(self):
        return {p.name: (p.read_bytes(), p.stat().st_mtime_ns, p.stat().st_ctime_ns)
                for p in self.folder().iterdir()}

    def failed_refresh(self, stop):
        """The installed build stays, each file whole, and the next run finishes."""
        assert self.run(stop=stop, restart=False).startswith("Setup could not refresh")
        assert self.value(KIT, "Kmdf98Setup") == "installed"
        # A failed commit puts the selection back (stops 36 and 99 write it).
        assert self.value(CONTROL, "Route") == "own" and self.value(CONTROL, "ActiveBuild") == self.ident, stop
        for leaf, data in FILES.items():
            assert (self.folder() / leaf).read_bytes() in (OLD_FILES[leaf], data), (stop, leaf)
        assert self.run() == "|"
        self.installed()
        assert set(self.files()) == set(FILES)

    def metadata(self, ident, extra=True, files=FILES):
        """The values the VxD's reader checks for a build of these images."""
        builds = self.control + "\\Builds\\" + ident
        for leaf, prefix in (("WDFLDR.SYS", "WdfLdr"), ("WDF01000.SYS", "Wdf01000")):
            self.set(builds, prefix + "Size", len(files[leaf]))
            key = self.key(builds, True)
            self.reg.SetValueEx(key, prefix + "Sha256", 0, self.reg.REG_BINARY, hashlib.sha256(files[leaf]).digest())
            key.Close()
            if extra:
                self.set(builds, prefix + "EntryRva", 4096)
                self.set(builds, prefix + "ImageSize", 8192)

    def refresh_fixture(self, registry_damage=False):
        self.reset()
        assert self.run(restart=True) == "|"
        for leaf, data in OLD_FILES.items():
            (self.folder() / leaf).write_bytes(data)
        if registry_damage:
            self.reg.DeleteKey(self.reg.HKEY_CURRENT_USER, SERVICE)
            self.set(CONTROL + "\\Builds\\" + self.ident, "WdfLdrImageSize", 1)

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
        self.finish_removal()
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


def moved_image(rig, line, image):
    """A line that names an installed build's image without deleting it:
    Setup refuses the build before any write; the same line in another
    section, or for another file, names nothing."""
    assert rig.run() == "|"
    before = rig.registry()
    rig.wininit().write_text("[rename]\r\n" + (line % ((image,) * line.count("%s"))) + "\r\n", newline="")
    assert rig.run("preflight").endswith("run Setup again."), line
    assert "Restart Windows, then run Setup again." in rig.run(), line
    assert rig.registry() == before, line
    rig.wininit().write_text("[rename]\r\nC:\\B.SYS=%s2\r\n[other]\r\nC:\\B.SYS=%s\r\n" % (image, image), newline="")
    assert rig.run() == "|", line


def saved_first(rig, kit):
    """The record of a build is saved before there is a folder for it (issue 0047)."""
    flushed = rig.scratch / "flush.txt"
    flushed.unlink(missing_ok=True)
    (rig.scratch / "drive.txt").unlink(missing_ok=True)
    assert rig.run() == "|"
    first = flushed.read_text(encoding="latin-1").splitlines()[0]
    # Both files have their names, and nothing names the build yet, when the drive is flushed.
    assert (rig.scratch / "drive.txt").read_text(encoding="ascii").splitlines()[0] == "new/new/"
    assert first.startswith("none ") and first.endswith(kit), first
    return 1


def cut_cases(rig, system, KIT, CONTROL):
    """A folder without a record: what a power cut in the first installation leaves is Setup's (issue 0047);
    with any other content, or beside a selection, it stays another's."""
    count = 0
    foreign = f"The own KMDF for Windows {system} was not installed: a KMDF selection, build or folder"
    whole = {leaf: data for leaf, data in FILES.items()}
    staged = {leaf.replace(".SYS", ".N16"): data for leaf, data in FILES.items()}
    loader, library = (leaf for leaf in FILES if leaf.startswith("WDFLDR")), (leaf for leaf in FILES if leaf.startswith("WDF01"))
    loader, library = next(loader), next(library)
    ours = ({}, {loader: whole[loader]}, whole, staged, {"WDFLDR.N16": b""}, {"WDFLDR.N16": whole[loader], "WDF01000.N16": b""},
            {loader: whole[loader], "WDF01000.N16": whole[library]}, {"WDFLDR.N16": b"", "NOTES.TXT": b"a user's"},
            {"WDFLDR.N16": b"partial"}, {"WDF01000.N16": whole[loader]})
    others = ({loader: b"other"}, {loader: b""}, {loader: whole[loader], library: b"other"}, {loader: b"other", "WDFLDR.N16": b""},
              {loader: whole[library]}, {"WDFLDR.O15": whole[loader]})
    for files, taken in [(f, True) for f in ours] + [(f, False) for f in others]:
        rig.reset()
        for path in rig.scratch.glob("WDF*.B??"):
            path.unlink()
        rig.folder().mkdir(parents=True)
        for leaf, data in files.items():
            (rig.folder() / leaf).write_bytes(data)
        out = rig.run()
        assert (out == "|") == taken and (taken or out.startswith(foreign)), (files, out)
        there = {path.name: path.read_bytes() for path in rig.folder().iterdir()}
        if taken:
            rig.installed()
            assert there == dict(whole, **{leaf: data for leaf, data in files.items() if leaf == "NOTES.TXT"}), there
            # A staged name that holds something else is kept, in the Windows folder.
            aside = {path.name: path.read_bytes() for path in rig.scratch.glob("WDF*.B??")}
            assert aside == {leaf.replace(".N16", ".B01"): data for leaf, data in files.items()
                             if leaf.endswith(".N16") and data and data != staged[leaf]}, aside
        else:
            assert there == files and rig.value(KIT, "Kmdf98Setup") is None, there
        count += 1
    # Whole files, and a selection that no record accounts for.
    rig.reset()
    rig.folder().mkdir(parents=True)
    for leaf, data in whole.items():
        (rig.folder() / leaf).write_bytes(data)
    rig.set(CONTROL, "ActiveBuild", rig.ident)
    assert rig.run().startswith(foreign)
    return count + 1


def cases(rig):
    count = 0
    # A fresh install, a repeat, removal.
    rig.reset()
    assert rig.run(restart=True) == "|"
    rig.installed()
    files, registry = rig.files(), rig.registry(times=True)
    assert rig.run(restart=False) == "|"
    assert rig.files() == files and rig.registry(times=True) == registry
    rig.set(KIT, "KmdfRegistrationMissing", 1)
    assert rig.run("remove") == "|"
    rig.clean()
    count += 3
    rig.reset()
    count += saved_first(rig, KIT)
    count += cut_cases(rig, "98", KIT, CONTROL)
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
    # A partial stage must never be promoted. The old live name may be
    # absent only while an intact held copy is available in the rename gap.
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
    # Exercise both files, including a failed second rename after the first
    # file moved. Also verify that fresh failures remove their own files.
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
    (rig.folder() / "WDFLDR.SYS").unlink()
    assert rig.run() == "|"
    rig.installed()
    count += 1
    # Upgrade from another ID: published before the old build is retired.
    def old_fixture():
        rig.reset()
        old = rig.kit / "KMDF" / OLD_ID
        old.mkdir(parents=True)
        for leaf, data in OLD_BYTES.items():
            (old / leaf).write_bytes(data)
        for name, data in (("Kmdf98Setup", "installed"), ("Kmdf98Build", OLD_ID), ("Kmdf98Created", 3)):
            rig.set(KIT, name, data)
        rig.metadata(OLD_ID, files=OLD_BYTES)
        rig.set(CONTROL, "ActiveBuild", OLD_ID)
        rig.set(CONTROL, "Route", "own")
        rig.set(VERSIONS, "Service", "WkWdf01000")
        rig.key(SERVICE, True).Close()
    old_fixture()
    count += saved_first(rig, KIT)
    count += upgrade_cases(rig, KIT, CONTROL, old_fixture, rig.installed)
    # An incoming build's key or folder the record does not account for is
    # foreign even beside a record (another build's upgrade).
    for plant in ("key", "folder"):
        old_fixture()
        if plant == "key":
            rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)
        else:
            rig.folder().mkdir(parents=True)
            (rig.folder() / "WDFLDR.SYS").write_bytes(b"other")
        assert rig.run().startswith("The own KMDF for Windows 98 was not installed: a KMDF selection"), plant
        assert rig.value(KIT, "Kmdf98Build") == OLD_ID and rig.value(KIT, "Kmdf98Next") is None
        count += 1
    count += legacy_cases(rig, KIT, CONTROL, rig.installed)
    # A build whose image WININIT.INI moves away or replaces at the next start
    # is no more usable than one it deletes: refused. (This pair takes 8.3
    # kit folders only; the Windows 95 harness has the short names.)
    for line in ("%s.BAK=%s", "%s=C:\\OTHER.SYS", "C:\\BACKUP.SYS=%s"):
        rig.reset()
        moved_image(rig, line, str(rig.folder() / "WDF01000.SYS"))
        count += 1
    # A move is not the deletion a removal needs: the image is given after the
    # line that puts another file in its place, and Setup says the files go only
    # when it was; a deletion the move follows is not the last word either.
    log = rig.scratch / "setup.log"
    goes, stays = "its files go when Windows next starts.", "the next run of Setup deals with its files."
    other = rig.scratch / "OTHER.SYS"
    for lines, stop in ((("%s=" + str(other),), None), (("NUL=%s", "%s=" + str(other)), None), (("%s=" + str(other),), 46)):
        rig.reset()
        assert rig.run() == "|"
        image = rig.folder() / "WDF01000.SYS"
        other.write_bytes(b"another file")
        rig.wininit().write_text("[rename]\r\n" + "".join(line % image + "\r\n" for line in lines)
                                 + "[other]\r\nNUL=%s\r\n" % other, newline="")
        log.unlink(missing_ok=True)
        assert rig.run("remove", stop=stop) == "|", lines
        text = log.read_text(encoding="latin-1")
        assert (goes in text) == (stop is None) and (stays in text) == (stop == 46), (lines, stop, text)
        rig.restart()
        assert image.exists() == (stop == 46), (lines, stop)
        assert rig.run("remove") == "|"
        rig.restart()
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # Both images gone, one of them put back by a move at the next start: the
    # build stays the record's, so the file is Setup's to take then.
    rig.reset()
    assert rig.run() == "|"
    image = rig.folder() / "WDF01000.SYS"
    for leaf in FILES:
        (rig.folder() / leaf).unlink()
    other = rig.folder() / "OTHER.SYS"
    other.write_bytes(b"another file")
    rig.wininit().write_text("[rename]\r\n%s=%s\r\n" % (image, other), newline="")
    log.unlink(missing_ok=True)
    assert rig.run("remove") == "|"
    assert rig.value(KIT, "Kmdf98Retired") == rig.ident and stays in log.read_text(encoding="latin-1")
    rig.restart()
    assert image.exists() and not other.exists()
    assert rig.run("remove") == "|" and rig.queued(image)
    rig.restart()
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    # A silent Setup whose log line cannot be written still owes the restart.
    asked = "KMDF: restart Windows to use the framework"
    rig.reset()
    log.unlink(missing_ok=True)
    assert rig.run(fault="restart_log", restart=True) == "|"
    assert rig.value(KIT, "Kmdf98Restart") == "1" and asked not in log.read_text(encoding="latin-1")
    assert rig.run(restart=True) == "|"
    assert rig.value(KIT, "Kmdf98Restart") is None and asked in log.read_text(encoding="latin-1")
    log.unlink()
    assert rig.run(restart=False) == "|"
    assert not log.exists() or asked not in log.read_text(encoding="latin-1")
    # Maintenance that keeps the framework but does not install it asks too.
    rig.set(KIT, "Kmdf98Restart", "1")
    assert rig.run("maintenance", sel=0, restart=True) == "|"
    assert rig.value(KIT, "Kmdf98Restart") is None and rig.value(CONTROL, "Route") == "own"
    assert asked in log.read_text(encoding="latin-1")
    assert rig.run("maintenance", sel=0, restart=False) == "|"
    count += 1
    # And so does a repair cut once the missing image is back.
    (rig.folder() / "WDF01000.SYS").unlink()
    rig.run(stop=16)
    assert (rig.folder() / "WDF01000.SYS").exists()
    assert rig.run(restart=True) == "|"
    assert rig.run(restart=False) == "|"
    count += 2
    # Maintenance that keeps the framework without installing it (/KMDF=none;
    # compile_program checks that Setup then stops short of the removal) takes the
    # replaced build's leftovers once Windows has deleted its files.
    old_fixture()
    assert rig.run() == "|"
    rig.restart()
    assert rig.value(KIT, "Kmdf98Retired") == OLD_ID and (rig.kit / "KMDF" / OLD_ID).is_dir()
    assert rig.run("maintenance", sel=0) == "|"
    assert rig.value(KIT, "Kmdf98Retired") is None and not (rig.kit / "KMDF" / OLD_ID).exists()
    rig.installed()
    count += 1
    # And it leaves the build a cut run was going to, also one still listed as
    # retired from before: the next run installs it.
    old_fixture()
    rig.folder().mkdir(parents=True)
    for leaf, data in FILES.items():
        (rig.folder() / leaf).write_bytes(data)
    for name in ("Kmdf98Next", "Kmdf98Retired"):
        rig.set(KIT, name, rig.ident)
    assert rig.run("maintenance", sel=0) == "|"
    assert not rig.pending() and rig.value(KIT, "Kmdf98Next") == rig.ident, rig.pending()
    assert rig.run() == "|"
    rig.installed()
    count += 1
    # Registrations that were there before are never claimed because a look
    # at them failed: the installation stops, and they stay after a removal.
    for fault in ("service_probe", "library_probe"):
        rig.reset()
        rig.key(SERVICE, True).Close()
        rig.set(VERSIONS, "Service", "WkWdf01000")
        assert rig.run(fault=fault) != "|", fault
        assert rig.key(SERVICE) is not None and rig.value(VERSIONS, "Service") == "WkWdf01000", fault
        rig.restart()
        assert rig.run() == "|", fault
        assert rig.value(KIT, "Kmdf98Created") == 0, fault
        assert rig.run("remove") == "|"
        assert rig.key(SERVICE) is not None and rig.value(VERSIONS, "Service") == "WkWdf01000", fault
        count += 1
    # A removal cut part way, then ordinary maintenance: it finishes the
    # removal and lays nothing again; one that cannot finish it is an error,
    # and so is a mark that cannot be read, before anything is changed.
    rig.reset()
    assert rig.run() == "|"
    builds = CONTROL + "\\Builds\\" + rig.ident
    rig.lock(builds)
    try:
        assert rig.run("remove") != "|"
    finally:
        rig.lock(builds, False)
    assert rig.value(KIT, "Kmdf98Setup") == "removing"
    rig.restart()
    out = rig.run("default", fault="remove_mark", code=2)
    assert out.startswith("aborted:Setup could not write the KMDF record"), out
    before = rig.registry()
    rig.last = None
    assert rig.run_code("default", fault="record_get_setup") == 2 and rig.registry() == before
    assert rig.run("default") == "|"
    assert rig.value(KIT, "Kmdf98Setup") in ("retired", None) and rig.value(CONTROL, "ActiveBuild") is None
    rig.clean()
    count += 1
    # The mark unreadable once, at each of the run's reads in turn: a run that
    # ends well has finished the removal, one that has not is an error.
    failed = at = 0
    while True:
        at += 1
        rig.reset()
        assert rig.run() == "|"
        rig.run("remove", fault="remove_created")
        assert rig.value(KIT, "Kmdf98Setup") == "removing" and rig.value(CONTROL, "Route") == "own"
        rig.restart()
        code = rig.run_code("default", fault="record_get_setup", at=at)
        assert code in (0, 2), (at, code)
        if code == 0:
            assert rig.value(CONTROL, "Route") is None and rig.value(CONTROL, "ActiveBuild") is None, at
            break
        failed += 1
    assert failed >= 4, failed
    count += 1
    # An installed framework stays chosen in the same run.
    rig.reset()
    assert rig.run() == "|"
    assert rig.run("default") == "|"
    rig.installed()
    count += 1
    # A maintenance run that cannot read the record's mark changes nothing.
    rig.reset()
    assert rig.run() == "|"
    before = rig.registry()
    assert rig.run("maintenance", sel=0, fault="record_get_setup", code=2).startswith("aborted:Setup could not read the KMDF record")
    assert rig.registry() == before
    count += 1
    # A first installation that leaves KMDF out takes an uninstall's list
    # further, on a build that is not offered KMDF as well.
    for version in ("4.10.2222", "4.10.2223"):
        rig.reset()
        assert rig.run() == "|"
        rig.uninstall(46)
        assert not rig.pending()
        assert rig.run("leftout", version=version) == "|"
        assert rig.value(KIT, "Kmdf98Setup") == "retired" and rig.queued(rig.folder() / "WDFLDR.SYS"), version
        rig.restart()
        assert rig.run("maintenance", sel=0, version=version) == "|"
        # (clean would finish a record still there.)
        assert rig.value(KIT, "Kmdf98Setup") is None and not rig.folder().exists(), version
        rig.clean()
        # The same when a maintenance run is the first to find the list.
        rig.reset()
        assert rig.run() == "|"
        rig.uninstall(46)
        assert rig.run("maintenance", sel=0, version=version) == "|"
        assert rig.value(KIT, "Kmdf98Setup") == "retired" and rig.queued(rig.folder() / "WDFLDR.SYS"), version
        rig.restart()
        assert rig.run("maintenance", sel=0, version=version) == "|"
        assert rig.value(KIT, "Kmdf98Setup") is None and not rig.folder().exists(), version
        rig.clean()
    count += 6
    # The service registration that does not go keeps the record and its
    # ownership bits, so that the next removal still takes it.
    for path, reason in ((SERVICE, "Setup could not delete or read the KMDF service key"),
                         (VERSIONS, "Setup could not delete or read the KMDF library registration")):
        rig.reset()
        assert rig.run() == "|"
        rig.lock(path) if path == SERVICE else rig.keep_values(path)
        try:
            out = rig.run("remove")
            assert out.startswith(reason), out
            assert rig.value(KIT, "Kmdf98Setup") == "removing" and rig.value(KIT, "Kmdf98Created") == 3
        finally:
            rig.lock(path, False)
        assert rig.run("remove") == "|"
        rig.clean()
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
        ("route", {}, lambda: rig.set(CONTROL, "Route", "other")),
        ("microsoft beside a build", {}, lambda: (rig.set(CONTROL, "Route", "microsoft"),
                                                  rig.set(CONTROL, "ActiveBuild", "K2222222"))),
        ("active", {}, lambda: rig.set(CONTROL, "ActiveBuild", "K2222222")),
        ("builds", {}, lambda: rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)),
        ("folder", {}, lambda: (rig.folder().mkdir(parents=True),
                                (rig.folder() / "WDF01000.SYS").write_bytes(b"other"))),
        # A staging name Setup would rename or delete is not Setup's either.
        ("staging", {}, lambda: (rig.folder().mkdir(parents=True),
                                 (rig.folder() / "WDFLDR.O15").write_bytes(b"other"))),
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
            assert result.startswith("The own KMDF for Windows 98 was not installed") == (bool(explicit) or "microsoft" in label), label
            assert rig.value(KIT, "Kmdf98Setup") is None and rig.value(CONTROL, "ActiveBuild") in (None, "K2222222"), label
            if label not in ("folder", "staging"):
                assert not rig.folder().exists(), label
            count += 1
    # Desktop maintenance beside a removal's record whose queue write was
    # lost: with KMDF ticked, the base section leaves the record to the KMDF
    # section, which installs the build without it ever being queued;
    # unticked, it takes the record further (the images queued).
    for sel in (1, 0):
        rig.reset()
        assert rig.run() == "|"
        assert rig.run("remove", stop=46) == "|"
        assert rig.value(KIT, "Kmdf98Setup") == "retired" and not rig.pending()
        assert rig.run("maintenance", sel=sel) == "|", sel
        if sel:
            rig.installed()
            assert not rig.pending()
        else:
            assert rig.value(KIT, "Kmdf98Setup") == "retired"
            assert all(rig.queued(rig.folder() / leaf) for leaf in FILES)
        count += 1
    # An explicit /REMOVE-KMDF whose removal of that record fails stops
    # maintenance with an error; without the switch it is logged.
    rig.reset()
    assert rig.run() == "|"
    assert rig.run("remove", stop=46) == "|"
    builds = CONTROL + "\\Builds\\" + rig.ident
    rig.metadata(rig.ident)
    rig.lock(builds)
    try:
        out = rig.run("maintenance", sel=0, remove=1, code=2)
        assert out.startswith("aborted:Setup could not delete or read the KMDF build key"), out
        assert rig.run("maintenance", sel=0, remove=0) == "|"
    finally:
        rig.lock(builds, False)
    rig.drop(builds)
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    # The removal's last values, each made to fail to go: an error, the
    # record kept (an explicit /REMOVE-KMDF stops maintenance with it), and
    # the next removal finishes.
    for fault in ("final_setup", "final_build", "final_created"):
        rig.reset()
        assert rig.run() == "|"
        assert rig.run("remove") == "|"
        rig.restart()
        out = rig.run("remove", fault=fault)
        assert out.startswith("Setup could not write the KMDF record"), (fault, out)
        assert rig.value(KIT, "Kmdf98Setup") is not None, fault
        out = rig.run("maintenance", sel=0, remove=1, fault=fault, code=2)
        assert out.startswith("aborted:Setup could not write the KMDF record"), (fault, out)
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # An existing Service value of WkWdf01000 is kept by removal.
    rig.reset()
    rig.set(VERSIONS, "Service", "WkWdf01000")
    assert rig.run() == "|"
    rig.installed(made=1)
    assert rig.run("remove") == "|"
    rig.clean(keep_service=True)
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


# An upgrade from another build (record 0123, section 9.2, for both
# systems): the new build is laid and published beside the installed one,
# which stays whole and selected until then; it is then taken out of use:
# its images are given to the deletion Windows carries out at its next
# start (WININIT.INI), and Setup never deletes one itself.
OLD_ID = "K1111111"
OTHER_ID = "K2222222"
UPGRADE_STOPS = (1, 10, 13, 15, 4, 17, 6, 7, 40, 41, 18, 19, 43, 44, 42)
UPGRADE_PUBLISHED = (6, 7, 40, 41, 18, 19, 43, 44, 42)
UPGRADE_FAILS = (30, 31, 32, 33, 34, 35, 36, 99, 98, 97)


def upgrade_cases(rig, kit, control, old_fixture, installed, extra=True):
    count = 0
    old = rig.kit / "KMDF" / OLD_ID
    new = rig.kit / "KMDF" / rig.ident

    def loadable(ident, files):
        """The selection names ident and its values describe its images, as
        the VxD reads them at its start (on the 98 family the PELDR fields too)."""
        assert rig.value(control, "ActiveBuild") == ident and rig.value(control, "Route") == "own", ident
        builds = control + "\\Builds\\" + ident
        for leaf, prefix in (("WDFLDR.SYS", "WdfLdr"), ("WDF01000.SYS", "Wdf01000")):
            data = (rig.kit / "KMDF" / ident / leaf).read_bytes()
            assert data == files[leaf], (ident, leaf)
            assert rig.value(builds, prefix + "Size") == len(data), (ident, leaf)
            assert rig.value(builds, prefix + "Sha256") == hashlib.sha256(data).digest(), (ident, leaf)
            if extra:
                assert rig.value(builds, prefix + "EntryRva") == 4096, (ident, leaf)
                assert rig.value(builds, prefix + "ImageSize") == 8192, (ident, leaf)

    def old_intact():
        loadable(OLD_ID, OLD_BYTES)
        assert rig.value(kit, "Kmdf98Build") == OLD_ID and rig.value(kit, "Kmdf98Setup") == "installed"
        assert not any(rig.queued(old / leaf) for leaf in OLD_BYTES)

    def listed():
        value = rig.value(kit, "Kmdf98Retired")
        return value.split(",") if value else []

    def retired(ident=OLD_ID, files=OLD_BYTES, queued=True):
        """Taken out of use: listed, its key gone, its images whole and
        (unless the WININIT.INI write was lost) given to the next start."""
        assert ident in listed(), (ident, listed())
        assert rig.key(control + "\\Builds\\" + ident) is None, ident
        for leaf, data in files.items():
            path = rig.kit / "KMDF" / ident / leaf
            assert path.read_bytes() == data, (ident, leaf)
            assert rig.queued(path) == queued, (ident, leaf)

    def upgraded():
        installed()
        retired()
        assert rig.value(kit, "Kmdf98Next") is None and rig.value(kit, "Kmdf98Replaced") is None
        assert listed() == [OLD_ID], listed()

    def plant(ident, files, queue, key=True):
        folder = rig.kit / "KMDF" / ident
        folder.mkdir(parents=True, exist_ok=True)
        for leaf, data in files.items():
            (folder / leaf).write_bytes(data)
            if queue:
                rig.queue(folder / leaf)
        if key:
            rig.metadata(ident, extra)
        rig.set(kit, "Kmdf98Retired", ",".join(listed() + [ident]))

    def removed_in_this_boot(*idents):
        """Removed for the user at once: a record of its list only, every
        image left whole and given to the next start."""
        assert rig.value(kit, "Kmdf98Setup") == "retired"
        for name in ("Kmdf98Build", "Kmdf98Next", "Kmdf98Replaced", "Kmdf98Created", "Kmdf98Restart"):
            assert rig.value(kit, name) is None, name
        assert rig.value(control, "Route") is None and rig.value(control, "ActiveBuild") is None
        for ident in idents:
            folder = rig.kit / "KMDF" / ident
            for leaf in FILES:
                assert (folder / leaf).exists() and rig.queued(folder / leaf), (ident, leaf)

    # Published, flushed and read back: the old build taken out of use, its
    # images whole and given to the next start; a repeat changes nothing;
    # after the restart a run takes its folder and entry.
    old_fixture()
    assert rig.run(restart=True) == "|"
    upgraded()
    lines = rig.wininit().read_bytes()
    assert rig.run(restart=False) == "|"
    upgraded()
    assert rig.wininit().read_bytes() == lines
    rig.restart()
    assert not (old / "WDFLDR.SYS").exists() and old.exists()
    assert rig.run() == "|"
    installed()
    assert not old.exists() and listed() == []
    count += 3
    # A build whose images wait for the next start is refused, explicitly or
    # not, before any write; after the restart it installs.
    for explicit in (1, 0):
        old_fixture()
        plant(rig.ident, FILES, queue=True, key=False)
        before = rig.registry()
        out = rig.run(explicit=explicit)
        assert out.startswith("The own KMDF for Windows 9"), out
        assert "Restart Windows, then run Setup again." in out, out
        assert rig.run("preflight").endswith("Restart Windows, then run Setup again."), explicit
        assert rig.registry() == before
        old_intact()
        rig.restart()
        assert rig.run(explicit=explicit) == "|"
        upgraded()
        count += 1
    # A WININIT.INI write that is lost: the images stay, unqueued, and the
    # record keeps the build; the next run gives them again.
    old_fixture()
    log = rig.scratch / "setup.log"
    log.unlink(missing_ok=True)
    assert rig.run(stop=46) == "|"
    installed()
    retired(queued=False)
    assert "WININIT.INI does not name" in log.read_text(encoding="latin-1")
    assert rig.run() == "|"
    upgraded()
    count += 1
    # A list write that fails: the build stays the replaced one, its key and
    # images untouched, and the next run takes it out of use.
    old_fixture()
    log.unlink(missing_ok=True)
    assert rig.run(stop=45) == "|"
    installed()
    assert rig.value(kit, "Kmdf98Replaced") == OLD_ID and listed() == []
    assert rig.key(control + "\\Builds\\" + OLD_ID) is not None and not rig.queued(old / "WDFLDR.SYS")
    assert "list of retired KMDF builds" in log.read_text(encoding="latin-1")
    assert rig.run() == "|"
    upgraded()
    count += 1
    # A -> B -> C in one boot: the list keeps every build out of use.
    old_fixture()
    plant(OTHER_ID, FILES, queue=True, key=False)
    assert rig.run() == "|"
    installed()
    assert listed() == [OTHER_ID, OLD_ID], listed()
    rig.restart()
    assert rig.run() == "|"
    assert listed() == [] and not old.exists() and not (rig.kit / "KMDF" / OTHER_ID).exists()
    count += 1
    # A listed build whose images were never queued (a lost write), asked
    # for again: selected, its images checked and kept, it leaves the list
    # once the commit has read back; failing at the commit or its read-back,
    # or with its rollback cut, it stays listed and whole.
    old_fixture()
    plant(rig.ident, FILES, queue=False)
    times = {leaf: (new / leaf).stat().st_mtime_ns for leaf in FILES}
    assert rig.run() == "|"
    upgraded()
    assert {leaf: (new / leaf).stat().st_mtime_ns for leaf in FILES} == times
    count += 1
    for stop in (36, 99, 98, 97):
        for cut in (None, *CUTS):
            if cut is not None and stop not in (36, 99):
                continue
            old_fixture()
            plant(rig.ident, FILES, queue=False)
            rig.run(stop=stop, cut=cut)
            old_intact() if cut is None else loadable(OLD_ID, OLD_BYTES)
            assert rig.ident in listed() and not rig.queued(new / "WDFLDR.SYS"), (stop, cut)
            assert rig.run() == "|", (stop, cut)
            upgraded()
            count += 1
    # Cut anywhere: the selection names a whole build; the next run finishes.
    for stop in UPGRADE_STOPS:
        old_fixture()
        rig.run(stop=stop)
        if stop in UPGRADE_PUBLISHED:
            loadable(rig.ident, FILES)
        else:
            old_intact()
        assert rig.run() == "|", stop
        upgraded()
        count += 1
    # A failure before or at the commit leaves the old build selected and its
    # metadata and bytes kept; the new one stays the next build for a retry.
    for stop in UPGRADE_FAILS:
        old_fixture()
        out = rig.run(stop=stop, restart=False)
        assert out.startswith("Setup could not install build " + rig.ident), (stop, out)
        old_intact()
        assert rig.value(kit, "Kmdf98Next") == rig.ident and rig.value(kit, "Kmdf98Replaced") is None
        assert listed() == [] and not rig.pending()
        assert rig.run() == "|"
        upgraded()
        count += 1
    # A rollback cut at each of its steps: the old build stays selected and
    # whole; the next run finishes the upgrade, or a removal takes every
    # build out of use at once and deletes nothing itself.
    for stop in (36, 99):
        for cut in CUTS:
            for then in ("install", "remove"):
                old_fixture()
                rig.run(stop=stop, cut=cut)
                loadable(OLD_ID, OLD_BYTES)
                assert not rig.pending(), (stop, cut)
                if then == "install":
                    assert rig.run() == "|", (stop, cut)
                    upgraded()
                else:
                    assert rig.run("remove") == "|", (stop, cut)
                    removed_in_this_boot(OLD_ID, rig.ident)
                    rig.clean()
                count += 1
    # A rollback whose next-build write fails moves nothing more: the record
    # still names the new build installed and the old one replaced, so the
    # new one stays the record's; the next run's settling finishes the
    # rollback, then the upgrade.
    for stop in (99, 97):
        old_fixture()
        out = rig.run(stop=stop, fault="rollback_next", restart=False)
        assert out.startswith("Setup could not install build " + rig.ident), (stop, out)
        loadable(OLD_ID, OLD_BYTES)
        assert rig.value(kit, "Kmdf98Build") == rig.ident and rig.value(kit, "Kmdf98Replaced") == OLD_ID
        assert rig.value(kit, "Kmdf98Next") is None and not rig.pending()
        assert rig.run() == "|", stop
        upgraded()
        count += 1

    def both_owned():
        """Each build is one the record names: installed, next or replaced."""
        names = {rig.value(kit, name) for name in ("Kmdf98Build", "Kmdf98Next", "Kmdf98Replaced")}
        assert {OLD_ID, rig.ident} <= names, names
        assert not rig.pending()

    # Every later write of the rollback, and each write of the next run's
    # settling that finishes it, made to fail: the run stops there with both
    # builds the record's, and the run after finishes.
    for fault in ("rollback_build", "rollback_replaced"):
        old_fixture()
        out = rig.run(stop=99, fault=fault, restart=False)
        assert out.startswith("Setup could not install build " + rig.ident), (fault, out)
        loadable(OLD_ID, OLD_BYTES)
        both_owned()
        assert rig.run() == "|", fault
        upgraded()
        count += 1
    for fault in ("settle_next", "settle_build", "settle_replaced"):
        old_fixture()
        rig.run(stop=99, fault="rollback_next", restart=False)
        out = rig.run(fault=fault)
        assert out.startswith("Setup could not finish the earlier KMDF change"), (fault, out)
        loadable(OLD_ID, OLD_BYTES)
        both_owned()
        assert rig.run() == "|", fault
        upgraded()
        count += 1
    # The settling of a published upgrade, each write made to fail.
    for fault in ("publish_replaced", "publish_build", "publish_setup", "publish_next"):
        old_fixture()
        rig.run(stop=7)
        out = rig.run(fault=fault)
        assert out.startswith("Setup could not finish the earlier KMDF change"), (fault, out)
        loadable(rig.ident, FILES)
        both_owned()
        assert rig.run() == "|", fault
        upgraded()
        count += 1
    # A selection that cannot be put back, whole or part way (Route written
    # back, ActiveBuild not yet): nothing is taken out of use, and the next
    # run decides by it.
    for cut in (37, 38):
        old_fixture()
        out = rig.run(stop=99, cut=cut)
        assert out.startswith("Setup could not put back the earlier KMDF selection"), out
        assert rig.value(control, "ActiveBuild") == (OLD_ID if cut == 37 else rig.ident), cut
        assert rig.value(control, "Route") == "own", cut
        assert rig.value(kit, "Kmdf98Build") == rig.ident and rig.value(kit, "Kmdf98Replaced") == OLD_ID
        assert rig.value(kit, "Kmdf98Next") is None and listed() == []
        assert rig.value(kit, "Kmdf98Setup") == "installed"
        assert (new / "WDFLDR.SYS").exists() and (old / "WDFLDR.SYS").exists() and not rig.pending()
        assert rig.run() == "|"
        upgraded()
        count += 1
    # Removal at once after an upgrade, or part way through one: every image
    # it named stays whole and is given to the next start (the build the
    # running VxD captured among them); a second removal before the restart
    # changes nothing; an installation before the restart is refused; after
    # it a removal finishes, or an installation is a fresh one.
    for stop in (None, 1, 7, 40, 41, 43, 44, 42):
        old_fixture()
        rig.run(stop=stop)
        assert rig.run("remove") == "|", stop
        published = stop is None or stop in UPGRADE_PUBLISHED
        removed_in_this_boot(OLD_ID, *((rig.ident,) if published else ()))
        before = rig.registry(), rig.wininit().read_bytes()
        assert rig.run("remove") == "|", stop
        assert (rig.registry(), rig.wininit().read_bytes()) == before, stop
        if published:
            assert "Restart Windows" in rig.run(), stop
            assert (rig.registry(), rig.wininit().read_bytes()) == before, stop
        if stop in (None, 42):
            rig.restart()
            assert rig.run() == "|", stop
            installed()
            assert listed() == [] and not old.exists(), stop
            assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # A read of WININIT.INI that fails after it was opened counts as naming
    # the build: refused before any write.
    old_fixture()
    rig.queue(rig.kit / "KMDF" / OTHER_ID / "WDFLDR.SYS")
    before = rig.registry()
    out = rig.run(stop=48)
    assert "Restart Windows, then run Setup again." in out, out
    assert rig.registry() == before
    old_intact()
    rig.clear_wininit()
    assert rig.run() == "|"
    upgraded()
    count += 1
    # The previous build's Setup run again after a cut between publication
    # and retirement: it is selected again and never queued; the other one is
    # taken out of use; after the restart the upgrade is repeated.
    for stop in (40, 41):
        old_fixture()
        rig.run(stop=stop)
        assert rig.run(exe=rig.old_exe) == "|", stop
        loadable(OLD_ID, OLD_BYTES)
        assert rig.value(kit, "Kmdf98Build") == OLD_ID and rig.value(kit, "Kmdf98Replaced") is None
        assert not any(rig.queued(old / leaf) for leaf in OLD_BYTES), stop
        retired(rig.ident, FILES)
        rig.restart()
        assert all((old / leaf).exists() for leaf in OLD_BYTES)
        assert rig.run() == "|", stop
        upgraded()
        count += 1
    # A WININIT.INI that cannot be read counts as naming the build: refused
    # before any write, and installed once it can be read.
    old_fixture()
    before = rig.registry()
    unlock = rig.lock_wininit()
    try:
        out = rig.run()
        preflight = rig.run("preflight")
    finally:
        unlock()
    assert "Restart Windows, then run Setup again." in out and preflight.endswith("run Setup again."), out
    assert rig.registry() == before
    old_intact()
    assert rig.run() == "|"
    upgraded()
    count += 1
    # An image Setup cannot hold open is not given to the deletion (Delete
    # would delete it now): kept, logged, and given by the next run.
    old_fixture()
    log.unlink(missing_ok=True)
    assert rig.run(stop=47) == "|"
    installed()
    retired(queued=False)
    assert "could not hold" in log.read_text(encoding="latin-1")
    assert rig.run() == "|"
    upgraded()
    count += 1
    # A full uninstall keeps the list past the kit's key (KMDF98_LEFT): a
    # Setup before the restart is refused, after it takes the list over and
    # finishes it; a lost queue write is given again by that Setup; and a
    # build folder left empty, with no record, is reused.
    root = kit.rsplit("\\", 1)[0] + "\\Software\\WdmKit\\KmdfCleanup"
    left = root + "\\" + str(rig.kit).replace("\\", "/")
    for stop in (None, 46):
        old_fixture()
        assert rig.run() == "|"
        rig.uninstall(stop)
        assert set(rig.value(left, "Builds").split(",")) == {OLD_ID, rig.ident}
        assert rig.value(kit, "Kmdf98Setup") is None and rig.value(kit, "Kmdf98Retired") is None
        if stop is None:
            assert "Restart Windows" in rig.run()
            rig.restart()
        assert rig.run() == "|", stop
        installed()
        assert rig.key(left) is None, stop
        if stop is None:
            assert not old.exists() and listed() == []
        else:
            retired()
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # A handoff that does not read back keeps the kit and its record; the
    # next Uninstall completes it.
    old_fixture()
    assert rig.run() == "|"
    code, failed = rig.run_uninstaller(49)
    assert code == 2 and failed.startswith("Setup could not keep the KMDF record of build"), (code, failed)
    assert rig.value(kit, "Kmdf98Setup") == "retired" and set(listed()) == {OLD_ID, rig.ident}
    assert rig.key(left) is None
    rig.uninstall()
    assert set(rig.value(left, "Builds").split(",")) == {OLD_ID, rig.ident}
    count += 1
    # Two kit folders uninstalled in turn keep a list each; a Setup in the
    # first takes over only its own.
    second = rig.kit / "KITB"
    second.mkdir()
    rig.relocate(second)
    assert rig.run() == "|"
    rig.uninstall()
    other_left = root + "\\" + str(second).replace("\\", "/")
    assert rig.value(other_left, "Builds") == rig.ident
    assert set(rig.value(left, "Builds").split(",")) == {OLD_ID, rig.ident}
    rig.relocate(rig.kit)
    rig.restart()
    assert rig.run() == "|"
    installed()
    assert rig.key(left) is None and rig.value(other_left, "Builds") == rig.ident
    assert rig.run("remove") == "|"
    rig.clean()
    rig.drop(root)
    count += 1
    old_fixture()
    assert rig.run() == "|"
    rig.uninstall()
    rig.restart()
    rig.drop(left)
    assert new.exists() and not any(new.iterdir())
    assert rig.run() == "|"
    installed()
    count += 1
    # An installation beside a removal's record, stopped before it names its
    # build, keeps the listed build the record's (its key and folder there).
    rig.reset()
    plant(rig.ident, FILES, queue=False)
    rig.set(kit, "Kmdf98Setup", "retired")
    rig.run(stop=9)
    assert rig.value(kit, "Kmdf98Setup") == "pending" and rig.ident in listed()
    assert rig.run() == "|"
    installed()
    assert rig.ident not in listed()
    count += 1
    # Unreadable keys count as there: a foreign incoming key is refused, and
    # a build key removal cannot delete keeps the record.
    old_fixture()
    builds = control + "\\Builds\\" + rig.ident
    rig.set(builds, "WdfLdrSize", 1)
    rig.lock(builds)
    try:
        out = rig.run()
        assert "a KMDF selection, build or folder that this Setup did not record" in out, out
    finally:
        rig.lock(builds, False)
    rig.drop(builds)
    assert rig.run() == "|"
    rig.lock(builds)
    try:
        out = rig.run("remove")
        assert out.startswith("Setup could not delete or read the KMDF build key"), out
        assert rig.value(kit, "Kmdf98Setup") == "removing"
    finally:
        rig.lock(builds, False)
    assert rig.run("remove") == "|"
    rig.clean()
    count += 2
    # The commit's own delete of the next-build value, made to fail: the
    # upgrade is rolled back, both builds the record's.
    old_fixture()
    out = rig.run(fault="commit_next", restart=False)
    assert out.startswith("Setup could not install build " + rig.ident), out
    loadable(OLD_ID, OLD_BYTES)
    both_owned()
    assert rig.run() == "|"
    upgraded()
    count += 1
    # A selection that cannot be read decides nothing.
    old_fixture()
    rig.lock(control)
    try:
        before = rig.registry(kit)
        for op in ("install", "remove"):
            out = rig.run(op)
            assert "KMDF" in out and out != "|", (op, out)
            assert rig.registry(kit) == before, op
    finally:
        rig.lock(control, False)
    old_intact()
    count += 1
    # A list with no room for one more build: the removal keeps the record.
    old_fixture()
    full = ",".join("K%07d" % i for i in range(113))
    rig.set(kit, "Kmdf98Retired", full)
    # (Each with an image, so that the sweep cannot make room.)
    for ident in full.split(","):
        (rig.kit / "KMDF" / ident).mkdir()
        (rig.kit / "KMDF" / ident / "WDFLDR.SYS").write_bytes(b"listed")
    out = rig.run("remove")
    assert out.startswith("The list of retired KMDF builds in"), out
    assert rig.value(kit, "Kmdf98Build") == OLD_ID and rig.value(kit, "Kmdf98Retired") == full
    rig.restart()
    assert not any(rig.queued(old / leaf) for leaf in OLD_BYTES)
    count += 1
    # After the restart that deletes them there is room again.
    # First with only one of them gone (the others in use at that start): it
    # makes room for the build.
    gone, *rest = full.split(",")
    for ident in rest:
        (rig.kit / "KMDF" / ident / "WDFLDR.SYS").write_bytes(b"listed")
    shutil.rmtree(rig.kit / "KMDF" / gone)
    assert rig.run("remove") == "|"
    removed_in_this_boot(OLD_ID)
    assert set(listed()) == {OLD_ID, *rest}
    for ident in rest:
        shutil.rmtree(rig.kit / "KMDF" / ident)
    assert rig.run("remove") == "|"
    assert listed() == [OLD_ID]
    rig.clean()
    count += 1
    # An upgrade cut once its build was selected, resumed by a run that fails
    # its own check: the replaced build is still whole, recorded and not
    # given to the next start's deletion, until a run has read back.
    old_fixture()
    rig.run(stop=6)
    rig.set(control + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)
    out = rig.run(stop=99, restart=False)
    assert out.startswith("Setup could not refresh"), out
    assert rig.value(kit, "Kmdf98Replaced") == OLD_ID and not rig.pending()
    for leaf, data in OLD_BYTES.items():
        assert (old / leaf).read_bytes() == data, leaf
    assert rig.key(control + "\\Builds\\" + OLD_ID) is not None
    assert rig.run() == "|"
    upgraded()
    count += 1
    # The same cut, then a third build's Setup that fails: the first build
    # is still whole and not given away; once the third reads back, both are.
    for stop, fault in ((99, None), (30, None), (36, None), (1, None), (6, None), (7, None), (40, None), (None, "install_next"),
                        (None, "install_replaced"), (None, "install_get_replaced"), (None, "install_get_retired")):
        old_fixture()
        plant(OTHER_ID, FILES, queue=False)
        rig.set(kit, "Kmdf98Next", OTHER_ID)
        rig.set(control, "ActiveBuild", OTHER_ID)
        with rig.key(kit) as key:
            rig.reg.DeleteValue(key, "Kmdf98Retired")
        out = rig.run(stop=stop, fault=fault, restart=None)
        if stop in STOPS:
            assert out is None
        else:
            assert out != "|", (stop, fault)
            assert rig.value(control, "ActiveBuild") == OTHER_ID and rig.value(kit, "Kmdf98Build") == OTHER_ID
        assert not rig.pending() and rig.key(control + "\\Builds\\" + OLD_ID) is not None
        for leaf, data in OLD_BYTES.items():
            assert (old / leaf).read_bytes() == data, leaf
        assert OLD_ID in listed() or rig.value(kit, "Kmdf98Replaced") == OLD_ID
        assert rig.run() == "|"
        installed()
        assert set(listed()) == {OLD_ID, OTHER_ID}
        assert all(rig.queued(rig.kit / "KMDF" / ident / leaf) for ident in (OLD_ID, OTHER_ID) for leaf in FILES)
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # The cut upgrade, then the first build's own Setup, cut in its turn: the
    # second build stays the record's.
    for stop in (1, 6, 7, 40, 41, 99):
        old_fixture()
        rig.run(stop=6)
        out = rig.run(stop=stop, exe=rig.old_exe)
        assert out is None or out != "|", stop
        names = {rig.value(kit, name) for name in ("Kmdf98Build", "Kmdf98Next", "Kmdf98Replaced")} | set(listed())
        assert {OLD_ID, rig.ident} <= names, (stop, names)
        assert rig.run() == "|", stop
        installed()
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # A removal cut once it has marked the record is a removal still: not an
    # installed framework (KmdfReadInstalled), finished by the next one.
    old_fixture()
    assert rig.run() == "|"
    rig.lock(control + "\\Builds\\" + rig.ident)
    try:
        assert rig.run("remove").startswith("Setup could not delete or read the KMDF build key")
    finally:
        rig.lock(control + "\\Builds\\" + rig.ident, False)
    assert rig.value(kit, "Kmdf98Setup") == "removing" and rig.value(control, "Route") is None
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    # A run cut after its commit has not asked for the restart: the next does.
    rig.reset()
    for stop in (7, 18, 19, 20):
        rig.reset()
        rig.run(stop=stop)
        assert rig.run(restart=True) == "|", stop
        assert rig.run(restart=False) == "|", stop
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    # The two reads the upgrade does not reach: a first installation's, and a
    # listed build's selection.
    rig.reset()
    assert rig.run(fault="install_get_setup3") != "|"
    assert rig.run() == "|"
    installed()
    old_fixture()
    plant(OTHER_ID, FILES, queue=False)
    rig.set(control, "ActiveBuild", OTHER_ID)
    before = rig.registry(control)
    assert rig.run("remove", fault="remove_get_route2") != "|"
    assert rig.registry(control) == before
    assert rig.run("remove") == "|"
    rig.clean()
    count += 2
    # A value that is there and cannot be read decides nothing: each run
    # stops with the record and the selection as they were.
    macros = (INSTALLER / "setup_kmdf98.nsh").read_text(encoding="ascii")
    names = re.findall(r'!insertmacro Kmdf98Get \S+ (\w+) ', macros)
    # (The settling and the third build's reads need a list or a next build:
    # their own cases above and below.)
    installs = [name for name in names if name.split("_")[0] in ("owned", "settle", "install", "drop")
                and name not in ("install_get_retired", "install_get_setup3")] + ["read_created"]
    removes = [name for name in names if name.split("_")[0] in ("remove", "drop", "sweep")
               and name != "remove_get_route2"] + ["remove_created"]
    for op, faults in (("install", installs), ("remove", removes)):
        for fault in faults:
            old_fixture()
            out = rig.run(op, fault=fault, restart=False if op == "remove" else None)
            if fault == "drop_get_retired" and op == "install":
                # After the commit: logged, the replaced build kept for the next run.
                assert out == "|" and rig.value(kit, "Kmdf98Replaced") == OLD_ID and not rig.pending(), out
            else:
                assert out != "|", (op, fault)
            assert OLD_ID in {rig.value(kit, name) for name in ("Kmdf98Build", "Kmdf98Replaced")} | set(listed()), (op, fault)
            assert rig.run(op) == "|", (op, fault)
            if op == "install":
                upgraded()
                assert rig.run("remove") == "|"
            rig.clean()
            count += 1
    old_fixture()
    assert rig.run() == "|"
    for fault in ("record_get_setup", "keep_get_setup", "keep_get_retired"):
        code, failed = rig.run_uninstaller(fault=fault)
        assert code == 2 and failed.startswith("Setup could not read the KMDF record"), (fault, code, failed)
        assert OLD_ID in listed(), fault
        assert rig.value(kit, "Kmdf98Setup") == ("installed" if fault == "record_get_setup" else "retired")
    assert set(listed()) == {OLD_ID, rig.ident}
    rig.uninstall()
    rig.drop(left)
    count += 1
    # A fresh Setup may install over what an uninstall left and recorded,
    # and over nothing else.
    old_fixture()
    assert rig.run() == "|"
    rig.uninstall()
    assert rig.run("leftonly") == "1|"
    rig.restart()
    assert not any(new.iterdir()) and rig.run("leftonly") == "1|"
    for extra in (rig.kit / "OTHER.TXT", rig.kit / "KMDF" / "OTHER.TXT", new / "OTHER.TXT"):
        extra.write_bytes(b"other")
        assert rig.run("leftonly") == "0|", extra
        extra.unlink()
    (rig.kit / "KMDF" / OTHER_ID).mkdir()
    assert rig.run("leftonly") == "0|"
    (rig.kit / "KMDF" / OTHER_ID).rmdir()
    assert rig.run() == "|"
    installed()
    assert rig.run("remove") == "|"
    rig.clean()
    assert rig.run("leftonly") == "0|"
    count += 1
    # A staging file in use when its build is swept keeps the build the
    # record's, so that it can be installed again.
    rig.reset()
    assert rig.run() == "|"
    held = new / "WDFLDR.O15"
    held.write_bytes(b"held")
    handle = open(held, "rb")
    try:
        assert rig.run("remove") == "|"
        rig.restart()
        assert rig.run("remove") == "|"
        assert rig.value(kit, "Kmdf98Setup") == "retired" and listed() == [rig.ident] and held.exists()
    finally:
        handle.close()
    assert rig.run() == "|"
    installed()
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    # An uninstall's list that cannot be taken over (its key stays, or the
    # kit's record cannot be written) stops the installation, the removal
    # and the uninstaller; the next run takes it.
    for fault in ("adopt_setup", None):
        old_fixture()
        assert rig.run() == "|"
        rig.uninstall()
        rig.restart()
        if fault is None:
            rig.keep_values(left)
        try:
            for op in ("install", "remove"):
                out = rig.run(op, fault=fault)
                assert out.startswith("Setup could not take over the KMDF record"), (fault, op, out)
                assert set(rig.value(left, "Builds").split(",")) == {OLD_ID, rig.ident}, (fault, op)
            code, failed = rig.run_uninstaller(fault=fault)
            assert code == 2 and failed.startswith("Setup could not take over the KMDF record"), (fault, code, failed)
        finally:
            if fault is None:
                rig.lock(left, False)
        assert rig.run() == "|", fault
        installed()
        assert rig.key(left) is None, fault
        assert rig.run("remove") == "|"
        rig.clean()
        count += 1
    return count


def legacy_cases(rig, kit, control, installed):
    """An earlier kit's Route = microsoft, which this kit's VxDs take as no
    KMDF (record 0180): the installation writes own over it, a cut or failed
    one leaves a state the next run finishes. (A run without KMDF, and what
    becomes of the pair's files, are setup_kmdf_legacy_test.py's.)"""
    count = 0

    def legacy():
        rig.reset()
        rig.set(control, "Route", "microsoft")
    legacy()
    assert rig.run(explicit=0, restart=True) == "|"
    installed()
    assert rig.run("remove") == "|"
    rig.clean()
    count += 1
    for point in (9, *POINTS, 17):
        for then in ("install", "remove"):
            legacy()
            rig.run(stop=point)
            route = "own" if point == 7 else "microsoft"
            assert rig.value(control, "Route") == route, point
            assert rig.value(control, "ActiveBuild") == (rig.ident if point in (6, 7) else None), point
            assert rig.run(then) == "|", (point, then)
            if then == "install":
                installed()
                assert rig.run("remove") == "|"
            elif route == "microsoft":
                # The selector alone stays, until the pair is settled.
                assert rig.registry(control)[control][0] == {"Route": ("microsoft", rig.reg.REG_SZ)}, point
                rig.drop(control)
            rig.clean()
            count += 1
    # A failed one puts microsoft back with no build beside it, so that the
    # next run takes the own route again.
    for stop in (30, 33, 35, 36, 97, 98, 99):
        legacy()
        out = rig.run(stop=stop, restart=False)
        assert out.startswith(("Setup could not install", "Setup could not register")), (stop, out)
        assert rig.value(control, "Route") == "microsoft" and rig.value(control, "ActiveBuild") is None, stop
        assert rig.key(control + "\\Builds\\" + rig.ident) is None, stop
        rig.restart()
        assert rig.run() == "|", stop
        installed()
        count += 1
    # So does one that resumes a cut installation: taken back, retried.
    legacy()
    rig.run(stop=4)
    assert rig.run(stop=99, restart=False).startswith(("Setup could not install", "Setup could not register"))
    assert rig.value(control, "Route") == "microsoft" and rig.value(control, "ActiveBuild") is None
    rig.restart()
    assert rig.run() == "|"
    installed()
    count += 1
    # Refused in the section although no switch asked for it: an error.
    legacy()
    rig.set(control + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)
    assert "was not installed" in rig.run(explicit=0).partition("|")[0]
    assert rig.value(control, "Route") == "microsoft"
    return count + 1


def run_bundle(scratch):
    if not (scratch / "k98.exe").is_file():
        raise FileNotFoundError(scratch / "k98.exe")
    anchor = Path(tempfile.gettempdir()).anchor
    kit = Path(anchor) / ("K98" + secrets.token_hex(3)[:5].upper())
    kit.mkdir()
    rig = Rig(scratch, kit)
    try:
        count = cases(rig)
        print("setup_kmdf98_test: %d runtime cases passed" % count)
    except Exception:
        rig.report()
        raise
    finally:
        rig.drop()
        shutil.rmtree(kit)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--compile-only", action="store_true")
    mode.add_argument("--build", type=Path)
    mode.add_argument("--run", type=Path)
    args = parser.parse_args()
    if os.name != "nt":
        print("setup_kmdf98_test: needs Windows, skipped")
        return 0
    if args.run is not None:
        return run_bundle(args.run.resolve())
    makensis = shutil.which("makensis")
    if not makensis:
        print("setup_kmdf98_test: needs the compiler to build, skipped")
        return 1 if args.compile_only or args.build is not None else 0
    if args.build is not None:
        scratch = args.build.resolve()
        scratch.mkdir(parents=True, exist_ok=True)
        compile_program(makensis, scratch)
        shutil.copyfile(__file__, scratch / Path(__file__).name)
        print("setup_kmdf98_test: compiled")
        return 0
    with tempfile.TemporaryDirectory(prefix="kmdf98-setup-") as path:
        scratch = Path(path)
        compile_program(makensis, scratch)
        if args.compile_only:
            print("setup_kmdf98_test: compiled")
            return 0
        return run_bundle(scratch)


if __name__ == "__main__":
    sys.exit(main())
