# ExReleaseResourceLite where the kernel has the Lite family but not the
# fastcall release (NT 3.50; design record 0096, "NT 3.50"), against the
# host's own source.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]
REAL = '        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;\n'
NT31 = '        if (WhNtVersion == 0x0310 && (p = lookup(WhNt31ResourceExports, name))) return p;\n'
NATIVE = ('        if (sameImport(name, "ExReleaseResourceLite") && '
          '(p = WhNativeReleaseResourceLite())) return p;\n')


def read(name):
    return (SRC / name).read_text(encoding="ascii")


def span(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


def extract():
    resolver = read("host/hexport.c")
    body = span(resolver, "static PVOID resolveImport(", "PVOID WhResolveImport(")
    ntoskrnl = span(body, 'if (!WhStrICmp(module, "ntoskrnl.exe")) {', 'if (!WhStrICmp(module, "hal.dll")) {')
    # The kernel's own export first, then NT 3.1's own family, then the
    # native release; nothing else in the branch names the release.
    for line in (REAL, NT31, NATIVE):
        assert ntoskrnl.count(line) == 1, line
    assert ntoskrnl.index(REAL) < ntoskrnl.index(NT31) < ntoskrnl.index(NATIVE)
    assert ntoskrnl.count('"ExReleaseResourceLite"') == 1
    kernel2 = read("host/hkernel2.c")
    native = span(kernel2, "typedef VOID (NTAPI *WH_NATIVE_RELEASE_FOR_THREAD)",
                  "static VOID NTAPI exConvertExclusiveToSharedLite")
    table = span(kernel2, "const WH_EXPORT WhNt31ResourceExports[] = {", "const WH_EXPORT WhKernelFallback3[]")
    assert '"ExReleaseResourceLite"' in table
    # The 6.00 composite consumes the release through the normal resolver.
    # Allow that one lookup while still rejecting any additional binding.
    composite = read("host/hcov2c.c")
    assert span(composite, "static PVOID base(", "void WhCov2cInit(") == (
        'static PVOID base(const char *name)\n{\n'
        '    return WhResolveImport("ntoskrnl.exe", name);\n}\n\n')
    binding = '    releaseResource = (WH_RELEASE)base("ExReleaseResourceLite");'
    assert binding in composite.splitlines()
    references = {}
    for path in (SRC / "host").glob("*.c"):
        count = read("host/" + path.name).count('"ExReleaseResourceLite"')
        if count:
            references[path.name] = count
    assert references == {"hexport.c": 1, "hkernel2.c": 1, "hcov2c.c": 1}, references
    return native, "static PVOID resolve(const char *name)\n{\n    PVOID p;\n" + \
        (REAL + NT31 + NATIVE).replace(", usbdTable)", ")") + "    return NULL;\n}\n"


TEST = r"""
#include <stdio.h>
#include <string.h>
#define VOID void
#define NTAPI __attribute__((stdcall))
#define __fastcall __attribute__((fastcall))
typedef void *PVOID;
typedef unsigned long ULONG_PTR;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;

static unsigned WhNtVersion;
static int haveForThread, haveRelease;
static PVOID lastResource;
static ULONG_PTR lastThread;
static int forThreadCalls, nt31Calls, kernelReleaseCalls;
static char thread;

PVOID KeGetCurrentThread(void) { return &thread; }
static VOID NTAPI kernelForThread(PVOID r, ULONG_PTR t) { lastResource = r; lastThread = t; ++forThreadCalls; }
static VOID __fastcall kernelRelease(PVOID r) { (void)r; ++kernelReleaseCalls; }
static VOID __fastcall nt31Release(PVOID r) { (void)r; ++nt31Calls; }
static const WH_EXPORT WhNt31ResourceExports[] = { { "ExReleaseResourceLite", (PVOID)nt31Release }, { 0, 0 } };

static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "ExReleaseResourceForThreadLite") && haveForThread) return (PVOID)kernelForThread;
    if (!strcmp(name, "ExReleaseResourceLite") && haveRelease) return (PVOID)kernelRelease;
    return 0;
}
static PVOID real(const char *module, const char *name) { (void)module; return WhSystemRoutine(name); }
static int sameImport(const char *a, const char *b) { return !strcmp(a, b); }
static PVOID lookup(const WH_EXPORT *t, const char *name)
{
    for (; t->Name; ++t) if (!strcmp(t->Name, name)) return t->Address;
    return 0;
}

@NATIVE@
@RESOLVE@

typedef VOID (__fastcall *RELEASE)(PVOID);

static int fail(const char *what) { printf("%s: failed\n", what); return 1; }

int main(void)
{
    char resource[56];
    RELEASE release;

    /* NT 3.50: the kernel's release for the current thread. */
    WhNtVersion = 0x0350; haveForThread = 1; haveRelease = 0;
    release = (RELEASE)resolve("ExReleaseResourceLite");
    if (!release) return fail("nt35-bound");
    release(resource);
    if (forThreadCalls != 1 || lastResource != resource || lastThread != (ULONG_PTR)&thread)
        return fail("nt35-native");
    if (nt31Calls || kernelReleaseCalls) return fail("nt35-family");
    /* NT 3.51 and later: the kernel's own export, untouched. */
    WhNtVersion = 0x0351; haveRelease = 1;
    if (resolve("ExReleaseResourceLite") != (PVOID)kernelRelease) return fail("nt351-kernel");
    /* NT 3.1: the host's own family, whose resources it made. */
    WhNtVersion = 0x0310; haveForThread = 0; haveRelease = 0;
    if (resolve("ExReleaseResourceLite") != (PVOID)nt31Release) return fail("nt31-host");
    /* A kernel with neither release: none supplied, the image refused. */
    WhNtVersion = 0x0350;
    if (resolve("ExReleaseResourceLite")) return fail("none");
    /* Another name is not answered by the native release. */
    haveForThread = 1;
    if (resolve("ExReleaseResourceForThreadLite") != (PVOID)kernelForThread) return fail("other-name");
    if (resolve("ExAcquireResourceExclusiveLite")) return fail("other-name");
    printf("nt35_release_test: ok\n");
    return 0;
}
"""

# Restore the pre-fix behaviour, one per run; each must be caught.
ALTERATIONS = (
    ("nt35-bound", NATIVE.replace(", usbdTable)", ")"), ""),
    ("nt35-native", "nativeReleaseForThread(r, (ULONG_PTR)KeGetCurrentThread());",
     "nativeReleaseForThread(r, 0);"),
    ("nt351-kernel", REAL.replace(", usbdTable)", ")"), ""),
    ("nt31-host", NT31.replace(", usbdTable)", ")"), ""),
)


def main():
    cc = shlex.split(os.environ.get("CC", "cc"))
    native, resolver = extract()
    code = TEST.replace("@NATIVE@", native).replace("@RESOLVE@", resolver)
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as folder:
        path = Path(folder)
        source = path / "nt35_release_test.c"
        binary = path / "nt35_release_test"

        def compile_and_run(text):
            source.write_text(text, encoding="ascii")
            subprocess.run(cc + ["-m32", "-std=c99", "-Wall", "-Wextra", "-Werror", "-Wno-unused", "-O2",
                                 str(source), "-o", str(binary)], check=True)
            return subprocess.run([str(binary)], capture_output=True, text=True)

        result = compile_and_run(code)
        if result.returncode != 0:
            raise SystemExit("nt35_release_test: " + result.stdout + result.stderr)
        for case, original, altered in ALTERATIONS:
            if code.count(original) != 1:
                raise ValueError("expected one alteration site for " + case)
            result = compile_and_run(code.replace(original, altered, 1))
            if result.returncode != 1 or not result.stdout.startswith(case + ":"):
                raise ValueError("altered copy survived " + case + ": " + result.stdout + result.stderr)
        print(f"nt35_release_test: ok, {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
