# Exercise hpnp.c registration over a persistent registry fixture.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
NAMES = (
    "publishedKey", "WhGuidText", "growCopyBuffer", "enumerateCopyKey", "deleteInterfaceChildren",
    "deleteInterfaceTreeChildren", "WhDeleteInterfaceChildren", "rollbackInterface",
    "interfaceReadBytes", "readInterfaceId", "clearInterfaceValue",
    "deleteInterfaceKey", "resetInterfaces",
    "WhInitInterfaces", "sameInterfaceText", "findInterface", "readInterfaceTarget",
    "registerInterfaceOf", "registerAction", "WhIoRegisterDeviceInterface",
    "setInterfaceState", "enableAction", "disableInterface", "WhIoSetDeviceInterfaceState", "openInterfaceList", "WhRetireTransientInterfaces",
    "interfaceEntry", "WhListInterfaces", "WhIoGetDeviceInterfaces",
    "WhStrICmpW", "WhInterfaceLevelName", "interfaceIdentityAt", "WhIoGetDeviceInterfaceAlias",
)


def extract(source):
    identity = re.search(r"typedef struct \{\n    GUID Category;.*?\n\} WH_INTERFACE_ID;", source, re.S)[0]
    # The copy-buffer and target-size constants the functions use, and the
    # requests the actions on a stack of their own take.
    functions = re.findall(r"^#define WH_(?:INTERFACE|ADDREG|COPY)_\w+ [^\n]*$", source, re.M)
    for name in NAMES:
        pattern = r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}"
        functions.append(re.search(pattern, source, re.M | re.S)[0])
    for name in ("WORK", "REQUEST"):
        functions.insert(-len(NAMES), re.search(r"typedef struct \{\n[^{}]*\} WH_REGISTER_" + name + ";", source)[0])
    return "\n\n".join([identity] + functions) + "\n"


def main():
    source = (SRC / "host/hpnp.c").read_text(encoding="ascii")
    pure = (SRC / "host/hpure.h").read_text(encoding="ascii")
    number = re.search(r"static __inline int WhInterfaceNumber\(.*?^\}", pure, re.M | re.S)[0]
    # The WDM 6.00 reference rules registration shares (h600pure.h).
    level600 = (SRC / "host/h600pure.h").read_text(encoding="ascii")
    number = re.search(r"^#define WH600_REFERENCE_MAX [^\n]*$", level600, re.M)[0] + "\n" + number
    for name in ("Wh600InterfaceReadBytes", "Wh600ReferenceValid"):
        number += "\n" + re.search(r"^static __inline \w+ " + name + r"\(.*?^\}", level600, re.M | re.S)[0]
    code = number + "\n" + extract(source)
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        header = path / "hpnp_interface_under_test.h"
        exe = path / ("hpnp_interface_test.exe" if os.name == "nt" else "hpnp_interface_test")

        def run(registration):
            header.write_text(registration, encoding="ascii")
            subprocess.run(cc + ["-std=c89", "-fshort-wchar", "-Wall", "-Wextra", "-Werror",
                                 "-Wdeclaration-after-statement", "-O2", "-I", str(path),
                                 str(SRC / "qa/hpnp_interface_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        assert result.returncode == 0, result.stdout or result.stderr
        print(result.stdout, end="")
        for old, new, expected in (
                ("status = findInterface(list, id, &work->Old, &index, &entry);",
                 "if (0) status = findInterface(list, id, &work->Old, &index, &entry);\n"
                 "    status = STATUS_SUCCESS; index = interfaceCount;",
                 "STATUS_OBJECT_NAME_EXISTS"),
                ("status = WhOpenKey(&entry, list, key, TRUE);\n        if (!NT_SUCCESS(status)) { entry = NULL; goto done; }",
                 "status = WhOpenKey(&entry, list, key, TRUE);\n"
                 "        if (!NT_SUCCESS(status)) { status = STATUS_SUCCESS; entry = NULL; goto done; }",
                 "STATUS_ACCESS_DENIED"),
                ("if (NT_SUCCESS(status) && !before == !enable) {",
                 "if (0 && NT_SUCCESS(status) && !before == !enable) {",
                 "expect redundant enable"),
                ("return STATUS_OBJECT_NAME_NOT_FOUND;\n    return status;",
                 "return STATUS_DATA_ERROR;\n    return status;",
                 "interfacesInitialized"),
                ("status = deleteInterfaceKey(entry);\n                if (NT_SUCCESS(status)) {",
                 "status = clearInterfaceValue(entry, L\"Identity\");\n                if (0 && NT_SUCCESS(status)) {",
                 "!entries[3].Present"),
                ("if (previousEnabled && WkNoticeRemoval(&t)) WhNoticesPending();",
                 "if (0 && previousEnabled && WkNoticeRemoval(&t)) WhNoticesPending();",
                 "notices == 4"),
                ("status = WhSetValue(entry, L\"Reference\", REG_SZ, id->Reference,\n                (ULONG)",
                 "status = STATUS_SUCCESS; if (0) WhSetValue(entry, L\"Reference\", REG_SZ, id->Reference,\n                (ULONG)",
                 "ReferenceBytes == sizeof(WCHAR)"),
                ("if (status == STATUS_OBJECT_NAME_NOT_FOUND) {\n            /* Identity is written last",
                 "if (0) {\n            /* Identity is written last",
                 "!listed[chars + 1]"),
                ("            if (!mine) continue;\n", "            continue;\n", "!listed[chars + 1]"),
                ("sameInterfaceText(id->Device, wantKey) &&", "1 &&", "node.Pdo, 1, &listed) == STATUS_SUCCESS && !listed[0]"),
                ("                WhAudioRetire(i);\n", "                if (0) WhAudioRetire(i);\n", "retired == 2"),
                ("WhRunWithStack(registerAction, &request, WH_INTERFACE_STACK)", "registerAction(&request)", "STATUS_INSUFFICIENT_RESOURCES"),
                ("if (NT_SUCCESS(status) && enable) status = WhSetValue(", "if (NT_SUCCESS(status)) status = WhSetValue(", "directWrites == 1"),
                ("enable ? WhRunWithStack(enableAction, link, WH_INTERFACE_STACK) :", "enable ? enableAction(link) :", "stackRuns == 1"),
                ("WH_INTERFACE_STACK) : disableInterface(link);", "WH_INTERFACE_STACK) : refuseStack ? STATUS_INSUFFICIENT_RESOURCES : disableInterface(link);", "directWrites == 1"),
                ("            WhAudioRetire(index);\n            told = ", "            told = ", "retirements == 1"),
                ("            WhAudioRetire(index);\n            if (previousEnabled", "            if (previousEnabled", "retirements == 2"),
                ("            IoDeleteSymbolicLink(&t);\n            /* With the link gone: a pin asked for since is the new device's. */\n            WhAudioRetire(index);\n",
                 "            WhAudioRetire(index);\n            IoDeleteSymbolicLink(&t);\n", "deletes == deletesAtRetire"),
                ("id->Transient ? id->DeviceId : id->Device;", "id->Device;", "drv#bus"),
                ("WhStrICmpW(id->Reference, L\"Wave\")", "0 && WhStrICmpW(id->Reference, L\"Wave\")", "STATUS_INVALID_PARAMETER"),
                ("sameInterfaceText(id->DeviceId, wantId));",
                 "wantId != 0);", "node.Pdo, 1, &listed) == STATUS_SUCCESS && !listed[0]"),
        ):
            assert code.count(old) == 1, old
            result = run(code.replace(old, new, 1))
            assert result.returncode == 1 and expected in result.stdout, result.stdout or result.stderr
        print("hpnp_interface_test: twenty-one altered copies caught")


if __name__ == "__main__":
    main()
