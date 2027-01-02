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
import importlib.util
import contextlib
import hashlib
import io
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


# The supplement refresh and its recovery (record 0179, section 3.4).
NAMED = 'WriteRegStr: HKLM\\System\\CurrentControlSet\\Services\\VxD\\WKW120\\StaticVxD='
SIDE, STATIC = NAMED + '$WINDIR\\WINWDM\\WKW120S.VXD\n', NAMED + '$SYSDIR\\'
MARK = 'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\Wdm600Files=1\n'
REFRESH = ('Function: "Refresh98Supplement"\n' + 2 * SIDE + MARK +
           2 * (STATIC + 'WKW120\\WKW120.VXD\n') + 'FunctionEnd\n')
RECOVER = 'Function: "Recover98Supplement"\n' + STATIC + 'WKW120\\WKW120.VXD\n' + 'FunctionEnd\n'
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
       + REFRESH + RECOVER +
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


def level_log():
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
Function: "FinishNativeAddon"
{remove_records}
FunctionEnd
Section: "Uninstall"
ReadRegStr $9 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\HostService
ExecWait: ""$INSTDIR\HOST\HOSTCTL.EXE" host unregister" (->$0)
Call "un.RemoveWdm95Ceiling"
{remove_records}
SectionEnd
'''
    log += r"""Function: "ReadMaintenance"
ReadINIStr $0 [WINWDM]:WdmMaxLevel from $WINDIR\SYSTEM.INI
ReadRegDWORD $0 HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel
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
FunctionEnd
"""
    records = ('DeleteRegValue: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmMaxLevelValue\n'
               'DeleteRegValue: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmMaxLevelWritten')
    return log.replace('{remove_records}', records)


class InstallerConstantStrings(unittest.TestCase):
    def test_rejects_backslash_before_a_constant(self):
        cases = (
            ('setup.nsi', r'  StrCpy $0 "\${RESTART}"', "StrCpy"),
            ('extra.nsh', r"  strcpy $0 '\${RESTART} suffix' 5", "strcpy"),
            ('extra.nsh', r'  MessageBox MB_OK "\${RESTART} now" /SD IDOK', "MessageBox"),
            ('extra.nsh', '  Abort \x60\\${RESTART}\x60', "Abort"),
            ('extra.nsh', r'  DetailPrint "\${RESTART}"', "DetailPrint"),
            ('extra.nsh', '  StrCpy $0 \\\n' r'    "\${RESTART}"', "StrCpy"),
            ('extra.nsh', r'  retry: StrCmp $0 "\${name}" 0 done', "StrCmp"),
            ('extra.nsh', r'  ${If} $0 != "\${RESTART}"', "${If}"),
            ('extra.nsh', r'  Push "\${X}"', "Push"),
            ('extra.nsh', r'  Push "\${X} now"', "Push"),
            ('extra.nsh', r'  WriteRegStr HKLM "${ARP}" "Value" "\${X}"', "WriteRegStr"),
            ('extra.nsh', r'  !define X "\${Y}"', "!define"),
            ('extra.nsh', r'  StrCpy $0 \${X}', "StrCpy"),
            ('extra.nsh', r'  Abort "Setup aborted: \${X}"', "Abort"),
            ('extra.nsh', r'  MessageBox MB_OK "Note: \${X}"', "MessageBox"),
            ('extra.nsh', r'  Push "Setup aborted: \${X}"', "Push"),
        )
        with tempfile.TemporaryDirectory() as folder:
            installer = Path(folder)
            for name, command, instruction in cases:
                with self.subTest(command=command):
                    path = installer / name
                    path.write_text(f"; fixture\n{command}\n", encoding="ascii")
                    with self.assertRaisesRegex(ValueError, rf"{re.escape(name)}:2: .*{re.escape(instruction)}"):
                        cn.check_installer_constant_strings(installer)
                    path.unlink()

    def test_accepts_paths_comments_and_expanded_constants(self):
        with tempfile.TemporaryDirectory() as folder:
            installer = Path(folder)
            (installer / "setup.nsi").write_text(
                r"""StrCpy $0 "$INSTDIR\${name}"
MessageBox MB_OK "Check $INSTDIR\${name}"
DetailPrint "$INSTDIR\${name}"
DetailPrint "\${name}.sys"
Abort "${RESTART}" ; "\${RESTART}"
; Abort "\${RESTART}"
# MessageBox MB_OK "\${RESTART}"
StrCmp $0 "\${name}.sys" 0 done
StrCmp $0 $INSTDIR\${name} 0 done # \${X}
Abort "Check $\"$INSTDIR\${name}$\""
""", encoding="ascii")
            cn.check_installer_constant_strings(installer)

    def test_check_rejects_a_bad_include_before_compiling(self):
        with tempfile.TemporaryDirectory() as folder:
            installer = Path(folder)
            (installer / "extra.nsh").write_text(r'Abort "\${RESTART}"', encoding="ascii")
            out = io.StringIO()
            with patch.object(cn, "HERE", folder), patch.object(cn, "compile") as compile_:
                with contextlib.redirect_stdout(out), self.assertRaises(SystemExit) as error:
                    cn.check("makensis", installer / "build", installer, dummy=True)
            self.assertEqual(error.exception.code, 1)
            self.assertIn("extra.nsh:1:", out.getvalue())
            compile_.assert_not_called()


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
            (1, "Function DetectLevelSystem", "Call AppendSetupLog"),
            (1, "Function InvalidLevels", "Call AppendSetupLog"),
            (2, "Function InvalidKmdf", "Call AppendSetupLog"),
            (2, "Function KmdfConfigure", "Call AppendSetupLog"),
            (0, "    log_retire_unsure:", "Call un.AppendSetupLog"),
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


    def test_registry_durability_is_the_last_install_section(self):
        desktop, kmdf, kmdf98 = self.scripts()
        changed = desktop.replace('Section "Uninstall"', 'Section "-Extra"\nSectionEnd\nSection "Uninstall"', 1)
        self.assertTrue(cn.kmdf98_source(changed, kmdf, kmdf98))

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


    def test_route_is_written_last(self):
        desktop, kmdf, kmdf98 = self.scripts()
        route = '  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route" "own"\n'
        self.assertEqual(kmdf98.count(route), 1)
        active = '  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild" "${KMDFV_BUILD}"\n'
        changed = kmdf98.replace(route, "", 1).replace(active, route + active, 1)
        self.assertTrue(cn.kmdf98_source(desktop, kmdf, changed))

    def test_windows_95_shares_the_installation(self):
        """Record 0123, section 5: the same installation, 95's own values."""
        desktop, kmdf, kmdf98 = self.scripts()
        for script, old, new in (
            # Each system's insertion.
            (2, '  !define KMDFV 95\n', '  !define KMDFV 96\n'),
            # The 98 family's service, registration and PELDR fields stay its own.
            (2, '!if "${KMDFV}" == "98"\n  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrEntryRva"',
             '  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrEntryRva"'),
            (2, '!if "${KMDFV}" == "98"\n  !insertmacro ${action} Str "${KMDF98_VERSIONS}',
             '  !insertmacro ${action} Str "${KMDF98_VERSIONS}'),
            # The VxD's own folder, as it reads it.
            (2, '"${KMDF95_VXD_KEY}" "StaticVxD"', '"${KMDF95_VXD_KEY}" "Other"'),
            # The change of route asks for the restart that applies it.
            (2, '  ${OrIf} $Kmdf98RouteWas != "own"\n', ""),
            # Dispatch, availability and no level raise.
            (1, "      Call Kmdf95Install\n", ""),
            (1, '    StrCpy $KmdfOwnArch "x86-95"\n', ""),
            (1, '    ${OrIf} $KmdfOwnArch == "x86-98"\n      ${If} $KmdfNeedsLevel600 != 1',
             '    ${OrIf} $KmdfOwnArch == "x86-98"\n    ${OrIf} $KmdfOwnArch == "x86-95"\n'
             '      ${If} $KmdfNeedsLevel600 != 1'),
            (1, '  ${OrIf} $KmdfOwnArch == "x86-98"\n  ${OrIf} $KmdfOwnArch == "x86-95"\n    Return',
             '  ${OrIf} $KmdfOwnArch == "x86-98"\n    Return'),
            # The 98 family's supplement rule does not remove 95's pair.
            (0, '  ${AndIf} $KmdfOwnArch != "x86-95"\n    ${IfNot} ${SectionIsSelected} ${SecWdm120}',
             '    ${IfNot} ${SectionIsSelected} ${SecWdm120}'),
            (0, '!include "../build/KMDF95/KMDF95.NSH"', '!include "../build/KMDF95/OTHER.NSH"'),
            # An upgrade publishes first and retires the old build only after.
            (2, '    !insertmacro Kmdf98Put install_next "Kmdf98Next"', '    Call Kmdf98Remove\n    !insertmacro Kmdf98Put install_next "Kmdf98Next"'),
            (2, '    ; selected again leaves the list.\n    Call Kmdf98Settle\n',
             '    ; selected again leaves the list.\n'),
            # A failed commit puts the selection back.
            (2, '      Call Kmdf98RestoreSelection\n', ''),
            (2, '  StrCmp $1 $Kmdf98ActiveWas 0 bad\n', ''),
            (2, '      ${If} $0 != ""\n        StrCpy $KmdfResult "Setup could not put back', '      ${If} 0 == 1\n        StrCpy $KmdfResult "Setup could not put back'),
            # The incoming build is checked beside a record too.
            (2, '  Push "${KMDF95_BUILD}"\n  Call Kmdf98Owned\n', ''),
            (2, '      StrCmp $0 0 0 foreign_key\n', '      StrCmp $0 1 foreign_key\n'),
            # Removal: flushed before images; a key that stays keeps the record.
            (2, '    Call ${prefix}Kmdf98FlushKey\n    StrCmp $0 0 0 selection_kept\n', '    Nop\n'),
            (2, '  Call ${prefix}Kmdf98KeyExists\n  ${If} $0 != 0\n    StrCpy $0 "Setup could not delete or read',
             '  Call ${prefix}Kmdf98KeyExists\n  ${If} $0 == 1\n    StrCpy $0 "Setup could not delete or read'),
            # An unreadable key is never absent; the selection decides the
            # settle; checks before writes.
            (2, '  ${ElseIf} $0 == 2\n    StrCpy $0 0\n  ${Else}\n    StrCpy $0 -1\n', '  ${Else}\n    StrCpy $0 0\n'),
            (2, '  ${AndIf} $5 != $1\n  ${AndIf} $5 == $7\n', '  ${AndIf} $5 == "never"\n'),
            (2, '  StrCpy $KmdfResult ""\n  Push "${KMDF98_CONTROL}"\n  Call Kmdf98KeyExists\n  ${If} $0 == 1\n'
                '    Push "${KMDF98_CONTROL}"\n    Call Kmdf98FlushKey\n',
             '  StrCpy $KmdfResult ""\n  Push "${KMDF98_CONTROL}"\n  Call Kmdf98KeyExists\n  ${If} $0 == 1\n'),
            (2, '  StrCpy $6 $0\n  !insertmacro Kmdf98Get "${prefix}" remove_get_route2 $0 "${KMDF98_CONTROL}" "Route" unread\n'
                '  StrCmp $6 1 selection_ours selection_done',
             '  StrCmp $0 1 selection_ours selection_done'),
            # A value that cannot be read is not absent; symbols
            # defined before the gate that asks for them; NT asks nothing of 9x.
            (2, '  Call ${prefix}Kmdf98ValueGone\n  StrCmp $0 1 0 ${fail}\n', ''),
            (2, '    StrCmp $0 1 0 unread\n    StrCpy $2 0\n', '    StrCpy $2 0\n'),
            (2, '    !insertmacro Kmdf98Get "${prefix}" remove_get_retired2 $5 "${KMDF98_KIT}" "Kmdf98Retired" unread\n  next_listed:\n', '  next_listed:\n'),
            (2, '  ${If} "$3$0" == "11"\n', '  ${If} 1 == 1\n'),
            (2, '      Call Kmdf98WriteRetired\n      StrCmp $0 "" 0 unlisted\n', ''),
            (2, '      !insertmacro Kmdf98Drop "" install_replaced "Kmdf98Replaced" unwritten\n', ''),
            (2, '    StrCmp $0 -2 unread\n    StrCpy $Kmdf98Made $0\n', '    StrCpy $Kmdf98Made $0\n'),
            (0, '  Call un.Kmdf98ReadRecord\n  ${If} $KmdfResult != ""\n', '  Call un.Kmdf98ReadRecord\n  ${If} 0 == 1\n'),
            (0, '    ${If} $Kmdf98Record != ""\n      Call un.Kmdf98KeepLeftover\n', '    ${If} 1 == 1\n      Call un.Kmdf98KeepLeftover\n'),
            (1, '  Call ${prefix}Kmdf98ReadRecord\n  StrCmp $KmdfResult "" +2\n    Return\n', '  Call ${prefix}Kmdf98ReadRecord\n'),
            (0, '    !define KMDF_OWN_9X\n', ''),
            (0, '  ${OrIf} $LevelSystem == "WINME"\n    Call un.Kmdf98Adopt', '  ${OrIf} 1 == 1\n    Call un.Kmdf98Adopt'),
            (2, '  Push "${KMDF95_BUILD}"\n  Call Kmdf98Owned\n  StrCmp $0 1 0 foreign\n  Return\n  foreign:',
             '  Return\n  foreign:'),
            (2, '  ${OrIf} $6 > 258\n', ''),
            (2, '    StrCmp $5 1 0 static_bad\n', ''),
            (2, '  StrCmp $0 -1 selection_kept\n', ''),
            (1, 'Function KmdfRoutePage\n  Call KmdfPreflight\n', 'Function KmdfRoutePage\n'),
            (1, '  ${If} $KmdfExplicit == 1\n  ${OrIf} $Kmdf98Record == "installed"\n',
             '  ${If} $Kmdf98Record == "installed"\n'),
            # Failures stop before the replaced value goes; the list is
            # read back.
            (2, '      Push "${KMDF98_KIT}"\n      Call Kmdf98FlushKey\n      ${If} $0 != 0\n', '      ${If} 0 == 1\n'),
            (2, '  Call Kmdf98FlushKey\n  StrCmp $0 0 done\n', '  Call Kmdf98FlushKey\n  Goto done\n'),
            (2, '    StrCmp $2 $1 0 unwritten\n', ''),
            # Setup never deletes an image itself; it queues them in
            # WININIT.INI, reads the file again and logs a lost write; a build
            # whose images are queued is refused before any write; every run
            # sweeps the list; the list stays the record's; the rollback keeps
            # the new build; a removal's record finishes on later runs.
            (2, '  Delete "$2\\WDFLDR.N16"\n  Delete "$2\\WDFLDR.O15"\n', '  Delete "$2\\WDFLDR.SYS"\n  Delete "$2\\WDFLDR.O15"\n'),
            (2, '  IfErrors unheld\n  Delete /REBOOTOK "$1"\n  FileClose $2\n', '  IfErrors unheld\n  Delete "$1"\n'),
            (2, '  confirm:\n  Push $1\n  Call ${prefix}Kmdf98Queued\n  StrCmp $0 1 out\n', '  confirm:\n  Goto out\n'),
            (2, '    StrCmp $6 "=$1" queued_hit\n', ''),
            (2, '    Call ${prefix}Kmdf98Queued\n    StrCmp $0 2 sweep_next\n    StrCmp $0 -1 sweep_next\n    ; Deleted', '    ; Deleted'),
            (2, '    StrCpy $0 0\n    Goto out\n  given:\n', '    Goto out\n  given:\n'),
            # A move is no deletion, and the last line that names a file decides.
            (2, '    StrCpy $0 2\n    StrCpy $6 $5 4\n', '    StrCpy $6 $5 4\n'),
            (2, '    StrCpy $0 1\n    Goto queued_line\n', '    StrCpy $0 1\n    Goto queued_close\n'),
            (2, '  Call Kmdf98Is9x\n  StrCmp $0 1 0 no\n', ''),
            (0, '    ${EndIf}\n    Call Kmdf98AskRestart\n', '    ${EndIf}\n'),
            (0, '      Call Kmdf98SweepKept\n', '      StrCpy $0 ""\n'),
            (2, '  !insertmacro Kmdf98Get "" kept_get_next $Kmdf98Incoming "${KMDF98_KIT}" "Kmdf98Next" unread\n', '  StrCpy $Kmdf98Incoming ""\n'),
            (2, '    StrCmp $6 "$1=" queued_hit\n', ''),
            (0, '    Pop $Kmdf98Record\n', ''),
            (2, '    !insertmacro Kmdf98Put repair_restart "Kmdf98Restart" "1" failed\n', ''),
            (2, '    StrCmp $6 "$2=" queued_hit queued_line\n', '    Goto queued_line\n'),
            (2, '      StrCmp $5 "[rename]" 0 queued_line\n', ''),
            (2, '  Push "$2\\WDFLDR.SYS"\n  Call ${prefix}Kmdf98QueueFile\n', '  Push "$2"\n  Call ${prefix}Kmdf98QueueFile\n'),
            (2, '  Call ${prefix}Kmdf98WriteRetired\n  StrCmp $0 "" 0 out\n  DeleteRegKey',
             '  DeleteRegKey'),
            (2, '    StrCmp $6 $Kmdf98Incoming sweep_next\n', ''),
            (2, '    IfFileExists "$2\\WDFLDR.SYS" sweep_there\n', ''),
            (2, '      StrCmp $Kmdf98Defer 1 sweep_next\n      Push "$2\\WDFLDR.SYS"\n      Call ${prefix}Kmdf98QueueFile\n',
             '    sweep_there:\n'),
            (2, '    ${ElseIf} $2 != $Kmdf98Incoming\n', '    ${Else}\n'),
            (2, '  Call Kmdf98Sweep\n  StrCmp $0 "" 0 kept\n', ''),
            (2, '  Push "${KMDF98_BUILD}"\n  Call Kmdf98BuildPending\n', ''),
            (2, '  Push "${KMDF95_BUILD}"\n  Call Kmdf98BuildPending\n', ''),
            (2, '    ${OrIf} $Kmdf98Pending == 1\n', ''),
            (1, '!ifdef KMDF_OWN_98 | KMDF_OWN_95\n  ${OrIf} $Kmdf98Pending == 1\n!endif', ''),
            (2, '  ${OrIf} $R2 == "retired"\n  ${OrIf} $R3 == ""\n    StrCmp $R7 "" 0 bad\n',
             '  ${OrIf} $R2 == "retired"\n  ${OrIf} $R3 == ""\n    StrCmp $R7 "" 0 bad\n    StrCpy $R5 ""\n'),
            (1, '    ${ElseIf} $KmdfInstalled == ""\n    ${AndIf} $0 != "retired"\n', '    ${ElseIf} $KmdfInstalled == ""\n'),
            (0, '  ${If} $Kmdf98Record != "retired"\n', '  ${If} $Kmdf98Record != "never"\n'),
            (2, '    ${If} $Kmdf98Record == "retired"\n      StrCpy $Kmdf98Record ""\n    ${EndIf}\n  ${EndIf}\n',
             '  ${EndIf}\n'),
            (2, '  ${OrIf} $0 == "retired"\n  ${OrIf} $KmdfLegacyPrior != ""\n    StrCpy $Kmdf98New 1',
             '  ${OrIf} $KmdfLegacyPrior != ""\n    StrCpy $Kmdf98New 1'),
            # The incoming build never queued by the settling and read
            # again before the selection; an unreadable queue counts as named;
            # no deletion without the protective handle; an uninstall keeps the
            # list past the kit's key; an empty build folder is reused.
            (2, '  ${If} $7 != ""\n  ${AndIf} $7 != $Kmdf98Incoming\n', '  ${If} $7 != ""\n'),
            (2, '  ; Read again after the settling, which may have written WININIT.INI.\n  Push "${KMDFV_BUILD}"\n'
                '  Call Kmdf98BuildPending\n', '  ; Read again after the settling, which may have written WININIT.INI.\n'),
            (2, '  StrCpy $Kmdf98Step "check the deletion queue"\n  StrCpy $WininitNone 0\n  Push "${KMDFV_BUILD}"\n  Call Kmdf98BuildPending\n',
             '  StrCpy $Kmdf98Step "check the deletion queue"\n'),
            (2, '  StrCmp $3 "none" queued_out\n  StrCpy $0 -1\n',
             '  StrCmp $3 "none" queued_out\n'),
            (2, '  StrCmp $3 "" queued_out\n', ''),
            (2, '  StrCmp $0 0 0 pending\n', '  StrCmp $0 1 pending\n'),
            (2, '  FileOpen $2 "$1" r\n  IfErrors unheld\n', '  FileOpen $2 "$1" r\n'),
            (2, '    WriteRegStr ${KMDF98_HROOT} $3 "Builds" $2\n', ''),
            (2, '    Call ${prefix}Kmdf98LeftKey\n    StrCpy $3 $0\n', '    StrCpy $3 "${KMDF98_LEFT}"\n'),
            (2, '  StrCpy $Kmdf98Incoming "${KMDFV_BUILD}"\n  Call Kmdf98Adopt\n', '  StrCpy $Kmdf98Incoming "${KMDFV_BUILD}"\n'),
            (2, '  StrCpy $Kmdf98Incoming ""\n  Call ${prefix}Kmdf98Adopt\n', '  StrCpy $Kmdf98Incoming ""\n'),
            (0, '    Call un.Kmdf98KeepLeftover\n', ''),
            (0, '  Call un.Kmdf98Adopt\n', ''),
            (0, '    Call Kmdf98Adopt\n    ${If} $KmdfRemoveRequested', '    ${If} $KmdfRemoveRequested'),
            (2, '  Call Kmdf98LeftKey\n  ReadRegStr $0 ${KMDF98_HROOT} $0 "Builds"\n', ''),
            # A read failure is not the end of the file; a ticked KMDF
            # leaves a removal's record to its section; a failed handoff keeps
            # the kit; staging names keep a folder foreign; StaticVxD a REG_SZ.
            (2, '      StrCmp $8 $7 queued_close queued_bad\n', '      Goto queued_close\n'),
            (2, '  FileSeek $3 0 END $7\n', ''),
            (0, '    Goto removal_done\n  ${EndIf}\n  ${IfNot} ${SectionIsSelected} ${SecKmdf}\n',
             '    Goto removal_done\n  ${EndIf}\n  ${If} 1 == 1\n'),
            (0, '  ${AndIf} $Kmdf98Record != "removing"\n', ''),
            (0, '  Call Kmdf98ReadRecord\n  Call KmdfMaintenanceResult\n', '  Call Kmdf98ReadRecord\n'),
            (1, '    ${OrIf} $Kmdf98Record == "removing"\n', ''),
            (2, '    !insertmacro Kmdf98Put remove_mark "Kmdf98Setup" "removing" record_unwritten\n', ''),
            (2, '  StrCmp $0 -1 failed\n', ''),
            (0, '!define MUI_PAGE_CUSTOMFUNCTION_SHOW Kmdf98RestartAsked\n', ''),
            (0, '  Call Kmdf98RestartAsked\nFunctionEnd\n', 'FunctionEnd\n'),
            (0, '      ${OrIf} $Kmdf98Record == "removing"\n', ''),
            (1, '    Call Kmdf98ReadRecord\n    ${If} $KmdfResult != ""\n', '    Call Kmdf98ReadRecord\n    ${If} 0 == 1\n'),
            (2, '  !insertmacro Kmdf98Put commit_restart "Kmdf98Restart" "1" failed\n', ''),
            (0, '      Call un.Kmdf98KeepLeftover\n      ${If} $KmdfResult != ""\n        Abort "$KmdfResult"\n      ${EndIf}\n',
             '      Call un.Kmdf98KeepLeftover\n'),
            (2, '      StrCpy $KmdfResult "Setup could not keep the KMDF record', '      StrCpy $1 "Setup could not keep the KMDF record'),
            (2, '    StrCmp $2 "\\" 0 +2\n      StrCpy $2 "/"\n', ''),
            (2, '      IfFileExists "$INSTDIR\\KMDF\\$R0\\WDFLDR.O15" bad\n', ''),
            (2, '  StrCpy $Kmdf98Step "save the KMDF record"\n  !insertmacro Kmdf98Flush "${KMDF98_KIT}"\n', ''),
            (2, '    !insertmacro Kmdf98CutFile WDF01000.SYS', '    Nop ;'),
            (2, '  ${If} $4 != 0\n  ${OrIf} $5 != 1\n    Goto static_bad\n', ''),
            # A failed next-build write in the rollback moves nothing
            # more; one spelling for the cleanup subkey; FileSeek's -1; an
            # explicit removal's failure; the 95 uninstall order.
            (2, '  GetFullPathName /SHORT $1 $INSTDIR\n', ''),
            (2, '  StrCmp $7 -1 queued_bad\n', ''),
            (2, '      StrCmp $8 -1 queued_bad\n', ''),
            (2, '  StrCmp $8 0 0 queued_bad\n', ''),
            (2, '  StrCmp $0 $1 +3\n    Push $0\n    Call ${prefix}Kmdf98AdoptKey\n', ''),
            (0, '      ${If} $KmdfRemoveRequested == 1\n      ${OrIf} $Kmdf98Record == "removing"\n        Call KmdfMaintenanceResult\n      ${EndIf}\n', ''),
            # Every write and delete of the record on the ownership
            # paths checked; the short form of a path whose file is gone.
            (2, '  kmdf98_put_${tag}:\n  IfErrors ${fail}\n', '  kmdf98_put_${tag}:\n'),
            (2, '  StrCmp $0 1 kmdf98_dropped_${tag}\n  SetErrors\n', '  Goto kmdf98_dropped_${tag}\n'),
            (2, '!insertmacro Kmdf98Put settle_next "Kmdf98Next" $1 unwritten',
             'WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Next" $1'),
            (2, '!insertmacro Kmdf98Put rollback_build "Kmdf98Build" $Kmdf98Old rollback_reported',
             'WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build" $Kmdf98Old'),
            (2, '!insertmacro Kmdf98Drop "" rollback_replaced "Kmdf98Replaced" rollback_reported',
             'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Replaced"'),
            (2, '!insertmacro Kmdf98Drop "${prefix}" final_setup "Kmdf98Setup" record_unwritten',
             'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"'),
            (2, '!insertmacro Kmdf98Put remove_retired "Kmdf98Setup" "retired" record_unwritten',
             'WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup" "retired"'),
            (2, '      StrCpy $2 "$2$5"\n', ''),
            # A takeover that fails is reported and stops its caller;
            # an unreadable selection, a value or key that stays, a full list
            # and a staging file in use each keep the record.
            (2, '    StrCmp $0 "" adopt_next adopt_kept\n', '    StrCmp $0 "" adopt_next adopt_done\n'),
            (2, '    StrCmp $0 "" 0 adopt_kept\n', ''),
            (2, '  Push $3\n  Call ${prefix}Kmdf98KeyExists\n  StrCmp $0 0 0 adopt_unwritten\n', ''),
            (2, '  Call Kmdf98Adopt\n  StrCmp $KmdfResult "" +2\n    Return\n', '  Call Kmdf98Adopt\n'),
            (2, '  Call ${prefix}Kmdf98Adopt\n  StrCmp $KmdfResult "" +2\n    Return\n', '  Call ${prefix}Kmdf98Adopt\n'),
            (0, '    Call un.Kmdf98Adopt\n    ${If} $KmdfResult != ""\n', '    Call un.Kmdf98Adopt\n    ${If} 0 == 1\n'),
            (0, '    ${If} $KmdfRemoveRequested == 1\n      Call KmdfMaintenanceResult\n    ${EndIf}\n  ${EndIf}\n  ; (A record',
             '  ${EndIf}\n  ; (A record'),
            (2, '  ${ElseIf} $0 != 0\n    StrCpy $0 "the registry key ${KMDF98_CONTROL} could not be read"\n    Goto kept\n', ''),
            (2, '    StrCmp $0 1 0 unwritten\n', ''),
            (2, '    ${If} $0 != 1\n      StrCpy $0 "Setup could not delete or read the KMDF library',
             '    ${If} 0 == 1\n      StrCpy $0 "Setup could not delete or read the KMDF library'),
            (2, '    Push "${KMDF98_SERVICE}"\n    Call ${prefix}Kmdf98KeyExists\n', '    StrCpy $0 0\n'),
            (2, '    !insertmacro Kmdf98Drop "" commit_next "Kmdf98Next" failed\n',
             '    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Next"\n'),
            (2, '  Push $1\n  Call ${prefix}Kmdf98ListHolds\n  StrCmp $0 "" listed\n', '  Goto listed\n'),
            (2, '  Call ${prefix}Kmdf98Sweep\n  StrCmp $0 "" add out\n', '  Goto out\n'),
            (2, '    IfFileExists "$2\\WDFLDR.O15" sweep_next\n', ''),
            # Record 0180: no microsoft route; an earlier kit's moves or goes.
            (1, '  ${AndIf} $KmdfRequested != "own"\n    Call', '  ${AndIf} $KmdfRequested != "own"\n  ${AndIf} $KmdfRequested != "microsoft"\n    Call'),
            (1, '    Call KmdfLegacyConfigure\n', '    Nop\n'),
            (1, '    ${If} $KmdfLegacyActive == 1\n      StrCpy $Kmdf98Error', '    ${If} $KmdfLegacyActive == 2\n      StrCpy $Kmdf98Error'),
            (1, '    ${AndIf} $KmdfLegacyFound != 1\n', ''),
            (1, '    ${If} $KmdfLegacyUnwanted == 1\n', '    ${If} $KmdfLegacyUnwanted == 2\n'),
            (1, '\n  ${OrIf} $KmdfLegacyActive == 1\n', '\n'),
            (1, '    StrCmp $KmdfLegacyActive 1 0 +2\n      Call KmdfLegacyRefuse\n', ''),
            (1, '  Call KmdfLegacyEnd\n', '  Nop\n'),
            (1, '    Call KmdfLegacyMark\n', '    StrCpy $0 ""\n'),
            (1, '      ${OrIf} $0 == "removing"\n        Call KmdfRemove\n', '      ${OrIf} $0 == "removing"\n        Nop\n'),
            (1, 'Section "-KMDF left out"\n  Call KmdfLeftOut\n', 'Section "-KMDF left out"\n'),
            (2, '  Call KmdfLegacyBeforeCommit\n', '  StrCpy $0 ""\n'),
            (2, '  Call KmdfLegacyWanted\n', '  StrCpy $0 ""\n'),
            (2, '  Call KmdfLegacyCommitted\n', '  Nop\n'),
            (2, '    ${OrIf} $KmdfLegacyPrior != ""\n      StrCpy $KmdfResult', '      StrCpy $KmdfResult'),
            # A cut migration and /KMDF=none; a refusal over the
            # earlier route is an error; the replaced build of a resumed
            # upgrade waits; a fresh Setup over an uninstall's leftover.
            (0, '    Call KmdfLegacyGate\n', '    Nop\n'),
            (0, '    Call KmdfLegacyGate\n', '    Call KmdfLegacyGate\n    Call KmdfLegacyOptOut\n'),
            (0, '    Call KmdfLegacyOptOut\n', '    Nop\n'),
            (0, '  Call un.KmdfLegacyFirst\n', '  Nop\n'),
            (0, '    Call un.KmdfLegacyDropKey\n    StrCmp $0 1 arp_gone\n', '    DeleteRegKey HKLM "${ARP}"\n'),
            (0, '      Call Kmdf98LeftOnly\n', '      StrCpy $0 0\n'),
            (1, '    SetErrorLevel 2\n    StrCpy $SetupComponentFailed 1\n  ${EndIf}\n  legacy_done:', '  ${EndIf}\n  legacy_done:'),
            (2, '    ${OrIf} $KmdfLegacyActive == 1\n    ${OrIf} $KmdfLegacyPrior', '    ${OrIf} $KmdfLegacyPrior'),
            (2, '  ${AndIf} $1 != "WkWdf01000"\n    StrCpy $0 0\n', '  ${AndIf} $1 != "WkWdf01000"\n'),
            (2, '  ${AndIf} $Kmdf98Defer != 1\n', ''),
            (2, '      StrCmp $Kmdf98Defer 1 sweep_next\n', ''),
            (2, '  StrCpy $Kmdf98Removing 1\n', ''),
            (2, '  Call Kmdf98RetireDeferred\n  !insertmacro', '  !insertmacro'),
            (2, '    StrCmp $5 18 close ; ERROR_NO_MORE_FILES\n', '    Goto close\n'),
            (2, '    Push $1\n    Push $4\n    Call Kmdf98ListHas\n    StrCmp $0 1 0 no\n', ''),
            (2, '    StrCmp $0 1 adopt_done\n', '    Goto adopt_done\n'),
            (2, '    ${OrIf} $Kmdf98RouteWas == "microsoft"\n      StrCpy $1 $Kmdf98Published', '      StrCpy $1 $Kmdf98Published'),
            (0, '      Call KmdfLegacyFolderOnly\n', '      StrCpy $0 0\n'),
            (0, '  ${If} ${Silent}\n    Call KmdfPreflight\n  ${EndIf}\n', ''),
        ):
            with self.subTest(old=old):
                texts = [desktop, kmdf, kmdf98]
                self.assertEqual(texts[script].count(old), 1, old)
                texts[script] = texts[script].replace(old, new, 1)
                self.assertTrue(cn.kmdf98_source(*texts))

    def test_the_legacy_gate_writes_nothing(self):
        legacy = (Path(ROOT) / "src/installer/setup_kmdf_legacy.nsh").read_text(encoding="ascii").replace("\r\n", "\n")
        self.assertEqual(cn.legacy_gate_source(legacy), [])
        self.assertTrue(cn.legacy_gate_source(legacy.replace("Function KmdfLegacyGate\n", "Function KmdfLegacyGate\n  Call KmdfLegacyMark\n", 1)))
        self.assertTrue(cn.legacy_gate_source(legacy.replace("Function KmdfLegacyGate\n", "Function Other\n", 1)))
        # And another program's run of Setup leaves the pair to the user.
        for old in ("    Call RedistBlocked\n    Quit\n", "  ${AndIf} $KmdfLegacyFound == 1\n", "  SetErrorLevel 2\n  Call RedistBlocked\n"):
            self.assertIn(old, legacy)
            self.assertTrue(cn.legacy_gate_source(legacy.replace(old, "", 1)), old)

    def test_restart_is_noted_where_a_change_needs_it(self):
        desktop, kmdf, kmdf98 = self.scripts()
        for old in ("    Call RestartMark\n    ${If} ${Errors}", "    ${AndIf} $0 <= 0\n", "StrCpy $RestartNoted 1\n",
                    '  StrCmp $RedistStop "" +2\n    SetErrorLevel $RedistStop\n', "Kit-Setup-All"):
            self.assertIn(old, desktop)
            self.assertNotEqual(cn.kmdf98_source(desktop.replace(old, "", 1), kmdf, kmdf98), [], old)

    def test_no_wkwdfx_on_the_98_family(self):
        desktop, kmdf, kmdf98 = self.scripts()
        self.assertIn("setup_kmdf98.nsh must never stage or run WKWDFX",
                      cn.kmdf98_source(desktop, kmdf, kmdf98 + "\n  Call KmdfStage\n"))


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
            level = "LNT5X86" if scope.endswith("X86") else "LNT5X64"
            start = f"Function {scope}\n!ifdef {level}\n"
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
            "failed:\n    SetErrors\n!else", "failed:\n    ClearErrors\n!else", 1)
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
      MessageBox MB_OK|MB_ICONEXCLAMATION "${KMDF_UNINSTALL_RESTART}" /SD IDOK
      SetErrorLevel 2
      Abort "${KMDF_UNINSTALL_RESTART}"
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
        abort = '      Abort "${KMDF_UNINSTALL_RESTART}"\n'
        self.assertIn(abort, self.desktop)
        desktop = self.desktop.replace(abort, "", 1)
        self.assertEqual(cn.wks600_uninstall_source(desktop), self.problem)


class StartMenuAndConverter(unittest.TestCase):
    """Design record 0111, section 14: RDC INF Converter on every system,
    Start menu items only, no shortcut of any installer on the desktop."""

    def setUp(self):
        self.desktop = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")


    def test_desktop_shortcut_refused_in_any_script(self):
        for name, line in (("desktop.nsi", '  CreateShortcut "$DESKTOP\\RDC INF Converter.lnk" "$INSTDIR\\INFCONV.EXE"\n'),
                           ("setup_kmdf.nsh", "  CreateShortcut $DESKTOP\\x.lnk $INSTDIR\\x.exe\n")):
            with self.subTest(name=name):
                faults = cn.no_desktop_shortcuts({name: "Section\n" + line + "SectionEnd\n"})
                self.assertEqual(len(faults), 1)
                self.assertIn(name, faults[0])

    def test_start_menu_shortcut_accepted(self):
        text = 'CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Info.lnk" "$INSTDIR\\INFO.EXE"\n'

        self.assertEqual(cn.no_desktop_shortcuts({"desktop.nsi": text}), [])

    def test_each_part_is_required(self):
        mutations = (
            ('    Call ConverterPlace\n    IfErrors failed\n', ""),
            ('\n  !insertmacro ConverterShortcut\n', '\n'),
            ('\n  ' + cn.INFO_LINK + '\n', '\n'),
            ('\n    ' + cn.INFO_LINK + '\n', '\n'),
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



    def test_converter_placed_only_on_one_branch_is_refused(self):
        place = '    Call ConverterPlace\n    IfErrors failed\n'
        moved = self.desktop.replace(place, "", 1).replace(
            '  ${ElseIf} ${IsNT}\n', '  ${ElseIf} ${IsNT}\n' + "  " + place, 1)
        self.assertNotEqual(moved, self.desktop.replace(place, "", 1))
        self.assertNotEqual(cn.converter_source(moved), [])

    def test_converter_stays_apart_from_setup(self):
        scripts = cn.installer_scripts()
        self.assertEqual(cn.converter_apart_source(scripts), [])
        for name, old, new in (
                ("desktop.nsi", '    Call ConverterPlace\n', '    File "../build/INFCONV.EXE"\n'),
                ("setup_upgrade.nsh", '!macro UpgradePayload ', '!define INFCONV_SHA "1"\n!macro UpgradePayload '),
                ("desktop.nsi", '    Call ConverterPlace\n',
                 '    !insertmacro UpgradePayload "../build/INFCONVC.EXE" "$INSTDIR" INFCONVC EXE failed\n'),
                ("setup_converter.nsh", '  SetFileAttributes "$PLUGINSDIR\\${leaf}" NORMAL\n', ''),
                ("setup_converter.nsh", '  StrCmpS $4 "${leaf} $2:$3$\\r$\\n" 0 failed\n', ''),
                ("setup_converter.nsh", '  StrCmpS $0 "RDC INF Converter ${KIT_VERSION}$\\r$\\n" 0 failed\n', ''),
                ("setup_converter.nsh", '  FileRead $R1 $0\n  IfErrors 0 failed\n', ''),
                ("setup_converter.nsh", '    !insertmacro ConverterClosed INFCONVC.EXE\n', ''),
                ("setup_converter.nsh", '    Call RedistBusy\n', ''),
                ("setup_converter.nsh", '  !insertmacro ConverterProgram INFCONVC.EXE\n', ''),
                ("setup_converter.nsh", '    !insertmacro ConverterKeep INFCONVC\n', ''),
                ("setup_converter.nsh", '  StrCmp $ConverterReady 1 0 done\n', '')):
            with self.subTest(name=name, old=old):
                self.assertEqual(scripts[name].count(old) >= 1, True)
                self.assertNotEqual(cn.converter_apart_source({**scripts, name: scripts[name].replace(old, new, 1)}), [])

    def test_info_must_be_available_on_every_row(self):
        fresh = '    File "../build/NT3/INFO.EXE"\n    IfErrors failed\n'
        maintenance = '  !insertmacro UpgradePayload "../build/NT3/INFO.EXE" "$INSTDIR" INFO EXE tools_failed\n'
        flush = r'    !insertmacro FlushSetupPath "$INSTDIR\INFO.EXE" flush_failed' '\n'
        win95 = '    ${If} $NativeWdm == ""\n'
        retire = '  StrCmp $R2 $R3 done\n'
        for old, new in (
                (fresh, '  !ifdef L95\n' + fresh + '  !endif\n'),
                (maintenance, '    !ifdef LNT4\n' + maintenance + '    !endif\n'),
                ('    File "../build/HOSTCTL.EXE"\n    IfErrors failed\n', ''),
                (flush + win95, win95 + '  ' + flush),
                ('  maintenance_failed:\n    Call MaintenanceFailed\n', '  maintenance_failed:\n'),
                ('\n  ' + cn.INFO_LINK + '\n',
                 '\n  ${If} $NativeWdm == ""\n    ' + cn.INFO_LINK + '\n  ${EndIf}\n'),
                (retire, ''),
                ('  SetShellVarContext all\n  GetFullPathName /SHORT $R3 "$SMPROGRAMS"\n',
                 '  GetFullPathName /SHORT $R3 "$SMPROGRAMS"\n'),
                (r'  Delete /REBOOTOK "$INSTDIR\INFO.EXE"' '\n', '')):
            with self.subTest(old=old):
                self.assertIn(old, self.desktop)
                self.assertTrue(cn.converter_source(self.desktop.replace(old, new, 1)))

    def test_info_must_close_before_maintenance_repair_and_removal(self):
        for old, new in (
                ("    !insertmacro CloseInfo\n", ""),
                ('  ${OrIf} $RepairInstall != ""\n    !insertmacro CloseInfo\n',
                 '    !insertmacro CloseInfo\n'),
                ('  ${If} $Maintenance == 1\n  ${OrIf} $RepairInstall != ""\n    !insertmacro CloseInfo\n',
                 '  ${If} $Maintenance == 1\n  ${AndIf} $RepairInstall != ""\n    !insertmacro CloseInfo\n'),
                ("\n  !insertmacro CloseInfo\n", "\n"),
                ("    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000\n",
                 "    SendMessage $0 ${WM_CLOSE} 0 0\n")):
            with self.subTest(old=old):
                self.assertIn(old, self.desktop)
                self.assertTrue(cn.converter_source(self.desktop.replace(old, new, 1)))

    def test_locked_installed_info_must_stop_setup_before_writes(self):
        close = "    !insertmacro CloseInfo\n"
        exists = r'    IfFileExists "$INSTDIR\INFO.EXE" 0 info_replaceable' "\n"
        open_info = r'    FileOpen $1 "$INSTDIR\INFO.EXE" a' "\n"
        retry = ("    StrCpy $0 20\n    info_try_open:\n    ClearErrors\n" + open_info +
                 "    IfErrors 0 info_opened\n    IntOp $0 $0 - 1\n    StrCmp $0 0 info_locked\n"
                 "    Sleep 250\n    Goto info_try_open\n    info_opened:\n")
        probe = exists + retry + "    FileClose $1\n    Goto info_replaceable\n    info_locked:\n"
        legacy_guard = (
            '    FindWindow $0 "WINWDM Info" ""\n'
            '    ${If} $0 != 0\n'
            '      Abort "Close RDC WinWDM Info and run Setup again."\n'
            '    ${EndIf}\n')
        log = '      Call AppendSetupLog\n      SetErrorLevel 2\n      Call RedistBusy\n'
        abort = '      Abort "Close RDC WinWDM Info and run Setup again."\n'
        preflight = "  Call PreflightWindows7\n  ${If} $Maintenance == 1\n"
        for old, new in (
                (close + probe, close),
                (exists, ""),
                (retry, "    ClearErrors\n" + open_info + "    IfErrors info_locked\n"),
                ("    info_try_open:\n    ClearErrors\n", "    ClearErrors\n    info_try_open:\n"),
                ("    StrCpy $0 20\n    info_try_open:\n", "    StrCpy $0 21\n    info_try_open:\n"),
                ("    Sleep 250\n    Goto info_try_open\n", "    Goto info_try_open\n"),
                ("    Goto info_try_open\n", "    Goto info_locked\n"),
                (open_info, open_info.replace('" a', '" r')),
                ("    IfErrors 0 info_opened\n", ""),
                ("    FileClose $1\n    Goto info_replaceable\n", "    Goto info_replaceable\n"),
                ("    info_replaceable:\n  ${EndIf}\n", "    info_replaceable:\n  ${EndIf}\n" + legacy_guard),
                (log + abort, abort),
                (abort, ""),
                (close + probe, probe + close),
                (preflight, '  SetOutPath "$INSTDIR"\n' + preflight),
                (preflight, '  Call CheckInstallDestination\n' + preflight)):
            with self.subTest(old=old, new=new):
                self.assertIn(old, self.desktop)
                faults = cn.converter_source(self.desktop.replace(old, new, 1))
                self.assertIn("if installed INFO.EXE cannot be opened for append", "\n".join(faults))

    def test_maintenance_converter_must_follow_hostctl(self):
        hostctl = '  !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR" HOSTCTL EXE tools_failed\n'
        start = self.desktop.index(hostctl)
        after = start + len(hostctl)
        end = self.desktop.index("  ${If} ${IsWinNT4}\n", after)
        moved = self.desktop[:start] + self.desktop[after:end] + hostctl + self.desktop[end:]
        self.assertIn("DESKTOP maintenance must place", " ".join(cn.converter_source(moved)))

    def test_maintenance_requires_a_refreshed_uninstaller(self):
        line = '    Call UpgradeUninstaller\n'
        self.assertIn(line, self.desktop)
        self.assertIn("refresh the uninstaller before maintenance or repair",
                      " ".join(cn.converter_source(self.desktop.replace(line, "", 1))))

    def test_98_family_early_return_is_refused(self):
        old = "    Call PlanNativeAddon\n    Call CheckInstallDestination\n"
        self.assertIn(old, self.desktop)
        back = ("    Call PlanNativeAddon\n    ${If} $NativeWdm != \"\"\n    ${AndIf} $NativeAddon != 1\n"
                "    ${AndIf} $RepairInstall == \"\"\n    ${AndIf} $Wdm9x == 1\n      Return\n    ${EndIf}\n"
                "    Call CheckInstallDestination\n")
        self.assertIn("98 family", " ".join(cn.converter_source(self.desktop.replace(old, back, 1))))


class ExplorerUpgrade(unittest.TestCase):
    def test_upgrade_policy(self):
        scripts = cn.installer_scripts()
        self.assertEqual(cn.upgrade_source(scripts), [])
        mutations = (
            ("desktop.nsi", '  !insertmacro KitEarlier $0 "" earlier_version\n', ''),
            ("desktop.nsi", '  StrCpy $UpgradeFrom $0\n', ''),
            ("desktop.nsi", '  !insertmacro KitEarlier $R0 "$\\r$\\n" receipt_version\n', ''),
            ("setup_upgrade95.nsh", '  !insertmacro Upgrade95Level 16 ', '  ;'),
            ("desktop.nsi", '    !insertmacro RefreshSystemDriver "../build/WDMHOST.SYS" WDMHOST RDCWDMH $SystemOwned drivers_failed\n', ''),
            ("desktop.nsi", '    Call RefreshBaseDriver\n    IfErrors drivers_failed\n', '    Call RefreshBaseDriver\n'),
            ("desktop.nsi", '          StrCmp $UpgradeFrom "" repair_image\n', ''),
            ("desktop.nsi", '        StrCmp $UpgradeFrom "" earlier\n', ''),
            ("desktop.nsi", '  !insertmacro RemoveHostStages "/REBOOTOK"\n', ''),
            ("desktop.nsi", '  !insertmacro RemoveHostStages "/REBOOTOK"\n  Delete /REBOOTOK "$INSTDIR\\HOST\\WDMHOST.SYS"\n',
             '  Delete /REBOOTOK "$INSTDIR\\HOST\\WDMHOST.SYS"\n  !insertmacro RemoveHostStages "/REBOOTOK"\n'),
            ("setup_upgrade.nsh", '    Goto left_${stem}\n', ''),
            ("desktop.nsi", '      Call CheckSystemNames\n', ''),
            ("setup_upgrade.nsh", '    StrCmp $SystemFound 1 refresh_${stem}\n', '    Goto refresh_${stem}\n'),
            ("setup_upgrade.nsh", '      Call UpgradeSystemFile\n', '      Call UpgradeKitFile\n'),
            ("setup_upgrade.nsh", '  Call UpgradeCheckStage\n  IfErrors failed\n  Call UpgradePublishFile\n', '  Call UpgradeKitFile\n'),
            ("setup_upgrade.nsh", '    StrCpy $SystemMade 0\n', ''),
            ("setup_upgrade.nsh", '  ${If} $SystemMade == ""\n    StrCpy $SystemMade 1\n  ${EndIf}\n', '  StrCpy $SystemMade 1\n'),
            ("setup_upgrade.nsh", '  StrCmp $SystemFound 0 failed\n  StrCpy $R8 $UpgradeStage\n', '  StrCpy $R8 $UpgradeStage\n'),
            ("setup_upgrade.nsh", '  StrCmp $SystemFound 0 failed\n  Delete "${HOST_SIDE_FILE}"\n', '  Delete "${HOST_SIDE_FILE}"\n'),
            ("setup_upgrade.nsh", '  StrCmp $SystemFound 1 0 done\n  Delete "${HOST_SIDE_FILE}"\n', '  Delete "${HOST_SIDE_FILE}"\n'),
            ("setup_upgrade.nsh", '    StrCmp $SystemFound 1 0 host_side_kept\n', ''),
            ("setup_upgrade.nsh", '      Delete "$R8"\n', '      Delete ${switches} "$R8"\n'),
            ("setup_upgrade.nsh", '      Delete "${HOST_SIDE_FILE}"\n', '      Delete ${switches} "${HOST_SIDE_FILE}"\n'),
            ("setup_upgrade.nsh", 't "$SystemName", i 8)', 't "$SystemName", i 9)'),
            ("setup_upgrade.nsh", '  ${If} $0 != 1\n    SetErrors\n    Return\n  ${EndIf}\n  StrCmp $SystemOwned', '  StrCmp $SystemOwned'),
            ("desktop.nsi", '  !insertmacro RemoveQueuedDrivers\n', ''),
            ("desktop.nsi", '    !insertmacro KitEarlier $0 "" cut_record\n    Goto refuse\n', ''),
            ("setup_upgrade.nsh", '  StrCmp $0 1 0 failed\n  queued:\n', '  queued:\n'),
            ("desktop.nsi", '    StrCpy $SystemOwned ""\n', ''),
            ("setup_upgrade.nsh", '  StrCmp $SystemFound 1 0 names_${stem}\n', ''),
            ("desktop.nsi", '  ${ElseIf} $SystemRefresh == 0\n    Goto checked\n', ''),
            ("desktop.nsi", '  StrCmp $SystemRefresh 1 0 checked\n', ''),
            ("setup_upgrade.nsh", '  ${AndIf} $SystemRefresh == 1\n', ''),
            ("desktop.nsi", '  ${AndIf} $RecoveredHost == "1"\n  ${AndIfNot}', '  ${AndIfNot}'),
            ("desktop.nsi", '    StrCmp $ReceiptVersion "" refuse record_absent\n', '    Goto refuse\n'),
            ("desktop.nsi", r'IfFileExists "$WINDIR\WINWDM\KIT.ID" wizard', ''),
            ("desktop.nsi", '    Call PreflightUpgrade\n', ''),
            ("desktop.nsi", '    Call PublishDesktopReceipt\n', ''),
            ("desktop.nsi", '  ${If} $SetupComponentFailed == 1\n', '  ${If} $SetupComponentFailed == 0\n'),
            ("desktop.nsi", r'Delete /REBOOTOK "$INSTDIR\WINWDMB.386"', ''),
            ("setup_upgrade.nsh", 'FlushSetupPath "$UpgradeStage" failed', ''),
            ("setup_upgrade.nsh", 'StrCmp $1 120 0 failed', ''),
            ("setup_upgrade.nsh", 'Rename "$UpgradeHeld" "$UpgradeLive"', ''),
            ("setup_upgrade.nsh", 'PendingFileRenameOperations', 'Other'),
            ("setup_upgrade.nsh", 'GetPrivateProfileSectionA', 'Other'),
            ("setup_upgrade95.nsh", 'Call UpgradeStageFile', ''),
            ("setup_upgrade95.nsh", 'FlushSetupKey "${UPGRADE95_KEY}" failed', ''),
            ("setup_kmdf.nsh", "Call UpgradeUninstaller", 'WriteUninstaller "$INSTDIR\\UNINST.EXE"'),
        )
        for name, old, new in mutations:
            with self.subTest(name=name, old=old):
                self.assertIn(old, scripts[name])
                changed = dict(scripts)
                changed[name] = scripts[name].replace(old, new)
                self.assertTrue(cn.upgrade_source(changed))


class InstallerFiles(unittest.TestCase):
    def test_host_image_conflict_names_wdmhost(self):
        source = (Path(ROOT) / "src/installer/desktop.nsi").read_text(encoding="ascii")
        base = source.split('Section "-WINWDM base"\n', 1)[1].split("SectionEnd", 1)[0]
        self.assertIn(
            '    StrCmp $0 0 host_service_made\n'
            '    StrCmp $0 1 host_service_kept\n'
            '    IfFileExists "$SYSDIR\\drivers\\WDMHOST.SYS" 0 rollback\n'
            '    Call CheckInstalledHostImage\n'
            '    IfErrors 0 rollback\n'
            '    StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system\'s DRIVERS folder."\n'
            '    Goto rollback\n', base)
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
        log = level_log()
        self.assertEqual(cn.maximum_level_options(log), [])
        for old, new in (
            ("WdmMaxLevel=$R8", "WdmMaxLevel=$WdmValue"),
            ('t "WdmMaxLevel", i 0, *i .r5, *i .r4', 't "WdmMaxLevel", i 0, *i .r5, *i .r7'),
            ("WdmMaxLevel\", i 0, *i .r5", "WdmMaxLevel\", i 0, *i .r6"),
            (r"DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel", ""),
            ("WdmMaxLevel=$WdmValue", "WdmMaxLevel=0x100"),
            ('Section: "Uninstall"', 'Function: "not-uninstall"'),
            ("host unregister", "host register"),
        ):
            with self.subTest(old=old):
                self.assertTrue(cn.maximum_level_options(log.replace(old, new)))

    def test_receipt_rejects_an_extra_ceiling_write(self):
        log = level_log()
        allowed = r"WriteRegStr: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelValue=$0"
        self.assertEqual(log.count(allowed), 1)
        for name in ("WdmMaxLevel", "wdmmaxlevel"):
            extra = rf"WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\{name}=0x120"
            with self.subTest(name=name):
                altered = log.replace(allowed, allowed + "\n" + extra)
                self.assertEqual(cn.maximum_level_options(altered),
                                 ['compiled maximum-level operations differ in Function: "RestoreDesktopReceiptMarks"'])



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
        # The refresh and its recovery (record 0179, section 3.4): the names
        # each gives StaticVxD, in order, and no write elsewhere.
        side, primary = 2 * SIDE, STATIC + 'WKW120\\WKW120.VXD\n'
        head = 'Function: "Refresh98Supplement"\n'
        refresh, recover = (name + " must write the registry as its agreed list says (SWAP_WRITES)"
                            for name in cn.SWAP_WRITES)
        for changed in ("", REFRESH.replace(side, STATIC + 'WKW120S.VXD\n'), REFRESH.replace(side, primary),
                        REFRESH.replace(side, ""), REFRESH.replace(primary, "", 1),
                        head + primary + side + MARK + primary + 'FunctionEnd\n',
                        head + side + side + MARK + primary + 'FunctionEnd\n',
                        REFRESH.replace(MARK, ''), REFRESH.replace('Files=1', 'Files=0'),
                        REFRESH.replace(side, side + side.replace("VxD\\WKW120\\StaticVxD", "OTHER\\Name")),
                        REFRESH.replace(side, side + side.replace("WriteRegStr", "WriteRegDWORD")),
                        REFRESH.replace("HKLM", "HKCU"), REFRESH.replace("StaticVxD=", "Other="),
                        REFRESH.replace("VxD\\WKW120\\", "VxD\\WKW120\\Sub\\")):
            with self.subTest(refresh=changed):
                self.assertNotEqual(changed, REFRESH)
                self.assertEqual(cn.approximate_option(LOG.replace(REFRESH, changed), UNSELECTED), [refresh])
        for changed in ("", RECOVER.replace(primary, side), RECOVER.replace(primary, 2 * primary),
                        RECOVER.replace(primary, primary + MARK),
                        RECOVER.replace(primary, primary + "DeleteRegValue: HKLM\\System\\CurrentControlSet"
                                                 "\\Services\\VxD\\WKW120\\StaticVxD\n"),
                        RECOVER.replace(primary, primary + "DeleteRegKey: HKLM\\System\\CurrentControlSet"
                                                 "\\Services\\VxD\\WKW120\n")):
            with self.subTest(recover=changed):
                self.assertEqual(cn.approximate_option(LOG.replace(RECOVER, changed), UNSELECTED), [recover])
        self.assertIn("the supplement's VxD key written outside the option section",
                      cn.approximate_option(LOG.replace('Function: "Recover98Supplement"',
                                                        'Function: "Unrelated"'), UNSELECTED))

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
        ):
            with self.subTest(line=old):
                self.assertIn(old, levels)
                self.assertTrue(cn.wdm9x_source(text, levels.replace(old, new)))
    def test_source_fixture(self):
        supplement = ('  ${If} $LevelSystem == "WIN98"\n  ${OrIf} $LevelSystem == "WIN98SE"\n'
                      '  ${OrIf} $LevelSystem == "WINME"\n'
                      '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n'
                      '    File /oname=WKW120.N16 "../build/WKW120.VXD"\n'
                      '    File "../build/W120/WKW1209.SYS"\n'
                      '    File "../build/RDCCNG.SYS"\n'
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
        moves = ''
        for name in ("Recover98Supplement", "Refresh98Supplement"):
            at = desktop.index("Function " + name + "\n")
            moves += desktop[at:desktop.index("FunctionEnd\n", at) + len("FunctionEnd\n")]
        fixture = base + section + desktop[start:finish] + "\n" + cleanup + moves + uninstaller
        self.assertEqual(cn.approximate_source(fixture), [])
        # A write of the folder's VxD name elsewhere, or one fewer in the
        # refresh and its recovery, is refused (record 0179, section 3.4).
        name_write = 'WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"'
        self.assertEqual(moves.count(name_write), 3)
        once = "the supplement's VxD key is not written in the option section, once"
        for changed in (fixture + "Function Other\n  " + name_write + "\nFunctionEnd\n",
                        fixture.replace(moves, moves.replace(name_write, "", 1))):
            self.assertIn(once, cn.approximate_source(changed))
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
        write = '    WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Approximate\n'
        read = '    ReadRegDWORD $Wdm120ApproxBefore HKLM "${WDMREPORTKEY}" "WdmApproximate"\n'
        remove = 'DeleteRegValue HKLM "${WDMREPORTKEY}" "WdmApproximate"\n'
        prune = 'DeleteRegKey /ifempty HKLM "${WDMREPORTKEY}"\n'
        checked_delete = '        System::Call \'advapi32::RegOpenKeyExA(i 0x80000002, t "${WDMREPORTKEY}", i 0, i 2, *i .r3) i .r2\'\n'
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
                   '          WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore\n'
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
        for section, first_file in (("SecWdm120", '    File /oname=WKW120.TMP "../build/W120/WKW120.SYS"\n'),):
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

        writer = "  Call UpgradeUninstaller\n  IfErrors refresh_failed\n"
        self.assertIn(writer, text)
        self.assertIn("native NT tool refresh must publish the uninstaller and stage HOSTCTL",
                      cn.supplement2000_source(text.replace(writer, '', 1)))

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
        # The count is settled wherever it is read, and on record before the
        # staged copies go (issue 0036).
        for old, new, fault in (
                ('      Call Wdm120Settle\n      IfErrors w2k_change_failed\n', '', "setup does not settle the count of the stubs it reads"),
                ('      ${If} $Wdm120Moved != 4\n', '      ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Moved"\n      ${If} $0 != 4\n',
                 "setup repairs the 2000 stubs by a count it has not settled"),
                ('        Call Wdm120Settle\n        IfErrors wdm_blocked\n', '', "setup does not settle the count of the stubs it reads"),
                ('    Call un.Wdm120Settle\n', '', "the uninstaller does not settle the count of the stubs it reads"),
                ('    StrCpy $Wdm120Count $Wdm120Moved\n', '', "the uninstaller does not settle the count of the stubs it reads"),
                ('  IfErrors w120_clean_files\n', '', "setup's cleanup deletes the staged stubs before the record has their count")):
            self.assertEqual(text.count(old), 1, old)
            self.assertIn(fault, cn.supplement2000_source(text.replace(old, new)))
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


class KitFolder(unittest.TestCase):
    def test_guard_requires_numeric_windows_version_comparisons(self):
        source = Path(cn.HERE, "desktop.nsi").read_text(encoding="ascii")
        cn.kit_folder_source(source)
        for old, new in (("$1 = 0x0004", "$1 == 0x0004"),
                         ("Call CheckKitFolder", "ClearErrors")):
            with self.subTest(old=old), self.assertRaisesRegex(ValueError, "Windows version"):
                cn.kit_folder_source(source.replace(old, new))


class Payloads(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.build = directory.name
        for name, (machine, magic) in cn.WKS600_INPUTS.items():
            self.write_wks600(name, machine, magic)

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


    def wks600_payload(self):
        log = ""
        for folder, scope in (("W600S", "Wdm600PayloadX86"), ("W600SX64", "Wdm600PayloadAmd64")):
            log += f'Function: "{scope}"\n'
            for name in ("WKS600L.SYS", "WKS600U.SYS"):
                size = Path(self.build, folder, name).stat().st_size
                log += f'File: "{name}"->"$Wdm600Stage\\{name}" [compress] {size} bytes\n'
            log += "FunctionEnd\n"
        return log

    def test_compiled_wks600_extraction_scope_and_filename(self):
        log = self.wks600_payload()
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


    def test_wdm600_cng_payload_requires_matching_image_and_identity(self):
        payload = b"CNG!"
        build = Path(self.build)
        build.joinpath("RDCCNG.SYS").write_bytes(payload)
        identity = ("%d:%s" % (len(payload), hashlib.sha256(payload).hexdigest().upper())).encode("ascii")
        build.joinpath("RDCCNG.ID").write_bytes(identity)
        head = b"P:" + identity + b"\0"
        cn.wdm600_cng_payload(build, [head, payload])
        for blocks in ([head], [b"", payload], [head, payload, payload]):
            with self.subTest(blocks=blocks), self.assertRaises(ValueError):
                cn.wdm600_cng_payload(build, blocks)

    def test_dummy_inputs_match_the_payload_table(self):
        cn.dummy_inputs(self.build)
        table, _ = cn.payload_table()
        self.assertTrue(list(cn.payload_blocks(table, self.build, require_inputs=True)))
        for relative in cn.WKS600_INPUTS:
            self.assertTrue(Path(self.build, relative).is_file())

    def test_cleanup_refuses_caller_folder(self):
        with self.assertRaises(ValueError):
            cn.cleanup(self.build)
        self.assertTrue(Path(self.build).is_dir())


class DesktopPages(unittest.TestCase):
    def test_page_order_maintenance_refusal_and_approved_release_notes(self):
        desktop = Path(cn.HERE, "desktop.nsi").read_text(encoding="ascii")
        levels = Path(cn.HERE, "setup_levels.nsh").read_text(encoding="ascii")
        self.assertEqual(cn.desktop_page_source(desktop, levels), [])
        for original in ("Page custom TargetPage TargetLeave",
                         "Choose support for WDM drivers on this computer.",
                         "  Call SetWelcomeText\n",
                         " Setup upgrades it to ${KIT_VERSION} and keeps its settings.",
                         r'"${ARP}Ndis620"'):
            with self.subTest(original=original):
                self.assertIn(original, desktop)
                self.assertTrue(cn.desktop_page_source(desktop.replace(original, ""), levels))
        page = "!ifdef L95 | LNT4\nPage custom AudioPage AudioLeave\n!endif\n"
        self.assertEqual(desktop.count(page), 1)
        for other in (page.replace(" | LNT4", " | LNT4 | L98"), page.replace("L95 | ", ""),
                      "Page custom AudioPage AudioLeave\n"):
            with self.subTest(audio_page=other):
                self.assertIn("Only the Windows 95 and NT 4.0 Setups may have the WDM audio page",
                              cn.desktop_page_source(desktop.replace(page, other), levels))
        self.assertTrue(cn.desktop_page_source(desktop, levels.replace(
            "KMDF framework (optional)", "Unrelated option")))
        self.assertTrue(cn.desktop_page_source(desktop, levels.replace(
            'StrCmpS $1 "/NCRC" known_switch invalid',
            'StrCmpS $1 "/NCRC" known_switch\n        StrCmpS $1 "/LEGACY" known_switch invalid')))

        self.assertEqual(cn.approved_release_notes_source(), [])
        notes = Path(ROOT, "docs/using/release-notes.md").read_text(encoding="ascii")
        marker = "Draft" + " wording."
        heading = "## Known limitations of the v1.3 kit (history)"
        altered_notes = {
            "history marker": notes.replace(heading, heading + "\n\n" + marker),
            "marker outside history": marker + "\n" + notes,
            "missing heading": notes.replace(heading, ""),
        }
        for case, altered in altered_notes.items():
            with self.subTest(case=case), patch.object(Path, "read_text", return_value=altered):
                self.assertTrue(cn.approved_release_notes_source())

    def test_full_defaults_are_for_interactive_fresh_install(self):
        desktop = Path(cn.HERE, "desktop.nsi").read_text(encoding="ascii")
        self.assertEqual(cn.full_defaults_source(desktop), [])
        for step in ("Call NoteFullDefaults", "Call ApplyFullDefaults",
                     "StrCmp $Maintenance 1 full_done", "StrCmp $KmdfExplicit 1 full_done",
                     '${If} $NativeWdm != ""', "Call ValidateNativeWdmChoice"):
            with self.subTest(step=step):
                self.assertTrue(cn.full_defaults_source(desktop.replace(step, "")))
        # The level raise must stay inside the native-WDM guard: a guard
        # closed before the raise lets Windows 95 and NT 4.0 be raised.
        guard = '  ${If} $NativeWdm != ""\n  ${AndIf} $Wdm600Machine != "amd64"\n'
        self.assertEqual(desktop.replace("\r\n", "\n").count(guard), 1)
        early = desktop.replace("\r\n", "\n").replace(guard, guard + "  ${EndIf}\n  ${If} 1 == 1\n")
        self.assertTrue(cn.full_defaults_source(early))
        # Nor in the guard's other branch.
        for branch in ("  ${Else}\n", '  ${ElseIf}\t$NativeWdm == ""\n', "\t${Else}\n",
                       '  ${ElseIfNot} $NativeWdm != ""\n', '  ${ElseUnless} $NativeWdm != ""\n'):
            with self.subTest(branch=branch):
                other = desktop.replace("\r\n", "\n").replace(guard, guard + branch)
                self.assertTrue(cn.full_defaults_source(other))
        # Nothing outside the pinned half sets the level or jumps into it.
        for extra in ('  StrCpy $Target "6.00"\n', "  StrCmp $0 1 0 +3\n", "  inner:\n"):
            with self.subTest(extra=extra):
                after = desktop.replace("\r\n", "\n").replace("  StrCpy $FullDefaults 2\n",
                                                               extra + "  StrCpy $FullDefaults 2\n", 1)
                self.assertTrue(cn.full_defaults_source(after))
        # Nor hidden behind a label spelled like the function's end.
        hidden = desktop.replace("\r\n", "\n").replace(
            "  full_done:\nFunctionEnd", '  full_done:\nFunctionEnd:\n  StrCpy $Target "6.00"\nFunctionEnd', 1)
        self.assertNotEqual(hidden, desktop.replace("\r\n", "\n"))
        self.assertTrue(cn.full_defaults_source(hidden))
        # KMDF is never ticked here (record 0101, "Unticked on a new installation").
        for kmdf_step in ('  !insertmacro SelectSection ${SecKmdf}\n', '  StrCpy $KmdfRequested "own"\n'):
            with self.subTest(kmdf_step=kmdf_step):
                ticked = desktop.replace("\r\n", "\n").replace("  full_done:\nFunctionEnd",
                                                              kmdf_step + "  full_done:\nFunctionEnd", 1)
                self.assertNotEqual(ticked, desktop.replace("\r\n", "\n"))
                self.assertTrue(cn.full_defaults_source(ticked))
        # Nor widened to systems without a WDM of their own.
        for widen in ('  ${OrIf} $NativeWdm == ""\n', '  ${AndIf} 1 == 1\n', '  ${OrIfNot} $NativeWdm != ""\n',
                      '  ${OrIf}\t$NativeWdm == ""\n', '\n  ${OrIf} $NativeWdm == ""\n',
                      '  ; note\n  ${OrUnless} $NativeWdm != ""\n'):
            with self.subTest(widen=widen):
                wide = desktop.replace("\r\n", "\n").replace(guard, guard + widen)
                self.assertTrue(cn.full_defaults_source(wide))

    def test_cng_is_owned_by_wdm600_on_95_and_nt4(self):
        desktop = Path(cn.HERE, "desktop.nsi").read_text(encoding="ascii")
        helpers = Path(cn.HERE, "setup_wks600.nsh").read_text(encoding="ascii")
        self.assertEqual(cn.wdm600_cng_source(desktop, helpers), [])
        for step in ("Call Wdm600CngApply", "Call Wdm600CngRemove", "Call un.Wdm600CngRemove"):
            with self.subTest(step=step):
                self.assertTrue(cn.wdm600_cng_source(desktop.replace(step, ""), helpers))
        # A repair takes back a host image only when this run made it.
        made = "        StrCpy $RecoveredHostCopy $SystemMade\n"
        self.assertIn(made, desktop)
        self.assertTrue(cn.wdm600_cng_source(desktop.replace(made, "        StrCpy $RecoveredHostCopy 1\n"), helpers))
        # A failed placement after preflight must stop before publishing WDM 6.00.
        call = "Call Wdm600CngApply"
        failure = "\n    ${If} ${Errors}"
        self.assertIn(call + failure, desktop)
        self.assertTrue(cn.wdm600_cng_source(desktop.replace(call + failure, call, 1), helpers))

        # Each base failure after placement must reach companion rollback.
        first, placed = desktop.split(call, 1)
        for exit_branch in (
            '\n        IfErrors rollback',
            '!insertmacro FlushSetupVolume "$SYSDIR" flush_rollback',
            'host register /setup\' $0\n    IfErrors rollback',
            r'IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 rollback',
            'Call CheckInstalledHostImage\n    IfErrors 0 rollback',
            r'WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"' + '\n    IfErrors rollback',
        ):
            with self.subTest(exit_branch=exit_branch):
                self.assertIn(exit_branch, placed)
                bypass = placed.replace(exit_branch, exit_branch.replace("rollback", "failed"), 1)
                self.assertTrue(cn.wdm600_cng_source(first + call + bypass, helpers))

        for step in ('Call Wdm600CngFlushRecord\n  IfErrors failed\n  Call Wdm600CngPayload',
                     'StrCmp $2 ".tmp:" 0 invalid', 'IntCmp $2 $3 compare close close',
                     'StrCmp $R6 "${WDM600_CNG_ID}" 0 mismatch',
                     'CopyFileA(t "$PLUGINSDIR\\WDM600-CNG.BIN", t R8, i 1)',
                     'StrCpy $R0 "$Wdm600CngFolder\\$R8"',
                     'Setup could not verify $R0 for the WDM 6.00 companion.',
                     'Call AppendSetupLog', 'MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK'):
            with self.subTest(step=step):
                self.assertIn(step, helpers)
                self.assertTrue(cn.wdm600_cng_source(desktop, helpers.replace(step, "")))

        # A retry after the installed receipt's flush failed must flush it again.
        self.assertTrue(cn.wdm600_cng_source(desktop, helpers.replace("StrCmp $R5 I 0 not_installed", "StrCmp $R5 I done")))
        self.assertTrue(cn.wdm600_cng_source(desktop, helpers.replace(
            'StrCmp $R6 "${WDM600_CNG_ID}" flush_installed prepare', "Goto flush_installed")))


if __name__ == "__main__":
    argv = sys.argv[:1] if sys.argv[1:] == ["selftest"] else sys.argv
    unittest.main(argv=argv)
