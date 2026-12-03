# MSI4HLPR helper device checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record: [0046](../design/0046-msi4nt-helper-device.md), agreed.

## Native host test

The requested WSL make invocation was attempted, but WSL refused startup
with `Wsl/Service/E_ACCESSDENIED`. The test was compiled and run natively
with MSYS2 MinGW-w64 GCC 16.1.0 on Windows, using:

```
gcc -std=c11 -Wall -Wextra -Werror -O2 src/qa/hmsihlpr_test.c -o src/build/hmsihlpr_test.exe
src/build/hmsihlpr_test.exe
```

Observed: `hmsihlpr: 250 checks, 0 failures`.

The shared pure query/dispatch and Unicode lookup core was executed.
It covers every query rejection class, unchanged buffer and zero bytes
on failure, exact and excess output capacities, all reply fields,
create/close, wrong majors and codes, unaligned storage, a callable
resolver pointer, host/system table entries and unknown names. The fake
IRQL supplies PASSIVE_LEVEL and DISPATCH_LEVEL queries, PASSIVE_LEVEL
lookup success and elevated lookup refusal before the fake export table
is called. No real IRP dispatch, device creation or kernel export table
was exercised by this test. Separate hosted lookup tests cover the old
MaximumLength tolerance, counted trailing and embedded NULs, odd lengths,
byte casts, empty input and truncation to 63 characters, alongside strict
helper rejection. The pure creation decision skips name collisions and
rejects success and other failure statuses as skip candidates.
The affinity test was also compiled with the same flags and run:
`haffinity_test` passed all 60 checks.
The native executable has 64-bit pointers;
a separate GCC `-m32` compile-only check of hmsihlpr.h passed the
16-byte query and 20-byte x86 reply assertions. The changed build_msvc.py
passed a Python AST syntax parse.

## Repository checks and imports

`python scripts/check-text.py` and `python scripts/check-lists.py` pass.
The latter reads the roadmap with fragments gathered in memory; the
shared roadmap file is not edited. Question 538 records the implemented
collision policy. Questions 539 and 540 are answered in section 8 of
the design record.

No new external routine is called by the adapter: IoCreateDevice,
IoDeleteDevice, IoCompleteRequest, RtlInitUnicodeString and
KeGetCurrentIrql are already used by WDMHOST.SYS. Its allowed-import list
`scripts/imports/wdmhost.sys.allow` therefore stays unchanged. The
[FSD request builder record](host-fsd-request-builders.md#build-and-checks)
records the host build and import check.

## Guest readings

Single emulator readings on each system used the unchanged msi4nt 1.0.0
sample at `3596f53` and `WDMHOST.SYS` built from rdc-winwdm `290bb96`.
On both guests, `hostctl start` and `START_DEVICE` passed. The sample used
its own helper query path through the host-owned `\Device\Msi4Hlpr`.

The fake-IRQ path is msi4nt's MSI-mode delivery on these systems.

| Guest | Fake-IRQ interrupts | Fake IRQ and processor | INTx fallback interrupts | Lost / duplicate / late (each mode) |
|---|---|---|---|---|
| Windows NT 4.0 SP1, `halmps`, 2 CPUs | 1000/1000 | The fake IRQ at vector `b2`, CPU0 | 1000/1000 | 0 / 0 / 0 |
| Windows NT 3.51, Standard PC HAL | 1000/1000 | The fake IRQ at vector `3a`, CPU0 | 1000/1000 | 0 / 0 / 0 |

With WDMHOST from the earlier rdc-winwdm head `bc6a8cc`, which lacks
design record 0005, section 3.9, both guests stopped with `STOP 0x1E`.
See the [FSD request builder guest readings](host-fsd-request-builders.md#guest-readings).

When the standalone `MSI4HLPR.SYS` was also installed, its `DriverEntry`
failed with `STATUS_OBJECT_NAME_COLLISION` (`0xC0000035`) as expected.
WDMHOST had already created `\Device\Msi4Hlpr` and served the endpoint.

## Owed readings

NT 3.1 and 3.5 guest runs remain owed. (NT 3.1 and 3.50 are read since: the unchanged msi4nt 1.0.0 sample passes 1,000 of 1,000 and a soak on both, see [wwusb-usb-readings.md](wwusb-usb-readings.md), section "4.8-R and 4.9-R".) The reported runs exercise the
callable reply through the sample and show interrupt delivery. Separate
checks remain owed for reply fields, hosted and system addresses,
unknown-name lookup, dispatch at both IRQLs, MSI teardown, and host
residency while clients retain pointers. Startup rollback, publication
after level setup, and the host's skip path when another provider owns
the device name also remain owed.

## RDC helper endpoint

WSL GCC 15.2.0 built `src/qa/hmsihlpr_test.c` with
`-std=c11 -Wall -Wextra -Werror -O2`, once with its default 64-bit
target and once with `-m32`. Both executables reported:

```
hmsihlpr: 579 checks, 0 failures
```

The added checks cover the RDC query's refusals and their precedence,
zero information and untouched bytes on refusal, V2.0 and V2.1 plus
intermediate and excess lengths, exact wire offsets and bytes, service
bits, the caller prefix and trailing bytes, and unaligned storage. The
queries ran with PASSIVE, APC and DISPATCH levels in the fake IRQL
harness. The common lookup and collision predicate ran in the same
suite.

The `build_msvc.py host` group reported `build_msvc: host done` with
MSVC 6.0 and Windows 2000 DDK headers. For this link check, the Windows
2000 DDK's x86 free kernel and HAL libraries were supplied via
`--nt4ddk` because the NT 4.0 DDK libraries were unavailable. The
resulting WDMHOST.SYS matched all 119 entries of the existing
`wdmhost.sys.allow`. A link using the designated NT 4.0 DDK libraries and
guest runs with the new endpoint remain owed.

### Mode 4 lookup audit

In rdc-usb-windows version 0.1.3.0 at the commit recorded in design
record 0046, `src/wdm/rdcu_hcd_msgnt.c` installs `hcdMsgNtResolve` as
`Host.Resolve` before calling `MsgIrqInitialize`. The embedded
`src/wdm/msi4nt.h` uses that callback and skips `MsgIrqpHelperLook`.
That function would otherwise open `\Device\Msi4Hlpr`, which WDMHOST
already serves. The V2.1 query on `\Device\RdcuHelper` is the only
device-name lookup in this initialization chain.

The runtime names in `hcdMsgNtLibrary`, the kernel-name checks and the
embedded library's resolver and ISA lookup calls were checked against
`WhResolveImport` and the kernel and HAL export tables for NT 3.1,
3.50, 3.51 and 4.0 using `src/qa/host_resolve.py`. The result was the
same on all four:

| Name | Result |
|---|---|
| `IoReportResourceForDetection` | Missing in WDMHOST and in the system exports. |
| `IoReportResourceUsage` | WDMHOST supplies it. `hcdMsgNtResolve` deliberately returns NULL for the legacy ISA-claim fallback. |
| `IoConnectInterruptEx`, `IoDisconnectInterruptEx` | Missing. The embedded build defines MSI4NT_NO_NATIVE, so the native pair is outside its lookup path. |
| `KeRevertToUserAffinityThread` | Missing. The lookup is guarded by MSI4NT_CALLER_AFFINITY, which the embedded build does not select. |

All other names in the audit resolve on all four systems, including
`IoInvalidateDeviceState`, `ZwCreateKey` and the affinity, processor,
thread and registry names used by the hosted library. The resource
reporting results leave the older-NT strategy 0 claim refusal in place.
This was a static audit. Mode 4 start, interrupt delivery and the
second device's publication, collision and rollback need guest readings.
