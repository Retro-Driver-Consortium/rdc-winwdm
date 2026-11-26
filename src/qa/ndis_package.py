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
   Windows 95;
   its uninstaller and its NdisCleanup delete by name every file its NDIS
   section packs.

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
    uninstall = nsi_block(t["nsi"], 'Section "Uninstall"', "SectionEnd")
    uninstall = nsi_block(uninstall, "!ifdef WITH_NDIS", "!endif")
    nt = nsi_block(section, "File /oname=OEMSETUP.INF", "${Else}")
    w95 = nsi_block(section, "File /oname=WKNDIS95.INF", "${EndIf}")
    if packed(nt) != NT_FOLDER | {"WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on NT" % sorted(packed(nt)))
    if packed(w95) != {"WKNDIS95.INF", "WKNDIS95.SYS", "WKNDIS.TMP"}:
        fail("desktop.nsi: packs %s on Windows 95" % sorted(packed(w95)))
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
    install = nsi_block(nsi, 'Section "WDM software driver and WINWDM Info"', "SectionEnd")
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


def run(t):
    problems = []
    for check in (check_oemsetup, check_wkndis95, check_installers, check_host):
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
    ("the host register call dropped", "nsi", '    ExecWait \'"$INSTDIR\\HOST\\HOSTCTL.EXE" host register\' $0\r\n', ""),
    ("the created host service not marked", "nsi", 'WriteRegStr HKLM "${ARP}" "HostService" "1"', 'WriteRegStr HKLM "${ARP}" "HostService" "0"'),
    ("a stale host-service mark not taken back", "nsi", 'DeleteRegValue HKLM "${ARP}" "HostService"', ''),
    ("the made service not recorded", "nsi", 'StrCpy $HostMade "1"', 'StrCpy $HostMade "0"'),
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
    print("ndis_package selftest %s" % ("passed" if ok else "FAILED"))
    return ok


def main(argv):
    if argv != ["selftest"]:
        print(__doc__.split("\n\n")[1])
        return 2
    return 0 if selftest() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
