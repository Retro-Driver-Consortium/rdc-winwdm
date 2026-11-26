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
   WKN51.SYS and WKN51U.SYS under staged names and moves them to the
   system's DRIVERS folder (record 0044, question 466);
   its uninstaller and its NdisCleanup delete by name every file its NDIS
   section packs. On Windows 2000 the adoption named by /NDIS51=SERVICE and
   its record are one transaction (a failed record undoes the adoption), the
   uninstaller releases the recorded miniport and stops when that release
   fails, and the stubs are deleted only when a scan finds no adopted
   service left.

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


def scan_flow(scan):
    """The scan's branches, read from its own labels and jumps: for each
    decision, the label it leads to, or None where the decision is missing.
    A branch rerouted to the wrong label is caught, not just a dropped line.
    EnumRegKey sets its error flag only when the key cannot be opened, so the
    scan stops on the error flag and ends only on an empty name (clean end)."""
    def branches(anchor):
        i = scan.find(anchor)
        if i < 0:
            return None
        out = []
        for line in scan[i + len(anchor):].split("\r\n"):
            s = line.strip()
            if not s or s.startswith(";"):
                continue
            if s.endswith(":"):
                break
            parts = s.split()
            if parts:
                out.append((parts[0], parts[-1]))
        return out

    def target(anchor, op, index=0):
        found = [t for o, t in (branches(anchor) or []) if o == op]
        return found[index] if len(found) > index else None

    return {
        "services_error": target('EnumRegKey $0 HKLM "System\\CurrentControlSet\\Services" $1', "IfErrors"),
        "services_end": target('EnumRegKey $0 HKLM "System\\CurrentControlSet\\Services" $1', "StrCmp"),
        "service_error": target('EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3', "IfErrors"),
        "service_parameters": target('EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3', "StrCmp", 0),
        "service_end": target('EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3', "StrCmp", 1),
        "parameters_error": target('EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" 0', "IfErrors"),
        "value_absent": target('ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"', "StrCmp"),
        "value_found": target('ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"', "Goto"),
    }


def packed(block):
    names = set()
    for m in re.finditer(r'^\s*File\s+(?:/oname=(\S+)\s+)?"([^"]+)"', block, re.M):
        names.add((m.group(1) or m.group(2).replace("\\", "/").split("/")[-1]).upper())
    return names


def deleted(block):
    return {m.group(1).replace("\\", "/").split("/")[-1].upper()
            for m in re.finditer(r'^\s*Delete\s+(?:/REBOOTOK\s+)?"([^"]+)"', block, re.M)}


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
    if packed(w2k) != {"WKN51.TMP", "WKN51U.TMP"}:
        fail("desktop.nsi: packs %s on Windows 2000" % sorted(packed(w2k)))
    if packed(nt) != NT_FOLDER | {"WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on NT" % sorted(packed(nt)))
    if packed(w95) != {"WKNDIS95.INF", "WKNDIS95.SYS", "WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on Windows 95" % sorted(packed(w95)))
    if 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKN51.SYS"' not in w2k:
        fail("desktop.nsi: the Windows 2000 stub WKN51.SYS is not moved to System32\\Drivers")
    if 'Rename "$INSTDIR\\NDIS\\WKN51U.TMP" "$SYSDIR\\drivers\\WKN51U.SYS"' not in w2k:
        fail("desktop.nsi: the Windows 2000 stub WKN51U.SYS is not moved to System32\\Drivers")
    # The adoption and its record are one transaction (record 0044, question
    # 466): a miniport named by /NDIS51=SERVICE is adopted, its record is
    # written for the uninstaller, and a failed record undoes the adoption.
    adopt = nsi_block(section, 'ndis51 adopt "$Ndis51Service"', "ndis51_noadopt:")
    if not adopt:
        fail("desktop.nsi: the installer does not adopt the miniport named by /NDIS51=SERVICE")
    if 'WriteRegStr HKLM "${ARP}" "Ndis51Service"' not in adopt:
        fail("desktop.nsi: the adopted miniport is not recorded for the uninstaller")
    if 'ndis51 release "$Ndis51Service"' not in adopt:
        fail("desktop.nsi: a failed record does not undo the adoption")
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
    # The stubs are shared by adopted miniports the install may not have made;
    # the uninstaller scans every service for WkNdis51Image, the mark adopt
    # writes under Parameters and release removes, and stops while an adopted
    # miniport is left, before the entry, HOSTCTL.EXE and the uninstaller are
    # deleted, so the user can release the rest and remove the kit again. The
    # scan's branches are read, not just its lines: a service or the Services
    # key that cannot be read stops the scan, the scan finishes only on a
    # clean end of the Services enumeration, a found WkNdis51Image stops it,
    # and an empty Parameters key is free.
    scan = nsi_block(uninstall_all, "ndis51_scan_loop:", "ndis51_scan_done:")
    if not scan:
        fail("desktop.nsi: the uninstaller does not scan for adopted services")
    flow = scan_flow(scan)
    if flow["services_error"] != "ndis51_scan_keep":
        fail("desktop.nsi: the Services key that cannot be read does not stop the scan")
    if flow["services_end"] != "ndis51_scan_clear":
        fail("desktop.nsi: the scan does not finish on a clean end of the Services")
    if flow["service_error"] != "ndis51_scan_keep":
        fail("desktop.nsi: a service whose key cannot be read does not stop the scan")
    if flow["service_parameters"] != "ndis51_scan_values":
        fail("desktop.nsi: a found Parameters key does not lead to the value read")
    if flow["service_end"] != "ndis51_scan_next":
        fail("desktop.nsi: a service with no Parameters key is not free")
    if flow["parameters_error"] != "ndis51_scan_keep":
        fail("desktop.nsi: a Parameters key that cannot be read does not stop the scan")
    if flow["value_absent"] != "ndis51_scan_next":
        fail("desktop.nsi: an empty Parameters key is not free")
    if flow["value_found"] != "ndis51_scan_keep":
        fail("desktop.nsi: a found WkNdis51Image does not stop the scan")
    keep = nsi_block(uninstall_all, "ndis51_scan_keep:", "ndis51_scan_done:")
    if 'Abort' not in keep:
        fail("desktop.nsi: an adopted miniport left does not stop the uninstall before it deletes the kit")
    # The release and the scan run before the entry is deleted, so a stop
    # there leaves the kit able to recover.
    entry = uninstall_all.find('DeleteRegKey HKLM "${ARP}"')
    scan_done = uninstall_all.find("ndis51_scan_done:")
    if scan_done < 0 or entry < 0 or scan_done > entry:
        fail("desktop.nsi: the scan does not run before the uninstall entry is deleted")
    # The stubs are deleted only where the Ndis51 mark says this kit placed
    # them, after the scan above found no adopted service left.
    stubs = nsi_block(uninstall, '${If} $Ndis51Installed == 1', "${EndIf}")
    if 'Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"' not in stubs:
        fail("desktop.nsi: WKN51.SYS is not deleted only when the Ndis51 mark is set")
    if 'Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51U.SYS"' not in stubs:
        fail("desktop.nsi: WKN51U.SYS is not deleted only when the Ndis51 mark is set")
    if 'Rename "$INSTDIR\\NDIS\\WKNDIS.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"' not in nt:
        fail("desktop.nsi: the NT host is not moved to System32\\Drivers")
    if 'Rename "$INSTDIR\\NDIS\\WKNDIS.TMP" "$INSTDIR\\WKNDIS.SYS"' not in w95:
        fail("desktop.nsi: the Windows 95 host is not moved beside WINWDM.386")
    if re.search(r"Rename\s+/REBOOTOK", section):
        fail("desktop.nsi: a Rename with /REBOOTOK may replace a host")
    everything = packed(section)
    if not everything:
        fail("desktop.nsi: no NDIS section")
    for name in sorted(everything - deleted(uninstall)):
        fail("desktop.nsi: the uninstaller does not delete %s" % name)
    for name in sorted(everything - deleted(cleanup)):
        fail("desktop.nsi: NdisCleanup does not delete %s" % name)


def run(t):
    problems = []
    for check in (check_oemsetup, check_wkndis95, check_installers):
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
    ("a 2000 stub dropped", "nsi", '    File /oname=WKN51U.TMP "../build/WKN51U.SYS"\r\n', ""),
    ("the 2000 stub renamed to the host's", "nsi", 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKN51.SYS"', 'Rename "$INSTDIR\\NDIS\\WKN51.TMP" "$SYSDIR\\drivers\\WKNDIS.SYS"'),
    ("the uninstaller keeps WKN51.SYS", "nsi", '      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n', ""),
    ("the cleanup keeps a 2000 staged stub", "nsi", '  Delete "$INSTDIR\\NDIS\\WKN51.TMP"\r\n', ""),
    ("the adoption command dropped", "nsi", 'ndis51 adopt "$Ndis51Service"', ""),
    ("a failed record does not undo", "nsi", 'ndis51 release "$Ndis51Service"', ""),
    ("the release result not checked", "nsi", 'StrCmp $1 0 ndis51_check', ""),
    ("a failed release no longer stops the uninstall", "nsi", '        Abort\r\n    ndis51_check:', '    ndis51_check:'),
    ("an already released miniport taken as stuck", "nsi", 'StrCmp $2 "" ndis51_check', ""),
    ("the stubs deleted without the scan", "nsi", 'EnumRegKey $0 HKLM "System\\CurrentControlSet\\Services" $1', ""),
    ("a service skipped without scanning", "nsi", 'EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3\r\n            IfErrors ndis51_scan_keep', 'EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3\r\n            Goto ndis51_scan_next'),
    ("a found adoption skipped", "nsi", 'ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"\r\n            StrCmp $2 "" ndis51_scan_next\r\n            Goto ndis51_scan_keep', 'ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"\r\n            StrCmp $2 "" ndis51_scan_next\r\n            Goto ndis51_scan_next'),
    ("an empty Parameters key kept", "nsi", 'ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"\r\n            StrCmp $2 "" ndis51_scan_next', 'ReadRegStr $2 HKLM "System\\CurrentControlSet\\Services\\$0\\Parameters" "WkNdis51Image"\r\n            StrCmp $2 "" ndis51_scan_keep'),
    ("a service that cannot be read skipped", "nsi", 'EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3\r\n            IfErrors ndis51_scan_keep', 'EnumRegKey $2 HKLM "System\\CurrentControlSet\\Services\\$0" $3\r\n            IfErrors ndis51_scan_next'),
    ("the Services key that cannot be read finishes the scan", "nsi", 'EnumRegKey $0 HKLM "System\\CurrentControlSet\\Services" $1\r\n          IfErrors ndis51_scan_keep', 'EnumRegKey $0 HKLM "System\\CurrentControlSet\\Services" $1\r\n          IfErrors ndis51_scan_clear'),
    ("an adopted miniport left does not stop the uninstall", "nsi", '            Abort\r\n          ndis51_scan_done:', '          ndis51_scan_done:'),
    ("the stubs deleted without the Ndis51 mark", "nsi", '    ${If} $Ndis51Installed == 1\r\n      ; The stubs were placed by this kit (the Ndis51 mark), and the scan\r\n      ; above found no adopted miniport left, so they are deleted now (record\r\n      ; 0044, section 3.4).\r\n      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n      Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51U.SYS"\r\n    ${EndIf}\r\n', '    Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51.SYS"\r\n    Delete /REBOOTOK "$SYSDIR\\drivers\\WKN51U.SYS"\r\n'),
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
    print("ndis_package selftest %s" % ("passed" if ok else "FAILED"))
    return ok


def main(argv):
    if argv != ["selftest"]:
        print(__doc__.split("\n\n")[1])
        return 2
    return 0 if selftest() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
