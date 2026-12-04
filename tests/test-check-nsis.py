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
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("check_nsis",
                                              os.path.join(ROOT, "src", "installer", "check_nsis.py"))
cn = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cn)

SENTINEL = "keep-me.txt"
CALLER = b"the caller's file\n"
LOG = ("Using zlib compression.\n"
       'File: "../build/TEST.BIN" [compress] %d/%d bytes\n'
       'Section: "-WINWDM base"\n'
       'WriteRegDWORD: HKLM\\System\\CurrentControlSet\\Services\\WDMHOST\\WdmApproximate=1\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=1\n'
       'WriteINIStr: [WINWDM] WdmApproximate=1 in $WINDIR\\SYSTEM.INI\n'
       'SectionEnd\n'
       'Section: "Report WDM 1.20 (approximate)" ->(SecWdm120)\n'
       'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=1\n'
       'WriteRegStr: HKLM\\System\\CurrentControlSet\\Services\\VxD\\WKW120\\StaticVxD=$SYSDIR\\WKW120\\WKW120.VXD\n'
       'SectionEnd\n'
       "Install: 1 page, 1 section, 1 file\n")


def level_log(with_ndis):
    log = r'''Section: "-WINWDM base"
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmMaxLevel=$WdmValue
WriteINIStr: [WINWDM] WdmMaxLevel=$Target in $WINDIR\SYSTEM.INI
WriteRegDWORD: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelWritten=1
DeleteINIStr: [WINWDM] WdmMaxLevel in $WINDIR\SYSTEM.INI
SectionEnd
Section: "Uninstall"
ReadRegStr $9 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\HostService
ExecWait: ""$INSTDIR\HOST\HOSTCTL.EXE" host unregister" (->$0)
ReadRegDWORD $0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmMaxLevelWritten
DeleteINIStr: [WINWDM] WdmMaxLevel in $WINDIR\SYSTEM.INI
ReadRegDWORD $0 HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
DeleteINIStr: [WINWDM] NdisMaxLevel in $WINDIR\SYSTEM.INI
SectionEnd
'''
    if with_ndis:
        log += r'''Section: "NDIS layer (optional)" ->(SecNdis)
WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel=$NdisValue
WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in $WINDIR\SYSTEM.INI
WriteRegDWORD: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten=1
SectionEnd
Function: "NdisCleanup"
DeleteRegValue: HKLM\System\CurrentControlSet\Services\WDMHOST\NdisMaxLevel
DeleteINIStr: [WINWDM] NdisMaxLevel in $WINDIR\SYSTEM.INI
DeleteRegValue: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\NdisMaxLevelWritten
FunctionEnd
'''
    return log


def stub_log(data, defines):
    log = LOG % (len(deflate(data)), len(data)) + level_log("-DWITH_NDIS" in defines)
    if "-DWITH_WPA" in defines:
        log += 'Section: "-WPA supplicant" ->(SecWpa)\nSectionEnd\n'
    return log


class WpaSection(unittest.TestCase):
    def test_compiled_wpa_section(self):
        hidden = 'Section: "-WPA supplicant" ->(SecWpa)\n'
        self.assertEqual(cn.wpa_section(hidden, True), [])
        self.assertEqual(cn.wpa_section("", False), [])
        self.assertTrue(cn.wpa_section(hidden.replace("-WPA", "WPA"), True))
        self.assertTrue(cn.wpa_section(hidden * 2, True))
        self.assertTrue(cn.wpa_section("", True))
        self.assertTrue(cn.wpa_section(hidden, False))


class MaximumLevels(unittest.TestCase):
    def test_compiled_maximum_levels(self):
        self.assertEqual(cn.maximum_level_options(level_log(False), False), [])
        log = level_log(True)
        self.assertEqual(cn.maximum_level_options(log, True), [])
        for old, new in (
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
        self.assertTrue(cn.approximate_option(LOG.replace('WdmApproximate=1', 'WdmApproximate=0'), UNSELECTED))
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
            ('${OrIf} $LevelSystem == "WIN95R2"\n      ReadINIStr',
             '${OrIf} $LevelSystem == "WIN98"\n      ReadINIStr'),
            ('${If} $Approximate == 1\n        ReadINIStr', '${If} $Approximate == 0\n        ReadINIStr'),
            ('WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "WdmApproximate" "1"', ''),
            ('DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"', ''),
            ('IfErrors wdm120_ini_kept', ''),
            ('StrCmp $0 1 0 wdm120_ini_kept', 'StrCmp $0 1 0 0'),
            ('"Wdm120Supplement" 1', '"Wdm120Supplement" 0'),
            ('"StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"', '"Other" "$SYSDIR\\WKW120\\WKW120.VXD"'),
            ('DeleteRegValue HKLM "${W120VXD}" "StaticVxD"', ''),
        ):
            with self.subTest(line=old):
                self.assertIn(old, text)
                self.assertTrue(cn.approximate_source(text.replace(old, new)))

    def test_source_fixture(self):
        supplement = ('  ${If} $LevelSystem == "WIN98"\n  ${OrIf} $LevelSystem == "WIN98SE"\n'
                      '  ${OrIf} $LevelSystem == "WINME"\n'
                      '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n'
                      '    File "../build/WKW120.VXD"\n'
                      '    File "../build/W120/WKW1209.SYS"\n'
                      '    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n')
        ini = 'WriteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate" "1"'
        guard = ('  ${If} $LevelSystem == "WIN95"\n  ${OrIf} $LevelSystem == "WIN95R2"\n'
                 '  ${AndIf} $Approximate == 1\n')
        base = 'Section "-WINWDM base"\n' + guard + '    ' + ini + '\n  ${EndIf}\nSectionEnd\n'
        section = 'Section /o "Report WDM 1.20 (approximate)" SecWdm120\n'
        section += supplement + '  ${EndIf}\n'
        section += '  WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1\nSectionEnd\n'
        taken = ('  ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"\n'
                 '  IfErrors skept\n'
                 '  StrCmp $0 1 0 skept\n'
                 '  DeleteRegValue HKLM "${W120VXD}" "StaticVxD"\n'
                 '  Delete /REBOOTOK "$SYSDIR\\WKW120\\WKW120.SYS"\n'
                 '  Delete /REBOOTOK "$SYSDIR\\WKW120\\WKW1209.SYS"\n'
                 '  Delete /REBOOTOK "$SYSDIR\\WKW120\\WKD*.SYS"\n'
                 '  RMDir /REBOOTOK "$SYSDIR\\WKW120"\n'
                 '  skept:\n')
        uninstaller = ('Section "Uninstall"\n' + taken +
                       '  ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"\n'
                       '  IfErrors kept\n'
                       '  StrCmp $0 1 0 kept\n'
                       '  DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"\n'
                       '  kept:\n'
                       '  DeleteRegKey HKLM "${ARP}"\nSectionEnd\n')
        cleanup = ('Function Wdm120Cleanup\n'
                   '  StrCmp $Wdm120Placed "2" 0 w120_clean_9x\n'
                   '  Goto w120_clean_record\n'
                   '  w120_clean_9x:\n'
                   '  StrCmp $Wdm120Placed "1" 0 w120_clean_done\n'
                   '  Delete "$SYSDIR\\WKW120\\WKW120.VXD"\n'
                   '  Delete "$SYSDIR\\WKW120\\WKW120.SYS"\n'
                   '  Delete "$SYSDIR\\WKW120\\WKW1209.SYS"\n'
                   '  Delete "$SYSDIR\\WKW120\\WKD*.SYS"\n'
                   '  RMDir "$SYSDIR\\WKW120"\n'
                   '  IfFileExists "$SYSDIR\\WKW120\\*.*" w120_clean_kept\n'
                   '  w120_clean_record:\n'
                   '  w120_clean_kept:\n'
                   '  w120_clean_done:\n'
                   'FunctionEnd\n')
        section += cleanup
        self.assertEqual(cn.approximate_source(base + section + uninstaller), [])
        self.assertIn("the staged AVStream probe must be inside the optional 98-family block",
                      cn.approximate_source(base + section.replace('    File "../build/W120/WKW1209.SYS"\n', '') +
                                            uninstaller))
        self.assertIn("the uninstaller does not take the supplement back under the kit's record",
                      cn.approximate_source(base + section + uninstaller.replace(
                          '  Delete /REBOOTOK "$SYSDIR\\WKW120\\WKW1209.SYS"\n', '')))
        self.assertTrue(cn.approximate_source(base.replace(ini, '') + section + uninstaller))
        fault = "setup's cleanup does not take back the files and folder of the placed 98-family supplement"
        for line in cleanup.splitlines(keepends=True):
            if line.lstrip().startswith(('StrCmp $Wdm120Placed "1"', 'Delete ', 'RMDir ', 'IfFileExists ')):
                with self.subTest(removed=line.strip()):
                    self.assertIn(fault, cn.approximate_source(base + section.replace(cleanup, cleanup.replace(line, '')) + uninstaller))
        probe_delete = '  Delete "$SYSDIR\\WKW120\\WKW1209.SYS"\n'
        early = cleanup.replace(probe_delete, '').replace('  w120_clean_9x:\n', probe_delete + '  w120_clean_9x:\n')
        self.assertIn(fault, cn.approximate_source(base + section.replace(cleanup, early) + uninstaller))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"\n', '')))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"\n', '')))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'StrCmp $0 1 0 kept\n', '')))
        # Each branch must skip the delete: a comparison falling through on
        # both outcomes, no error test, a jump to another label.
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'StrCmp $0 1 0 kept\n', 'StrCmp $0 1 0 0\n')))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            '  IfErrors kept\n', '')))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'IfErrors kept\n', 'IfErrors elsewhere\n')))
        # The write in the Else arm, outside both guards, or a second time.
        self.assertTrue(cn.approximate_source(base.replace('    ' + ini, '  ${Else}\n    ' + ini)
                                              + section + uninstaller))
        self.assertTrue(cn.approximate_source(base.replace(guard + '    ' + ini + '\n  ${EndIf}',
                                                           '  ' + ini)
                                              + section + uninstaller))
        self.assertTrue(cn.approximate_source(base.replace(ini, ini + '\n    ' + ini)
                                              + section + uninstaller))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            'Section "Uninstall"\n', 'Section "Uninstall"\n  WriteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate" "1"\n')))
        before_key = ('Section "Uninstall"\n'
                      '  ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"\n'
                      '  IfErrors kept\n'
                      '  StrCmp $0 1 0 kept\n'
                      '  DeleteRegKey HKLM "${ARP}"\n'
                      '  DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"\n'
                      '  kept:\nSectionEnd\n')
        self.assertTrue(cn.approximate_source(base + section + before_key))
        # The supplement (design record 0039, section 5, step 6; record 0042,
        # section 4.7): its VxD key written outside the Windows 98 and Me
        # block, twice, or not at all; the kit's record of it written after
        # its files or not at all; the uninstaller taking it back without the
        # record, leaving its folder, or after the kit's key goes.
        self.assertTrue(cn.approximate_source(base + section.replace(supplement, '') + uninstaller))
        self.assertTrue(cn.approximate_source(base + section.replace(
            '  ${EndIf}\n  WriteRegDWORD HKLM "${ARP}" "WdmApproximate"',
            '  ${EndIf}\n  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n'
            '  WriteRegDWORD HKLM "${ARP}" "WdmApproximate"').replace(
            '    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n', '') + uninstaller))
        self.assertTrue(cn.approximate_source(base + section.replace(
            '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n    File "../build/WKW120.VXD"\n',
            '    File "../build/WKW120.VXD"\n    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n') + uninstaller))
        self.assertTrue(cn.approximate_source(base + section.replace(
            '    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1\n', '') + uninstaller))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            '  ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"\n', '')))
        self.assertTrue(cn.approximate_source(base + section + uninstaller.replace(
            '  RMDir /REBOOTOK "$SYSDIR\\WKW120"\n', '')))
        probe = '    File "../build/W120/WKW1209.SYS"\n'
        static_vxd = '    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n'
        for changed in (section.replace(probe, ''), section.replace(probe + static_vxd, static_vxd + probe)):
            self.assertIn("the staged AVStream probe must be inside the optional 98-family block",
                          cn.approximate_source(changed + uninstaller))
        self.assertIn("the uninstaller does not take the supplement back under the kit's record",
                      cn.approximate_source(section + uninstaller.replace(
                          '  Delete /REBOOTOK "$SYSDIR\\WKW120\\WKW1209.SYS"\n', '')))
        self.assertIn("the uninstaller removes the kit's key before the supplement",
                      cn.approximate_source(base + section + uninstaller.replace(
                          'Section "Uninstall"\n', 'Section "Uninstall"\n  DeleteRegKey HKLM "${ARP}"\n')))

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
                          text.index('    wdm120_scan_done:\n  ${EndIf}\n') + len('    wdm120_scan_done:\n  ${EndIf}\n')]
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
            text.replace('  DeleteRegKey HKLM "${ARP}"\n' + end, end + '  DeleteRegKey HKLM "${ARP}"\n')))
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
        self.real = cn.compile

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

    def test_a_passing_check_keeps_the_callers_files(self):
        def compile_(makensis, scratch, defines, script):
            probe = [b"PROB"] if "-DWITH_WPA" in defines else []
            data = installer(([UNSELECTED] if script == "desktop.nsi" else []) + [b"ABCD"] + probe + [b"uninstaller"])
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(data)
            return 0, stub_log(b"ABCD", defines) + (PROBE_LOG if "-DWITH_WPA" in defines else "")
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)
        self.assertIn("2 files, 2 matched the build", out)
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

    def test_two_trailing_blocks_are_the_uninstaller(self):
        # NSIS 3.x appends the uninstaller as a deflated block then a stored
        # one; the reader accepts any number of trailing uninstaller blocks.
        def compile_(makensis, scratch, defines, script):
            first = deflate(UNSELECTED) if script == "desktop.nsi" else b""
            data = (b"\xef\xbe\xad\xde" + b"NullsoftInst" + b"\0" * 8
                    + (struct.pack("<I", 0x80000000 | len(first)) + first if first else b"")
                    + struct.pack("<I", 0x80000000 | len(deflate(b"ABCD"))) + deflate(b"ABCD")
                    + (struct.pack("<I", 4) + b"PROB" if "-DWITH_WPA" in defines else b"")
                    + struct.pack("<I", 0x80000000 | len(deflate(b"body"))) + deflate(b"body")
                    + struct.pack("<I", len(b"\xef\xbe\xad\xdeNullsoftInst")) + b"\xef\xbe\xad\xdeNullsoftInst")
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(data)
            return 0, stub_log(b"ABCD", defines) + (PROBE_LOG if "-DWITH_WPA" in defines else "")
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)

    def test_a_failing_check_keeps_the_callers_files(self):
        cn.compile = lambda makensis, scratch, defines, script: (3, "fake makensis: refused\n")
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertIn("4 fault(s)", out)
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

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
        def compile_(makensis, scratch, defines, script):
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(installer(([UNSELECTED] if script == "desktop.nsi" else []) + [b"BAD!", b"uninstaller"]))
            return 0, stub_log(b"BAD!", defines) + (PROBE_LOG if "-DWITH_WPA" in defines else "")
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertIn("4 fault(s)", out)
        self.assertEqual(self.sentinel(), CALLER)

    def test_reader_checks_the_probe_in_the_plugin_directory(self):
        def compile_(makensis, scratch, defines, script):
            out = os.path.join(self.build, "DESKTOP", "SETUP.EXE")
            if "-DWITH_WPA" not in defines:
                return 1, "outside this test"
            with open(out, "wb") as f:
                f.write(installer([UNSELECTED, b"ABCD", b"FAIL", b"uninstaller"]))
            return 0, stub_log(b"ABCD", defines) + PROBE_LOG
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertRegex(out, r"FAIL WPADET.EXE .*not a built file")

    def test_variants_include_standalone_and_both_defines(self):
        self.assertEqual(cn.BUILDS[0], ("wpa-setup", (), "wpasetup.nsi"))
        self.assertIn(("wpa", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"), cn.BUILDS)

    def test_dummy_inputs_include_all_wpa_programs(self):
        cn.dummy_inputs(self.build)
        for name in ("WKWPA.EXE", "WKWPASVC.EXE", "WPADET.EXE", "WKNWPAP.SYS", "WKNWPA.VXD"):
            with open(os.path.join(self.build, name), "rb") as f:
                self.assertEqual(f.read(), ("dummy input " + name).encode("ascii"))

    def test_cleanup_refuses_a_folder_the_check_did_not_make(self):
        with self.assertRaises(ValueError):
            cn.cleanup(self.parent)
        self.assertEqual(self.sentinel(), CALLER)


if __name__ == "__main__":
    argv = sys.argv[:1] if sys.argv[1:] == ["selftest"] else sys.argv
    r = unittest.main(argv=argv, exit=False, verbosity=1,
                      testRunner=unittest.TextTestRunner(stream=sys.stdout)).result
    sys.exit(0 if r.wasSuccessful() else 1)
