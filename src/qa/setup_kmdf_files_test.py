#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""The KMDF files of DESKTOP Setup (src/installer/setup_kmdf.nsh, design
record 0100, section 3), run for real: a Setup and the uninstaller it writes,
both compiled from the real install and removal functions, and a test build
of WKWDFX compiled with Open Watcom from the real sources. The test build
keeps its claims under HKEY_CURRENT_USER and Setup's record goes there too,
so no administrator is needed; WKWDFX's framework install and removal are
stood in for (their own tests are wkwdfx_test and the guest readings).

Cases: install and uninstall leave nothing; a program planted as
HOST\\WKWDFX.EXE never runs; same-size, byte-identical and in-place
replacements are left; a swap while the removal holds the file fails and a
swap before it is seen; a file in use keeps its claim and record with no
restart queue, and a later run removes it; an interrupted publication is
cleaned up; a drive without access rights warns and installs; a size-only
claim of an earlier build is left; a claims key others may change is not
used. The compile matrix needs makensis. The runtime cases also need
Windows, Open Watcom and NASM."""

import ctypes
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

try:
    import winreg
except ImportError:
    winreg = None

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))

NOTICE = "KMDF-NOTICE.TXT"
# The new file a publication fills beside the notice (record 0101, 8.3 names).
STAGED = "KMDF-NOTICE.KNW"
LICENCE = "WDF-LICENSE.RTF"
TEST_ROOT = "Software\\RDC-Test"

HARNESS = r'''Unicode false
SetCompressor zlib
Name "KMDF files test"
OutFile "setup.exe"
RequestExecutionLevel user
ShowInstDetails show
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!include "x64.nsh"
!insertmacro GetParameters
!insertmacro GetOptions
!define ARP "@ARP@"
!define KMDF_HELPER "@HELPER@"
!define KMDF_NOTICE "@NOTICE@"
!define KMDF_LICENSE "@LICENCE@"
!define KMDF_COINSTALLER "@COINSTALLER@"
!ifdef KMDF_OWN_PAIR
!define KMDF_OWN_X86_METADATA "@HELPER@"
!define KMDF_OWN_X86_LOADER "@HELPER@"
!define KMDF_OWN_X86_LIBRARY "@HELPER@"
!define KMDF_OWN_X86_OWNER "@HELPER@"
!define KMDF_OWN_X86_BOOT "@HELPER@"
!define KMDF_OWN_X86_SHA "@DIGEST@"
!endif
!ifdef KMDF_OWN_AMD64
!define KMDF_OWN_AMD64_METADATA "@HELPER@"
!define KMDF_OWN_AMD64_LOADER "@HELPER@"
!define KMDF_OWN_AMD64_LIBRARY "@HELPER@"
!define KMDF_OWN_AMD64_OWNER "@HELPER@"
!define KMDF_OWN_AMD64_BOOT "@HELPER@"
!define KMDF_OWN_AMD64_STUB_L "@HELPER@"
!define KMDF_OWN_AMD64_STUB_U "@HELPER@"
!define KMDF_OWN_AMD64_SHA "@DIGEST@"
!endif
!define KMDF_STAGE_TEST_USER
!define KMDF_STAGE_ROOT "@STAGEROOT@"
!define KMDF_HELPER_SHA256 "@DIGEST@"
!include "@SHA256@"
!include "@REDIST@"
; The mark that a restart is outstanding is a key of the machine: not here.
Function RestartMark
FunctionEnd
Var Maintenance
Var KmdfResult
Var KmdfInstalled
Var KmdfRequested
Var KmdfAccepted
Var KmdfDir
Var KmdfVersion
Var KmdfSource
@VARS@
!ifdef KMDF_OWN_AMD64
Var Wdm600Stage
@WDM600PAYLOAD@
!endif
Section /o "KMDF" SecKmdf
SectionEnd
@APPENDLOG@
@FUNCTIONS@
Section "-test"
  ${GetParameters} $R9
  ${GetOptions} $R9 "/MODE=" $R1
  ${GetOptions} $R9 "/PAIR=" $R2
  StrCpy $Maintenance 0
  StrCpy $KmdfInstalled ""
  StrCpy $KmdfAccepted 1
  StrCpy $KmdfRequested "1.9"
  ${If} $R2 != ""
    StrCpy $KmdfRequested "1.11"
    StrCpy $KmdfDir $R2
  ${EndIf}
  ${If} $R1 == "root"
    !insertmacro SelectSection ${SecKmdf}
    Call KmdfCheckDestination
    StrCpy $KmdfResult "not refused"
  ${ElseIf} $R1 == "install"
    CreateDirectory "$INSTDIR"
    WriteUninstaller "$INSTDIR\UNINST.EXE"
    Call KmdfInstall
  ${Else}
    StrCpy $Maintenance 1
    Call KmdfRemove
  ${EndIf}
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "$KmdfResult"
  FileClose $0
  StrCmp $KmdfResult "" +2
    SetErrorLevel 2
SectionEnd
Section "Uninstall"
  Call un.KmdfRemove
  FileOpen $0 "$INSTDIR\..\uninstall.txt" w
  FileWrite $0 "$KmdfResult"
  FileClose $0
  StrCmp $KmdfResult "" +2
    SetErrorLevel 2
SectionEnd
'''

PLANTED = r'''Unicode false
Name "planted"
OutFile "planted.exe"
RequestExecutionLevel user
SilentInstall silent
Section
  FileOpen $0 "@MARKER@" a
  FileWrite $0 "ran$\r$\n"
  FileClose $0
SectionEnd
'''

STUBS = [
    ("""!insertmacro KmdfHelper 'install "$KmdfSource" "$INSTDIR\\KMDF" /VERSION=$KmdfVersion /SOURCE=$KmdfSourceKind /OWNER=${KMDF_OWNER}'""",
     # KMDF_TEST_INSTALL_RC: the exit code the stub returns (5, another owner).
     'CreateDirectory "$INSTDIR\\KMDF"\n  ReadEnvStr $1 KMDF_TEST_INSTALL_RC\n  ClearErrors\n'
     '  StrCpy $0 0\n  StrCmp $1 "" +2\n  StrCpy $0 $1'),
    ('${GetFileVersion} "$INSTDIR\\KMDF\\wdf01000.sys" $2', 'StrCpy $2 "$KmdfVersion.0.0"'),
    ("""!insertmacro KmdfHelper 'remove /OWNER=${KMDF_OWNER} /DEST="$INSTDIR\\KMDF"'""",
     'RMDir "$INSTDIR\\KMDF"\n  ClearErrors\n  StrCpy $0 0'),
]


class Skip(Exception):
    pass


def build_helper(out):
    """WKWDFX's test build (WKWDFX_TEST_STOP) from the real sources."""
    try:
        from build_w32 import W32, RT_WARN
        from kits import tools_kit, tools_file
    except Exception as error:  # pragma: no cover - a broken checkout
        raise Skip("build_w32 not importable: %s" % error)
    watcom = os.environ.get("WATCOM") or tools_kit(["watcom"], "h/stdio.h")
    if not watcom and os.path.isfile(r"C:\WATCOM\h\stdio.h"):
        watcom = r"C:\WATCOM"
    nasm = os.environ.get("WK_NASM") or tools_file("nasm/nasm.exe")
    if not watcom or not nasm:
        raise Skip("Open Watcom or NASM not found")
    w = W32(str(SRC), str(out), watcom, nasm)
    lib = w.runtime()
    objs = []
    for stem in ("wkwdfx_win", "wkwdfx_core", "wkcab", "wkclaim", "wkclaim_win"):
        obj = str(out / (stem + ".obj"))
        w.cc(stem, os.path.join("qa", "wkwdfx", stem + ".c"), obj, RT_WARN)
        objs.append(obj)
    carrier = str(out / "wkclaim_carrier.obj")
    w.cc("wkclaim_carrier", os.path.join("kernel", "wkcarrier.c"), carrier, RT_WARN)
    objs.append(carrier)
    obj = str(out / "wkwdfxt.obj")
    w.cc("wkwdfxt", os.path.join("qa", "wkwdfx", "wkwdfx.c"), obj, RT_WARN + ["-dWKWDFX_TEST_STOP"])
    exe = str(out / "WKWDFXT.EXE")
    w.link_program("WKWDFXT", exe, [obj] + objs, [lib, "advapi32"], con_start=True)
    return Path(exe)


def nsis_path(path):
    return str(path).replace("/", "\\") if os.name == "nt" else str(path)


def harness_text(arp, helper, notice, licence, coinstaller, stage_root, log, digest=None):
    # SETUP_KMDF_NSH names another copy of the script (an older commit's, to
    # show that these cases fail there).
    script = Path(os.environ.get("SETUP_KMDF_NSH") or INSTALLER / "setup_kmdf.nsh")
    source = script.read_text(encoding="ascii").replace("\r\n", "\n")
    start = source.index("!macro KmdfStageFunction")
    functions = source[start:]
    for old, new in STUBS:
        if functions.count(old) != 1:
            print("setup_kmdf_files_test: the script has no line " + old)
        functions = functions.replace(old, new)
    functions = functions.replace("HKLM", "HKCU")
    head = source[:start]
    variables = "\n".join(line for line in head.splitlines()
                          if line.startswith("Var ") or line.startswith("!define KMDF_"))
    if "Function KmdfCheckDestination" not in functions:
        # An older script: the case that needs it fails on its result.
        functions += "\nFunction KmdfCheckDestination\nFunctionEnd\n"
    # The 98-family branches (setup_kmdf98.nsh, record 0146) have their own
    # harness, qa/setup_kmdf98_test.py; empty stand-ins keep these cases on NT.
    # Setup's in-place uninstaller refresh (record 0177) is not under test
    # here; the stand-in writes the uninstaller as the scripts before 1.6 did.
    if "Call UpgradeUninstaller" in functions and "Function UpgradeUninstaller\n" not in functions:
        functions += '\nFunction UpgradeUninstaller\n  WriteUninstaller "$INSTDIR\\UNINST.EXE"\nFunctionEnd\n'
    for name in ("Kmdf98Remove", "un.Kmdf98Remove"):
        if ("Call ${prefix}Kmdf98Remove" in functions or "Call " + name in functions) \
                and "Function " + name + "\n" not in functions:
            functions += "\nFunction %s\nFunctionEnd\n" % name
    # The record's mark is a 9x one: on NT the reader answers that there is none.
    for name in ("Kmdf98ReadRecord", "un.Kmdf98ReadRecord"):
        if "Call ${prefix}Kmdf98ReadRecord" in functions or "Call " + name in functions:
            functions += '\nFunction %s\n  StrCpy $KmdfResult ""\n  StrCpy $Kmdf98Record ""\nFunctionEnd\n' % name
    # DESKTOP's own AppendSetupLog and un.AppendSetupLog, writing to the
    # case's log instead of the temporary folder's.
    desktop = Path(os.environ.get("DESKTOP_NSI") or INSTALLER / "desktop.nsi")
    desktop_text = desktop.read_text(encoding="ascii").replace("\r\n", "\n")
    if "Call KmdfMaintenanceResult" in functions:
        for name in ("KmdfMaintenanceResult", "MaintenanceFailed"):
            match = re.search(rf"^Function {name}\n.*?^FunctionEnd\n", desktop_text,
                              re.M | re.S)
            if not match:
                raise RuntimeError(f"DESKTOP does not define {name}")
            if name == "MaintenanceFailed" and "\n  Call SettleSystemHive\n" not in match.group():
                raise RuntimeError("MaintenanceFailed does not settle the SYSTEM hive (record 0177)")
            functions += "\n" + match.group()
    # Compile the same amd64 extraction code as DESKTOP with test payloads.
    payload_match = re.search(r"^Function Wdm600PayloadAmd64\n.*?^FunctionEnd\n",
                              desktop_text, re.M | re.S)
    wdm600_payload = ""
    if payload_match:
        wdm600_payload = payload_match.group().replace(
            "../build/W600SX64/WKS600L.SYS", "${KMDF_OWN_AMD64_STUB_L}"
        ).replace("../build/W600SX64/WKS600U.SYS", "${KMDF_OWN_AMD64_STUB_U}")
    appenders = ""
    for name in ("AppendSetupLog", "un.AppendSetupLog"):
        match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", desktop_text,
                          re.M | re.S)
        if match:
            appenders += match.group().replace("$TEMP\\WINWDM-SETUP.LOG", "@LOG@") + "\n"
        else:
            appenders += "Function %s\n  Pop $0\nFunctionEnd\n" % name
    # Stands for setup_upgrade.nsh's SettleSystemHive, which flushes on NT 4.0
    # only (record 0177). No case here runs MaintenanceFailed, which only has to
    # compile; that it makes the call is checked where it is extracted above.
    if "Call SettleSystemHive" in functions:
        functions += "\nFunction SettleSystemHive\nFunctionEnd\n"
    if "$UpgradeFrom" in functions + wdm600_payload + appenders and "Var UpgradeFrom" not in variables:
        variables += "\nVar UpgradeFrom"
    # The receipt's flush, defined above the first of those functions; it
    # expands to nothing here, where LNT4 is not defined.
    flush = re.search(r"^!macro KmdfRecordFlush\n.*?^!macroend\n", source, re.M | re.S)
    if flush and "!macro KmdfRecordFlush\n" not in functions:
        functions = flush.group() + functions
    text = HARNESS.replace("@APPENDLOG@", appenders)
    for key, value in (("@ARP@", arp), ("@HELPER@", nsis_path(helper)), ("@NOTICE@", nsis_path(notice)),
                       ("@LICENCE@", nsis_path(licence)), ("@COINSTALLER@", nsis_path(coinstaller)),
                       ("@DIGEST@", digest or hashlib.sha256(Path(helper).read_bytes()).hexdigest().upper()),
                       ("@SHA256@", nsis_path(INSTALLER / "setup_sha256.nsh")),
                       ("@REDIST@", nsis_path(INSTALLER / "setup_redist.nsh")),
                       ("@STAGEROOT@", nsis_path(stage_root)),
                       ("@LOG@", nsis_path(log)),
                       ("@VARS@", variables), ("@FUNCTIONS@", functions),
                       ("@WDM600PAYLOAD@", wdm600_payload)):
        text = text.replace(key, value)
    return text


def reg_values(path):
    values = {}
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path) as key:
            i = 0
            while True:
                try:
                    name, data, _ = winreg.EnumValue(key, i)
                except OSError:
                    break
                values[name] = data
                i += 1
    except FileNotFoundError:
        return None
    return values


def reg_delete_tree(path):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path) as key:
            while True:
                try:
                    sub = winreg.EnumKey(key, 0)
                except OSError:
                    break
                reg_delete_tree(path + "\\" + sub)
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, path)
    except FileNotFoundError:
        pass


def pending_renames():
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SYSTEM\CurrentControlSet\Control\Session Manager") as key:
            value, _ = winreg.QueryValueEx(key, "PendingFileRenameOperations")
            return "\n".join(value) if isinstance(value, list) else str(value)
    except OSError:
        return ""


def open_key_to_everyone(path):
    """Make the claims key and give everybody full control, as somebody who
    is not an administrator could on Windows NT 4.0's HKLM\\SOFTWARE."""
    advapi = ctypes.WinDLL("advapi32", use_last_error=True)
    sd = ctypes.c_void_p()
    if not advapi.ConvertStringSecurityDescriptorToSecurityDescriptorW(
            "D:(A;OICI;KA;;;WD)", 1, ctypes.byref(sd), None):
        raise RuntimeError("descriptor")
    try:
        winreg.CreateKey(winreg.HKEY_CURRENT_USER, path).Close()
        key = ctypes.c_void_p()
        if advapi.RegOpenKeyExW(ctypes.c_void_p(0x80000001), path, 0, 0x40000 | 0xF003F,
                                ctypes.byref(key)):
            raise RuntimeError("open")
        rc = advapi.RegSetKeySecurity(key, 4, sd)  # DACL_SECURITY_INFORMATION
        advapi.RegCloseKey(key)
    finally:
        ctypes.windll.kernel32.LocalFree(sd)
    if rc:
        raise RuntimeError("set security %d" % rc)


class Rig:
    def __init__(self, scratch, makensis, helper):
        self.scratch = scratch
        self.makensis = makensis
        self.helper = helper
        payload = scratch / "payload"
        payload.mkdir()
        self.notice = payload / NOTICE
        self.notice.write_bytes(b"The KMDF notice of this test.\r\n" * 8)
        self.licence = payload / LICENCE
        self.licence.write_bytes(b"{\\rtf1 The licence of this test.}\r\n" * 4)
        self.coinstaller = payload / "WdfCoInstaller01009.dll"
        self.coinstaller.write_bytes(b"MZ not a coinstaller")
        self.pair = scratch / "pair"
        self.pair.mkdir()
        (self.pair / "wdfldr.sys").write_bytes(b"MZ")
        self.marker = scratch / "PLANTED-RAN.TXT"
        (scratch / "planted.nsi").write_text(PLANTED.replace("@MARKER@", nsis_path(self.marker)),
                                             encoding="ascii")
        self.compile("planted.nsi")
        self.count = 0

    def compile(self, script, cwd=None):
        compile_nsis(self.makensis, script, cwd or self.scratch, verbosity=1)

    def case(self, name, digest=None):
        self.count += 1
        tag = "kmdf-%s-%d" % (uuid.uuid4().hex[:8], self.count)
        root = self.scratch / ("c%02d" % self.count)
        root.mkdir()
        case = Case(self, name, root, TEST_ROOT + "\\" + tag)
        # The test's own Windows folder: the user running it is no administrator.
        if name == "long_paths_published":
            # The private folder's path near MAX_PATH less its longest file.
            case.stage_root = root / ("windows-" + "w" * (219 - len(str(root)) - 9))
        case.stage_root.mkdir(parents=True)
        text = harness_text(case.arp, self.helper, self.notice, self.licence, self.coinstaller,
                            case.stage_root, case.log, digest)
        (root / "setup.nsi").write_text(text, encoding="ascii")
        self.compile("setup.nsi", cwd=root)
        return case


class Case:
    def __init__(self, rig, name, root, key):
        self.rig, self.name, self.root, self.key = rig, name, root, key
        self.arp = key + "\\Arp"
        self.claims = key + "\\Claims"
        self.kit = root / "kit"
        self.stage_root = root / "windir"
        self.log = root / "setup.log"

    @property
    def env(self):
        """The environment of one start, with a TEMP of its own: Setups that
        share one can take each other's plug-in folder."""
        temps = self.root / "temps"
        temps.mkdir(exist_ok=True)
        own = tempfile.mkdtemp(dir=temps)
        env = dict(os.environ, WKWDFX_TEST_KEY=self.claims, TEMP=own, TMP=own)
        for name in ("WKWDFX_STOP", "WKWDFX_PAUSE", "WKWDFX_TEST_NOACL"):
            env.pop(name, None)
        return env

    def fail(self, message):
        raise AssertionError("%s: %s" % (self.name, message))

    def check(self, cond, message):
        if not cond:
            self.fail(message)

    def setup(self, mode="install", pair=False, env=None, timeout=120):
        args = [str(self.root / "setup.exe"), "/S", "/MODE=" + mode]
        if pair:
            args.append("/PAIR=" + str(self.rig.pair))
        args.append("/D=" + str(self.kit))
        result = self.root / "result.txt"
        result.unlink(missing_ok=True)
        run = subprocess.run(args, env=dict(self.env, **(env or {})), timeout=timeout)
        return run.returncode, result.read_text(encoding="ascii") if result.exists() else None

    def uninstall(self, env=None, timeout=120, background=False):
        args = [str(self.kit / "UNINST.EXE"), "/S", "_?=" + str(self.kit)]
        result = self.root / "uninstall.txt"
        result.unlink(missing_ok=True)
        if background:
            return subprocess.Popen(args, env=dict(self.env, **(env or {})))
        run = subprocess.run(args, env=dict(self.env, **(env or {})), timeout=timeout)
        return run.returncode, result.read_text(encoding="ascii") if result.exists() else None

    def log_text(self):
        return self.log.read_text(encoding="ascii") if self.log.exists() else ""

    def claims_values(self):
        return reg_values(self.claims)

    def arp_values(self):
        return reg_values(self.arp) or {}

    def staging(self):
        """Private folders and new files of publications: in the Windows
        folder while Setup runs, never in the kit folder."""
        found = []
        for folder in (self.kit, self.stage_root):
            if folder.exists():
                found += [str(p) for p in folder.iterdir()
                          if p.name.upper().startswith("KMDFSTG") or
                          p.name.upper().endswith((".KNW", ".KMDFNEW"))]
        return found

    def kit_staging(self):
        return [p.name for p in self.kit.iterdir() if p.name.upper().startswith("KMDFSTG")] \
            if self.kit.exists() else []

    def installed(self, files=(NOTICE, LICENCE)):
        for name in files:
            self.check((self.kit / name).is_file(), "%s published" % name)
        self.check(not (self.kit / "HOST" / "WKWDFX.EXE").exists() or self.planted,
                   "no helper published in HOST")
        claims = self.claims_values() or {}
        self.check(sorted(claims) == sorted(files), "one claim per published file: %r" % claims)
        self.check(self.arp_values().get("KmdfVersion") in ("1.9", "1.11"), "record written")
        self.check("KmdfSetupPending" not in self.arp_values(), "pending mark dropped")
        self.check(not self.staging(), "private folder removed: %r" % self.staging())

    planted = False

    def removed(self, kept=()):
        for name in (NOTICE, LICENCE):
            self.check((self.kit / name).exists() == (name in kept),
                       "%s %s" % (name, "kept" if name in kept else "removed"))
        self.check(self.claims_values() is None, "claims key removed: %r" % self.claims_values())
        left = [k for k in self.arp_values() if k.startswith("Kmdf")]
        self.check(not left, "Setup's KMDF values removed: %r" % left)
        self.check(not self.staging(), "private folder removed: %r" % self.staging())

    def close(self):
        reg_delete_tree(self.key)


def replace_file(path, data):
    path.unlink()
    path.write_bytes(data)


def deletable(path):
    """Whether another process can open the folder for deletion (what a
    rename or a removal needs) right now."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.restype = ctypes.c_void_p
    handle = kernel32.CreateFileW(str(path), 0x00010000, 7, None, 3, 0x02000000, None)
    if handle in (None, ctypes.c_void_p(-1).value):
        return False
    kernel32.CloseHandle(ctypes.c_void_p(handle))
    return True


def wait_for(path, seconds=60):
    end = time.time() + seconds
    while time.time() < end:
        if path.exists():
            return True
        time.sleep(0.05)
    return False


def run_cases(rig):
    cases = []

    def case(function):
        cases.append(function)
        return function

    @case
    def install_and_uninstall(c):
        rc, result = c.setup()
        c.check(rc == 0 and result == "", "install: %r %r" % (rc, result))
        c.installed()
        rc, result = c.uninstall()
        c.check(rc == 0 and result == "", "uninstall: %r %r" % (rc, result))
        c.removed()

    @case
    def completed_runs_exit_zero_in_batch(c):
        # A completed silent install and uninstall, read the way a batch file
        # reads them (the program run directly, then ERRORLEVEL): 0 each.
        batch = c.root / "codes.cmd"
        batch.write_text("@echo off\r\n"
                         "cmd /c exit 7\r\n"
                         "\"%s\" /S /MODE=install /D=%s\r\n"
                         ">\"%s\" echo %%ERRORLEVEL%%\r\n"
                         "cmd /c exit 7\r\n"
                         "\"%s\" /S _?=%s\r\n"
                         ">\"%s\" echo %%ERRORLEVEL%%\r\n"
                         % (c.root / "setup.exe", c.kit, c.root / "install.code",
                            c.kit / "UNINST.EXE", c.kit, c.root / "uninstall.code"),
                         encoding="ascii")
        subprocess.run(["cmd", "/c", str(batch)], env=c.env, timeout=240)
        codes = [(c.root / name).read_text(encoding="ascii").strip()
                 if (c.root / name).exists() else None for name in ("install.code", "uninstall.code")]
        c.check(codes == ["0", "0"], "exit codes of the completed runs: %r" % codes)
        c.removed()

    @case
    def maintenance_removal(c):
        rc, _ = c.setup()
        c.check(rc == 0, "install")
        rc, result = c.setup("remove")
        c.check(rc == 0 and result == "", "maintenance removal: %r %r" % (rc, result))
        c.removed()

    @case
    def planted_helper_never_runs(c):
        (c.kit / "HOST").mkdir(parents=True)
        shutil.copyfile(rig.scratch / "planted.exe", c.kit / "HOST" / "WKWDFX.EXE")
        c.planted = True
        rc, result = c.setup()
        c.check(rc == 0 and result == "", "install beside a planted helper: %r %r" % (rc, result))
        c.installed()
        rc, _ = c.setup("remove")
        c.check(rc == 0, "maintenance removal")
        rc, _ = c.setup()
        c.check(rc == 0, "second install")
        rc, _ = c.uninstall()
        c.check(rc == 0, "uninstall")
        c.check(not rig.marker.exists(), "the planted HOST\\WKWDFX.EXE ran")
        c.check((c.kit / "HOST" / "WKWDFX.EXE").is_file(), "the planted file is not Setup's to delete")
        c.removed()

    @case
    def same_size_replacement_left(c):
        c.check(c.setup()[0] == 0, "install")
        data = (c.kit / NOTICE).read_bytes()
        other = bytes(b ^ 0x20 for b in data)
        replace_file(c.kit / NOTICE, other)
        rc, _ = c.uninstall()
        c.check(rc == 0, "uninstall")
        c.removed(kept=(NOTICE,))
        c.check((c.kit / NOTICE).read_bytes() == other, "the replacement is untouched")

    @case
    def identical_replacement_left(c):
        c.check(c.setup()[0] == 0, "install")
        data = (c.kit / LICENCE).read_bytes()
        replace_file(c.kit / LICENCE, data)
        rc, _ = c.uninstall()
        c.check(rc == 0, "uninstall")
        c.removed(kept=(LICENCE,))

    @case
    def overwritten_in_place_left(c):
        c.check(c.setup()[0] == 0, "install")
        with open(c.kit / NOTICE, "r+b") as f:
            f.write(b"X")
        rc, _ = c.uninstall()
        c.check(rc == 0, "uninstall")
        c.removed(kept=(NOTICE,))

    @case
    def swap_while_held_fails(c):
        c.check(c.setup(pair=True)[0] == 0, "install 1.11")
        c.installed(files=(NOTICE,))
        pause = c.root / "pause"
        pause.mkdir()
        proc = c.uninstall(env={"WKWDFX_PAUSE": "111", "WKWDFX_PAUSE_DIR": str(pause)},
                           background=True)
        c.check(wait_for(pause / "PAUSED"), "the removal paused with the file open")
        swapped = True
        try:
            os.replace(c.kit / NOTICE, c.root / "away.txt")
        except OSError:
            swapped = False
        try:
            with open(c.kit / NOTICE, "r+b") as f:
                f.write(b"X")
            written = True
        except OSError:
            written = False
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(not swapped and not written, "the held file could be renamed or written")
        c.check(proc.returncode == 0, "uninstall after the pause")
        c.removed()

    @case
    def swap_before_open_seen(c):
        c.check(c.setup(pair=True)[0] == 0, "install 1.11")
        pause = c.root / "pause"
        pause.mkdir()
        proc = c.uninstall(env={"WKWDFX_PAUSE": "110", "WKWDFX_PAUSE_DIR": str(pause)},
                           background=True)
        c.check(wait_for(pause / "PAUSED"), "the removal paused before opening")
        replace_file(c.kit / NOTICE, (c.kit / NOTICE).read_bytes())
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(proc.returncode == 0, "uninstall")
        c.removed(kept=(NOTICE,))

    @case
    def swap_during_publication_fails(c):
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_PAUSE="101",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the publication paused after its claim")
        staged = [c.kit / STAGED]
        c.check(staged[0].is_file(), "the new file beside the notice: %r" % c.staging())
        replaced = True
        try:
            os.remove(staged[0])
        except OSError:
            replaced = False
        try:
            with open(staged[0], "r+b") as f:
                f.write(b"X")
            written = True
        except OSError:
            written = False
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(not replaced and not written, "the held staged file could be removed or written")
        c.check(proc.returncode == 0, "install after the pause")
        c.installed(files=(NOTICE,))
        c.check((c.kit / NOTICE).read_bytes() == rig.notice.read_bytes(), "the published notice is Setup's")
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def stage_held_at_first_launch(c):
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_PAUSE="120",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the first helper run (the access check) paused")
        c.check(not c.kit_staging(), "no private folder in the kit folder: %r" % c.kit_staging())
        stage = [p for p in c.stage_root.iterdir() if p.name.upper().startswith("KMDFSTG")]
        c.check(len(stage) == 1, "one private folder in the Windows folder: %r" % stage)
        root_held = not deletable(c.stage_root)
        moved = True
        try:
            os.rename(stage[0], c.stage_root / "MOVED")
        except OSError:
            moved = False
        swapped = True
        try:
            with open(stage[0] / "WKWDFX.EXE", "r+b") as f:
                f.write(b"X")
        except OSError:
            swapped = False
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(not moved and not swapped, "the private folder or its helper could be changed")
        c.check(root_held, "the Windows folder could be opened for deletion while the helper ran")
        c.check(proc.returncode == 0, "install after the pause")
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def preserved_staged_replacement_kept(c):
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_STOP="101", WKWDFX_PAUSE="110",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the rollback's removal paused")
        staged = [c.kit / STAGED]
        c.check(staged[0].is_file(), "the new file is there: %r" % c.staging())
        replace_file(staged[0], b"somebody else's file")
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(proc.returncode == 2, "the stopped publication fails the install")
        c.check(staged[0].is_file() and staged[0].read_bytes() == b"somebody else's file",
                "the replacement the removal left was deleted by Setup")
        c.check(not c.claims_values(), "its claim was dropped")

    @case
    def interrupted_fat_publication_kept(c):
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_STOP="102", WKWDFX_PAUSE="110",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the rollback's removal paused")
        # A FAT drive gives the renamed file another index: the same bytes
        # under another identity.
        replace_file(c.kit / NOTICE, (c.kit / NOTICE).read_bytes())
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(proc.returncode == 2, "the install fails")
        c.check((c.kit / NOTICE).is_file(), "the notice is kept")
        result = (c.root / "result.txt").read_text(encoding="ascii")
        c.check(str(c.kit / NOTICE).lower() in result.lower() and "by hand" in result,
                "Setup names the kept file and the check by hand: %r" % result)
        c.check(NOTICE in (c.claims_values() or {}), "its claim is kept for recovery")
        c.check("KMDF: A KMDF file that Setup placed was found under another file identity" in c.log_text(),
                "the setup log has the recovery result: %r" % c.log_text())
        (c.kit / NOTICE).unlink()
        rc, result = c.setup("remove")
        c.check(rc == 0 and result == "", "after the file is gone a removal ends: %r" % result)
        c.removed()

    @case
    def reparse_folder_refused(c):
        real = c.root / "real"
        real.mkdir()
        link = c.root / "link"
        made = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(real)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        c.check(made.returncode == 0, "junction made")
        c.kit = link / "kit"
        rc, result = c.setup()
        c.check(rc == 2 and result, "an install through a reparse folder fails: %r" % result)
        c.check(not (real / "kit" / NOTICE).exists(), "nothing was published through it")
        c.check(not c.claims_values(), "no claim was left")
        os.rmdir(link)

    def trust_first(c, uninstall):
        c.check(c.setup()[0] == 0, "install")
        pause = c.root / "pause"
        pause.mkdir()
        env = {"WKWDFX_PAUSE": "120", "WKWDFX_PAUSE_DIR": str(pause)}
        if uninstall:
            proc = c.uninstall(env=env, background=True)
        else:
            proc = subprocess.Popen([str(c.root / "setup.exe"), "/S", "/MODE=remove",
                                     "/D=" + str(c.kit)], env=dict(c.env, **env))
        c.check(wait_for(pause / "PAUSED"), "the first helper run is the access check")
        c.check((c.kit / NOTICE).is_file() and NOTICE in (c.claims_values() or {}),
                "nothing was removed before the access check")
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(proc.returncode == 0, "the removal ends")
        c.removed()

    @case
    def maintenance_trust_first(c):
        trust_first(c, False)

    @case
    def uninstall_trust_first(c):
        trust_first(c, True)

    @case
    def drive_root_refused_first(c):
        drive = str(c.root)[:3]
        result = c.root / "result.txt"
        for root in (drive, drive + ".", drive + "x\\..", drive + "x\\y\\..\\.."):
            args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + root]
            result.unlink(missing_ok=True)
            run = subprocess.run(args, env=c.env, timeout=60)
            c.check(run.returncode == 2 and not result.exists(),
                    "the drive root %r stops Setup before anything: %r" % (root, run.returncode))
        args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + str(c.kit)]
        run = subprocess.run(args, env=c.env, timeout=60)
        c.check(result.exists() and result.read_text(encoding="ascii") == "not refused",
                "a kit folder below the root goes on")

    @case
    def verified_file_not_deleted_kept(c):
        c.check(c.setup()[0] == 0, "install")
        os.chmod(c.kit / NOTICE, 0o444)
        rc, result = c.uninstall()
        c.check(rc == 2 and result and str(c.kit / NOTICE).lower() in result.lower()
                and "could not be deleted" in result,
                "the uninstaller names the file it could not delete: %r" % result)
        c.check((c.kit / NOTICE).is_file() and NOTICE in (c.claims_values() or {}),
                "the file and its claim are kept")
        os.chmod(c.kit / NOTICE, 0o666)
        rc, result = c.uninstall()
        c.check(rc == 0, "the retry removes it: %r" % result)
        c.removed()

    def paused_run(c, step, uninstall, pair=True, extra=None):
        pause = c.root / ("pause%s" % step)
        pause.mkdir()
        env = dict(extra or {}, WKWDFX_PAUSE=str(step), WKWDFX_PAUSE_DIR=str(pause))
        if uninstall:
            proc = c.uninstall(env=env, background=True)
        else:
            args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/D=" + str(c.kit)]
            if pair:
                args.insert(3, "/PAIR=" + str(rig.pair))
            proc = subprocess.Popen(args, env=dict(c.env, **env))
        c.check(wait_for(pause / "PAUSED"), "the helper paused at step %d" % step)
        return proc, pause

    @case
    def folders_held_through_publication(c):
        proc, pause = paused_run(c, 101, False)
        opened = deletable(c.kit)
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(not opened, "the kit folder could be opened for deletion while a file was published")
        c.check(proc.returncode == 0, "install after the pause")
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def folders_held_through_cleanup(c):
        c.check(c.setup(pair=True)[0] == 0, "install")
        proc, pause = paused_run(c, 111, True)
        opened = deletable(c.kit)
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(not opened, "the kit folder could be opened for deletion while a file was removed")
        c.check(proc.returncode == 0, "uninstall after the pause")
        c.removed()

    @case
    def dotted_kit_folder_taken_in_full(c):
        for spelling in (str(c.kit) + "\\x\\..", str(c.kit) + "\\.\\y\\..\\."):
            c.kit.mkdir(exist_ok=True)
            args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                    "/D=" + spelling]
            result = c.root / "result.txt"
            result.unlink(missing_ok=True)
            run = subprocess.run(args, env=c.env, timeout=120)
            text = result.read_text(encoding="ascii") if result.exists() else None
            c.check(run.returncode == 0 and text == "", "install with %r: %r" % (spelling, text))
            c.installed(files=(NOTICE,))
            c.check(c.uninstall()[0] == 0, "uninstall after %r" % spelling)
            c.removed()

    @case
    def stale_new_file_not_taken_over(c):
        c.kit.mkdir()
        stale = c.kit / STAGED
        stale.write_bytes(b"somebody's file")
        rc, result = c.setup()
        c.check(rc == 2 and result, "an install over a stale new file fails: %r" % result)
        c.check(str(stale).lower() in result.lower() and "by hand" in result,
                "Setup names the stale file: %r" % result)
        c.check(str(stale).lower() in c.log_text().lower(),
                "the setup log names the stale file: %r" % c.log_text())
        c.check(any(line.endswith("check it and delete it by hand).") for line in c.log_text().splitlines()),
                "the helper's line reaches the log whole: %r" % c.log_text())
        c.check(stale.read_bytes() == b"somebody's file", "the stale file was left as it was")
        c.check(not (c.kit / NOTICE).exists() and not c.claims_values(), "nothing was published")
        stale.unlink()
        c.removed()

    @case
    def unclaimed_leftover_named(c):
        # The claim cannot be written and the new file cannot be deleted:
        # Setup names the file left, with the status.
        rc, result = c.setup(env={"WKWDFX_FAIL_CLAIM": "1", "WKWDFX_FAIL_DISCARD": "1"})
        left = c.kit / STAGED
        c.check(rc == 2 and result, "the install fails: %r" % result)
        c.check(str(left).lower() in result.lower() and "status 0x" in result,
                "Setup names the file left and its status: %r" % result)
        log = c.log_text()
        lines = [line for line in log.splitlines() if str(left).lower() in line.lower()]
        c.check(any("status 0x" in line and "could not be published" not in line for line in lines),
                "the helper's report is its own entry in the setup log: %r" % log)
        c.check(any(line.startswith("KMDF: The KMDF notice or licence could not be published.")
                    for line in log.splitlines()),
                "the rollback's result is its own entry in the setup log: %r" % log)
        c.check("KMDF: rollback completed." in log.splitlines(),
                "the rollback's outcome is its own entry in the setup log: %r" % log)
        c.check(any(str(left).lower() in line.lower() and line.startswith("KMDF: Left in place")
                    for line in log.splitlines()),
                "and the file it leaves is named: %r" % log)
        c.check(left.is_file() and not c.claims_values(), "the file is left, unclaimed")
        left.unlink()
        c.removed()

    @case
    def kit_containing_stage_root_refused(c):
        result = c.root / "result.txt"
        for kit in (str(c.stage_root), str(c.root), str(c.stage_root) + "\\x\\..",
                    str(c.stage_root) + "\\."):
            args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + kit]
            result.unlink(missing_ok=True)
            run = subprocess.run(args, env=c.env, timeout=60)
            c.check(run.returncode == 2 and not result.exists(),
                    "the kit folder %r holding the Windows folder stops Setup: %r"
                    % (kit, run.returncode))
        beside = c.stage_root / "WINWDM"
        beside.mkdir()
        for kit in (str(beside), str(c.kit)):
            args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + kit]
            result.unlink(missing_ok=True)
            subprocess.run(args, env=c.env, timeout=60)
            c.check(result.exists() and result.read_text(encoding="ascii") == "not refused",
                    "the kit folder %r goes on" % kit)
        beside.rmdir()

    @case
    def unreadable_identity_refused(c):
        c.kit.mkdir()
        result = c.root / "result.txt"
        for fault in ("kit", "ancestor"):
            args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + str(c.kit)]
            result.unlink(missing_ok=True)
            run = subprocess.run(args, env=dict(c.env, KMDF_TEST_NOID=fault), timeout=60)
            c.check(run.returncode == 2 and not result.exists(),
                    "an unreadable identity (%s) stops Setup before anything: %r"
                    % (fault, run.returncode))
        c.check("identity" in c.log_text(), "the setup log says why: %r" % c.log_text())
        c.kit.rmdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=root", "/D=" + str(c.kit)]
        subprocess.run(args, env=c.env, timeout=60)
        c.check(result.exists() and result.read_text(encoding="ascii") == "not refused",
                "a kit folder not there yet goes on")

    @case
    def fresh_folder_not_plain_removed(c):
        rc, result = c.setup(env={"KMDF_TEST_NOTPLAIN": "1"})
        c.check(rc == 2 and result and "not a plain folder" in result,
                "a fresh folder failing its check stops the install: %r" % result)
        c.check(not any(c.stage_root.iterdir()), "the fresh folder was removed")
        c.check(not (c.kit / NOTICE).exists() and not c.claims_values(), "nothing was published")

    @case
    def long_paths_published(c):
        # Paths whose absolute publication command passes the script's
        # 1,024-character string limit: Setup names the source and the report
        # by their names in the private folder, and the command fits.
        stage = str(c.stage_root) + "\\KMDFSTG.00000000"

        def absolute(kit):
            return ('"%s\\WKWDFX.EXE" place %s "%s\\%s" "%s\\%s" "/ROOT=%s" "/LOG=%s\\WKWDFX.LOG"'
                    % (stage, NOTICE, stage, NOTICE, kit, NOTICE, kit, stage))

        def relative(kit):
            return ('"%s\\WKWDFX.EXE" place %s %s "%s\\%s" "/ROOT=%s" "/LOG=R1.LOG"'
                    % (stage, NOTICE, NOTICE, kit, NOTICE, kit))
        c.check(len(stage) + 1 + len(NOTICE) < 259, "the private folder's files fit: %d" % len(stage))
        c.kit = c.root / ("k" * (205 - len(str(c.root)) - 1))
        c.check(len(absolute(str(c.kit))) > 1024 and len(relative(str(c.kit))) < 1024,
                "the absolute command passes the limit, the relative one fits: %d %d"
                % (len(absolute(str(c.kit))), len(relative(str(c.kit)))))
        c.kit.mkdir()
        stale = c.kit / STAGED
        stale.write_bytes(b"somebody's file")
        rc, result = c.setup()
        c.check(rc == 2 and result and str(stale).lower() in result.lower(),
                "the long stale path is named in full: %r" % result)
        c.check(str(stale).lower() in c.log_text().lower(), "and in the setup log")
        stale.unlink()
        rc, result = c.setup()
        c.check(rc == 0 and result == "", "install with long paths: %r" % result)
        c.installed()
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def planted_report_not_taken(c):
        # A report file already at the name of the next run's report (here
        # put in the private folder while the access check runs) is never
        # taken for that run's: the helper makes its report new or does nothing.
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_PAUSE="120",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the access check paused")
        stage = [p for p in c.stage_root.iterdir() if p.name.upper().startswith("KMDFSTG")]
        c.check(len(stage) == 1, "one private folder: %r" % stage)
        (stage[0] / "R1.LOG").write_bytes(b"Removed a file that was never there.\r\n")
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        result = (c.root / "result.txt").read_text(encoding="ascii")
        c.check(proc.returncode == 2 and "report file" in result, "the run fails: %r" % result)
        c.check("never there" not in result and "never there" not in c.log_text(),
                "the planted report was not read: %r" % c.log_text())
        c.check(not (c.kit / NOTICE).exists() and not c.claims_values(), "nothing was published")

    @case
    def stage_removal_failure_logged(c):
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_PAUSE="120",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the access check paused")
        stage = [p for p in c.stage_root.iterdir() if p.name.upper().startswith("KMDFSTG")]
        (stage[0] / "EXTRA.TXT").write_bytes(b"x")
        (stage[0] / "WKWDFB.SYS").write_bytes(b"staged publisher fixture")
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=120)
        c.check(proc.returncode == 0, "the install ends")
        log = c.log_text()
        c.check(str(stage[0]).lower() in log.lower() and "could not be removed (status 0xC0000101)" in log,
                "the setup log names the private folder left and its status: %r" % log)
        c.check(not (stage[0] / "WKWDFB.SYS").exists(), "the boot publisher was swept")
        shutil.rmtree(stage[0])
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def stage_never_replaced(c):
        # Something tries all along to move the private folder away and put
        # another, empty, folder at its name: the folder is held from its
        # making to its removal through the same handle, so no try succeeds
        # and nothing put at its name is removed.
        import threading
        swaps = []
        done = threading.Event()

        def swapper():
            n = 0
            while not done.is_set():
                for folder in list(c.stage_root.iterdir()):
                    if not folder.name.upper().startswith("KMDFSTG"):
                        continue
                    try:
                        n += 1
                        os.rename(folder, c.stage_root / ("MOVED%d" % n))
                    except OSError:
                        continue
                    try:
                        folder.mkdir()
                    except OSError:
                        pass
                    swaps.append(folder.name)
        thread = threading.Thread(target=swapper)
        thread.start()
        try:
            for _ in range(3):
                rc, result = c.setup()
                c.check(rc == 0 and result == "", "install: %r" % result)
                rc, result = c.setup("remove")
                c.check(rc == 0 and result == "", "removal: %r" % result)
        finally:
            done.set()
            thread.join()
        c.check(not swaps, "the private folder was moved and replaced: %r" % swaps)
        c.removed()

    @case
    def oversized_report_not_read(c):
        rc, result = c.setup(env={"WKWDFX_TEST_BIGREPORT": "1"})
        c.check(rc == 0 and result == "", "the publication itself succeeds: %r" % result)
        log = c.log_text()
        c.check("larger than Setup reads" in log and "goes with the private folder" in log
                and "test filler line" not in log,
                "an oversized report is not read and the log says what becomes of it: %r" % log[:400])
        c.check(not c.staging(), "nothing is left of the private folder: %r" % c.staging())
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def foreign_rollback_claims_no_removal(c):
        # The framework's record belongs to another owner: the rollback
        # removes only Setup's own files and says no more than that it ended.
        rc, result = c.setup(env={"KMDF_TEST_INSTALL_RC": "5"})
        c.check(rc == 2 and result and "different owner" in result, "the install fails: %r" % result)
        log = c.log_text()
        c.check("KMDF: rollback completed." in log.splitlines(), "the rollback's outcome: %r" % log)
        c.check("removed the framework" not in log, "no framework removal is claimed: %r" % log)

    @case
    def console_helper_names_in_working_folder(c):
        # Without Setup's switch the helper takes bare names in its current
        # folder, as before; with it (/SETUP), in its own folder.
        work = c.root / "work"
        work.mkdir()
        c.kit.mkdir()
        (work / NOTICE).write_bytes(rig.notice.read_bytes())
        run = subprocess.run([str(rig.helper), "place", NOTICE, NOTICE, str(c.kit / NOTICE),
                              "/ROOT=" + str(c.kit), "/LOG=REPORT.LOG"], cwd=str(work), env=c.env,
                             stdout=subprocess.DEVNULL)
        c.check(run.returncode == 0 and (c.kit / NOTICE).is_file() and (work / "REPORT.LOG").is_file(),
                "the console helper took the source and the report in its current folder: %d"
                % run.returncode)
        run = subprocess.run([str(rig.helper), "cleanup", "/ROOT=" + str(c.kit)], env=c.env,
                             stdout=subprocess.DEVNULL)
        c.check(run.returncode == 0 and not (c.kit / NOTICE).exists(), "cleanup")
        own = Path(rig.helper).parent
        run = subprocess.run([str(rig.helper), "/SETUP", "place", NOTICE, "NOTSUCH.TXT",
                              str(c.kit / NOTICE), "/ROOT=" + str(c.kit), "/LOG=REPORT2.LOG"],
                             cwd=str(work), env=c.env, stdout=subprocess.DEVNULL)
        c.check((own / "REPORT2.LOG").is_file() and not (work / "REPORT2.LOG").exists(),
                "with /SETUP the report goes to the helper's own folder")
        (own / "REPORT2.LOG").unlink()

    @case
    def stage_file_left_logged_with_errors(c):
        # A file in the private folder that cannot be deleted (read-only, put
        # there while the access check runs) is tried again, then logged with
        # its path and the Windows error codes.
        pause = c.root / "pause"
        pause.mkdir()
        args = [str(c.root / "setup.exe"), "/S", "/MODE=install", "/PAIR=" + str(rig.pair),
                "/D=" + str(c.kit)]
        proc = subprocess.Popen(args, env=dict(c.env, WKWDFX_PAUSE="120",
                                               WKWDFX_PAUSE_DIR=str(pause)))
        c.check(wait_for(pause / "PAUSED"), "the access check paused")
        stage = [p for p in c.stage_root.iterdir() if p.name.upper().startswith("KMDFSTG")][0]
        held = stage / LICENCE
        held.write_bytes(b"x")
        os.chmod(held, 0o444)
        (pause / "GO").write_bytes(b"")
        proc.wait(timeout=180)
        log = c.log_text()
        c.check(any(str(held).lower() in line.lower() and "delete error 5" in line
                    for line in log.splitlines()),
                "the file left is logged with its path and the error: %r" % log)
        os.chmod(held, 0o666)
        shutil.rmtree(stage)
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def embedded_helper_is_gui(c):
        # Setup carries the helper linked for the GUI subsystem (no console in
        # a silent Setup); the test build is linked the same way.
        desktop = Path(os.environ.get("DESKTOP_NSI") or INSTALLER / "desktop.nsi")
        text = desktop.read_text(encoding="ascii")
        c.check('!define KMDF_HELPER "../build/WKWDFXG.EXE"' in text and
                '!define /file KMDF_HELPER_SHA256 "../build/WKWDFXG.SHA"' in text,
                "Setup carries WKWDFXG.EXE and its digest")
        data = rig.helper.read_bytes()
        pe = int.from_bytes(data[0x3C:0x40], "little")
        c.check(data[pe:pe + 4] == b"PE\0\0" and
                int.from_bytes(data[pe + 0x5C:pe + 0x5E], "little") == 2,
                "the helper is a GUI-subsystem image")

    @case
    def reparse_stage_root_refused(c):
        # The Windows folder Setup stages in, reached through a junction.
        real = c.root / "realwin"
        real.mkdir()
        c.stage_root.rmdir()
        made = subprocess.run(["cmd", "/c", "mklink", "/J", str(c.stage_root), str(real)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        c.check(made.returncode == 0, "junction made")
        rc, result = c.setup()
        c.check(rc == 2 and result, "staging through a reparse folder fails: %r" % result)
        c.check(not any(real.iterdir()), "nothing was made through it")
        c.check(not (c.kit / NOTICE).exists() and not c.claims_values(), "nothing was published")
        os.rmdir(c.stage_root)

    @case
    def helper_copy_deleted_after_abort(c):
        # The helper's file in the private folder is deleted by its path
        # there whatever stopped the run; here the claims journal refuses
        # the publication after the helper ran.
        open_key_to_everyone(c.claims)
        rc, result = c.setup()
        c.check(rc == 2 and result, "the install fails: %r" % result)
        c.check(not c.staging(), "nothing is left of the private folder: %r" % c.staging())
        c.check(not any(c.stage_root.iterdir()), "the Windows folder is as it was")

    @case
    def locked_file_retried(c):
        c.check(c.setup()[0] == 0, "install")
        before = pending_renames()
        with open(c.kit / NOTICE, "rb"):
            rc, result = c.uninstall()
            c.check(rc != 0 and result, "a locked file fails the removal: %r %r" % (rc, result))
            c.check((c.kit / NOTICE).is_file(), "the locked file is kept")
            c.check(NOTICE in (c.claims_values() or {}), "its claim is kept")
            c.check(c.arp_values().get("KmdfVersion") == "cleanup", "the record keeps the retry")
            c.check(pending_renames() == before and str(c.kit) not in pending_renames(),
                    "nothing was queued for a restart")
        rc, result = c.uninstall()
        c.check(rc == 0 and result == "", "the retry removes it: %r %r" % (rc, result))
        c.check("KMDF: A KMDF file that Setup placed is in use" in c.log_text() and
                str(c.kit / NOTICE).lower() in c.log_text().lower(),
                "the setup log has the in-use result and the file: %r" % c.log_text())
        c.removed()

    @case
    def interrupted_before_publication(c):
        rc, result = c.setup(env={"WKWDFX_STOP": "101"})
        c.check(rc == 2 and result, "a stopped publication fails the install: %r" % result)
        c.check(not (c.kit / NOTICE).exists(), "nothing was published")
        c.removed()

    @case
    def interrupted_after_move(c):
        rc, result = c.setup(env={"WKWDFX_STOP": "102"})
        c.check(rc == 2 and result, "a stopped publication fails the install: %r" % result)
        c.removed()

    @case
    def fat_warns_and_installs(c):
        rc, result = c.setup(env={"WKWDFX_TEST_NOACL": "1"})
        c.check(rc == 0 and result == "", "install on a drive without access rights: %r" % result)
        c.installed()
        c.check(c.arp_values().get("KmdfTrustWarning") == "fat", "the warning is recorded")
        c.check(c.uninstall()[0] == 0, "uninstall")
        c.removed()

    @case
    def size_only_claim_left(c):
        c.kit.mkdir()
        (c.kit / NOTICE).write_bytes(b"somebody's file")
        winreg.CreateKey(winreg.HKEY_CURRENT_USER, c.arp)
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, c.arp, 0, winreg.KEY_SET_VALUE) as key:
            winreg.SetValueEx(key, "KmdfVersion", 0, winreg.REG_SZ, "1.9")
            winreg.SetValueEx(key, "KmdfNoticeWritten", 0, winreg.REG_SZ, "15")
        rc, result = c.setup("remove")
        c.check(rc == 0 and result == "", "removal with a size-only claim: %r" % result)
        c.removed(kept=(NOTICE,))

    @case
    def open_claims_key_not_used(c):
        open_key_to_everyone(c.claims)
        rc, result = c.setup()
        c.check(rc == 2 and result, "an install over an open claims key fails: %r" % result)
        c.check(not (c.kit / NOTICE).exists(), "nothing was published")
        c.check(not c.claims_values(), "no claim was written")

    def wrong_digest_refused(c):
        rc, result = c.setup()
        c.check(rc == 2 and result and "bytes" in result,
                "a helper of other bytes stops the install before it runs: %r" % result)
        c.check(not (c.kit / NOTICE).exists() and not c.claims_values(), "nothing was published")

    passed, failed = 0, []
    cases.append(wrong_digest_refused)
    for function in cases:
        try:
            c = rig.case(function.__name__,
                         "0" * 64 if function is wrong_digest_refused else None)
        except subprocess.CalledProcessError:
            failed.append("%s: the harness does not compile" % function.__name__)
            continue
        try:
            function(c)
            passed += 1
        except (AssertionError, subprocess.SubprocessError) as error:
            failed.append(str(error))
        finally:
            c.close()
    return passed, failed


def find_makensis():
    if os.name == "nt":
        # Windows executable lookup does not find the kit's extensionless sh wrapper.
        sh = shutil.which("sh")
        if sh:
            for folder in os.get_exec_path():
                wrapper = Path(folder).resolve() / "makensis"
                if wrapper.is_file() and wrapper.read_bytes().startswith(b"#!/bin/sh"):
                    return [sh, str(wrapper)]
    makensis = shutil.which("makensis")
    return [makensis] if makensis else None


def compile_nsis(makensis, script, cwd, defines=(), verbosity=2):
    option = "/" if os.name == "nt" else "-"
    flags = [option + "V" + str(verbosity), *(option + "D" + name for name in defines)]
    # The Windows kit wrapper passes native makensis switches through MSYS sh.
    env = dict(os.environ, MSYS2_ARG_CONV_EXCL="*")
    result = subprocess.run([*makensis, *flags, script], cwd=cwd, env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.stdout:
        print(result.stdout, end="", flush=True)
    result.check_returncode()


def compile_matrix(makensis, scratch):
    payload = scratch / "payload.bin"
    payload.write_bytes(b"KMDF compile test payload")
    script = harness_text("Software\\KmdfCompileOnly", payload, payload, payload, payload,
                          scratch, scratch / "setup.log")
    (scratch / "setup.nsi").write_text(script, encoding="ascii")
    (scratch / "planted.nsi").write_text(
        PLANTED.replace("@MARKER@", nsis_path(scratch / "PLANTED-RAN.TXT")), encoding="ascii")
    compile_nsis(makensis, "planted.nsi", scratch)
    for label, defines in (("Microsoft-only", ()),
                           ("x86", ("KMDF_OWN_PAIR",)),
                           ("amd64", ("KMDF_OWN_PAIR", "KMDF_OWN_AMD64"))):
        compile_nsis(makensis, "setup.nsi", scratch, defines)
        print("PASS setup_kmdf_files_test: %s harness compiled" % label, flush=True)


def main():
    compile_only = sys.argv[1:] == ["--compile-only"]
    makensis = find_makensis()
    if not makensis:
        print("SKIP setup_kmdf_files_test: makensis not found on PATH", flush=True)
        return 1 if compile_only else 0
    with tempfile.TemporaryDirectory(prefix="kmdf-files-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        compile_matrix(makensis, scratch)
        if compile_only:
            return 0
        if os.name != "nt" or winreg is None:
            print("SKIP setup_kmdf_files_test runtime: requires Windows with winreg", flush=True)
            return 0
        try:
            helper = build_helper(scratch / "helper")
        except Skip as why:
            print("SKIP setup_kmdf_files_test runtime: %s" % why, flush=True)
            return 0
        rig = Rig(scratch, makensis, helper)
        passed, failed = run_cases(rig)
    for line in failed:
        print("FAIL " + line)
    if failed:
        print("DESKTOP Setup KMDF files: %d of %d cases failed" % (len(failed), passed + len(failed)))
        return 1
    print("DESKTOP Setup KMDF files: %d cases passed (Setup and its uninstaller, WKWDFX test build)"
          % passed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
