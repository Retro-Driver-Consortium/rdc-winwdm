# Release 2 lane C USB readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These are QEMU emulator readings for tasks 3.5-R and 4.9-R. Each
completed job is a single reading. The `cm-noanswer` shutdown used one
WKCMPOW PCI test stack in Mode 0 and one in Mode 3. The Mode 3 stack held
both its registered shutdown IRP and its system-power shutdown IRP.
The final shutdown readings also include `cm-noanswer2`, with both
stacks held. Hosted suspend used both fixtures in Mode 0.
The NT jobs installed one standalone helper at a time.

| Job | Guest base | Image or package (SHA-256 below) | Queue exit | Verdict |
|---|---|---|---|---|
| `wwusb5-osr2-cm-noanswer-t1` | OSR2 | Original trace | 2 | Harness timeout before gate closure and containment |
| `wwusb5-osr2-cm-noanswer-t2` | OSR2 | Original trace | 0 | PASS, Start menu shutdown |
| `wwusb5-osr2-cm-noanswer-t3` | OSR2 | Fixed trace | 0 | PASS, Start menu shutdown |
| `wwusb5-osr2-cm-noanswerx-t2` | OSR2 | Fixed trace, CMSHUT | 0 | PASS, same 12 checks as the Start menu |
| `wwusb5-osr2-cm-susp-bare-r2` | OSR2 | Scenario 2 ROM | 0 | PASS, BIOS suspend and resume |
| `wwusb5-osr2-cm-suspend-r1` | OSR2 | Fixed trace, scenario 2 ROM | 1 | PASS, 10/10 offline after correcting harness checks |
| `wwusb5-osr2-ehci-apm-r2` | OSR2 (base hash not captured) | Class standby package | 0 | PASS, class stack S1 and S0; live USB input NOT READ |
| `wwusb5-osr2-xhci-apm-r1` | OSR2 (base hash not captured) | `class-pkg95-apm` | 0 | READ, xHCI stack standby and resume |
| `wwusb5-rtm-cm-noanswer-t1` | Retail | Original trace | 2 | Harness timeout before gate closure and containment |
| `wwusb5-rtm-cm-noanswer-t2` | Retail | Original trace | 0 | PASS, Start menu shutdown |
| `wwusb5-rtm-cm-noanswer-t3` | Retail | Fixed trace | 0 | PASS, Start menu shutdown |
| `wwusb5-rtm-cm-noanswerx-t2` | Retail | Fixed trace, CMSHUT | 0 | PASS, same 12 checks as the Start menu |
| `wwusb5-rtm-cm-susp-bare-r1` | Retail | Scenario 2 ROM | 0 | PASS, BIOS suspend and resume |
| `wwusb5-rtm-cm-suspend-r1` | Retail | Fixed trace, scenario 2 ROM | 1 | PASS, 10/10 offline after correcting harness checks |
| `wwusb5-rtm-ehci-apm-r1` | Retail (base hash not captured) | Class standby package | 0 | PASS, class stack S1 and S0; live USB input NOT READ |
| `wwusb5-rtm-xhci-apm-r1` | Retail (base hash not captured) | `class-pkg95-apm` | 0 | READ, xHCI stack standby and resume |
| `wwusb5-nt40-msiq-coll-msihlpr-r2` | NT 4.0 SP1 | MSI4HLPR | 2 | Boot stopped with c0000263 |
| `wwusb5-nt40-msiq-coll-rdcuhlpr-r2` | NT 4.0 SP1 | RDC helper | 2 | Boot stopped with c0000263 |
| `wwusb5-nt351-msiq-coll-msihlpr-r1` | NT 3.51 | MSI4HLPR | - | NOT READ, job never ran |
| `wwusb5-nt35-msiq-coll-msihlpr-r1` | NT 3.50 | MSI4HLPR | - | NOT READ, job never ran |
| `wwusb5-nt351-msiq-coll-rdcuhlpr-r1` | NT 3.51 | RDC helper | - | NOT READ, job never ran |

Guest base SHA-256 values from the CONFIGMG rig:

- OSR2: `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`.
- Retail: `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712`.

Image and package SHA-256 values:

- Original trace, `cmtrace/WINWDM.386` from `05d16520`:
  `453ff54d148dace1a042a4dcae7ff0631e72b70e877eeb793d99ac038f21a1b4`.
- Fixed trace, `cmtrace/WINWDM.386` from `b2689001`:
  `bb11c5c025aea146143e25931b185d3c2060d58ca42d2bea7e7afcf89f12a209`.
- `WKCMPOW.SYS` in the fixed-trace runs:
  `c16e6938a733aa526c8e8b4cce3006f043992ae9f8000d247f68b38b2699d37f`.
- `CMSHUT.EXE`: `6f196931a085f9938b3f4a491c9578db705fb10f9ccf8c395b75d0d454007a3f`.
- Scenario 2 ROM, `apm2.rom`:
  `a8c9fb2b5a69fbadf04a4a19b9e05d8e679a7d896d04c5a652844107f9a744aa`.
- Class standby package: the fixed trace with the `class-pkg95` files.
  `guest__result.json` identifies the staged trace image and drivers.
  The queue's `class-pkg95/WINWDM.386` hash describes the source
  package before staging the trace image. The staged drivers are:
  - `rdcuehci.sys`: `36ec61f194cd6ca24a2b0ac632893e0306d3580e7bdfe79d57cde6cfccca29d7`.
  - `rdcuhdu.sys`: `b036fd13c2080333a2896ac07479b485fcf41a97a4cdd4201a53682bcce8ffbc`.
  - `hidclass.sys`: `0bd7ce75e40cc0db2c7302f6d4c8f152fa433d69ef7b5a9a0898adbe98df6e09`.
  - The standby command uses scenario 1, `apm1.rom`:
    `5d36a0c6ddf95b8ed7e7de871ece2962ea73d79e6d37d9fb4effc389168ef834`.
- xHCI standby package, `class-pkg95-apm`, contains the fixed cmtrace
  `WINWDM.386`, `rdcuxhci.inf`, and `rdcuxhci.sys` version 0.1.1.0 as
  reported by its fixed and string version resources and the staged INF.
  Both jobs' `guest__result.json` files report `base_sha256: not read`
  and identify the fixed trace hash above and this driver SHA-256:
  `e3890ef802695d2ad5f919969f482aaf85cad7bc4f0b57dd9982ea5072b9c4ff`.
- MSI4HLPR, `MSI4HLPR.SYS` built from msi4nt `src/helper` with VC6 and the
  Windows 2000 DDK: `33776bc14a85a891a7faf272d12db25f56b54507ab9ae792a9a34a2a74f4f93e`.
- RDC helper, `rdcuhlpr.sys`:
  `347d14191eb13f526f9b106cbed942b209a57193a801cde8e31e5b723723a99c`.

For CONFIGMG rig jobs, `result.json` identifies the package and
`run-debugcon.log` has the guest trace. The class stack jobs preserve
`guest__result.json` and `guest__run-debugcon.log`. The queue's
`<job>.log` records the exit status. For the NT jobs,
`guest__07-timeout.png` shows the boot stop.

## 3.5-R - Windows 95 shutdown with a pending IRP

In the earlier trace-only runs, when WKCMPOW held `IRP_MJ_SHUTDOWN`
in Mode 3, the wait ran scheduler passes without idling. About 210
groups of 65,536 passes covered the 55 s guest-clock bound under QEMU
`-icount shift=2`. The wait can halt between empty scheduler
passes under the rules of [design record 0038, question 670](../design/0038-windows-95-sleep-and-shutdown-pass.md#shutdown-wait-idling-question-670-decided).
The earlier rig had a 240 s post-trigger budget and a 600 s run
budget. See [the earlier readings](wwusb4-usb-readings.md#finding-4-the-35-r-rows-rig-rebuilt).

The `-t1` jobs used the 600 s run setting. Both exited 2 at the harness
limit after 473 s of run boot. Their traces show paired pass entry and
return markers and an advancing clock. The last sampled guest clocks
were 31,495 ms on OSR2 and 29,405 ms on retail. OSR2 had already logged
the end of the pass. Both jobs were cut off before the whole bound,
gate closure and containment.

The same-image `-t2` jobs completed with the longer budget and passed
12/12 checks each. From the key marker to run end, the host logs give about 413 s on OSR2
(623 s run boot minus 210 s to the key marker) and 777 s on retail
(999 s minus 222 s), including harness overhead.
The full job elapsed time in `GUESTQ-END` was 635 s on OSR2 and 1,038 s
on retail. The retail runner footer reports 1,037 s. In both traces the first
`IRP_MJ_SHUTDOWN` was passed over at 10 s, the system power shutdown was
passed over, and the pass ended with one stack told and one passed
over. The 55 s whole bound was reached at guest clock 64,906 ms on
OSR2 and 65,796 ms on retail. The interrupt gate closed and containment
finished, with bus mastering read back off. The earlier image from the
old passing reading is unavailable. The same-image retries establish a
harness timing limit for the two observed `-t1` jobs. The historical
regression question and shutdown behaviour on real hardware remain open.

The fixed trace image also completed both Start menu jobs (`-t3`), exit 0
on OSR2 (692 s) and retail (1,037 s), using `GUESTQ-END` elapsed times. Commit `b2689001` fixed two
trace-only problems. Caller logging could delay the calculation of a
relative deadline, and a thread delay could inherit an object's wait
timer trace flag.

### VMM release and trace image hashes

The lane built the sets with its `build.ps1`. The six release images
from the earlier trace-only head `b2689001` (`out-trace2`) matched
`dev` byte for byte by SHA-256. Its instrumented cmtrace image had
the fixed trace hash listed above. For the final release images
(`out-hlt5`, `960d68ab`), the linked objects that differ from `dev` are the
shutdown-idling changes in `vxd_pnp`, `vxd_sched`, `vxd_plat` and
the platform halt thunk in `vxd_plat.asm`. Compared with `out-hlt4`,
only the `vxd_plat` link input changes after normalizing COFF
timestamps and compiler-generated local labels. This input carries
the PIC in-service check and the trace-only tick bookkeeping.
`sha256sum` confirmed every `out-dev` and `out-hlt5` value below.

| Image | SHA-256, `dev` `eb7b8f0d` (`out-dev`) | SHA-256, `2b1f9cae` (`out-hlt4`) | SHA-256, final build (`out-hlt5`) |
|---|---|---|---|
| `WINWDM.386` | `ac79ffa5a3449afd1de385e388a78ef168d34cab64c6f9870ce31caccd26b6b6` | `a414b02d744b212fd1ef9f81ea837325a0cc63d783c4f4f420d7202865f19030` | `e114a9eab6b463305980a9f4357ef454bc4a6f047a3f9592756083b44b32773e` |
| `W100.386` | `e62bdda55ce01edd3ef05c541a4f748c6ac63a11145e634fcc3db9cdaa9779a3` | `aa8f88ea87fe98bb49a018e68fbc5f257722cc05a9abdb075dc603abe3bb0788` | `e099f4eac6ae14b3466285fe9d158978bdf3743d09c8d6c04deafaa199ab2815` |
| `W105.386` | `d1a1e092557c04ef1dc29f8ca13d22df9f96e6f3dce8a30471943a007acb440f` | `ccf468a1f2814e6f800055308c3af508350c5efa111c8d4b942bd87d6121b53b` | `1539b8d62538bd74e3cede67f97505ef1e5301890d1275963d587559bea69090` |
| `W110.386` | `1d3a89cbbae3459424baeaa1a43d2697bd21a9b9617efc39ec9ef3ca09fc2c87` | `e64fb72c543ca97ce8d8f6b6eb24044d38774b09b5e22a6130debcfeb1145e28` | `2975c0783eef653a23964658dcab7d61d9c737385f207452f1e01ec9c88d19ea` |
| `W120.386` | `45b5b80cb9c5940da79ca566393f7ce2e9468699aa9757d0cf88a2a8150b90e1` | `ebe4b0f6cb5f285a2d3dfa34ba03b01525ae149bc7ad851e2e465109e2de8215` | `c4fc224d5c281228d3a84f45f32724c89a4819c5fa7495f7c0d2f2276224130b` |
| `W130.386` | `0b1a8a6320d0e62808d2bf990a711ecf4fad4c46d4280d4b32b9c34a33843e0e` | `96aa6698ed40736556a6feda3ed2e0dab01ed2b864bf42c2a50b334a3a5ff3ea` | `72a6b30d73e2c2f456283d657b4e4f153255a08db25a88d6199b8ec5b7f3db0e` |

| Image | SHA-256, `dev` `eb7b8f0d` (`out-dev`) | SHA-256, `2b1f9cae` (`out-hlt4`) | SHA-256, final build (`out-hlt5`) |
|---|---|---|---|
| `cmtrace/WINWDM.386` | `f33e6acf8e0d1aea1062eb9a0bff443e1a3c50e077e783c2c336ec229bc28fc3` | `ed939b8a3b4a4dc4faf2ce720827fbd76c8e8b3163fd651153ca83f21e5645d0` | `454909060ccae4bb9596b61f93c4fad7969ec909dba4c5edc66182a295b44a0e` |

### Development readings for the halting wait

- `666cbad6` (`-h1`) attempted a halt after every eligible empty
  pass once the platform probes passed. The OSR2 and retail
  `cm-noanswer` jobs both exited 0 and finished 85 s and 87 s after
  their shutdown keys, respectively, from the queue timestamps.
- `09b03600` (`-h2`) required fresh VMM tick callback deliveries.
  The wait did not observe a callback and spun with zero halts.
  `wwusb5-osr2-cm-noanswer2-h2` finished with a 629 s run boot and
  414 s from keys to run end by the queue timestamps.
- `f49778a4` (`-h3`) required 10 ms of fresh VMM clock progress
  while spinning before each halt. `wwusb5-osr2-cm-noanswer-h3`
  recorded 4,004 halts and 7,775,989 spin fallbacks at the whole
  bound of 64,795 ms. Run end was 305 s after keys by the runner's
  elapsed counters and 300 s by the queue timestamps.

#### Review of the initial halt implementation

The read-only review of `666cbad6` found that an unmasked IRQ0, a
loaded periodic PIT and an armed VMM timeout established the wake
path's configuration. They did not establish IRQ0 delivery during
the synchronous CONFIGMG wait. An earlier tick could satisfy the
platform check even if delivery had stopped. The design first
required fresh callbacks in the current wait. The guest did not
observe them, so the design switched to fresh VMM clock progress and
then allowed a clock-advancing wake to qualify the next halt. The PIC
and PIT probes are still platform checks.

### Final halting wait under question 670

The maintainers decided to "Pause between checks".

#### QEMU readings before the PIC in-service check

Each `-h4` job used the `2b1f9cae` cmtrace image and read the
clock-advance rules before the master PIC in-service check was
added. See the build table above for the SHA-256.
All six single QEMU readings exited 0. The four held-stack shutdowns
passed 12/12 checks each and both controls passed 10/10 each. Keys and run end are the runner's elapsed counters. Wall time is the
difference between the two printed timestamps in each job's queue
log. The last column gives the elapsed-counter difference as well.

| Job | Case | Keys (s) | Run end (s) | Wall time (s) | Counter difference (s) |
|---|---|---:|---:|---:|---:|
| `wwusb5-osr2-cm-noanswer-h4` | One held stack | 225 | 314 | 84 | 89 |
| `wwusb5-rtm-cm-noanswer-h4` | One held stack | 225 | 320 | 90 | 95 |
| `wwusb5-osr2-cm-noanswer2-h4` | Two held stacks | 228 | 329 | 97 | 101 |
| `wwusb5-osr2-cm-noanswerx-h4` | One held stack, CMSHUT | 228 | 321 | 78 | 93 |
| `wwusb5-rtm-cm-shutdown-h4` | Shutdown, nothing held | 219 | 254 | 30 | 35 |
| `wwusb5-osr2-cm-restart-h4` | Restart, nothing held | 219 | 248 | 21 | 29 |

At the first whole-bound marker, the held-stack traces showed:

| Case | Halts | Chained | Unproven wakes | Spin fallbacks | Guest start (ms) | Guest whole bound (ms) |
|---|---:|---:|---:|---:|---:|---:|
| OSR2, one held stack | 4,005 | 4,004 | 0 | 1,610 | 9,725 | 64,727 |
| Retail, one held stack | 4,005 | 4,003 | 1 | 3,610 | 10,439 | 65,440 |
| OSR2, two held stacks | 4,734 | 4,732 | 1 | 3,718 | 9,725 | 74,737 |
| OSR2, CMSHUT | 4,005 | 4,004 | 0 | 1,607 | 9,850 | 64,850 |

For one held stack on OSR2 the bound was reached at 64.727 s of
guest clock, 55.002 s after shutdown began. Wall time from the keys
to run end fell from about 450 s (454 s by the spinning `-t3`
job's queue timestamps) to about 86 s (84 s by the `-h4` timestamps,
89 s from its elapsed counters). For two held stacks the guest
reached its 65 s bound, passed over both stacks and contained both.
The four held-stack cases closed the interrupt gate and finished
containment with bus mastering read back off on the skipped stacks.
The 2400 s rig limit remains as a safety margin. The h4 shutdown
and restart legs all finished within the 600 s default.

The held-stack traces are in `legs/cm95/results/<job>/run-debugcon.log`
and the queue logs are in `logs/<job>.log`. Earlier fetched traces
and the retail shutdown control are under `fetched/<job>/`. The
restart control verdict and wall time come from its queue log. The
other five jobs have local package manifests confirming the trace hash.
The [host tests](windows-95-sleep-and-shutdown.md#7-clock-advance-across-a-halt-during-config_shutdown)
exercise the scheduler policy and the PIC in-service refusal with fake
hardware. The QEMU traces show that the guest woke and advanced the clock
on these runs. The PIC mask, in-service and PIT probes cannot prove
delivery. A halt can still block if interrupt delivery stops after a
proven wake. Real hardware remains unread.

#### QEMU readings from the final build (960d68ab)

The 14 completed jobs' `result.json` files identify the
`out-hlt5` cmtrace image listed above. Wall time is the difference
between the printed key and run-boot end timestamps in each queue
log. The cancelled job has no run-boot end, so its time is from keys
to the queue cancellation. The halt counts come from the final
`WkSchedRunUntil idle timeout` or `idle done` line in each trace.

| Job | Case | Wall time (s) | Queue exit | Checks | Halts | Chained | Unproven wakes | Spin fallbacks | Guest start / first whole bound (ms) |
|---|---|---:|---:|---|---:|---:|---:|---:|---|
| `wwusb5-osr2-cm-noanswer-h5` | One held stack | 87 | 0 | 12/12 | 4,005 | 4,004 | 0 | 1,614 | 9,725 / 64,726 |
| `wwusb5-rtm-cm-noanswer-h5` | One held stack | 84 | 0 | 12/12 | 4,005 | 4,004 | 0 | 1,683 | 10,714 / 65,715 |
| `wwusb5-osr2-cm-noanswerx-h5` | One held stack, CMSHUT | 78 | 0 | 12/12 | 4,005 | 4,003 | 1 | 3,192 | 9,987 / 64,987 |
| `wwusb5-osr2-cm-noanswer2-h5` | Two held stacks, stuck | 834 to cancellation | -1 | No result | - | - | - | - | - |
| `wwusb5-osr2-cm-noanswer2-h5b` | Two held stacks | 97 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,701 | 9,904 / 74,917 |
| `wwusb5-osr2-cm-noanswer2-h5c` | Two held stacks | 96 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,555 | 9,862 / 74,876 |
| `wwusb5-osr2-cm-noanswer2-h5d` | Two held stacks | 96 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,714 | 9,958 / 74,972 |
| `wwusb5-osr2-cm-noanswer2-f1` | Two held stacks | 99 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,632 | 9,629 / 74,641 |
| `wwusb5-osr2-cm-noanswer2-f2` | Two held stacks | 100 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,621 | 9,780 / 74,793 |
| `wwusb5-osr2-cm-noanswer2-f3` | Two held stacks | 99 | 0 | 12/12 | 4,733 | 4,732 | 0 | 1,622 | 9,780 / 74,780 |
| `wwusb5-osr2-cm-noanswer2-f4` | Two held stacks | 93 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,661 | 10,151 / 75,164 |
| `wwusb5-osr2-cm-noanswer2-f5` | Two held stacks | 90 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,650 | 10,302 / 75,315 |
| `wwusb5-osr2-cm-noanswer2-f6b` | Two held stacks | 102 | 0 | 12/12 | 4,734 | 4,733 | 0 | 1,632 | 9,835 / 74,847 |
| `wwusb5-rtm-cm-shutdown-h5` | Shutdown, nothing held | 27 | 0 | 10/10 | 0 | 0 | 0 | 0 | 10,727 / - |
| `wwusb5-osr2-cm-restart-h5` | Restart, nothing held | 21 | 0 | 10/10 | 0 | 0 | 0 | 0 | 9,625 / - |

The 12 completed held-stack jobs reached the whole bound (55 s
with one held stack, 65 s with two). They passed over the held
stacks, closed the interrupt gate and finished containment, with
PCI command 0503 read back on the skipped roots. Both control
traces show two stacks told, zero passed over and no containment
needed.

**Open issue.** In the OSR2 two-stack case, the final image stalled
once in ten runs. The `h5` debug console ends at line 148 after the
file worker was made. The passing `h5b` trace continues into CONFIG
functions `12` and `d`, then logs shutdown entry. This places the
stall before WINWDM's shutdown callback and the shutdown halt code.
The screenshots show the shutdown screen unchanged. The queue
cancelled `h5` 834 s after sending the keys. The stall was not
reproduced in nine same-image repeats or four HLT-off controls.
Its cause remains open; later
stalls with this symptom were a deadlock inside Windows 95:
[issue 0004](../issues/0004-osr2-shutdown-screen-without-callback.md).

The final-image traces and manifests are under
`legs/cm95/results/<job>/`, with `f6b` under `fetched/<job>/`.
Queue logs are in `logs/<job>.log`. The `f6` submission ended
with queue exit -1 (`nocommand`) because its remote stage had been
removed. The ten-run series counts only jobs that booted the guest.

#### HLT-off controls

These four OSR2 runs repeated `cm-noanswer2` with
`cmtrace-nohalt/WINWDM.386` (SHA-256
`43d503873795b65373282eea73e416ee4c6b498eba552ba71b5b428e503a4c29`).
`WkPlatHalt` always refuses in this build, so the wait spins.
The traces report zero halts and 6,499 refusals per run. Each job
reached the 65 s guest bound and passed all 12 checks. The controls
were too few to rule out a stall rate of one in ten.

| Job | Wall time (s) | Queue exit | Checks | Halts | Spin fallbacks | Guest start / first whole bound (ms) |
|---|---:|---:|---|---:|---:|---|
| `wwusb5-osr2-cm-noanswer2-n1` | 432 | 0 | 12/12 | 0 | 12,543,823 | 10,439 / 75,439 |
| `wwusb5-osr2-cm-noanswer2-n2` | 480 | 0 | 12/12 | 0 | 12,543,888 | 10,206 / 75,206 |
| `wwusb5-osr2-cm-noanswer2-n3` | 441 | 0 | 12/12 | 0 | 12,543,735 | 10,164 / 75,164 |
| `wwusb5-osr2-cm-noanswer2-n4` | 333 | 0 | 12/12 | 0 | 12,543,735 | 10,370 / 75,370 |

The control traces and manifests are under `legs/cm95nh/results/<job>/`,
with `n2` under `fetched/<job>/`.

### CMSHUT trigger

`CMSHUT.EXE` calls `ExitWindowsEx(EWX_SHUTDOWN|EWX_FORCE)`. The earlier
Run-key batch stayed on the `CHOICE /T` screen for the whole run under
`-icount` and never reached the executable. The rig now starts
`CMSHUT.EXE` from Start, Run, using the copy in the Windows COMMAND
directory. Both editions exited 0 in the earlier fixed-trace runs and passed
the same 12 checks as the Start menu shutdown, including the 10 s pass-over, gate closure
and containment with bus mastering read back off.

## 3.5-R - Windows 95 normal APM suspend and resume

The earlier bare controls used a 300 s limit under QEMU `-icount shift=2`
and reached standby but did not reach BIOS state 2 after system-suspend
event `02h`. The follow-up used a 2400 s harness limit and `apm2.rom`
(scenario 2). Both bare controls logged `APMROM: event A` (user suspend
request, `0Ah`), state 4, state 2, resume event 3 and `APMROM: done`.
The OSR2 and retail jobs took 406 s and 403 s respectively in the queue.
Suspend and resume completed in the follow-up rig. The cause of the
original event-`02h` result remains open in
[issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md).

On each hosted run, `CONFIG_APM 1` (`TEST_SUSPEND`) queried both stacks
at S3, stack 2 at PCI slot 6 first, then stack 1 at slot 5.
`CONFIG_APM 5` (`TEST_SUSPEND_SUCCEEDED`) put both stacks into S3.
After BIOS state 2 and event 3, `CONFIG_APM 7` (`RESUME_SUSPEND`)
returned both stacks to S0. The callbacks came at pass 0, thread 0 and IRQL 0.
Both queue jobs exited 1 because a backspace byte in the harness
expressions for BIOS state 2 and event 3 caused false failures. All
10 checks passed when the corrected rig rechecked each raw log offline.

## 3.5-R - Windows 95 class stack APM standby and resume

### xHCI

`rdcuxhci.sys` starts under WINWDM on Windows 95. The earlier 3.2-R jobs
`rel1r-3.2r-osr2-xhci-live` and `rel1r-3.2r-rtm-xhci-live` read xHCI
keyboard start and input on both editions. See the
[3.2-R guest readings](release-1-guest-readings.md).

Standby with the real `rdcuxhci.sys` stack is READ in one QEMU run per
edition, on OSR2 and retail. The `read.py` case `xhci-apm` ran the
class rig as `run_clswdm.py w95 --controller xhci`, with case `hid-kbd`
and `WWUSB_APM` selecting the scenario 1 APM option ROM. QEMU presented
`qemu-xhci` at PCI `00:05.0` with a `usb-kbd` on port 1. The controller,
root hub and HID device all started. All class rig checks passed in
both `guest__result.json` files.

After `APMROM: event 9`, `CONFIG_APM 0` arrived at pass 0, thread 0
and IRQL 0. Each trace reports `APM query S1 00000000` for the device,
root hub and controller in that order. `CONFIG_APM 4` put the same
three nodes into S1. After BIOS state 1 and resume event B,
`CONFIG_APM 6` returned the controller, root hub and device to S0 in
that order. Each trace has three `system power S0 00000000` lines
after event B, six across both jobs. Neither trace shows a fatal
exception.

SHA-256 of `guest__run-debugcon.log`:

- OSR2: `35ebab750a00055066158818cdbbda432385d41ff61d2dad8b2efe372a40a5a6`.
- Retail: `07888cb140f11e5788d2fb8325ed9b77be9ed93941b9f32f6a08cc01ae6f1f2c`.

The first attempts, `wwusb5-osr2-cm-xhci-r1` and
`wwusb5-rtm-cm-xhci-r1`, used the cm95 rig's own xHCI case and
`rdcuxhci.sys` from version 0.1.1.0 (98/Me release), SHA-256
`f3c856b676dad5c5157e843b2d894409d72005e17fbb164f17bdcd6f811da785`.
The OSR2 `run-final.png` shows the Update Device Driver Wizard for the
QEMU USB Tablet. The OSR2 trace shows event 9, state 4 and `no state call`.
The tablet's missing driver key and the wizard may have interfered with
standby on OSR2. The retail queue log reports failed standby checks.
The retail trace and screenshot were not examined for the wizard.
The class rig's HID keyboard case replaced the tablet case.

### Additional EHCI readings

Both editions ran QEMU's ICH9 EHCI controller and three companion UHCI
controllers with `rdcuehci.sys`, their root hubs and a `usb-kbd` device
with `rdcuhdu.sys` and the `hidclass.sys` stand-in. The controller and
hub stacks and the HID device all started. The APM option ROM ran
scenario 1 and sent event 9. `CONFIG_APM 0` queried all nine nodes at S1,
device first, then root hubs and controllers. `CONFIG_APM 4` put all
nine nodes into S1 in the same order. BIOS state 1 and resume event B
followed. `CONFIG_APM 6` returned `00`. The nine S0 IRPs completed
with PCI functions first, then root hubs, then the device.

SHA-256 of `guest__run-debugcon.log`:

- OSR2: `437f7c42e24e2001728e5ee83b808d9aefd68ef7692c536ee7dd9b57aeea18e9`.
- Retail: `7a903c9f3b2de15158d00c8c0e384685a36430b7177fec476551a02972362597`.

### Remaining NOT READ

- Resume with live USB input after standby (no key sent after resume).
- A real hardware APM BIOS. QEMU never suspends the machine, and the
  option ROM stands in for the BIOS.
- Suspend (state 2) with a real `rdcuxhci.sys` stack. The `xhci-apm`
  case ran standby only. The hosted normal suspend
  (`wwusb5-osr2-cm-suspend-r1`) ran with test stacks.

## Forced interrupt mode 4 under WDMHOST

The tested build of forced mode 4 with default strategy 0 refused to
start on hosted NT 3.x/4.0. The host and old kernels lacked
`IoReportResourceForDetection`, and `hcdMsgNtResolve` hid WDMHOST's
`IoReportResourceUsage` shim. msi4nt returned `MSGIRQ_STATUS_UNSUPPORTED`
before trying an IRQ. The NT 3.1 xHCI start returned
`STATUS_DEVICE_CONFIGURATION_ERROR` (`0xC0000182`). See
[the earlier mode 4 readings](wwusb4-usb-readings.md#rdcuxhcisys-in-mode-4-under-the-host).

The release 2 decision is recorded under
[question 671](#forced-mode-4-question-671).

## 4.9-R - Standalone helpers as first owner on NT

The rig wrote the service key into each NT 4.0 SP1 guest's offline hive
to load the real helper at system start. Both jobs stopped at boot with
`STOP c0000263 (Driver Entry Point Not Found)` in
`guest__07-timeout.png`. Each screen names its own driver and
`MmGetSystemRoutineAddress` in `ntoskrnl.exe`. The MSI4HLPR image
imports that routine and declares Native subsystem 5.00. The RDC
helper imports that routine and `ExSetTimerResolution` among others.

Both binaries target NT 5.0 and later, as documented by msi4nt
`src/helper/README.md` and the rdc-usb-windows INF. The stops were
observed on the tested NT 4.0 SP1 base only. On NT 3.50 and 3.51,
the missing export and the resulting load failure are expected, not read.
No export table for either kernel was inspected for this routine. The
listed guest jobs were cancelled while queued and are NOT READ. The
[4.9-R collision row](msi4nt-helper-device.md#owed-readings) used
`WKMSICM.SYS` and `WKMSICR.SYS` as first owners on NT 3.50, 3.51 and 4.0.
The NT 3.1 collision case was not offered by that rig.

## Forced mode 4 (question 671)

**Decided** (maintainers). Option A is to make forced mode 4 work on
hosted NT 3.x/4.0. The work is lane m4nt in rdc-usb-windows record 0231,
and in WinWDM record 0074 / questions 672-679 if needed.
