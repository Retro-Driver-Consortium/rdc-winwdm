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
                   "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_upgrade.nsh", "setup_upgrade95.nsh",
                   "setup_audio.nsh", "setup_converter.nsh", "setup_redist.nsh",
                   "setup_wininit.nsh"):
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


# Every registry write or deletion of the supplement refresh and its recovery, in the
# order they are compiled (record 0179, section 3.4): the refresh names the
# second VxD again when the folder's is gone, or before a folder moves, marks this kit's set, then names the
# folder's VxD again once that set is live, or once the installed set is back.
NAME_VXD = r"WriteRegStr: HKLM\System\CurrentControlSet\Services\VxD\WKW120\StaticVxD="
FOLDER_VXD = NAME_VXD + r"$SYSDIR\WKW120\WKW120.VXD"
SWAP_WRITES = {
    'Function: "Refresh98Supplement"': [
        NAME_VXD + r"$WINDIR\WINWDM\WKW120S.VXD",
        NAME_VXD + r"$WINDIR\WINWDM\WKW120S.VXD",
        r"WriteRegDWORD: HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Wdm600Files=1",
        FOLDER_VXD, FOLDER_VXD],
    'Function: "Recover98Supplement"': [FOLDER_VXD],
}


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
    swap_writes = {name: [] for name in SWAP_WRITES}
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
        # registered by the option's section alone. The maintenance refresh
        # and its recovery only move StaticVxD between the folder's VxD and
        # the second name (record 0179, section 3.4).
        if section in swap_writes and line.startswith(("WriteReg", "DeleteReg")):
            swap_writes[section].append(line)
            continue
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
    for name, expected in SWAP_WRITES.items():
        if swap_writes[name] != expected:
            faults.append("%s must write the registry as its agreed list says (SWAP_WRITES)" % name)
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


# What UNINST /SOUND95=off runs on Windows 95 before it leaves the section.
SOUND95_ONLY = (
    '${If} $LevelSystem == "WIN95"', '${OrIf} $LevelSystem == "WIN95R2"', 'Call un.Winmm95Switch',
    'StrCmp $4 0 winmm_remove_kit', 'StrCmp $4 2 0 keep', 'Call un.Winmm95TurnedOff', 'IfErrors keep',
    'Call un.Winmm95Retire', 'IfErrors keep', 'Call un.Winmm95RemoveMedia', 'IfErrors keep',
    'Call un.Winmm95Remove', 'IfErrors keep', 'Return', 'winmm_remove_kit:', '${EndIf}',
)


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
        File /oname=WKW120.N16 "../build/WKW120.VXD"
        File "../build/W120/WKW120.SYS"
        File "../build/W120/WKW1209.SYS"
        File "../build/RDCCNG.SYS"
        File "../build/detect/WKD*.SYS"
        IfErrors w120_failed
        StrCpy $R7 "$SYSDIR\WKW120"
        Call Supplement98First
        w120_flush_next:
        IfErrors w120_failed
        StrCmp $6 "" w120_flushed
        Call Supplement98Ours
        StrCmp $R8 1 0 w120_flush_step
        !insertmacro FlushSetupPath "$SYSDIR\WKW120\$6" w120_flush_failed
        w120_flush_step:
        Call Supplement98Step
        Goto w120_flush_next
        w120_flush_failed:
        System::Call 'kernel32::FindClose(p $W120Find)'
        System::Free $W120Data
        Goto w120_failed
        w120_flushed:
        Push "$SYSDIR\WKW120\WKW120"
        Push "VXD"
        Call PlaceVxd
        IfErrors w120_failed
        WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
        ''', "the 98-family supplement must pack the library, probe and all detectors, each of its files on the disk before Windows is told")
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
        ClearErrors
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        StrCpy $Wdm120Refresh 0
        ${If} $Approximate == 2
        ${AndIf} $0 != 1
        StrCpy $Wdm120Refresh 1
        ${Else}
        Call Supplement98Current
        ${If} ${Errors}
        StrCpy $Wdm120Refresh 1
        ${ElseIf} $0 != 1
        SetRebootFlag true
        ClearErrors
        WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
        ${If} ${Errors}
        StrCpy $Wdm120Refresh 1
        ${EndIf}
        ${EndIf}
        ${EndIf}
        ${If} $Wdm120Refresh == 1
        Call Refresh98Supplement
        ${If} ${Errors}
        ''', "maintenance must bring this kit's supplement before 6.00, and whenever the installed set is not this kit's")
    require(text, "Function Refresh98Supplement", r'''
        File "/oname=$WINDIR\WINWDM\WKW120S.N16" "../build/WKW120.VXD"
        !endif
        IfErrors refresh_clean
        StrCpy $R8 "$SYSDIR\WKW120.NEW\WKW120.VXD"
        StrCpy $R9 "$WINDIR\WINWDM\WKW120S.N16"
        Call SameFiles
        IfErrors refresh_clean
        Push "$WINDIR\WINWDM\WKW120S"
        Push "VXD"
        Call PlaceVxd
        IfErrors refresh_clean
        refresh_side_whole:
        ClearErrors
        WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"
        IfErrors refresh_unnamed
        !insertmacro FlushSetupKey "System" refresh_unnamed
        refresh_named:
        IfFileExists "$SYSDIR\WKW120\*.*" 0 refresh_into
        ClearErrors
        Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.OLD"
        ''', "the supplement swap must name a whole second VxD, flushed, before the first folder rename")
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
        StrCpy $RestartNoted 1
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
        StrCmp $0 "${W120SIDE}" start_removal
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
        !insertmacro FlushSetupKey "System" failed
        DeleteRegKey /ifempty HKLM "${W120VXD}"
        Push "$SYSDIR\WKW120\WKW120"
        Push "VXD"
        Call ${prefix}DropVxd
        Push "$WINDIR\WINWDM\WKW120S"
        Push "VXD"
        Call ${prefix}DropVxd
        Delete "$SYSDIR\WKW120\WKW120.VXD"
        ''', "cleanup must confirm StaticVxD removal before deleting the binaries")
    # A VxD that Windows loads at its start: a registry copy of an earlier
    # start can name it, so no part of a file is ever under such a name.
    require(text, "Function PlaceVxd", r'''
        !insertmacro FlushSetupPath "$4.N16" place_failed
        Push "$4"
        Push "$0"
        Call DropVxd
        ClearErrors
        Rename "$4.N16" "$4.$0"
        IfErrors place_failed
        Push "$4"
        Call FlushDrive9x
        ''', "a VxD must be whole on the disk before it takes its name, and the name on the disk after it")
    require(text, r"Function \$\{prefix\}DropVxd", r'''
        IfFileExists "$2.O$3" drop_next
        IfFileExists "$2.$0" 0 drop_flush
        StrCpy $1 "$2.O$3"
        Rename "$2.$0" "$1"
        drop_flush:
        Push "$2"
        Call ${prefix}FlushDrive9x
        Pop $Drive9xFlushed
        StrCmp $Drive9xFlushed 1 0 dropped
        IfFileExists "$2.$0" dropped
        StrCmp $1 "" +2
        Delete "$1"
        ''', "a VxD must lose its name on the disk before its file goes")
    require(text, r"Function \$\{prefix\}FlushDrive9x", r'''
        IntOp $1 $1 & 0x1F
        IntOp $1 $1 | 0x100
        System::Call 'kernel32::CreateFileA(t "\\.\VWIN32", i 0, i 0, p 0, i 0, i 0x04000000, p 0) p .r3 ?e'
        Pop $5
        StrCpy $2 0
        ${If} $3 != -1
        !insertmacro Drive9xCall r1 1 0x484A
        ${If} $2 == 1
        IntOp $1 $1 & 0x1F
        !insertmacro Drive9xCall r1 0 0x486A
        ${Else}
        !insertmacro Drive9xCall r1 1 0x084A
        StrCmp $2 1 0 drive_close
        IntOp $1 $1 & 0x1F
        StrCpy $2 0
        ${EndIf}
        ${If} $2 != 1
        !insertmacro Drive9xCall r1 0 0x086A
        ${EndIf}
        ''', "the drive must be locked at level 1 by either call, and the lock given back")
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
    # Besides the option section, only the refresh and its recovery name the
    # folder's VxD again after the second name (record 0179, section 3.4).
    others = sum(len(re.findall(re.escape(write), body)) for body in
                 re.findall(r'^Function (?:Refresh98Supplement|Recover98Supplement)$(.*?)^FunctionEnd$',
                            text, re.M | re.S))
    if section.count(write) != 1 or text.count(write) != 1 + others or others != 3:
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
    first_file = section.find('File /oname=WKW120.N16 "../build/WKW120.VXD"')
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
               for name in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS", "RDCCNG.SYS")}
    deletes.add("Call ${prefix}Delete98Detectors")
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
               for name in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS", "RDCCNG.SYS")}
    shared = all(item in lines for item in (registration, removal, retry))
    if shared:
        begin, end = lines.index(registration), lines.index(removal)
        status = set(lines[begin + 1:end])
        shared = (lines.index(retry) < begin < end and
                  lines[begin + 1:begin + 2] == ["IfErrors failed"] and
                  lines.index("Call ${prefix}DropVxd") > begin and
                  deletes | present | {r'RMDir "$SYSDIR\WKW120"', "Call ${prefix}Discard98Supplement"} <= status and
                  "StrCmp $0 0 0 failed" == lines[lines.index("Call ${prefix}Delete98Detectors") + 1] and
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
    # The count names a file that is claimed and not moved yet; its staged copy
    # tells (issue 0036): each reading of the count is settled by it, and the
    # cleanup has the true count on record before the copies go.
    settled = 'Call %sWdm120Settle'
    readers = [l.strip() for l in text.split("\n")]
    for k, l in enumerate(readers):
        if l == 'ReadRegDWORD $Wdm120Moved HKLM "${ARP}" "Wdm120Moved"' and settled % "" not in readers[k + 1:k + 8]:
            faults.append("setup does not settle the count of the stubs it reads")
    counted = ['IntOp $Wdm120Count $0 - 100', 'StrCpy $Wdm120Moved $Wdm120Count', settled % "un.",
               'IfErrors wdm120_record_unread', 'StrCpy $Wdm120Count $Wdm120Moved']
    if not any(readers[k:k + 5] == counted for k in range(len(readers))):
        faults.append("the uninstaller does not settle the count of the stubs it reads")
    # A claimed fourth stub that was not moved is no complete set to repair.
    repair = ['Call Wdm120Settle', 'IfErrors w2k_change_failed', '${If} $Wdm120Moved != 4']
    if not any(readers[k:k + 3] == repair for k in range(len(readers))) or 'ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Moved"' in readers:
        faults.append("setup repairs the 2000 stubs by a count it has not settled")
    kept = [l.strip() for l in tail.split("\n") if l.strip() and not l.strip().startswith(";")]
    recorded = ['ClearErrors', 'WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved', 'IfErrors w120_clean_files',
                'Delete "$INSTDIR\\WKW120.TMP"']
    if not any(kept[k:k + 4] == recorded for k in range(len(kept))):
        faults.append("setup's cleanup deletes the staged stubs before the record has their count")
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
    # Windows 95's /SOUND95=off comes first and leaves the section by Return.
    sound = re.match(r'\n?(?:[ \t]*;[^\n]*\n)*' + ''.join(r'[ \t]*' + re.escape(line) + r'\n' for line in SOUND95_ONLY), body)
    firsts = [m.start() for m in uninstall_removals(body) if not sound or m.start() >= sound.end()]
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
        rest = code[at_gone[0] + 3 + len(block):][:7] if at_gone else []
        claims = ['${If} $Wdm120Count == 4', '!insertmacro Wdm2000DropClaims wdm120_delete_kept', '${EndIf}']
        if (not at_gone or at_gone[0] < 4 or code[at_gone[0] - 3:at_gone[0]] != claims or
                code[at_gone[0] - 4] != 'IfFileExists "$SYSDIR\\drivers\\WKW120.SYS" wdm120_delete_kept' or
                not any(x == 'Abort' or x.startswith('Abort ') for x in block) or \
                rest != ['wdm120_record_gone:', 'DeleteRegValue HKLM "${ARP}" "Wdm120Moved"',
                         *('Delete "$INSTDIR\\%s.TMP"' % name for name in ("WKW120", "WKW120L", "WKW120U", "WKW120A")), 'Goto wdm120_scan_done']):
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
CONVERTER_LINK = "!insertmacro ConverterShortcut"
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


def converter_apart_source(scripts):
    """No script packs the INF converter or pins its bytes; Setup checks the loose set beside it,
    in a writable copy of its own, against INFCONV.ID (design record 0219)."""
    faults = []
    for name, text in sorted(scripts.items()):
        for line in nsis_lines(text.replace("\r\n", "\n")):
            words = " ".join(line)
            if "infconv" in words.lower() and (
                    line[0] in ("file", "reservefile") or "../build" in words.replace("\\", "/") or line[0] == "!define"):
                faults.append("%s must not pack or pin the INF converter: %s" % (name, words))
    script = scripts["setup_converter.nsh"].replace("\r\n", "\n")
    program = script.partition("!macro ConverterProgram leaf\n")[2].partition("!macroend")[0]
    attempt = script.partition("Function ConverterTry\n")[2].partition("FunctionEnd")[0]
    find = script.partition("Function ConverterFind\n")[2].partition("FunctionEnd")[0]
    place = script.partition("Function ConverterPlace\n")[2].partition("FunctionEnd")[0]
    for label, body, steps in (
            ("take each program's copy, size and SHA-256", program, (
                r't "$ConverterFolder\${leaf}", t "$PLUGINSDIR\${leaf}"', "StrCmp $0 1 0 failed",
                r'SetFileAttributes "$PLUGINSDIR\${leaf}" NORMAL', "FileRead $R1 $4", "IfErrors failed",
                r'CreateFileA(t "$PLUGINSDIR\${leaf}"', "GetFileSize", "Call KmdfSha256", 'StrCmp $3 "" failed',
                r'StrCmpS $4 "${leaf} $2:$3$\r$\n" 0 failed')),
            ("accept a whole set of its own version alone", attempt, (
                "StrCpy $ConverterReady 0", r'FileOpen $R1 "$ConverterFolder\INFCONV.ID" r', "Return",
                r'StrCmpS $0 "RDC INF Converter ${KIT_VERSION}$\r$\n" 0 failed',
                "!insertmacro ConverterProgram INFCONV.EXE", "!insertmacro ConverterProgram INFCONVC.EXE",
                r'StrCpy $ConverterWhy "INFCONV.ID holds more than it should"' "\n  ClearErrors\n  FileRead $R1 $0\n  IfErrors 0 failed",
                "StrCpy $ConverterReady 1", "failed:")),
            ("find a program that is running before the first change", find, (
                "!insertmacro ConverterClosed INFCONV.EXE\n", "!insertmacro ConverterClosed INFCONVC.EXE\n", "in_use:",
                "Call RedistBusy", "Abort")),
            ("put back what a cut run moved aside when it has no set", find, (
                "!insertmacro ConverterKeep INFCONV\n", "!insertmacro ConverterKeep INFCONVC\n",
                'MessageBox MB_OK|MB_ICONINFORMATION "$0" /SD IDOK')),
            ("place both checked programs", place, (
                "StrCmp $ConverterReady 1 0 done", 'UpgradeWitnessed "$INSTDIR" INFCONV EXE failed',
                'UpgradeWitnessed "$INSTDIR" INFCONVC EXE failed'))):
        at = 0
        for step in steps:
            at = body.find(step, at) + 1
            if not at:
                faults.append("setup_converter.nsh must %s: %s" % (label, step.strip()))
                break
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
        '      Call RedistBusy\n'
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
        '  ${If} $UpgradeFrom != ""', '    Call RefreshDesktopTools', '    IfErrors failed',
        '    Call RefreshKitDrivers', '    IfErrors failed', '  ${Else}',
        '    StrCpy $BaseOperation "extract base kit files"',
        '    File "../build/HOSTCTL.EXE"', '    IfErrors failed',
        '    Call ConverterPlace', '    IfErrors failed',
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
        '  Call ConverterPlace', '  IfErrors tools_failed',
        '  !insertmacro UpgradePayload "../build/NT3/INFO.EXE" "$INSTDIR" INFO EXE tools_failed',
        '  ${If} ${IsWinNT4}',
        r'    !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR\HOST" HOSTCTL EXE tools_failed',
        '  ${EndIf}', '  Return', '  tools_failed:', '    SetErrors',
    )
    maintenance = "\n".join((
        '    Call RefreshDesktopTools', '    IfErrors maintenance_failed',
        '    Call RefreshKitDrivers', '    IfErrors maintenance_failed',
        '    StrCpy $BaseOperation "create the Start menu items"',
        *("    " + line for line in START_MENU_CONTEXT + menu),
        '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    ${IfNot} ${IsNT}', '      Call RetireLegacyStartMenu', '    ${EndIf}',
        '!ifdef LNT4', '    ${If} ${IsWinNT4}', '    ${AndIf} $UpgradeFrom != ""', '      Call AudioRefreshWave',
        '      IfErrors maintenance_failed', '    ${EndIf}',
        '    ${If} ${IsWinNT4}', '      Call AudioConnectSound', '    ${EndIf}', '!endif',
        '!ifdef L95 | LNT4', '    Call AudioSave', '    IfErrors maintenance_failed', '!endif',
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
         ('${ElseIf} $RepairInstall != ""', 'ReadRegStr $KmdfOwnRecord', 'StrCpy $KmdfInstalled "own"'),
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


# ApplyFullDefaults (record 0031, amendment "The first window's WDM level on
# Windows 95 and NT 4.0"), each line stripped of its indentation, blank lines
# left out. A text scan cannot follow every LogicLib form, jump or variable
# that reaches the level, so the whole body is held to this text: only a
# system with a WDM of its own is raised.
FULL_DEFAULTS_BODY = [
    'StrCmp $FullDefaults 1 0 full_done',
    'StrCpy $FullDefaults 0',
    'StrCmp $Maintenance 1 full_done',
    'StrCmp $RepairInstall "" 0 full_done',
    'StrCmp $KmdfExplicit 1 full_done',
    'StrCmp $KmdfRemoveRequested 1 full_done',
    'StrCmp $KmdfAccepted 1 full_done',
    '; A kit folder already in place is a recovery (CheckInstallDestination',
    '; repairs it after the pages) or a refusal: the earlier defaults.',
    '${DirState} "$WINDIR\\WINWDM" $0',
    'StrCmp $0 1 full_done',
    '!ifdef KMDF_OWN_9X',
    '; So is a run cut short once it had recorded the choice to go without KMDF.',
    'StrCmp $KmdfLegacyDone 2 full_done',
    '!endif',
    'StrCpy $FullDefaults 2',
    '; WDM. Only a system with a WDM of its own is raised: Windows 95 and',
    '; NT 4.0 keep their default level. 64-bit systems keep their default:',
    '; 64-bit Vista refuses WDM 6.00, and the all-options readings of XP and',
    '; Server 2003 x64 keep it.',
    '${If} $NativeWdm != ""',
    '${AndIf} $Wdm600Machine != "amd64"',
    'StrCpy $1 ""',
    'StrCpy $2 ""',
    '!insertmacro WdmLevels FullWdmLevel',
    '${If} $1 != ""',
    'StrCpy $4 $Target',
    'StrCpy $5 $Approximate',
    'StrCpy $Target $1',
    '${If} $Wdm9x == 1',
    '${If} $1 == "6.00"',
    'StrCpy $Approximate 2',
    '${ElseIf} $2 == "A"',
    'StrCpy $Approximate 1',
    '${EndIf}',
    '${EndIf}',
    'Call ValidateNativeWdmChoice',
    '${If} $0 != ""',
    'StrCpy $Target $4',
    'StrCpy $Approximate $5',
    '${EndIf}',
    '${EndIf}',
    '${EndIf}',
    '; KMDF stays as KmdfConfigure left it: unticked (record 0101, amendment',
    '; "Unticked on a new installation").',
    'full_done:',
]


def full_defaults_source(source):
    """Hold the WDM and KMDF defaults to the interactive fresh-install path."""
    init = source.partition("Function .onInit\n")[2].partition("FunctionEnd")[0]
    note = source.partition("Function NoteFullDefaults\n")[2].partition("FunctionEnd")[0]
    # The body runs to the standalone FunctionEnd line, so that no label or
    # text spelled like it ends the comparison early.
    defaults = re.split(r"^[ \t]*FunctionEnd[ \t]*$", source.partition("Function ApplyFullDefaults\n")[2],
                        maxsplit=1, flags=re.M)[0]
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
                    "StrCpy $FullDefaults 2", '${If} $NativeWdm != ""',
                    '${AndIf} $Wdm600Machine != "amd64"',
                    "!insertmacro WdmLevels FullWdmLevel", "Call ValidateNativeWdmChoice")),
        (choose, ("$WdmStates 1 ${index}", '${If} $0 == "O"', '${OrIf} $0 == "A"',
                  'StrCpy $1 "${version}"', "StrCpy $2 $0")),
    )
    for body, steps in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                return ["Setup full defaults: missing or out of order " + step]
    if [line.strip() for line in defaults.splitlines() if line.strip()] != FULL_DEFAULTS_BODY:
        return ["Setup full defaults: ApplyFullDefaults is not the agreed text (FULL_DEFAULTS_BODY)"]
    return []


def desktop_page_source(source, levels):
    faults = []
    pages = re.findall(r"^(?:Page \S.*|!insertmacro MUI_PAGE_\w+.*)$", source, re.M)
    if pages != [
        "!insertmacro MUI_PAGE_WELCOME", "Page custom TargetPage TargetLeave",
        "Page custom KmdfRoutePage KmdfRouteLeave",
        '!insertmacro MUI_PAGE_LICENSE "../build/kmdf/WDF-LICENSE.RTF"',
        "Page custom AudioPage AudioLeave",
        "!insertmacro MUI_PAGE_INSTFILES", "!insertmacro MUI_PAGE_FINISH",
    ]:
        faults.append("Setup must show welcome, WDM levels, KMDF route, licence, WDM audio, install and finish in order")
    # The 98/Me and 2000 Setups, silent ones too, have no audio settings.
    if "\n!ifdef L95 | LNT4\nPage custom AudioPage AudioLeave\n!endif\n" not in source:
        faults.append("Only the Windows 95 and NT 4.0 Setups may have the WDM audio page")
    welcome = source.partition("Function SetWelcomeText\n")[2].partition("FunctionEnd")[0]
    for text in ('  StrCpy $WelcomeText "Choose support for WDM drivers on this computer."\n',
                 '  ${ElseIf} $UpgradeFrom != ""\n    StrCpy $WelcomeText "RDC WinWDM $UpgradeFrom is installed. '
                 'Setup upgrades it to ${KIT_VERSION} and keeps its settings.',
                 '  ${ElseIf} $Maintenance == 1\n    StrCpy $WelcomeText "RDC WinWDM ${KIT_VERSION} is already installed.'):
        if text not in welcome:
            faults.append("Setup's first page must say what it does to the installed kit")
    if ('!define MUI_WELCOMEPAGE_TEXT "$WelcomeText"\n' not in source
            or "  Call ReadMaintenance\n  Call ApplyWdmRequest\n  Call SetWelcomeText\n" not in source):
        faults.append("Setup must set the first page's text from the installation it found")
    page = levels.partition("Function TargetPage\n")[2].partition("FunctionEnd")[0]
    leave = levels.partition("Function TargetLeave\n")[2].partition("FunctionEnd")[0]
    if not (re.search(r'SectionGetText \$\{SecKmdf\} \$0.*?\$\{NSD_CreateCheckbox\}[^\n]*'
                      r'"KMDF framework \(optional\)"\s+Pop \$KmdfBox', page, re.S)
            and "${NSD_GetState} $KmdfBox" in leave and "SecKmdf" in leave):
        faults.append("The WDM levels page must display and apply the KMDF checkbox")
    # The allowlist also catches old switches returning to the parser.
    switches = levels.partition("Function ReadLevelSwitches\n")[2].partition("FunctionEnd")[0]
    allowed = {"/WDM=", "/WDM120", "/KMDF=", "/KMDFDIR=", "/ACCEPTMSLICENSE",
               "/REMOVE-KMDF", "/WINMM95TEST", "/SOUND95=ON", "/SOUND95=1", "/SOUND95=OFF", "/SOUND95=0", "/D=", "/S", "/NCRC"}
    if set(re.findall(r'"(/[A-Z][A-Z0-9=-]*)"', switches.upper())) != allowed:
        faults.append("Setup must accept only the WDM, KMDF, Windows 95 sound and engine switches")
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
          '!insertmacro SystemPaths WDMHOST RDCWDMH', r'StrCpy $UpgradeWitness "$INSTDIR\HOST\WDMHOST.SYS"',
          'Call UpgradeSystemFile\n', 'StrCpy $RecoveredHostCopy $SystemMade\n        IfErrors rollback',
          '!insertmacro FlushSetupVolume "$SYSDIR" flush_rollback',
          'host register /setup\' $0\n    IfErrors rollback',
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
          '$INSTDIR is not empty', 'destination_ready:',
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
          "Call Wdm600CngRemoveScratch\n  IfErrors failed", "StrCmp $R5 I 0 not_installed",
          'StrCmp $R6 "${WDM600_CNG_ID}" flush_installed prepare', "not_installed:",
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
        # The levels of these that only a Setup with the own KMDF pair carries.
        if set(row.get("own_only", ())) - set(selected):
            raise ValueError(f"{name}: invalid own_only levels")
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
                        if level in selected and (label == "own" or content in baseline
                                                  and level not in table[name].get("own_only", ()))}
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
                              and (label == "own" or (source, name) in baseline_definitions
                                   and level not in table[source].get("own_only", ())))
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
                        r'\$\{EndIf\}\n(?:\$\{If\} \$Kmdf98Record != ""\n'
                        r'Call un\.Kmdf98KeepLeftover\n\$\{If\} \$KmdfResult != ""\n'
                        r'Abort "\$KmdfResult"\n\$\{EndIf\}\n\$\{EndIf\}\n)?\$\{EndIf\}$', code, re.M)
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


def legacy_gate_source(legacy):
    """The last stop over an earlier kit's KMDF pair writes nothing: that kit's uninstaller is still in place."""
    gate = legacy.partition("Function KmdfLegacyGate\n")[2].partition("FunctionEnd")[0]
    if not gate or re.search(r"KmdfLegacyMark|WriteReg|DeleteReg", gate):
        return ["KmdfLegacyGate must be there and write nothing"]
    blocked = ("  Call KmdfLegacyRead\n", "  ${If} $RedistRun == 1\n  ${AndIf} $KmdfLegacyFound == 1\n",
               "    Call RedistBlocked\n    Quit\n", "  Call KmdfLegacyKeepsOwn\n")
    places = [gate.find(step) for step in blocked]
    if -1 in places or places != sorted(places) or legacy.count("  Call RedistBlocked\n") != 2:
        return ["a /REDIST run must stop before Microsoft's KMDF files are touched"]
    return []


def kmdf98_source(desktop, kmdf, kmdf98):
    """Design record 0146, sections 3 to 5, and record 0123, section 5 (the
    same installation for Windows 95), held in the scripts' text."""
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
    install = body(kmdf98, "Kmdf${KMDFV}Install")
    ordered(install, "Kmdf98Install", "Call Kmdf${KMDFV}Check", '"Kmdf98Setup" "pending"',
            'Kmdf98Stage "${KMDFV_LOADER}" WDFLDR',
            'Kmdf98Stage "${KMDFV_LIBRARY}" WDF01000',
            "Kmdf98Place WDFLDR", "Kmdf98Place WDF01000", '"WdfLdrSize"',
            '"ActiveBuild" "${KMDFV_BUILD}"', '"Route" "own"', '"Kmdf98Setup" "installed"')
    # Flush after recording the install, then read back the selection.
    ordered(install, "Kmdf98Install durability", '"Route" "own"', '"Kmdf98Setup" "installed"',
            '!insertmacro Kmdf98Flush "${KMDF98_CONTROL}"',
            "Call Kmdf${KMDFV}ValuesOk", "SetRebootFlag true")
    values = kmdf98.partition("!macro Kmdf98Values action\n")[2].partition("\n!macroend")[0]
    ordered(values, "Kmdf98Values", '${action} Str', '${action} Sha', '"Route" "own"')
    # One installation for both systems, own the only route.
    ordered(kmdf98, "installation per system", "!macro Kmdf98InstallFunctions",
            "!ifdef KMDF_OWN_98\n  !define KMDFV 98",
            "!insertmacro Kmdf98InstallFunctions", "!ifdef KMDF_OWN_95\n  !define KMDFV 95",
            "!insertmacro Kmdf98InstallFunctions")
    # Windows 95 (record 0123, sections 3.1 and 5): the VxD's folder as
    # WINWDM.386 reads it, before any write.
    # StaticVxD's folder is the kit folder, whatever the VxD's file name
    # (WINWDM.386 or WINWDMB.386; vxd_modlib.h, WkLibFolder).
    # The loader takes a REG_SZ only (vxd_loader.c, folder).
    ordered(body(kmdf98, "Kmdf95Check"), "Kmdf95Check type", '"${KMDF95_VXD_KEY}" "StaticVxD"',
            't "StaticVxD", i 0, *i .r5', "${If} $4 != 0", "${OrIf} $5 != 1", "Goto static_bad")
    ordered(body(kmdf98, "Kmdf95Check"), "Kmdf95Check", '"${KMDF95_VXD_KEY}" "StaticVxD"',
            'StrLen $3 "$INSTDIR\\"', '${If} $4 != "$INSTDIR\\"', "${OrIf} $6 > 258",
            "Call Kmdf98CharIn", "StrCmp $5 1 0 static_bad", "static_bad:", "Call Kmdf95Preflight")
    # What needs no write of Setup's own is checked before any (record 0123, 9.3).
    for name, build in (("Kmdf95Preflight", "KMDF95"), ("Kmdf98Preflight", "KMDF98")):
        ordered(body(kmdf98, name), name, "Call %sPathOk" % name[:6], '"Kmdf98Setup"', 'Push "${%s_BUILD}"' % build,
                "Call Kmdf98Owned")
    ordered(body(kmdf98, "Kmdf98Check"), "Kmdf98Check preflight", '"InstallLocation"', "Call Kmdf98Preflight")
    ordered(body(kmdf98, "Kmdf98Preflight"), "Kmdf98Preflight registration", "Call Kmdf98Owned",
            '"${KMDF98_VERSIONS}\\1" "Service"', '$1 != "WkWdf01000"', "StrCpy $0 0", "${If} $0 != 1")
    ordered(install, "Kmdf98Install legacy refusal", 'Call KmdfLegacyDetect', "Call Kmdf${KMDFV}Check", '${OrIf} $KmdfLegacyActive == 1', '${OrIf} $KmdfLegacyPrior != ""',
            "was not installed", "${Else}")
    # An interrupted upgrade's replaced build waits for this run's read-back.
    ordered(install, "Kmdf98Install deferred retirement", "StrCpy $Kmdf98Defer 1\n    Call Kmdf98Settle\n    StrCpy $Kmdf98Defer 0",
            "Call Kmdf98RetireDeferred\n          Return", "cleanup:", "Call Kmdf98RetireDeferred", "failed:")
    # A fresh Setup over what an uninstall of the own KMDF left and recorded.
    ordered(body(desktop, "CheckInstallDestination"), "KMDF leftover destination", "${DirState}", "Call Kmdf98LeftOnly",
            "StrCmp $0 1 destination_ready", "is not empty", "destination_ready:")
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance restart owed", "removal_done:",
            "Call Kmdf98Is9x\n  ${If} $0 == 1", '$Kmdf98Record == "installed"', "${AndIfNot} ${SectionIsSelected} ${SecKmdf}",
            "Call Kmdf98SweepKept", "Call AppendSetupLog", "Call Kmdf98AskRestart", '$InstalledWdm600 != ""')
    ordered(body(desktop, "CheckInstallDestination"), "KMDF legacy destination", "Call Kmdf98LeftOnly", "Call KmdfLegacyFolderOnly",
            "StrCmp $0 1 destination_ready", "is not empty")
    ordered(body(kmdf98, "Kmdf98LeftOnly"), "Kmdf98LeftOnly", "Call Kmdf98Is9x\n  StrCmp $0 1 0 no", 'StrCmp $0 "KMDF/" 0 no',
            "Call Kmdf98LeftBuilds")
    ordered(body(kmdf98, "Kmdf98LeftBuilds"), "Kmdf98LeftBuilds", "Call Kmdf98LeftKey", '"Builds"',
            "Call Kmdf98ListHas", "StrCmp $0 1 0 no", "Goto no", "StrCpy $0 1")
    ordered(body(kmdf98, "Kmdf98FolderNames"), "Kmdf98FolderNames", 'StrCpy $0 "?"', "FindFirstFileA", "FindNextFileA",
            "StrCmp $5 18 close", "unread:", 'StrCpy $0 "?"', "FindClose")
    ordered(body(kmdf, "KmdfPreflight"), "KmdfPreflight", "${SectionIsSelected} ${SecKmdf}",
            "Call Kmdf98Preflight", "Call Kmdf95Preflight", "$KmdfExplicit == 1",
            "Call AppendSetupLog", "MessageBox MB_OK|MB_ICONSTOP", "SetErrorLevel 2", "Quit",
            "!insertmacro UnselectSection ${SecKmdf}")
    ordered(body(kmdf, "KmdfRoutePage"), "KmdfRoutePage preflight", "Call KmdfPreflight",
            "$KmdfMsAvail != 1", 'StrCpy $KmdfRequested "own"', "nsDialogs::Create")
    # Microsoft's route is gone on Windows 95, 98 and Me (record 0180): no
    # switch, page or value of Setup's names it. An earlier kit's pair moves to
    # the own route or goes (setup_kmdf_legacy.nsh, whose rollback alone puts a
    # recorded Route = microsoft back, through Kmdf98RestoreSelection).
    for text, label in ((kmdf, "setup_kmdf.nsh"), (kmdf98, "setup_kmdf98.nsh")):
        if re.search(r'^\s*WriteReg\w+ .*"microsoft"', text, re.M) or re.search(r'\$KmdfRequested\S* \S+ "microsoft"', text):
            faults.append(label + " must offer and write no microsoft route")
    # The legacy pair is found, and the own route selected over it, before the
    # switches are judged and the levels worked out.
    ordered(body(kmdf, "KmdfConfigure"), "KmdfConfigure legacy pair", "Call KmdfAvailable", "Call ReadKmdfSwitches",
            "Call Kmdf98Is9x\n  ${If} $0 == 1\n    Call KmdfLegacyConfigure", '$KmdfRequested == "none"',
            "$KmdfLegacyActive == 1", "Call KmdfLegacyRefuse", "$KmdfRemoveRequested == 1", "${AndIf} $KmdfLegacyFound != 1",
            "$KmdfLegacyUnwanted == 1", "UnselectSection", "Goto configured", "Call KmdfUpdateLevel600")
    ordered(desktop, "KMDF legacy pair before the levels", "Call KmdfConfigure", "Call ResolveLevels")
    ordered(body(kmdf, "KmdfPreflight"), "KmdfPreflight legacy pair", "$KmdfExplicit == 1", "${OrIf} $KmdfLegacyActive == 1",
            "Call KmdfLegacyRefuse", "SetErrorLevel 2", "Quit")
    # The last stop is before Setup's first write, the retirement after the KMDF section.
    # The choice to go without KMDF is recorded once this kit's uninstaller is in place, as an earlier kit's
    # does not know the value (record 0177, section 5), and before anything else changes.
    ordered(desktop, "KmdfLegacyGate", "Call KmdfCheckDestination", "Call CheckWdm95Choice", "Call PreflightUpgrade",
            "Call Kmdf98Is9x\n  ${If} $0 == 1\n    Call KmdfLegacyGate", "Call Recover98Supplement",
            "Call UpgradeUninstaller\n    IfErrors maintenance_failed\n  ${EndIf}\n",
            "Call Kmdf98Is9x\n  ${If} $0 == 1\n    Call KmdfLegacyOptOut", "Call Upgrade95Vxd", "Call RefreshKitDrivers")
    if desktop.count("Call KmdfLegacyOptOut") != 1:
        faults.append("the choice to go without KMDF must be recorded in one place")
    # A removal records the decision before it changes anything.
    ordered(kmdf, "KmdfRemove mark", "Call KmdfLegacyMark", "Function ${prefix}KmdfRemove", "!insertmacro KmdfRemoveMark",
            "Call ${prefix}Kmdf98Remove")
    # The uninstaller retires the pair first, and keeps what the helper kept.
    ordered(desktop[desktop.find('Section "Uninstall"'):], "uninstaller legacy pair", "Call un.KmdfLegacyFirst", 'Push "KMDF: $0"\n      Call un.AppendSetupLog', "SetErrorLevel 2", "Abort",
            "WDMKIT", "Call un.KmdfRemove", "Call un.KmdfLegacyDropKey", "StrCmp $0 1 arp_gone", 'DeleteRegKey HKLM "${ARP}"')
    ordered(body(kmdf, "KmdfLeftOut"), "KmdfLeftOut", "${If} ${SectionIsSelected} ${SecKmdf}\n    Return", '$KmdfOwnArch != "x86-95"',
            '$KmdfOwnArch != "x86-98"', "Return", "$Maintenance != 1", "Call Kmdf98Adopt", '$0 == "retired"', '${OrIf} $0 == "removing"', "Call KmdfRemove",
            "Call AppendSetupLog")
    ordered(kmdf, "KMDF left out section", "SecKmdf\n", 'Section "-KMDF left out"\n  Call KmdfLeftOut\n', "Call Kmdf98Is9x",
            "Call KmdfLegacyEnd", '$KmdfResult != ""', "SetErrorLevel 2", "StrCpy $SetupComponentFailed 1", "SectionEnd")
    # A removal's record of retired builds only is not an installed one.
    ordered(body(kmdf, "KmdfReadInstalled"), "KmdfReadInstalled retired", 'Call Kmdf98ReadRecord\n    ${If} $KmdfResult != ""', "SetErrorLevel 2", "Abort",
            '${If} $Kmdf98Record == "retired"', '${OrIf} $Kmdf98Record == "removing"', 'StrCpy $Kmdf98Record ""',
            "$Kmdf98Record != \"\"")
    ordered(install, "Kmdf98Install registration probes", "Call Kmdf98KeyExists", "StrCmp $0 -1 failed", "${If} $0 != 1",
            'library_probe $0 "${KMDF98_VERSIONS}\\1" "Service" failed')
    ordered(install, "Kmdf98Install restart owed", "files:", "$Kmdf98Refresh == 1", 'repair_restart "Kmdf98Restart" "1" failed',
            '!insertmacro Kmdf98Flush "${KMDF98_KIT}"', 'SetOutPath "${KMDFV_FOLDER}"', 'Kmdf98Stage "${KMDFV_LOADER}"',
            'commit_restart "Kmdf98Restart" "1" failed', '"ActiveBuild" "${KMDFV_BUILD}"',
            "cleanup:", "Call Kmdf98AskRestart")
    ordered(body(kmdf98, "Kmdf98AskRestart"), "Kmdf98AskRestart", '"Kmdf98Restart"', "SetRebootFlag true")
    ordered(body(kmdf98, "Kmdf98SweepKept"), "Kmdf98SweepKept", 'kept_get_next $Kmdf98Incoming "${KMDF98_KIT}" "Kmdf98Next" unread',
            "Call Kmdf98Sweep", "unread:", 'StrCpy $0 "${KMDF98_UNREAD}"')
    ordered(body(kmdf98, "Kmdf98RestartAsked"), "Kmdf98RestartAsked", "Call Kmdf98Is9x\n  StrCmp $0 1 0 asked", "IfRebootFlag 0 asked", '"Kmdf98Restart"', "${If} ${Silent}",
            'FileOpen $0 "${KMDF98_LOG}" a', "IfErrors asked", "FileWrite $0", "IfErrors asked", 'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Restart"')
    ordered(desktop, "restart asked", "!define MUI_PAGE_CUSTOMFUNCTION_SHOW Kmdf98RestartAsked\n!insertmacro MUI_PAGE_FINISH",
            "Function .onInstSuccess\n", "Call SetupCheckpoint\n", "Call Kmdf98RestartAsked\nFunctionEnd")
    ordered(body(desktop, ".onInstSuccess"), "restart noted", "${If} ${RebootFlag}\n    StrCpy $RestartNoted 1", "${If} $RestartNoted == 1",
            "Call RestartMark", "GetErrorLevel $0", "${If} $RedistRun == 1", "${AndIf} $0 <= 0", "SetErrorLevel 10")
    ordered(body(desktop, ".onInstFailed"), "stop of a /REDIST run", 'StrCmp $RedistStop "" +2\n    SetErrorLevel $RedistStop')
    # In a console session Global\\ is the session's own place: one name for both would find itself there.
    locks = re.findall(r'CreateMutexA\(i 0, i 0, t "([^"]*WINWDM[^"]*)"\)', desktop)
    if locks != ["WINWDM-Kit-Setup", "Global\\WINWDM-Kit-Setup-All"]:
        faults.append("LockKit must take the kit's mutex and one of another name for every session")
    if desktop.count("StrCpy $RestartNoted 1") != 11:
        faults.append("a change that what is running does not see must be noted where it is made")
    if "DeleteRegValue" in body(kmdf98, "Kmdf98AskRestart"):
        faults.append("Kmdf98AskRestart must leave the value until Setup has asked for the restart")
    ordered(body(kmdf, "KmdfPreflight"), "KmdfPreflight record", "${If} $KmdfExplicit == 1",
            '${OrIf} $Kmdf98Record == "installed"', '${OrIf} $Kmdf98Record == "pending"', "SetErrorLevel 2")
    ordered(body(desktop, ".onInit"), ".onInit preflight", "Call ApplyFullDefaults", "${If} ${Silent}",
            "Call KmdfPreflight", "Call ResolveLevels")
    ordered(install, "Kmdf98Install route change", "Call Kmdf98Settle", "install_get_route $Kmdf98RouteWas",
            "install_get_activebuild $Kmdf98ActiveWas", '$Kmdf98RouteWas != "own"', "SetRebootFlag true")
    # An upgrade publishes the new build before it retires the old one, and
    # takes nothing of the installed build away first (record 0123, 9.2).
    ordered(install, "Kmdf98Install upgrade", '"Kmdf98Next" "${KMDFV_BUILD}"', "Goto files", "files:",
            'Kmdf98Stage "${KMDFV_LOADER}" WDFLDR', '"ActiveBuild" "${KMDFV_BUILD}"', '"Route" "own"',
            '"Kmdf98Replaced" $Kmdf98Old', '"Kmdf98Build" "${KMDFV_BUILD}"', 'commit_next "Kmdf98Next" failed',
            '!insertmacro Kmdf98Flush "${KMDF98_CONTROL}"', "Call Kmdf${KMDFV}ValuesOk", "Call Kmdf98Settle",
            "success:")
    # A retired build selected again keeps its list entry and marker until the
    # commit has read back (Kmdf98Settle takes it off).
    route_at = install.find('"Route" "own"')
    commit = install[route_at:install.find("Call Kmdf${KMDFV}ValuesOk", route_at)] if route_at >= 0 else ""
    if "Kmdf98Retired" in commit or "Kmdf98WriteRetired" in commit or "Kmdf98DropBuild" in commit:
        faults.append("Kmdf98Install must not change the retired list or a marker before the read-back")
    # After a retirement a removal's record of retired builds only is a fresh
    # installation beside them.
    ordered(install, "Kmdf98Install retired record", "Call Kmdf98Settle", '"Kmdf98Setup"',
            '${If} $Kmdf98Record == "retired"', 'StrCpy $Kmdf98Record ""', '${OrIf} $0 == "retired"',
            "StrCpy $Kmdf98New 1")
    if "Call Kmdf98Remove" in install.partition("failed:")[0]:
        faults.append("Kmdf98Install must not remove the installed build before the new one is published")
    # A failed commit puts the selection back before anything else; then
    # the new build is the next one again (kept for a retry), the old one
    # installed, and the replaced value goes. Nothing is taken out of use.
    rollback = install.partition("\n  failed:")[2]
    ordered(rollback, "Kmdf98Install rollback", "$Kmdf98New == 0", '$Kmdf98RouteWas == "microsoft"', "StrCpy $1 $Kmdf98Published",
            "Call Kmdf98RestoreSelection", "${If} $0 != \"\"", "Goto done", "$Kmdf98Upgrade == 1",
            '"Kmdf98Next" "${KMDFV_BUILD}"', '"Kmdf98Build" $Kmdf98Old', '"Kmdf98Replaced"', "Call Kmdf98Remove")
    if "Call Kmdf98DropBuild" in rollback.partition("${If} $Kmdf98New == 0")[0]:
        faults.append("Kmdf98Install's upgrade rollback must keep the new build for a retry")
    ordered(body(kmdf98, "Kmdf98RestoreSelection"), "Kmdf98RestoreSelection", "$Kmdf98RouteWas",
            '"Route"', "StrCmp $1 $Kmdf98RouteWas 0 bad", "$Kmdf98ActiveWas", '"ActiveBuild"', "StrCmp $1 $Kmdf98ActiveWas 0 bad", "Call Kmdf98FlushKey", "bad:")
    # Record 0123, section 9.2. The selection is flushed first; then decided
    # by it: a selected replaced build is the installed one again; a next
    # build published names its predecessor as replaced, unpublished it is
    # taken out of use unless this run installs it; the replaced build is
    # taken out of use (never the selected or installed one), the list
    # flushed before the replaced value goes; then every listed build.
    settle = body(kmdf98, "Kmdf98Settle")
    ordered(settle, "Kmdf98Settle", 'Push "${KMDF98_CONTROL}"\n    Call Kmdf98FlushKey', "${ElseIf} $0 != 0", "Goto kept", '"ActiveBuild"',
            "${AndIf} $5 == $7", 'Kmdf98Put settle_next "Kmdf98Next" $1 unwritten',
            'Kmdf98Put settle_build "Kmdf98Build" $5 unwritten', 'Kmdf98Drop "" settle_replaced "Kmdf98Replaced" unwritten',
            "${If} $5 == $2", '"Kmdf98Replaced" $1',
            '"Kmdf98Build" $2', "${ElseIf} $2 != $Kmdf98Incoming", "Call Kmdf98DropBuild", "StrCmp $0 \"\" 0 kept",
            "${AndIf} $7 != $Kmdf98Incoming", "${AndIf} $Kmdf98Defer != 1", "${If} $7 != $5", "${AndIf} $7 != $1", "Push $7\n      Call Kmdf98DropBuild",
            "StrCmp $0 \"\" 0 kept",
            'Push "${KMDF98_KIT}"\n      Call Kmdf98FlushKey', "Goto kept", 'retire_replaced "Kmdf98Replaced" unwritten',
            "Call Kmdf98Sweep", "StrCmp $0 \"\" 0 kept", 'Push "${KMDF98_KIT}"\n  Call Kmdf98FlushKey',
            "StrCmp $0 0 done", "unwritten:", "kept:", "Call AppendSetupLog")
    if settle.find("Call Kmdf98DropBuild") < settle.find("Call Kmdf98FlushKey"):
        faults.append("Kmdf98Settle must flush the selection before it takes a build out of use")
    regs = kmdf98.partition("!macro Kmdf98RegFunctions prefix\n")[2].partition("\n!macroend")[0]
    remfns = kmdf98.partition("!macro Kmdf98RemoveFunction prefix\n")[2].partition("\n!macroend")[0]

    def prefixed(text, name):
        match = re.search(r"^Function \$\{prefix\}" + name + r"\n(.*?)^FunctionEnd", text, re.M | re.S)
        if not match:
            faults.append("missing function ${prefix}" + name)
            return ""
        return match.group(1)
    ordered(prefixed(regs, "Kmdf98WriteRetired"), "Kmdf98WriteRetired read-back", '"Kmdf98Retired" $1', 'Push "${KMDF98_KIT}"\n    Push "Kmdf98Retired"', "Call ${prefix}Kmdf98ValueGone", "StrCmp $0 1 0 unwritten",
            'ReadRegStr $2 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired"', "StrCmp $2 $1 0 unwritten",
            "could not be written")
    # The rule (record 0123, section 9.2): Setup never deletes an image the
    # VxD opens by name; it only gives it to WININIT.INI's deletion at the
    # next start, reads the file again to confirm it, and logs a lost write.
    code = "\n".join(line for line in kmdf98.splitlines() if not line.lstrip().startswith(";"))
    if re.search(r'^\s*Delete\s+(?!/REBOOTOK)"[^"]*\.SYS"', code, re.M | re.I):
        faults.append("Setup must never delete a KMDF image (.SYS) itself")
    queue = prefixed(regs, "Kmdf98QueueFile")
    ordered(queue, "Kmdf98QueueFile", "Call ${prefix}Kmdf98Queued", "StrCmp $0 1 out", 'IfFileExists "$1" given',
            "StrCmp $0 0 0 +3\n      StrCpy $0 1\n      Goto out\n    StrCpy $0 0\n    Goto out", "given:",
            "!else", 'FileOpen $2 "$1" r', "IfErrors unheld", 'Delete /REBOOTOK "$1"', "FileClose $2", "!endif",
            "unheld:", "StrCpy $0 0", "Goto out", "confirm:",
            "Call ${prefix}Kmdf98Queued", "StrCmp $0 1 out", "Call ${prefix}AppendSetupLog", "StrCpy $0 0")
    if code.count("/REBOOTOK") != queue.count("/REBOOTOK"):
        faults.append("only Kmdf98QueueFile may give a file to the next start's deletion")
    queued_paths = re.findall(r'^\s*Push "([^"]*)"\n\s*Call (?:\$\{prefix\})?Kmdf98QueueFile$', code, re.M)
    if (len(re.findall(r"Call (?:\$\{prefix\})?Kmdf98QueueFile", code)) != len(queued_paths)
            or not queued_paths or any(not re.search(r"\\(?:WDFLDR|WDF01000)\.SYS$", x) for x in queued_paths)):
        faults.append("Kmdf98QueueFile must be given the build's images only")
    # Four answers: no file or no entry (0), deleted (1), moved or replaced
    # (2), unreadable (-1), the last line that names the file deciding; a read
    # that fails before the end of the file is unreadable.
    # (FileSeek answers -1 for a failure and sets no error flag.)
    ordered(prefixed(regs, "Kmdf98Queued"), "Kmdf98Queued read failure", "FileSeek $3 0 END $7",
            "StrCmp $7 -1 queued_bad", "FileSeek $3 0 SET $8", "StrCmp $8 0 0 queued_bad", "FileRead $3 $5",
            "IfErrors 0 queued_read", "FileSeek $3 0 CUR $8", "StrCmp $8 -1 queued_bad",
            "StrCmp $8 $7 queued_close queued_bad", "queued_bad:", "StrCpy $0 -1")
    ordered(prefixed(regs, "Kmdf98Queued"), "Kmdf98Queued unreadable", 'Push "${KMDF98_WININIT}"\n  Call ${prefix}WininitCopy\n  Pop $3',
            'StrCmp $3 "none" queued_out', "StrCpy $0 -1", 'StrCmp $3 "" queued_out', "FileOpen $3 $3 r", "IfErrors queued_out", "StrCpy $0 0")
    ordered(prefixed(regs, "Kmdf98Queued"), "Kmdf98Queued", "GetFullPathName /SHORT $2", 'FileOpen $3 $3 r',
            'StrCmp $5 "[rename]" 0 queued_line', "StrCpy $4 1", "StrCmp $4 1 0 queued_line", 'StrCmp $6 "=$1" queued_hit',
            'StrCmp $6 "$1=" queued_hit', 'StrCmp $6 "=$2" queued_hit', 'StrCmp $6 "$2=" queued_hit', "queued_hit:", "StrCpy $0 2", 'StrCmp $6 "NUL=" 0 queued_line', "StrCpy $0 1\n    Goto queued_line", "FileClose $3")
    # Taking a build out of use: listed first, its key gone, its images queued.
    ordered(prefixed(remfns, "Kmdf98DropBuild"), "Kmdf98DropBuild", "Call ${prefix}Kmdf98ListAdd",
            "Call ${prefix}Kmdf98ListHolds", 'StrCmp $0 "" listed', "StrCmp $3 0 0 out", "Call ${prefix}Kmdf98Sweep",
            'StrCmp $0 "" add out', "listed:", "Call ${prefix}Kmdf98WriteRetired", 'StrCmp $0 "" 0 out', "DeleteRegKey", "Call ${prefix}Kmdf98KeyExists",
            "${If} $0 != 0", "Goto out", '\\WDFLDR.SYS"\n  Call ${prefix}Kmdf98QueueFile',
            '\\WDF01000.SYS"\n  Call ${prefix}Kmdf98QueueFile')
    # Every listed build on every run: the installed one leaves the list, the
    # incoming one stays as it is, one whose images are gone loses its key,
    # folder and entry, and one whose images are there is queued again.
    ordered(prefixed(remfns, "Kmdf98Sweep"), "Kmdf98Sweep", '"Kmdf98Retired"', 'StrCmp $Kmdf98Removing 1 0 +2\n    StrCpy $1 ""', "StrCmp $6 $1 sweep_entry",
            "StrCmp $6 $Kmdf98Incoming sweep_next", 'IfFileExists "$2\\WDFLDR.SYS" sweep_there',
            'IfFileExists "$2\\WDF01000.SYS" sweep_there', "DeleteRegKey", "Call ${prefix}Kmdf98KeyExists",
            *('IfFileExists "$2\\%s" sweep_next' % leaf for leaf in ("WDFLDR.N16", "WDFLDR.O15", "WDF01000.N16", "WDF01000.O15")),
            'RMDir "$2"', "Goto sweep_entry", "sweep_there:", "StrCmp $Kmdf98Defer 1 sweep_next", '\\WDFLDR.SYS"\n      Call ${prefix}Kmdf98QueueFile',
            '\\WDF01000.SYS"\n      Call ${prefix}Kmdf98QueueFile', "Goto sweep_next",
            "sweep_entry:", "Call ${prefix}Kmdf98ListDrop", "Call ${prefix}Kmdf98WriteRetired")
    # A build whose images wait for the next start is refused before any write.
    for name, build in (("Kmdf95Preflight", "KMDF95"), ("Kmdf98Preflight", "KMDF98")):
        ordered(body(kmdf98, name), name + " pending", "StrCpy $Kmdf98Pending 0", 'Push "${%s_BUILD}"' % build,
                "Call Kmdf98BuildPending", "StrCpy $Kmdf98Pending 1", "${KMDF98_PENDING_TEXT}", "Return",
                "Call Kmdf98Owned")
    ordered(body(kmdf98, "Kmdf98BuildPending"), "Kmdf98BuildPending", '\\WDFLDR.SYS"\n  Call Kmdf98Queued',
            "StrCmp $0 0 0 pending", '\\WDF01000.SYS"\n  Call Kmdf98Queued', "StrCmp $0 0 done", "pending:",
            "StrCpy $0 1")
    # A build whose images are gone stays the record's while a move may put
    # one back at the next start.
    ordered(prefixed(remfns, "Kmdf98Sweep"), "Kmdf98Sweep moved back", 'IfFileExists "$2\\WDF01000.SYS" sweep_there',
            'Push "$2\\WDFLDR.SYS"\n    Call ${prefix}Kmdf98Queued\n    StrCmp $0 2 sweep_next\n    StrCmp $0 -1 sweep_next',
            'Push "$2\\WDF01000.SYS"\n    Call ${prefix}Kmdf98Queued\n    StrCmp $0 2 sweep_next\n    StrCmp $0 -1 sweep_next',
            "DeleteRegKey")
    # The incoming build is read again after the settling and right before
    # the selection is written.
    ordered(install, "Kmdf98Install pending again", "Call Kmdf98Settle", 'Push "${KMDFV_BUILD}"\n  Call Kmdf98BuildPending',
            "${KMDF98_PENDING_TEXT}", "Return", "install_get_route $Kmdf98RouteWas", 'Push "${KMDFV_BUILD}"\n  Call Kmdf98BuildPending',
            "Goto failed", '"ActiveBuild" "${KMDFV_BUILD}"')
    # An uninstall keeps the list past the kit's key; the next Setup in that
    # folder, or its removal, takes it over.
    # One subkey per kit folder; the handoff read back, a failed one kept as
    # the result, so that the uninstaller keeps the kit and its record.
    ordered(prefixed(regs, "Kmdf98LeftKeyOf"), "Kmdf98LeftKeyOf", "StrCpy $2 $1 1 $3", 'StrCmp $2 "\\" 0 +2',
            'StrCpy $2 "/"', 'StrCpy $0 "${KMDF98_LEFT}\\$0"')
    # One spelling of the folder, its short path (Windows 95 has no
    # GetLongPathName); the folder as written is still read.
    ordered(prefixed(regs, "Kmdf98LeftKey"), "Kmdf98LeftKey", "GetFullPathName /SHORT $1 $INSTDIR",
            "Call ${prefix}Kmdf98LeftKeyOf")
    ordered(prefixed(remfns, "Kmdf98KeepLeftover"), "Kmdf98KeepLeftover", '$1 == "retired"', "$2 != \"\"",
            "Call ${prefix}Kmdf98LeftKey", '$3 "Builds" $2', 'ReadRegStr $1 ${KMDF98_HROOT} $3 "Builds"',
            "${If} $1 != $2", 'StrCpy $KmdfResult "Setup could not keep', "Call ${prefix}AppendSetupLog")
    ordered(prefixed(remfns, "Kmdf98Adopt"), "Kmdf98Adopt", "Call ${prefix}Kmdf98LeftKey",
            "Call ${prefix}Kmdf98AdoptKey", "Push $INSTDIR\n  Call ${prefix}Kmdf98LeftKeyOf", "StrCmp $0 $1 +3",
            "Call ${prefix}Kmdf98AdoptKey")
    ordered(prefixed(remfns, "Kmdf98AdoptKey"), "Kmdf98AdoptKey", '$3 "Builds"', "Call ${prefix}Kmdf98ValueGone", "StrCmp $0 1 adopt_done", "Goto adopt_kept",
            "Call ${prefix}Kmdf98ListAdd", "Call ${prefix}Kmdf98ListHolds", 'StrCmp $0 "" 0 adopt_kept',
            "Call ${prefix}Kmdf98WriteRetired", 'StrCmp $0 "" adopt_next adopt_kept',
            '"Kmdf98Setup" "retired" adopt_unwritten', "DeleteRegKey ${KMDF98_HROOT} $3", "Call ${prefix}Kmdf98KeyExists",
            "StrCmp $0 0 0 adopt_unwritten", "adopt_unwritten:", "adopt_kept:", 'StrCpy $KmdfResult "Setup could not take over')
    # A takeover that fails stops each caller: the installation, the removal,
    # /REMOVE-KMDF and the uninstaller.
    for text, label in ((install, "Kmdf98Install"), (prefixed(remfns, "Kmdf98Remove"), "Kmdf98Remove")):
        if not re.search(r'Call (?:\$\{prefix\})?Kmdf98Adopt\n  StrCmp \$KmdfResult "" \+2\n    Return\n', text):
            faults.append(label + " must stop when a leftover cannot be taken over")
    if ("Call Kmdf98Adopt\n    ${If} $KmdfRemoveRequested == 1\n      Call KmdfMaintenanceResult\n    ${EndIf}\n"
            not in body(desktop, "RemoveDeselectedComponents")):
        faults.append("/REMOVE-KMDF must stop maintenance when a leftover cannot be taken over")
    if 'Call un.Kmdf98Adopt\n    ${If} $KmdfResult != ""\n      Abort "$KmdfResult"' not in desktop:
        faults.append("the uninstaller must stop when a leftover cannot be taken over")
    # The record's and the selection's values are read through Kmdf98Get,
    # which takes "" only for a value that is not there.
    getter = kmdf98.partition("!macro Kmdf98Get prefix tag var key name fail\n")[2].partition("!macroend")[0]
    ordered(getter, "Kmdf98Get", "ReadRegStr ${var}", 'StrCmp ${var} "" 0 kmdf98_got', "Call ${prefix}Kmdf98ValueGone",
            "StrCmp $0 1 0 ${fail}", "kmdf98_got_")
    decides = re.compile(r'^\s*ReadReg\w+ \S+ \$\{KMDF98_HROOT\} "\$\{KMDF98_(?:KIT|CONTROL)\}" "(?:Kmdf98(?:Build|Next|Retired|Replaced)'
                         r'|ActiveBuild|Route)"', re.M)
    for label, text in (("Kmdf98Settle", body(kmdf98, "Kmdf98Settle")), ("Kmdf98Owned", body(kmdf98, "Kmdf98Owned")),
                        *((name, prefixed(remfns, name)) for name in ("Kmdf98DropBuild", "Kmdf98Sweep", "Kmdf98AdoptKey",
                                                                       "Kmdf98KeepLeftover", "Kmdf98Remove"))):
        if decides.search(text):
            faults.append(label + " must read the record and the selection through Kmdf98Get")
    ordered(prefixed(remfns, "Kmdf98Remove"), "Kmdf98Remove ownership bits", '"Kmdf98Created"', "${If} ${Errors}",
            "Call ${prefix}Kmdf98ValueGone", "StrCmp $0 1 0 unread", "StrCpy $2 0")
    ordered(prefixed(remfns, "Kmdf98DropBuild"), "Kmdf98DropBuild log", "StrCpy $3 $0", '${If} "$3$0" == "11"',
            "its files go when Windows next starts", "${Else}", "the next run of Setup")
    # A build an interrupted upgrade replaced is listed, or the next build,
    # before this upgrade takes the replaced value for its own.
    ordered(install, "Kmdf98Install earlier replaced build", "StrCpy $Kmdf98Old $0", 'install_get_replaced $1 "${KMDF98_KIT}" "Kmdf98Replaced" unread',
            "Call Kmdf98ListAdd", "Call Kmdf98ListHolds", 'StrCmp $0 "" 0 unlisted', "Call Kmdf98WriteRetired",
            'StrCmp $0 "" 0 unlisted', 'Kmdf98Put install_next "Kmdf98Next" "${KMDFV_BUILD}" unwritten',
            'Kmdf98Drop "" install_replaced "Kmdf98Replaced" unwritten', "StrCpy $Kmdf98Upgrade 1", "Goto files",
            '"Kmdf98Replaced" $Kmdf98Old')
    if install.count("StrCmp $0 -2 unread") != 2:
        faults.append("Kmdf98Install must stop on ownership bits it cannot read")
    ordered(prefixed(remfns, "Kmdf98ReadRecord"), "Kmdf98ReadRecord", 'StrCpy $KmdfResult ""', '$Kmdf98Record "${KMDF98_KIT}" "Kmdf98Setup" record_unread',
            "Return", "record_unread:", 'StrCpy $KmdfResult "${KMDF98_UNREAD}"')
    # The destination gate is compiled before the payloads' own symbols.
    if "!ifdef KMDF_OWN_9X" not in desktop or desktop.find("!define KMDF_OWN_9X") < 0 or (
            desktop.find("!define KMDF_OWN_9X") > desktop.find("!ifdef KMDF_OWN_9X")):
        faults.append("KMDF_OWN_9X must be defined before CheckInstallDestination asks for it")
    systems = desktop[:desktop.find("Call un.Kmdf98Adopt")].rpartition('${If} $LevelSystem == "WIN95"')[2]
    if re.findall(r"\$\{OrIf\} (.*)", systems) != ['$LevelSystem == "%s"' % x for x in ("WIN95R2", "WIN98", "WIN98SE", "WINME")]:
        faults.append("the uninstaller must take over a KMDF leftover on Windows 95, 98 and Me only")
    ordered(body(kmdf98, "Kmdf98Owned"), "Kmdf98Owned both spellings", "Call Kmdf98LeftKey", "Push $INSTDIR\n  Call Kmdf98LeftKeyOf")
    # A rollback whose next-build write fails moves nothing more.
    # Over an earlier kit's pair: the prior selector recorded before the commit, and gone only after its read-back.
    ordered(install, "Kmdf98Install prior selector", "Call KmdfLegacyDetect", "Call Kmdf${KMDFV}Check", "$KmdfLegacyActive == 1", "Call KmdfLegacyWanted",
            '$KmdfLegacyPrior != ""', "StrCpy $Kmdf98Published 1", "Call KmdfLegacyBeforeCommit", 'WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrSize"',
            '"Route" "own"', "!insertmacro Kmdf98Tamper", "StrCmp $0 1 0 failed", "Call KmdfLegacyCommitted")
    ordered(rollback, "Kmdf98Install rollback next", 'Kmdf98Put rollback_next "Kmdf98Next" "${KMDFV_BUILD}" rollback_reported',
            'Kmdf98Put rollback_build "Kmdf98Build" $Kmdf98Old rollback_reported',
            'Kmdf98Drop "" rollback_replaced "Kmdf98Replaced" rollback_reported', "rollback_reported:",
            "Call Kmdf98FlushKey")
    # Every write and delete of the record on the paths that move a build's
    # ownership is checked (Kmdf98Put, Kmdf98Drop) before the next step.
    put = kmdf98.partition("!macro Kmdf98Put tag name value fail\n")[2].partition("!macroend")[0]
    drop_macro = kmdf98.partition("!macro Kmdf98Drop prefix tag name fail\n")[2].partition("!macroend")[0]
    ordered(put, "Kmdf98Put", "ClearErrors", "Kmdf98Faulted", 'WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}"',
            "kmdf98_put_${tag}:", "IfErrors ${fail}")
    ordered(drop_macro, "Kmdf98Drop", "ClearErrors", "Kmdf98Faulted", 'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}"',
            "Call ${prefix}Kmdf98ValueGone", "StrCmp $0 1 kmdf98_dropped_${tag}", "SetErrors",
            "kmdf98_drop_${tag}:", "IfErrors ${fail}", "kmdf98_dropped_${tag}:")
    ordered(prefixed(regs, "Kmdf98ValueGone"), "Kmdf98ValueGone", "RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, t r2,", "${If} $3 == 2", "StrCpy $0 1",
            "RegQueryValueExA(i r2, t r1", "StrCmp $3 2 0 +2", "StrCpy $0 1")
    raw = re.compile(r'^\s*(?:WriteRegStr|DeleteRegValue) \$\{KMDF98_HROOT\} "\$\{KMDF98_KIT\}"', re.M)
    for label, text in (("Kmdf98Settle", settle), ("Kmdf98Install rollback",
                        rollback.partition("$Kmdf98Upgrade == 1")[2].partition("${If} $Kmdf98New == 0")[0]),
                        ("Kmdf98Remove", prefixed(remfns, "Kmdf98Remove"))):
        if raw.search(text):
            faults.append(label + " must write and delete the record through Kmdf98Put and Kmdf98Drop")
    # The short form of a path whose file is gone: its nearest folder that is there.
    ordered(prefixed(regs, "Kmdf98Queued"), "Kmdf98Queued short", "queued_short:", 'IfFileExists "$4" 0 queued_up',
            'GetFullPathName /SHORT $2 "$4"', 'StrCpy $2 "$2$5"', "queued_up:", 'StrCmp $3 "\\" 0 queued_back',
            'StrCpy $5 "$3$5"', "Goto queued_short", "queued_short_done:")
    # An explicit removal whose removal of a removal's record fails is a
    # failure; on 95 the uninstaller's KMDF part, which can stop it, comes
    # before WinMM's removal.
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance explicit removal", "Call KmdfRemove",
            "Pop $Kmdf98Record", '${If} $KmdfRemoveRequested == 1\n      ${OrIf} $Kmdf98Record == "removing"',
            "Call KmdfMaintenanceResult")
    ordered(desktop[desktop.find('Section "Uninstall"'):], "uninstaller 95 order", "!insertmacro CloseInfo",
            "Call un.Kmdf98KeepLeftover", 'Abort "$KmdfResult"', "Call un.Winmm95Retire")
    ordered(install, "Kmdf98Install adopt", "Call Kmdf98Adopt", "Call Kmdf98Settle")
    ordered(prefixed(remfns, "Kmdf98Remove"), "Kmdf98Remove adopt", "Call ${prefix}Kmdf98Adopt", '"Kmdf98Build"')
    uninstall_text = desktop[desktop.find('Section "Uninstall"'):]
    ordered(uninstall_text, "uninstaller leftover", "Call un.Kmdf98Adopt", 'Call un.Kmdf98ReadRecord\n  ${If} $KmdfResult != ""\n    Abort "$KmdfResult"', "Call un.KmdfRemove",
            "${If} $Kmdf98Record != \"\"\n      Call un.Kmdf98KeepLeftover\n      ${If} $KmdfResult != \"\"\n        Abort", 'DeleteRegKey HKLM "${ARP}"')
    # A run that installs KMDF leaves a removal's record to its own section.
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance removal record ticked",
            '${If} $Kmdf98Record != "retired"\n  ${AndIf} $Kmdf98Record != "removing"\n    Goto removal_done\n  ${EndIf}\n'
            '  ${IfNot} ${SectionIsSelected} ${SecKmdf}\n', "Push $Kmdf98Record\n    Call KmdfRemove\n    Pop $Kmdf98Record", 'removal_done:')
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance leftover", "Call Kmdf98Adopt",
            "Call Kmdf98ReadRecord\n  Call KmdfMaintenanceResult", '$Kmdf98Record != "retired"')
    ordered(body(kmdf, "KmdfPreflight"), "KmdfPreflight pending", "${If} $KmdfExplicit == 1",
            "${OrIf} $Kmdf98Pending == 1", "SetErrorLevel 2")
    ordered(install, "Kmdf98Install pending", "${If} $Kmdf98Error != \"\"", "${OrIf} $Kmdf98Pending == 1",
            "was not installed", 'StrCpy $Kmdf98Incoming "${KMDFV_BUILD}"', "Call Kmdf98Settle")
    # /REMOVE-KMDF is accepted beside a removal's record, and every run takes
    # that record further.
    ordered(body(kmdf, "KmdfConfigure"), "KmdfConfigure removal record", "$KmdfRemoveRequested == 1", 'StrCpy $0 ""',
            '$KmdfOwnArch == "x86-98"', '"Kmdf98Setup"', "${ElseIf} $KmdfInstalled == \"\"", '${AndIf} $0 != "retired"', "Call InvalidKmdf")
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance removal record", "Call Kmdf98ReadRecord",
            '${If} $Kmdf98Record != "retired"', "Call KmdfRemove", '$KmdfOwnArch != "x86-95"')
    keys = re.search(r"^Function \$\{prefix\}Kmdf98KeyExists\n(.*?)^FunctionEnd", kmdf98, re.M | re.S)
    ordered(keys.group(1) if keys else "", "Kmdf98KeyExists", "${If} $0 == 0", "StrCpy $0 1",
            "${ElseIf} $0 == 2", "StrCpy $0 0", "${Else}", "StrCpy $0 -1")
    # A key that cannot be read counts as there; the listed builds are the
    # record's in every state of it.
    owned = body(kmdf98, "Kmdf98Owned")
    ordered(owned, "Kmdf98Owned no build", '${If} $R2 == ""', '${OrIf} $R2 == "retired"', '${OrIf} $R3 == ""',
            'StrCmp $R7 "" 0 bad', '$R6 != "microsoft"', "Goto bad", 'StrCpy $R3 ""', "${Else}",
            '$R6 != "own"', '$R6 != "microsoft"', "Goto bad")
    if 'StrCpy $R5 ""' in owned:
        faults.append("Kmdf98Owned must keep the listed builds the record's in every state of it")
    ordered(owned, "Kmdf98Owned", '"Kmdf98Next"', '"Kmdf98Retired"',
            "$R7 != $R3", "Call Kmdf98ListHas", "${If} $R0 != $R3", "Call Kmdf98ListHas",
            "Call Kmdf98KeyExists", "StrCmp $0 0 0 foreign_key", "!insertmacro Kmdf98CutFolder 98",
            "!insertmacro Kmdf98CutFolder 95")
    ordered(owned, "Kmdf98Owned leftover", '"Kmdf98Replaced"', "Call Kmdf98LeftKey",
            'ReadRegStr $0 ${KMDF98_HROOT} $0 "Builds"', 'StrCpy $R5 "$R5,$0"')
    # Without a record a file there is Setup's by its bytes only (issue 0047).
    cut = kmdf98.partition("!macro Kmdf98CutFolder variant\n")[2].partition("!macroend")[0]
    for stem, size in (("WDFLDR", "LDR"), ("WDF01000", "LIB")):
        if "!insertmacro Kmdf98CutFile %s.SYS ${KMDF${variant}_%s_SIZE} ${KMDF${variant}_%s_SHA}\n" % (stem, size, size) not in cut:
            faults.append("Kmdf98CutFolder must compare %s.SYS with this kit's" % stem)
    for name in ("WDFLDR.O15", "WDF01000.O15"):
        if 'IfFileExists "$INSTDIR\\KMDF\\$R0\\%s" bad' % name not in owned:
            faults.append("Kmdf98Owned must refuse an unrecorded folder holding " + name)
    # The 98 family's service, library registration and PELDR fields are
    # written only under its own !if: Windows 95 has none of them.
    for text, label in ((install, "Kmdf98Install"), (values, "Kmdf98Values")):
        only98 = False
        for line in text.splitlines():
            stripped = line.strip()
            if stripped == '!if "${KMDFV}" == "98"':
                only98 = True
            elif stripped in ("!else", "!endif"):
                only98 = False
            elif not only98 and re.search(r"\$\{KMDF98_(?:SERVICE|VERSIONS|LDR_ENTRY|LDR_IMAGE|LIB_ENTRY"
                                          r"|LIB_IMAGE|MADE_SERVICE|MADE_LIBRARY)\}", line):
                faults.append("%s: %s must be the 98 family's only" % (label, stripped))
    if install.count("!insertmacro Kmdf98Flush") < 6:
        faults.append("Kmdf98Install must flush the kit, service, mapping, build and control keys")
    tail = install[install.find('"Kmdf98Setup" "installed"'):install.find("SetRebootFlag true")].partition("!insertmacro Kmdf98Flush")[2]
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
        # An earlier kit's Route = microsoft stays: setup_kmdf_legacy.nsh deletes
        # it once the pair is settled. The list probe answers in $7, so $0 still holds the Route value.
        ordered(text, "Kmdf98Remove selection", 'StrCmp $1 $7 selection_ours', "Call ${prefix}Kmdf98ListHas", "StrCpy $6 $0",
                'remove_get_route2 $0 "${KMDF98_CONTROL}" "Route" unread', "StrCmp $6 1 selection_ours")
        ordered(text, "Kmdf98Remove microsoft", "selection_ours:", 'StrCmp $0 "microsoft" 0 +3', 'StrCpy $0 ""', "Goto route_done",
                'StrCmp $0 "own" 0 route_done', 'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"', "route_done:",
                'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"')
        # The selection is flushed before any image goes; every recorded build goes.
        ordered(text, "Kmdf98Remove", '"Route"', '"ActiveBuild"', "StrCmp $0 -1 selection_kept",
                'Call ${prefix}Kmdf98FlushKey', "StrCmp $0 0 0 selection_kept",
                "Push $3\n    Call ${prefix}Kmdf98DropBuild", "Push $4\n    Call ${prefix}Kmdf98DropBuild",
                "Push $7\n    Call ${prefix}Kmdf98DropBuild",
                'remove_get_retired2 $5 "${KMDF98_KIT}" "Kmdf98Retired" unread\n  next_listed:',
                "Call ${prefix}Kmdf98ListFirst", "Call ${prefix}Kmdf98DropBuild\n    StrCmp $0 \"\" next_listed kept_reason",
                '"Kmdf98Setup"', '"KmdfRegistrationMissing" record_unwritten', 'final_setup "Kmdf98Setup" record_unwritten',
                "record_unwritten:")
        # The 98 family's registration is read back as gone before its bits go.
        ordered(text, "Kmdf98Remove registration", 'DeleteRegValue ${KMDF98_HROOT} "${KMDF98_VERSIONS}\\1" "Service"',
                'ReadRegStr $6 ', "Call ${prefix}Kmdf98ValueGone", '${ElseIf} $6 == "WkWdf01000"', "${If} $0 != 1", "Goto kept_reason", 'DeleteRegKey ${KMDF98_HROOT} "${KMDF98_SERVICE}"',
                "Call ${prefix}Kmdf98KeyExists", "${If} $0 != 0", "Goto kept_reason", '"Kmdf98Created"')
        # Every build the record names is taken out of use; the record then
        # keeps only its list, for the runs after the next start.
        ordered(text, "Kmdf98Remove builds", 'StrCpy $Kmdf98Incoming ""', 'Kmdf98Put remove_mark "Kmdf98Setup" "removing" record_unwritten', "StrCpy $Kmdf98Removing 1", "Push $3\n    Call ${prefix}Kmdf98DropBuild",
                "Push $4\n    Call ${prefix}Kmdf98DropBuild", '"Kmdf98Build"', '"Kmdf98Next"', '"Kmdf98Replaced"',
                "Call ${prefix}Kmdf98Sweep", "record:", '"Kmdf98Retired"', "${If} $1 != \"\"",
                'remove_retired "Kmdf98Setup" "retired" record_unwritten', "Goto done")
    if "/REBOOTOK" in remfns:
        faults.append("Kmdf98Remove must queue images through Kmdf98QueueFile only")
    if re.search(r"Call (?:\$\{prefix\})?KmdfStage|KmdfHelper", kmdf98):
        faults.append("setup_kmdf98.nsh must never stage or run WKWDFX")
    # The NT folder-identity check cannot run on the 98 family (error 87).
    ordered(body(kmdf, "KmdfCheckDestination"), "KmdfCheckDestination", '$KmdfOwnArch == "x86-98"',
            '$KmdfOwnArch == "x86-95"', "Return", "CreateFile")
    ordered(body(kmdf, "KmdfInstall"), "KmdfInstall", '$KmdfOwnArch == "x86-98"', "Call Kmdf98Install",
            '$KmdfOwnArch == "x86-95"', "Call Kmdf95Install", "Call KmdfInstallOwn")
    # Windows 95's KMDF never raises the WDM level (record 0123, section 5).
    if "x86-95" in body(kmdf, "KmdfUpdateLevel600"):
        faults.append("KmdfUpdateLevel600 must not raise the WDM level on Windows 95")
    ordered(body(kmdf, "KmdfAvailable"), "KmdfAvailable 95", "!ifdef KMDF_OWN_95", '$LevelSystem == "WIN95"',
            '$LevelSystem == "WIN95R2"', 'StrCpy $KmdfOwnArch "x86-95"')
    removal = re.search(r"^Function \$\{prefix\}KmdfRemove\n(.*?)^FunctionEnd", kmdf, re.M | re.S)
    if not removal:
        faults.append("missing function ${prefix}KmdfRemove")
    else:
        ordered(removal.group(1), "KmdfRemove", 'Call ${prefix}Kmdf98ReadRecord\n  StrCmp $KmdfResult "" +2\n    Return', "Call ${prefix}Kmdf98Remove",
                "Call ${prefix}KmdfStage")
    # After every removal refusal (a refused maintenance changes nothing),
    # before any supplement or level change.
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance", "Call Kmdf98ReadRecord",
            '$KmdfOwnArch != "x86-95"', "Call KmdfRemove", "Call Wdm600Remove", "Call Wdm120Remove")
    uninstall = desktop[desktop.find('Section "Uninstall"'):]
    ordered(uninstall, "uninstaller", "Call un.Kmdf98ReadRecord", "$Kmdf98Record != \"\"", "Call un.KmdfRemove",
            "Call un.Remove98Supplement")
    ordered(desktop, "payload", "!define KMDF_OWN_98", '!include "../build/KMDF98/KMDF98.NSH"',
            "!ifdef L95", "!define KMDF_OWN_95", '!include "../build/KMDF95/KMDF95.NSH"',
            '!define KMDF95_LOADER "${KMDF_X86_PAIR_LOADER}"', '!define KMDF95_LIBRARY "${KMDF_X86_PAIR_LIBRARY}"',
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
        ("recognize an earlier kit by the uninstall record", maintenance, (
            'Ndis620', '!insertmacro KitReadValue Str $0 "${ARP}" "UninstallString" refuse',
            '!insertmacro KitReadValue Str $1 "${ARP}" "InstallLocation" refuse',
            "StrCmpS $0 '$\\\"$1\\UNINST.EXE$\\\"' 0 refuse",
            'StrCmpS $0 "${KIT_DISPLAY_NAME}" 0 refuse',
            'StrCmpS $0 "${KIT_VERSION}" current_version', '!insertmacro KitEarlier $0 "" earlier_version\n  Goto versionless\n',
            'earlier_version:', r'StrCmp $1 "$WINDIR\WINWDM" 0 refuse', 'StrCpy $UpgradeFrom $0\n  Goto current_version',
            'current_version:', 'Call ReadDesktopReceipt', r'StrCmpS $R1 "pending$\r$\n" repair',
            'StrCmp $UpgradeFrom "" 0 owned', r'IfFileExists "$1\UNINST.EXE" owned',
            'repair:', 'StrCpy $RepairInstall 1')),
        ("redirect the NT 4.0 wizard installation", maintenance, (
            r'IfFileExists "$WINDIR\WINWDM\KIT.ID" wizard', 'wizard:', 'Push "' + nt4_message + '"',
            'Call AppendSetupLog', 'MessageBox MB_OK|MB_ICONSTOP "' + nt4_message + '" /SD IDOK',
            'SetErrorLevel 2', 'Abort')),
        ("normalize an earlier receipt and retain its last W line", function(desktop, "ReadDesktopReceipt"), (
            r'StrCmpS $R0 "${KIT_VERSION}$\r$\n" receipt_version',
            r'!insertmacro KitEarlier $R0 "$\r$\n" receipt_version', 'Goto invalid', 'receipt_version:',
            'StrCpy $ReceiptVersion $R0 -2', r'StrCpy $R0 "${KIT_VERSION}$\r$\n"',
            'StrCpy $ReceiptWdmMax $R4')),
        ("run preflight, put a 98 supplement back, then publish the uninstaller before changing the payload", base, (
            'Call PreflightUpgrade', 'Call ConverterFind', 'Call Recover98Supplement', 'Call UpgradeUninstaller',
            'IfErrors maintenance_failed', 'Call Upgrade95Vxd', 'Call RefreshDesktopTools')),
        ("check running programs, free space and both queues before writing", upgrade, (
            'Function PreflightUpgrade',
            r'UpgradeCheckWritable "$INSTDIR\HOSTCTL.EXE"',
            r'UpgradeCheckWritable "$INSTDIR\HOST\HOSTCTL.EXE"',
            'Call UpgradeCheckSpace', 'Call UpgradeCheckRenameQueue',
            'WININIT.INI', 'Call WininitCopy', 'StrCmp $R7 "none" empty_ini', 'StrCmp $R7 "" failed',
            'GetPrivateProfileSectionA', 'PendingFileRenameOperations')),
        ("verify the staged bytes after flushing", function(upgrade, "UpgradeStageFile") + function(upgrade, "UpgradeCheckStage"), (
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
        ("replace the system's drivers before the kit's copies that tell whose they are", function(desktop, "SystemHostOwned") + function(desktop, "RefreshKitDrivers"), (
            '"HostService"', 'Call HostServiceImage', '${If} $0 != "${HOST_IMAGE}"', 'StrCpy $SystemOwned ""',
            'Call SystemHostOwned',
            'RefreshSystemDriver "../build/WDMHOST.SYS" WDMHOST RDCWDMH $SystemOwned drivers_failed',
            'RefreshSystemDriver "../build/STREAM.SYS" STREAM RDCSTRM "" drivers_failed',
            r'RefreshDriver "../build/WDMHOST.SYS" "$INSTDIR\HOST" WDMHOST SYS drivers_failed',
            r'RefreshDriver "../build/STREAM.SYS" "$INSTDIR\HOST" STREAM SYS drivers_failed',
            'WAVETEST EXE drivers_failed', r'UpgradePayload "../build/WDMWAVE.DLL" "$INSTDIR\HOST" WDMWAVE DLL drivers_failed', 'NTSVC EXE drivers_failed', 'Call RefreshBaseDriver', 'IfErrors drivers_failed',
            '${If} $UpgradeFrom != ""', 'SetRebootFlag true', '${If} $LevelSystem == "WIN95"', '"$INSTDIR" KS drivers_failed',
            '"$INSTDIR" STREAM drivers_failed', '"$INSTDIR" PORTCLS drivers_failed', 'Call Winmm95Refresh',
            'IfErrors winmm95_copy_kept', 'WDMWAV16 DRV drivers_failed', 'drivers_failed:', 'SetErrors')),
        ("look at a host with Start 0 under the mutex of its start, and stop when it cannot be read", function(upgrade, "HostSideOn"), (
            '"RDC-WDMHOST-Start"', 'WaitForSingleObject', 'Goto failed', 'Call HostServiceRead', 'IfErrors failed',
            'StrCmp $0 "0" 0 unneeded', 'failed:', 'Call HostSideUnlock', 'SetErrors')),
        ("have Windows swap a Windows 95 class driver at its next start", function(upgrade, "UpgradeQueueFile"), (
            'IfFileExists "$UpgradeLive" 0 publish', 'Call UpgradeStageQueued', 'StrCmp $0 1 stage', 'Call SameFiles',
            'Call UpgradeStageFile', 'IfErrors failed', 'Call UpgradeStageQueued', 'Rename /REBOOTOK "$UpgradeStage" "$UpgradeLive"',
            'confirm:', 'Call UpgradeStageQueued', 'StrCmp $0 1 0 failed', 'SetRebootFlag true', 'publish:', 'Call UpgradeKitFile')),
        ("extract no driver over the ones an upgrade has just placed", base, (
            'Call RefreshKitDrivers', '${If} $UpgradeFrom != ""', '${Else}',
            'TargetDriver NT3 SYS', 'File "../build/NT3/NTSVC.EXE"', 'File "../build/WDMHOST.SYS"',
            'File "../build/WDMWAVE.DLL"', '${EndIf}',
            '${If} $UpgradeFrom == ""', 'File "../build/WIN95/PORTCLS.SYS"', 'File "../build/STREAM.SYS"',
            '${If} $UpgradeFrom == ""', 'File "../build/WIN95/KS.SYS"',
            '${If} $UpgradeFrom == ""', 'Call Winmm95Refresh', 'File "../build/WIN95/WDMWAV16.DRV"')),
        ("go on from an uninstall record a run was cut in", maintenance, (
            '${AndIf} $1 == "$WINDIR\\WINWDM"', '"UninstallString" refuse', 'StrCmp $2 2 0 refuse',
            '"DisplayVersion" refuse', 'StrCmp $2 2 cut_record', '!insertmacro KitEarlier $0 "" cut_record\n    Goto refuse',
            'Call ReadDesktopReceipt', 'StrCmp $ReceiptVersion "" refuse record_absent')),
        ("replace a system driver only when it is the kit's", upgrade.partition("!macro RefreshSystemDriver ")[2].partition("!macroend")[0], (
            '!insertmacro SystemPaths ${stem} ${stage}', 'Call SystemWanted\n    IfErrors ${failure}',
            'StrCmp $SystemFound 1 refresh_${stem}', 'Call AppendSetupLog', 'Goto left_${stem}', 'refresh_${stem}:',
            '${If} $HostSideSame == 1', 'Call SystemCopy', '${If} $SystemFound == 1', 'Delete "$UpgradeStage"',
            'Call UpgradeSystemFile', 'IfErrors ${failure}')),
        ("check the names it needs in the system's folder before the first write", base, (
            'Call PreflightUpgrade', 'Call CheckSystemNames\n      IfErrors maintenance_failed', 'Call UpgradeUninstaller')),
        ("bring a file into the system's folder whole and over no other", function(upgrade, "SystemPlace"), (
            r't "$INSTDIR\HOST\WDMHOST.N16", i 1)', 'FlushSetupPath', 'Call SameFiles', 'IfErrors failed',
            't "$SystemName", i 8)', 't "$SystemName", i 0)')),
        ("replace a staged name in the system's folder only when it is the kit's", function(upgrade, "UpgradeSystemFile"), (
            'Call SystemCopy', '${If} $SystemFound == 1\n      Delete "$UpgradeStage"', 'StrCmp $SystemFound 0 failed',
            'Delete "$UpgradeStage"', 'Call SystemPlace', 'IfErrors failed',
            'Call UpgradeCheckStage\n  IfErrors failed\n  Call UpgradePublishFile')),
        ("say whether the driver is this run's or a stage put back", function(upgrade, "UpgradeSystemFile"), (
            'StrCpy $SystemMade ""', 'MoveFileExA(t "$UpgradeStage", t "$UpgradeLive"', 'StrCmp $0 1 0 failed\n    StrCpy $SystemMade 0',
            'Call SystemPlace\n  IfErrors failed\n  ${If} $SystemMade == ""\n    StrCpy $SystemMade 1')),
        ("write over the second copy of the host only when it is the kit's", function(upgrade, "HostSideOn"), (
            'Call SystemCopy\n  StrCmp $SystemFound 0 failed\n  Delete "${HOST_SIDE_FILE}"', 'Call SystemPlace')),
        ("delete the second copy of the host only when it is the kit's", function(upgrade, "HostSideOff"), (
            'StrCmp $HostSideKeep 1 done', 'Call SystemCopy\n  StrCmp $SystemFound 1 0 done\n  Delete "${HOST_SIDE_FILE}"')),
        ("remove from the system's folder only what is the kit's", upgrade.partition("!macro RemoveHostStages ")[2].partition("!macroend")[0], (
            r'drivers\RDCSTRM.N16"', 'Call un.SystemCopy\n    ${If} $SystemFound == 1\n      Delete "$R8"',
            r'drivers\RDCWDMH.N16"', 'Call un.SystemCopy\n    ${If} $SystemFound == 1\n      Delete "$R8"',
            '"${HOST_SIDE_FILE}"', 'Call un.SystemCopy\n    StrCmp $SystemFound 1 0 host_side_kept',
            '      Delete "${HOST_SIDE_FILE}"\n')),
        ("look at those names while the kit's copies in HOST are there", desktop.partition('Section "Uninstall"')[2], (
            'RemoveHostStages "/REBOOTOK"', r'Delete /REBOOTOK "$INSTDIR\HOST\WDMHOST.SYS"', r'Delete /REBOOTOK "$INSTDIR\HOST\STREAM.SYS"')),
        ("take a system driver for the kit's by its bytes or Setup's mark", function(upgrade, "SystemWanted"), (
            '${IfNot} ${FileExists} "$UpgradeLive"', 'StrCmp $SystemOwned 1 done', 'Call SystemCopy',
            r'CopyFileA(t "$UpgradeLive", t "$PLUGINSDIR\SYSTEM.CUR"', '${If} $0 != 1', 'SetErrors', 'StrCmp $SystemOwned 1 done',
            r'StrCpy $R8 "$PLUGINSDIR\SYSTEM.CUR"', 'Call SystemCopy')),
        ("ask for the names only where the refresh or a repair needs them",
         function(desktop, "CheckSystemNames") + upgrade.partition("!macro CheckSystemNames ")[2].partition("!macroend")[0], (
            '${If} $Maintenance != 1\n  ${AndIf} $UpgradeFrom == ""\n    StrCpy $SystemRefresh 0',
            'Call SystemHostOwned', '${If} $RepairInstall != ""', '${AndIf} $RecoveredHost == "1"', 'StrCpy $SystemOwned 1',
            '${ElseIf} $SystemRefresh == 0\n    Goto checked',
            'WDMHOST RDCWDMH taken failed', 'StrCmp $SystemRefresh 1 0 checked', 'StrCpy $SystemOwned ""', 'STREAM RDCSTRM taken failed',
            'Call SystemWanted', 'IfErrors ${failure}', 'StrCmp $SystemFound 1 0 names_${stem}', 'StrCmp $SystemFound 0 ${taken}',
            '${AndIf} $SystemRefresh == 1\n    Call HostServiceRead')),
        ("accept an earlier kit's host image in an upgrade", function(desktop, "PreflightWindows7"), (
            'IfErrors 0 repair_checked', 'StrCmp $UpgradeFrom "" repair_image', 'Call CheckInstalledHostImage',
            'IfErrors repair_image', 'IfErrors 0 image_checked', 'StrCmp $UpgradeFrom "" earlier', 'Call SameFiles',
            'IfErrors earlier', 'image_checked:')),
        ("take back what Windows would still put in place, before the files go", desktop.partition('Section "Uninstall"')[2], (
            '!insertmacro RemoveQueuedDrivers', r'Delete /REBOOTOK "$INSTDIR\PORTCLS.SYS"', r'Delete /REBOOTOK "$INSTDIR\KS.SYS"')),
        ("remove the staged driver names before the HOST folder", desktop.partition('Section "Uninstall"')[2], (
            'RemoveHostStages "/REBOOTOK"', r'RMDir /REBOOTOK "$INSTDIR\HOST"')),
        ("switch only after verifying the inactive Windows 95 slot", win95, (
            'Call CheckUpgrade95Registration', 'Upgrade95Compare W100', 'Upgrade95Compare W120',
            'Upgrade95Level 15 ', 'Upgrade95Level 16 ', 'recorded_level:',
            'StrCpy $UpgradeStage $UpgradeLive', 'StrCpy $UpgradeStage "$5.N16"', 'Call UpgradeStageFile',
            'IfErrors failed', 'Push "$5"', 'Push "386"', 'Call PlaceVxd', 'IfErrors in_use named_other',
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
                  + legacy_gate_source(scripts["setup_kmdf_legacy.nsh"])
                  + converter_source(source) + converter_apart_source(scripts) + no_desktop_shortcuts(scripts) + upgrade_source(scripts)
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
                              r"$PLUGINSDIR\HOSTCTL.EXE", r"$PLUGINSDIR\INFO.EXE",
                              r"$PLUGINSDIR\W100.386", r"$PLUGINSDIR\W105.386",
                              r"$PLUGINSDIR\W110.386", r"$PLUGINSDIR\W120.386",
                              r"$PLUGINSDIR\rdcsha.dll"}
                 # The driver files RefreshKitDrivers compares and places.
                 or oname[len("$PLUGINSDIR\\"):] in {
                     "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS", "WDMHOST.SYS", "STREAM.SYS", "WDMWAVE.DLL",
                     "WAVETEST.EXE", "NTSVC.EXE", "PORTCLS.SYS", "KS.SYS"}]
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


def dummy_kmdf95_nsh():
    """A syntactically complete KMDF95.NSH for the dummy compile."""
    lines = ["!define KMDF95_BUILD K0000000"]
    for short in ("LDR", "LIB"):
        lines += ["!define KMDF95_%s_SIZE 1" % short, "!define KMDF95_%s_SHA %s" % (short, "0" * 64)]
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
        names.update("detect/WKDCNG%02d.SYS" % number for number in range(12))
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
            elif name == "KMDF95/KMDF95.NSH":
                f.write(dummy_kmdf95_nsh())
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
