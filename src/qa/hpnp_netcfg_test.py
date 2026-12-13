# Build the production INF and GUID routines over the host registry fixture.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]
SUPPLY = "    if (driver == n->Function) supplyNetCfgInstanceId(n, inf);"
AFTER_OPEN = "    if (!NT_SUCCESS(WhOpenAddReg(driver, id, NULL, &inf))) return;"
ABSENT = "WhQueryValue(key, value, NULL, text, &bytes) == STATUS_OBJECT_NAME_NOT_FOUND"
ALTERATIONS = (
    ("PCI key uses the object index",
     "WhPubKeyName(pdo->Bus, pdo->Slot, pdo->Function, (WH_WCHAR *)n->KeyPath, 160);",
     "WhWcsCopy(n->KeyPath, pdo->InstanceId, 160);"),
    ("USB key uses the attachment token", "WhWcsAppendHex(key, (ULONG)hash, 8, 160);",
     "WhWcsAppendHex(key, info->Id, 8, 160);"),
    ("USB attachment key lost", "n->AttachmentKey ? pdo->InstanceId : usbKey", "usbKey"),
    ("USB attachment key supplies a GUID", "if (n->AttachmentKey || !n->KeyPath[0] ||",
     "if (!n->KeyPath[0] ||"),
    ("INF handle leaked", "    ZwClose(inf);", "    (void)inf;"),
    ("missing value skipped", ABSENT,
     "WhQueryValue(key, value, NULL, text, &bytes) == STATUS_SUCCESS"),
    ("instance ignored", "hash = netCfgHash(hash, n->KeyPath);",
     "hash = netCfgHash(hash, n->KeyPath + WhWcsLen(n->KeyPath));"),
    ("transient node number mixed in", "netCfgHash(hash, n->KeyPath)",
     "netCfgHash(hash ^ n->Number, n->KeyPath)"),
    ("existing value overwritten", ABSENT, "WhQueryValue(key, value, NULL, text, &bytes), 1"),
    ("closing brace omitted", 'WhWcsAppend(out, L"}", capacity);', "out[37] = 0;"),
    ("registry type changed", "WhSetValue(key, value, REG_SZ, text, sizeof(text))",
     "WhSetValue(key, value, REG_BINARY, text, sizeof(text))"),
    ("filter also supplies value", SUPPLY, "    supplyNetCfgInstanceId(n, inf);"),
    ("value supplied before INF copy", AFTER_OPEN, AFTER_OPEN + "\n" + SUPPLY),
)


def function(source, name):
    return re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)(?: \{[^\n]*\}|\n\{.*?^\})",
                     source, re.M | re.S)[0]


def extract():
    hpnp = (SRC / "host/hpnp.c").read_text(encoding="ascii")
    pdo = (SRC / "host/hpnp_pdo.c").read_text(encoding="ascii")
    kernel = (SRC / "host/hkernel.c").read_text(encoding="ascii")
    bodies = [function(kernel, name) for name in ("WhWcsLen", "WhWcsCopy", "WhWcsAppend", "WhWcsAppendHex")]
    bodies += [function(pdo, name) for name in
               ("multiBytes", "WhNodeFromPdo", "usbIdentityDescriptor", "usbSerialKey", "winUsbKey")]
    bodies += [function(hpnp, name) for name in
               ("deviceKeyOf", "WhQueryDeviceInstanceNameProperty", "classValue", "WhGuidText", "openPath", "WhOpenAddReg",
                "netCfgHash", "supplyNetCfgInstanceId", "WhApplyAddReg")]
    ndis = (SRC / "ndis/wkndis.c").read_text(encoding="ascii")
    config = ndis[ndis.index("typedef struct PARAM {"):ndis.index("} CONFIG;") + len("} CONFIG;")]
    bodies += ["#ifndef WK_NETCFG_NDIS_TEST", config, function(ndis, "NdisOpenConfiguration"),
               function(ndis, "NdisCloseConfiguration"), "#endif"]
    return "\n\n".join(bodies)


def main():
    source = extract()
    if len(sys.argv) == 3 and sys.argv[1] == "--extract":
        Path(sys.argv[2]).write_text(source, encoding="ascii")
        return
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        tmp = Path(tmp)
        header = tmp / "hpnp_netcfg_under_test.h"
        binary = tmp / ("hpnp_netcfg_test.exe" if os.name == "nt" else "hpnp_netcfg_test")

        def run(code):
            header.write_text(code, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-fshort-wchar",
                                 "-I", str(tmp), str(SRC / "qa/hpnp_netcfg_test.c"),
                                 str(SRC / "host/htree.c"), "-o", str(binary)], check=True)
            return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)

        result = run(source)
        if result.returncode:
            sys.exit(result.stderr)
        print(result.stdout, end="")
        for name, old, new in ALTERATIONS:
            if source.count(old) != 1:
                sys.exit("alteration must match once: " + name)
            altered = source.replace(old, new, 1)
            if name == "value supplied before INF copy":
                altered = altered.replace("\n" + SUPPLY + "\n    ZwClose(inf);", "\n    ZwClose(inf);")
            result = run(altered)
            if result.returncode != 1 or not result.stderr.startswith("line "):
                sys.exit("altered copy was not rejected by a check: " + name)
        print(f"hpnp_netcfg_test: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
