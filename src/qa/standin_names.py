"""The names the class stand-ins must answer for the drivers of the RDC USB
repositories, checked against this repository's own files.

    python3 qa/standin_names.py selftest

Run from src/, as make check runs it. Four checks, then the reader's own cases:

1. usbd.sys on NT 3.1 to 4.0: the driver host's table WhUsbdExports
   (host/hksusb.c) holds every name rdc-usb-windows' usbd.sys, rdcuusbd.sys,
   exports (its src/wdm/usbd/rdcu_usbd.def at commit e774189a; design record
   0024, section 3.6), so that a driver given the table where no usbd.sys file
   is found sees the names the file would give.
2. portcls.sys on Windows 95: kernel/portcls95.def, the exports of the
   Windows 95 PORTCLS.SYS, names every name of the host's table
   WhPortClsExports (host/pcadapter.c) and no other (question 258), among them
   the eight portcls.sys names rdc-usb-class-drivers' rdcuuac1.sys imports
   (its scripts/imports/rdcuuac1.imports at commit 50ddbfe; design record
   0025, section 3.6).
3. Every import of that image (scripts/imports/win95-portcls.sys.allow) is a
   name of WINWDM.386's export tables (qa/wdm_level_surface.py's vmm_names),
   so that the second stage links it as a library.
4. cng.sys (design record 0116): kernel/rdccng.def names the eight BCrypt names
   MT7612U's Windows 7 driver netr28u.sys 5.01.29.0 imports (SHA-256
   ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6) and
   the four that complete its objects and the export driver's DllInitialize
   and DllUnload, and no other; and every import of RDCCNG.SYS
   (scripts/imports/rdccng.sys.allow) is a name of WINWDM.386's tables, so that
   the VMM backend links it as a library on Windows 95.

A name is checked, not its behaviour. Exit 0 when every check holds.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import wdm_level_surface  # noqa: E402  (vmm_names: WINWDM.386's tables)

SRC = Path(__file__).resolve().parents[1]
ALLOW = SRC.parent / "scripts" / "imports" / "win95-portcls.sys.allow"
STREAM_ALLOW = SRC.parent / "scripts" / "imports" / "stream.sys.allow"
CNG_ALLOW = SRC.parent / "scripts" / "imports" / "rdccng.sys.allow"
# netr28u.sys 5.01.29.0's cng.sys imports (record 0116, section 2).
NETR28U_CNG = ("BCryptCloseAlgorithmProvider", "BCryptCreateHash", "BCryptDecrypt", "BCryptFinishHash",
               "BCryptGenerateSymmetricKey", "BCryptGetProperty", "BCryptHashData",
               "BCryptOpenAlgorithmProvider")
CNG = NETR28U_CNG + ("BCryptDestroyHash", "BCryptDestroyKey", "BCryptEncrypt", "BCryptSetProperty",
                     "DllInitialize", "DllUnload")
# STREAM.SYS (design record 0033, section 4): the STREAMAPI entries and the mark.
STREAM = ("StreamClassRegisterAdapter", "StreamClassDeviceNotification", "StreamClassStreamNotification",
          "StreamClassCompleteRequestAndMarkQueueReady", "StreamClassScheduleTimer", "StreamClassCallAtNewPriority",
          "StreamClassDebugPrint", "StreamClassDebugAssert", "StreamClassGetDmaBuffer", "StreamClassGetPhysicalAddress", "WinWdmStreamClass", "DllInitialize")

# rdc-usb-windows src/wdm/usbd/rdcu_usbd.def (e774189a): the undecorated names.
RDCUUSBD = ("USBD_CalculateUsbBandwidth", "USBD_CreateConfigurationRequest", "USBD_CreateConfigurationRequestEx",
            "USBD_Debug_LogEntry", "USBD_GetInterfaceLength", "USBD_GetUSBDIVersion",
            "USBD_ParseConfigurationDescriptor", "USBD_ParseConfigurationDescriptorEx", "USBD_ParseDescriptors")
# rdc-usb-class-drivers scripts/imports/rdcuuac1.imports (50ddbfe), lines 49 to 56.
RDCUUAC1 = ("PcAddAdapterDevice", "PcInitializeAdapterDriver", "PcNewPort", "PcNewServiceGroup",
            "PcRegisterAdapterPowerManagement", "PcRegisterPhysicalConnection", "PcRegisterSubdevice",
            "PcRequestNewPowerState")

TABLE = re.compile(r"WH_EXPORT\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\n\};", re.S)
# { "Name", ... }, or the host's macros E(Name) and X(Name).
ENTRY = re.compile(r"\{\s*\"([A-Za-z_][\w@]*)\"\s*,|\b[EX]\(\s*([A-Za-z_]\w*)\s*\)")


def table(text, name):
    """The names of the WH_EXPORT table called name in a C source's text."""
    for found, body in TABLE.findall(text):
        if found == name:
            return {a or b for a, b in ENTRY.findall(body)}
    raise SystemExit("standin_names: table %s not found" % name)


def def_exports(text):
    """The external names of a .def's EXPORTS rows, as build_msvc.py reads them."""
    names = set()
    for line in text.splitlines():
        line = line.strip()
        if not line or line.upper().startswith(("LIBRARY", "EXPORTS")):
            continue
        if line.endswith(" DATA"):
            line = line[:-len(" DATA")].rstrip()
        names.add(line.split("=", 1)[0].strip('"') if "=" in line else line.split("@", 1)[0])
    return names


def allow_names(text):
    return {line.split()[0].split("!", 1)[1] for line in text.splitlines()
            if line.strip() and not line.startswith("#")}


def read(path):
    return Path(path).read_text(encoding="ascii")


def check():
    failures = []
    usbd = table(read(SRC / "host" / "hksusb.c"), "WhUsbdExports")
    failures += ["WhUsbdExports lacks %s" % n for n in RDCUUSBD if n not in usbd]
    exports = def_exports(read(SRC / "kernel" / "portcls95.def"))
    host = table(read(SRC / "host" / "pcadapter.c"), "WhPortClsExports")
    failures += ["portcls95.def lacks %s (rdcuuac1.sys)" % n for n in RDCUUAC1 if n not in exports]
    failures += ["portcls95.def lacks %s (WhPortClsExports)" % n for n in sorted(host - exports)]
    failures += ["portcls95.def has %s, not in WhPortClsExports" % n for n in sorted(exports - host)]
    vmm = wdm_level_surface.vmm_names()
    imports = allow_names(read(ALLOW))
    failures += ["WINWDM.386 does not give %s" % n for n in sorted(imports - vmm)]
    stream = def_exports(read(SRC / "kernel" / "stream.def"))
    failures += ["stream.def lacks %s" % n for n in STREAM if n not in stream]
    failures += ["stream.def has %s, not in record 0033" % n for n in sorted(stream - set(STREAM))]
    stream_imports = allow_names(read(STREAM_ALLOW))
    failures += ["WINWDM.386 does not give %s (STREAM.SYS)" % n for n in sorted(stream_imports - vmm)]
    cng = def_exports(read(SRC / "kernel" / "rdccng.def"))
    failures += ["rdccng.def lacks %s" % n for n in CNG if n not in cng]
    failures += ["rdccng.def has %s, not in record 0116" % n for n in sorted(cng - set(CNG))]
    cng_imports = allow_names(read(CNG_ALLOW))
    failures += ["WINWDM.386 does not give %s (RDCCNG.SYS)" % n for n in sorted(cng_imports - vmm)]
    for f in failures:
        print("FAIL: " + f)
    print("standin_names: usbd.sys %d of %d, portcls.sys %d exports (%d of rdcuuac1.sys's %d), "
          "%d imports against WINWDM.386's %d names; stream.sys %d exports, %d imports; "
          "cng.sys %d exports (%d of netr28u.sys's %d), %d imports; %d failures" % (
              len(set(RDCUUSBD) & usbd), len(RDCUUSBD), len(exports), len(set(RDCUUAC1) & exports),
              len(RDCUUAC1), len(imports), len(vmm), len(stream), len(stream_imports),
              len(cng), len(set(NETR28U_CNG) & cng), len(NETR28U_CNG), len(cng_imports), len(failures)))
    return not failures


def selftest():
    text = ('const WH_EXPORT T[] = {\n    E(KsOne), X(PcTwo),\n    { "_Three@8", (PVOID)three },\n'
            '    { NULL, NULL }\n};\nconst WH_EXPORT U[] = {\n    E(Other),\n};\n')
    assert table(text, "T") == {"KsOne", "PcTwo", "_Three@8"}, table(text, "T")
    assert table(text, "U") == {"Other"}
    assert def_exports("LIBRARY X.SYS\nEXPORTS\n    PcA@8\n    PcB=x_PcB@12\n    \"_C@4\"=C@4\n    D DATA\n") == {"PcA", "PcB", "_C@4", "D"}
    assert allow_names("# c\n\nhal.dll!KeA\nntoskrnl.exe!IoB   note\n") == {"KeA", "IoB"}
    ok = check()
    print("standin_names selftest %s" % ("passed" if ok else "FAILED"))
    return ok


def main(argv):
    if argv != ["selftest"]:
        print(__doc__.split("\n\n")[1])
        return 2
    return 0 if selftest() else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
