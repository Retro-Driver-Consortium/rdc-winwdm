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
   uninstaller releases the recorded miniport and stops when that release
   fails, and the stubs are deleted only when HOSTCTL ndis51 inuse finds no
   adopted service left.
4. WPA requires the kit's NDIS layer on Windows 95 and NT 4.0 and the
   NDIS supplement on Windows 98 First Edition. Second Edition, Me and
   2000 can use native NDIS and skip the layer check.

5. Neither the NT 3.1 MAC nor its shared NT helper source names any of the
   four NDIS spin lock routines absent from NT 3.1's NDIS.SYS.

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
FILES = {
    "oemsetup": "ndis/oemsetup.inf",
    "wkndis95": "ndis/wkndis95.inf",
    "mac": "ndis/wkn31mac.c",
    "ntcfg": "ndis/wkntrnt.c",
    "node": "ndis/wkndisnode.c",
    "install": "gui/install.c",
    "nsi": "installer/desktop.nsi",
    "wpasetup": "installer/wpasetup.nsi",
    "wknwpap": "ndis/wknwpap.inf",
    "gui": "installer/build_gui.py",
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
    return names


def deleted(block):
    return {m.group(1).replace("\\", "/").split("/")[-1].upper()
            for m in re.finditer(r'^\s*Delete\s+(?:/REBOOTOK\s+)?"([^"]+)"', block, re.M)}


def has(text, *tokens):
    """Whether text holds the tokens in order, only whitespace between them."""
    return re.search(r"\s+".join(re.escape(t) for t in tokens), text) is not None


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
    if not has(change, 'StrCmp $LevelSystem "WIN98" enforce_dependency',
               '${If} $LevelSystem == "WIN98SE"', '${OrIf} $LevelSystem == "WINME"',
               "${OrIf}", "${IsWin2000}",
               "Goto keep", "${EndIf}", "enforce_dependency:"):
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
    door = nsi_block(t["wpasetup"], "${If} ${IsWin2000}", '${ElseIf} $LevelSystem == "WIN98"')
    door = door[:door.find("${ElseIf}")] if "${ElseIf}" in door else door
    if "WKNWPAP.SYS" in door:
        fail("wpasetup.nsi: the 2000 door's removal guard reads its file")
    if not has(door, "EnumRegKey", "$2", "HKLM", '"${NETTRANS}"', "$1", "IfErrors", "door_installed",
               "StrCmp", "$2", '""', "door_clear"):
        fail("wpasetup.nsi: the 2000 door's guard does not walk the NetTrans class to its end")
    if not has(door, "ReadRegStr", "$3", "HKLM", '"${NETTRANS}\\$2"', '"ComponentId"',
               "StrCmp", "$3", '"WKNWPAP"', "door_installed"):
        fail("wpasetup.nsi: the 2000 door's guard does not match its ComponentId")
    if "{4D36E975-E325-11CE-BFC1-08002BE10318}" not in nsi_block(t["wpasetup"], "!define NETTRANS", "\n"):
        fail("wpasetup.nsi: NETTRANS is not the NetTrans class key")
    if not has(t["wknwpap"], "[WKNWPAP.ndi.Remove]", "DelFiles", "=", "WKNWPAP.CopyFiles"):
        fail("wknwpap.inf: the removal does not delete the door's file")
    if not has(t["wknwpap"], "[WKNWPAP.ndi.Remove.Services]", "DelService", "=", "WKNWPAP"):
        fail("wknwpap.inf: the removal does not delete the door's service")


def check_installers(t, fail):
    m = re.search(r"ndisFiles\[\]=\{([^}]*)\}", t["install"])
    wizard = {x.strip().strip('"').upper() for x in m.group(1).split(",")} if m else set()
    if wizard != NT_FOLDER:
        fail("install.c: the NDIS folder's files are %s, not %s" % (sorted(wizard), sorted(NT_FOLDER)))
    if '#define NDIS_HOST "WKNDIS.SYS"' not in t["install"]:
        fail("install.c: the host is not WKNDIS.SYS")
    staged = set(re.findall(r'\("([A-Z0-9]+\.(?:SYS|INF))",', t["gui"]))
    if staged != NT_FOLDER | {"WKNDIS.SYS"}:
        fail("build_gui.py: stages %s" % sorted(staged))
    section = nsi_block(t["nsi"], 'Section /o "NDIS layer', "SectionEnd")
    cleanup = nsi_block(t["nsi"], "Function NdisCleanup", "FunctionEnd")
    uninstall_all = nsi_block(t["nsi"], 'Section "Uninstall"', "SectionEnd")
    uninstall = nsi_block(uninstall_all, "; The optional NDIS layer", "!endif")
    w2k = nsi_block(section, "File /oname=WKN51.TMP", "${ElseIf}")
    nt = nsi_block(section, "File /oname=OEMSETUP.INF", "${Else}")
    w95 = nsi_block(section, "File /oname=WKNDIS95.INF", "${EndIf}")
    w2k_stems = ("WKN51", "WKN51U", "WKN51K")
    if packed(w2k) != {stem + ".TMP" for stem in w2k_stems}:
        fail("desktop.nsi: packs %s on Windows 2000" % sorted(packed(w2k)))
    if packed(nt) != NT_FOLDER | {"WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on NT" % sorted(packed(nt)))
    if packed(w95) != {"WKNDIS95.INF", "WKNDIS95.SYS", "WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on Windows 95" % sorted(packed(w95)))
    w2k_guard = nsi_block(section, '${If} ${IsWin2000}', '${ElseIf}').split("MessageBox", 1)[0]
    for stem in w2k_stems:
        dest = r'"$SYSDIR\drivers\%s.SYS"' % stem
        if 'FileExists} ' + dest not in w2k_guard:
            fail("desktop.nsi: Setup must refuse a pre-existing %s.SYS" % stem)
        if (r'Rename "$INSTDIR\NDIS\%s.TMP" ' % stem) + dest not in w2k:
            fail("desktop.nsi: the Windows 2000 stub %s.SYS is not moved to System32\\Drivers" % stem)
    # The adoption and its record are one transaction (record 0044, question
    # 466): a miniport named by /NDIS51=SERVICE is adopted, its record is
    # written for the uninstaller, and a failed record undoes the adoption.
    if not has(section, '${If} $InstalledNdis == 1', '${If} ${IsWin2000}',
               'Call ConfigureNdis51Service', 'IfErrors 0 +2', 'Call MaintenanceFailed',
               '${EndIf}', 'Goto ndis_done'):
        fail("desktop.nsi: maintenance skips NDIS 5.1 service configuration")
    fresh = re.sub(r"^ *;[^\n]*\n", "", section, flags=re.M)
    if not has(fresh, 'SetOverwrite lastused', 'SetOutPath "$INSTDIR"',
               'IfErrors ndis_failed', '${If} ${IsWin2000}',
               'WriteRegDWORD HKLM "${ARP}" "Ndis51" 1', 'IfErrors ndis_failed',
               'WriteRegDWORD HKLM "${ARP}" "Ndis51K" 1', 'IfErrors ndis_failed',
               'Call ConfigureNdis51Service', 'IfErrors ndis_failed'):
        fail("desktop.nsi: fresh install skips NDIS 5.1 service configuration")
    adopt = nsi_block(t["nsi"], "Function ConfigureNdis51Service", "FunctionEnd")
    if not has(adopt, 'ndis51 adopt "$Ndis51Service"\' $0', 'IfErrors failed', 'StrCmp $0 0 0 failed'):
        fail("desktop.nsi: the installer does not adopt the miniport named by /NDIS51=SERVICE")
    if not has(adopt, 'WriteRegStr HKLM "${ARP}" "Ndis51Service" "$Ndis51Service"', 'IfErrors undo'):
        fail("desktop.nsi: the adopted miniport is not recorded for the uninstaller")
    if not has(adopt, 'ndis51 release "$Ndis51Service"\' $0', 'IfErrors keep',
               'StrCmp $0 0 failed', 'keep:', 'StrCpy $Ndis51Kept "1"'):
        fail("desktop.nsi: a failed record does not undo the adoption")
    if not has(adopt, 'StrCmp $0 0 0 failed', '${If} $NdisRouteOffered == 1',
               '${AndIf} $NdisRequested != ""', 'Call WriteRoutedNdisVersion', 'IfErrors undo'):
        fail("desktop.nsi: the adopted service must receive its requested report choice")
    # The uninstaller releases the recorded miniport before anything is
    # deleted, and a release that fails for a miniport still adopted keeps the
    # kit. A miniport already released by hand leaves no WkNdis51Image under
    # its Parameters, and only that absence is taken as released.
    release = nsi_block(uninstall_all, 'ndis51 release "$0"', "ndis51_check:")
    if not release:
        fail("desktop.nsi: the uninstaller does not release the recorded miniport")
    if 'StrCmp $1 0 ndis51_check' not in release:
        fail("desktop.nsi: the uninstaller ignores a failed release")
    if 'ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"' not in release:
        fail("desktop.nsi: a failed release does not tell an already released miniport from a stuck one")
    if 'StrCmp $2 "" ndis51_check' not in release:
        fail("desktop.nsi: an already released miniport is not taken as released")
    if 'Abort' not in release:
        fail("desktop.nsi: a failed release does not stop the uninstall before it deletes the kit")
    # The stubs are shared by adopted miniports the install may not have made,
    # and an adoption made by hand is not recorded in the entry, so the
    # uninstaller asks HOSTCTL ndis51 inuse to walk the services for
    # WkNdis51Image (adopt writes it, release removes it) before anything is
    # deleted: RegEnumKey and RegQueryValueEx tell a clean end and an absent
    # value from a failure, which NSIS's EnumRegKey cannot. Exit 0 alone lets
    # the stubs and the kit go; any other exit, or HOSTCTL failing to start,
    # stops the uninstall before the entry, HOSTCTL.EXE and the stubs are
    # deleted, so the user can release the rest and remove the kit again.
    inuse = 'ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" ndis51 inuse\' $1'
    if inuse not in uninstall_all:
        fail("desktop.nsi: the uninstaller does not ask HOSTCTL ndis51 inuse")
    if 'StrCmp $1 0 ndis51_scan_done' not in uninstall_all:
        fail("desktop.nsi: an exit code other than 0 does not stop the uninstall")
    if 'IfErrors ndis51_scan_keep' not in uninstall_all:
        fail("desktop.nsi: HOSTCTL ndis51 inuse failing to start does not stop the uninstall")
    keep = nsi_block(uninstall_all, "ndis51_scan_keep:", "ndis51_scan_done:")
    if 'Abort' not in keep:
        fail("desktop.nsi: an adopted miniport left does not stop the uninstall before it deletes the kit")
    # The inuse scan runs before the entry is deleted, so a stop there leaves
    # the kit able to recover.
    entry = uninstall_all.find('DeleteRegKey HKLM "${ARP}"')
    inuse_at = uninstall_all.find(inuse)
    if inuse_at < 0 or entry < 0 or inuse_at > entry:
        fail("desktop.nsi: the inuse scan does not run before the uninstall entry is deleted")
    # The stubs are deleted only where the Ndis51 mark says this kit placed
    # them, after the scan above found no adopted service left.
    stubs = nsi_block(uninstall, '${If} $Ndis51Installed == 1', "${EndIf}")
    for stem in w2k_stems:
        if r'Delete /REBOOTOK "$SYSDIR\drivers\%s.SYS"' % stem not in stubs:
            fail("desktop.nsi: %s.SYS is not deleted only when the Ndis51 mark is set" % stem)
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
    if not has(gate, "StrCmp", "$1", "1", "ndis51_copy",
               "IfFileExists", r'"$SYSDIR\WKN51\."', "ndis_unavailable", "ClearErrors",
               "WriteRegDWORD", "HKLM", '"${ARP}"', '"Ndis51Vxd"', "1", "IfErrors", "ndis_unavailable",
               "StrCpy", "$Ndis51VxdWritten", '"1"'):
        fail("desktop.nsi: native repair requires ownership, and fresh copies require a new mark")
    if not has(native, "ndis51_registered:", "StrCmp", "$1", "1", "ndis51_vxd_ready", "ndis_unavailable"):
        fail("desktop.nsi: Setup must treat a matching owned registration as installed")
    if "WriteRoutedNdisVersion" in native or "ndis51 version" in native:
        fail("desktop.nsi: 98 SE and Me reporting must be set after adoption with the installed kit")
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
    if not has(native_cleanup, "RMDir", r'"$SYSDIR\WKN51"', "IfFileExists", r'"$SYSDIR\WKN51\."',
               "ndis51_clean_done", "DeleteRegValue", "HKLM", '"${ARP}"', '"Ndis51Vxd"'):
        fail("desktop.nsi: rollback must keep the ownership mark until the native folder is gone")
    native_remove = nsi_block(uninstall_all, 'ReadRegDWORD $0 HKLM "${ARP}" "Ndis51Vxd"',
                              "ndis51_vxd_kept:")
    if not has(native_remove, "ReadRegStr", "$0", "HKLM", '"${N51VXD}"', '"StaticVxD"',
               "StrCmp", "$0", path, "ndis51_vxd_unregister", "StrCmp", "$0", '""', "0",
               "ndis51_vxd_kept", "IfErrors", "ndis51_vxd_owned", "ndis51_vxd_kept"):
        fail("desktop.nsi: removal must accept an owned unregistered folder and leave foreign registrations alone")
    everything = packed(section)
    if not everything:
        fail("desktop.nsi: no NDIS section")
    for name in sorted(everything - deleted(uninstall)):
        fail("desktop.nsi: the uninstaller does not delete %s" % name)
    for name in sorted(everything - deleted(cleanup)):
        fail("desktop.nsi: NdisCleanup does not delete %s" % name)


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
    if 'DeleteRegValue HKLM "${ARP}" "HostService"' not in nsi:
        fail("desktop.nsi: a stale host-service mark is not taken back before registering")
    if 'WriteRegStr HKLM "${ARP}" "HostService" "1"' not in nsi:
        fail("desktop.nsi: a host service this kit made is not marked in the ARP key")
    install = nsi_block(nsi, 'Section "-WINWDM base"', "SectionEnd")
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


def run(t):
    problems = []
    for check in (check_oemsetup, check_wkndis95, check_installers,
                  check_supplicant_gates, check_host, check_nt31_locks):
        check(t, problems.append)
    return problems


def alter(t, key, old, new, count=1):
    if old not in t[key]:
        raise SystemExit("ndis_package: altered copy: %r not in %s" % (old, FILES[key]))
    u = dict(t)
    u[key] = t[key].replace(old, new, count)
    return u


ALTERED = (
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
    ("the 2000 door's guard by its file", "wpasetup", '    StrCpy $1 0\r\n    door_loop:', '    IfFileExists "$SYSDIR\\drivers\\WKNWPAP.SYS" door_installed\r\n    StrCpy $1 0\r\n    door_loop:'),
    ("the 2000 door's class read error taken as clear", "wpasetup", '      IfErrors door_installed\r\n      StrCmp $2 "" door_clear', '      IfErrors door_clear\r\n      StrCmp $2 "" door_clear'),
    ("the 2000 door's ComponentId not matched", "wpasetup", 'StrCmp $3 "WKNWPAP" door_installed', 'StrCmp $3 "WKNWPAP" door_clear'),
    ("the 2000 door's INF keeps its file", "wknwpap", "[WKNWPAP.ndi.Remove]\r\nDelFiles = WKNWPAP.CopyFiles\r\n", "[WKNWPAP.ndi.Remove]\r\n"),
    ("the 2000 door's INF keeps its service", "wknwpap", "DelService = WKNWPAP\r\n", ""),
    ("the desktop onSelChange's 2000 skip dropped", "nsi", '  ${OrIf} ${IsWin2000}\r\n    Goto keep\r\n', "\r\n"),
    ("a 2000 stub dropped", "nsi", '    File /oname=WKN51U.TMP "../build/WKN51U.SYS"\r\n', ""),
    ("the KMDF stub guard dropped", "nsi", '    ${OrIf} ${FileExists} "$SYSDIR\\drivers\\WKN51K.SYS"\r\n', ""),
    ("the KMDF stub dropped", "nsi", '    File /oname=WKN51K.TMP "../build/WKN51K.SYS"\r\n', ""),
    ("the 2000 stub renamed to the host's", "nsi", 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKN51.SYS"', 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"'),
    ("the uninstaller keeps WKN51.SYS", "nsi", '      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n', ""),
    ("the cleanup keeps a 2000 staged stub", "nsi", '  Delete "$INSTDIR\\NDIS\\WKN51.TMP"\r\n', ""),
    ("maintenance skips adoption", "nsi", '      Call ConfigureNdis51Service\r\n', ""),
    ("fresh install jumps past adoption", "nsi", '    ; A kit that placed only WKN51.SYS',
     '    Goto ndis_installed\r\n    ; A kit that placed only WKN51.SYS'),
    ("the adoption command dropped", "nsi", 'ndis51 adopt "$Ndis51Service"', ""),
    ("a failed record does not undo", "nsi", 'ndis51 release "$Ndis51Service"', ""),
    ("the release result not checked", "nsi", 'StrCmp $1 0 ndis51_check', ""),
    ("a failed release no longer stops the uninstall", "nsi", '        Abort\r\n    ndis51_check:', '    ndis51_check:'),
    ("an already released miniport taken as stuck", "nsi", 'StrCmp $2 "" ndis51_check', ""),
    ("a nonzero exit taken as clear", "nsi", "StrCmp $1 0 ndis51_scan_done", "StrCmp $1 1 ndis51_scan_done"),
    ("a failed start not stopped", "nsi", "IfErrors ndis51_scan_keep\r\n", ""),
    ("an adopted miniport left does not stop the uninstall", "nsi", '          Abort\r\n        ndis51_scan_done:', '        ndis51_scan_done:'),
    ("the stubs deleted without the Ndis51 mark", "nsi", '    ${If} $Ndis51Installed == 1\r\n      ; The stubs were placed by this kit (the Ndis51 mark), and the scan\r\n      ; above found no adopted miniport left, so they are deleted now (record\r\n      ; 0044, section 3.4).\r\n      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51U.SYS"\r\n      ReadRegDWORD $R9 HKLM "${ARP}" "Ndis51K"\r\n      ${If} $R9 == 1\r\n        Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51K.SYS"\r\n      ${EndIf}\r\n    ${EndIf}\r\n', '    Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n    Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51U.SYS"\r\n    Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51K.SYS"\r\n'),
    ("the host register call dropped", "nsi", '    ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host register\' $0\r\n', ""),
    ("the created host service not marked", "nsi", 'WriteRegStr HKLM "${ARP}" "HostService" "1"', 'WriteRegStr HKLM "${ARP}" "HostService" "0"'),
    ("a stale host-service mark not taken back", "nsi", 'DeleteRegValue HKLM "${ARP}" "HostService"', ''),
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
    ("the adopted service's version is skipped", "nsi",
     "    Call WriteRoutedNdisVersion\r\n    IfErrors undo\r\n", ""),
    ("the Net instance's version is set during Setup", "nsi",
     "  ndis51_vxd_ready:\r\n",
     "  ndis51_vxd_ready:\r\n    Call WriteRoutedNdisVersion\r\n"),
    ("the 9x adoption stub omitted", "nsi", '    File "../build/N51/WKN51R.SYS"\r\n', ""),
    ("the native layer lacks an ownership mark", "nsi", '"Ndis51Vxd" 1', '"Ndis51Vxd" 0'),
    ("native VxD ownership is ignored", "nsi", 'StrCmp $0 "$SYSDIR\\WKN51\\WKN51.VXD" ndis51_vxd_unregister',
     'Goto ndis51_vxd_unregister'),
    ("an unmarked native folder is repaired", "nsi",
     'StrCmp $1 1 ndis51_copy', 'StrCmp $1 0 ndis51_copy'),
    ("an installed native folder is rewritten", "nsi",
     'StrCmp $1 1 ndis51_vxd_ready ndis_unavailable', 'StrCmp $1 1 ndis51_copy ndis_unavailable'),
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
    ("an interrupted installation is kept at removal", "nsi",
     'IfErrors ndis51_vxd_owned ndis51_vxd_kept', 'Goto ndis51_vxd_kept'),
    ("the made service not unregistered on a failed mark write", "nsi", 'WriteRegStr HKLM "${ARP}" "HostService" "1"\r\n    IfErrors rollback', 'WriteRegStr HKLM "${ARP}" "HostService" "1"\r\n    IfErrors failed'),
    ("the made service not unregistered on a failed NTSVC install", "nsi", 'ExecWait \'"$INSTDIR\\NTSVC.EXE" install\' $0\r\n    IfErrors rollback', 'ExecWait \'"$INSTDIR\\NTSVC.EXE" install\' $0\r\n    IfErrors failed'),
    ("the rollback unregisters the host unmarked", "nsi", 'StrCmp $HostMade "1" 0 rollback_host_kept', 'StrCmp $HostMade "0" 0 rollback_host_kept'),
    ("the uninstaller unregisters the host unmarked", "nsi", 'StrCmp $9 "1" 0 host_removed', 'StrCmp $9 "0" 0 host_removed'),
)


def selftest():
    t = {key: (SRC / path).read_bytes().decode("ascii") for key, path in FILES.items()}
    ok = True
    problems = run(t)
    for p in problems:
        print("  FAIL: " + p)
    ok = not problems
    for name, key, old, new in ALTERED:
        caught = run(alter(t, key, old, new))
        print("  altered copy %-40s %s" % (name, "caught" if caught else "NOT CAUGHT"))
        ok = ok and bool(caught)
    for key in ("mac", "ntcfg"):
        for operation in ("Allocate", "Free", "Acquire", "Release"):
            u = dict(t)
            u[key] += "\r\nNdis" + operation + "SpinLock(&lock);\r\n"
            caught = run(u)
            print("  altered copy %s Ndis%sSpinLock %s" %
                  (FILES[key], operation, "caught" if caught else "NOT CAUGHT"))
            ok = ok and bool(caught)
    # The inuse scan moved after the stubs are deleted: it then runs too late
    # to keep them. Built by two replacements (one replace cannot move a line),
    # and held to the same failure as the altered copies.
    inuse = 'ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" ndis51 inuse\' $1'
    stub = 'Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"'
    moved = alter(alter(t, "nsi", inuse, ""), "nsi", stub, stub + "\r\n      " + inuse)
    caught = run(moved)
    print("  altered copy %-40s %s" % ("the scan moved after the stub deletion", "caught" if caught else "NOT CAUGHT"))
    ok = ok and bool(caught)
    print("ndis_package selftest %s" % ("passed" if ok else "FAILED"))
    return ok


def main(argv):
    if argv != ["selftest"]:
        print(__doc__.split("\n\n")[1])
        return 2
    return 0 if selftest() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
