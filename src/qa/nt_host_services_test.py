# Exercise the NT host service bodies against controlled kernel primitives.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]


def read(name):
    return (SRC / name).read_text(encoding="ascii")


def span(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def functions(source, *names):
    return "\n".join(re.search(
        r"^[^\n]*\b" + name + r"\([^;{}]*?\)(?: \{[^\n]*\}|\n\{.*?^\})",
        source, re.M | re.S)[0] for name in names)


def extract():
    kernel = read("host/hkernel.c")
    kernel2 = read("host/hkernel2.c")
    driver = read("host/hdriver.c")
    limits = functions(kernel2, "ioGetStackLimits")
    asm = re.search(r"    __asm \{\n(.*?)\n    \}", limits, re.S)
    instructions = re.fullmatch(
        r"        mov eax, fs:\[(\d+)\]\n        mov bottom, eax\n"
        r"        mov eax, fs:\[(\d+)\]\n        mov top, eax", asm[1])
    low, high = instructions.groups()
    # Test the offsets and output assignments with a synthetic FS segment.
    limits = limits.replace(asm[0], f"    bottom = mockFs[{low}];\n    top = mockFs[{high}];")
    parser = functions(kernel, "rtlUnicodeStringToInteger")
    # The arithmetic runs on the host. MSVC supplies the SEH frame.
    assert "} __except (EXCEPTION_EXECUTE_HANDLER) {\n        return GetExceptionCode();" in parser

    bus = read("host/hbus.c")
    notify = read("kernel/wdmnotify.c")
    services = read("host/hwdm.c")
    resolve = read("host/hexport.c")
    loader = read("host/hload.c")
    host = read("host/host.h")
    table = read("host/hkernel3.c")
    return "\n".join((
        limits,
        functions(kernel2, "ioForwardIrpSynchronously"),
        span(kernel2, "typedef struct {\n    PIO_COMPLETION_ROUTINE Routine;",
             "static NTSTATUS NTAPI ioValidateDeviceIoControlAccess"),
        functions(driver, "driverForRoutine", "WhTryHoldDriverWorkLocked",
                  "WhTryHoldDriverWork",
                  "holdDriverObjectWork", "WhHoldDriverObjectWork",
                  "WhHoldDriverCallback", "WhReleaseDriverCallback",
                  "WhHoldDriverRegistration", "WhDropDriverRegistration"),
        span(services, "BOOLEAN WkSvcHoldDriver(", "ULONG WkSvcTimeIncrement("),
        span(notify, "static VOID settle(", "/* The next registration of the walk"),
        span(notify, "static WK_REGISTRATION *nextOf(", "/* Does not wait"),
        functions(notify, "WkNotifyRemove"),
        functions(kernel2, "ioUnregisterPlugPlayNotification"),
        functions(kernel, "findDriverExtension", "ioAllocateDriverObjectExtension", "ioGetDriverObjectExtension"),
        functions(bus, "referenceAttachedDevice", "WhReferencePowerTarget", "WhReleasePowerTarget"),
        span(kernel, "typedef VOID (NTAPI *WH_POWER_COMPLETE)", "/* ----------------------------------------------------------------- Mm, Rtl */"),
        parser,
        functions(read("host/hpnp.c"), "pciWriteAllowed", "legacyPciWrite",
                  "WhHalSetBusDataByOffset", "WhHalSetBusData"),
        span(loader, "#define WH_ZW_STUB_BYTES", "static PVOID nt31WaitStub;"),
        "\n".join(re.findall(r"^BOOLEAN WhReadable\([^;\n]*\);$", host, re.M)),
        functions(loader, "nt31ZwIndex", "nt31WriteZwStub", "nt31FindServiceTable", "nt31FindService",
                  "nt31NativeStub", "nt31WaitIndex"),
        "static BOOLEAN WhInterlockedSupported(void) { return TRUE; }",
        functions(resolve, "lookup", "fastMutexFallbackAllowed"),
        table[table.index("#define E(name"):],
        # The video mapper bindWait can return; no call reaches it here.
        "static PVOID NTAPI WhMapVideoDisplay(void) { return NULL; }\n",
        "static PVOID bindWait(const char *name)\n{\n    PVOID p;\n" +
        span(resolve, '        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;',
             '        /* Resolve the legacy version fallback').replace(", usbdTable)", ")") +
        "    return lookup(WhKernelFallback4, name);\n}\n",
        "static PVOID bindHalWait(const char *name)\n{\n    PVOID p;\n" +
        span(resolve, '        if ((p = real("hal.dll", name, usbdTable))) return p;\n'
                      '        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;',
             '        if ((p = lookup(WhHalFallback, name))) return p;').replace(", usbdTable)", ")") +
        "    return NULL;\n}\n",
    ))


# Restore the specific pre-fix behavior in one service per run.
ALTERATIONS = (
    ("stack", "    bottom = mockFs[8];\n    top = mockFs[4];", "    bottom = 0;\n    top = 0;"),
    ("forward", "    if (irp->CurrentLocation <= 1) return FALSE;\n", ""),
    ("completion", "        WhDropDriverWork(owner);\n        return STATUS_INSUFFICIENT_RESOURCES;",
     "        WhDropDriverWork(owner);\n"
     "        IoSetCompletionRoutine(irp, routine, context, success, error, cancel);\n"
     "        return STATUS_SUCCESS;"),
    ("notify", "WhRegistrationAdmit(driver->Image && driver->Image->Retiring,",
     "WhRegistrationAdmit(FALSE,"),
    ("power-wake", "allowed = !d || Wh600CanHoldObjectOwner(d->Image != NULL,\n"
     "        d->Image && d->Image->Retiring, FALSE);",
     "allowed = !d || d->Unload.Phase == WH_UNLOAD_LOADED || d->Unload.Phase == WH_UNLOAD_RELOADING;"),
    ("extension-size", "    if (size > (SIZE_T)-1 - sizeof(*e)) return STATUS_INSUFFICIENT_RESOURCES;\n", ""),
    ("extension-race", "    else if (findDriverExtension(driver, id)) status = STATUS_OBJECT_NAME_COLLISION;\n", ""),
    ("power-minor", "        return STATUS_INVALID_PARAMETER_2;", "        (void)minor;"),
    ("power-wake", "    if (minor == IRP_MN_WAIT_WAKE) stack->Parameters.WaitWake.PowerState = state.SystemState;",
     "    if (0) stack->Parameters.WaitWake.PowerState = state.SystemState;"),
    ("power-detach", "    if (device) ObReferenceObjectByPointer(device, 0, NULL, KernelMode);",
     "    if (device && !power) ObReferenceObjectByPointer(device, 0, NULL, KernelMode);"),
    ("idle-increment", "WhInterlockedAdd((volatile LONG *)cell, 1)", "InterlockedIncrement((volatile LONG *)cell) + 0 * WhInterlockedAdd((volatile LONG *)cell, 0)"),
    ("idle-refused", "    if (WhDeletionBegun(device)) return TRUE;\n", "    if (0 && WhDeletionBegun(device)) return TRUE;\n"),
    ("idle-refused", "    return (BOOLEAN)!known;", "    return (BOOLEAN)(known && !device);"),
    ("integer-tab", "text[i] <= 0x20", "text[i] == L' '"),
    ("integer-base", "            return STATUS_INVALID_PARAMETER;\n        for", "            (void)base;\n        for"),
    ("pci-absent", "    if (common[0] == 0xff && common[1] == 0xff) return FALSE;\n", ""),
    ("pci-absent", "    if (common[0] == 0xff && common[1] == 0xff) return FALSE;",
     "    if ((common[0] == 0xff && common[1] == 0xff) || (!common[0] && !common[1])) return FALSE;"),
    ("pci-bridge", "    if (pciWriteAllowed(common, offset))",
     "    if ((common[0x0e] & 0x7f) != 1)"),
    ("pci-bridge", "            if (HalGetBusData(type, bus, slot, common, readLength) < readLength ||\n"
     "                !pciWriteAllowed(common, offset)) return 0;",
     "            readLength = 16;\n"
     "            if (HalGetBusData(type, bus, slot, common, readLength) < readLength ||\n"
     "                (common[0x0e] & 0x7f) == 1) return 0;"),
    ("wait", "            return WhNtVersion == 0x0310 ? WhNt31ZwWait() : NULL;",
     "            return NULL;"),
    ("wait-refusal", "            return WhNtVersion == 0x0310 ? WhNt31ZwWait() : NULL;",
     "            return WhNtVersion == 0x0310 && WhNt31ZwWait() ? WhNt31ZwWait() : &nativeWait;"),
    ("hal-wait", '"ZwWaitForSingleObject")) return WhNtVersion == 0x0310 ? WhNt31ZwWait() : NULL;',
     '"ZwWaitForSingleObject")) return NULL;'),
    ("wait", "i < 4; ++i)\n        index |=", "i < 1; ++i)\n        index |="),
    ("wait-refusal", "if (stub[5 + i] != zwTrap[i])", "if (i != 5 && stub[5 + i] != zwTrap[i])"),
)


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    code = extract()
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        binary = path / "nt_host_services_test"
        header = path / "nt_host_services_under_test.h"

        def compile_test(source):
            header.write_text(source, encoding="ascii")
            subprocess.run(cc + ["-m32", "-std=c89", "-Wall", "-Wextra", "-Werror",
                                 "-Wdeclaration-after-statement", "-O2", "-I", str(path),
                                 str(SRC / "qa/nt_host_services_test.c"), "-o", str(binary)], check=True)

        compile_test(code)
        subprocess.run([str(binary)], check=True)
        for case, original, altered in ALTERATIONS:
            if code.count(original) != 1:
                raise ValueError("expected one alteration site for " + case)
            compile_test(code.replace(original, altered, 1))
            result = subprocess.run([str(binary), case], capture_output=True, text=True)
            if result.returncode != 1 or not result.stdout.startswith(case + ":"):
                raise ValueError("altered copy survived " + case + ": " + result.stdout + result.stderr)
        print(f"nt_host_services_test: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
