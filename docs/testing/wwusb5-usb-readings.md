# Release 2 lane C USB readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These are QEMU emulator readings for tasks 3.5-R and 4.9-R. Each job is
a single reading. The Windows 95 jobs used two WKCMPOW PCI test stacks
in Mode 3. The NT jobs installed one standalone helper at a time.

| Jobs | Image or driver under test | SHA-256 |
|---|---|---|
| `wwusb5-osr2-cm-noanswer-t1`, `wwusb5-rtm-cm-noanswer-t1`, `wwusb5-osr2-cm-noanswer-t2`, `wwusb5-rtm-cm-noanswer-t2` | `cmtrace/WINWDM.386` from `05d16520` | `453ff54d148dace1a042a4dcae7ff0631e72b70e877eeb793d99ac038f21a1b4` |
| `wwusb5-osr2-cm-noanswer-t3`, `wwusb5-rtm-cm-noanswer-t3`, `wwusb5-osr2-cm-noanswerx-t2` | `cmtrace/WINWDM.386` from `b2689001` | `bb11c5c025aea146143e25931b185d3c2060d58ca42d2bea7e7afcf89f12a209` |
| `wwusb5-nt40-msiq-coll-msihlpr-r2` | `MSI4HLPR.SYS`, built from msi4nt `src/helper` with VC6 and the Windows 2000 DDK | `33776bc14a85a891a7faf272d12db25f56b54507ab9ae792a9a34a2a74f4f93e` |
| `wwusb5-nt40-msiq-coll-rdcuhlpr-r2` | `rdcuhlpr.sys` | `347d14191eb13f526f9b106cbed942b209a57193a801cde8e31e5b723723a99c` |

For shutdown jobs, `result.json` identifies the package, `run-debugcon.log`
has the guest trace and the queue's `<job>.log` has the checks and exit
status. For the NT jobs, `guest__07-timeout.png` shows the boot stop.

## 3.5-R - Windows 95 shutdown with a pending IRP

When WKCMPOW holds `IRP_MJ_SHUTDOWN` in Mode 3, `WkSchedRunUntil` calls
`WkSchedPass` directly without idling. About 210 groups of 65,536 passes
cover the 55 s whole bound. With QEMU `-icount shift=2`, the guest clock
during this wait advances about 8 to 17 times slower than wall time.
The bound can therefore take about 7 to 17 minutes of wall time. The
earlier 240 s and 600 s harness limits cut off runs around guest clock
29 to 31 s. The apparent hang was a harness timeout while the guest
was still making progress. See [the earlier readings](wwusb4-usb-readings.md#finding-4-the-35-r-rows-rig-rebuilt).

The `-t1` jobs used the 600 s harness setting and exited 2. Both traces
end with paired pass entry and return markers and an advancing clock
(last samples 31,495 ms on OSR2 and 29,405 ms on retail). OSR2 had already
logged the end of the pass. Both jobs were cut off before the whole
bound, gate closure and containment. The queue logs report 473 s for
the run boot on each edition.

With the limit raised, the same image exited 0 on OSR2 (635 s job
elapsed) and retail (1,037 s). In both `-t2` traces the first
`IRP_MJ_SHUTDOWN` was passed over at 10 s, the system power shutdown was
passed over, and the pass ended with one stack told and one passed
over. The 55 s whole bound was reached at guest clock 64,906 ms on
OSR2 and 65,796 ms on retail. The interrupt gate closed and containment
finished, with bus mastering read back off. The earlier image from the
old passing reading is unavailable. The longer run of the same trace
image supplies the control, and the evidence identifies no regression
commit.

The fixed trace image also passed both Start menu jobs (`-t3`), exit 0
on OSR2 (692 s job elapsed) and retail. Commit `b2689001` fixed two
trace-only problems. Caller logging could delay the calculation of a
relative deadline, and a thread delay could inherit an object's wait
timer trace flag. The ordinary VMM outputs matched the baseline for
both trace commits.

| Ordinary image | SHA-256 in baseline and both trace builds |
|---|---|
| `WINWDM.386` | `ac79ffa5a3449afd1de385e388a78ef168d34cab64c6f9870ce31caccd26b6b6` |
| `W100.386` | `e62bdda55ce01edd3ef05c541a4f748c6ac63a11145e634fcc3db9cdaa9779a3` |
| `W105.386` | `d1a1e092557c04ef1dc29f8ca13d22df9f96e6f3dce8a30471943a007acb440f` |
| `W110.386` | `1d3a89cbbae3459424baeaa1a43d2697bd21a9b9617efc39ec9ef3ca09fc2c87` |
| `W120.386` | `45b5b80cb9c5940da79ca566393f7ce2e9468699aa9757d0cf88a2a8150b90e1` |
| `W130.386` | `0b1a8a6320d0e62808d2bf990a711ecf4fad4c46d4280d4b32b9c34a33843e0e` |

The slowdown is specific to the instruction-counted emulator clock.
[Design record 0038](../design/0038-windows-95-sleep-and-shutdown-pass.md#shutdown-wait-idling-question-number-owed)
records the maintainers' question about idling between passes.

### CMSHUT trigger

`CMSHUT.EXE` calls `ExitWindowsEx(EWX_SHUTDOWN|EWX_FORCE)`. The earlier
Run-key batch stayed on the `CHOICE /T` screen for the whole run under
`-icount` and never reached the executable. The rig now starts
`CMSHUT.EXE` from Start, Run, using the copy in the Windows COMMAND
directory. On OSR2, `wwusb5-osr2-cm-noanswerx-t2` exited 0 and passed
the same checks as the Start menu shutdown (603 s for the run boot).
Retail `wwusb5-rtm-cm-noanswerx-t2` is pending. Normal APM suspend is
covered separately by [issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md).

## Forced interrupt mode 4 under WDMHOST

Forced mode 4 with default strategy 0 refuses to start on hosted NT
3.x/4.0. The host and old kernels lack
`IoReportResourceForDetection`, and `hcdMsgNtResolve` hides WDMHOST's
`IoReportResourceUsage` shim. msi4nt returns `MSGIRQ_STATUS_UNSUPPORTED`
before trying an IRQ. The NT 3.1 xHCI start returned
`STATUS_DEVICE_CONFIGURATION_ERROR` (`0xC0000182`). See
[the earlier mode 4 readings](wwusb4-usb-readings.md#rdcuxhcisys-in-mode-4-under-the-host).

Keep the refusal for release 2 and document the limit (recommended
option, lane decision). Automatic mode 0 is the ordinary setting.
Exposing the existing legacy reporter would require qualifying
arbitration while the host holds its PnP gate, failure unwind,
withdrawal and restart on the xHCI path. A new detection reporter
would need to preserve kernel arbitration. Explicit strategy 1
depends on a verified private line. See the
[maintainer question, number owed](#forced-mode-4-question-number-owed).

## 4.9-R - Standalone helpers as first owner on NT

The rig wrote the service key into each NT 4.0 SP1 guest's offline hive
to load the real helper at system start. Both jobs stopped at boot with
`STOP c0000263 (Driver Entry Point Not Found)` in
`guest__07-timeout.png`. Each screen names its own driver and
`MmGetSystemRoutineAddress` in `ntoskrnl.exe`. The MSI4HLPR image
imports that routine and declares Native subsystem 5.00. The RDC
helper imports that routine and `ExSetTimerResolution` among others.

Both binaries target NT 5.0 and later, as documented by msi4nt
`src/helper/README.md` and the rdc-usb-windows INF. Installing either
as a system-start driver on NT 4.0 causes a boot failure. The same
missing import rules out first ownership on NT 3.x and implies a
boot failure there too. The pending jobs below cover direct NT 3.x
readings. This is a standalone helper compatibility limit. The
[4.9-R collision row](msi4nt-helper-device.md#owed-readings) uses
`WKMSICM.SYS` and `WKMSICR.SYS` as first owners for the host test.

| Job | Guest and helper | State |
|---|---|---|
| `wwusb5-nt351-msiq-coll-msihlpr-r1` | NT 3.51, `MSI4HLPR.SYS` | pending |
| `wwusb5-nt35-msiq-coll-msihlpr-r1` | NT 3.50, `MSI4HLPR.SYS` | pending |
| `wwusb5-nt351-msiq-coll-rdcuhlpr-r1` | NT 3.51, `rdcuhlpr.sys` | pending |

## Forced mode 4 question (number owed)

Should release 2 keep and document the forced mode 4 strategy 0
refusal on hosted NT 3.x/4.0? The lane recommends keeping it. Revisit
the legacy reporter if the maintainers need strategy 0 and
rdc-usb-windows can qualify the actual xHCI start and teardown path,
including contention and actual MSI delivery.
