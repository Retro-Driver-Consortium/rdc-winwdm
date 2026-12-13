"""The NDIS component's package files checked against each other and against
the translators' sources (design record 0031, section 3.5).

    python3 qa/ndis_package.py selftest

Run from src/, as make check runs it. The checks:

1. ndis/oemsetup.inf, the NT translators' Setup script (question 296): its
   options are WKNDIS3 and WKNDIS31; each has its constants, its strings and
   its file list; each option's driver name, image path and file are its
   own image; the MAC option's driver name is the MAC name ndis/wkn31mac.c
   registers; every label the script jumps to, every section it reads and
   every section it installs exists; a card's Parameters are written from
   the one list CardParameterValues, which is exactly WaitSeconds 30,
   BusType 0 and BusNumber 0, WaitSeconds a name the translators read
   (ndis/wkntrnt.c), and no AdapterNumber is written anywhere (question
   297); every AddValueList's registry result is read and checked; its tag
   file is the INF itself.
2. ndis/wkndis95.inf: it installs on the device id ndis/wkndisnode.c
   reports, with NDIS.VXD as the loader and WKNDIS95.SYS as the image it
   copies, from disk 1 of its SourceDisksNames with no subfolder (question
   299).
3. What the installers carry: the NT wizard's NDIS files (gui/install.c),
   desktop.nsi's NDIS section and build_gui.py's staging name the same
   files; desktop.nsi writes the host under a staged name and moves it with
   Rename to the system's DRIVERS folder on NT and beside WINWDM.386 on
   Windows 95, and on Windows 2000 writes the NDIS 5.1 loader stubs
   WKN51.SYS, WKN51U.SYS and WKN51K.SYS under staged names and moves them to the
   system's DRIVERS folder (record 0044, question 466);
   its uninstaller and its NdisCleanup delete by name every file its NDIS
   section packs. On Windows 2000 the adoption named by /NDIS51=SERVICE and
   its record are one transaction (a failed record undoes the adoption), the
   uninstaller holds the removal mutex, first asks HOSTCTL ndis51 native on
   Windows 2000 and keeps the kit (exit 2) unless every adopted miniport the
   system would load binds natively once released, then runs HOSTCTL ndis51
   transact uninstall, which checks again under the lock, recovers, releases
   and scans; the stubs are deleted only after it. Component removal holds
   the same marker through the scan and deletion, and leaves release to the
   user.
4. WPA requires the kit's NDIS layer on Windows 95 and NT 4.0 and the
   NDIS supplement on Windows 98 First Edition. Second Edition, Me and
   2000 can use native NDIS and skip the layer check.

5. Neither the NT 3.1 MAC nor its shared NT helper source names any of the
   four NDIS spin lock routines absent from NT 3.1's NDIS.SYS.

7. The NDIS 6.20 choice (design record 0117): both installers place the NDIS 6
   layer WKNDIS6.SYS only with the 6.20 level chosen, under a staged name
   moved where its loader looks (the system's DRIVERS folder on NT, the
   kit's folder on Windows 95), never over a file there, record that they placed it
   (the kit's key value Ndis620; the wizard's NDIS620.ID), take it back on
   a failed run, with 5.0 or 5.1 chosen again and with the NDIS component,
   and the uninstallers delete it only where the record says the kit
   placed it on NT; build_gui.py stages it beside NT3's SETUP.EXE.

6. WPA on the XP family (design record 0036, section 3.11): the standalone
   setup takes NT 5.1 and 5.2 with the x86 or AMD64 protocol pair,
   refuses other architectures, needs neither the kit nor
   an NDIS layer there, shows its components page there alone with WPA
   unticked unless /WPA is given (any run) and NDIS 6.20 offered only
   with the payload on XP SP3 x86, refuses its removal while the
   door's NetTrans registration exists on 2000 and later, and removes the
   folders it made only where no kit is recorded and only if empty.

Then each check is run over altered copies of the files, every one of which
must fail. A file's names and structure are checked, not what the systems'
network setup does with them, which is read in a guest. Exit 0 when every
check holds and every altered copy fails.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from check_nsis import system_usbd_source, wpa_level_source

FILES = {
    "oemsetup": "ndis/oemsetup.inf",
    "wkndis95": "ndis/wkndis95.inf",
    "mac": "ndis/wkn31mac.c",
    "ntcfg": "ndis/wkntrnt.c",
    "node": "ndis/wkndisnode.c",
    "install": "gui/install.c",
    "service": "gui/service.c",
    "nsi": "installer/desktop.nsi",
    "levels": "installer/setup_levels.nsh",
    "wpasetup": "installer/wpasetup.nsi",
    "pending_renames": "installer/setup_pending_renames.nsh",
    "wpamake": "mk/wpa.mk",
    "wkn6setup": "installer/setup_wkn6xp.nsh",
    "kmdf": "installer/setup_kmdf.nsh",
    "registry": "qa/hostctl_registry_paths.h",
    "wknwpap": "ndis/wknwpap.inf",
    "gui": "installer/build_gui.py",
    "release": "installer/release.py",
    "wpasvc": "wpa/prog/wkwpasvc.c",
}
OPTIONS = ("WKNDIS3", "WKNDIS31")
NT_FOLDER = {"OEMSETUP.INF", "WKNDIS3.SYS", "WKNDIS31.SYS"}
PARAMETERS = {"WaitSeconds": ("DWORD", 30), "BusType": ("DWORD", 0), "BusNumber": ("DWORD", 0)}


def sections(text):
    """Setup-script sections: name (lower case) -> list of lines."""
    out, name = {}, None
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith(";") or not stripped:
            continue
        m = re.match(r"^\[(.+)\]$", stripped)
        if m:
            name = m.group(1).strip().lower()
            out.setdefault(name, [])
        elif name is not None:
            out[name].append(stripped)
    return out


def assignments(lines):
    out = {}
    for line in lines:
        m = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.*)$", line)
        if m:
            out[m.group(1)] = m.group(2).strip()
    return out


def unquote(value):
    return value[1:-1] if len(value) >= 2 and value[0] == value[-1] == '"' else value


def check_oemsetup(t, fail):
    s = sections(t["oemsetup"])
    options = [line.split()[0] for line in s.get("options", [])]
    if tuple(options) != OPTIONS:
        fail("oemsetup.inf: [Options] is %s, not %s" % (options, list(OPTIONS)))
    texts = assignments(s.get("optionstexteng", []))
    mac = re.search(r'macName\[\]\s*=\s*L"([^"]+)"', t["mac"])
    for o in OPTIONS:
        for need in ("constants-" + o.lower(), "stringseng-" + o.lower(), "files-" + o.lower()):
            if need not in s:
                fail("oemsetup.inf: no [%s]" % need)
        if o not in texts:
            fail("oemsetup.inf: no option text for %s" % o)
        c = assignments(s.get("constants-" + o.lower(), []))
        if unquote(c.get("Driver", "")) != o:
            fail("oemsetup.inf: %s's Driver is %s" % (o, c.get("Driver")))
        image = unquote(c.get("Image", "")).lower()
        if image != "\\systemroot\\system32\\drivers\\%s.sys" % o.lower():
            fail("oemsetup.inf: %s's image path is %s" % (o, image))
        files = [re.sub(r"\s+", "", line).split(",")[1].upper() for line in s.get("files-" + o.lower(), []) if "," in line]
        if files != [o + ".SYS"]:
            fail("oemsetup.inf: [Files-%s] lists %s" % (o, files))
        if o == "WKNDIS31" and (not mac or mac.group(1) != o):
            fail("oemsetup.inf: the MAC's service name %s is not the name wkn31mac.c registers (%s)" % (o, mac.group(1) if mac else None))
    body = "\n".join(s.get("installoption", []))
    defined = {m.group(1).lower() for m in re.finditer(r"^([A-Za-z_][A-Za-z0-9_]*)\s*=\s*\+\s*$", body, re.M)}
    jumps = {m.group(1).lower() for m in re.finditer(r"\bgoto\s+([A-Za-z_][A-Za-z0-9_]*)", body, re.I)}
    jumps |= {m.group(1).lower() for m in re.finditer(r"\bset\s+StartLabel\s*=\s*([A-Za-z_][A-Za-z0-9_]*)", body, re.I)}
    for label in sorted(jumps - defined):
        fail("oemsetup.inf: label %s is jumped to and not defined" % label)
    for m in re.finditer(r"^read-syms\s+(\S+)", body, re.M | re.I):
        for o in OPTIONS:
            name = m.group(1).replace("$(!STF_LANGUAGE)", "ENG").replace("$(Option)", o).lower()
            if name not in s:
                fail("oemsetup.inf: read-syms %s (option %s) names no section" % (m.group(1), o))
    for m in re.finditer(r'^install\s+"([^"]+)"', body, re.M | re.I):
        if m.group(1).lower() not in s:
            fail("oemsetup.inf: install %s names no section" % m.group(1))
    raw = "\n".join(s.get("constants", []))
    constants = assignments(s.get("constants", []))
    readable = set(re.findall(r'static const WCHAR \w+\[\] = L"([A-Za-z]+)"', t["ntcfg"]))
    m = re.search(r"^CardParameterValues\s*=\s*\{(.*?\})\}\s*$", raw.replace("+\n", ""), re.M | re.S)
    items = re.findall(r"\{([^{}]*)\}", m.group(1)) if m else []
    if not m or re.sub(r"\{[^{}]*\}", "", m.group(1)).replace(",", "").strip():
        fail("oemsetup.inf: CardParameterValues is not a list of entries alone")
    got = {}
    for item in items:
        e = re.fullmatch(r"\s*(\w+),\$\(NoTitle\),\$\(!REG_VT_(\w+)\),\$\((\w+)\)\s*", item)
        if not e:
            fail("oemsetup.inf: a Parameters entry not of the form name, type, constant: {%s}" % item)
            continue
        name, kind, symbol = e.groups()
        if name in got:
            fail("oemsetup.inf: %s written twice" % name)
        try:
            got[name] = (kind, int(constants.get(symbol, "x")))
        except ValueError:
            fail("oemsetup.inf: %s's value %s is not a number" % (name, symbol))
    if got != PARAMETERS:
        fail("oemsetup.inf: a card's Parameters are %s, not %s" % (got, PARAMETERS))
    if "WaitSeconds" not in readable:
        fail("oemsetup.inf: the translators do not read WaitSeconds")
    if not 0 <= got.get("WaitSeconds", ("", -1))[1] <= 3600:
        fail("oemsetup.inf: WaitSeconds outside 0 to 3600")
    if not re.search(r"AddValueList,\s*\$\(CardParameters\),\s*\$\(CardParameterValues\)\s*$", body, re.M):
        fail("oemsetup.inf: the card's Parameters are not written from CardParameterValues")
    if "AdapterNumber" in t["oemsetup"].replace("AdapterNumber is set", "").replace("no AdapterNumber", "").replace("No AdapterNumber", ""):
        fail("oemsetup.inf: writes AdapterNumber (question 297: the first free adapter is claimed)")
    calls = len(re.findall(r"Shell \$\(UtilityInf\), AddValueList,", body))
    checked = len(re.findall(r"set Called = \$\(\$ShellCode\)\s*\n\s*set Status = \$\(\$R0\)", body))
    if calls != checked:
        fail("oemsetup.inf: %d AddValueList calls, %d with their results read" % (calls, checked))
    # A result that is read must be tested the right way round: every test
    # of Status is "!= NO_ERROR" and leads (past the keys it closes) to
    # registry_failed, and there is one for each result read.
    tests = re.findall(r"ifstr\(i\)\s*\$\(Status\)[^\n]*", body)
    for test in tests:
        if not re.fullmatch(r"ifstr\(i\)\s*\$\(Status\)\s*!=\s*NO_ERROR\s*", test):
            fail("oemsetup.inf: a registry result tested as {%s}, not != NO_ERROR" % test.strip())
    parts = re.split(r"set Status\s*=\s*\$\(\$R0\)", body)[1:]
    for part in parts:
        if not re.search(r"ifstr\(i\)\s*\$\(Status\)", part):
            fail("oemsetup.inf: a registry result is read and not tested before the next")
    leads = len(re.findall(r"ifstr\(i\)\s*\$\(Status\)\s*!=\s*NO_ERROR\s*\n(?:\s*CloseRegKey[^\n]*\n)*\s*goto registry_failed", body))
    if leads != len(tests):
        fail("oemsetup.inf: %d registry-result tests, %d of them going to registry_failed" % (len(tests), leads))
    media = " ".join(s.get("source media descriptions", []))
    if not re.search(r"TAGFILE\s*=\s*OEMSETUP\.INF", media, re.I):
        fail("oemsetup.inf: the tag file is not OEMSETUP.INF")


def check_wkndis95(t, fail):
    s = sections(t["wkndis95"])
    node = re.search(r'deviceId\[\]\s*=\s*L"([^"]+)"', t["node"])
    node_id = node.group(1).replace("\\\\", "\\").upper() if node else None
    ids = [line.split(",")[-1].strip().upper() for line in s.get("rdc", []) if "," in line]
    if ids != [node_id]:
        fail("wkndis95.inf: installs on %s, the host reports %s" % (ids, node_id))
    reg = " ".join(s.get("wkndis.ndi.reg", [])).lower()
    if "devloader,,*ndis" not in reg.replace(" ", ""):
        fail("wkndis95.inf: DevLoader is not *ndis")
    if "devicevxds,,wkndis95.sys" not in reg.replace(" ", ""):
        fail("wkndis95.inf: DeviceVxDs is not wkndis95.sys")
    copied = [line.lower() for line in s.get("wkndis.ndis3.copyfiles", [])]
    if copied != ["wkndis95.sys"]:
        fail("wkndis95.inf: copies %s" % copied)
    disks = [line.split("=")[0].strip() for line in s.get("sourcedisksnames", [])]
    files = {line.split("=")[0].strip().lower(): line.split("=")[1].strip() for line in s.get("sourcedisksfiles", []) if "=" in line}
    if disks != ["1"] or files != {"wkndis95.sys": "1"}:
        fail("wkndis95.inf: source disks %s, files %s" % (disks, files))


def nsi_block(text, start, end):
    i = text.find(start)
    j = text.find(end, i + 1) if i >= 0 else -1
    return text[i:j] if i >= 0 and j >= 0 else ""


def packed(block):
    names = set()
    for m in re.finditer(r'^\s*File\s+(?:/oname=(\S+)\s+)?"([^"]+)"', block, re.M):
        names.add((m.group(1) or m.group(2).replace("\\", "/").split("/")[-1]).upper())
    names.update(re.findall(r"^\s*!insertmacro PlaceNdisFile (\S+) ", block, re.M))
    return names


def deleted(block):
    names = {m.group(1).replace("\\", "/").split("/")[-1].upper()
            for m in re.finditer(r'^\s*Delete\s+(?:/REBOOTOK\s+)?"([^"]+)"', block, re.M)}
    names.update(re.findall(r"^\s*!insertmacro UndoNdisFile (\S+) ", block, re.M))
    return names


def has(text, *tokens):
    """Whether text holds the tokens in order, only whitespace between them."""
    return re.search(r"\s+".join(re.escape(t) for t in tokens), text) is not None


NDIS51_NATIVE = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 native "$4"' $1"""
NDIS51_WPA_UNINSTALL = r"""ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0"""
NDIS51_SUPPLEMENT_DELETE = r'Delete "$SYSDIR\drivers\WKW120.SYS"'
NDIS51_INUSE = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 inuse' $1"""
WDM120_MARK = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $5"""
ARP_DELETE = "!insertmacro RemoveKitRecords"
ARP_GONE_PROBE = (
    r'DeleteRegKey HKLM "${ARP}\Diagnostics"',
    r'DeleteRegKey HKLM "${ARP}"',
    r"""System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x20019, *i .r3) i .r2'""",
)


WPA_UNINSTALL_VERSION_READ = "wpasetup.nsi: uninstall reads the CurrentVersion registry value"
WPA_NT_VERSION_KEY = r"Software\Microsoft\Windows NT\CurrentVersion"


def nsi_commands(text):
    return "\n".join(line.strip() for line in text.splitlines()
                     if line.strip() and not line.lstrip().startswith(";"))


# Helpers that leave a documented answer in a register (desktop.nsi).
REGISTER_OUTPUTS = {"Ndis620ReadValue": {"2"}, "un.Winmm95Pending": {"4"},
                    "Winmm95Pending": {"4"}, "RemoveNdis51Stub": {"0"}}
REGISTER_TEST = re.compile(r"^(?:StrCmp|StrCmpS|IntCmp|IntCmpU|\$\{(?:If|ElseIf|OrIf|AndIf|IfNot|AndIfNot|OrIfNot|ElseIfNot|Unless)\})\s")
REGISTER_SET = re.compile(r"^(?:StrCpy|Pop|GetFullPathName(?:\s+/SHORT)?|ReadRegStr|ReadRegDWORD|"
                          r"ReadINIStr|IntOp|StrLen|ReadEnvStr)\s+\$([0-9])\b")
CLOBBER_FAULT = "a register must not carry a decision across a helper that can overwrite it"


def stale_register_reads(block):
    """Registers $0 to $9 that a block sets and then tests after an
    intervening macro or function call, which may overwrite them (the
    removal of issue 0013, which lost its WKN51 registration flag in $6 to a receipt read).
    A register named as a macro's argument counts as that macro's output, and
    the helpers' documented answers (REGISTER_OUTPUTS) as theirs: an input
    argument the macro overwrites is not caught here."""
    fresh, stale, found = set(), set(), []
    for line in nsi_commands(block).splitlines():
        words = line.split()
        if REGISTER_TEST.match(line):
            found += [line for r in re.findall(r"\$([0-9])\b", line) if r in stale]
        if words[0] in ("!insertmacro", "Call"):
            name = words[1].strip('"')
            outputs = REGISTER_OUTPUTS.get(name, set())
            outputs |= set(re.findall(r"\$([0-9])\b", " ".join(words[2:]))) if words[0] == "!insertmacro" else set()
            stale |= fresh - outputs
            fresh = outputs
            stale -= outputs
            continue
        for r in re.findall(r"\.r([0-9])\b", line) if line.startswith("System::Call") else []:
            fresh.add(r)
            stale.discard(r)
        m = REGISTER_SET.match(line) or (re.match(r"^ExecWait\s+.*\s\$([0-9])$", line))
        if m:
            fresh.add(m.group(1))
            stale.discard(m.group(1))
    return found


def check_ndis51_uninstall(nsi, uninstall, fail):
    commands = nsi_commands(uninstall)
    lines = commands.splitlines()
    if lines[:12] != [
            'Section "Uninstall"', '${If} $LevelSystem == "WIN98"',
            '${OrIf} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"',
            'Call un.CheckNdis9xRemoval', '${EndIf}', '!ifdef WITH_NDIS', '${If} ${IsNT}',
            '!insertmacro ReadNdis51Placed "Ndis51" $Ndis51Installed',
            '!insertmacro ReadNdis51Placed "Ndis51K" $Ndis51KPlaced',
            '${EndIf}', '${If} ${AtLeastWin2000}']:
        fail("desktop.nsi: both NDIS 5.1 ownership marks must be checked at the start of uninstall")
    read = nsi_block(nsi_commands(nsi), '!macro ReadNdis51Placed value placed', '!macroend')
    if not has(read, 'StrCpy ${placed} ""',
               '!insertmacro ReadNdis51Report "${ARP}" "${value}"',
               '${If} $2 != 2', '${If} $2 != 0', '${OrIf} $0 != 1') or \
            not has(read, 'SetErrorLevel 2', 'Abort', '${EndIf}',
                    'StrCpy ${placed} 1', '${EndIf}'):
        fail("desktop.nsi: only a missing mark or a DWORD 1 may pass the NDIS 5.1 ownership check")
    read_report = nsi_block(nsi_commands(nsi), '!macro ReadNdis51Report key value', '!macroend')
    if not has(read_report,
               r"""System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 1, *i .r3) i .r2'""",
               '${If} $2 == 0',
               r"""System::Call 'advapi32::RegQueryValueExA(i r3, t "${value}", i 0, *i .r4, *i .r0, *i 4 r5) i .r2'""",
               "System::Call 'advapi32::RegCloseKey(i r3)'", '${If} $2 == 0',
               '${If} $4 != 4', '${OrIf} $5 != 4', 'StrCpy $2 13 ; ERROR_INVALID_DATA'):
        fail("desktop.nsi: the ownership reader must retain the registry status and check DWORD type and size")

    native = nsi_block(commands, '${If} ${IsWin2000}', 'ndis51_native_done:')
    if 'wkn51nat.txt' in nsi.lower() or not has(
            commands, 'Abort', '${EndIf}', '${If} ${IsWin2000}', '${If} $Ndis51Installed == 1') or \
            NDIS51_MUTEX not in commands or NDIS51_HOST_ABSENT not in commands or not has(
            native, '${If} ${IsWin2000}', '${If} $Ndis51Installed == 1',
            '${OrIf} $Ndis51KPlaced == 1', 'StrCpy $1 ""', 'StrCpy $2 ""', 'ClearErrors',
            'GetTempFileName $4 "$TEMP"', 'IfErrors ndis51_native_unread', NDIS51_NATIVE,
            'IfErrors ndis51_native_keep', 'StrCmp $1 0 ndis51_native_done', 'ndis51_native_keep:'):
        fail("desktop.nsi: Windows 2000 with owned stubs must run native preflight with a unique note and accept only exit 0")
    if not has(native, 'FileOpen $3 "$4" r', 'IfErrors ndis51_native_read', 'FileRead $3 $2',
               'FileClose $3', 'ndis51_native_read:', 'Delete "$4"',
               'StrCmp $1 1 0 ndis51_native_unread') or lines.count('Delete "$4"') != 2 or \
            not has(commands, 'ndis51_native_done:', 'Delete "$4"', '${EndIf}', '${EndIf}',
                    '!insertmacro Ndis51Log "$6" "transact uninstall" "starting"'):
        fail("desktop.nsi: the native preflight must read and clean up its own note")
    if not native.endswith("SetErrorLevel 2\nAbort\n"):
        fail("desktop.nsi: a failed native preflight must stop uninstall with exit 2")

    # The removal mutex, the native preflight and the one uninstall
    # transaction (which checks again under its lock) come before anything
    # is removed.
    order = (NDIS51_MUTEX, NDIS51_NATIVE, NDIS51_UNINSTALL, 'ndis51_uninstall_done:', WDM120_MARK, ARP_DELETE)
    if any(lines.count(line) != 1 for line in order) or \
            [lines.index(line) for line in order] != sorted(lines.index(line) for line in order):
        fail("desktop.nsi: the removal mutex, native preflight and the uninstall transaction must precede "
             "the WDM 1.20 mark and record deletion")
    # A refusal keeps the whole kit: no component (the WPA supplicant, the
    # WDM supplement) is removed before the NDIS 5.1 decision.
    done = lines.index('ndis51_uninstall_done:') if 'ndis51_uninstall_done:' in lines else -1
    for marker in (NDIS51_WPA_UNINSTALL, NDIS51_SUPPLEMENT_DELETE):
        if marker not in lines or done < 0 or lines.index(marker) < done:
            fail("desktop.nsi: a component is removed before the NDIS 5.1 decision of the uninstaller")
    before_scan = commands.partition("\nndis51_uninstall_done:")[0]
    if [line for line in before_scan.splitlines() if line.startswith('ExecWait ')] != list(order[1:3]) or \
            re.search(r'^(?:Delete\w*|RMDir|Rename|WriteReg\w+|Call|!insertmacro (?:ClearNdis51Report|RemoveNdis51\w+)) ',
                      before_scan.replace('\nndis51_native_read:\nDelete "$4"\n',
                                          '\nndis51_native_read:\n')
                                 .replace('\nndis51_native_done:\nDelete "$4"\n',
                                          '\nndis51_native_done:\n')
                                 .replace('\nCall un.Ndis51CheckState\n', '\n')
                                 .replace('\nCall un.CheckNdis9xRemoval\n', '\n'), re.M):
        fail("desktop.nsi: no other command may run or remove kit state before NDIS 5.1 preflight is complete")

    stubs = nsi_block(commands, 'ndis51_registry_done:', ARP_DELETE)
    stub_checks = (
        '${If} $Ndis51Installed == 1',
        '!insertmacro RemoveNdis51Stub WKN51.SYS ndis51_stub_kept',
        '!insertmacro RemoveNdis51Stub WKN51U.SYS ndis51_stub_kept',
        '${EndIf}',
        '${If} $Ndis51KPlaced == 1',
        '!insertmacro RemoveNdis51Stub WKN51K.SYS ndis51_stub_kept',
        '${EndIf}', 'Goto ndis51_stubs_done', 'ndis51_stub_kept:',
    )
    if not has(stubs, 'ndis51_registry_done:', *stub_checks) or \
            any(lines.count(line) != 1 for line in (stub_checks[1], stub_checks[2], stub_checks[5])) or \
            not has(commands, 'SetErrorLevel 2', 'Abort', 'ndis51_stubs_done:', '!endif', ARP_DELETE) or \
            re.search(r'^Delete(?: /REBOOTOK)? "\$SYSDIR\\drivers\\WKN51[UK]?\.SYS"', commands, re.M | re.I):
        fail("desktop.nsi: only marked stubs may be removed, and any failure must keep the uninstall record")
    remove = nsi_block(nsi_commands(nsi), "!macro RemoveNdis51Stub name failure", "!macroend")
    if not has(remove, 'StrCpy $0 "$SYSDIR\\drivers\\${name}"', 'ClearErrors', 'Delete /REBOOTOK "$0"',
               """System::Call 'kernel32::GetFileAttributesA(t r0) i .r1 ?e'""", 'Pop $2',
               '${If} $1 == -1', 'StrCmp $2 2 0 ${failure}', '${Else}',
               'IntOp $2 $1 & 0x10 ; FILE_ATTRIBUTE_DIRECTORY', 'StrCmp $2 0 0 ${failure}',
               """System::Call 'kernel32::MoveFileExA(t r0, p 0, i 4) i .r1'""",
               'StrCmp $1 0 ${failure}', 'SetRebootFlag true', '${EndIf}'):
        fail("desktop.nsi: a stub must be gone or successfully queued before its removal can pass")
    template = r'"$SYSDIR\WKN51\WKN6R.SYS"'
    if not has(commands, '!insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep', 'StrCpy $Ndis51VxdWritten "1"',
               '!insertmacro RemoveNdis6NetDi "un." ndis6_dlls_kept',
               'Delete /REBOOTOK ' + template,
               f"System::Call 'kernel32::GetFileAttributesA(t {template}) i .r1 ?e'") or \
            not has(commands, 'GetFullPathName /SHORT $0 ' + template, 'IfErrors ndis6_template_kept',
                    'StrCmp $0 "" ndis6_template_kept', 'Call un.Winmm95Pending',
                    'StrCmp $4 1 ndis6_template_removed', 'ndis6_template_kept:') or \
            not has(commands, 'ndis6_template_removed:',
                    r'Delete /REBOOTOK "$SYSDIR\WKN51\WKN6R.SYS.NEW"') or \
            not 0 <= commands.find('ndis6_template_removed:') < commands.find(ARP_DELETE):
        fail("desktop.nsi: WKN6R.SYS must be gone or queued before removing the record")
    after_record = commands.partition(ARP_DELETE)[2].split("\n")
    # The 9x log cleanup (record 0093, section 6) deletes the key and then
    # opens it only to learn that it is gone; it reads nothing from it.
    # Exempt exactly those whole lines, once, as the start of the 9x block.
    probe = ["${IfNot} ${IsNT}"] + list(ARP_GONE_PROBE)
    starts = [i for i in range(len(after_record))
              if after_record[i:i + len(probe)] == probe]
    if len(starts) != 1:
        fail("desktop.nsi: the 9x log cleanup must delete and probe the kit's record once, in its 9x block")
    else:
        del after_record[starts[0] + 1:starts[0] + len(probe)]
    after_record = "\n".join(after_record)
    if '${ARP}' in after_record or '!insertmacro ReadNdis51Placed ' in after_record:
        fail("desktop.nsi: the uninstaller uses the kit's record after deleting it")


def check_supplicant_gates(t, fail):
    wpa = nsi_block(t["wpasetup"], "kit_found:", "ready:")
    nsi = nsi_block(t["nsi"], 'Section /o "-WPA supplicant" SecWpa', "wpa_ready:")
    option = nsi_block(t["nsi"], "Function WpaOption", "FunctionEnd")
    if not has(wpa, '${If} $LevelSystem == "WIN98"',
               'ReadRegDWORD $0 HKLM "${KIT}" "Ndis51Vxd"', "StrCmp $0 1 ready",
               '${ElseIf} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"',
               "${OrIf}", "${IsWin2000}",
               "Goto ready", "${ElseIf}", "${IsNT}"):
        fail("wpasetup.nsi: require the First Edition supplement and skip on SE, Me and 2000")
    if not has(wpa, 'MessageBox MB_OK|MB_ICONSTOP "Install the kit\'s NDIS layer first." /SD IDOK',
               "Goto refuse"):
        fail("wpasetup.nsi: missing refusal when the NDIS layer is required")
    if not has(nsi, "${If}", '$LevelSystem == "WIN98"', "StrCmp $InstalledNdis 1 wpa_ready",
               "StrCmp $NdisSupplementReady 1 wpa_ready", "${ElseIf}"):
        fail("desktop.nsi: First Edition requires an existing or newly installed NDIS supplement")
    if not has(nsi, '${ElseIf} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"', "${OrIf}",
               "${IsWin2000}", "Goto wpa_ready", "${ElseIf}", "${IsNT}"):
        fail("desktop.nsi: Second Edition, Me and 2000 must skip the NDIS-layer check")
    for name, gate in (("wpasetup.nsi", wpa), ("desktop.nsi", nsi)):
        if not has(gate, "${ElseIf}", "${IsNT}"):
            fail("%s: the NDIS-layer check is not under ElseIf IsNT" % name)
        if not has(gate, '${ElseIf} $LevelSystem == "WIN95"', '${OrIf} $LevelSystem == "WIN95R2"'):
            fail("%s: the NDIS-layer check is not guarded by both Windows 95 editions" % name)
        if has(gate, "${If}", "${IsNT}"):
            fail("%s: the NDIS layer is required on 2000 (bare IsNT)" % name)
        if has(gate, "${Else}", "IfFileExists"):
            fail("%s: the NDIS layer is required on 98 and ME (bare Else)" % name)
    if not has(option, "${IfNot}", "${SectionIsSelected}", "${SecNdis}",
               'StrCmp $LevelSystem "WIN98" needs_ndis',
               "${If}", '$NativeWdm != ""', "Goto select", "${EndIf}"):
        fail("desktop.nsi WpaOption: require NDIS on First Edition and skip on SE, Me and 2000")
    if not has(option, "${If}", "${IsNT}", "IfFileExists", r'"$2\NDIS\OEMSETUP.INF"', "select",
               '${ElseIf} $LevelSystem == "WIN95"', '${OrIf} $LevelSystem == "WIN95R2"',
               "IfFileExists", r'"$2\NDIS\WKNDIS95.INF"', "select", "${EndIf}"):
        fail("desktop.nsi WpaOption: legacy systems must check for their own NDIS layer")
    change = nsi_block(t["nsi"], "Function .onSelChange", "FunctionEnd")
    if (not has(change, 'StrCmp $LevelSystem "WIN98" enforce_dependency',
                '${If} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"',
                '${OrIf} $LevelSystem == "WIN2000"')
            or not has(change, "Goto keep", "${EndIf}", "enforce_dependency:")):
        fail("desktop.nsi .onSelChange: enforce the First Edition dependency and skip on SE, Me and 2000")
    if not has(change, "${IfNot}", "${SectionIsSelected}", "${SecNdis}",
               "!insertmacro UnselectSection ${SecWpa}", 'StrCpy $WpaPageChoice ""',
               "StrCpy $WpaNdisReset 1", "${EndIf}", "keep:"):
        fail("desktop.nsi .onSelChange: WPA stays selected without the required NDIS layer")
    # On 2000 the standalone's removal refuses while the protocol door is
    # registered, an instance of the NetTrans class whose ComponentId is
    # WKNWPAP, never by its file, which may outlive the protocol until the
    # system restarts; an unreadable class key refuses; the door's INF removes
    # its service and file with the protocol.
    door = nsi_block(t["wpasetup"], "${If} ${AtLeastWin2000}", '${ElseIf} $LevelSystem == "WIN98"')
    door = door[:door.find("${ElseIf}")] if "${ElseIf}" in door else door
    if "WKNWPAP.SYS" in door:
        fail("wpasetup.nsi: the 2000 door's removal guard reads its file")
    # The class opened by the registry's own wide calls and walked by
    # RegEnumKeyExW into a UTF-16 buffer of its own, passed back unconverted:
    # only ERROR_NO_MORE_ITEMS (259) ends the walk clear, any other failure
    # refuses; the class key closed and the buffer freed on both ways out.
    if "EnumRegKey" in door or "RegOpenKeyExA" in door or "RegEnumKeyExA" in door or \
            not has(door, """System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETTRANS}", i 0, i 9, *i .r7) i .r5'""",
                    "StrCmp $5 0 0 door_installed") or \
            not has(door, "System::Alloc 512", "Pop $R3", "StrCmp $R3 0 0 +3",
                    """System::Call 'advapi32::RegCloseKey(i r7)'""", "Goto door_installed", "StrCpy $1 0", "door_loop:",
                    """System::Call 'advapi32::RegEnumKeyExW(i r7, i r1, i R3, *i 256, i 0, i 0, i 0, i 0) i .r5'""",
                    "StrCmp $5 259 door_walked", "StrCmp $5 0 0 door_found") or \
            not has(door, "door_found:", "System::Free $R3", """System::Call 'advapi32::RegCloseKey(i r7)'""",
                    "Goto door_installed", "door_walked:", "System::Free $R3",
                    """System::Call 'advapi32::RegCloseKey(i r7)'"""):
        fail("wpasetup.nsi: the 2000 door's guard does not walk the NetTrans class to its end")
    # XP and Server 2003 keep a protocol's registration in the binding
    # engine's own key of the class, Control\Network\{class}, and none under
    # the class key (the R11 readings): the guard walks the class key, then
    # that key with the same walk, once; that key's absence alone
    # (ERROR_FILE_NOT_FOUND) is no protocol, any other failure to open it
    # refuses; only the second walk's end clears.
    if not has(door, "StrCpy $R4 0",
               """System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETTRANS}", i 0, i 9, *i .r7) i .r5'""",
               "StrCmp $5 0 0 door_installed", "door_walk:") or \
            not has(door, "door_walked:", "System::Free $R3", """System::Call 'advapi32::RegCloseKey(i r7)'""",
                    "StrCmp $R4 0 0 door_clear", "StrCpy $R4 1") or \
            not has(door, """System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETCOMP}", i 0, i 9, *i .r7) i .r5'""",
                    "StrCmp $5 0 door_walk", "StrCmp $5 2 door_clear door_installed") or \
            door.count("door_clear") != 2:
        fail("wpasetup.nsi: the door's guard does not walk the binding engine's registration of the NetTrans class")
    if "SYSTEM\\CurrentControlSet\\Control\\Network\\{4D36E975-E325-11CE-BFC1-08002BE10318}\"" not in \
            nsi_block(t["wpasetup"], "!define NETCOMP", "\n"):
        fail("wpasetup.nsi: NETCOMP is not the binding engine's key of the NetTrans class")
    # each instance opened by its UTF-16 name and its ComponentId read as
    # stored into a raw buffer of 260 bytes: an instance that does not open, a
    # value that cannot be read, is not a REG_SZ, whose byte count is odd or
    # not 2 to 260, or whose first UTF-16 NUL is not its last character
    # refuses; only a value that is not there (2) is passed over; WKNWPAP
    # compared as UTF-16 with its ASCII case folded, never converted; the
    # buffer freed on every path
    wc = nsi_block(t["wpasetup"], "!macro WkWchar offset code", "!macroend")
    if not has(door, """System::Call 'advapi32::RegOpenKeyExW(i r7, i R3, i 0, i 1, *i .r4) i .r5'""",
               "StrCmp $5 0 0 door_found", "System::Alloc 260", "Pop $R0", "StrCmp $R0 0 0 +3",
               """System::Call 'advapi32::RegCloseKey(i r4)'""", "Goto door_found",
               """System::Call 'advapi32::RegQueryValueExW(i r4, w "ComponentId", i 0, *i .r6, i R0, *i 260 r8) i .r5'""",
               """System::Call 'advapi32::RegCloseKey(i r4)'""",
               "StrCmp $5 2 value_absent", "StrCmp $5 0 0 value_bad", "StrCmp $6 1 0 value_bad",
               "IntCmp $8 2 0 value_bad", "IntCmp $8 260 0 0 value_bad", "IntOp $9 $8 % 2",
               "IntCmp $9 0 0 value_bad value_bad", "StrCpy $9 0", "value_scan:", "IntOp $R1 $R0 + $9",
               "System::Call '*$R1(&i2 .r3)'", "IntOp $9 $9 + 2", "IntCmp $9 $8 value_last",
               "StrCmp $3 0 value_bad value_scan", "value_last:", "StrCmp $3 0 0 value_bad") or \
            not has(door, "IntCmp $8 16 0 value_other value_other",
                    "!insertmacro WkWchar 0 119", "!insertmacro WkWchar 2 107", "!insertmacro WkWchar 4 110",
                    "!insertmacro WkWchar 6 119", "!insertmacro WkWchar 8 112", "!insertmacro WkWchar 10 97",
                    "!insertmacro WkWchar 12 112", "System::Free $R0", "Goto door_found", "value_other:",
                    "System::Free $R0", "Goto next_instance", "value_bad:", "System::Free $R0", "Goto door_found",
                    "value_absent:", "System::Free $R0", "next_instance:", "IntOp $1 $1 + 1", "Goto door_loop") or \
            not has(wc, "IntOp $R1 $R0 + ${offset}", "System::Call '*$R1(&i2 .r3)'", "IntCmp $3 65 0 +3",
                    "IntCmp $3 90 0 0 +2", "IntOp $3 $3 + 32", "IntCmp $3 ${code} 0 value_other value_other") or \
            door.count("System::Alloc") != 2 or door.count("System::Free $R0") != 4 or \
            "RegQueryValueExA" in door or "&w130" in door or 'StrCmp $3 "WKNWPAP"' in door:
        fail("wpasetup.nsi: the 2000 door's guard does not read each instance's ComponentId, or passes over one it could not read")
    if "SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E975-E325-11CE-BFC1-08002BE10318}\"" not in \
            nsi_block(t["wpasetup"], "!define NETTRANS", "\n"):
        fail("wpasetup.nsi: NETTRANS is not the NetTrans class key")
    if not has(t["wknwpap"], "[WKNWPAP.ndi.Remove]", "DelFiles", "=", "WKNWPAP.RemoveFiles"):
        fail("wknwpap.inf: the removal does not delete the door's file")
    if not has(t["wknwpap"], "[WKNWPAP.ndi.Remove.Services]", "DelService", "=", "WKNWPAP"):
        fail("wknwpap.inf: the removal does not delete the door's service")


def nsis_words(line):
    """An NSIS line's words, quotes taken off; $\\t read as a tab."""
    words, i = [], 0
    while i < len(line):
        c = line[i]
        if c in " \t":
            i += 1
        elif c == ";":
            break
        elif c in "\"'`":
            j = line.index(c, i + 1)
            words.append(line[i + 1:j])
            i = j + 1
        else:
            j = i
            while j < len(line) and line[j] not in " \t":
                j += 1
            words.append(line[i:j])
            i = j
    return [w.replace("$\\t", "\t") for w in words]


def nsi_variant(block, define, enabled):
    """Resolve the one feature guard used in a pinned NSIS function."""
    active = [True]
    result = []
    for line in block.splitlines():
        command = line.split()
        if command and command[0] in ("!ifdef", "!ifndef"):
            if command[1:] != [define]:
                raise ValueError("unexpected feature guard: " + line)
            active.append(enabled == (command[0] == "!ifdef"))
        elif command and command[0] == "!else" and len(active) > 1:
            active[-1] = not active[-1]
        elif command and command[0] == "!endif" and len(active) > 1:
            active.pop()
        elif all(active):
            result.append(line)
    if len(active) != 1:
        raise ValueError("unclosed feature guard: " + define)
    return "\n".join(result)


def xp_selection(sel, parameters, silent, available, family, target="xp"):
    """Run one compiled variant of XpSelection with a stubbed target probe."""
    lines = [nsis_words(l) for l in sel.splitlines()[1:]]
    lines = [l for l in lines if l and l[0] != "FunctionEnd"]
    labels = {l[0][:-1]: n for n, l in enumerate(lines) if len(l) == 1 and l[0].endswith(":")}
    v = {"$XpFamily": family}
    exit_code = 0
    stack = []
    wpa, ndis, hidden, readonly = True, False, False, False
    branches, pending = {}, []
    for n, line in enumerate(lines):
        if line[0] == "${If}":
            pending.append(n)
        elif line[0] == "${Else}":
            branches[pending.pop()] = n + 1
            pending.append(n)
        elif line[0] == "${EndIf}":
            branches[pending.pop()] = n + 1
    if pending:
        raise ValueError("unclosed runtime branch")

    def val(w):
        for name in sorted(v, key=len, reverse=True):
            w = w.replace(name, v[name])
        return w

    def jump(n, target):
        if target in ("", "0"):
            return n + 1
        if target.startswith("+"):
            return n + int(target)
        return labels[target]

    n, steps = 0, 0
    while n < len(lines):
        steps += 1
        if steps > 100000:
            raise ValueError("XpSelection does not end")
        l = lines[n]
        op = l[0]
        if op.endswith(":") and len(l) == 1:
            n += 1
        elif op in ("StrCmp", "StrCmpS"):
            a, b = val(l[1]), val(l[2])
            same = a == b if op == "StrCmpS" else a.lower() == b.lower()
            n = jump(n, l[3] if same else (l[4] if len(l) > 4 else ""))
        elif op == "IfSilent":
            n = jump(n, l[1] if silent else l[2])
        elif op == "${GetParameters}":
            v[l[1]] = parameters
            n += 1
        elif op == "StrCpy":
            text = val(l[2])
            if len(l) > 3:
                count = int(val(l[3])) if val(l[3]) else None
                start = int(val(l[4])) if len(l) > 4 else 0
                text = text[start:] if count is None else text[start:start + count]
            v[l[1]] = text
            n += 1
        elif op == "IntOp" and l[3] in ("^", "+", "%"):
            x, y = int(val(l[2]) or "0"), int(val(l[4]))
            v[l[1]] = str(x ^ y if l[3] == "^" else x + y if l[3] == "+" else x % y)
            n += 1
        elif op == "Goto":
            n = jump(n, l[1])
        elif l == ["Call", "Wkn6Target"]:
            v["$Wkn6Available"] = "1" if available else "0"
            v["$Wkn6Target"] = target
            n += 1
        elif op == "${If}" and l[2] == "==":
            n = n + 1 if val(l[1]) == val(l[3]) else branches[n]
        elif op == "${Else}":
            n = branches[n]
        elif op == "${EndIf}":
            n += 1
        elif l == ["!insertmacro", "UnselectSection", "${SecSupplicant}"]:
            wpa = False
            n += 1
        elif l == ["!insertmacro", "SelectSection", "${SecNdis620}"]:
            ndis = True
            n += 1
        elif l == ["!insertmacro", "SetSectionFlag", "${SecNdis620}", "${SF_RO}"]:
            readonly = True
            n += 1
        elif l == ["SectionSetText", "${SecNdis620}", ""]:
            hidden = True
            n += 1
        elif op == "Push":
            stack.append(val(l[1]))
            n += 1
        elif l == ["Call", "Wkn6RemovalLog"]:
            stack.pop()
            n += 1
        elif op == "MessageBox" and l[-2:] == ["/SD", "IDOK"]:
            n += 1
        elif op == "SetErrorLevel":
            exit_code = int(l[1])
            n += 1
        elif op == "Abort":
            return exit_code, None, None, None, None
        elif op == "Return":
            return exit_code, wpa, ndis, hidden, readonly
        else:
            raise ValueError("XpSelection: %r not known" % " ".join(l))
    raise ValueError("XpSelection fell through without returning")


# (command line, unattended, ticked)
XP_SELECTION_CASES = (
    ("", False, False),
    ("/WPA", False, True),
    ("/S /WPA", True, True),
    ("/S /WPA /NDIS51=SERVICE", True, True),
    ("/S /NDIS51", True, False),
    ('/S "/OTHER=contains /NDISLEVEL=6.20" /WPA', True, True),
    ("/WPA /S", True, True),
    ('/S "/WPA"', True, True),
    ("/S\t/WPA", True, True),
    ("/S", True, False),
    ("/S /WPAX", True, False),
    ("/S /WP", True, False),
    ("/S /wpa", True, False),
    ('/S "/D=sub\\x /WPA"', True, False),
    ('/S "/WPA"""', True, False),
    ('/S "/WP""A"', True, False),
    ('/S "a""b" /WPA', True, True),
    ('/S "a /WPA b"', True, False),
    ('/S x"/WPA"', True, False),
    ('/S "/WP"A', True, True),
    ('/S "/WPA', True, True),
    ('/S "x\\" /WPA"', True, False),
    ('/S "x\\\\" /WPA', True, True),
    ('/S \\"/WPA', True, False),
    ('/S /WPA\\', True, False),
    ('/S /W"PA"', True, True),
)

XP_620_SWITCHES = (
    "/NDISLEVEL=6.20",
    '"/ndislevel=6.20"',
    '/NDISLEVEL="6.20"',
)

XP_REFUSED_SWITCHES = (
    "/NDISLEVEL=5.0",
    "/NDISLEVEL=5.1",
    "/NDISLEVEL=6.2",
    "/NDISLEVEL=",
    "/NDISLEVEL",
    "/NDIS6",
    "/ndis620",
    "/NDIS620=SERVICE",
    "/NDIS620:6.20",
    "/NDIS6=6.20",
    "/NDISLEVEL:6.20",
    "/NDISLEVEL=6.200",
    "/NDISLEVEL=5.1 /NDISLEVEL=6.20",
    "/NDISLEVEL=6.20 /NDISLEVEL=6.20",
    '"/NDISLEVEL=6.20',
)


def check_wpa_setup_dependencies(t, fail):
    makefile = t["wpamake"].replace("\\\r\n", " ")
    prerequisites = set()
    for rule in re.findall(r"^build/DESKTOP/WPA/SETUP\.EXE:([^\r\n]*)", makefile, re.MULTILINE):
        prerequisites.update(rule.split())
    for key in ("wpasetup", "wkn6setup", "kmdf", "nsi", "wknwpap"):
        if FILES[key] not in prerequisites:
            fail("wpa.mk: WPA Setup is missing prerequisite " + FILES[key])


def check_supplicant_xp(t, fail):
    w = t["wpasetup"]
    flush = nsi_commands(nsi_block(w, "Function ${prefix}FlushWpaRegistry9x", "FunctionEnd"))
    if not has(flush, '!insertmacro FlushWpaKey9x "System"', '!insertmacro FlushWpaKey9x "Software"',
               "Pop $2", "Pop $1"):
        fail("wpasetup.nsi: the Windows 9x registry flush must flush both keys")
    nt = nsi_block(w, "${If} ${IsNT}", "${ElseIf} $LevelSystem")
    init = nsi_block(w, "Function .onInit", "FunctionEnd")
    for fault in wpa_level_source(w):
        fail("wpasetup.nsi: " + fault)
    xp = nsi_block(nt, "door_xp:", "door_2000:")
    native = nsi_commands(xp)
    if not has(native, "door_xp:", "System::Alloc 36", "Pop $1", "StrCmp $1 0 wrong_machine") or \
            "GetNativeSystemInfo" not in native or \
            "Goto refuse" in native or \
            not has(native, "StrCmp $0 0 xp_folder", "StrCmp $0 9 0 wrong_machine",
                    'StrCpy $DoorSource "WKNWPA64.SYS"', "StrCpy $DoorMachine 0x8664") or \
            not has(nt, "wrong_machine:", 'MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK',
                    "Goto refuse"):
        fail("wpasetup.nsi: the XP command line and native architecture must be checked before selecting its pair")
    section = nsi_block(w, 'Section "WPA and WPA2 for Wi-Fi"', "SectionEnd")
    preflight = nsi_commands(nsi_block(section, "Call XpFolders", 'StrCpy $Started 1'))
    if not has(preflight, 'SetOutPath "$Prog"', "IfErrors bad_pair", "Call ExtractDoor", "IfErrors bad_pair",
               "Call VerifyDoorMachine", "StrCmp $DoorOk 1 0 bad_pair", "Call ExtractDoorInf", "IfErrors bad_pair",
               r'ReadINIStr $0 "$Prog\WKNWPAP.INF" "Manufacturer" "%RDC%"', "StrCmp $0 $DoorModel 0 bad_pair") or \
            not has(section, "bad_pair:", 'SetOutPath "$WINDIR"', r'Delete "$Prog\$DoorSource"',
                    r'Delete "$Prog\WKNWPAP.INF"', "Call CloseHolds", 'RMDir "$Prog"'):
        fail("wpasetup.nsi: the XP protocol pair must pass preflight before installation")
    if not has(nsi_block(w, "Function ExtractDoor", "FunctionEnd"),
               '${If} $DoorMachine == 0x8664', 'File /oname=WKNWPA64.SYS "../build/WKNWPAPX64/WKNWPAP.SYS"',
               "${Else}", 'File "../build/WKNWPAP.SYS"', "${EndIf}") or \
            not has(nsi_block(w, "Function ExtractDoorInf", "FunctionEnd"),
                    '${If} $DoorMachine == 0x8664', 'File /oname=WKNWPAP.INF "../ndis/wknwpa64.inf"',
                    "${Else}", 'File /oname=WKNWPAP.INF "../ndis/wknwpap.inf"', "${EndIf}"):
        fail("wpasetup.nsi: each native architecture needs its own INF and protocol source")
    pe = nsi_block(w, "Function VerifyDoorMachine", "FunctionEnd")
    if not has(pe, '!insertmacro DoorHeaderByte 0x4d', '!insertmacro DoorHeaderByte 0x5a') or \
            'FileSeek $0 60 SET' not in pe or \
            not has(pe, "IntCmp $3 64 0 pe_close", "IntCmp $3 $1 0 0 pe_close", "FileSeek $0 $3 SET",
                    "IfErrors pe_close", "!insertmacro DoorHeaderByte 0x50", "!insertmacro DoorHeaderByte 0x45",
                    "!insertmacro DoorHeaderByte 0", "!insertmacro DoorHeaderByte 0") or \
            not has(pe, "IntCmp $3 $DoorMachine 0 pe_close pe_close", "StrCpy $DoorOk 1", "pe_close:", "FileClose $0"):
        fail("wpasetup.nsi: the protocol source's PE header and machine must be checked")
    door2000 = nsi_block(nt, "door_2000:", "wrong_machine:")
    if not has(nsi_commands(door2000), 'StrCpy $Door "WKNWPAP"', '${If} $DoorSource == ""',
               'StrCpy $DoorSource "WKNWPAP.SYS"', "StrCpy $DoorMachine 0x014c",
               'StrCpy $DoorModel "RDC"', "${EndIf}", "StrCmp $XpFamily 1 independent",
               "!ifdef WITH_WKN6", "StrCmp $Wkn6Available 1 0 supported", "StrCpy $DeferredKit 1",
               "Return", "!endif", "Goto supported", "independent:", "Return"):
        fail("wpasetup.nsi: the XP family does not get the door of 2000")
    if nt.find("door_xp:") > nt.find("door_2000:") or \
            not has(nt, 'StrCpy $INSTDIR "$WINDIR\\WKWPASVC"', "door_2000:", 'StrCpy $Door "WKNWPAP"'):
        fail("wpasetup.nsi: the XP family's branch does not fall through to the 2000 door, or its folder is not set first")
    # The LocalSystem service's folder: its own, WKWPASVC in the Windows
    # folder, in its canonical form, not there yet, in a plain Windows folder;
    # the programs and the uninstaller there alone on the XP family.
    ready = nsi_block(w, "Function WpaPreflight", "FunctionEnd")
    sec = nsi_block(w, 'Section "WPA and WPA2 for Wi-Fi" SecSupplicant', "SectionEnd")
    kit = nsi_commands(nsi_block(w, "Function WpaKitPreflight", "FunctionEnd"))
    if not has(kit, "ready:", "Call WpaPreflight", "Return") or not has(nsi_commands(sec),
               'Section "WPA and WPA2 for Wi-Fi" SecSupplicant', '${If} $XpFamily == 1',
               'Call WpaPreflight', '${EndIf}',
               "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 1, *i .r1) i .r0'") or \
            not has(ready, 'StrCpy $Prog "$INSTDIR\\NDIS"', 'StrCpy $Unin "$INSTDIR\\WPA"',
               "StrCmp $XpFamily 1 0 +3", 'StrCpy $Prog "$INSTDIR"', 'StrCpy $Unin "$INSTDIR"') or \
            not has(ready, "Call QueuedHere", "StrCmp $QueuedHit 1 0 not_queued", "MessageBox") or \
            "Goto" in ready[ready.find("StrCmp $XpFamily 1 0 +3"):ready.find("Call QueuedHere")] or \
            not has(ready, "Goto refuse", "not_queued:", "StrCmp $XpFamily 1 0 folder_ok",
               """System::Call 'kernel32::GetFullPathNameA(t "$INSTDIR", i ${NSIS_MAX_STRLEN}, t .r1, i 0) i .r2'""",
               "StrCmp $2 0 folder_bad", 'StrCmp $1 "$INSTDIR" 0 folder_bad',
               'Push "$WINDIR"', "Call FolderKind", "Pop $0", "StrCmp $0 1 0 folder_bad",
               'Push "$INSTDIR"', "Call FolderKind", "Pop $0", "StrCmp $0 0 folder_ok", "MessageBox") or \
            not has(ready, "Goto refuse", "folder_bad:", "MessageBox") or \
            not has(ready, "Goto refuse", "folder_ok:") or \
            not has(ready, "refuse:", "SetErrorLevel 2", "Abort", "init_done:") or "WINWDM\\WPASVC" in w or \
            "LockFolder" in w or "EmptyFolder" in w or "SetNamedSecurityInfo" in w:
        fail("wpasetup.nsi: the XP family's service folder is not checked before it is used")
    fk = nsi_block(w, "Function ${prefix}FolderKind", "FunctionEnd")
    if not has(fk, "Exch $0", "Push $1", "Push $2",
               "System::Call 'kernel32::GetFileAttributesA(t r0) i .r1 ?e'", "Pop $2", "StrCpy $0 2",
               "IntCmp $1 -1 0 kind_known kind_known", "StrCmp $2 2 0 +2", "StrCpy $0 0",
               "StrCmp $2 3 0 +2", "StrCpy $0 0", "Goto kind_done", "kind_known:",
               "IntOp $2 $1 & 0x410", "IntCmp $2 0x10 0 kind_done kind_done", "StrCpy $0 1", "kind_done:"):
        fail("wpasetup.nsi: the folders' kinds are not read as they are")
    # The service's folder made with its final descriptor and held with the
    # Windows folder by handle (a listing access, so that the missing delete
    # sharing holds); the Windows folder's own protection trusted, its ACL
    # not read; a folder already there never changed.
    xf = nsi_block(w, "Function XpFolders", "FunctionEnd")
    hf = nsi_block(w, "Function HoldFolder", "FunctionEnd")
    if "StrCpy $FolderOk 0" not in xf or not has(xf,
               """System::Call 'advapi32::ConvertStringSecurityDescriptorToSecurityDescriptorA(t "O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)", i 1, *i .r1, i 0) i .r2'""",
               "StrCmp $2 0 xp_done") or \
            not has(xf, "System::Alloc 12", "Pop $2", "StrCmp $2 0 xp_sd", "System::Call '*$2(i 12, i r1, i 0)'",
                    'StrCpy $HoldPath "$WINDIR"', "Call HoldFolder", "StrCpy $HWin $Held", "StrCmp $HWin 0 xp_bad") or \
            not has(xf, """System::Call 'kernel32::CreateDirectoryA(t "$INSTDIR", i r2) i .R5'""",
                    "StrCmp $R5 0 xp_bad", 'StrCpy $HoldPath "$INSTDIR"', "Call HoldFolder", "StrCpy $HSvc $Held",
                    "StrCmp $HSvc 0 xp_bad_made", "StrCpy $FolderOk 1", "Goto xp_free", "xp_bad_made:",
                    'RMDir "$INSTDIR"', '${If} ${FileExists} "$INSTDIR\\*.*"', "MessageBox") or not has(xf,
                    "/SD IDOK", "${EndIf}", "xp_bad:", "Call CloseHolds", "xp_free:", "System::Free $2", "xp_sd:",
                    "System::Call 'kernel32::LocalFree(i r1)'", "xp_done:") or \
            "*(i 12" in w or "GetSecurityInfo" in w or "GetEffectiveRights" in w or "WINWDM" in xf or \
            "StrCpy $Held 0" not in hf or not has(hf,
                    """System::Call 'kernel32::CreateFileA(t "$HoldPath", i 0x00020081, i 3, i 0, i 3, i 0x02200000, i 0) i .r1'""",
                    "IntCmp $1 -1 hold_done") or not has(hf, "System::Alloc 52", "Pop $2", "StrCmp $2 0 hold_close",
                    "System::Call 'kernel32::GetFileInformationByHandle(i r1, i r2) i .r3'", "System::Call '*$2(i .r4)'",
                    "System::Free $2", "StrCmp $3 0 hold_close", "IntOp $4 $4 & 0x410",
                    "IntCmp $4 0x10 0 hold_close hold_close", "StrCpy $Held $1", "hold_close:",
                    "StrCmp $Held 0 0 hold_done", "System::Call 'kernel32::CloseHandle(i r1)'", "hold_done:"):
        fail("wpasetup.nsi: the service folder's checks or lock take a folder others can change")
    if not has(sec, "Call XpFolders", "StrCmp $FolderOk 1 0 refused", "StrCpy $MadeRoot 1") or \
            not has(sec, "StrCpy $Started 1", "StrCpy $InInstaller 1", "ClearErrors", 'SetOutPath "$Unin"', 'WriteUninstaller "$Unin\\UNINST.EXE"') or \
            not has(sec, "refused:", "MessageBox") or \
            not has(sec, "SetErrorLevel 2", "Abort", "failed:") or \
            not has(sec, "StrCpy $Rollback 1", "ClearErrors", 'WriteRegDWORD HKLM "${ARP}" "Rollback" 1', "IfErrors 0 +2",
                    "StrCpy $MarkBad 1", "Call Cleanup", "Call CloseHolds", "Call RemoveMadeFolders", "MessageBox") or \
            not has(sec, 'CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk" "$Prog\\WKWPA.EXE"', "SetShellVarContext all", "IfErrors failed") or \
            not has(sec, "done:", "Call CloseHolds") or \
            sec.find("Call XpFolders") > sec.find("StrCpy $Started 1") or \
            "Cleanup" in sec[sec.find("refused:"):sec.find("failed:")]:
        fail("wpasetup.nsi: the XP family's service folder is not made and held before a file is placed")
    # A volume without persistent ACLs (FAT), the one holding the Windows
    # folder: noted, recorded and logged; either volume call failing notes
    # nothing
    if not has(xf, "StrCpy $NoAcls 0",
               """System::Call 'kernel32::GetVolumePathNameA(t "$WINDIR", t .R5, i ${NSIS_MAX_STRLEN}) i .R6'""",
               "StrCmp $R6 0 xp_acls",
               "System::Call 'kernel32::GetVolumeInformationA(t R5, i 0, i 0, i 0, i 0, *i .R6, i 0, i 0) i .R5'",
               "StrCmp $R5 0 xp_acls", "IntOp $R6 $R6 & 8", "StrCmp $R6 0 0 xp_acls", "StrCpy $NoAcls 1",
               "DetailPrint") or not has(xf, "xp_acls:") or \
            xf.find("xp_acls:") > xf.find("Call HoldFolder") or 'StrCpy $R5 "$WINDIR" 3' in xf or \
            not has(sec, "${If} $NoAcls == 1", 'WriteRegDWORD HKLM "${ARP}" "NoPersistentAcls" 1', "${EndIf}"):
        fail("wpasetup.nsi: a volume without ACLs refused, or one with them not checked")
    if not has(nsi_commands(init), "StrCmp $XpFamily 1 door_xp", 'StrCpy $Door ""') or \
            not has(nsi_commands(xp), "xp_folder:", r'StrCpy $INSTDIR "$WINDIR\WKWPASVC"') or \
            not has(nsi_commands(init), "supported:", "Call WpaKitPreflight", "Return"):
        fail("wpasetup.nsi: the XP family's fixed folder must bypass the kit checks")
    selected = nsi_commands(nsi_block(w, "Function WpaSelectedKitPreflight", "FunctionEnd"))
    if not has(selected, "Function WpaSelectedKitPreflight", "${If} $DeferredKit == 1",
               "${AndIf} ${SectionIsSelected} ${SecSupplicant}", "Call WpaKitPreflight", "${EndIf}") or \
            not has(nsi_commands(w), "!ifdef WITH_WKN6", 'Section "-WPA preflight"',
                    "Call WpaSelectedKitPreflight", "SectionEnd",
                    'Section /o "NDIS 6.20 (Windows 7)" SecNdis620', "Call Wkn6Install"):
        fail("wpasetup.nsi: Windows 2000 kit checks must run before NDIS placement when WPA is selected")
    if not has(w, "Page components ComponentsPre", "Page instfiles"):
        fail("wpasetup.nsi: no components page")
    components = nsi_commands(nsi_block(w, "Function ComponentsPre", "FunctionEnd"))
    if not has(components, "Function ComponentsPre", "!ifdef WITH_WKN6",
               "StrCmp $Wkn6Available 1 components_done", "!endif",
               "StrCmp $XpFamily 1 components_done", "Abort", "components_done:"):
        fail("wpasetup.nsi: the components page must be limited to the XP family and available NDIS 6.20 targets")
    sel = nsi_block(w, "Function XpSelection", "FunctionEnd")
    if not has(nsi_commands(sel), "Function XpSelection", "${GetParameters} $0") or \
            not has(sel, 'StrCmpS $2 "/WPA" 0 +2', "StrCpy $6 1", "Goto token_done") or \
            not has(sel, "token_done:", 'StrCpy $2 ""', 'StrCmp $1 "" 0 next_char') or \
            not has(sel, "StrCmp $XpFamily 1 0 done", "wpa_optional:", "StrCmp $6 1 done", "untick:",
                    "!insertmacro UnselectSection ${SecSupplicant}", "done:", "Return") or \
            not has(sel, 'StrCpy $2 ""', "StrCpy $3 0", "StrCpy $4 0", "StrCpy $6 0", "StrCpy $7 0", "next_char:") or \
            not has(sel, 'StrCmp $1 "" token', "StrCmp $1 '\"' quote", 'StrCmp $1 "\\" slash', "StrCpy $4 0",
                    "StrCmp $3 1 add", 'StrCmp $1 " " token', 'StrCmp $1 "$\\t" token', "add:",
                    'StrCpy $2 "$2$1"', "Goto next_char", "slash:", "IntOp $4 $4 + 1", "Goto add",
                    "quote:", "IntOp $5 $4 % 2", "StrCpy $4 0", "StrCmp $5 1 add", "StrCmp $3 1 0 toggle",
                    "StrCpy $5 $0 1", "StrCmp $5 '\"' 0 toggle", 'StrCpy $0 $0 "" 1', "Goto add",
                    "toggle:", "IntOp $3 $3 ^ 1", "Goto next_char") or \
            "GetOptions" in sel:
        fail("wpasetup.nsi: the XP family's component is not unticked but for an unattended exact /WPA")
    setup = nsi_commands(t["wkn6setup"])
    target = nsi_block(setup, "Function Wkn6Target", "FunctionEnd")
    platform = nsi_block(setup, "Function ${prefix}Wkn6Platform", "FunctionEnd")
    rows = nsi_block(setup, "!macro Wkn6Payloads action", "!macroend")
    select = nsi_block(setup, "!macro Wkn6SelectRow ", "!macroend")
    if not has(target, "Function Wkn6Target", "Call Wkn6Platform", "StrCpy $Wkn6Available 0",
               "!insertmacro Wkn6Payloads Wkn6SelectRow") or \
            not has(platform, 'StrCpy $Wkn6Target ""',
                    r'ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"',
                    'StrCmp $0 "5.0" version_ok', 'StrCmp $0 "5.1" version_ok',
                    'StrCmp $0 "5.2" 0 target_done', "version_ok:", "System::Alloc 36",
                    "Pop $1", "StrCmp $1 0 target_done", "System::Call '*$1(&i2 -1)'",
                    '${If} $0 == "5.0"', "System::Call 'kernel32::GetSystemInfo(p r1)'",
                    "${Else}", "System::Call 'kernel32::GetNativeSystemInfo(p r1)'", "${EndIf}",
                    "System::Call '*$1(&i2 .r2)'", "System::Free $1",
                    "${If} $2 == 0", '${AndIf} $0 == "5.1"', 'StrCpy $Wkn6Target "xp"',
                    "${ElseIf} $2 == 0", '${AndIf} $0 == "5.2"', 'StrCpy $Wkn6Target "xp"',
                    "${ElseIf} $2 == 0", '${AndIf} $0 == "5.0"', 'StrCpy $Wkn6Target "w2k"',
                    "${ElseIf} $2 == 9", '${AndIf} $0 == "5.2"', 'StrCpy $Wkn6Target "x64"',
                    "${EndIf}", "target_done:",
                    "ClearErrors", "Pop $2", "Pop $1", "Pop $0") or \
            not has(nsi_commands(w), "!ifdef WITH_WKN6XP | WITH_WKN62K | WITH_WKN6X64", "!define WITH_WKN6") or \
            not has(select, '${If} $Wkn6Target == "${target}"', "StrCpy $Wkn6Available 1",
                    'StrCpy $Wkn6PayloadId "${identity}"', 'StrCpy $Wkn6LoaderId "${loader}"',
                    'StrCpy $Wkn6CoreId "${core}"', "${EndIf}") or \
            any(not has(rows, f"!ifdef {guard}", row, "!endif") for guard, row in (
                ("WITH_WKN6XP", '!insertmacro ${action} xp "${WKN6_XP_IMAGE}" "${WKN6_XP_ID}" '
                                 '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"'),
                ("WITH_WKN62K", '!insertmacro ${action} w2k "${WKN6_2K_IMAGE}" "${WKN6_2K_ID}" '
                                 '"${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"'),
                ("WITH_WKN6X64", '!insertmacro ${action} x64 "${WKN6_X64_IMAGE}" "${WKN6_X64_ID}" '
                                  '"" ""'),
            )):
        fail("wpasetup.nsi: NDIS 6.20 requires the matching payload, native architecture and service pack")
    try:
        for payload, available, family in ((False, False, "1"), (True, False, "1"), (True, True, "1"),
                                           (False, False, ""), (True, False, ""), (True, True, "")):
            variant = nsi_variant(sel, "WITH_WKN6", payload)
            hidden = payload and not available
            for line, silent, ticked in XP_SELECTION_CASES:
                expected = (0, ticked or (family == "" and not available), False, hidden, hidden)
                if xp_selection(variant, line, silent, available, family) != expected:
                    fail("wpasetup.nsi: incorrect component selection for %r (silent=%s, payload=%s, available=%s, XP family=%r)"
                         % (line, silent, payload, available, family))
            for switch in XP_REFUSED_SWITCHES + XP_620_SWITCHES:
                for prefix, suffix, silent, wpa in (("", "", False, False), ("/S ", "", True, False),
                                                    ("/S /WPA ", "", True, True), ("/S ", " /WPA", True, True),
                                                    ("/WPA ", "", False, True)):
                    line = prefix + switch + suffix
                    expected = ((0, wpa, silent, False, False) if available and switch in XP_620_SWITCHES
                                else (2, None, None, None, None))
                    if xp_selection(variant, line, silent, available, family) != expected:
                        fail("wpasetup.nsi: incorrect level or component selection for %r (payload=%s, available=%s, XP family=%r)"
                             % (line, payload, available, family))
        variant = nsi_variant(sel, "WITH_WKN6", True)
        for target, flags, selectable, selected in (
                ("x64", "", True, False),
                ("x64", "/XPX64DESKTOP", False, False),
                ("x64", "/XPX64DESKTOP /NDISLEVEL=6.20", False, True),
                ("xp", "/XPX64DESKTOP /NDISLEVEL=6.20", True, False),
                ("xp", "/XPX86DESKTOP", False, False),
                ("xp", "/XPX86DESKTOP /NDISLEVEL=6.20", False, True),
                ("x64", "/XPX86DESKTOP /NDISLEVEL=6.20", True, False),
                ("w2k", "/XPX86DESKTOP /NDISLEVEL=6.20", True, False)):
            expected = (0, False, selected, False, not selectable)
            if xp_selection(variant, flags, False, True, "1", target) != expected:
                fail("wpasetup.nsi: did not honor DESKTOP's NDIS 6.20 choice for the matching XP target")
    except (ValueError, KeyError, IndexError) as e:
        fail("wpasetup.nsi: the XP family's selection cannot be followed: %s" % e)
    if not has(w, 'Section "WPA and WPA2 for Wi-Fi" SecSupplicant'):
        fail("wpasetup.nsi: the component is not named as Setup offers it")
    if "${IsWin2000}" in nsi_block(w, "Function un.onInit", "FunctionEnd"):
        fail("wpasetup.nsi: the removal guard is 2000's alone")
    cl = nsi_block(w, "Function ${prefix}Cleanup", "FunctionEnd")
    cl = re.sub(r"^ *StrCpy \$CleanupReason .*\r?\n", "", cl, flags=re.M)
    tidy = nsi_block(cl, "${If} $KitMaintenance != 1", "StrCpy $Started")
    rm = nsi_block(w, "Function RemoveMadeFolders", "FunctionEnd")
    rf = nsi_block(w, "Function ${prefix}RemoveFolder", "FunctionEnd")
    ql = nsi_block(w, "Function ${prefix}QListHas", "FunctionEnd")
    df = nsi_block(w, "Function ${prefix}DelFile", "FunctionEnd")
    # The kit's SETUP.EXE (not on a rollback), then the uninstaller, last of
    # the files; the folders this setup made, the inner ones first, by
    # RemoveFolder, outside Setup's own run (which removes them itself once it
    # lets go of them); a folder whose removal cannot be arranged a hard
    # failure.
    if not has(tidy, "${If} $Rollback != 1", '!insertmacro DeleteWpaFile "${prefix}" "$Unin\\SETUP.EXE"', "${EndIf}") or \
            not has(tidy, '!insertmacro DeleteWpaFile "${prefix}" "$Unin\\UNINST.EXE"', "StrCpy $UninState $DelState") or \
            not has(tidy, "${If} $InInstaller != 1",
                    "${If} $MadeWpa == 1", 'StrCpy $RmPath "$INSTDIR\\WPA"', "Call ${prefix}RemoveFolder", "${EndIf}",
                    "${If} $MadeNdis == 1", 'StrCpy $RmPath "$INSTDIR\\NDIS"', "Call ${prefix}RemoveFolder", "${EndIf}",
                    "${If} $MadeRoot == 1", 'StrCpy $RmPath "$INSTDIR"', "Call ${prefix}RemoveFolder", "${EndIf}",
                    'StrCmp $RmFailed "" 0 keep', "${EndIf}") or \
            tidy.find("UNINST.EXE") < tidy.find("SETUP.EXE") or \
            cl.find('SetOutPath "$TEMP"') < 0 or cl.find('SetOutPath "$TEMP"') > cl.find("${If} $KitMaintenance != 1") or \
            "RMDir" in tidy or "$Parent" in w or "/REBOOTOK" in tidy or \
            not has(rf, "Push $1", "Push $2", "Push $3", "Push $4", "Push $5") or \
            not has(rf, """System::Call 'kernel32::RemoveDirectoryA(t "$RmPath") i .r1 ?e'""", "Pop $5",
                    "StrCmp $1 0 0 rm_done", "StrCmp $5 2 rm_done", "StrCmp $5 3 rm_done") or \
            "RMDir" in rf or 'IfFileExists "$RmPath' in rf or \
            not has(rf, "System::Alloc 320", "Pop $3", "StrCmp $3 0 rm_failed",
                    """System::Call 'kernel32::FindFirstFileA(t "$RmPath\\*.*", i r3) i .r1 ?e'""", "Pop $5",
                    "IntCmp $1 -1 0 rm_scan rm_scan", "System::Free $3") or \
            not has(rf, "System::Free $3") or not has(rf, "StrCmp $5 3 rm_done", "Goto rm_failed", "rm_scan:", "IntOp $4 $3 + 44",
                    "System::Call 'kernel32::lstrcpynA(t .r2, i r4, i 260)'", 'StrCmp $2 "." rm_next',
                    'StrCmp $2 ".." rm_next', 'StrCpy $QPath "$RmPath\\$2"', "Call ${prefix}QListHas",
                    "StrCmp $QHit 1 rm_next", "System::Call 'kernel32::FindClose(i r1)'", "System::Free $3",
                    "Goto rm_left", "rm_next:", "System::Call 'kernel32::FindNextFileA(i r1, i r3) i .r4 ?e'", "Pop $5",
                    "StrCmp $4 0 0 rm_scan", "System::Call 'kernel32::FindClose(i r1)'", "System::Free $3",
                    "StrCmp $5 18 0 rm_failed") or \
            "FindFirst $" in w or "FindNext $" in w or \
            not has(rf, "StrCpy $Pending 1", 'StrCpy $QList "$QList|$RmPath"', "Goto rm_done") or \
            not has(df, "StrCpy $DelState 1", "StrCpy $Pending 1", 'StrCpy $QList "$QList|$DelPath"', "del_done:") or \
            not has(ql, "Push $1", "Push $2", "Push $3", "Push $4", "Push $5", "StrCpy $QHit 0", 'StrCpy $1 "$QList|"', 'StrCpy $2 "|$QPath|"', "StrLen $3 $2", "StrCpy $4 0",
                    "ql_scan:", "StrCpy $5 $1 $3 $4", 'StrCmp $5 "" ql_done', "StrCmp $5 $2 ql_hit", "IntOp $4 $4 + 1",
                    "Goto ql_scan", "ql_hit:", "StrCpy $QHit 1", "ql_done:", "Pop $5", "Pop $4", "Pop $3",
                    "Pop $2", "Pop $1") or \
            not has(cl, 'StrCpy $QList ""', 'StrCpy $Retry "$WINDIR\\WKWPAUN.EXE"', "StrCpy $RetryKept 0") or \
            not has(cl, 'StrCpy $RetryIdRec ""', "${If} $InInstaller != 1", '${AndIf} ${FileExists} "$Retry"',
                    "StrCpy $RetryKept 3", 'StrCpy $VsKey "${ARP}"', 'StrCpy $VsName "RetryCopy"', "Call ${prefix}ValueState",
                    "${If} $VsState == 0", "ClearErrors", 'ReadRegStr $0 HKLM "${ARP}" "RetryCopy"', "IfErrors keep",
                    '${If} $0 == "$Retry"', 'StrCpy $VsName "RetryId"', "Call ${prefix}ValueState", "${If} $VsState == 0",
                    "ClearErrors", 'ReadRegStr $RetryIdRec HKLM "${ARP}" "RetryId"', "IfErrors keep",
                    'StrCpy $IdPath "$Retry"', "Call ${prefix}FileIdentity", '${If} $IdValue != ""',
                    "${AndIf} $IdValue == $RetryIdRec", "StrCpy $RetryKept 1", "${EndIf}", "${ElseIf} $VsState != 2",
                    "Goto keep", "${EndIf}", "${EndIf}", "${ElseIf} $VsState != 2", "Goto keep", "${EndIf}", "${EndIf}") or \
            not has(tidy, "${If} $1 == 1") or not has(tidy, "StrCmp $RetryKept 3 keep_conflict") or \
            not has(tidy, """System::Call 'kernel32::CopyFileA(t "$Unin\\UNINST.EXE", t "$Retry", i 1) i .r0'""",
                    "StrCmp $0 0 keep_copy", 'StrCpy $IdPath "$Retry"', "Call ${prefix}FileIdentity",
                    'StrCmp $IdValue "" keep_copy_ours', "ClearErrors", 'WriteRegStr HKLM "${ARP}" "RetryId" "$IdValue"',
                    'WriteRegStr HKLM "${ARP}" "RetryCopy" "$Retry"', "IfErrors keep_copy_ours",
                    'StrCpy $RetryIdRec "$IdValue"', "StrCpy $RetryKept 1", "${EndIf}", "${EndIf}") or \
            not has(tidy, "${If} $RetryKept == 1", 'StrCpy $IdPath "$Retry"', "Call ${prefix}FileIdentity",
                    '${If} $IdValue == ""', "${OrIf} $IdValue != $RetryIdRec", "StrCpy $RetryKept 3", "Goto keep",
                    "${EndIf}", "ClearErrors", """WriteRegStr HKLM "${ARP}" "UninstallString" '"$Retry"'""",
                    "IfErrors retry_handoff", 'ReadRegStr $0 HKLM "${ARP}" "UninstallString"',
                    """StrCmp $0 '"$Retry"' 0 retry_handoff""", "${EndIf}") or \
            not (0 <= tidy.find("StrCmp $RetryKept 3 keep_conflict") < tidy.find("CopyFileA") < tidy.find('"RetryCopy" "$Retry"') <
                 tidy.find('UninstallString" \'"$Retry"') < tidy.find('DeleteWpaFile "${prefix}" "$Unin\\UNINST.EXE"')) or \
            not has(cl, "retry_handoff:", "StrCpy $RetryKept 2", "Goto keep", "keep_copy_ours:") or \
            not has(cl, 'Delete "$Retry"', '${If} ${FileExists} "$Retry"', "MessageBox") or \
            not has(nsi_block(w, "Function ${prefix}FileIdentity", "FunctionEnd"), 'StrCpy $IdValue ""', "System::Alloc 52",
                    "Pop $2", "StrCmp $2 0 id_done", "${If} ${IsNT}",
                    """System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80, i 7, i 0, i 3, i 0, i 0) i .r1'""",
                    "${Else}",
                    """System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80000000, i 3, i 0, i 3, i 0, i 0) i .r1'""",
                    "${EndIf}", "IntCmp $1 -1 id_free", "System::Call 'kernel32::GetFileInformationByHandle(i r1, i r2) i .r3'",
                    "System::Call 'kernel32::CloseHandle(i r1)'", "StrCmp $3 0 id_free", "IntOp $4 $2 + 28",
                    "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$3"', "${If} ${IsNT}",
                    "IntOp $4 $2 + 44", "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$IdValue:$3"',
                    "IntOp $4 $2 + 48", "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$IdValue:$3"',
                    "${Else}", "IntOp $4 $2 + 4", "System::Call 'kernel32::FileTimeToLocalFileTime(i r4, i r4) i .r3'",
                    "${If} $3 == 0", 'StrCpy $IdValue ""', "Goto id_free", "${EndIf}",
                    "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$IdValue:$3"',
                    "IntOp $4 $2 + 8", "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$IdValue:$3"',
                    "IntOp $4 $2 + 36", "System::Call '*$4(i .r3)'", 'StrCpy $IdValue "$IdValue:$3"',
                    "${EndIf}", "id_free:", "System::Free $2", "id_done:") or \
            not has(tidy, "${If} $MadeRoot == 1", 'Push "$INSTDIR"', "Call ${prefix}FolderKind", "Pop $0", "StrCmp $0 0 +2",
                    "StrCpy $1 1", "${EndIf}") or \
            not has(tidy, "${If} $MadeWpa == 1", 'Push "$INSTDIR\\WPA"', "Call ${prefix}FolderKind", "Pop $0",
                    "StrCmp $0 0 +2", "StrCpy $1 1", "${EndIf}") or \
            "${FileExists} \"$INSTDIR" in tidy or \
            not has(cl, "keep_conflict:", "MessageBox") or not has(cl, "keep_copy:", "MessageBox") or \
            "keep_copy_made" in w or \
            not tidy.find("keep_copy") < tidy.find('"$Unin\\UNINST.EXE"', tidy.find("keep_copy")) or \
            not has(tidy, 'StrCmp $RmFailed "" 0 keep', "${EndIf}", "${EndIf}", "${If} $RetryKept == 1") or \
            not has(tidy, 'StrCpy $IdPath "$Retry"', "Call ${prefix}FileIdentity", '${If} $IdValue == ""',
                    "${OrIf} $IdValue != $RetryIdRec", "StrCpy $RetryKept 3", "Goto keep", "${EndIf}",
                    '!insertmacro DeleteWpaFile "${prefix}" "$Retry"', "StrCpy $RetryKept 0", "${EndIf}",
                    "; the record goes last, once nothing is left to retry") or \
            not has(cl, "keep_copy:", "MessageBox") or \
            not has(rf, "${IfNot} ${IsNT}", "Goto rm_failed", "${EndIf}",
                    "System::Call 'kernel32::MoveFileExA(t \"$RmPath\", i 0, i 4) i .r1'",
                    "StrCmp $1 0 rm_failed", "StrCpy $Pending 1", 'StrCpy $QList "$QList|$RmPath"', "Goto rm_done", "rm_failed:", 'StrCpy $RmFailed "$RmPath"', "Goto rm_done",
                    "rm_left:", "MessageBox") or not has(rf, "rm_done:", "Pop $5", "Pop $4", "Pop $3", "Pop $2", "Pop $1") or \
            "$RmPath holds files this setup did not place" not in rf or \
            not has(rm, "Push $0", 'SetOutPath "$TEMP"', "${If} $MadeWpa == 1", 'RMDir "$INSTDIR\\WPA"',
                    '!insertmacro QueueMadeFolder "$INSTDIR\\WPA"', "${EndIf}",
                    "${If} $MadeNdis == 1", 'RMDir "$INSTDIR\\NDIS"', '!insertmacro QueueMadeFolder "$INSTDIR\\NDIS"',
                    "${EndIf}", "${If} $MadeRoot == 1", 'RMDir "$INSTDIR"', '!insertmacro QueueMadeFolder "$INSTDIR"',
                    "${EndIf}", "Pop $0", "StrCpy $MadeRoot 0", "StrCpy $MadeNdis 0", "StrCpy $MadeWpa 0") or \
            not has(nsi_block(w, "!macro QueueMadeFolder path", "!macroend"), '${If} ${FileExists} "${path}\\*.*"') or \
            not has(nsi_block(w, "!macro QueueMadeFolder path", "!macroend"),
                    "StrCpy $0 0", "${If} ${IsNT}", "System::Call 'kernel32::MoveFileExA(t \"${path}\", i 0, i 4) i .r0'",
                    "${EndIf}", "${If} $0 == 0", "MessageBox") or \
            "/REBOOTOK" in w or \
            "StrCpy $InInstaller 1" not in sec:
        fail("wpasetup.nsi: folders removed that this setup did not make, or not only when empty")
    made = nsi_block(w, 'Section "WPA and WPA2 for Wi-Fi" SecSupplicant', "StrCpy $Started 1")
    if not has(made, "StrCpy $MadeRoot 0", "StrCpy $MadeNdis 0", "StrCpy $MadeWpa 0", "${If} $XpFamily == 1") or \
            not has(made, "${Else}", 'IfFileExists "$INSTDIR\\*.*" +2', "StrCpy $MadeRoot 1",
                    'IfFileExists "$INSTDIR\\NDIS\\*.*" +2', "StrCpy $MadeNdis 1",
                    'IfFileExists "$INSTDIR\\WPA\\*.*" +2', "StrCpy $MadeWpa 1", "${EndIf}"):
        fail("wpasetup.nsi: which folders the setup makes is not read before it makes them")
    # the record's folders written right after the uninstaller, before the
    # service is registered; the entry shown (its name and uninstaller) last,
    # each of its writes read before the next
    if not has(sec, 'WriteUninstaller "$Unin\\UNINST.EXE"', "IfErrors failed") or \
            not has(sec, 'WriteRegStr HKLM "${ARP}" "InstallLocation" "$INSTDIR"',
                    'WriteRegDWORD HKLM "${ARP}" "MadeFolder" $MadeRoot',
                    'WriteRegDWORD HKLM "${ARP}" "MadeNdisFolder" $MadeNdis',
                    'WriteRegDWORD HKLM "${ARP}" "MadeWpaFolder" $MadeWpa',
                    'WriteRegStr HKLM "${ARP}" "ProgramFolder" "$Prog"', 'WriteRegStr HKLM "${ARP}" "UninstallFolder" "$Unin"',
                    "${If} $NoAcls == 1") or \
            not (sec.find('WriteUninstaller') < sec.find('"InstallLocation"') < sec.find('WKWPASVC.EXE" reg') <
                 sec.find('"UninstallString"') < sec.find('"DisplayName"')) or \
            not has(sec, 'WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"', "IfErrors failed",
                    'WriteRegStr HKLM "${ARP}" "UninstallString" \'"$Unin\\UNINST.EXE"\'', "IfErrors failed",
                    'WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"', "IfErrors failed") or \
            sec.count('"DisplayName"') != 1:
        fail("wpasetup.nsi: the install record does not name its folder and the folders it made")
    # The XP family's removal takes its own fixed layout as a whole, whatever
    # the record holds; a failed install's retry reads that run's state.
    un = nsi_block(w, "Function un.onInit", "FunctionEnd")
    un_commands = nsi_commands(un)
    if re.search(r'^ReadReg(?:Str|DWORD)[ \t]+\S+[ \t]+\S+[ \t]+"' +
                 re.escape(WPA_NT_VERSION_KEY) + r'"[ \t]+"CurrentVersion"(?:[ \t]*;.*)?[ \t]*$',
                 un_commands, re.I | re.M):
        fail(WPA_UNINSTALL_VERSION_READ)
    xp_branch = '${If} $LevelSystem == "WINXP"'
    recorded_folder = 'ReadRegStr $0 HKLM "${ARP}" "InstallLocation"'
    if not has(un, 'ReadRegDWORD $Rollback HKLM "${ARP}" "Rollback"', 'ReadRegStr $InfName HKLM "${ARP}" "InfName"',
               'ReadRegStr $PlacedInf HKLM "${ARP}" "InfPlaced"', 'ReadRegDWORD $InfBackup HKLM "${ARP}" "InfBackup"') or \
            not has(un_commands, "Call un.ReadLevelSystem", "${GetParameters} $0") or \
            not has(un_commands, xp_branch, '${OrIf} $LevelSystem == "WIN2003"',
                    'StrCpy $0 "$WINDIR\\WKWPASVC"', "StrCpy $Prog $0",
                    "StrCpy $Unin $0", r'IfFileExists "$Prog\WKNWPA64.SYS" 0 +2',
                    'StrCpy $DoorSource "WKNWPA64.SYS"', "StrCpy $MadeRoot 1", "StrCpy $MadeNdis 0", "StrCpy $MadeWpa 0", "Goto folder_known",
                    "${EndIf}", recorded_folder, 'StrCmp $0 "" 0 own_folder',
                    'ReadRegStr $0 HKLM "${KIT}" "InstallLocation"') or \
            un_commands.find(xp_branch) > un_commands.find(recorded_folder) or \
            not has(un, "own_folder:", 'ReadRegDWORD $MadeRoot HKLM "${ARP}" "MadeFolder"',
                    'ReadRegDWORD $MadeNdis HKLM "${ARP}" "MadeNdisFolder"',
                    "ClearErrors", 'ReadRegDWORD $1 HKLM "${ARP}" "MadeWpaFolder"', "IfErrors +2",
                    "StrCpy $MadeWpa $1", 'ReadRegStr $Prog HKLM "${ARP}" "ProgramFolder"',
                    'ReadRegStr $Unin HKLM "${ARP}" "UninstallFolder"',
                    "folder_known:", "StrCpy $INSTDIR $0") or not has(un, 'StrCmp $Prog "" 0 +2', 'StrCpy $Prog "$INSTDIR\\NDIS"',
                    'StrCmp $Unin "" 0 +2', 'StrCpy $Unin "$INSTDIR\\WPA"') or \
            not has(un, "StrCpy $MadeRoot 0", "StrCpy $MadeNdis 0") or "StrCpy $MadeWpa 1" not in un:
        fail("wpasetup.nsi: the removal does not take its folder from its own record")
    if 'RMDir /REBOOTOK "$INSTDIR\\WPA"' in w:
        fail("wpasetup.nsi: the WPA folder removed though this setup did not make it")
    # A failed install takes back only what it placed, whatever becomes of
    # the service; the INF's state recorded before it is replaced, so that a
    # retry keeps an INF already put back or puts it back from its copy.
    ki = nsi_block(w, "Function KeepInf", "FunctionEnd")
    if not has(cl, "ClearErrors", "StrCpy $CleanOk 0", "StrCpy $Pending 0", 'StrCpy $RmFailed ""',
                   "StrCpy $UninState 0") or \
            not has(cl, "${If} $Rollback == 1", '${If} $PlacedInf != ""',
                    '!insertmacro DeleteWpaFile "${prefix}" "$Prog\\$PlacedInf"', 'StrCpy $VsKey "${ARP}"',
                    'StrCpy $VsName "InfPlaced"', "Call ${prefix}ValueState", "${If} $VsState == 0", "ClearErrors",
                    'DeleteRegValue HKLM "${ARP}" "InfPlaced"', "IfErrors keep", "${ElseIf} $VsState != 2", "Goto keep",
                    "${EndIf}",
                    "${EndIf}", "${If} $InfBackup == 1", '${AndIf} ${FileExists} "$Prog\\$InfName.BAK"',
                    """System::Call 'kernel32::CopyFileA(t "$Prog\\$InfName.BAK", t "$Prog\\$InfName", i 0) i .r0'""",
                    "${If} $0 != 0", '!insertmacro DeleteWpaFile "${prefix}" "$Prog\\$InfName.BAK"', "ClearErrors",
                    'WriteRegDWORD HKLM "${ARP}" "InfBackup" 0', "IfErrors keep", "${Else}", "MessageBox") or \
            not has(cl, '"The original $InfName could not be put back; it is kept as $Prog\\$InfName.BAK." /SD IDOK',
                    "Goto keep") or \
            cl.find("$InfName.BAK") > cl.find("RemoveService") or \
            not has(cl, "${If} $Rollback != 1", '!insertmacro DeleteWpaProgram "${prefix}" WKNWPAP.INF',
                    '!insertmacro DeleteWpaProgram "${prefix}" WKNWPA.INF') or \
            not has(cl, "${If} $InfBackup == 1", '${AndIf} $InfName != ""',
                    '!insertmacro DeleteWpaFile "${prefix}" "$Prog\\$InfName.BAK"', "${EndIf}", "${EndIf}") or \
            not has(ki, 'StrCpy $PlacedInf ""', "StrCpy $InfBackup 0", "StrCpy $InfOk 1") or \
            not has(ki, "ClearErrors", 'WriteRegStr HKLM "${ARP}" "InfName" "$InfName"', "IfErrors inf_record",
                    'IfFileExists "$Prog\\$InfName" inf_there', 'StrCpy $PlacedInf "$InfName"',
                    'WriteRegStr HKLM "${ARP}" "InfPlaced" "$InfName"', "IfErrors inf_record", "Return", "inf_there:",
                    """System::Call 'kernel32::CopyFileA(t "$Prog\\$InfName", t "$Prog\\$InfName.BAK", i 1) i .r0'""",
                    "StrCmp $0 0 inf_failed", "StrCpy $InfBackup 1", 'WriteRegDWORD HKLM "${ARP}" "InfBackup" 1',
                    "IfErrors inf_record", "Return") or \
            not has(ki, "inf_record:", "StrCpy $RecordBad 1", "inf_failed:", "StrCpy $InfOk 0") or \
            not has(sec, "IfErrors failed", "StrCpy $LayoutOk 1") or \
            not has(sec, '${EndIf}', 'SetOutPath "$Prog"', 'File "../build/WKWPA.EXE"') or \
            "PLUGINSDIR" in w or \
            not has(sec, "${If} $InfBackup == 1", 'Delete "$Prog\\$InfName.BAK"', '${If} ${FileExists} "$Prog\\$InfName.BAK"',
                    "DetailPrint") or \
            not has(sec, "${Else}", "ClearErrors", 'WriteRegDWORD HKLM "${ARP}" "InfBackup" 0', "${If} ${Errors}",
                    "DetailPrint") or \
            not has(sec, "Call ExtractDoor", "IfErrors failed", "Call VerifyDoorMachine", "StrCmp $DoorOk 1 0 failed",
                    'StrCpy $InfName "WKNWPAP.INF"', "Call KeepInf",
                    "StrCmp $InfOk 1 0 failed", "Call ExtractDoorInf") or \
            not has(sec, 'File "../build/WKNWPA.VXD"', "IfErrors failed", 'StrCpy $InfName "WKNWPA.INF"', "Call KeepInf",
                    "StrCmp $InfOk 1 0 failed", 'File /oname=WKNWPA.INF "../ndis/wknwpa.inf"') or \
            "$INSTDIR\\NDIS\\${name}" in w:
        fail("wpasetup.nsi: a failed install takes back what it did not place")
    # On 98 first edition and SE the door INF is also placed in the system's
    # INF folder, where NETDI looks for the door bound to a further adapter:
    # never over a file there, its identity recorded, the driver index then
    # dropped; removed, on a removal or a failed install, only while it is
    # the file recorded (record 0036, section 3.13).
    ps = nsi_block(w, "Function PlaceSystemInf", "FunctionEnd")
    di = nsi_block(w, "Function ${prefix}DropDriverIndex", "FunctionEnd")
    dc = nsi_block(w, "Function ${prefix}DoorInfCheck", "FunctionEnd")
    sys_inf = r"$WINDIR\INF\WKNWPA.INF"
    if not has(sec, '${If} $LevelSystem == "WIN98"', '${OrIf} $LevelSystem == "WIN98SE"', "Call PlaceSystemInf",
               "StrCmp $InfOk 1 0 failed", "${EndIf}") or \
            len(re.findall(r"^[ \t]*Call[ \t]+PlaceSystemInf\b", w, re.I | re.M)) != 1 or \
            not has(ps, "StrCpy $InfOk 1", 'StrCpy $SysInfId ""', r'StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"',
                    r'IfFileExists "$WINDIR\INF\WKNWPA.INF" 0 sys_copy', "Call DoorInfCheck",
                    "StrCmp $InfDoor 1 0 sys_other") or \
            not has(ps, "Call DropDriverIndex", "Return", "sys_other:") or "Call WpaSetupLog\r\n    MessageBox" not in ps or \
            not has(ps, "Return", "sys_copy:",
                    r"""System::Call 'kernel32::CopyFileA(t "$Prog\WKNWPA.INF", t "$WINDIR\INF\WKNWPA.INF", i 1) i .r0'""",
                    "StrCmp $0 0 sys_failed", "Call FileIdentity", 'StrCmp $IdValue "" sys_unread',
                    'StrCpy $SysInfId "$IdValue"', "ClearErrors",
                    'WriteRegStr HKLM "${ARP}" "SystemInfId" "$IdValue"', "IfErrors sys_record",
                    "Call DropDriverIndex", "Return") or \
            not has(ps, "sys_record:", "StrCpy $RecordBad 1", "Goto sys_failed", "sys_unread:") or "Call WpaSetupLog\r\n  MessageBox" not in ps or \
            not has(ps, "sys_failed:", "StrCpy $InfOk 0") or \
            not has(dc, "StrCpy $InfDoor 0", 'ReadINIStr $0 "$IdPath" "WKNWPA.ndi" "DeviceID"',
                    'StrCmp $0 "WKNWPA" 0 door_inf_done', 'ReadINIStr $0 "$IdPath" "Strings" "RDC"',
                    'StrCmp $0 "Retro Driver Consortium" 0 door_inf_done', "StrCpy $InfDoor 1",
                    "door_inf_done:", "ClearErrors") or \
            not has(di, '${If} $LevelSystem == "WIN98"', '${OrIf} $LevelSystem == "WIN98SE"',
                    r'Delete "$WINDIR\INF\DRVIDX.BIN"', r'Delete "$WINDIR\INF\DRVDATA.BIN"') or \
            not has(di, "${EndIf}", "ClearErrors") or \
            '!insertmacro DropDriverIndex "un."' not in w or '!insertmacro DoorInfCheck "un."' not in w or \
            not has(un, 'ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"') or \
            not has(cl, "${If} $InInstaller != 1", 'StrCpy $VsKey "${ARP}"', 'StrCpy $VsName "SystemInfId"',
                    "Call ${prefix}ValueState", 'StrCpy $SysInfId ""', "${If} $VsState == 0", "ClearErrors",
                    'ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"', "IfErrors keep", 'StrCmp $SysInfId "" keep',
                    "${ElseIf} $VsState != 2", "Goto keep", "${EndIf}", "${EndIf}") or \
            not has(cl, '${If} $SysInfId != ""', r'Push "$WINDIR\INF\WKNWPA.INF"', "Call ${prefix}FolderKind", "Pop $0",
                    "${If} $0 != 0", r'StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"',
                    "Call ${prefix}FileIdentity", "Call ${prefix}DoorInfCheck", "${If} $IdValue == $SysInfId",
                    "${AndIf} $InfDoor == 1",
                    r'!insertmacro DeleteWpaFile "${prefix}" "$WINDIR\INF\WKNWPA.INF"',
                    "; gone only when its absence is read (FolderKind 0)", r'Push "$WINDIR\INF\WKNWPA.INF"',
                    "Call ${prefix}FolderKind", "Pop $0", "StrCmp $0 0 0 keep",
                    "Call ${prefix}DropDriverIndex", '${ElseIf} $IdValue == ""', "${OrIf} $IdValue == $SysInfId",
                    "Goto keep", "${Else}",
                    r'DetailPrint "$WINDIR\INF\WKNWPA.INF is not the copy this supplicant placed; it is kept."',
                    "${EndIf}", "${Else}", "; gone already (a retry after its deletion): the index still dropped",
                    "Call ${prefix}DropDriverIndex", "${EndIf}", "${EndIf}") or \
            cl.find('${If} $SysInfId != ""') > cl.find("RemoveService") or \
            not has(cl, '${If} $SysInfId != ""', r'Push "$WINDIR\INF\WKNWPA.INF"', "Call ${prefix}FolderKind", "Pop $2",
                    "${If} $2 != 0", r'StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"',
                    "Call ${prefix}FileIdentity", "Call ${prefix}DoorInfCheck", "${If} $IdValue == $SysInfId",
                    "${AndIf} $InfDoor == 1", r'!insertmacro LeftFile "$WINDIR\INF\WKNWPA.INF"',
                    '${ElseIf} $IdValue == ""', "${OrIf} $IdValue == $SysInfId",
                    '''!insertmacro LeftAdd "$WINDIR\\INF\\WKNWPA.INF (could not be told from another's: inspect it)"''',
                    "${EndIf}", "${EndIf}", "${ElseIf} $InInstaller != 1") or \
            not has(cl, "${ElseIf} $InInstaller != 1", "; a record whose SystemInfId is there but could not be read",
                    'StrCpy $VsKey "${ARP}"', 'StrCpy $VsName "SystemInfId"',
                    "Call ${prefix}ValueState", "${If} $VsState != 2", r'Push "$WINDIR\INF\WKNWPA.INF"',
                    "Call ${prefix}FolderKind", "Pop $2", "${If} $2 != 0",
                    '''!insertmacro LeftAdd "$WINDIR\\INF\\WKNWPA.INF (could not be told from another's: inspect it)"''') or \
            sec.find("Call PlaceSystemInf") < sec.find('File /oname=WKNWPA.INF "../ndis/wknwpa.inf"') or \
            len(re.findall(r'^[ \t]*(?:!insertmacro[ \t]+DeleteWpaFile[ \t]+"\$\{prefix\}"[ \t]+|Delete(?:[ \t]+/REBOOTOK)?[ \t]+)"?' +
                           re.escape(sys_inf) + r'(?:["\s]|$)', w, re.I | re.M)) != 1 or \
            re.search(r'DeleteFile[AW]?\([^\r\n]*' + re.escape(sys_inf), w, re.I) or \
            len(re.findall(r'CopyFile[AW]?\([^\r\n]*' + re.escape(sys_inf), w, re.I)) != 1 or \
            re.search(r'^[ \t]*SetOutPath[ \t]+"?\$WINDIR\\INF', w, re.I | re.M) or \
            re.search(r'^[ \t]*(?:File|CopyFiles|Rename)\b[^\r\n]*\$WINDIR\\INF', w, re.I | re.M):
        fail("wpasetup.nsi: the 98 door INF in the system's INF folder is not placed and taken back as its own")
    # Every deletion's result read: a file that stays is queued for the next
    # restart by MoveFileExA on NT, its answer read, and told, or the removal
    # stops for a retry; the shortcut, the saved networks' key and the 9x
    # startup value read too; the record deleted last, its failure told; on
    # a hard failure, the record shown for a retry while its uninstaller is
    # there and not queued, else the entry cleared; what was queued told
    # either way.
    df = nsi_block(w, "Function ${prefix}DelFile", "FunctionEnd")
    dm = nsi_block(w, "!macro DeleteWpaFile prefix path", "!macroend")
    dm = re.sub(r"^ *StrCpy \$CleanupReason .*\r?\n", "", dm, flags=re.M)
    if not has(df, "StrCpy $DelState 0", 'Delete "$DelPath"', 'IfFileExists "$DelPath" 0 del_done', "StrCpy $DelState 2",
               "StrCmp $KitMaintenance 1 del_done") or \
            not has(df, "${IfNot} ${IsNT}", "Goto del_done", "${EndIf}",
               "System::Call 'kernel32::MoveFileExA(t \"$DelPath\", i 0, i 4) i .r0'", "StrCmp $0 0 del_done",
               "StrCpy $DelState 1", "StrCpy $Pending 1", 'StrCpy $QList "$QList|$DelPath"', "del_done:") or \
            not has(dm, 'StrCpy $DelPath "${path}"', "Call ${prefix}DelFile", "StrCmp $DelState 2 keep") or \
            "/REBOOTOK" in cl or \
            not has(cl, '!insertmacro DeleteWpaFile "${prefix}" "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"',
                    'RMDir "$SMPROGRAMS\\RDC WinWDM"', '${If} $1 != ""',
                    "Goto keep", "${EndIf}",
                    '!insertmacro DeleteWpaProgram "${prefix}" WKWPA.EXE',
                    '!insertmacro DeleteWpaProgram "${prefix}" WKWPASVC.EXE',
                    '${If} $Prog == "$WINDIR\\WKWPASVC"',
                    '!insertmacro DeleteWpaProgram "${prefix}" HOSTCTL.EXE', "${EndIf}") or \
            not has(cl, 'StrCpy $VsKey "${RUN}"', 'StrCpy $VsName "WINWDM WPA"', "Call ${prefix}ValueState",
                    "${If} $VsState == 0", "ClearErrors", 'DeleteRegValue HKLM "${RUN}" "WINWDM WPA"', "IfErrors keep",
                    "${ElseIf} $VsState != 2", "Goto keep", "${EndIf}") or \
            not -1 < cl.find("    stopped:") < cl.find('DeleteRegValue HKLM "${RUN}" "WINWDM WPA"') or \
            'ReadRegStr $0 HKLM "${RUN}"' in cl or 'ReadRegStr $0 HKLM "${ARP}" "InfPlaced"' in cl or \
            not has(cl, """System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${SAVED}", i 0, i 1, *i .r1) i .r0'""",
                    "${If} $0 == 0", "System::Call 'advapi32::RegCloseKey(i r1)'", "ClearErrors",
                    'DeleteRegKey HKLM "${SAVED}"', "IfErrors keep", "${ElseIf} $0 != 2", "Goto keep", "${EndIf}") or \
            not has(cl, "; the record goes last, once nothing is left to retry", "ClearErrors", 'DeleteRegKey HKLM "${ARP}"',
                    "${If} ${Errors}") or \
            not has(cl, "StrCpy $1 0", '!insertmacro DropArpValue "${prefix}" DisplayName', '!insertmacro DropArpValue "${prefix}" UninstallString',
                    "${If} $1 == 1", "MessageBox") or \
            cl.count('!insertmacro DropArpValue "${prefix}" DisplayName') != 2 or \
            not has(cl, "could not be.\" /SD IDOK", "${EndIf}", "${EndIf}",
                    "Call ${prefix}FlushWpaRegistry9x", "${If} $0 != 0",
                    "; Draft wording for the maintainers.",
                    'MessageBox MB_OK|MB_ICONEXCLAMATION "WPA supplicant removal completed. Setup could not confirm that Windows stored the registry changes." /SD IDOK',
                    "${EndIf}", "${If} $Pending == 1", "MessageBox MB_OK|MB_ICONINFORMATION \\",
                    '"Restart Windows to finish removing the WPA supplicant from $INSTDIR." /SD IDOK',
                    "${EndIf}", 'StrCpy $Started ""', "StrCpy $CleanOk 1", "Return") or \
            cl.count('DeleteRegKey HKLM "${ARP}"') != 1 or \
            cl.find('DeleteRegKey HKLM "${ARP}"') < cl.find("RemoveFolder") or \
            cl.find('DeleteRegKey HKLM "${ARP}"') < cl.find("UNINST.EXE") or \
            not has(cl, "keep:", 'Push "WPA supplicant removal refused: $CleanupReason"',
                    "Call ${prefix}WpaSetupLog", 'StrCpy $Started ""', "; what was queued is told even so", "${If} $Pending == 1",
                    "MessageBox") or \
            not has(cl, "StrCmp $MarkBad 1 keep_manual", "StrCmp $RecordBad 1 keep_manual", "${If} $InInstaller == 1",
                    "${AndIf} $LayoutOk != 1", "Goto keep_manual", "${EndIf}") or \
            not has(cl, 'StrCpy $0 ""', "${If} $SvcOwned == 1", '!insertmacro LeftAdd "the service WKWPASVC"', "${EndIf}",
                    '!insertmacro LeftFile "$Prog\\WKWPA.EXE"', '!insertmacro LeftFile "$Prog\\WKWPASVC.EXE"',
                    '${If} $Prog == "$WINDIR\\WKWPASVC"', '!insertmacro LeftFile "$Prog\\HOSTCTL.EXE"', "${EndIf}",
                    '${If} $DoorSource == "WKNWPA64.SYS"', '!insertmacro LeftFile "$Prog\\WKNWPA64.SYS"',
                    "${Else}", '!insertmacro LeftFile "$Prog\\WKNWPAP.SYS"',
                    "${EndIf}", '!insertmacro LeftFile "$Prog\\WKNWPA.VXD"') or \
            not has(cl, '!insertmacro LeftFile "$Unin\\UNINST.EXE"',
                    '!insertmacro LeftFile "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"', "SetShellVarContext current",
                    '!insertmacro LeftFile "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"', "SetShellVarContext all",
                    "${If} $RetryKept == 1",
                    "${OrIf} $RetryKept == 2", '!insertmacro LeftFile "$Retry"', "${EndIf}") or \
            not has(cl, "${If} $InfBackup == 1", "${AndIf} $Rollback != 1", '!insertmacro LeftFile "$Prog\\$InfName.BAK"',
                    "${EndIf}", "${If} $MadeWpa == 1", '!insertmacro LeftFolder "$INSTDIR\\WPA"', "${EndIf}",
                    "${If} $MadeNdis == 1", '!insertmacro LeftFolder "$INSTDIR\\NDIS"', "${EndIf}", "${If} $MadeRoot == 1",
                    '!insertmacro LeftFolder "$INSTDIR"', "${EndIf}", '${If} $0 != ""',
                    'MessageBox MB_OK|MB_ICONSTOP "Left:$0" /SD IDOK', "${EndIf}", "${If} $Rollback == 1",
                    "${AndIf} $InfBackup == 1", '${AndIf} ${FileExists} "$Prog\\$InfName.BAK"', "MessageBox") or \
            not has(cl, '"$Prog\\$InfName.BAK holds the original $InfName: copy it back over $Prog\\$InfName, then delete the copy." /SD IDOK') or \
            "WKWPASVC, if it is there" in cl or 'StrCpy $0 "$0 the service' in cl or \
            not has(nsi_block(w, "!macro LeftAdd text", "!macroend"), 'StrCpy $0 "$0 ${text};"', "StrLen $2 $0",
                    "${If} $2 > 600", 'MessageBox MB_OK|MB_ICONSTOP "Left:$0" /SD IDOK', 'StrCpy $0 ""', "${EndIf}") or \
            not has(nsi_block(w, "!macro LeftFile path", "!macroend"), 'Push "${path}"', "Call ${prefix}FolderKind", "Pop $2",
                    "${If} $2 == 1", '!insertmacro LeftAdd "${path} (a folder where a file was expected: inspect it)"',
                    "${ElseIf} $2 != 0", '!insertmacro LeftAdd "${path}"', "${EndIf}") or \
            not has(nsi_block(w, "!macro LeftFolder path", "!macroend"), 'Push "${path}"', "Call ${prefix}FolderKind", "Pop $2",
                    "${If} $2 == 1", '!insertmacro LeftAdd "the folder ${path}"', "${ElseIf} $2 != 0",
                    '!insertmacro LeftAdd "${path} (could not be read: inspect it)"', "${EndIf}") or \
            not has(cl, "StrCmp $RecordBad 1 keep_manual", "${If} $InInstaller == 1",
                    "${AndIf} $LayoutOk != 1", "Goto keep_manual", "${EndIf}", "${If} $RetryKept == 1", 'StrCpy $0 "$Retry"', "${Else}",
                    "StrCmp $UninState 0 0 keep_manual", 'StrCpy $0 "$Unin\\UNINST.EXE"', "${EndIf}",
                    'IfFileExists "$0" 0 keep_manual', "ClearErrors",
                    'WriteRegStr HKLM "${ARP}" "UninstallString" \'"$0"\'', "IfErrors keep_manual",
                    'WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"', "IfErrors keep_manual",
                    "Call ${prefix}FlushWpaRegistry9x", "${If} $0 == 0", "MessageBox") or \
            not has(cl, "Return", "keep_manual:", "StrCpy $1 0", '!insertmacro DropArpValue "${prefix}" DisplayName',
                    '!insertmacro DropArpValue "${prefix}" UninstallString', "${If} $1 == 1", "MessageBox") or \
            not has(nsi_block(w, "!macro DropArpValue prefix name", "!macroend"), 'StrCpy $VsKey "${ARP}"',
                    'StrCpy $VsName "${name}"', "Call ${prefix}ValueState", "${If} $VsState == 0", "ClearErrors",
                    'DeleteRegValue HKLM "${ARP}" "${name}"', "IfErrors 0 +2", "StrCpy $1 1", "${ElseIf} $VsState != 2",
                    "StrCpy $1 1", "${EndIf}") or \
            not has(nsi_block(w, "Function ${prefix}ValueState", "FunctionEnd"), "Push $1", "Push $2",
                    """System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "$VsKey", i 0, i 1, *i .r1) i .r2'""",
                    "StrCmp $2 0 0 vs_done",
                    """System::Call 'advapi32::RegQueryValueExA(i r1, t "$VsName", i 0, i 0, i 0, i 0) i .r2'""",
                    "System::Call 'advapi32::RegCloseKey(i r1)'", "vs_done:", "StrCpy $VsState $2", "Pop $2", "Pop $1"):
        fail("wpasetup.nsi: a removal's failures are not read, or its record is not kept for a retry")
    # A removal still queued for the restart blocks a new install.
    qh = nsi_commands(nsi_block(t["pending_renames"], "Function ${name}", "FunctionEnd"))
    wpa_paths = nsi_block(w, "!macro WpaQueuedPaths", "!macroend")
    qp = nsi_block(w, "!macro QueuedPrefix prefix", "!macroend")
    pending = nsi_block(ready, "Call QueuedHere", "folder_bad:")
    if not has(pending, "Call QueuedHere", "StrCmp $QueuedHit 1 0 not_queued", "MessageBox") or \
            not has(pending, '/SD IDOK', "Goto refuse", "not_queued:", "StrCmp $XpFamily 1 0 folder_ok") or \
            not has(qh, "StrCpy $QueuedHit 0", "${IfNot} ${IsNT}", "Goto q_done", "${EndIf}") or \
            not has(qh, """System::Call 'advapi32::RegQueryValueExW(i r1, w "PendingFileRenameOperations", i 0, *i .r3, i 0, *i .r4) i .r2'""",
                    "StrCmp $2 2 q_close", "StrCmp $2 0 0 q_unread_key",
                    "StrCmp $3 7 0 q_unread_key", "IntCmpU $4 1048576 0 0 q_unread_key") or \
            not has(qh, "IntOp $6 $4 + 2", "System::Alloc $6", "Pop $5", "StrCmp $5 0 q_unread_key",
                    """System::Call 'advapi32::RegQueryValueExW(i r1, w "PendingFileRenameOperations", i 0, *i .r3, i r5, *i r4 r4) i .r2'""",
                    "StrCmp $2 0 0 q_unread_free", "StrCmp $3 7 0 q_unread_free") or \
            not has(qh, "q_scan:", "IntCmpU $6 $4 q_free 0 q_free", "System::Call 'kernel32::lstrlenW(p r6) i .r3'",
                    "StrCmp $3 0 q_next", "IntOp $3 $3 * 2", "IntOp $2 $6 + $3",
                    "IntCmpU $2 $4 q_unread_free 0 q_unread_free") or \
            not has(qh, """System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, p r6, i -1, t .r7, i ${NSIS_MAX_STRLEN}, p 0, *i .r0) i .r2'""",
                    "StrCmp $2 0 q_next", "StrCmp $0 0 0 q_next",
                    'StrCpy $2 $7 1', 'StrCmp $2 "!" 0 +2', 'StrCpy $7 $7 "" 1',
                    "StrCpy $2 $7 4", 'StrCmp $2 "\\??\\" 0 +2', 'StrCpy $7 $7 "" 4',
                    "!insertmacro ${paths}", "q_next:", "IntOp $6 $6 + $3", "IntOp $6 $6 + 2",
                    "Goto q_scan", "q_hit:", "StrCpy $QueuedHit 1") or \
            not has(wpa_paths, r'!insertmacro QueuedPrefix "$Prog\"', r'!insertmacro QueuedPrefix "$Unin\"',
                    'StrCmp $7 "$Prog" q_hit', 'StrCmp $7 "$Unin" q_hit', "SetShellVarContext current",
                    r'StrCpy $2 "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"', "SetShellVarContext all",
                    "StrCmp $7 $2 q_hit", r'StrCmp $7 "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk" q_hit', r'StrCmp $7 "$WINDIR\WKWPAUN.EXE" q_hit',
                    "${If} $XpFamily == 1", 'StrCmp $7 "$INSTDIR" q_hit', "${EndIf}") or \
            not has(qp, 'StrLen $2 "${prefix}"', "StrCpy $2 $7 $2", 'StrCmp $2 "${prefix}" q_hit') or \
            not has(qh, "q_unread_free:", "StrCpy $QueuedHit ${unreadable}") or \
            not has(qh, "q_unread_key:", "StrCpy $QueuedHit ${unreadable}") or \
            not has(w, '!include "setup_pending_renames.nsh"',
                    "!insertmacro ScanPendingRenames QueuedHere 1 WpaQueuedPaths"):
        fail("wpasetup.nsi: a removal queued for the restart does not block a new install")
    # The service helper's own rollback read: 3 when a service it made is
    # still there, and Setup then removes it before any file goes.
    sv = t["wpasvc"]
    if not has(sv, "if (!ok && created && !DeleteService(service)) left = 1;") or \
            not has(sv, "return ok ? 0 : left ? 3 : exists ? 4 : 2;") or \
            not has(sv, "if (error == ERROR_SERVICE_EXISTS || error == ERROR_SERVICE_MARKED_FOR_DELETE) exists = 1;") or \
            not has(sec, "StrCpy $Registered 1", """ExecWait '"$Prog\\WKWPASVC.EXE" reg' $0""", "IfErrors failed",
                    "StrCmp $0 0 reg_done", "StrCmp $0 3 0 +2", "StrCpy $SvcOwned 1", "StrCmp $0 4 0 failed",
                    "StrCpy $Registered 0") or \
            not has(sec, "ClearErrors", 'WriteRegDWORD HKLM "${ARP}" "ServiceForeign" 1', "IfErrors 0 +2",
                    "StrCpy $RecordBad 1", "Goto failed", "reg_done:", "StrCpy $SvcOwned 1") or \
            not has(nsi_block(w, 'Section "Uninstall"', "SectionEnd"), "StrCpy $Registered 1", 'StrCpy $VsKey "${ARP}"',
                    'StrCpy $VsName "ServiceForeign"', "Call un.ValueState", "${If} $VsState == 0", "ClearErrors",
                    'ReadRegDWORD $0 HKLM "${ARP}" "ServiceForeign"', "IfErrors svc_record_unread", "StrCmp $0 1 0 +2",
                    "StrCpy $Registered 0", "${ElseIf} $VsState != 2", "svc_record_unread:",
                    'Push "WPA supplicant removal refused: Could not read ServiceForeign in the supplicant uninstall record."',
                    "Call un.WpaSetupLog", "MessageBox") or \
            not has(nsi_block(w, 'Section "Uninstall"', "SectionEnd"), "/SD IDOK", "SetErrorLevel 2", "Abort", "${EndIf}",
                    "Call un.Cleanup") or \
            not has(nsi_block(w, "  init_done:", "FunctionEnd"), "${If} ${IsNT}",
                    "System::Call 'advapi32::OpenSCManagerA(i 0, i 0, i 1) i .r1 ?e'", "Pop $2", "StrCmp $1 0 svc_unread",
                    """System::Call 'advapi32::OpenServiceA(i r1, t "WKWPASVC", i 4) i .r3 ?e'""", "Pop $2",
                    "System::Call 'advapi32::CloseServiceHandle(i r1)'", "StrCmp $3 0 0 svc_there",
                    "StrCmp $2 1060 svc_none svc_unread", "svc_there:", "System::Call 'advapi32::CloseServiceHandle(i r3)'",
                    "MessageBox") or \
            not has(nsi_block(w, "  init_done:", "FunctionEnd"), "/SD IDOK", "Goto refuse", "svc_unread:", "MessageBox") or \
            not has(nsi_block(w, "  init_done:", "FunctionEnd"), "/SD IDOK", "Goto refuse", "svc_none:"):
        fail("wpasetup.nsi: a service the helper made and left is not removed with the rest")
    # A record an earlier run left (its uninstaller gone) cleared before
    # this run writes or reads any of it.
    if not has(sec, """System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 1, *i .r1) i .r0'""",
               "${If} $0 == 0", "System::Call 'advapi32::RegCloseKey(i r1)'", "ClearErrors", 'DeleteRegKey HKLM "${ARP}"',
               "IfErrors stale", "${ElseIf} $0 != 2", "Goto stale", "${EndIf}") or \
            sec.find('DeleteRegKey HKLM "${ARP}"') > sec.find("StrCpy $Started 1") or \
            not has(sec, "stale:", "MessageBox") or \
            not has(sec, "Nothing was installed.\" /SD IDOK", "SetErrorLevel 2", "Abort", "failed:"):
        fail("wpasetup.nsi: an earlier run's record is read as this run's")
    if '"WdmKitWpa"' in w or \
            not has(w, 'StrCpy $VsKey "${ARP}"', 'StrCpy $VsName "UninstallString"', "Call ValueState",
                    "StrCmp $VsState 2 init_done", "StrCmp $VsState 0 0 arp_unread", "ClearErrors",
                    'ReadRegStr $2 HKLM "${ARP}" "UninstallString"', "IfErrors arp_unread",
                    'StrCmp $2 "" init_done in_use') or \
            not has(w, "arp_unread:", "MessageBox") or \
            not has(w, "Nothing was installed.\" /SD IDOK", "Goto refuse", "in_use:") or \
            not has(w, 'StrCpy $VsKey "${RUN}"', 'StrCpy $VsName "WINWDM WPA"', "Call ValueState",
                    "StrCmp $VsState 2 0 in_use"):
        fail("wpasetup.nsi: a record whose entry is gone blocks the install that would clear it")
    # The service removed by the service control manager itself: absent is
    # removed; present, only when its image, read whole as UTF-16 and one
    # quoted absolute path, is this install's program by file identity, or,
    # the file gone, by its exact path.
    rs = nsi_block(w, "Function ${prefix}RemoveService", "FunctionEnd")
    sf = nsi_block(w, "!macro SameField offset", "!macroend")
    if "unreg" in w or "QueryServiceConfigA" in w or \
            not has(cl, "${If} $Registered == 1", "Call ${prefix}RemoveService", "StrCmp $SvcOk 1 0 keep") or \
            "StrCpy $SvcOk 0" not in rs or not has(rs, "System::Call 'advapi32::OpenSCManagerA(i 0, i 0, i 1) i .r1'",
                    "StrCmp $1 0 svc_done") or \
            not has(rs, """System::Call 'advapi32::OpenServiceA(i r1, t "WKWPASVC", i 0x10025) i .r2 ?e'""", "Pop $3",
                    "StrCmp $2 0 0 svc_open", "StrCmp $3 1060 0 svc_manager", "StrCpy $SvcOk 1", "StrCpy $SvcOwned 0",
                    "Goto svc_manager",
                    "svc_open:") or \
            not has(rs, "System::Alloc 8192", "Pop $4", "StrCmp $4 0 svc_service",
                    "System::Call 'advapi32::QueryServiceConfigW(i r2, i r4, i 8192, *i .r5) i .r6'", "StrCmp $6 0 svc_free",
                    "System::Call '*$4(i, i, i, i .r5)'", "StrCmp $5 0 svc_free") or \
            not has(rs, "System::Call 'kernel32::lstrlenW(i r5) i .r6'", "IntCmp $6 6 0 svc_foreign",
                    "System::Call '*$5(&i2 .r3)'", "StrCmp $3 34 0 svc_foreign", "IntOp $7 $5 + 4",
                    "System::Call '*$7(&i2 .r3)'", "StrCmp $3 58 0 svc_foreign", "IntOp $7 $5 + 6",
                    "System::Call '*$7(&i2 .r3)'", "StrCmp $3 92 0 svc_foreign", "StrCpy $8 1", "IntOp $9 $6 - 1",
                    "svc_quotes:", "IntOp $7 $8 * 2", "IntOp $7 $7 + $5", "System::Call '*$7(&i2 .r3)'",
                    "IntCmp $8 $9 svc_last", "StrCmp $3 34 svc_foreign", "IntOp $8 $8 + 1", "Goto svc_quotes",
                    "svc_last:", "StrCmp $3 34 0 svc_foreign") or \
            not has(rs, "System::Call '*$7(&i2 0)'", "IntOp $7 $5 + 2") or \
            not has(rs, "Push $9", "Push $R1", "StrCpy $SvcOk 0") or not has(rs, "svc_done:", "Pop $R1", "Pop $9") or \
            not has(rs, "System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, i r7, i -1, t .R1, i ${NSIS_MAX_STRLEN}, i 0, *i 0 r3) i .r6'",
                    "StrCmp $6 0 svc_lossy", "StrCmp $3 0 svc_spelled", "svc_lossy:", 'StrCpy $R1 ""', "svc_spelled:") or \
            not has(rs, "System::Alloc 104", "Pop $9", "StrCmp $9 0 svc_free",
                    "System::Call 'kernel32::CreateFileW(i r7, i 0x80, i 7, i 0, i 3, i 0x02000000, i 0) i .r8 ?e'", "Pop $3",
                    "IntCmp $8 -1 0 svc_open_image svc_open_image", "StrCmp $3 2 svc_gone_file", "StrCmp $3 3 svc_gone_file",
                    "Goto svc_identity_unread", "svc_open_image:",
                    "System::Call 'kernel32::GetFileInformationByHandle(i r8, i r9) i .r6'",
                    "System::Call 'kernel32::CloseHandle(i r8)'", "StrCmp $6 0 svc_identity_unread",
                    """System::Call 'kernel32::CreateFileA(t "$Prog\\WKWPASVC.EXE", i 0x80, i 7, i 0, i 3, i 0x02000000, i 0) i .r8 ?e'""",
                    "Pop $3", "IntCmp $8 -1 0 svc_open_ours svc_open_ours") or \
            not has(rs, "StrCmp $3 2 svc_identity_bad", "StrCmp $3 3 svc_identity_bad", "Goto svc_identity_unread",
                    "svc_open_ours:", "IntOp $3 $9 + 52",
                    "System::Call 'kernel32::GetFileInformationByHandle(i r8, i r3) i .r6'",
                    "System::Call 'kernel32::CloseHandle(i r8)'", "StrCmp $6 0 svc_identity_unread",
                    "!insertmacro SameField 28", "!insertmacro SameField 44", "!insertmacro SameField 48",
                    "System::Free $9", "Goto svc_ours", "svc_gone_file:") or \
            not has(rs, "System::Free $9", 'StrCmp $R1 "" svc_foreign', 'StrCmp $R1 "$Prog\\WKWPASVC.EXE" svc_ours',
                    'StrCpy $VsKey "${ARP}"', 'StrCpy $VsName "ServiceImage"', "Call ${prefix}ValueState",
                    "StrCmp $VsState 2 svc_foreign", "StrCmp $VsState 0 0 svc_unread", "ClearErrors",
                    'ReadRegStr $8 HKLM "${ARP}" "ServiceImage"', "IfErrors svc_unread", 'StrCmp $8 "" svc_foreign',
                    "StrCmp $R1 $8 svc_ours svc_foreign", "svc_identity_bad:", "System::Free $9", "Goto svc_foreign",
                    "svc_identity_unread:", "System::Free $9", "svc_unread:", "MessageBox") or \
            not has(rs, "/SD IDOK", "Goto svc_free", "svc_ours:") or \
            not has(rs, '${If} $R1 != ""', "ClearErrors", 'WriteRegStr HKLM "${ARP}" "ServiceImage" "$R1"',
                    "${If} ${Errors}", "DetailPrint") or \
            not has(sf, "IntOp $3 $9 + ${offset}", "System::Call '*$3(i .r6)'", "IntOp $3 $3 + 52",
                    "System::Call '*$3(i .r8)'", "StrCmp $6 $8 0 svc_identity_bad") or \
            not has(rs, "System::Call 'advapi32::QueryServiceStatus(i r2, i r4) i .r6'", "StrCmp $6 0 svc_free",
                    "System::Call '*$4(i .r6, i .r5)'", "StrCmp $5 1 svc_delete") or \
            not has(rs, "System::Call 'advapi32::ControlService(i r2, i 1, i r4) i .r6'", "StrCpy $3 0", "svc_wait:") or \
            not has(rs, "svc_wait:", "System::Call 'advapi32::QueryServiceStatus(i r2, i r4) i .r6'", "StrCmp $6 0 svc_free",
                    "System::Call '*$4(i .r6, i .r5)'", "StrCmp $5 1 svc_delete", "IntOp $3 $3 + 1") or \
            rs.count("StrCmp $5 1 svc_delete") != 2 or \
            not has(rs, "IntOp $3 $3 + 1", "IntCmp $3 220 svc_free", "Sleep 100", "Goto svc_wait", "svc_delete:") or \
            not has(rs, "System::Call 'advapi32::DeleteService(i r2) i .r6 ?e'", "Pop $3", "StrCmp $6 0 0 svc_gone",
                    "StrCmp $3 1072 0 svc_free", "StrCpy $Pending 1", "svc_gone:", "StrCpy $SvcOk 1", "StrCpy $SvcOwned 0",
                    "Goto svc_free") or \
            not has(rs, "svc_ours:", "StrCpy $SvcOwned 1") or \
            not has(rs, "svc_foreign:", "MessageBox") or not has(rs, "/SD IDOK", "StrCpy $SvcOk 1", "StrCpy $SvcOwned 0",
                    "svc_free:") or not has(rs, "StrCpy $SvcOwned 0", "svc_free:") or \
            not has(rs, "svc_free:", "System::Free $4", "svc_service:",
                    "System::Call 'advapi32::CloseServiceHandle(i r2)'", "svc_manager:",
                    "System::Call 'advapi32::CloseServiceHandle(i r1)'", "svc_done:"):
        fail("wpasetup.nsi: the service is not removed by its own record, or one not this install's is")
    # Cleanup returns its status and never aborts, so that the holds are let
    # go after the rollback and the uninstaller fails on its answer
    us = nsi_block(w, 'Section "Uninstall"', "SectionEnd")
    of = nsi_block(w, "Function .onInstFailed", "FunctionEnd")
    if "Abort" in cl or not has(cl, "StrCpy $Started \"\"", "StrCpy $CleanOk 1", "Return") or \
            not has(us, "Call un.Cleanup", "StrCmp $CleanOk 1 +3", "SetErrorLevel 2", "Abort") or \
            not has(of, "StrCmp $Started 1 0 failed_holds", "StrCpy $Rollback 1", "ClearErrors",
                    'WriteRegDWORD HKLM "${ARP}" "Rollback" 1', "IfErrors 0 +2", "StrCpy $MarkBad 1",
                    "Call Cleanup", "failed_holds:",
                    "Call CloseHolds", "StrCmp $Rollback 1 0 +2", "Call RemoveMadeFolders"):
        fail("wpasetup.nsi: the removal aborts inside its cleanup, or its status is not acted on")
NDIS51_K_READ = 'ReadRegDWORD $Ndis51KPlaced HKLM "${ARP}" "Ndis51K"'
NDIS51_K_GATE = '${If} $Ndis51KPlaced == 1'
NDIS51_JOURNAL_VALUES = ("Ndis51Pending", "Ndis51PendingOp", "Ndis51PendingLevel",
                        "Ndis51PendingPhase", "Ndis51PendingCopy", "Ndis51PendingCopyId",
                        "Ndis51PendingPrior")
NDIS51_PENDING_READ = 'ReadRegStr $3 HKLM "${ARP}" "Ndis51Pending"'

NDIS51_MUTEX = r"""System::Call 'kernel32::CreateMutexA(i 0, i 0, t "Global\WINWDM-NDIS51-Removal") i .r9'"""
NDIS51_9X_LOCK = r"""System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-NDIS51-Transaction") i .r6'"""
NDIS51_UNINSTALL = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1"""
NDIS51_INUSE = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 inuse'"""
NDIS51_SCAN = r"""ExecWait '"$PLUGINSDIR\HOSTCTL.EXE" ndis51 transact scan' $1"""
NDIS51_SCAN_FILE = r'File /oname=$PLUGINSDIR\HOSTCTL.EXE "../build/HOSTCTL.EXE"'
NDIS51_HOST_ABSENT = r'${IfNot} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"'
MISSING_HOSTCTL = ("The kit was kept because HOSTCTL.EXE is missing and Setup could not confirm that "
                   "the NDIS 5.1 recovery and ownership records are absent. "
                   "Restore HOSTCTL.EXE from this kit, then run the uninstaller again.")
REMOVAL_BLOCKED = ("NDIS was kept. A miniport is still adopted, the services could not be "
                   "read, or the NDIS 5.1 safety check failed.")
REMOVAL_UNSUPPORTED = "NDIS was kept. The NDIS 5.1 removal scan is not supported on this system."
RECOVERY_INSTRUCTIONS = ("Run HOSTCTL ndis51 transact recover. If that still reports that the "
                         "change could not be completed, leave the adapter disabled until the "
                         "service is repaired (see the NDIS notes), then ")
SETUP_RECOVERY = ("Setup could not finish the NDIS 5.1 change for $4. The kit was kept. " +
                  RECOVERY_INSTRUCTIONS + "run Setup again.")
UNINSTALL_RECOVERY = ("The uninstaller could not finish the NDIS 5.1 change for $5. The kit was kept. " +
                      RECOVERY_INSTRUCTIONS + "remove the kit again.")
REMOVAL_BUSY = ("Another NDIS 5.1 adoption or release is in progress. "
                "Run Setup again when it has finished.")
REMOVAL_RECOVERY = ("Setup could not finish an interrupted NDIS 5.1 change for $5, "
                    "so NDIS was kept. " + RECOVERY_INSTRUCTIONS + "run Setup again.")


def check_desktop_arp(t, fail):
    setup = re.search(r'^!define ARP "([^"]+)"\s*$', t["nsi"], re.M)
    prefix = re.search(r'^#define HC_ARP "([^"]+)"\s*$', t["registry"], re.M)
    product = re.search(r'^#define HC_DESKTOP_PRODUCT "([^"]+)"\s*$', t["registry"], re.M)
    path = re.search(r'^#define HC_DESKTOP_ARP HC_ARP HC_DESKTOP_PRODUCT\s*$', t["registry"], re.M)
    if (not (setup and prefix and product and path) or
            prefix.group(1).replace("\\\\", "\\") + product.group(1) != setup.group(1)):
        fail("HOSTCTL and DESKTOP Setup must use the same uninstall record")


def check_installers(t, fail):
    for fault in system_usbd_source(t["nsi"]):
        fail("desktop.nsi: " + fault)
    m = re.search(r"ndisFiles\[\]=\{([^}]*)\}", t["install"])
    wizard = {x.strip().strip('"').upper() for x in m.group(1).split(",")} if m else set()
    if wizard != NT_FOLDER:
        fail("install.c: the NDIS folder's files are %s, not %s" % (sorted(wizard), sorted(NT_FOLDER)))
    if '#define NDIS_HOST "WKNDIS.SYS"' not in t["install"]:
        fail("install.c: the host is not WKNDIS.SYS")
    staged = set(re.findall(r'\("([A-Z0-9]+\.(?:SYS|INF))",', t["gui"]))
    if staged != NT_FOLDER | {"WKNDIS.SYS", "WKNDIS6.SYS", "RDCCNG.SYS"}:
        fail("build_gui.py: stages %s" % sorted(staged))
    if '("WKNDIS6.SYS",out/"WKNDIS6.SYS")' not in t["gui"]:
        fail("build_gui.py: WKNDIS6.SYS does not come from the ndis6 build")
    released = set(re.findall(r'"(WKNDIS[A-Z0-9]*\.SYS|RDCCNG\.SYS|OEMSETUP\.INF)"',
                              '\n'.join(line for line in t["release"].splitlines()
                                         if 'Path("NT3") /' in line)))
    if released != staged:
        fail("release.py: NT3 NDIS payload differs from build_gui.py")
    section = nsi_block(t["nsi"], 'Section /o "NDIS layer', "SectionEnd")
    cleanup = nsi_block(t["nsi"], "Function NdisCleanup", "FunctionEnd")
    uninstall_all = nsi_block(t["nsi"], 'Section "Uninstall"', "SectionEnd")
    uninstall = uninstall_all
    w2k = nsi_block(section, "File /oname=WKN51.TMP", "${ElseIf}")
    nt = nsi_block(section, "!insertmacro PlaceNdisFile OEMSETUP.INF", "${Else}")
    w2k_stems = ("WKN51", "WKN51U", "WKN51K")
    if packed(w2k) != {stem + ".TMP" for stem in w2k_stems}:
        fail("desktop.nsi: packs %s on Windows 2000" % sorted(packed(w2k)))
    if packed(nt) != NT_FOLDER | {"WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on NT" % sorted(packed(nt)))
    # The inner gate places the time stub on retail only. The host files
    # that follow it in the outer branch are shared with OSR2.
    w95 = nsi_block(section, '\r\n  ${Else}\r\n    ${If} $LevelSystem == "WIN95"', "\r\n  ${EndIf}")
    time_stub = nsi_block(t["nsi"], "Function PlaceNdis95Time", "FunctionEnd")
    if not has(w95, '${If} $LevelSystem == "WIN95"', "Call PlaceNdis95Time",
               "IfErrors ndis_failed", "${EndIf}") or packed(time_stub) != {"RDCN95.SYS"}:
        fail("desktop.nsi: must place RDCN95.SYS on Windows 95 retail only")
    w95_payload = packed(w95)
    if w95_payload != {"WKNDIS95.INF", "WKNDIS95.SYS", "WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on both Windows 95 variants" % sorted(w95_payload))
    w2k_guard = nsi_block(section, '${If} ${IsWin2000}', '${ElseIf} ${IsNT}').split("MessageBox", 1)[0]
    # The refusal itself: the last test before the message (v1.2's leftover
    # WKN51K.SYS is handled above it, below).
    w2k_refuse = w2k_guard[w2k_guard.rfind(r'${If} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"'):]
    for stem in w2k_stems:
        dest = r'"$SYSDIR\drivers\%s.SYS"' % stem
        if 'FileExists} ' + dest not in w2k_refuse:
            fail("desktop.nsi: Setup must refuse a pre-existing %s.SYS" % stem)
        if (r'Rename "$INSTDIR\NDIS\%s.TMP" ' % stem) + dest not in w2k:
            fail("desktop.nsi: the Windows 2000 stub %s.SYS is not moved to System32\\Drivers" % stem)
    # Both installation paths let HOSTCTL settle any outstanding transaction.
    if not has(section, '${If} $InstalledNdis == 1', '${If} ${IsWin2000}',
               'Call PlaceSystemUsbd', 'Call ConfigureNdis51Service', 'IfErrors 0 +2', 'Call MaintenanceFailed',
               '${EndIf}', 'StrCmp $LevelSystem "WIN98SE" ndis51_vxd',
               'StrCmp $LevelSystem "WINME" ndis51_vxd', 'StrCmp $LevelSystem "WIN95" ndis95_maintain',
               'StrCmp $LevelSystem "WIN95R2" ndis95_maintain', 'Goto ndis_installed'):
        fail("desktop.nsi: maintenance skips NDIS 5.1 service configuration")
    fresh = re.sub(r"^ *;[^\n]*\n", "", section, flags=re.M)
    if not has(fresh, 'SetOverwrite lastused', 'SetOutPath "$INSTDIR"',
               'IfErrors ndis_failed', '${If} ${IsWin2000}',
               'WriteRegDWORD HKLM "${ARP}" "Ndis51" 1', 'IfErrors ndis_failed',
               'WriteRegDWORD HKLM "${ARP}" "Ndis51K" 1', 'IfErrors ndis_failed',
               'Call ConfigureNdis51Service', 'IfErrors ndis_failed'):
        fail("desktop.nsi: fresh install skips NDIS 5.1 service configuration")
    if "ndis51 version" in t["nsi"]:
        fail("desktop.nsi: Setup must leave per-adapter overrides to HOSTCTL")
    if not has(t["nsi"], r'!define N51REPORTKEY "System\CurrentControlSet\Control\WdmKit"') or \
            "N51LEGACYREPORTKEY" in t["nsi"]:
        fail("desktop.nsi: the machine report must be available from SYSTEM at boot")
    reader = nsi_commands(nsi_block(t["nsi"], "Function ReadMaintenance", "FunctionEnd"))
    report = '!insertmacro ReadNdis51Report "${N51REPORTKEY}" "Ndis51ReportVersion"'
    if not has(reader, 'Call FindNdis51ReportAdapter', 'StrCmp $2 2 n51_service_done',
               'StrCmp $2 0 0 n51_service_invalid') or \
            not 0 <= reader.find('n51_service_done:') < reader.find(report) or \
            not has(reader, report, 'StrCmp $2 13 n51_report_invalid',
                    'StrCmp $2 234 n51_report_invalid ; ERROR_MORE_DATA', '${If} $2 == 0',
                    '${AndIf} $0 != 0', '${AndIf} $0 != 1', 'Goto n51_report_invalid', '${EndIf}',
                    '${If} $2 == 2', '${AndIf} $Ndis51ReportAdapter != ""',
                    '!insertmacro ReadNdis51Report "$Ndis51ReportAdapter" "WkNdis51ReportVersion"',
                    '${EndIf}', 'StrCmp $2 2 n51_report_done', 'StrCmp $2 0 0 refuse'):
        fail("desktop.nsi: maintenance must validate the recorded adapter and read its level only when the machine value is absent")
    writer = nsi_commands(nsi_block(t["nsi"], "Function SaveNdis51Report", "FunctionEnd"))
    # On Windows 2000 HOSTCTL sets the level and deletes the recorded adapter's
    # override under the transaction lock; Setup writes both only on 98 Second
    # Edition and Me, the delete under the Win9x NDIS 5.1 transaction mutex.
    # The mutex is held from before the decision to after the delete; a level
    # left as found is read again under it.
    if not has(writer, '${If} $Ndis51ReportReady != 1', '${OrIf} $NativeNdis != "5.0"', "Return", '${EndIf}',
               'StrCmp $LevelSystem "WIN2000" saved', NDIS51_9X_LOCK, "StrCmp $6 0 busy",
               "System::Call 'kernel32::WaitForSingleObject(i r6, i 60000) i .r7'",
               "StrCmp $7 0 locked", "StrCmp $7 128 locked", "System::Call 'kernel32::CloseHandle(i r6)'",
               "Goto busy", "locked:", "StrCpy $1 0", "StrCmp $NdisValue 0x501 0 +2", "StrCpy $1 1",
               "${If} $NdisExplicit != 1", "${AndIf} $NdisLevel == $CurrentNdis",
               '!insertmacro ReadNdis51Report "${N51REPORTKEY}" "Ndis51ReportVersion"', "${If} $2 == 2",
               "Call FindNdis51ReportAdapter", "${If} $2 == 0",
               '!insertmacro ReadNdis51Report "$Ndis51ReportAdapter" "WkNdis51ReportVersion"', "${EndIf}",
               "${EndIf}", "${If} $2 == 0", "${If} $0 == 0", "${OrIf} $0 == 1", "StrCpy $1 $0", "${Else}",
               "StrCpy $2 13 ; ERROR_INVALID_DATA", "${EndIf}", "${EndIf}", "StrCmp $2 0 reread_done",
               "StrCmp $2 2 reread_done", "System::Call 'kernel32::ReleaseMutex(i r6)'",
               "System::Call 'kernel32::CloseHandle(i r6)'", "Goto reread_failed", "reread_done:",
               "${EndIf}", 'StrCpy $2 "write"', "ClearErrors",
               'WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" $1', "IfErrors unlock",
               "Call FindNdis51ReportAdapter", "StrCmp $2 0 0 unlock",
               '!insertmacro DeleteKitValue "$Ndis51ReportAdapter" "WkNdis51ReportVersion" unlock',
               "StrCmp $2 0 0 unlock", "SetRebootFlag true", "unlock:",
               "System::Call 'kernel32::ReleaseMutex(i r6)'", "System::Call 'kernel32::CloseHandle(i r6)'",
               'StrCmp $2 "write" write_failed', "StrCmp $2 0 saved", "StrCmp $2 2 saved override_failed") or \
            writer.count("Ndis51ReportVersion\" $1") != 1 or writer.count('"WkNdis51ReportVersion"') != 2 or \
            t["nsi"].count('WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion"') != 1 or \
            t["nsi"].count(NDIS51_9X_LOCK) != 2:
        fail("desktop.nsi: Setup must save the level and clear the recorded adapter's override on 98 SE and Me "
             "only, the clear under the NDIS 5.1 transaction mutex, checking both")
    result = nsi_block(t["nsi"], 'Section "-Native add-on result"', "SectionEnd")
    # The NDIS 6.20 layer (record 0117) is placed first, its failure rolling
    # the run back before the report is armed.
    # With 5.0 or 5.1 saved in maintenance, the NDIS 6.20 layer goes after
    # the levels (record 0117), before the report.
    if not has(section, 'ndis_installed:', '${If} $Maintenance == 1', 'Call Ndis620Apply') or not has(
            section, 'Call MaintenanceFailed', '${EndIf}', '${EndIf}', 'StrCpy $Ndis51ReportReady 1',
            'StrCpy $NativeAddonInstalled 1') or not has(
            section, 'Call SaveMaintenanceLevels', 'StrCpy $NdisStarted ""',
            'StrCpy $Ndis620Started ""') or not has(
            section, 'Call Ndis620Finish', 'ndis_repair_saved:', '${EndIf}', '${EndIf}') or not has(
            result, 'Call SaveMaintenanceLevels', '!ifdef WITH_NDIS', 'StrCpy $NdisStarted ""', 'StrCpy $Ndis620Started ""',
            '${If} ${SectionIsSelected} ${SecNdis}',
            'Call Ndis620Finish', '${EndIf}', '!endif', '${Else}', 'Call FinishNativeAddon',
            '${EndIf}', '!ifdef WITH_NDIS', 'Call SaveNdis51Report'):
        fail("desktop.nsi: save the report only after the NDIS install and add-on result")
    clear = nsi_block(t["nsi"], "!macro ClearNdis51Report", "!macroend")
    if not has(clear, '!insertmacro DeleteKitValue "${N51REPORTKEY}" "Ndis51ReportVersion" ${failure}',
               "; Spares other values: the key is removed only when empty.",
               'DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"'):
        fail("desktop.nsi: removal must clear the machine report without removing other settings")
    remove = nsi_block(t["nsi"], "Function RemoveInstalledNdis", "FunctionEnd")
    if not has(remove, '${If} $NativeNdis == "5.0"', '!insertmacro ClearNdis51Report failed') or not has(
            remove, 'Call NdisCleanup', 'StrCmp $Ndis51VxdWritten "" +2', 'Call MaintenanceFailed'):
        fail("desktop.nsi: maintenance removal must clear the owned machine report")
    if not has(uninstall_all, 'ndis51_vxd_kept:', '${If} $Ndis51Installed == 1', '${OrIf} $Ndis51VxdWritten == 1',
               '${If} $LevelSystem == "WIN2000"', '${OrIf} $LevelSystem == "WIN98SE"',
               '${OrIf} $LevelSystem == "WINME"', '!insertmacro ClearNdis51Report ndis51_registry_keep',
               '${EndIf}', '${EndIf}', 'Goto ndis51_registry_done') or \
            not 0 <= uninstall_all.find('ndis51_registry_done:') < uninstall_all.find(ARP_DELETE):
        fail("desktop.nsi: uninstall must clear the report after checking ownership")
    check_ndis51_uninstall(t["nsi"], uninstall_all, fail)
    # Setup asks HOSTCTL to remove the exact v1.2 leftover. Setup must
    # verify absence after exit 0 and refuse any remaining collision.
    oldstub = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 oldstub' $0"""
    oldstub_path = r'"$SYSDIR\drivers\WKN51K.SYS"'
    guard = nsi_commands(w2k_guard)
    if not has(guard, '${If} ${FileExists} ' + oldstub_path,
               r'${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"',
               r'${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"', 'ClearErrors', oldstub,
               'IfErrors 0 +2', 'StrCpy $0 3', '${If} $0 == 0',
               "System::Call 'kernel32::GetFileAttributesA(t %s) i .r1 ?e'" % oldstub_path,
               'Pop $2', 'StrCmp $1 -1 0 ndis51_oldstub_kept', 'StrCmp $2 2 0 ndis51_oldstub_kept') or \
            not has(guard, '${ElseIf} $0 == 4', 'ndis51_oldstub_kept:') or \
            not has(guard, 'Goto ndis51_stub_collision', '${ElseIf} $0 == 1') or \
            re.search(r'^Delete(?: /REBOOTOK)?\s+"\$SYSDIR\\drivers\\WKN51K\.SYS"', nsi_commands(section), re.M | re.I):
        fail("desktop.nsi: only HOSTCTL may delete the verified v1.2 stub, and Setup must confirm exit 0 left no file")
    collision = nsi_block(nsi_commands(section), 'ndis51_stub_collision:', 'File /oname=WKN51.TMP')
    if not has(collision, 'SetErrorLevel 2', 'StrCpy $SetupComponentFailed 1', 'Goto ndis_done'):
        fail("desktop.nsi: a stub collision must stop Setup with exit 2")
    for key in ("nsi", "levels"):
        # Setup's one use of the transaction mutex: the 98 SE and Me override
        # delete in SaveNdis51Report (checked above).
        script = t[key].replace(NDIS51_9X_LOCK, "", 2) if key == "nsi" else t[key]
        if re.search(r"(?im)^\s*ExecWait\b[^\r\n]*\bndis51\s+(?:devices|adopt|release|version)\b",
                     script):
            fail(FILES[key] + ": runs an individual NDIS 5.1 transaction step")
        if re.search(r"(?i)WINWDM_NDIS51_TRANSACTION|WINWDM-NDIS51-Transaction|"
                     r"\b(?:Ndis51Lock|Ndis51Unlock|Ndis51Mutex|RetryNdis51Enable|"
                     r"ConfigureNdis51ServiceLocked)\b", script):
            fail(FILES[key] + ": still owns the NDIS 5.1 transaction")
        if re.search(r'(?im)^\s*WriteRegStr\b[^\r\n]*"Ndis51(?:Pending\w*|Service)"', script):
            fail(FILES[key] + ": writes HOSTCTL's NDIS 5.1 journal or service record")

    configure = nsi_block(t["nsi"], "Function ConfigureNdis51Service\r\n", "FunctionEnd")
    # Every successful level transaction (exit 0 or 3) asks for a restart, as
    # a loaded stub reads the level and the override only when it loads;
    # Setup reads no override outside the lock.
    if not has(nsi_commands(configure), "done:", "SetRebootFlag true", "ClearErrors") or \
            "WkNdis51ReportVersion" in configure:
        fail("desktop.nsi: Setup must ask for a restart after every successful NDIS 5.1 level transaction")
    transact = r"""(?im)^[ \t]*ExecWait '"(?:\$INSTDIR\\HOST|\$PLUGINSDIR)\\HOSTCTL\.EXE" ndis51 transact """
    if (len(re.findall(transact, configure)) != 1 or
            not all(f'StrCpy $1 "{verb}"' in configure for verb in ("recover", "adopt")) or
            not has(configure, 'StrCmp $0 0 done', 'StrCmp $0 3 usbd_missing', 'StrCmp $0 4 recovery', 'StrCmp $0 5 refused',
                    'StrCmp $0 6 busy', 'Goto failed')):
        fail("desktop.nsi: Setup does not configure NDIS 5.1 through one transact call")
    usbd = nsi_block(configure, "usbd_missing:\r\n", "recovery:")
    if (not has(configure, 'StrCmp $0 0 done', 'StrCmp $0 3 usbd_missing', 'StrCmp $0 4 recovery') or
            "USBD.SYS is not in System32" not in usbd or not usbd.rstrip().endswith("Goto done")):
        fail("desktop.nsi: transact adopt exit 3 (USBD.SYS missing) must skip the adoption and let Setup finish")
    # No adapter level and no version call; the machine-wide level goes to
    # HOSTCTL as "level 0|1", set under the transaction lock.
    if (re.search(r'StrCpy \$\d " [01]"', configure) or '"version"' in configure or
            not has(configure, 'StrCpy $3 " level 0"', 'StrCmp $NdisValue 0x501 0 +2', 'StrCpy $3 " level 1"') or
            "transact $1$2$3'" not in configure):
        fail("desktop.nsi: Setup gives transact no adapter level, only the machine-wide one")
    recovery = nsi_block(configure, "recovery:\r\n", "refused:")
    if (SETUP_RECOVERY not in recovery or 'Goto keep' not in recovery or
            not has(configure, '${If} $4 == ""', 'StrCpy $4 "the network adapter"', '${EndIf}') or
            not has(configure, 'keep:', 'StrCpy $Ndis51Kept "1"', 'SetErrorLevel 2',
                    'failed:', 'SetErrors')):
        fail("desktop.nsi: Setup does not keep the kit on outstanding recovery")
    refused = nsi_block(configure, "refused:\r\n", "busy:")
    if not all(token in refused for token in (
            'ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"',
            'Setup already recorded $0', 'Goto keep')):
        fail("desktop.nsi: Setup does not report an adoption refusal")

    remove = nsi_block(t["nsi"], "Function CheckNdisRemoval\r\n", "FunctionEnd")
    removal_2000 = nsi_block(remove, '${ElseIf} ${IsWin2000}', '\r\n  ${Else}')
    state = nsi_block(t["nsi"], "!macro Ndis51CheckState prefix", "!macroend")
    query = nsi_block(t["nsi"], "!macro Ndis51QueryEmpty value", "!macroend")
    if (not all(f'!insertmacro Ndis51QueryEmpty "{value}"\r\n' in state
                for value in ("Ndis51Service", *NDIS51_JOURNAL_VALUES, "Ndis51", "Ndis51K")) or
            "RegOpenKeyExA" not in state or "StrCpy $2 1" not in state or
            not has(state, "i .r3'", "StrCmp $3 2 empty", "StrCmp $3 3 empty",
                    "StrCmp $3 0 0 done") or
            not has(state, "StrCpy $2 0", "close:", "System::Call 'advapi32::RegCloseKey(i r1)'",
                    "Return", "empty:", "StrCpy $2 0") or
            query.split() != (
                "!macro Ndis51QueryEmpty value "
                """System::Call 'advapi32::RegQueryValueExA(i r1, t "${value}", i 0, i 0, i 0, i 0) i .r3' """
                "StrCmp $3 2 0 close").split()):
        fail("desktop.nsi: missing HOSTCTL requires all nine NDIS 5.1 records to be absent")
    missing_message = f'MessageBox MB_OK|MB_ICONSTOP "{MISSING_HOSTCTL}" /SD IDOK'
    for block, call, done in ((removal_2000, "Call Ndis51CheckState", "done"),
                              (uninstall_all, "Call un.Ndis51CheckState", "ndis51_uninstall_done")):
        missing = nsi_block(block, NDIS51_HOST_ABSENT, "${EndIf}")
        if [line.strip() for line in missing.splitlines() if line.strip()] != [
                NDIS51_HOST_ABSENT, call, f"StrCmp $2 0 {done}", missing_message, "SetErrorLevel 2", "Abort"]:
            fail(f"desktop.nsi: {call} must report the missing helper and abort with exit 2")
    if (len(re.findall(transact, remove)) != 1 or NDIS51_INUSE in remove or
            not has(removal_2000, '${ElseIf} ${IsWin2000}', NDIS51_MUTEX,
                    'StrCpy $Ndis51RemovalMutex $9', 'StrCmp $Ndis51RemovalMutex 0 scan_blocked',
                    'ReadRegStr $0 HKLM "${ARP}" "Ndis51Pending"',
                    NDIS51_HOST_ABSENT, 'Call Ndis51CheckState',
                    'StrCmp $2 0 done', missing_message, 'SetErrorLevel 2', 'Abort', '${EndIf}',
                    'StrCpy $6 $0', '${If} $6 == ""', 'StrCpy $6 "(all services)"',
                    '${EndIf}', '; Maintenance has not extracted the new helper into the kit directory.',
                    'ClearErrors', 'InitPluginsDir', 'IfErrors scan_blocked',
                    'SetOverwrite try', NDIS51_SCAN_FILE, 'SetOverwrite lastused', 'IfErrors scan_blocked',
                    '!insertmacro Ndis51Log "$6" "transact scan" "starting"',
                    'ClearErrors', NDIS51_SCAN, '!insertmacro Ndis51Result "$6" "transact scan" $1',
                    'StrCmp $1 0 done', 'StrCmp $1 6 removal_busy', 'StrCmp $1 4 removal_recovery',
                    'StrCmp $1 2 scan_unsupported', 'StrCmp $1 7 scan_blocked', 'Goto scan_blocked')):
        fail("desktop.nsi: removing NDIS must create its removal mutex before scanning with the staged kit helper")
    for label, end, message in (
            ("removal_busy:", "removal_recovery:", REMOVAL_BUSY),
            ("removal_recovery:", "scan_unsupported:", REMOVAL_RECOVERY),
            ("scan_unsupported:", "scan_blocked:", REMOVAL_UNSUPPORTED),
            ("scan_blocked:", "\r\n  ${ElseIf}", REMOVAL_BLOCKED),
            ("\r\n  blocked:", "\r\n  done:",
             "Remove the WINWDM network adapter in Network Setup, or release any adopted miniport, before removing NDIS.")):
        branch = nsi_block(remove, label, end)
        if message not in branch or not re.search(r"SetErrorLevel 2\s+Abort\s*$", branch):
            fail("desktop.nsi: %s must report the error and abort with exit 2" % label.strip())
    if not has(removal_2000, 'removal_recovery:', 'StrCpy $5 $6',
               '${If} $6 == "(all services)"', 'StrCpy $5 "the NDIS 5.1 miniport"',
               '${EndIf}', f'MessageBox MB_OK|MB_ICONSTOP "{REMOVAL_RECOVERY}" /SD IDOK'):
        fail("desktop.nsi: component recovery must name the pending service or the miniport")
    deselect = nsi_block(t["nsi"], "Function RemoveDeselectedComponents", "FunctionEnd")
    if not re.search(r"Call CheckNdisRemoval\b.*\bCall RemoveInstalledNdis\b", deselect, re.S):
        fail("desktop.nsi: component removal must pass the scan before deleting the stubs")
    if (t["nsi"].count("$Ndis51RemovalMutex") != 4 or
            re.search(r"(?im)^[ \t]*System::Call[^\r\n]*CloseHandle[^\r\n]*\br9\b", t["nsi"])):
        fail("desktop.nsi: Setup and uninstall must retain the removal mutex until exit")

    scan9x = nsi_commands(nsi_block(t["nsi"], "!macro CheckNdis9xRemoval prefix", "!macroend"))
    markers = ("WkNdis51Image", "WkNdis51Companion", "WkNdis51Cleanup", "WkNdis51Intent",
               "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
               "WkNdis6Image", "WkNdis6Companion", "WkNdis6Cleanup",
               "WkNdis6Intent", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs")
    marker = nsi_block(t["nsi"], "!macro RefuseNdis9xMarker name", "!macroend")
    binding = nsi_block(t["nsi"], "!macro RefuseNdis6Binding prefix name", "!macroend")
    if not has(remove, '${Else}', 'Call CheckNdis9xRemoval', '${EndIf}') or \
            not has(scan9x, NDIS51_9X_LOCK, 'StrCmp $6 0 blocked',
                    'StrCpy $Ndis9xRefusal "another HOSTCTL adoption or release held the NDIS transaction mutex for 60 seconds, or the wait for it failed"',
                    "System::Call 'kernel32::WaitForSingleObject(i r6, i 60000) i .r7'",
                    'StrCmp $7 0 locked', 'StrCmp $7 128 locked blocked', 'locked:',
                    'StrCpy $Ndis9xRemovalMutex $6') or \
            not has(scan9x, 'StrCmp $0 259 close_done', 'StrCmp $0 0 0 close_blocked') or \
            not has(scan9x, 'StrCmp $0 2 done', 'StrCmp $0 0 0 blocked') or \
            not has(scan9x, 'StrCmp $0 0 0 close_blocked',
                    *(f'!insertmacro RefuseNdis9xMarker "{name}"' for name in markers),
                    '!insertmacro RefuseNdis6Binding "${prefix}" "NTMPDriver"',
                    '!insertmacro RefuseNdis6Binding "${prefix}" "DeviceVxDs"') or \
            not has(marker, """System::Call 'advapi32::RegQueryValueExA(i r4, t "${name}", i 0, i 0, i 0, i 0) i .r0'""",
                    'StrCmp $0 2 0 close_adapter'):
        fail("desktop.nsi: the 9x scan must hold the HOSTCTL mutex and refuse a present or unreadable adoption")
    if not has(nsi_commands(binding),
               """System::Call 'advapi32::RegQueryValueExA(i r4, t "${name}", i 0, i 0, t .r7, *i ${NSIS_MAX_STRLEN}) i .r0'""",
               '${If} $0 != 2', '${AndIf} $0 != 234', 'StrCmp $0 0 0 close_adapter',
               '${${prefix}WordFind} "$7" "," "-1" $7',
               'StrCpy $0 $7 1', '${While} $0 == " "', 'StrCpy $7 $7 "" 1', 'StrCpy $0 $7 1', '${EndWhile}',
               'StrCpy $0 $7 1 -1', '${While} $0 == " "', 'StrCpy $7 $7 -1', 'StrCpy $0 $7 1 -1', '${EndWhile}',
               '${${prefix}GetFileName} "$7" $7',
               'StrCpy $Ndis9xRefusal "the value ${name} of Net instance $3 names the route B stub $7"',
               'StrCmp $7 "WK6R$3.SYS" close_adapter',
               'StrCmp $7 "WKN6R.SYS" close_adapter', 'StrCmp $7 "WK51$3.SYS" close_adapter',
               'StrCmp $7 "WKN51R.SYS" close_adapter', '${EndIf}'):
        fail("desktop.nsi: the 9x binding scan must refuse routed leaves and read errors other than 2 or 234")
    if not has(scan9x, 'StrCpy $Ndis9xRemovalMutex $6',
               r'StrCpy $Ndis9xRefusal "HKLM\Software\WINWDM\Ndis6Pending could not be read, or holds a subkey"',
               r"""System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "Software\WINWDM\Ndis6Pending", i 0, i 1, *i .r1) i .r0'""",
               'StrCmp $0 2 pending51', 'StrCmp $0 0 0 blocked',
               "System::Call 'advapi32::RegQueryInfoKeyA(i r1, i 0, i 0, i 0, *i .r2, i 0, i 0, *i .r4, i 0, i 0, i 0, i 0) i .r0'",
               "System::Call 'advapi32::RegCloseKey(i r1)'",
               'StrCmp $0 0 0 blocked', 'StrCmp $2 0 0 blocked', 'StrCmp $4 0 0 pending', 'pending51:',
               r"""System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "Software\WINWDM\Ndis51Pending", i 0, i 1, *i .r1) i .r0'""",
               'StrCmp $0 2 net_class', 'StrCmp $0 0 0 blocked',
               "System::Call 'advapi32::RegQueryInfoKeyA(i r1, i 0, i 0, i 0, *i .r2, i 0, i 0, *i .r4, i 0, i 0, i 0, i 0) i .r0'",
               "System::Call 'advapi32::RegCloseKey(i r1)'",
               'StrCmp $0 0 0 blocked', 'StrCmp $2 0 0 blocked', 'StrCmp $4 0 0 pending_ndis51', 'net_class:',
               'StrCpy $Ndis9xRefusal "the Net class key could not be read"',
               """System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${NETCLASS}", i 0, i 0x20019, *i .r1) i .r0'""") or \
            not has(scan9x, 'pending:', r'EnumRegValue $3 HKLM "Software\WINWDM\Ndis6Pending" 0',
                    r'StrCpy $Ndis9xRefusal "Net instance $3 has a pending removal under HKLM\Software\WINWDM\Ndis6Pending"',
                    'Goto blocked', 'pending_ndis51:',
                    r'EnumRegValue $3 HKLM "Software\WINWDM\Ndis51Pending" 0',
                    r'StrCpy $Ndis9xRefusal "Net instance $3 has a pending removal under HKLM\Software\WINWDM\Ndis51Pending"',
                    'Goto blocked', 'close_blocked:'):
        fail("desktop.nsi: 9x removal must check for pending removals under the HOSTCTL mutex")
    # The uninstaller first runs the restart's finisher again for each value.
    settle = nsi_commands(nsi_block(t["nsi"], "Function un.SettleNdisPendingKey", "FunctionEnd"))
    settle_both = nsi_commands(nsi_block(t["nsi"], "Function un.SettleNdis6Pending", "FunctionEnd"))
    if not has(scan9x, 'StrCmp $Ndis9xRemovalMutex "" 0 done', '!if "${prefix}" == "un."',
               'Call un.SettleNdis6Pending', '!endif', 'StrCpy $3 ""') or \
            not has(settle_both, 'Push "Software\\WINWDM\\Ndis6Pending"', 'Call un.SettleNdisPendingKey',
                    'Push "Software\\WINWDM\\Ndis51Pending"', 'Call un.SettleNdisPendingKey') or \
            not has(settle, 'Pop $6', 'IfFileExists "$SYSDIR\\WKN51\\HOSTCTL.EXE" 0 settle_done') or \
            not has(settle, 'EnumRegValue $3 HKLM $6 $2') or \
            not has(settle, 'StrLen $0 $3', 'StrCmp $0 4 settle_run', 'StrCpy $0 "not run, not a Net number"', 'Goto settle_skip', 'settle_run:', 'StrCpy $0 "not run"', 'ClearErrors',
                    """ExecWait '"$SYSDIR\\WKN51\\HOSTCTL.EXE" ndis6 settle-removed $3' $0""",
                    'IfErrors settle_skip', 'StrCmp $0 0 settle_next'):
        fail("desktop.nsi: the uninstaller must settle pending route B removals before its scan")
    if not re.search(r'blocked:\nStrCmp \$3 "" 0 \+2\nStrCpy \$3 "\(unknown\)"\n'
                     r'Push "Setup could not confirm that NDIS removal is safe: \$Ndis9xRefusal"\n'
                     r'Call \$\{prefix\}AppendSetupLog\n'
                     r'MessageBox [^\n]*\$Ndis9xRefusal[^\n]*Net instance \$3[^\n]*HOSTCTL ndis6 release, '
                     r'or remove the adapter in Device Manager\.[^\n]*HOSTCTL ndis6 settle-removed \$3'
                     r'[^\n]*\nSetErrorLevel 2\nAbort\b', scan9x):
        fail("desktop.nsi: the 9x refusal must name the unknown instance and offer Device Manager")
    if not has(deselect, '${IfNot} ${SectionIsSelected} ${SecWdm120}',
               '${OrIf} $InstalledWdm120 == 3', 'Call CheckNdis9xRemoval',
               '${EndIf}', '${EndIf}', '${EndIf}', '!ifdef WITH_NDIS'):
        fail("desktop.nsi: removing the 98 SE or Me WDM supplement must pass the adoption scan")

    release = nsi_block(uninstall_all, "    " + NDIS51_MUTEX, "!endif")
    if not has(uninstall_all,
               '${EndIf}', '${If} ${AtLeastWin2000}',
               '${If} $Wdm600Machine != ""', '${AndIfNot} ${IsWin2000}', 'Call un.Ndis51CheckState',
               'StrCmp $2 0 ndis51_uninstall_done', '${EndIf}',
               '; Keep the removal mutex until the uninstaller exits.') or not has(
               uninstall_all, NDIS51_MUTEX, 'StrCpy $Ndis51RemovalMutex $9',
               'StrCmp $Ndis51RemovalMutex 0 ndis51_mutex_failed',
               'ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"', NDIS51_PENDING_READ):
        fail("desktop.nsi: uninstall must create the removal mutex before reading NDIS records on Windows 2000 or later")
    if not has(release, "ndis51_uninstall_done:", "${EndIf}"):
        fail("desktop.nsi: uninstall must keep the NDIS 5.1 transaction inside the Windows 2000 or later guard")
    if re.search(r'(?im)^\s*DeleteRegValue\b[^\r\n]*"Ndis51(?:Pending\w*|Service)"', uninstall_all):
        fail("desktop.nsi: uninstaller deletes a journal or service value outside RemoveKitRecords")
    if (len(re.findall(transact, uninstall_all)) != 1 or NDIS51_INUSE in uninstall_all or
            "WkNdis51Image" in release or
            not has(release, NDIS51_HOST_ABSENT, 'Call un.Ndis51CheckState',
                    'StrCmp $2 0 ndis51_uninstall_done', missing_message, 'SetErrorLevel 2', 'Abort', '${EndIf}',
                    '${If} ${IsWin2000}') or
            not has(release, 'Delete "$4"', '${EndIf}', '${EndIf}',
                    '!insertmacro Ndis51Log "$6" "transact uninstall" "starting"',
                    'ClearErrors', NDIS51_UNINSTALL, '!insertmacro Ndis51Result "$6" "transact uninstall" $1',
                    'StrCmp $1 0 ndis51_uninstall_done', 'StrCmp $1 6 ndis51_busy',
                    'StrCmp $1 4 ndis51_recovery', 'StrCmp $1 7 ndis51_scan_keep',
                    'StrCmp $1 8 ndis51_native_late', 'StrCmp $1 9 ndis51_native_late_unread',
                    'Goto ndis51_keep')):
        fail("desktop.nsi: the uninstaller must handle one NDIS 5.1 uninstall transaction")
    for label, end, message in (
            ("ndis51_busy:", "ndis51_recovery:", "Another NDIS 5.1 adoption or release is in progress"),
            ("ndis51_recovery:", "ndis51_scan_keep:", UNINSTALL_RECOVERY),
            ("ndis51_scan_keep:", "ndis51_native_late:", "A miniport is still adopted through the NDIS 5.1 loader stubs"),
            ("ndis51_native_late:", "ndis51_native_late_unread:", "STOP c0000263"),
            ("ndis51_native_late_unread:", "ndis51_keep:", "could not be read"),
            ("ndis51_keep:", "ndis51_uninstall_done:", "could not be released, so the kit and its loader stubs were kept")):
        branch = nsi_block(release, label, end)
        if message not in branch or not re.search(r"SetErrorLevel 2\s+Abort\s*$", branch):
            fail("desktop.nsi: %s must report the error and abort with exit 2" % label)

    cleanup_entry = nsi_block(t["nsi"], "!macro RemoveKitRecords", "!macroend")
    for value in ("Ndis51Service", *NDIS51_JOURNAL_VALUES):
        if f'DeleteRegValue HKLM "${{ARP}}" "{value}"' not in cleanup_entry:
            fail("desktop.nsi: successful kit cleanup leaves " + value)
    cleanup_display = nsi_block(t["nsi"], "!macro RemoveKitDisplay", "!macroend")
    if ('!insertmacro RemoveKitDisplay' not in cleanup_entry or
            'DeleteRegValue HKLM "${ARP}" "UninstallString"' not in cleanup_display):
        fail("desktop.nsi: removing the kit does not clear its uninstall string")
    entry = re.search(r'(?m)^[ \t]*(?:!insertmacro RemoveKit(?:Records|Display)\b|'
                      r'DeleteRegKey(?: /ifempty)? HKLM "\$\{ARP\}"|'
                      r'DeleteRegValue HKLM "\$\{ARP\}" "UninstallString")', uninstall_all)
    done_at = uninstall_all.find("ndis51_uninstall_done:")
    if done_at < 0 or entry is None or done_at > entry.start():
        fail("desktop.nsi: the uninstall transaction must finish before the uninstall entry is deleted")
    if 'Rename "$INSTDIR\\NDIS\\WKNDIS.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"' not in nt:
        fail("desktop.nsi: the NT host is not moved to System32\\Drivers")
    if 'Rename "$INSTDIR\\NDIS\\WKNDIS.TMP" "$INSTDIR\\WKNDIS.SYS"' not in w95:
        fail("desktop.nsi: the Windows 95 host is not moved beside WINWDM.386")
    if re.search(r"Rename\s+/REBOOTOK", section):
        fail("desktop.nsi: a Rename with /REBOOTOK may replace a host")
    native = nsi_block(section, "ndis51_vxd:", "ndis_failed:")
    if packed(native) != {"WKN51.VXD", "WKN50F.SYS", "WKN51L.SYS", "WKN51M.SYS", "WKN51R.SYS", "HOSTCTL.EXE", "WKD*.SYS"}:
        fail("desktop.nsi: the native NDIS layer payload is incomplete")
    if not has(section, '${ElseIf} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"',
               "Goto ndis51_vxd"):
        fail("desktop.nsi: Second Edition and Me must select the native layer")
    win98 = nsi_block(section, '${ElseIf} $LevelSystem == "WIN98"', "${ElseIf} $LevelSystem !=")
    if not has(win98, "StrCmp", "$NdisValue", '"0x500"', "0", "ndis_unavailable",
               "StrCpy", "$0", "$NdisStates", "1",
               "StrCmp", "$0", '"O"', "ndis51_vxd", "ndis_unavailable"):
        fail("desktop.nsi: First Edition must use its reading gate")
    gate = nsi_block(native, "ndis51_vxd:", "ndis51_copy:")
    path = r'"$SYSDIR\WKN51\WKN51.VXD"'
    if not has(gate, "ClearErrors", "ReadRegDWORD", "$1", "HKLM", '"${ARP}"', '"Ndis51Vxd"',
               "IfErrors", "0", "+2", "StrCpy", "$1", "0"):
        fail("desktop.nsi: only a readable native ownership mark can allow repair")
    if not has(gate, "ClearErrors", "ReadRegStr", "$0", "HKLM", '"${N51VXD}"', '"StaticVxD"',
               "StrCmp", "$0", path, "ndis51_registered",
               "StrCmp", "$0", '""', "0", "ndis_unavailable", "IfErrors", "0", "ndis_unavailable"):
        fail("desktop.nsi: Setup must leave a foreign native registration alone")
    if not has(nsi_commands(gate), "StrCmp $InstalledNdis 1 ndis51_repair_failed",
               "StrCmp", "$1", "1", "ndis51_copy",
               "IfFileExists", r'"$SYSDIR\WKN51\."', "ndis_unavailable", "ClearErrors",
               "WriteRegDWORD", "HKLM", '"${ARP}"', '"Ndis51Vxd"', "1", "IfErrors", "ndis_unavailable",
               "StrCpy", "$Ndis51VxdWritten", '"1"'):
        fail("desktop.nsi: native repair requires ownership, and fresh copies require a new mark")
    if not has(native, "ndis51_registered:", "StrCmp $1 1 0 ndis_unavailable",
               'StrCmp $LevelSystem "WIN98" ndis51_vxd_ready', "Call RepairNdis6Template",
               "IfErrors ndis51_repair_failed", "Call PlaceNdis6NetDi",
               "IfErrors ndis51_repair_failed", "Call CreateNdis6Shortcuts",
               "IfErrors ndis51_repair_failed", "StrCmp $InstalledNdis 1 ndis_installed") or \
            not has(section, 'StrCmp $LevelSystem "WIN98SE" ndis51_vxd',
                    'StrCmp $LevelSystem "WINME" ndis51_vxd', 'StrCmp $LevelSystem "WIN95" ndis95_maintain',
                    'StrCmp $LevelSystem "WIN95R2" ndis95_maintain', 'Goto ndis_installed', '${EndIf}'):
        fail("desktop.nsi: already-owned SE/Me installations must check the routed template")
    repair = nsi_block(t["nsi"], "Function RepairNdis6Template", "FunctionEnd")
    stage = r'File "/oname=$PLUGINSDIR\N6RTPL.TMP" "../build/N51/WKN6R.SYS"'
    target = r'StrCpy $R8 "$SYSDIR\WKN51\WKN6R.SYS"'
    source = r'StrCpy $R9 "$PLUGINSDIR\N6RTPL.TMP"'
    staging = nsi_block(t["nsi"], "Function StageNdis6Template", "FunctionEnd")
    if not has(staging, 'ClearErrors', 'InitPluginsDir', 'IfErrors done', 'SetOverwrite on', stage, 'done:') or \
            not has(repair, 'Call StageNdis6Template', 'IfErrors failed') or \
            not has(repair, target, source, 'Call CheckNdis6TemplateFile', 'IfErrors failed', 'StrCpy $6 $5',
                    r'StrCpy $R8 "$SYSDIR\WKN51\HOSTCTL.EXE"', r'StrCpy $R9 "$PLUGINSDIR\N51CTL.TMP"',
                    'Call CheckNdis6TemplateFile', 'IfErrors failed') or \
            not has(repair, 'StrCmp $5 1 0 template', 'Call CopyNewNdis6File', 'IfErrors failed',
                    'template:', 'StrCmp $6 1 0 done', target, source, 'Call CopyNewNdis6File', 'IfErrors 0 done'):
        fail("desktop.nsi: repair must verify or restore WKN6R.SYS without replacing an existing file")
    publish = nsi_block(t["nsi"], "Function CopyNewNdis6File", "FunctionEnd")
    if not has(publish, 'Function CopyNewNdis6File', 'Delete "$R8.NEW"',
               """System::Call 'kernel32::CopyFileA(t R9, t "$R8.NEW", i 1) i .r0'""",
               'StrCmp $0 0 failed', 'Push $R8', 'StrCpy $R8 "$R8.NEW"', 'Call SameFiles',
               'Pop $R8', 'IfErrors failed',
               """System::Call 'kernel32::MoveFileA(t "$R8.NEW", t R8) i .r0'""",
               'StrCmp $0 0 failed', 'ClearErrors', 'Return', 'failed:', 'Delete "$R8.NEW"', 'SetErrors'):
        fail("desktop.nsi: verify the staged .NEW copy before publishing and remove it on failure")
    check = nsi_block(t["nsi"], "Function CheckNdis6TemplateFile", "FunctionEnd")
    if not has(check, 'StrCmp $0 -1 0 compare', 'StrCmp $1 2 absent', 'StrCmp $1 3 0 failed',
               'absent:', 'StrCpy $5 1', 'ClearErrors', 'Return', 'compare:', 'Call SameFiles', 'Return',
               'failed:', 'SetErrors'):
        fail("desktop.nsi: template check must allow absence and reject unreadable or different files")
    if "Goto ndis_installed" not in native:
        fail("desktop.nsi: the installed native provider must keep the kit registration")
    copies = nsi_block(native, "ndis51_copy:", "ndis51_registered:")
    if packed(copies) != packed(native) or packed(gate):
        fail("desktop.nsi: the ownership mark must precede all native copies")
    fe = nsi_block(copies, '${If} $LevelSystem == "WIN98"', "${Else}")
    se = nsi_block(copies, "${Else}", "${EndIf}")
    if packed(fe) != {"WKN50F.SYS"} or packed(se) != {
            "WKN51L.SYS", "WKN51M.SYS", "WKN51R.SYS", "HOSTCTL.EXE"}:
        fail("desktop.nsi: each edition must copy only its own NDIS library and tools")
    if not has(nsi_commands(copies), 'ndis51_copy:', 'StrCmp $LevelSystem "WIN98" ndis51_first_edition',
               'Call StageNdis6Template', 'IfErrors ndis_failed', target, source,
               'Push $1', 'Call CheckNdis6TemplateFile', 'Pop $1', 'IfErrors 0 ndis51_copy_files',
               'StrCmp $1 1 0 ndis51_repair_failed', 'Call CheckNdis9xRemoval',
               r'Delete "$SYSDIR\WKN51\WKN6R.SYS"',
               r'IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_repair_failed',
               'StrCpy $5 1', 'Goto ndis51_copy_files'):
        fail("desktop.nsi: a mismatched template requires an owned, unregistered folder and the 9x removal scan")
    if not has(nsi_commands(se), 'StrCmp $5 0 ndis51_copy_hostctl', 'Call CopyNewNdis6File',
               'IfErrors ndis_failed', 'ndis51_copy_hostctl:', 'Delete "$R9"', 'ClearErrors',
               'SetOverwrite on', 'File "../build/HOSTCTL.EXE"'):
        fail("desktop.nsi: SE/Me must publish a missing template through the checked .NEW copy")
    if not has(nsi_commands(se), 'SetOverwrite on', 'File "../build/HOSTCTL.EXE"', 'IfErrors ndis_failed'):
        fail("desktop.nsi: SE/Me copy must fail when it cannot install HOSTCTL for Route B")
    netdi = nsi_block(t["nsi"], "Function PlaceNdis6NetDi\r\n", "FunctionEnd")
    if "Call PlaceNdis6NetDi" in fe or not has(nsi_commands(se),
            'Call PlaceNdis6NetDi', 'IfErrors ndis_failed'):
        fail("desktop.nsi: only SE/Me may place the NetDi payload")
    for name, staged in (("WKN6ADPT.DLL", "N6ADPT.TMP"), ("WKN6A32.DLL", "N6A32.TMP")):
        line = f'File "/oname=$PLUGINSDIR\\{staged}" "../build/N51/{name}"'
        if not has(netdi, line, "IfErrors failed") or t["nsi"].count(f'../build/N51/{name}') != 1:
            fail("desktop.nsi: missing or misplaced NetDi staging payload " + name)
    place = nsi_block(t["nsi"], "Function PlaceNdis6NetDiFile", "FunctionEnd")
    if r'!insertmacro Ndis620ReadValue Str $R5 "${ARP}" "$R7" failed' not in place or not has(
               place, 'Call Ndis620Identity', 'StrCmp $R1 "" absent',
               'StrCmp $R1 $R5 done failed') or not has(place,
               """System::Call 'kernel32::MoveFileA(t R6, t R8) i .r0'""",
               'StrCmp $0 0 discard', 'StrCmp $R5 $R4 done', 'ClearErrors',
               r'WriteRegStr HKLM "${ARP}" "$R7" "$R4"'):
        fail("desktop.nsi: verify owned NetDi files and claim only a successful no-replace move")
    remove_netdi = nsi_block(t["nsi"], "!macro RemoveNdis6NetDi prefix failure", "!macroend")
    for destination, staged, record in (
            (r"$SYSDIR\WKN51\WKN6A32.DLL", "N6A32.TMP", "Ndis6A32"),
            (r"$SYSDIR\WKN51\WKN6ADPT.DLL", "N6ADPT.TMP", "Ndis6Adpt"),
            (r"$SYSDIR\WKN6ADPT.DLL", "N6ADPT.TMP", "Ndis6AdptSystem")):
        if (f'!insertmacro PlaceNdis6NetDiFile "{destination}" {staged} {record}' not in netdi or
                f'!insertmacro RemoveNdis6NetDiFile "${{prefix}}" "{destination}" {record} ${{failure}}'
                not in remove_netdi):
            fail("desktop.nsi: missing owned placement or removal for " + destination)
    remove_file = nsi_block(t["nsi"], "!macro RemoveNdis6NetDiFile", "!macroend")
    if not has(remove_file, r'!insertmacro Ndis620ReadValue Str $R5 "${ARP}" "${record}" ${failure}',
               '${If} $2 != 2', 'StrCmp $2 0 0 ${failure}') or not has(
               nsi_commands(remove_file), 'Call ${prefix}Ndis620Identity', 'StrCmp $R1 "?" ${failure}',
               '${If} $R1 == $R5', 'Delete "${path}"', 'Call ${prefix}Ndis620Absent'):
        fail("desktop.nsi: NetDi deletion must require the file's ownership record")
    if not has(copies, "SetOutPath", r'"$SYSDIR\WKN51"', "IfErrors", "ndis_failed"):
        fail("desktop.nsi: the native output folder error must stop setup")
    if not has(copies, 'File', '"../build/N51/detect/WKD*.SYS"', 'IfErrors', 'ndis_failed',
               "WriteRegStr", "HKLM", '"${N51VXD}"', '"StaticVxD"', path, "IfErrors", "ndis_failed"):
        fail("desktop.nsi: VxD activation must follow the checked payload copies")
    for name in sorted(packed(copies)):
        folder = "" if name == "HOSTCTL.EXE" else "N51/detect/" if name == "WKD*.SYS" else "N51/"
        if not has(copies, "File", '"../build/%s%s"' % (folder, name), "IfErrors", "ndis_failed"):
            fail("desktop.nsi: the native copy of %s must check its own error" % name)
    native_cleanup = nsi_block(cleanup, '${If} $Ndis51VxdWritten == "1"', "${EndIf}")
    if not has(native_cleanup, '!insertmacro Ndis51VxdOwned ndis51_clean_done ndis51_clean_failed',
               'Call CheckNdis9xRemoval', '!insertmacro UnregisterNdis51Vxd ndis51_clean_failed',
               '!insertmacro RemoveNdis6NetDi "" ndis51_clean_failed'):
        fail("desktop.nsi: rollback must check Route B records before removing owned NetDi files")
    owned = nsi_commands(nsi_block(t["nsi"], "!macro Ndis51VxdOwned foreign failure", "!macroend"))
    if owned != "\n".join((
            "!macro Ndis51VxdOwned foreign failure",
            '!insertmacro Ndis620ReadValue Str $0 "${N51VXD}" "StaticVxD" ${failure}',
            "${If} $2 != 2", "StrCmp $2 0 0 ${foreign}",
            r'StrCmp $0 "$SYSDIR\WKN51\WKN51.VXD" 0 ${foreign}', "${EndIf}")):
        fail("desktop.nsi: removal must keep a foreign or unreadable WKN51 registration "
             "and accept only the kit's or a missing one")
    unregister = nsi_commands(nsi_block(t["nsi"], "!macro UnregisterNdis51Vxd failure", "!macroend"))
    if unregister != "\n".join((
            "!macro UnregisterNdis51Vxd failure", "!insertmacro RemoveNdis51VxdValues ${failure}",
            'DeleteRegKey /ifempty HKLM "${N51VXD}"', "ClearErrors",
            '!insertmacro Ndis620ReadValue Str $0 "${N51VXD}" "StaticVxD" ${failure}',
            "StrCmp $2 2 0 ${failure}")):
        fail("desktop.nsi: the WKN51 registration must be read back as gone before its files go")
    if not has(native_cleanup, r'Delete "$SYSDIR\WKN51\WKN6R.SYS"',
               r'Delete "$SYSDIR\WKN51\HOSTCTL.EXE"', r'Delete "$SYSDIR\WKN51\WKD*.SYS"',
               r'RMDir "$SYSDIR\WKN51"',
               r'IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_clean_failed'):
        fail("desktop.nsi: rollback must attempt all native deletions before verifying template removal")
    if not has(native_cleanup, r'IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_clean_failed',
               "IfFileExists", r'"$SYSDIR\WKN51\."',
               "ndis51_clean_done", '!insertmacro DeleteKitValue "${ARP}" "Ndis51Vxd" ndis51_clean_failed'):
        fail("desktop.nsi: rollback must keep the ownership mark until the native folder is gone")
    native_remove = nsi_block(uninstall_all, '!ifdef WITH_NDIS\r\n  StrCpy $Ndis51VxdWritten ""',
                              "ndis51_vxd_kept:")
    if '!insertmacro RemoveNdis6NetDi "un." ndis6_dlls_kept' not in native_remove:
        fail("desktop.nsi: uninstall must remove owned NetDi files")
    if not has(nsi_commands(native_remove),
               '!insertmacro Ndis620ReadValue DWORD $0 "${ARP}" "Ndis51Vxd" ndis51_vxd_registry_keep',
               'StrCmp $2 0 0 ndis51_vxd_kept', 'StrCmp $0 1 0 ndis51_vxd_kept',
               '!insertmacro Ndis51VxdOwned ndis51_vxd_kept ndis51_vxd_registry_keep',
               '!insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep', 'StrCpy $Ndis51VxdWritten "1"',
               '!insertmacro RemoveNdis6NetDi "un." ndis6_dlls_kept'):
        fail("desktop.nsi: removal must accept an owned unregistered folder and leave foreign registrations alone")
    refusal = nsi_commands(nsi_block(uninstall_all, "  ndis51_vxd_registry_keep:", "  ndis51_registry_done:"))
    if not re.fullmatch(r'ndis51_vxd_registry_keep:\nMessageBox MB_OK\|MB_ICONSTOP "[^"]+" /SD IDOK\n'
                        r'SetErrors\nSetErrorLevel 2\nAbort', refusal):
        fail("desktop.nsi: a WKN51 registration that cannot be read or removed must keep the kit (exit 2)")
    # Design record 0031: a VxD still registered must never lose its file.
    for name, block, unregister in (
            ("uninstall", native_remove, "!insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep"),
            ("rollback", native_cleanup, "!insertmacro UnregisterNdis51Vxd ndis51_clean_failed")):
        commands = nsi_commands(block)
        first_delete = re.search(r"^(?:Delete|RMDir|!insertmacro RemoveNdis6NetDi(?:File)?)\b", commands, re.M)
        if (commands.count(unregister) != 1 or not first_delete
                or commands.find(unregister) > first_delete.start()
                or re.search(r"RemoveNdis51VxdValues|DeleteRegKey.*N51VXD|ReadRegStr.*StaticVxD", commands)):
            fail("desktop.nsi: %s must unregister WKN51 before deleting any of its files" % name)
    for name, block in (("uninstall", nsi_block(uninstall_all, '!ifdef WITH_NDIS\r\n  StrCpy $Ndis51VxdWritten ""',
                                                "ndis51_stubs_done:")),
                        ("rollback", cleanup)):
        for line in stale_register_reads(block):
            fail("desktop.nsi: %s: %s: %s" % (name, CLOBBER_FAULT, line))
    for name in ("WKN6R.SYS.NEW", "HOSTCTL.EXE.NEW"):
        if name not in deleted(native_cleanup) or name not in deleted(native_remove):
            fail("desktop.nsi: owned-folder cleanup must remove " + name)
    everything = packed(section)
    if not everything:
        fail("desktop.nsi: no NDIS section")
    for name in sorted(everything - deleted(uninstall)):
        fail("desktop.nsi: the uninstaller does not delete %s" % name)
    for name in sorted(everything - deleted(cleanup)):
        fail("desktop.nsi: NdisCleanup does not delete %s" % name)


def check_ndis620(t, fail):
    """Design record 0117: the NDIS 6.20 layer in both installers."""
    def has(text, *tokens):
        # Each token a whole line of the text, in this order.
        lines = [line.strip() for line in text.splitlines()]
        at = 0
        for token in tokens:
            if token not in lines[at:]:
                return False
            at = lines.index(token, at) + 1
        return True

    nsi, install = t["nsi"], t["install"]
    functions = nsi_block(nsi, "!macro Ndis620Functions prefix", "!macroend")
    where = nsi_block(functions, "Function ${prefix}Ndis620Path", "FunctionEnd")
    identity = nsi_block(functions, "Function ${prefix}Ndis620Identity", "FunctionEnd")
    shared = nsi_block(functions, "Function ${prefix}Ndis620IdentityShared", "FunctionEnd")
    held = nsi_block(functions, "Function ${prefix}Ndis620HeldId", "FunctionEnd")
    discard = nsi_block(functions, "Function ${prefix}Ndis620Discard", "FunctionEnd")
    discard_one = nsi_block(functions, "Function ${prefix}Ndis620DiscardOne", "FunctionEnd")
    settle = nsi_block(functions, "Function ${prefix}Ndis620Settle", "FunctionEnd")
    remove = nsi_block(functions, "Function ${prefix}Ndis620Remove", "FunctionEnd")
    apply = nsi_block(nsi, "Function Ndis620Apply", "FunctionEnd")
    undo = nsi_block(nsi, "Function Ndis620Undo", "FunctionEnd")
    finish = nsi_block(nsi, "Function Ndis620Finish", "FunctionEnd")
    cleanup = nsi_block(nsi, "Function NdisCleanup", "FunctionEnd")
    removal = nsi_block(nsi, "Function RemoveInstalledNdis", "FunctionEnd")
    section = nsi_block(nsi, 'Section /o "NDIS layer', "SectionEnd")
    result = nsi_block(nsi, 'Section "-Native add-on result"', "SectionEnd")
    failed = nsi_block(nsi, "Function .onInstFailed", "FunctionEnd")
    uninstall = nsi_block(nsi, 'Section "Uninstall"', "SectionEnd")
    take = nsi_block(functions, "Function ${prefix}Ndis620Take", "FunctionEnd")
    if not has(where, '${If} ${IsWinNT4}', 'StrCpy $Ndis620Folder "$SYSDIR\\drivers"',
               '${ElseIf} $LevelSystem == "WIN95"', '${OrIf} $LevelSystem == "WIN95R2"',
               'StrCpy $Ndis620Folder "$INSTDIR"', 'StrCpy $Ndis620File "$Ndis620Folder\\WKNDIS6.SYS"') \
            or "IsWin2000" in where:
        fail("desktop.nsi: the NDIS 6.20 layer goes only where route A loads it")
    if not has(identity, 'Push 1', 'Call ${prefix}Ndis620IdentityShared') or not has(
            shared, 'Exch $R2', "System::Call 'kernel32::CreateFile(t R0, i 0x80000000, i R2, p 0, i 3, i 0, p 0) p .R2 ?e'",
            'Push $R2', 'Call ${prefix}Ndis620HeldId', 'Pop $R1', "System::Call 'kernel32::CloseHandle(p R2)'",
            'Pop $R2') or not has(
            held, 'Exch $R2', "System::Call 'kernel32::SetLastError(i 0)'",
            "System::Call 'kernel32::GetFileSize(p R2, *i .R5) i .R3 ?e'", 'Pop $R4',
            '${If} $R3 == -1', '${AndIf} $R4 != 0', 'StrCpy $R4 "?"', '${ElseIf} $R5 != 0', '${OrIf} $R3 < 0',
            '${OrIf} $R3 > 8388608', 'StrCpy $R4 "LARGE"', 'Push $R2', 'Call ${prefix}KmdfSha256', 'Pop $R4',
            '${If} $R4 == ""', 'StrCpy $R4 "?"', 'StrCpy $R4 "$R3:$R4"', 'StrCpy $R2 $R4', 'Exch $R2'):
        fail("desktop.nsi: the NDIS 6.20 layer's identity is its size and SHA-256, read without sharing writes")
    stage_name = nsi_block(functions, "Function ${prefix}Ndis620StageName", "FunctionEnd")
    reader = nsi_block(nsi, "!macro Ndis620ReadValue kind var key name unreadable", "!macroend")
    if not has(stage_name, 'Exch $R1', 'StrCpy $R0 0', 'StrCmp $R7 $R1 0 name_done', 'StrCpy $R0 1', 'name_done:',
               'Pop $R1') or not has(
            reader, "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${key}\", i 0, i 1, *i .r3) i .r2'",
            '!insertmacro Ndis620Query${kind} "${name}"', '${If} $2 == 0', 'StrCpy ${var} $4',
            '${ElseIf} $2 != 2', 'Goto ${unreadable}') or "ReadReg" in reader or not has(
            settle, '!insertmacro Ndis620ReadValue DWORD $R5 "${ARP}" "Ndis620" settle_unsure',
            '!insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" settle_unsure',
            '!insertmacro Ndis620ReadValue Str $R7 "${ARP}" "Ndis620Stage" settle_unsure',
            '!insertmacro Ndis620ReadValue Str $R4 "${ARP}" "Ndis620Away" settle_unsure',
            'StrCmp $R5 3 settle_away', 'StrCmp $R5 4 settle_discard',
            'StrCmp $R7 "" settle_forget', 'Push "$INSTDIR\\NDIS\\WKNDIS6.NEW"', 'Call ${prefix}Ndis620StageName',
            'StrCmp $R0 1 0 settle_forget', 'Call ${prefix}Ndis620Identity',
            'StrCmp $R1 "?" settle_unsure', 'StrCmp $R1 $R6 0 settle_check',
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 4', 'IfErrors settle_unsure', 'settle_discard:',
            'Call ${prefix}Ndis620Discard', 'StrCmp $Ndis620State "" settle_done settle_unsure',
            'settle_away:', 'StrCpy $R7 $R4', 'Push "$Ndis620Folder\\WKNDIS6.OLD"', 'Call ${prefix}Ndis620StageName',
            'StrCmp $R1 "" settle_check', 'StrCmp $R1 $R6 settle_away_back settle_unsure',
            'Rename "$R7" "$Ndis620File"', 'IfErrors settle_unsure settle_check', 'settle_check:',
            'Call ${prefix}Ndis620Identity',
            'StrCmp $R1 "?" settle_unsure', 'StrCmp $R1 "" settle_forget',
            'StrCmp $R1 $R6 0 settle_forget',
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2', 'StrCpy $Ndis620State 2',
            'settle_forget:', '!insertmacro DeleteKitValue "${ARP}" "Ndis620" settle_unsure'):
        fail("desktop.nsi: the NDIS 6.20 record must be settled against the layer's identity, a staged copy deleted only in the kit's NDIS folder")
    if not has(discard, '!insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" discard_done',
               '!insertmacro Ndis620ReadValue Str $R7 "${ARP}" "Ndis620Stage" discard_done',
               'Call ${prefix}Ndis620DiscardOne', 'StrCmp $R0 1 0 discard_done',
               '!insertmacro DeleteKitValue "${ARP}" "Ndis620" discard_done',
               '!insertmacro DeleteKitValue "${ARP}" "Ndis620Away" discard_done') or not has(
            discard_one, 'Push "$INSTDIR\\NDIS\\WKNDIS6.NEW"', 'Call ${prefix}Ndis620StageName', 'StrCmp $R0 1 0 one_none',
            'Call ${prefix}Ndis620Identity', 'StrCmp $R1 "?" one_done', 'StrCmp $R1 "" one_none',
            'StrCpy $Ndis620TakeFile $R7', 'StrCpy $Ndis620TakeDir "$INSTDIR\\NDIS"', 'StrCpy $Ndis620TakeId $R1',
            'StrCpy $Ndis620TakeRecord 2', 'Call ${prefix}Ndis620Take') or "Ndis620File" in discard + discard_one:
        fail("desktop.nsi: a staged copy whose move was not made must be deleted under its record, never proving the layer's place")
    if not has(take, '${If} $Ndis620TakeRecord == 2', 'StrCpy $R7 $Ndis620TakeFile', 'Goto take_check',
               'StrCpy $R7 "$Ndis620TakeDir\\WKNDIS6.OLD"', 'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 0 take_unmade',
               '${If} $Ndis620TakeRecord == 1',
               '!insertmacro Ndis620ReadValue DWORD $R1 "${ARP}" "Ndis620" take_done', '${If} $R1 == 3',
               '!insertmacro Ndis620ReadValue Str $R1 "${ARP}" "Ndis620Away" take_done', 'StrCmp $R1 $R7 0 take_done',
               '!insertmacro Ndis620ReadValue Str $R1 "${ARP}" "Ndis620Id" take_done', 'StrCmpS $R1 $Ndis620TakeId 0 take_done',
               '${Else}',
               'WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"', 'IfErrors take_unrecorded',
               'WriteRegDWORD HKLM "${ARP}" "Ndis620" 3', 'IfErrors take_unrecorded', 'Rename "$Ndis620TakeFile" "$R7"',
               'take_check:', '${If} ${IsNT}',
               "System::Call 'kernel32::CreateFile(t R7, i 0x80010000, i 0, p 0, i 3, i 0, p 0) p .R0'",
               'Push $R0', 'Call ${prefix}Ndis620HeldId', 'Pop $2', '${If} $2 == "?"', '${ElseIf} $2 == $Ndis620TakeId',
               "System::Call 'ntdll::NtSetInformationFile(p R0, *l 0, *i 1, i 1, i 13) i .r2'",
               "System::Call 'kernel32::CloseHandle(p R0)'", 'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 take_gone',
               '${Else}', 'Push 0', 'Call ${prefix}Ndis620IdentityShared', '${ElseIf} $R1 != $Ndis620TakeId', 'Delete "$R7"',
               'Call ${prefix}Ndis620Absent', 'StrCmp $R1 1 take_gone',
               'StrCmp $Ndis620TakeRecord 2 take_done', 'Rename "$R7" "$Ndis620TakeFile"', 'take_placed:', 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2') \
            or "MoveFileExA" in take or "IfFileExists" in take or "GetTempFileName" in take or "KmdfSha256" in take \
            or 'Delete "$R7"\r\n  ClearErrors\r\n  Rename "$Ndis620TakeFile"' in take or not has(
            remove, 'Call ${prefix}Ndis620Settle', 'StrCmp $Ndis620State "" remove_done',
            'StrCmp $Ndis620State "?" remove_failed', 'StrCpy $Ndis620TakeId $Ndis620Recorded',
            'StrCpy $Ndis620TakeRecord 1', 'Call ${prefix}Ndis620Take', 'StrCmp $Ndis620Taken "gone" remove_forget',
            'StrCmp $Ndis620Taken "none" remove_forget', 'StrCmp $Ndis620Taken "kept" remove_failed',
            'remove_forget:',
            '!insertmacro DeleteKitValue "${ARP}" "Ndis620" remove_failed') or 'Delete "$Ndis620File"' in functions:
        fail("desktop.nsi: the NDIS 6.20 layer must be removed only as recorded, its record kept until it is deleted or queued")
    try:
        desktop_apply = nsi_variant(apply, "NDIS620_TRANSACTION_ONLY", False)
    except ValueError as e:
        fail("desktop.nsi: the NDIS 6.20 placement guard cannot be followed: %s" % e)
        desktop_apply = ""
    if len(re.findall(r'^\s*File\s', desktop_apply, re.M)) != 1 or "WKNDIS6.TMP" in nsi or "GetTempFileName" in apply or not has(
            desktop_apply, 'StrCmp $NdisValue 0x614 0 apply_done', 'Call Ndis620Settle', 'StrCmp $Ndis620State 2 apply_companion',
            'StrCmp $Ndis620State "?" apply_failed', 'StrCpy $R0 $Ndis620File',
            'Call Ndis620Absent', '${If} $R1 == 0', 'StrCmp $R1 1 0 apply_failed',
            'StrCpy $Ndis620Stage "$INSTDIR\\NDIS\\WKNDIS6.NEW"', 'Call Ndis620Absent', 'StrCmp $R1 1 0 apply_unstaged',
            'StrCpy $Ndis620Started 1',
            'StrCpy $Ndis620Id "${NDIS620_PAYLOAD_ID}"',
            'WriteRegStr HKLM "${ARP}" "Ndis620Id" "$Ndis620Id"', 'IfErrors apply_failed',
            'WriteRegStr HKLM "${ARP}" "Ndis620Stage" "$Ndis620Stage"', 'IfErrors apply_failed',
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 4', 'IfErrors apply_failed', 'StrCpy $R0 $Ndis620Stage',
            "System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .R1'",
            '${If} $R1 == -1', 'StrCpy $Ndis620Stage ""', 'Goto apply_failed',
            "System::Call 'kernel32::CloseHandle(p R1)'",
            'File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"', 'Call Ndis620Identity',
            'StrCmp $R1 $Ndis620Id 0 apply_failed',
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 1', 'IfErrors apply_failed',
            'Rename "$Ndis620Stage" "$Ndis620File"', 'IfErrors apply_failed', 'StrCpy $Ndis620Written 1',
            'Call Ndis620Identity', 'StrCmp $R1 $Ndis620Id 0 apply_failed',
            'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2', 'IfErrors apply_failed') or \
            not has(nsi, '!ifndef NDIS620_TRANSACTION_ONLY',
                    '!define /file NDIS620_PAYLOAD_ID "../build/WKNDIS6.ID"', '!endif'):
        fail("desktop.nsi: the NDIS 6.20 layer must be staged under a name of the run's, recorded as pending before the move and as placed after it is checked")
    if not has(undo, 'StrCmp $Ndis620Started 1 0 undo_done', '${If} $Ndis620Written == 1',
               'StrCpy $Ndis620TakeId $Ndis620Id', 'StrCpy $Ndis620TakeRecord 1', 'Call Ndis620Take',
               '!insertmacro DeleteKitValue "${ARP}" "Ndis620" undo_failed', 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 4',
               'IfErrors undo_unrecorded', 'Call Ndis620Discard', 'undo_unrecorded:', 'StrCpy $R7 $Ndis620Stage',
               'Call Ndis620DiscardOne', 'StrCmp $R0 1 0 undo_failed',
               '!insertmacro DeleteKitValue "${ARP}" "Ndis620" undo_failed') or 'Delete "$Ndis620File"' in undo or 'Delete "$Ndis620Stage"' in undo:
        fail("desktop.nsi: a failed run must take back only its own NDIS 6.20 layer, keeping the record while it stays")
    if not has(finish, 'StrCmp $NdisValue 0x614 finish_done', 'Call Ndis620Remove', '${If} ${Errors}',
               'Call MaintenanceFailed') or not has(
            result, 'Call SaveMaintenanceLevels', '${If} ${SectionIsSelected} ${SecNdis}', 'Call Ndis620Finish'):
        fail("desktop.nsi: with 5.0 or 5.1 the NDIS 6.20 layer must go only after the level is saved")
    if not has(section, 'ndis_installed:', 'Call Ndis620Apply', '${If} ${Errors}',
               'StrCmp $InstalledNdis 1 0 ndis_failed', 'Call MaintenanceFailed'):
        fail("desktop.nsi: a failed NDIS 6.20 placement must roll the NDIS run back")
    if 'Call Ndis620Undo' not in cleanup or not has(failed, 'Call NdisCleanup', 'Call Ndis620Undo'):
        fail("desktop.nsi: a failed run, and a failed save of the levels, must take back the NDIS 6.20 layer it placed")
    if not has(removal, 'Call Ndis620ResetLevel', 'IfErrors failed', 'Call Ndis620Remove', 'IfErrors failed'):
        fail("desktop.nsi: removing the NDIS component must take the layer with it and reset a 6.20 level")
    first = uninstall.find('Call un.Ndis620Remove')
    if first < 0 or first > uninstall.find('!insertmacro RemoveKitRecords') or not has(
            uninstall, 'Call un.Ndis620Remove', '${If} ${Errors}', 'SetErrorLevel 2', 'Abort') or re.search(
            r'Delete(?: /REBOOTOK)? "\$(?:SYSDIR\\drivers|INSTDIR)\\WKNDIS6', uninstall):
        fail("desktop.nsi: the uninstaller must remove only the recorded layer, before the kit's key goes")
    if not has(uninstall, '!insertmacro Ndis620ReadValue Str $0 "${ARP}" "NdisMaxLevelWritten" ndis_marker_unread') \
            or not has(uninstall, 'ReadINIStr $1 "$WINDIR\\SYSTEM.INI" "WINWDM" "NdisMaxLevel"') or not has(
            uninstall, '${If} $1 == 1', 'ClearErrors', 'DeleteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "NdisMaxLevel"') \
            or not has(section, 'WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"') \
            or 'WriteRegDWORD HKLM "${ARP}" "NdisMaxLevelWritten"' in nsi:
        fail("desktop.nsi: on Windows 95 the kit's record of the NdisMaxLevel entry must hold the text written, "
             "and Uninstall take only an entry of that text")
    owned_test = nsi_block(nsi, "Function ${prefix}NdisLevelOwned", "FunctionEnd")
    if not has(uninstall, 'Push $0', 'Push $1', 'Call un.NdisLevelOwned', 'Pop $1', '${If} $1 == 1') \
            or not has(owned_test, '!insertmacro NdisLevelOwns $0 $1 $2 $3 $4') \
            or not has(nsi_block(nsi, "Function Ndis620ResetLevel", "FunctionEnd"),
                       'Push $R0', 'Push $R1', 'Call NdisLevelOwned', 'Pop $4', '${If} $R1 == "6.20"', '${AndIf} $4 == 1') \
            or not has(nsi, '!insertmacro NdisLevelOwns $1 $2 $3 $4 $5', '${If} $3 != 1', '${AndIf} $2 S== $NdisLevel',
                       'Goto ndis95_kept', '${If} $3 == 1', '${AndIf} $2 S!= $NdisLevel',
                       'StrCpy $2 "$2|$NdisLevel"'):
        fail("desktop.nsi: on Windows 95 a maintenance change of the NdisMaxLevel entry must keep the texts "
             "before and after it in the kit's record until the entry is written")
    if not has(settle, 'StrCmp $R6 "" settle_forget', 'Call ${prefix}Ndis620IdForm', 'StrCmp $R0 1 0 settle_forget'):
        fail("desktop.nsi: a record whose identity is not of the kit's form must prove nothing")
    if not re.search(r'Call ConfigureMaintenanceComponents\s+!ifdef WITH_NDIS\s+(?:;[^\n]*\s+)*'
                     r'Call ApplyLevelComponents\s+!endif', nsi) \
            or not has(nsi, '${AndIf} $WdmValue != ""', '${AndIf} $WdmValue < 0x120'):
        fail("desktop.nsi: NDIS 6.20 on Windows 95 must raise a WDM level below 1.20, in maintenance too")
    if '#define NDIS6_LAYER "WKNDIS6.SYS"' not in install or "WKNDIS6.TMP" in install or not has(
            install, 'state=ndis6Settle(dir,&placed,TRUE);', 'if (state==NDIS6_OWNED) {',
            'if (state==NDIS6_UNSURE) { *why=ndis6Unsure; return FALSE; }',
            'if (!access(layer,0)) { *why=ndis6There; return FALSE; }',
            'stage=NDIS6_STAGE_NAME;', 'wsprintf(ndis6Staged,"%s\\\\%s",ndisdir,stage);',
            'if (!ndis6Absent(ndis6Staged)) { ndis6Staged[0]=0; *why=ndis6StageThere; return FALSE; }',
            '*started=TRUE;',
            'if (written.size!=payload.size || strcmp(written.sha,payload.sha)) return FALSE;',
            'if (ndis6Matches(ndis6Staged,&ndis6StagedId)!=NDIS6_OWNED) return FALSE;',
            'placed.state=NDIS6_PENDING;',
            'if (!ndis6WriteRecord(ndisdir,mark,placed.state,&placed,stage)) return FALSE;',
            'if (!ndis6CngPlace(source,leaf,mark,ndisdir,&placed,started,&cngWhy)) {',
            'if (!MoveFileExA(ndis6Staged,layer,0)) {',
            'if (ndis6Matches(layer,&placed)!=NDIS6_OWNED) return FALSE;',
            'return ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,&placed,NULL);') or not has(
            install, 'if (!ndis6Identity(source,&payload,&missing)) return FALSE;',
            'if (!ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,&payload,stage)) return FALSE;',
            'if (!ndis6Stage(source,ndis6Staged,&written,&left)) {') or not has(
            install, '*left=FALSE;', 'out=CreateFileA(target,GENERIC_READ|GENERIC_WRITE|DELETE,0,NULL,CREATE_NEW,0,NULL);',
            'if (out==INVALID_HANDLE_VALUE) return FALSE;', '*left=TRUE;',
            'if (!WriteFile(out,data,(DWORD)count,&written,NULL) || written!=count) ok=FALSE;',
            'else { WkSha256Add(&sum,data,count); id->size+=(unsigned long)count; }',
            'deleting=!ok && WkDeleteOpen(out);') or not has(
            install, 'if (r->state!=NDIS6_DISCARDING &&',
            '!ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,r,r->stage)) return NDIS6_UNSURE;',
            'switch (ndis6DeleteHeld(staged,NULL)) {',
            'return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;') or not has(
            install, 'HANDLE h=CreateFileA(path,GENERIC_READ|DELETE,0,NULL,OPEN_EXISTING,0,NULL);',
            'state=!ndis6OpenIdentity(h,&size,sha) ? NDIS6_UNSURE :',
            '!r || (size==r->size && !strcmp(sha,r->sha)) ? NDIS6_OWNED : NDIS6_NONE;',
            'deleting=state==NDIS6_OWNED && WkDeleteOpen(h);', 'CloseHandle(h);',
            'if (deleting) return ndis6Absent(path) ? NDIS6_GONE : NDIS6_UNSURE;') or not has(
            install, 'if (read==NDIS6_UNREADABLE) return NDIS6_UNSURE;', 'case NDIS6_STAGED:',
            'return ndis6Discard(ndisdir,mark,r,keepCng);') or not has(
            install, '} else if (read && ndis6Moved) {', 'switch (ndis6Take(layer,ndisdir,mark,&r)) {',
            'if (ndis6Discard(ndisdir,mark,discard,FALSE)!=NDIS6_NONE) return FALSE;',
            '} else if (read && !ndis6Forget(ndisdir,mark,&r)) return FALSE;') or not has(
            install, 'wsprintf(away,"%s\\\\" NDIS6_AWAY_NAME,folder);', 'if (!ndis6Absent(away)) return ndis6Absent(path) ? NDIS6_NONE : NDIS6_UNSURE;',
            'if (mark && !ndis6WriteRecord(ndisdir,mark,NDIS6_REMOVING,r,NDIS6_AWAY_NAME)) return NDIS6_UNSURE;',
            'if (!MoveFileExA((char *)path,away,0)) {',
            'h=CreateFileA(away,GENERIC_READ|DELETE,0,NULL,OPEN_EXISTING,0,NULL);',
            'deleting=state==NDIS6_OWNED && WkDeleteOpen(h);', 'CloseHandle(h);',
            'if (deleting) return ndis6Absent(away) ? NDIS6_GONE : NDIS6_UNSURE;',
            'if (!MoveFileExA(away,(char *)path,0)) return NDIS6_UNSURE;') or 'remove(away)' in install or \
            install.count('GetTempFileNameA(') != 1 or not has(
            install, '#define NDIS6_STAGE_NAME "WKNDIS6.NEW"', '#define NDIS6_AWAY_NAME "WKNDIS6.OLD"',
            '#define NDIS6_MARK_NEXT "NDIS620.NEW"',
            'return !stricmp(stage,state==NDIS6_REMOVING ? NDIS6_AWAY_NAME : NDIS6_STAGE_NAME);',
            'if (strcmp(stage,"-") && (strlen(stage)>=sizeof(r->stage) || !ndis6StageName(stage,r->state))) return -1;',
            'wsprintf(temporary,"%s\\\\" NDIS6_MARK_NEXT,ndisdir);',
            'f=CreateFileA(temporary,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);',
            'if (f==INVALID_HANDLE_VALUE) return FALSE;',
            'ok=WriteFile(f,text,(DWORD)n,&written,NULL) && written==(DWORD)n && FlushFileBuffers(f);',
            'if (!CloseHandle(f) || !ok || !MoveFileExA(temporary,target,MOVEFILE_REPLACE_EXISTING)) {',
            'static int ndis6NextIsKits(const char *path)', 'if (!f) return -1;', 'if (fclose(f) || bad) return -1;',
            'if (memcmp(text,NDIS6_MARK_HEAD,n<head ? n : head)) return 0;', 'if (n<=head) return 1;',
            'if (!ndis6Field(text,n,&at,states[s],0,0,&end)) continue;', 'if (end) return 1;',
            "if (size+1<n && text[size]=='0' && text[size+1]>='0' && text[size+1]<='9') continue;",
            'if (!ndis6Field(text,n,&at,"0123456789",1,9,&end) ||',
            '(!end && !ndis6Field(text,n,&at,"0123456789ABCDEF",64,64,&end)) ||',
            '(!end && !ndis6Field(text,n,&at,stages[s],0,0,&end))) continue;',
            'wsprintf(staged,"%s\\\\" NDIS6_MARK_NEXT,ndisdir);',
            'int kits=ndis6NextIsKits(staged);', 'if (kits<0 || (kits && remove(staged))) return NDIS6_UNSURE;',
            'read=ndis6ReadRecord(mark,r);',
            'int kits=ndis6NextIsKits(next);', 'if (kits<0 || (kits && remove(next))) return FALSE;') or \
            'return set && set(h,&status,&disposition,1,13)>=0;' not in install:
        fail("install.c: the NDIS 6.20 layer must be staged under a name of the run's, recorded as pending before the move and as placed after it is checked")
    if not has(install, 'return found.size==r->size && !strcmp(found.sha,r->sha) ? NDIS6_OWNED : NDIS6_NONE;',
               'if (!MoveFileExA(staged,layer,0)) return NDIS6_UNSURE;', 'switch (ndis6Matches(layer,r)) {',
               'case NDIS6_NONE: return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;') or not has(
            install, 'case NDIS6_OWNED:', 'switch (ndis6Take(layer,ndisdir,mark,&r)) {',
            'case NDIS6_KEPT: return error(w,ndis6InUse);',
            'if (!ndis6Forget(ndisdir,mark,&r)) return error(w,"A kit file is still in use. Close it and retry.");') or \
            'remove(layer)' in install or \
            'if (!ndis6RemoveWithLevels(w,dir,FALSE,NULL) || !removeComponents(w,dir,TRUE,TRUE)) return FALSE;' not in install or \
            'if (!ndis6Undo(dir,ndis6Started))' not in install:
        fail("install.c: the NDIS 6.20 layer must be removed only as recorded, before its record, and taken back on a failed run")
    if not has(install, 'if (ndis620 && ndis && !ndisLevel) ndisLevel=NDIS6_LEVEL;',
               'if (ndis620!=(ndisLevel==NDIS6_LEVEL) || (ndis620 && !ndis))',
               'if (installedNdis && ndis && ndis620) {',
               'if (!ndis6Place(source,leaf,dir,&ndis6Started,&why)) {',
               'maintainLevels:', '} else if (!changeLevels(approximate==2 ? option600Path : optionPath,wdmLevel,',
               'removeParent ? ndis6RemoveParent : NULL,&parentRemoval', 'goto failed;',
               'if (parentRemoval.failed || !removeComponents(w,dir,TRUE,installedWpa)) return FALSE;',
               'if (installedNdis && ndis && !ndis620 &&', '!ndis6RemoveWithLevels(w,dir,FALSE,NULL)) {',
               'failed:', 'if (!ndis6Undo(dir,ndis6Started))', 'if (hostWritten && remove(ndishost))') or not has(
            install, 'BOOL ok=WkRemoveNdis6Levels(ndis6RemoveFile,&removal,restorePending ||',
            'state==NDIS6_OWNED || state==NDIS6_AWAY,restorePending);',
            'if (finished) *finished=removal.finished;', 'return removal->finished;') or not has(
            t["service"], 'if (current[i]!=0x614) continue;', 'if (!value && i==1) value=0x501;',
            'if (!restoreLevel(keys[i],name,value)) goto undo;', 'if (!removeLayer(context)) goto undo;',
            'if (previous[i] && !restoreLevel(keys[i],record,0)) ok=FALSE;', 'undo:',
            'if (changed[i] && !(i==1 && keepPending) && !restoreLevel(keys[i],name,current[i]))'):
        fail("install.c: the NDIS 6.20 layer and its level must change together, and removing the NDIS layer must reset 6.20")


NDIS620_REPAIR_PREFLIGHT = (
    "desktop.nsi: interrupted-install repair must plan native add-ons and check the destination "
    "before Windows 7 preflight"
)


def check_ndis620_preflight(t, fail):
    def ordered(block, *tokens):
        offset = 0
        for token in tokens:
            offset = block.find(token, offset)
            if offset == -1:
                return False
            offset += len(token)
        return True

    nsi = t["nsi"]
    base = nsi_block(nsi, 'Section "-WINWDM base"', "SectionEnd")
    early = nsi_block(nsi, "Function PreflightWindows7", "FunctionEnd")
    destination = nsi_block(nsi, "Function CheckInstallDestination", "FunctionEnd")
    init = nsi_block(nsi, "Function .onInit", "FunctionEnd")
    maintenance = nsi_block(nsi, "Function ReadMaintenance", "FunctionEnd")
    # Interrupted-install repair returns before the owned-kit maintenance branch.
    if (not has(nsi_commands(init), r'StrCpy $INSTDIR "$WINDIR\WINWDM"',
                "Call ReadMaintenance", "Call ApplyWdmRequest") or
            not has(nsi_commands(maintenance), r'StrCmpS $R1 "pending$\r$\n" repair',
                    "check_uninstaller:", r'IfFileExists "$1\UNINST.EXE" owned',
                    "repair:", "StrCpy $RepairInstall 1", "StrCpy $RecoveredHost $R3",
                    'ReadRegStr $0 HKLM "${ARP}" "HostService"', 'StrCmp $0 "1" 0 +2',
                    'StrCpy $RecoveredHost "1"', "Return", "other_location:",
                    r'IfFileExists "$1\UNINST.EXE" 0 refuse', "owned:",
                    "StrCpy $INSTDIR $1", "StrCpy $Maintenance 1") or
            not ordered(nsi_commands(base), 'Section "-WINWDM base"',
                        'StrCpy $BaseInstallError "Setup could not install the driver or register the kit."',
                        '${If} $KmdfNeedsLevel600 == 1', "Call ApplyLevelComponents",
                        "Call CheckNativeWdmChoice", '${If} $Maintenance != 1') or
            not has(nsi_commands(base), '${If} $Maintenance != 1', "Call PlanNativeAddon",
                    "Call CheckInstallDestination", "${EndIf}", "Call PreflightWindows7")):
        fail(NDIS620_REPAIR_PREFLIGHT)
    if not ordered(base, "Call PreflightWindows7", "Call NotifyRepair", "Call RestoreDesktopReceiptMarks") or \
            not ordered(destination, "Call ReadDesktopReceipt", "found_receipt:",
                        "StrCpy $RecoveredHost $R3", '${IsNT}', '"ImagePath"',
                        r'StrCmp $0 "\SystemRoot\System32\drivers\WDMHOST.SYS" done',
                        'StrCpy $RecoveredHost ""') or \
            not ordered(early, 'StrCmp $RecoveredHost "1" host_checked', "host_checked:",
                        '${If} $RecoveredHost == "1"', r'${FileExists} "$SYSDIR\drivers\WDMHOST.SYS"',
                        r'StrCpy $R8 "$SYSDIR\drivers\WDMHOST.SYS"', "Call SameFiles", "IfErrors repair_image"):
        fail("desktop.nsi: Windows 7 repair preflight must verify the retained host before restoring receipt marks")
    if (not ordered(base, "Call PreflightWindows7", "Call RemoveDeselectedComponents", "SetOutPath") or
            not ordered(early, "Call Ndis620Owned", '${If} ${IsWinNT4}',
                    '"HostService"', "RegOpenKeyExA", '${If} $0 != 2', "Abort",
                    '"Wdm600Files"', '"ImagePath"', "Call CheckInstalledHostImage", "IfErrors earlier",
                    "Call Ndis620PreflightPaths", "IfErrors collision", "Call CheckInstalledNdisParent",
                    "IfErrors earlier", r'StrCpy $R0 "$Ndis620Folder\WKNDIS.SYS"',
                    "Call Ndis620Absent", '${If} $R1 != 1', '${If} $RepairInstall == ""',
                    "Goto parent_collision", '${EndIf}', "Call CheckInstalledNdisParent",
                    "IfErrors parent_collision", '${EndIf}', r'StrCpy $R0 "$INSTDIR\NDIS\WKNDIS.TMP"',
                    "Call Ndis620Absent", "StrCmp $R1 1 0 parent_collision")):
        fail("desktop.nsi: Windows 7 preflight must check host ownership and NDIS collisions before base writes")
    paths = nsi_block(nsi, "Function Ndis620PreflightPaths", "FunctionEnd")
    if not ordered(paths, "Call Ndis620Path", '"Ndis620Id"', '"Ndis620Stage"', '"Ndis620Away"',
               "WKNDIS6.OLD", "WKNDIS6.NEW", 'StrCpy $R0 $Ndis620File', "Call Ndis620Identity"):
        fail("desktop.nsi: Windows 7 preflight must inspect the 6.20 record and its paths")
    parent = nsi_block(nsi, "Function CheckInstalledNdisParent", "FunctionEnd")
    for name in ("WKNDIS.SYS", "OEMSETUP.INF", "WKNDIS3.SYS", "WKNDIS31.SYS", "WKNDIS95.SYS"):
        if not re.search(r'\\' + re.escape(name) + r'"\s+StrCpy \$R9 [^\r\n]+'
                         r'\s+Call SameFiles\s+IfErrors failed', parent):
            fail("desktop.nsi: Windows 7 preflight must compare " + name)
    reserve = nsi_block(nsi, "Function ReserveNdisStage", "FunctionEnd")
    reserve_name = nsi_block(nsi, "Function ReserveNdisName", "FunctionEnd")
    place_file = nsi_block(nsi, "!macro PlaceNdisFile", "!macroend")
    undo_file = nsi_block(nsi, "!macro UndoNdisFile", "!macroend")
    if (not ordered(reserve, r'Push "$INSTDIR\NDIS\WKNDIS.TMP"', "Call ReserveNdisName",
                    'StrCpy $NdisStageOwned "1"', "${Else}", "SetErrors") or
            not ordered(reserve_name, "CreateFileA(t r0, i 0x40000000, i 0, p 0, i 1,", "IntCmp $0 -1") or
            not ordered(place_file, r'GetTempFileName $NdisCompanionStage "${folder}"',
                        'File "/oname=$NdisCompanionStage"', "IfErrors ndis_failed",
                        r'Rename "$NdisCompanionStage" "${folder}\${leaf}"', "IfErrors ndis_failed",
                        "IntOp ${owned} ${owned} | ${bit}", '${EndIf}', 'StrCpy $NdisCompanionStage ""') or
            not ordered(undo_file, '${If} ${owned} & ${bit}', "ClearErrors", r'Delete "${folder}\${leaf}"',
                        '${IfNot} ${Errors}', 'IntOp ${owned} ${owned} ^ ${bit}')):
        fail("desktop.nsi: NDIS parent files must be extracted to new scratch names, moved without replacing and removed only if placed")
    cleanup = nsi_block(nsi, "Function NdisCleanup", "FunctionEnd")
    if not ordered(cleanup, '${If} $NdisStageOwned == "1"', r'Delete "$INSTDIR\NDIS\WKNDIS.TMP"',
               '${IfNot} ${Errors}', 'StrCpy $NdisStageOwned ""',
               '${If} $NdisCompanionStage != ""', 'Delete "$NdisCompanionStage"', '${IfNot} ${Errors}',
               'DeleteRegValue HKLM "${HOSTKEY}" "NdisMaxLevel"', "IfErrors cleanup_level_failed",
               r'DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"', "IfErrors cleanup_level_failed",
               '!insertmacro DeleteKitValue "${ARP}" "NdisMaxLevelWritten" cleanup_record_failed',
               "cleanup_record_failed:", "Pop $3", "Pop $2", "cleanup_undo:",
               "ClearErrors", "Call Ndis620Undo", "IfErrors cleanup_kept",
               r'RMDir "$INSTDIR\NDIS"', "ClearErrors", '${If} $NdisIniWritten != ""',
               'cleanup_level_failed:', 'StrCpy $Ndis620Started ""', 'cleanup_kept:', 'SetErrors'):
        fail("desktop.nsi: a failed layer or level rollback must keep the NDIS parent")
    record_failure = nsi_block(cleanup, "cleanup_record_failed:", "cleanup_undo:")
    if 'Goto' in record_failure or 'Return' in record_failure:
        fail("desktop.nsi: failed NdisMaxLevelWritten cleanup must still undo the layer")


def check_host(t, fail):
    """desktop.nsi's host service: the NT install takes back a mark left by
    an earlier run and registers WDMHOST, accepting only an exit of 0 (made)
    or 1 (already there). It records in $HostMade whether this run made the
    service and marks it in the ARP key only then, and a failure after it is
    made -- the mark write or NTSVC install -- jumps to the rollback, which
    unregisters a service this run made. The uninstaller unregisters only a
    service the ARP mark says this kit made."""
    nsi = t["nsi"]
    if 'ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host register\' $0' not in nsi:
        fail("desktop.nsi: the NT install does not register the host service")
    if 'StrCmp $0 0 host_service_made' not in nsi or 'StrCmp $0 1 host_service_kept' not in nsi:
        fail("desktop.nsi: the install accepts a host register exit other than 0 made or 1 already there")
    if 'StrCpy $HostMade "0"' not in nsi or 'StrCpy $HostMade "1"' not in nsi:
        fail("desktop.nsi: the install does not record whether this run made the host service")
    install = nsi_block(nsi, 'Section "-WINWDM base"', "SectionEnd")
    clear_mark = install.find('DeleteRegValue HKLM "${ARP}" "HostService"')
    register = install.find('host register')
    if clear_mark < 0 or register < 0 or clear_mark > register:
        fail("desktop.nsi: a stale host-service mark is not taken back before registering")
    if 'WriteRegStr HKLM "${ARP}" "HostService" "1"' not in nsi:
        fail("desktop.nsi: a host service this kit made is not marked in the ARP key")
    if 'WriteRegStr HKLM "${ARP}" "HostService" "1"\r\n    IfErrors rollback' not in install:
        fail("desktop.nsi: a failed host-service mark write does not roll back the made service")
    if 'ExecWait \'"$INSTDIR\\NTSVC.EXE" install\' $0\r\n    IfErrors rollback' not in install:
        fail("desktop.nsi: a failed NTSVC install does not roll back the made host service")
    rollback = nsi_block(nsi, "  rollback:", "  failed:")
    uninstall = nsi_block(nsi, 'Section "Uninstall"', "SectionEnd")
    if 'StrCmp $HostMade "1" 0 rollback_host_kept' not in rollback:
        fail("desktop.nsi: the rollback does not unregister the host service this run made")
    if 'ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host unregister\' $0' not in rollback:
        fail("desktop.nsi: the rollback does not unregister the host service")
    if 'ReadRegStr $9 HKLM "${ARP}" "HostService"' not in uninstall:
        fail("desktop.nsi: the uninstaller does not read the host-service mark")
    if 'StrCmp $9 "1" 0 host_removed' not in uninstall:
        fail("desktop.nsi: the uninstaller does not unregister the host only when marked")
    if 'ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host unregister\' $0' not in uninstall:
        fail("desktop.nsi: the uninstaller does not unregister the host service")


def check_nt31_locks(t, fail):
    # The NT 3.1 image must not depend on NDIS spin lock exports, including
    # through its shared NT helpers. Kernel locks keep the filter's ABI.
    for key in ("mac", "ntcfg"):
        for operation in ("Allocate", "Free", "Acquire", "Release"):
            name = "Ndis" + operation + "SpinLock"
            if re.search(r"\b" + name + r"\b", t[key]):
                fail("%s: NT 3.1 does not export %s" % (FILES[key], name))


# An in and out pointer of the System plug-in written with a source and a
# destination ("*i 260 r8"): a dot before the destination ("*i 260 .r8") makes
# it none, so the value the call writes back is dropped and the register keeps
# what it held (the R11 readings: the removal guard's byte count, and with it
# every removal refused on 2000, XP and Server 2003).
DOTTED_INOUT = re.compile(r"\*[A-Za-z0-9&]+\s+[^\s.,()'\"][^\s,()]*?\s*\.[A-Za-z$]")


# A register named as the destination of more than one field of one struct
# read keeps the first field's value, not the last (the R11 readings:
# RemoveService read the service type, 16, as its program's path, took the
# service as not this install's and left it registered and running).
DEST = re.compile(r"[,(]\s*[^,()]*?\s*\.([rR][0-9]+)\s*(?=[,)])")


def check_system_pointers(t, fail):
    for key in ("nsi", "levels", "wpasetup", "kmdf"):
        lines = re.sub(r"\\[ \t]*\r?\n", "", t[key]).splitlines()
        for line in lines:
            if "System::Call" not in line or "(" not in line:
                continue
            if DOTTED_INOUT.search(line[line.index("(") + 1:]):
                fail("%s: an in and out pointer's destination after a dot is dropped: %s" % (FILES[key], line.strip()))
            if re.search(r"System::Call\s+['\"`]\*\$", line):
                # rN is $N, r1N and RN are $RN
                names = [int(m.group(1)[1:]) + (10 if m.group(1)[0] == "R" else 0) for m in DEST.finditer(line)]
                if len(names) != len(set(names)):
                    fail("%s: one register is the destination of several fields of a struct read: %s" %
                         (FILES[key], line.strip()))


def check_ndis620_flush(t, fail):
    """Design record 0117: each record write a file step depends on is on
    the disk before that step (Windows 95 writes the registry later than the
    files; the wizard's record is a file)."""
    def run_of(text, *lines):
        # The lines next to each other in this order, comments and blank
        # lines left out.
        code = [line.strip() for line in text.splitlines()
                if line.strip() and not line.strip().startswith((";", "/*", "*"))]
        n = len(lines)
        return any(code[i:i + n] == list(lines) for i in range(len(code) - n + 1))

    nsi, install = t["nsi"], t["install"]
    flush = nsi_block(nsi, "!macro Ndis620FlushRecord", "!macroend")
    apply = nsi_variant(nsi_block(nsi, "Function Ndis620Apply", "FunctionEnd"),
                        "NDIS620_TRANSACTION_ONLY", False)
    take = nsi_block(nsi_block(nsi, "!macro Ndis620Functions prefix", "!macroend"),
                     "Function ${prefix}Ndis620Take", "FunctionEnd")
    section = nsi_block(nsi, 'Section /o "NDIS layer', "SectionEnd")
    save = nsi_block(nsi, "Function SaveMaintenanceLevels", "FunctionEnd")
    record = nsi_block(install, "static BOOL ndis6WriteRecord(", "\n}")
    name = nsi_block(install, "static BOOL ndis6FlushName(const char *path)", "\n}")
    file_flush = nsi_block(nsi, "!macro Ndis620FlushFile path", "!macroend")
    stage = nsi_block(install, "static BOOL ndis6Stage(", "\n}")
    place = nsi_block(install, "static BOOL ndis6Place(", "\n}")
    checks = (
        (file_flush, ('StrCpy $2 0', '${If} $3 != -1',
                      "System::Call 'kernel32::FlushFileBuffers(p r3) i .r2'",
                      "System::Call 'kernel32::CloseHandle(p r3)'", '${EndIf}',
                      '${If} $2 == 0', 'SetErrors', '${EndIf}')),
        (apply, ('!insertmacro Ndis620FlushFile $Ndis620Stage', 'IfErrors apply_failed',
                 'Call Ndis620CngApply', 'IfErrors apply_failed',
                 'ClearErrors', 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 1')),
        (apply, ('!insertmacro Ndis620FlushFile $Ndis620File', 'IfErrors apply_failed',
                 'ClearErrors', 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2')),
        (stage, ('if (ok && !FlushFileBuffers(out)) ok=FALSE;', 'deleting=!ok && WkDeleteOpen(out);')),
        (place, ('if (!ndis6FlushName(layer)) return FALSE;',
                 'return ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,&placed,NULL);')),
        *((nsi_variant(flush, "KIT_FLUSH_ACCESS", routed),
           ('Push $2', 'Push $3', 'StrCpy $2 5',
            f"""System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${{ARP}}", i 0, i {access}, *i .r3) i .r2'""",
            '${If} $2 == 0', 'StrCpy $2 5', "System::Call 'advapi32::RegFlushKey(i r3) i .r2'",
            "System::Call 'advapi32::RegCloseKey(i r3)'", '${EndIf}', '${If} $2 != 0', 'SetErrors',
            '${EndIf}', 'Pop $3', 'Pop $2'))
          for routed, access in ((False, "3"), (True, "${KIT_FLUSH_ACCESS}"))),
        (apply, ('WriteRegDWORD HKLM "${ARP}" "Ndis620" 4', 'IfErrors apply_failed',
                 '!insertmacro Ndis620FlushRecord', 'IfErrors apply_failed', 'StrCpy $R0 $Ndis620Stage',
                 "System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .R1'")),
        (apply, ('WriteRegDWORD HKLM "${ARP}" "Ndis620" 1', 'IfErrors apply_failed',
                 '!insertmacro Ndis620FlushRecord', 'IfErrors apply_failed',
                 'Rename "$Ndis620Stage" "$Ndis620File"')),
        (take, ('WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"', 'IfErrors take_unrecorded',
                'WriteRegDWORD HKLM "${ARP}" "Ndis620" 3', 'IfErrors take_unrecorded',
                '${EndIf}', '!insertmacro Ndis620FlushRecord', 'IfErrors take_done', '${EndIf}', 'ClearErrors',
                'Rename "$Ndis620TakeFile" "$R7"')),
        (section, ('WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"', 'IfErrors ndis_failed',
                   'StrCpy $NdisIniWritten "record"', '!insertmacro Ndis620FlushRecord', 'IfErrors ndis_failed',
                   'StrCpy $R0 "N=$NdisLevel"', 'Call AppendDesktopReceipt', 'IfErrors ndis_failed',
                   'WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"')),
        (save, ('WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$2"', 'Pop $5', 'Pop $4', 'Pop $3', 'Pop $2',
                'IfErrors failed', '!insertmacro Ndis620FlushRecord', 'IfErrors ndis95_back',
                'ReadRegStr $R0 HKLM "${ARP}" "NdisMaxLevelWritten"', 'IfErrors ndis95_back',
                'StrCpy $R0 "N=$R0"', 'Call AppendDesktopReceipt', 'IfErrors ndis95_back',
                'WriteINIStr "$WINDIR\\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"',
                'IfErrors 0 ndis95_written', 'ndis95_back:', '${If} $1 == ""',
                'DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"', '${Else}',
                'WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$1"', '${EndIf}',
                '${If} ${FileExists} "$INSTDIR\\${DESKTOP_RECEIPT}"', 'StrCpy $R0 "N=$1"',
                'Call AppendDesktopReceipt', '${EndIf}', 'Goto failed',
                'ndis95_written:', 'WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"')),
        (record, ('ok=WriteFile(f,text,(DWORD)n,&written,NULL) && written==(DWORD)n && FlushFileBuffers(f);',
                  'if (!CloseHandle(f) || !ok || !MoveFileExA(temporary,target,MOVEFILE_REPLACE_EXISTING)) {',
                  'remove(temporary);', 'return FALSE;', '}', 'return ndis6FlushName(target);')),
        (name, ('HANDLE h=CreateFileA(path,GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);', 'BOOL ok;',
                'if (h==INVALID_HANDLE_VALUE) return FALSE;', 'ok=FlushFileBuffers(h);',
                'CloseHandle(h);', 'return ok;')),
    )
    if any(not run_of(block, *lines) for block, lines in checks) \
            or "MOVEFILE_WRITE_THROUGH" in record:
        fail(FLUSH_FAULT)


FLUSH_FAULT = ("the NDIS 6.20 record must be flushed before each dependent file step, "
               "and the payload before each record that depends on it")


def check_wkn6_vars(t, fail):
    # NSIS expands the include at this point, so the parent variables it
    # uses must already be declared. The compiler checks its own variables.
    parent = nsi_commands(t["wpasetup"])
    include = re.search(r'^!include[ \t]+"setup_wkn6xp\.nsh"[ \t]*\r?(?:;.*)?$', parent, re.M | re.I)
    if not include:
        fail('wpasetup.nsi: missing !include "setup_wkn6xp.nsh"')
        return
    references = {name.lower() for name in re.findall(r'\$\$|\$([a-z_]\w*)',
                                                       nsi_commands(t["wkn6setup"]), re.I)}
    declarations = re.finditer(r'^Var[ \t]+(?:/GLOBAL[ \t]+)?(\w+)', parent, re.M | re.I)
    for declaration in declarations:
        name = declaration[1]
        if declaration.start() > include.start() and name.lower() in references:
            fail(f"wpasetup.nsi: Var {name} must precede the setup_wkn6xp.nsh include")


WKN6_INSTALL_REFUSALS = ("install_retry", "kmdf_missing", "install_refused", "kmdf_unregistered")
WKN6_INSTALL_LOG = "XP WKN6 install refusal must log its message before showing it"


def check_wkn6_install_log(t, fail):
    install = nsi_block(nsi_commands(t["wkn6setup"]), "Function Wkn6Install", "FunctionEnd")
    for label in WKN6_INSTALL_REFUSALS:
        next_line = "install_stop:" if label == "install_refused" else "Goto install_stop"
        if not re.search(rf'^{label}:\nStrCpy \$Wkn6RemovalMessage "[^"\n]+"\n{next_line}$',
                         install, re.M) or not has(
                install, "install_stop:", "Call Wkn6Leave", '${If} $Wkn6RemovalMessage == ""',
                "Return", "${EndIf}", "Push $Wkn6RemovalMessage", "Call Wkn6RemovalLog",
                'MessageBox MB_OK|MB_ICONSTOP "$Wkn6RemovalMessage" /SD IDOK', "SetErrorLevel 2", "Abort"):
            fail(f"{WKN6_INSTALL_LOG}: {label}")


NDIS6_SHORTCUTS = "98 SE/Me Route B Start menu items"


def check_ndis6_shortcuts(t, fail):
    """98 SE/Me: Adopt and Release network adapters in the Start menu,
    batch files that keep the window open, removed by rollback and Uninstall."""
    nsi = nsi_commands(t["nsi"])
    create = nsi_block(nsi, "Function CreateNdis6Shortcuts", "FunctionEnd")
    batch = nsi_block(nsi, "!macro WriteNdis6Batch", "!macroend")
    remove = nsi_block(nsi, "!macro RemoveNdis6Shortcuts", "!macroend")
    if not has(batch, 'FileOpen $R1 "$SYSDIR\\WKN51\\${file}" w', 'IfErrors failed',
               'FileWrite $R1 "@echo off$\\r$\\n"', 'FileWrite $R1 "$\\"$R0$\\" ndis6 ${command}$\\r$\\n"',
               'FileWrite $R1 "pause$\\r$\\n"', 'FileClose $R1', 'IfErrors failed'):
        fail(f"{NDIS6_SHORTCUTS}: the batch file must run HOSTCTL ndis6 and pause")
    if not has(create, 'GetFullPathName /SHORT $R0 "$SYSDIR\\WKN51\\HOSTCTL.EXE"', 'IfErrors failed',
               'StrCmp $R0 "" failed', '!insertmacro WriteNdis6Batch RDCADOPT.BAT adopt',
               '!insertmacro WriteNdis6Batch RDCRELSE.BAT release') or not has(
            create, 'SetOutPath "$SYSDIR\\WKN51"', 'IfErrors failed',
            'CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Adopt network adapters.lnk" "$SYSDIR\\WKN51\\RDCADOPT.BAT"',
            'CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Release network adapters.lnk" "$SYSDIR\\WKN51\\RDCRELSE.BAT"',
            'IfErrors failed'):
        fail(f"{NDIS6_SHORTCUTS}: Setup must create both items, started in SYSTEM\\WKN51")
    if "$DESKTOP" in create:
        fail(f"{NDIS6_SHORTCUTS}: no desktop icons")
    if not has(nsi, 'Call PlaceNdis6NetDi', 'IfErrors ndis_failed', 'Call CreateNdis6Shortcuts', 'IfErrors ndis_failed') or \
            not has(nsi, 'Call PlaceNdis6NetDi', 'IfErrors ndis51_repair_failed', 'Call CreateNdis6Shortcuts',
                    'IfErrors ndis51_repair_failed'):
        fail(f"{NDIS6_SHORTCUTS}: install and repair must create them")
    for context in ("all", "current"):
        if not has(remove, f"SetShellVarContext {context}",
                   'Delete "$SMPROGRAMS\\RDC WinWDM\\Adopt network adapters.lnk"',
                   'Delete "$SMPROGRAMS\\RDC WinWDM\\Release network adapters.lnk"'):
            fail(f"{NDIS6_SHORTCUTS}: removal must delete both links ({context})")
    if not has(remove, 'Delete ${delete} "$SYSDIR\\WKN51\\RDCADOPT.BAT"',
               'Delete ${delete} "$SYSDIR\\WKN51\\RDCRELSE.BAT"'):
        fail(f"{NDIS6_SHORTCUTS}: removal must delete both batch files")
    if not has(nsi, '!insertmacro RemoveNdis6NetDi "" ndis51_clean_failed', '!insertmacro RemoveNdis6Shortcuts ""'):
        fail(f"{NDIS6_SHORTCUTS}: rollback must remove them")
    if not has(nsi, 'Delete /REBOOTOK "$SYSDIR\\WKN51\\WKD*.SYS"', '!insertmacro RemoveNdis6Shortcuts /REBOOTOK',
               'RMDir /REBOOTOK "$SYSDIR\\WKN51"'):
        fail(f"{NDIS6_SHORTCUTS}: Uninstall must remove them")


def check_wkn6_removal(t, fail):
    def ordered(block, *tokens):
        for token in tokens:
            _, found, block = block.partition(token)
            if not found:
                return False
        return True

    setup = nsi_commands(t["wkn6setup"])
    guard = nsi_block(setup, "Function un.Wkn6ServiceGuard", "FunctionEnd")
    scan = nsi_block(setup, "Function un.Wkn6ScanServices", "FunctionEnd")
    instances = nsi_block(setup, "Function un.Wkn6CheckServiceInstances", "FunctionEnd")
    path = nsi_block(setup, "Function un.Wkn6CheckServicePath", "FunctionEnd")
    leaf = nsi_block(setup, "Function un.Wkn6LoaderLeaf", "FunctionEnd")
    if not has(guard, "StrCpy $Wkn6Cleaning 0", "Call un.Wkn6ScanServices") or \
            not has(scan, "Call un.Wkn6CheckServicePath", "IfErrors service_guard_cleanup",
               'StrCmp $8 "match" 0 service_guard_skip', "service_guard_instances:",
               "Call un.Wkn6CheckServiceInstances", "IfErrors service_guard_cleanup",
               '${If} $Wkn6Cleaning == 1', "Call un.Wkn6CleanOrphan", "IfErrors service_guard_cleanup") or \
            re.search(r"RegDelete|DeleteReg|DeleteService", guard + scan + instances):
        fail("XP WKN6 removal must scan loader references and check instances before any orphan cleanup")
    if not ordered(path, r'StrCmp $R0 "\WKN6.SYS" service_path_match',
                   "StrCpy $R0 $7 1 -13", r'StrCmp $R0 "\" 0 service_path_identity',
                   "StrCpy $R0 $7 12 -12", "Call un.Wkn6LoaderLeaf",
                   "IfErrors service_path_identity", "Goto service_path_match",
                   "service_path_identity:", "Call un.Wkn6ImageIdentity") or \
            not ordered(leaf, "StrLen $0 $R0", "StrCmp $0 12 0 loader_leaf_invalid",
                        'StrCmp $0 "W6" 0 loader_leaf_invalid', 'StrCmp $0 ".SYS" 0 loader_leaf_invalid',
                        "StrCmp $0 8 loader_leaf_valid", '"0123456789ABCDEFGHIJKLMNOPQRSTUV"',
                        "StrCmp $1 $3 loader_leaf_advance", "loader_leaf_invalid:", "SetErrors"):
        fail("XP WKN6 removal must recognize the shared loader and the per-package loader leaf")
    if not has(instances, 'RegOpenKeyExW(p R9, w "Enum", i 0, i 1, *p .r5) i .r0' + "'",
               "StrCmp $0 2 instances_clear", "StrCmp $0 0 0 instances_failed") or \
            not has(instances, "StrCmp $0 2 instances_list", "StrCmp $0 0 0 instances_close",
                    "StrCmp $1 4 0 instances_close", "StrCmp $3 4 0 instances_close",
                    "StrCmp $2 0 0 instances_close") or \
            not has(instances, "StrCmp $0 259 instances_empty", "StrCmp $0 0 0 instances_close") or \
            not has(instances, 'lstrcmpiW(p R8, w "Count") i .r0' + "'",
                    "StrCmp $0 0 instances_metadata") or \
            not has(instances, 'lstrcmpiW(p R8, w "NextInstance") i .r0' + "'",
                    "StrCmp $0 0 instances_metadata") or \
            not has(instances, "Goto instances_close", "instances_metadata:", "IntOp $4 $4 + 1") or \
            not has(instances, "instances_clear:", "ClearErrors", "Return") or \
            not has(instances, "instances_failed:", "SetErrors") or \
            "QueryServiceStatus" in instances or "advapi32::RegEnumValueW(" not in instances:
        fail("XP WKN6 removal must distinguish a missing or empty Enum from live instances and unreadable Enum")
    registration = nsi_block(setup, "Function Wkn6PrepareUninstaller", "FunctionEnd")
    if not ordered(registration, r'CreateDirectoryA(t "$Wkn6UninstallDir\WKN6-$0", p 0)',
                   "StrCmp $1 0 registration_failed",
                   r'WriteUninstaller "$Wkn6UninstallStage\WKN6UN.EXE"', "IfErrors registration_failed",
                   r'!insertmacro Ndis620FlushFile "$Wkn6UninstallStage\WKN6UN.EXE"', "IfErrors registration_failed",
                   'WriteRegDWORD HKLM "${WKN6_ARP}" "UninstallerRefresh" 1',
                   '!insertmacro Wkn6Flush "${WKN6_ARP}" registration_failed',
                   "Call Ndis620Take", 'StrCmp $Ndis620Taken "gone" 0 registration_failed',
                   'WriteRegStr HKLM "${WKN6_ARP}" "UninstallerId" "$Wkn6NewUninstallId"',
                   '!insertmacro Wkn6Flush "${WKN6_ARP}" registration_failed',
                   r'MoveFileExA(t "$Wkn6UninstallStage\WKN6UN.EXE", t "${WKN6_UNINSTALLER}", i 8)',
                   'StrCmp $0 0 registration_failed', "Call Ndis620Identity",
                   "StrCmpS $R1 $Wkn6NewUninstallId 0 registration_failed",
                   '!insertmacro Ndis620FlushFile "${WKN6_UNINSTALLER}"'):
        fail("XP WKN6 registration must flush the staged uninstaller and record before publishing without replacement")
    removal = nsi_block(setup, "Function un.Wkn6Remove", "FunctionEnd")
    parent = nsi_commands(t["wpasetup"])
    log = nsi_block(parent, "Function ${prefix}Wkn6RemovalLog", "FunctionEnd")
    if not has(removal, "Call un.Wkn6ServiceGuard", "IfErrors adapters_remain") or \
            not ordered(removal, "Call un.Ndis620Settle", 'StrCmp $Ndis620State "?" removal_retry',
                    "Call un.Wkn6CleanOrphans", "IfErrors removal_retry", "Call un.Wkn6UndoLevel") or \
            not has(removal, "removal_stop:", "Call un.Wkn6Leave", "Push $Wkn6RemovalMessage", "Call un.Wkn6RemovalLog",
                    'MessageBox MB_OK|MB_ICONSTOP "$Wkn6RemovalMessage" /SD IDOK', "SetErrorLevel 2", "Abort") or \
            not has(log, r'FileOpen $1 "$TEMP\WINWDM-NDIS620.LOG" a', "IfErrors log_done",
                    "FileSeek $1 0 END", "IfErrors log_close", r'FileWrite $1 "$0$\r$\n"',
                    "log_close:", "FileClose $1") or \
            '!insertmacro Wkn6RemovalLog "un."' not in parent:
        fail("XP WKN6 removal must log refusals before returning status 2")
    orphan = nsi_block(setup, "Function un.Wkn6CleanOrphan\n", "FunctionEnd")
    stop = nsi_block(setup, "Function un.Wkn6StopOrphan\n", "FunctionEnd")
    vendor = nsi_block(setup, "Function un.Wkn6CleanVendor\n", "FunctionEnd")
    loader = nsi_block(setup, "Function un.Wkn6CleanLoader\n", "FunctionEnd")
    refs = nsi_block(setup, "Function un.Wkn6VendorReferences\n", "FunctionEnd")
    ref_value = nsi_block(setup, "!macro Wkn6VendorReference key value", "!macroend")
    event = nsi_block(setup, "Function un.Wkn6CleanEvent", "FunctionEnd")
    if not has(orphan, "StrLen $0 $Wkn6Orphan",
               "StrCmp $0 57 0 orphan_unproven", "StrCpy $0 $Wkn6Orphan 8",
               'StrCmpS $0 "rdcwkn6_" 0 orphan_unproven') or \
            not ordered(orphan, "StrCpy $8 $7", '"WkNdis6Loader" orphan_read_failed',
                        "StrCmp $2 0 0 orphan_unproven", "StrCpy $R0 $Wkn6OrphanLoader",
                        "Call un.Wkn6LoaderLeaf", "IfErrors orphan_unproven",
                        r'StrCmp $8 "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader" 0 orphan_unproven') or \
            not has(orphan, "StrCmpS $0 $Wkn6Orphan 0 orphan_unproven") or \
            not has(orphan, 'StrCmpS $0 "$Wkn6Orphan.sys" 0 orphan_unproven') or \
            not ordered(orphan, 'StrCmpS $0 "$Wkn6Orphan.sys" 0 orphan_unproven',
                    "Call un.Wkn6StopOrphan", "IfErrors orphan_close_manager_failed",
                    "Call un.Wkn6CheckServiceInstances",
                    "IfErrors orphan_close_failed", "Call un.Wkn6CleanVendor",
                    "IfErrors orphan_close_failed", "Call un.Wkn6CleanEvent",
                    "IfErrors orphan_close_failed", "Call un.Wkn6CleanLoader",
                    "IfErrors orphan_close_failed", "Call un.Wkn6CheckServiceInstances",
                    "IfErrors orphan_close_failed", "advapi32::DeleteService(p R3)") or \
            not has(orphan, "orphan_unproven:") or "Call un.Wkn6RemovalLog" not in orphan or \
            re.search(r"(?im)^\s*(?:Delete |Rename |RMDir )|::(?:DeleteFile|MoveFile)", orphan + event):
        fail("XP WKN6 orphan removal must prove the service identity before vendor and Event Log cleanup")
    if not ordered(stop, "QueryServiceStatus", "StrCmp $0 0 stop_close_failed",
                   "StrCmp $1 1 stop_done", "StrCmp $1 3 stop_wait",
                   "StrCmp $1 4 0 stop_close_failed", "Call un.Wkn6CheckServiceInstances",
                   "IfErrors stop_close_failed", "OpenServiceW", "i 0x20",
                   "ControlService", "StrCmp $5 1052 stop_unsupported", "StrCmp $5 1062 0 stop_close_failed",
                   "stop_unsupported:", 'StrCpy $7 "unsupported"', "Goto stop_query",
                   "stop_wait:", "StrCmp $4 0 stop_close_failed", "Goto stop_query",
                   "stop_pending:", "StrCpy $Wkn6OrphanPending 1", "stop_done:", "ClearErrors", "Return", "stop_failed:", "SetErrors"):
        fail("XP WKN6 orphan removal must guard the stop against instances and distinguish XP error 1052")
    queue = nsi_block(setup, "Function un.Wkn6QueueCarrier", "FunctionEnd")
    deferred = nsi_block(setup, "Function un.Wkn6FinishDeferredCarrier", "FunctionEnd")
    if not ordered(orphan, "StrCmp $0 1072 orphan_pending orphan_retry",
                   "Call un.Wkn6StopOrphan", "advapi32::DeleteService(p R3)",
                   "StrCmp $1 1072 orphan_pending orphan_retry",
                   "StrCmp $Wkn6OrphanPending 1 orphan_pending",
                   "orphan_pending:", "StrCpy $Wkn6Reboot 1") or \
            not ordered(removal, '"RemovalDeferred" removal_retry', "Call un.Wkn6CleanOrphans",
                        "Call un.Wkn6UndoLevel", "Call un.Wkn6FinishDeferredCarrier",
                        "Call un.Ndis620Remove", "StrCmp $Wkn6Reboot 1 removal_restart",
                        'WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalReady" 1',
                        "removal_restart:", "Call un.Wkn6RemovalLog", "SetErrorLevel 0"):
        fail("XP WKN6 removal must finish available cleanup and keep a retry entry while SCM deletion is pending")
    if not ordered(queue, 'CreateFileW(w "${NDIS620_AWAY}"', "IntOp $1 $1 & 0x450",
                   "Call un.Ndis620HeldId", "StrCmpS $0 $Ndis620TakeId 0 queue_carrier_close",
                   'WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalDeferred" 1',
                   '!insertmacro Wkn6Flush "${WKN6_ARP}" queue_carrier_close',
                   'MoveFileExW(w "${NDIS620_AWAY}", p 0, i 4)') or \
            not ordered(deferred, '"Ndis620Away" deferred_carrier_failed',
                        'StrCmp $0 "${NDIS620_AWAY}" 0 deferred_carrier_failed',
                        '"Ndis620Id" deferred_carrier_failed', "Call un.Wkn6CarrierQueued",
                        "StrCmp $QueuedHit 1 deferred_carrier_done",
                        "StrCmp $QueuedHit 0 0 deferred_carrier_failed",
                        'DeleteKitValue "${WKN6_ARP}" "RemovalDeferred"') or \
            not ordered(registration, '"RemovalDeferred" registration_failed', "StrCmp $2 2 0 registration_failed",
                        "WriteUninstaller") or \
            not has(t["wpasetup"], "!macro Wkn6QueuedPaths", 'StrCmp $7 "${NDIS620_AWAY}" q_hit', "!macroend") or \
            not has(t["wpasetup"], "!insertmacro ScanPendingRenames un.Wkn6CarrierQueued 2 Wkn6QueuedPaths"):
        fail("XP WKN6 delayed deletion must preserve the verified private path and block reinstallation until retry")
    if not ordered(vendor,
               r'''CreateFileW(w "${NDIS620_FINAL_DIR}\$Wkn6Orphan.sys", i 0x80010000, i 0, p 0, i 3, i 0x02200000, p 0)''',
               "IntOp $1 $1 & 0x450", "StrCmp $1 0 0 vendor_close",
               "Push $R2", "Call un.KmdfSha256", "Pop $0",
               "StrCpy $0 $0 32", "StrCpy $1 $Wkn6Orphan 32 8", "StrCmp $0 $1 0 vendor_close",
               'StrCpy $Wkn6ReferenceLeaf "$Wkn6Orphan.sys"',
               "Call un.Wkn6VendorReferences", 'StrCmp $0 "clear" 0 vendor_close',
               "Call un.Wkn6CheckServiceInstances", "IfErrors vendor_close",
               "System::Call 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r0'",
               "StrCmp $0 0 0 vendor_close", "System::Call 'kernel32::CloseHandle(p R2) i .r0'",
               "GetFileAttributesW", "StrCmp $1 2 vendor_done", "StrCmp $1 3 vendor_done vendor_kept",
               "vendor_kept:", "Call un.Wkn6RemovalLog", "SetErrors") or \
            not ordered(orphan, "Call un.Wkn6CleanVendor", "IfErrors orphan_close_failed",
                    "advapi32::DeleteService(p R3)") or \
            not ordered(refs, r'GetShortPathNameW(w "${NDIS620_FINAL_DIR}\$Wkn6ReferenceLeaf"',
                        "PathFindFileNameW", "RegEnumKeyExW",
                    'lstrcmpiW(p r8, w "$Wkn6Orphan")', "StrCmp $0 0 vendor_refs_next",
                    '!insertmacro Wkn6VendorReference r7 "ImagePath"',
                    'StrCmp $Wkn6ReferenceLeaf "$Wkn6Orphan.sys" 0 vendor_refs_next_service',
                    '!insertmacro Wkn6VendorReference r7 "WkNdis6Image"', 'w "Parameters"',
                    '!insertmacro Wkn6VendorReference R2 "WkNdis6Image"') or \
            not ordered(ref_value, "RegQueryValueExW", "StrCmp $0 0 0 vendor_refs_failed",
                    'StrStrIW(p r9, w "$Wkn6ReferenceLeaf")', "StrStrIW(p r9, p r5)",
                    "ExpandEnvironmentStringsW", 'StrStrIW(p R0, w "$Wkn6ReferenceLeaf")',
                    "StrStrIW(p R0, p r5)", "StrCmp $4 0 0 vendor_refs_shared"):
        fail("XP WKN6 vendor removal must verify a plain unshared file, both service references, and absence before dropping its proof")
    if not ordered(loader,
                   r'CreateFileW(w "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader", i 0x80010000, i 0, p 0, i 3, i 0x02200000, p 0)',
                   "StrCmp $1 2 loader_done", "StrCmp $1 3 loader_done loader_kept",
                   "StrCpy $R2 $0", "GetFileType(p R2)", "GetFileInformationByHandle(p R2",
                   "IntOp $1 $1 & 0x450", "StrCmp $1 0 0 loader_close",
                   '"WkNdis6LoaderSha256" loader_bad_hash', "StrCmp $2 0 0 loader_bad_hash",
                   "StrLen $0 $8", "StrCmp $0 64 0 loader_bad_hash",
                   '"0123456789abcdef"', "StrCmpS $1 $3 loader_hash_advance",
                   "Push $R2", "Call un.KmdfSha256", "Pop $0", "StrCmp $0 $8 0 loader_close",
                   "StrCpy $Wkn6ReferenceLeaf $Wkn6OrphanLoader", "Call un.Wkn6VendorReferences",
                   'StrCmp $0 "clear" 0 loader_close', "Call un.Wkn6CheckServiceInstances",
                   "IfErrors loader_close", "ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13)",
                   "StrCmp $0 0 0 loader_close", "CloseHandle(p R2) i .r0",
                   r'GetFileAttributesW(w "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader")',
                   "StrCmp $0 -1 0 loader_kept", "StrCmp $1 2 loader_done",
                   "StrCmp $1 3 loader_done loader_kept", "loader_bad_hash:", "loader_close:",
                   "CloseHandle(p R2)", "loader_kept:", 'Push "Retained WKN6 loader copy',
                   "Call un.Wkn6RemovalLog", "SetErrors", "Return", "loader_done:", "ClearErrors") or \
            re.search(r"(?im)^\s*(?:Delete |Rename |RMDir )|::(?:DeleteFile|MoveFile)", loader):
        fail("XP WKN6 loader removal must check the full digest, references and instances before deleting through the held handle")
    if not ordered(removal, 'WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalReady" 1',
               '!insertmacro Wkn6Flush "${WKN6_ARP}" removal_retry', "Call un.Ndis620Take",
               'StrCmp $Ndis620Taken "gone" 0 removal_retry', "removal_forget:",
               '!insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallerId" removal_retry',
               '!insertmacro Wkn6Flush "${WKN6_ARP}" removal_retry',
               '!insertmacro DeleteKitValue "${WKN6_ARP}" "RemovalReady" removal_retry'):
        fail("XP WKN6 removal must keep the durable final-phase mark across partial Add or Remove Programs cleanup")
    if not ordered(orphan, '"Type" orphan_read_failed', '"Start" orphan_read_failed',
                   '"WkNdis6Conversion" orphan_read_failed', '"WkNdis6Image" orphan_read_failed',
                   "orphan_read_failed:", "StrCmp $2 13 orphan_unproven",
                   "StrCmp $2 234 orphan_unproven", "orphan_retry:", "SetErrors", "Return"):
        fail("XP WKN6 orphan cleanup must keep the record for retry when service ownership cannot be read")
    if '"WkNdis6Event" event_mark_failed' not in event or \
            not has(event, "StrCmp $1 0 0 event_close_unproven", "StrCmp $6 1 event_message",
                    "StrCmp $6 2 0 event_close_unproven") or \
            '"EventMessageFile"' not in event or \
            not has(event, "StrCmp $1 2 0 event_close_unproven") or \
            not has(event, "StrCmp $2 $3 0 event_close_unproven") or \
            'RegOpenKeyExW(p 0x80000002, w "${WKN6_EVENTS}", i 0, i 9, *p .R1)' not in event or \
            'RegDeleteKeyW(p R1, w "$Wkn6Orphan")' not in event or \
            not has(event, "event_flush:", "StrCpy $0 5",
                    "System::Call 'advapi32::RegFlushKey(p R1) i .r0'"):
        fail("XP WKN6 orphan removal must check the converter's Event Log mark and source before deletion")
    if not ordered(removal, "Call un.Wkn6Lock", '"DesktopRun" removal_retry',
                   "StrCmpS $0 $Wkn6Run 0 removal_skip", '"RemovalReady" removal_retry'):
        fail("embedded XP WKN6 rollback must match the run token under the removal lock")
    launcher = nsi_block(setup, "Function Wkn6RunSilentRemoval", "FunctionEnd")
    init = nsi_block(nsi_commands(t["wpasetup"]), "Function .onInit", "FunctionEnd")
    if not has(init, r'${GetOptions} $0 "/WKN6UNINSTALL" $1',
               "IfErrors wpa_install", 'StrCmp $1 "" 0 wpa_install', "Call Wkn6RunSilentRemoval") or \
            not ordered(launcher, r'WriteUninstaller "$PLUGINSDIR\WKN6UN.EXE"', "IfErrors launch_failed",
                    'StrCpy $1 " /WKN6RUN=$Wkn6Run"',
                    r"""ExecWait '"$PLUGINSDIR\WKN6UN.EXE" /S$1 /WKN6UNINSTALL _?=$PLUGINSDIR' $0""",
                    "IfErrors launch_failed", "Call Wkn6Leave", "SetErrorLevel $0", "Quit"):
        fail("XP WKN6 silent removal must wait for the executing uninstaller and return its status")


def run(t):
    problems = []
    for check in (check_oemsetup, check_wkndis95, check_installers, check_desktop_arp,
                  check_supplicant_gates, check_wpa_setup_dependencies, check_supplicant_xp,
                  check_ndis620_preflight, check_host, check_nt31_locks,
                  check_system_pointers, check_ndis620, check_ndis620_flush,
                  check_wkn6_vars, check_wkn6_install_log, check_wkn6_removal, check_ndis6_shortcuts):
        check(t, problems.append)
    return problems


def alter(t, key, old, new, count=1):
    if old not in t[key]:
        raise SystemExit("ndis_package: altered copy: %r not in %s" % (old, FILES[key]))
    u = dict(t)
    u[key] = t[key].replace(old, new, count)
    return u


ALTERED = (
    ("98 Route B adopt item missing", "nsi",
     '  CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Adopt network adapters.lnk" "$SYSDIR\\WKN51\\RDCADOPT.BAT"\r\n', ""),
    ("98 Route B release item missing", "nsi",
     '  CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Release network adapters.lnk" "$SYSDIR\\WKN51\\RDCRELSE.BAT"\r\n', ""),
    ("98 Route B batch closes without pause", "nsi", '  FileWrite $R1 "pause$\\r$\\n"\r\n', ""),
    ("98 Route B items not made on repair", "nsi",
     '    Call CreateNdis6Shortcuts\r\n    IfErrors ndis51_repair_failed\r\n', ""),
    ("98 Route B items kept by Uninstall", "nsi", '    !insertmacro RemoveNdis6Shortcuts /REBOOTOK\r\n', ""),
    ("98 Route B items kept by rollback", "nsi", '    !insertmacro RemoveNdis6Shortcuts ""\r\n', ""),
    ("98 Route B release link kept", "nsi",
     '  SetShellVarContext current\r\n  Delete "$SMPROGRAMS\\RDC WinWDM\\Adopt network adapters.lnk"\r\n'
     '  Delete "$SMPROGRAMS\\RDC WinWDM\\Release network adapters.lnk"\r\n',
     '  SetShellVarContext current\r\n  Delete "$SMPROGRAMS\\RDC WinWDM\\Adopt network adapters.lnk"\r\n'),
    ("WPA Setup missing its KMDF prerequisite", "wpamake", " installer/setup_kmdf.nsh", ""),
    ("native add-on planning skipped at install", "nsi", "    Call PlanNativeAddon\r\n", ""),
    ("repair skips retained host image check", "nsi", "          IfErrors repair_image\r\n", ""),
    ("WKN6 Enum is never checked", "wkn6setup", "    Call un.Wkn6CheckServiceInstances\r\n", ""),
    ("a missing WKN6 Enum blocks removal", "wkn6setup",
     "StrCmp $0 2 instances_clear", "StrCmp $0 2 instances_failed"),
    ("a WKN6 Enum Count is trusted without a type check", "wkn6setup",
     "StrCmp $1 4 0 instances_close", "Nop"),
    ("a positive WKN6 Enum Count is ignored", "wkn6setup",
     "StrCmp $2 0 0 instances_close", "Nop"),
    ("a listed WKN6 instance is ignored", "wkn6setup",
     "Goto instances_close\r\n    instances_metadata:", "Goto instances_metadata\r\n    instances_metadata:"),
    ("an unreadable WKN6 Enum list passes", "wkn6setup",
     "StrCmp $0 259 instances_empty\r\n    StrCmp $0 0 0 instances_close",
     "StrCmp $0 259 instances_empty\r\n    StrCmp $0 0 0 instances_empty"),
    ("an empty WKN6 Enum blocks removal", "wkn6setup",
     "StrCmp $0 259 instances_empty", "StrCmp $0 259 instances_close"),
    ("WKN6 refusal is not logged", "wkn6setup",
     "Push $Wkn6RemovalMessage\r\n    Call un.Wkn6RemovalLog", "Nop"),
    ("WKN6 install refusals skip the shared log", "wkn6setup",
     "Push $Wkn6RemovalMessage\r\n    Call Wkn6RemovalLog", "Nop"),
    ("WKN6 worker exit status is discarded", "wkn6setup", "SetErrorLevel $0", "SetErrorLevel 0"),
    ("WKN6 worker is launched via NSIS detachment", "wkn6setup", " _?=$PLUGINSDIR", ""),
    ("WKN6 cleanup runs outside the removal transaction", "wkn6setup",
     "  Call un.Wkn6CleanOrphans\r\n  IfErrors removal_retry\r\n", ""),
    ("WKN6 orphan cleanup accepts a foreign image leaf", "wkn6setup",
     'StrCmpS $0 "$Wkn6Orphan.sys" 0 orphan_unproven', "Nop"),
    ("WKN6 guard misses a per-package loader", "wkn6setup",
     "Call un.Wkn6LoaderLeaf\r\n  IfErrors service_path_identity", "Goto service_path_identity"),
    ("WKN6 orphan cleanup does not require the marked loader path", "wkn6setup",
     r'StrCmp $8 "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader" 0 orphan_unproven', "Nop"),
    ("WKN6 loader cleanup does not read its ownership digest", "wkn6setup",
     '"WkNdis6LoaderSha256" loader_bad_hash', '"OtherDigest" loader_bad_hash'),
    ("WKN6 loader cleanup hashes a different handle", "wkn6setup",
     "loader_hash:\r\n  StrCpy $2 \"SHA-256 could not be verified\"\r\n  Push $R2",
     "loader_hash:\r\n  StrCpy $2 \"SHA-256 could not be verified\"\r\n  Push $R3"),
    ("WKN6 loader cleanup omits its digest comparison", "wkn6setup",
     "StrCmp $0 $8 0 loader_close", "Nop"),
    ("WKN6 loader cleanup skips other services' references", "wkn6setup",
     "StrCpy $Wkn6ReferenceLeaf $Wkn6OrphanLoader\r\n  Call un.Wkn6VendorReferences",
     "StrCpy $0 clear"),
    ("WKN6 drops ownership without loader cleanup", "wkn6setup",
     "Call un.Wkn6CleanLoader\r\n  IfErrors orphan_close_failed", "Nop"),
    ("WKN6 cleans the loader before the Event Log source", "wkn6setup",
     "Call un.Wkn6CleanEvent\r\n  IfErrors orphan_close_failed\r\n"
     "  StrCpy $Wkn6OrphanFailure \"loader copy cleanup\"\r\n  Call un.Wkn6CleanLoader",
     "Call un.Wkn6CleanLoader\r\n  IfErrors orphan_close_failed\r\n  Call un.Wkn6CleanEvent"),
    ("WKN6 removes a vendor file without checking its image digest", "wkn6setup",
     "StrCmp $0 $1 0 vendor_close", "Nop"),
    ("WKN6 vendor removal follows a directory or reparse point", "wkn6setup",
     "IntOp $1 $1 & 0x450\r\n  StrCmp $1 0 0 vendor_close", "StrCpy $1 0"),
    ("WKN6 vendor removal overlooks a short path reference", "wkn6setup",
     "StrStrIW(p R0, p r5)", "StrStrIW(p R0, p R0)"),
    ("WKN6 vendor removal overlooks a service's ImagePath", "wkn6setup",
     '!insertmacro Wkn6VendorReference r7 "ImagePath"', "Nop"),
    ("WKN6 vendor removal overlooks another converted service's vendor image", "wkn6setup",
     '!insertmacro Wkn6VendorReference R2 "WkNdis6Image"', "Nop"),
    ("WKN6 drops service ownership after a failed vendor removal", "wkn6setup",
     "Call un.Wkn6CleanVendor\r\n  IfErrors orphan_close_failed", "Call un.Wkn6CleanVendor"),
    ("WKN6 deletes the uninstaller without recording the final removal phase", "wkn6setup",
     'WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalReady" 1\r\n  IfErrors removal_retry\r\n  removal_take:',
     'removal_take:'),
    ("WKN6 publishes the private uninstaller with replacement allowed", "wkn6setup",
     r'MoveFileExA(t "$Wkn6UninstallStage\WKN6UN.EXE", t "${WKN6_UNINSTALLER}", i 8)',
     r'MoveFileExA(t "$Wkn6UninstallStage\WKN6UN.EXE", t "${WKN6_UNINSTALLER}", i 9)'),
    ("WKN6 publishes an unflushed uninstaller", "wkn6setup",
     r'!insertmacro Ndis620FlushFile "$Wkn6UninstallStage\WKN6UN.EXE"', "Nop"),
    ("WKN6 considers an unreadable conversion mark foreign", "wkn6setup",
     '"WkNdis6Conversion" orphan_read_failed', '"WkNdis6Conversion" orphan_unproven'),
    ("WKN6 attempts to stop an orphan without checking for instances", "wkn6setup",
     'IfErrors stop_close_failed', 'Nop'),
    ("WKN6 refuses a proven XP orphan after stop error 1052", "wkn6setup",
     "StrCmp $5 1052 stop_unsupported", "StrCmp $5 1052 stop_close_failed"),
    ("WKN6 queues the public driver path for deletion", "wkn6setup",
     'MoveFileExW(w "${NDIS620_AWAY}", p 0, i 4)', 'MoveFileExW(w "${NDIS620_FINAL}", p 0, i 4)'),
    ("WKN6 queues a file before flushing its private path record", "wkn6setup",
     '!insertmacro Wkn6Flush "${WKN6_ARP}" queue_carrier_close', "Nop"),
    ("WKN6 event cleanup accepts an unchecked message file", "wkn6setup",
     "StrCmp $2 $3 0 event_close_unproven", "Nop"),
    ("WKN6 loses the Event Log receipt before flushing the deletion", "wkn6setup",
     "System::Call 'advapi32::RegFlushKey(p R1) i .r0'", "StrCpy $0 0"),
    ("the 6.20 build stages another image", "gui", '("WKNDIS6.SYS",out/"WKNDIS6.SYS")',
     '("WKNDIS6.SYS",out/"WKNDIS.SYS")'),
    ("the NT3 release omits the 6.20 layer", "release", '("WKNDIS6.SYS", "RDCCNG.SYS")', '("RDCCNG.SYS",)'),
    ("the base omits Windows 7 preflight", "nsi", '  Call PreflightWindows7\r\n', ''),
    ("preflight omits the installed host image check", "nsi", '        Call CheckInstalledHostImage\r\n        IfErrors earlier\r\n', '        IfErrors earlier\r\n'),
    ("preflight omits the checked NDIS paths", "nsi", '    Call Ndis620PreflightPaths\r\n', ''),
    ("preflight omits the installed NDIS parent check", "nsi", '      Call CheckInstalledNdisParent\r\n', ''),
    ("preflight skips checking an adapter image", "nsi", r'StrCpy $R8 "$INSTDIR\NDIS\WKNDIS31.SYS"', 'Nop'),
    ("the NDIS parent stage can overwrite", "nsi",
     r'CreateFileA(t r0, i 0x40000000, i 0, p 0, i 1,',
     r'CreateFileA(t r0, i 0x40000000, i 0, p 0, i 2,'),
    ("a failed 6.20 undo removes the parent", "nsi", '  Call Ndis620Undo\r\n  IfErrors cleanup_kept\r\n',
     '  Call Ndis620Undo\r\n'),

    ("the 6.20 layer placed over a file", "nsi", '  StrCmp $R1 1 0 apply_failed\r\n', ''),
    ("a replaced 6.20 layer taken for the kit's", "nsi", '  StrCmp $R1 $R6 0 settle_forget\r\n', ''),
    ("the 6.20 layer published before its pending record", "nsi", '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 1\r\n  IfErrors apply_failed\r\n', ''),
    ("the staged 6.20 copy recorded unchecked against the payload", "nsi", '  StrCmp $R1 $Ndis620Id 0 apply_failed\r\n', ''),
    ("the moved 6.20 layer recorded unchecked", "nsi",
     '  StrCpy $R0 $Ndis620File\r\n  Call Ndis620Identity\r\n  StrCmp $R1 $Ndis620Id 0 apply_failed\r\n', ''),
    ("the desktop 6.20 payload put in the XP branch", "nsi",
     '!else\r\n  File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"\r\n!endif',
     '!endif\r\n!ifdef NDIS620_TRANSACTION_ONLY\r\n  File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"\r\n!endif'),
    ("the 6.20 identity taken from the staged copy", "nsi", '  StrCpy $Ndis620Id "${NDIS620_PAYLOAD_ID}"\r\n', '  StrCpy $Ndis620Id ""\r\n'),
    ("a 6.20 copy not moved deleted under no record", "nsi", '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 4\r\n  IfErrors settle_unsure\r\n', ''),
    ("a 6.20 removal's private name over the staged copy's", "nsi",
     '    WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"\r\n', '    WriteRegStr HKLM "${ARP}" "Ndis620Stage" "$R7"\r\n'),
    ("the Windows 95 private-name check sharing reads", "nsi", '    Push 0\r\n    Call ${prefix}Ndis620IdentityShared\r\n',
     '    Push 1\r\n    Call ${prefix}Ndis620IdentityShared\r\n'),
    ("the wizard's copy not moved deleted under no record", "install",
     '!ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,r,r->stage)) return NDIS6_UNSURE;', '0) return NDIS6_UNSURE;'),
    ("the 6.20 state written whatever the private name's record", "nsi",
     '      WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"\r\n      IfErrors take_unrecorded\r\n',
     '      WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"\r\n'),
    ("a stopped 6.20 removal forgotten", "nsi", '  StrCmp $R5 3 settle_away\r\n', ''),
    ("the wizard's held copy deleted unchecked", "install",
     '    state=!ndis6OpenIdentity(h,&size,sha) ? NDIS6_UNSURE :\r\n          !r || (size==r->size && !strcmp(sha,r->sha)) ? NDIS6_OWNED : NDIS6_NONE;\r\n    deleting=state==NDIS6_OWNED && WkDeleteOpen(h);\r\n    CloseHandle(h);\r\n    if (deleting) return ndis6Absent(path)',
     '    state=NDIS6_OWNED;\r\n    deleting=state==NDIS6_OWNED && WkDeleteOpen(h);\r\n    CloseHandle(h);\r\n    if (deleting) return ndis6Absent(path)'),
    ("the wizard's part-written stage kept", "install", '    deleting=!ok && WkDeleteOpen(out);\r\n', '    deleting=FALSE;\r\n'),
    ("a staged name other than the kit's deleted", "nsi", '  StrCmp $R7 $R1 0 name_done\r\n', ''),
    ("the 6.20 staged name written over a file", "nsi", '  StrCmp $R1 1 0 apply_unstaged\r\n', ''),
    ("the 6.20 staged name not made new", "nsi",
     "  System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .R1'\r\n",
     "  System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 2, i 0x80, p 0) p .R1'\r\n"),
    ("the 6.20 private name taken over a file", "nsi", '  StrCmp $R1 1 0 take_unmade\r\n', ''),
    ("the 6.20 private path matched case sensitively", "nsi", '      StrCmp $R1 $R7 0 take_done\r\n',
     '      StrCmpS $R1 $R7 0 take_done\r\n'),
    ("failed NDIS record deletion skips layer undo", "nsi", '    Pop $2\r\n  cleanup_undo:\r\n',
     '    Pop $2\r\n    Goto cleanup_level_failed\r\n  cleanup_undo:\r\n'),
    ("NDIS companion extracted at its final name", "nsi", '  File "/oname=$NdisCompanionStage" "${source}"\r\n',
     '  File /oname=${leaf} "${source}"\r\n'),
    ("the wizard's staged name written over a file", "install",
     '    if (!ndis6Absent(ndis6Staged)) { ndis6Staged[0]=0; *why=ndis6StageThere; return FALSE; }\r\n', ''),
    ("the wizard's staged name not made new", "install",
     'out=CreateFileA(target,GENERIC_READ|GENERIC_WRITE|DELETE,0,NULL,CREATE_NEW,0,NULL);',
     'out=CreateFileA(target,GENERIC_READ|GENERIC_WRITE|DELETE,0,NULL,OPEN_ALWAYS,0,NULL);'),
    ("the wizard's private name taken over a file", "install", '    if (!ndis6Absent(away)) return ndis6Absent(path) ? NDIS6_NONE : NDIS6_UNSURE;\r\n', ''),
    ("the wizard's record's next version left", "install",
     '        if (kits<0 || (kits && remove(staged))) return NDIS6_UNSURE;\r\n', ''),
    ("the wizard's record's next version of another's deleted", "install",
     '        if (kits<0 || (kits && remove(staged))) return NDIS6_UNSURE;\r\n',
     '        if (kits<0 || remove(staged)) return NDIS6_UNSURE;\r\n'),
    ("the wizard's unreadable next version taken as another's", "install",
     '        if (kits<0 || (kits && remove(staged))) return NDIS6_UNSURE;\r\n',
     '        if (kits>0 && remove(staged)) return NDIS6_UNSURE;\r\n'),
    ("the wizard's next version with a leading zero taken", "install",
     "        if (size+1<n && text[size]=='0' && text[size+1]>='0' && text[size+1]<='9') continue;\r\n", ''),
    ("the wizard's next version taken by its head alone", "install",
     '    if (n<=head) return 1;\r\n', '    return 1;\r\n'),
    ("the wizard's next version's hash taken short", "install",
     '"0123456789ABCDEF",64,64,&end)', '"0123456789ABCDEF",1,64,&end)'),
    ("the wizard's clean-up leaving the next version", "install",
     '            if (kits<0 || (kits && remove(next))) return FALSE;\r\n', ''),
    ("a 6.20 layer too large to hash taken as unreadable", "nsi",
     '  ${OrIf} $R3 > 8388608\r\n', ''),
    ("a 6.20 layer of 4 GiB or more read by its low size word", "nsi",
     '  ${ElseIf} $R5 != 0\r\n  ${OrIf} $R3 < 0\r\n', '  ${ElseIf} $R3 < 0\r\n'),
    ("a 6.20 layer whose size cannot be read taken as too large", "nsi",
     '  ${If} $R3 == -1\r\n  ${AndIf} $R4 != 0\r\n', '  ${If} 1 == 0\r\n  ${AndIf} $R4 != 0\r\n'),
    ("the NT private-name check hashing the held file by its low size word", "nsi",
     '      Call ${prefix}Ndis620HeldId\r\n      Pop $2\r\n',
     '      Call ${prefix}KmdfSha256\r\n      Pop $2\r\n'),
    ("queued paths bypass the matcher", "pending_renames",
     '    !insertmacro ${paths}\r\n', '    Goto q_next\r\n'),
    ("embedded rollback skips the child run token check", "wkn6setup",
     '    StrCmpS $0 $Wkn6Run 0 removal_skip\r\n', ''),
    ("a 6.20 size read with a stale error", "nsi",
     "  System::Call 'kernel32::SetLastError(i 0)'\r\n  System::Call 'kernel32::GetFileSize(p R2, *i .R5)",
     "  System::Call 'kernel32::GetFileSize(p R2, *i .R5)"),
    ("a 6.20 layer of 2 to 4 GiB hashed", "nsi", '  ${OrIf} $R3 < 0\r\n', ''),
    ("a Windows 95 unowned entry claimed by maintenance", "nsi",
     '    ${If} $3 != 1\r\n    ${AndIf} $2 S== $NdisLevel\r\n', '    ${If} 1 == 0\r\n    ${AndIf} $2 S== $NdisLevel\r\n'),
    ("the wizard's record written over another's file", "install",
     'f=CreateFileA(temporary,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);',
     'f=CreateFileA(temporary,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);'),
    ("the 6.20 record dropped before its staged copy", "nsi",
     '  Call Ndis620DiscardOne\r\n  StrCmp $R0 1 0 undo_failed\r\n!ifndef NDIS620_TRANSACTION_ONLY',
     '  !insertmacro DeleteKitValue "${ARP}" "Ndis620" undo_failed\r\n!ifndef NDIS620_TRANSACTION_ONLY'),
    ("the wizard's record of another scratch name read", "install",
     'return !stricmp(stage,state==NDIS6_REMOVING ? NDIS6_AWAY_NAME : NDIS6_STAGE_NAME);', 'return TRUE;'),
    ("a staged copy still there not taken as proof", "nsi", '  StrCmp $R1 $R6 0 settle_check\r\n  ; The move was not made',
     '  Goto settle_check\r\n  ; The move was not made'),
    ("an unreadable 6.20 record taken as none", "nsi", '  ${ElseIf} $2 != 2\r\n    ClearErrors\r\n    Goto ${unreadable}\r\n', ''),
    ("the 6.20 layer deleted by its private name on NT", "nsi",
     "        System::Call 'ntdll::NtSetInformationFile(p R0, *l 0, *i 1, i 1, i 13) i .r2'\r\n",
     "        Delete \"$R7\"\r\n        StrCpy $2 0\r\n"),
    ("the 6.20 layer deleted unchecked at its private name", "nsi",
     '    ${ElseIf} $R1 != $Ndis620TakeId\r\n      StrCpy $Ndis620Taken "none"\r\n', ''),
    ("a stopped 6.20 removal not put back", "nsi", '  Rename "$R7" "$Ndis620File"\r\n  IfErrors settle_unsure settle_check\r\n',
     '  Goto settle_unsure\r\n'),
    ("the wizard's 6.20 layer deleted by its path", "install", '        deleting=state==NDIS6_OWNED && WkDeleteOpen(h);\r\n',
     '        deleting=state==NDIS6_OWNED && !remove(away);\r\n'),
    ("the wizard's 6.20 removal unrecorded", "install",
     '(mark && !ndis6WriteRecord(ndisdir,mark,NDIS6_REMOVING,r,NDIS6_AWAY_NAME))', '0'),
    ("the wizard's undo deleting a layer it did not move", "install", '    } else if (read && ndis6Moved) {\r\n', '    } else if (read) {\r\n'),
    ("the wizard's unreadable record taken as malformed", "install",
     '    if (read==NDIS6_UNREADABLE) return NDIS6_UNSURE;\r\n', ''),
    ("the 6.20 record dropped with the layer kept", "nsi", '  StrCmp $Ndis620Taken "kept" remove_failed\r\n', '  StrCmp $Ndis620Taken "kept" remove_forget\r\n'),
    ("the 6.20 layer taken away before the level", "nsi", '      Call Ndis620Finish\r\n', ''),
    ("a failed save keeping the 6.20 layer", "nsi",
     '    ; A committed placement has already cleared Ndis620Started.\r\n    Call Ndis620Undo\r\n',
     '    ; A committed placement has already cleared Ndis620Started.\r\n'),
    ("the 6.20 level kept with the NDIS layer removed", "nsi", '  Call Ndis620ResetLevel\r\n  IfErrors failed\r\n', ''),
    ("the 6.20 layer on Windows 2000", "nsi", '  ${If} ${IsWinNT4}\r\n    StrCpy $Ndis620Folder', '  ${If} ${IsNT}\r\n    StrCpy $Ndis620Folder'),
    ("the 6.20 layer left by the uninstaller", "nsi", '  Call un.Ndis620Remove\r\n', ''),
    ("a replaced 6.20 layer taken by the wizard", "install", '    return found.size==r->size && !strcmp(found.sha,r->sha) ?', '    return 1 ?'),
    ("a part-written 6.20 copy left by the discard", "nsi", '  StrCmp $R1 "" one_none\r\n', '  StrCmp $R1 $R6 0 one_none\r\n'),
    ("the wizard's part-written copy left by the discard", "install", '    switch (ndis6DeleteHeld(staged,NULL)) {\r\n',
     '    switch (ndis6DeleteHeld(staged,r)) {\r\n'),
    ("a Windows 95 entry of another text taken by Uninstall", "nsi", '      ${If} $1 == 1\r\n        ClearErrors\r\n',
     '      ${If} 1 == 1\r\n        ClearErrors\r\n'),
    ("a Windows 95 change recording the new text alone", "nsi",
     '      StrCpy $2 "$2|$NdisLevel"\r\n', '      StrCpy $2 $NdisLevel\r\n'),
    ("a Windows 95 record joining an entry it does not own", "nsi", '    ${If} $3 == 1\r\n    ${AndIf} $2 S!= $NdisLevel\r\n',
     '    ${If} 1 == 1\r\n    ${AndIf} $2 S!= $NdisLevel\r\n'),
    ("a record of another identity form taken", "nsi", '  Call ${prefix}Ndis620IdForm\r\n  StrCmp $R0 1 0 settle_forget\r\n', ''),
    ("the WDM raise skipped in maintenance", "nsi",
     '  Call ConfigureMaintenanceComponents\r\n!ifdef WITH_NDIS\r\n', '  Call ConfigureMaintenanceComponents\r\n!ifdef WITH_NDIS_NOT\r\n'),
    ("the WDM raise keyed on the opt-in", "nsi", '    ${AndIf} $WdmValue < 0x120\r\n', '    ${AndIf} $Approximate != 1\r\n'),
    ("the text written not recorded for Windows 95", "nsi",
     '      WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"\r\n', '      WriteRegDWORD HKLM "${ARP}" "NdisMaxLevelWritten" 1\r\n'),
    ("a 6.20 layer put back unchecked", "nsi", '  IfErrors settle_unsure settle_check\r\n', '  IfErrors settle_unsure settle_owned\r\n'),
    ("the wizard's 6.20 layer put back unchecked", "install",
     '        switch (ndis6Matches(layer,r)) {\r\n        case NDIS6_OWNED: break;\r\n        case NDIS6_NONE: return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;\r\n',
     '        switch (NDIS6_OWNED) {\r\n        case NDIS6_OWNED: break;\r\n        case NDIS6_NONE: return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;\r\n'),
    ("the 6.20 copy written before its intent", "nsi", '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 4\r\n  IfErrors apply_failed\r\n  ; The record on the disk before',
     '  ; The record on the disk before'),
    ("the wizard's copy written before its intent", "install",
     '    if (!ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,&payload,stage)) return FALSE;\r\n', ''),
    ("the wizard's 6.20 layer over a file", "install", '    if (!access(layer,0)) { *why=ndis6There; return FALSE; }\r\n', ''),
    ("the wizard's 6.20 layer published before its record", "install", '    if (!ndis6WriteRecord(ndisdir,mark,placed.state,&placed,stage)) return FALSE;\r\n', ''),
    ("the wizard's staged copy recorded unchecked", "install", '    if (ndis6Matches(ndis6Staged,&ndis6StagedId)!=NDIS6_OWNED) return FALSE;\r\n', ''),
    ("the wizard's failed 6.20 undo still removes its parent", "install",
     '    if (!ndis6Undo(dir,ndis6Started))\r\n        return error(w,"A kit file is still in use. The kit files were retained.',
     '    if (0)\r\n        return error(w,"A kit file is still in use. The kit files were retained.'),
    ("the wizard's 6.20 level kept with the NDIS layer removed", "service",
     "        if (!value && i==1) value=0x501;\r\n", ""),
    ("the 6.20 layer not staged", "gui", ',\r\n             ("WKNDIS6.SYS",out/"WKNDIS6.SYS")', ''),
    ("the helper's left service not told apart", "wpasvc", "left ? 3 : exists ? 4 : 2", "exists ? 4 : 2"),
    ("the helper's collision not told apart", "wpasvc", "left ? 3 : exists ? 4 : 2", "left ? 3 : 2"),
    ("a service of the name removed by the rollback", "wpasetup", '    StrCmp $0 4 0 failed\r\n    StrCpy $Registered 0\r\n', '    StrCmp $0 4 0 failed\r\n'),
    ("an existing service not refused", "wpasetup", '    StrCmp $3 0 0 svc_there\r\n', ''),
    ("unreadable services taken as none", "wpasetup", '    StrCmp $2 1060 svc_none svc_unread\r\n', '    Goto svc_none\r\n'),
    ("any open failure taken as the image gone", "wpasetup", '    StrCmp $3 3 svc_gone_file\r\n    Goto svc_identity_unread\r\n',
     '    Goto svc_gone_file\r\n'),
    ("an unread image taken as another's", "wpasetup", '  StrCmp $6 0 svc_identity_unread\r\n  System::Call \'kernel32::CreateFileA',
     '  StrCmp $6 0 svc_identity_bad\r\n  System::Call \'kernel32::CreateFileA'),
    ("this install's program unread taken as another's", "wpasetup",
     '    StrCmp $3 3 svc_identity_bad\r\n    Goto svc_identity_unread\r\n', '    Goto svc_identity_bad\r\n'),
    ("the image's spelling not recorded", "wpasetup", '    WriteRegStr HKLM "${ARP}" "ServiceImage" "$R1"\r\n', ''),
    ("the spelling's failed record not logged", "wpasetup", '    ${If} ${Errors}\r\n      DetailPrint "The service', '    ${If} 1 == 0\r\n      DetailPrint "The service'),
    ("the recorded spelling not read", "wpasetup", '  StrCmp $R1 $8 svc_ours svc_foreign\r\n', '  Goto svc_foreign\r\n'),
    ("a lossy spelling compared", "wpasetup", '  StrCmp $3 0 svc_spelled\r\n', '  Goto svc_spelled\r\n'),
    ("an INF record write not marked", "wpasetup", '  StrCpy $RecordBad 1\r\n', ''),
    ("a retry offered on an incomplete INF record", "wpasetup", '    StrCmp $RecordBad 1 keep_manual\r\n', ''),
    ("a retry offered without the layout", "wpasetup", '  IfErrors failed\r\n  StrCpy $LayoutOk 1\r\n', '  StrCpy $LayoutOk 1\r\n  IfErrors failed\r\n'),
    ("the kit folder named for removal", "wpasetup", '    ${If} $MadeRoot == 1\r\n      !insertmacro LeftFolder "$INSTDIR"\r\n    ${EndIf}\r\n    ${If} $0', '    ${If} 1 == 1\r\n      !insertmacro LeftFolder "$INSTDIR"\r\n    ${EndIf}\r\n    ${If} $0'),
    ("a foreign service named for removal", "wpasetup", '    ${If} $SvcOwned == 1\r\n      !insertmacro LeftAdd', '    ${If} 1 == 1\r\n      !insertmacro LeftAdd'),
    ("an absent service left owned", "wpasetup", '    StrCpy $SvcOk 1\r\n    StrCpy $SvcOwned 0\r\n    Goto svc_manager', '    StrCpy $SvcOk 1\r\n    Goto svc_manager'),
    ("the copy recorded before it is made", "wpasetup", '        StrCmp $0 0 keep_copy\r\n        StrCpy $IdPath "$Retry"',
     '        StrCpy $IdPath "$Retry"'),
    ("the 9x retry copy's creation time left in UTC", "wpasetup",
     "    System::Call 'kernel32::FileTimeToLocalFileTime(i r4, i r4) i .r3'\r\n", ""),
    ("a failed 9x creation time conversion used as an identity", "wpasetup",
     '    ${If} $3 == 0\r\n      StrCpy $IdValue ""\r\n      Goto id_free\r\n    ${EndIf}\r\n', ""),
    ("the copy's identity not recorded", "wpasetup", '        WriteRegStr HKLM "${ARP}" "RetryId" "$IdValue"\r\n', ''),
    ("a copy without its identity owned", "wpasetup", '          ${AndIf} $IdValue == $RetryIdRec\r\n', ''),
    ("the copy published without its identity", "wpasetup",
     '      ${OrIf} $IdValue != $RetryIdRec\r\n        StrCpy $RetryKept 3\r\n        StrCpy $CleanupReason "Could not verify the recorded identity of $Retry."\r\n        Goto keep\r\n      ${EndIf}\r\n      ClearErrors',
     '      ${OrIf} 1 == 0\r\n        StrCpy $RetryKept 3\r\n        StrCpy $CleanupReason "Could not verify the recorded identity of $Retry."\r\n        Goto keep\r\n      ${EndIf}\r\n      ClearErrors'),
    ("an unrecorded copy left", "wpasetup", '  keep_copy_ours:\r\n    ; this install\'s copy, never recorded: taken away, or named\r\n    Delete "$Retry"\r\n',
     '  keep_copy_ours:\r\n'),
    ("a failed handoff publishing the copy", "wpasetup", '  retry_handoff:\r\n    StrCpy $RetryKept 2\r\n', '  retry_handoff:\r\n'),
    ("a finished install told to restore its INF", "wpasetup", '    ${If} $Rollback == 1\r\n    ${AndIf} $InfBackup == 1\r\n',
     '    ${If} $InfBackup == 1\r\n'),
    ("a finished install's INF copy not listed", "wpasetup", '      !insertmacro LeftFile "$Prog\\$InfName.BAK"\r\n', ''),
    ("an unreadable folder left unnamed", "wpasetup", '  ${ElseIf} $2 != 0\r\n    !insertmacro LeftAdd "${path} (could not be read', '  ${ElseIf} 1 == 0\r\n    !insertmacro LeftAdd "${path} (could not be read'),
    ("the leftovers in one unbounded message", "wpasetup", '  ${If} $2 > 600\r\n', '  ${If} 1 == 0\r\n'),
    ("the shortcut left unnamed", "wpasetup", '    !insertmacro LeftFile "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"\r\n', ''),
    ("a made WPA folder left unnamed", "wpasetup", '      !insertmacro LeftFolder "$INSTDIR\\WPA"\r\n', ''),
    ("a known service not owned", "wpasetup", '  svc_ours:\r\n  StrCpy $SvcOwned 1\r\n', '  svc_ours:\r\n'),
    ("a removed service still owned", "wpasetup", '  StrCpy $SvcOk 1\r\n  StrCpy $SvcOwned 0\r\n', '  StrCpy $SvcOk 1\r\n'),
    ("the collision not recorded", "wpasetup", '    WriteRegDWORD HKLM "${ARP}" "ServiceForeign" 1\r\n', ''),
    ("the collision's record failure unmarked", "wpasetup", '      StrCpy $RecordBad 1\r\n    Goto failed\r\n', '    Goto failed\r\n'),
    ("the collision not read by the retry", "wpasetup", '    StrCmp $0 1 0 +2\r\n      StrCpy $Registered 0\r\n', ''),
    ("an unread collision record let through", "wpasetup", '    svc_record_unread:\r\n', '    Goto svc_record_ok\r\n    svc_record_unread:\r\n    svc_record_ok:\r\n'),
    ("a marked-for-delete service not a collision", "wpasvc", " || error == ERROR_SERVICE_MARKED_FOR_DELETE", ""),
    ("another's retry copy taken", "wpasetup", '      ${If} $0 == "$Retry"\r\n', '      ${If} 1 == 1\r\n'),
    ("another's retry copy overwritten", "wpasetup", '        StrCmp $RetryKept 3 keep_conflict\r\n', ''),
    ("the retry copy's ownership not recorded", "wpasetup", '        WriteRegStr HKLM "${ARP}" "RetryCopy" "$Retry"\r\n', ''),
    ("the original retired before the entry moves", "wpasetup", """      WriteRegStr HKLM "${ARP}" "UninstallString" '"$Retry"'\r\n""", ''),
    ("the moved entry not read back", "wpasetup", """      StrCmp $0 '"$Retry"' 0 retry_handoff\r\n""", ''),
    ("an unreadable retry record taken as another's", "wpasetup", '      IfErrors keep\r\n      ${If} $0 == "$Retry"', '      ${If} $0 == "$Retry"'),
    ("a foreign service left owned", "wpasetup", '  StrCpy $SvcOk 1\r\n  StrCpy $SvcOwned 0\r\n  svc_free:', '  StrCpy $SvcOk 1\r\n  svc_free:'),
    ("the identity read without its access", "wpasetup", "CreateFileW(i r7, i 0x80,", "CreateFileW(i r7, i 0,"),
    ("a folder's removal by RMDir", "wpasetup", "  StrCmp $1 0 0 rm_done\r\n  StrCmp $5 2 rm_done\r\n  StrCmp $5 3 rm_done\r\n",
     "  Goto rm_done\r\n"),
    ("a made folder unread taken as gone", "wpasetup", '        Push "$INSTDIR"\r\n        Call ${prefix}FolderKind\r\n        Pop $0\r\n        StrCmp $0 0 +2\r\n',
     '        Push "$INSTDIR"\r\n        Call ${prefix}FolderKind\r\n        Pop $0\r\n        StrCmp $0 1 0 +2\r\n'),
    ("the kept INF copy not named", "wpasetup", '        "$Prog\\$InfName.BAK holds the original', '        "$Prog\\$InfName.BAK may hold the original'),
    ("a 9x deletion queued unchecked", "wpasetup", '  ${IfNot} ${IsNT}\r\n    Goto del_done\r\n  ${EndIf}\r\n', ''),
    ("a 9x folder queued unchecked", "wpasetup", '  ${IfNot} ${IsNT}\r\n    Goto rm_failed\r\n  ${EndIf}\r\n',
     '  ${IfNot} ${IsNT}\r\n    RMDir /REBOOTOK "$RmPath"\r\n    Goto rm_done\r\n  ${EndIf}\r\n'),
    ("the helper's rollback result unread", "wpasvc", "if (!ok && created && !DeleteService(service)) left = 1;",
     "if (!ok && created) DeleteService(service);"),
    ("a service the helper left not removed", "wpasetup",
     '    StrCpy $Registered 1\r\n    ExecWait', '    ExecWait'),
    ("the door's file not read", "wpasetup", '    Call ExtractDoor\r\n    IfErrors failed\r\n',
     '    Call ExtractDoor\r\n'),
    ("the XP door's machine not checked", "wpasetup", "    StrCmp $DoorOk 1 0 bad_pair\r\n", ""),
    ("an unsupported native architecture accepted", "wpasetup", "StrCmp $0 9 0 wrong_machine", "StrCmp $0 9 0 xp_folder"),
    ("a missing XP door INF accepted", "wpasetup", "    Call ExtractDoorInf\r\n    IfErrors bad_pair\r\n",
     "    Call ExtractDoorInf\r\n"),
    ("the 9x door's file not read", "wpasetup", '    File "../build/WKNWPA.VXD"\r\n    IfErrors failed\r\n',
     '    File "../build/WKNWPA.VXD"\r\n'),
    ("the 98 door INF not placed in INF", "wpasetup", '      Call PlaceSystemInf\r\n      StrCmp $InfOk 1 0 failed\r\n', ''),
    ("the 98 door INF placed on ME too", "wpasetup", '    ${OrIf} $LevelSystem == "WIN98SE"\r\n      Call PlaceSystemInf',
     '    ${OrIf} $LevelSystem == "WIN98SE"\r\n    ${OrIf} $LevelSystem == "WINME"\r\n      Call PlaceSystemInf'),
    ("the 98 door INF overwrites another's", "wpasetup", 't "$WINDIR\\INF\\WKNWPA.INF", i 1) i .r0', 't "$WINDIR\\INF\\WKNWPA.INF", i 0) i .r0'),
    ("the 98 door INF's record write unread", "wpasetup", '  IfErrors sys_record\r\n  Call DropDriverIndex', '  Call DropDriverIndex'),
    ("the 98 driver index kept after placing", "wpasetup", '  IfErrors sys_record\r\n  Call DropDriverIndex\r\n',
     '  IfErrors sys_record\r\n'),
    ("another's INF in INF deleted", "wpasetup", '      ${If} $IdValue == $SysInfId\r\n      ${AndIf} $InfDoor == 1\r\n        !insertmacro DeleteWpaFile',
     '      ${If} $IdValue == $SysInfId\r\n        !insertmacro DeleteWpaFile'),
    ("an unread INF in INF taken as another's", "wpasetup", '        Goto keep\r\n      ${Else}\r\n        DetailPrint "$WINDIR',
     '      ${Else}\r\n        DetailPrint "$WINDIR'),
    ("an unread SystemInfId taken as none", "wpasetup", '      StrCmp $SysInfId "" keep\r\n', ''),
    ("an unreadable INF in INF passed over", "wpasetup", '    Pop $0\r\n    ${If} $0 != 0\r\n', '    Pop $0\r\n    ${If} $0 == 1\r\n'),
    ("an existing INF in INF not checked", "wpasetup", '    Call DoorInfCheck\r\n    StrCmp $InfDoor 1 0 sys_other\r\n', ''),
    ("the 98 door INF placed twice", "wpasetup", '      Call PlaceSystemInf\r\n', '      Call PlaceSystemInf\r\n      Call PlaceSystemInf\r\n'),
    ("the INF in INF deleted unchecked", "wpasetup", '  ${If} $SysInfId != ""\r\n    Push "$WINDIR',
     '  Delete $WINDIR\\INF\\WKNWPA.INF\r\n  ${If} $SysInfId != ""\r\n    Push "$WINDIR'),
    ("the INF in INF deleted by DeleteFileA", "wpasetup", '  ${If} $SysInfId != ""\r\n    Push "$WINDIR',
     '  System::Call \'kernel32::DeleteFileA(t "$WINDIR\\INF\\WKNWPA.INF")\'\r\n  ${If} $SysInfId != ""\r\n    Push "$WINDIR'),
    ("the 98 door INF placed outside the gate", "wpasetup", '  ${If} $Door == "WKNWPAP"\r\n  ${AndIf} $XpFamily != 1\r\n',
     '  call placesysteminf\r\n  ${If} $Door == "WKNWPAP"\r\n  ${AndIf} $XpFamily != 1\r\n'),
    ("the 98 door INF extracted into INF", "wpasetup", '    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\r\n',
     '    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\r\n    SetOutPath "$WINDIR\\INF"\r\n    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"\r\n'),
    ("the driver index's error left set", "wpasetup", '    ${EndIf}\r\n  ${EndIf}\r\n  ClearErrors\r\nFunctionEnd', '    ${EndIf}\r\n  ${EndIf}\r\nFunctionEnd'),
    ("the driver index dropped on any system", "wpasetup", 'Function ${prefix}DropDriverIndex\r\n  ${If} $LevelSystem == "WIN98"\r\n',
     'Function ${prefix}DropDriverIndex\r\n  ${If} 1 == 1\r\n'),
    ("the 98 door INF's record unread", "wpasetup", '  ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"\r\n', ''),
    ("the 98 door INF left unnamed", "wpasetup", '          !insertmacro LeftFile "$WINDIR\\INF\\WKNWPA.INF"\r\n', ''),
    ("the door INF check's error left set", "wpasetup", '  door_inf_done:\r\n  ClearErrors\r\n', '  door_inf_done:\r\n'),
    ("the INF in INF's removal taken unread", "wpasetup", '        StrCmp $0 0 0 keep\r\n', ''),
    ("the index kept on a retry after the INF went", "wpasetup", '      ; gone already (a retry after its deletion): the index still dropped\r\n      Call ${prefix}DropDriverIndex\r\n', ''),
    ("an unverified INF in INF left unnamed", "wpasetup",
     '          !insertmacro LeftAdd "$WINDIR\\INF\\WKNWPA.INF (could not be told from another\'s: inspect it)"\r\n        ${EndIf}\r\n      ${EndIf}\r\n    ${ElseIf}',
     '        ${EndIf}\r\n      ${EndIf}\r\n    ${ElseIf}'),
    ("an unread receipt's INF left unnamed", "wpasetup", '    ${ElseIf} $InInstaller != 1\r\n      ; a record whose SystemInfId',
     '    ${ElseIf} 1 == 0\r\n      ; a record whose SystemInfId'),
    ("a stale record taken as an install", "wpasetup", '  StrCmp $2 "" init_done in_use', '  Goto in_use'),
    ("a stale record that names an uninstaller taken as stale", "wpasetup", '  StrCmp $2 "" init_done in_use', '  Goto init_done'),
    ("an unreadable record let through", "wpasetup", '    Goto refuse\r\n  in_use:', '    Goto init_done\r\n  in_use:'),
    ("a queued folder itself missed", "wpasetup", '    StrCmp $7 "$Prog" q_hit\r\n', ''),
    ("any value type scanned as the queue", "pending_renames", '  StrCmp $3 7 0 q_unread_free\r\n', ''),
    ("a made folder left without a word", "wpasetup", '    !insertmacro QueueMadeFolder "$INSTDIR"\r\n', ''),
    ("a made folder's queueing unread", "wpasetup", '    ${If} $0 == 0\r\n      MessageBox', '    ${If} 1 == 0\r\n      MessageBox'),
    ("an unreadable listing taken as ours", "wpasetup", '    StrCmp $5 3 rm_done\r\n    Goto rm_failed\r\n',
     '    StrCmp $5 3 rm_done\r\n    Goto rm_done\r\n'),
    ("a failed listing taken as its end", "wpasetup", '  StrCmp $5 18 0 rm_failed\r\n', ''),
    ("a leftover not queued taken as ours", "wpasetup", '    StrCmp $QHit 1 rm_next\r\n', '    Goto rm_next\r\n'),
    ("a queued file not recorded", "wpasetup", '  StrCpy $QList "$QList|$DelPath"\r\n', ''),
    ("a queued folder not recorded", "wpasetup", '  StrCpy $QList "$QList|$RmPath"\r\n', ''),
    ("the retry's copy not made", "wpasetup", '        StrCmp $0 0 keep_copy\r\n', ''),
    ("the retry's copy not offered", "wpasetup", '      StrCpy $0 "$Retry"\r\n', '      StrCpy $0 "$Unin\\UNINST.EXE"\r\n'),
    ("the retry's copy left behind", "wpasetup", '    !insertmacro DeleteWpaFile "${prefix}" "$Retry"\r\n', ''),
    ("a retry run without its copy", "wpasetup", '            StrCpy $RetryKept 1\r\n          ${EndIf}\r\n        ${ElseIf} $VsState != 2', '          ${EndIf}\r\n        ${ElseIf} $VsState != 2'),
    ("the queued shortcut missed", "wpasetup", '    StrCmp $7 "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk" q_hit\r\n', ''),
    ("the queue read after the folder's checks", "wpasetup",
     '  StrCmp $XpFamily 1 0 +3\r\n    StrCpy $Prog "$INSTDIR"\r\n    StrCpy $Unin "$INSTDIR"\r\n',
     '  StrCmp $XpFamily 1 0 +3\r\n    StrCpy $Prog "$INSTDIR"\r\n    StrCpy $Unin "$INSTDIR"\r\n  Goto not_queued\r\n'),
    ("an unreadable record taken as stale", "wpasetup", '  StrCmp $VsState 0 0 arp_unread\r\n', ''),
    ("an unreadable startup value taken as absent", "wpasetup", '  StrCmp $VsState 2 0 in_use\r\n',
     '  StrCmp $VsState 0 in_use\r\n'),
    ("an unreadable entry value taken as absent", "wpasetup",
     '  ${ElseIf} $VsState != 2\r\n    StrCpy $1 1\r\n', ''),
    ("an unreadable INF record taken as absent", "wpasetup",
     '        IfErrors keep\r\n      ${ElseIf} $VsState != 2\r\n        StrCpy $CleanupReason "Could not check InfPlaced in the supplicant uninstall record."\r\n        Goto keep\r\n', '        IfErrors keep\r\n'),
    ("a value's status not its own", "wpasetup", "  StrCpy $VsState $2\r\n", "  StrCpy $VsState 2\r\n"),
    ("the finished install's backup record unread", "wpasetup",
     '      WriteRegDWORD HKLM "${ARP}" "InfBackup" 0\r\n      ${If} ${Errors}\r\n',
     '      WriteRegDWORD HKLM "${ARP}" "InfBackup" 0\r\n      ${If} 1 == 0\r\n'),
    ("a dead entry left when the record stays", "wpasetup",
     '    ; the entry, at least, cleared: what is left is a record a new\r\n    ; install deletes\r\n    StrCpy $1 0\r\n'
     '    !insertmacro DropArpValue "${prefix}" DisplayName\r\n    !insertmacro DropArpValue "${prefix}" UninstallString\r\n', ''),
    ("the INF copy's record cleared before it goes", "wpasetup",
     '        !insertmacro DeleteWpaFile "${prefix}" "$Prog\\$InfName.BAK"\r\n        ClearErrors\r\n'
     '        WriteRegDWORD HKLM "${ARP}" "InfBackup" 0\r\n',
     '        ClearErrors\r\n        WriteRegDWORD HKLM "${ARP}" "InfBackup" 0\r\n'
     '        !insertmacro DeleteWpaFile "${prefix}" "$Prog\\$InfName.BAK"\r\n'),
    ("a refused folder left without a word", "wpasetup",
     '    RMDir "$INSTDIR"\r\n    ${If} ${FileExists} "$INSTDIR\\*.*"\r\n', '    RMDir "$INSTDIR"\r\n    ${If} 1 == 0\r\n'),
    ("a failed install not marked as one", "wpasetup", '    WriteRegDWORD HKLM "${ARP}" "Rollback" 1\r\n', ''),
    ("a retry not read as a rollback", "wpasetup", '  ReadRegDWORD $Rollback HKLM "${ARP}" "Rollback"\r\n', ''),
    ("the INF's copy not recorded", "wpasetup", '  WriteRegDWORD HKLM "${ARP}" "InfBackup" 1\r\n', ''),
    ("the INF put back but not recorded", "wpasetup",
     '        WriteRegDWORD HKLM "${ARP}" "InfBackup" 0\r\n        StrCpy $CleanupReason "Could not clear InfBackup in the supplicant uninstall record."\r\n        IfErrors keep\r\n', ''),
    ("the placed INF not recorded", "wpasetup", '  WriteRegStr HKLM "${ARP}" "InfPlaced" "$InfName"\r\n', ''),
    ("the XP layout taken after the record", "wpasetup", '  ; the XP family: its own folder',
     '  ReadRegStr $0 HKLM "${ARP}" "InstallLocation"\r\n  ; the XP family: its own folder'),
    ("a publication write unread", "wpasetup",
     '  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"\r\n  IfErrors failed\r\n',
     '  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"\r\n'),
    ("a queued removal not looked for", "wpasetup", '  Call QueuedHere\r\n', ''),
    ("an unreadable queue taken as empty", "pending_renames",
     '  q_unread_key:\r\n  StrCpy $QueuedHit ${unreadable}\r\n', '  q_unread_key:\r\n'),
    ("the service image read as ANSI", "wpasetup", "QueryServiceConfigW", "QueryServiceConfigA"),
    ("a service image with arguments taken", "wpasetup", '    StrCmp $3 34 svc_foreign\r\n', ''),
    ("a lossy image path compared", "wpasetup", '  svc_lossy:\r\n  StrCpy $R1 ""\r\n', '  svc_lossy:\r\n'),
    ("a folder's queued removal unread", "wpasetup", '  StrCmp $1 0 rm_failed\r\n  StrCpy $Pending 1', '  StrCpy $Pending 1'),
    ("a folder left taken as removed", "wpasetup", '      StrCmp $RmFailed "" 0 keep\r\n', ''),
    ("the shortcut's removal unread", "wpasetup",
     '  !insertmacro DeleteWpaFile "${prefix}" "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"\r\n',
     '  Delete "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk"\r\n'),
    ("the startup value taken before the window closed", "wpasetup",
     '    FindWindow $0 "WkWpaWindow"\r\n    StrCmp $0 0 stopped\r\n    SendMessage',
     '    DeleteRegValue HKLM "${RUN}" "WINWDM WPA"\r\n    FindWindow $0 "WkWpaWindow"\r\n    StrCmp $0 0 stopped\r\n    SendMessage'),
    ("the startup value's removal unread", "wpasetup",
     '      DeleteRegValue HKLM "${RUN}" "WINWDM WPA"\r\n      StrCpy $CleanupReason "Could not delete the WINWDM WPA startup value."\r\n      IfErrors keep\r\n',
     '      DeleteRegValue HKLM "${RUN}" "WINWDM WPA"\r\n'),
    ("a queued uninstaller offered for a retry", "wpasetup", '    StrCmp $UninState 0 0 keep_manual\r\n', ''),
    ("the entry kept with its uninstaller gone", "wpasetup",
     '    !insertmacro DropArpValue "${prefix}" DisplayName\r\n    !insertmacro DropArpValue "${prefix}" UninstallString\r\n', ''),
    ("the uninstaller retired before the rest", "wpasetup",
     '    !insertmacro DeleteWpaFile "${prefix}" "$Unin\\UNINST.EXE"\r\n    StrCpy $UninState $DelState\r\n', ''),
    ("a shortcut not made taken as made", "wpasetup",
     '  CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk" "$Prog\\WKWPA.EXE"\r\n  SetShellVarContext all\r\n  IfErrors failed\r\n',
     '  CreateShortcut "$SMPROGRAMS\\RDC WinWDM\\Wireless networks.lnk" "$Prog\\WKWPA.EXE"\r\n  SetShellVarContext all\r\n'),
    ("a retry offered without the rollback mark", "wpasetup", '    StrCmp $MarkBad 1 keep_manual\r\n', ''),
    ("the rollback mark's write unread", "wpasetup",
     '    IfErrors 0 +2\r\n      StrCpy $MarkBad 1\r\n    Call Cleanup\r\n    Call CloseHolds\r\n',
     '    Call Cleanup\r\n    Call CloseHolds\r\n'),
    ("the placed INF's record left", "wpasetup",
     '        DeleteRegValue HKLM "${ARP}" "InfPlaced"\r\n        StrCpy $CleanupReason "Could not delete InfPlaced from the supplicant uninstall record."\r\n        IfErrors keep\r\n',
     '        DeleteRegValue HKLM "${ARP}" "InfPlaced"\r\n'),
    ("a finished install's INF copy left", "wpasetup",
     '    ${If} $InfBackup == 1\r\n    ${AndIf} $InfName != ""\r\n', '    ${If} 1 == 0\r\n'),
    ("the retry entry's writes unread", "wpasetup", '    IfErrors keep_manual\r\n', ''),
    ("an entry that stays not told", "wpasetup", '    IfErrors 0 +2\r\n      StrCpy $1 1\r\n', ''),
    ("a folder left by a failed install not named", "wpasetup",
     '    ${If} ${FileExists} "$INSTDIR\\*.*"\r\n      MessageBox', '    ${If} 1 == 0\r\n      MessageBox'),
    ("an earlier run's record kept", "wpasetup",
     '    ClearErrors\r\n    DeleteRegKey HKLM "${ARP}"\r\n    IfErrors stale\r\n', ''),
    ("an option dropped", "oemsetup", "    WKNDIS31\r\n\r\n[LanguagesSupported]", "\r\n[LanguagesSupported]"),
    ("the miniport's image path the host's", "oemsetup", "drivers\\wkndis3.sys", "drivers\\wkndis.sys"),
    ("a label renamed", "oemsetup", "make_card = +", "make_cards = +"),
    ("AdapterNumber written", "oemsetup", "{BusNumber,$(NoTitle)", "{AdapterNumber,$(NoTitle),$(!REG_VT_DWORD),$(BusNumberValue)},+\r\n{BusNumber,$(NoTitle)"),
    ("WaitSeconds out of range", "oemsetup", "WaitSecondsValue = 30", "WaitSecondsValue = 4000"),
    ("BusType dropped", "oemsetup", "                       {BusType,$(NoTitle),$(!REG_VT_DWORD),$(BusTypeValue)},+\r\n", ""),
    ("BusNumber misspelled", "oemsetup", "{BusNumber,$(NoTitle)", "{BusNumbr,$(NoTitle)"),
    ("an extra value", "oemsetup", "{BusNumber,$(NoTitle)", "{MediaType,$(NoTitle),$(!REG_VT_DWORD),$(BusTypeValue)},+\r\n{BusNumber,$(NoTitle)"),
    ("an extra literal value", "oemsetup", "{BusNumber,$(NoTitle)", "{MediaType,$(NoTitle),$(!REG_VT_DWORD),1},+\r\n{BusNumber,$(NoTitle)"),
    ("BusType written twice", "oemsetup", "{BusNumber,$(NoTitle)", "{BusType,$(NoTitle),$(!REG_VT_DWORD),$(BusTypeValue)},+\r\n{BusNumber,$(NoTitle)"),
    ("BusType 1", "oemsetup", "BusTypeValue     = 0", "BusTypeValue     = 1"),
    ("the Parameters written to the card's entry", "oemsetup", "AddValueList, $(CardParameters), $(CardParameterValues)", "AddValueList, $(CardEntry), $(CardParameterValues)"),
    ("a registry result not read", "oemsetup", "    set Called = $($ShellCode)\r\n    set Status = $($R0)\r\n    CloseRegKey $(CardEntry)", "    set Called = $($ShellCode)\r\n    CloseRegKey $(CardEntry)"),
    ("a registry result tested the wrong way round", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        goto registry_failed\r\n    endif\r\n    goto done", "    ifstr(i) $(Status) == NO_ERROR\r\n        goto registry_failed\r\n    endif\r\n    goto done"),
    ("a registry result's test dropped", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        goto registry_failed\r\n    endif\r\n    goto done", "    goto done"),
    ("a failed registry result goes on", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        goto registry_failed\r\n    endif\r\n    goto done", "    ifstr(i) $(Status) != NO_ERROR\r\n        goto done\r\n    endif\r\n    goto done"),
    ("the driver's registry result tested the wrong way round", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        CloseRegKey $(DriverProduct)", "    ifstr(i) $(Status) == NO_ERROR\r\n        CloseRegKey $(DriverProduct)"),
    ("the driver's registry result not tested", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        CloseRegKey $(DriverProduct)\r\n        CloseRegKey $(DriverRules)\r\n        goto registry_failed\r\n    endif\r\n", ""),
    ("the card's registry result tested the wrong way round", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        CloseRegKey $(CardEntry)\r\n        CloseRegKey $(CardRules)", "    ifstr(i) $(Status) == NO_ERROR\r\n        CloseRegKey $(CardEntry)\r\n        CloseRegKey $(CardRules)"),
    ("the card's registry result not tested", "oemsetup", "    ifstr(i) $(Status) != NO_ERROR\r\n        CloseRegKey $(CardEntry)\r\n        CloseRegKey $(CardRules)\r\n        CloseRegKey $(CardParameters)\r\n        goto registry_failed\r\n    endif\r\n", ""),
    ("the MAC's file list", "oemsetup", "1,WKNDIS31.SYS", "1,WKNDIS3.SYS"),
    ("the MAC's name", "mac", 'L"WKNDIS31"', 'L"WKNDIS1"'),
    ("the Windows 95 id", "wkndis95", "WKNDIS.ndi, WKNDIS\\ADAPTER", "WKNDIS.ndi, WKNDIS\\ADAPTR"),
    ("the Windows 95 image", "wkndis95", "HKR,,DeviceVxDs,,wkndis95.sys", "HKR,,DeviceVxDs,,wkndis.sys"),
    ("the Windows 95 source file dropped", "wkndis95", "wkndis95.sys=1\r\n", ""),
    ("the wizard's INF dropped", "install", '"OEMSETUP.INF",', ""),
    ("the NT host extracted in place", "nsi", 'Rename "$INSTDIR\\NDIS\\WKNDIS.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"', 'Rename /REBOOTOK "$INSTDIR\\NDIS\\WKNDIS.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"'),
    ("the uninstaller keeps WKNDIS95.SYS", "nsi", '  Delete /REBOOTOK "$INSTDIR\\NDIS\\WKNDIS95.SYS"\r\n', ""),
    ("the cleanup keeps the staged host", "nsi", '  Delete "$INSTDIR\\NDIS\\WKNDIS.TMP"\r\n', ""),
    ("the desktop's Me branch uses WinVer", "nsi",
     '  ${OrIf} $LevelSystem == "WINME"\r\n    Goto ndis51_vxd',
     '  ${OrIf} ${IsWinME}\r\n    Goto ndis51_vxd'),
    ("the standalone's First Edition gate uses WinVer", "wpasetup",
     '  ${If} $LevelSystem == "WIN98"\r\n', '  ${If} ${IsWin98}\r\n'),
    ("the standalone's Second Edition skip dropped", "wpasetup",
     '  ${ElseIf} $LevelSystem == "WIN98SE"\r\n  ${OrIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto ready',
     '  ${ElseIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto ready'),
    ("the standalone's missing FE supplement accepted", "wpasetup",
     '    StrCmp $0 1 ready\r\n', '    Goto ready\r\n'),
    ("the standalone's FE supplement read replaced by the WDM marker", "wpasetup",
     'ReadRegDWORD $0 HKLM "${KIT}" "Ndis51Vxd"', 'ReadRegDWORD $0 HKLM "${KIT}" "WdmApproximate"'),
    ("the standalone's Me skip dropped", "wpasetup",
     '  ${OrIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto ready',
     '  ${OrIf} ${IsWin2000}\r\n    Goto ready'),
    ("the desktop's First Edition gate accepts the WDM add-on", "nsi",
     '    StrCmp $NdisSupplementReady 1 wpa_ready\r\n', '    StrCmp $NativeAddonInstalled 1 wpa_ready\r\n'),
    ("the desktop's Second Edition skip dropped", "nsi",
     '  ${ElseIf} $LevelSystem == "WIN98SE"\r\n  ${OrIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto wpa_ready\r\n',
     '  ${ElseIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto wpa_ready\r\n'),
    ("the desktop's Me skip dropped", "nsi",
     '  ${OrIf} $LevelSystem == "WINME"\r\n  ${OrIf} ${IsWin2000}\r\n    Goto wpa_ready\r\n',
     '  ${OrIf} ${IsWin2000}\r\n    Goto wpa_ready\r\n'),
    ("the desktop WpaOption bypasses the FE supplement", "nsi",
     '    StrCmp $LevelSystem "WIN98" needs_ndis\r\n', ""),
    ("the desktop selection callback bypasses the FE supplement", "nsi",
     '  StrCmp $LevelSystem "WIN98" enforce_dependency\r\n', ""),
    ("the standalone's 2000 skip dropped", "wpasetup", '  ${OrIf} ${IsWin2000}\r\n    Goto ready\r\n', "\r\n"),
    ("the standalone's NT check under bare IsNT", "wpasetup", '  ${ElseIf} ${IsNT}\r\n    IfFileExists "$INSTDIR\\NDIS\\OEMSETUP.INF" ready\r\n', '  ${If} ${IsNT}\r\n    IfFileExists "$INSTDIR\\NDIS\\OEMSETUP.INF" ready\r\n'),
    ("the standalone's 95 check under bare Else", "wpasetup", '  ${ElseIf} $LevelSystem == "WIN95"\r\n  ${OrIf} $LevelSystem == "WIN95R2"\r\n    IfFileExists "$INSTDIR\\NDIS\\WKNDIS95.INF" ready\r\n', '  ${Else}\r\n    IfFileExists "$INSTDIR\\NDIS\\WKNDIS95.INF" ready\r\n'),
    ("the desktop's 2000 skip dropped", "nsi", '  ${OrIf} ${IsWin2000}\r\n    Goto wpa_ready\r\n', "\r\n"),
    ("the desktop's NT check under bare IsNT", "nsi", '  ${ElseIf} ${IsNT}\r\n    IfFileExists "$INSTDIR\\NDIS\\OEMSETUP.INF" wpa_ready\r\n', '  ${If} ${IsNT}\r\n    IfFileExists "$INSTDIR\\NDIS\\OEMSETUP.INF" wpa_ready\r\n'),
    ("the desktop's 95 check under bare Else", "nsi", '  ${ElseIf} $LevelSystem == "WIN95"\r\n  ${OrIf} $LevelSystem == "WIN95R2"\r\n    IfFileExists "$INSTDIR\\NDIS\\WKNDIS95.INF" wpa_ready\r\n', '  ${Else}\r\n    IfFileExists "$INSTDIR\\NDIS\\WKNDIS95.INF" wpa_ready\r\n'),
    ("the desktop WpaOption's native skip dropped", "nsi", '    ${If} $NativeWdm != ""\r\n      Goto select\r\n    ${EndIf}\r\n', ""),
    ("the desktop WpaOption checks for the NT INF on Windows 95", "nsi",
     '    ${If} ${IsNT}\r\n      IfFileExists "$2\\NDIS\\OEMSETUP.INF" select\r\n',
     '    ${If} $LevelSystem == "WIN95"\r\n      IfFileExists "$2\\NDIS\\OEMSETUP.INF" select\r\n'),
    ("the desktop WpaOption's 95 check under bare Else", "nsi",
     '    ${ElseIf} $LevelSystem == "WIN95"\r\n    ${OrIf} $LevelSystem == "WIN95R2"\r\n      IfFileExists "$2\\NDIS\\WKNDIS95.INF" select\r\n',
     '    ${Else}\r\n      IfFileExists "$2\\NDIS\\WKNDIS95.INF" select\r\n'),
    ("the XP family refused as before", "wpasetup", '  StrCmp $0 "5.1" xp_family\r\n', ""),
    ("Server 2003 refused as before", "wpasetup", '  StrCmp $0 "5.2" 0 validate_levels\r\n', ""),
    ("every XP family system refused", "wpasetup",
     '  StrCmp $XpFamily 1 door_xp\r\n', '  StrCmp $XpFamily 1 refuse\r\n'),
    ("an x86 image embedded as AMD64", "wpasetup",
     'File /oname=WKNWPA64.SYS "../build/WKNWPAPX64/WKNWPAP.SYS"',
     'File /oname=WKNWPA64.SYS "../build/WKNWPAP.SYS"'),
    ("the x86 INF embedded as AMD64", "wpasetup",
     'File /oname=WKNWPAP.INF "../ndis/wknwpa64.inf"',
     'File /oname=WKNWPAP.INF "../ndis/wknwpap.inf"'),
    ("the unsupported machine refusal goes on", "wpasetup",
     '  wrong_machine:\r\n    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK\r\n    Goto refuse\r\n',
     '  wrong_machine:\r\n    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK\r\n'),
    ("the XP family without the 2000 door", "wpasetup",
     '  door_2000:\r\n    StrCpy $Door "WKNWPAP"\r\n', '  door_2000:\r\n'),
    ("the XP family's folder left to /D= until the kit is read", "wpasetup",
     '  xp_folder:\r\n    StrCpy $INSTDIR "$WINDIR\\WKWPASVC"\r\n', '  xp_folder:\r\n'),
    ("the XP family's service folder refusal goes on", "wpasetup",
     '" /SD IDOK\r\n    Goto refuse\r\n  folder_ok:', '" /SD IDOK\r\n  folder_ok:'),
    ("a service folder not in its canonical form taken", "wpasetup",
     '    StrCmp $1 "$INSTDIR" 0 folder_bad\r\n', ''),
    ("a reparse point of the Windows folder taken", "wpasetup", '    StrCmp $0 1 0 folder_bad\r\n', ''),
    ("a reparse point taken as a folder", "wpasetup", '  IntOp $2 $1 & 0x410\r\n', '  IntOp $2 $1 & 0x10\r\n'),
    ("an unreadable path taken as nothing", "wpasetup", '    StrCmp $2 3 0 +2\r\n      StrCpy $0 0\r\n',
     '    StrCpy $0 0\r\n'),
    ("Users given write to the service folder", "wpasetup", '(A;OICI;0x1200a9;;;BU)', '(A;OICI;FA;;;BU)'),
    ("the lock's descriptor not freed", "wpasetup", "  System::Call 'kernel32::LocalFree(i r1)'\r\n", ''),
    ("an existing service folder taken", "wpasetup", '    StrCmp $0 0 folder_ok\r\n', '    Goto folder_ok\r\n'),
    ("an existing service folder used", "wpasetup", '  StrCmp $R5 0 xp_bad\r\n', ''),
    ("the service folder made without its descriptor", "wpasetup",
     """System::Call 'kernel32::CreateDirectoryA(t "$INSTDIR", i r2)""",
     """System::Call 'kernel32::CreateDirectoryA(t "$INSTDIR", i 0)"""),
    ("the service folder's DACL not protected", "wpasetup", '"O:BAD:P(A;OICI', '"O:BAD:(A;OICI'),
    ("the service folder owned by its maker", "wpasetup", '"O:BAD:P(A;OICI', '"D:P(A;OICI'),
    ("the Windows folder not held", "wpasetup", '  StrCmp $HWin 0 xp_bad\r\n', ''),
    ("a reparse point held as a folder", "wpasetup", '  IntOp $4 $4 & 0x410\r\n', '  IntOp $4 $4 & 0x10\r\n'),
    ("the holds let go before the files are placed", "wpasetup",
     '  StrCpy $FolderOk 1\r\n  Goto xp_free\r\n', '  StrCpy $FolderOk 1\r\n  Call CloseHolds\r\n  Goto xp_free\r\n'),
    ("a preflight refusal rolls back", "wpasetup",
     '  refused:\r\n    MessageBox', '  refused:\r\n    Call Cleanup\r\n    MessageBox'),
    ("the programs' folder not recorded", "wpasetup", '  WriteRegStr HKLM "${ARP}" "ProgramFolder" "$Prog"\r\n', ''),
    ("the programs' folder not read back", "wpasetup", '    ReadRegStr $Prog HKLM "${ARP}" "ProgramFolder"\r\n', ''),
    ("a ComponentId read converted", "wpasetup", 'RegQueryValueExW(i r4, w "ComponentId"', 'RegQueryValueExA(i r4, t "ComponentId"'),
    ("a ComponentId of an odd byte count taken", "wpasetup", '      IntOp $9 $8 % 2\r\n', '      IntOp $9 $8 * 0\r\n'),
    ("an empty ComponentId taken", "wpasetup", '      IntCmp $8 2 0 value_bad\r\n', ''),
    ("a NUL inside a ComponentId taken", "wpasetup", '        StrCmp $3 0 value_bad value_scan\r\n', '        Goto value_scan\r\n'),
    ("a ComponentId's last character not checked", "wpasetup", '      StrCmp $3 0 0 value_bad\r\n', ''),
    ("every volume taken as one without ACLs", "wpasetup", '  StrCmp $R6 0 0 xp_acls\r\n', ''),
    ("a failed volume query taken as no ACLs", "wpasetup", '  StrCmp $R5 0 xp_acls\r\n', ''),
    ("the ACL flag misread", "wpasetup", '  IntOp $R6 $R6 & 8\r\n', '  IntOp $R6 $R6 & 4\r\n'),
    ("a volume without ACLs not recorded", "wpasetup", '    WriteRegDWORD HKLM "${ARP}" "NoPersistentAcls" 1\r\n', ''),
    ("a held folder shareable for deletion", "wpasetup", 'i 0x00020081, i 3, i 0, i 3, i 0x02200000',
     'i 0x00020081, i 7, i 0, i 3, i 0x02200000'),
    ("a held folder without a listing access", "wpasetup", 'i 0x00020081, i 3, i 0, i 3, i 0x02200000',
     'i 0x00020080, i 3, i 0, i 3, i 0x02200000'),
    ("a held folder followed through a reparse point", "wpasetup", 'i 0x00020081, i 3, i 0, i 3, i 0x02200000',
     'i 0x00020081, i 3, i 0, i 3, i 0x02000000'),
    ("the security attributes filled before the check", "wpasetup",
     "  System::Alloc 12\r\n  Pop $2\r\n  StrCmp $2 0 xp_sd\r\n  System::Call '*$2(i 12, i r1, i 0)'\r\n",
     "  System::Call '*(i 12, i r1, i 0) i .r2'\r\n  StrCmp $2 0 xp_sd\r\n"),
    ("the volume taken from the drive's root", "wpasetup",
     """  System::Call 'kernel32::GetVolumePathNameA(t "$WINDIR", t .R5, i ${NSIS_MAX_STRLEN}) i .R6'\r\n""",
     """  StrCpy $R5 "$WINDIR" 3\r\n  StrCpy $R6 1\r\n"""),
    ("a failed volume path taken as no ACLs", "wpasetup", '  StrCmp $R6 0 xp_acls\r\n', ''),
    ("a door INF already there deleted on a failed install", "wpasetup",
     '    ${If} $PlacedInf != ""\r\n      !insertmacro DeleteWpaFile "${prefix}" "$Prog\\$PlacedInf"\r\n',
     '    ${If} 1 == 1\r\n      Delete "$Prog\\$InfName"\r\n'),
    ("a door INF already there not put back", "wpasetup", '    ${If} $InfBackup == 1\r\n', '    ${If} 1 == 0\r\n'),
    ("a door INF overwritten though not copied aside", "wpasetup", '    StrCmp $InfOk 1 0 failed\r\n    Call ExtractDoorInf', '    Call ExtractDoorInf'),
    ("a door INF there taken as this run's", "wpasetup", '  IfFileExists "$Prog\\$InfName" inf_there\r\n', ''),
    ("the cleanup aborting", "wpasetup",
     '    ${EndIf}\r\n    Return\r\n  keep_manual:\r\n',
     '    ${EndIf}\r\n    Abort\r\n    Return\r\n  keep_manual:\r\n'),
    ("the uninstaller ignoring the cleanup", "wpasetup", '  StrCmp $CleanOk 1 +3\r\n', ''),
    ("the made folders kept after a failed install", "wpasetup", '    Call RemoveMadeFolders\r\n    MessageBox', '    MessageBox'),
    ("the made folders kept after a cancelled install", "wpasetup", '  StrCmp $Rollback 1 0 +2\r\n    Call RemoveMadeFolders\r\n', ''),
    ("a door INF there not copied aside", "wpasetup", '  StrCmp $0 0 inf_failed\r\n', ''),
    ("the holds kept after a failed install", "wpasetup",
     '    Call Cleanup\r\n    Call CloseHolds\r\n    Call RemoveMadeFolders\r\n', '    Call Cleanup\r\n    Call RemoveMadeFolders\r\n'),
    ("the held folders removed by the cleanup on a rollback", "wpasetup",
     '    ${If} $InInstaller != 1\r\n      ${If} $MadeWpa == 1\r\n', '    ${If} 1 == 1\r\n      ${If} $MadeWpa == 1\r\n'),
    ("the NetTrans class not opened", "wpasetup",
     '    StrCmp $5 0 0 door_installed\r\n    door_walk:', '    door_walk:'),
    ("the NetTrans class opened by a converted name", "wpasetup",
     """RegOpenKeyExW(i 0x80000002, w "${NETTRANS}\"""", """RegOpenKeyExA(i 0x80000002, t "${NETTRANS}\""""),
    ("the instances walked by converted names", "wpasetup", 'RegEnumKeyExW(i r7, i r1, i R3, *i 256',
     'RegEnumKeyExA(i r7, i r1, i R3, *i 256'),
    ("any walk failure taken as its end", "wpasetup",
     "      StrCmp $5 0 0 door_found\r\n      System::Call 'advapi32::RegOpenKeyExW",
     "      StrCmp $5 0 0 door_walked\r\n      System::Call 'advapi32::RegOpenKeyExW"),
    ("the class key left open when found", "wpasetup",
     "    door_found:\r\n      System::Free $R3\r\n      System::Call 'advapi32::RegCloseKey(i r7)'\r\n",
     "    door_found:\r\n      System::Free $R3\r\n"),
    ("the class key left open when walked", "wpasetup",
     "    door_walked:\r\n      System::Free $R3\r\n      System::Call 'advapi32::RegCloseKey(i r7)'\r\n",
     "    door_walked:\r\n      System::Free $R3\r\n"),
    ("the name buffer not freed", "wpasetup", "    door_walked:\r\n      System::Free $R3\r\n", "    door_walked:\r\n"),
    ("the 2000 door's class read error taken as clear", "wpasetup",
     '    StrCmp $5 0 0 door_installed\r\n    door_walk:', '    StrCmp $5 0 0 door_clear\r\n    door_walk:'),
    ("the 2000 door's ComponentId not matched", "wpasetup",
     '      !insertmacro WkWchar 12 112\r\n      System::Free $R0\r\n      Goto door_found\r\n',
     '      !insertmacro WkWchar 12 112\r\n      System::Free $R0\r\n      Goto next_instance\r\n'),
    ("a ComponentId's length not compared", "wpasetup", '      IntCmp $8 16 0 value_other value_other\r\n', ''),
    ("a ComponentId's last letter not compared", "wpasetup", '      !insertmacro WkWchar 12 112\r\n', ''),
    ("a ComponentId's case kept", "wpasetup", '    IntOp $3 $3 + 32\r\n', ''),
    ("a ComponentId's case folded past Z", "wpasetup", '  IntCmp $3 90 0 0 +2\r\n', '  IntCmp $3 127 0 0 +2\r\n'),
    ("a ComponentId compared converted", "wpasetup",
     '      IntCmp $8 16 0 value_other value_other\r\n', '      System::Call \'*$R0(&w130 .r3)\'\r\n      StrCmp $3 "WKNWPAP" 0 value_other\r\n'),
    ("the record written after the service", "wpasetup",
     '  WriteRegStr HKLM "${ARP}" "InstallLocation" "$INSTDIR"\r\n  WriteRegDWORD HKLM "${ARP}" "MadeFolder" $MadeRoot\r\n',
     '  WriteRegDWORD HKLM "${ARP}" "MadeFolder" $MadeRoot\r\n'),
    ("the entry shown before the install is whole", "wpasetup",
     '  WriteUninstaller "$Unin\\UNINST.EXE"\r\n  IfErrors failed\r\n',
     '  WriteUninstaller "$Unin\\UNINST.EXE"\r\n  WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"\r\n  IfErrors failed\r\n'),
    ("the XP family's removal without a record looking in the kit's layout", "wpasetup",
     '\r\n  ${If} $LevelSystem == "WINXP"\r\n  ${OrIf} $LevelSystem == "WIN2003"\r\n'
     '    StrCpy $0 "$WINDIR\\WKWPASVC"\r\n    StrCpy $Prog $0\r\n',
     '\r\n  ${If} $LevelSystem == "WINXP"\r\n  ${OrIf} $LevelSystem == "WIN2003"\r\n'
     '    StrCpy $Prog $0\r\n'),
    ("an absent service taken as a failure", "wpasetup", '    StrCpy $SvcOk 1\r\n    StrCpy $SvcOwned 0\r\n    Goto svc_manager\r\n', '    StrCpy $SvcOwned 0\r\n    Goto svc_manager\r\n'),
    ("any open failure taken as an absent service", "wpasetup", '    StrCmp $3 1060 0 svc_manager\r\n', ''),
    ("another program's service removed", "wpasetup",
     '  !insertmacro SameField 28\r\n  !insertmacro SameField 44\r\n  !insertmacro SameField 48\r\n', ''),
    ("the service deleted while running", "wpasetup", '    StrCmp $5 1 svc_delete\r\n    IntOp', '    Goto svc_delete\r\n    IntOp'),
    ("the service deleted without a stop", "wpasetup", '  StrCmp $5 1 svc_delete\r\n  ; SERVICE_CONTROL_STOP', '  Goto svc_delete\r\n  ; SERVICE_CONTROL_STOP'),
    ("the stop waited for without end", "wpasetup", '    IntCmp $3 220 svc_free\r\n', ''),
    ("the stop waited for ten seconds, short of the service's own 21", "wpasetup",
     '    IntCmp $3 220 svc_free\r\n', '    IntCmp $3 100 svc_free\r\n'),
    ("the service's program read from the first field of its record", "wpasetup",
     "System::Call '*$4(i, i, i, i .r5)'", "System::Call '*$4(i .r5, i .r5, i .r5, i .r5)'"),
    ("one register named twice in a struct read, as rN and RN", "nsi", '\nSection "-WINWDM base"',
     "\n  System::Call '*$4(i, i, i .R1, i .r11)'\nSection \"-WINWDM base\""),
    ("the ComponentId's byte count dropped by a dotted destination", "wpasetup", 'i R0, *i 260 r8)', 'i R0, *i 260 .r8)'),
    ("the converted path's lost-character flag dropped", "wpasetup", 'i 0, *i 0 r3) i .r6', 'i 0, *i 0 .r3) i .r6'),
    ("a dotted in-out pointer in the desktop setup", "nsi", '\nSection "-WINWDM base"',
     "\n  System::Call 'k::f(*i 0 .r1)'\nSection \"-WINWDM base\""),
    ("tight destinations in a double-quoted struct read", "kmdf", "System::Call '*$7(&i1, &i1, &i2 .r9)'",
     'System::Call "*$7(&i1.r3, &i1.r3, &i2 .r9)"'),
    ("a continued backtick-quoted struct read", "kmdf", "System::Call '*$7(&i1, &i1, &i2 .r9)'",
     "System::Call `*$7(&i1.r3, " + "\\" + "\r\n      &i1 .r3, &i2 .r9)`"),
    ("a tight dotted in-out pointer", "wpasetup", "i R0, *i 260 r8)", "i R0, *i 260.r8)"),
    ("a failed delete taken as removed", "wpasetup", "  StrCmp $6 0 0 svc_gone\r\n", "  Goto svc_gone\r\n"),
    ("the INF put back only after the service", "wpasetup",
     '  StrCpy $CleanOk 0\r\n  StrCpy $Pending 0\r\n', '  StrCpy $CleanOk 0\r\n  StrCpy $Pending 0\r\n  ${If} $Registered == 1\r\n    Call ${prefix}RemoveService\r\n    StrCmp $SvcOk 1 0 keep\r\n  ${EndIf}\r\n'),
    ("the INF's copy deleted though not put back", "wpasetup", '      ${If} $0 != 0\r\n', '      ${If} 1 == 1\r\n'),
    ("the INF's copy kept outside its folder", "wpasetup", 't "$Prog\\$InfName.BAK", i 1)', 't "$TEMP\\$InfName.BAK", i 1)'),
    ("an INF's old copy overwritten", "wpasetup", 't "$Prog\\$InfName.BAK", i 1)', 't "$Prog\\$InfName.BAK", i 0)'),
    ("a file that stays taken as gone", "wpasetup",
     '  StrCmp $0 0 del_done\r\n  StrCpy $DelState 1', '  StrCpy $DelState 1'),
    ("a failed removal's queued files not told", "wpasetup",
     '    ; what was queued is told even so\r\n    ${If} $Pending == 1\r\n',
     '    ; what was queued is told even so\r\n    ${If} 1 == 0\r\n'),
    ("a removal left to a restart not told", "wpasetup", '  ${If} $Pending == 1\r\n    MessageBox', '  ${If} 1 == 0\r\n    MessageBox'),
    ("the record dropped before the files", "wpasetup",
     '    DeleteRegKey HKLM "${SAVED}"\r\n    StrCpy $CleanupReason "Could not delete the registry key for the saved WPA networks."\r\n    IfErrors keep\r\n',
     '    DeleteRegKey HKLM "${SAVED}"\r\n    DeleteRegKey HKLM "${ARP}"\r\n    IfErrors keep\r\n'),
    ("no retry entry on a hard failure", "wpasetup",
     '    WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"\r\n    IfErrors keep_manual\r\n',
     '    IfErrors keep_manual\r\n'),
    ("a doubled quote taken as two", "wpasetup", "    StrCmp $5 '\"' 0 toggle\r\n", ''),
    ("a doubled quote kept outside the argument", "wpasetup", '    StrCpy $0 $0 "" 1\r\n    Goto add\r\n',
     '    StrCpy $0 $0 "" 1\r\n    Goto next_char\r\n'),
    ("the XP switch's quotes ignored", "wpasetup", "    StrCmp $1 '\"' quote\r\n", ''),
    ("the XP switch's quotes kept in it", "wpasetup", '    IntOp $3 $3 ^ 1\r\n    Goto next_char\r\n',
     '    IntOp $3 $3 ^ 1\r\n    Goto add\r\n'),
    ("whitespace inside quotes ends the XP switch", "wpasetup", '    StrCmp $3 1 add\r\n', ''),
    ("the XP family needs the kit", "wpasetup",
     '    StrCmp $XpFamily 1 independent\r\n', '    StrCmp $XpFamily 1 supported\r\n'),
    ("the XP family takes the kit's folder", "wpasetup",
     '  independent:\r\n    Return\r\n', '  independent:\r\n    Goto supported\r\n'),
    ("Windows 2000 NDIS-only installation needs WPA prerequisites", "wpasetup",
     '  ${AndIf} ${SectionIsSelected} ${SecSupplicant}\r\n', ''),
    ("the components page on every system", "wpasetup", '    Abort\r\n  components_done:', '  components_done:'),
    ("the components page hidden on Windows 2000 with NDIS 6.20", "wpasetup",
     '  StrCmp $Wkn6Available 1 components_done\r\n', ''),
    ("the XP component ticked", "wpasetup", '    !insertmacro UnselectSection ${SecSupplicant}\r\n', ""),
    ("the XP component ticked by any switch", "wpasetup", '    StrCmpS $2 "/WPA" 0 +2\r\n', '    StrCmp $2 "/S" 0 +2\r\n'),
    ("the XP switch matched without its case", "wpasetup", '    StrCmpS $2 "/WPA" 0 +2\r\n', '    StrCmp $2 "/WPA" 0 +2\r\n'),
    ("an escaped quote taken as a boundary", "wpasetup", '    StrCmp $5 1 add\r\n', ''),
    ("a backslash run kept across characters", "wpasetup", '    StrCpy $4 0\r\n    StrCmp $3 1 add\r\n', '    StrCmp $3 1 add\r\n'),
    ("an old record's WPA flag read as zero", "wpasetup", '    IfErrors +2\r\n      StrCpy $MadeWpa $1\r\n',
     '    StrCpy $MadeWpa $1\r\n'),
    ("the XP component ticked without /WPA", "wpasetup", '    StrCmp $6 1 done\r\n  untick:\r\n', '  untick:\r\n    Goto done\r\n'),
    ("the XP switch matched by its prefix", "wpasetup", '    StrCmp $1 " " token\r\n', ''),
    ("the XP switch's last word not read", "wpasetup", '    StrCmp $1 "" 0 next_char\r\n', '    Goto next_char\r\n'),
    ("the removal folder recomputed", "wpasetup", '  StrCmp $0 "" 0 own_folder\r\n', '  StrCpy $0 ""\r\n'),
    ("the made folder not recorded", "wpasetup", '  WriteRegDWORD HKLM "${ARP}" "MadeFolder" $MadeRoot\r\n', ''),
    ("an existing folder taken as made", "wpasetup", '  IfFileExists "$INSTDIR\\*.*" +2\r\n', ''),
    ("an existing WPA folder taken as made", "wpasetup", '  IfFileExists "$INSTDIR\\WPA\\*.*" +2\r\n', ''),
    ("the made WPA folder not recorded", "wpasetup", '  WriteRegDWORD HKLM "${ARP}" "MadeWpaFolder" $MadeWpa\r\n', ''),
    ("the made WPA flag not read back", "wpasetup", '      StrCpy $MadeWpa $1\r\n', ''),
    ("the WPA folder removed though not made", "wpasetup", '${If} $MadeWpa == 1\r\n        StrCpy $RmPath', '${If} 1 == 1\r\n        StrCpy $RmPath'),
    ("the made flags kept from the install run", "wpasetup", '  StrCpy $MadeRoot 0\r\n  StrCpy $MadeNdis 0\r\n  ; a record', '  ; a record'),
    ("an old record's WPA folder kept", "wpasetup",
     '  StrCpy $MadeWpa 1\r\n  ; a failed install', '  StrCpy $MadeWpa 0\r\n  ; a failed install'),
    ("an instance that does not open passed over", "wpasetup",
     '      StrCmp $5 0 0 door_found\r\n      System::Alloc', '      StrCmp $5 0 0 next_instance\r\n      System::Alloc'),
    ("an unreadable ComponentId passed over", "wpasetup", '      StrCmp $5 0 0 value_bad\r\n',
     '      StrCmp $5 0 0 value_absent\r\n'),
    ("a ComponentId of another type taken", "wpasetup", '      StrCmp $6 1 0 value_bad\r\n', ''),
    ("a ComponentId's byte count past the buffer taken", "wpasetup", '      IntCmp $8 260 0 0 value_bad\r\n', ''),
    ("a ComponentId's last byte not read", "wpasetup", '      IntCmp $9 0 0 value_bad value_bad\r\n', ''),
    ("a ComponentId read as a converted string", "wpasetup", 'i R0, *i 260 r8', 't .r3, *i 260 r8'),
    ("the ComponentId's buffer not freed when bad", "wpasetup", '      value_bad:\r\n      System::Free $R0\r\n',
     '      value_bad:\r\n'),
    ("the instance's key left open without a buffer", "wpasetup",
     "      StrCmp $R0 0 0 +3\r\n        System::Call 'advapi32::RegCloseKey(i r4)'\r\n        Goto door_found\r\n",
     "      StrCmp $R0 0 0 +2\r\n        Goto door_found\r\n"),
    ("the instance's key left open", "wpasetup", "      System::Call 'advapi32::RegCloseKey(i r4)'\r\n", ''),
    ("the XP switch matched by its prefix as such", "wpasetup", '    StrCmpS $2 "/WPA" 0 +2\r\n',
     '    StrCpy $3 $2 4\r\n    StrCmpS $3 "/WPA" 0 +2\r\n'),
    ("the XP selection never made", "wpasetup", '  Call XpSelection\r\n', ""),
    ("the XP WPA section skips preflight", "wpasetup",
     '    Call WpaPreflight\r\n', ''),
    ("a non-XP child ignores an unavailable level", "wpasetup", '  Call XpSelection\r\n',
     '  StrCmp $XpFamily 1 0 validate_done\r\n  Call XpSelection\r\n  validate_done:\r\n'),
    ("the XP version probe leaves a sticky error", "wpasetup", '  ClearErrors\r\n  StrCmp $0 "5.1" xp_family\r\n',
     '  StrCmp $0 "5.1" xp_family\r\n'),
    ("the XP level request ignored", "wpasetup", '    StrCmp $5 "/NDISLEVEL=" level_token\r\n',
     '    StrCmp $5 "/NDISLEVEL=" token_done\r\n'),
    ("the XP level repeated", "wpasetup", '    StrCmp $7 0 0 invalid_level\r\n', ''),
    ("the XP level selected interactively", "wpasetup", '        IfSilent 0 ndis_selection_done\r\n', ''),
    ("the XP level still visible where unavailable", "wpasetup", '      SectionSetText ${SecNdis620} ""\r\n', ''),
    ("the XP level probe leaves a sticky error", "wkn6setup",
     '  target_done:\r\n  ClearErrors\r\n  Pop $2\r\n', '  target_done:\r\n  Pop $2\r\n'),
    ("the Server 2003 x86 level dropped", "wkn6setup",
     '  ${ElseIf} $2 == 0\r\n  ${AndIf} $0 == "5.2"\r\n    StrCpy $Wkn6Target "xp"\r\n', ''),
    ("the Server 2003 x86 level selects the x64 image", "wkn6setup",
     '  ${AndIf} $0 == "5.2"\r\n    StrCpy $Wkn6Target "xp"\r\n',
     '  ${AndIf} $0 == "5.2"\r\n    StrCpy $Wkn6Target "x64"\r\n'),
    ("the XP level gated on a service pack", "wkn6setup",
     '  ${AndIf} $0 == "5.1"\r\n    StrCpy $Wkn6Target "xp"\r\n',
     '  ${AndIf} $0 == "5.1"\r\n  ${AndIf} $1 = 0x300\r\n    StrCpy $Wkn6Target "xp"\r\n'),
    ("the x64 level selects the XP image", "wkn6setup",
     '${action} x64 "${WKN6_X64_IMAGE}"', '${action} x64 "${WKN6_XP_IMAGE}"'),
    ("the XP alias accepted", "wpasetup", '    StrCmp $5 "/NDIS6" invalid_level\r\n', ""),
    ("the XP level refusal exits successfully", "wpasetup",
     '    SetErrorLevel 2\r\n    Abort\r\nFunctionEnd\r\n\r\n!ifdef WITH_WKN6\r\n; Check the Windows 2000 kit',
     '    SetErrorLevel 0\r\n    Abort\r\nFunctionEnd\r\n\r\n!ifdef WITH_WKN6\r\n; Check the Windows 2000 kit'),
    ("the removal guard 2000's alone", "wpasetup", '  ${If} ${AtLeastWin2000}\r\n    ; The class and each', '  ${If} ${IsWin2000}\r\n    ; The class and each'),
    ("the folders removed though not made", "wpasetup", '    ${If} $MadeRoot == 1\r\n', '    ${If} 1 == 1\r\n'),
    ("the folders removed whole", "wpasetup", '  ; RemoveDirectoryA, its status read', '  RMDir /r "$RmPath"\r\n  ; RemoveDirectoryA, its status read'),
    ("another's file taken as the supplicant's", "wpasetup",
     "    System::Call 'kernel32::FindClose(i r1)'\r\n    System::Free $3\r\n    Goto rm_left\r\n", '    Goto rm_next\r\n'),
    ("a folder left by a pending removal kept", "wpasetup",
     '  ${IfNot} ${IsNT}\r\n    Goto rm_failed\r\n', '  ${IfNot} ${IsNT}\r\n    Goto rm_left\r\n'),
    ("the WPA folder removed with others' files", "wpasetup",
     '        StrCpy $RmPath "$INSTDIR\\WPA"\r\n        Call ${prefix}RemoveFolder\r\n', '        RMDir /REBOOTOK "$INSTDIR\\WPA"\r\n'),
    ("the kit's SETUP.EXE removal unread", "wpasetup",
     '      !insertmacro DeleteWpaFile "${prefix}" "$Unin\\SETUP.EXE"\r\n', '      Delete "$Unin\\SETUP.EXE"\r\n'),
    ("the placed INF's removal unread", "wpasetup",
     '      !insertmacro DeleteWpaFile "${prefix}" "$Prog\\$PlacedInf"\r\n', '      Delete "$Prog\\$PlacedInf"\r\n'),
    ("a service deletion already marked taken as a failure", "wpasetup", '  StrCmp $3 1072 0 svc_free\r\n', '  Goto svc_free\r\n'),
    ("another's service blocking the removal", "wpasetup",
     '    "A service named WKWPASVC that is not this supplicant\'s was left in place." /SD IDOK\r\n  StrCpy $SvcOk 1\r\n',
     '    "A service named WKWPASVC that is not this supplicant\'s was left in place." /SD IDOK\r\n'),
    ("a retry entry without its uninstaller", "wpasetup", '    IfFileExists "$0" 0 keep_manual\r\n', ''),
    ("the 2000 door's guard by its file", "wpasetup", '    StrCpy $1 0\r\n    door_loop:', '    IfFileExists "$SYSDIR\\drivers\\WKNWPAP.SYS" door_installed\r\n    StrCpy $1 0\r\n    door_loop:'),
    ("the 2000 door's walk by EnumRegKey", "wpasetup", '      StrCmp $5 259 door_walked\r\n',
     '      ClearErrors\r\n      EnumRegKey $2 HKLM "${NETTRANS}" $1\r\n      StrCmp $5 259 door_walked\r\n'),
    ("the binding engine's registration not walked", "wpasetup",
     "      StrCmp $R4 0 0 door_clear\r\n", "      Goto door_clear\r\n"),
    ("the binding engine's key walked again and again", "wpasetup", "      StrCpy $R4 1\r\n", ""),
    ("the binding engine's key unread taken as clear", "wpasetup",
     "      StrCmp $5 2 door_clear door_installed\r\n", "      Goto door_clear\r\n"),
    ("the binding engine's key absent taken as the door", "wpasetup",
     "      StrCmp $5 2 door_clear door_installed\r\n", "      Goto door_installed\r\n"),
    ("the binding engine's key opened by a converted name", "wpasetup",
     """RegOpenKeyExW(i 0x80000002, w "${NETCOMP}\"""", """RegOpenKeyExA(i 0x80000002, t "${NETCOMP}\""""),
    ("the binding engine's key read as the class key", "wpasetup",
     'Control\\Network\\{4D36E975', 'Control\\Class\\{4D36E975'),
    ("the class key read as the binding engine's key", "wpasetup",
     'Control\\Class\\{4D36E975', 'Control\\Network\\{4D36E975'),
    ("the class key's walk dropped", "wpasetup",
     """    StrCpy $R4 0\r\n    System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETTRANS}\"""",
     """    StrCpy $R4 1\r\n    System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETCOMP}\""""),
    ("the 2000 door's INF keeps its file", "wknwpap", "[WKNWPAP.ndi.Remove]\r\nDelFiles = WKNWPAP.RemoveFiles\r\n", "[WKNWPAP.ndi.Remove]\r\n"),
    ("the 2000 door's INF keeps its service", "wknwpap", "DelService = WKNWPAP\r\n", ""),
    ("the desktop onSelChange's 2000 skip dropped", "nsi", '  ${OrIf} $LevelSystem == "WIN2000"\r\n!ifdef WITH_WPA\r\n    ; Native NDIS', '!ifdef WITH_WPA\r\n    ; Native NDIS'),
    ("a 2000 stub dropped", "nsi", '    File /oname=WKN51U.TMP "../build/WKN51U.SYS"\r\n', ""),
    ("the 2000 NDIS stubs skip USBD.SYS", "nsi",
     '    Call PlaceSystemUsbd\r\n    File /oname=WKN51.TMP', '    File /oname=WKN51.TMP'),
    ("the NDIS cleanup keeps the USBD.SYS scratch directory", "nsi",
     '  Call RemoveUsbdScratch\r\n  Delete "$INSTDIR\\NDIS\\WKN51.TMP"', '  Delete "$INSTDIR\\NDIS\\WKN51.TMP"'),
    ("the KMDF stub guard dropped", "nsi", '    ${OrIf} ${FileExists} "$SYSDIR\\drivers\\WKN51K.SYS"\r\n', ""),
    ("the KMDF stub dropped", "nsi", '    File /oname=WKN51K.TMP "../build/WKN51K.SYS"\r\n', ""),
    ("the 2000 stub renamed to the host's", "nsi", 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKN51.SYS"', 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"'),
    ("the uninstaller keeps WKN51.SYS", "nsi",
     '    !insertmacro RemoveNdis51Stub WKN51.SYS ndis51_stub_kept\r\n', ""),
    ("the cleanup keeps a 2000 staged stub", "nsi", '  Delete "$INSTDIR\\NDIS\\WKN51.TMP"\r\n', ""),
    ("maintenance skips adoption", "nsi", '      Call ConfigureNdis51Service\r\n', ""),
    ("maintenance skips USBD.SYS", "nsi",
     '      Call PlaceSystemUsbd\r\n      Call ConfigureNdis51Service', '      Call ConfigureNdis51Service'),
    ("adoption takes the missing-USBD.SYS exit as success", "nsi",
     '  StrCmp $0 3 usbd_missing\r\n', '  StrCmp $0 3 done\r\n'),
    ("adoption takes the missing-USBD.SYS exit as a failure", "nsi",
     '  StrCmp $0 3 usbd_missing\r\n', '  StrCmp $0 3 failed\r\n'),
    ("fresh install jumps past adoption", "nsi", '    ; A kit that placed only WKN51.SYS',
     '    Goto ndis_installed\r\n    ; A kit that placed only WKN51.SYS'),
    ("the native-load check dropped", "nsi", NDIS51_NATIVE, ""),
    ("the native check reuses a fixed note", "nsi",
     'GetTempFileName $4 "$TEMP"', r'StrCpy $4 "$TEMP\WKN51NAT.TXT"'),
    ("the native check still deletes a fixed note", "nsi",
     'ndis51_native_done:\r\n      Delete "$4"',
     'ndis51_native_done:\r\n      Delete "$4"\r\n      Delete "$TEMP\\WKN51NAT.TXT"'),
    ("creating the native note can fail silently", "nsi",
     "IfErrors ndis51_native_unread\r\n", ""),
    ("the native refusal leaves its note behind", "nsi",
     'ndis51_native_read:\r\n        Delete "$4"', 'ndis51_native_read:'),
    ("the successful native check leaves its note behind", "nsi",
     'ndis51_native_done:\r\n      Delete "$4"', 'ndis51_native_done:'),
    ("a native-load refusal taken as clear", "nsi", "StrCmp $1 0 ndis51_native_done", "StrCmp $1 1 ndis51_native_done"),
    ("a native-load check failing to start passed", "nsi", "IfErrors ndis51_native_keep\r\n", "IfErrors ndis51_native_done\r\n"),
    ("a native-load refusal not stopping", "nsi", "        SetErrorLevel 2\r\n        Abort\r\n      ndis51_native_done:", "        SetErrorLevel 2\r\n      ndis51_native_done:"),
    ("a native-load refusal without exit 2", "nsi", "        SetErrorLevel 2\r\n        Abort\r\n      ndis51_native_done:", "        Abort\r\n      ndis51_native_done:"),
    ("the Ndis51 mark not read at the start", "nsi", '    !insertmacro ReadNdis51Placed "Ndis51" $Ndis51Installed\r\n', ''),
    ("the Ndis51K mark not read at the start", "nsi", '    !insertmacro ReadNdis51Placed "Ndis51K" $Ndis51KPlaced\r\n', ''),
    ("a kit value read after the record goes, beside the 9x log cleanup", "nsi",
     '    arp_gone:\r\n',
     '    arp_gone:\r\n    ReadRegStr $0 HKLM "${ARP}" "InstallLocation"\r\n'),
    ("the Ndis51K mark read after the record goes", "nsi",
     ARP_DELETE + '\r\n  StrCmp $Wdm120Held',
     ARP_DELETE + '\r\n  !insertmacro ReadNdis51Placed "Ndis51K" $Ndis51KPlaced\r\n  StrCmp $Wdm120Held'),
    ("an unreadable ownership mark accepted", "nsi",
     '${If} $2 != 0\r\n    ${OrIf} $0 != 1', '${If} $2 == 0\r\n    ${AndIf} $0 != 1'),
    ("a wrong registry type can claim ownership", "nsi",
     '${If} $4 != 4\r\n      ${OrIf} $5 != 4', '${If} $5 != 4'),
    ("a nonzero oldstub exit is treated as deleted", "nsi",
     '${If} $0 == 0\r\n        System::Call', '${If} $0 == 4\r\n        System::Call'),
    ("Setup deletes the old stub by pathname", "nsi",
     '${If} $0 == 0\r\n        System::Call',
     '${If} $0 == 0\r\n        Delete "$SYSDIR\\drivers\\WKN51K.SYS"\r\n        System::Call'),
    ("Setup accepts an unreadable old stub as absent", "nsi",
     'StrCmp $2 2 0 ndis51_oldstub_kept', 'StrCmp $2 5 0 ndis51_oldstub_kept'),
    ("the stubs deleted without the Ndis51 mark", "nsi",
     '${If} $Ndis51Installed == 1\r\n    !insertmacro RemoveNdis51Stub WKN51.SYS',
     '${If} 1 == 1\r\n    !insertmacro RemoveNdis51Stub WKN51.SYS'),
    ("the KMDF stub deleted without its own mark", "nsi",
     '${If} $Ndis51KPlaced == 1\r\n    !insertmacro RemoveNdis51Stub WKN51K.SYS',
     '${If} $Ndis51Installed == 1\r\n    !insertmacro RemoveNdis51Stub WKN51K.SYS'),
    ("a stub removal failure discards the record", "nsi",
     '    Abort\r\n  ndis51_stubs_done:', '  ndis51_stubs_done:'),
    ("stub attributes unreadable but treated as gone", "nsi",
     'StrCmp $2 2 0 ${failure}\r\n  ${Else}\r\n    IntOp', 'StrCmp $2 5 0 ${failure}\r\n  ${Else}\r\n    IntOp'),
    ("the reboot queue failure ignored", "nsi",
     '    StrCmp $1 0 ${failure}\r\n    SetRebootFlag true', '    SetRebootFlag true'),
    ("the record deleted before checked stub removal", "nsi",
     '  ndis51_registry_done:\r\n', '  ndis51_registry_done:\r\n  ' + ARP_DELETE + '\r\n'),
    ("a component removed before preflight", "nsi",
     '    !insertmacro ReadNdis51Placed "Ndis51" $Ndis51Installed',
     '    Delete "$INSTDIR\\INFO.EXE"\r\n    !insertmacro ReadNdis51Placed "Ndis51" $Ndis51Installed'),
    ("the old device command returns", "levels", "Function ValidateNdisTarget",
     """Function ValidateNdisTarget\r\n  ExecWait '"$INSTDIR\\HOST\\HOSTCTL.EXE" ndis51 devices SERVICE enable' $1"""),
    ("the old lock bypass returns", "levels", "Function ValidateNdisTarget",
     "Function ValidateNdisTarget\r\n  ; WINWDM_NDIS51_TRANSACTION"),
    ("Setup writes the journal", "nsi", "Function ConfigureNdis51Service",
     'Function ConfigureNdis51Service\r\n  WriteRegStr HKLM "${ARP}" "Ndis51Pending" "SERVICE"'),
    ("uninstall ignores outstanding recovery", "nsi", "StrCmp $1 4 ndis51_recovery",
     "StrCmp $1 4 ndis51_uninstall_done"),
    ("uninstall transaction runs on all NT", "nsi",
     '  ${If} ${AtLeastWin2000}\r\n    ${If} $Wdm600Machine',
     '  ${If} ${IsNT}\r\n    ${If} $Wdm600Machine'),
    ("later NT uninstall skips NDIS state without proving absence", "nsi",
     'Call un.Ndis51CheckState\r\n      StrCmp $2 0 ndis51_uninstall_done',
     'Goto ndis51_uninstall_done'),
    ("removal mutex dropped", "nsi", NDIS51_MUTEX, ""),
    ("old uninstall scan returns", "nsi", NDIS51_UNINSTALL,
     NDIS51_UNINSTALL + "\r\n    " + NDIS51_INUSE + " $1"),
    ("pending is deleted before transact", "nsi", NDIS51_PENDING_READ,
     NDIS51_PENDING_READ + '\r\n    DeleteRegValue HKLM "${ARP}" "Ndis51Pending"'),
    ("Setup ignores outstanding recovery", "nsi", "StrCmp $0 4 recovery", "StrCmp $0 4 done"),
    ("Setup does not keep the stubs", "nsi",
     '    StrCpy $Ndis51Kept "1"\r\n    SetErrorLevel 2', '    SetErrorLevel 2'),
    ("Setup ignores refusal", "nsi", "StrCmp $0 5 refused", "StrCmp $0 5 done"),
    ("uninstall reports busy as release failure", "nsi",
     "Another NDIS 5.1 adoption or release is in progress, so the kit was kept.",
     "The NDIS 5.1 miniport $0 could not be released."),
    ("a nonzero exit taken as clear", "nsi", "StrCmp $1 0 ndis51_uninstall_done",
     "StrCmp $1 1 ndis51_uninstall_done"),
    ("the uninstall result not logged", "nsi", '!insertmacro Ndis51Result "$6" "transact uninstall" $1', ""),
    ("Setup recovery message changed", "nsi", SETUP_RECOVERY, "Recovery failed."),
    ("uninstall recovery message changed", "nsi", UNINSTALL_RECOVERY, "Recovery failed."),
    ("component removal busy message changed", "nsi",
     REMOVAL_BUSY + '" /SD IDOK\r\n      SetErrorLevel 2', 'Busy." /SD IDOK\r\n      SetErrorLevel 2'),
    ("component removal recovery message changed", "nsi", REMOVAL_RECOVERY, "Recovery failed."),
    ("component scan label dropped", "nsi", '!insertmacro Ndis51Result "$6" "transact scan" $1',
     '!insertmacro Ndis51Result "" "transact scan" $1'),
    ("component scan uses inuse", "nsi", NDIS51_SCAN, NDIS51_INUSE + " $1"),
    ("component scan ignores outstanding recovery", "nsi", "StrCmp $1 4 removal_recovery",
     "StrCmp $1 4 done"),
    ("component scan ignores adopted miniports", "nsi", "StrCmp $1 7 scan_blocked",
     "StrCmp $1 7 done"),
    ("component scan uses the installed helper", "nsi", NDIS51_SCAN,
     NDIS51_SCAN.replace("$PLUGINSDIR", "$INSTDIR\\HOST")),
    ("component scan conflates unsupported and blocked", "nsi", "StrCmp $1 2 scan_unsupported",
     "StrCmp $1 2 scan_blocked"),
    ("missing helper ignores the copy identity", "nsi",
     '!insertmacro Ndis51QueryEmpty "Ndis51PendingCopyId"', ""),
    ("missing helper accepts access denied", "nsi", 'StrCmp $3 2 0 close',
     'StrCmp $3 5 +2\r\n  StrCmp $3 2 0 close'),
    ("missing helper accepts an empty string", "nsi", 'StrCmp $3 2 0 close',
     'ReadRegStr $5 HKLM "${ARP}" "${value}"\r\n  StrCmp $5 "" +2\r\n  StrCmp $3 2 0 close'),
    ("missing helper accepts a zero DWORD", "nsi", 'StrCmp $3 2 0 close',
     'ReadRegDWORD $5 HKLM "${ARP}" "${value}"\r\n  StrCmp $5 0 +2\r\n  StrCmp $3 2 0 close'),
    ("missing helper uses the old uninstall message", "nsi", MISSING_HOSTCTL,
     "The NDIS 5.1 miniport could not be released, so the kit and its loader stubs were kept. "
     "Release it by hand, then remove the kit again."),
    ("missing helper uses the old component removal message", "nsi",
     f'StrCmp $2 0 done\r\n      MessageBox MB_OK|MB_ICONSTOP "{MISSING_HOSTCTL}"',
     f'StrCmp $2 0 done\r\n      MessageBox MB_OK|MB_ICONSTOP "{REMOVAL_BLOCKED}"'),
    ("the native-load check on every system", "nsi",
     "    ${If} ${IsWin2000}\r\n    ${If} $Ndis51Installed == 1",
     "    ${If} ${IsNT}\r\n    ${If} $Ndis51Installed == 1"),
    ("uninstall ignores a native-load refusal", "nsi", "StrCmp $1 8 ndis51_native_late",
     "StrCmp $1 8 ndis51_uninstall_done"),
    ("uninstall takes an unreadable native state as clear", "nsi",
     "StrCmp $1 9 ndis51_native_late_unread", "StrCmp $1 9 ndis51_uninstall_done"),
    ("Setup takes a USBD skip as a failure", "nsi", "StrCmp $0 3 usbd_missing", ""),
    ("Setup passes its level to the adoption", "nsi",
     """StrCpy $2 ' "$Ndis51Service"'""", """StrCpy $2 ' "$Ndis51Service" 1'"""),
    ("the host register call dropped", "nsi", '    ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host register\' $0\r\n', ""),
    ("the created host service not marked", "nsi", 'WriteRegStr HKLM "${ARP}" "HostService" "1"', 'WriteRegStr HKLM "${ARP}" "HostService" "0"'),
    ("a stale host-service mark not taken back", "nsi",
     '    DeleteRegValue HKLM "${ARP}" "HostService"\r\n    ClearErrors', '    ClearErrors'),
    ("the made service not recorded", "nsi", 'StrCpy $HostMade "1"', 'StrCpy $HostMade "0"'),
    ("the Me library omitted", "nsi", '    File "../build/N51/WKN51M.SYS"\r\n', ""),
    ("the First Edition reading gate is bypassed", "nsi",
     'StrCmp $0 "O" ndis51_vxd ndis_unavailable', "Goto ndis51_vxd"),
    ("the First Edition library is omitted", "nsi", '      File "../build/N51/WKN50F.SYS"\r\n', ""),
    ("the First Edition library is installed on SE and Me", "nsi",
     '    ${If} $LevelSystem == "WIN98"\r\n      File "../build/N51/WKN50F.SYS"',
     '    ${If} $LevelSystem == "WIN98SE"\r\n      File "../build/N51/WKN50F.SYS"'),
    ("the First Edition payload installs at the native default", "nsi",
     'StrCmp $NdisValue "0x500" 0 ndis_unavailable', ""),
    ("the First Edition library is left at rollback", "nsi",
     '    Delete "$SYSDIR\\WKN51\\WKN50F.SYS"\r\n', ""),
    ("the First Edition library is left at removal", "nsi",
     '    Delete /REBOOTOK "$SYSDIR\\WKN51\\WKN50F.SYS"\r\n', ""),
    ("the 9x adoption tool omitted", "nsi", '      File "../build/HOSTCTL.EXE"\r\n      IfErrors ndis_failed\r\n', ""),
    ("the machine report is still in SOFTWARE", "nsi",
     r'!define N51REPORTKEY "System\CurrentControlSet\Control\WdmKit"',
     r'!define N51REPORTKEY "Software\WdmKit"'),
    ("maintenance ignores the recorded adapter's level", "nsi",
     '!insertmacro ReadNdis51Report "$Ndis51ReportAdapter" "WkNdis51ReportVersion"', ""),
    ("a successful write leaves the recorded adapter's override", "nsi",
     '  !insertmacro DeleteKitValue "$Ndis51ReportAdapter" "WkNdis51ReportVersion" unlock\r\n', ""),
    ("the 98 SE and Me override delete runs outside the transaction mutex", "nsi",
     '  StrCmp $7 0 locked\r\n  StrCmp $7 128 locked\r\n', '  Goto locked\r\n'),
    ("Setup deletes the override on Windows 2000 outside the lock", "nsi",
     '  StrCmp $LevelSystem "WIN2000" saved\r\n', '  StrCmp $LevelSystem "WIN2000" locked\r\n'),
    ("the 98 SE and Me level is written before the mutex", "nsi",
     '  StrCmp $LevelSystem "WIN2000" saved\r\n',
     '  StrCmp $LevelSystem "WIN2000" saved\r\n  WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" 0\r\n'),
    ("a level left as found is not read again under the mutex", "nsi",
     '  ${If} $NdisExplicit != 1\r\n  ${AndIf} $NdisLevel == $CurrentNdis\r\n',
     '  ${If} 1 == 0\r\n  ${AndIf} $NdisLevel == $CurrentNdis\r\n'),
    ("an explicit level equal to the one found is read again", "nsi",
     '  ${If} $NdisExplicit != 1\r\n  ${AndIf} $NdisLevel == $CurrentNdis\r\n',
     '  ${If} 1 == 1\r\n  ${AndIf} $NdisLevel == $CurrentNdis\r\n'),
    ("a level that cannot be read again falls through to the write", "nsi",
     '    Goto reread_failed\r\n', '    Goto reread_done\r\n'),
    ("Windows 2000 asks for a restart only when it found an override", "nsi",
     '  done:\r\n    SetRebootFlag true\r\n', '  done:\r\n    StrCmp $5 1 0 +2\r\n      SetRebootFlag true\r\n'),
    ("the machine report is skipped", "nsi", "  Call SaveNdis51Report\r\n", ""),
    ("the machine report ignores 5.0", "nsi",
     'WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" $1',
     'WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" 1'),
    ("the machine report survives layer removal", "nsi",
     '  !insertmacro DeleteKitValue "${N51REPORTKEY}" "Ndis51ReportVersion" ${failure}\r\n', ""),
    ("removal takes unrelated kit settings", "nsi",
     '; Spares other values: the key is removed only when empty.\r\n  DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"',
     '; Spares other values: the key is removed only when empty.\r\n  DeleteRegKey HKLM "${N51REPORTKEY}"'),
    ("the 9x adoption stub omitted", "nsi", '    File "../build/N51/WKN51R.SYS"\r\n', ""),
    ("the route B template is omitted", "nsi",
     '  File "/oname=$PLUGINSDIR\\N6RTPL.TMP" "../build/N51/WKN6R.SYS"\r\n', ""),
    ("the route B template uses a different build output", "nsi",
     '  File "/oname=$PLUGINSDIR\\N6RTPL.TMP" "../build/N51/WKN6R.SYS"',
     '  File "/oname=$PLUGINSDIR\\N6RTPL.TMP" "../build/WKN6R.SYS"'),
    ("the route B template is placed on First Edition", "nsi",
     '      File "../build/N51/WKN50F.SYS"\r\n      IfErrors ndis_failed\r\n'
     '    ${Else}',
     '      File "../build/N51/WKN50F.SYS"\r\n      IfErrors ndis_failed\r\n'
     '      File "../build/N51/WKN6R.SYS"\r\n      IfErrors ndis_failed\r\n    ${Else}'),
    ("rollback leaves the route B template", "nsi", r'Delete "$SYSDIR\WKN51\WKN6R.SYS"', ""),
    ("uninstall leaves the route B template", "nsi", r'Delete /REBOOTOK "$SYSDIR\WKN51\WKN6R.SYS"', ""),
    ("repair skips the route B template", "nsi", 'Call RepairNdis6Template', 'Goto ndis_installed'),
    ("repair copies over a staging collision", "nsi",
     'kernel32::CopyFileA(t R9, t "$R8.NEW", i 1)', 'kernel32::CopyFileA(t R9, t "$R8.NEW", i 0)'),
    ("repair does not verify the copy", "nsi",
     '  Call SameFiles\r\n  Pop $R8\r\n  IfErrors failed', '  Pop $R8'),
    ("interrupted copy rejects matching template", "nsi",
     '    IfErrors 0 ndis51_copy_files',
     '    IfFileExists "$SYSDIR\\WKN51\\WKN6R.SYS" ndis51_repair_failed'),
    ("uninstall leaves pending Route B files", "nsi",
     '    Delete /REBOOTOK "$SYSDIR\\WKN51\\HOSTCTL.EXE.NEW"\r\n', ""),
    ("rollback leaves pending Route B files", "nsi",
     '    Delete "$SYSDIR\\WKN51\\WKN6R.SYS.NEW"\r\n', ""),
    ("Route B accepts a skipped HOSTCTL copy", "nsi",
     '      SetOverwrite on\r\n      File "../build/HOSTCTL.EXE"\r\n      IfErrors ndis_failed',
     '      SetOverwrite try\r\n      File "../build/HOSTCTL.EXE"\r\n      IfErrors ndis_failed'),
    ("rollback stops at a locked template", "nsi",
     '    Delete "$SYSDIR\\WKN51\\WKN6R.SYS"\r\n    Delete "$SYSDIR\\WKN51\\HOSTCTL.EXE"',
     '    Delete "$SYSDIR\\WKN51\\WKN6R.SYS"\r\n'
     '    IfFileExists "$SYSDIR\\WKN51\\WKN6R.SYS" ndis51_clean_failed\r\n'
     '    Delete "$SYSDIR\\WKN51\\HOSTCTL.EXE"'),
    ("uninstall skips unregistering WKN51", "nsi",
     '  !insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep\r\n', ""),
    ("rollback skips unregistering WKN51", "nsi",
     '    !insertmacro UnregisterNdis51Vxd ndis51_clean_failed\r\n', ""),
    ("unregistration is not read back", "nsi", '"StaticVxD" ${failure}\r\n  StrCmp $2 2 0 ${failure}\r\n!macroend',
     '"StaticVxD" ${failure}\r\n!macroend'),
    ("an unreadable receipt drops the record", "nsi",
     '"Ndis51Vxd" ndis51_vxd_registry_keep', '"Ndis51Vxd" ndis51_vxd_kept'),
    ("an unreadable registration deletes the files", "nsi",
     '"StaticVxD" ${failure}\r\n  ${If} $2 != 2', '"StaticVxD" ${foreign}\r\n  ${If} $2 != 2'),
    ("the Win9x scan skips the NDIS 6 marker", "nsi",
     '    !insertmacro RefuseNdis9xMarker "WkNdis6Image"\r\n', ""),
    ("the Win9x scan skips the NDIS 6 cleanup record", "nsi",
     '    !insertmacro RefuseNdis9xMarker "WkNdis6Cleanup"\r\n', ""),
    ("the Win9x scan skips the NDIS 6 intent", "nsi",
     '    !insertmacro RefuseNdis9xMarker "WkNdis6Intent"\r\n', ""),
    ("the Win9x scan permits pending removal values", "nsi",
     '  StrCmp $4 0 0 pending\r\n  pending51:', '  pending51:'),
    ("the Win9x scan permits NDIS 5 pending removal values", "nsi",
     '  StrCmp $4 0 0 pending_ndis51\r\n  net_class:', '  net_class:'),
    ("the Win9x scan names the NDIS 6 key for an NDIS 5 pending value", "nsi",
     '  StrCmp $4 0 0 pending_ndis51\r\n', '  StrCmp $4 0 0 pending\r\n'),
    ("the uninstaller skips the pending finisher", "nsi", '  Call un.SettleNdis6Pending\r\n', ""),
    ("the pending finisher skips the NDIS 5 pending values", "nsi",
     '  Push "Software\\WINWDM\\Ndis51Pending"\r\n  Call un.SettleNdisPendingKey\r\n', ""),
    ("the pending finisher runs any value name", "nsi", '    StrCmp $0 4 settle_run\r\n', ""),
    ("the 9x refusal is not logged", "nsi",
     '    Push "Setup could not confirm that NDIS removal is safe: $Ndis9xRefusal"\r\n'
     '    Call ${prefix}AppendSetupLog\r\n', ""),
    ("the Win9x scan skips the NDIS 5 cleanup record", "nsi",
     '    !insertmacro RefuseNdis9xMarker "WkNdis51Cleanup"\r\n', ""),
    ("the Win9x scan skips the NDIS 5 intent", "nsi",
     '    !insertmacro RefuseNdis9xMarker "WkNdis51Intent"\r\n', ""),
    ("the Win9x scan skips the NDIS 5 private stub", "nsi",
     '    StrCmp $7 "WK51$3.SYS" close_adapter\r\n', ""),
    ("the Win9x scan checks only one loader value", "nsi",
     '    !insertmacro RefuseNdis6Binding "${prefix}" "DeviceVxDs"\r\n', ""),
    ("the Win9x scan tolerates unreadable adoption values", "nsi",
     '  StrCmp $0 2 0 close_adapter\r\n!macroend', '!macroend'),
    ("the Win9x scan omits the transaction mutex", "nsi",
     '  StrCpy $Ndis9xRemovalMutex $6\r\n', ""),
    ("WDM supplement removal bypasses the Win9x scan", "nsi",
     '        Call CheckNdis9xRemoval\r\n', ""),
    ("uninstall skips the Win9x adoption scan", "nsi", 'Call un.CheckNdis9xRemoval', ""),
    ("the native layer lacks an ownership mark", "nsi", '"Ndis51Vxd" 1', '"Ndis51Vxd" 0'),
    ("native VxD ownership is ignored", "nsi", '    StrCmp $0 "$SYSDIR\\WKN51\\WKN51.VXD" 0 ${foreign}\r\n', ""),
    ("an unmarked native folder is repaired", "nsi",
     'StrCmp $1 1 ndis51_copy', 'StrCmp $1 0 ndis51_copy'),
    ("an installed native folder is rewritten", "nsi",
     'StrCmp $1 1 0 ndis_unavailable', 'StrCmp $1 1 ndis51_copy ndis_unavailable'),
    ("a native file is copied before ownership", "nsi",
     '    WriteRegDWORD HKLM "${ARP}" "Ndis51Vxd" 1\r\n    IfErrors ndis_unavailable\r\n'
     '    StrCpy $Ndis51VxdWritten "1"\r\n  ndis51_copy:',
     '  ndis51_copy:\r\n    WriteRegDWORD HKLM "${ARP}" "Ndis51Vxd" 1\r\n'
     '    IfErrors ndis_unavailable\r\n    StrCpy $Ndis51VxdWritten "1"'),
    ("a native copy error is ignored", "nsi",
     '      File "../build/N51/WKN51L.SYS"\r\n      IfErrors ndis_failed',
     '    File "../build/N51/WKN51L.SYS"'),
    ("rollback drops the native mark while the folder remains", "nsi",
     '    IfFileExists "$SYSDIR\\WKN51\\." ndis51_clean_done\r\n', ""),
    ("an interrupted installation is kept at removal", "nsi", '"StaticVxD" ${failure}\r\n  ${If} $2 != 2\r\n',
     '"StaticVxD" ${failure}\r\n  ${If} 1 == 1\r\n'),
    ("the made service not unregistered on a failed mark write", "nsi", 'WriteRegStr HKLM "${ARP}" "HostService" "1"\r\n    IfErrors rollback', 'WriteRegStr HKLM "${ARP}" "HostService" "1"\r\n    IfErrors failed'),
    ("the made service not unregistered on a failed NTSVC install", "nsi", 'ExecWait \'"$INSTDIR\\NTSVC.EXE" install\' $0\r\n    IfErrors rollback', 'ExecWait \'"$INSTDIR\\NTSVC.EXE" install\' $0\r\n    IfErrors failed'),
    ("the rollback unregisters the host unmarked", "nsi", 'StrCmp $HostMade "1" 0 rollback_host_kept', 'StrCmp $HostMade "0" 0 rollback_host_kept'),
    ("the uninstaller unregisters the host unmarked", "nsi", 'StrCmp $9 "1" 0 host_removed', 'StrCmp $9 "0" 0 host_removed'),
)


ROUTE6_ALTERED = (
    ("Win16 NetDi DLL omitted", '  File "/oname=$PLUGINSDIR\\N6ADPT.TMP" "../build/N51/WKN6ADPT.DLL"',
     '', "missing or misplaced NetDi staging payload WKN6ADPT.DLL"),
    ("Win32 NetDi DLL omitted", '  File "/oname=$PLUGINSDIR\\N6A32.TMP" "../build/N51/WKN6A32.DLL"',
     '', "missing or misplaced NetDi staging payload WKN6A32.DLL"),
    ("NetDi existing unowned file accepted", "    StrCmp $R1 $R5 done failed",
     "    Goto done", "verify owned NetDi files"),
    ("NetDi rollback skips pending scan",
     '    Call CheckNdis9xRemoval\r\n    !insertmacro UnregisterNdis51Vxd ndis51_clean_failed',
     '    !insertmacro UnregisterNdis51Vxd ndis51_clean_failed',
     "rollback must check Route B records"),
    ("repair writes to the final name", 'kernel32::CopyFileA(t R9, t "$R8.NEW", i 1)',
     'kernel32::CopyFileA(t R9, t R8, i 1)', "verify the staged .NEW copy"),
    ("publish failure leaves .NEW", '  failed:\r\n    Delete "$R8.NEW"\r\n    SetErrors',
     '  failed:\r\n    SetErrors', "verify the staged .NEW copy"),
    ("first install writes to the final name", '      Call CopyNewNdis6File\r\n      IfErrors ndis_failed',
     '      File "../build/N51/WKN6R.SYS"\r\n      IfErrors ndis_failed',
     "publish a missing template"),
    ("mismatch in an unowned folder",
     '    StrCmp $1 1 0 ndis51_repair_failed\r\n    Call CheckNdis9xRemoval',
     '    Call CheckNdis9xRemoval', "mismatched template requires"),
    ("mismatch accepted before the removal scan",
     '    Call CheckNdis9xRemoval\r\n    Delete "$SYSDIR\\WKN51\\WKN6R.SYS"',
     '    Delete "$SYSDIR\\WKN51\\WKN6R.SYS"\r\n    Call CheckNdis9xRemoval',
     "mismatched template requires"),
    ("mismatch still blocks an owned retry", '    IfErrors 0 ndis51_copy_files',
     '    IfErrors ndis51_repair_failed ndis51_copy_files', "mismatched template requires"),
    ("mismatch deletion failure is ignored",
     '    IfFileExists "$SYSDIR\\WKN51\\WKN6R.SYS" ndis51_repair_failed\r\n    StrCpy $5 1',
     '    StrCpy $5 1', "mismatched template requires"),
    ("comma-listed 9x binding is missed", '    ${${prefix}WordFind} "$7" "," "-1" $7\r\n', "",
     "binding scan must refuse routed leaves"),
    ("path-qualified 9x binding is missed", '    ${${prefix}GetFileName} "$7" $7\r\n', "",
     "binding scan must refuse routed leaves"),
    ("9x binding rejects a long unrelated value", '  ${AndIf} $0 != 234\r\n', "",
     "binding scan must refuse routed leaves"),
    ("9x binding rejects an unrelated registry type", '    ${${prefix}GetFileName} "$7" $7',
     '    StrCmp $5 1 0 close_adapter\r\n    ${${prefix}GetFileName} "$7" $7',
     "binding scan must refuse routed leaves"),
    ("9x scan displays an empty instance", '    StrCpy $3 "(unknown)"',
     '    StrCpy $3 ""', "refusal must name the unknown instance"),
    ("9x refusal omits Device Manager", ', or remove the adapter in Device Manager',
     "", "refusal must name the unknown instance"),
)


FLUSH_ALTERED = (
    ("the DESKTOP staged payload recorded unflushed", "nsi",
     '  !insertmacro Ndis620FlushFile $Ndis620Stage\r\n  IfErrors apply_failed\r\n', ''),
    ("the DESKTOP placement recorded unflushed", "nsi",
     '  !insertmacro Ndis620FlushFile $Ndis620File\r\n  IfErrors apply_failed\r\n', ''),
    ("the wizard's staged payload recorded unflushed", "install",
     '    if (ok && !FlushFileBuffers(out)) ok=FALSE;\r\n', ''),
    ("the wizard's placement recorded unflushed", "install",
     '    if (!ndis6FlushName(layer)) return FALSE;\r\n', ''),
    ("the 6.20 copy staged before its record is on the disk", "nsi",
     '  ; The record on the disk before the name it names is made.\r\n  !insertmacro Ndis620FlushRecord\r\n  IfErrors apply_failed\r\n', ''),
    ("the 6.20 layer moved before its pending record is on the disk", "nsi",
     '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 1\r\n  IfErrors apply_failed\r\n  !insertmacro Ndis620FlushRecord\r\n  IfErrors apply_failed\r\n',
     '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 1\r\n  IfErrors apply_failed\r\n'),
    ("the 6.20 layer moved away before its removal is on the disk", "nsi",
     '    ; A retry can see state 3 in the registry cache after a failed flush.\r\n    !insertmacro Ndis620FlushRecord\r\n    IfErrors take_done\r\n', ''),
    ("the 6.20 removal flushed after the move", "nsi",
     '    ; A retry can see state 3 in the registry cache after a failed flush.\r\n    !insertmacro Ndis620FlushRecord\r\n    IfErrors take_done\r\n  ${EndIf}\r\n  ClearErrors\r\n  Rename "$Ndis620TakeFile" "$R7"\r\n',
     '  ${EndIf}\r\n  ClearErrors\r\n  Rename "$Ndis620TakeFile" "$R7"\r\n  !insertmacro Ndis620FlushRecord\r\n'),
    ("the Windows 95 entry before its record is on the disk", "nsi",
     '      ; The record on the disk before the entry.\r\n      !insertmacro Ndis620FlushRecord\r\n      IfErrors ndis_failed\r\n', ''),
    ("the Windows 95 changed entry before its record is on the disk", "nsi",
     '    !insertmacro Ndis620FlushRecord\r\n    IfErrors ndis95_back\r\n', ''),
    ("the Windows 95 changed entry's failed flush read twice", "nsi",
     '    !insertmacro Ndis620FlushRecord\r\n    IfErrors ndis95_back\r\n    ; Use the same transition marker',
     '    !insertmacro Ndis620FlushRecord\r\n    ${If} ${Errors}\r\n      IfErrors ndis95_back\r\n    ${EndIf}\r\n    ; Use the same transition marker'),
    ("the Windows 95 record not put back after a failed flush", "nsi",
     '      ${Else}\r\n        WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$1"\r\n      ${EndIf}\r\n'
     '      ; The receipt follows the record put back.\r\n',
     '      ${EndIf}\r\n      ; The receipt follows the record put back.\r\n'),
    ("the Windows 95 receipt not put back with the record", "nsi",
     '        StrCpy $R0 "N=$1"\r\n        Call AppendDesktopReceipt\r\n', ''),
    ("the record's key opened without the right to flush it", "nsi",
     't "${ARP}", i 0, i 3, *i .r3) i .r2\'\r\n!endif\r\n  ${If} $2 == 0',
     't "${ARP}", i 0, i 2, *i .r3) i .r2\'\r\n!endif\r\n  ${If} $2 == 0'),
    ("the routed record's key opened in the wrong registry view", "nsi",
     't "${ARP}", i 0, i ${KIT_FLUSH_ACCESS}, *i .r3) i .r2\'\r\n!else',
     't "${ARP}", i 0, i 3, *i .r3) i .r2\'\r\n!else'),
    ("the record's key written but not flushed", "nsi", "    System::Call 'advapi32::RegFlushKey(i r3) i .r2'\r\n", ''),
    ("a failed flush taken for done", "nsi", '  ${If} $2 != 0\r\n    SetErrors\r\n', '  ${If} 1 == 0\r\n    SetErrors\r\n'),
    ("the wizard's next record moved unflushed", "install", ' && written==(DWORD)n && FlushFileBuffers(f);', ' && written==(DWORD)n;'),
    ("the wizard's record not flushed at its name", "install", '    return ndis6FlushName(target);\r\n', '    return TRUE;\r\n'),
    ("the wizard's flush taken for done", "install", '    ok=FlushFileBuffers(h);\r\n', '    ok=TRUE;\r\n'),
)


def selftest():
    t = {key: (SRC / path).read_bytes().decode("ascii") for key, path in FILES.items()}
    sys.path.insert(0, str(SRC / "installer"))
    try:
        from check_nsis import expand_wkn6_source
    finally:
        sys.path.pop(0)
    t["wkn6setup"] = expand_wkn6_source(
        t["wkn6setup"].replace("\r\n", "\n"),
        (SRC / "installer/setup_wkn6_guard.nsh").read_text(encoding="ascii"),
        (SRC / "installer/setup_wkn6_own_signals.nsh").read_text(encoding="ascii"),
    ).replace("\n", "\r\n")
    ok = True
    problems = run(t)
    for p in problems:
        print("  FAIL: " + p)
    if problems:
        print("ndis_package selftest FAILED")
        return False
    for name, key, old, new in ALTERED:
        caught = run(alter(t, key, old, new))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and bool(caught)
    changed_arp = alter(t, "registry", '#define HC_DESKTOP_PRODUCT "WdmKit"',
                        '#define HC_DESKTOP_PRODUCT "WrongKit"')
    passed = run(changed_arp) == ["HOSTCTL and DESKTOP Setup must use the same uninstall record"]
    print("  altered copy mismatched DESKTOP uninstall key %s" % ("caught" if passed else "NOT CAUGHT"))
    ok = ok and passed
    init = "Function un.onInit\r\n"
    version_value = f'HKLM "{WPA_NT_VERSION_KEY}" "CurrentVersion"'
    for line, expected in (
            (f"ReadRegStr $1 {version_value}", True),
            (f"readregdword $1 {version_value} ; version", True),
            (f"; ReadRegStr $1 {version_value}", False),
            (f'WriteRegStr {version_value} "5.1"', False),
            (f'ReadRegStr $1 HKLM "{WPA_NT_VERSION_KEY}" "ProductName"', False)):
        problems = run(alter(t, "wpasetup", init, init + "  " + line + "\r\n"))
        passed = problems == ([WPA_UNINSTALL_VERSION_READ] if expected else [])
        print("  uninstall CurrentVersion check %s: %s" % (line, "passed" if passed else problems))
        ok = ok and passed

    for name, old, new, expected in ROUTE6_ALTERED:
        caught = any(expected in problem for problem in run(alter(t, "nsi", old, new)))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught

    for label in WKN6_INSTALL_REFUSALS:
        old = re.search(rf'  {label}:\r\n    StrCpy \$Wkn6RemovalMessage[^\r\n]+\r\n', t["wkn6setup"])[0]
        changed = alter(t, "wkn6setup", old, f"  {label}:\r\n    Goto install_stop\r\n")
        caught = f"{WKN6_INSTALL_LOG}: {label}" in run(changed)
        print("  altered copy %-40s %s" % (label + " bypasses the refusal message", "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught
    include = '!include "setup_wkn6xp.nsh"\r\n!endif\r\n'
    changed = alter(t, "wpasetup", 'Var QueuedHit ; shared with the deferred carrier removal in setup_wkn6xp.nsh\r\n', '')
    changed = alter(changed, "wpasetup", include, include + "Var QueuedHit\r\n")
    caught = "wpasetup.nsi: Var QueuedHit must precede the setup_wkn6xp.nsh include" in run(changed)
    print("  altered copy %-40s %s" % ("QueuedHit declared after the include", "caught" if caught else "NOT CAUGHT"))
    ok = ok and caught
    preflight_end = "  ${EndIf}\r\n  Call PreflightWindows7"
    changed = alter(t, "nsi", "    Call CheckInstallDestination\r\n" + preflight_end,
                    "    ${If} $RepairInstall != 1\r\n"
                    "      Call CheckInstallDestination\r\n"
                    "    ${EndIf}\r\n" + preflight_end)
    caught = NDIS620_REPAIR_PREFLIGHT in run(changed)
    print("  altered copy %-40s %s" %
          ("repair skips destination validation", "caught" if caught else "NOT CAUGHT"))
    ok = ok and caught
    choice = "  Call CheckNativeWdmChoice\r\n"
    validation = "    Call CheckInstallDestination\r\n" + preflight_end
    changed = alter(t, "nsi", choice + "  ; Destination validation",
                    "  ; Destination validation")
    changed = alter(changed, "nsi", validation, validation + "\r\n" + choice)
    caught = NDIS620_REPAIR_PREFLIGHT in run(changed)
    print("  altered copy %-40s %s" %
          ("base checks WDM after preflight", "caught" if caught else "NOT CAUGHT"))
    ok = ok and caught
    for name, key, old, new in FLUSH_ALTERED:
        caught = FLUSH_FAULT in run(alter(t, key, old, new))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught
    for key in ("mac", "ntcfg"):
        for operation in ("Allocate", "Free", "Acquire", "Release"):
            u = dict(t)
            u[key] += "\r\nNdis" + operation + "SpinLock(&lock);\r\n"
            caught = run(u)
            print("  altered copy %s Ndis%sSpinLock %s" %
                  (FILES[key], operation, "caught" if caught else "NOT CAUGHT"))
            ok = ok and bool(caught)
    # Verify that moves trigger the ordering check itself, even if the
    # relocated command also breaks a local branch check.
    for name, moved, anchor in (
            ("the WPA supplicant removed before the transaction", NDIS51_WPA_UNINSTALL, NDIS51_UNINSTALL),
            ("the WDM supplement removed before the transaction", NDIS51_SUPPLEMENT_DELETE, NDIS51_NATIVE),
    ):
        changed = alter(alter(t, "nsi", "    " + moved, "    StrCpy $0 $0"), "nsi", anchor,
                        moved + "\r\n    " + anchor)
        caught = any("removed before the NDIS 5.1 decision" in problem for problem in run(changed))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught
    for name, moved, anchor in (
            ("the native-load check moved after the transaction", NDIS51_NATIVE, NDIS51_UNINSTALL),
            ("the WDM 1.20 mark moved before the native check", WDM120_MARK, NDIS51_NATIVE),
            ("the WDM 1.20 mark moved before the transaction", WDM120_MARK, NDIS51_UNINSTALL)):
        changed = alter(alter(t, "nsi", moved, ""), "nsi", anchor, anchor + "\r\n    " + moved)
        caught = any("must precede the WDM 1.20 mark" in problem for problem in run(changed))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught
    for value in NDIS51_JOURNAL_VALUES:
        line = f'  DeleteRegValue HKLM "${{ARP}}" "{value}"\r\n'
        caught = run(alter(t, "nsi", line, ""))
        rejected = f"desktop.nsi: successful kit cleanup leaves {value}" in caught
        print("  altered copy %-40s %s" % ("cleanup leaves " + value, "caught" if rejected else "NOT CAUGHT"))
        ok = ok and rejected
    moved = alter(alter(t, "nsi", NDIS51_MUTEX, ""), "nsi", NDIS51_UNINSTALL,
                  NDIS51_UNINSTALL + "\r\n    " + NDIS51_MUTEX)
    caught = any("must create the removal mutex" in error for error in run(moved))
    print("  altered copy %-40s %s" % ("removal mutex after the transaction", "caught" if caught else "NOT CAUGHT"))
    ok = ok and caught
    removal = nsi_block(t["nsi"], "Function CheckNdisRemoval", "FunctionEnd")
    for name, variant in (
            ("component removal mutex dropped", removal.replace("    " + NDIS51_MUTEX + "\r\n", "")),
            ("component removal mutex after scan",
             removal.replace("    " + NDIS51_MUTEX + "\r\n", "")
             .replace(NDIS51_SCAN, NDIS51_SCAN + "\r\n    " + NDIS51_MUTEX))):
        caught = run(alter(t, "nsi", removal, variant))
        rejected = any("removing NDIS must create its removal mutex" in error for error in caught)
        print("  altered copy %-40s %s" % (name, "caught" if rejected else "NOT CAUGHT"))
        ok = ok and rejected
    # Issue 0013: the registration decision kept in $6 across the NetDi
    # receipt reads, and the unregistration after the files.
    unregister = "  !insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep\r\n"
    removed = "    ndis6_template_removed:\r\n"
    for name, flag, later, expected in (
            ("uninstall unregisters after the files", "", "    !insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep\r\n",
             "uninstall must unregister WKN51 before deleting"),
            ("uninstall keeps the registration flag in $6", "  StrCpy $6 1\r\n",
             "    StrCmp $6 1 0 +2\r\n    !insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep\r\n", CLOBBER_FAULT)):
        changed = alter(alter(t, "nsi", unregister, flag), "nsi", removed, removed + later)
        caught = any(expected in problem for problem in run(changed))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and caught
    rollback = "    !insertmacro UnregisterNdis51Vxd ndis51_clean_failed\r\n"
    files = '    RMDir "$SYSDIR\\WKN51"\r\n'
    changed = alter(alter(t, "nsi", rollback, ""), "nsi", files, files + rollback)
    caught = any("rollback must unregister WKN51 before deleting" in problem for problem in run(changed))
    print("  altered copy %-40s %s" % ("rollback unregisters after the files", "caught" if caught else "NOT CAUGHT"))
    ok = ok and caught
    cleanup = "!insertmacro RemoveKitRecords"
    un = nsi_block(t["nsi"], 'Section "Uninstall"', "SectionEnd")
    early = un.replace(cleanup, "").replace(NDIS51_UNINSTALL, cleanup + "\r\n    " + NDIS51_UNINSTALL)
    caught = run(alter(t, "nsi", un, early))
    print("  altered copy %-40s %s" % ("entry cleanup before the transaction", "caught" if caught else "NOT CAUGHT"))
    ok = ok and any("transaction must finish before" in error for error in caught)
    # The record-0093 exemption covers only its own whole lines, once, in the 9x block.
    probe = ARP_GONE_PROBE[2]
    for name, variant in (
            ("kit-record probe repeated after the 9x block",
             un.replace('    Delete "$WINDIR\\WINWDM.BAK"\r\n  ${EndIf}',
                        '    Delete "$WINDIR\\WINWDM.BAK"\r\n  ${EndIf}\r\n  ' + probe, 1)),
            ("kit-record probe outside a 9x block",
             un.replace("  ${IfNot} ${IsNT}\r\n    ; The kit key must be gone", "  ${If} 1 == 1\r\n    ; The kit key must be gone", 1))):
        if variant == un:
            print("  altered copy %-40s %s" % (name, "NOT APPLIED"))
            ok = False
            continue
        caught = run(alter(t, "nsi", un, variant))
        rejected = any("record after deleting it" in error or "in its 9x block" in error for error in caught)
        print("  altered copy %-40s %s" % (name, "caught" if rejected else "NOT CAUGHT"))
        ok = ok and rejected
    print("ndis_package selftest %s" % ("passed" if ok else "FAILED"))
    return ok


def main(argv):
    if argv != ["selftest"]:
        print(__doc__.split("\n\n")[1])
        return 2
    return 0 if selftest() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
