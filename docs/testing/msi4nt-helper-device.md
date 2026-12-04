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

The unchanged msi4nt 1.0.0 sample passed 1,000 of 1,000 and a soak on
NT 3.1 and 3.50 as recorded under "4.8-R and 4.9-R" in
[the USB readings](wwusb-usb-readings.md). The seven separate helper
rows below were read in the third run of lane C (rows 1 to 6 on NT 3.1,
3.50, 3.51 and 4.0, row 7 with fixtures on NT 3.50, 3.51 and 4.0).
The NT 3.1 collision case was not offered by that rig.
See [wwusb4-usb-readings.md](wwusb4-usb-readings.md), "Finding 2".

The standalone helpers target NT 5.0 and later. On the tested NT 4.0
SP1 base, a system-start installation of either real driver stopped boot
with `STOP c0000263 (Driver Entry Point Not Found)` for
`MmGetSystemRoutineAddress` in `ntoskrnl.exe`. On NT 3.50 and 3.51, the
missing export and the resulting boot failure are expected, not read.
No export table for either kernel was inspected for this routine. The
NT 3.50 and 3.51 jobs were cancelled while queued and are NOT READ. See [the standalone helper readings](wwusb5-usb-readings.md#49-r---standalone-helpers-as-first-owner-on-nt).

All names in rows 1 to 5 are preceded by "WKMSIQ: PASS " in the debug
capture. Failed checks have "WKMSIQ: FAIL " and a detail. The ordinary
run ends with "WKMSIQ: RESULT checks=43 failures=0". Capture all the
lines, since the collision runs deliberately have different counts.

| Row | Checks and required readings |
|---|---|
| 1. Replies | "msi.open", "msi.query", "msi.bytes", "msi.size", "msi.magic", "msi.version", "msi.reserved", "msi.find". "rdc.open", "rdc.query", "rdc.bytes", "rdc.size", "rdc.magic", "rdc.major", "rdc.minor", "rdc.version", "rdc.returned", "rdc.services", "rdc.flags", "rdc.connect", "rdc.disconnect", "rdc.timer", "rdc.find". V2.0 also reads "rdc.v20.query", "rdc.v20.bytes", "rdc.v20.returned", "rdc.v20.services", "rdc.v20.tail". The RDC Size is the caller's field. The three unsupported function pointers are NULL. |
| 2. Addresses | "lookup.same-pointer", "lookup.available", "msi.hosted-after-close", "msi.kernel-after-close", "rdc.hosted-after-close", "rdc.kernel-after-close". Each callback is compared against the probe's own imports. IoCreateDevice resolves to WhIoCreateDevice and RtlInitUnicodeString comes from NTOSKRNL.EXE on NT 3.1, 3.50, 3.51 and 4.0. |
| 3. Refusals | "lookup.unknown", "lookup.empty", "lookup.odd", "lookup.non-ascii", "lookup.long". Each gives NULL. The last input has 64 characters. |
| 4. IRQL | "msi.query-dispatch", "rdc.query-dispatch", "lookup.dispatch", "lookup.passive". The elevated queries must complete synchronously with the same callbacks. The lookup gives NULL at DISPATCH_LEVEL and the hosted address at PASSIVE_LEVEL. |
| 5. Lifetime | The four address checks in row 2 run after both file references have been released. Run MSIQ.EXE after HOSTCTL start and the final probe line. Successful subsequent native opens show both devices are still openable after the probe finishes. The driver only uses DriverEntry and installs no callbacks. WDMHOST has no unload, and this reading does not establish that the probe image was unmapped. |
| 6. Rollback | The test host prints "host: test failure after helper creation", and its start fails. MSIQ.EXE reports object-name-not-found for both helpers and WdmHost. The ordinary host then starts in the same boot and serves the normal probe. |
| 7. Name collisions | Fixture first-owner readings cover NT 3.50, 3.51 and 4.0. The NT 3.1 collision case was not offered by that rig. The standalone helpers stopped boot at the unresolved kernel import on the tested NT 4.0 SP1 base. On NT 3.50 and 3.51, the missing export and the failure are expected, not read. Boot separately with WKMSICM.SYS or WKMSICR.SYS already owning its name. The host logs "host: Msi4Hlpr already exists; skipping helper device" or "host: RdcuHelper already exists; skipping helper device". The corresponding "msi.collision-owner" or "rdc.collision-owner" line identifies the fixture. All checks applicable to the surviving helper pass, with "WKMSIQ: RESULT checks=33 failures=0" when MSI is owned first and "WKMSIQ: RESULT checks=21 failures=0" when RDC is owned first. |

### Build and run the guest fixtures

Use the x86 MSVC 6.0 build with the 2000 DDK headers, the host's
configured NT import libraries, and NASM. From the repository root,
substitute the kit and output directories in these commands.

```text
python -I -B src/installer/build_msvc.py --msvc <MSVC6> --w2kddk <W2KDDK> --nt4ddk <NT4DDK> --nasm <NASM> --out <QA-OUT> host msiq
python -I -B src/installer/build_msvc.py --msvc <MSVC6> --w2kddk <W2KDDK> --nt4ddk <NT4DDK> --nasm <NASM> --out <QA-OUT> host-msiq-fail
```

The second command defines WK_TEST_FAIL_AFTER_HELPER only for hmain.c
in the WDMHOSTF.SYS build. At the WhCreateBusDriver step the selected
failure enters the existing cleanup for both helpers, the control
device and the interface notice thread. The ordinary host build produces
WDMHOST.SYS. MSIQ.EXE links with the console subsystem and OS version
3.10, and obtains NtOpenFile by name from the process's NTDLL.DLL.

Use clean guest overlays with administrator access and a WDMHOST
debug-port capture (QEMU I/O port 0xE9). Stage WKMSIQ.SYS and MSIQ.EXE in C:\MSIQ. For rows 1 to 5,
put HOSTCTL.EXE and the ordinary WDMHOST.SYS together in C:\MSIQ\NORMAL.

```bat
C:\MSIQ\NORMAL\HOSTCTL install WKMSIQ C:\MSIQ\WKMSIQ.SYS
C:\MSIQ\NORMAL\HOSTCTL start
C:\MSIQ\MSIQ.EXE
```

Look for "MSIQ: Msi4Hlpr status 0x00000000" and
"MSIQ: RdcuHelper status 0x00000000". MSIQ.EXE also reads the native
control object, WdmHost, using the same open. If a guest reports
0xc000007a, inspect NTDLL's exports and use a kernel debugger to
read the names under \Device as an independent existence check.
Keep the successful-open row owed if only the directory was read.

For row 6 use a fresh overlay. Put another copy of HOSTCTL.EXE in
C:\MSIQ\FAIL with WDMHOSTF.SYS staged there under the filename
WDMHOST.SYS. HOSTCTL registers the service using this filename.

```bat
C:\MSIQ\MSIQ.EXE
C:\MSIQ\FAIL\HOSTCTL host register
C:\MSIQ\FAIL\HOSTCTL start
C:\MSIQ\MSIQ.EXE
```

Before and after the failed start, expect three lines ending in
"status 0xc0000034", for Msi4Hlpr, RdcuHelper and WdmHost. Require the
failure marker from the test host and a failing HOSTCTL start. Still
in the same boot, run HOSTCTL install from the NORMAL folder. It replaces
the failed host image with the ordinary one beside HOSTCTL.EXE.

```bat
C:\MSIQ\NORMAL\HOSTCTL install WKMSIQ C:\MSIQ\WKMSIQ.SYS
C:\MSIQ\NORMAL\HOSTCTL start
C:\MSIQ\MSIQ.EXE
```

Expect the ordinary successful start, the 43-check result and successful
native opens. Verify the rollback marker precedes the successful start
in the same debug capture.

For row 7, use one fresh overlay per fixture. Copy the chosen SYS to
%SystemRoot%\System32\drivers and use REGEDT32 (or the rig's offline
registry editor) to create the matching service under
HKLM\SYSTEM\CurrentControlSet\Services. Use the basename as the service
name, REG_DWORD values Type=1, Start=1, ErrorControl=1, and
REG_EXPAND_SZ ImagePath=\SystemRoot\System32\drivers\<fixture>.SYS.
Reboot and run MSIQ.EXE before installing WDMHOST. The fixture name
must open, and the other two names must give 0xc0000034. The native
kernel debugger also receives "WKMSICOLL: Msi4Hlpr status 0x00000000"
or "WKMSICOLL: RdcuHelper status 0x00000000". Leave WDMHOST demand-start
and run the rows 1 to 5 commands after the owner has started. Both names
should be openable. The debug checks identify which returns the fixture
marker and which serves the real protocol.

These rows exercise device queries and lifetime. Separate Mode 4 runs
read actual MSI start, interrupt delivery and teardown.

## QA fixture build checks

The x86 MSVC 6.0 build reported "build_msvc: host, msiq, host-msiq-fail
done". The default WDMHOST.SYS was byte-identical to a build from
4f9ed8c9 with the same kits. Its SHA-256 was
520f7248dadae93640f45505d7a2aa140901ae096c3c349247fd57fc54a1e40a.
The rollback image differed and matched the same 119-entry import list.

The import check read six images with zero failures. WKMSIQ.SYS
has 14 imports; each is an ordinary WDMHOST import or a name in its
resolver fallbacks. The two native collision fixtures each import a
subset of four names from WDMHOST's own allow list. The local NT 3.50,
3.51 and 4.0 kernel export tables also contain all four. The NT 3.1
binding expectation uses the ordinary host's working native imports
and resolver tables. MSIQ.EXE imports six KERNEL32 names, all present
in the examined NT 4.0 image. A local Windows smoke run found NtOpenFile
and returned 0xc0000034 for the three absent devices.

WSL GCC compiled the unchanged pure helper test with
-std=c11 -Wall -Wextra -Werror -O2 for the default and -m32 targets.
Both runs printed "hmsihlpr: 579 checks, 0 failures". These were
build-host checks. The seven guest rows were read afterwards (see "Owed readings" above).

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
guest runs with the new endpoint were done in the third run of lane C (the host built with the 2000 DDK libraries).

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
| `IoReportResourceUsage` | WDMHOST supplies it. rdcuxhci's `hcdMsgNtResolve` now passes it through on a qualified hosted host (rdc-usb-windows design record 0231); it hid the name before. |
| `IoConnectInterruptEx`, `IoDisconnectInterruptEx` | Missing. The embedded build defines MSI4NT_NO_NATIVE, so the native pair is outside its lookup path. |
| `KeRevertToUserAffinityThread` | Missing. The lookup is guarded by MSI4NT_CALLER_AFFINITY, which the embedded build does not select. |

All other names in the audit resolve on all four systems, including
`IoInvalidateDeviceState`, `ZwCreateKey` and the affinity, processor,
thread and registry names used by the hosted library. This was a static audit. Mode 4 start, interrupt delivery and the
second device's publication, collision and rollback need guest readings.

## Hosted mode 4 strategy 0 readings (rdc-usb-windows record 0231)

Emulator readings on QEMU's `pc` machine with `qemu-xhci` at 00:05.0 and a
`usb-storage` stick on NT 3.1, 3.50, 3.51 and 4.0 under this repository's
`WDMHOST.SYS` (dev head, SHA-256
`107881e2fcd8ae337f4cb65b1b9dce476aac49a86dd80b849103c4c9c65fafa6`), with
rdc-usb-windows' `rdcuxhci.sys` of the m4nt branch in interrupt mode 4
(`RdcUsbInterruptMode` 4, strategy 0). Every reading below has a local APIC
(CPU model `pentium`) except the one named as having none. Each is a single
reading. The jobs named below are earlier builds of that driver (`-r` jobs);
the readings with the final x86 release binary (SHA-256
`01a5369c5fa1fc6030286c668472abab6a6fb7dc300256a472b90a1a07308267`) are the
`-f1` jobs of the same names (`m4nt-nt31-basic-f1`, `m4nt-nt35-basic-f1`,
`m4nt-nt351-basic-f1`, `m4nt-nt40-basic-f1`, `-conflict6-f1`, `-mode0-f1`,
`m4nt-nt351-noapic-f1`) and are the ones rdc-usb-windows record 0231 cites.

- Start: `rdcuxhci start device -> 0`, interrupt delivery 4 (MSI-X), the
  No Op witness seen with a claimed interrupt, the stick listed under the
  root hub: `m4nt-nt31-basic-r3`, `m4nt-nt35-basic-r3`, `m4nt-nt351-basic-r3`,
  `m4nt-nt40-basic-r3`.
- Stop and start again (`HOSTCTL restart 0`) and removal (`HOSTCTL eject 0`):
  disconnect 0 and release 0 after each stop, the stick listed again after the
  restart, the same four jobs. A rescan after the eject returns C000000E
  because the host does not make the PCI node again; that is not read as a
  failure of the mode.
- Competing claim: `RdcUsbMsiIsaIrq` 6 (the floppy controller's line):
  `msg4.claim` 4 (no vectors), the line's reason a conflict, `intr.reason`
  0x21, `rdcuxhci start device -> C0000182`, nothing hung, the host answering
  afterwards: `m4nt-nt31-conflict6q-r1`, `m4nt-nt35-conflict6-r1`,
  `m4nt-nt351-conflict6-r1`, `m4nt-nt40-conflict6-r2`.
- No local APIC (the one NT 3.51 reading run with CPU model `pentium,-apic`, which is the rig's default; the readings above set `pentium` explicitly): the library
  has no message path, `msg4.claim` 3, the start refused with C0000182:
  `m4nt-nt351-noapic-r1`.
- Mode 0 control: delivery 1 (the line), start 0, the stick listed, no claim:
  `m4nt-nt31-mode0-r2`, `m4nt-nt35-mode0-r2`, `m4nt-nt351-mode0-r2`,
  `m4nt-nt40-mode0-r2`.

Not read: `halmps.dll` with two processors, a Standard PC HAL on NT 4.0, a
second controller, a conflict from the native arbiter reported as success
with the conflict flag (the four kernels' returns were not told apart), and a
failed withdrawal.
