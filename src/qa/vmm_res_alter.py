"""Show that the resource report host test rejects altered implementations.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
CORE = "vxd_res.h"
REPORT = "vxd_res.c"
CONVERT = "vxd_pnpid.c"
ALTERED = (
    ("mix resource types", CORE, "a->Type != b->Type", "a->Type != b->Type && a->Start != b->Start"),
    ("include the first byte after a range", CORE, "b->Start - a->Start < a->Length",
     "b->Start - a->Start <= a->Length"),
    ("wrap the range end", CORE, "b->Start - a->Start < a->Length", "b->Start < a->Start + a->Length"),
    ("treat driver-exclusive as shared", CORE, "a->Share == CmResourceShareShared",
     "a->Share >= CmResourceShareDriverExclusive"),
    ("let only one peer specify sharing", CORE, "a->Share == CmResourceShareShared &&",
     "a->Share == CmResourceShareShared ||"),
    ("share DMA channels", CORE, "if (a->Type == CmResourceTypeDma) return a->Start == b->Start;",
     "if (a->Type == CmResourceTypeDma) return a->Start == b->Start && a->Share != CmResourceShareShared;"),
    ("compare only the first full descriptor", CORE, "while (full--)", "if (full--)"),
    ("lose device-specific payload size", CORE, "p += d.u.DeviceSpecificData.DataSize;",
     "p += 0;"),
    ("accept a short payload", CORE, "d.u.DeviceSpecificData.DataSize > bytes",
     "d.u.DeviceSpecificData.DataSize > bytes + 3"),
    ("accept a device-specific descriptor in the middle", CORE, "if (count || d.u.DeviceSpecificData.DataSize",
     "if (d.u.DeviceSpecificData.DataSize"),
    ("accept a truncated partial descriptor", CORE, "count > bytes / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)",
     "count > (bytes + 1) / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)"),
    ("conflict with the same driver", CORE, "claim->Driver != driver && ", ""),
    ("drop claims from a different device", CORE, "claim->Device == device",
     "(device || !claim->Device)"),
    ("drop the driver list during a device-only update", CORE, "(driverPresent ? WK_RES_REMOVE_DRIVER : 0)",
     "WK_RES_REMOVE_DRIVER"),
    ("keep the old driver list when both lists are empty", CORE,
     "remove = WK_RES_REMOVE_DRIVER | WK_RES_REMOVE_DEVICE;", "remove = WK_RES_REMOVE_DEVICE;"),
    ("discard the old list on a refused replace", CORE, "if (hit && !overrideConflict) status =",
     "if (hit && !overrideConflict) wkResRemove(table, driver, device, kind, "
     "WK_RES_REMOVE_DRIVER | WK_RES_REMOVE_DEVICE);\n        if (hit && !overrideConflict) status ="),
    ("disregard override", CORE, "hit && !overrideConflict", "hit && (overrideConflict || !overrideConflict)"),
    ("report a refusal as success", CORE, "status = STATUS_CONFLICTING_ADDRESSES;",
     "status = STATUS_SUCCESS;"),
    ("merge the detection and usage tables", CORE, "claim->Kind == kind",
     "(claim->Kind == kind || claim->Kind == WK_RES_DETECTION)"),
    ("ignore detection when comparing claims", CORE, "claim->Driver != driver &&",
     "claim->Driver != driver && claim->Kind != WK_RES_DETECTION &&"),
    ("accept a null driver", CORE, "if (!driver) return STATUS_INVALID_PARAMETER;",
     "if (!driver && overrideConflict) return STATUS_INVALID_PARAMETER;"),
    ("pretend an allocation failure succeeded", CORE, "if (!claim) return STATUS_INSUFFICIENT_RESOURCES;",
     "if (!claim) return STATUS_SUCCESS;"),
    ("leave claims behind at unload", REPORT, "NULL, WK_RES_USAGE, WK_RES_REMOVE_ALL);",
     "NULL, WK_RES_USAGE, WK_RES_REMOVE_DRIVER);"),
    ("read CONFIGMG on Windows 3.x", REPORT, "WkTree != &WkTreeCm95", "WkTree == NULL"),
    ("scan a hosted node owned by the reporter", REPORT,
     "if (WkPnpDevnodeHostedBy(node, driver)) return;", "(void)WkPnpDevnodeHostedBy(node, driver);"),
    ("stop before reaching another branch", REPORT, "node = next;\n            --depth;",
     "return scan.Conflict;"),
    ("use the log configuration even on a failure", REPORT,
     "if (WkCmGetAllocLogConf(&config, node, WK_CM_GET_ALLOC_LOG_CONF_ALLOC) != WK_CR_SUCCESS) return;",
     "(void)WkCmGetAllocLogConf(&config, node, WK_CM_GET_ALLOC_LOG_CONF_ALLOC);"),
    ("count one extra node", REPORT, "#define WK_RES_NODE_LIMIT 4096", "#define WK_RES_NODE_LIMIT 4097"),
    ("follow a self-referencing child", REPORT, "next == node || next == root) break;",
     "(next == root && node != root)) break;"),
    ("count one extra port", CONVERT, "d->u.Port.Length = config->wIOPortLength[i];\n        ++d;",
     "d->u.Port.Length = config->wIOPortLength[i] + 1;\n        ++d;"),
    ("ignore IRQ sharing", CONVERT, "ULONG irq = config->bIRQRegisters[i];\n"
     "        d->Type = CmResourceTypeInterrupt;\n"
     "        d->ShareDisposition = (config->bIRQAttrib[i] & WK_FIRQD_SHARE)",
     "ULONG irq = config->bIRQRegisters[i];\n"
     "        d->Type = CmResourceTypeInterrupt;\n"
     "        d->ShareDisposition = (config->bIRQAttrib[i] & 0)"),
)


def run():
    originals = {name: (SRC / "kernel" / name).read_text(encoding="ascii") for name in (CORE, REPORT, CONVERT)}
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        image = directory / "vmm_res_test"
        for label, name, old, new in ((None, CORE, "", ""), *ALTERED):
            for filename, original in originals.items():
                data = original
                if label and filename == name:
                    if data.count(old) != 1:
                        raise SystemExit(f"vmm_res_alter: ambiguous change for {label}")
                    data = data.replace(old, new, 1)
                (directory / filename).write_text(data, encoding="ascii")
            subprocess.run([
                *cc, "-DWK_HOST_TEST", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                "-I" + str(directory), "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
                "-I" + str(SRC / "qa" / "vmm_pnp_host"), str(SRC / "qa" / "vmm_res_test.c"),
                str(directory / REPORT), str(directory / CONVERT), "-o", str(image),
            ], check=True)
            result = subprocess.run([str(image)], capture_output=True, text=True, timeout=10)
            if not label and result.returncode:
                raise SystemExit(result.stderr)
            if label and (result.returncode != 1 or not result.stderr.startswith("line ")):
                raise SystemExit(f"vmm_res_alter: expected a test assertion for '{label}'")
    print(f"vmm_res_alter: {len(ALTERED)} altered implementations failed their host tests")


if __name__ == "__main__":
    run()
