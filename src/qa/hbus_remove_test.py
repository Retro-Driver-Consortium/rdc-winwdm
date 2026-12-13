# Exercise hbus.c's removal paths, and the NDIS host's deletion reports
# (hbus.c's deleteHostedObject, hload.c's WhNdisLookup), with the native C
# compiler.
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
ORDER = (
    "deleteHostedObject", "WhNodeFromDevice", "targetOf", "tellGone", "opFirstChild", "opNextSibling",
    "opParent", "treeOps", "hasStack", "setRemoveComplete", "finalRemove", "buildStack",
    "removeOne", "forget", "openHandles", "subtreeOpen", "surpriseAll", "removeAll",
    "finishBelow", "holdBelow", "removeBelow", "depart",
    "stateQueryReady", "queryDeviceState", "runDeviceStateQueries", "WhIoInvalidateDeviceState",
    "WhNodeRemove",
)
GUARD = "    if (n->RemoveComplete) return STATUS_SUCCESS;\n"
MARK = "        n->RemoveComplete = (BOOLEAN)(completed &&\n"
ALTERATIONS = (
    ("drop invalidation", "n->StatePending = found = TRUE;",
     "found = TRUE;", "n.StatePending && queries == 0"),
    ("consume a blocked query", "n->Number >= number && stateQueryReady(n)",
     "n->Number >= number && n->StatePending",
     "n.StatePending && !queries"),
    ("skip query remove when non-disableable", "    /* PNP_DEVICE_NOT_DISABLEABLE",
     "    if (root->PnpState & PNP_DEVICE_NOT_DISABLEABLE) return STATUS_DEVICE_BUSY;\n"
     "    /* PNP_DEVICE_NOT_DISABLEABLE", "removeQueries == 1 && removeCancels == 1"),
    ("ignore failed delete pin", "if (!NT_SUCCESS(ObReferenceObjectByPointer(device, 0, NULL, KernelMode))) {",
     "if ((ObReferenceObjectByPointer(device, 0, NULL, KernelMode), 0)) {", "device->Refs == 1"),
    ("ignore failed upper pin", "if (!NT_SUCCESS(ObReferenceObjectByPointer(above, 0, NULL, KernelMode))) {",
     "if ((ObReferenceObjectByPointer(above, 0, NULL, KernelMode), 0)) {", "AttachedDevice->Refs == 1"),
    ("ignore failed lower pin", "if (!NT_SUCCESS(ObReferenceObjectByPointer(target, 0, NULL, KernelMode))) {",
     "if ((ObReferenceObjectByPointer(target, 0, NULL, KernelMode), 0)) {", "target->Refs == 1"),
    ("require lookup despite a static detach import", "    IoDetachDevice(target);",
     "    if (WhSystemRoutine(\"IoDetachDevice\")) IoDetachDevice(target);", "walkCaptured && walkResume"),
    ("delete during native detach", "if (op) {",
     "if (op && device->AttachedDevice) {", "!nativeDetachActive"),
    ("drop the upper pin before the walker barrier",
     "    IoDetachDevice(target);\n    KeAcquireSpinLock(&treeLock, &old);",
     "    IoDetachDevice(target);\n    ObDereferenceObject(above);\n    KeAcquireSpinLock(&treeLock, &old);",
     "walkedUpper->Refs == 1"),
    ("lose the PDO pending mark", "if (pdo) pdo->DeletePending = TRUE;",
     "if (pdo) pdo->DeletePending = FALSE;", "hostPdo.DeletePending"),
    ("lose the PDO pending result", "pending = pdo->DeletePending;",
     "pending = FALSE;", "pdo.Deleted && !hostPdo.DeletePending"),
    ("repeat REMOVE", GUARD, "", "!pdo->Deleted"),
    ("accept an incomplete REMOVE", MARK, MARK.replace("completed", "1"),
     "requests == 2 && n.Forgotten"),
    ("report before the kernel's deletion", "    IoDeleteDevice(device);\n    if (token) deleted(token);\n",
     "    if (token) deleted(token);\n    IoDeleteDevice(device);\n", "askedFor->Deleted"),
    ("ask after the kernel's deletion",
     "    PVOID token = deleted && deleting ? deleting(device) : NULL;\n"
     "    if (d) WhReleaseDetectionClaims(device->DriverObject, device);\n"
     "    IoDeleteDevice(device);\n",
     "    PVOID token;\n"
     "    if (d) WhReleaseDetectionClaims(device->DriverObject, device);\n"
     "    IoDeleteDevice(device);\n"
     "    token = deleted && deleting ? deleting(device) : NULL;\n",
     "!device->Deleted"),
    ("no handshake", "                    deleted(NULL);\n", "", 'deletionLog, "LIH"'),
)


def extract(source):
    chunks = []
    for name in ORDER:
        if name == "treeOps":
            pattern = r"^static const WH_TREE_OPS treeOps = [^\n]*;"
        else:
            pattern = (r"^[^\n]*\b" + name +
                       r"\([^;{}]*?\)(?: \{[^\n]*\}|\n\{.*?^\})")
        chunks.append(re.search(pattern, source, re.M | re.S)[0])
    attach = source.split("typedef struct WH_DETACHING", 1)[1].split("/* IoGetAttachedDevice", 1)[0]
    return "\n\n".join(chunks) + "\ntypedef struct WH_DETACHING" + attach


def extract_delete_pending(source, pnp):
    parts = []
    for name, text in (("WhPdoFromDevice", pnp), ("WhMarkDeletePending", source), ("WhTakeDeletePending", source)):
        parts.append(re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", text, re.M | re.S)[0])
    return "\n\n".join(parts)


def extract_lookup(source):
    return re.search(r"^PVOID WhNdisLookup\(const char \*name\)\n\{.*?^\}", source, re.M | re.S)[0]


def main():
    code = extract_delete_pending((SRC / "host/hio120.c").read_text(encoding="ascii"),
                                  (SRC / "host/hpnp.c").read_text(encoding="ascii"))
    code += "\n\n" + extract((SRC / "host/hbus.c").read_text(encoding="ascii"))
    code += "\n\n" + extract_lookup((SRC / "host/hload.c").read_text(encoding="ascii"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        header = path / "hbus_remove_under_test.h"
        exe = path / ("hbus_remove_test.exe" if os.name == "nt" else "hbus_remove_test")

        def run(source):
            header.write_text(source, encoding="ascii")
            subprocess.run(cc + ["-std=c89", "-Wall", "-Wextra", "-Werror",
                                 "-Wdeclaration-after-statement", "-O2", "-pthread",
                                 "-I", str(path), str(SRC / "qa/hbus_remove_test.c"),
                                 str(SRC / "host/htree.c"), str(SRC / "host/hrundown.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        if result.returncode:
            sys.exit(result.stdout or result.stderr)
        print(result.stdout, end="")
        for name, old, new, diagnostic in ALTERATIONS:
            if code.count(old) != 1:
                sys.exit("alteration must match once: " + name)
            result = run(code.replace(old, new, 1))
            if (result.returncode != 1 or not result.stdout.startswith("line ") or
                    diagnostic not in result.stdout):
                sys.exit(f"altered copy did not hit its check: {name} (exit {result.returncode})\n"
                         f"{result.stdout or result.stderr}")
        print(f"hbus_remove_test: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
