#!/usr/bin/env python3
"""Host tests of src/installer/check_nsis.py's scratch folder: a check given a
--scratch folder of the caller's makes a uniquely named child of it and
removes only that child, so files already in the folder survive a passing
check, a failing check and --keep alike; and cleanup() refuses a folder the
check did not make. The two checks run through main() with the compiler
stubbed; the installer the passing stub hands back is a fabricated one whose
log and blocks the reader then holds, as it holds a real compiler's.
The suite also checks the installer source and changes it to exercise refusals.

    python tests/test-check-nsis.py

From src, make check runs the suite with the selftest argument:

    python3 ../tests/test-check-nsis.py selftest

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import importlib.util
import io
import hashlib
import os
import re
import runpy
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("check_nsis",
                                              os.path.join(ROOT, "src", "installer", "check_nsis.py"))
cn = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cn)


def wkn6_source():
    installer = Path(cn.HERE)
    return cn.expand_wkn6_source(*[(installer / name).read_text(encoding="ascii")
                                  for name in ("setup_wkn6xp.nsh", "setup_wkn6_guard.nsh",
                                               "setup_wkn6_own_signals.nsh")])

SENTINEL = "keep-me.txt"
CALLER = b"the caller's file\n"
LOG = ("Using zlib compression.\n"
       'File: "../build/TEST.BIN" [compress] %d/%d bytes\n'
       'Section: "-WINWDM base"\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=2\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=1\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteINIStr: [WINWDM] WdmApproximate=$Approximate in $WINDIR\\SYSTEM.INI\n'
       'SectionEnd\n'
       'Section: "Report WDM 1.20 (approximate)" ->(SecWdm120)\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Control\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Control\\WdmKit\\WdmApproximate=$Wdm120ApproxBefore\n'
       'WriteRegStr: HKLM\\System\\CurrentControlSet\\Services\\VxD\\WKW120\\StaticVxD=$SYSDIR\\WKW120\\WKW120.VXD\n'
       'SectionEnd\n'
       'Function: "SaveMaintenanceLevels"\n'
       'WriteINIStr: [WINWDM] WdmApproximate=$Approximate in $WINDIR\\SYSTEM.INI\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Approximate\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=2\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=1\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=0\n'
       'FunctionEnd\n'
       'Function: "RestoreWdm95Choice"\n'
       'WriteINIStr: [WINWDM] WdmApproximate=$Wdm95ApproxBefore in $WINDIR\\SYSTEM.INI\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Wdm95ApproxRecord\n'
       'FunctionEnd\n'
       + "".join(f'Function: "{prefix}WdmNtPublish"\n'
                 'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Control\\WdmKit\\WdmApproximate=$Wdm600Level\n'
                 'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Wdm600Level\n'
                 'FunctionEnd\n'
                 f'Function: "{prefix}Wdm600UndoPublish"\n'
                 'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Control\\WdmKit\\WdmApproximate=$Wdm120ApproxBefore\n'
                 'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=$Wdm600SoftwareBefore\n'
                 'FunctionEnd\n' for prefix in ("", "un."))
       + "Install: 1 page, 1 section, 1 file\n")


def level_log(with_ndis):
    log = r'''Section: "-WINWDM base"
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel=$WdmValue
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "System\CurrentControlSet\Services\WDMHOST", i 0, i 2, *i .r3) i .r2
Plugin command: Call advapi32::RegDeleteValueA(i r3, t "WdmMaxLevel") i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
ReadINIStr $0 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
WriteINIStr: [WINWDM] WdmMaxLevel=$Target in $WINDIR\SYSTEM.INI
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$Target
{remove_records}
SectionEnd
Function: "CheckWdm95Choice"
ReadINIStr $Wdm95MaxBefore [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
ReadRegStr $Wdm95MaxRecord HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue
FunctionEnd
Function: "RestoreWdm95Choice"
DeleteINIStr: [WINWDM] WdmMaxLevel in $WINDIR\SYSTEM.INI
WriteINIStr: [WINWDM] WdmMaxLevel=$Wdm95MaxBefore in $WINDIR\SYSTEM.INI
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$Wdm95MaxRecord
ReadRegStr $0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue
DeleteRegValue: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue
FunctionEnd
Function: "un.RemoveWdm95Ceiling"
ReadRegStr $0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue
ReadINIStr $1 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
DeleteINIStr: [WINWDM] WdmMaxLevel in $WINDIR\SYSTEM.INI
FunctionEnd
Function: "RestoreDesktopReceiptMarks"
ReadINIStr $0 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
ReadRegStr $1 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$0
{receipt_ndis}FunctionEnd
Function: "FinishNativeAddon"
{remove_records}
FunctionEnd
Section: "Uninstall"
ReadRegStr $9 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\HostService
ExecWait: ""$INSTDIR\HOST\HOSTCTL.EXE" host unregister" (->$0)
Call "un.RemoveWdm95Ceiling"
ReadRegStr $0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
{uninstall_ndis_query}ReadINIStr $1 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
DeleteINIStr: [WINWDM] NdisMaxLevel in $WINDIR\SYSTEM.INI
DeleteRegValue: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
{remove_records}
SectionEnd
'''
    if with_ndis:
        log += r'''Section: "NDIS layer (optional)" ->(SecNdis)
ReadINIStr $0 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
ReadRegStr $1 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel=$NdisValue
ReadINIStr $0 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten=$NdisLevel
WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in $WINDIR\SYSTEM.INI
ReadINIStr $0 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
SectionEnd
Function: "NdisCleanup"
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel
DeleteINIStr: [WINWDM] NdisMaxLevel in $WINDIR\SYSTEM.INI
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit", i 0, i 2, *i .r3) i .r2
Plugin command: Call advapi32::RegDeleteValueA(i r3, t "NdisMaxLevelWritten") i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
FunctionEnd
Function: "Ndis620ResetLevel"
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "System\CurrentControlSet\Services\WDMHOST", i 0, i 1, *i .r3) i .r2
Plugin command: Call advapi32::RegQueryValueExA(i r3, t "NdisMaxLevel", i 0, *i .r5, *i .r4, *i 4r6) i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit", i 0, i 1, *i .r3) i .r2
Plugin command: Call advapi32::RegQueryValueExA(i r3, t "NdisMaxLevelWritten", i 0, *i .r5, t .r4, *i 1024r6) i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
ReadINIStr $R1 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
DeleteINIStr: [WINWDM] NdisMaxLevel in $WINDIR\SYSTEM.INI
DeleteRegValue: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
FunctionEnd
'''
    log += r"""Function: "ReadMaintenance"
ReadINIStr $0 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
ReadINIStr $0 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
ReadRegDWORD $0 HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel
ReadRegDWORD $0 HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel
FunctionEnd
Function: "SaveMaintenanceLevels"
ReadINIStr $0 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
WriteINIStr: [WINWDM] WdmMaxLevel=$Target in $WINDIR\SYSTEM.INI
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$Target
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "System\CurrentControlSet\Services\WDMHOST", i 0, i 1, *i .r3) i .r2
Plugin command: Call advapi32::RegQueryValueExA(i r3, t "WdmMaxLevel", i 0, *i .r5, *i .r4, *i 4r6) i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel=$WdmValue
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel=$R8
"""
    if with_ndis:
        log += r"""ReadRegStr $1 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
ReadINIStr $2 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten=$2
ReadRegStr $R0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in $WINDIR\SYSTEM.INI
DeleteRegValue: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten=$1
WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten=$NdisLevel
Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "System\CurrentControlSet\Services\WDMHOST", i 0, i 1, *i .r3) i .r2
Plugin command: Call advapi32::RegQueryValueExA(i r3, t "NdisMaxLevel", i 0, *i .r5, *i .r4, *i 4r6) i .r2
Plugin command: Call advapi32::RegCloseKey(i r3)
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel=$NdisValue
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel=$R7
"""
    log += "FunctionEnd\n"
    key = r"HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
    values = ("WdmMaxLevelValue", "WdmMaxLevelWritten") + (("NdisMaxLevelWritten",) if with_ndis else ())
    receipt_ndis = (
        r'ReadINIStr $0 [WINWDM]:NdisMaxLevel from $WINDIR\SYSTEM.INI' "\n"
        f"ReadRegStr $1 {key}\\NdisMaxLevelWritten\n"
        f"WriteRegStr: {key}\\NdisMaxLevelWritten=$0\n"
    ) if with_ndis else ""
    return log.format(
        remove_records="\n".join(f"DeleteRegValue: {key}\\{value}" for value in values),
        receipt_ndis=receipt_ndis,
        uninstall_ndis_query=(
            r'Plugin command: Call advapi32::RegOpenKeyExA(i 0x80000002, t "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit", i 0, i 1, *i .r3) i .r2' "\n"
            'Plugin command: Call advapi32::RegQueryValueExA(i r3, t "NdisMaxLevelWritten", i 0, *i .r5, t .r4, *i 1024r6) i .r2\n'
            'Plugin command: Call advapi32::RegCloseKey(i r3)\n'
        ) if with_ndis else "",
    )


WKN6_BYTES = {"WKN6XP": b"XP6!", "WKN62K": b"W2K!", "WKN6X64": b"X64!"}


def stub_wkn6_identity(target):
    data = WKN6_BYTES[target]
    return "%d:%s" % (len(data), hashlib.sha256(data).hexdigest().upper())


def wkn6_id_log(target):
    return '!define: "%s"="%s"\n' % (cn.WKN6_TARGETS[target], stub_wkn6_identity(target))


def xp_cleanup_log():
    return "".join('Function: "%s"\nPlugin command: Call %s\nFunctionEnd\n' % item
                   for item in cn.WKN6_DELETE_CALLS.items())


def stub_log(data, defines):
    log = LOG % (len(deflate(data)), len(data)) + level_log("-DWITH_NDIS" in defines)
    targets = [target for target in WKN6_BYTES if "-DWITH_" + target in defines]
    if targets:
        for target in targets:
            log += wkn6_id_log(target) + 'File: "WKN6.SYS"->"$Ndis620Stage" [compress] 4 bytes\n'
        log += xp_cleanup_log() + 'Section: "NDIS 6.20 (Windows 7)" ->(SecNdis620)\nSectionEnd\n'
    if "-DWITH_WPA" in defines:
        log += 'Section: "-WPA supplicant" ->(SecWpa)\nSectionEnd\n'
    return log


class WpaSection(unittest.TestCase):
    def test_wpa_protocol_payload_names(self):
        files = [
            ("WKNWPAP.SYS", "", 1, 1),
            ("WKNWPAP.SYS", "WKNWPA64.SYS", 1, 1),
            ("wknwpap.inf", "WKNWPAP.INF", 1, 1),
            ("wknwpa64.inf", "WKNWPAP.INF", 1, 1),
        ]
        expected, missing = cn.wpa_payload_sources(files, "build")
        self.assertEqual(missing, [])
        self.assertEqual(expected["wknwpap.sys", "wknwpa64.sys"],
                         os.path.join("build", "WKNWPAPX64", "WKNWPAP.SYS"))
        for entry in files:
            with self.subTest(entry=entry):
                self.assertEqual(len(cn.wpa_payload_sources(
                    [other for other in files if other != entry], "build")[1]), 1)

    def test_compiled_wpa_section(self):
        hidden = 'Section: "-WPA supplicant" ->(SecWpa)\n'
        self.assertEqual(cn.wpa_section(hidden, True), [])
        self.assertEqual(cn.wpa_section("", False), [])
        self.assertTrue(cn.wpa_section(hidden.replace("-WPA", "WPA"), True))
        self.assertTrue(cn.wpa_section(hidden * 2, True))
        self.assertTrue(cn.wpa_section("", True))
        self.assertTrue(cn.wpa_section(hidden, False))


class DesktopInitRefusals(unittest.TestCase):
    def test_early_exit_2_requires_a_log(self):
        installer = Path(ROOT) / "src" / "installer"
        scripts = [(installer / name).read_text(encoding="ascii")
                   for name in ("desktop.nsi", "setup_levels.nsh", "setup_kmdf.nsh")]
        self.assertEqual(cn.desktop_init_refusals(*scripts), [])
        for index, start, logger in (
            (0, "!macro LockKit prefix", "Call ${prefix}AppendSetupLog"),
            (0, "Function ReadMaintenance", "Call AppendSetupLog"),
            (0, "Function CheckNativeWdmChoice", "Call AppendSetupLog"),
            (0, "Function WpaOption", "Call AppendSetupLog"),
            (1, "Function DetectLevelSystem", "Call AppendSetupLog"),
            (1, "Function InvalidLevels", "Call AppendSetupLog"),
            (2, "Function InvalidKmdf", "Call AppendSetupLog"),
            (2, "Function KmdfConfigure", "Call AppendSetupLog"),
            (0, "!macro CheckNdis9xRemoval prefix", "Call ${prefix}AppendSetupLog"),
            (0, "    log_retire_unsure:", "Call un.AppendSetupLog"),
            (0, "    un_wpa_keep:", "Call un.AppendSetupLog"),
        ):
            for substitute in ("", "IfSilent +2 0\n  " + logger):
                with self.subTest(start=start, substitute=substitute):
                    changed = scripts.copy()
                    head, marker, tail = changed[index].partition(start + "\n")
                    self.assertTrue(marker)
                    self.assertIn(logger, tail)
                    changed[index] = head + marker + tail.replace(logger, substitute, 1)
                    self.assertIn(start + " must log each early refusal before exit 2",
                                  cn.desktop_init_refusals(*changed))


class WpaDoorRefusal(unittest.TestCase):
    def scripts(self):
        installer = Path(ROOT) / "src" / "installer"
        return [(installer / name).read_text(encoding="ascii") for name in ("wpasetup.nsi", "desktop.nsi")]

    def test_current_scripts(self):
        self.assertEqual(cn.wpa_door_refusal_source(*self.scripts()), [])

    def test_altered_copies(self):
        for index, old, new in (
            (0, "    Call un.WpaSetupLog\n", ""),
            (0, 'Push "WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still installed',
             'Push "The protocol WINWDM WPA supplicant protocol is still installed'),
            (0, "    Call un.Door9xRegistered\n", ""),
            (0, "    StrCpy $Door9xLeft 1\n", ""),
            (0, '    StrCpy $DelPath "$SYSDIR\\WKNWPA.VXD"\n', ""),
            (0, 'EnumRegKey $R5 HKLM "Enum\\Network\\WKNWPA" 0', 'StrCpy $R5 ""'),
            (1, "      Call un.WpaRefusalReason\n", ""),
            (1, 'so the kit was kept. $6"', 'so the kit was kept."'),
        ):
            with self.subTest(old=old):
                changed = self.scripts()
                self.assertIn(old, changed[index])
                changed[index] = changed[index].replace(old, new, 1)
                self.assertTrue(cn.wpa_door_refusal_source(*changed))


class WpaSystemInf(unittest.TestCase):
    def test_source_and_mutations(self):
        wpa = WpaDoorRefusal().scripts()[0]
        self.assertEqual(cn.wpa_system_inf_source(wpa), [])
        for old, new in (
            ("      Call PlaceSystemInf\n", ""),
            ('    ${OrIf} $LevelSystem == "WIN98SE"\n      Call PlaceSystemInf',
             '    ${OrIf} $LevelSystem == "WINME"\n      Call PlaceSystemInf'),
            ('t "$WINDIR\\INF\\WKNWPA.INF", i 1) i .r0', 't "$WINDIR\\INF\\WKNWPA.INF", i 0) i .r0'),
            ('  IfFileExists "$WINDIR\\INF\\WKNWPA.INF" 0 sys_copy\n', ""),
            ("    Call DoorInfCheck\n    StrCmp $InfDoor 1 0 sys_other\n", ""),
            ("  IfErrors sys_record\n  Call DropDriverIndex", "  Call DropDriverIndex"),
            ("  IfErrors sys_record\n  Call DropDriverIndex\n", "  IfErrors sys_record\n"),
            ('  ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"\n', ""),
            ('      StrCmp $SysInfId "" keep\n', ""),
            ("    Pop $0\n    ${If} $0 != 0\n", "    Pop $0\n    ${If} $0 == 1\n"),
            ("      ${If} $IdValue == $SysInfId\n      ${AndIf} $InfDoor == 1\n", "      ${If} $IdValue == $SysInfId\n"),
            ('inspect it."\n        Goto keep\n', 'inspect it."\n'),
            ("  door_inf_done:\n  ClearErrors\n", "  door_inf_done:\n"),
            ("        StrCmp $0 0 0 keep\n", ""),
            ("      Call ${prefix}DropDriverIndex\n    ${EndIf}\n", "    ${EndIf}\n"),
            ("          !insertmacro LeftAdd \"$WINDIR\\INF\\WKNWPA.INF (could not be told from another's: inspect it)\"\n", ""),
            ('    Delete "$WINDIR\\INF\\DRVDATA.BIN"\n', ""),
            ('Function ${prefix}DropDriverIndex\n  ${If} $LevelSystem == "WIN98"\n',
             'Function ${prefix}DropDriverIndex\n  ${If} 1 == 1\n'),
            ("  ${EndIf}\n  ClearErrors\nFunctionEnd", "  ${EndIf}\nFunctionEnd"),
            ('!insertmacro DropDriverIndex "un."', ""),
            # additions beside the guarded lines
            ("      Call PlaceSystemInf\n", "      Call PlaceSystemInf\n      Call PlaceSystemInf\n"),
            ('  ${If} $SysInfId != ""\n    Push "$WINDIR',
             '  Delete "$WINDIR\\INF\\WKNWPA.INF"\n  ${If} $SysInfId != ""\n    Push "$WINDIR'),
            ('  ${If} $SysInfId != ""\n    Push "$WINDIR',
             '  Delete $WINDIR\\INF\\WKNWPA.INF\n  ${If} $SysInfId != ""\n    Push "$WINDIR'),
            ('  ${If} $SysInfId != ""\n    Push "$WINDIR',
             '  System::Call \'kernel32::DeleteFileA(t "$WINDIR\\INF\\WKNWPA.INF")\'\n  ${If} $SysInfId != ""\n    Push "$WINDIR'),
            ('  ${If} $Door == "WKNWPAP"\n  ${AndIf} $XpFamily != 1\n',
             '  call placesysteminf\n  ${If} $Door == "WKNWPAP"\n  ${AndIf} $XpFamily != 1\n'),
            ('    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\n',
             '    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\n    SetOutPath "$WINDIR\\INF"\n'
             '    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\n'),
        ):
            with self.subTest(old=old):
                self.assertIn(old, wpa)
                self.assertTrue(cn.wpa_system_inf_source(wpa.replace(old, new, 1)))


class WpaCleanup(unittest.TestCase):
    def test_source_and_mutations(self):
        wpa, desktop = WpaDoorRefusal().scripts()
        self.assertEqual(cn.wpa_cleanup_source(wpa, desktop), [])
        for old, new in (
            ('t "$IdPath", i 0x80000000, i 3,', 't "$IdPath", i 0x80000000, i 7,'),
            ('''  ${If} ${IsNT}\n    System::Call 'kernel32::CreateFileA(t "$IdPath"''',
             '''  ${IfNot} ${IsNT}\n    System::Call 'kernel32::CreateFileA(t "$IdPath"'''),
        ):
            with self.subTest(old=old):
                self.assertIn(old, wpa)
                self.assertIn("wpasetup.nsi: FileIdentity must open on 9x without FILE_SHARE_DELETE",
                              cn.wpa_cleanup_source(wpa.replace(old, new, 1), desktop))
        section_start = desktop.index('Section "Uninstall"\n')
        for old, new in (
            ("/S /KITMAINT _?=", "/S _?="),
            ("${If} ${IsNT}\n      ClearErrors\n      ExecWait",
             "${IfNot} ${IsNT}\n      ClearErrors\n      ExecWait"),
        ):
            with self.subTest(old=old):
                section = desktop[section_start:]
                self.assertIn(old, section)
                changed = desktop[:section_start] + section.replace(old, new, 1)
                self.assertTrue(cn.wpa_cleanup_source(wpa, changed))

        for line in (
            'StrCpy $CleanupReason "Could not remove file $DelPath."',
            'StrCpy $CleanupReason "Could not delete the WINWDM WPA startup value."',
            'StrCpy $CleanupReason "Could not verify, stop or delete the WKWPASVC service."',
            'StrCpy $CleanupReason "The WPA supplicant window did not close."',
            'StrCpy $CleanupReason "Could not point the supplicant uninstall record at $Retry."',
            'StrCpy $CleanupReason "Could not record the identity and ownership of $Retry."',
            r'StrCpy $CleanupReason "Could not copy $Unin\UNINST.EXE to $Retry."',
            'Push "WPA supplicant removal refused: Could not read ServiceForeign in the supplicant uninstall record."',
        ):
            with self.subTest(line=line):
                self.assertIn(line, wpa)
                self.assertTrue(cn.wpa_cleanup_source(wpa.replace(line, "", 1), desktop))
        cleanup_log = 'Push "WPA supplicant removal refused: $CleanupReason"'
        logged = cleanup_log + '\n    Call ${prefix}WpaSetupLog'
        self.assertIn(logged, wpa)
        self.assertTrue(cn.wpa_cleanup_source(wpa.replace(logged, cleanup_log, 1), desktop))
        for jump in ("Goto keep", "IfErrors keep", "StrCmp $0 0 0 keep",
                     "IntCmp $0 0 0 keep 0", "Goto +2"):
            with self.subTest(jump=jump):
                changed = wpa.replace("  keep_copy:\n", f"  keep_copy:\n    {jump}\n", 1)
                self.assertTrue(cn.wpa_cleanup_source(changed, desktop))


class SystemPointerSource(unittest.TestCase):
    def test_dotted_output_in_altered_copies(self):
        installer = Path(ROOT) / "src" / "installer"
        self.assertEqual(cn.system_pointer_faults(installer), [])
        with tempfile.TemporaryDirectory() as scratch:
            for filename, old, new in (
                ("setup_kmdf98.nsh", "*i 32 r6", "*i 32 .r6"),
                ("setup_kmdf98.nsh", "*i 32 r6", "*i 32.r6"),
                ("setup_kmdf98.nsh", "*i 32 r6", "*i 32 .s"),
                ("setup_kmdf98.nsh", "*i 32 r6", "*i 32 .c"),
                ("setup_kmdf98.nsh", "*i .r5", "*i -1 .r5"),
                ("desktop.nsi", "*i 4 r5", "*i 4 .r5"),
            ):
                with self.subTest(filename=filename, new=new):
                    source = (installer / filename).read_text(encoding="ascii")
                    self.assertIn(old, source)
                    copy = Path(scratch) / filename
                    copy.write_text(source.replace(old, new, 1), encoding="ascii")
                    faults = cn.system_pointer_faults(scratch)
                    self.assertEqual(len(faults), 1)
                    self.assertTrue(faults[0].startswith(filename + ": System::Call"))
                    self.assertIn(new, faults[0])
                    copy.unlink()


class Kmdf98Source(unittest.TestCase):
    """Design record 0146: the 98 SE and Me own KMDF order in the scripts."""

    def scripts(self):
        installer = Path(ROOT) / "src" / "installer"
        return [(installer / name).read_text(encoding="ascii").replace("\r\n", "\n")
                for name in ("desktop.nsi", "setup_kmdf.nsh", "setup_kmdf98.nsh")]

    def test_current_scripts_hold_the_order(self):
        self.assertEqual(cn.kmdf98_source(*self.scripts()), [])

    def test_only_xp_child_may_follow_registry_durability(self):
        desktop, kmdf, kmdf98 = self.scripts()
        self.assertIn(cn.XP_CHILD_SECTION, desktop)
        changed = desktop.replace(cn.XP_CHILD_SECTION, 'Section "-Unexpected"\nSectionEnd\n'
                                  + cn.XP_CHILD_SECTION, 1)
        self.assertTrue(any("Only the XP KMDF and child sections may follow" in fault
                            for fault in cn.kmdf98_source(changed, kmdf, kmdf98)))

    def test_digest_readback_requires_matching_bytes_and_logs_failure(self):
        desktop, kmdf, kmdf98 = self.scripts()
        for old, new in (
            ("StrCmp $0 0 0 bad", "StrCmp $0 0 0 done"),
            ("RegCloseKey(i r8)'\n  StrCmp $0 0 0 bad", "RegCloseKey(i r8)'"),
            ("StrCmp $7 $9 0 bytes_differ", "Nop"),
            ("StrCmp $7 $9 0 bytes_differ", "StrCmp $7 $9 0 bad"),
            ("(bytes differ)", "(API error $0, type $5, size $6)"),
            ('  Call AppendSetupLog\n  StrCpy $0 0\n  done:', "  StrCpy $0 0\n  done:"),
        ):
            with self.subTest(old=old):
                self.assertIn(old, kmdf98)
                self.assertTrue(cn.kmdf98_source(desktop, kmdf, kmdf98.replace(old, new, 1)))

    def test_maintenance_removal_follows_the_refusals(self):
        desktop, kmdf, kmdf98 = self.scripts()
        start = desktop.index("Function RemoveDeselectedComponents\n")
        body = desktop[start:desktop.index("FunctionEnd", start)]
        block_start = body.index("  ; The 98-family own KMDF needs the supplement")
        # The block's own closing line: two spaces, at the start of a line.
        block_end = body.index("\n  ${EndIf}\n", body.index("Call KmdfMaintenanceResult", block_start))
        block_end += len("\n  ${EndIf}\n")
        block = body[block_start:block_end]
        self.assertEqual(block.count("${EndIf}"), 3)
        moved = body.replace(block, "", 1)
        head = "Function RemoveDeselectedComponents\n  SetOutPath \"$INSTDIR\"\n"
        self.assertTrue(moved.startswith(head))
        moved = head + block + moved[len(head):]
        changed = desktop[:start] + moved + desktop[start + len(body):]
        self.assertEqual(moved.count("${If}") + moved.count("${IfNot}"),
                         body.count("${If}") + body.count("${IfNot}"))
        self.assertIn("""maintenance: '"Kmdf98Setup"' missing or out of order""",
                      cn.kmdf98_source(changed, kmdf, kmdf98))

    def test_route_is_written_last(self):
        desktop, kmdf, kmdf98 = self.scripts()
        route = '  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route" "own"\n'
        self.assertEqual(kmdf98.count(route), 1)
        active = '  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild" "${KMDF98_BUILD}"\n'
        changed = kmdf98.replace(route, "", 1).replace(active, route + active, 1)
        self.assertTrue(cn.kmdf98_source(desktop, kmdf, changed))

    def test_no_wkwdfx_on_the_98_family(self):
        desktop, kmdf, kmdf98 = self.scripts()
        self.assertIn("setup_kmdf98.nsh must never stage or run WKWDFX",
                      cn.kmdf98_source(desktop, kmdf, kmdf98 + "\n  Call KmdfStage\n"))


class WpaLevelSource(unittest.TestCase):
    def test_xp_level_contract(self):
        source = (Path(ROOT) / "src/installer/wpasetup.nsi").read_text(encoding="ascii")
        self.assertEqual(cn.wpa_level_source(source), [])
        for old, new in (
                ('StrCmp $0 "5.2" 0 validate_levels', 'StrCmp $0 "5.2" door_xp'),
                ("  Call XpSelection\n", ""),
                ("  Call XpSelection\n", "  Call WpaPreflight\n  Call XpSelection\n"),
                ("  Call ReadLevelSystem\n", ""),
                ('  StrCmp $LevelSystem "WINXP" xp_family\n', ""),
                ('  StrCmp $LevelSystem "WIN2003" xp_family\n', ""),
                ("  Call XpSelection\n", "  Call ReadLevelSystem\n  Call XpSelection\n"),
                ("  Call XpSelection\n", "  Call Wkn6RunSilentRemoval\n  Call XpSelection\n"),
                ('switch." /SD IDOK', 'switch."'),
                ('StrCmp $5 "/NDIS6" invalid_level', 'StrCmp $5 "/NDIS620" invalid_level'),
                ('StrCmp $5 "/NDISLEVEL" invalid_level', ""),
                ('StrCmp $2 "/NDISLEVEL=6.20" 0 invalid_level',
                 'StrCmp $2 "/NDISLEVEL=6.20" 0 token_done'),
                ("StrCmp $3 0 0 invalid_level", ""),
                ("StrCmp $7 0 0 invalid_level", "StrCmp $7 0 0 token_done"),
                ("StrCmp $7 1 invalid_level\n    ${EndIf}", "${EndIf}"),
                ("!else\n    StrCmp $7 1 invalid_level\n!endif", "!endif"),
                ("!insertmacro SelectSection ${SecNdis620}", ""),
                ("  wpa_optional:\n    StrCmp $6 1 done", "  wpa_optional:\n    IfSilent 0 untick\n    StrCmp $6 1 done"),
                ("  wpa_optional:\n    StrCmp $6 1 done", "  wpa_optional:"),
                ("SetErrorLevel 2\n    Abort\nFunctionEnd", "SetErrorLevel 0\n    Abort\nFunctionEnd")):
            with self.subTest(old=old, new=new):
                self.assertIn(old, source)
                self.assertTrue(cn.wpa_level_source(source.replace(old, new)))


class Wkn6TargetSource(unittest.TestCase):
    def setUp(self):
        installer = Path(ROOT) / "src/installer"
        self.wkn6 = wkn6_source()
        self.wpa = (installer / "wpasetup.nsi").read_text(encoding="ascii")
        self.desktop = (installer / "desktop.nsi").read_text(encoding="ascii")

    def function(self, source, name):
        return source.split("Function " + name + "\n", 1)[1].split("FunctionEnd", 1)[0]

    def in_order(self, source, *lines):
        end = 0
        for line in lines:
            end = source.index(line, end) + len(line)

    def platform_rows(self, platform):
        # The If/ElseIf chain as (architecture, version, target) rows, in order.
        rows = []
        for clause in platform.split("${If} $2 == ", 1)[1].split("${EndIf}", 1)[0].split("${ElseIf} $2 == "):
            lines = [line.strip() for line in clause.strip().splitlines()]
            self.assertEqual(len(lines), 3, clause)
            self.assertTrue(lines[1].startswith('${AndIf} $0 == "'), clause)
            self.assertTrue(lines[2].startswith('StrCpy $Wkn6Target "'), clause)
            rows.append((int(lines[0]), lines[1].split('"')[1], lines[2].split('"')[1]))
        return rows

    def test_target_gates_check_edition_and_native_machine_any_service_pack(self):
        platform = self.function(self.wkn6, "${prefix}Wkn6Platform")
        self.in_order(platform, 'StrCmp $0 "5.0" version_ok', 'StrCmp $0 "5.1" version_ok',
                      'StrCmp $0 "5.2" 0 target_done', 'version_ok:',
                      '${If} $0 == "5.0"', 'GetSystemInfo(p r1)', '${Else}',
                      'GetNativeSystemInfo(p r1)', '${If} $2 == 0', 'target_done:')
        # The maintainers dropped the service pack gate: no CSDVersion read.
        self.assertNotIn("CSDVersion", platform)
        rows = self.platform_rows(platform)
        self.assertEqual(rows, [(0, "5.1", "xp"), (0, "5.2", "xp"), (0, "5.0", "w2k"), (9, "5.2", "x64")])

        def target(version, machine):
            for arch, row_version, name in rows:
                if arch == machine and row_version == version:
                    return name
            return ""

        # CSDVersion plays no part, so every service pack, none included, is offered.
        for version, machine, expected in (("5.0", 0, "w2k"), ("5.1", 0, "xp"), ("5.2", 0, "xp"),
                                           ("5.2", 9, "x64"), ("5.1", 9, ""), ("5.0", 9, ""),
                                           ("5.2", 6, ""), ("6.0", 0, "")):
            self.assertEqual(target(version, machine), expected, (version, machine))

    def test_table_selects_the_matching_payload_and_kmdf_ids(self):
        for define, target, id_prefix, kmdf in (
                ("WKN6XP", "xp", "XP", '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"'),
                ("WKN62K", "w2k", "2K", '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"'),
                ("WKN6X64", "x64", "X64", '"" ""')):
            self.assertIn('!ifdef WITH_%s\n  !insertmacro ${action} %s "${WKN6_%s_IMAGE}" '
                          '"${WKN6_%s_ID}" %s\n!endif' % (define, target, id_prefix, id_prefix, kmdf),
                          self.wkn6)
        for name in ("Wkn6SelectRow", "Wkn6ExtractRow"):
            macro = self.wkn6.split("!macro " + name + " ", 1)[1].split("!macroend", 1)[0]
            self.assertIn('${If} $Wkn6Target == "${target}"', macro)
        self.assertIn('!insertmacro Wkn6Payloads Wkn6SelectRow', self.wkn6)
        self.assertIn('!ifdef NDIS620_TRANSACTION_ONLY\n  !insertmacro Wkn6Payloads Wkn6ExtractRow\n'
                      '!else\n  File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"\n!endif', self.desktop)
        self.assertIn('!define NDIS620_PAYLOAD_ID "$Wkn6PayloadId"', self.wkn6)
        install = self.function(self.wkn6, "Wkn6Install")
        self.in_order(install, 'StrCmp $Wkn6LoaderId "" kmdf_missing', 'Call Ndis620Identity',
                      'StrCmpS $R1 $Wkn6LoaderId', 'Call Ndis620Identity',
                      'StrCmpS $R1 $Wkn6CoreId', 'Call Wkn6CarrierQueued',
                      'StrCmp $QueuedHit 0 0 install_refused', 'Call Ndis620Apply')

    def test_route_a_companion_is_recorded_and_flushed_before_publishing_the_layer(self):
        apply = self.function(self.desktop, "Ndis620Apply")
        self.in_order(apply, 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 4',
                      'Call Ndis620CngApply', 'Rename "$Ndis620Stage" "$Ndis620File"')
        source = (Path(cn.HERE) / "setup_ndis620_cng.nsh").read_text(encoding="ascii")
        self.assertIn('!insertmacro Ndis620CngSetup "../build/RDCCNG.SYS"', self.desktop)
        cng = self.function(source, "Ndis620CngApply")
        self.in_order(cng, 'Call Ndis620CngPreflight', 'Call Ndis620NativeCng',
                      'StrCmp $R1 0 done', '"Ndis620Cng" "S:', 'Ndis620FlushRecord',
                      'SetOverwrite off', 'File "/oname=$R7" "${payload}"',
                      'flush_stage:', 'Ndis620FlushFile $R7',
                      '"Ndis620Cng" "P:', 'Ndis620FlushRecord', 'Rename "$R7"',
                      r'Ndis620FlushFile "$Ndis620Folder\RDCCNG.SYS"',
                      '"Ndis620Cng" "I:', 'Ndis620FlushRecord')
        preflight = self.function(source, "Ndis620CngPreflight")
        self.in_order(preflight, 'Call Ndis620NativeCng', 'StrCmp $R1 0 done',
                      r'$Ndis620Folder\RDCCNG.NEW', 'StrCmp $R1 $R6 0 failed',
                      'StrCpy $R5 S', 'final:', 'StrCmp $R1 "" done',
                      'StrCmp $R1 $R6 0 collision', 'RDCCNG.SYS is already at $R0')

    def test_route_a_retry_resumes_matching_stage_and_keeps_it_during_layer_settle(self):
        source = (Path(cn.HERE) / "setup_ndis620_cng.nsh").read_text(encoding="ascii")
        cng = self.function(source, "Ndis620CngApply")
        self.in_order(cng, 'StrCmp $R1 "" check_stage', 'check_stage:',
                      'StrCmp $R5 S resume', 'StrCmp $R5 P 0 prepare', 'resume:',
                      'Call Ndis620Identity', 'StrCmp $R1 $R6 0 failed',
                      'Goto flush_stage', 'File "/oname=$R7"', 'flush_stage:', 'Rename "$R7"')
        apply = self.function(self.desktop, "Ndis620Apply")
        self.in_order(apply, 'StrCpy $Ndis620CngResume 1', 'Call Ndis620Settle',
                      'StrCpy $Ndis620CngResume ""', 'Call Ndis620CngApply')
        for name in ("Ndis620Settle", "Ndis620Discard"):
            settle = self.function(self.desktop, "${prefix}" + name)
            self.assertIn('StrCmp $Ndis620CngResume 1 +3\n  Call ${prefix}Ndis620CngRemove', settle)

    def test_route_a_apply_failures_reach_rollback(self):
        apply = self.function(self.desktop, "Ndis620Apply")
        self.in_order(apply, 'StrCpy $Ndis620Started 1', 'Call Ndis620CngApply',
                      'IfErrors apply_failed', r'Rename "$Ndis620Stage" "$Ndis620File"',
                      'IfErrors apply_failed', 'apply_failed:', 'SetErrors')
        self.in_order(self.desktop, 'ndis_apply_level:', 'Call Ndis620Apply',
                      'IfErrors ndis_failed', 'ndis_failed:', 'Call NdisCleanup')
        cleanup = self.function(self.desktop, "NdisCleanup")
        self.assertIn('Call Ndis620Undo', cleanup)
        undo = self.function(self.desktop, "Ndis620Undo")
        self.in_order(undo, '${If} $Ndis620Started == "companion"', 'Call Ndis620CngRemove',
                      'Goto undo_finished', 'StrCmp $Ndis620Started 1 0 undo_done',
                      'Call Ndis620CngRemove',
                      'DeleteKitValue "${ARP}" "Ndis620"', 'Call Ndis620Discard')

    def test_route_a_paths_follow_the_platform_and_keep_removal_on_volume(self):
        source = (Path(cn.HERE) / "setup_ndis620_cng.nsh").read_text(encoding="ascii")
        native = self.function(source, "Ndis620NativeCng")
        self.in_order(native, '${If} ${IsNT}', r'$SYSDIR\drivers\CNG.SYS',
                      '${Else}', r'$SYSDIR\CNG.SYS', r'$Ndis620Folder\CNG.SYS')
        path = self.function(self.desktop, "${prefix}Ndis620Path")
        self.in_order(path, r'StrCpy $Ndis620Folder "$SYSDIR\drivers"',
                      'StrCpy $Ndis620Folder "$INSTDIR"')
        cng = self.function(source, "${prefix}Ndis620CngRemove")
        self.in_order(cng, r'StrCpy $R7 "$Ndis620Folder\RDCCNG.OLD"',
                      r'Rename "$Ndis620Folder\RDCCNG.SYS" "$R7"')

    def test_route_a_companion_removal_follows_layer_and_keeps_failed_receipt(self):
        remove = self.function(self.desktop, "${prefix}Ndis620Remove")
        self.in_order(remove, 'Call ${prefix}Ndis620Take', 'StrCmp $Ndis620Taken "gone" remove_forget',
                      'StrCmp $Ndis620Taken "none" remove_forget',
                      'StrCmp $Ndis620Taken "kept" remove_failed', 'Goto remove_failed', 'remove_forget:',
                      'Call ${prefix}Ndis620CngRemove', 'IfErrors remove_failed',
                      'DeleteKitValue "${ARP}" "Ndis620"')
        source = (Path(cn.HERE) / "setup_ndis620_cng.nsh").read_text(encoding="ascii")
        cng = self.function(source, "${prefix}Ndis620CngRemove")
        self.in_order(cng, 'staged:', 'StrCmp $R5 S 0 final', 'Call ${prefix}Ndis620Identity',
                      'StrCmp $R1 "?" failed', 'StrCmp $R1 $R6 take forget')
        self.in_order(cng, 'StrCmp $R1 $R6 0 forget', '"Ndis620Cng" "R:$R6"',
                      'Ndis620FlushRecord', r'Rename "$Ndis620Folder\RDCCNG.SYS" "$R7"',
                      'Call ${prefix}Ndis620Take', 'StrCmp $Ndis620Taken "gone" forget',
                      'DeleteKitValue "${ARP}" "Ndis620Cng"')

    def test_windows_2000_low_memory_warning_is_a_logged_default_continue(self):
        self.assertEqual([], cn.wkn6_memory_source(self.wkn6))
        # The levels HOSTCTL ndis6 version leaves are accepted; any other is refused.
        self.assertEqual([], cn.wkn6_level_source(self.wkn6))
        for old, new in (("IntCmp $Wkn6Value 0x601 level_done\n", ""),
                         ("IntCmp $Wkn6Value 0x600 level_done level_failed", "IntCmp $Wkn6Value 0x500 level_done level_failed"),
                         ("IntCmp $Wkn6Value 0x614 level_done\n", "IntCmp $Wkn6Value 0x614 level_done level_failed level_failed\n")):
            self.assertIn(old, self.wkn6)
            self.assertTrue(cn.wkn6_level_source(self.wkn6.replace(old, new)))
        self.assertTrue(cn.wkn6_memory_source(self.wkn6.replace("768", "512")))
        self.assertTrue(cn.wkn6_memory_source(self.wkn6.replace("MB_DEFBUTTON1", "MB_DEFBUTTON2")))
        self.assertTrue(cn.wkn6_memory_source(self.wkn6.replace("Call Wkn6RemovalLog\n  MessageBox MB_OKCANCEL", "MessageBox MB_OKCANCEL")))
        # Silent policy: under 768 on 2000 warns and continues; 768 or more, other systems: no warning.
        self.assertTrue(cn.memory_policy("w2k", 512))
        self.assertTrue(cn.memory_policy("w2k", 767 - 16))
        self.assertFalse(cn.memory_policy("w2k", 767))   # a 768 MB machine reports a little less
        self.assertFalse(cn.memory_policy("w2k", 768))
        self.assertFalse(cn.memory_policy("w2k", 1024))
        for target in ("xp", "x64", ""):
            self.assertFalse(cn.memory_policy(target, 256))

    def test_windows_2000_kit_check_is_deferred_to_wpa(self):
        init = self.function(self.wpa, ".onInit")
        self.in_order(init, 'Call XpSelection', 'door_2000:', 'StrCmp $Wkn6Available 1 0 supported',
                      'StrCpy $DeferredKit 1', 'Return', 'supported:', 'Call WpaKitPreflight')
        self.in_order(self.wpa, 'Section "-WPA preflight"', 'Call WpaSelectedKitPreflight',
                      'SectionEnd', 'SecNdis620\n', 'Call Wkn6Install', 'SecSupplicant\n')
        selected = self.function(self.wpa, "WpaSelectedKitPreflight")
        self.assertIn('${If} $DeferredKit == 1\n  ${AndIf} ${SectionIsSelected} ${SecSupplicant}\n'
                      '    Call WpaKitPreflight\n  ${EndIf}', selected)
        kit = self.function(self.wpa, "WpaKitPreflight")
        self.in_order(kit, 'StrCmp $1 "WdmKit" kit_found', 'no_kit:', 'Goto refuse',
                      'kit_found:', '${OrIf} ${IsWin2000}', 'Goto ready', 'ready:',
                      'Call WpaPreflight', 'refuse:', 'SetErrorLevel 2', 'Abort')

    def test_wow64_context_wraps_install_rollback_uninstall_and_silent_launch(self):
        enter = self.function(self.wkn6, "${prefix}Wkn6Enter")
        self.in_order(enter, 'StrCmp $Wkn6Target "x64" 0 enter_done', 'Wow64DisableWow64FsRedirection',
                      'StrCmp $0 0 enter_failed', 'SetRegView 64', 'StrCpy $Wkn6SystemDir "$WINDIR\\System32"',
                      'StrCpy $Wkn6QueryAccess 0x101', 'StrCpy $Wkn6SetAccess 0x102',
                      'StrCpy $Wkn6FlushAccess 0x103')
        self.in_order(self.function(self.wkn6, "${prefix}Wkn6Leave"),
                      'Wow64RevertWow64FsRedirection', 'SetRegView lastused')
        install = self.function(self.wkn6, "Wkn6Install")
        self.in_order(install, 'Call Wkn6Enter', 'Call Ndis620Identity',
                      'Call Wkn6PrepareUninstaller', 'Call Ndis620Apply', 'Call Wkn6UndoLevel',
                      'Call Ndis620Undo', 'Call Wkn6UndoRegistration', 'install_stop:',
                      'Call Wkn6Leave')
        self.assertEqual(install.count('Call Wkn6Leave'), 1)
        self.in_order(self.function(self.wkn6, "un.Wkn6Remove"), 'Call un.Wkn6Platform',
                      'Call un.Wkn6Enter', 'Call un.Wkn6Lock', '"RemovalReady" removal_retry',
                      'Call un.Wkn6ServiceGuard', 'Call un.Wkn6LogCarrierResidue', 'Call un.Ndis620Remove',
                      'DeleteRegKey /ifempty', 'Call un.Wkn6Leave')
        self.in_order(self.function(self.wkn6, "Wkn6RunSilentRemoval"), 'Call Wkn6Platform',
                      'StrCmp $Wkn6Target "" launch_failed', 'Call Wkn6Enter', 'WriteUninstaller', 'ExecWait', 'Call Wkn6Leave')
        for mode in ("QUERY", "SET", "FLUSH"):
            self.assertIn("i ${KIT_%s_ACCESS}" % mode, self.desktop)
            self.in_order(self.wkn6, "!define KIT_%s_ACCESS" % mode, '!include "setup_ndis620.nsh"',
                          "Function un.Wkn6Remove", "!undef KIT_%s_ACCESS" % mode)

    def test_residue_scan_preserves_the_callers_registers(self):
        scan = self.function(self.wkn6, "un.Wkn6LogCarrierResidue")
        self.in_order(scan, 'Push $0', 'Push $1', 'FindFirst $0 $1', 'IfErrors residue_done',
                      'FindNext $0 $1', 'FindClose $0', 'residue_done:', 'Pop $1', 'Pop $0')
        self.assertNotIn("Delete ", scan)

    def test_uninstaller_stage_is_a_sibling_and_cleaned_on_both_paths(self):
        prepare = self.function(self.wkn6, "Wkn6PrepareUninstaller")
        self.in_order(prepare, 'CreateDirectoryA(t "$Wkn6UninstallDir', 'StrCmp $1 0 registration_failed',
                      'StrCpy $Wkn6UninstallStage "$Wkn6UninstallDir', 'WriteUninstaller "$Wkn6UninstallStage',
                      'MoveFileExA(t "$Wkn6UninstallStage', 'Goto registration_cleanup',
                      'registration_failed:', 'registration_cleanup:', 'Delete "$Wkn6UninstallStage',
                      'RMDir "$Wkn6UninstallStage"')
        self.assertIn('!define WKN6_UNINSTALLER "$Wkn6UninstallDir', self.wkn6)

    def test_flush_uses_transaction_flush_access(self):
        flush = self.wkn6.split('!macro Wkn6Flush key failed\n', 1)[1].split('!macroend', 1)[0]
        self.in_order(flush, 'i $Wkn6FlushAccess', 'RegFlushKey', 'RegCloseKey')
        self.assertNotIn('$Wkn6QueryAccess', flush)


class Wkn6Package(unittest.TestCase):
    def test_package_imports_include_the_child_and_target_lists(self):
        release = runpy.run_path(str(Path(ROOT) / "src/installer/check_release.py"))
        texts = release["make_texts"]()
        cloud = release["cloud_text"]()
        check = release["wiring_problems"]
        self.assertEqual(check(texts, cloud), [])
        mutated = [text.replace("imports-wpa-setup: build/DESKTOP/WPA/SETUP.EXE\n", "")
                   for text in texts]
        self.assertIn("imports-wpa-setup does not audit the child and its loader imports",
                      check(mutated, cloud))
        for name in ("wkn62k", "wkn6x64"):
            self.assertTrue((Path(ROOT) / "scripts/imports" / (name + "-wkn6.sys.allow")).is_file())

    def test_extra_identity_rules_create_their_directories(self):
        wpa = (Path(ROOT) / "src/mk/wpa.mk").read_text(encoding="ascii")
        self.assertIn("build/WKN6XP build/WKN62K build/WKN6X64:\n\tmkdir -p $@", wpa)
        for target in ("WKN62K", "WKN6X64"):
            folder = "build/" + target
            self.assertIn("{0}/WKN6.ID: {0}/WKN6.SYS | {0}\n".format(folder), wpa)

    def test_release_rejects_stale_embedded_payload_and_identity_independently(self):
        with tempfile.TemporaryDirectory() as build:
            cn.dummy_inputs(build)
            expected = [cn.wkn6_identity(build, target) for target in cn.WKN6_TARGETS]
            payloads = [payload for payload, _ in expected]
            identities = [identity.encode("ascii") + b"\0" for _, identity in expected]
            cn.wkn6_release_payloads(build, [b"".join(identities), *payloads])
            for index, target in enumerate(cn.WKN6_TARGETS):
                with self.subTest(target=target):
                    with self.assertRaisesRegex(ValueError, target):
                        cn.wkn6_release_payloads(build, [b"".join(identities),
                                                        *payloads[:index], *payloads[index + 1:]])
                    with self.assertRaisesRegex(ValueError, target):
                        cn.wkn6_release_payloads(
                            build, [b"".join(identities[:index] + identities[index + 1:]), *payloads])


class Wkn6Failures(unittest.TestCase):
    """Exercise the XP installer branches with the platform calls stubbed."""

    r8_service = "rdcwkn6_677f7b32c7a45c26f2f0db67ffb526e9_f1e2a2c7985b6fd0"
    loader_leaf = "W6AB12UV.SYS"
    loader_path = r"${NDIS620_FINAL_DIR}\W6AB12UV.SYS"
    r8_carrier_id = "118080:71DD9F84D60A90C7CC09D0E1A37DB1156A58A5C2887B0C89271A8B8598D55D00"

    @staticmethod
    def expand(source, text, macros):
        """Expand the named macros of SOURCE in TEXT, as makensis would."""
        for macro in macros:
            head, body = source.split("!macro " + macro + " ", 1)[1].split("!macroend", 1)[0].split("\n", 1)
            params = head.split()
            lines = []
            for line in text.splitlines():
                words = cn.nsis_line(line)
                if words[:2] == ("!insertmacro", macro):
                    expanded = body
                    for param, arg in zip(params, words[2:]):
                        expanded = expanded.replace("${%s}" % param, arg)
                    lines.extend(expanded.splitlines())
                else:
                    lines.append(line)
            text = "\n".join(lines)
        return text

    @staticmethod
    def select(text):
        """Resolve !if "a" == "b" / !else / !endif over literal strings."""
        out, keep = [], [True]
        for line in text.splitlines():
            words = cn.nsis_line(line)
            if words[:1] == ("!if",):
                keep.append(keep[-1] and words[1] == words[3] and words[2] == "==")
            elif words[:1] == ("!else",):
                outer = all(keep[:-1])
                keep[-1] = outer and not keep[-1]
            elif words[:1] == ("!endif",):
                keep.pop()
            elif keep[-1]:
                out.append(line)
        return "\n".join(out)

    def run_transaction(self, name, failures=(), values=None, registry=None, read_errors=None,
                        full_trace=False, state=None, source=None):
        source = wkn6_source() if source is None else source
        if "Function " + name + "\n" in source:
            text = source.split("Function " + name + "\n", 1)[1].split("FunctionEnd", 1)[0]
        else:
            prefix, base = name.split(".", 1) if "." in name else ("", name)
            text = source.split("Function ${prefix}" + base + "\n", 1)[1].split("FunctionEnd", 1)[0]
            text = text.replace("${prefix}", prefix + "." if prefix else "")
        if "!macro Wkn6RejectOwnSignal " in source:
            text = self.expand(source, text, ("Wkn6RejectOwnSignal", "Wkn6VendorReference"))
        text = self.select(text)
        code = []
        for line in cn.nsis_lines(text):
            if line[0].startswith(";"):
                continue
            # A trailing comment is not an operand.
            for at, word in enumerate(line):
                if word.startswith(";"):
                    line = line[:at]
                    break
            code.append(line)
        labels = {item[0][:-1]: i + 1 for i, item in enumerate(code) if item[0].endswith(":")}
        vars_ = {"$Wkn6Available": "1", "$Wkn6Value": "", "$Wkn6LevelTouched": "",
                 "$Wkn6Target": "xp", "$Wkn6LoaderId": "WDFLDR-id", "$Wkn6CoreId": "WDFCORE-id",
                 "$Wkn6Run": "", "$Ndis620Written": ""}
        vars_.update(values or {})
        records = {
            "UninstallString": "${WKN6_UNINSTALL_COMMAND}",
            "UninstallerId": "owned-id",
            ("${WKN6_KMDF_LIBRARY}", "Type"): "1",
            ("${WKN6_KMDF_LIBRARY}", "Start"): "3",
            ("${WKN6_KMDF_LIBRARY}", "ImagePath"): r"System32\Drivers\WDF01000.SYS",
        }
        records.update(registry or {})
        read_errors = read_errors or {}
        trace = []
        stack = []
        service_states = iter(vars_.get("service states", ()))
        enum_values = iter(vars_.get("Enum values", ("Count", "NextInstance")))
        enum_name = ""
        error = False
        image_path = vars_.get("ImagePath", "")
        other_path = vars_.get("other ImagePath", "")
        expanded_path = vars_.get("expanded ImagePath", other_path)
        pc = 0

        def value(arg):
            if arg.startswith("$1\\KMDF"):
                return vars_["$1"] + arg[2:]
            if arg == "$Wkn6Orphan.sys":
                return vars_["$Wkn6Orphan"] + ".sys"
            if arg in ("S:$XpNativeId", "P:$XpNativeId", "I:$XpNativeId"):
                return arg[:2] + vars_["$XpNativeId"]
            if arg == "${NSIS_MAX_STRLEN}":
                return "1024"
            if arg == r"${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader":
                return "${NDIS620_FINAL_DIR}\\" + vars_["$Wkn6OrphanLoader"]
            if name == "un.Wkn6CheckServicePath":
                if arg == "$6$R0":
                    return vars_["$6"] + vars_["$R0"]
                if arg == r"$WINDIR\$7":
                    return vars_["$WINDIR"] + "\\" + vars_["$7"]
            return vars_.get(arg, arg)

        def branch(target):
            if target == "0":
                return pc
            if target[0] in "+-":
                return pc + int(target) - 1
            return labels[target]

        def end_if(stop_at_else):
            depth = 0
            for index in range(pc, len(code)):
                instruction = code[index][0]
                if instruction == "${if}":
                    depth += 1
                elif instruction == "${endif}":
                    if depth == 0:
                        return index + 1
                    depth -= 1
                elif instruction == "${else}" and depth == 0 and stop_at_else:
                    return index + 1
            self.fail("unterminated LogicLib block")

        def finish(result):
            if state is not None:
                state.update(vars_)
            return trace, result

        while pc < len(code):
            op, *args = code[pc]
            pc += 1
            if op.endswith(":") or op in ("messagebox", "${endif}", "deleteregkey"):
                continue
            if op == "${else}":
                pc = end_if(False)
                continue
            if op == "call":
                step = args[0]
                hidden = ("Wkn6Enter", "Wkn6Leave", "Wkn6Platform", "Wkn6MemoryWarn", "Wkn6CheckX86KmdfRoute")
                if full_trace or step.rsplit(".", 1)[-1] not in hidden:
                    trace.append(step)
                error = step in failures
                if step in ("Wkn6RemovalLog", "un.Wkn6RemovalLog"):
                    self.assertTrue(stack.pop())
                if step == "Ndis620Identity":
                    key = "WDFLDR" if vars_["$R0"].endswith("WDFLDR.SYS") else "WDFCORE"
                    vars_["$R1"] = "" if key in failures else key + "-id"
                if step == "un.Ndis620Settle":
                    vars_["$Ndis620State"] = "?" if error else "2"
                if step == "un.Ndis620IdForm":
                    vars_["$R0"] = "0" if error else "1"
                if step == "un.Ndis620Identity":
                    identity = "parked identity" if vars_["$R0"] == "${NDIS620_AWAY}" else "uninstaller"
                    vars_["$R1"] = "" if error else vars_.get(identity, "owned-id")
                if step == "Ndis620Absent":
                    vars_["$R1"] = vars_.get("uninstaller absent", "0")
                if step == "Ndis620Take":
                    vars_["$Ndis620Taken"] = vars_.get("take result", "gone")
                if step == "un.Ndis620Absent":
                    absent = vars_.get("public carrier absent") if vars_["$R0"] == "${NDIS620_FINAL}" else None
                    vars_["$R1"] = absent or ("1" if vars_.get("uninstaller") == "" else "0")
                if step == "un.Ndis620Take":
                    vars_["$Ndis620Taken"] = "?" if error else vars_.get("take result", "gone")
                if step == "un.Ndis620Remove":
                    vars_["$Ndis620Taken"] = vars_.get("carrier removal result", "?")
                if step == "un.Wkn6CleanOrphans":
                    vars_["$Wkn6Reboot"] = vars_.get("SCM pending", "0")
                if step == "un.Wkn6FinishDeferredCarrier" and not error:
                    vars_["$Wkn6Deferred"] = vars_.get("carrier pending", "0")
                if step in ("Wkn6CarrierQueued", "un.Wkn6CarrierQueued"):
                    vars_["$QueuedHit"] = vars_.get("carrier queue", "0")
                if step == "un.Ndis620HeldId":
                    stack.pop()
                    stack.append(vars_.get("held identity", "?"))
                if step == "un.Wkn6StopOrphan":
                    vars_["$Wkn6OrphanPending"] = vars_.get("stop pending", "0")
                if step == "Wkn6WriteLevel":
                    vars_["$Wkn6LevelTouched"] = vars_.get("write_touched", "0")
                if step == "un.KmdfSha256":
                    self.assertEqual(stack.pop(), "17")
                    stack.append(vars_["digest"])
                if step == "un.Wkn6VendorReferences" and name == "un.Wkn6CleanVendor":
                    vars_["$0"] = vars_.get("references", "clear")
                if step == "un.Wkn6ImageIdentity":
                    vars_["$R1"] = vars_.get(("image identity", vars_["$R0"]), "")
                if step in ("un.Wkn6LoaderLeaf", "un.Wkn6ScanServices", "un.Wkn6CheckServicePath") or (
                        step == "un.Wkn6CheckServiceInstances" and name == "un.Wkn6ScanServices") or (
                        step == "un.Wkn6VendorReferences" and name == "un.Wkn6CleanLoader"):
                    nested_trace, result = self.run_transaction(
                        step, failures, vars_, records, read_errors, full_trace, state=vars_)
                    trace.extend(nested_trace)
                    error = bool(result)
                # The x64 row's KMDF pair: answers by path, then by key.
                if step.rsplit(".", 1)[-1] in ("Ndis620Identity", "Ndis620Absent") \
                        and (step.rsplit(".", 1)[-1], vars_.get("$R0")) in vars_:
                    vars_["$R1"] = vars_[(step.rsplit(".", 1)[-1], vars_["$R0"])]
                if step.rsplit(".", 1)[-1] == "Wkn6RegState":
                    vars_["$R1"] = vars_.get(("regstate", vars_["$R0"], vars_["$R3"]), "1")
                if step == "XpNativeIdentity":
                    path = vars_["$R0"].replace("$XpNativeFile", vars_["$XpNativeFile"])
                    vars_["$R0"] = path
                    vars_["$R1"] = vars_.get(("identity", path), "")
                    vars_["$XpNativeFileId"] = vars_.get(("file id", path), "")
                if step == "XpNativeReadReceipt":
                    receipt = vars_["receipt"]
                    vars_["$XpNativeReceipt"] = receipt
                    pin, separator, file_id = receipt[2:].partition("|")
                    error = receipt != "0" and not separator
                    vars_["$XpNativeReceiptHash"] = pin
                    vars_["$XpNativeReceiptId"] = file_id
                if step in ("XpNativeMovedFile", "Wkn6CheckServiceInstances") and not error:
                    nested_trace, result = self.run_transaction(
                        step, failures, vars_, records, read_errors, full_trace, state=vars_, source=source)
                    trace.extend(nested_trace)
                    error = bool(result)
                if step == "XpNativeOpenService":
                    vars_["$XpNativeService"] = vars_.get("SCM handle", "0")
                    vars_["$XpNativeServiceDisplay"] = vars_.get("SCM display", "")
                if step == "XpNativeReadServiceTag":
                    vars_["$XpNativeServiceTag"] = vars_.get("receipt tag", "")
                if step == "Ndis620Take" and "native take" in vars_:
                    trace.append(("native take", vars_["$Ndis620TakeFile"], vars_["$Ndis620TakeId"],
                                  vars_["$XpNativeTakeFileId"]))
                if step == "AppendSetupLog":
                    trace.append("log: " + stack.pop())
                if step == "Wkn6RequireOwnKmdf" and error:
                    vars_["$Wkn6RemovalMessage"] = "own KMDF required"
            elif op == "system::alloc":
                stack.append("1")
            elif op == "system::free":
                continue
            elif op == "system::call" and name == "XpNativeDriverDirectory":
                command = args[0]
                if "GetFileAttributesA" in command:
                    which = "drivers directory" if "XP_KMDF_DRIVERS" in command else "system directory"
                    vars_["$0"] = str(vars_.get(which, 0x10))
                elif "GetVolumePathNameA" in command:
                    trace.append("volume query")
                    vars_["$0"] = "1"
                elif "GetVolumeInformationA" in command:
                    vars_.update({"$0": "1", "$2": str(vars_.get("volume flags", 0)),
                                  "$3": vars_.get("filesystem", "FAT32")})
                elif "GetNamedSecurityInfoA" in command:
                    vars_.update({"$0": "0", "$1": "1", "$2": "1", "$3": "1"})
                elif "IsWellKnownSid" in command:
                    vars_["$4"] = "1"
                elif "LocalFree" not in command:
                    self.fail("unexpected directory guard call: " + command)
            elif op == "system::call" and name == "Wkn6CheckFrameworkDependency":
                command = args[0]
                if "lstrcmpiW" in command:
                    service = vars_.get("service")
                    vars_["$0"] = "0" if '"' + service + '"' in command else "1"
                elif "RegOpenKeyExW" in command:
                    which = "Parameters Wdf" if "Parameters" in command else "Wdf"
                    trace.append(which)
                    vars_["$0"] = vars_.get(which, "2")
                elif "RegCloseKey" in command:
                    trace.append("close dependency key")
                else:
                    self.fail("unexpected dependency guard call: " + command)
            elif op == "system::call" and name == "XpNativeProviderOwnedOrAbsent":
                command = args[0]
                if "OpenServiceA" in command:
                    vars_["$0"] = vars_.get("SCM dependents handle", "9")
                elif "EnumDependentServicesA" in command:
                    vars_.update({"$1": vars_.get("SCM dependents status", "1"),
                                  "$3": vars_.get("SCM dependents count", "0")})
                elif "CloseServiceHandle" not in command:
                    self.fail("unexpected SCM dependency call: " + command)
            elif op == "system::call" and name == "XpNativeServiceConfig":
                if "QueryServiceConfigA" in args[0]:
                    vars_["$0"] = vars_.get("SCM status", "1")
                elif args[0].startswith("*$8("):
                    vars_.update({"$2": vars_.get("SCM Type", "1"), "$3": vars_.get("SCM Start", "3"),
                                  "$4": vars_.get("SCM ErrorControl", "1"), "$6": "0", "$7": "0"})
                elif "lstrcpynA(t .R5" in args[0]:
                    vars_["$R5"] = "Existing display name"
                elif "lstrcpynA(t .r0" in args[0]:
                    vars_["$0"] = vars_.get("SCM ImagePath", "${XP_KMDF_PATH}")
                else:
                    self.fail("unexpected native service configuration call: " + args[0])
            elif op == "system::call" and name == "un.Wkn6ScanServices":
                command = args[0].split("(", 1)[0]
                if command == "advapi32::RegOpenKeyExW":
                    vars_["$0"] = "0"
                    vars_["$R6" if "0x80000002" in args[0] else "$R9"] = "1"
                elif command == "advapi32::RegEnumKeyExW":
                    vars_["$0"] = "0" if vars_["$9"] == "0" else "259"
                elif command == "advapi32::RegQueryValueExW":
                    if 'w "Type"' in args[0]:
                        vars_.update({"$0": "0", "$1": "4", "$2": "1", "$3": "4"})
                    else:
                        vars_.update({"$0": "0", "$1": "1", "$2": str(2 * (len(image_path) + 1))})
                elif command == "*$1":
                    vars_["$0"] = "0"
                elif command == "kernel32::lstrlenW":
                    vars_["$0"] = str(len(image_path))
                elif command == "kernel32::WideCharToMultiByte":
                    vars_.update({"$0": str(len(image_path) + 1), "$1": "0", "$6": image_path})
                elif command != "advapi32::RegCloseKey":
                    self.fail("unexpected service scan call: " + command)
            elif op == "system::call" and name == "un.Wkn6CheckServicePath":
                self.assertTrue(args[0].startswith("kernel32::ExpandEnvironmentStringsA("))
                vars_["$7"] = vars_["$6"]
                vars_["$0"] = str(len(vars_["$7"]) + 1)
            elif op == "system::call" and name == "un.Wkn6VendorReferences":
                command = args[0].split("(", 1)[0]
                if command == "kernel32::GetShortPathNameW":
                    self.assertIn(r'${NDIS620_FINAL_DIR}\$Wkn6ReferenceLeaf', args[0])
                    vars_["$4"] = str(len(vars_["$Wkn6ReferenceLeaf"]))
                elif command == "shlwapi::PathFindFileNameW":
                    vars_["$5"] = "1"
                elif command == "advapi32::RegOpenKeyExW":
                    vars_["$0"] = "0"
                    vars_["$6" if "0x80000002" in args[0] else "$7"] = "1"
                elif command == "advapi32::RegEnumKeyExW":
                    vars_["$0"] = "259" if vars_["$R4"] == "2" else "0"
                elif command == "kernel32::lstrcmpiW":
                    vars_["$0"] = "0" if vars_["$R4"] == "1" else "1"
                elif command == "advapi32::RegQueryValueExW":
                    self.assertIn('w "ImagePath"', args[0])
                    self.assertEqual(vars_["$R4"], "2")
                    vars_.update({"$0": "0" if other_path else "2", "$1": "1",
                                  "$2": str(2 * (len(other_path) + 1))})
                elif command == "*$3":
                    vars_["$4"] = "0"
                elif command == "kernel32::lstrlenW":
                    vars_["$4"] = str(len(other_path))
                elif command == "shlwapi::StrStrIW":
                    path = other_path if "(p r9," in args[0] else expanded_path
                    leaf = vars_["$Wkn6ReferenceLeaf"] if 'w "$Wkn6ReferenceLeaf"' in args[0] \
                        else vars_.get("short leaf", vars_["$Wkn6ReferenceLeaf"])
                    vars_["$4"] = "1" if leaf.lower() in path.lower() else "0"
                elif command == "kernel32::ExpandEnvironmentStringsW":
                    vars_["$4"] = str(len(expanded_path) + 1)
                elif command != "advapi32::RegCloseKey":
                    self.fail("unexpected service reference call: " + command)
            elif op == "system::call" and name in ("Wkn6CheckServiceInstances", "un.Wkn6CheckServiceInstances"):
                command = args[0].split("(", 1)[0]
                if command == "advapi32::RegOpenKeyExW":
                    vars_["$0"] = vars_.get("Enum open", "0")
                elif command == "advapi32::RegQueryValueExW":
                    vars_.update({"$0": vars_.get("Count status", "0"),
                                  "$1": vars_.get("Count type", "4"),
                                  "$2": vars_.get("Count value", "0"),
                                  "$3": "4"})
                elif command == "advapi32::RegEnumValueW":
                    enum_name = next(enum_values, None)
                    vars_["$0"] = vars_.get("Enum error", "259" if enum_name is None else "0")
                    vars_["$1"] = vars_.get("instance type", "1")
                    vars_["$3"] = "8"
                elif command == "kernel32::lstrcmpiW":
                    vars_["$0"] = "0" if f'w "{enum_name}"' in args[0] else "1"
                elif command == "*$0":
                    vars_["$0"] = vars_.get("instance terminator", "0")
                elif command == "kernel32::lstrlenW":
                    vars_["$0"] = "3"
                elif command == "cfgmgr32::CM_Locate_DevNodeW":
                    trace.append("locate instance")
                    vars_["$0"] = vars_.get("locate instance result", "13")
                elif command != "advapi32::RegCloseKey":
                    self.fail("unexpected Enum system call: " + command)
            elif op == "system::call" and name == "un.Wkn6CleanOrphan":
                command = args[0].split("(", 1)[0]
                trace.append(command)
                if command == "kernel32::WideCharToMultiByte":
                    vars_.update({"$0": "58", "$1": "0", "$6": self.r8_service})
                elif command == "advapi32::OpenSCManagerW":
                    vars_["$R2"] = "1"
                    stack.append("0")
                elif command == "advapi32::OpenServiceW":
                    status = vars_.get("SCM open error", "0")
                    vars_["$R3"] = "2" if status == "0" else "0"
                    stack.append(status)
                elif command == "advapi32::DeleteService":
                    status = vars_.get("SCM delete error", "0")
                    vars_["$0"] = "1" if status == "0" else "0"
                    stack.append(status)
                elif command == "advapi32::RegOpenKeyExW":
                    vars_["$0"] = vars_.get("SCM key status", "2")
                elif command not in ("advapi32::CloseServiceHandle", "advapi32::RegCloseKey"):
                    self.fail("unexpected SCM cleanup call: " + command)
            elif op == "system::call" and name == "un.Wkn6QueueCarrier":
                command = args[0].split("(", 1)[0]
                if command == "kernel32::CreateFileW":
                    vars_["$R2"] = vars_.get("open carrier handle", "17")
                elif command in ("kernel32::GetFileType", "kernel32::GetFileInformationByHandle"):
                    vars_["$0"] = "1"
                elif command == "*$3":
                    vars_["$1"] = vars_.get("file attributes", "0")
                elif command == "kernel32::MoveFileExW":
                    trace.append(command)
                    status = vars_.get("queue error", "0")
                    vars_["$0"] = "1" if status == "0" else "0"
                    stack.append(status)
                elif command == "kernel32::CloseHandle":
                    self.assertEqual(vars_["$R2"], "17")
                else:
                    self.fail("unexpected deferred carrier call: " + command)
            elif op == "system::call" and name == "un.Wkn6StopOrphan":
                command = args[0].split("(", 1)[0]
                trace.append(command)
                if command == "advapi32::QueryServiceStatus":
                    service_state = next(service_states, "4")
                    vars_["$0"] = "0" if service_state == "error" else "1"
                    vars_["scm state"] = service_state
                    stack.append("5" if service_state == "error" else "0")
                elif command == "*$6":
                    vars_["$1"] = vars_["scm state"]
                elif command == "advapi32::OpenServiceW":
                    status = vars_.get("open stop error", "0")
                    vars_["$7"] = "20" if status == "0" else "0"
                    stack.append(status)
                elif command == "advapi32::ControlService":
                    self.assertEqual(vars_["$7"], "20")
                    status = vars_.get("stop error", "0")
                    vars_["$0"] = "1" if status == "0" else "0"
                    stack.append(status)
                elif command == "advapi32::CloseServiceHandle":
                    self.assertEqual(vars_["$7"], "20")
                else:
                    self.fail("unexpected orphan stop call: " + args[0])
            elif op == "sleep" and name == "un.Wkn6StopOrphan":
                trace.append("poll delay")
            elif op == "system::call" and name in ("un.Wkn6CleanVendor", "un.Wkn6CleanLoader"):
                command = args[0].split("(", 1)[0]
                if command == "kernel32::CreateFileW":
                    status = vars_.get("open_status", "0")
                    vars_["$0"] = "17" if status == "0" else "-1"
                    stack.append(status)
                elif command == "kernel32::GetFileType":
                    vars_["$0"] = "1"
                elif command == "kernel32::GetFileInformationByHandle":
                    vars_["$0"] = "1"
                elif command == "*$3":
                    vars_["$1"] = vars_.get("file_attributes", "0")
                elif command == "ntdll::NtSetInformationFile":
                    self.assertEqual(vars_["$R2"], "17")
                    trace.append("delete loader handle" if name == "un.Wkn6CleanLoader" else "delete vendor handle")
                    vars_["$0"] = vars_.get("delete_status", "0")
                elif command == "kernel32::CloseHandle":
                    self.assertEqual(vars_["$R2"], "17")
                    if ".r0" in args[0]:
                        vars_["$0"] = "1"
                elif command == "kernel32::GetFileAttributesW":
                    status = vars_.get("after_delete", "2")
                    vars_["$0"] = "-1" if status != "0" else "32"
                    stack.append(status)
                else:
                    self.fail("unexpected vendor cleanup system call: " + args[0])
            elif op == "system::call" and name == "un.Wkn6CleanEvent":
                command = args[0]
                if "RegOpenKeyExW" in command:
                    step = "open event parent" if "0x80000002" in command else "open event source"
                elif "RegQueryInfoKeyW" in command:
                    step = "query event source"
                    vars_.update({"$1": "0", "$6": vars_.get("event_values", "1")})
                elif "RegQueryValueExW" in command:
                    step = "read types" if "TypesSupported" in command else "read message"
                elif "RegFlushKey" in command:
                    step = "flush event parent"
                elif "RegCloseKey" in command:
                    trace.append("close parent" if "p R1" in command else "close source")
                    continue
                else:
                    self.fail("unexpected event cleanup system call: " + command)
                trace.append(step)
                vars_["$0"] = vars_.get(step, "0")
            elif op == "iferrors":
                jump = args[0] if error else "0"
                error = False
                if jump != "0":
                    pc = labels[jump]
            elif op in ("strcmp", "strcmps"):
                jumps = (args[2:] + ["0", "0"])[:2]
                left, right = value(args[0]), value(args[1])
                if op == "strcmp":
                    left, right = left.casefold(), right.casefold()
                jump = jumps[0] if left == right else jumps[1]
                pc = branch(jump)
            elif op in ("intcmp", "intcmpu"):
                left, right = (int(value(arg), 0) for arg in args[:2])
                if op == "intcmpu":
                    left, right = left & 0xffffffff, right & 0xffffffff
                equal, less, greater = (args[2:] + ["0", "0"])[:3]
                pc = branch(equal if left == right else less if left < right else greater)
            elif op == "goto":
                pc = labels[args[0]]
            elif op == "${if}":
                def holds(test):
                    self.assertIn(test[1], ("==", "!="))
                    return (value(test[0]) == value(test[2])) == (test[1] == "==")
                truth = holds(args)
                while pc < len(code) and code[pc][0] in ("${orif}", "${andif}"):
                    joiner, *test = code[pc]
                    pc += 1
                    truth = (truth or holds(test)) if joiner == "${orif}" else (truth and holds(test))
                if not truth:
                    pc = end_if(True)
            elif op == "push":
                stack.append(value(args[0]))
            elif op == "pop":
                vars_[args[0]] = stack.pop()
            elif op == "intop":
                left = int(value(args[1]), 0)
                right = int(value(args[3]), 0)
                if args[2] == "*":
                    result = left * right
                elif args[2] == "-":
                    result = left - right
                elif args[2] == "&":
                    result = left & right
                else:
                    self.assertEqual(args[2], "+")
                    result = left + right
                vars_[args[0]] = str(result)
            elif op == "strlen":
                vars_[args[0]] = str(len(value(args[1])))
            elif op == "strcpy":
                data = value(args[1])
                if len(args) > 2:
                    offset = int(value(args[3])) if len(args) > 3 else 0
                    length = int(value(args[2])) if args[2] else len(data)
                    if offset < 0:
                        offset = max(0, len(data) + offset)
                    end = offset + length if length >= 0 else len(data) + length
                    data = data[offset:end]
                vars_[args[0]] = data
            elif op == "clearerrors":
                error = False
            elif op == "seterrors":
                error = True
            elif op == "setregview":
                trace.append("registry view " + args[0])
            elif op in ("readregstr", "readregdword"):
                key = (args[2], args[3])
                data = records.get(key)
                trace.append(args[3])
                error = data is None or args[3] in read_errors
                vars_[args[0]] = "" if error else data
            elif op == "writeregdword":
                step = args[2]
                trace.append(step)
                error = step in failures
            elif op.lower() == "!insertmacro" and args[0] == "Ndis620FlushRecord":
                trace.append("flush Desktop record")
                error = "flush Desktop record" in failures
            elif op.lower() == "!insertmacro" and args[0] == "Wkn6Flush":
                step = "flush " + args[1]
                trace.append(step)
                if step in failures:
                    pc = labels[args[2]]
            elif op.lower() == "!insertmacro" and args[0] == "Ndis620ReadValue":
                mark = args[4]
                trace.append(mark)
                key = (args[3], mark) if args[3].startswith(("${WKN6_KMDF_", "${XP_KMDF_")) else mark
                data = None if mark in failures else records.get(key)
                status = read_errors.get(mark, "2" if data is None else "0")
                vars_["$2"] = status
                vars_["$7"] = "registry scratch"
                vars_[args[2]] = data if status == "0" else ""
                error = False
                if status not in ("0", "2"):
                    pc = labels[args[5]]
            elif op.lower() == "!insertmacro" and args[0] == "DeleteKitValue":
                step = "delete " + value(args[2])
                trace.append(step)
                if step in failures:
                    pc = labels[args[3]]
            elif op == "delete":
                trace.append("remove " + value(args[0]))
                vars_[("Ndis620Absent", value(args[0]))] = "1"
            elif op == "writeregstr":
                trace.append(args[2])
                error = args[2] in failures
            elif op == "seterrorlevel":
                vars_["exit"] = int(args[0])
            elif op == "abort":
                return finish(vars_["exit"])
            elif op == "return":
                return finish(vars_.get("exit", int(error)))
            else:
                self.fail("unexpected instruction in " + name + ": " + op)
        return finish(int(error))

    def test_native_member_conflict_and_owned_cleanup(self):
        source = (Path(cn.HERE) / "setup_xp_native_kmdf.nsh").read_text(encoding="ascii")
        path = r"C:\WINDOWS\System32\Drivers\WDFLDR.SYS"
        pin = "321:" + "A" * 64
        file_id = "9:0:45"
        for receipt, existing, actual_id, expected in (
                ("0", "", "", 0), ("0", pin, file_id, 0), ("0", "different", file_id, 1),
                ("0", "?", "", 1), ("I:" + pin + "|" + file_id, pin, file_id, 0),
                ("I:" + pin + "|" + file_id, pin, "9:0:46", 1), ("I:" + pin, pin, file_id, 1)):
            with self.subTest(receipt=receipt, existing=existing, actual_id=actual_id):
                values = {"receipt": receipt, "$XpNativeFile": path, "$XpNativeId": pin,
                          ("identity", path): existing, ("file id", path): actual_id}
                _, result = self.run_transaction("XpNativeCheckFile", values=values, source=source)
                self.assertEqual(result, expected)

        for receipt, actual_id, stage, stage_id, taken, result in (
                ("0", file_id, "", "", [], 0),
                ("I:" + pin, file_id, "", "", [], 1),
                ("I:" + pin + "|" + file_id, "9:0:46", "", "", [], 0),
                ("I:" + pin + "|" + file_id, file_id, "", "", [(path, pin, file_id)], 0),
                ("P:" + pin + "|" + file_id, "", pin, file_id, [(path + ".WKN", pin, file_id)], 0),
                ("S:" + pin + "|" + file_id, "", "partial", file_id, [(path + ".WKN", "", file_id)], 0),
                ("S:" + pin + "|" + file_id, "", "partial", "9:0:46", [], 0)):
            with self.subTest(receipt=receipt, actual_id=actual_id, stage=stage, stage_id=stage_id):
                values = {"receipt": receipt, "$XpNativeFile": path, "$XpNativeRecord": "Ndis620KmdfLoader",
                          ("identity", path): pin, ("file id", path): actual_id,
                          ("identity", path + ".WKN"): stage, ("file id", path + ".WKN"): stage_id,
                          "native take": True}
                trace, actual = self.run_transaction("XpNativeTakeFile", values=values, source=source)
                self.assertEqual(actual, result)
                self.assertEqual([entry[1:] for entry in trace if isinstance(entry, tuple)], taken)

    def test_native_pending_move_recovers_fat_index_and_keeps_replacements(self):
        source = cn.installer_scripts()["setup_xp_native_kmdf.nsh"]
        path = r"C:\WINDOWS\System32\Drivers\WDFLDR.SYS"
        pin = "321:" + "A" * 64
        for fat, journal, digest, take, check, expected_id, cleanup in (
                ("1", "P", pin, "gone", 0, "9:0:46", 0),
                ("1", "P", "different", "gone", 1, "", 0),
                ("0", "P", pin, "gone", 1, "", 0),
                ("1", "I", pin, "gone", 1, "", 0),
                ("1", "P", pin, "none", 0, "9:0:46", 0),
                ("1", "P", pin, "?", 0, "9:0:46", 1)):
            with self.subTest(fat=fat, journal=journal, digest=digest, take=take):
                values = {"receipt": journal + ":" + pin + "|9:0:45",
                          "$XpNativeFile": path, "$XpNativeId": pin,
                          "$XpNativeRecord": "Ndis620KmdfLoader", "$XpNativeFat": fat,
                          ("identity", path): digest, ("file id", path): "9:0:46",
                          "take result": take, "native take": True}
                _, result = self.run_transaction("XpNativeCheckFile", values=values, source=source)
                self.assertEqual(result, check)
                trace, result = self.run_transaction("XpNativeTakeFile", values=values, source=source)
                self.assertEqual(result, cleanup)
                actions = [entry for entry in trace if isinstance(entry, tuple)]
                self.assertEqual(actions, [("native take", path, pin, expected_id)] if expected_id else [])
                self.assertEqual("delete Ndis620KmdfLoader" in trace, not cleanup)
                if not expected_id or take == "none":
                    self.assertIn("AppendSetupLog", trace)

    def test_native_directory_checks_numerical_attributes(self):
        source = cn.installer_scripts()["setup_xp_native_kmdf.nsh"]
        for system, drivers, expected in ((0x10, 0x10, 0), (0x410, 0x10, 1),
                                           (0x10, 0x410, 1), (0x10, 0x20, 1), (-1, 0x10, 1)):
            with self.subTest(system=system, drivers=drivers):
                trace, result = self.run_transaction(
                    "XpNativeDriverDirectory", source=source,
                    values={"system directory": system, "drivers directory": drivers})
                self.assertEqual(result, expected)
                self.assertEqual(trace, [] if expected else ["volume query"])
        for fs, flags, is_fat in (("FAT", 0, "1"), ("FAT32", 0, "1"), ("NTFS", 8, "0")):
            state = {}
            with self.subTest(fs=fs):
                _, result = self.run_transaction("XpNativeDriverDirectory", source=source, state=state,
                                                 values={"filesystem": fs, "volume flags": flags})
                self.assertEqual(result, 0)
                self.assertEqual(state["$XpNativeFat"], is_fat)
        mutant = source.replace("IntCmp $0 0x10 0 invalid invalid", "StrCmp $0 0x10 0 invalid", 1)
        _, result = self.run_transaction("XpNativeDriverDirectory", source=mutant)
        self.assertEqual(result, 1)

    def test_native_dependency_and_foreign_provider_keep_framework(self):
        scripts = cn.installer_scripts()
        guard = scripts["setup_wkn6_guard.nsh"].replace("${clean}", "0")
        for service, wdf, parameters, enum, cm, failures, result in (
                ("foreign", "2", "2", (), "13", (), 0),
                ("foreign", "0", "2", ("Count", "NextInstance"), "13", (), 0),
                ("foreign", "2", "0", ("Count", "0"), "13", (), 0),
                ("foreign", "0", "2", ("0",), "0", (), 1),
                ("foreign", "0", "2", ("0",), "5", (), 1),
                ("foreign", "0", "2", (), "13", ("Wkn6FrameworkServiceStopped",), 1),
                ("foreign", "5", "2", (), "13", (), 1),
                ("foreign", "2", "5", (), "13", (), 1),
                ("WKN6", "0", "0", (), "0", (), 0),
                ("WkWdf01000", "0", "0", (), "0", (), 0)):
            with self.subTest(service=service, wdf=wdf, parameters=parameters, enum=enum, cm=cm):
                trace, actual = self.run_transaction("Wkn6CheckFrameworkDependency", source=guard,
                    failures=failures, values={"service": service, "Wdf": wdf, "Parameters Wdf": parameters,
                                               "Enum values": enum, "locate instance result": cm})
                self.assertEqual(actual, result)
                self.assertEqual("locate instance" in trace, "0" in enum)
        for handle, display, tag, errors, result in (
                ("0", "", "", (), 0), ("7", "owned", "owned", (), 0),
                ("7", "foreign", "owned", (), 1), ("7", "foreign", "", (), 1),
                ("0", "", "", ("XpNativeOpenService",), 1)):
            with self.subTest(handle=handle, display=display, tag=tag, errors=errors):
                trace, actual = self.run_transaction("XpNativeProviderOwnedOrAbsent", failures=errors,
                    source=scripts["setup_xp_native_kmdf.nsh"],
                    values={"SCM handle": handle, "SCM display": display, "receipt tag": tag})
                self.assertEqual(actual, result)
                self.assertEqual(trace[-1], "XpNativeCloseService")
        for state in ({"SCM dependents handle": "0"}, {"SCM dependents status": "0"},
                      {"SCM dependents count": "1"}):
            with self.subTest(state=state):
                _, actual = self.run_transaction("XpNativeProviderOwnedOrAbsent",
                    source=scripts["setup_xp_native_kmdf.nsh"],
                    values={"SCM handle": "7", "SCM display": "owned", "receipt tag": "owned", **state})
                self.assertEqual(actual, 1)

    def test_native_service_accepts_only_matching_live_and_registry_config(self):
        source = (Path(cn.HERE) / "setup_xp_native_kmdf.nsh").read_text(encoding="ascii")
        service = "${XP_KMDF_KEY}"
        exact = {(service, "Type"): "1", (service, "Start"): "3",
                 (service, "ErrorControl"): "1", (service, "ImagePath"): "${XP_KMDF_PATH}"}
        for values, record, result in (
                ({}, exact, 0),
                ({"SCM ErrorControl": "0"}, exact, 1),
                ({"SCM Start": "2"}, exact, 1),
                ({"SCM ImagePath": "other.sys"}, exact, 1),
                ({"SCM status": "0"}, exact, 1),
                ({}, {**exact, (service, "Start"): "2"}, 1),
                ({}, {**exact, (service, "ImagePath"): "other.sys"}, 1)):
            with self.subTest(scm=values, registry=record):
                trace, actual = self.run_transaction("XpNativeServiceConfig", values=values,
                                                     registry=record, source=source)
                self.assertEqual(actual, result)
                self.assertTrue(set(trace) <= {"Type", "Start", "ErrorControl", "ImagePath"})

    def test_install_leaves_once_after_all_rollback_or_on_enter_failure(self):
        for failure, rollback in (
                ((), []),
                (("Wkn6Lock",), []),
                (("Wkn6Enter",), []),
                (("WDFLDR",), []),
                (("Ndis620PreflightPaths",), []),
                (("Wkn6PrepareUninstaller",), ["Wkn6UndoRegistration"]),
                (("Ndis620Apply",), ["Ndis620Undo", "Wkn6UndoRegistration"]),
                (("Ndis620Apply", "Ndis620Undo"), ["Ndis620Undo"]),
                (("Wkn6WriteLevel",), ["Wkn6UndoLevel", "Ndis620Undo", "Wkn6UndoRegistration"])):
            with self.subTest(failure=failure):
                trace, result = self.run_transaction(
                    "Wkn6Install", failure, values={"write_touched": "1"}, full_trace=True)
                self.assertEqual(result, 2 if failure else 0)
                self.assertEqual(trace.count("Wkn6Leave"), 1)
                if failure != ("Wkn6Lock",):
                    self.assertLess(trace.index("Wkn6Enter"), trace.index("Wkn6Leave"))
                self.assertEqual([step for step in trace if "Undo" in step], rollback)
                for step in rollback:
                    self.assertLess(trace.index(step), trace.index("Wkn6Leave"))
                if failure == ("Wkn6Enter",):
                    self.assertNotIn("Wkn6PrepareUninstaller", trace)

    X64 = {"$Wkn6Target": "x64"}

    def in_order(self, text, *parts):
        at = 0
        for part in parts:
            found = text.find(part, at)
            self.assertGreaterEqual(found, 0, part)
            at = found + len(part)

    def test_x64_requires_published_own_kmdf(self):
        root = r"\??\C:\WINWDM"
        control = "${WKN6_OWN_CONTROL}"
        owner = r"${WKN6_SERVICES}\WkWdfH"
        boot = r"${WKN6_SERVICES}\WkWdfBoot"
        records = {
            ("${KIT}", "KmdfOwnSetup"): "installed",
            (control, "KitRoot"): root,
            (control, "Route"): "own",
            (control, "ActiveBuild"): "amd64-19",
            (owner, "Type"): "1",
            (owner, "Start"): "3",
            (owner, "ImagePath"): root + r"\KMDF\amd64\WKWDFH.SYS",
            (boot, "Type"): "1",
            (boot, "Start"): "0",
            (boot, "Group"): "Boot Bus Extender",
            (boot, "ImagePath"): r"System32\Drivers\WKWDFB.SYS",
        }
        prepared = ("regstate", "${WKN6_OWN_JOURNAL}", "Prepared")
        removal = ("regstate", "${WKN6_OWN_JOURNAL}", "BootRemoval")
        values = {prepared: "0"}
        trace, result = self.run_transaction("Wkn6RequireOwnKmdf", values=values, registry=records)
        self.assertEqual(result, 0)
        self.in_order("\n".join(trace), "registry view 32", "KmdfOwnSetup", "Wkn6RegState",
                      "registry view 64", "Route", "KitRoot", "ActiveBuild", "ImagePath")
        for key in records:
            with self.subTest(missing=key):
                trace, result = self.run_transaction("Wkn6RequireOwnKmdf", values=values,
                                                     registry={**records, key: None})
                self.assertEqual(result, 1)
                self.assertEqual(trace.count("registry view 64"), 1)
        for key, bad in (((control, "Route"), "microsoft"), ((control, "Route"), "off"),
                         ((control, "ActiveBuild"), "x86-19"), ((owner, "Start"), "4"),
                         ((boot, "Start"), "4"), (("${KIT}", "KmdfOwnSetup"), "pending")):
            with self.subTest(key=key, bad=bad):
                _, result = self.run_transaction("Wkn6RequireOwnKmdf", values=values,
                                                 registry={**records, key: bad})
                self.assertEqual(result, 1)
        for state in ({}, {prepared: "?"}, {prepared: "0", removal: "0"},
                      {prepared: "0", removal: "?"}):
            with self.subTest(journal=state):
                trace, result = self.run_transaction("Wkn6RequireOwnKmdf", values=state, registry=records)
                self.assertEqual(result, 1)
                self.assertEqual(trace[-1], "registry view 64")

    def test_x64_refuses_a_pending_route_override(self):
        source = (Path(cn.HERE) / "setup_wkn6xp.nsh").read_text(encoding="ascii")
        probe = source.split("Function Wkn6RequireOwnKmdf\n", 1)[1].split("FunctionEnd", 1)[0]
        self.in_order(probe, 'StrCpy $R3 "PendingRoute"', "Call Wkn6RegState",
                      "StrCmp $R1 1 own_route_ready", "StrCmp $R1 0 0 own_missing",
                      '"PendingRoute"\n  StrCmp $0 "own" 0 own_missing')

    def test_x64_checks_own_kmdf_before_registration_and_placement(self):
        trace, result = self.run_transaction("Wkn6Install", values=self.X64, full_trace=True)
        self.assertEqual(result, 0)
        self.in_order("\n".join(trace), "Wkn6Enter", "Wkn6RequireOwnKmdf",
                      "Wkn6PrepareUninstaller", "Ndis620Apply", "Wkn6WriteLevel")
        self.assertNotIn("Ndis620Identity", trace)
        trace, result = self.run_transaction("Wkn6Install", ("Wkn6RequireOwnKmdf",),
                                             values=self.X64, full_trace=True)
        self.assertEqual(result, 2)
        self.assertEqual(trace[-3:], ["Wkn6RequireOwnKmdf", "Wkn6Leave", "Wkn6RemovalLog"])

    def test_x64_install_and_uninstall_leave_kmdf_to_desktop(self):
        trace, result = self.run_transaction("Wkn6Install", ("Ndis620Apply",), values=self.X64)
        self.assertEqual(result, 2)
        self.assertEqual([step for step in trace if "Undo" in step], ["Ndis620Undo", "Wkn6UndoRegistration"])
        trace, result = self.run_transaction("un.Wkn6Remove", values=self.X64)
        self.assertEqual(result, 0)
        self.in_order("\n".join(trace), "un.Ndis620Remove", "RemovalReady", "delete DisplayName")
        self.assertFalse(any("Kmdf" in step for step in trace))

    def test_registration_undo_removes_only_the_new_entry_and_owned_exe(self):
        new = {"$Wkn6NewRegistration": "1", "$Wkn6PublishedUninstaller": "1"}
        trace, result = self.run_transaction("Wkn6UndoRegistration", values=new)
        self.assertEqual(result, 0)
        self.assertEqual(trace, ["RemovalReady", "flush ${WKN6_ARP}", "Ndis620Absent", "Ndis620Take",
                                 "delete DesktopRun", "delete DisplayName", "delete UninstallString",
                                 "delete UninstallerId",
                                 "flush ${WKN6_ARP}", "delete RemovalReady"])
        trace, result = self.run_transaction("Wkn6UndoRegistration", values={**new, "take result": "none"})
        self.assertEqual(result, 1)
        self.assertNotIn("delete UninstallString", trace)
        self.assertEqual(self.run_transaction("Wkn6UndoRegistration",
                                              values={**new, "$Wkn6NewRegistration": "0"}), ([], 0))

    def test_install_refuses_a_pending_or_unreadable_private_rename(self):
        for hit in ("1", "2"):
            with self.subTest(hit=hit):
                trace, result = self.run_transaction("Wkn6Install", values={"carrier queue": hit})
                self.assertEqual(result, 2)
                self.assertEqual(trace[-2:], ["Wkn6CarrierQueued", "Wkn6RemovalLog"])
                self.assertNotIn("Wkn6PrepareUninstaller", trace)

    def test_missing_x86_identity_refuses_before_checking_or_placing_files(self):
        trace, result = self.run_transaction("Wkn6Install", values={"$Wkn6LoaderId": ""})
        self.assertEqual(result, 2)
        self.assertEqual(trace, ["Wkn6Lock", "Wkn6Target", "Wkn6RemovalLog"])

    def test_install_refusals_precede_placement(self):
        for failure in ("Wkn6Lock", "WDFLDR", "WDFCORE", "Ndis620PreflightPaths",
                        "Wkn6ReadLevel", "Wkn6PrepareUninstaller"):
            with self.subTest(failure=failure):
                trace, result = self.run_transaction("Wkn6Install", [failure])
                self.assertEqual(result, 2)
                self.assertEqual(trace[-1], "Wkn6RemovalLog")
                self.assertNotIn("Ndis620Apply", trace)
                self.assertNotIn("Wkn6WriteLevel", trace)

    def test_install_requires_registered_own_kmdf(self):
        library = "${WKN6_KMDF_LIBRARY}"
        mapping = ("${WKN6_KMDF_VERSION}", "Service")
        for registry, read_errors in (
                ({(library, "Type"): None, (library, "Start"): None,
                  (library, "ImagePath"): None}, {}),
                ({(library, "Type"): "2"}, {}),
                ({(library, "Start"): None}, {}),
                ({(library, "Start"): "4"}, {}),
                ({(library, "Start"): "-1"}, {}),
                ({(library, "ImagePath"): None}, {}),
                ({(library, "ImagePath"): r"System32\Drivers\other.sys"}, {}),
                ({}, {"ImagePath": "5"}),
                ({mapping: "Wdf01000"}, {}),
                ({mapping: ""}, {}),
                ({mapping: "WkWdf01000"}, {"Service": "13"}),
                ({}, {"Service": "5"})):
            with self.subTest(registry=registry, read_errors=read_errors):
                trace, result = self.run_transaction("Wkn6Install", registry=registry,
                                                     read_errors=read_errors)
                self.assertEqual(result, 2)
                self.assertEqual(trace[:4], ["Wkn6Lock", "Wkn6Target",
                                             "Ndis620Identity", "Ndis620Identity"])
                self.assertEqual(trace[-1], "Wkn6RemovalLog")
                self.assertNotIn("Ndis620PreflightPaths", trace)
                self.assertNotIn("Wkn6PrepareUninstaller", trace)
                self.assertNotIn("Ndis620Apply", trace)
                self.assertNotIn("Wkn6WriteLevel", trace)

        for registry in ({}, {mapping: "wkwdf01000", (library, "Start"): "0",
                             (library, "ImagePath"):
                                 r"\SystemRoot\system32\drivers\wdf01000.sys"}):
            with self.subTest(registry=registry):
                trace, result = self.run_transaction("Wkn6Install", registry=registry)
                self.assertEqual(result, 0)
                self.assertEqual(trace[-5:], ["Wkn6ReadLevel", "DesktopRun", "Wkn6PrepareUninstaller",
                                              "Ndis620Apply", "Wkn6WriteLevel"])

    def test_failed_level_rollback_keeps_file_for_retry(self):
        values = {"write_touched": "1"}
        trace, result = self.run_transaction("Wkn6Install", ["Wkn6WriteLevel"], values)
        self.assertEqual(result, 2)
        self.assertEqual(trace[-5:], ["Wkn6WriteLevel", "Wkn6UndoLevel", "Ndis620Undo",
                                     "Wkn6UndoRegistration", "Wkn6RemovalLog"])
        trace, result = self.run_transaction("Wkn6Install", ["Wkn6WriteLevel", "Wkn6UndoLevel"], values)
        self.assertEqual(result, 2)
        self.assertNotIn("Ndis620Undo", trace)
        self.assertEqual(trace[-1], "Wkn6RemovalLog")
        trace, result = self.run_transaction("Wkn6Install", ["Ndis620Apply"])
        self.assertEqual(result, 2)
        self.assertEqual(trace[-4:], ["Ndis620Apply", "Ndis620Undo", "Wkn6UndoRegistration", "Wkn6RemovalLog"])

    def test_level_intent_is_flushed_before_the_setting(self):
        steps = ["Wkn6ReadLevel", "NdisLevelOwned", "flush ${WKN6_ARP}",
                 "NdisMaxLevel", "flush ${WKN6_HOST}"]
        for i, step in enumerate(steps):
            with self.subTest(failure=step):
                self.assertEqual(self.run_transaction("Wkn6WriteLevel", [step]), (steps[:i + 1], 1))
        self.assertEqual(self.run_transaction("Wkn6WriteLevel"), (steps, 0))
        self.assertEqual(self.run_transaction("Wkn6WriteLevel", values={"$Wkn6Value": "1556"}),
                         (["Wkn6ReadLevel"], 0))
        owned = {"$Wkn6Value": "1556", "$Wkn6WasOwned": "1"}
        self.assertEqual(self.run_transaction("Wkn6WriteLevel", ["flush ${WKN6_HOST}"], owned),
                         (["Wkn6ReadLevel", "flush ${WKN6_HOST}"], 1))

    def test_file_faults_keep_the_recovery_record_until_the_next_safe_step(self):
        source = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")
        placement = source.split("Function Ndis620Apply\n", 1)[1].split("FunctionEnd", 1)[0]
        steps = [
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 4',
            "!insertmacro Ndis620FlushRecord\n  IfErrors apply_failed",
            "i 1, i 0x80, p 0) p .R1",  # CREATE_NEW with no sharing
            "!insertmacro Ndis620FlushFile $Ndis620Stage\n  IfErrors apply_failed",
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 1',
            "!insertmacro Ndis620FlushRecord\n  IfErrors apply_failed",
            'Rename "$Ndis620Stage" "$Ndis620File"\n  IfErrors apply_failed',
            "!insertmacro Ndis620FlushFile $Ndis620File\n  IfErrors apply_failed",
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2',
        ]
        offset = 0
        for step in steps:
            found = placement.find(step, offset)
            self.assertGreaterEqual(found, offset, step)
            offset = found + len(step)
        settle = source.split("Function ${prefix}Ndis620Settle\n", 1)[1].split("FunctionEnd", 1)[0]
        self.assertIn('StrCmp $R1 $R6 0 settle_check', settle)
        self.assertIn('StrCmp $R1 $R6 0 settle_forget', settle)
        self.assertIn('!insertmacro Ndis620FlushFile $Ndis620File\n  IfErrors settle_unsure', settle)
        take = source.split("Function ${prefix}Ndis620Take\n", 1)[1].split("FunctionEnd", 1)[0]
        self.assertLess(take.index('WriteRegDWORD HKLM "${ARP}" "Ndis620" 3'),
                        take.index('!insertmacro Ndis620FlushRecord'))
        self.assertLess(take.index('!insertmacro Ndis620FlushRecord'),
                        take.index('Rename "$Ndis620TakeFile" "$R7"'))

    def test_service_guard_precedes_any_removal_mutation(self):
        for failure, trace_expected in (
                ("un.Wkn6Lock", ["un.Wkn6Lock"]),
                ("un.Wkn6ServiceGuard", ["un.Wkn6Lock", "RemovalReady", "un.Wkn6ServiceGuard"])):
            with self.subTest(failure=failure):
                trace, result = self.run_transaction("un.Wkn6Remove", [failure])
                self.assertEqual(result, 2)
                self.assertEqual(trace, trace_expected + ["un.Wkn6RemovalLog"])

    def test_cleanup_failure_leaves_uninstall_transaction_retryable(self):
        steps = ["un.Wkn6Lock", "RemovalReady", "un.Wkn6ServiceGuard", "UninstallString",
                 "UninstallerId", "un.Ndis620IdForm", "un.Ndis620Identity", "RemovalDeferred",
                 "un.Ndis620Settle",
                 "un.Wkn6CleanOrphans", "un.Wkn6UndoLevel", "un.Ndis620Remove",
                 "RemovalReady", "flush ${WKN6_ARP}", "un.Ndis620Absent", "un.Ndis620Take",
                 "delete DesktopRun", "delete DisplayName", "delete UninstallString", "delete UninstallerRefresh",
                 "delete UninstallerId"]
        for index, failure in enumerate(steps[3:], 3):
            if failure in ("RemovalDeferred", "un.Ndis620Absent"):
                continue
            with self.subTest(failure=failure):
                trace, result = self.run_transaction("un.Wkn6Remove", [failure])
                self.assertEqual(result, 2)
                expected = steps[:index + 1]
                if failure == "un.Ndis620Identity":
                    expected = expected + ["UninstallerRefresh"]
                self.assertEqual(trace, expected + ["un.Wkn6RemovalLog"])

    def test_removal_resumes_after_uninstaller_and_arp_values_are_gone(self):
        for absent in ((), ("UninstallString",), ("UninstallString", "UninstallerId")):
            with self.subTest(absent=absent):
                records = dict.fromkeys(absent)
                records["RemovalReady"] = "1"
                trace, result = self.run_transaction("un.Wkn6Remove", values={"uninstaller": ""},
                                                     registry=records)
                self.assertEqual(result, 0)
                self.assertNotIn("un.Wkn6CleanOrphans", trace)
                self.assertNotIn("un.Ndis620Take", trace)
                self.assertEqual(trace[-1], "delete RemovalReady")

    def test_removal_keeps_a_foreign_uninstaller_during_final_cleanup(self):
        trace, result = self.run_transaction("un.Wkn6Remove", values={"uninstaller": "other-id"},
                                             registry={"RemovalReady": "1", "UninstallerId": None})
        self.assertEqual(result, 2)
        self.assertNotIn("un.Ndis620Take", trace)
        self.assertNotIn("delete RemovalReady", trace)

    def test_stop_must_succeed_or_confirm_xp_cannot_unload_the_orphan(self):
        for fields, failures, stop, expected in (
                ({"service states": ("1",)}, (), False, 0),
                ({"service states": ("3", "1")}, (), False, 0),
                ({"service states": ("4", "3", "1")}, (), True, 0),
                ({"service states": ("4", "1"), "stop error": "1062"}, (), True, 0),
                ({"service states": ("4", "error")}, (), True, 1),
                ({"service states": ("4", "4"), "stop error": "1052"}, (), True, 0),
                ({"service states": ("4", "1"), "stop error": "1052"}, (), True, 0),
                ({"service states": ("4", "error"), "stop error": "1052"}, (), True, 1),
                ({"service states": ("4", "4"), "stop error": "5"}, (), True, 1),
                ({"service states": ("4",), "open stop error": "5"}, (), False, 1),
                ({"service states": ("4",)}, ("un.Wkn6CheckServiceInstances",), False, 1),
                ({"service states": ("error",)}, (), False, 1),
                ({"service states": ("4",)}, (), True, 1)):
            with self.subTest(fields=fields, failures=failures):
                trace, result = self.run_transaction("un.Wkn6StopOrphan", failures, fields)
                self.assertEqual(result, expected)
                self.assertEqual(trace.count("advapi32::ControlService"), int(stop))
                self.assertLessEqual(trace.count("poll delay"), 20)
                if stop:
                    self.assertLess(trace.index("un.Wkn6CheckServiceInstances"),
                                    trace.index("advapi32::ControlService"))
                    self.assertEqual(trace.count("advapi32::CloseServiceHandle"), 1)

    def test_r8_empty_enum_allows_cleanup_but_phantoms_still_block(self):
        for fields, expected in (
                ({}, 0),  # r8: REG_DWORD Count=0, NextInstance=0, no numbered entry
                ({"Enum open": "2"}, 0),
                ({"Count value": "1"}, 1),
                ({"Enum values": ("Count", "NextInstance", "0")}, 1),
                ({"Enum values": ("0",), "Count status": "2"}, 1),
                ({"Count type": "1"}, 1),
                ({"Enum error": "5"}, 1)):
            with self.subTest(fields=fields):
                _, result = self.run_transaction("un.Wkn6CheckServiceInstances", values=fields)
                self.assertEqual(result, expected)

    def test_proven_service_is_deleted_through_scm_after_vendor_event_and_loader_cleanup(self):
        records = {"Type": "1", "Start": "3", "WkNdis6Conversion": self.r8_service,
                   "WkNdis6Image": self.r8_service + ".sys", "WkNdis6Loader": self.loader_leaf.lower()}
        for fields, failures, delete, expected in (
                ({"stop pending": "1"}, (), True, 0),
                ({"SCM key status": "0"}, (), True, 0),
                ({"SCM open error": "1072"}, (), False, 0),
                ({"SCM delete error": "1072"}, (), True, 0),
                ({"SCM delete error": "5"}, (), True, 1),
                ({"stop pending": "1"}, ("un.Wkn6CheckServiceInstances",), False, 1),
                ({"stop pending": "1"}, ("un.Wkn6CleanVendor",), False, 1),
                ({}, ("un.Wkn6CleanEvent",), False, 1),
                ({}, ("un.Wkn6CleanLoader",), False, 1)):
            with self.subTest(fields=fields, failures=failures):
                trace, result = self.run_transaction(
                    "un.Wkn6CleanOrphan", failures, {"$7": self.loader_path, **fields}, records)
                self.assertEqual(result, expected)
                self.assertEqual("advapi32::DeleteService" in trace, delete)
                if delete:
                    self.assertLess(trace.index("un.Wkn6CleanVendor"), trace.index("un.Wkn6CleanEvent"))
                    self.assertLess(trace.index("un.Wkn6CleanEvent"), trace.index("un.Wkn6CleanLoader"))
                    self.assertLess(trace.index("un.Wkn6CleanLoader"), trace.index("advapi32::DeleteService"))
                if expected or fields:
                    self.assertIn("un.Wkn6RemovalLog", trace)

    def test_orphan_requires_its_marked_loader_and_canonical_path(self):
        for path, leaf, read_error, expected in (
                (self.loader_path, None, None, 0),
                (self.loader_path, "W6AB12UZ.SYS", None, 0),
                (self.loader_path, "W6AB12UT.SYS", None, 0),
                (self.loader_path, self.loader_leaf, "5", 1),
                ("${NDIS620_FINAL}", self.loader_leaf, None, 0),
                ("System32\\drivers\\other\\" + self.loader_leaf, self.loader_leaf, None, 0)):
            with self.subTest(path=path, leaf=leaf, read_error=read_error):
                records = {"Type": "1", "Start": "3", "WkNdis6Conversion": self.r8_service,
                           "WkNdis6Image": self.r8_service + ".sys", "WkNdis6Loader": leaf}
                errors = {"WkNdis6Loader": read_error} if read_error else {}
                trace, result = self.run_transaction(
                    "un.Wkn6CleanOrphan", values={"$7": path}, registry=records, read_errors=errors)
                self.assertEqual(result, expected)
                self.assertNotIn("advapi32::OpenSCManagerW", trace)
                self.assertIn("un.Wkn6RemovalLog", trace)

    def test_service_guard_checks_instances_of_per_package_loaders(self):
        for leaf, matches in (("w6ab12uv.sys", True), ("WKN6.SYS", True),
                              ("W6ABCDEZ.SYS", False), ("W7AB12UV.SYS", False),
                              ("AW6AB12UV.SYS", False)):
            with self.subTest(leaf=leaf):
                fields = {"ImagePath": "System32\\drivers\\" + leaf, "$WINDIR": "C:\\WINDOWS",
                          "Count value": "1"}
                trace, result = self.run_transaction("un.Wkn6ServiceGuard", values=fields)
                self.assertEqual(result, int(matches))
                self.assertEqual("un.Wkn6CheckServiceInstances" in trace, matches)

    def test_embedded_rollback_must_match_under_child_lock(self):
        for token in (None, "other", "this-run"):
            with self.subTest(token=token):
                trace, _ = self.run_transaction(
                    "un.Wkn6Remove", values={"$Wkn6Run": "this-run"},
                    registry={"DesktopRun": token}, full_trace=True)
                self.assertEqual("un.Wkn6ServiceGuard" in trace, token == "this-run")
                self.assertLess(trace.index("DesktopRun"), trace.index("un.Wkn6Leave"))
                if token != "this-run":
                    self.assertNotIn("un.Ndis620Remove", trace)
        trace, _ = self.run_transaction("Wkn6Install", registry={"DesktopRun": "earlier-run"})
        self.assertLess(trace.index("delete DesktopRun"), trace.index("Wkn6PrepareUninstaller"))

    def test_scm_delete_pending_still_removes_available_components_and_keeps_retry_entry(self):
        for carrier in (None, "queued", "kept", "queue failed"):
            with self.subTest(carrier=carrier):
                failures = ("un.Ndis620Remove",) if carrier else ()
                trace, result = self.run_transaction(
                    "un.Wkn6Remove", failures,
                    {"SCM pending": "1", "carrier removal result": carrier})
                self.assertEqual(result, 2 if carrier == "queue failed" else 0)
                self.assertLess(trace.index("un.Wkn6UndoLevel"), trace.index("un.Ndis620Remove"))
                self.assertNotIn("un.Ndis620Take", trace)
                self.assertNotIn("delete UninstallerId", trace)
                self.assertEqual(trace[-1], "un.Wkn6RemovalLog")

    def test_only_verified_parked_carrier_is_queued_under_a_durable_record(self):
        for fields, failures, queues in (
                ({}, (), True),
                ({"queue error": "5"}, (), True),
                ({"held identity": "foreign"}, (), False),
                ({"file attributes": "0x400"}, (), False),
                ({"public carrier absent": "0"}, (), False),
                ({}, ("flush ${WKN6_ARP}",), False)):
            with self.subTest(fields=fields, failures=failures):
                values = {"$Wkn6Reboot": "1", "$Ndis620TakeId": self.r8_carrier_id,
                          "public carrier absent": "1", "held identity": self.r8_carrier_id, **fields}
                trace, _ = self.run_transaction("un.Wkn6QueueCarrier", failures, values)
                self.assertEqual("kernel32::MoveFileExW" in trace, queues)
                if queues:
                    self.assertLess(trace.index("un.Ndis620HeldId"), trace.index("RemovalDeferred"))
                    self.assertLess(trace.index("flush ${WKN6_ARP}"), trace.index("kernel32::MoveFileExW"))

    def test_deferred_carrier_retry_keeps_receipt_until_path_and_queue_are_clear(self):
        records = {"Ndis620": "3", "Ndis620Away": "${NDIS620_AWAY}", "Ndis620Id": self.r8_carrier_id}
        for parked, queue, taken, status, clears in (
                (self.r8_carrier_id, "1", "gone", 0, False),
                ("", "1", "gone", 0, False),
                ("", "2", "gone", 1, False),
                ("foreign", "0", "gone", 1, False),
                (self.r8_carrier_id, "0", "queued", 0, False),
                (self.r8_carrier_id, "0", "gone", 0, True),
                ("", "0", "gone", 0, True)):
            with self.subTest(parked=parked, queue=queue, taken=taken):
                trace, result = self.run_transaction(
                    "un.Wkn6FinishDeferredCarrier",
                    values={"parked identity": parked, "carrier queue": queue,
                            "public carrier absent": "1", "take result": taken},
                    registry=records)
                self.assertEqual(result, status)
                self.assertEqual("delete RemovalDeferred" in trace, clears)
                if queue == "1":
                    self.assertNotIn("un.Ndis620Take", trace)

    def test_deferred_retry_skips_ordinary_placement_recovery(self):
        for pending in ("0", "1"):
            with self.subTest(pending=pending):
                trace, result = self.run_transaction(
                    "un.Wkn6Remove", values={"carrier pending": pending},
                    registry={"RemovalDeferred": "1"})
                self.assertEqual(result, 0)
                self.assertIn("un.Wkn6FinishDeferredCarrier", trace)
                self.assertNotIn("un.Ndis620Settle", trace)
                self.assertEqual("delete UninstallerId" in trace, pending == "0")

    def test_vendor_removal_verifies_before_deleting_and_checks_absence(self):
        digest = hashlib.sha256(b"test vendor image").hexdigest()
        name = "rdcwkn6_" + digest[:32] + "_" + "0" * 16
        for fields, deletes, expected in (
                ({}, True, 0),
                ({"open_status": "2"}, False, 0),
                ({"open_status": "32"}, False, 1),
                ({"file_attributes": "0x10"}, False, 1),
                ({"file_attributes": "0x400"}, False, 1),
                ({"digest": ""}, False, 1),
                ({"digest": "B" * 64}, False, 1),
                ({"references": "shared"}, False, 1),
                ({"references": "unreadable service reference"}, False, 1),
                ({"delete_status": "1"}, True, 1),
                ({"after_delete": "0"}, True, 1)):
            with self.subTest(fields=fields):
                values = {"$Wkn6Orphan": name, "digest": digest.upper()}
                values.update(fields)
                trace, result = self.run_transaction("un.Wkn6CleanVendor", values=values)
                self.assertEqual(result, expected)
                self.assertEqual("delete vendor handle" in trace, deletes)
                self.assertEqual("un.Wkn6RemovalLog" in trace, bool(expected))

    def test_loader_cleanup_verifies_the_full_held_image_and_other_service_paths(self):
        digest = hashlib.sha256(b"test loader image").hexdigest()
        mark = "WkNdis6LoaderSha256"
        for fields, recorded, read_error, failures, deletes, expected in (
                ({}, digest, None, (), True, 0),
                ({"open_status": "2"}, None, None, (), False, 0),
                ({"open_status": "32"}, digest, None, (), False, 1),
                ({"file_attributes": "0x400"}, digest, None, (), False, 1),
                ({"digest": ""}, digest, None, (), False, 1),
                ({}, digest[:32] + "0" * 32, None, (), False, 1),
                ({}, None, None, (), False, 1),
                ({}, digest[:-1], None, (), False, 1),
                ({}, digest.upper(), None, (), False, 1),
                ({}, digest[:-1] + "z", None, (), False, 1),
                ({}, digest, "5", (), False, 1),
                ({"other ImagePath": r"System32\drivers\w6ab12uv.sys"}, digest, None, (), False, 1),
                ({"other ImagePath": "%DRIVER_IMAGE%", "expanded ImagePath": r"System32\drivers\W6AB12UV.SYS"},
                 digest, None, (), False, 1),
                ({"other ImagePath": r"System32\drivers\W6AB12UT.SYS"}, digest, None, (), True, 0),
                ({}, digest, None, ("un.Wkn6CheckServiceInstances",), False, 1),
                ({"delete_status": "1"}, digest, None, (), True, 1),
                ({"after_delete": "0"}, digest, None, (), True, 1)):
            with self.subTest(fields=fields, recorded=recorded, read_error=read_error, failures=failures):
                values = {"$Wkn6Orphan": self.r8_service, "$Wkn6OrphanLoader": self.loader_leaf,
                          "$R6": "6", "$R7": "7", "$R8": "8", "$R9": "9", "$9": "10",
                          "digest": digest.upper(), **fields}
                errors = {mark: read_error} if read_error else {}
                state = {}
                trace, result = self.run_transaction("un.Wkn6CleanLoader", failures, values,
                                                     {mark: recorded}, errors, state=state)
                self.assertEqual(result, expected)
                self.assertEqual("delete loader handle" in trace, deletes)
                self.assertEqual("un.Wkn6RemovalLog" in trace, bool(expected))
                for reg in ("$Wkn6Orphan", "$R6", "$R7", "$R8", "$R9", "$9"):
                    self.assertEqual(state[reg], values[reg])

    def test_event_read_failures_keep_ownership_for_retry(self):
        for statuses, closed, expected in (
                ({"open event parent": "5"}, [], 1),
                ({"open event source": "5"}, ["close parent"], 1),
                ({"query event source": "5"}, ["close source", "close parent"], 1),
                ({"event_values": "2", "read types": "5"}, ["close source", "close parent"], 1),
                ({"read message": "5"}, ["close source", "close parent"], 1),
                ({"open event source": "2", "flush event parent": "5"}, ["close parent"], 1),
                ({"open event source": "2"}, ["close parent"], 0),
                ({"event_values": "3"}, ["close source", "close parent"], 0),
                ({"read message": "234"}, ["close source", "close parent"], 0)):
            with self.subTest(statuses=statuses):
                values = {"${NSIS_MAX_STRLEN}": "1024", **statuses}
                trace, status = self.run_transaction("un.Wkn6CleanEvent", values=values,
                                                     registry={"WkNdis6Event": "1"})
                self.assertEqual(status, expected)
                self.assertEqual([step for step in trace if step.startswith("close ")], closed)
        for read_status, expected in (("2", 0), ("13", 0), ("234", 0), ("5", 1)):
            with self.subTest(read_status=read_status):
                trace, status = self.run_transaction("un.Wkn6CleanEvent",
                                                     read_errors={"WkNdis6Event": read_status})
                self.assertEqual(status, expected)
                self.assertEqual(trace, ["WkNdis6Event", "un.Wkn6RemovalLog"])

    def test_compiled_cleanup_calls_are_xp_only_and_bound_to_their_functions(self):
        log = xp_cleanup_log()
        self.assertEqual(cn.wkn6_cleanup_calls(log, True), [])
        self.assertTrue(cn.wkn6_cleanup_calls(log, False))
        self.assertTrue(cn.wkn6_cleanup_calls("", True))
        self.assertTrue(cn.wkn6_cleanup_calls(log.replace("un.Wkn6CleanEvent", ".onInit"), True))
        self.assertTrue(cn.wkn6_cleanup_calls(log.replace('w "$Wkn6Orphan"', 'w "System"'), True))
        self.assertTrue(cn.wkn6_cleanup_calls(log.replace('i 1, i 13)', 'i 1, i 14)'), True))


class Wks600StagingSource(unittest.TestCase):
    def setUp(self):
        installer = Path(ROOT) / "src/installer"
        self.desktop = (installer / "desktop.nsi").read_text(encoding="ascii")
        self.kmdf = (installer / "setup_kmdf.nsh").read_text(encoding="ascii")

    def test_current_source(self):
        self.assertEqual(cn.wks600_staging_source(self.desktop, self.kmdf), [])

    def test_stage_directory_returns_errors(self):
        self.assertEqual(cn.wks600_stage_directory_source(self.desktop), [])

    def test_stage_directory_cannot_swallow_errors(self):
        before = (
            'Function Wdm600StageDirectory\n'
            '  ; A private extraction directory keeps unclaimed paths out of the journal.\n'
            '  ClearErrors\n'
            '  CreateDirectory "$INSTDIR\\HOST"\n'
            '  IfErrors done\n'
            '  GetTempFileName $Wdm600Stage "$INSTDIR\\HOST"\n'
            '  IfErrors done\n'
            '  Delete "$Wdm600Stage"\n'
            '  IfErrors done\n'
            '  SetOutPath "$Wdm600Stage"\n'
            '  done:\n'
            'FunctionEnd\n'
        )
        self.assertEqual(cn.wks600_stage_directory_source(before),
                         ["Wdm600StageDirectory must return stage folder errors"])

    def test_int3_payload_functions(self):
        before = ""
        for scope, folder in (("Wdm600PayloadX86", "W600S"), ("Wdm600PayloadAmd64", "W600SX64")):
            before += (
                f'Function {scope}\n'
                '  SetOutPath "$Wdm600Stage"\n'
                '  IfErrors done\n'
                f'  File /oname=WKS600L.SYS "../build/{folder}/WKS600L.SYS"\n'
                '  IfErrors done\n'
                f'  File /oname=WKS600U.SYS "../build/{folder}/WKS600U.SYS"\n'
                '  done:\n'
                'FunctionEnd\n'
            )
        problems = cn.wks600_staging_source(before, self.kmdf)
        self.assertEqual([problem.split()[0] for problem in problems],
                         ["Wdm600PayloadX86", "Wdm600PayloadAmd64"])

    def test_kmdf_cannot_change_current_folder(self):
        for command in ('SetOutPath "$KmdfStage"',
                        """System::Call 'kernel32::SetCurrentDirectoryA(t "$KmdfStage")'"""):
            with self.subTest(command=command):
                kmdf = self.kmdf.replace("Function KmdfInstallOwn\n",
                                         f"Function KmdfInstallOwn\n  {command}\n", 1)
                self.assertEqual(cn.wks600_staging_source(self.desktop, kmdf),
                                 ["KmdfInstallOwn must leave the current folder alone"])

    def test_payload_must_clear_errors_on_entry(self):
        for scope in cn.WKS600_FUNCTIONS:
            start = f"Function {scope}\n"
            clear = "  ClearErrors\n"
            first_file = self.desktop.split(start + clear, 1)[1].splitlines(keepends=True)[0]
            for replacement in (first_file, first_file + clear):
                with self.subTest(scope=scope, replacement=replacement):
                    desktop = self.desktop.replace(start + clear + first_file,
                                                   start + replacement, 1)
                    self.assertEqual(cn.wks600_staging_source(desktop, self.kmdf),
                                     [f"{scope} must start with ClearErrors, extract both stubs by full path, "
                                      "and return File errors"])

    def test_payload_cannot_clear_failure_before_returning(self):
        # Mutate only the payload function, since other functions also return errors.
        start = self.desktop.index("Function Wdm600PayloadX86\n")
        desktop = self.desktop[:start] + self.desktop[start:].replace(
            "failed:\n    SetErrors\nFunctionEnd", "failed:\n    ClearErrors\nFunctionEnd", 1)
        self.assertEqual(cn.wks600_staging_source(desktop, self.kmdf),
                         ["Wdm600PayloadX86 must start with ClearErrors, extract both stubs by full path, "
                          "and return File errors"])


class Wks600UninstallSource(unittest.TestCase):
    problem = ["Uninstall must check KMDF removal before removing the WDM 6.00 templates or level"]

    def setUp(self):
        self.desktop = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")

    def test_current_source_with_separate_windows_2000_cleanup(self):
        self.assertEqual(cn.wks600_uninstall_source(self.desktop), [])

    def test_fa92fe824_removes_wdm_before_kmdf(self):
        # Excerpts from that revision's Uninstall section, in source order.
        before = r'''Section "Uninstall"
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
    ${If} $InstalledWdm600 != ""
    ${OrIf} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"
      StrCmp $Wdm600Machine "" w600_uninstall_failed
      Call un.Wdm600Take
      IfErrors w600_uninstall_failed
      ${If} $InstalledWdm600 != ""
        Call un.Wdm600Remove
        IfErrors w600_uninstall_failed
      ${Else}
        Call un.Wdm600Unused
        IfErrors w600_uninstall_failed
        ; HOSTCTL can set the level independently of template placement.
        StrCpy $Wdm600Level 0
        Call un.WdmNtPublish
        IfErrors w600_uninstall_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
  ${If} ${IsWinNT4}
  ${OrIf} $KmdfOwnRecord != ""
    ; The framework goes first, with the uninstaller's own copy of WKWDFX.
    Call un.KmdfRemove
    ${If} $KmdfResult != ""
      ${If} $KmdfResult != "${KMDF_RESTART}"
        Abort "The KMDF framework could not be removed. The kit was retained."
      ${EndIf}
      MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
      SetErrorLevel 2
      Abort "$KmdfResult"
    ${EndIf}
  ${EndIf}
SectionEnd
'''
        self.assertEqual(cn.wks600_uninstall_source(before), self.problem)

    def test_each_mutation_must_follow_the_result_check(self):
        call = "    Call un.KmdfRemove\n"
        self.assertIn(call, self.desktop)
        for mutation in ("Call un.Wdm600Remove", "Call un.WdmNtPublish"):
            with self.subTest(mutation=mutation):
                desktop = self.desktop.replace(call, call + "    " + mutation + "\n", 1)
                self.assertEqual(cn.wks600_uninstall_source(desktop), self.problem)

    def test_failed_result_must_abort(self):
        abort = '      Abort "$KmdfResult"\n'
        self.assertIn(abort, self.desktop)
        desktop = self.desktop.replace(abort, "", 1)
        self.assertEqual(cn.wks600_uninstall_source(desktop), self.problem)


class StartMenuAndConverter(unittest.TestCase):
    """Design record 0111, section 14: RDC INF Converter on every system,
    Start menu items only, no shortcut of any installer on the desktop."""

    def setUp(self):
        self.desktop = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")

    def test_current_sources(self):
        self.assertEqual(cn.converter_source(self.desktop), [])
        scripts = cn.installer_scripts()
        self.assertEqual(cn.wpa_start_menu_source(scripts["wpasetup.nsi"]), [])
        self.assertIn("desktop.nsi", scripts)
        self.assertIn("wpasetup.nsi", scripts)
        self.assertEqual(cn.no_desktop_shortcuts(scripts), [])

    def test_desktop_shortcut_refused_in_any_script(self):
        for name, line in (("desktop.nsi", '  CreateShortcut "$DESKTOP\\RDC INF Converter.lnk" "$INSTDIR\\INFCONV.EXE"\n'),
                           ("wpasetup.nsi", '  createshortcut "$DESKTOP\\Wireless networks.lnk" "$Prog\\WKWPA.EXE"\n'),
                           ("setup_kmdf.nsh", "  CreateShortcut $DESKTOP\\x.lnk $INSTDIR\\x.exe\n")):
            with self.subTest(name=name):
                faults = cn.no_desktop_shortcuts({name: "Section\n" + line + "SectionEnd\n"})
                self.assertEqual(len(faults), 1)
                self.assertIn(name, faults[0])

    def test_start_menu_shortcut_accepted(self):
        text = 'CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk" "$Prog\\WKWPA.EXE"\n'
        self.assertEqual(cn.no_desktop_shortcuts({"wpasetup.nsi": text}), [])

    def test_each_part_is_required(self):
        mutations = (
            ('  File "../build/INFCONVC.EXE"\n  IfErrors failed\n', ""),
            ('\n  CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\RDC INF Converter.lnk"', '\n  ; '),
            ('\n    CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\RDC WinWDM Info.lnk"', '\n    ; '),
            ('  SetShellVarContext current\n  IfErrors rollback\n', '  SetShellVarContext current\n'),
            ('  Delete /REBOOTOK "$INSTDIR\\INFCONV.EXE"\n  Delete /REBOOTOK "$INSTDIR\\INFCONVC.EXE"\n', ""),
            ('    Delete "$INSTDIR\\INFCONVC.EXE"\n', ""),
            ('  IfErrors 0 infconv_removed\n    Sleep 250\n', '  IfErrors 0 infconv_removed\n'),
            ('    Delete /REBOOTOK "$INSTDIR\\INFCONVC.EXE"\n  infconvc_removed:', '  infconvc_removed:'),
        )
        for old, new in mutations:
            with self.subTest(old=old):
                self.assertIn(old, self.desktop)
                self.assertNotEqual(cn.converter_source(self.desktop.replace(old, new, 1)), [])

    def test_desktop_must_select_the_context_in_both_creation_paths(self):
        for indent in ("  ", "    "):
            old = "\n" + indent + "  SetShellVarContext current\n" + indent + "${EndIf}"
            with self.subTest(indent=indent):
                self.assertIn(old, self.desktop)
                self.assertTrue(cn.converter_source(self.desktop.replace(old, old.replace("current", "all"), 1)))

    def test_each_desktop_removal_path_must_clean_up(self):
        line = "!insertmacro RemoveDesktopStartMenu\n"
        chunks = self.desktop.split(line)
        self.assertEqual(len(chunks), 4)
        for omitted in range(1, len(chunks)):
            with self.subTest(omitted=omitted):
                source = chunks[0] + "".join(
                    ("" if i == omitted else line) + chunks[i] for i in range(1, len(chunks)))
                self.assertTrue(cn.converter_source(source))

    def test_desktop_cleanup_must_remove_both_groups(self):
        group = 'RMDir "' + cn.STARTMENU + '"\n'
        self.assertEqual(self.desktop.partition("!macro RemoveDesktopStartMenu")[2].partition("!macroend")[0].count(group), 2)
        self.assertTrue(cn.converter_source(self.desktop.replace(group, "", 1)))
        self.assertTrue(cn.converter_source(self.desktop.replace(group + "  ClearErrors\n", "\n", 1)))

    def test_wpa_must_use_the_correct_creation_and_lookup_contexts(self):
        wpa = cn.installer_scripts()["wpasetup.nsi"]
        for line in ('  ${If} ${IsNT}\n    SetShellVarContext all\n  ${Else}\n    SetShellVarContext current',
                     '    SetShellVarContext current\n  ${EndIf}\n  CreateDirectory',
                     '  IfFileExists "$0" in_use\n', '    StrCmp $7 $2 q_hit\n',
                     '  IfFileExists "' + cn.WPA_LINK + '" in_use\n',
                     '    StrCmp $7 "' + cn.WPA_LINK + '" q_hit\n'):
            with self.subTest(line=line):
                self.assertIn(line, wpa)
                self.assertTrue(cn.wpa_start_menu_source(wpa.replace(line, "", 1)))

    def test_wpa_cleanup_must_remove_both_groups_on_each_path(self):
        wpa = cn.installer_scripts()["wpasetup.nsi"]
        group = '  RMDir "' + cn.STARTMENU + '"\n'
        for line in (group + "  SetShellVarContext all\n", group + '  ${If} $1 != ""\n',
                     '    Call Cleanup\n    Call CloseHolds\n',
                     '    Call Cleanup\n  failed_holds:\n', '  Call un.Cleanup\n'):
            with self.subTest(line=line):
                self.assertIn(line, wpa)
                self.assertTrue(cn.wpa_start_menu_source(wpa.replace(line, "", 1)))

    def test_converter_placed_only_on_one_branch_is_refused(self):
        place = '  File "../build/INFCONV.EXE"\n  IfErrors failed\n'
        moved = self.desktop.replace(place, "", 1).replace(
            '  ${ElseIf} ${IsNT}\n    File "../build/NT3/INFO.EXE"\n',
            '  ${ElseIf} ${IsNT}\n    File "../build/NT3/INFO.EXE"\n' + "  " + place, 1)
        self.assertNotEqual(cn.converter_source(moved), [])

    def test_maintenance_converter_must_follow_hostctl(self):
        hostctl = '    File "../build/HOSTCTL.EXE"\n    IfErrors 0 +2\n      Call MaintenanceFailed\n'
        start = self.desktop.index(hostctl)
        after = start + len(hostctl)
        end = self.desktop.index("    Call RemoveDeselectedComponents\n", after)
        moved = self.desktop[:start] + self.desktop[after:end] + hostctl + self.desktop[end:]
        self.assertIn("DESKTOP maintenance must place", " ".join(cn.converter_source(moved)))

    def test_maintenance_adoption_requires_a_refreshed_uninstaller(self):
        line = '        WriteUninstaller "$INSTDIR\\UNINST.EXE"\n'
        self.assertIn(line, self.desktop)
        self.assertIn("refresh the adopted legacy uninstaller",
                      " ".join(cn.converter_source(self.desktop.replace(line, "", 1))))

    def test_98_family_early_return_is_refused(self):
        old = "    Call PlanNativeAddon\n    Call CheckInstallDestination\n"
        self.assertIn(old, self.desktop)
        back = ("    Call PlanNativeAddon\n    ${If} $NativeWdm != \"\"\n    ${AndIf} $NativeAddon != 1\n"
                "    ${AndIf} $RepairInstall == \"\"\n    ${AndIf} $Wdm9x == 1\n      Return\n    ${EndIf}\n"
                "    Call CheckInstallDestination\n")
        self.assertIn("98 family", " ".join(cn.converter_source(self.desktop.replace(old, back, 1))))


class XpChain(unittest.TestCase):
    """Design record 0111, section 15: on XP and Server 2003 DESKTOP Setup
    installs the kit, then runs the WPA and NDIS 6.20 child."""

    def setUp(self):
        self.desktop = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")

    def test_current_source(self):
        self.assertEqual(cn.xp_chain_source(self.desktop), [])

    def test_each_part_is_required(self):
        mutations = (
            # The switch intercept.
            ("    Call XpChildSwitches\n", ""),
            ('  StrCpy $NdisExplicit ""\n', ""),
            ('  ${OrIf} $1 != ""\n  ${OrIfNot} ${Silent}\n', '  ${OrIfNot} ${Silent}\n'),
            ("  ExecWait '\"$PLUGINSDIR\\WPA\\SETUP.EXE\" /S /WKN6UNINSTALL' $0\n  IfErrors xp_child_start\n"
             "  SetErrorLevel $0\n", "  ExecWait '\"$PLUGINSDIR\\WPA\\SETUP.EXE\" /S /WKN6UNINSTALL' $0\n"
             "  IfErrors xp_child_start\n"),
            ("    Call XpChildPlan\n", ""),
            ("system=$LevelSystem): $0\"\n  Call AppendSetupLog\n  MessageBox MB_OK|MB_ICONSTOP \"$0\" /SD IDOK\n",
             "system=$LevelSystem): $0\"\n  Call AppendSetupLog\n"),
            # Exit code propagation, including success with a restart.
            ("  StrCmp $0 3010 0 xp_child_error\n", "  Goto xp_child_error\n"),
            ("    Call AppendSetupLog\n    Goto xp_child_done\n  xp_child_error:",
             "    Call AppendSetupLog\n    SetErrorLevel $0\n    Goto xp_child_done\n  xp_child_error:"),
            ("    SetErrorLevel $0\n    Goto xp_child_done\n", "    Goto xp_child_done\n"),
            ('    StrCpy $1 "$1 /NDISLEVEL=6.20"\n', '    StrCpy $1 "$1"\n'),
            ("    StrCmp $2 1 0 +2\n", ""),
            ("    StrCpy $2 $XpChildWpa\n", ""),
            ('    StrCmp $WpaPageChoice "" +2\n      StrCpy $2 $WpaPageChoice\n', ""),
            # The interactive child gets /WPA too: moving it back under the silent label drops it.
            ("  xp_child_ndis:\n    ; The parent's WPA choice goes to the child in both paths; an interactive\n"
             "    ; child starts its supplicant box ticked for it. The levels page's box,\n    ; where it was shown, is the choice then.\n"
             "    StrCpy $2 $XpChildWpa\n    StrCmp $WpaPageChoice \"\" +2\n      StrCpy $2 $WpaPageChoice\n"
             "    StrCmp $2 1 0 +2\n      StrCpy $1 \"$1 /WPA\"\n",
             "  xp_child_ndis:\n"),
            ("    StrCmp $XpChildNdis 1 0 +2\n", ""),
            ("    StrCpy $XpChildRun 1\n", ""),
            # Uninstall order and waiting.
            ("    Call un.XpChildRemove\n", ""),
            ("/S _?=$WINDIR\\WKWPASVC' $1", "/S' $1"),
            ("/S /WKN6UNINSTALL _?=$PLUGINSDIR' $1", "/S /WKN6UNINSTALL' $1"),
            ("    StrCmp $1 0 0 xp_remove_failed\n    ${If} ${RunningX64}", "    ${If} ${RunningX64}"),
        )
        for old, new in mutations:
            with self.subTest(old=old):
                self.assertIn(old, self.desktop)
                self.assertNotEqual(cn.xp_chain_source(self.desktop.replace(old, new, 1)), [])

    def test_child_section_must_be_last(self):
        end = self.desktop.index("SectionEnd\n", self.desktop.index(cn.XP_CHILD_SECTION)) + len("SectionEnd\n")
        later = self.desktop[:end] + 'Section "-later"\nSectionEnd\n' + self.desktop[end:]
        self.assertIn("last install section", " ".join(cn.xp_chain_source(later)))

    def test_uninstall_child_must_run_between_ndis51_and_wdm600(self):
        section = 'Section "Uninstall"\n'
        start = self.desktop.index('!ifdef WITH_WPA\n', self.desktop.index(section))
        end = self.desktop.index('!endif\n', start) + len('!endif\n')
        block = self.desktop[start:end]
        self.assertIn('Call un.XpChildRemove', block)
        without = self.desktop[:start] + self.desktop[end:]
        late = without.index('  ${If} ${IsWin2000}\n', without.index('Call un.Wdm600Unused'))
        for moved in (without.replace(section, section + block, 1), without[:late] + block + without[late:]):
            with self.subTest(at=moved.index(block, moved.index(section))):
                self.assertIn("after the NDIS 5.1 refusal gates and before the WDM 6.00",
                              " ".join(cn.xp_chain_source(moved)))

    def test_uninstall_order_is_wpa_then_ndis(self):
        start = self.desktop.index("Function un.XpChildRemove\n")
        end = self.desktop.index("FunctionEnd", start)
        body = self.desktop[start:end]
        swapped = body.replace("${XPWPA_ARP}", "@@").replace("${XPWKN6_ARP}", "${XPWPA_ARP}").replace("@@", "${XPWKN6_ARP}")
        self.assertNotEqual(cn.xp_chain_source(self.desktop[:start] + swapped + self.desktop[end:]), [])


class XpNativeKmdf(unittest.TestCase):
    def test_native_placement_contract_and_regressions(self):
        installer = Path(cn.HERE)
        desktop = (installer / "desktop.nsi").read_text(encoding="ascii")
        native = (installer / "setup_xp_native_kmdf.nsh").read_text(encoding="ascii")
        self.assertEqual(cn.xp_native_kmdf_source(desktop, native), [])
        for old, new in (
                ('Call XpNativeCheckFile', 'ClearErrors'),
                ('StrCmpS $R1 $XpNativeId 0 failed', 'Goto valid'),
                ('MoveFileExA(t "$XpNativeFile.WKN", t "$XpNativeFile", i 8)',
                 'MoveFileExA(t "$XpNativeFile.WKN", t "$XpNativeFile", i 9)'),
                ('StrCmp $4 1 0 invalid', 'ClearErrors'),
                ('"Ndis620KmdfService" 1', '"Ndis620KmdfService" 0'),
                ('StrCmp $XpNativeReceipt 0 done', 'Nop'),
                ('StrCmp $XpNativeLayer 2 0 blocked', 'Nop'),
                ('Call ${prefix}Wkn6ServiceGuard', 'Nop'),
                ('Call ${prefix}XpNativeDriversIdle', 'Nop'),
                ('$XpNativeNewCore == 1', '$XpNativeNewCore != 1'),
                ('$Wdm600Machine != "x86"', '$Wdm600Machine == "amd64"'),
                ('$LevelSystem != "WIN2003"', '$LevelSystem != "WIN2000"')):
            with self.subTest(old=old):
                self.assertIn(old, native)
                self.assertTrue(cn.xp_native_kmdf_source(desktop, native.replace(old, new)))
        for old in ("Call XpNativeInstall", "Call XpNativePreflight", "Call un.XpNativeRemove",
                    "Call XpNativeUndo", "StrCmp $RemoveNdisRequested 1 xp_child_conflict",
                    "Call ${prefix}Wkn6HeldImageId", "$XpChildFailed != 1", "$SetupComponentFailed != 1"):
            with self.subTest(old=old):
                self.assertTrue(cn.xp_native_kmdf_source(desktop.replace(old, "Nop"), native))

    def test_review_policy_pins(self):
        scripts = cn.installer_scripts()
        self.assertEqual(cn.installer_review_source(scripts), [])
        for name, old in (
                ("desktop.nsi", "Call RetireLegacyStartMenu"),
                ("desktop.nsi", "Call XpNativeResumeRepairJournal"),
                ("setup_xp_native_kmdf.nsh", "Call KmdfMaintainOwn"),
                ("setup_pending_renames.nsh", "StrCmp $2 0 q_next"),
                ("setup_pending_renames.nsh", "StrCmp $0 0 0 q_next"),
                ("setup_wkn6_guard.nsh", "CM_Locate_DevNodeW"),
                ("desktop.nsi", "StrCmp $4 $R1 owned"),
                ("setup_kmdf.nsh", "Call XpNativeReadRepairRoute"),
                ("wpasetup.nsi", "SetErrorLevel 3010"),
                ("setup_pending_renames.nsh", "!insertmacro ${paths}"),
                ("setup_wkn6xp.nsh", "StrCmpS $0 $Wkn6Run 0 removal_skip"),
                ("setup_wkn6xp.nsh", 'DeleteKitValue "${WKN6_ARP}" "DesktopRun" install_refused'),
                ("setup_wkn6_guard.nsh", "Call ${prefix}Wkn6CheckFrameworkDependency"),
                ("setup_wkn6_guard.nsh", r'w "Parameters\Wdf"'),
                ("setup_xp_native_kmdf.nsh", "ScanPendingRenames un.XpNativeQueued")):
            with self.subTest(name=name, old=old):
                self.assertIn(old, scripts[name])
                changed = {**scripts, name: scripts[name].replace(old, "Nop", 1)}
                self.assertTrue(cn.installer_review_source(changed))

    def test_intop_results_cannot_be_compared_as_hex_strings(self):
        for example in ("StrCmp $R2 0x10 valid", 'StrCmpS "0x10" $R2 valid'):
            script = "IntOp $R2 $0 & 0x410\n" + example
            with self.subTest(example=example):
                faults = cn.decimal_string_comparisons({"sample.nsh": script})
                self.assertEqual(len(faults), 1)
                self.assertIn("sample.nsh:2", faults[0])
        safe = 'IntOp $R2 $0 & 0x410\nIntCmp $R2 0x10 valid\nStrCpy $R2 0x10\nStrCmp $R2 0x10 valid'
        self.assertEqual(cn.decimal_string_comparisons({"sample.nsi": safe}), [])


class XpOwnKmdf(unittest.TestCase):
    def setUp(self):
        self.sources = [(Path(cn.HERE) / name).read_text(encoding="ascii") for name in
                        ("desktop.nsi", "setup_kmdf.nsh", "wpasetup.nsi")]
        self.sources.append(wkn6_source())

    def test_current_source(self):
        self.assertEqual(cn.xp_kmdf_source(*self.sources), [])
        self.assertEqual(cn.wkn6_kmdf_payload([("WKN6.SYS", "$Ndis620Stage", 0, 10)]), [])

    def test_coexistence_regressions_are_refused(self):
        for index, old, new in (
                (0, "Function XpChildKmdfPre\n",
                 "Function XpChildKmdfPre\n  MessageBox MB_YESNO \"NDIS 6.20 cannot be installed with the own KMDF framework.\"\n"),
                (0, "    ${AndIf} ${Silent}\n      Call XpChildSelectKmdf", "    ${AndIf} ${Silent}"),
                (0, "    !insertmacro SelectSection ${SecWpa}\n    Call XpChildSelectKmdf",
                 "    !insertmacro SelectSection ${SecWpa}"),
                (0, '  ${AndIf} $KmdfRequested != "own"\n', ''),
                (0, '    ${OrIf} $2 == "own"\n      StrCpy $0 "NDIS 6.20 on x86',
                 '    ${OrIf} $2 == "pending"\n      StrCpy $0 "NDIS 6.20 on x86'),
                (0, '  ${AndIf} ${Silent}\n    Call XpChildReadX86Kmdf\n',
                 '    Call XpChildReadX86Kmdf\n'),
                (0, '    ${If} $KmdfExplicit == 1\n    ${AndIf} $KmdfRequested == "own"\n',
                 '    ${If} $KmdfRequested == "own"\n'),
                (0, '    ${If} ${SectionIsSelected} ${SecKmdf}\n      StrCpy $XpChildRestoreKmdf 1\n',
                 '    ${If} ${SectionIsSelected} ${SecKmdf}\n'),
                (0, '      Call XpChildRefuse\n    ${EndIf}\n  ${EndIf}\n  ${If} $XpChildWpa == 1', '    ${EndIf}\n  ${EndIf}\n  ${If} $XpChildWpa == 1'),
                (0, '  ${AndIf} $2 != "own"\n', ''),
                (1, '    ${AndIf} $KmdfOwnRecord != ""\n      StrCpy $KmdfInstalled "own"',
                 '    ${AndIf} $KmdfOwnRecord != ""\n      StrCpy $KmdfInstalled "pending"'),
                (2, "      SetErrorLevel 3010\n", ""),
                (2, "    SetRebootFlag true\n", "    SetRebootFlag true\n    SetErrorLevel 3010\n"),
                (3, "  Call Wkn6CheckX86KmdfRoute\n  IfErrors install_stop\n", ""),
                (3, '  !insertmacro Wkn6RejectOwnSignal "${KIT}" "KmdfOwnSetup"\n', ""),
                (3, "  StrCmp $R1 1 0 kmdf_own_conflict\n", "  StrCmp $R1 0 kmdf_own_conflict\n"),
                (3, "untick KMDF (or run it with /REMOVE-KMDF), restart Windows,",
                 "remove KMDF,"),
                (0, '    !insertmacro GuardXpKmdfRemoval ""\n', ''),
                (0, '  !insertmacro GuardXpKmdfRemoval "un."\n', ''),
                (0, 't "${XPWKN6_ARP}", i 0, i 0x101', 't "${XPWKN6_ARP}", i 0, i 1'),
                (1, "      SetRebootFlag true\n", ""),
                (2, "  Call Wkn6Install\n", '  Call Wkn6Install\n  System::Call \'advapi32::CreateServiceA(t "WkWdf01000")\'\n'),
                (3, '  Call Wkn6RequireOwnKmdf\n  IfErrors install_stop\n', ''),
                (3, '  Call Wkn6RequireOwnKmdf\n', '  Call Wkn6PrepareUninstaller\n  Call Wkn6RequireOwnKmdf\n'),
                (3, '  StrCmp $0 "own" 0 own_missing\n', ''),
                (3, r'ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Start"',
                 r'WriteRegDWORD HKLM "${WKN6_SERVICES}\WkWdfBoot" "Start" 0'),
                (3, '  StrCpy $R3 "Prepared"\n', ''),
                (3, '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"', '"" ""'),
                (3, '"${WKN6_X64_ID}" "" ""', '"${WKN6_X64_ID}" "${WKN6_X64_WDFLDR_ID}" ""')):
            with self.subTest(old=old, new=new):
                mutated = self.sources.copy()
                self.assertIn(old, mutated[index])
                mutated[index] = mutated[index].replace(old, new, 1)
                self.assertNotEqual(cn.xp_kmdf_source(*mutated), [])

    def test_repair_must_check_the_microsoft_kmdf_route(self):
        desktop, kmdf, wpa, wkn6 = self.sources
        read = '    !insertmacro KmdfReadMicrosoftRoute $2\n'
        self.assertIn(read, desktop)
        self.assertIn("DESKTOP must check the kit's Microsoft KMDF route during repair before selecting own KMDF",
                      cn.xp_kmdf_source(desktop.replace(read, "", 1), kmdf, wpa, wkn6))

        pending = '    ReadRegStr $0 HKLM "${ARP}" "KmdfSetupPending"'
        self.assertIn(pending, kmdf)
        for value in ("", pending.replace("KmdfSetupPending", "KmdfOwnSetup")):
            with self.subTest(value=value):
                changed = kmdf.replace(pending, value, 1)
                self.assertIn("DESKTOP must read only the installed and pending Microsoft KMDF records for the route check",
                              cn.xp_kmdf_source(desktop, changed, wpa, wkn6))

    def test_wpa_archive_cannot_embed_kmdf(self):
        for name in ("WDFLDR.SYS", "WDF01000.SYS"):
            with self.subTest(name=name):
                self.assertTrue(cn.wkn6_kmdf_payload([(name, "$Wkn6SystemDir", 0, 10)]))


class NdisLabel(unittest.TestCase):
    def setUp(self):
        self.desktop = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")

    def test_current_source(self):
        self.assertEqual(cn.ndis_label_source(self.desktop), [])

    def test_old_native_label_is_refused(self):
        old = 'SectionSetText ${SecNdis} "NDIS 5.1 layer (optional)"'
        new = 'SectionSetText ${SecNdis} "WKN51 compatibility for newer network adapters (optional)"'
        self.assertIn(old, self.desktop)
        self.assertIn('DESKTOP must label native NDIS 5.0 on Windows 2000 "NDIS 5.1 layer (optional)"',
                      cn.ndis_label_source(self.desktop.replace(old, new, 1)))

    def test_98se_me_keep_the_plain_title(self):
        old = '${AndIf} $LevelSystem == "WIN2000"\n    SectionSetText ${SecNdis} "NDIS 5.1 layer'.replace("\n", "\r\n" if "\r\n" in self.desktop else "\n")
        self.assertIn(old, self.desktop)
        self.assertNotEqual(cn.ndis_label_source(self.desktop.replace(old, old.replace("WIN2000", "WINME"), 1)), [])

    def test_long_label_is_refused(self):
        old = 'SectionSetText ${SecNdis} "NDIS 5.0 layer (optional)"'
        new = 'SectionSetText ${SecNdis} "NDIS 5.0 supplement for Windows 98 First Edition (optional)"'
        self.assertIn(old, self.desktop)
        self.assertIn("DESKTOP SecNdis label must be at most 28 characters",
                      cn.ndis_label_source(self.desktop.replace(old, new, 1)))

    def test_widened_first_edition_branch_is_refused(self):
        old = '${If} $LevelSystem == "WIN98"\n    StrCpy $0 $NdisStates 1'
        self.assertIn(old, self.desktop)
        new = old.replace('"WIN98"', '"WIN98SE"')
        self.assertNotEqual(cn.ndis_label_source(self.desktop.replace(old, new, 1)), [])

    def test_long_section_title_is_refused(self):
        old = 'Section /o "NDIS layer (optional)" SecNdis'
        new = 'Section /o "NDIS layer for newer network adapters (optional)" SecNdis'
        self.assertIn(old, self.desktop)
        self.assertIn("DESKTOP SecNdis section title must be at most 28 characters",
                      cn.ndis_label_source(self.desktop.replace(old, new, 1)))



class FullDefaults(unittest.TestCase):
    """The interactive first window: every offered component, highest levels."""

    def setUp(self):
        installer = Path(ROOT) / "src/installer"
        self.desktop = (installer / "desktop.nsi").read_text(encoding="ascii")
        self.data = (installer / "setup_level_data.nsh").read_text(encoding="ascii")

    def test_current_source(self):
        self.assertEqual(cn.full_defaults_source(self.desktop, self.data), [])

    def test_levels_per_system(self):
        chosen = cn.full_default_levels(cn.level_policy(self.data))
        self.assertEqual(chosen, cn.FULL_DEFAULT_LEVELS)
        self.assertEqual(chosen["WIN98"], ("6.00", "5.0"))
        self.assertEqual(chosen["WIN95"], ("6.00", "6.20"))
        self.assertEqual(chosen["WIN2000"], ("6.00", "5.1"))
        self.assertIsNone(chosen["WINXP"][1])

    def test_greyed_level_is_not_chosen(self):
        # A gate greyed again moves the default down and fails the all-options match.
        data = self.data.replace('$NdisStates "OOG"', '$NdisStates "OGG"')
        self.assertNotEqual(data, self.data)
        self.assertTrue(any("WIN98SE" in f for f in cn.full_defaults_source(self.desktop, data)))

    def test_silent_must_keep_old_defaults(self):
        old = "  ${IfNot} ${Silent}\n  ${AndIf} $WdmRequested == \"\"\n"
        self.assertIn(old, self.desktop)
        changed = self.desktop.replace(old, "  ${If} 1 == 1\n  ${AndIf} $WdmRequested == \"\"\n", 1)
        self.assertIn("DESKTOP NoteFullDefaults must test ${IfNot} ${Silent}",
                      cn.full_defaults_source(changed, self.data))

    def test_switches_keep_old_defaults(self):
        for need in ('$NdisOptionRequested == ""', '$AddWpaRequested == ""'):
            line = "  ${AndIf} " + need + "\n"
            self.assertIn(line, self.desktop)
            self.assertNotEqual(cn.full_defaults_source(self.desktop.replace(line, "", 1), self.data), [])
        line = "  StrCmp $KmdfExplicit 1 full_done\n"
        self.assertIn(line, self.desktop)
        self.assertNotEqual(cn.full_defaults_source(self.desktop.replace(line, "", 1), self.data), [])

    def test_maintenance_keeps_installed_choice(self):
        line = "  StrCmp $Maintenance 1 full_done\n"
        self.assertIn(line, self.desktop)
        self.assertNotEqual(cn.full_defaults_source(self.desktop.replace(line, "", 1), self.data), [])

    def test_hidden_ndis_layer_stays_off(self):
        line = "SectionGetText ${SecNdis} $0"
        self.assertIn(line, self.desktop)
        self.assertNotEqual(cn.full_defaults_source(self.desktop.replace(line, "StrCpy $0 x", 1), self.data), [])

    def test_order_in_oninit(self):
        old = "  Call KmdfConfigure\n  Call ApplyFullDefaults\n"
        self.assertIn(old, self.desktop)
        changed = self.desktop.replace(old, "  Call ApplyFullDefaults\n  Call KmdfConfigure\n", 1)
        self.assertIn("DESKTOP .onInit must apply the full defaults after KmdfConfigure, before ResolveLevels",
                      cn.full_defaults_source(changed, self.data))

    def test_review_guards(self):
        for line in ('  ${DirState} "$WINDIR\\WINWDM" $0\n',
                     "      Call XpNativeCheck\n",
                     "    ${If} $6 == 1\n    ${AndIf} $3 == \"6.20\"\n"):
            self.assertIn(line, self.desktop)
            self.assertNotEqual(cn.full_defaults_source(self.desktop.replace(line, "", 1), self.data), [])

    def test_approximate_wdm_counts(self):
        old = '  ${If} $0 == "O"\n  ${OrIf} $0 == "A"\n    StrCpy $1 "${version}"'
        self.assertIn(old, self.desktop)
        changed = self.desktop.replace(old, '  ${If} $0 == "O"\n    StrCpy $1 "${version}"', 1)
        self.assertNotEqual(cn.full_defaults_source(changed, self.data), [])


class InstallerFiles(unittest.TestCase):
    def test_host_image_conflict_names_wdmhost(self):
        source = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")
        base = source.split('Section "-WINWDM base"\n', 1)[1].split("SectionEnd", 1)[0]
        self.assertIn(
            '    StrCmp $0 0 host_service_made\n'
            '    StrCmp $0 1 host_service_kept\n'
            '    IfFileExists "$SYSDIR\\drivers\\WDMHOST.SYS" 0 failed\n'
            '    Call CheckInstalledHostImage\n'
            '    IfErrors 0 failed\n'
            '    ; Draft wording for the maintainers.\n'
            '    StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system\'s DRIVERS folder."\n'
            '    Goto failed\n', base)
        self.assertTrue(base.startswith(
            '  StrCpy $BaseInstallError "Setup could not install the driver or register the kit."\n'))
        self.assertIn('    SetErrorLevel 2\n    Abort "$BaseInstallError"\n', base)

    def test_uninstaller_files_are_not_installer_blocks(self):
        log = ('Function: "KmdfStage"\n'
               'File: "../build/WKWDFX.EXE"->"WKWDFX.EXE" [compress] 100/200 bytes\n'
               'FunctionEnd\n'
               'Function: "un.KmdfStage"\n'
               'File: "../build/WKWDFX.EXE"->"WKWDFX.EXE" [compress] 100/200 bytes\n'
               'FunctionEnd\n'
               'Section: "Uninstall"\n'
               'File: "../build/X.EXE" [compress] 10/20 bytes\n'
               'SectionEnd\n'
               'Section: "Main"\n'
               'File: "../build/Y.SYS" [compress] 10/30 bytes\n'
               'SectionEnd\n')
        found = cn.installer_files(log)
        self.assertEqual([src for src, _, _, _ in found], ["../build/WKWDFX.EXE", "../build/Y.SYS"])


class MaximumLevels(unittest.TestCase):
    def test_compiled_maximum_levels(self):
        self.assertEqual(cn.maximum_level_options(level_log(False), False), [])
        log = level_log(True)
        self.assertEqual(cn.maximum_level_options(log, True), [])
        for old, new in (
            ("WdmMaxLevel=$R8", "WdmMaxLevel=$WdmValue"),
            ('t "WdmMaxLevel", i 0, *i .r5, *i .r4', 't "WdmMaxLevel", i 0, *i .r5, *i .r7'),
            ("WdmMaxLevel\", i 0, *i .r5", "WdmMaxLevel\", i 0, *i .r6"),
            (r"DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel", ""),
            ("WdmMaxLevel=$WdmValue", "WdmMaxLevel=0x100"),
            ("NdisMaxLevel=$NdisLevel", "NdisMaxLevel=$NdisValue"),
            ("Services\\WDMHOST\\NdisMaxLevel", "Services\\WINWDM\\NdisMaxLevel"),
            ("DeleteINIStr: [WINWDM] NdisMaxLevel", "ReadINIStr: [WINWDM] NdisMaxLevel"),
            ('Section: "Uninstall"', 'Function: "not-uninstall"'),
            ("host unregister", "host register"),
        ):
            with self.subTest(old=old):
                self.assertTrue(cn.maximum_level_options(log.replace(old, new), True))
        self.assertTrue(cn.maximum_level_options(log, False))

    def test_receipt_rejects_an_extra_ceiling_write(self):
        log = level_log(True)
        allowed = r"WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$0"
        self.assertEqual(log.count(allowed), 1)
        for name in ("WdmMaxLevel", "wdmmaxlevel"):
            extra = rf"WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\{name}=0x120"
            with self.subTest(name=name):
                altered = log.replace(allowed, allowed + "\n" + extra)
                self.assertEqual(cn.maximum_level_options(altered, True),
                                 ['compiled maximum-level operations differ in Function: "RestoreDesktopReceiptMarks"'])

    def test_cleanup_rejects_deleting_the_mark_from_another_key(self):
        log = level_log(True)
        allowed = r'RegOpenKeyExA(i 0x80000002, t "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit", i 0, i 2, *i .r3)'
        self.assertEqual(log.count(allowed), 1)
        self.assertEqual(cn.maximum_level_options(log.replace(allowed, allowed.replace("WdmKit", "ForeignKit")), True),
                         ['compiled maximum-level operations differ in Function: "NdisCleanup"'])


def deflate(raw):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(raw) + c.flush()


def installer(blocks):
    """A file blocks() reads: the signature, its two dwords, then the blocks."""
    data = b"\xef\xbe\xad\xde" + b"NullsoftInst" + b"\0" * 8
    for raw in blocks:
        z = deflate(raw)
        data += struct.pack("<I", 0x80000000 | len(z)) + z
    return data


def header(sections):
    """An inflated NSIS 3 header as section_flags() reads it: the flags, eight
    block headers, the sections (six ints and a 1024-byte name buffer each),
    then the strings."""
    strings, offsets = b"\0", []
    for name, _ in sections:
        offsets.append(len(strings))
        strings += name.encode("latin-1") + b"\0"
    soff = 4 + 64
    entries = soff + 1048 * len(sections)
    heads = [(0, 0), (soff, len(sections)), (entries, 0), (entries, 0)] + [(0, 0)] * 4
    h = struct.pack("<i", 0) + b"".join(struct.pack("<ii", *x) for x in heads)
    for (name, flags), off in zip(sections, offsets):
        h += struct.pack("<6i", off, 0, flags, 0, 0, 0) + b"\0" * 1024
    return h + strings


UNSELECTED = header([("-WINWDM base", 0x11), (cn.APPROXIMATE, 0)])


class Approximate(unittest.TestCase):
    def test_compiled_option(self):
        self.assertEqual(cn.section_flags(UNSELECTED), {"-WINWDM base": 0x11, cn.APPROXIMATE: 0})
        self.assertEqual(cn.section_flags(b"ABCD"), {})
        self.assertEqual(cn.approximate_option(LOG, UNSELECTED), [])
        self.assertEqual(cn.approximate_option(LOG, header([(cn.APPROXIMATE, 1)])),
                         ["approximate WDM section is selected by default"])
        self.assertEqual(cn.approximate_option(LOG, header([("other", 0)])),
                         ["the compiled header has no approximate WDM section"])
        self.assertTrue(cn.approximate_option(LOG.replace(
            'WriteRegDWORD:', 'SectionEnd\nWriteRegDWORD:'), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace(
            'WriteINIStr:', 'SectionEnd\nWriteINIStr:'), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('WdmApproximate=$Wdm600Level', 'WdmApproximate=0'), UNSELECTED))
        self.assertIn("un.Wdm600UndoPublish must restore the previous SYSTEM and SOFTWARE choices",
                      cn.approximate_option(LOG.replace('Function: "un.Wdm600UndoPublish"',
                                                        'Function: "un.Unrelated"'), UNSELECTED))
        self.assertIn("Wdm600UndoPublish must restore the previous SYSTEM and SOFTWARE choices",
                      cn.approximate_option(LOG.replace("=$Wdm600SoftwareBefore", "=$Wdm600Level"), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('WdmApproximate=$Approximate', 'WdmApproximate=1'), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('Uninstall\\WdmKit', 'Services\\WDMHOST'), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('SYSTEM.INI', 'WIN.INI'), UNSELECTED))
        self.assertTrue(cn.approximate_option('', UNSELECTED))
        # The supplement's VxD key: outside the section, not StaticVxD, or
        # not written at all (design record 0039, section 5, step 6).
        self.assertTrue(cn.approximate_option(LOG.replace('WriteRegStr:', 'SectionEnd\nWriteRegStr:'), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('StaticVxD=', 'Other='), UNSELECTED))
        self.assertTrue(cn.approximate_option(LOG.replace('VxD\\WKW120', 'VxD\\OTHER'), UNSELECTED))

    def test_source(self):
        text = (Path(cn.HERE) / "desktop.nsi").read_text()
        self.assertEqual(cn.approximate_source(text), [])
        for old, new in (
            ('${OrIf} $LevelSystem == "WIN95R2"\n      ${If} $Wdm95MaxBefore',
             '${OrIf} $LevelSystem == "WIN98"\n      ${If} $Wdm95MaxBefore'),
            ('${OrIf} $Approximate == 2\n        ${If} $Wdm95ApproxBefore', '${OrIf} $Approximate == 0\n        ${If} $Wdm95ApproxBefore'),
            ('WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"', ''),
            ('DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"', ''),
            ('IfErrors wdm120_ini_kept', ''),
            ('StrCmp $0 2 0 wdm120_ini_kept', 'StrCmp $0 2 0 0'),
            ('StrCmp $1 $0 0 wdm120_ini_kept', ''),
            ('IfErrors 0 wdm120_ini_kept', 'IfErrors wdm120_ini_kept'),
            ('"Wdm120Supplement" 1', '"Wdm120Supplement" 0'),
            ('"StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"', '"Other" "$SYSDIR\\WKW120\\WKW120.VXD"'),
            ('DeleteRegValue HKLM "${W120VXD}" "StaticVxD"', ''),
        ):
            with self.subTest(line=old):
                self.assertIn(old, text)
                self.assertTrue(cn.approximate_source(text.replace(old, new)))

    def test_three_way_source(self):
        text = (Path(cn.HERE) / "desktop.nsi").read_text()
        levels = (Path(cn.HERE) / "setup_levels.nsh").read_text()
        self.assertEqual(cn.wdm9x_source(text, levels), [])
        for old, new in (
            ('Call CheckWdm95Choice', ''),
            ('/SD IDYES IDYES keep_ceiling', '/SD IDNO IDYES keep_ceiling'),
            (r'FileWrite $0 "$1$\r$\n"', ''),
            ('Call RestoreWdm95Choice', ''),
            ('WdmMaxLevelValue $Wdm95MaxRecord', 'WdmMaxLevelValue $Wdm95ApproxRecord'),
            ('"Wdm120Supplement" 3', '"Wdm120Supplement" 1'),
            ('IfErrors failed\n  unregistered:', 'unregistered:'),
            ('StrCmp $2 2 start_removal failed', 'Goto start_removal'),
            ('${OrIf} $LevelSystem == "WINME"', ''),
            ('File "../build/detect/WKD*.SYS"', 'File "../build/detect/WKD00001.SYS"'),
            ('${AndIf} $InstalledWdm120 == 1', '${AndIf} $InstalledWdm120 == 2'),
            ('WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate',
             'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1'),
            ('${If} $Wdm95ApproxBefore == $Wdm95ApproxRecord\n          DeleteINIStr',
             '${If} $Wdm95ApproxBefore != $Wdm95ApproxRecord\n          DeleteINIStr'),
        ):
            with self.subTest(line=old):
                self.assertIn(old, text)
                self.assertTrue(cn.wdm9x_source(text.replace(old, new), levels))
        for old, new in (
            ('${OrIf} $WdmRequested == ""', '${OrIf} $WdmRequested != ""'),
            ('Call CreateWdm9xChoice', ''),
            ('${NSD_Check} $Wdm0', '${NSD_Check} $Wdm2'),
            ('${NSD_GetState} $Wdm2 $0', '${NSD_GetState} $Wdm1 $0'),
            ('StrCpy $Approximate 2', 'StrCpy $Approximate 1'),
            ('StrCpy $Approximate ""', 'StrCpy $Approximate 1'),
            ('"Choose reported levels."', '"Choose reported levels. Tick it only if needed."'),
            ('${NSD_CreateLabel} 6u 111u', '${NSD_CreateLabel} 6u 112u'),
            ('StrCpy $NdisNoteTop 121u', 'StrCpy $NdisNoteTop 120u'),
        ):
            with self.subTest(line=old):
                self.assertIn(old, levels)
                self.assertTrue(cn.wdm9x_source(text, levels.replace(old, new)))
        # The information line is for 98 SE and Me only.
        flat = levels.replace("\r\n", "\n")
        old = '  ${If} $LevelSystem == "WIN98SE"\n  ${OrIf} $LevelSystem == "WINME"\n    ; Draft wording for the maintainers.\n    ${NSD_CreateLabel} 6u 111u'
        self.assertIn(old, flat)
        self.assertTrue(cn.wdm9x_source(text, flat.replace(old, old.replace('"WIN98SE"', '"WIN2000"'))))

    def test_source_fixture(self):
        supplement = ('  ${If} $LevelSystem == "WIN98"\n  ${OrIf} $LevelSystem == "WIN98SE"\n'
                      '  ${OrIf} $LevelSystem == "WINME"\n'
                      '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n'
                      '    File "../build/WKW120.VXD"\n'
                      '    File "../build/W120/WKW1209.SYS"\n'
                      '    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n')
        ini = 'WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"'
        guard = ('  ${If} $LevelSystem == "WIN95"\n  ${OrIf} $LevelSystem == "WIN95R2"\n'
                 '    ${If} $Approximate == 1\n    ${OrIf} $Approximate == 2\n')
        base = 'Section "-WINWDM base"\n' + guard + '    ' + ini + '\n    ${EndIf}\n  ${EndIf}\nSectionEnd\n'
        section = 'Section /o "Report WDM 1.20 (approximate)" SecWdm120\n'
        section += supplement + '  ${EndIf}\n'
        section += '  WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1\nSectionEnd\n'
        desktop = (Path(cn.HERE) / "desktop.nsi").read_text()
        un_start = desktop.index('    ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"')
        un_end = desktop.index("    wdm120_supplement_kept:", un_start) + len("    wdm120_supplement_kept:\n")
        taken = desktop[un_start:un_end]
        uninstaller = ('Section "Uninstall"\n' + taken +
                       '  ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"\n'
                       '  IfErrors kept\n'
                       '  StrCmp $0 1 owned\n'
                       '  StrCmp $0 2 0 kept\n'
                       '  owned:\n'
                       '  ReadINIStr $1 "$WINDIR\\SYSTEM.INI" "WINWDM" "WdmApproximate"\n'
                       '  StrCmp $1 $0 0 kept\n'
                       '  ClearErrors\n'
                       '  DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"\n'
                       '  IfErrors 0 kept\n'
                       '  Abort "INI write failed"\n'
                       '  kept:\n'
                       '  DeleteRegKey HKLM "${ARP}"\nSectionEnd\n')
        start = desktop.index("!macro DefineRemove98Supplement")
        end_marker = '!insertmacro DefineRemove98Supplement "un."'
        finish = desktop.index(end_marker) + len(end_marker)
        start_cleanup = desktop.index("Function Wdm120Remove")
        cleanup = desktop[start_cleanup:desktop.index("FunctionEnd", start_cleanup) + len("FunctionEnd\n")]
        fixture = base + section + desktop[start:finish] + "\n" + cleanup + uninstaller
        self.assertEqual(cn.approximate_source(fixture), [])
        self.assertIn("the staged AVStream probe must be inside the optional 98-family block",
                      cn.approximate_source(fixture.replace('    File "../build/W120/WKW1209.SYS"\n', '')))
        self.assertIn("the uninstaller does not take the supplement back under the kit's record",
                      cn.approximate_source(fixture.replace(r'Delete "$SYSDIR\WKW120\WKW1209.SYS"', '')))
        self.assertTrue(cn.approximate_source(fixture.replace(ini, '')))
        fault = "setup's cleanup does not take back the files and folder of the placed 98-family supplement"
        for line in ('StrCmp $Wdm120Placed "1" +2', 'Call Remove98Supplement', 'IfErrors w120_clean_kept'):
            with self.subTest(removed=line):
                self.assertIn(fault, cn.approximate_source(fixture.replace(line, '', 1)))
        probe_delete = '  Delete "$SYSDIR\\WKW120\\WKW1209.SYS"\n'
        early = fixture.replace(probe_delete, '').replace('  start_removal:\n', probe_delete + '  start_removal:\n')
        self.assertIn("the uninstaller does not take the supplement back under the kit's record",
                      cn.approximate_source(early))


    def test_approximate_system_copy(self):
        text = Path(cn.HERE, "desktop.nsi").read_text(encoding="ascii")
        self.assertEqual(cn.supplement2000_source(text), [])
        write = '    WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Approximate\n'
        read = '    ReadRegDWORD $Wdm120ApproxBefore HKLM "${N51REPORTKEY}" "WdmApproximate"\n'
        remove = 'DeleteRegValue HKLM "${N51REPORTKEY}" "WdmApproximate"\n'
        prune = 'DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"\n'
        checked_delete = '        System::Call \'advapi32::RegOpenKeyExA(i 0x80000002, t "${N51REPORTKEY}", i 0, i 2, *i .r3) i .r2\'\n'
        release = '      Call Wdm120DropMark\n'
        write_fault = "setup must save the SYSTEM WdmApproximate and write it, then the kit's copy, before checking errors"
        rollback_fault = "setup must restore the prior SYSTEM WdmApproximate when the kit's copy cannot be written"
        delete_fault = "maintenance must check the SYSTEM WdmApproximate delete on NT and report errors"
        prune_fault = "maintenance must delete the SYSTEM WdmKit key only if empty on NT"
        release_fault = "maintenance must give back the kit's mark after deleting the option"

        def replace(old, new):
            self.assertEqual(text.count(old), 1)
            return text.replace(old, new)

        read_fault_check = '      StrCpy $Wdm120ApproxBefore ""\n'
        arp_delete = '        DeleteRegValue HKLM "${ARP}" "WdmApproximate"\n'
        maintenance_prune = '\n        ' + prune
        system_guard = '    ${If} ${Errors}\n      SetErrors\n    ${Else}\n'
        rollback_end = '        ${EndIf}\n        SetErrors\n      ${EndIf}\n'
        for line, fault in (
                (read, write_fault),
                (read_fault_check, write_fault),
                (write, write_fault),
                ('\n          ' + remove, rollback_fault),
                (checked_delete, delete_fault),
                ('        DeleteRegValue HKLM "${ARP}" "WdmApproximate"\n      ${EndIf}\n' + release, release_fault)):
            with self.subTest(removed=line):
                self.assertIn(fault, cn.supplement2000_source(replace(line, '')))

        fresh98 = '    WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate\n  ${Else}\n'
        self.assertIn(write_fault, cn.supplement2000_source(
            replace(fresh98, fresh98.replace('  ${Else}\n', write + '  ${Else}\n'))))

        # The kit's copy is written only after a SYSTEM write that worked.
        kit_write = '      WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate\n'
        for case, mutated in (
                ("kit's copy first", replace(write + system_guard + kit_write, kit_write + write + system_guard)),
                ("kit's copy written after a failed SYSTEM write",
                 replace(write + system_guard, write + '    ${If} 1 == 1\n')),
                ("kit's copy not written", replace(system_guard + kit_write, system_guard)),
                ("SYSTEM write error lost", replace(write + system_guard,
                                                    write + system_guard.replace('      SetErrors\n', '')))):
            with self.subTest(case=case):
                self.assertIn(write_fault, cn.supplement2000_source(mutated))

        self.assertIn(rollback_fault, cn.supplement2000_source(
            replace(rollback_end, rollback_end.replace('        SetErrors\n', ''))))

        maintenance_end = arp_delete + '      ${EndIf}\n' + release
        self.assertEqual(text.count(maintenance_end), 1)
        moved_release = replace(checked_delete, release + checked_delete).replace(
            maintenance_end, maintenance_end.removesuffix(release))
        self.assertIn(release_fault, cn.supplement2000_source(moved_release))

        self.assertIn(prune_fault, cn.supplement2000_source(replace(maintenance_prune, '\n')))
        remove_supplement = '      StrCpy $Wdm120Placed $InstalledWdm120\n      Call Wdm120Remove\n'
        start_system_delete = '      ${If} $Wdm9x != 1\n' + checked_delete
        early_remove = replace(remove_supplement, '').replace(
            start_system_delete, remove_supplement + start_system_delete)
        self.assertIn("maintenance must delete the SYSTEM option before removing the supplement record",
                      cn.supplement2000_source(early_remove))
        absent_ok = '        ${AndIf} $2 != 2\n'
        failed = ('          ; .onInstFailed gives back the mark on Abort.\n'
                  '          Call MaintenanceFailed\n')
        moved_arp = replace(maintenance_end, maintenance_end.removeprefix(arp_delete)).replace(
            checked_delete, arp_delete + checked_delete)
        for case, mutated in (
                ("missing value treated as an error", replace(absent_ok, '')),
                ("maintenance failure ignored", replace(failed, failed.splitlines(keepends=True)[0])),
                ("ARP deleted first", moved_arp)):
            with self.subTest(case=case):
                self.assertIn(delete_fault, cn.supplement2000_source(mutated))

        restore = ('        ClearErrors\n'
                   '        ${If} $Wdm120ApproxBefore != ""\n'
                   '          WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore\n'
                   '        ${Else}\n          ' + remove + '        ${EndIf}\n')
        warning = ('          MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not restore the previous '
                   'SYSTEM WdmApproximate setting. The new value may still be set." /SD IDOK\n')
        for line in (warning, '\n          ' + prune,
                     '        ${ElseIf} $Wdm120ApproxBefore == ""\n'):
            with self.subTest(removed=line):
                self.assertIn(rollback_fault, cn.supplement2000_source(replace(line, '')))
        self.assertIn(rollback_fault, cn.supplement2000_source(
            replace(restore, restore.removeprefix('        ClearErrors\n'))))
        self.assertIn(rollback_fault, cn.supplement2000_source(
            replace(restore, '        ' + remove + '        ' + prune)))
        # The SYSTEM copy is taken back only inside the failed write of the kit's copy.
        failed_kit = '      ${If} ${Errors}\n        ; A DWORD found before'
        self.assertIn(write_fault, cn.supplement2000_source(
            replace(failed_kit, failed_kit.replace('${If} ${Errors}', '${If} 1 == 1'))))

    def test_windows_2000_places_system_usbd(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        self.assertEqual(cn.supplement2000_source(text), [])

        call = '    Call PlaceSystemUsbd\n'
        for section, first_file in (
                ("SecWdm120", '    File /oname=WKW120.TMP "../build/W120/WKW120.SYS"\n'),
                ("SecNdis", '    File /oname=WKN51.TMP "../build/WKN51.SYS"\n')):
            self.assertIn(first_file, text)
            start = text.rindex(call, 0, text.index(first_file))
            missing = text[:start] + text[start + len(call):]
            late = missing.replace(first_file, first_file + call, 1)
            fault = "setup does not place USBD.SYS before the Windows 2000 stubs in " + section
            with self.subTest(section=section):
                self.assertIn(fault, cn.supplement2000_source(missing))
                self.assertIn(fault, cn.supplement2000_source(late))

        for command in ('Delete "$SYSDIR\\drivers\\usbd.sys"',
                        '!insertmacro RemoveOwnedFile "$SYSDIR\\drivers\\usbd.sys"',
                        'WriteRegStr HKLM "${ARP}" "SystemUsbd" "$SYSDIR\\drivers\\usbd.sys"',
                        'WriteRegDWORD HKLM "${ARP}" "SystemUsbd" 1'):
            with self.subTest(command=command):
                changed = text.replace('Section "Uninstall"\n',
                                       'Section "Uninstall"\n  ' + command + '\n')
                self.assertIn("setup or uninstall claims ownership of Windows' USBD.SYS",
                              cn.supplement2000_source(changed))

        guard = '  IfFileExists "$SYSDIR\\drivers\\usbd.sys" usbd_finish\n'
        sp_cab = '  StrCpy $2 "sp$2.cab"\n'
        rtm_cab = '    StrCpy $2 "driver.cab"\n'
        rename = '    Rename "$UsbdScratch\\usbd.sys" "$SYSDIR\\drivers\\usbd.sys"\n'
        for old, new, fault in (
                (guard, "", "setup does not check for Windows' USBD.SYS before looking in the cache"),
                (sp_cab, sp_cab.replace('sp$2.cab', 'driver.cab'),
                 "setup does not try the installed service pack cab before driver.cab"),
                (rtm_cab, "", "setup does not try the installed service pack cab before driver.cab"),
                (rename, rename.replace('Rename', 'CopyFiles'),
                 "setup does not move the cached USBD.SYS into place without replacement")):
            with self.subTest(line=old):
                self.assertIn(old, text)
                self.assertIn(fault, cn.supplement2000_source(text.replace(old, new, 1)))

    def test_windows_2000_rejects_broken_usbd_extraction_and_cleanup(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        expand = r"""    ExecWait '"$SYSDIR\expand.exe" "$3" -F:usbd.sys "$UsbdScratch"' $0""" + "\n"
        exit_check = '    StrCmp $0 0 0 usbd_extract_failed\n'
        warning = next((line for line in text.splitlines(keepends=True)
                        if 'MessageBox' in line and "Setup could not place Windows' own USBD.SYS" in line), "")
        cleanup = re.sub(r'^ *Call RemoveUsbdScratch\n|^ *Delete "\$UsbdScratch\\usbd\.sys"\n'
                         r'|^ *RMDir "\$UsbdScratch"\n', '', text, flags=re.M)
        for original, changed, fault in (
                (expand, text.replace(expand, "", 1), "setup does not check the USBD.SYS extraction result"),
                ("Call RemoveUsbdScratch", cleanup, "setup does not retry USBD.SYS scratch cleanup"),
                (warning, text.replace(warning, "", 1), "setup does not warn when USBD.SYS cannot be placed"),
                (exit_check, text.replace(exit_check, "", 1), "setup does not check the USBD.SYS extraction result"),
                (expand, text.replace(expand, "    nsExec::ExecToStack 'expand'\n" + expand, 1),
                 "setup uses nsExec")):
            with self.subTest(fault=fault, original=original):
                self.assertTrue(original and original in text)
                self.assertNotEqual(changed, text)
                self.assertIn(fault, cn.supplement2000_source(changed))

    def test_windows_2000_rejects_missing_usbd_safeguards(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        for line, fault in (
                ('    IfErrors usbd_extract_failed\n', "setup does not check the USBD.SYS extraction result"),
                ('  usbd_extract_failed:\n    Delete "$UsbdScratch\\usbd.sys"\n',
                 "setup does not delete failed USBD.SYS extractions before retrying"),
                ('    StrCpy $3 "$1\\i386\\$2"\n', "setup does not probe both Driver Cache layouts for each cab"),
                ('    StrCpy $3 "$1\\$2"\n', "setup does not probe both Driver Cache layouts for each cab"),
                ('  StrCpy $UsbdReserved $3\n', "setup does not track the USBD.SYS scratch directory and reservation"),
                ('    IfErrors usbd_temp_released\n',
                 "setup does not track the USBD.SYS scratch directory and reservation"),
                ('    IfErrors usbd_reservation_failed\n',
                 "setup does not retry USBD.SYS scratch cleanup"),
                ('    SetErrors\n  usbd_restore_registers:',
                 "setup does not preserve the error flag and registers when placing USBD.SYS"),
                ('      Call PlaceSystemUsbd\n      Call ConfigureNdis51Service\n',
                 "setup does not place USBD.SYS during Windows 2000 maintenance in SecNdis"),
                ('      IfErrors w2k_change_failed\n      Call PlaceSystemUsbd\n',
                 "setup does not place USBD.SYS during Windows 2000 maintenance in SecWdm120"),
                ('  usbd_retry_cleanup:\n    Call RemoveUsbdScratch\n',
                 "setup does not retry USBD.SYS scratch cleanup"),
                ('    Call AppendSetupLog\n  usbd_remove_reservation:\n',
                 "setup does not retry USBD.SYS scratch cleanup"),
                ('    Call AppendSetupLog\n  usbd_cleanup_done:\n',
                 "setup does not retry USBD.SYS scratch cleanup"),
                ('  FileSeek $1 0 END\n', "setup does not append silent USBD.SYS warnings to its log")):
            with self.subTest(line=line):
                self.assertTrue(line in text, line)
                self.assertIn(fault, cn.supplement2000_source(text.replace(line, "", 1)))

    def test_windows_2000_fast_path_must_clean_usbd_scratch(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        fast_path = r'  IfFileExists "$SYSDIR\drivers\usbd.sys" usbd_finish'
        self.assertIn(fast_path, text)
        changed = text.replace(fast_path, fast_path.replace("usbd_finish", "usbd_restore_error"), 1)
        self.assertIn("setup does not check for Windows' USBD.SYS before looking in the cache",
                      cn.supplement2000_source(changed))

    def test_windows_2000_requires_hostctl_refresh_in_maintenance(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        start = text.index('    ${If} $WdmNtAddon == 1\n      Call RefreshWdmSetupTools')
        end = text.index("    Call RemoveDeselectedComponents\n", start)
        moved = text.index("  Call RestoreDesktopReceiptMarks\n", end)
        fault = "setup does not refresh HOSTCTL and the uninstaller during native NT maintenance"
        for changed in (text[:start] + text[end:],
                        text[:start] + text[end:moved] + text[start:end] + text[moved:]):
            self.assertIn(fault, cn.supplement2000_source(changed))

        rollback = '    StrCmp $0 1 discard\n  restore_failed:'
        self.assertIn(rollback, text)
        changed = text.replace(rollback, '    Goto discard\n  restore_failed:', 1)
        # Removing the restore operation would lose HOSTCTL after a partial refresh.
        restore = r"""    System::Call 'kernel32::MoveFileExA(t "$Wdm600Stage\HOSTCTL.OLD", t "$INSTDIR\HOST\HOSTCTL.EXE", i 9) i .r0'"""
        self.assertIn(restore, changed)
        self.assertIn("native NT tool refresh must stage both files and restore HOSTCTL if the uninstaller move fails",
                      cn.supplement2000_source(changed.replace(restore, '', 1)))

    def test_windows_2000_adoption_checks_hostctl_exit(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        fault = "setup does not handle the missing USBD.SYS exit from NDIS 5.1 adoption"
        check = '  StrCmp $0 3 usbd_missing\n'
        self.assertIn(check, text)
        for replacement in ("", "  StrCmp $0 3 done\n", "  StrCmp $0 3 failed\n"):
            with self.subTest(replacement=replacement):
                self.assertIn(fault, cn.supplement2000_source(text.replace(check, replacement, 1)))
        self.assertEqual(cn.supplement2000_source(text), [])
        anchor = '  !insertmacro Ndis51Log "$4" "transact $1" "starting"\n'
        precheck = '  IfFileExists "$SYSDIR\\drivers\\usbd.sys" 0 done\n' + anchor
        self.assertIn(anchor, text)
        self.assertIn("setup checks for USBD.SYS before running NDIS 5.1 adoption",
                      cn.supplement2000_source(text.replace(anchor, precheck, 1)))

    def test_windows_2000_wdm_maintenance_must_reach_usbd_placement(self):
        text = Path(ROOT, "src", "installer", "desktop.nsi").read_text(encoding="ascii")
        guard = '    ${If} ${IsWin2000}\n    ${AndIf} $InstalledWdm120 == 2\n'
        fault = "setup does not place USBD.SYS during Windows 2000 maintenance in SecWdm120"
        self.assertIn(guard, text)
        self.assertIn(fault, cn.supplement2000_source(text.replace(guard, "    Return\n" + guard, 1)))
        nested = '    ${If} $Wdm9x == 1\n    ${AndIf} $InstalledWdm120 == 1\n'
        self.assertIn(nested, text)
        self.assertEqual(cn.supplement2000_source(text.replace(nested, nested + "      Return\n", 1)), [])

    def test_tracked_script(self):
        with open(os.path.join(ROOT, "src", "installer", "desktop.nsi"), encoding="ascii", newline="") as f:
            text = f.read()
        self.assertEqual(cn.supplement2000_source(text), [])
        text = text.replace("\r\n", "\n")
        self.assertIn("the kit's record of the 2000 supplement is not written in its block before its files",
                      cn.supplement2000_source(text.replace(
                          '    File /oname=WKW120A.TMP "../build/W120/WKW120A.SYS"\n', '')))
        self.assertIn("the uninstaller deletes WKW120A.SYS before its scan",
                      cn.supplement2000_source(text.replace('      Delete "$SYSDIR\\drivers\\WKW120A.SYS"\n', '')))
        # The record after the files; the scan not under the record; the
        # deletes before the scan; the deletes without the record.
        moved = text.replace('    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 2\n', '', 1).replace(
            '    MessageBox MB_OK|MB_ICONINFORMATION "The WDM 1.20 supplement and its loader stubs',
            '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 2\n    MessageBox MB_OK|MB_ICONINFORMATION "The WDM 1.20 supplement and its loader stubs')
        self.assertTrue(cn.supplement2000_source(moved))
        self.assertTrue(cn.supplement2000_source(text.replace('    StrCpy $Wdm120Record "2"\n', '')))
        self.assertTrue(cn.supplement2000_source(text.replace('    StrCmp $1 0 wdm120_scan_clear\n', '')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 inuse' $1", 'Nop')))
        # The error going on, the keep block not stopping, a stub deleted
        # before the scan, the scan after another component's removal, and a
        # delete not bounded by the kit's count.
        self.assertTrue(cn.supplement2000_source(text.replace(
            '    IfErrors wdm120_scan_keep\n', '    IfErrors wdm120_scan_done\n')))
        self.assertIn("the uninstaller's scan for an adopted driver does not keep the kit under the 2000 record",
                      cn.supplement2000_source(text.replace(
                          '      SetErrorLevel 2\n      Abort\n    wdm120_scan_clear:',
                          '      SetErrorLevel 2\n    wdm120_scan_clear:')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            'Section "Uninstall"\n', 'Section "Uninstall"\n  Delete "$SYSDIR\\drivers\\WKW120L.SYS"\n')))
        scan_block = text[text.index('  ${If} ${IsWin2000}\n    ; The WDM 1.20 stubs this kit placed'):
                          text.index('    wdm120_scan_done:\n    StrCpy $Wdm600Level 0\n    Call un.WdmNtPublish\n    IfErrors wdm120_delete_kept\n  ${EndIf}\n') + len('    wdm120_scan_done:\n    StrCpy $Wdm600Level 0\n    Call un.WdmNtPublish\n    IfErrors wdm120_delete_kept\n  ${EndIf}\n')]
        late = text.replace(scan_block, '').replace('  info_closed:\n', '  info_closed:\n' + scan_block)
        self.assertTrue(cn.supplement2000_source(late))
        self.assertTrue(cn.supplement2000_source(text.replace(
            '    StrCmp $Wdm120Record "2" 0 wdm120_scan_done\n', '')))
        # The count read again after the scan; the record's read error
        # going on; the count's read error going on.
        self.assertIn("the uninstaller deletes WKW120.SYS without its record", cn.supplement2000_source(text.replace(
            '    StrCmp $Wdm120Record "2" 0 wdm120_scan_done\n',
            '    StrCmp $Wdm120Record "2" 0 wdm120_scan_done\n    ReadRegDWORD $Wdm120Count HKLM "${ARP}" "Wdm120Moved"\n')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            '    IfErrors wdm120_record_unread\n', '    IfErrors wdm120_scan_done\n')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            '    IntCmp $0 100 wdm120_record_ok wdm120_record_unread 0\n',
            '    IntCmp $0 100 wdm120_record_ok wdm120_scan_done 0\n')))
        upper = '    IntCmp $0 104 wdm120_record_ok wdm120_record_ok wdm120_record_unread\n'
        self.assertIn(upper, text)
        self.assertIn("the uninstaller does not stop when the 2000 record or its count cannot be read",
                      cn.supplement2000_source(text.replace(
                          upper, '    IntCmp $0 104 wdm120_record_ok wdm120_record_ok wdm120_record_ok\n')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            "    ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 placed' $0\n", '')))
        self.assertTrue(cn.supplement2000_source(text.replace(
            '      SetErrorLevel 2\n      Abort\n    wdm120_count_read:', '      SetErrorLevel 2\n    wdm120_count_read:')))
        # Something else done between the scan and the deletes.
        self.assertTrue(cn.supplement2000_source(text.replace(
            '    StrCmp $Wdm120Record "2" 0 wdm120_scan_done\n',
            '    StrCmp $Wdm120Record "2" 0 wdm120_scan_done\n    Sleep 1000\n')))
        # The removal's mark not written, written after the scan, or kept on
        # an abort; a stub's deletion not confirmed.
        self.assertIn("the uninstaller does not mark the removal before its scan", cn.supplement2000_source(
            text.replace("    ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 mark' $5\n", '')))
        # Setup's hold of the mark: not taken, going on when another holds
        # it, the adoption told before it is given back, the cleanup keeping it.
        self.assertIn("setup does not hold the kit's mark before it places the 2000 stubs", cn.supplement2000_source(
            text.replace('    StrCmp $0 0 w2k_marked\n', '    Goto w2k_marked\n')))
        self.assertIn("setup does not hold the kit's mark before it places the 2000 stubs", cn.supplement2000_source(
            text.replace("    ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 mark' $0\n", '')))
        told, = (line for line in text.splitlines(keepends=True)
                 if line.lstrip().startswith('MessageBox') and 'wdm120 adopt SERVICE' in line)
        placed_stubs = '    StrCpy $Wdm120Moved "4"\n    Goto w2k_placed\n'
        self.assertIn(placed_stubs, text)
        moved = text.replace(told, '').replace(
            placed_stubs, placed_stubs.replace('    Goto w2k_placed\n', told + '    Goto w2k_placed\n'))
        self.assertIn("setup tells the user to adopt before it gives back the kit's mark", cn.supplement2000_source(moved))
        self.assertIn("setup's cleanup does not give back the kit's mark after the files", cn.supplement2000_source(
            text.replace('  StrCmp $Wdm120Held "1" 0 w120_clean_end\n    ClearErrors\n    DeleteRegKey HKLM "${W120MARK}"\n',
                         '  StrCmp $Wdm120Held "1" 0 w120_clean_end\n    ClearErrors\n')))
        self.assertIn("setup does not tell when it cannot take its mark away", cn.supplement2000_source(
            text.replace('    IfErrors 0 w120_clean_end\n', '')))
        self.assertIn("setup does not tell when it cannot take its mark away", cn.supplement2000_source(
            text.replace('    StrCpy $Wdm120Held ""\n    IfErrors 0 +2\n', '    StrCpy $Wdm120Held ""\n')))
        placed = "    ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 placed' $0\n"
        early = text.replace(placed, '').replace('  ${If} ${IsWin2000}\n    ; The WDM 1.20 stubs this kit placed',
                                                 '  ${If} ${IsWin2000}\n' + placed + '    ; The WDM 1.20 stubs this kit placed')
        self.assertNotEqual(early, text)
        self.assertIn("the uninstaller reads the record before it takes the kit's mark", cn.supplement2000_source(early))
        # Another removal's mark: an exit other than 0 going on, or its stop
        # taking the mark away.
        self.assertIn("the uninstaller does not stop when it cannot own the removal's mark", cn.supplement2000_source(
            text.replace('    StrCmp $5 0 wdm120_marked\n', '    Goto wdm120_marked\n')))
        # The uninstaller's hold: not recorded, given back in the section
        # before the kit's key goes, not ended with the key, or not given back
        # on a stop.
        self.assertIn("the uninstaller does not record that it holds the kit's mark", cn.supplement2000_source(
            text.replace('    wdm120_marked:\n    StrCpy $Wdm120Held "1"\n', '    wdm120_marked:\n')))
        for label in ('    wdm120_mark_failed:\n', '    wdm120_none:\n', '    wdm120_scan_keep:\n'):
            self.assertIn("the uninstaller gives back the kit's mark before it removes the record", cn.supplement2000_source(
                text.replace(label, label + '      DeleteRegKey HKLM "${W120MARK}"\n')))
        self.assertIn("the uninstaller does not end its hold after the kit's key", cn.supplement2000_source(
            text.replace('  StrCmp $Wdm120Held "1" 0 +4\n    DeleteRegKey HKLM "${W120MARK}"\n', '  StrCmp $Wdm120Held "1" 0 +4\n')))
        end = '  StrCmp $Wdm120Held "1" 0 +4\n    DeleteRegKey HKLM "${W120MARK}"\n'
        self.assertIn("the uninstaller gives back the kit's mark before it removes the record", cn.supplement2000_source(
            text.replace('  !insertmacro RemoveKitRecords\n' + end, end + '  !insertmacro RemoveKitRecords\n')))
        self.assertIn("a stopped uninstall does not give back the kit's mark", cn.supplement2000_source(
            text.replace('Function un.onUninstFailed\n  StrCmp $Wdm120Held "1" 0 +2\n    DeleteRegKey HKLM "${W120MARK}"\n',
                         'Function un.onUninstFailed\n  StrCmp $Wdm120Held "1" 0 +2\n    Nop\n')))
        # The record's removal after the stubs: the value gone, unchecked, not
        # stopping, or its count removed before it or under the same check.
        for old, new in (('    DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"\n    IfErrors 0 wdm120_record_gone\n', '    IfErrors 0 wdm120_record_gone\n'),
                         ('    IfErrors 0 wdm120_record_gone\n', '    Goto wdm120_record_gone\n'),
                         ('      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 stubs were deleted, but the kit\'s record of them could not be removed, so the kit was kept. Remove the kit again." /SD IDOK\n      SetErrorLevel 2\n      Abort\n    wdm120_record_gone:\n', '    wdm120_record_gone:\n'),
                         ('    DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"\n    IfErrors 0 wdm120_record_gone\n',
                          '    DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"\n    DeleteRegValue HKLM "${ARP}" "Wdm120Moved"\n    IfErrors 0 wdm120_record_gone\n'),
                         ('    wdm120_record_gone:\n    DeleteRegValue HKLM "${ARP}" "Wdm120Moved"\n', '    wdm120_record_gone:\n')):
            self.assertIn(old, text)
            self.assertIn("the uninstaller does not remove and check the record once the stubs are gone",
                          cn.supplement2000_source(text.replace(old, new, 1)))
        # The cleanup's record: its count removed first, or the value unchecked.
        for old, new in (('  IfErrors w120_clean_record_kept\n', ''),
                         ('  ClearErrors\n  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"\n  IfErrors w120_clean_record_kept\n  DeleteRegValue HKLM "${ARP}" "Wdm120Moved"\n',
                          '  ClearErrors\n  DeleteRegValue HKLM "${ARP}" "Wdm120Moved"\n  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"\n  IfErrors w120_clean_record_kept\n')):
            self.assertIn(old, text)
            self.assertIn("setup's cleanup does not remove the record's value, checked, before its count",
                          cn.supplement2000_source(text.replace(old, new, 1)))
        # Each of the four file checks must run under setup's mark.
        looks = ('    ${If} ${FileExists} "$SYSDIR\\drivers\\WKW120.SYS"\n',
                 '    ${OrIf} ${FileExists} "$SYSDIR\\drivers\\WKW120L.SYS"\n',
                 '    ${OrIf} ${FileExists} "$SYSDIR\\drivers\\WKW120U.SYS"\n',
                 '    ${OrIf} ${FileExists} "$SYSDIR\\drivers\\WKW120A.SYS"\n')
        fault = "setup does not check all 2000 stubs under the kit's mark before its record"
        block = ''.join(looks)
        self.assertIn(block, text)
        for look in looks:
            replacement = '    ${If} 1 = 1\n' if look == looks[0] else ''
            self.assertIn(fault, cn.supplement2000_source(text.replace(look, replacement)))
        early = text.replace(block, '    ${If} 1 = 1\n').replace(
            '  ${ElseIf} ${IsWin2000}\n', '  ${ElseIf} ${IsWin2000}\n' + block + '    ${EndIf}\n', 1)
        self.assertIn(fault, cn.supplement2000_source(early))
        start = text.index(block)
        end = text.index('    ${EndIf}\n', start) + len('    ${EndIf}\n')
        record = '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 2\n    IfErrors w2k_failed\n'
        self.assertIn(record, text)
        late = (text[:start] + text[end:]).replace(record, record + text[start:end], 1)
        self.assertIn(fault, cn.supplement2000_source(late))
        self.assertIn("the uninstaller does not keep the kit when WKW120L.SYS cannot be deleted", cn.supplement2000_source(
            text.replace('      IfFileExists "$SYSDIR\\drivers\\WKW120L.SYS" wdm120_delete_kept\n', '')))
        # Each count guard removed or its threshold changed.
        for count, name in ((4, 'WKW120A.SYS'), (3, 'WKW120U.SYS'), (2, 'WKW120L.SYS'), (1, 'WKW120.SYS')):
            line = '    IntCmp $Wdm120Count %d 0 +2 0\n      Delete "$SYSDIR\\drivers\\%s"\n' % (count, name)
            self.assertIn(line, text)
            fault = "the uninstaller deletes %s outside its count" % name
            self.assertIn(fault, cn.supplement2000_source(text.replace(
                line, '      Delete "$SYSDIR\\drivers\\%s"\n' % name)))
            self.assertIn(fault, cn.supplement2000_source(text.replace(
                line, line.replace('IntCmp $Wdm120Count %d ' % count, 'IntCmp $Wdm120Count %d ' % (count % 4 + 1)))))


ROUTE6_LOG = 'File: "../build/N51/WKN6R.SYS"->"$PLUGINSDIR\\N6RTPL.TMP" [compress] 4 bytes\n'
NETDI_PAYLOAD = (("WKN6ADPT.DLL", "N6ADPT.TMP", b"NE16"),
                 ("WKN6A32.DLL", "N6A32.TMP", b"PE32"))


def netdi_log(name, staged):
    return f'File: "../build/N51/{name}"->"$PLUGINSDIR\\{staged}" [compress] 4 bytes\n'


PROBE_LOG = 'File: "../build/WPADET.EXE"->"$PLUGINSDIR\\WPADET.EXE" [compress] 4 bytes' + "\n"


class Scratch(unittest.TestCase):
    def setUp(self):
        self.parent = tempfile.mkdtemp(prefix="nsis-parent-")
        self.build = tempfile.mkdtemp(prefix="nsis-build-")
        with open(os.path.join(self.parent, SENTINEL), "wb") as f:
            f.write(CALLER)
        with open(os.path.join(self.build, "TEST.BIN"), "wb") as f:
            f.write(b"ABCD")
        with open(os.path.join(self.build, "WPADET.EXE"), "wb") as f:
            f.write(b"PROB")
        n51 = Path(self.build) / "N51"
        n51.mkdir()
        (n51 / "WKN6R.SYS").write_bytes(b"NDIS")
        for name, _, data in NETDI_PAYLOAD:
            (n51 / name).write_bytes(data)
            (Path(self.build) / name).write_bytes(b"FAKE")
        # Another built file with the same name and size cannot satisfy the audit.
        (Path(self.build) / "WKN6R.SYS").write_bytes(b"FAKE")
        self.cng = b"CNG!"
        self.cng_id = "%d:%s" % (len(self.cng), hashlib.sha256(self.cng).hexdigest().upper())
        (Path(self.build) / "RDCCNG.SYS").write_bytes(self.cng)
        (Path(self.build) / "RDCCNG.ID").write_text(self.cng_id, encoding="ascii")
        self.ndis95_time = b"native Windows 95 NDIS stub"
        (Path(self.build) / "RDCN95.SYS").write_bytes(self.ndis95_time)
        for name, (machine, magic) in cn.WKS600_INPUTS.items():
            self.write_wks600(name, machine, magic)
        self.real = cn.compile

    def test_route_a_payload_requires_matching_image_and_identity(self):
        header = b"P:" + self.cng_id.encode("ascii") + b"\0"
        cn.route_a_cng_payload(self.build, [header, self.cng])
        for blocks in ([header, b"stale"], [b"other header", self.cng]):
            with self.assertRaisesRegex(ValueError, "lacks the current RDCCNG"):
                cn.route_a_cng_payload(self.build, blocks)

    def test_ndis95_time_payload_requires_one_current_image(self):
        header = b"installer header"
        cn.ndis95_time_payload(self.build, [header, self.ndis95_time])
        for blocks in ([header], [header, b"stale"], [header, self.ndis95_time, self.ndis95_time]):
            with self.subTest(blocks=blocks), self.assertRaisesRegex(ValueError, "RDCN95.SYS.*exactly once"):
                cn.ndis95_time_payload(self.build, blocks)

    def wkn6_inputs(self):
        for target, data in WKN6_BYTES.items():
            folder = Path(self.build) / target
            folder.mkdir(exist_ok=True)
            (folder / "WKN6.SYS").write_bytes(data)
            identity = "%d:%s" % (len(data), hashlib.sha256(data).hexdigest().upper())
            (folder / "WKN6.ID").write_text(identity, encoding="ascii")

    def test_each_target_requires_the_matching_bytes_identity_and_staged_name(self):
        self.wkn6_inputs()
        files = [("WKN6.SYS", "$Ndis620Stage", 4, 4)]
        for target, data in WKN6_BYTES.items():
            with self.subTest(target=target):
                defines = ("-DWITH_" + target,)
                log = wkn6_id_log(target)
                self.assertEqual(cn.wkn6_payload(defines, files, [data], self.build, log), [])
                self.assertTrue(cn.wkn6_payload((), files, [data], self.build, log))
                self.assertTrue(cn.wkn6_payload(defines, [], [data], self.build, log))
                self.assertTrue(cn.wkn6_payload(defines, files, [b"FAKE"], self.build, log))
                other = [("WKN6.SYS", "OTHER", 4, 4)]
                self.assertTrue(cn.wkn6_payload(defines, other, [data], self.build, log))
                self.assertTrue(cn.wkn6_payload(defines, files, [data], self.build, ""))
                (Path(self.build) / target / "WKN6.ID").write_text("4:0", encoding="ascii")
                self.assertTrue(cn.wkn6_payload(defines, files, [data], self.build, log))

    def test_the_combined_child_requires_each_target_in_table_order(self):
        self.wkn6_inputs()
        files = [("WKN6.SYS", "$Ndis620Stage", 4, 4)] * 3
        log = "".join(wkn6_id_log(target) for target in WKN6_BYTES)
        payloads = list(WKN6_BYTES.values())
        self.assertEqual(cn.wkn6_payload(cn.WKN6_DEFINES, files, payloads, self.build, log), [])
        self.assertTrue(cn.wkn6_payload(cn.WKN6_DEFINES, files, payloads[::-1], self.build, log))

    def write_wks600(self, name, machine, magic):
        image = Path(self.build) / name
        image.parent.mkdir(parents=True, exist_ok=True)
        data = bytearray(328)
        data[:2] = b"MZ"
        struct.pack_into("<I", data, 0x3c, 64)
        data[64:68] = b"PE\0\0"
        struct.pack_into("<H", data, 68, machine)
        struct.pack_into("<HHH", data, 84, 240 if machine == 0x8664 else 224, 2, magic)
        struct.pack_into("<H", data, 88 + 68, 1)
        data[-1] = ord(name[-5])
        image.write_bytes(data)
        return image

    def test_real_checks_require_all_four_wks600_inputs(self):
        self.assertEqual(len(cn.WKS600_INPUTS), 4)
        self.assertEqual(self.run_check("--wks600-inputs")[0], 0)
        for name in cn.WKS600_INPUTS:
            with self.subTest(name=name):
                path = Path(self.build) / name
                good = path.read_bytes()
                path.unlink()
                try:
                    for args in ((), ("--wks600-inputs",)):
                        with self.assertRaises(SystemExit) as error:
                            self.run_check(*args)
                        self.assertEqual(error.exception.code, 1)
                    self.assertIn(name + ": missing WKS600 input", cn.wks600_input_problems(self.build)[0])
                    self.assertEqual(self.children(), [])
                finally:
                    path.write_bytes(good)

    def test_real_checks_reject_wrong_wks600_architecture(self):
        for name, (machine, magic) in cn.WKS600_INPUTS.items():
            with self.subTest(name=name):
                wrong_machine = 0x8664 if machine == 0x014c else 0x014c
                self.write_wks600(name, wrong_machine, magic)
                [problem] = cn.wks600_input_problems(self.build)
                self.assertIn(f"{name}: PE machine {wrong_machine:#06x}, expected {machine:#06x}", problem)
                self.write_wks600(name, machine, magic ^ 0x0300)
                [problem] = cn.wks600_input_problems(self.build)
                self.assertIn(f"{name}: expected optional header magic", problem)
                self.write_wks600(name, machine, magic)

    def test_incomplete_and_non_native_stubs_are_rejected(self):
        name = "W600S/WKS600L.SYS"
        path = Path(self.build) / name
        good = path.read_bytes()
        path.write_bytes(good[:90])
        [problem] = cn.wks600_input_problems(self.build)
        self.assertIn("incomplete PE optional header", problem)
        non_native = bytearray(good)
        struct.pack_into("<H", non_native, 88 + 68, 2)
        path.write_bytes(non_native)
        [problem] = cn.wks600_input_problems(self.build)
        self.assertIn("expected a native executable", problem)

    def test_trace_stubs_are_rejected(self):
        for name, (machine, magic) in cn.WKS600_INPUTS.items():
            path = self.write_wks600(name, machine, magic)
            with path.open("ab") as f:
                f.write(b"WKS600: DriverEntry level \0")
            [problem] = cn.wks600_input_problems(self.build)
            self.assertIn(name + ": WKS600 trace image", problem)
            self.write_wks600(name, machine, magic)

    def test_compiled_wks600_bytes_must_match_the_logged_architecture(self):
        for duplicate in (False, True):
            def compile_(makensis, scratch, defines, script):
                payload, log = self.stub_payload(b"ABCD", defines, script)
                out = Path(self.build) / "DESKTOP"
                x86, amd64 = -4, -2
                if duplicate:
                    del payload[amd64]
                    start = log.index('Function: "Wdm600PayloadAmd64"')
                    log = log[:start] + log[start:].replace("[compress] 328 bytes", "[compress] 0/328 bytes", 1)
                else:
                    payload[amd64] = payload[x86]
                (out / "SETUP.EXE").write_bytes(installer(payload + [b"uninstaller"]))
                return 0, log

            cn.compile = compile_
            with patch.object(cn, "BUILDS", tuple(build for build in cn.BUILDS if build[0] == "plain")):
                code, out = self.run_check()
            self.assertEqual(code, 1, out)
            self.assertRegex(out, r"FAIL WKS600L.SYS.*" +
                             ("no earlier copy packed" if duplicate else "not a built file"))

    def test_compiled_wks600_extraction_scope_and_filename(self):
        _, log = self.wks600_payload()
        self.assertEqual(cn.wks600_payloads(log, "desktop.nsi", self.build), [])
        self.assertEqual(cn.wks600_payloads(log.replace('File: "WKS600L.SYS"',
                                                       'File: "../build/W600S/WKS600L.SYS"', 1),
                                            "desktop.nsi", self.build), [])
        extra = log.replace('Function: "Wdm600PayloadX86"', 'Function: "un.Wdm600PayloadX86"')
        self.assertTrue(any("extraction scope" in fault for fault in
                            cn.wks600_payloads(log + extra, "desktop.nsi", self.build)))
        for old, new, fault in (
            ('Function: "Wdm600PayloadAmd64"', 'Section: "Wdm600PayloadAmd64"', "extraction scope"),
            ('Function: "Wdm600PayloadX86"\n',
             'Function: "Wdm600PayloadX86"\nSetOutPath: "$Wdm600Stage"\n', "extraction scope"),
            ('$Wdm600Stage', '$PLUGINSDIR', "unexpected WKS600 destination"),
            ('->"$Wdm600Stage\\WKS600L.SYS"', '', "unexpected WKS600 destination"),
            ('->"$Wdm600Stage\\WKS600L.SYS"', '->"$Wdm600Stage\\WKS600U.SYS"',
             "unexpected WKS600 destination"),
            ('File: "WKS600L.SYS"', 'File: "../build/W600SX64/WKS600L.SYS"', "wrong WKS600 input folder"),
        ):
            with self.subTest(new=new):
                problems = cn.wks600_payloads(log.replace(old, new, 1), "desktop.nsi", self.build)
                self.assertTrue(any(fault in problem for problem in problems), problems)
        self.assertTrue(all("standalone WPA Setup packs" in problem for problem in
                            cn.wks600_payloads(log, "wpasetup.nsi", self.build)))

    def test_dummy_inputs_match_generated_ndis_detectors(self):
        cn.dummy_inputs(self.build)
        generated = Path(self.parent) / "generated-ndis"
        with patch.object(sys, "path", [cn.HERE, *sys.path]):
            generator = runpy.run_path(str(Path(cn.HERE) / "wkn51list.py"))
        generator["generate"](generated)
        generated_set = {path.name for path in (generated / "detect").glob("WKD*.SYS")}
        self.assertEqual(generated_set, {"WKD%05d.SYS" % n for n in generator["detector_numbers"]()})
        self.assertEqual(
            {path.name for path in (Path(self.build) / "N51/detect").glob("WKD*.SYS")},
            generated_set,
        )

    def test_dummy_inputs_include_both_wks600_pairs(self):
        cn.dummy_inputs(self.build)
        for name in cn.WKS600_INPUTS:
            self.assertEqual((Path(self.build) / name).read_bytes(), ("dummy input " + name).encode("ascii"))

    def tearDown(self):
        cn.compile = self.real
        shutil.rmtree(self.build, ignore_errors=True)
        shutil.rmtree(self.parent, ignore_errors=True)

    def run_check(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = cn.main(["check_nsis.py", "--makensis", "fake", "--build", self.build,
                            "--scratch", self.parent] + list(extra))
        return code, out.getvalue()

    def sentinel(self):
        with open(os.path.join(self.parent, SENTINEL), "rb") as f:
            return f.read()

    def children(self):
        return [n for n in os.listdir(self.parent) if n.startswith(cn.PREFIX)]

    def wpa_payload(self):
        build = Path(self.build)
        (build / "WKNWPAPX64").mkdir(exist_ok=True)
        (build / "WKNWPAP.SYS").write_bytes(b"X86!")
        (build / "WKNWPAPX64" / "WKNWPAP.SYS").write_bytes(b"X64!")
        ndis = Path(ROOT) / "src" / "ndis"
        files = [
            ('"../build/WKNWPAP.SYS"', b"X86!"),
            ('"../build/WKNWPAPX64/WKNWPAP.SYS"->"WKNWPA64.SYS"', b"X64!"),
            ('"../ndis/wknwpap.inf"->"WKNWPAP.INF"', (ndis / "wknwpap.inf").read_bytes()),
            ('"../ndis/wknwpa64.inf"->"WKNWPAP.INF"', (ndis / "wknwpa64.inf").read_bytes()),
        ]
        return ([data for _, data in files],
                "".join(f"File: {name} [compress] {len(data)} bytes\n" for name, data in files))

    def wks600_payload(self):
        payload, log = [], ""
        for folder, scope in (("W600S", "Wdm600PayloadX86"), ("W600SX64", "Wdm600PayloadAmd64")):
            log += f'Function: "{scope}"\n'
            for name in ("WKS600L.SYS", "WKS600U.SYS"):
                data = (Path(self.build) / folder / name).read_bytes()
                log += f'File: "{name}"->"$Wdm600Stage\\{name}" [compress] {len(data)} bytes\n'
                payload.append(data)
            log += "FunctionEnd\n"
        return payload, log

    def stub_payload(self, data, defines, script):
        log = stub_log(data, defines)
        if script == "wpasetup.nsi":
            payload, wpa_log = self.wpa_payload()
            targets = [target for target in WKN6_BYTES if "-DWITH_" + target in defines]
            loaders = [WKN6_BYTES[target] for target in targets]
            header = b"".join(stub_wkn6_identity(target).encode("ascii") + b"\0"
                              for target in targets)
            return ([header] if header else []) + [data] + loaders + payload, log + wpa_log
        header = UNSELECTED
        payload = [data]
        if "-DWITH_NDIS" in defines:
            header += b"P:" + self.cng_id.encode("ascii") + b"\0"
            payload.append(self.ndis95_time)
            log += (f'File: "../build/RDCN95.SYS"->"$NdisCompanionStage" '
                    f'[compress] {len(self.ndis95_time)} bytes\n')
            payload.append(self.cng)
            log += 'File: "../build/RDCCNG.SYS"->"$R7" [compress] 4 bytes\n'
            payload.append(b"NDIS")
            log += ROUTE6_LOG
            for name, staged, image in NETDI_PAYLOAD:
                payload.append(image)
                log += netdi_log(name, staged)
        if "-DWITH_WPA" in defines:
            payload.append(b"PROB")
            log += PROBE_LOG
        wks600, wks600_log = self.wks600_payload()
        return [header] + payload + wks600, log + wks600_log

    def test_a_passing_check_keeps_the_callers_files(self):
        self.wkn6_inputs()
        def compile_(makensis, scratch, defines, script):
            payload, log = self.stub_payload(b"ABCD", defines, script)
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(installer(payload + [b"uninstaller"]))
            return 0, log
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)
        self.assertIn("6 files, 6 matched the build", out)
        self.assertIn("8 files, 8 matched the build", out)
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

    def test_two_trailing_blocks_are_the_uninstaller(self):
        self.wkn6_inputs()
        # NSIS 3.x appends the uninstaller as a deflated block then a stored
        # one; the reader accepts any number of trailing uninstaller blocks.
        def compile_(makensis, scratch, defines, script):
            payload, log = self.stub_payload(b"ABCD", defines, script)
            tail = b"\xef\xbe\xad\xdeNullsoftInst"
            data = (installer(payload + [b"body"]) + struct.pack("<I", len(tail)) + tail)
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(data)
            return 0, log
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)

    def test_a_failing_check_keeps_the_callers_files(self):
        cn.compile = lambda makensis, scratch, defines, script: (3, "fake makensis: refused\n")
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertEqual(out.splitlines()[-1], f"check_nsis: {len(cn.BUILDS)} fault(s)")
        self.assertEqual(out.count("fake makensis: refused"), len(cn.BUILDS))
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

    def test_the_release_installers_survive_the_compiles(self):
        paths = [os.path.join(self.build, "DESKTOP", "SETUP.EXE"),
                 os.path.join(self.build, "DESKTOP", "WPA", "SETUP.EXE")]
        os.makedirs(os.path.dirname(paths[1]))
        for i, path in enumerate(paths):
            with open(path, "wb") as f:
                f.write(b"RELEASE%d" % i)

        def compile_(makensis, scratch, defines, script):
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(b"VARIANT " + " ".join(defines).encode())
            return 3, "fake makensis: refused\n"
        cn.compile = compile_
        self.run_check()
        for i, path in enumerate(paths):
            with open(path, "rb") as f:
                self.assertEqual(f.read(), b"RELEASE%d" % i)

    def test_keep_leaves_the_child_beside_the_callers_files(self):
        cn.compile = lambda makensis, scratch, defines, script: (3, "fake makensis: refused\n")
        code, out = self.run_check("--keep")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.sentinel(), CALLER)
        children = self.children()
        self.assertEqual(len(children), 1, children)
        self.assertTrue(os.path.isfile(os.path.join(self.parent, children[0], "plain.log")))
        cn.cleanup(os.path.join(self.parent, children[0]))

    def test_reader_rejects_a_payload_not_in_the_build(self):
        self.wkn6_inputs()
        def compile_(makensis, scratch, defines, script):
            payload, log = self.stub_payload(b"BAD!", defines, script)
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(installer(payload + [b"uninstaller"]))
            return 0, log
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertEqual(out.splitlines()[-1], f"check_nsis: {len(cn.BUILDS)} fault(s)")
        self.assertEqual(out.count("the installer packs nothing this build made"), len(cn.BUILDS))
        self.assertEqual(self.sentinel(), CALLER)

    def test_reader_rejects_x86_bytes_for_the_amd64_door(self):
        for duplicate in (False, True):
            with self.subTest(duplicate=duplicate):
                def compile_(makensis, scratch, defines, script):
                    payload, log = self.wpa_payload()
                    if duplicate:
                        del payload[1]
                        log = log.replace('->"WKNWPA64.SYS" [compress] 4 bytes',
                                          '->"WKNWPA64.SYS" [compress] 0/4 bytes')
                    else:
                        payload[1] = payload[0]
                    out = Path(self.build) / "DESKTOP" / "WPA" / "SETUP.EXE"
                    out.write_bytes(installer(payload + [b"uninstaller"]))
                    return 0, "Using zlib compression.\n" + log

                cn.compile = compile_
                with patch.object(cn, "BUILDS", cn.BUILDS[:1]):
                    code, out = self.run_check()
                self.assertEqual(code, 1, out)
                self.assertRegex(out, r"FAIL WKNWPAP\.SYS .*not a built file")
                self.assertIn("4 files, 3 matched the build", out)

    def test_route6_payload_in_each_variant(self):
        cases = (("WKN6R.SYS", "N6RTPL.TMP", b"NDIS"),) + NETDI_PAYLOAD
        for name, staged, image in cases:
            for kind, fault in (
                    ("omit", "missing or renamed " + name),
                    ("direct", "missing or renamed " + name),
                    ("substitute", re.escape(name) + r" .*not a built file"),
                    ("forbidden", name + " must be omitted")):
                with self.subTest(name=name, kind=kind):
                    self.check_route6_payload(name, staged, image, kind, fault)

    def check_route6_payload(self, name, staged, image, kind, fault):
        self.wkn6_inputs()
        entry = netdi_log(name, staged)
        def compile_(makensis, scratch, defines, script):
            payload, log = self.stub_payload(b"ABCD", defines, script)
            if "-DWITH_NDIS" in defines:
                if kind == "omit":
                    payload.remove(image)
                    log = log.replace(entry, "")
                if kind == "direct":
                    log = log.replace(f'->"$PLUGINSDIR\\{staged}"', "")
                if kind == "substitute":
                    payload[payload.index(image)] = b"FAKE"
            elif kind == "forbidden":
                payload.append(image)
                log += entry
            out = Path(self.build) / "DESKTOP"
            if script == "wpasetup.nsi":
                out /= "WPA"
            (out / "SETUP.EXE").write_bytes(installer(payload + [b"uninstaller"]))
            return 0, log

        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        affected = sum(("-DWITH_NDIS" in defines) == (kind != "forbidden")
                       for _, defines, _ in cn.BUILDS)
        self.assertEqual(len(re.findall(fault, out)), affected, out)

    def test_reader_checks_the_probe_in_the_plugin_directory(self):
        def compile_(makensis, scratch, defines, script):
            out = os.path.join(self.build, "DESKTOP", "SETUP.EXE")
            if "-DWITH_WPA" not in defines:
                return 1, "outside this test"
            with open(out, "wb") as f:
                payload, log = self.stub_payload(b"ABCD", defines, script)
                payload[payload.index(b"PROB")] = b"FAIL"
                f.write(installer(payload + [b"uninstaller"]))
            return 0, log
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertRegex(out, r"FAIL WPADET.EXE .*not a built file")

    def test_variants_include_standalone_and_both_defines(self):
        self.assertEqual(cn.BUILDS[0], ("wpa-setup", (), "wpasetup.nsi"))
        for target in WKN6_BYTES:
            self.assertIn(("wpa-setup-" + target.lower(), ("-DWITH_" + target,), "wpasetup.nsi"), cn.BUILDS)
        self.assertIn(("wpa-setup-all", cn.WKN6_DEFINES, "wpasetup.nsi"), cn.BUILDS)
        self.assertIn(("wpa", ("-DWITH_NDIS", "-DWITH_WPA", "-DKMDF_OWN_PAIR"), "desktop.nsi"), cn.BUILDS)
        self.assertIn(("wpa-held", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"), cn.BUILDS)

    def test_dummy_inputs_include_all_wpa_programs(self):
        cn.dummy_inputs(self.build)
        for name in ("WKWPA.EXE", "WKWPASVC.EXE", "WPADET.EXE", "WKNWPAP.SYS", "WKNWPA.VXD"):
            with open(os.path.join(self.build, name), "rb") as f:
                self.assertEqual(f.read(), ("dummy input " + name).encode("ascii"))

    def test_dummy_inputs_include_the_route6_template(self):
        cn.dummy_inputs(self.build)
        image = Path(self.build) / "N51" / "WKN6R.SYS"
        self.assertEqual(image.read_bytes(), b"dummy input N51/WKN6R.SYS")

    def test_cleanup_refuses_a_folder_the_check_did_not_make(self):
        with self.assertRaises(ValueError):
            cn.cleanup(self.parent)
        self.assertEqual(self.sentinel(), CALLER)


if __name__ == "__main__":
    argv = sys.argv[:1] if sys.argv[1:] == ["selftest"] else sys.argv
    r = unittest.main(argv=argv, exit=False, verbosity=1,
                      testRunner=unittest.TextTestRunner(stream=sys.stdout)).result
    sys.exit(0 if r.wasSuccessful() else 1)
