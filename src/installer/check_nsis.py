"""Compile the desktop and standalone WPA installers and read what they pack
(docs/roadmap.md, task 7.4; docs/testing/installer-compile-check.md).

    python3 installer/check_nsis.py [--makensis PATH] [--build DIR]
                                    [--scratch DIR] [--keep] [--dummy]

makensis on Windows refuses the script's forward-slash File paths
(question 239's decision (a)); on Linux it reads them, and the Linux build is
the one README.md runs. So on Windows this check compiles a scratch copy of
installer/desktop.nsi whose quoted "../" paths are rewritten to backslashes,
and it fails if the tracked script itself has a backslash there, since the
Linux build must keep reading it. The scratch tree links the build folder and
src/resources and src/ndis, so every file packed is the one the build made.
It is always a uniquely named folder the check makes: with --scratch, a child
of that folder, so files the caller keeps there are never removed; --keep
leaves the child for reading.

The standalone WPA setup is built first, followed by the desktop installer
plain, with WITH_NDIS, and with both WITH_NDIS and WITH_WPA. --dummy creates
stand-in inputs in the scratch child, including WKWPA.EXE, WKWPASVC.EXE and
WPADET.EXE. These are not programs or release images. The standalone setup
then replaces its stand-in before the desktop build packs it.

Each output installer is read back: its zlib blocks are inflated and each
File line of the compiler's -V4 log is held to the built file of that name,
size and SHA-256. Any file packed from something other than the build, and a
compile that fails, is a failure; the exit is 1.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
BUILDS = (("wpa-setup", (), "wpasetup.nsi"),
          ("plain", (), "desktop.nsi"),
          ("ndis", ("-DWITH_NDIS",), "desktop.nsi"),
          ("wpa", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"))
PREFIX = "winwdm-nsis-"
SIGNATURE = b"NullsoftInst"
FILE_LINE = re.compile(r'^File: "([^"]+)"(?:->"([^"]*)")? \[compress\] (\d+)(?:/(\d+))?\s+bytes',
                       re.MULTILINE)
PATH = re.compile(r'"(\.\./[^"]*)"')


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
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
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
    for name in ("build", "resources", "ndis"):
        path = os.path.join(scratch, name)
        try:
            if os.path.islink(path):
                os.unlink(path)
            elif os.name == "nt" and os.path.isdir(path):
                os.rmdir(path)
        except OSError:
            pass
    shutil.rmtree(scratch, ignore_errors=True)


def prepare(scratch, build):
    installer = os.path.join(scratch, "installer")
    os.makedirs(installer)
    for script in ("desktop.nsi", "wpasetup.nsi"):
        text = open(os.path.join(HERE, script), "rb").read().decode("latin-1")
        if re.search(r'"\.\.\\', text):
            fail("tracked installer/%s has a backslash in a quoted relative path" % script)
        if os.name == "nt":
            text = PATH.sub(lambda m: '"' + m.group(1).replace("/", "\\") + '"', text)
        with open(os.path.join(installer, script), "wb") as f:
            f.write(text.encode("latin-1"))
    for header in ("winmm95.nsh", "setup_levels.nsh", "setup_system.nsh",
                   "setup_level_data.nsh", "kit_version.nsh"):
        shutil.copyfile(os.path.join(HERE, header), os.path.join(installer, header))
    link(build, os.path.join(scratch, "build"))
    link(os.path.join(SRC, "resources"), os.path.join(scratch, "resources"))
    link(os.path.join(SRC, "ndis"), os.path.join(scratch, "ndis"))
    os.makedirs(os.path.join(build, "DESKTOP", "WPA"), exist_ok=True)


def compile(makensis, scratch, defines, script):
    cmd = [makensis, "-V4"] + list(defines)
    cmd.append(os.path.join("installer", script))
    try:
        p = subprocess.run(cmd, cwd=scratch, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except FileNotFoundError:
        return 127, "makensis is not installed or not on PATH"
    return p.returncode, p.stdout.decode("latin-1")


def blocks(path):
    """The installer's data blocks, in the order it holds them: a block whose
    size word has the high bit set is deflated, one without is stored."""
    data = open(path, "rb").read()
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
    writes = 0
    ini_writes = 0
    base_writes = 0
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
                writes += 1
                if "Uninstall\\WdmKit\\WdmApproximate=1" not in line:
                    faults.append("supplement WdmApproximate is not 1 in the kit settings key")
            elif section and '"-WINWDM base"' in section:
                base_writes += 1
                if "Services\\WDMHOST\\WdmApproximate=1" not in line and \
                        "Uninstall\\WdmKit\\WdmApproximate=1" not in line:
                    faults.append("unexpected base WdmApproximate write")
            elif section == maintenance:
                if not line.endswith((r"Uninstall\WdmKit\WdmApproximate=1",
                                      r"Services\WDMHOST\WdmApproximate=1",
                                      r"Services\WDMHOST\WdmApproximate=0")):
                    faults.append("unexpected maintenance WdmApproximate write")
            else:
                faults.append("WdmApproximate written outside its install section")
        if line.startswith("WriteINIStr:") and "WdmApproximate" in line:
            if section != maintenance:
                ini_writes += 1
            if section != maintenance and (not section or '"-WINWDM base"' not in section):
                faults.append("the Windows 95 INI write is outside the base section")
            if "SYSTEM.INI" not in line or "WINWDM" not in line or "WdmApproximate" not in line:
                faults.append("the Windows 95 INI write is not SYSTEM.INI's [WINWDM]")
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
    if writes != 1:
        faults.append("compiled installer needs one WdmApproximate write")
    if base_writes != 2:
        faults.append("compiled installer needs the NT host opt-in and Windows 95 ownership record")
    if ini_writes != 1:
        faults.append("compiled installer needs one WdmApproximate INI write")
    if vxd_writes != 1:
        faults.append("compiled installer needs one write of the supplement's VxD key")
    flags = section_flags(header)
    if APPROXIMATE not in flags:
        faults.append("the compiled header has no approximate WDM section")
    elif flags[APPROXIMATE] & SF_SELECTED:
        faults.append("approximate WDM section is selected by default")
    return faults


def maximum_level_options(log, with_ndis):
    """Check the destinations and values emitted for the legacy ceilings."""
    host = r"HKLM\System\CurrentControlSet\Services\WDMHOST"
    arp = r"HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
    ini = r"$WINDIR\SYSTEM.INI"
    base = 'Section: "-WINWDM base"'
    ndis = 'Section: "NDIS layer (optional)" ->(SecNdis)'
    uninstall = 'Section: "Uninstall"'
    cleanup = 'Function: "NdisCleanup"'
    expected = {
        base: [
            f"WriteRegDWORD: {host}\\WdmMaxLevel=$WdmValue",
            f"WriteINIStr: [WINWDM] WdmMaxLevel=$Target in {ini}",
            f"WriteRegDWORD: {arp}\\WdmMaxLevelWritten=1",
            f"DeleteINIStr: [WINWDM] WdmMaxLevel in {ini}",
        ],
        uninstall: [
            f"ReadRegStr $9 {arp}\\HostService",
            'ExecWait: ""$INSTDIR\\HOST\\HOSTCTL.EXE" host unregister" (->$0)',
            f"ReadRegDWORD $0 {arp}\\WdmMaxLevelWritten",
            f"DeleteINIStr: [WINWDM] WdmMaxLevel in {ini}",
            f"ReadRegDWORD $0 {arp}\\NdisMaxLevelWritten",
            f"DeleteINIStr: [WINWDM] NdisMaxLevel in {ini}",
        ],
    }
    if with_ndis:
        expected[ndis] = [
            f"WriteRegDWORD: {host}\\NdisMaxLevel=$NdisValue",
            f"WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in {ini}",
            f"WriteRegDWORD: {arp}\\NdisMaxLevelWritten=1",
        ]
        expected[cleanup] = [
            f"DeleteRegValue: {host}\\NdisMaxLevel",
            f"DeleteINIStr: [WINWDM] NdisMaxLevel in {ini}",
            f"DeleteRegValue: {arp}\\NdisMaxLevelWritten",
        ]

    if 'Function: "ReadMaintenance"' in log:
        expected['Function: "ReadMaintenance"'] = [
            f"ReadRegDWORD $0 {host}\\WdmMaxLevel",
            f"ReadRegDWORD $0 {host}\\NdisMaxLevel",
        ]
        writes = [
            f"WriteINIStr: [WINWDM] WdmMaxLevel=$Target in {ini}",
            f"WriteRegDWORD: {arp}\\WdmMaxLevelWritten=1",
            f"WriteRegDWORD: {host}\\WdmMaxLevel=$WdmValue",
        ]
        if with_ndis:
            writes.extend((
                f"WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in {ini}",
                f"WriteRegDWORD: {arp}\\NdisMaxLevelWritten=1",
                f"WriteRegDWORD: {host}\\NdisMaxLevel=$NdisValue",
            ))
        expected['Function: "SaveMaintenanceLevels"'] = writes
    actual = {}
    context = ""
    for line in log.splitlines():
        if line.startswith(("Section:", "Function:")):
            context = line
        elif line.startswith(("SectionEnd", "FunctionEnd")):
            context = ""
        elif line.startswith(("WriteReg", "WriteINI", "DeleteReg", "DeleteINI", "ReadRegDWORD")) \
                and ("WdmMaxLevel" in line or "NdisMaxLevel" in line):
            actual.setdefault(context, []).append(line)
        elif context == uninstall and (
                line.startswith("ReadRegStr ") and line.endswith("\\HostService")
                or line.startswith("ExecWait:") and "host unregister" in line):
            # Removing the owned service removes both NT registry settings.
            actual.setdefault(context, []).append(line)
    return [f"compiled maximum-level operations differ in {section or 'global code'}"
            for section in sorted(expected.keys() | actual.keys())
            if expected.get(section) != actual.get(section)]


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
    ini = r'WriteINIStr .*SYSTEM\.INI.*"WINWDM" "WdmApproximate" "1"'
    maintenance = re.search(r'^Function SaveMaintenanceLevels$(.*?)^FunctionEnd$', text, re.M | re.S)
    fresh = text if not maintenance else text[:maintenance.start()] + text[maintenance.end():]
    if not base or len(re.findall(ini, base.group(1))) != 1 or len(re.findall(ini, fresh)) != 1:
        faults.append("the Windows 95 INI write is not in the base section, once")
    else:
        body = base.group(1)
        before = body[:re.search(ini, body).start()]
        win95 = "Windows 95 editions"
        before = re.sub(r'(\$\{(?:If|ElseIf)\}) \$LevelSystem == "WIN95"\n'
                        r'[ \t]*\$\{OrIf\} \$LevelSystem == "WIN95R2"$',
                        r"\1 " + win95, before, flags=re.M)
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
        if "$Approximate == 1" not in active:
            faults.append("the Windows 95 INI write is not guarded by the opt-in")
        if win95 not in active:
            faults.append("the approximate WDM INI write is not guarded by both Windows 95 editions")
    uninstaller = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', text, re.M | re.S)
    if not uninstaller:
        faults.append("no Uninstall section in the source")
    else:
        body = uninstaller.group(1)
        # The removal as one block, each line in turn: the key's record read,
        # its absence and any value but 1 both jumping past the delete to the
        # one label after it.
        lines = [l.strip() for l in body.split("\n") if l.strip() and not l.strip().startswith(";")]
        delete = 'DeleteINIStr $WINDIR\\SYSTEM.INI "WINWDM" "WdmApproximate"'
        block = ['ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"', None, None, delete, None]
        ok = False
        if lines.count(delete) == 1:
            i = lines.index(delete)
            if i >= 3 and i + 1 < len(lines):
                read, errors, compare, label = lines[i - 3], lines[i - 2], lines[i - 1], lines[i + 1]
                m = re.fullmatch(r'(\w+):', label)
                if m:
                    target = m.group(1)
                    ok = (read == block[0] and errors == 'IfErrors ' + target and
                          compare == 'StrCmp $0 1 0 ' + target)
        if not ok:
            faults.append("the uninstaller's removal is not under the kit key's record")
        delete = body.find(delete)
        if body.find('DeleteRegKey HKLM "${ARP}"') < delete:
            faults.append("the uninstaller removes the key before the INI entry")
    faults += supplement_source(text, section.group(1) if section else "",
                                uninstaller.group(1) if uninstaller else "")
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
    cleanup = re.search(r'^Function Wdm120Cleanup$(.*?)^FunctionEnd$', text, re.M | re.S)
    lines = [l.strip() for l in cleanup.group(1).splitlines()
             if l.strip() and not l.strip().startswith(";")] if cleanup else []
    arm = 'w120_clean_9x:'
    record = 'w120_clean_record:'
    block = lines[lines.index(arm) + 1:lines.index(record)] if arm in lines and record in lines else []
    deletes = {r'Delete "$SYSDIR\WKW120\%s"' % name
               for name in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS", "WKD*.SYS")}
    finish = [r'RMDir "$SYSDIR\WKW120"', r'IfFileExists "$SYSDIR\WKW120\*.*" w120_clean_kept']
    if (block[:1] != ['StrCmp $Wdm120Placed "1" 0 w120_clean_done'] or
            not deletes.issubset(block[1:-2]) or block[-2:] != finish):
        faults.append("setup's cleanup does not take back the files and folder of the placed 98-family supplement")
    lines = [l.strip() for l in uninstaller.split("\n") if l.strip() and not l.strip().startswith(";")]
    remove = 'DeleteRegValue HKLM "${W120VXD}" "StaticVxD"'
    ok = False
    if lines.count(remove) == 1:
        i = lines.index(remove)
        if i >= 3:
            read, errors, compare = lines[i - 3], lines[i - 2], lines[i - 1]
            m = re.fullmatch(r'IfErrors (\w+)', errors)
            if m and read == 'ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"' and \
                    compare == 'StrCmp $0 1 0 ' + m.group(1):
                label = m.group(1) + ':'
                tail = lines[i:]
                if label in tail:
                    block = tail[:tail.index(label)]
                    ok = all(any(x in b for b in block) for x in
                             ('$SYSDIR\\WKW120\\WKW120.SYS', '$SYSDIR\\WKW120\\WKW1209.SYS',
                              '$SYSDIR\\WKW120\\WKD*.SYS', 'RMDir /REBOOTOK "$SYSDIR\\WKW120"'))
    if not ok:
        faults.append("the uninstaller does not take the supplement back under the kit's record")
    elif uninstaller.find('DeleteRegKey HKLM "${ARP}"') < uninstaller.find(remove):
        faults.append("the uninstaller removes the kit's key before the supplement")
    return faults


def supplement2000_source(text):
    """The supplement on Windows 2000 (design record 0039, section 3.2;
    record 0042, section 4.7): the kit's record (Wdm120Supplement 2) written
    in the option section's Windows 2000 block before any of the four files
    is placed; the uninstaller's scan for an adopted driver (HOSTCTL wdm120
    inuse, exit 0 alone going on) under that record, before the files are
    deleted, and the deletes under the record too."""
    faults = []
    text = text.replace(chr(13) + chr(10), chr(10))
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
    saved = [k for k, l in enumerate(setup) if l == 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1']
    gone = [k for k, l in enumerate(setup) if l == unmark]
    if not (adopt and saved and gone and saved[-1] < gone[-1] and all(gone[-1] < k for k in adopt)):
        faults.append("setup tells the user to adopt before it gives back the kit's mark")
    cleanup = re.search(r'^Function Wdm120Cleanup$(.*?)^FunctionEnd$', text, re.M | re.S)
    tail = cleanup.group(1) if cleanup else ''
    done_at = tail.find('w120_clean_done:')
    if done_at < 0 or unmark not in tail[done_at:] or 'StrCmp $Wdm120Held "1"' not in tail[done_at:]:
        faults.append("setup's cleanup does not give back the kit's mark after the files")
    # The cleanup's removal of the record: its value first, checked alone,
    # then its count, so that a failure leaves the record whole.
    order = ['w120_clean_record:', 'ClearErrors', 'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"']
    cleaned_all = [l.strip() for l in tail.split("\n") if l.strip() and not l.strip().startswith(";")]
    at_rec = [k for k in range(len(cleaned_all)) if cleaned_all[k:k + 3] == order]
    if not at_rec or len(cleaned_all) < at_rec[0] + 5 or not re.fullmatch(r'IfErrors \w+', cleaned_all[at_rec[0] + 3]) or \
            cleaned_all[at_rec[0] + 4] != 'DeleteRegValue HKLM "${ARP}" "Wdm120Moved"':
        faults.append("setup's cleanup does not remove the record's value, checked, before its count")
    # Each of setup's deletes of the key checked, so that a mark left is told.
    cleaned = [l.strip() for l in tail.split("\n") if l.strip() and not l.strip().startswith(";")]
    for where in (setup, cleaned):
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
        guard = lines[max(0, i - 24):i]
        m_err = re.fullmatch(r'IfErrors (\w+)', lines[i + 1]) if i + 1 < len(lines) else None
        m_ok = re.fullmatch(r'StrCmp \$1 0 (\w+)', lines[i + 2]) if i + 2 < len(lines) else None
        if (placed in guard and 'StrCpy $Wdm120Record "2"' in guard and m_err and m_ok and
                m_err.group(1) != m_ok.group(1)):
            # The error and any other exit fall into the keep block, which
            # stops the uninstall, before the label that goes on.
            keep, done = m_err.group(1) + ':', m_ok.group(1) + ':'
            if keep in lines and done in lines and i + 2 < lines.index(keep) < lines.index(done):
                block = lines[lines.index(keep):lines.index(done)]
                ok = lines.index(keep) == i + 3 and any(b == 'Abort' or b.startswith('Abort ') for b in block)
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
    # The scan before any component is removed: before the first Delete or
    # RMDir and before another component's uninstaller is run.
    at = body.find(scan)
    firsts = [body.find(x) for x in ('Delete ', 'RMDir ', '\\UNINST.EXE"')]
    firsts = [x for x in firsts if x >= 0]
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
                body.find('DeleteRegKey HKLM "${ARP}"') < kept:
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
        whole = 'DeleteRegKey HKLM "${ARP}"'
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
        if not at_gone or not code[at_gone[0] - 1].startswith('IfFileExists "$SYSDIR\\drivers\\WKW120.SYS"') or \
                not any(x == 'Abort' or x.startswith('Abort ') for x in block) or \
                rest != ['wdm120_record_gone:', 'DeleteRegValue HKLM "${ARP}" "Wdm120Moved"', 'Goto wdm120_scan_done']:
            faults.append("the uninstaller does not remove and check the record once the stubs are gone")
        if unmark in body[:max(body.find(whole), 0)]:
            faults.append("the uninstaller gives back the kit's mark before it removes the record")
        ends = [x.strip() for x in body[body.find('wdm120_scan_done:'):].split("\n")]
        if whole not in ends or ends[ends.index(whole) + 1:][:4] != [
                'StrCmp $Wdm120Held "1" 0 +4', unmark, 'DeleteRegKey /ifempty HKLM "Software\\WdmKit"',
                'StrCpy $Wdm120Held ""']:
            faults.append("the uninstaller does not end its hold after the kit's key")
        failed = re.search(r'^Function un\.onUninstFailed$(.*?)^FunctionEnd$', text, re.M | re.S)
        lines_f = [x.strip() for x in failed.group(1).split("\n") if x.strip()] if failed else []
        if lines_f[:2] != ['StrCmp $Wdm120Held "1" 0 +2', unmark]:
            faults.append("a stopped uninstall does not give back the kit's mark")
        # The record read under the mark, so that no setup changes it between
        # the read and the record's removal.
        if body.find(placed) < mark:
            faults.append("the uninstaller reads the record before it takes the kit's mark")
    return faults


def wpa_section(log, with_wpa):
    sections = re.findall(r'^Section: [^\r\n]* ->\(SecWpa\)(?=\r?$)', log, re.M)
    expected = ['Section: "-WPA supplicant" ->(SecWpa)'] if with_wpa else []
    if sections != expected:
        return ["the combined installer must have one hidden WPA section; other variants must omit it"]
    return []


def check(makensis, build, scratch):
    prepare(scratch, build)
    roots = [build, os.path.join(SRC, "resources"), os.path.join(SRC, "ndis")]
    index = inputs(roots)
    hashes = {}
    faults = 0
    source = open(os.path.join(HERE, "desktop.nsi"), "rb").read().decode("latin-1")
    for fault in approximate_source(source) + supplement2000_source(source):
        print("  FAIL " + fault)
        faults += 1
    for label, defines, script in BUILDS:
        flags = "".join(" " + d for d in defines)
        exit_code, log = compile(makensis, scratch, defines, script)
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
        index = inputs(roots)
        hashes = {}
        out = os.path.join(build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
        if not os.path.isfile(out):
            print("  no SETUP.EXE at %s" % out)
            faults += 1
            continue
        saved = os.path.join(scratch, "SETUP-%s.EXE" % label)
        shutil.copyfile(out, saved)
        lines = []
        for m in re.finditer(r"^Install: (.*)$", log, re.MULTILINE):
            lines.append(m.group(1))
        print("  SETUP.EXE %d bytes; %s" % (os.path.getsize(saved),
                                            " ".join(lines) or "no summary"))
        # NSIS 3.x logs a stored file as "N bytes" and a compressed one as
        # "N/M bytes"; either way the uncompressed size is the last number,
        # which a stored file's line names once.
        files = [(src, oname, int(compressed), int(usize or compressed))
                 for src, oname, compressed, usize in FILE_LINE.findall(log)
                 if (not oname.startswith("$PLUGINSDIR\\")
                     or os.path.basename(src).lower() == "wpadet.exe")]
        if label == "wpa" and not any(os.path.basename(src).lower() == "wpadet.exe"
                                      for src, _, _, _ in files):
            print("  FAIL WPADET.EXE is missing from the combined installer")
            faults += 1
        if not files:
            print("  the compiler packed no File: the script names none")
            faults += 1
            continue
        data = blocks(saved)
        # The approximate WDM section is the desktop installer's alone.
        if script == "desktop.nsi":
            options = approximate_option(log, data[0] if data else b"")
            options += maximum_level_options(log, "-DWITH_NDIS" in defines)
            options += wpa_section(log, "-DWITH_WPA" in defines)
            for fault in options:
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
        for src, oname, compressed, usize in files:
            src, usize = os.path.basename(src), int(usize)
            name = oname or src
            key = (src.lower(), usize)
            if int(compressed) == 0:
                # NSIS keeps one copy of a file packed twice; the second line
                # names the first one's data.
                if key not in packed:
                    print("  FAIL %s: no earlier copy packed" % src)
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
            for path in index.get(key, []):
                if hashes.setdefault(path, digest(path)) == h:
                    hit = path
                    break
            if hit is None:
                print("  FAIL %-24s %8d bytes %s: not a built file" % (src, usize, h[:16]))
                faults += 1
                continue
            packed[key] = h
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


def dummy_inputs(build):
    """Stand-ins for absent programs and drivers; never claim a release build."""
    names = set()
    for script in ("desktop.nsi", "wpasetup.nsi"):
        text = open(os.path.join(HERE, script), encoding="ascii").read()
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
        names.update("detect/WKD%05d.SYS" % e["detect"] for e in wkw120list.names() if e["detect"])
        names.update("detect/WKD%05d.SYS" % number for number in detector_numbers())
        patterns.discard("detect/WKD*.SYS")
    if "N51/detect/WKD*.SYS" in patterns:
        sys.path.insert(0, HERE)
        try:
            from wkn51list import DETECTORS
        finally:
            sys.path.pop(0)
        names.update("N51/detect/WKD%05d.SYS" % n for n in range(1, len(DETECTORS) + 1))
        patterns.discard("N51/detect/WKD*.SYS")
    if patterns:
        fail("no stand-ins for %s" % ", ".join(sorted(patterns)))
    for name in sorted(names):
        path = os.path.join(build, *name.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(("dummy input " + name).encode("ascii"))


def main(argv):
    makensis = "makensis"
    build = os.path.join(SRC, "build")
    scratch = None
    keep = False
    dummy = False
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
        elif a == "--keep":
            keep = True
        else:
            print("usage: python3 installer/check_nsis.py [--makensis PATH] [--build DIR] "
                  "[--scratch DIR] [--keep] [--dummy]")
            return 2
    build = os.path.abspath(build)
    if not dummy and not os.path.isdir(build):
        fail("no build folder at %s: build the images first (README.md, Build on Linux)" % build)
    parent = None
    if scratch:
        parent = os.path.abspath(scratch)
        os.makedirs(parent, exist_ok=True)
    scratch = make_scratch(parent)
    try:
        if dummy:
            build = os.path.join(scratch, "dummy")
            dummy_inputs(build)
        return check(makensis, build, scratch)
    finally:
        if not keep:
            cleanup(scratch)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
