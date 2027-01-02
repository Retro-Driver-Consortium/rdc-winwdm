#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compile and run the DESKTOP Setup policy with simulated system identities."""

import hashlib
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
from check_nsis import (approved_release_notes_source, converter_source, desktop_page_source,
                        installer_review_source, installer_scripts, upgrade_source, wdm600_cng_source)

PAGE_PROBE = r'''
!macro ReadRadio control
  System::Call 'user32::IsWindowEnabled(p ${control}) i .r1'
  ${NSD_GetState} ${control} $2
  IntOp $1 $1 * 2
  IntOp $1 $1 + $2
  StrCpy $3 "$3$1"
!macroend

'''


def function(source, name):
    match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", source, re.M | re.S)
    if match is None:
        raise RuntimeError("Missing DESKTOP function " + name)
    return match.group()



def kmdf_level_page(makensis, compile_only=False):
    """Probe the real NT 4.0 levels page before it enters its message loop."""
    levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    target = function(levels, "TargetPage")
    target = target.replace("  Pop $0\n  ; Match the section", "  Pop $TestWdmReason\n  ; Match the section")
    target = target.replace("  nsDialogs::Show\n", "  Call ProbeKmdfLevels\n  nsDialogs::Show\n")
    pages = target + "".join(function(levels, name) for name in (
        "ChooseWdm600", "LevelAvailability", "CreateWdm9xChoice", "ToggleApproximate",
        ))
    pages += function(kmdf, "KmdfUpdateLevel600")
    radio_probe = PAGE_PROBE
    program = r"""Unicode false
Name "KMDF WDM level page test"
OutFile "kmdf-level-page.exe"
RequestExecutionLevel user
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"
!include "FileFunc.nsh"
!addincludedir "@INSTALLER@"
!include "setup_levels.nsh"
Var TestWdmReason
Var KmdfMsAvail
Var KmdfRequested
Var KmdfOwnArch
Var KmdfInstalled
Page custom TargetPage
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section /o "KMDF" SecKmdf
SectionEnd
Function .onInit
  StrCpy $LevelSystem "NT4"
  !insertmacro LoadLevelPolicy
  StrCpy $Target $DefaultWdm
  ${GetParameters} $0
  ${GetOptions} $0 "/INSTALLED" $1
  ${If} ${Errors}
    StrCpy $KmdfMsAvail 1
    StrCpy $KmdfRequested "1.9"
    !insertmacro SelectSection ${SecKmdf}
  ${Else}
    StrCpy $KmdfNeedsLevel600 3
  ${EndIf}
FunctionEnd
@RADIO@
Function ProbeKmdfLevels
  StrCpy $3 ""
  !insertmacro ReadRadio $Wdm0
  !insertmacro ReadRadio $Wdm1
  !insertmacro ReadRadio $Wdm2
  !insertmacro ReadRadio $Wdm3
  !insertmacro ReadRadio $Wdm4
  !insertmacro ReadRadio $ApproxBox
  ${NSD_GetText} $TestWdmReason $0
  FileOpen $1 "$EXEDIR\page.txt" w
  FileWrite $1 "$3$\r$\n$0$\r$\n"
  FileClose $1
  Quit
FunctionEnd
@PAGES@
""".replace("@INSTALLER@", str(INSTALLER)).replace("@RADIO@", radio_probe).replace("@PAGES@", pages)
    build = Path(os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build"))
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kmdf-level-page-", dir=build) as directory:
        scratch = Path(directory)
        environment = dict(os.environ, TEMP=directory, TMP=directory)
        (scratch / "kmdf-level-page.nsi").write_text(program, encoding="ascii")
        subprocess.run([makensis, "/V2", "kmdf-level-page.nsi"], cwd=scratch,
                       env=environment, check=True)
        if compile_only:
            return
        output = scratch / "page.txt"
        for switches in ([], ["/INSTALLED"]):
            output.unlink(missing_ok=True)
            subprocess.run([str(scratch / "kmdf-level-page.exe"), *switches], cwd=scratch,
                           env=environment, timeout=15, check=True)
            result = output.read_text(encoding="ascii").splitlines()
            want = ["000031", "Microsoft's KMDF requires WDM 6.00."]
            if result != want:
                raise RuntimeError(f"NT4 Microsoft KMDF page {switches}: got {result}, expected {want}")
        print("DESKTOP Setup Microsoft KMDF page: 2 runtime cases passed")


def wdm120_write_failure_cases(scratch, environment, makensis, source, compile_only=False):
    # Start with the Windows 2000 files and mark already placed. Use the
    # production write and cleanup paths with the registry in scratch INIs.
    section = source.split('Section /o "Report WDM 1.20 (approximate)" SecWdm120\n', 1)[1]
    placed = section.split('    w2k_placed:\n  ${EndIf}\n', 1)[1].split("SectionEnd", 1)[0]
    program = r"""
!include "LogicLib.nsh"
Name "WDM 1.20 write failure test"
OutFile "wdm120-write-failure.exe"
RequestExecutionLevel user
SilentInstall silent
!define W120BUSY "mark could not be removed"
Var NativeAddonInstalled
Var Wdm120ApproxBefore
Var Wdm120Held
Var RestartNoted
Var Wdm120Moved
Var Wdm120Placed
Var SetupComponentFailed
Var TestFailure
Var Approximate
Section
  StrCpy $INSTDIR "$EXEDIR"
  StrCpy $Approximate 1
  StrCpy $Wdm120Placed 2
  StrCpy $Wdm120Moved 4
  StrCpy $Wdm120Held 1
  ReadINIStr $TestFailure "$EXEDIR\wdm120-write.ini" "test" "fail"
  Call SaveApproximate
SectionEnd
Function RemoveUsbdScratch
FunctionEnd
Function Remove98Supplement
  SetErrors
FunctionEnd
; The four stubs' WDM 6.00 claims (setup_wks600.nsh), in the scratch record:
; none is seeded, so each deletion finds the value absent, as DeleteKitValue
; accepts.
!macro Wdm2000DropClaims failure
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120L.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120U.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120A.SYS"
!macroend
Function SaveApproximate
""" + placed + "FunctionEnd\n"
    for name in ("Wdm120Cleanup", "Wdm120Remove", "Wdm120DropMark"):
        program += function(source, name)
    program = program.replace('$SYSDIR', '$EXEDIR')
    program = program.replace(
        r'ReadRegDWORD $Wdm120ApproxBefore HKLM "${WDMREPORTKEY}" "WdmApproximate"',
        r'ReadINIStr $Wdm120ApproxBefore "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate"')
    # The first write of the level is the 98 family's ($Wdm120Placed 1).
    program = program.replace(r'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate',
                              'Abort "Unexpected 98-family path"', 1)
    for key, ini, section, fail in (("WDMREPORTKEY", "system", "report", "system"),
                                    ("ARP", "kit", "kit", "kit")):
        write = rf'WriteINIStr "$EXEDIR\wdm120-{ini}.ini" "{section}" "WdmApproximate"'
        program = program.replace(f'WriteRegDWORD HKLM "${{{key}}}" "WdmApproximate" $Approximate',
                                  f'${{If}} $TestFailure == "{fail}"\n'
                                  + ('  ${OrIf} $TestFailure == "kit-and-restore"\n' if fail == "kit" else '')
                                  +
                                  f'  SetErrors\n${{Else}}\n  {write} "$Approximate"\n${{EndIf}}')
        program = program.replace(f'DeleteRegValue HKLM "${{{key}}}" "WdmApproximate"',
                                  write.replace("WriteINIStr", "DeleteINIStr"))
    program = program.replace(
        r'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore',
        r'WriteINIStr "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate" "$Wdm120ApproxBefore"')
    restore = r'WriteINIStr "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate" "$Wdm120ApproxBefore"'
    program = program.replace(restore, '${If} $TestFailure == "kit-and-restore"\n'
                              '  SetErrors\n${Else}\n  ' + restore + '\n${EndIf}')
    # The harness seeds at most one SYSTEM value.
    program = program.replace(r'DeleteRegKey /ifempty HKLM "${WDMREPORTKEY}"',
                              r'DeleteINISec "$EXEDIR\wdm120-system.ini" "report"')
    program = re.sub(r'DeleteRegValue HKLM "\$\{ARP\}" ("Wdm120(?:Supplement|Moved)")',
                     r'DeleteINIStr "$EXEDIR\\wdm120-kit.ini" "kit" \1', program)
    program = program.replace(r'WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved',
                              r'WriteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm120Moved" "$Wdm120Moved"')
    program = program.replace(r'DeleteRegKey HKLM "${W120MARK}"', r'Delete "$EXEDIR\wdm120.mark"')
    messages = []

    def capture_message(match):
        name = f"TestMessage{len(messages)}"
        messages.append(f"Function {name}\n"
                        r'  FileOpen $9 "$EXEDIR\wdm120-message.txt" a' "\n"
                        "  FileSeek $9 0 END\n"
                        rf'  FileWrite $9 {match[2][:-1]}$\r$\n"' "\n"
                        "  FileClose $9\nFunctionEnd\n")
        return match[1] + "Call " + name

    program = re.sub(r'(?m)^([ \t]*)MessageBox \S+ (".*") /SD IDOK$',
                     capture_message, program) + "".join(messages)
    if re.search(r'(?m)^[ \t]*(?:\w+ HKLM|System::Call|ExecWait|MessageBox)', program):
        raise RuntimeError("WDM 1.20 failure test still contains a live registry, process or message command")
    (scratch / "wdm120-write-failure.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "wdm120-write-failure.nsi"], cwd=scratch, env=environment, check=True)
    if compile_only:
        return

    drivers = scratch / "drivers"
    drivers.mkdir(exist_ok=True)
    files = [drivers / f"WKW120{suffix}.SYS" for suffix in ("", "L", "U", "A")]
    system = scratch / "wdm120-system.ini"
    kit = scratch / "wdm120-kit.ini"
    mark = scratch / "wdm120.mark"
    message = scratch / "wdm120-message.txt"
    cases = (("system", "2"), ("kit", "0"), ("kit", None), ("kit-and-restore", "2"))
    for fail, previous in cases:
        (scratch / "wdm120-write.ini").write_text(f"[test]\nfail={fail}\n", encoding="ascii")
        system.write_text(f"[report]\nWdmApproximate={previous}\n" if previous is not None else "",
                          encoding="ascii")
        kit.write_text("[kit]\nWdm120Supplement=2\nWdm120Moved=4\nWdmApproximate=2\n", encoding="ascii")
        for path in [*files, mark]:
            path.touch()
        message.unlink(missing_ok=True)
        run = subprocess.run([str(scratch / "wdm120-write-failure.exe"), "/S"],
                             cwd=scratch, env=environment, timeout=15)
        actual = (run.returncode, any(path.exists() for path in [*files, mark]),
                  kit.read_text(encoding="ascii").strip().splitlines(),
                  system.read_text(encoding="ascii").strip().splitlines() if system.exists() else [],
                  message.read_text(encoding="ascii").splitlines() if message.exists() else [])
        remaining = "1" if fail == "kit-and-restore" else previous
        messages_expected = ["The approximate WDM choice could not be saved."]
        if fail == "kit-and-restore":
            messages_expected.insert(0, "Setup could not restore the previous SYSTEM WdmApproximate setting. The new value may still be set.")
        expected = (2, False, ["[kit]", "WdmApproximate=2"],
                    ["[report]", f"WdmApproximate={remaining}"] if remaining is not None else [],
                    messages_expected)
        if actual != expected:
            raise RuntimeError(f"WDM 1.20 {fail} write failure with SYSTEM={previous}: {actual}")
    print(f"DESKTOP Setup Windows 2000 WDM choice: {len(cases)} write failure cases passed")


def wdm120_count_cases(scratch, environment, makensis, source, compile_only=False):
    """Issue 0036: the count of WDM 1.20 stubs names a file that was claimed and
    not moved. Setup's and the uninstaller's own Wdm120Settle and hash run over
    each state a cut leaves, in a scratch folder."""
    wks = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")
    hashing = "".join("Function " + prefix + "Wdm600FileHash\n" + wks.split(
        "Function ${prefix}Wdm600FileHash\n", 1)[1].split("FunctionEnd\n", 1)[0].replace("${prefix}", prefix) + "FunctionEnd\n"
        for prefix in ("", "un."))
    settle = source[source.index("!macro Wdm120SettleFunction prefix\n"):
                    source.index('!insertmacro Wdm120SettleFunction "un."\n')] + '!insertmacro Wdm120SettleFunction "un."\n'
    for name, lowered in (("settle", settle), ("unsettled", settle.replace("  IntOp $Wdm120Moved $Wdm120Moved - 1\n", "")),
                          ("blind", settle.replace("    StrCmp $4 $Wdm600Hash settled\n", ""))):
        program = r"""Unicode false
!include "LogicLib.nsh"
Name "WDM 1.20 count test"
OutFile "%s.exe"
RequestExecutionLevel user
SilentInstall silent
Var Wdm120Moved
Var Wdm600Hash
!include "%s"
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."
Section
  StrCpy $INSTDIR "$EXEDIR\kit"
  ReadINIStr $Wdm120Moved "$EXEDIR\count.ini" "test" "count"
  StrCpy $3 three
  StrCpy $4 four
  Call Wdm120Settle
  StrCpy $5 "told"
  IfErrors 0 +2
    StrCpy $5 "unread"
  WriteINIStr "$EXEDIR\count.ini" "test" "answer" "$Wdm120Moved $5 $3 $4"
SectionEnd
Section "Uninstall"
  Call un.Wdm120Settle
SectionEnd
""" % (name, INSTALLER / "setup_sha256.nsh") + hashing + lowered
        program = program.replace("$SYSDIR\\drivers", "$EXEDIR\\drivers")
        assert "$SYSDIR" not in program
        (scratch / (name + ".nsi")).write_text(program, encoding="ascii")
        subprocess.run([makensis, "/V2", name + ".nsi"], cwd=scratch, env=environment, check=True)
    if compile_only:
        return
    names = ["WKW120", "WKW120L", "WKW120U", "WKW120A"]
    # The claimed count, what is under the claimed name, whether its staged copy is there, and the kit's files then.
    cases = [(count, live, staged, count - (staged and live != "ours")) for count in range(1, 5)
             for live in (None, "ours", "another's") for staged in (False, True)] + [(0, None, False, 0)]

    def wrong(program):
        found = []
        for count, live, staged, want in cases:
            for folder in ("kit", "drivers"):
                shutil.rmtree(scratch / folder, ignore_errors=True)
                (scratch / folder).mkdir()
            for place, name in enumerate(names[:count], 1):
                if place < count:
                    (scratch / "drivers" / (name + ".SYS")).write_bytes(name.encode() + b" ours")
                else:
                    if live:
                        (scratch / "drivers" / (name + ".SYS")).write_bytes(name.encode() + b" " + live.encode())
                    if staged:
                        (scratch / "kit" / (name + ".TMP")).write_bytes(name.encode() + b" ours")
            (scratch / "count.ini").write_text("[test]\ncount=%u\n" % count, encoding="ascii")
            subprocess.run([str(scratch / (program + ".exe")), "/S"], cwd=scratch, env=environment, timeout=30, check=True)
            answer = (scratch / "count.ini").read_text(encoding="ascii").split("answer=", 1)[1].strip()
            if answer != "%u told three four" % want:
                found.append((count, live, staged, want, answer))
        return found

    faults = wrong("settle")
    if faults:
        raise RuntimeError("WDM 1.20 count: %r" % faults)
    for altered in ("unsettled", "blind"):
        if not wrong(altered):
            raise RuntimeError("WDM 1.20 count: an altered copy was not caught: " + altered)
    print(f"DESKTOP Setup Windows 2000 stub count: {len(cases)} states, 2 altered copies caught")


def uninstall_retire_cases(scratch, environment, makensis, compile_only=False):
    """Runs desktop.nsi's own WK_LOG_RETIRE block (the first lines of the
    uninstall section) with its three system calls answered from mock.ini:
    neither device, an open that fails otherwise, a busy device that then
    agrees, one that stays busy, and a refusal."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    head = "  ${IfNot} ${IsNT}\n"
    tail = "    log_retired:\n"
    if head not in uninstall or uninstall.count(tail) != 1:
        raise RuntimeError("Missing DESKTOP log retirement block")
    block = uninstall.split(head, 1)[1].split(tail, 1)[0]
    calls = {
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WDMKIT\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'":
            'ReadINIStr $0 "$EXEDIR\\mock.ini" open wdmkit\n    ReadINIStr $R9 "$EXEDIR\\mock.ini" open wdmkit_error\n    Push $R9',
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WKW120\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'":
            'ReadINIStr $0 "$EXEDIR\\mock.ini" open wkw120\n    ReadINIStr $R9 "$EXEDIR\\mock.ini" open wkw120_error\n    Push $R9',
        "System::Call 'kernel32::DeviceIoControl(i r0, i 0x83372C14, i 0, i 0, i 0, i 0, *i .r4, i 0) i .r1 ?e'":
            'Call MockRetire',
        "System::Call 'kernel32::CloseHandle(i r0)'":
            "IntOp $R7 $R7 + 1",
        "Sleep 250":
            "IntOp $R6 $R6 + 250",
        "Call un.AppendSetupLog":
            "Call MockLog",
    }
    for call, mock in calls.items():
        if call not in block:
            raise RuntimeError(f"DESKTOP log retirement lacks {call}")
        block = block.replace(call, mock)
    if len(re.findall(r'(?m)^\s*Abort\s*$', block)) != 1 or "SetErrorLevel 2" not in block:
        raise RuntimeError("DESKTOP log retirement is not one stop")
    block = re.sub(r'(?m)^\s*Abort\s*$', "    Goto retire_stopped", block)
    program = "\n".join([
        "Unicode false",
        'OutFile "retire.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Var Outcome",
        "Function MockRetire",
        "  IntOp $R8 $R8 + 1",
        '  ReadINIStr $R9 "$EXEDIR\\mock.ini" ioctl busy',
        "  IntCmp $R8 $R9 0 0 mock_answer",
        "  StrCpy $1 0",
        "  Push 170",
        "  Return",
        "  mock_answer:",
        '  ReadINIStr $R9 "$EXEDIR\\mock.ini" ioctl error',
        "  StrCmp $R9 0 0 +4",
        "  StrCpy $1 1",
        "  Push 0",
        "  Return",
        "  StrCpy $1 0",
        "  Push $R9",
        "FunctionEnd",
        "Function MockLog",
        "  Exch $0",
        "  StrCpy $R5 $0",
        "  Pop $0",
        "FunctionEnd",
        "Section",
        "  StrCpy $R5 \"\"",
        "  StrCpy $R6 0",
        "  StrCpy $R7 0",
        "  StrCpy $R8 0",
        block.rstrip("\n"),
        "    log_retired:",
        '  StrCpy $Outcome "go"',
        "  Goto retire_done",
        "  retire_stopped:",
        '  StrCpy $Outcome "stop"',
        "  retire_done:",
        '  FileOpen $9 "$EXEDIR\\retire.txt" w',
        '  FileWrite $9 "$Outcome $R8 $R6 $R7|$R5"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "retire.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "retire.nsi"], cwd=scratch, env=environment, check=True)
    if compile_only:
        return
    # open: handle or -1 and its error; ioctl: busy answers, then error (0 agrees).
    # result: outcome, ioctl calls, ms slept, handles closed, then the line
    # each stop appends to the setup log.
    logged = "|Uninstall refused: the driver's log could not be stopped (WK_LOG_RETIRE, error %s)"
    cases = (
        ("neither device", ("-1", "2", "-1", "2"), ("0", "0"), "go 0 0 0|"),
        ("WDMKIT path not found, WKW120 not found", ("-1", "3", "-1", "2"), ("0", "0"), "go 0 0 0|"),
        ("an open that fails otherwise", ("-1", "5", "-1", "2"), ("0", "0"), "stop 0 0 0" + logged % 5),
        ("WKW120 open fails otherwise", ("-1", "2", "-1", "5"), ("0", "0"), "stop 0 0 0" + logged % 5),
        ("WDMKIT agrees", ("7", "0", "-1", "2"), ("0", "0"), "go 1 0 1|"),
        ("WKW120 busy three times, then agrees", ("-1", "2", "7", "0"), ("3", "0"), "go 4 750 1|"),
        ("busy for good", ("7", "0", "-1", "2"), ("1000", "0"), "stop 41 10000 1" + logged % 170),
        ("a refusal", ("7", "0", "-1", "2"), ("0", "1"), "stop 1 0 1" + logged % 1),
    )
    for name, opens, ioctl, expected in cases:
        (scratch / "mock.ini").write_text(
            "[open]\nwdmkit=%s\nwdmkit_error=%s\nwkw120=%s\nwkw120_error=%s\n"
            "[ioctl]\nbusy=%s\nerror=%s\n" % (*opens, *ioctl), encoding="ascii")
        result = scratch / "retire.txt"
        result.unlink(missing_ok=True)
        subprocess.run([str(scratch / "retire.exe")], cwd=scratch, env=environment, timeout=30)
        got = result.read_text(encoding="ascii") if result.is_file() else None
        if got != expected:
            raise RuntimeError(f"DESKTOP log retirement, {name}: got {got!r}, expected {expected!r}")
    print(f"DESKTOP uninstall log retirement: {len(cases)} compiled cases passed")


def uninstall_key_cases(scratch, environment, makensis, compile_only=False):
    """Runs desktop.nsi's own kit-key check (the lines after the kit key's
    DeleteRegKey up to arp_gone) with a missing key, a key that is still
    there, and an open that fails otherwise: only not found (2) or path not
    found (3) may reach the log deletes."""
    import winreg
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    # (The kits with an own 9x pair keep what is another's in the key,
    # un.KmdfLegacyDropKey: setup_kmdf_legacy_test.py.)
    head = '    DeleteRegKey HKLM "${ARP}"\n!endif\n'
    if uninstall.count(head) != 1 or uninstall.count("    arp_gone:\n") != 1:
        raise RuntimeError("Missing or ambiguous DESKTOP kit-key check")
    branch = uninstall.split(head, 1)[1].split("    arp_gone:\n", 1)[0]
    probe = "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 0x20019, *i .r3) i .r2'"
    if branch.count(probe) != 1 or len(re.findall(r'(?m)^\s*Abort "', branch)) != 1:
        raise RuntimeError("DESKTOP kit-key check is not one probe and one stop")
    branch = branch.replace(probe, probe.replace("i 0x80000002", "i r7").replace('t "${ARP}"', "t r6"))
    branch = re.sub(r'(?m)^\s*Abort "[^"]*"$', "    Goto key_kept", branch)
    program = "\n".join([
        "Unicode false",
        'OutFile "keyprobe.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Section",
        '  FileOpen $9 "$EXEDIR\\keyroot.txt" r',
        "  FileRead $9 $7",
        "  FileClose $9",
        '  FileOpen $9 "$EXEDIR\\keyname.txt" r',
        "  FileRead $9 $6",
        "  FileClose $9",
        branch.rstrip("\n"),
        "  arp_gone:",
        '  StrCpy $8 "gone"',
        "  Goto key_done",
        "  key_kept:",
        '  StrCpy $8 "kept"',
        "  key_done:",
        '  FileOpen $9 "$EXEDIR\\keyresult.txt" w',
        '  FileWrite $9 "$8 $2"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "keyprobe.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "keyprobe.nsi"], cwd=scratch, env=environment, check=True)
    if compile_only:
        return
    # A key of this run's own, so concurrent or earlier runs cannot collide.
    base = "Software\\RdcWinwdmKeyProbe-%d-%s" % (os.getpid(), os.urandom(4).hex())
    cases = (
        ("missing", "0x80000001", base + "\\Missing", "gone 2"),
        ("surviving empty key", "0x80000001", base + "\\Empty", "kept 0"),
        ("open failure (invalid handle)", "0", base + "\\Empty", "kept 6"),
    )
    winreg.CreateKey(winreg.HKEY_CURRENT_USER, base + "\\Empty").Close()
    try:
        for name, root, key, expected in cases:
            (scratch / "keyroot.txt").write_text(root, encoding="ascii")
            (scratch / "keyname.txt").write_text(key, encoding="ascii")
            result = scratch / "keyresult.txt"
            result.unlink(missing_ok=True)
            subprocess.run([str(scratch / "keyprobe.exe")], cwd=scratch, env=environment, timeout=15)
            got = result.read_text(encoding="ascii") if result.is_file() else None
            if got != expected:
                raise RuntimeError(f"DESKTOP kit-key check, {name}: got {got!r}, expected {expected!r}")
    finally:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base + "\\Empty")
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base)
    print(f"DESKTOP uninstall kit-key check: {len(cases)} compiled cases passed")


def uninstall_host_cases(scratch, environment, makensis, compile_only=False):
    """Runs desktop.nsi's own removal of the kit's host: it stays when drivers
    are registered in it."""
    import winreg
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    head = '    StrCmp $9 "1" 0 host_removed\n'
    tail = "\n    host_removed:\n"
    if uninstall.count(head) != 1 or uninstall.count(tail) != 1:
        raise RuntimeError("Missing or ambiguous DESKTOP host removal")
    branch = uninstall.split(head, 1)[1].split(tail, 1)[0]
    base = "Software\\RdcWinwdmHostProbe-%d-%s" % (os.getpid(), os.urandom(4).hex())
    drivers = r'HKLM "SYSTEM\CurrentControlSet\Services\WDMHOST\Drivers"'
    remove = """ExecWait '"$INSTDIR\\HOST\\HOSTCTL.EXE" host unregister' $0"""
    if branch.count(drivers) != 1 or branch.count(remove) != 1:
        raise RuntimeError("DESKTOP host removal is not one look and one command")
    branch = branch.replace(drivers, 'HKCU "$6"').replace(remove, 'StrCpy $8 "removed"\n    StrCpy $0 0')
    program = "\n".join([
        "Unicode false",
        'OutFile "hostprobe.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Var HostStartMutex",
        "Function AppendSetupLog",
        "  Pop $5",
        "FunctionEnd",
        "Section",
        '  FileOpen $9 "$EXEDIR\\hostkey.txt" r',
        "  FileRead $9 $6",
        "  FileClose $9",
        '  StrCpy $8 "kept"',
        branch.replace("Call un.AppendSetupLog", "Call AppendSetupLog"),
        "  host_removed:",
        '  FileOpen $9 "$EXEDIR\\hostresult.txt" w',
        "  FileWrite $9 $8",
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "hostprobe.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "hostprobe.nsi"], cwd=scratch, env=environment, check=True)
    if compile_only:
        return
    cases = (("no Drivers key", base + "\\Missing", "removed"),
             ("no driver", base + "\\Empty", "removed"),
             ("a driver", base + "\\Full", "kept"))
    winreg.CreateKey(winreg.HKEY_CURRENT_USER, base + "\\Empty").Close()
    winreg.CreateKey(winreg.HKEY_CURRENT_USER, base + "\\Full\\usbkbd").Close()
    try:
        for name, key, expected in cases:
            (scratch / "hostkey.txt").write_text(key, encoding="ascii")
            result = scratch / "hostresult.txt"
            result.unlink(missing_ok=True)
            subprocess.run([str(scratch / "hostprobe.exe"), "/S"], cwd=scratch, env=environment, timeout=15)
            got = result.read_text(encoding="ascii") if result.is_file() else None
            if got != expected:
                raise RuntimeError(f"DESKTOP host removal, {name}: got {got!r}, expected {expected!r}")
    finally:
        for key in ("\\Full\\usbkbd", "\\Full", "\\Empty", ""):
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base + key)
    print(f"DESKTOP uninstall host removal: {len(cases)} compiled cases passed")


def desktop_setup_flushes_files_before_keys():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]

    def ordered(body, *steps):
        offset = 0
        for step in steps:
            position = body.find(step, offset)
            if position < 0:
                raise RuntimeError("desktop_setup_flushes_files_before_keys: missing or out of order " + step)
            offset = position + len(step)

    ordered(source, "!macro FlushSetupPath", "CreateFileA", "FlushFileBuffers", "CloseHandle")
    ordered(source, "!macro FlushSetupKey", "RegOpenKeyExA", "RegFlushKey", "RegCloseKey")
    ordered(base, "Call CheckInstallDestination", "Call PreflightWindows7", "!insertmacro CloseInfo",
            r'IfFileExists "$INSTDIR\INFO.EXE" 0 info_replaceable', "StrCpy $0 20",
            "info_try_open:", "ClearErrors", r'FileOpen $1 "$INSTDIR\INFO.EXE" a',
            "IfErrors 0 info_opened", "IntOp $0 $0 - 1", "StrCmp $0 0 info_locked",
            "Sleep 250", "Goto info_try_open", "info_opened:", "FileClose $1",
            "Goto info_replaceable", "info_locked:",
            'Abort "Close RDC WinWDM Info and run Setup again."', "info_replaceable:",
            "Call NotifyRepair", "Call RestoreDesktopReceiptMarks",
            'SetOutPath "$INSTDIR"')
    base = re.sub(r'(?m)^ +StrCpy \$BaseOperation "[^"\n]*"\n', "", base)
    base = base.replace(" flush_failed", " failed").replace(" flush_rollback", " rollback")
    first_install = base.split("  Call RestoreDesktopReceiptMarks\n", 1)[1]
    first_payload = re.search(r'(?m)^[ \t]+(?:File |!insertmacro TargetDriver )', first_install)
    ordered(first_install[:first_payload.start()], "StrCpy $R0 pending", "Call WriteDesktopReceipt",
            "IfErrors failed", "  ${If} ${IsNT}\n"
            '    !insertmacro FlushSetupVolume "$INSTDIR" failed\n'
            '  ${ElseIf} $UpgradeFrom == ""\n'
            r'    !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" failed' "\n"
            "  ${EndIf}\n")
    ordered(base, '!insertmacro TargetDriver NT3 SYS', "Call UpgradeUninstaller",
            'FlushSetupVolume "$INSTDIR" failed',
            r'FlushSetupPath "$INSTDIR\UNINST.EXE" failed', "host register", '"HostService" "1"',
            'FlushSetupKey "${ARP}" rollback', "NTSVC.EXE\" install", 'FlushSetupKey "${KITKEY}" rollback')
    ordered(base, 'WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1',
            'FlushSetupKey "${ARP}" rollback', '"UninstallString"')
    ordered(base, 'Push "386"', 'Call PlaceVxd', 'IfErrors failed', r'"StaticVxD" "$INSTDIR\WINWDM.386"',
            'FlushSetupKey "${VXD}" rollback', '"UninstallString"', 'FlushSetupKey "${ARP}" rollback')
    install = base.split("    StrCmp $KeptBaseRegistration 1 kit_service_ready\n", 1)[1].split(
        "    kit_service_ready:\n", 1)[0]
    ordered(install, 'NTSVC.EXE" install', "IfErrors rollback",
            'StrCpy $KitServiceAttempted "1"', "StrCmp $0 0 0 rollback")
    ready = base.split("    kit_service_ready:\n", 1)[1].split("\n  ${Else}\n", 1)[0]
    ordered(ready, 'FlushSetupKey "${KITKEY}" rollback', '${If} $KeptBaseRegistration == 1',
            '${AndIf} $BaseDriverWritten == 1', "SetRebootFlag true", "${EndIf}")
    rollback = base.split("\n  rollback:\n", 1)[1]
    ordered(rollback, 'StrCmp $RepairInstall "" 0 recovery_failed', '$KitServiceAttempted == "1"',
            'NTSVC.EXE" remove', '$0 != 0', 'Abort "The service is still registered.',
            r'Delete "$INSTDIR\WINWDM.SYS"')
    recovery = rollback.split("\n  recovery_failed:\n", 1)[1]
    ordered(recovery, '${If} $RecoveredHostCopy == 1', r'Delete "$SYSDIR\drivers\WDMHOST.SYS"',
            '${EndIf}', 'SetErrorLevel 2', 'Abort "Setup could not finish repairing the kit.')
    hostctl = (SRC / "qa" / "hostctl.c").read_text(encoding="ascii")
    library = (SRC / "qa" / "hostctl_lib.h").read_text(encoding="ascii")
    # The copy whole and flushed under another name, moved, then the volume flushed.
    ordered(hostctl, "static int copyWhole(", "diskCopy(context, from, stage)", "FlushFileBuffers(file)",
            "static int replaceDriver(", "copyWhole(NULL, from, stage)", "MoveFileExA(stage, to, ",
            "static int hostPrepare(", "dataCopyWhole, dataMoveNew", "placed = replaceDriver(drivers, from, to);",
            "placed = HcPlaceHostImage(", "FlushFileBuffers(volumeHandle)")
    ordered(library, "static int HcHostRegister", "ops->prepare(", "ops->create(")
    print("desktop_setup_flushes_files_before_keys: passed")


def cng_fresh_failure_exits(source):
    base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
    placed = base.split("Call Wdm600CngApply\n", 1)[1].split("\n  rollback:\n", 1)[0]
    message = "Setup could not $BaseOperation. Run Setup again to resume installation."
    if not placed.startswith(
        '    ${If} ${Errors}\n'
        f'      Push "{message}"\n'
        '      Call AppendSetupLog\n'
        f'      MessageBox MB_OK|MB_ICONSTOP "{message}" /SD IDOK\n'
        '      SetErrorLevel 2\n'
        '      Abort\n'
        '    ${EndIf}\n'
    ):
        raise RuntimeError("A failed companion placement must log its message and abort")
    cases = (
        ("NT4 HOSTCTL launch", r'''ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host register /setup' $0''',
         "IfErrors rollback"),
        ("Windows 95 StaticVxD write", r'WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"',
         "IfErrors rollback"),
        ("NT4 recovered host copy", "StrCpy $RecoveredHostCopy $SystemMade", "IfErrors rollback"),
        ("NT4 recovered host flush", 'StrCpy $BaseOperation "flush volume $SYSDIR"',
         '!insertmacro FlushSetupVolume "$SYSDIR" flush_rollback'),
        ("NT4 host registration returned an error",
         'StrCmp $0 1 host_service_kept',
         r'IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 rollback'),
        ("NT4 host image check", 'Call CheckInstalledHostImage', "IfErrors 0 rollback"),
        ("NT4 host image failure message",
         r'''StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system's DRIVERS folder."''',
         "Goto rollback"),
    )
    for name, command, branch in cases:
        if not re.search(r"(?m)^\s*" + re.escape(command) + r"\n +"
                         + re.escape(branch) + r"$", placed):
            raise RuntimeError(name + " can bypass the companion rollback")
    if re.search(r"(?m)^\s*(?:IfErrors|IfFileExists|Goto|!insertmacro FlushSetup\w+) "
                 r".*\b(?:flush_failed|failed)$", placed):
        raise RuntimeError("A fresh Setup exit can delete the pending companion receipt")
    print(f"DESKTOP companion rollback: {len(cases)} failure exits checked")


def cng_placement_cases(scratch, environment, makensis, compile_only=False):
    # Run the production file and hash operations against scratch files.
    # Substitute an INI for the kit key and inject failures at the flushes.
    helpers = (INSTALLER / "setup_wks600.nsh").read_text(encoding="ascii")
    helpers = helpers.split("!macro Wdm600CngPath prefix", 1)[1].rsplit("!endif", 1)[0]
    helpers = "!macro Wdm600CngPath prefix" + helpers.replace("$SYSDIR", "$EXEDIR")
    helpers = helpers.replace("${IsNT}", '$Test9x == "0"')
    record = r'"$EXEDIR\kit.ini" "kit" "Wdm600Cng"'
    helpers = helpers.replace('WriteRegStr HKLM "${ARP}" "Wdm600Cng"', "WriteINIStr " + record)
    flush = r'!insertmacro Wdm600CngFlushFile "$Wdm600CngFolder\RDCCNG.SYS"'
    helpers = helpers.replace(flush, '${If} $TestFailure == "file"\n    SetErrors\n'
                              '  ${Else}\n    ' + flush + '\n  ${EndIf}')
    receipt_flush = ('  WriteINIStr ' + record + ' "T:RDCCNG.TMP:${WDM600_CNG_ID}"\n'
                     '  IfErrors failed\n  Call Wdm600CngFlushRecord\n  IfErrors failed')
    assert helpers.count(receipt_flush) == 1
    helpers = helpers.replace(receipt_flush, receipt_flush.replace(
        "  Call Wdm600CngFlushRecord", r'''  ${If} $TestFailure == "before-flush"
    DeleteINIStr @RECORD@
    SetErrorLevel 2
    Quit
  ${EndIf}
  Call Wdm600CngFlushRecord
  ${If} $TestFailure == "before-create"
    SetErrorLevel 2
    Quit
  ${EndIf}'''))
    copy = '  StrCmp $R1 1 0 discard_scratch'
    assert helpers.count(copy) == 1
    helpers = helpers.replace(copy, copy + r'''
  ${If} $TestFailure == "extract"
  ${OrIf} $TestFailure == "partial"
  ${OrIf} $TestFailure == "replacement"
    FileOpen $0 "$R8" w
    FileWrite $0 "RDCCNG"
    FileClose $0
  ${ElseIf} $TestFailure == "empty"
    FileOpen $0 "$R8" w
    FileClose $0
  ${EndIf}
  ${If} $TestFailure == "extract"
    Goto discard_scratch
  ${EndIf}
  ${If} $TestFailure == "partial"
  ${OrIf} $TestFailure == "replacement"
  ${OrIf} $TestFailure == "empty"
  ${OrIf} $TestFailure == "after"
    SetErrorLevel 2
    Quit
  ${EndIf}''')
    # Swap the pathname after the verified handle has been closed.
    verified_close = "  System::Call 'kernel32::CloseHandle(p R2)'\n  StrCmp $R1 1 0 failed"
    assert helpers.count(verified_close) == 1
    helpers = helpers.replace(verified_close, verified_close + r'''
  ${If} $Test9x == "1"
    ReadINIStr $R2 "$EXEDIR\kit.ini" "test" "swap"
    ${If} $R2 == "1"
      Rename "$R0" "$EXEDIR\verified.bin"
      Rename "$EXEDIR\foreign.bin" "$R0"
    ${EndIf}
  ${EndIf}''')
    payload = b"RDCCNG test\x00\xff payload"
    identity = f"{len(payload)}:{hashlib.sha256(payload).hexdigest().upper()}"
    # The files are written again through the flushed handle where Windows 95 is played.
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    file_flush = desktop[desktop.index("!macro FlushSetupPath "):desktop.index("!macro FlushSetupVolume ")]
    assert file_flush.count("${IfNot} ${IsNT}") == 1
    file_flush = file_flush.replace("${IsNT}", '$Test9x == "0"')
    program = r'''Unicode false
OutFile "cng-policy.exe"
RequestExecutionLevel user
SilentInstall silent
SilentUnInstall silent
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "setup_sha256.nsh"
!define ARP "unused"
!define WDM600_CNG_PAYLOAD "cng-payload.bin"
!define WDM600_CNG_ID "@ID@"
Var Wdm600CngFolder
Var TestFailure
Var Test9x
Var SetupFlushStatus
@FLUSH@
!macro KitReadValue kind output key value invalid
  ReadINIStr ${output} @RECORD@
  ClearErrors
!macroend
!macro DeleteKitValue key value failure
  DeleteINIStr @RECORD@
  IfErrors ${failure}
!macroend
!macro FlushSetupKey key failure
  ReadINIStr $2 @RECORD@
  ${If} $TestFailure == "receipt"
  ${AndIf} $2 == "I:@ID@"
    Goto ${failure}
  ${EndIf}
!macroend
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."
Section
  StrCpy $Wdm600CngFolder "$EXEDIR"
  ReadINIStr $Test9x "$EXEDIR\kit.ini" "test" "win95"
  ReadINIStr $TestFailure "$EXEDIR\kit.ini" "test" "failure"
  ${If} $TestFailure == "remove"
    Call Wdm600CngRemove
  ${ElseIf} $TestFailure == "destination"
  ${OrIf} $TestFailure == "destination-find-next"
    StrCpy $INSTDIR "$EXEDIR\candidate"
    SetErrors
    Call OnlyLegacyCngStage
    ClearErrors
    StrCmp $0 1 +2
      SetErrors
  ${ElseIf} $TestFailure == "build-uninstall"
    WriteUninstaller "$EXEDIR\cng-uninstall.exe"
  ${Else}
    Call Wdm600CngApply
  ${EndIf}
  IfErrors failed
  SetErrorLevel 0
  Goto done
  failed:
  SetErrorLevel 2
  done:
SectionEnd
Section "Uninstall"
  StrCpy $Wdm600CngFolder "$EXEDIR"
  ReadINIStr $Test9x "$EXEDIR\kit.ini" "test" "win95"
  Call un.Wdm600CngRemove
  IfErrors failed
  SetErrorLevel 0
  Goto done
  failed:
  SetErrorLevel 2
  done:
SectionEnd
''' + helpers
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    for name in ("AppendSetupLog", "un.AppendSetupLog"):
        program += function(desktop, name).replace("$TEMP", "$EXEDIR")
    destination = function(desktop, "OnlyLegacyCngStage")
    find_next = "    System::Call 'kernel32::FindNextFileA(p r1, p r3) i .r2 ?e'"
    assert destination.count(find_next) == 1
    invalid_handle = find_next.replace("p r1,", "p -1,")
    program += destination.replace(find_next, f'''    ${{If}} $TestFailure == "destination-find-next"
    ${{AndIf}} $0 == 1
  {invalid_handle}
    ${{Else}}
  {find_next}
    ${{EndIf}}''')
    program = program.replace("@ID@", identity).replace("@RECORD@", record).replace("@FLUSH@", file_flush)
    (scratch / "cng-policy.nsi").write_text(program, encoding="ascii")
    (scratch / "cng-payload.bin").write_bytes(payload)
    subprocess.run([makensis, "/V2", f'/X!addincludedir "{INSTALLER}"', "cng-policy.nsi"],
                   cwd=scratch, env=environment, check=True)
    if compile_only:
        return

    cuts = {"before-flush": None, "before-create": None, "empty": b"",
            "partial": payload[:6], "replacement": payload[:6], "after": payload}
    cases = (
        ("legacy partial stage", "S", payload[:6], "", "", "retry"),
        ("partial extraction", "", None, "extract", "", "retry"),
        ("failed final file flush", "", None, "file", "Q", "retry"),
        ("failed installed receipt flush", "", None, "receipt", "I", "retry"),
    ) + tuple((f"{cut} extraction, {action}", "", None, cut, "" if cut == "before-flush" else "T", action)
              for cut in cuts for action in ("retry", "remove", "uninstall"))
    cases = [(f"{label}, {case[0]}", *case[1:], win95)
             for label, win95 in (("NT", 0), ("95 branch", 1)) for case in cases]
    for name, previous, legacy, failure, retained, action, win95 in cases:
        with tempfile.TemporaryDirectory(prefix="cng-case-", dir=scratch) as directory:
            path = Path(directory)
            exe = path / "cng-policy.exe"
            shutil.copyfile(scratch / exe.name, exe)
            kit = path / "kit.ini"
            old_stage = path / "RDCCNG.NEW"
            if legacy is not None:
                old_stage.write_bytes(legacy)
            final = path / "RDCCNG.SYS"
            stage = path / "RDCCNG.STG"
            interrupted = path / "RDCCNG.TMP"
            log = path / "WINWDM-SETUP.LOG"
            uninstaller = path / "cng-uninstall.exe"

            def set_test(receipt="", mode="", swap=0):
                value = f"Wdm600Cng={receipt}\n" if receipt else ""
                kit.write_text(f"[kit]\n{value}[test]\nfailure={mode}\nwin95={win95}\nswap={swap}\n",
                               encoding="ascii")

            def run(want, uninstall=False):
                args = [str(uninstaller), f"_?={path}"] if uninstall else [str(exe)]
                result = subprocess.run(args, cwd=path, env=environment, timeout=15)
                if result.returncode != want:
                    raise RuntimeError(f"{name}: expected exit {want}, got {result.returncode}")

            if action == "uninstall":
                set_test(mode="build-uninstall")
                run(0)
                assert uninstaller.is_file(), name

            set_test(f"{previous}:{identity}" if previous else "", failure)
            run(2 if failure else 0)
            if failure:
                assert not stage.exists(), name
                if failure in cuts:
                    assert not final.exists(), name
                    receipt = f"T:RDCCNG.TMP:{identity}" if retained else ""
                    if cuts[failure] is None:
                        expected_files = {exe, kit}
                        if action == "uninstall":
                            expected_files.add(uninstaller)
                        assert set(path.iterdir()) == expected_files, name
                    else:
                        assert interrupted.read_bytes() == cuts[failure], name
                else:
                    receipt = f"{retained}:{identity}" if retained else ""
                    if failure == "extract":
                        assert not final.exists() and set(path.iterdir()) == {exe, kit}, (
                            name, list(path.iterdir()), kit.read_text(encoding="ascii"))
                    else:
                        assert final.read_bytes() == payload, name
                current = kit.read_text(encoding="ascii").splitlines()
                assert [line for line in current if line.startswith("Wdm600Cng=")] == (
                    [f"Wdm600Cng={receipt}"] if receipt else []), name
                if failure == "receipt":
                    run(2)  # An installed receipt must still retry its failed flush.
                set_test(receipt, "remove" if action == "remove" else "")
                if failure == "replacement":
                    foreign_bytes = payload[:4] + b"XX"
                    if win95:
                        (path / "foreign.bin").write_bytes(foreign_bytes)
                        set_test(receipt, "remove" if action == "remove" else "", swap=1)
                    else:
                        interrupted.write_bytes(foreign_bytes)
                    run(2, uninstall=action == "uninstall")
                    assert interrupted.read_bytes() == foreign_bytes, name
                    if win95:
                        assert (path / "verified.bin").read_bytes() == b"", name
                        set_test(receipt, "remove" if action == "remove" else "")
                    assert not final.exists() and not stage.exists(), name
                    assert f"Wdm600Cng={receipt}" in kit.read_text(encoding="ascii"), name
                    assert log.read_text(encoding="ascii").splitlines() == [
                        f"Setup could not verify {interrupted} for the WDM 6.00 companion."]
                    # Once the replacement is moved away, the same receipt can recover.
                    interrupted.rename(path / "preserved.bin")
                run(0, uninstall=action == "uninstall")

            if action == "retry":
                assert final.read_bytes() == payload and not stage.exists(), name
                assert f"Wdm600Cng=I:{identity}" in kit.read_text(encoding="ascii"), name
                set_test(f"I:{identity}", "remove")
                run(0)
            assert not final.exists() and not (path / "RDCCNG.OLD").exists(), name
            assert "Wdm600Cng=" not in kit.read_text(encoding="ascii"), name
            assert not interrupted.exists(), name
            if failure == "replacement":
                assert (path / "preserved.bin").read_bytes() == foreign_bytes, name
            if legacy is not None:
                assert old_stage.read_bytes() == legacy, name
                for foreign, receipt in ((final, f"S:{identity}"), (stage, ""),
                                         (stage, f"T:{identity}"), (stage, f"Q:{identity}")):
                    set_test(receipt)
                    foreign.write_bytes(b"foreign")
                    if log.exists():
                        log.unlink()
                    run(2)
                    expected_log = (f"RDCCNG.SYS is already at {foreign}. "
                                    "Setup cannot add the WDM 6.00 companion."
                                    if foreign == final else
                                    f"Setup could not verify {foreign} for the WDM 6.00 companion.")
                    assert log.read_text(encoding="ascii").splitlines() == [expected_log], foreign
                    assert foreign.read_bytes() == b"foreign", foreign
                    assert old_stage.read_bytes() == legacy, foreign
                    foreign.unlink()
                # A directory cannot provide a readable payload identity.
                stage.mkdir()
                set_test()
                log.unlink()
                run(2)
                assert log.read_text(encoding="ascii").splitlines() == [
                    f"Setup could not verify {stage} for the WDM 6.00 companion."]
                assert stage.is_dir(), stage
                stage.rmdir()
                # After uninstall leaves only the old file, fresh Setup can reuse the
                # folder. Additional entries and a directory at that name still block it.
                candidate = path / "candidate"
                candidate.mkdir()
                leftover = candidate / old_stage.name
                shutil.copyfile(old_stage, leftover)
                set_test(mode="destination")
                run(0)
                set_test(mode="destination-find-next")
                run(2)
                assert leftover.read_bytes() == legacy, name
                set_test(mode="destination")
                extra = candidate / "foreign.bin"
                extra.write_bytes(b"foreign")
                run(2)
                assert extra.read_bytes() == b"foreign" and leftover.read_bytes() == legacy, name
                extra.unlink()
                # The second name of the 95 VxD, which v1.5's uninstaller leaves.
                vxd = candidate / "WINWDMB.386"
                vxd.write_bytes(b"driver")
                run(0)
                leftover.unlink()
                run(0)
                extra.write_bytes(b"foreign")
                run(2)
                extra.unlink()
                vxd.unlink()
                leftover.mkdir()
                run(2)
                assert leftover.is_dir(), name
                # No wildcard or relative name in a receipt can claim this file.
                foreign = path / "nsCAFE.tmp"
                foreign.write_bytes(b"foreign")
                for basename in ("ns*.tmp", r"..\nsCAFE.tmp", r"nsA\nsCAFE.tmp"):
                    set_test(f"T:{basename}:{identity}", "remove")
                    run(2)
                    assert foreign.read_bytes() == b"foreign", basename
                set_test(f"T:{foreign.name}:{identity}", "remove")
                log.unlink()
                run(2)
                assert foreign.read_bytes() == b"foreign", name
                assert log.read_text(encoding="ascii").splitlines() == [
                    f"Setup could not verify {foreign} for the WDM 6.00 companion."]
                foreign.write_bytes(payload[:6])
                run(0)
                assert not foreign.exists(), name
                # The old T format without a name cannot claim a scratch file.
                foreign.write_bytes(b"foreign")
                set_test(f"T:{identity}", "remove")
                run(0)
                assert foreign.read_bytes() == b"foreign", name
    # An earlier kit's companion, by its receipt: replaced at once, and by the
    # next run after each cut or failure of the placement; a changed one stays.
    earlier = b"an earlier kit's companion"
    earlier_id = f"{len(earlier)}:{hashlib.sha256(earlier).hexdigest().upper()}"
    upgrades = [(win95, failure) for win95 in (0, 1) for failure in ("", "file", "receipt", "extract", *cuts)]
    for win95, failure in upgrades:
        with tempfile.TemporaryDirectory(prefix="cng-upgrade-", dir=scratch) as directory:
            path = Path(directory)
            shutil.copyfile(scratch / "cng-policy.exe", path / "cng-policy.exe")
            final, kit = path / "RDCCNG.SYS", path / "kit.ini"

            def upgrade(receipt, mode, want):
                kept = f"Wdm600Cng={receipt}\n" if receipt else ""
                kit.write_text(f"[kit]\n{kept}[test]\nfailure={mode}\nwin95={win95}\nswap=0\n", encoding="ascii")
                result = subprocess.run([str(path / "cng-policy.exe")], cwd=path, env=environment, timeout=15)
                assert result.returncode == want, (win95, failure, mode, result.returncode)
                lines = [line for line in kit.read_text(encoding="ascii").splitlines() if line.startswith("Wdm600Cng=")]
                return lines[0].partition("=")[2] if lines else ""

            final.write_bytes(earlier)
            receipt = upgrade(f"I:{earlier_id}", failure, 2 if failure else 0)
            if failure:
                receipt = upgrade(receipt, "", 0)
            assert final.read_bytes() == payload and receipt == f"I:{identity}", (win95, failure, receipt)
            assert {item.name for item in path.iterdir()} <= {"cng-policy.exe", "kit.ini", "RDCCNG.SYS", "WINWDM-SETUP.LOG"}, (
                win95, failure, sorted(item.name for item in path.iterdir()))
            final.write_bytes(b"changed since")
            assert upgrade(f"I:{earlier_id}", "", 2) == f"I:{earlier_id}" and final.read_bytes() == b"changed since"
    print(f"DESKTOP companion placement: {len(cases)} compiled cases and {len(upgrades)} upgrades passed")


def repair_message_guard():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    repair = function(source, "NotifyRepair")
    if not re.search(r'(?m)^  MessageBox MB_OK\|MB_ICONEXCLAMATION "\$0" /SD IDOK$', repair):
        raise RuntimeError("DESKTOP repair message needs /SD IDOK for silent Setup")


def display_name_guard():
    """The guard that holds the ARP DisplayName written and compared to one constant."""
    import check_nsis
    source = (INSTALLER / "desktop.nsi").read_bytes().decode("latin-1")
    if check_nsis.display_name_source(source):
        raise RuntimeError("display name guard failed on the production source")
    write = 'WriteRegStr HKLM "${ARP}" "DisplayName" "${KIT_DISPLAY_NAME}"'
    compare = 'StrCmpS $0 "${KIT_DISPLAY_NAME}" 0 refuse'
    read = '!insertmacro KitReadValue Str $0 "${ARP}" "DisplayName" refuse'
    altered = {
        "second write, odd spacing": source.replace(write, write + '\r\n  WriteRegStr  HKLM "${ARP}" "DisplayName" "Other"'),
        "second write, lower case": source.replace(write, write + '\r\n  writeregstr hklm "${ARP}" "displayname" "${KIT_DISPLAY_NAME}"'),
        "second write, unquoted": source.replace(write, write + '\r\n  WriteRegStr HKLM ${ARP} DisplayName Other'),
        "second compare": source.replace(compare, compare + '\r\n  ReadRegStr $0 HKLM "${ARP}" "DisplayName"\r\n  StrCmp $0 "Other" 0 refuse'),
        "read from HKCU": source.replace(read + '\r\n  StrCmpS $0 "${KIT_DISPLAY_NAME}"', 'ReadRegStr $0 HKCU "${ARP}" "DisplayName"\r\n  StrCmp $0 "${KIT_DISPLAY_NAME}"'),
        "extra compare": source.replace(compare, compare + '\r\n  StrCmp $0 "Other" 0 refuse'),
        "write to HKCU": source.replace(write, write + '\r\n  WriteRegStr HKCU "${ARP}" "DisplayName" "x"'),
        "name in lower case": source.replace('!define KIT_DISPLAY_NAME "RDC WinWDM"', '!define KIT_DISPLAY_NAME "rdc winwdm"'),
        "empty key check changed": source.replace("StrCmp $2 2 0 refuse", "StrCmp $2 2 0 done"),
        "literal compare after the version read": source.replace(
            '!insertmacro KitReadValue Str $0 "${ARP}" "DisplayVersion" refuse\r\n  StrCmpS $0 "${KIT_VERSION}" current_version',
            '!insertmacro KitReadValue Str $0 "${ARP}" "DisplayVersion" refuse\r\n  StrCmp $0 "WINWDM" 0 refuse\r\n  StrCmpS $0 "${KIT_VERSION}" current_version'),
        "literal compare, operands swapped": source.replace(compare, 'StrCmp "WINWDM" $0 0 refuse'),
        "literal write": source.replace(write, 'WriteRegStr HKLM "${ARP}" "DisplayName" "WINWDM"'),
        "literal compare": source.replace(compare, 'StrCmp $0 "WINWDM" 0 refuse'),
        "constant changed": source.replace('!define KIT_DISPLAY_NAME "RDC WinWDM"', '!define KIT_DISPLAY_NAME "WINWDM"'),
    }
    for label, text in altered.items():
        if text == source or not check_nsis.display_name_source(text):
            raise RuntimeError("display name guard missed: " + label)
    gui = (SRC / "gui" / "gui.c").read_bytes().decode("latin-1")
    info = re.search(r'#if defined\(WK_INFO\)\s+#define WINDOW_NAME "([^"]+)"\s+#define CLASS_NAME "([^"]+)"', gui)
    if not info or info[1] == info[2] or 'lpszClassName=CLASS_NAME' not in gui:
        raise RuntimeError("Info window class must be its own constant, apart from the caption")
    finds = re.findall(r'FindWindow \$\d "([^"]+)" "([^"]*)"', source)
    if finds != [(info[2], "")] * 2:
        raise RuntimeError("DESKTOP CloseInfo must look Info up by its class")
    remove = (SRC / "qa" / "desktop_remove.c").read_text(encoding="ascii")
    lookups = re.findall(r'FindWindowA\("([^"]*)",([^)]+)\)', remove)
    if lookups != [(info[2], "NULL")] * 3:
        raise RuntimeError("the guest removal helper must look Info up by its class")
    main_body = gui.partition("int PASCAL WinMain")[2]
    order = [main_body.find(name) for name in ("WkRefuseUnsupportedKit(", "WkSetupParse(", "WkReadLevels(")]
    if order != sorted(order) or -1 in order:
        raise RuntimeError("NT 3 Setup must refuse an unsupported kit before it parses switches or reads the saved WDM level")
    for old_group in ("CreateGroup(RDC WinWDM)", "DeleteGroup(RDC WinWDM)"):
        if old_group not in (SRC / "gui" / "dde.c").read_text(encoding="ascii"):
            raise RuntimeError("NT 3 Setup must use the RDC WinWDM Program Manager group: " + old_group)
    print(f"DESKTOP display name guard: production source clean, {len(altered)} altered copies caught")


def common_log_defaults():
    """Run the production macro and its two call guards against a mock registry."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    macro = re.search(r'^!macro InitCommonLogValues KEY\n(.*?)^!macroend$', source, re.M | re.S)
    host_guard = re.search(r'^  \$\{If\} \$HostMade == "1"\n'
                           r'    !insertmacro InitCommonLogValues "\$\{HOSTKEY\}"\n'
                           r'    Call SettleSystemHive\n'
                           r'  \$\{EndIf\}$', source, re.M)
    diagnostics_guard = re.search(r'^    ClearErrors\n    StrCpy \$0 ""\n'
                                  r'    EnumRegValue \$0 HKLM "\$\{ARP\}\\Diagnostics" 0\n'
                                  r'    \$\{IfNot\} \$\{Errors\}\n'
                                  r'    \$\{AndIf\} \$0 != ""\n'
                                  r'      !insertmacro InitCommonLogValues "\$\{ARP\}\\Diagnostics"\n'
                                  r'    \$\{EndIf\}$', source, re.M)
    if not (macro and host_guard and diagnostics_guard and
            source.count("!insertmacro InitCommonLogValues ") == 2):
        raise RuntimeError("DESKTOP common log defaults: unexpected macro or call guards")

    host = "${HOSTKEY}"
    diagnostics = r"${ARP}\Diagnostics"

    def run(block, key, values, errors, host_made="1"):
        registry = {} if values is None else {key: values.copy()}
        r0 = "caller $0"
        stack = []
        active = []
        expanded = block.replace(f'!insertmacro InitCommonLogValues "{key}"',
                                 macro[1].replace("${KEY}", key))
        for line in expanded.splitlines():
            if not line.strip() or line.lstrip().startswith(";"):
                continue
            op, *args = shlex.split(line)
            if op in ("${If}", "${IfNot}", "${AndIf}"):
                conditions = {("${Errors}",): errors,
                              ("$HostMade", "==", "1"): host_made == "1",
                              ("$0", "!=", ""): r0 != "",
                              ("$0", "==", ""): r0 == "",
                              ("$0", "==", "1"): r0 == "1"}
                condition = conditions[tuple(args)]
                if tuple(args) == ("${Errors}",) and all(active):
                    errors = False  # IfErrors clears the flag.
                if op == "${AndIf}":
                    active[-1] = active[-1] and condition
                else:
                    active.append(not condition if op == "${IfNot}" else condition)
            elif op == "${Else}":
                active[-1] = not active[-1]
            elif op == "${EndIf}":
                active.pop()
            elif not all(active):
                continue
            elif op == "Push":
                stack.append(r0 if args == ["$0"] else args[0])
            elif op == "Pop" and args == ["$0"]:
                r0 = stack.pop()
            elif op in ("ClearErrors", "SetErrors") and not args:
                errors = op == "SetErrors"
            elif op == "StrCpy" and args == ["$0", ""]:
                r0 = ""
            elif op == "EnumRegValue" and args == ["$0", "HKLM", key, "0"]:
                r0 = next(iter(registry.get(key, {})), "")
                errors = not r0
            elif op == "ReadRegStr" and args[:3] == ["$0", "HKLM", key]:
                kind, r0 = registry.get(key, {}).get(args[3], (None, ""))
                # NSIS returns a DWORD as decimal text while setting Errors.
                if kind != "REG_SZ":
                    errors = True
            elif op == "WriteRegDWORD" and args[:2] == ["HKLM", key]:
                registry.setdefault(key, {})[args[2]] = ("REG_DWORD", args[3])
            elif op == "Call" and args == ["SettleSystemHive"]:
                continue  # Flushes what was written; no value changes.
            else:
                raise RuntimeError("Unexpected common log instruction: " + line)
        if stack or active:
            raise RuntimeError("DESKTOP common log defaults: unbalanced stack or conditions")
        return registry.get(key), errors, r0

    defaults = {"LogLevel": ("REG_DWORD", "0"), "LogMirror": ("REG_DWORD", "0")}
    dwords = {"LogLevel": ("REG_DWORD", "3"), "LogMirror": ("REG_DWORD", "1")}
    strings = {"LogLevel": ("REG_SZ", ""), "LogMirror": ("REG_SZ", "1")}
    mixed = {"LogLevel": dwords["LogLevel"], "LogMirror": ("REG_SZ", "")}
    partial = {"LogLevel": dwords["LogLevel"]}
    other = {"Trace": ("REG_DWORD", "1")}
    for errors in (False, True):
        for values, expected in (({}, defaults), (dwords, dwords), (strings, strings),
                                 (mixed, mixed), (partial, {**defaults, **partial})):
            if run(host_guard[0], host, values, errors) != (expected, errors, "caller $0"):
                raise RuntimeError("DESKTOP common log defaults: values, error flag or $0 changed unexpectedly")
        if run(host_guard[0], host, None, errors, host_made="0") != (None, errors, "caller $0"):
            raise RuntimeError("DESKTOP common log defaults: wrote values without making a host")
    for values, expected in ((None, None), ({}, {}), (other, {**other, **defaults})):
        if run(diagnostics_guard[0], diagnostics, values, False)[0] != expected:
            raise RuntimeError("DESKTOP common log defaults: unexpected Diagnostics values")
    print("DESKTOP common log defaults: PASS (mock registry and production call guards)")


def info_host_menu_guard():
    """Info's Drivers menu offers the WDM driver host only on NT 3.1 to 4.0:
    its box tells the user to run HOSTCTL install, which Windows 2000 and
    later refuse."""
    gui = (SRC / "gui" / "gui.c").read_text(encoding="ascii").replace("\r\n", "\n")

    def faults(text):
        menu = text.split("if (WkNtHost()) {", 1)[1].split("SetMenu(w, bar)", 1)[0]
        found = []
        if "BOOL host = (GetVersion() & 0xff) < 5;" not in menu:
            found.append("the host item is not tied to NT 3.1 to 4.0")
        guarded = menu.split("(host && (", 1)
        if len(guarded) != 2 or "MENU_HOST_STATUS" not in guarded[1].split(")))", 1)[0] \
                or "MENU_HOST_STATUS" in guarded[0]:
            found.append("the host item is appended outside the NT 3.1 to 4.0 test")
        return found
    if faults(gui):
        raise RuntimeError("Info Drivers menu: " + "; ".join(faults(gui)))
    altered = (
        gui.replace("BOOL host = (GetVersion() & 0xff) < 5;", "BOOL host = TRUE;"),
        gui.replace("(host && (!AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||\n"
                    "                          !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, \"WDM driver &host...\"))) ||",
                    "!AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||\n"
                    "                !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, \"WDM driver &host...\") ||"),
    )
    for text in altered:
        if text == gui or not faults(text):
            raise RuntimeError("Info Drivers menu guard missed an altered copy")
    print("Info Drivers menu: host item on NT 3.1 to 4.0 only, 2 altered copies caught")


def page_painting_guard():
    """Setup's and Info's windows paint under their controls, since a group
    box leaves its inside alone; the controls take the page's grey; and the
    driver list is on Info's Summary page alone."""
    gui = (SRC / "gui" / "gui.c").read_text(encoding="ascii").replace("\r\n", "\n")
    rules = (
        "        style&=~WS_CLIPCHILDREN;\n",
        "    style&=~WS_CLIPCHILDREN;\n    height=bodyHeight*26+26;\n",
        "    case WM_CTLCOLORBTN: case WM_CTLCOLORSTATIC:\n",
        "        if (GetDlgCtrlID((HWND)lp)==LIST_DRIVERS) break;\n",
        "        SetTextColor((HDC)wp,RGB(0,0,0));\n        SetBkMode((HDC)wp,TRANSPARENT);\n        return (LRESULT)GetStockObject(LTGRAY_BRUSH);\n",
        "        if (infoSystem != WK_INFO_OLD) c.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);\n",
        "    if (!draw) WkHostedShow(!WkAudioPageShown());\n",
        "    if (draw) {\n        panel(dc,0,0,area.right,area.bottom,RGB(192,192,192));\n",
        "    HDC dc=BeginPaint(w,&ps);\n    layout(w,dc,TRUE);\n    EndPaint(w,&ps);\n",
        "    case WM_PAINT: paint(w); return 0;\n",
        "#if defined(WK_INFO) && defined(_WIN32)\n"
        "            /* The window itself has the focus after a switch between programs. */\n"
        "            if (focus==w) focus=nextButton;\n#endif\n",
        "            if (WkAudioRunning()) return 0;\n",
        # Setup's audio page: the explanation measured at the width it gets, and the text below the group.
        "int note=choose ? paragraph(dc,left+gap,0,right-gap,QUALITY_NOTE,RGB(0,0,0),FALSE) : 0;\n",
        "placeLevelFrame(qualityNote,left+gap,rows.note,width-2*gap,note,visible);\n",
        "    qualityHint=WkAudioHint(qualities[2],best,sizeof(best));\n",
        "WkAudioSetupHeights(bodyHeight,note,paragraph(dc,hintLeft,0,right,qualityHint,RGB(0,0,0),FALSE),&heights);\n",
        "    if (visible) paragraph(dc,hintLeft,rows.hint,right,qualityHint,RGB(0,0,0),draw);\n",
        "int below=placeAudio(dc,left,top+vpad,right-left,gap,note,choose,draw);\n            if (choose) top=below;\n",
        "    top=paragraph(dc,left,top+vpad,right,detail,RGB(0,0,0),draw);\n",
        "    layout(w,dc,FALSE);\n    ReleaseDC(w,dc);\n    InvalidateRect(w,NULL,FALSE);\n",
    )
    if gui.count("WS_CLIPCHILDREN") != 3:
        raise RuntimeError("Setup's and Info's pages: the window style is set in another place too")
    if [rule for rule in rules if gui.count(rule) != 1]:
        raise RuntimeError("Setup's and Info's pages: missing " + repr([r for r in rules if gui.count(r) != 1]))
    native = (SRC / "gui" / "native.c").read_text(encoding="ascii").replace("\r\n", "\n")
    face = (
        "    if (!face) face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));\n",
        "    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));\n    SetBkMode(dc, TRANSPARENT);\n    return (LRESULT)face;\n",
        "    case WM_CTLCOLORSTATIC:\n",
        "        if ((HWND)lp != edit && faceText((HDC)wp)) return (LRESULT)face;\n",
        "    case WM_SYSCOLORCHANGE:\n        if (face) DeleteObject(face);\n        face = NULL;\n        InvalidateRect(w, NULL, TRUE);\n",
    )
    if [rule for rule in face if native.count(rule) != 1]:
        raise RuntimeError("Info's texts must stand on the window's background: missing " + repr([r for r in face if native.count(r) != 1]))
    print("Setup's and Info's pages: painted under the controls, on the page's grey")


def wizard_kmdf_default_guard():
    """The Program Manager wizard's KMDF box starts unticked unless a run
    recorded the framework, and a silent first run takes none."""
    gui = (SRC / "gui" / "gui.c").read_text(encoding="ascii").replace("\r\n", "\n")

    def faults(text):
        choice = text.partition("static int kmdfChoice(void)\n")[2].partition("\n}\n")[0]
        ticks = re.findall(r"kmdfTicked=[^;]*;", text)
        found = []
        if ticks != ["kmdfTicked=WkKmdfReceiptKeeps(WkKmdfReceipt());", "kmdfTicked=TRUE;", "kmdfTicked=FALSE;"] \
                or "if (levels.kmdf==WK_KMDF_SWITCH_OWN) kmdfTicked=TRUE;" not in text:
            found.append("the box is ticked by something other than the record or /KMDF=OWN")
        default = re.sub(r"/\*.*?\*/", "", choice.partition("default:")[2], flags=re.S).split()
        if default != ["return", "-1;", "}"]:
            found.append("a silent run without a switch does not leave KMDF as it is")
        return found
    if faults(gui):
        raise RuntimeError("Program Manager wizard: " + "; ".join(faults(gui)))
    altered = (
        gui.replace("kmdfTicked=WkKmdfReceiptKeeps(WkKmdfReceipt());",
                    "kmdfTicked=!maintenance || WkKmdfReceiptKeeps(WkKmdfReceipt());"),
        gui.replace("        return -1;\n    }\n}", "        return maintenance ? -1 : 1;\n    }\n}"),
        gui.replace("if (levels.kmdf==WK_KMDF_SWITCH_OWN) kmdfTicked=TRUE;", "if (!maintenance) kmdfTicked=TRUE;"),
    )
    for text in altered:
        if text == gui or not faults(text):
            raise RuntimeError("Program Manager wizard KMDF guard missed an altered copy")
    print("Program Manager wizard: KMDF unticked on a first run, 3 altered copies caught")


def maintenance_cases(scratch, environment, makensis, source, compile_only=False):
    key = r"Software\RdcWinWdmPolicy-" + scratch.name
    includes = "\n".join(
        re.search(r"^!macro " + name + r"\b.*?^!macroend", source, re.M | re.S).group()
        for name in ("KitQueryDWORD", "KitQueryStr", "KitReadValue", "ReadInstalledLevel"))
    bodies = "".join(function(source, name) for name in (
        "ReadMaintenance", "ReadInstallRecordState", "ReadDesktopReceipt", "AppendSetupLog", "SetWelcomeText"))
    bodies = (bodies.replace("HKLM", "HKCU").replace("0x80000002", "0x80000001")
              .replace("$WINDIR", "$EXEDIR").replace("${IsWinNT4}", "$TestNt4 == 1"))
    includes = includes.replace("0x80000002", "0x80000001")
    variables = set(re.findall(r"\$([A-Za-z]\w+)", bodies + includes))
    variables -= {"EXEDIR", "INSTDIR", "TEMP", *("R" + str(i) for i in range(10))}
    program = r"""
Unicode false
Name "Explorer maintenance policy"
OutFile "maintenance.exe"
RequestExecutionLevel user
SilentInstall silent
!include "LogicLib.nsh"
!include "setup_level_data.nsh"
!include "kit_version.nsh"
@NAME@
!define ARP "@KEY@"
!define HOSTKEY "@KEY@\Host"
!define WDMREPORTKEY "@KEY@\Wdm"
!define DESKTOP_RECEIPT "DESKTOP.VER"
@VARS@
@MACROS@
@FUNCTIONS@
Section
  StrCpy $INSTDIR "$EXEDIR\WINWDM"
  StrCpy $LevelSystem "WIN95"
  StrCpy $DefaultWdm "1.00"
  IfFileExists "$INSTDIR\KIT.ID" 0 +2
    StrCpy $TestNt4 1
  Call ReadMaintenance
  FileOpen $0 "$EXEDIR\maintenance.out" w
  FileWrite $0 "$Maintenance|$RepairInstall|$UpgradeFrom|$ReceiptVersion"
  FileClose $0
  Call SetWelcomeText
  FileOpen $0 "$EXEDIR\welcome.out" w
  FileWrite $0 "$WelcomeText"
  FileClose $0
SectionEnd
"""
    name, = re.findall(r'^!define KIT_DISPLAY_NAME ".*"$', source, re.M)
    program = (program.replace("@NAME@", name).replace("@KEY@", key).replace("@VARS@", "\n".join(
        "Var " + name for name in sorted(variables))).replace("@MACROS@", includes)
        .replace("@FUNCTIONS@", bodies))
    (scratch / "maintenance.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", f'/X!addincludedir "{INSTALLER}"', "maintenance.nsi"],
                   cwd=scratch, env=environment, check=True)
    if compile_only:
        print("DESKTOP maintenance recognition: registry policy cases compiled")
        return

    import winreg
    kit = scratch / "WINWDM"
    kit.mkdir()
    receipt = kit / "DESKTOP.VER"
    marker = kit / "KIT.ID"
    log = scratch / "WINWDM-SETUP.LOG"
    output = scratch / "maintenance.out"
    version = re.search(r'(?m)^!define KIT_VERSION "([0-9.]+)"', (INSTALLER / "kit_version.nsh").read_text(encoding="ascii"))[1]
    old = {"DisplayName": "RDC WinWDM", "UninstallString": f'"{kit}\\UNINST.EXE"',
           "InstallLocation": str(kit), "DisplayVersion": "1.5"}
    cases = [
        ("fresh", None, None, False, False, "|||"),
        ("no file proof", {}, None, False, False, "1||1.5|"),
        ("placed 1.5", {}, b"1.5\r\nplaced\r\n", False, False, "1||1.5|1.5"),
        ("pending 1.5", {}, b"1.5\r\npending\r\n", False, False, "|1|1.5|1.5"),
        ("receipt ahead of version", {}, version.encode("ascii") + b"\r\nplaced\r\n", False, False, "1||1.5|" + version),
        ("unfinished upgrade to 1.6", {}, b"1.6\r\nplaced\r\n", False, False, "1||1.5|1.6"),
        ("damaged receipt", {}, b"1.5\r\nplace", False, False, "1||1.5|"),
        ("receipt without uninstall record", None, b"1.5\r\npending\r\n", False, False, "|2|1.5|1.5"),
        ("same version", {"DisplayVersion": version}, None, False, False, "1|||"),
        ("same version, no uninstaller", {"DisplayVersion": version}, None, False, False, "|1||"),
        ("own receipt without uninstall record", None, version.encode("ascii") + b"\r\npending\r\n", False, False, "|||" + version),
        ("receipt of an unknown version", None, b"1.4\r\nplaced\r\n", False, False, "|||"),
        ("unknown version", {"DisplayVersion": "9.0"}, None, False, False, None),
        ("legacy child", {}, None, True, False, None),
        ("legacy child without record", None, None, True, False, None),
        ("NT4 wizard", None, None, False, True, None),
    ]
    if version != "1.6":
        cases.extend((
            ("no file proof 1.6", {"DisplayVersion": "1.6"}, None, False, False, "1||1.6|"),
            ("placed 1.6", {"DisplayVersion": "1.6"}, b"1.6\r\nplaced\r\n", False, False, "1||1.6|1.6"),
            ("pending 1.6", {"DisplayVersion": "1.6"}, b"1.6\r\npending\r\n", False, False, "|1|1.6|1.6"),
            ("1.6 receipt without uninstall record", None, b"1.6\r\npending\r\n", False, False, "|2|1.6|1.6"),
        ))
    # A repair's record cut before its last value; one with something foreign in it.
    for receipt_version in ("1.5", "1.6"):
        if receipt_version != version:
            stamp = receipt_version.encode("ascii") + b"\r\npending\r\n"
            found = f"|2|{receipt_version}|{receipt_version}"
            cases.extend((
                ("record cut before UninstallString " + receipt_version, {"UninstallString": None, "DisplayVersion": None}, stamp, False, False, found),
                ("record cut before DisplayName " + receipt_version,
                 {"UninstallString": None, "DisplayVersion": None, "DisplayName": None}, stamp, False, False, found),
                ("cut record of another version " + receipt_version, {"UninstallString": None, "DisplayVersion": "9.0"}, stamp, False, False, None),
                ("cut record, version there " + receipt_version, {"UninstallString": None, "DisplayVersion": version}, stamp, False, False, found),
                ("cut record, foreign type " + receipt_version, {"UninstallString": (winreg.REG_DWORD, 1)}, stamp, False, False, None),
            ))
    for refused in ("1.2", "1.3", "1.4", "1.6.0", version + "9"):
        cases.append((refused, {"DisplayVersion": refused}, None, False, False, None))
    for name, correct in old.items():
        for wrong in (None, "foreign", (winreg.REG_EXPAND_SZ, correct), (winreg.REG_DWORD, 1)):
            cases.append((f"{name}={wrong!r}", {name: wrong}, None, False, False, None))
    elsewhere = scratch / "CUSTOM"
    custom = {"InstallLocation": str(elsewhere), "UninstallString": f'"{elsewhere}\\UNINST.EXE"'}
    cases.extend((
        ("1.5 custom folder", custom, None, False, False, None),
        ("same version, custom folder", dict(custom, DisplayVersion=version), None, False, False, "1|||"),
    ))
    for label, changes, data, child, wizard, expected in cases:
        for path in (receipt, marker, log, output):
            path.unlink(missing_ok=True)
        if data is not None:
            receipt.write_bytes(data)
        # Only a kit of this version is judged by its uninstaller.
        for folder in (kit, elsewhere):
            folder.mkdir(exist_ok=True)
            (folder / "UNINST.EXE").unlink(missing_ok=True)
            if label in ("same version", "same version, custom folder"):
                (folder / "UNINST.EXE").write_bytes(b"MZ")
        if wizard:
            marker.write_bytes(b"kit")
        if changes is not None:
            with winreg.CreateKey(winreg.HKEY_CURRENT_USER, key) as record:
                for name, value in dict(old, **changes).items():
                    if value is not None:
                        kind, data = value if isinstance(value, tuple) else (winreg.REG_SZ, value)
                        winreg.SetValueEx(record, name, 0, kind, data)
        if child:
            winreg.CreateKey(winreg.HKEY_CURRENT_USER, key + "Ndis620").Close()
        try:
            run = subprocess.run([str(scratch / "maintenance.exe"), "/S"],
                                 cwd=scratch, env=environment, timeout=15)
            result = output.read_text(encoding="ascii") if output.exists() else None
            if run.returncode != (2 if expected is None else 0) or result != expected:
                raise RuntimeError(f"Explorer maintenance {label}: exit {run.returncode}, result {result!r}")
            if expected is not None:
                maintained, repair, earlier, received = expected.split("|")
                if earlier and repair:
                    first = f"RDC WinWDM {earlier} is not completely installed. Setup finishes it as {version} and keeps its settings."
                elif earlier:
                    first = f"RDC WinWDM {earlier} is installed. Setup upgrades it to {version} and keeps its settings."
                elif maintained:
                    first = f"RDC WinWDM {version} is already installed. Setup can change its settings or repair it."
                elif repair or received:
                    first = f"RDC WinWDM {version} is not completely installed. Setup finishes the installation."
                else:
                    first = "Choose support for WDM drivers on this computer."
                shown = (scratch / "welcome.out").read_text(encoding="ascii")
                if shown.partition("\n")[0] != first:
                    raise RuntimeError(f"Explorer's first page {label}: {shown!r}")
            if wizard and r"Run that program to upgrade it." not in log.read_text(encoding="ascii"):
                raise RuntimeError("Explorer's NT 4.0 refusal must name the wizard")
        finally:
            if child:
                winreg.DeleteKey(winreg.HKEY_CURRENT_USER, key + "Ndis620")
            if changes is not None:
                winreg.DeleteKey(winreg.HKEY_CURRENT_USER, key)
    print(f"DESKTOP maintenance recognition: {len(cases)} registry cases passed")


def run_wdm_runtime(makensis, compile_only=False):
    with tempfile.TemporaryDirectory(prefix="desktop-policy-",
                                     dir=os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build")) as directory:
        scratch = Path(directory)
        environment = dict(os.environ, TEMP=directory, TMP=directory)
        source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
        maintenance_cases(scratch, environment, makensis, source, compile_only=compile_only)
        wdm120_write_failure_cases(scratch, environment, makensis, source, compile_only=compile_only)
        wdm120_count_cases(scratch, environment, makensis, source, compile_only=compile_only)
        cng_placement_cases(scratch, environment, makensis, compile_only=compile_only)
        uninstall_retire_cases(scratch, environment, makensis, compile_only=compile_only)
        uninstall_key_cases(scratch, environment, makensis, compile_only=compile_only)
        uninstall_host_cases(scratch, environment, makensis, compile_only=compile_only)


def main():
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
    scripts = installer_scripts()
    faults = (converter_source(desktop) + desktop_page_source(desktop, levels)
              + installer_review_source(scripts) + approved_release_notes_source()
              + wdm600_cng_source(desktop, scripts["setup_wks600.nsh"]) + upgrade_source(scripts))
    if faults:
        raise RuntimeError("\n".join(faults))
    common_log_defaults()
    info_host_menu_guard()
    display_name_guard()
    repair_message_guard()
    page_painting_guard()
    wizard_kmdf_default_guard()
    desktop_setup_flushes_files_before_keys()
    cng_fresh_failure_exits(desktop)
    if sys.argv[1:] == ["--source-only"]:
        print("DESKTOP Setup policy: source checks passed")
        return 0
    if os.name == "nt":
        makensis = shutil.which(os.environ.get("MAKENSIS", "makensis"))
        if makensis:
            compile_only = "--compile-only" in sys.argv[1:]
            kmdf_level_page(makensis, compile_only=compile_only)
            if "--kmdf-level-page" not in sys.argv[1:]:
                run_wdm_runtime(makensis, compile_only=compile_only)
            return 0
    elif sys.platform == "linux":
        # Run the test with native Windows Python under WSL, so both NSIS
        # and the compiled policy program use ordinary Windows paths.
        python = shutil.which("python.exe")
        wslpath = shutil.which("wslpath")
        if python and wslpath and shutil.which("makensis.exe"):
            script = subprocess.check_output([wslpath, "-w", str(Path(__file__).resolve())], text=True).strip()
            return subprocess.run([python, "-B", script, *sys.argv[1:]]).returncode
    print("DESKTOP Setup policy: skipped (requires Windows makensis and Windows execution)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
