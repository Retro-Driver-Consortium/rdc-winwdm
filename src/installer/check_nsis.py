"""Compile the desktop and standalone WPA installers and read what they pack
(docs/roadmap.md, task 7.4; docs/testing/installer-compile-check.md).

    python3 installer/check_nsis.py [--makensis PATH] [--build DIR]
                                    [--scratch DIR] [--keep] [--dummy | --wks600-inputs]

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
plain, with WITH_NDIS, and with both WITH_NDIS and WITH_WPA, each with and
without KMDF_OWN_PAIR. The combined build with KMDF_OWN_PAIR is production.
--dummy creates
stand-in inputs in the scratch child, including WKWPA.EXE, WKWPASVC.EXE and
WPADET.EXE. These are not programs or release images. The standalone setup
then replaces its stand-in before the desktop build packs it. Real-input
checks require the WKS600 x86 and amd64 pairs. --wks600-inputs checks just
those four files and exits without invoking makensis.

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
WKN6_TARGETS = {"WKN6XP": "WKN6_XP_ID", "WKN62K": "WKN6_2K_ID", "WKN6X64": "WKN6_X64_ID"}
WKN6_DEFINES = tuple("-DWITH_" + target for target in WKN6_TARGETS)
BUILDS = (("wpa-setup", (), "wpasetup.nsi"),)
BUILDS += tuple(("wpa-setup-" + target.lower(), (define,), "wpasetup.nsi")
                for target, define in zip(WKN6_TARGETS, WKN6_DEFINES))
BUILDS += (("wpa-setup-all", WKN6_DEFINES, "wpasetup.nsi"),
           ("plain", (), "desktop.nsi"),
           ("ndis", ("-DWITH_NDIS",), "desktop.nsi"),
           ("wpa-held", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"),
           ("plain-own", ("-DKMDF_OWN_PAIR",), "desktop.nsi"),
           ("ndis-own", ("-DWITH_NDIS", "-DKMDF_OWN_PAIR"), "desktop.nsi"),
           ("wpa", ("-DWITH_NDIS", "-DWITH_WPA", "-DKMDF_OWN_PAIR"), "desktop.nsi"))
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
    for script in ("desktop.nsi", "wpasetup.nsi", "setup_kmdf.nsh"):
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
                   "setup_ndis620.nsh", "setup_ndis620_cng.nsh", "setup_wkn6xp.nsh",
                   "setup_kmdf98.nsh", "setup_xp_native_kmdf.nsh",
                   "setup_wkn6_guard.nsh", "setup_wkn6_own_signals.nsh",
                   "setup_pending_renames.nsh"):
        shutil.copyfile(os.path.join(HERE, header), os.path.join(installer, header))
    link(build, os.path.join(scratch, "build"))
    link(os.path.join(SRC, "resources"), os.path.join(scratch, "resources"))
    link(os.path.join(SRC, "ndis"), os.path.join(scratch, "ndis"))
    os.makedirs(os.path.join(build, "DESKTOP", "WPA"), exist_ok=True)


def compile(makensis, scratch, defines, script):
    cmd = [makensis, "-V4"] + list(defines)
    cmd.append(os.path.join("installer", script))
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


def maximum_level_options(log, with_ndis):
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

    ndis_query = key_operation(arp, 1, 'RegQueryValueExA(i r3, t "NdisMaxLevelWritten", '
                               'i 0, *i .r5, t .r4, *i 1024r6) i .r2')
    base = 'Section: "-WINWDM base"'
    ndis = 'Section: "NDIS layer (optional)" ->(SecNdis)'
    uninstall = 'Section: "Uninstall"'
    cleanup = 'Function: "NdisCleanup"'
    remove_records = [f"DeleteRegValue: {arp}\\WdmMaxLevelValue",
                      f"DeleteRegValue: {arp}\\WdmMaxLevelWritten"]
    if with_ndis:
        remove_records.append(f"DeleteRegValue: {arp}\\NdisMaxLevelWritten")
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
            f"ReadRegStr $0 {arp}\\NdisMaxLevelWritten",
            *([ndis_query] if with_ndis else []),
            f"ReadINIStr $1 [WINWDM]:NdisMaxLevel from {ini}",
            f"DeleteINIStr: [WINWDM] NdisMaxLevel in {ini}",
            f"DeleteRegValue: {arp}\\NdisMaxLevelWritten",
        ] + remove_records,
    }
    if with_ndis:
        expected[receipt].extend((
            f"ReadINIStr $0 [WINWDM]:NdisMaxLevel from {ini}",
            f"ReadRegStr $1 {arp}\\NdisMaxLevelWritten",
            f"WriteRegStr: {arp}\\NdisMaxLevelWritten=$0",
        ))
        # On Windows 95 the kit's record of the entry, the text written, is
        # written first (record 0117).
        expected[ndis] = [
            f"ReadINIStr $0 [WINWDM]:NdisMaxLevel from {ini}",
            f"ReadRegStr $1 {arp}\\NdisMaxLevelWritten",
            f"WriteRegDWORD: {host}\\NdisMaxLevel=$NdisValue",
            f"ReadINIStr $0 [WINWDM]:NdisMaxLevel from {ini}",
            f"WriteRegStr: {arp}\\NdisMaxLevelWritten=$NdisLevel",
            f"WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in {ini}",
            f"ReadINIStr $0 [WINWDM]:NdisMaxLevel from {ini}",
        ]
        expected[cleanup] = [
            f"DeleteRegValue: {host}\\NdisMaxLevel",
            f"DeleteINIStr: [WINWDM] NdisMaxLevel in {ini}",
            key_operation(arp, 2, 'RegDeleteValueA(i r3, t "NdisMaxLevelWritten") i .r2'),
        ]
        # Removing the NDIS layer resets a 6.20 level the kit saved, the
        # WDMHOST service's or the SYSTEM.INI entry the kit wrote (design
        # record 0117).
        expected['Function: "Ndis620ResetLevel"'] = [
            query_dword(host, "NdisMaxLevel"),
            f"DeleteRegValue: {host}\\NdisMaxLevel",
            ndis_query,
            f"ReadINIStr $R1 [WINWDM]:NdisMaxLevel from {ini}",
            f"DeleteINIStr: [WINWDM] NdisMaxLevel in {ini}",
            f"DeleteRegValue: {arp}\\NdisMaxLevelWritten",
        ]

    if 'Function: "ReadMaintenance"' in log:
        expected['Function: "ReadMaintenance"'] = [
            f"ReadINIStr $0 [WINWDM]:WdmMaxLevel from {ini}",
            f"ReadINIStr $0 [WINWDM]:NdisMaxLevel from {ini}",
            f"ReadRegDWORD $0 {host}\\WdmMaxLevel",
            f"ReadRegDWORD $0 {host}\\NdisMaxLevel",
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
        if with_ndis:
            # On Windows 95 the kit's record of the entry is written before
            # the level, and taken back if the level is not (record 0117).
            writes.extend((
                f"ReadRegStr $1 {arp}\\NdisMaxLevelWritten",
                f"ReadINIStr $2 [WINWDM]:NdisMaxLevel from {ini}",
                f"WriteRegStr: {arp}\\NdisMaxLevelWritten=$2",
                f"ReadRegStr $R0 {arp}\\NdisMaxLevelWritten",
                f"WriteINIStr: [WINWDM] NdisMaxLevel=$NdisLevel in {ini}",
                f"DeleteRegValue: {arp}\\NdisMaxLevelWritten",
                f"WriteRegStr: {arp}\\NdisMaxLevelWritten=$1",
                f"WriteRegStr: {arp}\\NdisMaxLevelWritten=$NdisLevel",
                query_dword(host, "NdisMaxLevel"),
                f"WriteRegDWORD: {host}\\NdisMaxLevel=$NdisValue",
                f"DeleteRegValue: {host}\\NdisMaxLevel",
                f"WriteRegDWORD: {host}\\NdisMaxLevel=$R7",
            ))
        expected['Function: "SaveMaintenanceLevels"'] = writes
    level_name = re.compile("WdmMaxLevel|NdisMaxLevel", re.I)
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
        elif level_name.search(line):
            if line.startswith(("WriteReg", "WriteINI", "DeleteReg", "DeleteINI", "ReadReg", "ReadINI")):
                actual.setdefault(context, []).append(line)
            elif line.startswith(plugin + "Reg"):
                actual.setdefault(context, []).append((opened_key, line))
        elif context == uninstall and (
                line.startswith("ReadRegStr ") and line.endswith("\\HostService")
                or line.startswith("ExecWait:") and "host unregister" in line
                or line == 'Call "un.RemoveWdm95Ceiling"'):
            # Removing the owned service removes both NT registry settings.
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

    if "!ifdef WITH_NDIS" in text:
        # Question 908: a SYSTEM.INI WdmMaxLevel ceiling below what NDIS 6.20
        # needs refuses it (record 0117).
        require(text, "Function CheckWdm95Choice", '''
            ${If} $0 != ""
            ${AndIf} $0 < $WdmValue
            !ifdef WITH_NDIS
            Call CheckNdis620Ceiling
            !endif
            ''', "a Windows 95 WdmMaxLevel ceiling below 1.20 must refuse NDIS 6.20")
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
    require(text, section, r'''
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
        ReadRegDWORD $Wdm120ApproxBefore HKLM "${N51REPORTKEY}" "WdmApproximate"
        ${If} ${Errors}
        StrCpy $Wdm120ApproxBefore ""
        ${EndIf}
        ClearErrors
        WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Approximate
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
        Call CheckWdm95Choice
        ${If} $Maintenance == 1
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
    # Draft wording for the maintainers: the page header is neutral, and the
    # NDIS 6.20 information line stands on Windows 98 SE and Me only.
    flat = levels.replace("\r\n", "\n")
    page = re.search(r"^Function TargetPage\n(.*?)^FunctionEnd$", flat, re.M | re.S)
    page = page[1] if page else ""
    if "only if" in page or "Choose reported levels." not in page:
        faults.append("the Reported levels header must be neutral about the NDIS layer")
    if not re.search(r'\$\{If\} \$LevelSystem == "WIN98SE"\s+\$\{OrIf\} \$LevelSystem == "WINME"\s+'
                     r'(?:;[^\n]*\s+)*\$\{NSD_CreateLabel\} 6u 111u 177u 9u "NDIS 6\.20 drivers: [^"\n]*NDIS layer[^"\n]*"\s+Pop \$0\s+\$\{EndIf\}', page):
        faults.append("the NDIS 6.20 information line must stand on Windows 98 SE and Me only")
    if page.count("NDIS 6.20 drivers: through the NDIS layer") != 1:
        faults.append("the NDIS 6.20 information line must appear exactly once")
    place = re.search(r"^Function PlaceNdis620Choice\n(.*?)^FunctionEnd$", flat, re.M | re.S)
    place = place[1] if place else ""
    if not re.search(r'"WIN98SE"\s+\$\{OrIf\} \$LevelSystem == "WINME"\s+StrCpy \$NdisNoteTop 121u\s+StrCpy \$NdisNoteHeight 18u', place):
        faults.append("the NDIS note must move below the 6.20 line on Windows 98 SE and Me")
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
                   'from the Driver Cache (the installed service pack\'s cab, then driver.cab). WKW120U.SYS, '
                   'WKW120A.SYS, WKN51U.SYS and WKN51K.SYS import it and cannot load until USBD.SYS is in '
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
            all(block(function(name), 'Call RemoveUsbdScratch') for name in ('NdisCleanup', 'Wdm120Remove')) and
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

    adoption = function('ConfigureNdis51Service')
    skip = '"USBD.SYS missing: ndis51 adopt of $Ndis51Service skipped"'
    warning = ('MessageBox MB_OK|MB_ICONEXCLAMATION "Setup did not adopt $Ndis51Service: USBD.SYS is not in '
               'System32\\Drivers. After USBD.SYS is placed there, run '
               r'$\"$INSTDIR\HOST\HOSTCTL.EXE$\" ndis51 transact adopt $\"$Ndis51Service$\"." /SD IDOK')
    # The adoption runs as one HOSTCTL transaction (record 0044); its exit 3
    # (USBD.SYS missing) skips the adoption and lets Setup finish.
    # HOSTCTL sets the machine-wide level under its lock ($3, " level 0|1").
    exec_adopt = """ExecWait '"$INSTDIR\\HOST\\HOSTCTL.EXE" ndis51 transact $1$2$3' $0"""
    if not (block(adoption, 'StrCpy $1 "adopt"', 'StrCpy $2 \' "$Ndis51Service"\'') and
            block(adoption, 'StrCpy $3 " level 0"', 'StrCmp $NdisValue 0x501 0 +2', 'StrCpy $3 " level 1"') and
            block(adoption, 'ClearErrors', exec_adopt) and
            block(adoption, 'StrCmp $0 0 done', 'StrCmp $0 3 usbd_missing') and
            block(adoption, 'usbd_missing:', 'DetailPrint ' + skip, warning, 'IfSilent 0 adopt_skipped',
                  'Push ' + skip, 'Call AppendSetupLog', 'adopt_skipped:', 'Goto done')):
        faults.append("setup does not handle the missing USBD.SYS exit from NDIS 5.1 adoption")
    if 'usbd.sys' in adoption.partition(exec_adopt)[0].lower():
        faults.append("setup checks for USBD.SYS before running NDIS 5.1 adoption")
    if not block(function('AppendSetupLog'), r'FileOpen $1 "$TEMP\WINWDM-SETUP.LOG" a',
                 'IfErrors setup_log_done', 'FileSeek $1 0 END', 'IfErrors setup_log_close',
                 r'FileWrite $1 "$0$\r$\n"', 'setup_log_close:', 'FileClose $1', 'setup_log_done:', 'Pop $1', 'Pop $0'):
        faults.append("setup does not append silent USBD.SYS warnings to its log")

    base = re.search(r'^Section "-WINWDM base"\n(.*?)^SectionEnd$', source, re.M | re.S)
    refresh = re.search(r'^  Call CheckWdm95Choice\n  \$\{If\} \$Maintenance == 1\n'
                        r'(.*?)(?=^  \$\{(?:Else\w*|EndIf)\})', base[1], re.M | re.S) if base else None
    if not refresh or not block(
            refresh[1].strip('\n'), '    ${If} $WdmNtAddon == 1',
            '      Call RefreshWdmSetupTools', '      IfErrors 0 +2', '        Call MaintenanceFailed',
            '    ${EndIf}', '    ClearErrors', '    SetOutPath "$INSTDIR"',
            '    IfErrors 0 +2', '      Call MaintenanceFailed',
            '    File "../build/HOSTCTL.EXE"', '    IfErrors 0 +2',
            '      Call MaintenanceFailed'):
        faults.append("setup does not refresh HOSTCTL and the uninstaller during native NT maintenance")
    tools = function('RefreshWdmSetupTools')
    steps = ('Call Wdm600StageDirectory', 'File "../build/HOSTCTL.EXE"',
             r'WriteUninstaller "$Wdm600Stage\UNINST.EXE"', 'CopyFileA(', 'replace_tools:',
             'MoveFileExA(', 'MoveFileExA(', 'StrCmp $0 1 0 restore_hostctl',
             'restore_hostctl:', 'restore_previous:', 'MoveFileExA(', 'restore_failed:')
    tail = tools
    for step in steps:
        _, found, tail = tail.partition(step)
        if not found:
            faults.append("native NT tool refresh must stage both files and restore HOSTCTL if the uninstaller move fails")
            break

    call = '    Call PlaceSystemUsbd'
    maintenance = {
        'SecNdis': ('  ${If} $InstalledNdis == 1', '    ${If} ${IsWin2000}',
                    '      Call PlaceSystemUsbd', '      Call ConfigureNdis51Service'),
        'SecWdm120': ('  ${If} $InstalledWdm120 != 0', '  ${AndIf} $InstalledWdm120 != ""',
                      '    ${If} ${IsWin2000}', '    ${AndIf} $InstalledWdm120 == 2'),
    }
    for section, condition, first_stub in (
            ('SecWdm120', 'ElseIf', '../build/W120/WKW120.SYS'),
            ('SecNdis', 'If', '../build/WKN51.SYS')):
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
    if len(re.findall(r'^[ \t]*Call PlaceSystemUsbd[ \t]*$', source, re.M | re.I)) != 4:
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
    write_system = 'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Approximate'
    save_system = ['ClearErrors', 'ReadRegDWORD $Wdm120ApproxBefore HKLM "${N51REPORTKEY}" "WdmApproximate"',
                   '${If} ${Errors}', 'StrCpy $Wdm120ApproxBefore ""', '${EndIf}']
    write_arp = 'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate'
    fresh = ['ClearErrors', '${If} $Wdm120Placed == "1"', write98, '${Else}',
             *save_system, 'ClearErrors', write_system, '${If} ${Errors}', 'SetErrors', '${Else}', write_arp,
             '${If} ${Errors}']
    if not any(setup[i:i + len(fresh)] == fresh for i in range(len(setup))):
        faults.append("setup must save the SYSTEM WdmApproximate and write it, then the kit's copy, before checking errors")
    delete_system = 'DeleteRegValue HKLM "${N51REPORTKEY}" "WdmApproximate"'
    delete_key = 'DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"'
    delete_arp = 'DeleteRegValue HKLM "${ARP}" "WdmApproximate"'
    restore_system = 'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore'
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
        "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${N51REPORTKEY}\", i 0, i 2, *i .r3) i .r2'",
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
    # Set aside the two cleanup commands in the unique native-note block.
    note = re.search(r'^ *GetTempFileName \$4 "\$TEMP"\n.*?^ *ndis51_native_done:\n( *Delete "\$4")$',
                     body, re.M | re.S)
    return [m for m in re.finditer(
        r'^[ \t]*(?:Delete\w* |RMDir |Rename |!insertmacro (?:ClearNdis51Report|RemoveNdis51\w+) |!insertmacro RemoveKit(?:Records|Display)\b|'
        r'Call un\.Winmm95Remove|ExecWait .*?(?:\\UNINST\.EXE"| (?:midi remove|host unregister|wave remove|remove)\b))',
        body, re.M) if not (note and note.start() <= m.start() < note.end()
                            and body[m.start():].splitlines()[0].strip() == 'Delete "$4"')]


def ndis51_record_removal(body):
    return re.search(
        r'^[ \t]*(?:!insertmacro[ \t]+RemoveKitRecords|'
        r'DeleteRegKey[ \t]+(?:/ifempty[ \t]+)?HKLM[ \t]+"\$\{ARP\}"|'
        r'DeleteRegValue[ \t]+HKLM[ \t]+"\$\{ARP\}"[ \t]+"Ndis51(?:K|Vxd|Service)?")(?=[ \t;]|$)',
        body, re.M | re.I)


def ndis51_source(text):
    """Check native-load preflight, stub ownership and verified cleanup."""
    text = text.replace("\r\n", "\n")
    uninstaller = re.search(r'^Section "Uninstall"$(.*?)^SectionEnd$', text, re.M | re.S)
    install = re.search(r'^Section /o "NDIS layer \(optional\)" SecNdis$(.*?)^SectionEnd$',
                        text, re.M | re.S)
    if not uninstaller or not install:
        return ["no NDIS install section or Uninstall section in the source"]
    faults = []
    body = uninstaller[1]
    lines = [line.strip() for line in body.splitlines() if not line.lstrip().startswith(';')]
    native = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 native "$4"' $1"""
    # The one NDIS 5.1 uninstall transaction (record 0044) recovers, checks
    # native loading again under its lock, releases and scans.
    transact = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1"""
    done = 'ndis51_uninstall_done:'
    wdm_mark = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $5"""
    removals = uninstall_removals(body)
    order = [body.find(command) for command in (native, transact, done, wdm_mark)]
    if (min(order) < 0 or order != sorted(order) or
            any(lines.count(command) != 1 for command in (native, transact, done, wdm_mark)) or
            any(position <= order[2] for position in (m.start() for m in removals))):
        faults.append("the uninstaller must check native loading, release and scan NDIS 5.1 before removing any component or taking the WDM 1.20 mark")
    if 'wkn51nat.txt' in text.lower() or not re.search(
            r'GetTempFileName \$4 "\$TEMP"\n\s*IfErrors ndis51_native_unread\n\s*' +
            re.escape(native) + r'\n\s*IfErrors ndis51_native_keep\n\s*StrCmp \$1 0 ndis51_native_done',
            body) or lines.count('Delete "$4"') != 2 or not re.search(
                r'FileOpen \$3 "\$4" r.*?ndis51_native_read:\s+Delete "\$4".*?'
                r'ndis51_native_done:\s+Delete "\$4"', body, re.S):
        faults.append("the NDIS 5.1 native check must only use and delete its uniquely created note")
    if transact not in lines or lines[lines.index(transact) + 1:lines.index(transact) + 9] != [
            '!insertmacro Ndis51Result "$6" "transact uninstall" $1', 'StrCmp $1 0 ndis51_uninstall_done',
            'StrCmp $1 6 ndis51_busy', 'StrCmp $1 4 ndis51_recovery', 'StrCmp $1 7 ndis51_scan_keep',
            'StrCmp $1 8 ndis51_native_late', 'StrCmp $1 9 ndis51_native_late_unread', 'Goto ndis51_keep']:
        faults.append("the NDIS 5.1 release must refuse native exits 2 and 3 before checking for a prior release")
    record = "!insertmacro RemoveKitRecords"
    checks = [
        '${If} $Ndis51Installed == 1',
        '!insertmacro RemoveNdis51Stub WKN51.SYS ndis51_stub_kept',
        '!insertmacro RemoveNdis51Stub WKN51U.SYS ndis51_stub_kept',
        '${EndIf}',
        '${If} $Ndis51KPlaced == 1',
        '!insertmacro RemoveNdis51Stub WKN51K.SYS ndis51_stub_kept',
        '${EndIf}',
        'Goto ndis51_stubs_done',
        'ndis51_stub_kept:',
    ]
    stub = re.search(r'^!macro RemoveNdis51Stub name failure\n(.*?)^!macroend$', text, re.M | re.S)
    first_removal = ndis51_record_removal(body)
    kept = (lines[lines.index('ndis51_registry_done:') + 1:lines.index(record)]
            if first_removal and first_removal[0].strip() == record
            and 'ndis51_registry_done:' in lines and lines.count(record) == 1 else [])
    direct_delete = re.search(r'^\s*Delete(?: /REBOOTOK)? "\$SYSDIR\\drivers\\WKN51[UK]?\.SYS"', body, re.M | re.I)
    if (direct_delete or any(lines.count(command) != 1 for command in (checks[1], checks[2], checks[5]))
            or kept[:len(checks)] != checks or len(kept) != len(checks) + 5 or kept[-4:] != [
            'SetErrorLevel 2', 'Abort', 'ndis51_stubs_done:', '!endif']
            or not kept[len(checks)].startswith('MessageBox ') or not stub or not re.search(
                r'Delete /REBOOTOK "\$0"\n\s*System::Call .*GetFileAttributesA.*\n\s*Pop \$2\n'
                r'\s*\$\{If\} \$1 == -1\n\s*StrCmp \$2 2 0 \$\{failure\}\n\s*\$\{Else\}\n'
                r'.*?MoveFileExA\(t r0, p 0, i 4\) i \.r1.\n\s*StrCmp \$1 0 \$\{failure\}\n'
                r'\s*SetRebootFlag true', stub[1], re.S)):
        faults.append("the uninstaller must confirm each placed NDIS 5.1 stub is gone or queued before removing the record")
    records = re.search(r'^!macro RemoveKitRecords$(.*?)^!macroend$', text, re.M | re.S)
    lines = [x.strip() for x in records[1].splitlines()] if records else []
    marks = ['DeleteRegValue HKLM "${ARP}" "%s"' % name
             for name in ("Ndis51", "Ndis51K", "Ndis51Vxd", "Ndis51Service")]
    final = 'DeleteRegKey /ifempty HKLM "${ARP}"'
    places = [lines.index(x) if lines.count(x) == 1 else -1 for x in marks]
    # Only these instructions may appear: a label, another conditional or any
    # other command could skip or add a removal.
    # No comments and no line ending in a backslash: NSIS continues such a line
    # (a comment too), which would swallow the next command.
    allowed = re.compile(r'(?:!insertmacro RemoveKitDisplay|!ifdef WITH_NDIS|!endif|' +
                         re.escape(final) + r'|DeleteRegValue HKLM "\$\{ARP\}" "\w+")$')
    whitelisted = all(not x or (allowed.match(x) and not x.endswith('\\')) for x in lines)
    active = (whitelisted and -1 not in places and lines.count('!ifdef WITH_NDIS') == 1 and
              lines.count('!endif') == 1 and
              lines.index('!ifdef WITH_NDIS') < min(places) and max(places) < lines.index('!endif'))
    if (not records or -1 in places or places != sorted(places) or lines.count(final) != 1 or
            lines.index(final) < max(places) or lines[-1] != final or not active):
        faults.append("RemoveKitRecords must delete each NDIS ownership value before its only DeleteRegKey /ifempty of the record")
    if (not re.search(r'^\s*ExecWait .+ ndis51 oldstub', install[1], re.M) or
            re.search(r'^\s*Delete(?: /REBOOTOK)? "\$SYSDIR\\drivers\\WKN51K\.SYS"', install[1], re.M | re.I)):
        faults.append("Setup must use HOSTCTL oldstub to delete the verified v1.2 stub")
    return faults


def wpa_section(log, with_wpa):
    sections = re.findall(r'^Section: [^\r\n]* ->\(SecWpa\)(?=\r?$)', log, re.M)
    expected = ['Section: "-WPA supplicant" ->(SecWpa)'] if with_wpa else []
    if sections != expected:
        return ["the combined installer must have one hidden WPA section; other variants must omit it"]
    return []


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


# Every line of desktop.nsi that names DisplayName, in file order. The write
# and the two reads in ReadMaintenance are the only uses; nothing else may be
# added, whatever its form.
DISPLAY_NAME_LINES = [
    ("deleteregvalue", "HKLM", "${ARP}", "DisplayName"),
    ("writeregstr", "HKLM", "${ARP}", "DisplayName", "${KIT_DISPLAY_NAME}"),
    ("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"),
    ("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"),
    ("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"),
]
# In ReadMaintenance each read is followed by exactly these lines.
MAINTENANCE_BLOCKS = [
    [("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"), ("strcmp", "$0", "", "done", "refuse"), ("${endif}",)],
    [("readregstr", "$0", "HKLM", "${ARP}", "DisplayName"), ("strcmp", "$0", "${KIT_DISPLAY_NAME}", "0", "refuse"),
     ("readregstr", "$0", "HKLM", "${ARP}", "DisplayVersion")],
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
WPA_LINK = r"$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"


def wpa_start_menu_source(source):
    """Check the shortcut and its cleanup in the shared installer paths."""
    faults = []
    text = source.replace("\r\n", "\n")
    link = '"' + WPA_LINK + '"'
    group = '"' + STARTMENU + '"'
    cleanup = text.partition("!macro Cleanup prefix\n")[2].partition("!macroend")[0]
    for label, body, steps in (
            ("creation", text.partition('Section "WPA and WPA2 for Wi-Fi" SecSupplicant\n')[2].partition("SectionEnd")[0],
             (*START_MENU_CONTEXT,
              "CreateDirectory " + group, "CreateShortcut " + link + ' "$Prog\\WKWPA.EXE"',
              "SetShellVarContext all", "IfErrors failed")),
            ("preflight", text.partition("Function WpaPreflight\n")[2].partition("FunctionEnd")[0],
             ("SetShellVarContext current", "StrCpy $0 " + link, "SetShellVarContext all",
              'IfFileExists "$0" in_use', "IfFileExists " + link + " in_use")),
            ("pending removal", text.partition("!macro WpaQueuedPaths\n")[2].partition("!macroend")[0],
             ("SetShellVarContext current", "StrCpy $2 " + link, "SetShellVarContext all",
              "StrCmp $7 $2 q_hit", "StrCmp $7 " + link + " q_hit")),
            ("cleanup", cleanup,
             ("SetShellVarContext current", "StrCpy $DelPath " + link, "Call ${prefix}DelFile",
              'StrCpy $1 ""', "${If} $DelState == 2", "StrCpy $1 $DelPath", "${EndIf}",
              "RMDir " + group, "SetShellVarContext all",
              '!insertmacro DeleteWpaFile "${prefix}" ' + link, "RMDir " + group,
              '${If} $1 != ""', 'StrCpy $CleanupReason "Could not remove file $1."', "Goto keep", "${EndIf}")),
            ("cleanup diagnostics", cleanup,
             ("!insertmacro LeftFile " + link, "SetShellVarContext current",
              "!insertmacro LeftFile " + link, "SetShellVarContext all"))):
        commands = nsis_lines(body)
        expected = nsis_lines("\n".join(steps))
        if not any(commands[i:i + len(expected)] == expected for i in range(len(commands))):
            faults.append("wpasetup.nsi: incorrect Start menu context in " + label)
    for header, end, call in (
            ('Section "WPA and WPA2 for Wi-Fi" SecSupplicant', "SectionEnd", "Cleanup"),
            ("Function .onInstFailed", "FunctionEnd", "Cleanup"),
            ('Section "Uninstall"', "SectionEnd", "un.Cleanup")):
        body = text.partition(header + "\n")[2].partition(end)[0]
        if ("call", call) not in nsis_lines(body):
            faults.append("wpasetup.nsi: %s must call %s for Start menu cleanup" % (header, call))
    for prefix in ('""', '"un."'):
        if "!insertmacro Cleanup " + prefix + "\n" not in text:
            faults.append("wpasetup.nsi: missing Start menu cleanup for " + prefix)
    return faults


def installer_scripts():
    """Every tracked installer script and include, by file name."""
    return {name: open(os.path.join(HERE, name), encoding="ascii").read()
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
    """RDC INF Converter on every system (design record 0111, section 14):
    both programs placed before Setup branches by system, the Start menu
    items made for every system after the branches join, both refreshed
    during maintenance, and both cleaned up on rollback and Uninstall."""
    faults = []
    text = source.replace("\r\n", "\n")
    try:
        base = text.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
        uninstall = text.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
        finish = text.split("Function FinishNativeAddon\n", 1)[1].split("FunctionEnd", 1)[0]
    except IndexError:
        return ["desktop.nsi: the base section, Uninstall or FinishNativeAddon is missing"]
    extract = base.find('StrCpy $BaseOperation "extract base kit files"')
    branch = base.find('${If} $NativeWdm != ""', extract)
    placed = [base.find('File "../build/%s"\n  IfErrors failed' % name, extract)
              for name in ("INFCONV.EXE", "INFCONVC.EXE")]
    if extract < 0 or branch < 0 or not all(extract < at < branch for at in placed):
        faults.append("DESKTOP must place INFCONV.EXE and INFCONVC.EXE for every system, before the system branches")
    if "\n    ${AndIf} $Wdm9x == 1\n      Return\n" in base:
        faults.append("DESKTOP must place the base kit on the 98 family with no component too")
    joined = base.find("  write_uninstall_entry:\n")
    shortcut = base[joined:base.find("  StrCpy $Wdm95RegistrationStarted 1", joined)] if joined >= 0 else ""
    steps = ['CreateDirectory "' + STARTMENU + '"', '${If} $NativeWdm == ""',
             INFO_LINK, "${EndIf}", CONVERTER_LINK, "SetShellVarContext current", "IfErrors rollback"]
    maintenance = "\n".join((
        '    File "../build/HOSTCTL.EXE"', '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    File "../build/INFCONV.EXE"', '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    File "../build/INFCONVC.EXE"', '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    StrCpy $BaseOperation "create the Start menu items"',
        *("    " + line for line in START_MENU_CONTEXT),
        '    ClearErrors', '    CreateDirectory "' + STARTMENU + '"',
        '    ${If} $NativeWdm == ""', '      ' + INFO_LINK, '    ${EndIf}', '    ' + CONVERTER_LINK,
        '    SetShellVarContext current', '    IfErrors 0 +2', '      Call MaintenanceFailed',
        '    ${IfNot} ${IsNT}', '      Call RetireLegacyStartMenu', '    ${EndIf}',
        '    ${If} $AdoptLegacyKit == 1', '      ${If} $WdmNtAddon != 1', '        ClearErrors',
        '        StrCpy $BaseOperation "write UNINST.EXE"', r'        WriteUninstaller "$INSTDIR\UNINST.EXE"',
        '        IfErrors 0 +2', '          Call MaintenanceFailed', '      ${EndIf}',
        '      ClearErrors', '      StrCpy $BaseOperation "record the version"',
        '      WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"',
        '      IfErrors 0 +2', '        Call MaintenanceFailed', '    ${EndIf}',
        '    Call RemoveDeselectedComponents', '    Goto finished'))
    branch = re.search(r'^  Call CheckWdm95Choice\n  \$\{If\} \$Maintenance == 1\n'
                       r'(.*?)^  \$\{EndIf\}$', base, re.M | re.S)
    if not branch or not branch[1].endswith(maintenance + "\n"):
        faults.append("DESKTOP maintenance must place both converter programs and the Start menu items after "
                      "HOSTCTL, then refresh the adopted legacy uninstaller before recording the version")
    context = "\n".join("  " + line for line in START_MENU_CONTEXT)
    context += '\n  ClearErrors\n  CreateDirectory "' + STARTMENU + '"'
    if context not in shortcut:
        faults.append("DESKTOP must create the Start menu items in All Users on NT and the current Start menu on 9x")
    at = 0
    for step in steps:
        at = shortcut.find(step, at)
        if at < 0:
            faults.append("DESKTOP must make the Start menu items, Info where it is installed and the converter "
                          "on every system, where the system branches join, and roll back when one fails")
            break
    rollback = base[base.find("\n  rollback:\n"):base.find("\n  failed:\n")]
    failed = base[base.find("\n  failed:\n"):]
    remove_menu = "!insertmacro RemoveDesktopStartMenu"
    for label, body, lines in (
            ("the base rollback", rollback, [remove_menu]),
            ("the failed install", failed, ['Delete "$INSTDIR\\INFCONV.EXE"', 'Delete "$INSTDIR\\INFCONVC.EXE"']),
            ("the native add-on rollback", finish,
             ['Delete /REBOOTOK "$INSTDIR\\INFCONV.EXE"', 'Delete /REBOOTOK "$INSTDIR\\INFCONVC.EXE"', remove_menu]),
            ("Uninstall", uninstall,
             [remove_menu, 'Delete "$INSTDIR\\INFCONV.EXE"\n  IfErrors 0 infconv_removed\n    Sleep 250\n'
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


XP_NATIVE_KMDF_SECTION = 'Section "-XP native KMDF for NDIS 6.20"\n'
XP_CHILD_SECTION = 'Section "-XP Wi-Fi and NDIS 6.20 Setup"\n'


def xp_chain_source(source):
    """XP and Server 2003 (design record 0111, section 15): DESKTOP takes the
    child's switches right after reading the level switches, runs the child
    last and handles its exit code. Uninstall removes the child's WPA, then
    its NDIS 6.20, between the NDIS 5.1 refusal gates and the WDM 6.00 check."""
    faults = []
    text = source.replace("\r\n", "\n")

    def body(start, end):
        try:
            return text.split(start, 1)[1].split(end, 1)[0]
        except IndexError:
            return None

    def ordered(part, steps):
        at = 0
        for step in steps:
            at = -1 if part is None else part.find(step, at)
            if at < 0:
                return False
            at += len(step)
        return True

    init = body("Function .onInit\n", "\nFunctionEnd")
    if not ordered(init, ["  Call ReadLevelSwitches\n!ifdef WITH_WPA\n  ${If} $LevelSystem == \"WINXP\"\n"
                          "  ${OrIf} $LevelSystem == \"WIN2003\"\n    Call XpChildSwitches\n"]):
        faults.append("DESKTOP must take the child's switches on XP and Server 2003 right after ReadLevelSwitches")
    if not ordered(init, ["Call WpaDetect", "Call XpChildPlan"]):
        faults.append("DESKTOP must plan the XP child after WpaDetect")
    switches = body("Function XpChildSwitches\n", "\nFunctionEnd")
    if not ordered(switches, ['StrCpy $AddWpaRequested ""', 'StrCpy $NdisRequested ""', 'StrCpy $NdisExplicit ""',
                              '  ${GetOptions} $0 "/WKN6UNINSTALL" $1\n'
                              '  ${If} ${Errors}\n  ${OrIf} $1 != ""\n  ${OrIfNot} ${Silent}\n'
                              '    Return\n  ${EndIf}\n  Call ExtractXpChild\n',
                              'ExecWait \'"$PLUGINSDIR\\WPA\\SETUP.EXE" /S /WKN6UNINSTALL\' $0',
                              "IfErrors xp_child_start", "SetErrorLevel $0", "Quit"]):
        faults.append("DESKTOP must keep the child's switches from its own level reading and pass "
                      "/S /WKN6UNINSTALL with an empty value to the child, returning its exit code")
    refuse = body("Function XpChildRefuse\n", "\nFunctionEnd")
    if not ordered(refuse, ["Call AppendSetupLog", "/SD IDOK", "SetErrorLevel 2", "Quit"]):
        faults.append("DESKTOP's child refusal must log, show its reason and exit 2")
    child = text.find(XP_CHILD_SECTION)
    later = re.search(r"^Section\b(?! \"Uninstall\")", text[child + len(XP_CHILD_SECTION):], re.M) if child >= 0 else None
    if child < 0 or later:
        faults.append("DESKTOP's XP child section must be the last install section")
    section = body(XP_CHILD_SECTION, "\nSectionEnd")
    if not ordered(section, ["StrCmp $XpChildRun 1 0 xp_child_done", "Call ExtractXpChild", "IfErrors xp_child_failed",
                             "IfSilent xp_child_silent", 'StrCmp $Wdm600Machine "amd64" 0 xp_child_x86',
                             'StrCpy $1 " /XPX64DESKTOP"', "Goto xp_child_ndis",
                             "xp_child_x86:", 'StrCpy $1 " /XPX86DESKTOP"', "Goto xp_child_ndis",
                             "xp_child_silent:",
                             'StrCpy $1 " /S"',
                             "xp_child_ndis:",
                             "StrCpy $2 $XpChildWpa", 'StrCmp $WpaPageChoice "" +2', "StrCpy $2 $WpaPageChoice",
                             "StrCmp $2 1 0 +2", 'StrCpy $1 "$1 /WPA"',
                             "StrCmp $XpChildNdis 1 0 +2", 'StrCpy $1 "$1 /NDISLEVEL=6.20"',
                             'ExecWait \'"$PLUGINSDIR\\WPA\\SETUP.EXE"$1\' $0', "IfErrors xp_child_failed",
                             'StrCmp $0 0 xp_child_done\n  StrCmp $0 3010 0 xp_child_error\n'
                             '    SetRebootFlag true\n'
                             '    Push "Setup: the Wi-Fi and NDIS 6.20 Setup completed (restart flagged)."\n'
                             '    Call AppendSetupLog\n    Goto xp_child_done\n  xp_child_error:',
                             "Call AppendSetupLog", "SetErrorLevel $0",
                             "xp_child_failed:", "Call AppendSetupLog", "SetErrorLevel 2", "xp_child_done:"]):
        faults.append("DESKTOP's XP child section must pass the architecture-specific interactive NDIS choice or the silent "
                      "switches to the child, log and flag a restart on exit 3010, and pass on failure codes")
    wpa = body("Section /o \"-WPA supplicant\" SecWpa\n", "\nSectionEnd")
    if not ordered(wpa, ['${If} $LevelSystem == "WINXP"', '${OrIf} $LevelSystem == "WIN2003"',
                         "StrCpy $XpChildRun 1", "Goto wpa_done", "${EndIf}", "StrCmp $InstalledWpa 1 wpa_done"]):
        faults.append("DESKTOP's WPA section must leave XP and Server 2003 to the child section")
    remove = body("Function un.XpChildRemove\n", "\nFunctionEnd")
    if not ordered(remove, ['ReadRegStr $0 HKLM "${XPWPA_ARP}" "UninstallString"',
                            "ExecWait '\"$PLUGINSDIR\\WPAUN.EXE\" /S _?=$WINDIR\\WKWPASVC' $1",
                            "StrCmp $1 0 0 xp_remove_failed", 'ReadRegStr $0 HKLM "${XPWPA_ARP}" "UninstallString"',
                            "StrCmp $0 \"\" 0 xp_remove_restart",
                            'ReadRegStr $0 HKLM "${XPWKN6_ARP}" "UninstallString"',
                            "ExecWait '\"$PLUGINSDIR\\WKN6UN.EXE\" /S /WKN6UNINSTALL _?=$PLUGINSDIR' $1",
                            "StrCmp $1 0 0 xp_remove_failed", 'ReadRegStr $0 HKLM "${XPWKN6_ARP}" "UninstallString"',
                            "StrCmp $0 \"\" 0 xp_remove_restart", "Return",
                            "xp_remove_restart:", "SetErrorLevel 2", "Abort", "xp_remove_failed:",
                            "SetErrorLevel 2", "Abort"]):
        faults.append("DESKTOP Uninstall must remove the child's WPA, then its NDIS 6.20, waiting for each, "
                      "and keep the kit when one fails or waits for a restart")
    uninstall = body('Section "Uninstall"\n', "\nSectionEnd")
    if (not ordered(uninstall, [
            '    ndis51_uninstall_done:\n  ${EndIf}\n!endif\n'
            '!ifdef WITH_WPA\n  ${If} $LevelSystem == "WINXP"\n  ${OrIf} $LevelSystem == "WIN2003"\n'
            '    Call un.XpChildRemove\n', '  ${EndIf}\n!endif\n',
            '!insertmacro Ndis620ReadValue DWORD $InstalledWdm600', 'Call un.Wdm600Take', 'Call un.Wdm600Unused'])
            or uninstall.count('Call un.XpChildRemove') != 1):
        faults.append("DESKTOP Uninstall must remove the XP child's components after the NDIS 5.1 refusal "
                      "gates and before the WDM 6.00 in-use check")
    return faults


def expand_wkn6_source(source, guard, signals):
    """Expose the shared functions as instantiated by the WPA child."""
    signal_body = signals.split("!macro Wkn6OwnSignals check kit\n", 1)[1].split("!macroend", 1)[0]
    signal_body = signal_body.replace("${check}", "Wkn6RejectOwnSignal").replace("${kit}", "${KIT}")
    signal_body = signal_body.replace(r"SYSTEM\CurrentControlSet\Services", "${WKN6_SERVICES}")
    signal_body = signal_body.replace(r"SYSTEM\CurrentControlSet\Control\WkWdf", "${WKN6_OWN_CONTROL}")
    guard_body = guard.split("!macro Wkn6ServiceFunctions prefix clean final away\n", 1)[1]
    guard_body = guard_body.rsplit("!macroend", 1)[0]
    guard_body = re.sub(r'^!if "\$\{clean\}" == "0"\n.*?^!endif\n', "", guard_body, flags=re.M | re.S)
    guard_body = re.sub(r'^!(?:if "\$\{clean\}" == "1"|endif)\n', "", guard_body, flags=re.M)
    guard_body = (guard_body.replace("${prefix}", "un.").replace("${final}", "${NDIS620_FINAL}")
                  .replace("${away}", "${NDIS620_AWAY}"))
    return (source.replace('  !insertmacro Wkn6OwnSignals Wkn6RejectOwnSignal "${KIT}"\n', signal_body)
            .replace('!insertmacro Wkn6ServiceFunctions "un." 1 "${NDIS620_FINAL}" "${NDIS620_AWAY}"\n',
                     guard_body))


def xp_native_kmdf_source(desktop, native):
    """Check the native x86 framework lifecycle around the existing child."""
    faults = []

    def part(source, start, end):
        return source.partition(start)[2].partition(end)[0]

    def require(body, name, *steps):
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                faults.append("XP native KMDF: " + name)
                return

    require(desktop, "carry the child's x86 pins and place before the child",
            '!ifdef WITH_WPA & WITH_NDIS & KMDF_OWN_PAIR',
            'Call XpNativePreflight', 'Call XpNativeMaintenance',
            r'!define /file XP_NATIVE_LOADER_ID "../build/WKN6XP/WDFLDR.ID"',
            r'!define /file XP_NATIVE_CORE_ID "../build/WKN6XP/WDF01000.ID"',
            XP_NATIVE_KMDF_SECTION, 'Call XpNativeInstall', XP_CHILD_SECTION, 'ExecWait')
    child = part(desktop, XP_CHILD_SECTION, "SectionEnd")
    require(child, "undo a failed child and preserve its status",
            "Call XpNativeGuid", 'StrCpy $1 "$1 /WKN6RUN=$XpNativeChildRunId"',
            "xp_child_error:", "StrCpy $XpChildFailed 1", "Push $0",
            '$XpNativeChildRunId != ""', "/S /WKN6UNINSTALL /WKN6RUN=$XpNativeChildRunId",
            "Call XpNativeUndo", "Pop $0", "SetErrorLevel $0",
            "xp_child_failed:", "StrCpy $XpChildFailed 1", "Call XpNativeUndo", "SetErrorLevel 2")
    if "XpNativeRemoveChild" in child:
        faults.append("XP native KMDF: child failure cannot authorize NDIS removal")
    require(part(desktop, 'Section "Uninstall"', "SectionEnd"), "remove the child first",
            'Call un.XpChildRemove', 'Call un.XpNativeRemove')
    require(part(native, "!macro XpNativePlatform", "!macroend"), "restrict placement and teardown to XP/2003 x86",
            '$Wdm600Machine != "x86"', 'Return', '$LevelSystem != "WINXP"',
            '$LevelSystem != "WIN2003"', 'Return')
    require(part(native, "Function XpNativeCheck\n", "FunctionEnd"), "preflight both files and the registration",
            "Wkn6OwnSignals XpNativeNoOwnSignal", "Call XpNativeDriverDirectory",
            "XpNativeMember WDFLDR Loader", "Call XpNativeCheckFile", "IfErrors file_conflict",
            "XpNativeMember WDF01000 Core", "Call XpNativeCheckFile", "IfErrors file_conflict",
            'Str $0 "${XP_KMDF_VERSION}" "Service" failed', "Call XpNativeOpenService")
    require(part(native, "Function XpNativeCheckFile\n", "FunctionEnd"), "refuse a different final file",
            "final:", "Call XpNativeIdentity", 'StrCmp $R1 "" valid',
            'StrCmpS $R1 $XpNativeId 0 failed')
    require(part(native, "Function XpNativeStage\n", "FunctionEnd"), "reserve and journal before copying",
            'CreateFileA(t "$XpNativeFile.WKN", i 0xC0010000, i 0, p 0, i 1',
            "Call Wkn6HeldImageId", '"S:$XpNativeId|$XpNativeReceiptId"',
            "Ndis620FlushRecord", "ReadFile", "WriteFile", "FlushFileBuffers")
    require(part(native, "!macro XpNativePlace", "!macroend"), "journal a no-replace move and skip identical files",
            'Call XpNativeCheckFile', '${If} $R1 == ""', 'Call XpNativeTakeFile', 'Call XpNativeStage',
            'StrCmpS $R1 $XpNativeId 0 failed', 'StrCmpS $XpNativeFileId $XpNativeReceiptId 0 failed',
            '"P:$XpNativeId|$XpNativeReceiptId"', "Ndis620FlushRecord",
            'MoveFileExA(t "$XpNativeFile.WKN", t "$XpNativeFile", i 8)',
            'StrCpy $R5 P', 'Call XpNativeMovedFile', 'IfErrors failed',
            '"I:$XpNativeId|$XpNativeFileId"', '${Else}', 'Call XpNativeMovedFile',
            '"I:$XpNativeId|$XpNativeFileId"', '"$XpNativeRecord" "0"')
    require(part(native, "Function ${prefix}XpNativeMovedFile\n", "FunctionEnd"),
            "accept a changed file index only with a pending FAT receipt and matching digest",
            "StrCmpS $R1 $XpNativeReceiptHash 0 different",
            'StrCmp $XpNativeFileId "" different', "StrCmpS $XpNativeFileId $XpNativeReceiptId match",
            "StrCmp $R5 P 0 different", "StrCmp $XpNativeFat 1 0 different")
    require(part(native, "Function ${prefix}XpNativeServiceConfig\n", "FunctionEnd"), "require the typed service configuration",
            "QueryServiceConfigA", "StrCmp $2 1 0 invalid", "StrCmp $3 3 0 invalid",
            "StrCmp $4 1 0 invalid", 'StrCmp $0 "${XP_KMDF_PATH}" valid')
    require(part(native, "Function XpNativeInstall\n", "FunctionEnd"), "place both kit pins before registering the service",
            "XpNativePlace WDFLDR Loader", "${KMDF_OWN_X86_LOADER}",
            "XpNativePlace WDF01000 Core", "${KMDF_OWN_X86_LIBRARY}", "Call XpNativeOpenService",
            '${If} $XpNativeService == 0', 'Call XpNativeJournalService',
            'CreateServiceA(p $XpNativeScm, t "WkWdf01000", t "$XpNativeServiceTag", i 0x10005, i 1, i 3, i 1,',
            '"Ndis620KmdfService" 1', '${Else}', '"Ndis620KmdfService" 0')
    require(part(native, "Function XpNativeUndo\n", "FunctionEnd"), "roll back only this run's claims in reverse order",
            "Call XpNativeAcquire", "Call XpNativeRemovalGuard",
            '$XpNativeNewService == 1', 'Call XpNativeTakeService',
            '$XpNativeNewCore == 1', 'XpNativeMember WDF01000 Core', 'Call XpNativeTakeFile',
            '$XpNativeNewLoader == 1', 'XpNativeMember WDFLDR Loader', 'Call XpNativeTakeFile')
    require(part(native, "Function ${prefix}XpNativeRemovalGuard\n", "FunctionEnd"), "check the layer, adapters, and loaded drivers",
            'Call ${prefix}XpNativeLayerState', 'StrCmp $XpNativeLayer 2 0 blocked',
            'Call ${prefix}XpNativeLayerFilesAbsent', 'Call ${prefix}XpNativeProviderOwnedOrAbsent',
            'IfErrors blocked', 'Call ${prefix}Wkn6ServiceGuard', 'IfErrors blocked',
            'Call ${prefix}XpNativeDriversIdle')
    require(part(native, "Function ${prefix}XpNativeLayerFilesAbsent\n", "FunctionEnd"),
            "refuse live, parked, or staged WKN6 files outside the child record",
            r'\WKN6.SYS"', 'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 0 blocked',
            r'\WKN6.OLD"', 'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 0 blocked',
            r'\WKN6.NEW"', 'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 0 blocked')
    require(part(native, "Function XpNativeJournalService\n", "FunctionEnd"),
            "write and flush the service identifier before calling the SCM",
            "Call XpNativeGuid", '"Ndis620KmdfServiceTag" "$XpNativeServiceTag"', "Ndis620FlushRecord")
    require(part(native, "Function ${prefix}XpNativeTakeService\n", "FunctionEnd"),
            "delete only the registered, stopped service with Setup's identifier",
            'Call ${prefix}XpNativeReadServiceTag', 'Call ${prefix}XpNativeOpenService',
            'StrCmp $XpNativeServiceTag "" failed',
            'StrCmpS $XpNativeServiceDisplay $XpNativeServiceTag 0 failed',
            'Call ${prefix}XpNativeServiceConfig', 'QueryServiceStatus',
            'StrCmp $1 1 0 failed', 'DeleteService', 'Call ${prefix}XpNativeRegState',
            'StrCmp $2 2 0 failed', '"Ndis620KmdfServiceTag" failed')
    require(part(native, "Function ${prefix}XpNativeTakeFile\n", "FunctionEnd"), "delete only by an owned identity",
            'Call ${prefix}XpNativeReadReceipt', 'StrCmp $XpNativeReceipt 0 done',
            'StrCpy $Ndis620TakeId $XpNativeReceiptHash', 'StrCpy $Ndis620TakeId ""',
            'Call ${prefix}XpNativeMovedFile', 'IfErrors replaced',
            'StrCpy $XpNativeTakeFileId $XpNativeFileId', 'StrCpy $Ndis620TakeRecord 3',
            'Call ${prefix}Ndis620Take', 'StrCmp $Ndis620Taken "none" 0 failed',
            'replaced:', 'Call ${prefix}AppendSetupLog', 'forget:', 'DeleteKitValue')
    require(part(native, "Function ${prefix}XpNativeRemove\n", "FunctionEnd"),
            "log retained receipts and continue kit Uninstall",
            'kept:', 'Call ${prefix}AppendSetupLog', '!if "${prefix}" == "un."',
            "remove the devices and drivers that still use it", 'ClearErrors', 'Return', '!else', 'Abort')
    require(part(native, "Function XpNativeMaintenance\n", "FunctionEnd"), "remove the layer before the native pair during maintenance",
            'Call XpNativeRemoveChild', 'IfErrors blocked', 'Call XpNativeRemove')
    require(part(native, "Function ${prefix}XpNativeDriverDirectory\n", "FunctionEnd"),
            "compare both directory attribute masks numerically",
            "IntOp $0 $0 & 0x410", "IntCmp $0 0x10 0 invalid invalid",
            "IntOp $0 $0 & 0x410", "IntCmp $0 0x10 0 invalid invalid",
            "GetVolumeInformationA", '$3 == "FAT"', '$3 == "FAT32"', "StrCpy $XpNativeFat 1")
    require(part(native, "Function ${prefix}XpNativeAcquire\n", "FunctionEnd"),
            "accept abandoned writer mutex ownership", "WaitForSingleObject", "IntCmp $1 0x80 acquired_writer")
    require(part(native, "Function ${prefix}XpNativeProviderOwnedOrAbsent\n", "FunctionEnd"),
            "keep a foreign provider and its framework files",
            "Call ${prefix}XpNativeReadServiceTag", "Call ${prefix}XpNativeOpenService",
            "IfErrors blocked", 'StrCmp $XpNativeServiceTag "" blocked',
            'StrCmpS $XpNativeServiceDisplay $XpNativeServiceTag 0 blocked',
            'EnumDependentServicesA', 'StrCmp $1 0 blocked', 'StrCmp $3 0 0 blocked')
    require(part(desktop, "Function ${prefix}Ndis620Take\n", "FunctionEnd"), "check the deletion handle",
            "take_check:", "CreateFile", "Call ${prefix}Wkn6HeldImageId",
            'StrCmp $2 "" take_close', "StrCmpS $2 $XpNativeTakeFileId +3",
            'StrCpy $Ndis620Taken "none"', "Call ${prefix}Ndis620HeldId",
            "$2 == $Ndis620TakeId", "NtSetInformationFile", "take_close:")
    require(part(desktop, "Function XpChildSwitches\n", "FunctionEnd"), "refuse contradictory switches",
            'StrCmp $NdisRequested "6.20"', 'StrCmp $RemoveNdisRequested 1 xp_child_conflict',
            'StrCpy $NdisRequested ""', 'xp_child_conflict:', 'Call XpChildRefuse')
    require(part(desktop, "Function .onInstSuccess\n", "FunctionEnd"), "publish 3010 only for successful silent NDIS",
            "IfRebootFlag setup_finished_reboot", "$SetupComponentFailed != 1",
            "$XpChildFailed != 1", "$XpChildRun == 1",
            "$XpChildNdis == 1", "${Silent}", "SetErrorLevel 3010")
    for function, call in (("Function XpNativeCheck\n", "Call XpNativeQueued"),
                           ("Function ${prefix}XpNativeRemovalGuard\n", "Call ${prefix}XpNativeQueued")):
        require(part(native, function, "FunctionEnd"), "reject pending renames and inconclusive reads",
                call, "StrCmp $QueuedHit 0")
    require(native, "queue guard covers the two fixed native files and their stages",
            "XpNativeQueuedMember WDFLDR", "XpNativeQueuedMember WDF01000",
            r'\${member}.SYS" q_hit', r'\${member}.SYS.WKN" q_hit')
    if 'Delete /REBOOTOK' in native or re.search(r'WriteReg\w+.*XP_KMDF_VERSION', native):
        faults.append("XP native KMDF: preserve the optional mapping and avoid queued deletion")
    return faults


def installer_review_source(scripts):
    """Check repair, shared registry guards, restart results and shortcut ownership."""
    desktop = scripts["desktop.nsi"]
    guard = scripts["setup_wkn6_guard.nsh"]
    kmdf = scripts["setup_kmdf.nsh"]
    wpa = scripts["wpasetup.nsi"]
    queue = scripts["setup_pending_renames.nsh"]
    native = scripts["setup_xp_native_kmdf.nsh"]
    child = scripts["setup_wkn6xp.nsh"]

    def part(source, marker):
        return source.partition(marker)[2].partition("FunctionEnd")[0]

    checks = (
        (part(guard, "Function ${prefix}Wkn6ScanServices\n"),
         ("RegEnumKeyExW", "RegOpenKeyExW(p R6", "Call ${prefix}Wkn6CheckFrameworkDependency",
          "IfErrors service_guard_cleanup", 'w "Type"'), "scan registrations before filtering drivers"),
        (part(guard, "Function ${prefix}Wkn6CheckFrameworkDependency\n"),
         ('w "WKN6"', 'w "Wdf"', 'StrCmp $0 2 0 blocked', r'w "Parameters\Wdf"',
          "StrCmp $0 2 clear blocked", "Call ${prefix}Wkn6FrameworkServiceStopped",
          "IfErrors blocked", "Call ${prefix}Wkn6CheckServiceInstances"),
         "retain KMDF for a live client or an inconclusive read"),
        (part(guard, "Function ${prefix}Wkn6CheckServiceInstances\n"),
         ("$Wkn6PresentOnly == 1", "instances_close instances_list", "RegEnumValueW",
          "CM_Locate_DevNodeW", "IntCmp $0 0x0D instances_metadata"),
         "ignore absent devices and keep present or inconclusive instances"),
        (part(guard, "Function ${prefix}Wkn6FrameworkServiceStopped\n"),
         ("OpenServiceW", "StrCmp $2 1060 clear blocked", "QueryServiceStatus",
          "StrCmp $0 0 blocked", "StrCmp $2 1 clear"), "keep loaded services and inconclusive checks"),
        (part(kmdf, "Function KmdfConfigure\n"),
         ("Call ReadKmdfSwitches", "Call XpNativeReadRepairRoute", '$KmdfRequested != "none"',
          "Call InvalidKmdf", '$KmdfOwnRecord != ""', '"BootRemoval"',
          "$XpNativeRepairRoute == 1", "UnselectSection", "Return", 'StrCpy $KmdfRequested "own"'),
         "preserve native KMDF before defaulting to the private route on repair"),
        (part(kmdf, "Function KmdfReadInstalled\n"),
         ("${ElseIf} $RepairInstall == 1", 'ReadRegStr $KmdfOwnRecord', 'StrCpy $KmdfInstalled "own"'),
         "read the own-route journal during repair"),
        (desktop[desktop.find('Section "-WINWDM base"'):].partition("SectionEnd")[0],
         ("Call XpNativeResumeRepairJournal", "Call XpNativePreflight"), "resume before native preflight"),
        (part(native, "Function XpNativeResumeRepairJournal\n"),
         ("StrCmp $XpNativeRepairRoute 1 0 done", 'StrCmp $KmdfOwnRecord "" done',
          "Call KmdfMaintainOwn", "Call KmdfMaintenanceResult"), "settle the private-route journal"),
        (part(child, "Function Wkn6Install\n"),
         ("Call Wkn6Lock", '"DesktopRun" install_refused', 'DeleteKitValue "${WKN6_ARP}" "DesktopRun"',
          "Call Wkn6PrepareUninstaller", "Call Ndis620Apply", "Call Wkn6WriteLevel",
          "$Wkn6NewRegistration == 1", "$Ndis620Written == 1", '"DesktopRun" "$Wkn6Run"'),
         "only a fresh child install can claim rollback, and subsequent installers revoke that claim"),
        (part(child, "Function un.Wkn6Remove\n"),
         ("Call un.Wkn6Lock", '"DesktopRun" removal_retry', "StrCmp $2 2 removal_skip",
          "StrCmpS $0 $Wkn6Run 0 removal_skip", '"RemovalReady" removal_retry'),
         "verify the rollback token under the removal lock before changing the layer"),
        (part(child, "Function Wkn6RunSilentRemoval\n"),
         ('StrCpy $1 " /WKN6RUN=$Wkn6Run"', "/S$1 /WKN6UNINSTALL _?="),
         "forward the rollback token to the executing uninstaller"),
        (part(wpa, "Function .onInstSuccess\n"),
         ("${SectionIsSelected} ${SecNdis620}", "IfRebootFlag", "SetErrorLevel 3010"),
         "return 3010 for a selected NDIS install with a restart pending"),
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
        (queue, ("PendingFileRenameOperations", "q_scan:", "WideCharToMultiByte",
                 "StrCmp $2 0 q_next", "StrCmp $0 0 0 q_next", "!insertmacro ${paths}", "Goto q_scan"),
         "scan both sides of each rename and skip unrelated unrepresentable entries"),
        (native.partition("!macro XpNativeQueuedMember")[2].partition("!macroend")[0],
         ('GetFullPathName /SHORT $2 "$7"', '${IfNot} ${Errors}', '${EndIf}', "ClearErrors"),
         "clear errors even if the short-path lookup fails"),
        (native, ('!include "setup_pending_renames.nsh"', "ScanPendingRenames XpNativeQueued",
                  "ScanPendingRenames un.XpNativeQueued"), "share the queue reader in both directions"),
    )
    faults = decimal_string_comparisons(scripts)
    for body, steps, message in checks:
        for step in steps:
            _, found, body = body.partition(step)
            if not found:
                faults.append("Installer review: " + message)
                break
    return faults


def xp_kmdf_source(desktop, kmdf, wpa, wkn6):
    """Hold the x64 setup dependency and the two x86 payload rows."""
    faults = []

    def block(source, start, end):
        return source.partition(start + "\n")[2].partition("\n" + end)[0]

    def require(text, reason, *parts):
        at = 0
        for part in parts:
            at = text.find(part, at)
            if at < 0:
                faults.append(reason)
                return
            at += len(part)

    for old in ("NDIS 6.20 cannot be installed while the own KMDF",
                "NDIS 6.20 cannot be installed with the own KMDF",
                "NDIS 6.20 cannot share the KMDF framework",
                "xp_kmdf_keep"):
        if old in desktop or old in wpa or old in wkn6:
            faults.append("XP Setup still contains the old KMDF coexistence refusal")
            break
    if re.search(r"WKN6_X64_WDF(?:LDR|CORE)|WITH_WKN6X64_KMDF|Wkn6Kmdf(?:Place|Plan|Undo)", wpa + wkn6):
        faults.append("WPA Setup must not pin or place an amd64 KMDF pair")
    if any("createservice" in line.lower() and "wkwdf01000" in line.lower()
           for line in (wpa + wkn6).splitlines()):
        faults.append("WPA Setup must not create the WkWdf01000 service")

    rows = block(wkn6, "!macro Wkn6Payloads action", "!macroend")
    for define, target, suffix in (("XP", "xp", "XP"), ("2K", "w2k", "2K"), ("X64", "x64", "X64")):
        pins = '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"' if target != "x64" else '"" ""'
        require(rows, "WPA Setup changed the KMDF inputs for the WKN6 " + target + " row",
                f'!ifdef WITH_WKN6{define}\n  !insertmacro ${{action}} {target} '
                f'"${{WKN6_{suffix}_IMAGE}}" "${{WKN6_{suffix}_ID}}" {pins}\n!endif')

    install = block(wkn6, "Function Wkn6Install", "FunctionEnd")
    require(install, "WPA Setup must check own KMDF in the native view before the amd64 NDIS transaction",
            "Call Wkn6Lock", "Call Wkn6Enter", "IfErrors install_refused",
            'StrCmp $Wkn6Target "x64" 0 kmdf_pinned', "Call Wkn6RequireOwnKmdf",
            "IfErrors install_stop", "Goto kmdf_ready", "kmdf_pinned:",
            'StrCmp $Wkn6LoaderId "" kmdf_missing', 'StrCmp $Wkn6CoreId "" kmdf_missing',
            r'StrCpy $R0 "$Wkn6SystemDir\drivers\WDFLDR.SYS"', "Call Ndis620Identity",
            "StrCmpS $R1 $Wkn6LoaderId 0 kmdf_missing",
            r'StrCpy $R0 "$Wkn6SystemDir\drivers\WDF01000.SYS"', "Call Ndis620Identity",
            "StrCmpS $R1 $Wkn6CoreId 0 kmdf_missing",
            '"${WKN6_KMDF_VERSION}" "Service" kmdf_unregistered',
            '"${WKN6_KMDF_LIBRARY}" "Type" kmdf_unregistered',
            '"${WKN6_KMDF_LIBRARY}" "Start" kmdf_unregistered',
            'ReadRegStr $0 HKLM "${WKN6_KMDF_LIBRARY}" "ImagePath"',
            "kmdf_ready:", "Call Wkn6PrepareUninstaller", "Call Ndis620Apply",
            "install_stop:", "Call Wkn6Leave", "Call Wkn6RemovalLog",
            "SetErrorLevel 2", "Abort")
    if any(install.find(step) < install.find("Call Wkn6RequireOwnKmdf")
           for step in ("Call Wkn6PrepareUninstaller", "Call Ndis620Apply")):
        faults.append("WPA Setup must complete the own KMDF probe before any NDIS placement")
    require(install, "WPA Setup must stop x86 installation on an own-route conflict before checking the pinned pair",
            "  kmdf_pinned:\n  Call Wkn6CheckX86KmdfRoute\n  IfErrors install_stop\n"
            '  StrCmp $Wkn6LoaderId "" kmdf_missing')
    require(block(wkn6, "!macro Wkn6RejectOwnSignal key value", "!macroend"),
            "WPA Setup must reject present or unreadable x86 own-route signals",
            'StrCpy $R0 "${key}"', "StrCpy $R2 $Wkn6QueryAccess", 'StrCpy $R3 "${value}"',
            "Call Wkn6RegState\n  StrCmp $R1 1 0 kmdf_own_conflict")
    require(block(wkn6, "Function Wkn6CheckX86KmdfRoute", "FunctionEnd"),
            "WPA Setup must check x86 own-route receipts, services and boot state",
            '!insertmacro Wkn6RejectOwnSignal "${KIT}" "KmdfOwnSetup"',
            r'!insertmacro Wkn6RejectOwnSignal "Software\WINWDM\KmdfOwnSetup" ""',
            r'!insertmacro Wkn6RejectOwnSignal "${WKN6_SERVICES}\WkWdfH" ""',
            r'!insertmacro Wkn6RejectOwnSignal "${WKN6_SERVICES}\WkWdfBoot" ""',
            r'!insertmacro Wkn6RejectOwnSignal "${WKN6_SERVICES}\WkWdfLdr_wkc" ""',
            r'!insertmacro Wkn6RejectOwnSignal "${WKN6_SERVICES}\WkWdf01000_wkc" ""',
            '!insertmacro Wkn6RejectOwnSignal "${WKN6_OWN_CONTROL}" "ActiveBuild"',
            r'!insertmacro Wkn6RejectOwnSignal "${WKN6_OWN_CONTROL}\Boot" ""',
            "ClearErrors\n  Return\n  kmdf_own_conflict:",
            'StrCpy $Wkn6RemovalMessage "NDIS 6.20 on 32-bit Windows needs the framework pair in '
            "Windows' standard location (System32\\Drivers), and Setup found the kit's own KMDF route "
            "on this computer, or could not confirm that it is absent. Run the kit's DESKTOP Setup, "
            'untick KMDF (or run it with /REMOVE-KMDF), restart Windows, then run this Setup again. '
            'Nothing was changed."', "\n    SetErrors")
    enter = block(wkn6, "Function ${prefix}Wkn6Enter", "FunctionEnd")
    require(enter, "WPA Setup must use native filesystem and registry views on amd64",
            'StrCmp $Wkn6Target "x64" 0 enter_done', "Wow64DisableWow64FsRedirection",
            "StrCmp $0 0 enter_failed", "SetRegView 64")
    own = block(wkn6, "Function Wkn6RequireOwnKmdf", "FunctionEnd")
    require(own, "WPA Setup must verify both KMDF ownership records and the enabled native own route",
            "SetRegView 32", 'ReadRegStr $0 HKLM "${KIT}" "KmdfOwnSetup"',
            'StrCmp $0 "installed" 0 own_missing_32', 'StrCpy $R0 "${WKN6_OWN_JOURNAL}"',
            "StrCpy $R2 0x201", 'StrCpy $R3 "Prepared"', "Call Wkn6RegState",
            "StrCmp $R1 0 0 own_missing_32", 'StrCpy $R3 "BootRemoval"', "Call Wkn6RegState",
            "StrCmp $R1 1 0 own_missing_32", "SetRegView 64",
            'ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "Route"', 'StrCmp $0 "own" 0 own_missing',
            'StrCpy $R3 "PendingRoute"', "Call Wkn6RegState", "StrCmp $R1 1 own_route_ready",
            'ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "PendingRoute"', 'StrCmp $0 "own" 0 own_missing',
            'ReadRegStr $1 HKLM "${WKN6_OWN_CONTROL}" "KitRoot"',
            'ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "ActiveBuild"', 'StrCmp $0 "amd64-" 0 own_missing',
            r'ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfH" "Type"', "StrCmp $0 1 0 own_missing",
            r'ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfH" "Start"', "StrCmp $0 3 0 own_missing",
            r'ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfH" "ImagePath"',
            r'StrCmp $0 "$1\KMDF\amd64\WKWDFH.SYS" 0 own_missing',
            r'ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Type"', "StrCmp $0 1 0 own_missing",
            r'ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Start"', "StrCmp $0 0 0 own_missing",
            r'ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Group"', 'StrCmp $0 "Boot Bus Extender" 0 own_missing',
            r'ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "ImagePath"',
            r'StrCmp $0 "System32\Drivers\WKWDFB.SYS" own_ready',
            "own_missing_32:", "SetRegView 64", "own_missing:", "StrCpy $Wkn6RemovalMessage",
            "SetErrors", "Return", "own_ready:", "ClearErrors")
    if any(line[0] not in ("setregview", "readregstr", "readregdword", "strcmp", "strcpy", "seterrors",
                           "clearerrors", "return") and line != ("call", "Wkn6RegState")
           and not line[0].startswith(";") and not line[0].endswith(":")
           for line in nsis_lines(own)):
        faults.append("WPA Setup's own KMDF probe must be read-only")

    plan = block(desktop, "Function XpChildPlan", "FunctionEnd")
    require(plan, "DESKTOP must refuse silent x86 NDIS 6.20 with explicit or installed own KMDF before selecting components",
            '  ${If} $XpChildNdis == 1\n  ${AndIf} $Wdm600Machine != "amd64"\n  ${AndIf} ${Silent}\n'
            '    Call XpChildReadX86Kmdf\n    ${If} $KmdfExplicit == 1\n'
            '    ${AndIf} $KmdfRequested == "own"\n    ${OrIf} $2 == "own"\n',
            'StrCpy $0 "NDIS 6.20 on x86 requires the native KMDF pair and is not offered with the own KMDF framework. Remove the own KMDF (/REMOVE-KMDF) or leave out /KMDF=own, then run Setup again. Setup stopped before making changes."',
            "Call XpChildRefuse", "SelectSection ${SecWpa}")
    require(plan, "DESKTOP must select own KMDF for silent amd64 NDIS 6.20 and leave it out for the silent x86 default",
            '    ${If} $XpChildNdis == 1\n    ${AndIf} $Wdm600Machine == "amd64"\n'
            '    ${AndIf} ${Silent}\n      Call XpChildSelectKmdf\n'
            '    ${ElseIf} $KmdfExplicit != 1\n    ${AndIf} $KmdfInstalled == ""\n',
            '      ${If} $XpChildNdis != 1\n      ${OrIf} $Wdm600Machine == "amd64"\n'
            '      ${OrIf} ${Silent}\n        !insertmacro UnselectSection ${SecKmdf}\n')
    require(desktop, "DESKTOP must collect the XP family NDIS choice before installation",
            "Page custom XpChildNdisPage XpChildNdisLeave",
            "!define MUI_PAGE_CUSTOMFUNCTION_PRE XpChildKmdfPre", "!insertmacro MUI_PAGE_INSTFILES")
    require(block(desktop, "Function XpChildNdisPage", "FunctionEnd"),
            "DESKTOP must offer and remember the NDIS choice on both XP architectures when WPA is selected",
            '  ${If} $LevelSystem != "WINXP"\n  ${AndIf} $LevelSystem != "WIN2003"\n    Abort\n  ${EndIf}\n'
            '  ${IfNot} ${SectionIsSelected} ${SecWpa}\n    Abort\n  ${EndIf}\n',
            '${NSD_CreateCheckbox} 0 5u 100% 12u "NDIS 6.20 (Windows 7)"',
            '  ${If} $XpChildNdis == 1\n    ${NSD_Check} $XpChildNdisBox\n  ${EndIf}\n',
            '${If} $Wdm600Machine == "amd64"',
            '"NDIS 6.20 selects the own KMDF framework. Restart Windows after Setup before using NDIS 6.20."',
            '  ${Else}\n    ${NSD_CreateLabel}',
            '"NDIS 6.20 on 32-bit Windows uses the framework in Windows\' standard location. '
            'Setup places the kit\'s framework files there and leaves out the kit\'s own KMDF framework. Restart Windows after Setup before using NDIS 6.20."',
            "nsDialogs::Show")
    require(block(desktop, "Function XpChildNdisLeave", "FunctionEnd"),
            "DESKTOP must refuse an installed x86 own route before temporarily deselecting KMDF",
            '${NSD_GetState} $XpChildNdisBox $XpChildNdis',
            '  ${If} $Wdm600Machine == "amd64"\n    Return\n  ${EndIf}\n',
            '  ${If} $XpChildNdis == 1\n    Call XpChildReadX86Kmdf\n    ${If} $2 == "own"\n',
            'StrCpy $0 "NDIS 6.20 on 32-bit Windows cannot be used while the kit\'s own KMDF framework '
            'is installed. Remove the own KMDF (run Setup again, untick KMDF, or use /REMOVE-KMDF), '
            'restart Windows, then run Setup again. Setup stopped before making changes."',
            'Call XpChildRefuse\n    ${EndIf}\n    ${If} ${SectionIsSelected} ${SecKmdf}\n'
            '      StrCpy $XpChildRestoreKmdf 1\n      !insertmacro UnselectSection ${SecKmdf}\n    ${EndIf}\n'
            '  ${Else}\n    Call XpChildRestoreX86Kmdf\n  ${EndIf}')
    require(block(desktop, "Function XpChildRestoreX86Kmdf", "FunctionEnd"),
            "DESKTOP must restore KMDF only if the NDIS page deselected it",
            '  ${If} $XpChildRestoreKmdf == 1\n    !insertmacro SelectSection ${SecKmdf}\n'
            '    StrCpy $XpChildRestoreKmdf ""\n  ${EndIf}')
    require(block(desktop, "Function XpChildReadX86Kmdf", "FunctionEnd"),
            "DESKTOP must read the x86 own route receipt in repair mode",
            '  StrCpy $2 $KmdfInstalled\n  ${If} $RepairInstall == 1\n',
            '    ReadRegStr $2 HKLM "${ARP}" "KmdfOwnSetup"\n'
            '    ${If} $2 != ""\n      StrCpy $2 "own"\n    ${EndIf}\n  ${EndIf}')
    pre = block(desktop, "Function XpChildKmdfPre", "FunctionEnd")
    require(pre, "DESKTOP must select own KMDF for interactive amd64 NDIS 6.20 and restore x86 KMDF if WPA was cleared",
            '  ${If} $LevelSystem != "WINXP"\n  ${AndIf} $LevelSystem != "WIN2003"\n    Return\n  ${EndIf}\n',
            '  ${If} $Wdm600Machine == "amd64"\n  ${AndIf} $XpChildNdis == 1\n'
            '    !insertmacro SelectSection ${SecWpa}\n    Call XpChildSelectKmdf\n'
            '  ${ElseIf} $Wdm600Machine != "amd64"\n  ${AndIfNot} ${SectionIsSelected} ${SecWpa}\n',
            "Call XpChildRestoreX86Kmdf")
    if "MessageBox" in pre or "UnselectSection" in pre:
        faults.append("DESKTOP must select the amd64 dependency without a coexistence prompt")
    select = block(desktop, "Function XpChildSelectKmdf", "FunctionEnd")
    require(select, "DESKTOP must check the kit's Microsoft KMDF route during repair before selecting own KMDF",
            '  StrCpy $2 $KmdfInstalled\n  ${If} $RepairInstall == 1\n',
            '    !insertmacro KmdfReadMicrosoftRoute $2\n  ${EndIf}\n'
            '  ${If} $2 != ""\n  ${AndIf} $2 != "own"\n')
    require(select, "DESKTOP must refuse an installed non-own KMDF route before selecting own KMDF",
            '  ${If} $2 != ""\n  ${AndIf} $2 != "own"\n',
            'StrCpy $0 "NDIS 6.20 on x64 requires the own KMDF framework.',
            "    Call XpChildRefuse\n  ${EndIf}\n", "SelectSection ${SecKmdf}")
    microsoft_route = block(kmdf, "!macro KmdfReadMicrosoftRoute route", "!macroend")
    if microsoft_route != (
            '  ReadRegStr ${route} HKLM "${ARP}" "KmdfVersion"\n'
            '  ${If} ${route} == ""\n'
            '    ReadRegStr $0 HKLM "${ARP}" "KmdfSetupPending"\n'
            '    ReadRegStr $1 HKLM "${ARP}" "KmdfHelperWritten"\n'
            '    StrCmp "$0$1" "" +2\n'
            '      StrCpy ${route} "pending"\n'
            '  ${EndIf}'):
        faults.append("DESKTOP must read only the installed and pending Microsoft KMDF records for the route check")
    require(block(kmdf, "Function KmdfReadInstalled", "FunctionEnd"),
            "DESKTOP must classify a pending own KMDF receipt as own",
            '  ${If} $Maintenance == 1\n'
            '    ReadRegStr $KmdfInstalled HKLM "${ARP}" "KmdfVersion"\n'
            '    ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"\n'
            '    ${If} $KmdfInstalled == ""\n'
            '      ReadRegStr $0 HKLM "${ARP}" "KmdfSetupPending"\n'
            '      ReadRegStr $1 HKLM "${ARP}" "KmdfHelperWritten"\n'
            '      StrCmp "$0$1" "" +2\n'
            '        StrCpy $KmdfInstalled "pending"\n'
            '    ${EndIf}\n',
            '    ${If} $KmdfInstalled == ""\n    ${AndIf} $KmdfOwnRecord != ""\n'
            '      StrCpy $KmdfInstalled "own"')
    require(select,
            "DESKTOP must refuse an explicit contradiction and log the own KMDF selection",
            "${If} $KmdfExplicit == 1", '${AndIf} $KmdfRequested != "own"',
            "${OrIf} $KmdfRemoveRequested == 1", "Call XpChildRefuse",
            "SelectSection ${SecKmdf}", 'StrCpy $KmdfRequested "own"',
            'Push "Setup: selected the own KMDF component for amd64 NDIS 6.20."', "Call AppendSetupLog")
    require(block(kmdf, "Function KmdfInstall", "FunctionEnd"),
            "DESKTOP must request a restart after own KMDF installation on amd64",
            "Call KmdfInstallOwn", '${If} $KmdfOwnArch == "amd64"',
            '${AndIf} $KmdfResult == ""', "SetRebootFlag true")
    require(block(wpa, 'Section /o "NDIS 6.20 (Windows 7)" SecNdis620', "SectionEnd"),
            "WPA Setup must report the amd64 restart after NDIS placement",
            "Call Wkn6Install", '${If} $Wkn6Target == "x64"', '${OrIf} $Wkn6Target == "xp"',
            "SetRebootFlag true", '${If} $Wkn6Target == "x64"', "Call Wkn6RemovalLog")
    success = block(wpa, "Function .onInstSuccess", "FunctionEnd")
    require(success, "WPA Setup must return 3010 for successful NDIS 6.20 with a restart pending",
            '  ${If} ${SectionIsSelected} ${SecNdis620}\n'
            "    IfRebootFlag 0 +2\n      SetErrorLevel 3010\n  ${EndIf}")
    if nsis_lines(wpa).count(("seterrorlevel", "3010")) != 1:
        faults.append("WPA Setup must publish 3010 only on install success")
    require(block(desktop, "!macro GuardXpKmdfRemoval prefix", "!macroend"),
            "DESKTOP must lock and check the native WKN6 receipt before removing own KMDF",
            '${If} $Wdm600Machine == "amd64"', r't "Global\WdmKitNdis620"', "StrCmp $1 183",
            't "${XPWKN6_ARP}", i 0, i 0x101', "StrCmp $2 2 ${prefix}wkn6_kmdf_clear",
            "SetErrorLevel 2", "Abort")
    require(block(desktop, 'Section "-WINWDM base"', "SectionEnd"),
            "DESKTOP maintenance must guard KMDF removal before writing the kit",
            "Call CheckXpKmdfMaintenance", "Call RemoveDeselectedComponents")
    require(block(desktop, "Function CheckXpKmdfMaintenance", "FunctionEnd"),
            "DESKTOP must guard deselection of the installed own KMDF during maintenance",
            '${AndIf} $KmdfOwnRecord != ""', '${AndIfNot} ${SectionIsSelected} ${SecKmdf}',
            '!insertmacro GuardXpKmdfRemoval ""')
    require(block(desktop, 'Section "Uninstall"', "SectionEnd"),
            "DESKTOP Uninstall must guard own KMDF removal after removing the WPA and NDIS child",
            "Call un.XpChildRemove", '!insertmacro GuardXpKmdfRemoval "un."', "Call un.KmdfRemove")
    return faults


def ndis_label_source(source):
    """Check the DESKTOP components page's NDIS titles."""
    faults = []
    lines = [line for line in nsis_lines(source) if not line[0].startswith((";", "#"))]
    for line in lines:
        if line[:2] == ("section", "/o") and line[3:4] == ("SecNdis",) and len(line[2]) > 28:
            faults.append("DESKTOP SecNdis section title must be at most 28 characters")
        if line[:2] == ("sectionsettext", "${SecNdis}") and len(line[2]) > 28:
            faults.append("DESKTOP SecNdis label must be at most 28 characters")

    # Windows 98 SE and Me keep the section title "NDIS layer (optional)"; only
    # Windows 2000 is relabelled, because its NDIS 6.20 is a separate component.
    native_branch = (
        ("${if}", "$NativeNdis", "==", "5.0"),
        ("${andif}", "$LevelSystem", "==", "WIN2000"),
        ("sectionsettext", "${SecNdis}", "NDIS 5.1 layer (optional)"),
        ("${endif}",),
    )
    if native_branch not in zip(*(lines[i:] for i in range(len(native_branch)))):
        faults.append('DESKTOP must label native NDIS 5.0 on Windows 2000 "NDIS 5.1 layer (optional)"')
    # No later write may replace that label: the only other one is the
    # Windows 98 First Edition label, under its own system test.
    writes = [i for i, line in enumerate(lines)
              if line[:2] == ("sectionsettext", "${SecNdis}") and line[2]]
    first_edition = ("${if}", "$LevelSystem", "==", "WIN98")
    if ([lines[i][2] for i in writes] != ["NDIS 5.1 layer (optional)", "NDIS 5.0 layer (optional)"]
            or first_edition not in lines[writes[0]:writes[1]]):
        faults.append("DESKTOP must write one SecNdis label for native NDIS 5.0 and one for "
                      "Windows 98 First Edition alone")
    return faults


# The interactive first window's defaults (design record 0031): the highest
# offered levels per system, as the all-options readings install them with
# their switches (WDM, NDIS level; None where DESKTOP shows no NDIS layer, the
# XP family and Vista; there NDIS 6.20 is the Wi-Fi and NDIS 6.20 Setup's).
FULL_DEFAULT_LEVELS = {
    "WIN95": ("6.00", "6.20"), "WIN95R2": ("6.00", "6.20"),
    "WIN98": ("6.00", "5.0"), "WIN98SE": ("6.00", "5.1"), "WINME": ("6.00", "5.1"),
    "NT3": ("6.00", "6.20"), "NT4": ("6.00", "6.20"), "NT4SP3": ("6.00", "6.20"),
    "WIN2000": ("6.00", "5.1"),
    "WINXP": ("6.00", None), "WIN2003": ("6.00", None), "WINVISTA": ("6.00", None),
}
WDM_VERSIONS = ("1.00", "1.05", "1.10", "1.20", "6.00")
NDIS_VERSIONS = ("5.0", "5.1", "6.20")
NDIS_HIDDEN = ("WINXP", "WIN2003", "WINVISTA")


def level_policy(level_data):
    """{system: (WdmStates, NdisStates)} from setup_level_data.nsh."""
    policy, system = {}, None
    for line in level_data.replace("\r\n", "\n").split("\n"):
        found = re.search(r'\$LevelSystem == "([A-Z0-9]+)"', line)
        if found:
            system = found.group(1)
        found = re.search(r'StrCpy \$(Wdm|Ndis)States "([A-Z]+)"', line)
        if found and system:
            wdm, ndis = policy.get(system, ("", ""))
            policy[system] = (found.group(2), ndis) if found.group(1) == "Wdm" else (wdm, found.group(2))
    return policy


def full_default_levels(policy):
    """The levels the first window opens with, by the rule ApplyFullDefaults
    applies: the highest WDM choice offered (O) or approximate (A), the
    highest NDIS choice offered, and no NDIS level where the layer is hidden."""
    chosen = {}
    for system, (wdm, ndis) in policy.items():
        high_wdm = [v for v, s in zip(WDM_VERSIONS, wdm) if s in "OA"]
        high_ndis = [v for v, s in zip(NDIS_VERSIONS, ndis) if s == "O"]
        chosen[system] = (high_wdm[-1] if high_wdm else None,
                          None if system in NDIS_HIDDEN or not high_ndis else high_ndis[-1])
    return chosen


def full_defaults_source(source, level_data):
    """The interactive Setup opens with every offered component and the
    highest levels; /S, maintenance, a repair and any switch keep the earlier
    defaults; refused or hidden components stay off."""
    faults = []
    text = source.replace("\r\n", "\n")
    init = text.partition("Function .onInit\n")[2].partition("FunctionEnd")[0]
    if "    Call XpChildSwitches\n  ${EndIf}\n!endif\n  Call NoteFullDefaults\n" not in init:
        faults.append("DESKTOP .onInit must note the full defaults right after the XP family's switches")
    if "  Call KmdfConfigure\n  Call ApplyFullDefaults\n  Call ResolveLevels\n" not in init:
        faults.append("DESKTOP .onInit must apply the full defaults after KmdfConfigure, before ResolveLevels")
    note = text.partition("Function NoteFullDefaults\n")[2].partition("FunctionEnd")[0]
    for need in ("${IfNot} ${Silent}", '$WdmRequested == ""', '$NdisRequested == ""',
                 '$NdisOptionRequested == ""', '$NdisAdoptRequested == ""',
                 '$AddWpaRequested == ""', '$RemoveNdisRequested == ""',
                 '$RemoveWpaRequested == ""', '$Approximate == ""',
                 '$XpChildWpa == ""', '$XpChildNdis == ""', "StrCpy $FullDefaults 1"):
        if need not in note:
            faults.append("DESKTOP NoteFullDefaults must test " + need)
    body = text.partition("Function ApplyFullDefaults\n")[2].partition("FunctionEnd")[0]
    for need in ("StrCmp $FullDefaults 1 0 full_done", "StrCmp $Maintenance 1 full_done",
                 'StrCmp $RepairInstall "" 0 full_done', "StrCmp $KmdfExplicit 1 full_done",
                 "StrCmp $KmdfRemoveRequested 1 full_done", "StrCmp $KmdfAccepted 1 full_done",
                 '${If} $Wdm600Machine != "amd64"', "!insertmacro WdmLevels FullWdmLevel",
                 "Call ValidateNativeWdmChoice", "SectionGetText ${SecNdis} $0",
                 "!insertmacro NdisLevels FullNdisLevel", "${If} $WpaEnabled == 1",
                 '${AndIf} $KmdfOwnArch == "x86-98"', "${If} $KmdfAvail == 1",
                 '${DirState} "$WINDIR\\WINWDM" $0\n  StrCmp $0 1 full_done',
                 "${If} ${IsWinNT4}", 't "${HOSTKEY}"', "${If} $6 == 1\n    ${AndIf} $1 == \"6.00\"",
                 "${If} $6 == 1\n    ${AndIf} $3 == \"6.20\"", "Call XpNativeCheck\n      ${IfNot} ${Errors}"):
        if need not in body:
            faults.append("DESKTOP ApplyFullDefaults must keep " + need)
    if body.find("StrCpy $FullDefaults 2") < body.find("StrCmp $0 1 full_done"):
        faults.append("DESKTOP ApplyFullDefaults must mark the defaults only after every exception")
    wdm_rule = text.partition("!macro FullWdmLevel kind index version number label\n")[2].partition("!macroend")[0]
    ndis_rule = text.partition("!macro FullNdisLevel kind index version number label\n")[2].partition("!macroend")[0]
    if ('${If} $0 == "O"\n  ${OrIf} $0 == "A"' not in wdm_rule or "$WdmStates 1 ${index}" not in wdm_rule
            or '${If} $0 == "O"\n' not in ndis_rule or "${OrIf}" in ndis_rule or "$NdisStates 1 ${index}" not in ndis_rule):
        faults.append("DESKTOP full defaults must take the highest offered WDM (O or A) and NDIS (O) choices")
    chosen = full_default_levels(level_policy(level_data))
    for system, expected in sorted(FULL_DEFAULT_LEVELS.items()):
        if chosen.get(system) != expected:
            faults.append("DESKTOP full defaults on %s give %r, not the all-options levels %r"
                          % (system, chosen.get(system), expected))
    for system in sorted(set(chosen) - set(FULL_DEFAULT_LEVELS)):
        faults.append("DESKTOP full defaults have no all-options levels for " + system)
    return faults


def desktop_init_refusals(source, levels, kmdf):
    """Check that each early exit 2 records its reason in both Setup modes."""
    faults = []
    for script, start, end, count, logger in (
        (source, "!macro LockKit prefix", "!macroend", 1, "${prefix}AppendSetupLog"),
        (levels, "Function DetectLevelSystem", "FunctionEnd", 1, "AppendSetupLog"),
        (levels, "Function InvalidLevels", "FunctionEnd", 1, "AppendSetupLog"),
        (source, "Function ReadMaintenance", "FunctionEnd", 3, "AppendSetupLog"),
        (source, "Function CheckNativeWdmChoice", "FunctionEnd", 1, "AppendSetupLog"),
        (source, "Function WpaOption", "FunctionEnd", 1, "AppendSetupLog"),
        (kmdf, "Function InvalidKmdf", "FunctionEnd", 1, "AppendSetupLog"),
        (kmdf, "Function KmdfConfigure", "FunctionEnd", 3, "AppendSetupLog"),
        # The uninstaller's stops before anything is removed on 98 SE and Me.
        (source, "!macro CheckNdis9xRemoval prefix", "!macroend", 1, "${prefix}AppendSetupLog"),
        (source, "    log_retire_unsure:", "    log_retire_done:", 1, "un.AppendSetupLog"),
        (source, "    un_wpa_keep:", "  wpa_removed:", 1, "un.AppendSetupLog"),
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


def wpa_door_refusal_source(wpa, source):
    """The supplicant's uninstaller logs why it refuses, decides on the 98
    family by the door's registration rather than its file, deletes a VxD the
    removed protocol left, and the kit's uninstaller shows that reason."""
    faults = []
    wpa = wpa.replace("\r\n", "\n")
    init = wpa.partition("Function un.onInit\n")[2].partition("FunctionEnd")[0]
    lines = [line for line in nsis_lines(init.replace("\\\n", "")) if not line[0].startswith(";")]
    exits = [i for i, line in enumerate(lines) if line == ("seterrorlevel", "2")]
    door = [i for i in exits if lines[i - 1][0] == "messagebox"
            and any("supplicant protocol" in word for word in lines[i - 1])]
    if len(door) != 1 or lines[door[0] - 2] != ("call", "un.WpaSetupLog") or \
            lines[door[0] + 1:door[0] + 2] != [("abort",)]:
        faults.append("wpasetup.nsi un.onInit must log the door refusal before exit 2")
    pushes = [line for line in lines if line[0] == "push" and len(line) == 2]
    if len([p for p in pushes if p[1].startswith("WPA supplicant removal refused: ")]) != 2:
        faults.append("wpasetup.nsi un.onInit must log a reason for both door refusals")
    if 'IfFileExists "$SYSDIR\\WKNWPA.VXD" door_installed' in init or \
            'IfFileExists "$SYSDIR\\WKNWPA.VXD" 0 door_clear\n    Call un.Door9xRegistered' not in init or \
            "StrCpy $Door9xLeft 1" not in init:
        faults.append("wpasetup.nsi un.onInit must decide the 98-family door by its registration")
    registered = wpa.partition("Function un.Door9xRegistered\n")[2].partition("FunctionEnd")[0]
    if 'EnumRegKey $R5 HKLM "Enum\\Network\\WKNWPA" 0' not in registered or \
            'ReadRegStr $R7 HKLM "System\\CurrentControlSet\\Services\\Class\\NetTrans\\$R5" "DeviceVxDs"' not in registered:
        faults.append("wpasetup.nsi: the 98-family door check must read Enum\\Network\\WKNWPA and the NetTrans class")
    if '${If} $Door9xLeft == 1\n    StrCpy $DelPath "$SYSDIR\\WKNWPA.VXD"\n    Call un.DelFile' not in wpa:
        faults.append("wpasetup.nsi: the uninstaller must delete the VxD a removed door left")
    keep = source.replace("\r\n", "\n").partition("    un_wpa_keep:\n")[2].partition("  wpa_removed:")[0]
    if not keep.startswith("      Call un.WpaRefusalReason\n") or \
            not re.search(r'MessageBox MB_OK\|MB_ICONSTOP "[^"\n]*\$6" /SD IDOK', keep):
        faults.append("desktop.nsi: the uninstaller must show the supplicant's own refusal reason")
    return faults



def wpa_system_inf_source(wpa):
    """On 98 first edition and SE the door INF is also placed in the system's
    INF folder, never over a file there, and its identity recorded; the
    removal and a failed install delete it only while it is that file and
    declares the door, and the driver index is dropped each time, on those
    two systems alone (record 0036, section 3.13)."""
    faults = []
    wpa = wpa.replace("\r\n", "\n")
    place = wpa.partition("Function PlaceSystemInf\n")[2].partition("FunctionEnd")[0]
    cleanup = wpa.partition("Function ${prefix}Cleanup\n")[2].partition("FunctionEnd")[0]
    init = wpa.partition("Function un.onInit\n")[2].partition("FunctionEnd")[0]
    index = wpa.partition("Function ${prefix}DropDriverIndex\n")[2].partition("FunctionEnd")[0]
    sys_inf = "$WINDIR\\INF\\WKNWPA.INF"
    if ('    ${If} $LevelSystem == "WIN98"\n    ${OrIf} $LevelSystem == "WIN98SE"\n'
            '      Call PlaceSystemInf\n      StrCmp $InfOk 1 0 failed\n') not in wpa or \
            len(re.findall(r"^[ \t]*Call[ \t]+PlaceSystemInf\b", wpa, re.I | re.M)) != 1:
        faults.append("wpasetup.nsi: 98 first edition and SE alone must place the door INF in the INF folder")
    if "t \"" + sys_inf + "\", i 1) i .r0'\n  StrCmp $0 0 sys_failed" not in place or \
            'IfFileExists "' + sys_inf + '" 0 sys_copy\n    Call DoorInfCheck\n' not in place or \
            len(re.findall(r"CopyFile[AW]?\([^\n]*" + re.escape(sys_inf), wpa, re.I)) != 1 or \
            re.search(r'^[ \t]*(?:SetOutPath[ \t]+"?\$WINDIR\\INF|(?:File|CopyFiles|Rename)\b[^\n]*\$WINDIR\\INF)',
                      wpa, re.I | re.M):
        faults.append("wpasetup.nsi: the door INF must never be copied over a file in the INF folder")
    if ('  StrCpy $SysInfId "$IdValue"\n  ClearErrors\n  WriteRegStr HKLM "${ARP}" "SystemInfId" "$IdValue"\n'
            '  IfErrors sys_record\n  Call DropDriverIndex\n') not in place:
        faults.append("wpasetup.nsi: the door INF's identity must be recorded and the driver index dropped")
    deletes = re.findall(r'^[ \t]*(?:!insertmacro[ \t]+DeleteWpaFile[ \t]+"\$\{prefix\}"[ \t]+|Delete\b[^\n"$]*)"?'
                         + re.escape(sys_inf) + r'(?:["\s]|$)', wpa, re.I | re.M)
    if 'ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"' not in init or len(deletes) != 1 or \
            re.search(r"DeleteFile[AW]?\([^\n]*" + re.escape(sys_inf), wpa, re.I) or \
            ('      ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"\n'
             '      StrCpy $CleanupReason "Could not read SystemInfId in the supplicant uninstall record."\n'
             '      IfErrors keep\n      StrCpy $CleanupReason "SystemInfId in the supplicant uninstall record is empty."\n      StrCmp $SysInfId "" keep\n') not in cleanup or \
            '    Pop $0\n    ${If} $0 != 0\n' not in cleanup or \
            ('      ${If} $IdValue == $SysInfId\n      ${AndIf} $InfDoor == 1\n'
             '        !insertmacro DeleteWpaFile "${prefix}" "' + sys_inf + '"\n'
             '        ; gone only when its absence is read (FolderKind 0)\n'
             '        Push "' + sys_inf + '"\n        Call ${prefix}FolderKind\n        Pop $0\n'
             '        StrCpy $CleanupReason "Could not confirm the removal of ' + sys_inf + '."\n'
             '        StrCmp $0 0 0 keep\n'
             '        Call ${prefix}DropDriverIndex\n      ${ElseIf} $IdValue == ""\n'
             '      ${OrIf} $IdValue == $SysInfId\n') not in cleanup or \
            ('inspect it."\n        Goto keep\n      ${Else}\n') not in cleanup or \
            "  door_inf_done:\n  ClearErrors\n" not in wpa or \
            "the index still dropped\n      Call ${prefix}DropDriverIndex\n    ${EndIf}\n" not in cleanup or \
            cleanup.count("!insertmacro LeftAdd \"" + sys_inf + " (could not be told from another's: inspect it)\"") != 2:
        faults.append("wpasetup.nsi: the removal must delete the INF folder's door INF only while it is its own")
    if not index.startswith('  ${If} $LevelSystem == "WIN98"\n  ${OrIf} $LevelSystem == "WIN98SE"\n'
                            '    Delete "$WINDIR\\INF\\DRVIDX.BIN"\n    Delete "$WINDIR\\INF\\DRVDATA.BIN"\n') or \
            not index.endswith("  ${EndIf}\n  ClearErrors\n") or \
            '!insertmacro DropDriverIndex "un."' not in wpa:
        faults.append("wpasetup.nsi: the driver index must be dropped on 98 first edition and SE by Setup and its uninstaller")
    return faults


def wpa_cleanup_source(wpa, desktop):
    """The 9x child leaves its running image to the kit, and names each refusal."""
    def commands(text, start, end):
        body = text.partition(start + "\n")[2].partition(end)[0]
        return [line for line in nsis_lines(body.replace("\\\n", ""))
                if not line[0].startswith((";", "#"))]

    faults = []
    uninstall = commands(desktop, 'Section "Uninstall"', "SectionEnd")
    launch = nsis_lines(r"""
        ${If} ${IsNT}
          ClearErrors
          ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0
        ${Else}
          ClearErrors
          ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S /KITMAINT _?=$INSTDIR\WPA' $0
        ${EndIf}
        IfErrors un_wpa_keep
        StrCmp $0 0 wpa_removed
    """)
    child = [i for i, line in enumerate(uninstall)
             if line[0] == "execwait" and any(r"\wpa\uninst.exe" in word.lower() for word in line[1:])]
    if len(child) != 2 or child[0] < 2 or uninstall[child[0] - 2:child[0] - 2 + len(launch)] != launch:
        faults.append("desktop.nsi: kit Uninstall must pass /KITMAINT to the WPA child only on 9x")

    identity = commands(wpa, "!macro FileIdentityFunction prefix", "!macroend")
    open_identity = nsis_lines(r"""
        ${If} ${IsNT}
          System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80, i 7, i 0, i 3, i 0, i 0) i .r1'
        ${Else}
          System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80000000, i 3, i 0, i 3, i 0, i 0) i .r1'
        ${EndIf}
    """)
    opens = [i for i, line in enumerate(identity)
             if line[0] == "system::call" and "createfilea(" in line[1].lower()]
    if len(opens) != 2 or opens[0] < 1 or identity[opens[0] - 1:opens[0] + 4] != open_identity:
        faults.append("wpasetup.nsi: FileIdentity must open on 9x without FILE_SHARE_DELETE")

    cleanup = commands(wpa, "!macro Cleanup prefix", "!macroend")
    delete_file = commands(wpa, "!macro DeleteWpaFile prefix path", "!macroend")
    keep = cleanup.index(("keep:",)) if ("keep:",) in cleanup else len(cleanup)
    logger = [("push", "WPA supplicant removal refused: $CleanupReason"),
              ("call", "${prefix}WpaSetupLog")]
    if cleanup[keep + 1:keep + 3] != logger:
        faults.append("wpasetup.nsi: Cleanup must log its refusal at keep")

    def sets_reason(line):
        return (len(line) == 3 and line[:2] == ("strcpy", "$CleanupReason")
                and bool(line[2].strip()) and not line[2].startswith("$"))

    # Conditional jumps preserve the reason set on the preceding line.
    # The handlers for copy, identity and handoff errors join at keep too.
    for body in (cleanup[:keep], delete_file):
        for i, line in enumerate(body):
            targets = {word.lower() for word in line[1:]}
            if "keep" in targets and (i == 0 or not sets_reason(body[i - 1])):
                faults.append("wpasetup.nsi: Cleanup jump to keep has no reason: " + " ".join(line))
            if "keep_manual" in targets:
                faults.append("wpasetup.nsi: Cleanup must log before keep_manual")
            # The folder probes skip a single assignment. Other relative
            # jumps could enter a refusal without executing its reason.
            if any(re.fullmatch(r"[+-]\d+", target) for target in targets) and body[i:i + 2] != [
                    ("strcmp", "$0", "0", "+2"), ("strcpy", "$1", "1")]:
                faults.append("wpasetup.nsi: unexpected relative jump in Cleanup: " + " ".join(line))
    # The recording failure falls through to the copy handler's message.
    # Each entry to that handler must already have its own reason.
    copy_jumps = [i for i, line in enumerate(cleanup) if "keep_copy" in (word.lower() for word in line[1:])]
    copy_reason = ("strcpy", "$CleanupReason", r"Could not copy $Unin\UNINST.EXE to $Retry.")
    ownership_reason = ("strcpy", "$CleanupReason", "Could not record the identity and ownership of $Retry.")
    if (len(copy_jumps) != 1 or copy_jumps[0] < 1
            or cleanup[copy_jumps[0] - 1:copy_jumps[0] + 1] != [copy_reason, ("strcmp", "$0", "0", "keep_copy")]
            or keep < 3 or cleanup[keep - 3:keep - 1] != [ownership_reason, ("keep_copy:",)]
            or cleanup[keep - 1][0] != "messagebox"):
        faults.append("wpasetup.nsi: Cleanup fallthrough to keep must set a reason for each copy failure")
    if ("strcpy", "$CleanupReason", "Could not remove file $DelPath.") not in delete_file:
        faults.append("wpasetup.nsi: Cleanup file refusal must name the file path")

    child_section = commands(wpa, 'Section "Uninstall"', "SectionEnd")
    exits = [i for i, line in enumerate(child_section) if line == ("seterrorlevel", "2")]
    record_log = [("svc_record_unread:",),
                  ("push", "WPA supplicant removal refused: Could not read ServiceForeign in the supplicant uninstall record."),
                  ("call", "un.WpaSetupLog")]
    if len(exits) != 2 or exits[0] < 4 or not all(
            child_section[i + 1:i + 2] == [("abort",)] for i in exits) or (
            child_section[exits[0] - 4:exits[0] - 1] != record_log
            or child_section[exits[0] - 1][0] != "messagebox"
            or child_section[exits[1] - 2:exits[1]] !=
                [("call", "un.Cleanup"), ("strcmp", "$CleanOk", "1", "+3")]):
        faults.append("wpasetup.nsi: every exit 2 in the WPA Uninstall section must log a refusal")
    return faults


MEMORY_WARNING = ("This computer has $0 MB of memory. On Windows 2000 the driver for this Wi-Fi adapter "
                  "can need more than 120 MB of system memory when it starts, and with less than 768 MB "
                  "of memory installed the adapter may not start. You can continue; if the adapter does "
                  "not start, add memory and restart Windows.")


def memory_policy(target, megabytes):
    """Model of Wkn6MemoryPolicy: warn on Windows 2000 below 768 MB, after rounding up to 16 MB."""
    return target == "w2k" and (megabytes + 15) // 16 * 16 < 768


def wkn6_memory_source(wkn6):
    """The Windows 2000 low-memory warning: a default-Continue warning, logged, never a refusal."""
    wkn6 = wkn6.replace("\r\n", "\n")
    policy = wkn6.partition("Function Wkn6MemoryPolicy\n")[2].partition("FunctionEnd")[0]
    warn = wkn6.partition("Function Wkn6MemoryWarn\n")[2].partition("FunctionEnd")[0]
    install = wkn6.partition("Function Wkn6Install\n")[2]
    faults = []
    if 'StrCmp $Wkn6Target "w2k" 0 policy_done' not in policy or "IntCmp $0 768 0 policy_warn policy_done" not in policy:
        faults.append("the memory policy must warn only on the Windows 2000 target below 768 MB")
    if ("MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION|MB_DEFBUTTON1 \"$2\" /SD IDOK IDOK memory_done" not in warn
            or ('StrCpy $2 "%s"' % MEMORY_WARNING) not in warn
            or "Call Wkn6RemovalLog" not in warn):
        faults.append("the low-memory warning must keep its text, log it and default to Continue, also when silent")
    if install.find("Call Wkn6Enter") < 0 or not 0 <= install.find("Call Wkn6Enter") < install.find("Call Wkn6MemoryWarn") < install.find("Call Wkn6ReadLevel"):
        faults.append("Setup must warn about memory after the target is known and before it changes anything")
    return faults


def wkn6_level_source(wkn6):
    """The NDIS 6.20 child accepts the three levels HOSTCTL ndis6 version leaves (6.0, 6.1, 6.20)."""
    wkn6 = wkn6.replace("\r\n", "\n")
    read = wkn6.partition("Function ${prefix}Wkn6ReadLevel\n")[2].partition("FunctionEnd")[0]
    accept = nsis_lines("""
        IntCmp $Wkn6Value 0x614 level_done
        IntCmp $Wkn6Value 0x601 level_done
        IntCmp $Wkn6Value 0x600 level_done level_failed level_failed
        level_done:
    """)
    lines = nsis_lines(read)
    if not any(lines[i:i + len(accept)] == accept for i in range(len(lines))):
        return ["Wkn6ReadLevel must accept NdisMaxLevel 0x600, 0x601 and 0x614 and refuse any other"]
    return []


def wpa_level_source(source):
    source = source.replace("\r\n", "\n")
    init = nsis_lines(source.partition("Function .onInit")[2].partition("FunctionEnd")[0])
    init = [line for line in init if not line[0].startswith(";")]
    # The shell folders are the all-users ones first: the shortcut is in the
    # kit's Start menu group (record 0111, section 14).
    early = nsis_lines(r"""
        SetShellVarContext all
        Call ReadLevelSystem
        StrCmp $LevelSystem "WINXP" xp_family
        StrCmp $LevelSystem "WIN2003" xp_family
        ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"
        ClearErrors
        StrCmp $0 "5.1" xp_family
        StrCmp $0 "5.2" 0 validate_levels
        xp_family:
        StrCpy $XpFamily 1
        validate_levels:
        Call XpSelection
        !ifdef WITH_WKN6
        Call Wkn6ReadRun
        IfErrors invalid_run_token
        IfSilent 0 wpa_install
        ${GetParameters} $0
        ClearErrors
        ${GetOptions} $0 "/WKN6UNINSTALL" $1
        IfErrors wpa_install
        StrCmp $1 "" 0 wpa_install
        Call Wkn6RunSilentRemoval
        Goto wpa_install
        invalid_run_token:
        SetErrorLevel 2
        Abort
        wpa_install:
        !endif
        StrCmp $XpFamily 1 door_xp
    """)
    if init[:len(early)] != early:
        return ["WPA Setup must validate level switches before probing WPA or installing"]
    selection = source.partition("Function XpSelection")[2].partition("FunctionEnd")[0]
    refusal = [line for line in nsis_lines(selection.partition("invalid_level:")[2])
               if not line[0].startswith(";")]
    if refusal != nsis_lines("""
        Push "Invalid or unavailable reported level or Setup switch."
        Call Wkn6RemovalLog
        MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch." /SD IDOK
        SetErrorLevel 2
        Abort
    """):
        return ["WPA Setup's unavailable level refusal must exit 2 and suppress the message in silent mode"]
    token_block = selection.partition("  token:\n")[2].partition(
        "!ifdef WITH_WKN6\n    StrCmp $Wkn6Available")[0]
    checks = nsis_lines("""
        StrCpy $5 $2 11
        StrCmp $5 "/NDISLEVEL=" level_token
        StrCpy $5 $2 10
        StrCmp $5 "/NDISLEVEL" invalid_level
        StrCpy $5 $2 6
        StrCmp $5 "/NDIS6" invalid_level
        !ifdef WITH_WKN6
        StrCmpS $2 "/XPX64DESKTOP" 0 +2
        StrCpy $8 1
        StrCmpS $2 "/XPX86DESKTOP" 0 +2
        StrCpy $9 1
        !endif
        StrCmpS $2 "/WPA" 0 +2
        StrCpy $6 1
        Goto token_done
        level_token:
        StrCmp $3 0 0 invalid_level
        StrCmp $7 0 0 invalid_level
        StrCmp $2 "/NDISLEVEL=6.20" 0 invalid_level
        StrCpy $7 1
        token_done:
        StrCpy $2 ""
        StrCmp $1 "" 0 next_char
        !ifdef WITH_WKN6
        Call Wkn6Target
        StrCmp $Wkn6Target "x64" 0 desktop_ndis_done
        ${If} $8 == 1
        !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
        ${If} $7 == 1
        !insertmacro SelectSection ${SecNdis620}
        ${EndIf}
        ${EndIf}
        desktop_ndis_done:
        ${If} $Wkn6Target == "xp"
        ${If} $9 == 1
        !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
        ${If} $7 == 1
        !insertmacro SelectSection ${SecNdis620}
        ${EndIf}
        ${EndIf}
        ${EndIf}
        ${If} $Wkn6Available == 1
        ${If} $7 == 1
        IfSilent 0 ndis_selection_done
        !insertmacro SelectSection ${SecNdis620}
        ndis_selection_done:
        ${EndIf}
        ${Else}
        !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
        SectionSetText ${SecNdis620} ""
        StrCmp $7 1 invalid_level
        ${EndIf}
        !else
        StrCmp $7 1 invalid_level
        !endif
    """)
    if [line for line in nsis_lines(token_block) if not line[0].startswith(";")] != checks:
        return ["WPA Setup must lock DESKTOP choices by XP target and reject malformed, duplicate and unavailable level tokens"]
    tick_block = selection.partition("!ifdef WITH_WKN6\n    StrCmp $Wkn6Available 1 wpa_optional")[2].partition("  done:")[0]
    if [line for line in nsis_lines(tick_block) if not line[0].startswith(";")] != nsis_lines("""
        !endif
        StrCmp $XpFamily 1 0 done
        wpa_optional:
        StrCmp $6 1 done
        untick:
        !insertmacro UnselectSection ${SecSupplicant}
    """):
        return ["WPA Setup must start its supplicant box ticked for /WPA in an interactive run, and unticked without it"]
    return []


WKN6_DELETE_CALLS = {
    "un.Wkn6CleanOrphan": 'advapi32::DeleteService(p R3) i .r0 ?e',
    "un.Wkn6StopOrphan": 'advapi32::ControlService(p r7, i 1, p r6) i .r0 ?e',
    "un.Wkn6CleanVendor": 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r0',
    "un.Wkn6CleanLoader": 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r0',
    "un.Wkn6CleanEvent": 'advapi32::RegDeleteKeyW(p R1, w "$Wkn6Orphan") i .r0',
}


def wkn6_cleanup_calls(log, enabled):
    """Pin the service, driver-file and Event Log mutations in the XP child."""
    actual = []
    function = ""
    for line in log.splitlines():
        if line.startswith('Function: "'):
            function = line.split('"')[1]
        elif line.startswith("FunctionEnd"):
            function = ""
        elif line.startswith(("Plugin command: Call advapi32::DeleteService(p R3)",
                              "Plugin command: Call advapi32::ControlService(p ",
                              "Plugin command: Call ntdll::NtSetInformationFile(p R2,",
                              "Plugin command: Call advapi32::RegDeleteKeyW(")):
            actual.append((function, line.removeprefix("Plugin command: Call ")))
    expected = list(WKN6_DELETE_CALLS.items()) if enabled else []
    if actual != expected:
        return ["the child may remove generated services, driver files and Event Log sources only through the XP cleanup functions"]
    return []


def wkn6_identity(build, target):
    folder = os.path.join(build, target)
    with open(os.path.join(folder, "WKN6.SYS"), "rb") as f:
        payload = f.read()
    expected = "%d:%s" % (len(payload), hashlib.sha256(payload).hexdigest().upper())
    with open(os.path.join(folder, "WKN6.ID"), encoding="ascii") as f:
        if f.read() != expected:
            raise ValueError("%s/WKN6.ID does not match its image" % target)
    return payload, expected


def route_a_cng_wiring(source):
    """Check both DESKTOP placement paths before packaging."""
    apply = re.search(r"^Function Ndis620Apply\s*$(.*?)^FunctionEnd$",
                      source, re.M | re.S)
    lines = [line.strip() for line in apply[1].splitlines()] if apply else []
    call = "Call Ndis620CngApply"
    try:
        first = lines.index(call)
        second = lines.index(call, first + 1)
        branch = lines.index("StrCmp $Ndis620State 2 apply_companion")
        start = lines.index("StrCpy $Ndis620Started 1")
        flush = lines.index("!insertmacro Ndis620FlushFile $Ndis620Stage")
        rename = lines.index('Rename "$Ndis620Stage" "$Ndis620File"')
        companion = lines.index("apply_companion:")
        done = lines.index("apply_done:")
        if (lines.count(call) == 2 and branch < start < flush < first < rename < companion < second < done
                and lines[companion + 1:second][-1:] == ['StrCmp $Ndis620Started "" 0 apply_done']
                and lines[first + 1] == lines[second + 1] == "IfErrors apply_failed"):
            return
    except (ValueError, IndexError):
        pass
    raise ValueError("desktop.nsi must call Ndis620CngApply before the new layer move and on the existing layer branch")


def route_a_cng_payload(build, embedded):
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
        raise ValueError("DESKTOP/SETUP.EXE lacks the current RDCCNG.SYS payload or identity")
    if embedded[1:].count(payload) != 1:
        raise ValueError("DESKTOP/SETUP.EXE contains more than one RDCCNG.SYS payload")


def ndis95_time_payload(build, embedded):
    with open(os.path.join(build, "RDCN95.SYS"), "rb") as f:
        payload = f.read()
    if embedded[1:].count(payload) != 1:
        raise ValueError("DESKTOP/SETUP.EXE must contain the current RDCN95.SYS payload exactly once")


def wkn6_release_payloads(build, embedded):
    """Verify the bytes and identities in the actual child being staged."""
    expected = {target: wkn6_identity(build, target) for target in WKN6_TARGETS}
    header = embedded[0] if embedded else b""
    for target, (payload, identity) in expected.items():
        if payload not in embedded[1:] or identity.encode("ascii") + b"\0" not in header:
            raise ValueError("DESKTOP/WPA/SETUP.EXE lacks the current %s payload or identity" % target)


def wkn6_kmdf_payload(files):
    """WPA Setup has no KMDF images among its embedded files."""
    return ["WPA Setup must not embed " + os.path.basename(src)
            for src, _, _, _ in files
            if os.path.basename(src).upper() in ("WDFLDR.SYS", "WDF01000.SYS")]


def wkn6_payload(defines, files, data, build, log):
    targets = [target for target in WKN6_TARGETS if "-DWITH_" + target in defines]
    matches = [entry for entry in files if os.path.basename(entry[0]).lower() == "wkn6.sys"]
    if len(matches) != len(targets) or len(data) != len(targets):
        return ["the installer must pack WKN6.SYS once for each enabled WKN6 target"]
    faults = []
    for target, (_, oname, _, size), embedded in zip(targets, matches, data):
        if oname != "$Ndis620Stage":
            faults.append("%s/WKN6.SYS must extract to the transaction's staged path" % target)
        try:
            payload, identity = wkn6_identity(build, target)
        except (OSError, ValueError) as error:
            faults.append(str(error))
            continue
        if size != len(payload) or embedded != payload:
            faults.append("embedded WKN6.SYS does not match build/%s/WKN6.SYS" % target)
        if ('!define: "%s"="%s"' % (WKN6_TARGETS[target], identity)) not in log.splitlines():
            faults.append("the compiled %s/WKN6.SYS identity does not match its image" % target)
    return faults

def wks600_input_problems(build):
    """Check the architecture and native subsystem of each production stub."""
    problems = []
    for name, (machine, magic) in WKS600_INPUTS.items():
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


def check(makensis, build, scratch):
    """Compile every variant, then put back the release installers the
    compiles wrote over (the last variant is not the release one)."""
    kept = []
    for parts in (("DESKTOP", "SETUP.EXE"), ("DESKTOP", "WPA", "SETUP.EXE")):
        path = os.path.join(build, *parts)
        if os.path.isfile(path):
            copy = os.path.join(scratch, "release-" + "-".join(parts))
            shutil.copyfile(path, copy)
            kept.append((copy, path))
    try:
        return check_variants(makensis, build, scratch)
    finally:
        for copy, path in kept:
            shutil.copyfile(copy, path)


def wpa_payload_sources(files, build):
    """The payloads of the same installed name need distinct build paths."""
    ndis = os.path.join(SRC, "ndis")
    required = {
        ("wknwpap.sys", "wknwpap.sys"): os.path.join(build, "WKNWPAP.SYS"),
        ("wknwpap.sys", "wknwpa64.sys"): os.path.join(build, "WKNWPAPX64", "WKNWPAP.SYS"),
        ("wknwpap.inf", "wknwpap.inf"): os.path.join(ndis, "wknwpap.inf"),
        ("wknwpa64.inf", "wknwpap.inf"): os.path.join(ndis, "wknwpa64.inf"),
    }
    present = {(os.path.basename(src).lower(), (oname or os.path.basename(src)).lower())
               for src, oname, _, _ in files}
    missing = [f"{src} -> {name}" for src, name in required if (src, name) not in present]
    return required, missing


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
        expected = ["ClearErrors"]
        for stub in WKS600_STUBS:
            expected += [f'File "/oname=$Wdm600Stage\\{stub}" "../build/{folder}/{stub}"',
                         "IfErrors failed"]
        # IfErrors clears the flag. Each File failure must jump to SetErrors,
        # and successful extraction must return before reaching that label.
        if lines != expected + ["Return", "failed:", "SetErrors"]:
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
                        r'MessageBox .+\nSetErrorLevel 2\nAbort "\$KmdfResult"\n'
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
        raise ValueError("standalone WPA Setup packs " + source)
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
            '"${VXD}" "StaticVxD"', '"${W120VXD}" "StaticVxD"', '"${N51VXD}" "StaticVxD"')
    durable = re.search(r'^Section "-Registry durability"\n(.*?)^SectionEnd', desktop, re.M | re.S)
    if not durable:
        faults.append('missing section "-Registry durability"')
    else:
        ordered(durable.group(1), "Registry durability", "Call CheckRegistry9x",
                "SetRebootFlag false", "SetErrorLevel 2", "Abort")
        later = desktop[durable.end():].split('Section "Uninstall"', 1)[0]
        if any(line.strip() not in (XP_NATIVE_KMDF_SECTION.strip(), XP_CHILD_SECTION.strip())
               for line in re.findall(r"^Section\b.*$", later, re.M)):
            faults.append('Only the XP KMDF and child sections may follow "-Registry durability" among install sections')
    for name in (".onInstFailed", "un.onUninstFailed"):
        if "!insertmacro FlushRegistryQuietly" not in body(desktop, name):
            faults.append(name + " must flush the registry")
    uninstall = desktop.split('Section "Uninstall"', 1)[-1].split("SectionEnd", 1)[0]
    ordered(uninstall, "Uninstall durability", 'DeleteRegKey HKLM "${ARP}"',
            "Call un.FlushRegistry9x", "SetRebootFlag false", "Abort",
            'Delete /REBOOTOK "$INSTDIR\\UNINST.EXE"')
    records = desktop.split("!macro RemoveKitRecords\n", 1)[-1].split("!macroend", 1)[0]
    ordered(records, "RemoveKitRecords", 'DeleteRegValue HKLM "${ARP}" "KmdfRegistrationMissing"',
            "!ifdef WITH_NDIS", 'DeleteRegKey /ifempty HKLM "${ARP}"')
    install = body(kmdf98, "Kmdf98Install")
    ordered(install, "Kmdf98Install", "Call Kmdf98Check", '"Kmdf98Setup" "pending"',
            '"WDFLDR.SYS"', '"WDF01000.SYS"', '"WKDPROV.SYS"', '"WdfLdrSize"',
            '"ActiveBuild" "${KMDF98_BUILD}"', '"Route" "own"', '"Kmdf98Setup" "installed"')
    # Flush after recording the install, then read back the selection.
    ordered(install, "Kmdf98Install durability", '"Route" "own"', '"Kmdf98Setup" "installed"',
            '!insertmacro Kmdf98Flush "${KMDF98_CONTROL}"',
            "Kmdf98Back Str", 'Kmdf98Back Sha', '"Route" "own"', "SetRebootFlag true")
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
        ordered(text, "Kmdf98Remove", '"Route"', '"ActiveBuild"', "Builds\\$3", 'Delete "$1\\WKDPROV.SYS"',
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
    ordered(body(desktop, "RemoveDeselectedComponents"), "maintenance", "Call CheckNdis9xRemoval",
            "Call CheckNdisRemoval", '"Kmdf98Setup"', "Call KmdfRemove",
            "Call Wdm600Remove", "Call Wdm120Remove")
    uninstall = desktop[desktop.find('Section "Uninstall"'):]
    ordered(uninstall, "uninstaller", '"Kmdf98Setup"', "$Kmdf98Record != \"\"", "Call un.KmdfRemove",
            "Call un.Remove98Supplement")
    ordered(desktop, "payload", "!define KMDF_OWN_98", '!include "../build/KMDF98/KMDF98.NSH"',
            '!include "setup_kmdf.nsh"', '!include "setup_kmdf98.nsh"')
    return faults


def check_variants(makensis, build, scratch):
    prepare(scratch, build)
    roots = [build, os.path.join(SRC, "resources"), os.path.join(SRC, "ndis")]
    index = inputs(roots)
    hashes = {}
    faults = 0
    with open(os.path.join(HERE, "desktop.nsi"), encoding="ascii") as f:
        source = f.read()
    try:
        route_a_cng_wiring(source)
    except ValueError as error:
        print("  FAIL " + str(error))
        faults += 1
    with open(os.path.join(HERE, "setup_levels.nsh"), encoding="ascii") as f:
        levels = f.read()
    with open(os.path.join(HERE, "wpasetup.nsi"), encoding="ascii") as f:
        wpa = f.read()
    with open(os.path.join(HERE, "setup_kmdf.nsh"), encoding="ascii") as f:
        kmdf = f.read()
    with open(os.path.join(HERE, "setup_level_data.nsh"), encoding="ascii") as f:
        level_data = f.read()
    with open(os.path.join(HERE, "setup_wkn6xp.nsh"), encoding="ascii") as f:
        wkn6_text = f.read()
    from pathlib import Path
    wkn6_text = expand_wkn6_source(
        wkn6_text, (Path(HERE) / "setup_wkn6_guard.nsh").read_text(encoding="ascii"),
        (Path(HERE) / "setup_wkn6_own_signals.nsh").read_text(encoding="ascii"))
    native = (Path(HERE) / "setup_xp_native_kmdf.nsh").read_text(encoding="ascii")
    with open(os.path.join(HERE, "setup_kmdf98.nsh"), encoding="ascii") as f:
        kmdf98_text = f.read()
    for fault in (system_pointer_faults(HERE) + wkn6_memory_source(wkn6_text) + wkn6_level_source(wkn6_text)
                  + display_name_source(source) + approximate_source(source)
                  + wdm9x_source(source, levels) + supplement2000_source(source)
                  + ndis51_source(source) + wpa_level_source(wpa)
                  + desktop_init_refusals(source, levels, kmdf) + wpa_door_refusal_source(wpa, source)
                  + wpa_cleanup_source(wpa, source) + wpa_system_inf_source(wpa)
                  + wks600_staging_source(source, kmdf)
                  + wks600_stage_directory_source(source) + wks600_uninstall_source(source)
                  + kmdf98_source(source, kmdf, kmdf98_text)
                  + converter_source(source) + wpa_start_menu_source(wpa)
                  + no_desktop_shortcuts(installer_scripts())
                  + ndis_label_source(source) + full_defaults_source(source, level_data)
                  + xp_chain_source(source) + xp_kmdf_source(source, kmdf, wpa, wkn6_text)
                  + xp_native_kmdf_source(source, native)
                  + installer_review_source(installer_scripts())):
        print("  FAIL " + fault)
        faults += 1
    # Build the child for every payload selection, even when checking
    # an existing release tree. Leave the supported child in place so that
    # the parent WPA variant checks the same bytes it takes into the kit.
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
        logged = installer_files(log, True)
        route6_stages = {"WKN6R.SYS": "$pluginsdir\\n6rtpl.tmp",
                         "WKN6ADPT.DLL": "$pluginsdir\\n6adpt.tmp",
                         "WKN6A32.DLL": "$pluginsdir\\n6a32.tmp"}
        with_ndis = script == "desktop.nsi" and "-DWITH_NDIS" in defines
        expected = {}
        for name, stage in route6_stages.items():
            key = (name.lower(), stage)
            entries = [(os.path.basename(src).lower(), oname.lower())
                       for src, oname, _, _, _, _ in logged
                       if os.path.basename(src).lower() == key[0] or oname.lower() in key]
            if with_ndis:
                expected[key] = os.path.join(build, "N51", name)
                if entries != [key]:
                    print("  FAIL missing or renamed %s staging payload" % name)
                    faults += 1
            elif entries:
                print("  FAIL %s must be omitted from this variant" % name)
                faults += 1
        for fault in wks600_payloads(log, script, build):
            print("  FAIL " + fault)
            faults += 1
        files = [(src, oname, int(compressed), int(usize or compressed), scope, path)
                 for src, oname, compressed, usize, scope, path in logged
                 if (not oname.startswith("$PLUGINSDIR\\")
                     or oname.lower() in route6_stages.values()
                     or os.path.basename(src).lower() == "wpadet.exe")]
        if script == "desktop.nsi" and "-DWITH_WPA" in defines and not any(os.path.basename(src).lower() == "wpadet.exe"
                                      for src, *_ in files):
            print("  FAIL WPADET.EXE is missing from the combined installer")
            faults += 1
        if not files:
            print("  the compiler packed no File: the script names none")
            faults += 1
            continue
        if script == "wpasetup.nsi":
            expected, absent = wpa_payload_sources([line[:4] for line in files], build)
            for payload in absent:
                print("  FAIL missing WPA protocol payload " + payload)
                faults += 1
        data = blocks(saved)
        if script == "desktop.nsi":
            cng = [entry for entry in files if os.path.basename(entry[0]).lower() == "rdccng.sys"]
            if len(cng) != int("-DWITH_NDIS" in defines):
                print("  FAIL RDCCNG.SYS must be packed once and only with NDIS")
                faults += 1
            if "-DWITH_NDIS" in defines:
                try:
                    route_a_cng_payload(build, data)
                except (OSError, ValueError) as error:
                    print("  FAIL " + str(error))
                    faults += 1
        time_stubs = [entry for entry in logged
                      if os.path.basename(entry[0]).lower() == "rdcn95.sys"]
        if len(time_stubs) != int(with_ndis):
            print("  FAIL RDCN95.SYS must be packed once and only with DESKTOP NDIS")
            faults += 1
        if with_ndis:
            try:
                ndis95_time_payload(build, data)
            except (OSError, ValueError) as error:
                print("  FAIL " + str(error))
                faults += 1
        if set(WKN6_DEFINES) <= set(defines):
            try:
                wkn6_release_payloads(build, data)
            except (OSError, ValueError) as error:
                print("  FAIL " + str(error))
                faults += 1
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
        wkn6_data = []
        for source_path, oname, compressed, usize, scope, path in files:
            src, usize = os.path.basename(source_path), int(usize)
            name = oname or src
            key = (src.lower(), usize)
            try:
                exact = wks600_payload_source(source_path, oname, scope, path, script, build)
            except ValueError:
                exact = None  # Already reported by wks600_payloads.
            if exact is None:
                exact = expected.get((src.lower(), name.lower()))
            else:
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
            if src.lower() == "wkn6.sys":
                wkn6_data.append(block)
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
        with_wkn6 = bool(set(WKN6_DEFINES).intersection(defines))
        for fault in wkn6_payload(defines, [entry[:4] for entry in files], wkn6_data, build, log):
            print("  FAIL " + fault)
            faults += 1
        if script == "wpasetup.nsi":
            for fault in wkn6_cleanup_calls(log, with_wkn6) + wkn6_kmdf_payload([entry[:4] for entry in files]):
                print("  FAIL " + fault)
                faults += 1
            ndis_section = 'Section: "NDIS 6.20 (Windows 7)" ->(SecNdis620)'
            if (ndis_section in log) != with_wkn6:
                print("  FAIL the child NDIS 6.20 offer must follow its payload")
                faults += 1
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
    for short in ("LDR", "LIB", "PROV", "VXD"):
        lines += ["!define KMDF98_%s_SIZE 1" % short, "!define KMDF98_%s_SHA %s" % (short, "0" * 64)]
    for short in ("LDR", "LIB"):
        lines += ["!define KMDF98_%s_ENTRY 4096" % short, "!define KMDF98_%s_IMAGE 8192" % short]
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


def dummy_inputs(build):
    """Stand-ins for absent programs and drivers; never claim a release build."""
    names = set(WKS600_INPUTS)
    for script in ("desktop.nsi", "wpasetup.nsi", "setup_kmdf.nsh"):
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
        names.add("detect/WKDUSBP.SYS")
        names.add("detect/WKDSEH3.SYS")
        names.update("detect/WKD%05d.SYS" % e["detect"] for e in wkw120list.names() if e["detect"])
        names.update("detect/WKD%05d.SYS" % number for number in detector_numbers())
        patterns.discard("detect/WKD*.SYS")
    if "N51/detect/WKD*.SYS" in patterns:
        sys.path.insert(0, HERE)
        try:
            from wkn51list import detector_numbers
        finally:
            sys.path.pop(0)
        names.update("N51/detect/WKD%05d.SYS" % n for n in detector_numbers())
        patterns.discard("N51/detect/WKD*.SYS")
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
    identities = [("", "RDCCNG")] + [(target, "WKN6") for target in WKN6_TARGETS]
    identities += [("WKN6XP", name) for name in ("WDFLDR", "WDF01000")]
    for target, name in identities:
        folder = os.path.join(build, target)
        if name in ("WKN6", "RDCCNG"):
            with open(os.path.join(folder, name + ".SYS"), "rb") as f:
                data = f.read()
        else:
            with open(os.path.join(build, {"WDFLDR": "WDFLDR.SYS",
                                           "WDF01000": "kmdf/x86/WDF01000.SYS"}[name]), "rb") as f:
                data = f.read()
        with open(os.path.join(folder, name + ".ID"), "w", encoding="ascii") as f:
            f.write("%d:%s" % (len(data), hashlib.sha256(data).hexdigest().upper()))


def main(argv):
    makensis = "makensis"
    build = os.path.join(SRC, "build")
    if argv[1:] == ["--wkn6-identities"]:
        try:
            for target in WKN6_TARGETS:
                wkn6_identity(build, target)
        except (OSError, ValueError) as error:
            fail(str(error))
        return 0
    scratch = None
    keep = False
    dummy = inputs_only = False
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
        elif a == "--keep":
            keep = True
        else:
            print("usage: python3 installer/check_nsis.py [--makensis PATH] [--build DIR] "
                  "[--scratch DIR] [--keep] [--dummy | --wks600-inputs]")
            return 2
    build = os.path.abspath(build)
    if dummy and inputs_only:
        fail("--dummy and --wks600-inputs cannot be used together")
    if not dummy:
        problems = wks600_input_problems(build)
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
        return check(makensis, build, scratch)
    finally:
        if not keep:
            cleanup(scratch)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
