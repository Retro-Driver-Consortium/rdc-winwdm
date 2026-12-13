"""Build isolated altered USB bridge copies and require the fixture to reject them.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[2]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-DWK_HUSB_TEST", "-DWK_AVSTREAM_TRACE", "-std=c11", "-fshort-wchar",
         "-Wall", "-Wextra", "-Werror", "-O2"]
COMMON = ["qa/usb_bridge_test.c", "host/husb_comp.c", "host/hpnp_pdo.c",
          "host/htree.c", "qa/avstream_kern.c", "qa/stream_kern.c"]
BRIDGE = "host/husb.c"
URB = "host/husb_urb.c"
ALTERATIONS = [
    ("wrong controller accepted", BRIDGE, "device == hcDevice &&", "device != NULL &&"),
    ("unattached filter accepted", BRIDGE,
     "filter != device && hcIndex(filter) < hcMemberCount", "filter != device"),
    ("top ignored", BRIDGE, "top = hcMembers[hcMemberCount - 1];\n        if (top->StackSize",
     "top = hcMembers[1];\n        if (top->StackSize"),
    ("attachment above a registered filter ignored", BRIDGE,
     "if (hcTop) previous = hcSetTop(source);", "(void)source;"),
    ("unregistered path allocates a child", URB,
     "if (!top) return usbInternalControl(pdo, irp);",
     """if (!top) {
        PIRP extra = IoAllocateIrp(2, FALSE);
        if (extra) IoFreeIrp(extra);
        return usbInternalControl(pdo, irp);
    }"""),
    ("original bypasses registered chain", URB,
     "if (!top) return usbInternalControl(pdo, irp);",
     "if (top) WhUsbHcRelease(top);\n    return usbInternalControl(pdo, irp);"),
    ("URB changes discarded", URB,
     "    return usbInternalControl(work->Pdo, irp);",
     """    if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB)
        ((PURB)stack->Parameters.Others.Argument1)->UrbHeader.Function = 0xffff;
    return usbInternalControl(work->Pdo, irp);"""),
    ("URB device handle not restored", URB,
     "if (work->Urb) work->Urb->UrbHeader.UsbdDeviceHandle = work->PreviousHandle;", "(void)work->Urb;"),
    ("child failure discarded", URB,
     "original->IoStatus = work->Child->IoStatus;",
     """original->IoStatus = work->Child->IoStatus;
    if (original->IoStatus.Status == STATUS_ACCESS_DENIED) original->IoStatus.Status = STATUS_SUCCESS;"""),
    ("child Information discarded", URB,
     "original->IoStatus = work->Child->IoStatus;",
     "original->IoStatus.Status = work->Child->IoStatus.Status;"),
    ("filter pending completion ignored", URB,
     "finish = !work->Submitting && !work->Cancelling;",
     "finish = FALSE;"),
    ("original cancel ignored", URB, "    IoCancelIrp(work->Child);", "    (void)work;"),
    ("filter detach skips the drain", BRIDGE,
     "    if (member) KeWaitForSingleObject(&hcIdle, Executive, KernelMode, FALSE, NULL);\n    else",
     "    if (member) (void)0;\n    else"),
    ("detached last registration remains active", BRIDGE,
     "    hcMemberCount = hcIndex(detachedFrom) + 1;",
     """    hcMemberCount = hcIndex(detachedFrom) + 1;
    if (hcMemberCount == 1) hcFilters[0] = detachedFrom;"""),
    ("bridge stop skips the drain", BRIDGE,
     "    KeWaitForSingleObject(&hcIdle, Executive, KernelMode, FALSE, NULL);\n    KeAcquireSpinLock",
     "    KeAcquireSpinLock"),
]


def compile_object(source, output):
    includes = [f"-I{SRC / name}" for name in ("qa/usb_bridge_host", "qa/stream_kern_host", "host")]
    subprocess.run([*CC, *FLAGS, *includes, "-c", source, "-o", output], check=True, timeout=30)


def run(directory, image, objects):
    subprocess.run([*CC, *objects, "-o", image], check=True, timeout=30)
    return subprocess.run([image], cwd=directory, capture_output=True, text=True, timeout=20)


def check_bindings():
    def entries(path, table):
        source = (SRC / path).read_text(encoding="ascii")
        body = source.split(table + "[] = {", 1)[1].split("\n};", 1)[0]
        return re.findall(r'\{ "([^"]+)", \(PVOID\)(\w+) \}', body), body

    plain, decorated = "USBD_RegisterHcFilter", "_USBD_RegisterHcFilter@8"
    nt, _ = entries("host/hksusb.c", "WhUsbdExports")
    assert [entry for entry in nt if plain in entry[0]] == [
        (plain, "WhUsbRegisterHcFilter"), (decorated, "WhUsbRegisterHcFilter")
    ]
    _, win95 = entries("kernel/usbd_legacy.c", "WkUsbdExports")
    assert plain not in win95
    print("hc_filter_alter: both NT spellings share one target and Windows 95 has neither")


def main():
    check_bindings()
    with tempfile.TemporaryDirectory() as folder:
        directory = Path(folder)
        image = directory / "usb_bridge_test"
        objects = {}
        for name in [*COMMON, BRIDGE, URB]:
            output = directory / (Path(name).stem + ".o")
            compile_object(SRC / name, output)
            objects[name] = output
        baseline = run(directory, image, objects.values())
        if baseline.returncode:
            raise SystemExit(baseline.stdout + baseline.stderr)

        for name, source, before, after in ALTERATIONS:
            original = (SRC / source).read_text(encoding="ascii")
            if original.count(before) != 1:
                raise SystemExit(f"{name}: expected one source match")
            copy = directory / Path(source).name
            copy.write_text(original.replace(before, after), encoding="ascii")
            changed = directory / "altered.o"
            compile_object(copy, changed)
            probe = run(directory, image, (changed if key == source else obj for key, obj in objects.items()))
            if not probe.returncode or "Assertion" not in probe.stderr:
                raise SystemExit(f"{name}: expected assertion failure\n{probe.stdout}{probe.stderr}")
            print(f"hc_filter_alter: caught {name}")
    print(f"hc_filter_alter: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
