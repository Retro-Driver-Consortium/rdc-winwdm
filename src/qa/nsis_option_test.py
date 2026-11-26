"""Host checks of the approximate WDM installer option (record 0040, 5.2).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import re
import struct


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


def selftest():
    src = Path(__file__).resolve().parents[1]
    spec = importlib.util.spec_from_file_location("check_nsis", src / "installer/check_nsis.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    # The compile log as makensis -V4 writes it (no selection shown there),
    # and the compiled header the default is read from.
    log = ('Section: "Report WDM 1.20 (approximate)" ->(SecWdm120)\n'
           'WriteRegDWORD: HKLM\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\WdmApproximate=1\n'
           'WriteINIStr: $WINDIR\\SYSTEM.INI\\WINWDM\\WdmApproximate\\1\n'
           'WriteRegStr: HKLM\\System\\CurrentControlSet\\Services\\VxD\\WKW120\\StaticVxD=$SYSDIR\\WKW120\\WKW120.VXD\n'
           'SectionEnd\n')
    off = header([("WDM software driver and WINWDM Info", 0x11), (module.APPROXIMATE, 0)])
    on = header([("WDM software driver and WINWDM Info", 0x11), (module.APPROXIMATE, 1)])
    assert module.approximate_option(log, off) == []
    assert module.approximate_option(log, on) == ["approximate WDM section is selected by default"]
    assert module.approximate_option(log, header([("other", 0)]))
    assert module.approximate_option(log.replace('WriteRegDWORD:', 'SectionEnd\nWriteRegDWORD:'), off)
    assert module.approximate_option(log.replace('WriteINIStr:', 'SectionEnd\nWriteINIStr:'), off)
    assert module.approximate_option(log.replace('WdmApproximate=1', 'WdmApproximate=0'), off)
    assert module.approximate_option(log.replace('SYSTEM.INI', 'WIN.INI'), off)
    assert module.approximate_option('', off)
    assert module.approximate_option(log.replace('WriteRegStr:', 'SectionEnd\nWriteRegStr:'), off)
    text = (src / "installer/desktop.nsi").read_text()
    assert module.approximate_source(text) == []
    assert re.search(r'^Section /o "Report WDM 1.20 \(approximate\)" SecWdm120$', text, re.M)
    write = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1'
    ini = 'WriteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate" "1"'
    section = re.search(r'^Section /o "Report WDM 1.20 \(approximate\)" SecWdm120$(.*?)^SectionEnd$', text, re.M | re.S)
    assert section and write in section.group(1) and ini in section.group(1)
    assert '${If} ${IsWin95}' in section.group(1)
    assert '${ElseIf} ${IsWin98}' in section.group(1) and 'File "../build/W120/WKW120.SYS"' in section.group(1)
    assert text.count(write) == 1 and text.count(ini) == 1
    assert '!insertmacro MUI_PAGE_COMPONENTS' in text
    assert 'Call Wdm120Option' in text and '${AndIfNot} ${IsWin95}' in text
    assert '${AndIfNot} ${IsWin98}' in text and '${AndIfNot} ${IsWinME}' in text
    assert '${AndIfNot} ${IsWin2000}' in text and '${ElseIf} ${IsWin2000}' in section.group(1)
    assert 'File /oname=WKW120L.TMP "../build/W120/WKW120L.SYS"' in section.group(1)
    # The failed install's cleanup on 2000 deletes only the files the run
    # moved, each behind its count, and keeps the record while one of them
    # is still there.
    at = text.index('Function Wdm120Cleanup')
    cleanup = text[at:text.index('FunctionEnd', at)].replace('\r\n', '\n')
    for count, name in ((3, 'WKW120U.SYS'), (2, 'WKW120L.SYS'), (1, 'WKW120.SYS')):
        assert ('  IntCmp $Wdm120Moved %d 0 +2 0\n    Delete "$SYSDIR\\drivers\\%s"\n' % (count, name)) in cleanup
        assert ('  IntCmp $Wdm120Moved %d 0 +2 0\n    IfFileExists "$SYSDIR\\drivers\\%s" w120_clean_kept\n'
                % (count, name)) in cleanup
    assert cleanup.index('w120_clean_kept\n') < cleanup.index('  w120_clean_record:')
    # Kept, the record's count is written again for the files still owned,
    # its failure told with the files named.
    kept = cleanup[cleanup.index('  w120_clean_kept:'):]
    assert ('    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved\n    IfErrors 0 w120_clean_kept_note\n'
            '      MessageBox MB_OK|MB_ICONEXCLAMATION "Some files of the WDM 1.20 supplement could not be removed, '
            'and the kit\'s record') in kept
    # The count claimed before each move, never after it.
    w2k = section.group(1)[section.group(1).index('${ElseIf} ${IsWin2000}'):].replace('\r\n', '\n')
    for count, name in ((1, 'WKW120'), (2, 'WKW120L'), (3, 'WKW120U')):
        claim = w2k.index('WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" %d\n' % count)
        move = w2k.index('Rename "$INSTDIR\\%s.TMP"' % name)
        assert claim < move
        assert move < w2k.index('StrCpy $Wdm120Moved "%d"' % count)
    # The uninstall stops, everything kept, when the count cannot be read.
    uninstall = text[text.index('Section "Uninstall"'):].replace('\r\n', '\n')
    count_read = uninstall.index('ReadRegDWORD $Wdm120Count HKLM "${ARP}" "Wdm120Moved"\n    IfErrors 0 wdm120_count_read\n')
    # A record present but unreadable stops it too; the record found among
    # the key's values first, its absence alone going on.
    assert 'EnumRegValue $4 HKLM "${ARP}" $3\n' in uninstall
    assert ('ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"\n    IfErrors wdm120_record_unread\n') in uninstall
    assert uninstall.index('    wdm120_record_unread:') < uninstall.index('Abort\n    wdm120_count_read:')
    assert count_read < uninstall.index("ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 inuse' $1")
    assert 'Abort\n    wdm120_count_read:' in uninstall
    assert cleanup.count('DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"') == 1
    assert cleanup.index('  w120_clean_record:') < cleanup.index('DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"')
    # A failed install takes back the supplement in every build: the
    # failure callback outside every conditional block, its call of the
    # cleanup outside its own.
    at = text.index('Function .onInstFailed')
    depth = 0
    for line in text[:at].splitlines():
        line = line.strip()
        if line.startswith('!ifdef') or line.startswith('!ifndef'):
            depth += 1
        elif line.startswith('!endif'):
            depth -= 1
    assert depth == 0
    body = text[at:text.index('FunctionEnd', at)]
    assert 'Call Wdm120Cleanup' in body and body.rfind('!endif') < body.index('Call Wdm120Cleanup')
    print("nsis_option selftest passed")


if __name__ == "__main__":
    selftest()
