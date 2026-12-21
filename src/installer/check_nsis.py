"""Compile the desktop installers and read what they pack
(docs/roadmap.md, task 7.4; docs/testing/installer-compile-check.md).

    python3 installer/check_nsis.py [--makensis PATH] [--build DIR]
                                    [--scratch DIR] [--keep] [--dummy | --wks600-inputs]

makensis on Windows refuses the script's forward-slash File paths
(question 239's decision (a)); on Linux it reads them, and the Linux build is
the one README.md runs. So on Windows this check compiles a scratch copy of
installer/desktop.nsi whose quoted "../" paths are rewritten to backslashes,
and it fails if the tracked script itself has a backslash there, since the
Linux build must keep reading it. The scratch tree links the build folder and
src/resources, so every file packed is the one the build made.
It is always a uniquely named folder the check makes: with --scratch, a child
of that folder, so files the caller keeps there are never removed; --keep
leaves the child for reading.

The check compiles the combined installer and each edition installer, with and
without the own KMDF pair. --dummy uses stand-in inputs and checks repeatable
compilation. --wks600-inputs checks the loader stubs without compiling Setup.

Each output installer is read back: its zlib blocks are inflated and each
File line of the compiler's -V4 log is held to the built file of that name,
size and SHA-256. Any file packed from something other than the build, and a
compile that fails, is a failure; the exit is 1.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import glob
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
from time import perf_counter

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
BUILDS = (("plain", (), "desktop.nsi"),
          ("own", ("-DKMDF_OWN_PAIR",), "desktop.nsi"))
KIT_LEVELS = ("95", "98ME", "NT4", "NT5X86", "NT5X64")
PREFIX = "winwdm-nsis-"
WKS600_INPUTS = {
    "W600S/WKS600L.SYS": (0x014c, 0x010b),
    "W600S/WKS600U.SYS": (0x014c, 0x010b),
    "W600SX64/WKS600L.SYS": (0x8664, 0x020b),
    "W600SX64/WKS600U.SYS": (0x8664, 0x020b),
}
SIGNATURE = b"NullsoftInst"
FILE_LINE = re.compile(r'^File: "([^"]+)"(?:->"([^"]*)")? \[compress\] (\d+)(?:/(\d+))?\s+bytes',
                       re.MULTILINE)
PATH = re.compile(r'"(\.\./[^"]*)"')
def installer_files(log, contexts=False, include_uninstaller=False):
    """The File lines of the installer itself: a File in an uninstaller
    function or section packs its data into the uninstaller (the KMDF
    helper the uninstaller carries, design record 0100), not into a data
    block of the installer."""
    found, uninstaller = [], False
    name = outpath = ""
    for line in log.splitlines():
        if line.startswith(("Function:", "Section:")):
            name = line.split('"')[1] if '"' in line else ""
            uninstaller = name.startswith("un.") or name == "Uninstall"
            if line.startswith("Section:"):
                name = "Section: " + name
            outpath = ""
        elif line.startswith(("FunctionEnd", "SectionEnd")):
            uninstaller = False
            name = outpath = ""
        elif line.startswith('SetOutPath: "'):
            outpath = line.split('"')[1]
        elif include_uninstaller or not uninstaller:
            for packed in FILE_LINE.findall(line):
                found.append((*packed, name, outpath) if contexts else packed)
    return found


def fail(message):
    print("check_nsis: " + message)
    raise SystemExit(1)


def link(src, dst):
    if os.name == "nt":
        # cmd reads & ^ and % in an unquoted path as its own syntax: quote
        # both paths, and refuse the two characters quoting does not cover.
        for path in (src, dst):
            if '"' in path or "%" in path:
                fail("cannot link %s to %s: a path holds a quote or a percent sign" % (dst, src))
        p = subprocess.run('cmd /d /v:off /s /c "mklink /J "%s" "%s""'
                           % (os.path.normpath(dst), os.path.normpath(src)),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if p.returncode:
            fail("cannot link %s to %s: %s" % (dst, src, p.stdout.decode("latin-1").strip()))
    else:
        os.symlink(src, dst)


def make_scratch(parent=None):
    """A folder this check makes and so may remove: a uniquely named child,
    never the --scratch folder itself, which holds files of the caller's."""
    return tempfile.mkdtemp(prefix=PREFIX, dir=parent)


def cleanup(scratch):
    """Remove the links first: a folder removed with a junction still in it
    could take the build it points at with it."""
    if not os.path.basename(os.path.normpath(scratch)).startswith(PREFIX):
        raise ValueError("not a folder this check made: %s" % scratch)
    for name in ("build", "resources"):
        path = os.path.join(scratch, name)
        try:
            if os.path.islink(path):
                os.unlink(path)
            elif os.name == "nt" and os.path.isdir(path):
                os.rmdir(path)
        except OSError:
            pass
    shutil.rmtree(scratch, ignore_errors=True)


def system_pointer_faults(installer):
    # The dot consumes the output slot when the pointer already has an input.
    dotted = re.compile(
        r"""\*[a-z][0-9]*\s+(?:"[^"]*"|'[^']*'|[^.,\s()][^,\s()]*)\s*\.(?:[rR][0-9]+|[sScdoea]\b)""", re.I)
    faults = []
    for name in sorted(os.listdir(installer)):
        if not name.lower().endswith((".nsi", ".nsh")):
            continue
        with open(os.path.join(installer, name), encoding="ascii") as script:
            commands = re.sub(r"\\[ \t]*\n", " ", script.read())
        for line in commands.splitlines():
            call = re.match(r"\s*(?:\S+:\s+)?System::Call\s+(.+)", line, re.I)
            if call and dotted.search(call[1]):
                faults.append(f"{name}: System::Call drops the output after a dot: {line.strip()}")
    return faults


def prepare(scratch, build):
    installer = os.path.join(scratch, "installer")
    os.makedirs(installer)
    for script in ("desktop.nsi", "setup_kmdf.nsh"):
        text = open(os.path.join(HERE, script), "rb").read().decode("latin-1")
        if re.search(r'"\.\.\\', text):
            fail("tracked installer/%s has a backslash in a quoted relative path" % script)
        if os.name == "nt":
            text = PATH.sub(lambda m: '"' + m.group(1).replace("/", "\\") + '"', text)
        with open(os.path.join(installer, script), "wb") as f:
            f.write(text.encode("latin-1"))
    for name in sorted(os.listdir(HERE)):
        # An include file's quoted ../ paths are not converted for a Windows
        # makensis (only the main script's are): they must live in the script.
        if name.endswith(".nsh"):
            text = open(os.path.join(HERE, name), "rb").read().decode("latin-1")
            if re.search(r'"\.\./', text):
                fail("tracked installer/%s has a quoted ../ path; define it in desktop.nsi" % name)
    for header in ("winmm95.nsh", "setup_levels.nsh", "setup_system.nsh",
                   "setup_level_data.nsh", "kit_version.nsh",
                   "setup_cmdline.nsh", "setup_sha256.nsh", "setup_wks600.nsh",
                   "setup_kmdf98.nsh", "setup_upgrade.nsh", "setup_upgrade95.nsh"):
        shutil.copyfile(os.path.join(HERE, header), os.path.join(installer, header))
    link(build, os.path.join(scratch, "build"))
    link(os.path.join(SRC, "resources"), os.path.join(scratch, "resources"))
def compile(makensis, scratch, defines, script, output=None):
    cmd = [makensis, "-V4"] + list(defines)
    cmd.append(os.path.join("installer", script))
    if output is not None:
        cmd.append(f'-XOutFile "{output}"')
    try:
        p = subprocess.run(cmd, cwd=scratch, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    except FileNotFoundError:
        return 127, "makensis is not installed or not on PATH"
    return p.returncode, p.stdout.decode("latin-1")


def blocks(path, data=None):
    """The installer's data blocks, in the order it holds them: a block whose
    size word has the high bit set is deflated, one without is stored."""
    if data is None:
        with open(path, "rb") as f:
            data = f.read()
    i = data.find(SIGNATURE)
    if i < 0 or i < 4 or data[i - 4:i] != b"\xef\xbe\xad\xde":
        fail("%s is not an NSIS installer this check can read" % path)
    off = i + 12 + 8            # signature, two dwords, then the first block header
    out = []
    while off + 4 <= len(data):
        hdr = struct.unpack_from("<I", data, off)[0]
        size = hdr & 0x7FFFFFFF
        if size == 0 or off + 4 + size > len(data):
            break
        if hdr & 0x80000000:
            d = zlib.decompressobj(-15)
            try:
                raw = d.decompress(data[off + 4:off + 4 + size], 8000000)
            except zlib.error:
                fail("%s: a data block at %d does not inflate" % (path, off))
            if not d.eof:
                fail("%s: a data block at %d is cut short" % (path, off))
        else:
            raw = data[off + 4:off + 4 + size]
        out.append(raw)
        off += 4 + size
    return out


def inputs(roots):
    """Every file of the input roots, by lower-case name and size."""
    found = {}
    for root in roots:
        for folder, _, names in os.walk(root):
            for name in names:
                path = os.path.join(folder, name)
                try:
                    size = os.path.getsize(path)
                except OSError:
                    continue
                found.setdefault((name.lower(), size), []).append(path)
    return found


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


APPROXIMATE = "Report WDM 1.20 (approximate)"
SF_SELECTED = 1


def section_flags(header):
    """The sections of an inflated NSIS 3 header (the installer's first data
    block, ANSI), as {name: flags}: the header's flags, then eight block
    headers (offset, count), the sections the second and the strings the
    fourth; each section is six ints, its name's string offset the first and
    its flags the third, and the rest of its fixed size, which the distance
    to the third block gives, a name buffer."""
    try:
        heads = [struct.unpack_from("<ii", header, 4 + 8 * k) for k in range(8)]
        (soff, snum), entries, strings = heads[1], heads[2][0], heads[3][0]
        if snum <= 0 or entries <= soff:
            return {}
        size = (entries - soff) // snum
        if size < 24:
            return {}
        out = {}
        for k in range(snum):
            name, _, flags = struct.unpack_from("<3i", header, soff + k * size)
            if name < 0 or strings + name >= len(header):
                continue
            end = header.index(b"\0", strings + name)
            out[header[strings + name:end].decode("latin-1")] = flags
        return out
    except (struct.error, ValueError):
        return {}


def approximate_option(log, header):
    """Hold the compiled option to its section and default, not just the
    source: the compile log for the write's place and value (it does not show
    whether a section is selected), the compiled header for the default."""
    faults = []
    section = None
    found = 0
    writes = []
    ini_writes = []
    base_writes = []
    maintenance_writes = []
    maintenance_ini = []
    restore_writes = []
    restore_ini = []
    native_writes = {}
    vxd_writes = 0
    maintenance = 'Function: "SaveMaintenanceLevels"'
    for line in log.splitlines():
        if line.startswith(("Section:", "Function:")):
            section = line
            if '"%s"' % APPROXIMATE in line:
                found += 1
        elif line.startswith(("SectionEnd", "FunctionEnd")):
            section = None
        if line.startswith("WriteRegDWORD:") and "WdmApproximate" in line:
            if section and '"%s"' % APPROXIMATE in section:
                writes.append(line)
            elif section and '"-WINWDM base"' in section:
                base_writes.append(line)
            elif section == maintenance:
                maintenance_writes.append(line)
            elif section == 'Function: "RestoreWdm95Choice"':
                restore_writes.append(line)
            elif section in ('Function: "WdmNtPublish"', 'Function: "un.WdmNtPublish"',
                             'Function: "Wdm600UndoPublish"', 'Function: "un.Wdm600UndoPublish"'):
                native_writes.setdefault(section, []).append(line)
            else:
                faults.append("WdmApproximate written outside its install section")
        if line.startswith("WriteINIStr:") and "WdmApproximate" in line:
            if section == maintenance:
                maintenance_ini.append(line)
            elif section == 'Function: "RestoreWdm95Choice"':
                restore_ini.append(line)
            elif section and '"-WINWDM base"' in section:
                ini_writes.append(line)
            else:
                faults.append("the Windows 95 INI write is outside the base section")
        # The supplement's static VxD (design record 0039, section 5, step 6):
        # registered by the option's section alone.
        if line.startswith("WriteRegStr:") and "VxD\\WKW120" in line:
            vxd_writes += 1
            if not section or '"%s"' % APPROXIMATE not in section:
                faults.append("the supplement's VxD key written outside the option section")
            if "StaticVxD=" not in line or "WKW120.VXD" not in line:
                faults.append("the supplement's VxD key does not name WKW120.VXD as StaticVxD")
    if found != 1:
        faults.append("compiled installer needs one approximate WDM section")
    arp = r"WriteRegDWORD: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\WdmApproximate="
    host = r"WriteRegDWORD: HKLM\System\CurrentControlSet\Services\WDMHOST\WdmApproximate="
    system = r"WriteRegDWORD: HKLM\System\CurrentControlSet\Control\WdmKit\WdmApproximate="
    ini = r"WriteINIStr: [WINWDM] WdmApproximate=%s in $WINDIR\SYSTEM.INI"
    if writes != [arp + "$Approximate", arp + "$Approximate", system + "$Approximate", arp + "$Approximate", system + "$Wdm120ApproxBefore"]:
        faults.append("compiled installer needs the 98-family choice and the Windows 2000 opt-in")
    for prefix in ("", "un."):
        section = f'Function: "{prefix}WdmNtPublish"'
        if native_writes.get(section) != [system + "$Wdm600Level", arp + "$Wdm600Level"]:
            faults.append(section + " must publish SYSTEM first, then SOFTWARE")
        section = f'Function: "{prefix}Wdm600UndoPublish"'
        if native_writes.get(section) != [
                system + "$Wdm120ApproxBefore", arp + "$Wdm600SoftwareBefore"]:
            faults.append(prefix + "Wdm600UndoPublish must restore the previous SYSTEM and SOFTWARE choices")
    if base_writes != [host + "2", host + "1", arp + "$Approximate"]:
        faults.append("compiled installer needs the NT host opt-in and Windows 95 ownership record")
    if ini_writes != [ini % "$Approximate"]:
        faults.append("compiled installer needs the selected WdmApproximate in the Windows 95 INI write")
    if maintenance_writes != [arp + "$Approximate", host + "2", host + "1", host + "0"]:
        faults.append("unexpected maintenance WdmApproximate registry writes")
    if restore_writes != [arp + "$Wdm95ApproxRecord"] or restore_ini != [ini % "$Wdm95ApproxBefore"]:
        faults.append("compiled rollback must restore the Windows 95 WDM settings")
    if maintenance_ini != [ini % "$Approximate"]:
        faults.append("unexpected maintenance WdmApproximate INI writes")
    if vxd_writes != 1:
        faults.append("compiled installer needs one write of the supplement's VxD key")
    flags = section_flags(header)
    if APPROXIMATE not in flags:
        faults.append("the compiled header has no approximate WDM section")
    elif flags[APPROXIMATE] & SF_SELECTED:
        faults.append("approximate WDM section is selected by default")
    return faults


def maximum_level_options(log):
    """Check the destinations and values emitted for the legacy ceilings."""
    host = r"HKLM\System\CurrentControlSet\Services\WDMHOST"
    arp = r"HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
    ini = r"$WINDIR\SYSTEM.INI"
    receipt = 'Function: "RestoreDesktopReceiptMarks"'
    plugin = "Plugin command: Call advapi32::"

    def key_operation(key, access, call):
        return (f'{plugin}RegOpenKeyExA(i 0x80000002, t "{key[5:]}", i 0, i {access}, *i .r3) i .r2',
                plugin + call)

    def query_dword(key, name):
        return key_operation(key, 1, f'RegQueryValueExA(i r3, t "{name}", i 0, *i .r5, *i .r4, *i 4r6) i .r2')

    base = 'Section: "-WINWDM base"'
    uninstall = 'Section: "Uninstall"'
    remove_records = [f"DeleteRegValue: {arp}\\WdmMaxLevelValue",
                      f"DeleteRegValue: {arp}\\WdmMaxLevelWritten"]
    expected = {
        base: [
            f"WriteRegDWORD: {host}\\WdmMaxLevel=$WdmValue",
            key_operation(host, 2, 'RegDeleteValueA(i r3, t "WdmMaxLevel") i .r2'),
            f"ReadINIStr $0 [WINWDM]:WdmMaxLevel from {ini}",
            f"WriteINIStr: [WINWDM] WdmMaxLevel=$Target in {ini}",
            f"WriteRegStr: {arp}\\WdmMaxLevelValue=$Target",
        ] + remove_records,
        'Function: "CheckWdm95Choice"': [
            f"ReadINIStr $Wdm95MaxBefore [WINWDM]:WdmMaxLevel from {ini}",
            f"ReadRegStr $Wdm95MaxRecord {arp}\\WdmMaxLevelValue",
        ],
        'Function: "RestoreWdm95Choice"': [
            f"DeleteINIStr: [WINWDM] WdmMaxLevel in {ini}",
            f"WriteINIStr: [WINWDM] WdmMaxLevel=$Wdm95MaxBefore in {ini}",
            f"WriteRegStr: {arp}\\WdmMaxLevelValue=$Wdm95MaxRecord",
            f"ReadRegStr $0 {arp}\\WdmMaxLevelValue",
            f"DeleteRegValue: {arp}\\WdmMaxLevelValue",
        ],
        receipt: [
            f"ReadINIStr $0 [WINWDM]:WdmMaxLevel from {ini}",
            f"ReadRegStr $1 {arp}\\WdmMaxLevelValue",
            f"WriteRegStr: {arp}\\WdmMaxLevelValue=$0",
        ],
        'Function: "un.RemoveWdm95Ceiling"': [
            f"ReadRegStr $0 {arp}\\WdmMaxLevelValue",
            f"ReadINIStr $1 [WINWDM]:WdmMaxLevel from {ini}",
            f"DeleteINIStr: [WINWDM] WdmMaxLevel in {ini}",
        ],
        'Function: "FinishNativeAddon"': remove_records,
        uninstall: [
            f"ReadRegStr $9 {arp}\\HostService",
            'ExecWait: ""$INSTDIR\\HOST\\HOSTCTL.EXE" host unregister" (->$0)',
            'Call "un.RemoveWdm95Ceiling"',
        ] + remove_records,
    }
    if 'Function: "ReadMaintenance"' in log:
        expected['Function: "ReadMaintenance"'] = [
            f"ReadINIStr $0 [WINWDM]:WdmMaxLevel from {ini}",
            f"ReadRegDWORD $0 {host}\\WdmMaxLevel",
        ]
        writes = [
            f"ReadINIStr $0 [WINWDM]:WdmMaxLevel from {ini}",
            f"WriteINIStr: [WINWDM] WdmMaxLevel=$Target in {ini}",
            f"WriteRegStr: {arp}\\WdmMaxLevelValue=$Target",
            query_dword(host, "WdmMaxLevel"),
            f"DeleteRegValue: {host}\\WdmMaxLevel",
            f"WriteRegDWORD: {host}\\WdmMaxLevel=$WdmValue",
            f"DeleteRegValue: {host}\\WdmMaxLevel",
            f"WriteRegDWORD: {host}\\WdmMaxLevel=$R8",
        ]
        expected['Function: "SaveMaintenanceLevels"'] = writes
    actual = {}
    context = ""
    opened_key = ""
    for line in log.splitlines():
        if line.startswith(("Section:", "Function:")):
            context = line
            opened_key = ""
        elif line.startswith(("SectionEnd", "FunctionEnd")):
            context = ""
            opened_key = ""
        elif line.startswith(plugin + "RegOpenKey"):
            opened_key = line
        elif line.startswith(plugin + "RegCloseKey"):
            opened_key = ""
        elif "wdmmaxlevel" in line.lower():
            if line.startswith(("WriteReg", "WriteINI", "DeleteReg", "DeleteINI", "ReadReg", "ReadINI")):
                actual.setdefault(context, []).append(line)
            elif line.startswith(plugin + "Reg"):
                actual.setdefault(context, []).append((opened_key, line))
        elif context == uninstall and (
                line.startswith("ReadRegStr ") and line.endswith("\\HostService")
                or line.startswith("ExecWait:") and "host unregister" in line
                or line == 'Call "un.RemoveWdm95Ceiling"'):
            # Removing the owned service removes the NT registry ceiling.
            actual.setdefault(context, []).append(line)
    return [f"compiled maximum-level operations differ in {section or 'global code'}"
            for section in sorted(expected.keys() | actual.keys())
            if expected.get(section) != actual.get(section)]


def kit_removal_offset(body):
    match = re.search(r'(?m)^[ \t]*(?:!insertmacro RemoveKitRecords\b|DeleteRegKey HKLM "\$\{ARP\}")', body)
    return match.start() if match else -1


def approximate_source(text):
    """Hold the tracked installer source to the option's structure (record
    0042, section 3.6): the SYSTEM.INI write only in the section's code, and
    the uninstaller's removal of that entry only under the kit key's record,
    before the key is removed."""
    faults = []
    text = text.replace(chr(13) + chr(10), chr(10))
    section = re.search(r'^Section /o "Report WDM 1.20 \(approximate\)" SecWdm120$(.*?)^SectionEnd$',
                        text, re.M | re.S)
    if not section:
        faults.append("no approximate WDM section in the source")
    base = re.search(r'^Section "-WINWDM base"$(.*?)^SectionEnd$', text, re.M | re.S)
    ini = r'WriteINIStr "\$WINDIR\\SYSTEM\.INI" "WINWDM" "WdmApproximate" "\$Approximate"'
    ini_any = r'(?m)^[ \t]*WriteINIStr .*"WdmApproximate" '
    maintenance = re.search(r'^Function SaveMaintenanceLevels$(.*?)^FunctionEnd$', text, re.M | re.S)
    fresh = text if not maintenance else text[:maintenance.start()] + text[maintenance.end():]
    if not base or len(re.findall(ini, base.group(1))) != 1 or len(re.findall(ini_any, fresh)) != 1:
        faults.append("the Windows 95 INI write is not in the base section, once")
    else:
        body = base.group(1)
        before = body[:re.search(ini, body).start()]
        win95 = "Windows 95 editions"
        before = re.sub(r'(\$\{(?:If|ElseIf)\}) \$LevelSystem == "WIN95"\n'
                        r'[ \t]*\$\{OrIf\} \$LevelSystem == "WIN95R2"$',
                        r"\1 " + win95, before, flags=re.M)
        opt_in = "either approximate WDM level"
        before = re.sub(r'\$\{If\} \$Approximate == 1\n[ \t]*\$\{OrIf\} \$Approximate == 2$',
                        "${If} " + opt_in, before, flags=re.M)
        guards = []
        for line in before.splitlines():
            match = re.match(r"\s*\$\{(If|IfNot|EndIf|Else|ElseIf|ElseIfNot|AndIf|AndIfNot|OrIf|OrIfNot)\}\s*(.*)", line)
            if not match:
                continue
            command, condition = match.groups()
            if command in ("If", "IfNot"):
                guards.append({condition} if command == "If" else set())
            elif command == "EndIf":
                guards.pop()
            elif command in ("Else", "ElseIf", "ElseIfNot", "OrIf", "OrIfNot"):
                guards[-1].clear()
                if command == "ElseIf":
                    guards[-1].add(condition)
            elif command == "AndIf":
                guards[-1].add(condition)
        active = set().union(*guards)
        if opt_in not in active:
            faults.append("the Windows 95 INI write is not guarded by both approximate choices")
        if win95 not in active:
            faults.append("the approximate WDM INI write is not guarded by both Windows 95 editions")
    uninstaller = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', text, re.M | re.S)
    if not uninstaller:
        faults.append("no Uninstall section in the source")
    else:
        body = uninstaller.group(1)
        # Only a record of 1 or 2 matching the INI entry permits removal.
        lines = [l.strip() for l in body.split("\n") if l.strip() and not l.strip().startswith(";")]
        delete = 'DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"'
        ok = False
        if lines.count(delete) == 1:
            i = lines.index(delete)
            if i >= 8 and i + 3 < len(lines):
                owned = re.fullmatch(r'(\w+):', lines[i - 4])
                kept = re.fullmatch(r'(\w+):', lines[i + 3])
                if owned and kept:
                    ok = lines[i - 8:i] == [
                        'ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"',
                        'IfErrors ' + kept[1],
                        'StrCmp $0 1 ' + owned[1],
                        'StrCmp $0 2 0 ' + kept[1],
                        owned[0],
                        r'ReadINIStr $1 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"',
                        'StrCmp $1 $0 0 ' + kept[1],
                        'ClearErrors',
                    ] and lines[i + 1] == 'IfErrors 0 ' + kept[1] and lines[i + 2].startswith('Abort ')
        if not ok:
            faults.append("the uninstaller's removal is not under the kit key's record")
        delete = body.find(delete)
        if kit_removal_offset(body) < delete:
            faults.append("the uninstaller removes the key before the INI entry")
    faults += supplement_source(text, section.group(1) if section else "",
                                uninstaller.group(1) if uninstaller else "")
    return faults


def wdm9x_source(text, levels):
    """Check the page's three choices through to their platform writes."""
    faults = []

    def require(source, name, block, message):
        match = re.search(r"^" + name + r"\n(.*?)^(?:FunctionEnd|SectionEnd)$",
                          source.replace("\r\n", "\n"), re.M | re.S)
        body = "\n".join(line.strip() for line in match[1].splitlines()
                         if line.strip() and not line.lstrip().startswith(";")) if match else ""
        expected = "\n".join(line.strip() for line in block.strip().splitlines())
        if expected not in body:
            faults.append(message)

    require(text, r"Function \.onInit", '''
        ${If} $LevelSystem == "WIN95"
        ${OrIf} $LevelSystem == "WIN95R2"
        ${OrIf} $LevelSystem == "WIN98"
        ${OrIf} $LevelSystem == "WIN98SE"
        ${OrIf} $LevelSystem == "WINME"
        StrCpy $Wdm9x 1
        ${EndIf}
        ''', "the three-way choice must cover all five Windows 9x editions")
    require(levels, "Function TargetPage", '''
        ${If} $Wdm9x == 1
        Call CreateWdm9xChoice
        ${Else}
        !insertmacro WdmLevels LevelRadio
        ${NSD_OnClick} $Wdm4 ChooseWdm600
        ${EndIf}
        ''', "the three-way choice must replace the old WDM controls on Windows 9x")
    require(levels, "Function CreateWdm9xChoice", '''
        ${If} $Approximate == 2
        ${NSD_Check} $Wdm2
        ${ElseIf} $Approximate == 1
        ${NSD_Check} $Wdm1
        ${Else}
        ${NSD_Check} $Wdm0
        ${EndIf}
        ''', "the default and both approximate choices must select distinct radio buttons")
    require(levels, "Function TargetLeave", '''
        ${If} $Wdm9x == 1
        StrCpy $LevelWdmInput $DefaultWdm
        StrCpy $Approximate ""
        ${NSD_GetState} $Wdm2 $0
        ${If} $0 == ${BST_CHECKED}
        StrCpy $LevelWdmInput "6.00"
        StrCpy $Approximate 2
        ${Else}
        ${NSD_GetState} $Wdm1 $0
        ${If} $0 == ${BST_CHECKED}
        StrCpy $LevelWdmInput "1.20"
        StrCpy $Approximate 1
        ${EndIf}
        ${EndIf}
        ''', "the 9x page must map its choices to default, 1.20 and 6.00")
    require(levels, "Function ResolveLevels", '''
        ${If} $Wdm9x == 1
        ${AndIf} $Target == "6.00"
        StrCpy $Approximate 2
        StrCpy $WdmValue 0x600
        ''', "the 6.00 level must resolve on Windows 9x")
    require(text, "Function ApplyLevelComponents", '''
        ${ElseIf} $NativeWdm != ""
        ${AndIf} $Target != $NativeWdm
        ${AndIf} $WdmValue != ""
        !insertmacro SelectSection ${SecWdm120}
        ${EndIf}
        ''', "both approximate choices must select the supplement on the 98 family")
    section = r'Section /o "Report WDM 1\.20 \(approximate\)" SecWdm120'
    supplement = re.sub(r"(?m)^!ifdef L98ME\n([ \t]+File [^\n]+)\n!endif$", r"\1", text)
    require(supplement, section, r'''
        File "../build/WKW120.VXD"
        File "../build/W120/WKW120.SYS"
        File "../build/W120/WKW1209.SYS"
        File "../build/detect/WKD*.SYS"
        IfErrors w120_failed
        WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
        ''', "the 98-family supplement must pack the library, probe and all detectors")
    require(text, section, '''
        ${If} $Wdm120Placed == "1"
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        ${Else}
        ClearErrors
        ReadRegDWORD $Wdm120ApproxBefore HKLM "${WDMREPORTKEY}" "WdmApproximate"
        ${If} ${Errors}
        StrCpy $Wdm120ApproxBefore ""
        ${EndIf}
        ClearErrors
        WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Approximate
        ${If} ${Errors}
        SetErrors
        ${Else}
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        ${If} ${Errors}
        ''', "fresh setup must save the 98-family choice after placing its supplement")
    require(text, section, '''
        ${If} $Wdm9x == 1
        ${AndIf} $InstalledWdm120 == 1
        Call Recover98Supplement
        ${If} $Approximate == 2
        ClearErrors
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        ${If} $0 != 1
        Call Refresh98Supplement
        ${If} ${Errors}
        ''', "maintenance must bring this kit's supplement before 6.00 and update the setting for an owned 98-family supplement")
    require(text, 'Section "-WINWDM base"', r'''
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"
        IfErrors rollback
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        IfErrors rollback
        ''', "the Windows 95 ownership record must match the INI write")
    require(text, "Function SaveMaintenanceLevels", r'''
        ${ElseIf} $Wdm95ApproxRecord == 1
        ${OrIf} $Wdm95ApproxRecord == 2
        StrCpy $Wdm95ApproxChanged 1
        ${If} $Wdm95ApproxBefore == $Wdm95ApproxRecord
        DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
        IfErrors failed
        ${EndIf}
        DeleteRegValue HKLM "${ARP}" "WdmApproximate"
        ''', "Windows 95 maintenance must remove only a recorded INI setting")
    require(levels, "Function ApplyWdmRequest", '''
        ${If} $Wdm9x != 1
        ${OrIf} $WdmRequested == ""
        StrCpy $Approximate $CurrentApproximate
        ''', "explicit 9x levels must not inherit the installed opt-in")
    require(text, r"Function \.onInit", '''
        Call ReadMaintenance
        Call ApplyWdmRequest
        ''', "resolve the new 9x request after reading the installed settings")
    require(text, 'Section "-WINWDM base"', '''
        Call KmdfCheckDestination
        Call CheckWdm95Choice
        ''', "check the ceiling before fresh install or maintenance writes")
    require(text, "Function CheckWdm95Choice", '''
        ${If} $Maintenance != 1
        ${OrIf} $Wdm95MaxBefore != $Wdm95MaxRecord
        Call ReadWdm95Ceiling
        ${If} $0 != ""
        ${AndIf} $0 < $WdmValue
        ''', "check a user-owned ceiling against the resolved WDM level")
    require(text, "Function CheckWdm95Choice", r'''
        MessageBox MB_YESNO|MB_ICONEXCLAMATION|MB_DEFBUTTON2 "$1" /SD IDYES IDYES keep_ceiling
        SetErrorLevel 2
        Abort
        keep_ceiling:
        StrCpy $1 "Kept SYSTEM.INI WdmMaxLevel=$Wdm95MaxBefore. The selected WDM $Target takes effect only up to that ceiling."
        DetailPrint "$1"
        ${If} ${Silent}
        ClearErrors
        FileOpen $0 "$TEMP\WINWDM-Setup.log" a
        IfErrors ceiling_log_failed
        FileWrite $0 "$1$\r$\n"
        FileClose $0
        IfErrors ceiling_log_failed
        ''', "a lower ceiling must offer a stop and log when kept, including in silent mode")
    require(text, 'Section "-WINWDM base"', '''
        rollback:
        Call RestoreWdm95Choice
        ''', "fresh install must restore both Windows 95 WDM settings on failure")
    require(text, "Function SaveMaintenanceLevels", '''
        failed:
        Call RestoreWdm95Choice
        Call MaintenanceFailed
        ''', "maintenance must restore both Windows 95 WDM settings on failure")
    require(text, "Function RestoreWdm95Choice", '''
        ${If} $Wdm95ApproxChanged == 1
        !insertmacro RestoreWdm95Setting WdmApproximate $Wdm95ApproxBefore WdmApproximate $Wdm95ApproxRecord DWORD
        StrCpy $Wdm95ApproxChanged ""
        ${EndIf}
        ${If} $Wdm95MaxChanged == 1
        !insertmacro RestoreWdm95Setting WdmMaxLevel $Wdm95MaxBefore WdmMaxLevelValue $Wdm95MaxRecord Str
        ''', "rollback must restore both INI entries and their ownership records")
    require(text, r"Function un\.RemoveWdm95Ceiling", r'''
        ReadRegStr $0 HKLM "${ARP}" "WdmMaxLevelValue"
        ReadINIStr $1 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
        ClearErrors
        StrCmp $0 "" done
        StrCmpS $0 $1 0 done
        DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
        ''', "uninstall must compare the exact saved ceiling before deleting it")
    require(text, "Function RemoveDeselectedComponents", r'''
        Call Wdm120Remove
        ${If} $Wdm120Placed != ""
        Call Wdm120DropMark
        StrCpy $Wdm120Placed ""
        Goto wdm_blocked
        ''', "failed maintenance removal must keep the retry state without a second removal")
    require(text, r"Function \$\{prefix\}Remove98Supplement", r'''
        StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" 0 failed
        start_removal:
        ClearErrors
        WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 3
        IfErrors failed
        ''', "the 98-family remover must verify the VxD path and record pending removal")
    require(text, r"Function \$\{prefix\}Remove98Supplement", r'''
        StrCmp $2 2 start_removal
        StrCmp $2 0 0 failed
        System::Call 'advapi32::RegQueryValueExA(i r3, t "StaticVxD", i 0, i 0, i 0, *i .r4) i .r2'
        System::Call 'advapi32::RegCloseKey(i r3)'
        StrCmp $2 2 start_removal failed
        ''', "an unreadable registration must block removal unless it is confirmed absent")
    require(text, r"Function \$\{prefix\}Remove98Supplement", r'''
        DeleteRegValue HKLM "${W120VXD}" "StaticVxD"
        IfErrors failed
        unregistered:
        DeleteRegKey /ifempty HKLM "${W120VXD}"
        Delete "$SYSDIR\WKW120\WKW120.VXD"
        ''', "cleanup must confirm StaticVxD removal before deleting the binaries")
    return faults


def supplement_source(text, section, uninstaller):
    """The supplement on Windows 98 and Me (design record 0039, section 5,
    step 6; record 0042, section 4.7): placed only by the option's section,
    inside its Windows 98 and Me block, the kit's record of it written before
    any of its files; taken back by setup's failure cleanup only if placed,
    and by the uninstaller only under that record, before the kit's key goes."""
    faults = []
    write = 'WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"'
    mark = 'WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1'
    if section.count(write) != 1 or text.count(write) != 1:
        faults.append("the supplement's VxD key is not written in the option section, once")
        return faults
    at = section.find(write)
    editions = ('${If} $LevelSystem == "WIN98"\n'
                '  ${OrIf} $LevelSystem == "WIN98SE"\n'
                '  ${OrIf} $LevelSystem == "WINME"\n')
    guard = section.rfind(editions, 0, at)
    between = section[guard + len(editions):at] if guard >= 0 else ''
    if guard < 0 or re.search(r"\$\{(?:Else\w*|EndIf|OrIf\w*)\}", between) or '${EndIf}' not in section[at:]:
        faults.append("the supplement is not placed in the Windows 98 and Me block")
    first_file = section.find('File "../build/WKW120.VXD"')
    if section.count(mark) != 1 or first_file < 0 or not (guard < section.find(mark) < first_file):
        faults.append("the kit's record of the supplement is not written before its files")
    probe = 'File "../build/W120/WKW1209.SYS"'
    if section.count(probe) != 1 or not (first_file < section.find(probe) < at):
        faults.append("the staged AVStream probe must be inside the optional 98-family block")
    cleanup = re.search(r'^Function Wdm120Remove$(.*?)^FunctionEnd$', text, re.M | re.S)
    lines = [l.strip() for l in cleanup.group(1).splitlines()
             if l.strip() and not l.strip().startswith(";")] if cleanup else []
    arm = 'w120_clean_9x:'
    record = 'w120_clean_record:'
    block = lines[lines.index(arm) + 1:lines.index(record)] if arm in lines and record in lines else []
    deletes = {r'Delete "$SYSDIR\WKW120\%s"' % name
               for name in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS", "WKD*.SYS")}
    if block != [
            'StrCmp $Wdm120Placed "1" +2', 'StrCmp $Wdm120Placed "3" 0 w120_clean_done',
            'Call Remove98Supplement', 'IfErrors w120_clean_kept', 'StrCpy $Wdm120Placed ""',
            'Goto w120_clean_done']:
        faults.append("setup's cleanup does not take back the files and folder of the placed 98-family supplement")
    remover = re.search(r'^Function \$\{prefix\}Remove98Supplement$(.*?)^FunctionEnd$', text, re.M | re.S)
    body = remover[1] if remover else ""
    lines = [line.strip() for line in body.splitlines() if line.strip() and not line.lstrip().startswith(";")]
    registration = 'DeleteRegValue HKLM "${W120VXD}" "StaticVxD"'
    removal = 'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"'
    retry = 'WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 3'
    present = {r'IfFileExists "$SYSDIR\WKW120\%s" failed' % name
               for name in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS", "WKD*.SYS")}
    shared = all(item in lines for item in (registration, removal, retry))
    if shared:
        begin, end = lines.index(registration), lines.index(removal)
        status = set(lines[begin + 1:end])
        shared = (lines.index(retry) < begin < end and
                  lines[begin + 1:begin + 2] == ["IfErrors failed"] and
                  deletes | present | {r'RMDir "$SYSDIR\WKW120"'} <= status and
                  max(lines.index(item) for item in deletes) < min(lines.index(item) for item in present) and
                  all(f'!insertmacro DefineRemove98Supplement "{prefix}"' in text for prefix in ("", "un.")))
    lines = [line.strip() for line in uninstaller.splitlines() if line.strip() and not line.lstrip().startswith(";")]
    call = "Call un.Remove98Supplement"
    ok = False
    if call in lines:
        i = lines.index(call)
        ok = lines[i-5:i] == [
            'ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"', 'IfErrors wdm120_supplement_kept',
            'StrCmp $0 1 wdm120_remove_98', 'StrCmp $0 3 0 wdm120_supplement_kept', 'wdm120_remove_98:',
        ] and lines[i+1:i+3] == ['IfErrors 0 wdm120_supplement_kept', 'SetErrorLevel 2'] and (
            len(lines) > i + 3 and lines[i+3].startswith('Abort '))
    if not ok or not shared:
        faults.append("the uninstaller does not take the supplement back under the kit's record")
    elif kit_removal_offset(uninstaller) < uninstaller.find(call):
        faults.append("the uninstaller removes the kit's key before the supplement")
    return faults


def system_usbd_source(text):
    """Windows 2000 uses its cached copy of USBD.SYS for the loader stubs."""
    faults = []
    source = re.sub(r'^[ \t]*;.*$', '', text.replace('\r\n', '\n'), flags=re.M)

    def function(name):
        body = re.search(r'^Function ' + name + r'\n(.*?)^FunctionEnd$', source, re.M | re.S)
        return '\n'.join(line.strip() for line in body[1].splitlines() if line.strip()) if body else ''

    def block(body, *lines):
        return '\n' + '\n'.join(lines) + '\n' in '\n' + body + '\n'

    if re.search(r'\bnsExec::', source, re.I):
        faults.append("setup uses nsExec")
    helper = function('PlaceSystemUsbd')
    scratch_delete = r'Delete "$UsbdScratch\usbd.sys"'
    if not helper:
        faults.append("setup has no PlaceSystemUsbd function")
    else:
        if not block(helper, 'usbd_saved:', r'IfFileExists "$SYSDIR\drivers\usbd.sys" usbd_finish',
                     'Call RemoveUsbdScratch'):
            faults.append("setup does not check for Windows' USBD.SYS before looking in the cache")
        if not block(helper, r'ReadRegDWORD $2 HKLM "SYSTEM\CurrentControlSet\Control\Windows" "CSDVersion"',
                     'IfErrors usbd_rtm', 'IntOp $2 $2 >> 8', 'IntOp $2 $2 & 0xFF',
                     'StrCmp $2 0 usbd_rtm', 'StrCpy $2 "sp$2.cab"', 'Goto usbd_i386',
                     'usbd_rtm:', 'StrCpy $2 "driver.cab"', 'usbd_i386:'):
            faults.append("setup does not try the installed service pack cab before driver.cab")
        if not (block(helper,
                      r'ReadRegStr $1 HKLM "Software\Microsoft\Windows\CurrentVersion\Setup" "DriverCachePath"',
                      'StrCmp $1 "" usbd_default_cache', 'ExpandEnvStrings $1 $1', 'Goto usbd_cache_ready',
                      'usbd_default_cache:', r'StrCpy $1 "$WINDIR\Driver Cache"', 'usbd_cache_ready:') and
                block(helper, 'usbd_i386:', r'StrCpy $3 "$1\i386\$2"', 'usbd_extract:',
                      'IfFileExists "$3" 0 usbd_next') and
                block(helper, 'usbd_next:', r'StrCmp $3 "$1\$2" usbd_next_cab', r'StrCpy $3 "$1\$2"',
                      'Goto usbd_extract', 'usbd_next_cab:', 'StrCmp $2 "driver.cab" usbd_missing usbd_rtm')):
            faults.append("setup does not probe both Driver Cache layouts for each cab")
        if not block(helper, 'IfFileExists "$3" 0 usbd_next', 'ClearErrors',
                     r"""ExecWait '"$SYSDIR\expand.exe" "$3" -F:usbd.sys "$UsbdScratch"' $0""",
                     'IfErrors usbd_extract_failed', 'StrCmp $0 0 0 usbd_extract_failed',
                     r'IfFileExists "$UsbdScratch\usbd.sys" 0 usbd_extract_failed'):
            faults.append("setup does not check the USBD.SYS extraction result")
        if not block(helper, r'IfFileExists "$UsbdScratch\usbd.sys" 0 usbd_extract_failed',
                     'ClearErrors', r'Rename "$UsbdScratch\usbd.sys" "$SYSDIR\drivers\usbd.sys"',
                     'IfErrors usbd_missing usbd_finish'):
            faults.append("setup does not move the cached USBD.SYS into place without replacement")
        if not block(helper, 'usbd_extract_failed:', scratch_delete,
                     r'IfFileExists "$UsbdScratch\usbd.sys" usbd_missing', 'usbd_next:'):
            faults.append("setup does not delete failed USBD.SYS extractions before retrying")
        if not (block(helper, 'Call RemoveUsbdScratch', 'StrCmp $UsbdScratch "" 0 usbd_missing',
                      'StrCmp $UsbdReserved "" 0 usbd_missing') and
                block(helper, 'GetTempFileName $3 "$INSTDIR"', 'IfErrors usbd_missing',
                      'StrCpy $UsbdReserved $3', 'IfFileExists "$3.dir" usbd_release_temp',
                      'CreateDirectory "$3.dir"', 'IfErrors usbd_release_temp', 'StrCpy $UsbdScratch "$3.dir"',
                      'usbd_release_temp:', 'ClearErrors', 'Delete "$UsbdReserved"', 'IfErrors usbd_temp_released',
                      'StrCpy $UsbdReserved ""', 'usbd_temp_released:', 'StrCmp $UsbdScratch "" usbd_missing')):
            faults.append("setup does not track the USBD.SYS scratch directory and reservation")
        warning = ('MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not place Windows\' own USBD.SYS '
                   'from the Driver Cache (the installed service pack\'s cab, then driver.cab). WKW120U.SYS and '
                   'WKW120A.SYS import it and cannot load until USBD.SYS is in '
                   'System32\\Drivers." /SD IDOK')
        if not block(helper, 'usbd_missing:', r'IfFileExists "$SYSDIR\drivers\usbd.sys" usbd_finish',
                     warning, 'IfSilent 0 usbd_finish',
                     'Push "USBD.SYS could not be placed from the Driver Cache"', 'Call AppendSetupLog',
                     'usbd_finish:'):
            faults.append("setup does not warn when USBD.SYS cannot be placed")

    cleanup = function('RemoveUsbdScratch')
    finish = ('usbd_finish:', 'Call RemoveUsbdScratch', 'StrCmp $UsbdScratch "" 0 usbd_retry_cleanup',
              'StrCmp $UsbdReserved "" usbd_restore_error', 'usbd_retry_cleanup:', 'Call RemoveUsbdScratch',
              'usbd_restore_error:')
    scratch_warning = '"USBD.SYS cleanup could not remove scratch directory $UsbdScratch"'
    reserve_warning = '"USBD.SYS cleanup could not remove reservation file $UsbdReserved"'
    if not (block(helper, *finish) and
            block(function('Wdm120Remove'), 'Call RemoveUsbdScratch') and
            block(cleanup, 'ClearErrors', 'StrCmp $UsbdScratch "" usbd_remove_reservation', scratch_delete,
                  'ClearErrors', 'RMDir "$UsbdScratch"', 'IfErrors usbd_scratch_failed', 'StrCpy $UsbdScratch ""',
                  'Goto usbd_remove_reservation', 'usbd_scratch_failed:',
                  'DetailPrint ' + scratch_warning, 'IfSilent 0 usbd_remove_reservation',
                  'Push ' + scratch_warning, 'Call AppendSetupLog',
                  'usbd_remove_reservation:', 'StrCmp $UsbdReserved "" usbd_cleanup_done',
                  'ClearErrors', 'Delete "$UsbdReserved"', 'IfErrors usbd_reservation_failed',
                  'StrCpy $UsbdReserved ""', 'Goto usbd_cleanup_done', 'usbd_reservation_failed:',
                  'DetailPrint ' + reserve_warning, 'IfSilent 0 usbd_cleanup_done',
                  'Push ' + reserve_warning, 'Call AppendSetupLog', 'usbd_cleanup_done:')):
        faults.append("setup does not retry USBD.SYS scratch cleanup")
    if not (block(helper, 'Push $0', 'Push $1', 'Push $2', 'Push $3', 'IfErrors usbd_save_error',
                  'Push "clear"', 'Goto usbd_saved', 'usbd_save_error:', 'Push "set"', 'usbd_saved:') and
            helper.endswith('\n'.join(finish + ('ClearErrors', 'Pop $0',
                                                'StrCmp $0 "set" 0 usbd_restore_registers', 'SetErrors',
                                                'usbd_restore_registers:', 'Pop $3', 'Pop $2', 'Pop $1', 'Pop $0')))):
        faults.append("setup does not preserve the error flag and registers when placing USBD.SYS")

    if not block(function('AppendSetupLog'), r'FileOpen $1 "$TEMP\WINWDM-SETUP.LOG" a',
                 'IfErrors setup_log_done', 'FileSeek $1 0 END', 'IfErrors setup_log_close',
                 r'FileWrite $1 "$0$\r$\n"', 'setup_log_close:', 'FileClose $1', 'setup_log_done:', 'Pop $1', 'Pop $0'):
        faults.append("setup does not append silent USBD.SYS warnings to its log")

    base = re.search(r'^Section "-WINWDM base"\n(.*?)^SectionEnd$', source, re.M | re.S)
    maintenance = base[1].partition("    Call RemoveDeselectedComponents")[0] if base else ""
    if not block(maintenance.strip('\n'), '    ${If} $WdmNtAddon == 1',
                 '      Call RefreshWdmSetupTools', '      IfErrors 0 +2', '        Call MaintenanceFailed',
                 '    ${EndIf}',
                 '    Call RefreshDesktopTools', '    IfErrors maintenance_failed'):
        faults.append("setup does not refresh HOSTCTL and the uninstaller during native NT maintenance")
    if not block(function('RefreshWdmSetupTools').strip('\n'),
                 'Call UpgradeUninstaller', 'IfErrors refresh_failed',
                 r'!insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR\HOST" HOSTCTL EXE refresh_failed'):
        faults.append("native NT tool refresh must publish the uninstaller and stage HOSTCTL")

    call = '    Call PlaceSystemUsbd'
    maintenance = {
        'SecWdm120': ('  ${If} $InstalledWdm120 != 0', '  ${AndIf} $InstalledWdm120 != ""',
                      '    ${If} ${IsWin2000}', '    ${AndIf} $InstalledWdm120 == 2'),
    }
    for section, condition, first_stub in (('SecWdm120', 'ElseIf', '../build/W120/WKW120.SYS'),):
        body = re.search(r'^Section [^\n]+ ' + section + r'\n(.*?)^SectionEnd$', source, re.M | re.S)
        # SecWdm120: the 98-family recovery block may sit between the condition and the 2000 call.
        wanted = maintenance[section]
        if section == 'SecWdm120':
            lines = [line.strip() for line in body[1].splitlines() if line.strip()] if body else []
            ok = False
            if wanted[0].strip() in lines:
                start = lines.index(wanted[0].strip())
                lines = lines[start:]
            if lines[:2] == [line.strip() for line in wanted[:2]]:
                depth = 1
                guard = [line.strip() for line in wanted[2:]]
                for i, line in enumerate(lines[2:], 2):
                    if depth == 1:
                        if line == 'Return' or line.startswith(('${Else', '${EndIf}')):
                            break
                        if lines[i:i + len(guard)] == guard:
                            end = next((n for n in range(i + 1, len(lines))
                                        if lines[n] == 'w2k_change_done:'), i)
                            body_lines = lines[i:end]
                            if 'Call Wdm2000Repair' in body_lines:
                                repair = body_lines.index('Call Wdm2000Repair')
                                ok = (body_lines[repair + 1:repair + 3] ==
                                      ['IfErrors w2k_change_failed', 'Call PlaceSystemUsbd'] and
                                      'Call Wdm120DropMark' in body_lines[repair + 3:])
                            break
                    if line.startswith(('${If}', '${IfNot}')):
                        depth += 1
                    elif line == '${EndIf}':
                        depth -= 1
        else:
            ok = bool(body) and body[1].startswith('\n'.join(wanted) + '\n')
        if not ok:
            faults.append("setup does not place USBD.SYS during Windows 2000 maintenance in " + section)
        if body:
            branches = re.findall(r'^  \$\{' + condition +
                                  r'\} \$\{IsWin2000\}\n(.*?)(?=^  \$\{(?:Else\w*|EndIf)\})',
                                  body.group(1), re.M | re.S)
            for branch in branches:
                lines = branch.splitlines()
                files = [i for i, line in enumerate(lines) if line.startswith('    File ')]
                if (files and first_stub in lines[files[0]] and call in lines[:files[0]] and
                        (section != 'SecWdm120' or '    ${EndIf}' in lines[:lines.index(call)])):
                    break
            else:
                body = None
        if body is None:
            faults.append("setup does not place USBD.SYS before the Windows 2000 stubs in " + section)
    if len(re.findall(r'^[ \t]*Call PlaceSystemUsbd[ \t]*$', source, re.M | re.I)) != 2:
        faults.append("setup must call PlaceSystemUsbd from the four Windows 2000 install and maintenance paths")

    if (re.search(r'^[ \t]*(?:WriteReg\w+|WriteINIStr)\b[^\n]*usbd', source, re.M | re.I) or
            any(line.strip().lower() != scratch_delete.lower() for line in re.findall(
                r'^[ \t]*(?:Delete|!insertmacro[ \t]+RemoveOwnedFile)\b[^\n]*\busbd\.sys\b[^\n]*',
                source, re.M | re.I))):
        faults.append("setup or uninstall claims ownership of Windows' USBD.SYS")
    return faults



def supplement2000_source(text):
    """The supplement on Windows 2000 (design record 0039, section 3.2;
    record 0042, section 4.7): the kit's record (Wdm120Supplement 2) written
    in the option section's Windows 2000 block before any of the four files
    is placed; the uninstaller's scan for an adopted driver (HOSTCTL wdm120
    inuse, exit 0 alone going on) under that record, before the files are
    deleted, and the deletes under the record too."""
    text = text.replace(chr(13) + chr(10), chr(10))
    faults = system_usbd_source(text)
    section = re.search(r'^Section /o "Report WDM 1.20 \(approximate\)" SecWdm120$(.*?)^SectionEnd$',
                        text, re.M | re.S)
    uninstaller = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', text, re.M | re.S)
    if not section or not uninstaller:
        return ["no option section or no Uninstall section in the source"]
    body = section.group(1)
    block_at = body.find('${ElseIf} ${IsWin2000}')
    record = 'WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 2'
    mark = body.find(record)
    stub_names = ("WKW120.SYS", "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS")
    files = [body.find('"../build/W120/%s"' % name, max(block_at, 0)) for name in stub_names]
    if block_at < 0 or not (block_at < mark) or min(files) < 0 or not all(mark < f for f in files):
        faults.append("the kit's record of the 2000 supplement is not written in its block before its files")
    # Setup holds the kit's mark for the stubs (HOSTCTL wdm120 mark, exit 0
    # alone going on) from before the record until the option's end, where
    # it gives it back and only then tells the user to adopt; its cleanup
    # gives it back after the files.
    unmark = 'DeleteRegKey HKLM "${W120MARK}"'
    take = "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 mark' $0"
    setup = [l.strip() for l in body.split("\n") if l.strip() and not l.strip().startswith(";")]
    write98 = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate'
    write_system = 'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Approximate'
    save_system = ['ClearErrors', 'ReadRegDWORD $Wdm120ApproxBefore HKLM "${WDMREPORTKEY}" "WdmApproximate"',
                   '${If} ${Errors}', 'StrCpy $Wdm120ApproxBefore ""', '${EndIf}']
    write_arp = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate'
    fresh = ['ClearErrors', '${If} $Wdm120Placed == "1"', write98, '${Else}',
             *save_system, 'ClearErrors', write_system, '${If} ${Errors}', 'SetErrors', '${Else}', write_arp,
             '${If} ${Errors}']
    if not any(setup[i:i + len(fresh)] == fresh for i in range(len(setup))):
        faults.append("setup must save the SYSTEM WdmApproximate and write it, then the kit's copy, before checking errors")
    delete_system = 'DeleteRegValue HKLM "${WDMREPORTKEY}" "WdmApproximate"'
    delete_key = 'DeleteRegKey /ifempty HKLM "${WDMREPORTKEY}"'
    delete_arp = 'DeleteRegValue HKLM "${ARP}" "WdmApproximate"'
    restore_system = 'WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore'
    # Only a failed write of the kit's copy takes the SYSTEM copy back.
    restore_warning = ('MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not restore the previous SYSTEM '
                       'WdmApproximate setting. The new value may still be set." /SD IDOK')
    rollback = fresh + ['ClearErrors', '${If} $Wdm120ApproxBefore != ""', restore_system,
                        '${Else}', delete_system, '${EndIf}', '${If} ${Errors}', restore_warning,
                        '${ElseIf} $Wdm120ApproxBefore == ""', delete_key, '${EndIf}', 'SetErrors', '${EndIf}',
                        '${EndIf}', '${EndIf}', '${If} ${Errors}', 'SetErrorLevel 2',
                        'StrCpy $SetupComponentFailed 1', 'Call Wdm120Cleanup']
    if not any(setup[i:i + len(rollback)] == rollback for i in range(len(setup))):
        faults.append("setup must restore the prior SYSTEM WdmApproximate when the kit's copy cannot be written")
    maintenance = re.search(r'^Function RemoveDeselectedComponents\n(.*?)^FunctionEnd$', text, re.M | re.S)
    removal = re.search(r'^      \$\{If\} \$Wdm9x != 1\n(.*?)^      \$\{EndIf\}\n',
                        maintenance[1] if maintenance else '', re.M | re.S)
    deletes = [line.strip() for line in removal[1].splitlines()
               if line.strip() and not line.lstrip().startswith(';')] if removal else []
    checked_delete = [
        "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${WDMREPORTKEY}\", i 0, i 2, *i .r3) i .r2'",
        '${If} $2 == 0',
        "System::Call 'advapi32::RegDeleteValueA(i r3, t \"WdmApproximate\") i .r2'",
        "System::Call 'advapi32::RegCloseKey(i r3)'",
        '${EndIf}', '${If} $2 != 0', '${AndIf} $2 != 2', 'Call MaintenanceFailed', '${EndIf}',
    ]
    if [line for line in deletes if line != delete_key] != checked_delete:
        faults.append("maintenance must check the SYSTEM WdmApproximate delete on NT and report errors")
    if deletes[-1:] != [delete_key] or deletes.count(delete_key) != 1:
        faults.append("maintenance must delete the SYSTEM WdmKit key only if empty on NT")
    if (not removal or
            'Call Wdm120Remove' in maintenance[1][:removal.end()] or
            not maintenance[1][removal.end():].startswith(
                '      StrCpy $Wdm120Placed $InstalledWdm120\n      Call Wdm120Remove\n')):
        faults.append("maintenance must delete the SYSTEM option before removing the supplement record")
    supplement_at = maintenance[1].find('\n  ${If} $InstalledWdm120 == 1\n') if maintenance else -1
    drop = re.compile(r'^ +Call Wdm120DropMark$', re.M)
    if (not removal or supplement_at < 0 or
            ('      StrCpy $InstalledWdm120 0\n      ${If} $Wdm9x != 1\n'
             f'        {delete_arp}\n      ${{EndIf}}\n      Call Wdm120DropMark\n')
            not in maintenance[1][removal.end():] or
            drop.search(maintenance[1], supplement_at, removal.end()) or
            len(drop.findall(maintenance[1][removal.end():].split('  ${If} $KmdfOwnRecord', 1)[0])) != 2):
        faults.append("maintenance must give back the kit's mark after deleting the option")
    held = False
    if take in setup and record in setup:
        i = setup.index(take)
        m_err = re.fullmatch(r'IfErrors (\w+)', setup[i + 1]) if i + 2 < len(setup) else None
        m_ok = re.fullmatch(r'StrCmp \$0 0 (\w+)', setup[i + 2]) if i + 2 < len(setup) else None
        if (m_err and m_ok and setup[i + 3:i + 4] == [m_err.group(1) + ':'] and
                (m_ok.group(1) + ':') in setup):
            stop = setup[i + 3:setup.index(m_ok.group(1) + ':')]
            ok_at = setup.index(m_ok.group(1) + ':')
            held = ('Return' in stop and unmark not in stop and block_at < body.find(take) and
                    setup[ok_at + 1:ok_at + 2] == ['StrCpy $Wdm120Held "1"'] and
                    ok_at < setup.index(record))
    if not held:
        faults.append("setup does not hold the kit's mark before it places the 2000 stubs")
    looks = ['${%s} ${FileExists} "$SYSDIR\\drivers\\%s"' % (condition, name)
             for condition, name in zip(('If', 'OrIf', 'OrIf', 'OrIf'), stub_names)]
    if ('w2k_marked:' not in setup or record not in setup or
            not all(look in setup and setup.index('w2k_marked:') < setup.index(look) < setup.index(record)
                    for look in looks)):
        faults.append("setup does not check all 2000 stubs under the kit's mark before its record")
    adopt = [k for k, l in enumerate(setup) if l.startswith('MessageBox') and 'wdm120 adopt SERVICE' in l]
    saved = [k for k, l in enumerate(setup) if l == write_arp]
    gone = [k for k, l in enumerate(setup) if l == unmark]
    if not (adopt and saved and gone and saved[-1] < gone[-1] and all(gone[-1] < k for k in adopt)):
        faults.append("setup tells the user to adopt before it gives back the kit's mark")
    cleanup = re.search(r'^Function Wdm120Remove$(.*?)^FunctionEnd$', text, re.M | re.S)
    tail = cleanup.group(1) if cleanup else ''
    drop = re.search(r'^Function Wdm120DropMark$(.*?)^FunctionEnd$', text, re.M | re.S)
    release = drop.group(1) if drop else ''
    if ('Function Wdm120Cleanup\n  Call Wdm120Remove\n  Call Wdm120DropMark\nFunctionEnd' not in text or
            not tail.rstrip().endswith('w120_clean_done:') or unmark in tail or
            unmark not in release or 'StrCmp $Wdm120Held "1"' not in release):
        faults.append("setup's cleanup does not give back the kit's mark after the files")
    # The cleanup's removal of the record: its value first, checked alone,
    # then its count, so that a failure leaves the record whole.
    order = ['w120_clean_record:', '${If} $Wdm120Moved == 4',
             '!insertmacro Wdm2000DropClaims w120_clean_record_kept', '${EndIf}',
             'ClearErrors', 'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"']
    cleaned_all = [l.strip() for l in tail.split("\n") if l.strip() and not l.strip().startswith(";")]
    at_rec = [k + len(order) for k in range(len(cleaned_all)) if cleaned_all[k:k + len(order)] == order]
    if not at_rec or len(cleaned_all) < at_rec[0] + 2 or not re.fullmatch(r'IfErrors \w+', cleaned_all[at_rec[0]]) or \
            cleaned_all[at_rec[0] + 1] != 'DeleteRegValue HKLM "${ARP}" "Wdm120Moved"':
        faults.append("setup's cleanup does not remove the record's value, checked, before its count")
    # Each of setup's deletes of the key checked, so that a mark left is told.
    drop_lines = [l.strip() for l in release.splitlines() if l.strip() and not l.strip().startswith(";")]
    for where in (setup, drop_lines):
        for k, l in enumerate(where):
            if l == unmark and not (where[k - 1:k] == ['ClearErrors'] and
                                    any(x.startswith('IfErrors') for x in where[k + 1:k + 4])):
                faults.append("setup does not tell when it cannot take its mark away")
                break
    body = uninstaller.group(1)
    lines = [l.strip() for l in body.split("\n") if l.strip() and not l.strip().startswith(";")]
    scan = "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 inuse' $1"
    placed = "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 placed' $0"
    ok = False
    if scan in lines:
        i = lines.index(scan)
        guard = lines[lines.index(placed):i] if placed in lines[:i] else []
        scan_kmdf = "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 inuse-kmdf' $1"
        refused, clear = 'wdm120_scan_keep:', 'wdm120_scan_clear:'
        if (placed in guard and 'StrCpy $Wdm120Record "2"' in guard
                and lines[i + 1:i + 7] == [
                    'IfErrors wdm120_scan_keep', 'StrCmp $1 0 0 wdm120_scan_keep',
                    scan_kmdf, 'IfErrors wdm120_scan_keep', 'StrCmp $1 0 wdm120_scan_clear', refused]
                and clear in lines):
            block = lines[i + 7:lines.index(clear)]
            ok = any(b == 'Abort' or b.startswith('Abort ') for b in block)
    if not ok:
        faults.append("the uninstaller's scan for an adopted driver does not keep the kit under the 2000 record")
    # Before the scan HOSTCTL wdm120 placed reads the record and its count:
    # its failure to start and every answer but 0 (no record) and 100 to 104
    # (the record and its count) fall into a block that aborts; the record's
    # variable set and the count taken from the answer.
    pre = lines[:lines.index(scan)] if scan in lines else []
    ok = False
    if pre.count(placed) == 1:
        p = pre.index(placed)
        tail = pre[p + 1:p + 8]
        m_err = re.fullmatch(r'IfErrors (\w+)', tail[0]) if tail else None
        if m_err and len(tail) >= 7:
            unread = m_err.group(1)
            m_none = re.fullmatch(r'StrCmp \$0 0 (\w+)', tail[1])
            m_lo = re.fullmatch(r'IntCmp \$0 100 (\w+) (\w+) 0', tail[2])
            m_hi = re.fullmatch(r'IntCmp \$0 104 (\w+) (\w+) (\w+)', tail[3])
            if m_none and m_lo and m_hi and m_lo.group(2) == unread and m_hi.group(3) == unread and \
                    m_lo.group(1) == m_hi.group(1) == m_hi.group(2) and \
                    tail[4] == m_lo.group(1) + ':' and tail[5] == 'StrCpy $Wdm120Record "2"' and \
                    tail[6] == 'IntOp $Wdm120Count $0 - 100' and (unread + ':') in pre:
                u = pre.index(unread + ':')
                rest = pre[u:]
                end = next((k for k, x in enumerate(rest[1:], 1) if x.endswith(':')), len(rest))
                ok = u > p + 6 and any(b == 'Abort' or b.startswith('Abort ') for b in rest[:end])
    if not ok:
        faults.append("the uninstaller does not stop when the 2000 record or its count cannot be read")
    # The native check owns its temporary note. Its cleanup is allowed
    # before the WDM adoption scan, unlike any component removal.
    at = body.find(scan)
    firsts = [m.start() for m in uninstall_removals(body)]
    if at < 0 or (firsts and at > min(firsts)):
        faults.append("the uninstaller removes something before its scan for an adopted driver")
    for count, name in enumerate(stub_names, 1):
        delete = body.find('Delete "$SYSDIR\\drivers\\%s"' % name)
        if delete < 0 or at < 0 or at > delete:
            faults.append("the uninstaller deletes %s before its scan" % name)
            continue
        before = body[:delete]
        if not re.search(r'StrCmp \$Wdm120Record "2" 0 \w+', before[at:]) or \
                '"Wdm120Moved"' in before[at:]:
            faults.append("the uninstaller deletes %s without its record" % name)
            continue
        # The deletes right after the scan: nothing but the record's test
        # and the count guards between the scan's label and them.
        between = [x.strip() for x in body[at:delete].split("\n")]
        between = [x for x in between if x and not x.startswith(";")]
        tail = between[between.index('Abort') + 1:] if 'Abort' in between else between
        refresh_cleanup = ['${If} $Wdm120Count == 4', 'Call un.Wdm2000CheckClaims',
                           'IfErrors wdm120_delete_kept', '${EndIf}']
        if refresh_cleanup[0] in tail:
            start = tail.index(refresh_cleanup[0])
            if tail[start:start + len(refresh_cleanup)] == refresh_cleanup:
                del tail[start:start + len(refresh_cleanup)]
        if any(not (x.endswith(':') or x.startswith('StrCmp $Wdm120Record') or x.startswith('IntCmp $Wdm120Count')
                    or x.startswith('Delete "$SYSDIR\\drivers\\WKW120')) for x in tail):
            faults.append("the uninstaller does not delete %s right after its scan" % name)
        # Deleted at once, its removal confirmed: a file still there jumps
        # to a block that aborts, before the kit's key goes.
        check = body.find('IfFileExists "$SYSDIR\\drivers\\%s" ' % name, delete)
        m = re.match(r'IfFileExists "[^"]+" (\w+)', body[check:]) if check >= 0 else None
        kept = body.find(m.group(1) + ':', check) if m else -1
        block = [x.strip() for x in body[kept:].split("\n")[1:6]] if kept >= 0 else []
        if not m or not any(x == 'Abort' or x.startswith('Abort ') for x in block) or \
                kit_removal_offset(body) < kept:
            faults.append("the uninstaller does not keep the kit when %s cannot be deleted" % name)
        # The kit deletes a file only if the recorded count reaches it.
        guard = before.rstrip().split("\n")[-1].strip()
        if guard != 'IntCmp $Wdm120Count %d 0 +2 0' % count:
            faults.append("the uninstaller deletes %s outside its count" % name)
    # The removal's mark written before the scan, taken away on every abort
    # after it.
    unmark = 'DeleteRegKey HKLM "${W120MARK}"'
    marker = "ExecWait '\"$INSTDIR\\HOST\\HOSTCTL.EXE\" wdm120 mark' $5"
    mark = body.find(marker)
    if mark < 0 or at < 0 or mark > at:
        faults.append("the uninstaller does not mark the removal before its scan")
    else:
        # The mark made by HOSTCTL, which owns it only on exit 0: its error
        # and any other exit fall into a block that aborts without taking
        # the mark away (another removal's); every later abort takes it away.
        after = [x.strip() for x in body[mark:].split("\n")]
        m_err = re.fullmatch(r'IfErrors (\w+)', after[1]) if len(after) > 2 else None
        m_ok = re.fullmatch(r'StrCmp \$5 0 (\w+)', after[2]) if len(after) > 2 else None
        if not (m_err and m_ok and after[3:4] == [m_err.group(1) + ':']):
            faults.append("the uninstaller does not stop when it cannot own the removal's mark")
        # Held from the mark until the kit's key goes with the record, given
        # back on a stop by un.onUninstFailed, and never taken away in the
        # section itself.
        ok_label = m_ok.group(1) + ':' if m_ok else None
        if ok_label not in after or after[after.index(ok_label) + 1:][:1] != ['StrCpy $Wdm120Held "1"']:
            faults.append("the uninstaller does not record that it holds the kit's mark")
        whole = '!insertmacro RemoveKitRecords' if '!insertmacro RemoveKitRecords' in body else 'DeleteRegKey HKLM "${ARP}"'
        # The record's two values removed under the mark once the stubs are
        # confirmed gone, the removal checked and its failure stopping the
        # uninstall, so that the record never outlives the stubs unnoticed.
        code = [x for x in after if x and not x.startswith(';')]
        # The record's value removed and checked alone before its count, so
        # that a failure leaves the record whole for another removal.
        gone = ['ClearErrors', 'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"', 'IfErrors 0 wdm120_record_gone']
        at_gone = [k for k in range(len(code)) if code[k:k + 3] == gone]
        block = []
        for x in code[at_gone[0] + 3:] if at_gone else []:
            if x.endswith(':'):
                break
            block.append(x)
        rest = code[at_gone[0] + 3 + len(block):][:3] if at_gone else []
        claims = ['${If} $Wdm120Count == 4', '!insertmacro Wdm2000DropClaims wdm120_delete_kept', '${EndIf}']
        if (not at_gone or at_gone[0] < 4 or code[at_gone[0] - 3:at_gone[0]] != claims or
                code[at_gone[0] - 4] != 'IfFileExists "$SYSDIR\\drivers\\WKW120.SYS" wdm120_delete_kept' or
                not any(x == 'Abort' or x.startswith('Abort ') for x in block) or \
                rest != ['wdm120_record_gone:', 'DeleteRegValue HKLM "${ARP}" "Wdm120Moved"', 'Goto wdm120_scan_done']):
            faults.append("the uninstaller does not remove and check the record once the stubs are gone")
        if unmark in body[:max(kit_removal_offset(body), 0)]:
            faults.append("the uninstaller gives back the kit's mark before it removes the record")
        ends = lines[lines.index('wdm120_scan_done:'):] if 'wdm120_scan_done:' in lines else []
        if whole not in ends or ends[ends.index(whole) + 1:][:4] != [
                'StrCmp $Wdm120Held "1" 0 +4', unmark, 'DeleteRegKey /ifempty HKLM "Software\\WdmKit"',
                'StrCpy $Wdm120Held ""']:
            faults.append("the uninstaller does not end its hold after the kit's key")
        cleanup = ['wdm120_scan_done:', 'StrCpy $Wdm600Level 0', 'Call un.WdmNtPublish',
                   'IfErrors wdm120_delete_kept', '${EndIf}']
        scan_done = ends[:len(cleanup)]
        if scan_done != cleanup:
            faults.append("the uninstaller does not clear both WdmApproximate copies under the mark")
        failed = re.search(r'^Function un\.onUninstFailed$(.*?)^FunctionEnd$', text, re.M | re.S)
        lines_f = [x.strip() for x in failed.group(1).split("\n") if x.strip()] if failed else []
        if lines_f[:2] != ['StrCmp $Wdm120Held "1" 0 +2', unmark]:
            faults.append("a stopped uninstall does not give back the kit's mark")
        # The record read under the mark, so that no setup changes it between
        # the read and the record's removal.
        if body.find(placed) < mark:
            faults.append("the uninstaller reads the record before it takes the kit's mark")
    return faults


def uninstall_removals(body):
    return list(re.finditer(
        r'^[ \t]*(?:Delete\w* |RMDir |Rename |!insertmacro RemoveKit(?:Records|Display)\b|'
        r'Call un\.Winmm95Remove|ExecWait .*?(?:\\UNINST\.EXE"| (?:midi remove|host unregister|wave remove|remove)\b))',
        body, re.M))


def nsis_words(line):
    words = re.findall(r'''"[^"]*"|'[^']*'|`[^`]*`|\S+''', line.strip())
    return [w[1:-1] if len(w) > 1 and w[0] in "\"'`" and w[-1] == w[0] else w for w in words]


def nsis_line(line):
    """A line as NSIS reads it: the instruction in lower case, its arguments
    unquoted and otherwise exactly as written."""
    words = nsis_words(line)
    return tuple([words[0].lower()] + words[1:]) if words else ()


def nsis_lines(text):
    return [words for words in (nsis_line(line) for line in text.splitlines()) if words]


def decimal_string_comparisons(scripts):
    """NSIS IntOp writes decimal text even when its operands are hexadecimal."""
    faults = []
    hex_literal = re.compile(r"[+-]?0x[0-9a-f]+", re.I)
    assignments = {"strcpy", "strlen", "intfmt", "int64fmt", "pop", "readregstr",
                   "readregdword", "readinistr", "getfullpathname", "getfiletime"}
    for name, source in sorted(scripts.items()):
        decimal = set()
        for number, raw in enumerate(source.splitlines(), 1):
            line = nsis_line(raw)
            if not line or line[0].startswith((";", "#")):
                continue
            if line[0].endswith(":"):
                line = nsis_line(raw.split(":", 1)[1])
                if not line:
                    continue
            op, *args = line
            if op in {"function", "functionend", "section", "sectionend", "!macro", "!macroend"}:
                decimal.clear()
            elif op in {"intop", "int64op"} and args:
                decimal.add(args[0])
            elif op in assignments and args:
                decimal.discard(args[0])
            elif op == "system::call" and args:
                for register in re.findall(r"\.[rR][0-9]\b", args[0]):
                    decimal.discard("$" + register[1:].replace("r", ""))
            elif op in {"strcmp", "strcmps"} and len(args) >= 2:
                left, right = args[:2]
                if ((left in decimal and hex_literal.fullmatch(right))
                        or (right in decimal and hex_literal.fullmatch(left))):
                    faults.append(f"{name}:{number}: use IntCmp for an IntOp result and a hexadecimal literal")
    return faults


# Keep the display name confined to the uninstall record and its readers.
DISPLAY_NAME_READ = ("!insertmacro", "KitReadValue", "Str", "$0", "${ARP}", "DisplayName", "refuse")
DISPLAY_NAME_LINES = [
    ("deleteregvalue", "HKLM", "${ARP}", "DisplayName"),
    ("writeregstr", "HKLM", "${ARP}", "DisplayName", "${KIT_DISPLAY_NAME}"),
    ("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"),
    DISPLAY_NAME_READ,
    DISPLAY_NAME_READ,
]
MAINTENANCE_BLOCKS = [
    [DISPLAY_NAME_READ, ("strcmp", "$2", "2", "0", "refuse"),
     ("!insertmacro", "KitReadValue", "Str", "$0", "${ARP}", "DisplayVersion", "refuse")],
    [DISPLAY_NAME_READ, ("strcmps", "$0", "${KIT_DISPLAY_NAME}", "0", "refuse"),
     ("!insertmacro", "KitReadValue", "Str", "$0", "${ARP}", "DisplayVersion", "refuse")],
]

def display_name_source(source):
    faults = []
    lines = nsis_lines(source)
    if [l for l in lines if l[:2] == ("!define", "KIT_DISPLAY_NAME")] != [("!define", "KIT_DISPLAY_NAME", "RDC WinWDM")]:
        faults.append("DESKTOP must define KIT_DISPLAY_NAME as RDC WinWDM")
    names = [l for l in lines if any("displayname" in w.lower() for w in l)]
    if names != DISPLAY_NAME_LINES:
        faults.append("DESKTOP may name DisplayName only in its one removal, its one write of KIT_DISPLAY_NAME "
                      "and the three reads of the uninstall record")
    maintenance = nsis_lines(source.partition("Function ReadMaintenance")[2].partition("FunctionEnd")[0])
    found = [maintenance[i:i + 3] for i, l in enumerate(maintenance) if any("displayname" in w.lower() for w in l)]
    if found != MAINTENANCE_BLOCKS:
        faults.append("DESKTOP maintenance must read ARP DisplayName exactly twice, each with its fixed comparison")
    if any(l[0].startswith("strcmp") and any(w.lower() == "winwdm" for w in l[1:]) for l in lines):
        faults.append("DESKTOP must not compare against the old WINWDM name")
    return faults


STARTMENU = "$SMPROGRAMS\\RDC WinWDM"
CONVERTER_LINK = ('CreateShortcut "' + STARTMENU + '\\RDC INF Converter.lnk" '
                  '"$INSTDIR\\INFCONV.EXE" "" "$INSTDIR\\INFCONV.EXE" 0')
INFO_LINK = ('CreateShortcut "' + STARTMENU + '\\RDC WinWDM Info.lnk" '
             '"$INSTDIR\\INFO.EXE" "" "$INSTDIR\\INFO.EXE" 0')


START_MENU_CONTEXT = (
    "${If} ${IsNT}", "  SetShellVarContext all", "${Else}",
    "  SetShellVarContext current", "${EndIf}",
)
def installer_scripts():
    """Every tracked installer script and include, by file name."""
    return {name: Path(HERE, name).read_text(encoding="ascii")
            for name in sorted(os.listdir(HERE)) if name.endswith((".nsi", ".nsh"))}


def no_desktop_shortcuts(scripts):
    """No installer script makes a shortcut on the desktop (maintainers: Start
    menu only; design record 0111, section 14). scripts maps a file name to
    its text."""
    faults = []
    for name, text in sorted(scripts.items()):
        for line in nsis_lines(text.replace("\r\n", "\n")):
            if line[0] == "createshortcut" and len(line) > 1 and line[1].lower().startswith("$desktop"):
                faults.append("%s must not create a shortcut on the desktop: %s" % (name, line[1]))
    return faults


def converter_source(source):
    """Check base tools and Start menu items on every system (records 0111,
    section 14, and 0170, section 7), including maintenance and cleanup."""
    faults = []
    text = source.replace("\r\n", "\n")
    try:
        base = text.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
        uninstall = text.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
        finish = text.split("Function FinishNativeAddon\n", 1)[1].split("FunctionEnd", 1)[0]
    except IndexError:
        return ["desktop.nsi: the base section, Uninstall or FinishNativeAddon is missing"]
    close_info = text.partition("!macro CloseInfo\n")[2].partition("!macroend")[0]
    if nsis_lines(close_info) != nsis_lines(
            'close_info:\nFindWindow $0 "WINWDM Info" ""\nStrCmp $0 0 info_closed\n'
            'SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000\nFindWindow $1 "WINWDM Info" ""\n'
            'StrCmp $1 $0 info_closed close_info\ninfo_closed:\n'):
        faults.append("DESKTOP must share the bounded Info window close loop")
    close_before_update = (
        '    Call CheckInstallDestination\n  ${EndIf}\n  Call PreflightWindows7\n'
        '  ${If} $Maintenance == 1\n  ${OrIf} $RepairInstall != ""\n'
        '    !insertmacro CloseInfo\n'
        r'    IfFileExists "$INSTDIR\INFO.EXE" 0 info_replaceable' '\n'
        '    StrCpy $0 20\n'
        '    info_try_open:\n'
        '    ClearErrors\n'
        r'    FileOpen $1 "$INSTDIR\INFO.EXE" a' '\n'
        '    IfErrors 0 info_opened\n'
        '    IntOp $0 $0 - 1\n'
        '    StrCmp $0 0 info_locked\n'
        '    Sleep 250\n'
        '    Goto info_try_open\n'
        '    info_opened:\n'
        '    FileClose $1\n'
        '    Goto info_replaceable\n'
        '    info_locked:\n'
        '      Push "Setup aborted: Close RDC WinWDM Info and run Setup again."\n'
        '      Call AppendSetupLog\n'
        '      SetErrorLevel 2\n'
        '      Abort "Close RDC WinWDM Info and run Setup again."\n'
        '    info_replaceable:\n'
        '  ${EndIf}\n')
    preflight, guard, _ = base.partition(close_before_update)
    # Only preflight checks and logging may precede the Info guard.
    preflight_commands = {
        "strcpy", "strcmp", "push", "detailprint", "${if}", "${elseif}",
        "${andif}", "${orif}", "${endif}",
    }
    preflight_calls = {
        "KmdfUpdateLevel600", "ResolveLevels", "ApplyLevelComponents", "InvalidLevels",
        "AppendSetupLog", "CheckNativeWdmChoice", "PlanNativeAddon",
    }
    info_window_lookup = any(
        len(line) > 2 and line[0] == "findwindow" and line[2].lower() == "winwdm info"
        for line in nsis_lines(base))
    if not guard or info_window_lookup or any(
            line[0] not in preflight_commands and not line[0].startswith((";", "#"))
            and not (line[0] == "call" and len(line) == 2 and line[1] in preflight_calls)
            for line in nsis_lines(preflight)):
        faults.append("DESKTOP must log and refuse maintenance or repair if installed INFO.EXE "
                      "cannot be opened for append after bounded retries, before modifying the kit")
    close_at = uninstall.find("\n  !insertmacro CloseInfo\n")
    delete_at = uninstall.find(r'Delete "$INSTDIR\INFO.EXE"')
    if close_at < 0 or delete_at < close_at:
        faults.append("DESKTOP Uninstall must close Info before removing it")
    extraction = (
        '  StrCpy $BaseOperation "create the kit directory"\n  SetOutPath "$INSTDIR"\n  IfErrors failed\n',
        '  ${If} $UpgradeFrom != ""', '    Call RefreshDesktopTools', '    IfErrors failed', '  ${Else}',
        '    StrCpy $BaseOperation "extract base kit files"',
        '    File "../build/HOSTCTL.EXE"', '    IfErrors failed',
        '    File "../build/INFCONV.EXE"', '    IfErrors failed',
        '    File "../build/INFCONVC.EXE"', '    IfErrors failed',
        '    File "../build/NT3/INFO.EXE"', '    IfErrors failed', '  ${EndIf}',
        '  ${If} $NativeWdm != ""',
    )
    commands = "\n".join(line for line in base.splitlines() if not line.lstrip().startswith(";"))
    if extraction[0] not in base or "\n".join(extraction[1:]) not in commands:
        faults.append("DESKTOP must place HOSTCTL, the converter and Info in the kit root before the system branches")
    fresh_flush = (
        '  ${If} ${IsNT}',
        '    StrCpy $BaseOperation "flush volume $INSTDIR"',
        '    !insertmacro FlushSetupVolume "$INSTDIR" flush_failed',
        '  ${Else}',
        r'    StrCpy $BaseOperation "flush path $INSTDIR\UNINST.EXE"',
        r'    !insertmacro FlushSetupPath "$INSTDIR\UNINST.EXE" flush_failed',
        r'    StrCpy $BaseOperation "flush path $INSTDIR\INFO.EXE"',
        r'    !insertmacro FlushSetupPath "$INSTDIR\INFO.EXE" flush_failed',
        '    ${If} $NativeWdm == ""',
    )
    if "\n".join(fresh_flush) not in base:
        faults.append("DESKTOP must flush Info on every 9x fresh install or repair")
    if "\n    ${AndIf} $Wdm9x == 1\n      Return\n" in base:
        faults.append("DESKTOP must place the base kit on the 98 family with no component too")
    joined = base.find("  write_uninstall_entry:\n")
    shortcut = base[joined:base.find("  StrCpy $Wdm95RegistrationStarted 1", joined)] if joined >= 0 else ""
    menu = ('ClearErrors', 'CreateDirectory "' + STARTMENU + '"',
            INFO_LINK, CONVERTER_LINK, 'SetShellVarContext current')
    tools = text.partition("Function RefreshDesktopTools\n")[2].partition("FunctionEnd")[0]
    tool_steps = (
        '  !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR" HOSTCTL EXE tools_failed',
        '  !insertmacro UpgradePayload "../build/INFCONV.EXE" "$INSTDIR" INFCONV EXE tools_failed',
        '  !insertmacro UpgradePayload "../build/INFCONVC.EXE" "$INSTDIR" INFCONVC EXE tools_failed',
        '  !insertmacro UpgradePayload "../build/NT3/INFO.EXE" "$INSTDIR" INFO EXE tools_failed',
        '  ${If} ${IsWinNT4}',
        r'    !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR\HOST" HOSTCTL EXE tools_failed',
        '  ${EndIf}', '  Return', '  tools_failed:', '    SetErrors',
    )
    maintenance = "\n".join((
        '    Call RefreshDesktopTools', '    IfErrors maintenance_failed',
        '    StrCpy $BaseOperation "create the Start menu items"',
        *("    " + line for line in START_MENU_CONTEXT + menu),
        '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    ${IfNot} ${IsNT}', '      Call RetireLegacyStartMenu', '    ${EndIf}',
        '    Call RemoveDeselectedComponents', '    Goto finished'))
    if maintenance not in base or "\n".join(tool_steps) not in tools:
        faults.append("DESKTOP maintenance must place the converter and Info after HOSTCTL, then make both shortcuts")
    if "\n  maintenance_failed:\n    Call MaintenanceFailed\n" not in base:
        faults.append("DESKTOP maintenance must abort if staging or publishing a program fails")
    if not re.search(r'\$\{If\} \$Maintenance == 1\n  \$\{OrIf\} \$RepairInstall != ""\n'
                     r'    Call UpgradeUninstaller\n    IfErrors maintenance_failed', base):
        faults.append("DESKTOP must refresh the uninstaller before maintenance or repair")
    steps = START_MENU_CONTEXT + menu + ("IfErrors rollback",)
    if "\n".join("  " + line for line in steps) not in shortcut:
        faults.append("DESKTOP must make both Start menu items on every system, in All Users on NT "
                      "and the current Start menu on 9x, and roll back on error")
    retire = text.partition("Function RetireLegacyStartMenu\n")[2].partition("FunctionEnd")[0]
    retire_steps = (
        'ClearErrors',
        'GetFullPathName /SHORT $R2 "$SMPROGRAMS"', 'IfErrors done',
        'SetShellVarContext all',
        'GetFullPathName /SHORT $R3 "$SMPROGRAMS"', 'IfErrors done',
        'StrCmp $R2 $R3 done',
        'StrCpy $R0 "' + STARTMENU + r'\RDC WinWDM Info.lnk"',
        r'StrCpy $R1 "$INSTDIR\INFO.EXE"', 'Call RetireOwnedShortcut',
        'StrCpy $R0 "' + STARTMENU + r'\RDC INF Converter.lnk"',
        r'StrCpy $R1 "$INSTDIR\INFCONV.EXE"', 'Call RetireOwnedShortcut',
        'RMDir "' + STARTMENU + '"',
        'done:', 'SetShellVarContext current', 'ClearErrors',
    )
    if nsis_lines(retire) != nsis_lines("\n".join(retire_steps)):
        faults.append("DESKTOP must retire owned all-users shortcuts on 9x only when the menu paths differ")
    rollback = base[base.find("\n  rollback:\n"):base.find("\n  failed:\n")]
    failed = base[base.find("\n  failed:\n"):]
    remove_menu = "!insertmacro RemoveDesktopStartMenu"
    for label, body, lines in (
            ("the base rollback", rollback, [remove_menu]),
            ("the failed install", failed, [r'Delete "$INSTDIR\INFO.EXE"', r'Delete "$INSTDIR\INFCONV.EXE"',
                                            r'Delete "$INSTDIR\INFCONVC.EXE"']),
            ("the native add-on rollback", finish.partition(r'RMDir /REBOOTOK "$INSTDIR"')[0],
             [r'Delete /REBOOTOK "$INSTDIR\INFO.EXE"', r'Delete /REBOOTOK "$INSTDIR\INFCONV.EXE"',
              r'Delete /REBOOTOK "$INSTDIR\INFCONVC.EXE"', remove_menu]),
            ("Uninstall", uninstall,
             [remove_menu, 'Delete "$INSTDIR\\INFO.EXE"\n  IfErrors 0 info_removed\n    Sleep 250\n'
              '    Delete /REBOOTOK "$INSTDIR\\INFO.EXE"',
              'Delete "$INSTDIR\\INFCONV.EXE"\n  IfErrors 0 infconv_removed\n    Sleep 250\n'
              '    Delete /REBOOTOK "$INSTDIR\\INFCONV.EXE"',
              'Delete "$INSTDIR\\INFCONVC.EXE"\n  IfErrors 0 infconvc_removed\n    Sleep 250\n'
              '    Delete /REBOOTOK "$INSTDIR\\INFCONVC.EXE"'])):
        for line in lines:
            if line not in body:
                faults.append("DESKTOP %s must hold %s" % (label, line.split("\n")[0]))
    cleanup = text.partition("!macro RemoveDesktopStartMenu\n")[2].partition("!macroend")[0]
    expected = []
    for context in ("all", "current"):
        expected += ["SetShellVarContext " + context,
                     'Delete "' + STARTMENU + r'\RDC WinWDM Info.lnk"',
                     'Delete "' + STARTMENU + r'\RDC INF Converter.lnk"',
                     'RMDir "' + STARTMENU + '"']
    if nsis_lines(cleanup) != nsis_lines("\n".join(expected + ["ClearErrors"])):
        faults.append("DESKTOP must remove its shortcuts and the empty Start menu group in both contexts")
    return faults


def installer_review_source(scripts):
    """Check repair, shared registry guards, restart results and shortcut ownership."""
    desktop = scripts["desktop.nsi"]
    kmdf = scripts["setup_kmdf.nsh"]

    def part(source, marker):
        return source.partition(marker)[2].partition("FunctionEnd")[0]

    checks = (
        (part(kmdf, "Function KmdfReadInstalled\n"),
         ("${ElseIf} $RepairInstall == 1", 'ReadRegStr $KmdfOwnRecord', 'StrCpy $KmdfInstalled "own"'),
         "read the own-route journal during repair"),
        (desktop.partition("  write_uninstall_entry:")[2].partition("  flush_rollback:")[0],
         ("CreateShortcut", "IfErrors rollback", "Call Winmm95Commit", "Call MaintenanceFailed",
          "${IfNot} ${IsNT}", "Call RetireLegacyStartMenu"),
         "retire old shortcuts after successful fresh or repair placement"),
        (desktop.partition('Section "-WINWDM base"')[2].partition("  write_uninstall_entry:")[0],
         ("CreateShortcut", "Call MaintenanceFailed", "Call RetireLegacyStartMenu"),
         "retire old shortcuts after successful maintenance placement"),
        (part(desktop, "Function RetireOwnedShortcut\n"),
         ("CoCreateInstance", "$3->5(w R0", "$2->3(t .r4", "StrCmp $4 $R1 owned",
          "StrCmp $5 $6 0 release_file", 'Delete "$R0"'), "delete only old shortcuts with matching targets"),
        (part(desktop, "Function RetireLegacyStartMenu\n"),
         ('GetFullPathName /SHORT $R2 "$SMPROGRAMS"', "SetShellVarContext all",
          'GetFullPathName /SHORT $R3 "$SMPROGRAMS"', "StrCmp $R2 $R3 done",
          "Call RetireOwnedShortcut", "Call RetireOwnedShortcut", "SetShellVarContext current"),
         "keep the new shortcuts if common and current menus resolve to the same directory"),
    )
    faults = decimal_string_comparisons(scripts)
    for body, steps, message in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                faults.append("Installer review: " + message)
                break
    return faults


def desktop_init_refusals(source, levels, kmdf):
    """Check that each early exit 2 records its reason in both Setup modes."""
    faults = []
    for script, start, end, count, logger in (
        (source, "!macro LockKit prefix", "!macroend", 1, "${prefix}AppendSetupLog"),
        (levels, "Function DetectLevelSystem", "FunctionEnd", 1, "AppendSetupLog"),
        (levels, "Function InvalidLevels", "FunctionEnd", 1, "AppendSetupLog"),
        (source, "Function ReadMaintenance", "FunctionEnd", 2, "AppendSetupLog"),
        (source, "Function CheckNativeWdmChoice", "FunctionEnd", 1, "AppendSetupLog"),
        (kmdf, "Function InvalidKmdf", "FunctionEnd", 1, "AppendSetupLog"),
        (kmdf, "Function KmdfConfigure", "FunctionEnd", 3, "AppendSetupLog"),
        (source, "    log_retire_unsure:", "    log_retire_done:", 1, "un.AppendSetupLog"),
    ):
        body = script.replace("\r\n", "\n").partition(start + "\n")[2].partition(end)[0]
        body = body.replace("\\\n", "")
        lines = [line for line in nsis_lines(body) if not line[0].startswith(";")]
        exits = [i for i, line in enumerate(lines) if line == ("seterrorlevel", "2")]
        if len(exits) != count or any(
                i < 3 or len(lines[i - 3]) != 2 or lines[i - 3][0] != "push" or not lines[i - 3][1]
                or lines[i - 2] != ("call", logger)
                or lines[i - 1][0] != "messagebox"
                or lines[i + 1:i + 2] != [("abort",)]
                for i in exits):
            faults.append(start + " must log each early refusal before exit 2")
    return faults


def full_defaults_source(source):
    """Hold the WDM and KMDF defaults to the interactive fresh-install path."""
    init = source.partition("Function .onInit\n")[2].partition("FunctionEnd")[0]
    note = source.partition("Function NoteFullDefaults\n")[2].partition("FunctionEnd")[0]
    defaults = source.partition("Function ApplyFullDefaults\n")[2].partition("FunctionEnd")[0]
    choose = source.partition("!macro FullWdmLevel")[2].partition("!macroend")[0]
    checks = (
        (init, ("Call ReadLevelSwitches", "Call NoteFullDefaults", "Call ReadMaintenance",
                "Call KmdfConfigure", "Call ApplyFullDefaults", "Call ResolveLevels")),
        (note, ("${IfNot} ${Silent}", '$WdmRequested == ""', '$Approximate == ""',
                "StrCpy $FullDefaults 1")),
        (defaults, ("StrCmp $FullDefaults 1 0 full_done", "StrCmp $Maintenance 1 full_done",
                    'StrCmp $RepairInstall "" 0 full_done', "StrCmp $KmdfExplicit 1 full_done",
                    "StrCmp $KmdfRemoveRequested 1 full_done", "StrCmp $KmdfAccepted 1 full_done",
                    r'${DirState} "$WINDIR\WINWDM" $0', "StrCmp $0 1 full_done",
                    "StrCpy $FullDefaults 2", 't "${HOSTKEY}"', '$Wdm600Machine != "amd64"',
                    "!insertmacro WdmLevels FullWdmLevel", 'StrCpy $1 "1.20"',
                    "Call ValidateNativeWdmChoice", '$KmdfOwnArch == "x86-98"',
                    "!insertmacro SelectSection ${SecKmdf}")),
        (choose, ("$WdmStates 1 ${index}", '${If} $0 == "O"', '${OrIf} $0 == "A"',
                  'StrCpy $1 "${version}"', "StrCpy $2 $0")),
    )
    for body, steps in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                return ["Setup full defaults: missing or out of order " + step]
    return []


def desktop_page_source(source, levels):
    faults = []
    pages = re.findall(r"^(?:Page \S.*|!insertmacro MUI_PAGE_\w+.*)$", source, re.M)
    if pages != [
        "!insertmacro MUI_PAGE_WELCOME", "Page custom TargetPage TargetLeave",
        "Page custom KmdfRoutePage KmdfRouteLeave",
        '!insertmacro MUI_PAGE_LICENSE "../build/kmdf/WDF-LICENSE.RTF"',
        "!insertmacro MUI_PAGE_INSTFILES", "!insertmacro MUI_PAGE_FINISH",
    ]:
        faults.append("Setup must show welcome, WDM levels, KMDF route, licence, install and finish in order")
    if '!define MUI_WELCOMEPAGE_TEXT "Choose support for WDM drivers on this computer."' not in source:
        faults.append("Setup must use the approved welcome text")
    page = levels.partition("Function TargetPage\n")[2].partition("FunctionEnd")[0]
    leave = levels.partition("Function TargetLeave\n")[2].partition("FunctionEnd")[0]
    if not (re.search(r'SectionGetText \$\{SecKmdf\} \$0.*?\$\{NSD_CreateCheckbox\}[^\n]*'
                      r'"KMDF framework \(optional\)"\s+Pop \$KmdfBox', page, re.S)
            and "${NSD_GetState} $KmdfBox" in leave and "SecKmdf" in leave):
        faults.append("The WDM levels page must display and apply the KMDF checkbox")
    # The allowlist also catches old switches returning to the parser.
    switches = levels.partition("Function ReadLevelSwitches\n")[2].partition("FunctionEnd")[0]
    allowed = {"/WDM=", "/WDM120", "/KMDF=", "/KMDFDIR=", "/ACCEPTMSLICENSE",
               "/REMOVE-KMDF", "/WINMM95TEST", "/D=", "/S", "/NCRC"}
    if set(re.findall(r'"(/[A-Z][A-Z0-9=-]*)"', switches.upper())) != allowed:
        faults.append("Setup must accept only the WDM, KMDF and engine switches")
    init = source.partition("Function .onInit\n")[2].partition("FunctionEnd")[0]
    maintenance = source.partition("Function ReadMaintenance\n")[2].partition("FunctionEnd")[0]
    if not (re.search(r'!define ARP ".*\\Uninstall\\WdmKit"', source) and re.search(
            r'RegOpenKeyExA\([^\n]*"\$\{ARP\}Ndis620"[^\n]*\n\s+\$\{If\} \$2 == 0\s+'
            r'[^\n]*RegCloseKey[^\n]*\n\s+Goto refuse', maintenance)
            and maintenance.index("Ndis620") < maintenance.find("Call ReadInstallRecordState")
            and re.search(r'refuse:.*?Use its original uninstaller before running Setup again\.'
                          r'.*?SetErrorLevel 2\s+Abort', maintenance, re.S)
            and "Call ReadMaintenance" in init):
        faults.append("Setup must refuse a surviving WdmKitNdis620 record before checking the base kit")
    return faults


def approved_release_notes_source():
    """Check the approved v1.3 history heading and absence of draft wording markers."""
    notes = Path(SRC).parent / "docs/using/release-notes.md"
    text = notes.read_text(encoding="ascii")
    if re.search(r"Draft\s+wording", text, re.IGNORECASE):
        return ["release-notes.md: remove the draft marker from the approved release notes"]
    if "## Known limitations of the v1.3 kit (history)" not in text.splitlines():
        return ["release-notes.md: keep the approved v1.3 history heading"]
    return []


def wdm600_cng_source(source, helpers):
    """Check the edition gates, ownership record and fail-closed removal."""
    checks = (
        (source.partition('Section "-WINWDM base"')[2].partition("SectionEnd")[0],
         ('Call Wdm600CngPreflight\n    ${If} ${Errors}\n      SetErrorLevel 2\n      Abort',
          '"write DESKTOP.VER (pending)"', '!ifdef L95 | LNT4',
          '$Target == "6.00"', 'Call Wdm600CngPath', 'Call Wdm600CngApply',
          '${If} ${Errors}\n'
          '      Push "Setup could not $BaseOperation. Run Setup again to resume installation."\n'
          '      Call AppendSetupLog\n'
          '      MessageBox MB_OK|MB_ICONSTOP "Setup could not $BaseOperation. '
          'Run Setup again to resume installation." /SD IDOK\n'
          '      SetErrorLevel 2\n      Abort\n    ${EndIf}', '!endif',
          r'CopyFiles /SILENT "$INSTDIR\HOST\WDMHOST.SYS" "$SYSDIR\drivers"' + '\n        IfErrors rollback',
          '!insertmacro FlushSetupVolume "$SYSDIR" flush_rollback',
          'host register\' $0\n    IfErrors rollback',
          r'IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 rollback' + '\n'
          '    Call CheckInstalledHostImage\n    IfErrors 0 rollback',
          'StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system\'s DRIVERS folder."\n'
          '    Goto rollback',
          '"write WDMHOST WdmApproximate"',
          r'WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"' + '\n    IfErrors rollback',
          'WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "WdmMaxLevel"',
          '"write ARP InstallLocation"',
          'flush_rollback:\n    StrCpy $BaseOperation "$BaseOperation (system status $SetupFlushStatus)"\n'
          '  rollback:\n    Call RestoreWdm95Choice',
          'Call AppendSetupLog', 'win95_unregistered:',
          '${If} $Target == "6.00"\n      Call Wdm600CngPath\n      Call Wdm600CngRemove\n'
          '      IfErrors recovery_failed', '\n  failed:', r'Delete "$INSTDIR\${DESKTOP_RECEIPT}"')),
        (source, ('!ifdef L95 | LNT4\nSection "-WDM 6.00 CNG companion"',
                  '$Maintenance == 1',
                  '$Target == "6.00"', "Call Wdm600CngPath", "Call Wdm600CngApply",
                  "IfErrors 0 +2", "Call MaintenanceFailed", "SectionEnd\n!endif")),
        (source.partition('Section "-Native add-on result"')[2].partition("SectionEnd")[0],
         ("$Maintenance == 1", "Call SaveMaintenanceLevels", "!ifdef L95 | LNT4",
          '$Target != "6.00"', "Call Wdm600CngPath", "Call Wdm600CngRemove",
          "IfErrors 0 +2", "Call MaintenanceFailed")),
        (source.partition('Section "Uninstall"')[2].partition("SectionEnd")[0],
         ("!ifdef L95 | LNT4", "Call un.Wdm600CngPath", "Call un.Wdm600CngRemove",
          "IfErrors 0 cng_removed", "SetErrorLevel 2", "Abort", "cng_removed:",
          "!insertmacro RemoveKitRecords")),
        (helpers.partition("!macro Wdm600CngPath")[2].partition("!macroend")[0],
         ('StrCpy $Wdm600CngFolder "$INSTDIR"', '${If} ${IsNT}',
          'StrCpy $Wdm600CngFolder "$SYSDIR\\drivers"')),
        (helpers.partition("Function Wdm600CngPreflight\n")[2].partition("FunctionEnd")[0],
         ('StrCpy $R0 $R7\n  Call Wdm600CngIdentity',
          'failed:\n'
          '  StrCpy $R1 "Setup could not verify $R0 for the WDM 6.00 companion."',
          'Push $R1\n  Call AppendSetupLog\n  MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK',
          "SetErrors")),
        (source.partition("Function CheckInstallDestination\n")[2].partition("FunctionEnd")[0],
         ('Call ReadDesktopReceipt', 'Call CheckLegacySetup', 'StrCmp $0 1 recover',
          '!ifdef L95\n      Call OnlyLegacyCngStage\n      StrCmp $0 1 destination_ready\n!endif',
          'The WINWDM folder is already in use.', 'destination_ready:',
          'IfFileExists "$DESKTOP\\WINWDM Info.lnk"')),
        (source.partition("Function OnlyLegacyCngStage\n")[2].partition("FunctionEnd")[0],
         ('FindFirstFileA(t "$INSTDIR\\*", p r3) p .r1', 'StrCmp $1 -1 free',
          'StrCmp $2 "." advance', 'StrCmp $2 ".." advance',
          'StrCmp $2 "RDCCNG.NEW" leftover', 'StrCmp $2 "WINWDMB.386" 0 blocked', 'IntOp $2 $2 & 0x410',
          'StrCmp $2 0 0 blocked', 'StrCpy $0 1',
          "FindNextFileA(p r1, p r3) i .r2 ?e'\n    Pop $4\n    StrCmp $2 0 0 next\n"
          '    StrCmp $4 18 close ; ERROR_NO_MORE_FILES\n  blocked:\n    StrCpy $0 0',
          'FindClose(p r1)', 'System::Free $3')),
        (helpers.partition("Function Wdm600CngApply\n")[2].partition("FunctionEnd")[0],
         ("Call Wdm600CngPreflight", "Call Wdm600CngRead",
          "Call Wdm600CngRemoveScratch\n  IfErrors failed", "StrCmp $R5 I flush_installed",
          'StrCpy $R8 "$Wdm600CngFolder\\RDCCNG.TMP"',
          'Call Wdm600CngAbsent\n  StrCmp $R1 1 0 scratch_collision',
          '"Wdm600Cng" "T:RDCCNG.TMP:${WDM600_CNG_ID}"\n  IfErrors failed\n'
          '  Call Wdm600CngFlushRecord\n  IfErrors failed',
          'Call Wdm600CngPayload\n  IfErrors failed',
          'CopyFileA(t "$PLUGINSDIR\\WDM600-CNG.BIN", t R8, i 1)',
          "Wdm600CngFlushFile $R8", 'Rename "$R8" "$R7"', '"Wdm600Cng" "Q:', '"Wdm600Cng" "P:',
          'Rename "$R7" "$Wdm600CngFolder\\RDCCNG.SYS"', '"Wdm600Cng" "I:',
          "flush_installed:", "Call Wdm600CngFlushRecord", "IfErrors failed")),
        (helpers.partition("Function ${prefix}Wdm600CngRead\n")[2].partition("FunctionEnd")[0],
         ('StrCpy $R8 ""', 'StrCmpS $R5 T 0 identity',
          'StrCmpS $R0 "RDCCNG.TMP:" 0 old_scratch', 'StrCpy $R8 "RDCCNG.TMP"',
          'StrCmp $R0 "ns" 0 identity', "Call ${prefix}Wdm600CngScratchForm\n  IfErrors invalid",
          "Call ${prefix}Wdm600CngIdForm\n  StrCmp $R0 1 0 invalid")),
        (helpers.partition("Function ${prefix}Wdm600CngScratchForm\n")[2].partition("FunctionEnd")[0],
         ('IntCmp $1 6 invalid 0 invalid', 'Push "0123456789abcdef"',
          'StrCmp $2 1 0 invalid', 'StrCmp $1 2 invalid',
          'StrCmp $2 ".tmp:" 0 invalid', 'StrCpy $R8 $R6 $1')),
        (helpers.partition("Function ${prefix}Wdm600CngScratchMatches\n")[2].partition("FunctionEnd")[0],
         ('Call ${prefix}Wdm600CngHeldId', 'StrCmp $R1 $R6 matched',
          'StrCmp $0 "0:" matched', 'StrCmp $R6 "${WDM600_CNG_ID}" 0 mismatch',
          'Call ${prefix}Wdm600CngPayload\n  IfErrors mismatch',
          'Push $1\n  Call ${prefix}Wdm600CngHeldId\n  Pop $R1\n  StrCmp $R1 $R6 0 close',
          'ReadFile(p R2, *i .r2, i 4, *i .r4, p 0)',
          'StrCmp $0 0 close\n    StrCmp $4 0 end_of_scratch',
          'ReadFile(p r1, *i .r3, i r4, *i .r5, p 0)',
          'StrCmp $6 0 close\n    StrCmp $4 $5 0 close', 'IntCmp $2 $3 compare close close')),
        (helpers.partition("Function ${prefix}Wdm600CngRemoveScratch\n")[2].partition("FunctionEnd")[0],
         ('StrCmp $R8 "" done', 'StrCpy $R0 "$Wdm600CngFolder\\$R8"',
          'CreateFile(t R0, i r2, i 0, p 0, i 3, i 0, p 0)',
          'Call ${prefix}Wdm600CngScratchMatches', '${If} $R1 == 1\n    ${If} ${IsNT}',
          'NtSetInformationFile(p R2,', 'SetFilePointer(p R2, i 0, p 0, i 0) i .r2',
          '${If} $2 == 0', 'SetEndOfFile(p R2) i .R1',
          'CloseHandle(p R2)', 'StrCmp $R1 1 0 failed',
          '${IfNot} ${IsNT}', 'CreateFile(t R0, i 0x80000000, i 0, p 0, i 3, i 0, p 0)',
          'StrCmp $R2 -1 failed', 'GetFileSize(p R2, *i .r2) i .R1', 'IntOp $2 $2 | $R1',
          'CloseHandle(p R2) i .R1', 'StrCmp $R1 0 failed', 'StrCmp $2 0 0 failed',
          'DeleteFileA(t R0)', 'Call ${prefix}Wdm600CngAbsent',
          'Call ${prefix}AppendSetupLog\n    MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK\n    SetErrors')),
        (helpers.partition("Function ${prefix}Wdm600CngRemove\n")[2].partition("FunctionEnd")[0],
         ('Call ${prefix}Wdm600CngRead\n  IfErrors failed',
          'Call ${prefix}Wdm600CngRemoveScratch\n  IfErrors failed',
          '"Wdm600Cng" "R:', 'Rename "$Wdm600CngFolder\\RDCCNG.SYS" "$R7"',
          "Call ${prefix}Wdm600CngDeletePrivate", 'DeleteKitValue "${ARP}" "Wdm600Cng"')),
        (helpers, ('!insertmacro Wdm600CngFunctions "" "${WDM600_CNG_PAYLOAD}"',
                   '!insertmacro Wdm600CngFunctions "un." "${WDM600_CNG_PAYLOAD}"')),
    )
    if "GetTempFileName" in helpers.partition("!macro Wdm600CngPath")[2]:
        return ["WDM 6.00 CNG extraction must reserve its name before creating the scratch file"]
    for body, steps in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                return ["WDM 6.00 CNG placement or removal is missing " + step]
    return []


def wdm600_cng_payload(build, embedded):
    """Verify that DESKTOP carries the current CNG stand-in and identity."""
    path = os.path.join(build, "RDCCNG.SYS")
    with open(path, "rb") as f:
        payload = f.read()
    identity = "%d:%s" % (len(payload), hashlib.sha256(payload).hexdigest().upper())
    with open(os.path.join(build, "RDCCNG.ID"), encoding="ascii") as f:
        if f.read() != identity:
            raise ValueError("RDCCNG.ID does not match RDCCNG.SYS")
    if (not embedded or payload not in embedded[1:]
            or b"P:" + identity.encode("ascii") + b"\0" not in embedded[0]):
        raise ValueError("Setup lacks the current RDCCNG.SYS payload or identity")
    if embedded[1:].count(payload) != 1:
        raise ValueError("Setup contains more than one RDCCNG.SYS payload")


def wks600_input_problems(build, no_amd64=False):
    """Check the architecture and native subsystem of each production stub."""
    problems = []
    for name, (machine, magic) in WKS600_INPUTS.items():
        if no_amd64 and machine == 0x8664:
            continue
        path = os.path.join(build, name)
        try:
            with open(path, "rb") as file:
                image = file.read()
            if len(image) < 64 or image[:2] != b"MZ":
                raise ValueError("missing DOS header")
            offset = struct.unpack_from("<I", image, 60)[0]
            if offset < 64:
                raise ValueError("invalid PE header offset")
            pe = image[offset:]
            if len(pe) < 26 or pe[:4] != b"PE\0\0":
                raise ValueError("missing PE header")
            actual = struct.unpack_from("<H", pe, 4)[0]
            if actual != machine:
                raise ValueError(f"PE machine {actual:#06x}, expected {machine:#06x}")
            if struct.unpack_from("<H", pe, 24)[0] != magic:
                raise ValueError(f"expected optional header magic {magic:#06x}")
            size, flags = struct.unpack_from("<HH", pe, 20)
            if size < (112 if magic == 0x020b else 96) or size + 24 > len(pe):
                raise ValueError("incomplete PE optional header")
            subsystem = struct.unpack_from("<H", pe, 24 + 68)[0]
            if subsystem != 1 or not flags & 0x0002 or flags & 0x2000:
                raise ValueError("expected a native executable image")
            # This string is used only by the compiled-in port 0xE9 trace.
            if b"WKS600: DriverEntry level " in image:
                raise ValueError("WKS600 trace image")
        except FileNotFoundError:
            problems.append(f"{path}: missing WKS600 input")
        except (OSError, ValueError) as error:
            problems.append(f"{path}: {error}")
    return problems


def payload_table():
    def unique_rows(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"duplicate payload table entry {key}")
            result[key] = value
        return result

    sources = set()
    definitions = {}
    pending = [Path(HERE) / "desktop.nsi"]
    seen = set()
    while pending:
        path = pending.pop()
        if path in seen:
            continue
        seen.add(path)
        for line in path.read_text(encoding="ascii").splitlines():
            line = line.strip()
            if line.startswith(";"):
                continue
            include = re.match(r'^!include "([^"]+)"', line)
            if include and (path.parent / include[1]).is_file():
                pending.append(path.parent / include[1])
            if not line.startswith(("File ", "!define ", "!insertmacro ", "!include ")):
                continue
            for match in PATH.finditer(line):
                name = match[1]
                if "${dir}" in name:
                    for folder, ext in (("", "386"), ("NT3/", "SYS")):
                        sources.add(name.replace("${dir}/", folder)
                                    .replace("${extension}", ext).replace("${ext}", ext))
                else:
                    sources.add(name)
                    define = re.match(r'^!define (?:/file )?(\w+) ', line)
                    if define:
                        definitions.setdefault(name, set()).add(define[1])
                    elif line.startswith("!include "):
                        definitions.setdefault(name, set()).add(None)
            if line.startswith("File ") and not PATH.search(line):
                # The local include macros take their File source from a
                # named path or macro argument supplied by desktop.nsi.
                leaf = re.search(r'"(\$\{[^"]+})"$', line)
                if not leaf:
                    raise ValueError(f"{path.name}: unlisted File source: {line}")
    table = json.loads((Path(HERE) / "levels-payload.json").read_text(encoding="ascii"),
                       object_pairs_hook=unique_rows)
    missing, unused = sources - table.keys(), table.keys() - sources
    if missing or unused:
        raise ValueError(f"payload table missing {sorted(missing)}; unused rows {sorted(unused)}")
    for name, row in table.items():
        selected = row["levels"]
        if (not isinstance(selected, list)
                                    or len(selected) != len(set(selected))
                                    or set(selected) - set(KIT_LEVELS)):
            raise ValueError(f"{name}: invalid payload levels")
    return table, definitions


def payload_blocks(table, build, require_inputs=False):
    """Read each known File input and expand detector wildcards."""
    roots = {"build": build, "resources": os.path.join(SRC, "resources")}
    for source, row in table.items():
        prefix, root, leaf = source.split("/", 2)
        if prefix != ".." or root not in roots:
            raise ValueError(f"{source}: unknown installer payload root")
        matches = sorted(path for path in glob.glob(os.path.join(roots[root], leaf))
                         if os.path.isfile(path))
        if require_inputs and not matches:
            raise ValueError(f"{source}: no installer payload input")
        for match in matches:
            suffix = Path(match).suffix.upper()
            # These are read by the preprocessor or MUI, not File blocks.
            if suffix not in (".ID", ".SHA", ".NSH", ".ICO", ".BMP"):
                yield source, row["levels"], Path(match).read_bytes()


def kit_folder_source(source):
    guard = re.search(r"^\s*Function[ \t]+CheckKitFolder[ \t]*\n(.*?)^FunctionEnd\b",
                      source, re.M | re.S | re.I)
    init = source.partition("Function .onInit\n")[2].partition("FunctionEnd")[0]
    versions = ("0004", "0a04", "5a04", "0004", "0a03", "3203", "3303", "0005", "0105", "0205", "0205")
    if not guard:
        raise ValueError("desktop.nsi is missing its Windows version guard")
    guard = guard[1]
    comparisons = re.findall(r"\$\{(?:If|ElseIf|OrIf)\}\s+\$1\s+=\s+0x([0-9a-f]{4})", guard, re.I)
    if (tuple(value.lower() for value in comparisons) != versions
            or not re.search(r"Call CheckKitFolder.*?!insertmacro LockKit", init, re.S)):
        raise ValueError("desktop.nsi must compare Windows version numbers before opening the kit")
    if re.search(r"\$1\s+(?:==|!=)\s+0x", guard, re.I):
        raise ValueError("desktop.nsi must compare the raw Windows version numerically")
    routes = (
        r"IntOp \$0 \$0 & 0x80000000",
        r'StrCpy \$2 ""\s+StrCpy \$3 ""\s+\$\{If\} \$0 <> 0',
        r"\$\{If\}\s+\$1\s+=\s+0x0004\s+StrCpy \$2 95",
        r"0x0a04\s+\$\{OrIf\}\s+\$1\s+=\s+0x5a04\s+StrCpy \$2 98ME",
        r"\$\{ElseIf\}\s+\$1\s+=\s+0x0004\s+StrCpy \$2 NT4",
        r'0x3303\s+StrCpy \$3 "nt3-4"\s+\$\{ElseIf\}\s+\$1\s+=\s+0x0005\s+StrCpy \$2 NT5X86',
        r"0x0205\s+Push \$1\s+Call Wdm600NativeMachine\s+Pop \$1",
        r'\$\{If\} \$Wdm600Machine == "x86"\s+StrCpy \$2 NT5X86',
        r'\$\{AndIf\} \$Wdm600Machine == "amd64"\s+StrCpy \$2 NT5X64',
        r'StrCmp \$2 "\$\{KIT_FOLDER_LEVEL\}" accepted',
        r"SetErrorLevel 2\s+Abort\s+accepted:\s*$",
    )
    if not all(re.search(route, guard, re.I) for route in routes):
        raise ValueError("desktop.nsi has an incorrect Windows version route or refusal")


def payload_definition_used(log, source, name):
    if name is None:
        path = source.removeprefix("../")
        return re.search(r'^!include: "[^"\n]*' + re.escape(path) + '"',
                         log.replace("\\", "/"), re.M | re.I) is not None
    return re.search(r'^!define: "' + re.escape(name) + r'"="[^"\r\n]+', log, re.M) is not None


def check_date_save(log, label):
    first_file = re.search(FILE_LINE.pattern, log, re.M)
    commands = re.findall(r"^SetDateSave: (\w+)", log, re.M)
    if not first_file or commands != ["off"] or log.index("SetDateSave: off") > first_file.start():
        raise ValueError(f"{label}: SetDateSave must be off before packing files")


def check_level_variants(makensis, build, scratch, table, definitions, dummy):
    start = perf_counter()
    payloads = list(payload_blocks(table, build, require_inputs=True))
    for label, defines, script in BUILDS:
        baseline = set(blocks(Path(scratch) / f"SETUP-{label}.EXE")[1:])
        baseline_log = Path(scratch, f"{label}.log").read_text(encoding="latin-1")
        baseline_definitions = {(source, name) for source, names in definitions.items()
                                for name in names if payload_definition_used(baseline_log, source, name)}
        for level in KIT_LEVELS:
            output = Path(scratch) / f"SETUP-{label}-{level}.EXE"
            level_defines = (*defines, "-DKIT_FOLDER_LEVEL=" + level)
            code, log = compile(makensis, scratch, level_defines, script, output)
            Path(scratch, f"{label}-{level}.log").write_text(log, encoding="latin-1")
            if code:
                raise ValueError(f"{label}/{level}: makensis exit {code}\n{log[-3000:]}")
            prefix = log.partition('Function: ".onInit"')[2].partition("FunctionEnd")[0]
            guard = log.partition('Function: "CheckKitFolder"')[2].partition("FunctionEnd")[0]
            if (not re.search(r'Call "CheckKitFolder".*?CreateMutex', prefix, re.S)
                    or "SetErrorLevel: 2" not in guard or "Abort:" not in guard
                    or not re.search(r'StrCmp[^\n]*"' + level + r'"[^\n]*accepted', guard)):
                raise ValueError(f"{label}/{level}: missing early level guard or refusal")
            check_date_save(log, f"{label}/{level}")
            image = output.read_bytes()
            data = blocks(output, image)
            embedded = set(data[1:])
            expected = {content: name for name, selected, content in payloads
                        if level in selected and (label == "own" or content in baseline)}
            for content, name in expected.items():
                if content not in embedded:
                    raise ValueError(f"{label}/{level}: missing {name}")
            for name, _, content in payloads:
                if content in embedded and content not in expected:
                    raise ValueError(f"{label}/{level}: unexpected {name}")
            for source, names in definitions.items():
                selected = table[source]["levels"]
                for name in names:
                    wanted = (level in selected
                              and (label == "own" or (source, name) in baseline_definitions))
                    if payload_definition_used(log, source, name) != wanted:
                        raise ValueError(f"{label}/{level}: unexpected definition state for {source} ({name})")
            if level in ("95", "NT4"):
                wdm600_cng_payload(build, data)
            if dummy:
                code, _ = compile(makensis, scratch, level_defines, script, output)
                if code or output.read_bytes() != image:
                    raise ValueError(f"{label}/{level}: repeated compile differed (exit {code})")
            print(f"  {label}/{level}: {len(image)} bytes, level payloads and guard verified"
                  + (", byte-identical repeat" if dummy else ""))
    if dummy:
        output = Path(scratch) / "SETUP-x86-only.EXE"
        code, log = compile(makensis, scratch, ("-DKMDF_OWN_PAIR",
                                              "-DKIT_FOLDER_LEVEL=NT5X86", "-DKIT_NO_AMD64"),
                            "desktop.nsi", output)
        guard = log.partition('Function: "CheckKitFolder"')[2].partition("FunctionEnd")[0]
        if code or "This kit has no Setup for this Windows." not in guard or '"nt-x64"' in guard:
            raise ValueError(f"NT5X86 x86-only folder refusal: makensis exit {code}\n{log[-3000:]}")
    print(f"  level compiles and audits: {perf_counter() - start:.2f} seconds")
    return 0


def check_installer_constant_strings(installer):
    command = re.compile(r"^\s*(?:[\w.$-]+:[ \t]+)*([^\s;#]+)[ \t]+")
    # NSIS allows three quoting styles and uses dollar-backslash for escapes.
    argument = re.compile(r'''(["'\x60])((?:\$\\.|(?!\1).)*)\1|[;#].*|\S+''')
    constant = re.compile(r"\\\$\{[^{}\s]+\}")
    after_space = re.compile(r"\s" + constant.pattern)
    string_commands = {"strcpy", "messagebox", "abort", "push"}
    paths = sorted(path for path in installer.iterdir() if path.suffix in (".nsi", ".nsh"))
    for path in paths:
        line_number = 1
        for statement in re.split(r"(?<!\\)\n", path.read_text(encoding="ascii")):
            line = statement.replace("\\\n", "")
            instruction = command.match(line)
            if instruction:
                for token in argument.finditer(line, instruction.end()):
                    if token[2] is None and token[0].startswith((";", "#")):
                        break
                    value = token[0] if token[2] is None else token[2]
                    # A backslash attached to a path component can be a separator.
                    if (constant.fullmatch(value) or after_space.search(value)
                            or (instruction[1].lower() in string_commands and value.startswith(r"\${"))):
                        raise ValueError(f"{path.name}:{line_number}: "
                                         f"backslash before an NSIS constant in {instruction[1]}")
            line_number += statement.count("\n") + 1


def check(makensis, build, scratch, dummy=False):
    """Compile and audit the desktop installers in the scratch directory."""
    try:
        check_installer_constant_strings(Path(HERE))
        kit_folder_source(Path(HERE, "desktop.nsi").read_text(encoding="ascii"))
        table, definitions = payload_table()
        result = check_variants(makensis, build, scratch)
        if result:
            return result
        return check_level_variants(makensis, build, scratch, table, definitions, dummy)
    except (OSError, ValueError) as error:
        fail(str(error))
WKS600_FUNCTIONS = {"Wdm600PayloadX86": "W600S", "Wdm600PayloadAmd64": "W600SX64"}
WKS600_STUBS = ("WKS600L.SYS", "WKS600U.SYS")


def wks600_staging_source(desktop, kmdf):
    """Keep extraction out of the current folder and return File errors to Setup."""
    problems = []
    own = re.search(r"^Function KmdfInstallOwn\s*\n(.*?)^FunctionEnd\b", kmdf, re.M | re.S)
    if not own:
        problems.append("KmdfInstallOwn is missing")
    elif any(re.search(r"^SetOutPath\b|\bSetCurrentDirectory(?:A|W)?\b|\$OUTDIR\b",
                       line, re.I)
             for line in map(str.strip, own[1].splitlines())
             if not line.startswith((";", "#"))):
        problems.append("KmdfInstallOwn must leave the current folder alone")
    for scope, folder in WKS600_FUNCTIONS.items():
        body = re.search(rf"^Function {scope}\s*\n(.*?)^FunctionEnd\b", desktop, re.M | re.S)
        lines = [] if not body else [line for line in map(str.strip, body[1].splitlines())
                                     if line and not line.startswith((";", "#"))]
        level = "LNT5X86" if folder == "W600S" else "LNT5X64"
        expected = [f"!ifdef {level}", "ClearErrors"]
        for stub in WKS600_STUBS:
            expected += [f'File "/oname=$Wdm600Stage\\{stub}" "../build/{folder}/{stub}"',
                         "IfErrors failed"]
        # IfErrors clears the flag. Each File failure must jump to SetErrors,
        # and successful extraction must return before reaching that label.
        if lines != expected + ["Return", "failed:", "SetErrors", "!else", "SetErrors", "!endif"]:
            problems.append(f"{scope} must start with ClearErrors, extract both stubs by full path, "
                            "and return File errors")
    return problems


def wks600_stage_directory_source(desktop):
    """Preserve stage folder errors for the install and repair callers."""
    body = re.search(r"^Function Wdm600StageDirectory\s*\n(.*?)^FunctionEnd\b",
                     desktop, re.M | re.S)
    lines = [] if not body else [line for line in map(str.strip, body[1].splitlines())
                                 if line and not line.startswith((";", "#"))]
    # IfErrors clears the flag, so the failure branch must set it again.
    expected = [
        "ClearErrors",
        r'CreateDirectory "$INSTDIR\HOST"',
        "IfErrors failed",
        r'GetTempFileName $Wdm600Stage "$INSTDIR\HOST"',
        "IfErrors failed",
        'Delete "$Wdm600Stage"',
        "IfErrors failed",
        'SetOutPath "$Wdm600Stage"',
        "Return",
        "failed:",
        "SetErrors",
    ]
    if lines != expected:
        return ["Wdm600StageDirectory must return stage folder errors"]
    return []


def wks600_uninstall_source(desktop):
    """Keep WDM 6.00 installed if KMDF removal stops the uninstall."""
    desktop = desktop.replace("\r\n", "\n")
    section = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', desktop, re.M | re.S)
    if not section:
        return ["no Uninstall section in the source"]
    body = section[1]
    # Windows 2000 publishes from its separate supplement cleanup path.
    win2000 = re.search(r'^  \$\{If\} \$\{IsWin2000\}\n.*?^  \$\{EndIf\}$', body, re.M | re.S)
    if win2000:
        cleanup = re.search(r'^    wdm120_scan_done:\n    StrCpy \$Wdm600Level 0\n'
                            r'(    Call un\.WdmNtPublish)\n    IfErrors wdm120_delete_kept\n',
                            win2000[0], re.M)
        if cleanup:
            start = win2000.start() + cleanup.start(1)
            end = win2000.start() + cleanup.end(1)
            body = body[:start] + body[end:]

    code = "\n".join(line for line in map(str.strip, body.splitlines())
                     if line and not line.startswith((";", "#")))
    checked = re.search(r'^Call un\.KmdfRemove\n'
                        r'\$\{If\} \$KmdfResult != ""\n'
                        r'\$\{If\} \$KmdfResult != "\$\{KMDF_RESTART\}"\n'
                        r'Abort .+\n\$\{EndIf\}\n'
                        r'MessageBox .+\nSetErrorLevel 2\nAbort "\$\{KMDF_UNINSTALL_RESTART\}"\n'
                        r'\$\{EndIf\}\n\$\{EndIf\}$', code, re.M)
    for call in ("Wdm600Remove", "WdmNtPublish"):
        calls = list(re.finditer(rf'^Call[ \t]+un\.{call}(?=[ \t;#]|$)', code, re.M | re.I))
        if not checked or not calls or calls[0].start() < checked.end():
            return ["Uninstall must check KMDF removal before removing the WDM 6.00 templates or level"]
    return []


def wks600_payload_source(source, destination, scope, outpath, script, build):
    """Map the compiler's File entry to the input for its extraction function."""
    parts = source.replace("\\", "/").upper().split("/")
    leaf = parts[-1]
    if leaf not in WKS600_STUBS and destination.replace("\\", "/").split("/")[-1].upper() not in WKS600_STUBS:
        return None
    if script != "desktop.nsi":
        raise ValueError("unexpected installer packs " + source)
    folder = WKS600_FUNCTIONS.get(scope)
    if folder is None or outpath:
        raise ValueError(f"{source}: unexpected WKS600 extraction scope or path: {scope} {outpath}")
    name = f"{folder}/{leaf}"
    if destination != f"$Wdm600Stage\\{leaf}" or name not in WKS600_INPUTS:
        raise ValueError(f"{source}: unexpected WKS600 destination {destination}")
    # Windows makensis may log only the basename.
    if len(parts) > 1 and "/".join(parts[-2:]) != name:
        raise ValueError(f"{source}: wrong WKS600 input folder for {scope}")
    return os.path.join(build, name)


def wks600_payloads(log, script, build):
    """Require four installer payloads exactly once and forbid uninstaller copies."""
    found, problems = set(), []
    for source, destination, _, _, scope, path in installer_files(log, True, True):
        try:
            exact = wks600_payload_source(source, destination, scope, path, script, build)
        except ValueError as error:
            problems.append(str(error))
            continue
        if exact in found:
            problems.append(f"{exact}: WKS600 payload packed more than once")
        if exact is not None:
            found.add(exact)
    if script == "desktop.nsi":
        for name in sorted(WKS600_INPUTS):
            if os.path.join(build, name) not in found:
                problems.append("missing WKS600 payload " + name)
    return problems


def kmdf98_source(desktop, kmdf, kmdf98):
    """Design record 0146, sections 3 to 5, held in the scripts' text."""
    faults = []

    def body(text, name):
        match = re.search(r"^Function " + re.escape(name) + r"\n(.*?)^FunctionEnd", text, re.M | re.S)
        if not match:
            faults.append("missing function " + name)
            return ""
        return match.group(1)

    def ordered(text, label, *marks):
        at = -1
        for mark in marks:
            found = text.find(mark, at + 1)
            if found < 0:
                faults.append("%s: %r missing or out of order" % (label, mark))
                return
            at = found

    # Windows 9x: both hives are flushed and this run's registrations read
    # back before success or a restart request; failed installs and the
    # uninstaller flush too.
    flush = re.search(r"^Function \$\{prefix\}FlushRegistry9x\n(.*?)^FunctionEnd", desktop, re.M | re.S)
    if not flush:
        faults.append("missing function ${prefix}FlushRegistry9x")
    else:
        ordered(flush.group(1), "FlushRegistry9x", '${IsNT}', 'FlushSetupKey "System"',
                'FlushSetupKey "Software"', "software_bad:", "Pop $3")
    ordered(body(desktop, "CheckRegistry9x"), "CheckRegistry9x", "Call FlushRegistry9x",
            '"${VXD}" "StaticVxD"', '"${W120VXD}" "StaticVxD"')
    durable = re.search(r'^Section "-Registry durability"\n(.*?)^SectionEnd', desktop, re.M | re.S)
    if not durable:
        faults.append('missing section "-Registry durability"')
    else:
        ordered(durable.group(1), "Registry durability", "Call CheckRegistry9x",
                "SetRebootFlag false", "SetErrorLevel 2", "Abort")
        later = desktop[durable.end():].split('Section "Uninstall"', 1)[0]
        if re.search(r"^Section\b", later, re.M):
            faults.append('No install section may follow "-Registry durability"')
    for name in (".onInstFailed", "un.onUninstFailed"):
        if "!insertmacro FlushRegistryQuietly" not in body(desktop, name):
            faults.append(name + " must flush the registry")
    uninstall = desktop.split('Section "Uninstall"', 1)[-1].split("SectionEnd", 1)[0]
    ordered(uninstall, "Uninstall durability", 'DeleteRegKey HKLM "${ARP}"',
            "Call un.FlushRegistry9x", "SetRebootFlag false", "Abort",
            'Delete /REBOOTOK "$INSTDIR\\UNINST.EXE"')
    records = desktop.split("!macro RemoveKitRecords\n", 1)[-1].split("!macroend", 1)[0]
    ordered(records, "RemoveKitRecords", 'DeleteRegValue HKLM "${ARP}" "KmdfRegistrationMissing"',
            'DeleteRegKey /ifempty HKLM "${ARP}"')
    install = body(kmdf98, "Kmdf98Install")
    ordered(install, "Kmdf98Install", "Call Kmdf98Check", '"Kmdf98Setup" "pending"',
            'Kmdf98Stage "${KMDF98_LOADER}" WDFLDR',
            'Kmdf98Stage "${KMDF98_LIBRARY}" WDF01000',
            "Kmdf98Place WDFLDR", "Kmdf98Place WDF01000", '"WdfLdrSize"',
            '"ActiveBuild" "${KMDF98_BUILD}"', '"Route" "own"', '"Kmdf98Setup" "installed"')
    # Flush after recording the install, then read back the selection.
    ordered(install, "Kmdf98Install durability", '"Route" "own"', '"Kmdf98Setup" "installed"',
            '!insertmacro Kmdf98Flush "${KMDF98_CONTROL}"',
            "Call Kmdf98ValuesOk", "SetRebootFlag true")
    values = kmdf98.partition("!macro Kmdf98Values action\n")[2].partition("\n!macroend")[0]
    ordered(values, "Kmdf98Values", '${action} Str', '${action} Sha', '"Route" "own"')
    if install.count("!insertmacro Kmdf98Flush") < 5:
        faults.append("Kmdf98Install must flush the kit, service, mapping, build and control keys")
    tail = install[install.find("!insertmacro Kmdf98Flush"):install.find("SetRebootFlag true")]
    if re.search(r"\bWriteReg|RegCreateKey", tail):
        faults.append("Kmdf98Install must not write the registry after the flush")
    for read in ("Kmdf98FlushKey", "RegFlushKey", "Kmdf98ReadStr", "Kmdf98ReadDword", "Kmdf98ReadSha"):
        if read not in kmdf98:
            faults.append("setup_kmdf98.nsh lacks " + read)
    sha = body(kmdf98, "Kmdf98ReadSha")
    ordered(sha, "Kmdf98ReadSha byte check", "StrCpy $5 -1", "StrCpy $6 -1",
            "RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, m r1, i 0, i 0x20019, *i .r8) i .r0'\n"
            "  StrCmp $0 0 0 bad",
            "RegQueryValueExA(i r8, m r2, i 0, *i .r5, i r4, *i 32 r6) i .r0'",
            "RegCloseKey(i r8)'\n  StrCmp $0 0 0 bad",
            "StrCmp $5 3 0 bad", "StrCmp $6 32 0 bad",
            "StrCmp $7 $9 0 bytes_differ", "IntCmp $8 32 byte_match byte_next bytes_differ",
            "byte_match:\n  StrCpy $0 1\n  Goto done",
            'bytes_differ:\n  Push "KMDF: digest $2 not confirmed (bytes differ)"\n  Goto log_failure',
            'bad:\n  Push "KMDF: digest $2 not confirmed (API error $0, type $5, size $6)"\n'
            '  log_failure:\n  Call AppendSetupLog\n  StrCpy $0 0\n  done:')
    back = kmdf98.partition("!macro Kmdf98Back kind key name want\n")[2].partition("\n!macroend")[0]
    ordered(back, "Kmdf98Back", 'Call Kmdf98Read${kind}\n  StrCmp $0 1 +3',
            '"${name} did not read back from ${key}"', 'Goto failed')
    for name in ("Kmdf98Place", "Kmdf98Made"):
        macro = re.search(r"^!macro " + name + r" .*?^!macroend", kmdf98, re.M | re.S)
        if not macro:
            faults.append("missing macro " + name)
    made = re.search(r"^!macro Kmdf98Made .*?^!macroend", kmdf98, re.M | re.S)
    if made and "WriteRegDWORD" not in made.group():
        faults.append("Kmdf98Made must record the ownership bit before the key is made")
    ordered(install, "Kmdf98Install ownership", "Kmdf98Made ${KMDF98_MADE_SERVICE}", "RegCreateKeyA")
    remove = re.search(r"^Function \$\{prefix\}Kmdf98Remove\n(.*?)^FunctionEnd", kmdf98, re.M | re.S)
    if not remove:
        faults.append("missing function ${prefix}Kmdf98Remove")
    else:
        text = remove.group(1)
        ordered(text, "Kmdf98Remove", '"Route"', '"ActiveBuild"', "Builds\\$3",
                "IfFileExists", '"Kmdf98Setup"',
                'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "KmdfRegistrationMissing"')
        if "/REBOOTOK" in text:
            faults.append("Kmdf98Remove must leave nothing to a restart")
    if re.search(r"Call (?:\$\{prefix\})?KmdfStage|KmdfHelper", kmdf98):
        faults.append("setup_kmdf98.nsh must never stage or run WKWDFX")
    # The NT folder-identity check cannot run on the 98 family (error 87).
    ordered(body(kmdf, "KmdfCheckDestination"), "KmdfCheckDestination", '$KmdfOwnArch == "x86-98"',
            "Return", "CreateFile")
    ordered(body(kmdf, "KmdfInstall"), "KmdfInstall", '$KmdfOwnArch == "x86-98"', "Call Kmdf98Install",
            "Call KmdfInstallOwn")
    removal = re.search(r"^Function \$\{prefix\}KmdfRemove\n(.*?)^FunctionEnd", kmdf, re.M | re.S)
    if not removal:
        faults.append("missing function ${prefix}KmdfRemove")
    else:
        ordered(removal.group(1), "KmdfRemove", '"Kmdf98Setup"', "Call ${prefix}Kmdf98Remove",
                "Call ${prefix}KmdfStage")
    # After every removal refusal (a refused maintenance changes nothing),
    # before any supplement or level change.
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance", '"Kmdf98Setup"', "Call KmdfRemove",
            "Call Wdm600Remove", "Call Wdm120Remove")
    uninstall = desktop[desktop.find('Section "Uninstall"'):]
    ordered(uninstall, "uninstaller", '"Kmdf98Setup"', "$Kmdf98Record != \"\"", "Call un.KmdfRemove",
            "Call un.Remove98Supplement")
    ordered(desktop, "payload", "!define KMDF_OWN_98", '!include "../build/KMDF98/KMDF98.NSH"',
            '!include "setup_kmdf.nsh"', '!include "setup_kmdf98.nsh"')
    return faults


def upgrade_source(scripts):
    """Check the Explorer upgrade's ownership and publication order."""
    desktop = scripts["desktop.nsi"]
    upgrade = scripts["setup_upgrade.nsh"]
    win95 = scripts["setup_upgrade95.nsh"]
    kmdf = scripts["setup_kmdf.nsh"]

    def function(text, name):
        return text.partition("Function " + name + "\n")[2].partition("FunctionEnd")[0]

    base = desktop.partition('Section "-WINWDM base"')[2].partition("SectionEnd")[0]
    version = desktop.partition('Section "-Publish kit version"')[2].partition("SectionEnd")[0]
    maintenance = function(desktop, "ReadMaintenance")
    nt4_message = r"RDC WinWDM was installed with nt3-4\SETUP.EXE. Run that program to upgrade it. Nothing was changed."
    checks = (
        ("recognize 1.5 by the uninstall record", maintenance, (
            'Ndis620', '!insertmacro KitReadValue Str $0 "${ARP}" "UninstallString" refuse',
            '!insertmacro KitReadValue Str $1 "${ARP}" "InstallLocation" refuse',
            "StrCmpS $0 '$\\\"$1\\UNINST.EXE$\\\"' 0 refuse",
            'StrCmpS $0 "${KIT_DISPLAY_NAME}" 0 refuse',
            'StrCmpS $0 "${KIT_VERSION}" current_version', 'StrCmpS $0 "1.5" 0 versionless',
            r'StrCmp $1 "$WINDIR\WINWDM" 0 refuse', 'StrCpy $UpgradeFrom "1.5"\n  Goto current_version',
            'current_version:', 'Call ReadDesktopReceipt', r'StrCmpS $R1 "pending$\r$\n" repair',
            'StrCmp $UpgradeFrom "" 0 owned', r'IfFileExists "$1\UNINST.EXE" owned',
            'repair:', 'StrCpy $RepairInstall 1')),
        ("redirect the NT 4.0 wizard installation", maintenance, (
            r'IfFileExists "$WINDIR\WINWDM\KIT.ID" wizard', 'wizard:', 'Push "' + nt4_message + '"',
            'Call AppendSetupLog', 'MessageBox MB_OK|MB_ICONSTOP "' + nt4_message + '" /SD IDOK',
            'SetErrorLevel 2', 'Abort')),
        ("normalize a 1.5 receipt and retain its last W line", function(desktop, "ReadDesktopReceipt"), (
            r'StrCmpS $R0 "${KIT_VERSION}$\r$\n" receipt_version',
            r'StrCmpS $R0 "1.5$\r$\n" 0 invalid',
            'StrCpy $ReceiptVersion $R0 -2', r'StrCpy $R0 "${KIT_VERSION}$\r$\n"',
            'StrCpy $ReceiptWdmMax $R4')),
        ("run preflight, put a 98 supplement back, then publish the uninstaller before changing the payload", base, (
            'Call PreflightUpgrade', 'Call Recover98Supplement', 'Call UpgradeUninstaller',
            'IfErrors maintenance_failed', 'Call Upgrade95Vxd', 'Call RefreshDesktopTools')),
        ("check running programs, free space and both queues before writing", upgrade, (
            'Function PreflightUpgrade', r'UpgradeCheckWritable "$INSTDIR\INFCONV.EXE"',
            r'UpgradeCheckWritable "$INSTDIR\INFCONVC.EXE"',
            r'UpgradeCheckWritable "$INSTDIR\HOSTCTL.EXE"',
            r'UpgradeCheckWritable "$INSTDIR\HOST\HOSTCTL.EXE"',
            'Call UpgradeCheckSpace', 'Call UpgradeCheckRenameQueue',
            'GetPrivateProfileSectionA', 'WININIT.INI', 'PendingFileRenameOperations')),
        ("verify the staged bytes after flushing", function(upgrade, "UpgradeStageFile"), (
            'Call SameFiles', 'Delete "$UpgradeStage"', 'CopyFileA(',
            'FlushSetupPath "$UpgradeStage" failed', 'Call SameFiles', 'IfErrors failed')),
        ("retry the NT move and restore a held 9x file on failure", function(upgrade, "UpgradePublishFile"), (
            'Call SameFiles', 'MoveFileExA(', 'i 9)', 'StrCmp $1 87 retry_move',
            'StrCmp $1 50 retry_move', 'StrCmp $1 120 0 failed', 'MoveFileExA(', 'i 1)',
            'FlushSetupPath "$UpgradeLive"', 'FlushSetupVolume "$UpgradeLive"',
            'Rename "$UpgradeLive" "$UpgradeHeld"', 'Rename "$UpgradeStage" "$UpgradeLive"',
            'IfErrors restore', 'Delete "$UpgradeHeld"', 'Rename "$UpgradeHeld" "$UpgradeLive"')),
        ("write the final receipt before the version and only after success", version, (
            '${If} $UpgradeFrom == ""', '${AndIf} $AdoptLegacyKit != 1', 'Goto version_done',
            '$SetupComponentFailed == 1', 'SetErrorLevel 2', 'Call AppendSetupLog', '${Else}',
            'Call CheckRegistry9x', 'StrCmp $RegistryFlushBad "" 0 version_failed',
            'Call PublishDesktopReceipt', 'IfErrors version_failed',
            'WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"',
            'FlushSetupKey "${ARP}" version_not_stored', 'version_not_stored:',
            'WriteRegStr HKLM "${ARP}" "DisplayVersion" "$UpgradeFrom"', 'Call MaintenanceFailed')),
        ("verify registry durability after version publication", desktop, (
            'Section "-Native add-on result"', 'Section "-Publish kit version"',
            'Section "-Registry durability"', 'Call CheckRegistry9x')),
        ("switch only after verifying the inactive Windows 95 slot", win95, (
            'Call CheckUpgrade95Registration', 'Upgrade95Compare W100', 'Upgrade95Compare W120',
            'UPGRADE95_SIZE_15', 'StrCpy $5 W100', 'StrCpy $5 W120', 'recorded_level:',
            'StrCpy $UpgradeStage $UpgradeLive', 'Delete "$UpgradeLive"', 'Call UpgradeStageFile',
            'WriteRegStr ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" "StaticVxD" "$UpgradeLive"',
            'FlushSetupKey "${UPGRADE95_KEY}" failed', 'SetRebootFlag true',
            'switched:', '${If} $UpgradeFrom != ""', 'SetRebootFlag true')),
        ("remove both Windows 95 slots and the stages", desktop.partition('Section "Uninstall"')[2], (
            r'StrCmp $0 "$INSTDIR\WINWDM.386" un_vxd_delete',
            r'StrCmp $0 "$INSTDIR\WINWDMB.386" 0 keep_vxd',
            'DeleteKitValue "${VXD}" "StaticVxD"',
            r'Delete /REBOOTOK "$INSTDIR\WINWDM.386"', r'Delete /REBOOTOK "$INSTDIR\WINWDMB.386"',
            'RemoveUpgradeStages "/REBOOTOK"')),
    )
    faults = []
    for requirement, body, steps in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                faults.append("Explorer upgrade must " + requirement)
                break

    writers = [name for name, text in scripts.items()
               for line in nsis_lines(text) if line[0] == "writeuninstaller"]
    writer = function(upgrade, "UpgradeUninstaller")
    callers = (base, function(desktop, "RefreshWdmSetupTools"),
               function(kmdf, "KmdfInstallOwn"), function(kmdf, "KmdfInstall"))
    if (writers != ["setup_upgrade.nsh"] or
            'WriteUninstaller "$UpgradeWitness"\n  IfErrors done\n  Call UpgradeKitFile' not in writer or
            not all("Call UpgradeUninstaller" in caller for caller in callers)):
        faults.append("Explorer upgrade must use one staged uninstaller writer")
    # A first installation writes its version in the base section, which an
    # upgrade must pass over.
    first = ('  ${If} $UpgradeFrom == ""\n    StrCpy $BaseOperation "write ARP DisplayVersion"\n'
             '    WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"\n    IfErrors rollback\n  ${EndIf}\n')
    back = '      WriteRegStr HKLM "${ARP}" "DisplayVersion" "$UpgradeFrom"\n'
    durable = desktop.partition('Section "-Registry durability"')[2].partition("SectionEnd")[0]
    if back not in durable:
        faults.append("Explorer upgrade must put the old version back when the registry is not stored")
    if first not in base or re.search(r'(?mi)^\s*WriteRegStr[^\n]*"DisplayVersion"',
                                      desktop.replace(version, "", 1).replace(first, "", 1)
                                      .replace(durable, "", 1)):
        faults.append("Explorer upgrade must have one final DisplayVersion write")
    return faults


def check_variants(makensis, build, scratch):
    prepare(scratch, build)
    index = inputs([build, os.path.join(SRC, "resources")])
    faults = 0
    with open(os.path.join(HERE, "desktop.nsi"), encoding="ascii") as f:
        source = f.read()
    scripts = installer_scripts()
    levels = scripts["setup_levels.nsh"]
    kmdf = scripts["setup_kmdf.nsh"]
    for fault in (system_pointer_faults(HERE) + desktop_page_source(source, levels)
                  + display_name_source(source) + approximate_source(source)
                  + wdm9x_source(source, levels) + supplement2000_source(source)
                  + desktop_init_refusals(source, levels, kmdf)
                  + wks600_staging_source(source, kmdf)
                  + wks600_stage_directory_source(source) + wks600_uninstall_source(source)
                  + kmdf98_source(source, kmdf, scripts["setup_kmdf98.nsh"])
                  + converter_source(source) + no_desktop_shortcuts(scripts) + upgrade_source(scripts)
                  + installer_review_source(scripts) + full_defaults_source(source)
                  + approved_release_notes_source()
                  + wdm600_cng_source(source, scripts["setup_wks600.nsh"])):
        print("  FAIL " + fault)
        faults += 1
    for label, defines, script in BUILDS:
        out = os.path.join(scratch, "SETUP-%s.EXE" % label)
        flags = "".join(" " + d for d in defines)
        exit_code, log = compile(makensis, scratch, defines, script, out)
        if exit_code == 0:
            check_date_save(log, label)
        with open(os.path.join(scratch, label + ".log"), "wb") as f:
            f.write(log.encode("latin-1"))
        print("%s: makensis -V4%s installer/%s exit %d" % (label, flags, script, exit_code))
        if exit_code:
            print(log[-2000:])
            faults += 1
            continue
        if "Using zlib compression." not in log:
            print("  not zlib: this check reads zlib blocks only")
            faults += 1
            continue
        if "Using bzip2" in log or "Using lzma" in log:
            print("  not zlib: this check reads zlib blocks only")
            faults += 1
            continue
        hashes = {}
        if not os.path.isfile(out):
            print("  no SETUP.EXE at %s" % out)
            faults += 1
            continue
        saved = out
        lines = []
        for m in re.finditer(r"^Install: (.*)$", log, re.MULTILINE):
            lines.append(m.group(1))
        print("  SETUP.EXE %d bytes; %s" % (os.path.getsize(saved),
                                            " ".join(lines) or "no summary"))
        # NSIS 3.x logs a stored file as "N bytes" and a compressed one as
        # "N/M bytes"; either way the uncompressed size is the last number,
        # which a stored file's line names once.
        logged = installer_files(log, True)
        files = [(src, oname, int(compressed), int(usize or compressed), scope, path)
                 for src, oname, compressed, usize, scope, path in logged
                 if not oname.startswith("$PLUGINSDIR\\")
                 or oname in {r"$PLUGINSDIR\WDM600-CNG.BIN",
                              r"$PLUGINSDIR\HOSTCTL.EXE", r"$PLUGINSDIR\INFCONV.EXE",
                              r"$PLUGINSDIR\INFCONVC.EXE", r"$PLUGINSDIR\INFO.EXE",
                              r"$PLUGINSDIR\W100.386", r"$PLUGINSDIR\W105.386",
                              r"$PLUGINSDIR\W110.386", r"$PLUGINSDIR\W120.386"}]
        data = blocks(saved)
        if not data:
            print("  FAIL no installer header block")
            faults += 1
            continue
        if not files:
            print("  no File commands in the compile log")
            faults += 1
            continue
        try:
            wdm600_cng_payload(build, data)
        except (OSError, ValueError) as error:
            print("  FAIL " + str(error))
            faults += 1
        for fault in (approximate_option(log, data[0]) + maximum_level_options(log)
                      + wks600_payloads(log, script, build)):
            print("  FAIL " + fault)
            faults += 1
        # The first File line's block: the first one that holds its built file.
        start = None
        first_name, first_size = os.path.basename(files[0][0]).lower(), int(files[0][3])
        for i, block in enumerate(data):
            if len(block) != first_size:
                continue
            h = hashlib.sha256(block).hexdigest()
            for path in index.get((first_name, first_size), []):
                if hashes.setdefault(path, digest(path)) == h:
                    start = i
                    break
            if start is not None:
                break
        if start is None:
            print("  no data block holds %s: the installer packs nothing this build made"
                  % files[0][0])
            faults += 1
            continue
        print("  %d %s before the first File block" % (start, "block" if start == 1 else "blocks"))
        at = start
        matched = 0
        packed = {}
        for source_path, oname, compressed, usize, scope, path in files:
            src, usize = os.path.basename(source_path), int(usize)
            name = oname or src
            key = (src.lower(), usize)
            try:
                exact = wks600_payload_source(source_path, oname, scope, path, script, build)
            except ValueError:
                exact = None  # Already reported by wks600_payloads.
            if exact is not None:
                # Identical basenames in the two architecture folders are distinct inputs.
                key = (exact, usize)
            if int(compressed) == 0:
                # NSIS keeps one copy of a file packed twice; the second line
                # names the first one's data.
                if key not in packed:
                    # NSIS stores identical bytes once, also across names
                    # (two detector images with the same content): accept
                    # a built file for this name whose bytes were packed
                    # earlier under another name of the same size.
                    candidates = [exact] if exact is not None else index.get(key, [])
                    earlier = set().union(*(v for k, v in packed.items() if k[1] == usize))
                    if any(os.path.isfile(path) and hashes.setdefault(path, digest(path)) in earlier
                           for path in candidates):
                        print("  %-24s -> %-12s %8d  same data as an earlier file" % (src, name, usize))
                        matched += 1
                    else:
                        print("  FAIL %s: no earlier copy packed" % src)
                        faults += 1
                # The log gives no block offset to resolve different hashes
                # for the same basename and size.
                elif exact is not None and (not os.path.isfile(exact)
                                            or packed[key] != {digest(exact)}):
                    print("  FAIL %s -> %s: duplicate data is not a built file for this name"
                          % (src, name))
                    faults += 1
                else:
                    print("  %-24s -> %-12s %8d  same data as the first copy" % (src, name, usize))
                    matched += 1
                continue
            if at >= len(data):
                print("  FAIL %s: no data block left" % src)
                faults += 1
                continue
            block = data[at]
            at += 1
            if len(block) != usize:
                print("  FAIL %-24s %8d bytes, block holds %d" % (src, usize, len(block)))
                faults += 1
                continue
            h = hashlib.sha256(block).hexdigest()
            hit = None
            candidates = index.get(key, [])
            if exact is not None:
                candidates = [exact] if os.path.isfile(exact) else []
            for path in candidates:
                if hashes.setdefault(path, digest(path)) == h:
                    hit = path
                    break
            if hit is None:
                print("  FAIL %-24s %8d bytes %s: not a built file" % (src, usize, h[:16]))
                faults += 1
                continue
            packed.setdefault(key, set()).add(h)
            matched += 1
            print("  %-24s -> %-12s %8d  %s" % (src, name, usize, h))
        tail = len(data) - at
        if tail == 0:
            print("  no data block after the last File: the uninstaller is missing")
            faults += 1
        else:
            print("  %d data block%s after the last File: the uninstaller"
                  % (tail, "" if tail == 1 else "s"))
        print("  %d files, %d matched the build" % (len(files), matched))
    if faults:
        print("check_nsis: %d fault(s)" % faults)
        return 1
    print("check_nsis: passed")
    return 0


def dummy_kmdf98_nsh():
    """A syntactically complete KMDF98.NSH for the dummy compile."""
    lines = ["!define KMDF98_BUILD K0000000"]
    for short in ("LDR", "LIB", "VXD"):
        lines += ["!define KMDF98_%s_SIZE 1" % short, "!define KMDF98_%s_SHA %s" % (short, "0" * 64)]
    for short in ("LDR", "LIB"):
        lines += ["!define KMDF98_%s_ENTRY 4096" % short, "!define KMDF98_%s_IMAGE 8192" % short]
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


def dummy_inputs(build):
    """Stand-ins for absent programs and drivers; never claim a release build."""
    names = set(WKS600_INPUTS)
    for script in ("desktop.nsi", "setup_kmdf.nsh"):
        text = Path(HERE, script).read_text(encoding="ascii")
        names.update(re.findall(r'"\.\./build/([^"$]+)"', text))
    for prefix, ext in (("NT3/", "SYS"), ("", "386")):
        names.update(prefix + stem + "." + ext
                     for stem in ("WINWDM", "W100", "W105", "W110", "W120", "W130"))
    # A wildcard File line packs every detector image of WKW120.VXD (design
    # record 0041, section 6): one stand-in per name of the VxD's list.
    patterns = set(n for n in names if "*" in n or "?" in n)
    names -= patterns
    if "detect/WKD*.SYS" in patterns:
        sys.path.insert(0, HERE)
        try:
            import wkw120list
            from mkavstream import detector_numbers
        finally:
            sys.path.pop(0)
        names.add("detect/WKDUSBD.SYS")
        names.add("detect/WKDUSBP.SYS")
        names.add("detect/WKDSEH3.SYS")
        names.update("detect/WKD%05d.SYS" % e["detect"] for e in wkw120list.names() if e["detect"])
        names.update("detect/WKD%05d.SYS" % number for number in detector_numbers())
        patterns.discard("detect/WKD*.SYS")
    if patterns:
        fail("no stand-ins for %s" % ", ".join(sorted(patterns)))
    for name in sorted(names):
        path = os.path.join(build, *name.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            if name.endswith("/OWN.SHA"):
                f.write(b"0" * 64)
            elif name == "KMDF98/KMDF98.NSH":
                f.write(dummy_kmdf98_nsh())
            else:
                f.write(("dummy input " + name).encode("ascii"))
    data = Path(build, "RDCCNG.SYS").read_bytes()
    Path(build, "RDCCNG.ID").write_text(
        "%d:%s" % (len(data), hashlib.sha256(data).hexdigest().upper()), encoding="ascii")


def main(argv):
    makensis = "makensis"
    build = os.path.join(SRC, "build")
    scratch = None
    keep = False
    dummy = inputs_only = no_amd64 = False
    args = argv[1:]
    while args:
        a = args.pop(0)
        if a == "--makensis" and args:
            makensis = args.pop(0)
        elif a == "--build" and args:
            build = args.pop(0)
        elif a == "--scratch" and args:
            scratch = args.pop(0)
        elif a == "--dummy":
            dummy = True
        elif a == "--wks600-inputs":
            inputs_only = True
        elif a == "--no-amd64":
            no_amd64 = True
        elif a == "--keep":
            keep = True
        else:
            print("usage: python3 installer/check_nsis.py [--makensis PATH] [--build DIR] "
                  "[--scratch DIR] [--keep] [--dummy | --wks600-inputs [--no-amd64]]")
            return 2
    build = os.path.abspath(build)
    if dummy and inputs_only:
        fail("--dummy and --wks600-inputs cannot be used together")
    if no_amd64 and not inputs_only:
        fail("--no-amd64 requires --wks600-inputs")
    if not dummy:
        problems = wks600_input_problems(build, no_amd64)
        if problems:
            fail("\n".join(problems))
    if inputs_only:
        return 0
    parent = None
    if scratch:
        parent = os.path.abspath(scratch)
        os.makedirs(parent, exist_ok=True)
    scratch = make_scratch(parent)
    try:
        if dummy:
            build = os.path.join(scratch, "dummy")
            dummy_inputs(build)
        return check(makensis, build, scratch, dummy)
    finally:
        if not keep:
            cleanup(scratch)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
