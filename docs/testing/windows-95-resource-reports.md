# Windows 95 resource reports, exact: host tests and emulator readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0064 (`IoReportResourceUsage` and `IoReportResourceForDetection` on Windows 95, exact). Branch `wt/ww95ior`. The readings are single QEMU emulator readings.

## Host tests

| What | Result |
|---|---|
| `vmm_res_test` (`src/qa/vmm_res_test.c`, GCC, WSL) with `src/kernel/vxd_res.h`, `vxd_res.c` and `vxd_pnp.c`'s `WkPnpDevnodeHostedBy` over a model CONFIGMG tree | passes: each resource type alone and mixed, shared, exclusive and driver-exclusive pairs, the same driver's claims, replace, release (null list, size 0, no resources), a failed replace keeping the earlier claim, override, detection and its release, system conflicts from the model tree, the hosted node excluded, the walk bounds, malformed lists, a null conflict pointer, a null driver, an allocation failure, release at unload |
| `qa/vmm_res_alter.py`: 31 altered copies of `vxd_res.h`, `vxd_res.c` and the resource conversion, one line each | every one fails the test (the test is compiled against the altered header) |
| The whole host check (`make` host suites, `scripts/check-text.py`, `scripts/check-lists.py`) | `HOSTCHECK-END pass`, both checks OK |
| `resreport_check.py selftest` | 44 calls, 0 wrong: every call's status and flag altered, and its line removed, each caught |

## Builds

MSVC 6.0 with the Windows 2000 DDK, NASM and JWlink, group `vmm` of `src/installer/build_msvc.py`: `WINWDM.386` and `kitload/WINWDM.386` link, no warning, `scripts/check-imports.py` passes both (81 imports, no list changed beyond what `vxd.lnk` and the build lists name). The test drivers `WKRRA.SYS` to `WKRRD.SYS` (`src/qa/resreport_drv.c`) build in the `tests` group's form.

## Emulator readings

QEMU 11.1.0, machine `pc`, 64 MB, `-icount shift=2`, each reading a qcow2 overlay over a base that was not written, the boot floppy of the Windows 95 rig copying the files and importing the registry file that starts `WINWDM.386` as a static VxD, `LOADTEST.EXE` loading each image through `kitload/WINWDM.386` from a batch file the Run key starts, the lines read from the debug console (`C:\RRES.TXT`, written by `ZwCreateFile` from `DriverEntry`, was not created on Windows 95; the lines are the DbgPrint copies).

| Base | SHA-256 |
|---|---|
| Windows 95 OSR2 (`dos-win95-osr2.img`; the local copy `win95/base/osr2/disk.img`) | `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50` |
| Windows 95 OSR2.1 (`win95-osr21.img`, the second machine only) | `1a02c09d715da9a1c50a9f087caebe3f44e27c13bdb156f59547c2cd47a50ebe` |
| Windows 95 retail 4.00.950 (`win95-rtm-first.img`; local `win95/base/first/disk.img`) | `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` |

### A conflict is reported

`WKRRD.SYS` (a survey that claims nothing), `WKRRA.SYS`, `WKRRB.SYS` and `WKRRC.SYS` are loaded in that order and stay resident; their 44 calls (`resreport_drv.c`; `resreport_check.py` holds the expected answer of each, from record 0064 section 2) gave **44 of 44 as expected on OSR2, on OSR2.1 and on retail** ([OSR2](windows-95-resource-reports/rr-osr2.txt), [OSR2.1](windows-95-resource-reports/rr-osr21.txt), [retail](windows-95-resource-reports/rr-retail.txt)). A conflict is reported with `STATUS_CONFLICTING_ADDRESSES` and `*ConflictDetected` TRUE, nothing claimed (another driver's exclusive range, a range inside it, a driver-exclusive range, an exclusive claim on a shared one, the interrupt, the memory and the DMA channel another driver's device list holds, and the system's own keyboard ports, interrupt controller ports, keyboard interrupt, floppy DMA channel and video memory, which CONFIGMG's allocated configurations give); an override claims and reports TRUE; a shared claim on a shared one, a range just past another's, a release, and a driver's detection followed by its own usage report succeed; a failed replace keeps the earlier claim; a detection claim blocks another driver's usage report and detection.

The survey shows the machines' own use: OSR2 and OSR2.1 hold interrupts 0, 1, 2, 6, 8 and 10 to 15 and DMA channels 2 and 4; retail holds interrupt 9 as well and leaves 10 and 11. The claims use interrupt 9 on OSR2 and OSR2.1, and the retail reading used images built with `-DWK_RR_IRQ=10` (`WKRRA.SYS` `6d237baa...` and `WKRRB.SYS` `220091c1...`), because the first retail reading's mixed list was refused by the system's interrupt 9: the refusal was the reading working, and the dependent answers after it (B03 and the rest) then differed; the survey's lines are the evidence.

The same files before the change (`WINWDM.386` of dev, `kitload` build `4fbeb42b...`): every call answers success and no conflict, 20 of 44 as expected ([lines](windows-95-resource-reports/rr-osr2-before.txt)); on the changed image `WINWDM.386` `c5cca489...` (`kitload`: the image under `new`) 44 of 44.

### The drivers that import the calls still load

`LOADTEST.EXE <file> run` over `eqn.sys`, `parport.sys` and `rocket.sys` of Windows XP SP3 (`DRIVER.CAB` `eqn.sys` `65fc2808...`; `SP3.CAB` `parport.sys` `96d4595d...`, `rocket.sys` `abeec20c...`; the cabinets are in the XP SP3 volume-licence ISO of `xp-surface-audit.md`): the lines are identical before the change on OSR2 and after the change on OSR2, OSR2.1 and retail ([before](windows-95-resource-reports/load-osr2-before.txt), [after, OSR2](windows-95-resource-reports/load-osr2.txt), [OSR2.1](windows-95-resource-reports/load-osr21.txt), [retail](windows-95-resource-reports/load-retail.txt)): `eqn.sys` 69 imports, none missing, `DriverEntry` 0 with one device; `rocket.sys` 75 imports, none missing, `DriverEntry` 0; `parport.sys` 103 imports with three missing (`WMILIB.SYS!WmiSystemControl`, `WMILIB.SYS!WmiCompleteRequest`, `fs!structured exceptions`), run past them, `DriverEntry` 0. None of the three missing names is a resource report; they are the same before and after. None of the three drivers reported resources in `DriverEntry` on this guest (no hardware to find), so these readings show the bindings and the entry, not a report made by the shipped drivers.

### The RDC USB controller driver still starts

The Windows 95 rig's stage 2 reading (`ww95rig.py stage2` of the final-round rigs: `rdcuxhci.sys` `6a803fe5...` on qemu-xhci with a usb-tablet): all ten checks pass with `WINWDM.386` before the change and after it, on OSR2 and on retail: `WINWDM.386` loaded, the controller given to the kit, `rdcuxhci.sys` mapped with no import missing, `DriverEntry` 0, the controller, its root hub and the tablet's devnode started or made, the interrupt claimed. Neither `rdcuxhci.sys` nor `rdcuehci.sys` imports `IoReportResourceUsage` or `IoReportResourceForDetection` (a search of both files). A reading of `rdcuehci.sys` itself on Windows 95 was not taken here.

## Not read

- A Windows XP reading of the same four images, which would settle the points record 0064 section 6 names (the status of a refused report, a failed replace, the detection rules). The statuses in `resreport_check.py` are record 0064's reading of the NT DDK, not an XP reading.
- A real machine with legacy ISA devices that hold resources in no devnode.
- Windows 3.x (record 0064 question 598): the guest that has no CONFIGMG; host tests cover the empty system set.
- The shipped drivers reporting resources with hardware present.

## Review

One independent check of the diff by DeepSeek Flash, in parts. Findings acted on: the altered-copy test compiled against the original header, not the altered one (fixed: the altered header's folder first on the include path; the 31 altered copies still fail). Findings recorded in record 0064: the same driver's claims never conflict with each other, detection claims belong to the driver, and a walk cut short by its bound sees what it saw. Findings from parts that did not hold the code (it could not see `vxd_res.h`) were not acted on.
