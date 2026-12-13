"""Host checks for the shared NSIS Windows version probe.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re


def selftest():
    path = Path(__file__).resolve().parents[1] / "installer/setup_system.nsh"
    source = path.read_text(encoding="ascii")
    probe = re.search(
        r'(?m)^  \$\{IfNot\} \$\{IsNT\}\n((?:^ {4}[^\n]+\n)+)^  \$\{EndIf\}$',
        source,
    )
    assert probe and source.count('"VersionNumber"') == probe[1].count('"VersionNumber"') == 1
    assert probe[1].index('StrCpy $1 $0 5\n') < probe[1].index('StrCpy $0 $0 "" 5\n')
    assert 'IntFmt $2 "%u" $0\n    ${If} $0 == $2\n' in probe[1]
    branches = dict(re.findall(
        r'\$\{(?:If|ElseIf)\} \$1 == "([^"]+)"\n(.*?)^        Goto done$', probe[1], re.M | re.S
    ))
    assert set(branches) == {"4.00.", "4.10.", "4.90."}

    def detect(version, fallback="", winver_build=0, is_nt=False):
        # The probe requires the build to round-trip through IntFmt "%u".
        if is_nt:
            return fallback
        prefix, build = version[:5], version[5:]
        if prefix not in branches or not re.fullmatch(r"0|[1-9][0-9]{0,9}", build):
            return fallback
        number = int(build)
        if number > 0xffffffff:
            return fallback
        branch = branches[prefix]
        systems = re.findall(r'StrCpy \$LevelSystem "([^"]+)"', branch)
        threshold = re.search(r'\$\{If\} \$0 U>= (\d+)', branch)
        winver = re.search(r'\$\{OrIf\} \$\{AtLeastBuild\} (\d+)', branch)
        if ((threshold and number >= int(threshold[1]))
                or (winver and winver_build >= int(winver[1]))):
            return systems[1]
        return systems[0]

    for version, expected in (
        ("4.00.950", "WIN95"),
        ("4.00.1111", "WIN95R2"),
        ("4.10.1998", "WIN98"),
        ("4.10.2222", "WIN98SE"),
        ("4.90.3000", "WINME"),
    ):
        assert detect(version) == expected, version
        for nt_system in ("NT4", "NT4SP3", "WIN2000"):
            assert detect(version, fallback=nt_system, is_nt=True) == nt_system, version
    assert detect("4.00.950", winver_build=1111) == "WIN95R2"
    for version in ("", "4.9", "abc", "4.10.", "4.10.xyz", "4.10.2222xyz", "4.10x2222"):
        assert detect(version) == "", version
        assert detect(version, fallback="WIN98SE") == "WIN98SE", version
    nt = source.split('${ElseIf} ${IsNT}', 1)[1]
    assert re.search(
        r"System::Call 'kernel32::GetVersion\(\) i \.r0'\n"
        r"    IntOp \$0 \$0 & 0xffff\n    \$\{If\} \$0 == 0\n"
        r'[^\n]*\n      SetRegView 64\n      ClearErrors\n'
        r'      ReadRegStr \$0 HKLM "Software\\Microsoft\\Windows NT\\CurrentVersion" "CurrentVersion"\n'
        r'      SetRegView lastused\n      IfErrors done\n'
        r'    \$\{Else\}\n      IntOp \$1 \$0 >> 8\n      IntOp \$0 \$0 & 0xff\n'
        r'      StrCpy \$0 "\$0\.\$1"\n    \$\{EndIf\}', nt)
    assert source.count('"CurrentVersion"') == 1
    supported = dict(re.findall(r'\$\{(?:If|ElseIf)\} \$0 == "([^"]+)"\n'
                                r' +StrCpy \$LevelSystem "([^"]+)"', nt))
    assert supported == {"5.1": "WINXP", "5.2": "WIN2003"}
    vista = nt.split('${ElseIf} $0 == "6.0"', 1)[1]
    assert re.search(r'"ProductType"\n +IfErrors done\n +StrCmp \$0 "WinNT" 0 done\n'
                     r' +StrCpy \$LevelSystem "WINVISTA"', vista)
    assert 'IfErrors done' in nt.split('"CurrentVersion"', 1)[1].split('${If}', 1)[0]
    assert 'StrCpy $LevelSystem ""' in source and 'Pop $2\n    Pop $1\n    Pop $0' in source
    assert ('${ElseIf} ${IsWin2000}\n    StrCpy $LevelSystem "WIN2000"\n'
            '  ${ElseIf} ${IsNT}') in source
    print("nsis_version_probe selftest passed")


if __name__ == "__main__":
    selftest()
