# Hold the driver key name hpnp.c answers to the device key it opens.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
FUNCTIONS = (
    ("host/hpnp_pdo.c", ("multiBytes", "WhNodePublishKey", "WhNodeFromPdo")),
    ("host/hbus.c", ("appendHex8", "childKey")),
    ("host/hpnp.c", ("give", "giveText", "publishedKey", "driverKeyName", "childProperty", "WhIoGetDeviceProperty", "propertyOf", "deviceKeyOf")),
)


def extract():
    code = []
    for path, names in FUNCTIONS:
        source = (SRC / path).read_text(encoding="ascii")
        for name in names:
            pattern = r"^[^\n]*\b" + name + r"\([^;{}]*?\)(?: \{[^\n]*\}$|\n\{.*?^\})"
            body = re.search(pattern, source, re.M | re.S)[0]
            if name in ("WhIoGetDeviceProperty", "propertyOf"):
                body = "static NTSTATUS propertyOf(WH_NODE *n, DEVICE_REGISTRY_PROPERTY property, ULONG length, " \
                       "PVOID buffer, PULONG result);\n" + body
            if name == "WhNodePublishKey":
                # A query after each store, as another thread could make it.
                body, stores = re.subn(r"\bto\[\w+\] = [^;]+;", r"{ \g<0> window(); }", body)
                assert stores == 3, body
            code.append(body)
    return "\n\n".join(code) + "\n"


def main():
    code = extract()
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        header = path / "hpnp_driverkey_under_test.h"
        exe = path / ("hpnp_driverkey_test.exe" if os.name == "nt" else "hpnp_driverkey_test")

        def run(text):
            header.write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O2",
                                 "-I", str(path), "-I", str(SRC), "-I", str(SRC / "host"), "-I", str(SRC / "include"),
                                 str(SRC / "qa/hpnp_driverkey_test.c"), str(SRC / "host/htree.c"), "-o", str(exe)],
                           check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        assert result.returncode == 0, result.stdout or result.stderr
        print(result.stdout, end="")
        at = code.rindex("static NTSTATUS propertyOf(")
        children, own = code[:at], code[at:]
        answer = "return driverKeyName(n, length, buffer, result);"
        number = "return giveText(buffer, length, result, %s->InstanceId);"
        opens = "WhOpenKeyAccess(&instance, devices, n->KeyPath,"
        stored = "WhPubKeyName(pdo->Bus, pdo->Slot, pdo->Function, (WH_WCHAR *)key, 160);"
        absent = "if (!name) return STATUS_INVALID_DEVICE_REQUEST;\n    return giveText(buffer, length, result, name);"
        first = "{ to[0] = key[0]; window(); }"
        rest = "{ to[length] = 0; window(); }"
        assert code.count(first) == code.count(rest) == 1
        assert children.count(answer) == own.count(answer) == 1
        altered = (
            # The fault this test is for: the PDO's object number. It also
            # answers before there is a key, so the first refusal is let by.
            (children + own.replace(answer, "if (!n->KeyPath[0]) return STATUS_INVALID_DEVICE_REQUEST; " + number % "pdo"),
             "driver key name 3, not Pci.0.29.7"),
            # The same in the children's answer.
            (children.replace(answer, "if (!n->KeyPath[0]) return STATUS_INVALID_DEVICE_REQUEST; " + number % "n") + own,
             "driver key name 0, not USB#RDCUEHCI_ROOT_HUB#"),
            # An empty name given as an answer before there is a key.
            (code.replace(absent, "return giveText(buffer, length, result, name ? name : n->KeyPath);"), "STATUS_INVALID_DEVICE_REQUEST"),
            # The stored key moved to the number instead: every saved setting would be lost.
            (code.replace(stored, "WhWcsCopy(key, pdo->InstanceId, 160);"),
             "driver key name 3, not Pci.0.29.7"),
            (code.replace(opens, opens.replace("KeyPath", "InstanceId")),
             "opened key WDMHOST\\Devices\\3, not WDMHOST\\Devices\\Pci.0.29.7"),
            # The first character stored first: a query in the window reads part of the key.
            (code.replace(first, "").replace(rest, first + " " + rest), "driver key name P, not Pci.0.29.7"),
        )
        for text, expected in altered:
            assert text != code, expected
            result = run(text)
            assert result.returncode == 1 and expected in result.stdout, result.stdout or result.stderr
        print("hpnp_driverkey_test: six altered copies caught")


if __name__ == "__main__":
    main()
