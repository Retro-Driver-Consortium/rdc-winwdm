"""Alter the hosted NT timer implementation and run the same contract tests.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import tempfile

from wdxp_step1_alter import CC, FLAGS, SRC


def selftest():
    original = (SRC / "host" / "hxptimernt.c").read_text(encoding="ascii")
    resolver = (SRC / "host" / "hexport.c").read_text(encoding="ascii")
    assert resolver.index("lookup(WhTimerExports, name)") < resolver.index("lookup(WhRegistryOverride, name)")
    startup = (SRC / "host" / "hmain.c").read_text(encoding="ascii")
    assert startup.index("WhNt31ZwInit();") < startup.index("WhTimerInit(WhNtVersion")
    assert "olderWait = (WH_WAIT_HANDLE)WhNt31ZwWait();" in startup
    cases = (
        ("native close routing", "if (!isPrivate(handle)) return previousClose(handle);",
         "if (!isPrivate(handle)) return ZwClose(handle);", None),
        ("notification retention", "type == NotificationTimer ? NotificationEvent : SynchronizationEvent",
         "type == NotificationTimer ? SynchronizationEvent : SynchronizationEvent", "waitOne(a, FALSE, &zero)"),
        ("user reference access", "mode != KernelMode && (access & ~(*link)->Access)",
         "mode != KernelMode && (access & (*link)->Access)", "STATUS_ACCESS_DENIED"),
        ("stale DPC", "if (timer->Arm == arm) {\n        if (arm->SignalAtExpiry)",
         "if (timer->Arm) {\n        if (arm->SignalAtExpiry)", "waitOne(a, FALSE, &zero)"),
        ("APC delivery", "if (deliver) arm->Routine(arm->Context, low, high);",
         "if (!deliver) arm->Routine(arm->Context, low, high);", "callbacks == 1"),
        ("native type guard", "    return STATUS_NOT_SUPPORTED;\n}\n\nstatic NTSTATUS NTAPI waitOne",
         "    return STATUS_OBJECT_TYPE_MISMATCH;\n}\n\nstatic NTSTATUS NTAPI waitOne", "STATUS_NOT_SUPPORTED"),
        ("process rundown", "        if (link && status == STATUS_SUCCESS) dropHandle(link);",
         "        if (link && status == STATUS_TIMEOUT) dropHandle(link);", None),
        ("pageable name routine", "                KeReleaseSpinLock(&timerLock, old);\n                equal =",
         "                KeReleaseSpinLock(&timerLock, old);\n                KeAcquireSpinLock(&timerLock, &old);\n                equal =", "irql == PASSIVE_LEVEL"),
        ("pageable output", "    if (NT_SUCCESS(status)) WhCopy(output, &result, sizeof(result));",
         "    if (NT_SUCCESS(status)) { KeAcquireSpinLock(&timerLock, &old); WhCopy(output, &result, sizeof(result)); }",
         "irql == PASSIVE_LEVEL"),
        ("NT 3.1 trap wait", ': olderWait;',
         ': ((void)olderWait, NULL);', "waitOne(native, TRUE, &zero)"),
        ("native timer set", "version == 0x0351 ? (SET_NATIVE_351)",
         "version >= 0x0350 ? (SET_NATIVE_351)", "nativeSetLookups"),
        ("large wait pool release", "    if (blocks != stackBlocks) WhFree(blocks);",
         "", "!waitBlockPool"),
        ("native reference count", "if (nativeReference) return nativeReference(object);",
         "if (nativeReference) return nativeReference(object) != 0;", "referenceObject(&nativeEvent)"),
    )

    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        copy = folder / "hxptimernt.c"
        image = folder / "hxptimernt_test"
        for name, old, new, diagnostic in cases:
            assert original.count(old) == 1, name
            copy.write_text(original.replace(old, new), encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-I" + str(folder),
                            str(SRC / "qa" / "hxptimernt_test.c"), "-o", str(image)], check=True)
            result = subprocess.run([str(image)], cwd=folder, capture_output=True, text=True, timeout=30)
            assert result.returncode, name
            if diagnostic:
                assert diagnostic in result.stderr, (name, result.stderr)
    print(f"hxptimernt_alter: {len(cases)} changed timer contracts caught")


if __name__ == "__main__":
    selftest()
