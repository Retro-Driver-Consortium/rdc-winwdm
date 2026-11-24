# 0006 - The WDM and NDIS levels WINWDM reports, and an override of them

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed; design only, no code. Agreed under the maintainers' blanket decision once an independent review agrees it (`AGENTS.md`, "How work is done"; roadmap question 11). Section 8's order is the maintainers' answer. The details of sections 3 to 6 are proposals, delegated; they are not the maintainers' picks.

## 1. What was asked and answered

The maintainers asked: "For WINWDM, should users get a choice between WDM and NDIS versions that is reported to help in troubleshooting?" They were recommended a hidden troubleshooting override, and answered: "Put in design work."

They asked further: "Why NT 3.1-4 reports WDM 1.1 but Windows 95 reports 1.0? Can't just all report 1.10?" (section 7), and "What if supply all the functions required of 1.10 on Win 95?" (section 8). On that two ways were put to them:

- "1. Make winwdm behave like NT all the way up, so those assumptions hold. Then even unchanged Windows 2000 drivers could work, within what you host above them."
- "2. Supply the functions, and have drivers ask the platform separately. Works for our drivers soon. For others, the per-driver override decides."

The recommendation was "2 first, and 1 grown kind by kind". They answered (maintainers: "ok 2 first have this documented and revisited later."). So way 2 is the order of work now; Windows 95 keeps answering 1.0 meanwhile; way 1, with the system-wide answer, is documented in section 8 and is to be revisited later (roadmap question 53).

Decided before this record, and not changed by it:

- A host reports a level only once that level is implemented on it (maintainers: "1.20 (XP) target, 1.10 first (Recommended)"; `AGENTS.md`, "Purpose").
- On NT 3.1 to 4.0 the host answers 1.10 (maintainers: "Report 1.10 (Recommended)"; record 0003, section 3.7).
- On Windows 95 the VMM backend answers 1.0 (maintainers: "keep IoIsWdmVersionAvailable answering 1.0"; record 0004, sections 2 and 3.3).

## 2. What was read

- **This tree** at `eb58d91`: `WhWdmVersionAvailable` (`src/host/htree.c`), called by `src/host/hkernel.c`, 388; `ioIsWdmVersionAvailable` (`src/kernel/vxd_hio.c`, 848). Neither has an override. The setting of the kit's own images (`src/include/wdm_target.h`, targets 1.00 to 6.0, `README.md`) is another thing: it is what `WINWDM.SYS` and the `W1xx` images say of themselves, and does not reach a hosted driver (record 0003, section 3.7). The imported tree is WINWDM 1.1-pre and has no handling of its own beyond that.
- **WINUSB 1.4** (1.4-pre): no source file names `IoIsWdmVersionAvailable` or a WDM version; the name is only in two import libraries of its NT build (`src/nt/build/w2k/ntoskrnl.exp`, `src/nt/build/xp64/ntoskrnl.exp`). Nothing there to follow.
- **rdc-usb-windows** at `8d9c4ef`, `src/wdm`: its uses are in section 7.2. A driver asks the question many times while it runs, not once: `rdcu_hcd_ctl.c` alone holds 24 calls, some when the controller starts, some when a thread ends.
- **The Windows 2000 DDK's `wdm.h`** (record 0005, section 2): `IoIsWdmVersionAvailable(major, minor)` has no driver argument.

## 3. The override

**A troubleshooting setting, hidden:** not in setup, not in the programs; a value a support text names. It exists to answer "does this driver work when it takes its Windows 98 paths?" without a build.

1. **Automatic by default.** Without a value, or with one that is not understood (the log says which), a driver gets what the host reports.
2. **It can only lower.** The answer is the lower of the value and the host's level. A value above it is the host's level, logged as not raised: a level is reported only once implemented.
3. **Per driver, with a system-wide value behind it:** the driver's own value first, the system-wide one where it has none, then automatic.
4. **Read once, when the driver is loaded,** and kept for that load. A driver asks many times and keeps decisions between the calls (section 2), so an answer that changed under it would leave it on both paths; a change therefore needs the driver loaded again, in practice a restart.
5. **Told per image by its import.** The service has no driver argument, and the caller's return address is not the driver's where a driver calls through a library of its own. The loader links each image's `IoIsWdmVersionAvailable` import to one of a few fixed routines, one for each level there is (1.0, 1.10, later 1.20), chosen at its load. No address is compared at run time. `MmGetSystemRoutineAddress("IoIsWdmVersionAvailable")` has no driver argument either and gives the system-wide answer; a driver that imports the name is the case this serves.
6. **Logged:** one line for a driver whose answer is not automatic, with the value, where it came from and what was answered.
7. **Shown:** `HOSTCTL` lists each loaded driver with its answer and why (automatic, its own value, the system-wide one). On the VMM backend the debug port's log and WINWDM's `\\.\WDMKIT` query, where `HOSTCTL` does not run.
8. **A boot-safe way to ignore it.** On NT 4.0 the system has no safe mode, and a hosted boot driver that fails on a lowered level could stop the system: the value is ignored in the start that follows one that did not finish. The host writes a mark before it loads the first driver that has an override, and takes it away once its drivers have been loaded and its devices started; a mark found at load means the last start did not get there, and the overrides are ignored for that start, which the log says. NT's Last Known Good is not enough alone: the value is in the host's own key, which a control set also keeps, but a change made by hand is in the set that was made good by the logon before it. On Windows 95 the VxD ignores the overrides in safe mode, where it is not loaded at all, and by the same mark.

## 4. What each system can be given

### 4.1 NT 3.1 to 4.0: 1.0, for one named driver only

A driver that is answered 1.0 takes it as Windows 98 and does what only Windows 98's `NTKERN.VXD` allows (record 0003, section 3.7). Verified in rdc-usb-windows' `src/wdm`:

| Use | What 1.0 selects on NT |
|---|---|
| `rdcu_hcd_ctl.c`, 4407 (the controller thread's end); `rdcu_hcd_susp.c`, 619 and `rdcu_hcd_inj.c`, 3274 (a worker's and a reader's end) | `HcdThreadEnd9x`, x86 code that ends the thread through Windows 98's kernel; not a service of NT's. A thread's end is reached at every stop of the device |
| `rdcu_hcd_acpi.c`, 236 | the firmware's ACPI tables read by the driver itself, which it leaves to the system on NT |
| `rdcu_hcd_ctl.c`, 3498 | the device's place on the bus by other means than `DevicePropertyAddress` |
| `rdcu_hcd_ctl.c`, 789 and `ehci/rdcu_ehci_pnp.c`, 1915 | Windows 98's cancelled status for a URB, which an NT class driver does not read as one |
| `rdcu_hcd_ctl.c`, 3341 | the hold of an interrupt line as found on Windows 98 |
| `rdcu_hcd_pool.c`, 48; `cm/rdcu_cm_pool.c`, 60 | no look at `SharedUserData`, and pool as Windows 98 has it: harmless here |
| `cm/rdcu_cm_entry.c`, 314, 509 and 525; `hlpr/rdcu_hlpr_entry.c`, 254 | the connection manager's host interface role alone, with no unload; the helper does not start |

So for these drivers 1.0 on NT fails at the first stop of a device, by design of their own. It is offered for another driver: one that has a fault on its NT path and a Windows 98 path that stays within documented services. Therefore on NT 3.1 to 4.0 the value 1.0 is taken **from a driver's own entry only**; a system-wide 1.0 is not honoured there and is logged. The support text says what 1.0 selects.

Once 1.20 is reported on these systems (roadmap task 1.5), 1.10 for a driver or the system becomes the ordinary use: a driver is then kept on its Windows 2000 paths.

### 4.2 Windows 95, and Windows 3.x through the VMM backend

The level answered is 1.0 and nothing is below it: the override has no effect until 1.10 is reported (section 8). From then on 1.0 is the fallback for a driver that takes 1.10 for NT, per driver and system-wide alike: 1.0 is what the system's own drivers of the Windows 98 kind expect.

## 5. The other places a driver learns the level or the system

| What | What it says here | Does the override change it? |
|---|---|---|
| `IoIsWdmVersionAvailable` | the level | yes |
| `PsGetVersion` | the system: 3.10 to 4.0 by the host, 4.0's own; no VMM service (not in `wdm.lib` of 1.10) | no: it is the system's version, not the level, and a driver that reads it is asking about the system |
| `RtlGetVersion` | exported by no system of the scope, and above 1.10 in the kits | no; not supplied while the level is 1.10 |
| `SharedUserData->NtMajorVersion` | the kernel's own page on NT; not there on the VMM backend (a read faults) | cannot: the page is the kernel's (record 0003, section 3.7) |
| A name's presence, by import or `MmGetSystemRoutineAddress` | what the host supplies | no: taking a name away would refuse the image. `KeEnterCriticalRegion` and the rest of 1.10's names stay for a driver told 1.0, as Windows 98 Second Edition's floor kit has names its level number does not say (record 0005, section 2) |
| `USBD_GetUSBDIVersion` | 0x300, USB 1.10, of Windows 2000, by the host's stand-in, matched to 1.10 (record 0003, section 3.7); Windows 98's 0x101 and 0x100 with 1.0 | **yes, with it**: the two say the same thing to a USB driver. The stand-in answers an image by its import as point 5 of section 3 does |
| `KeNumberProcessors`, the registry paths, device properties | the system | no |
| The DDK macro a driver was built with | fixed in the image | no |

Agreement is therefore asked of one other place, the USB driver interface's version. A driver that puts together the level and `PsGetVersion` sees 1.0 on version 4.0, a pair no real system gives; the support text says that a driver which reads both may not understand it.

## 6. NDIS

The NDIS host of record 0002 is not built, and nothing of this section is until it exists.

- **The host follows what a miniport registers.** A miniport says its NDIS version when it registers (`MajorNdisVersion` and `MinorNdisVersion` of its characteristics); the host gives it that interface, 5.0 or, once built, 5.1. There is no system-wide NDIS version to report to it, and none is invented: `NdisGetVersion` answers the highest the host implements, capped by the override.
- **5.0 for 5.1, once both exist:** the cap, per adapter and system-wide as section 3 has it. A miniport that registers 5.1 and is capped at 5.0 is refused its 5.1 registration with the documented status (`NDIS_STATUS_BAD_VERSION`); a miniport of that kind registers 5.0 in its turn, or does not load.
- **Off-switches of features, per adapter:** checksum offload, power management (wake included), large send offload. Each only takes away: the translator does not report the capability up, and refuses the OID that turns it on. These are what is at fault in practice, more often than the version. They are the documented offload keywords' business (`*IPChecksumOffload` and others are of later systems): here a switch is the host's own value, beside the adapter's parameters, never among them, where the miniport's installer owns the names.
- **With record 0002's host in mind:** one translator for each host NDIS version presents the adapter to the system's own NDIS; what NDIS 3.0 and 4.0 cannot express is hidden there already, so a switch for such a feature is not shown on that system.

## 7. Why NT says 1.10 and Windows 95 says 1.0

### 7.1 The two reasons

1. **Windows 95 does not have 1.10.** A level is reported only once implemented. The driver host resolves all 354 names of WDM 1.10's `wdm.lib` on NT 3.1 to 4.0; the VMM backend supplied 331 of them when the question was asked (record 0005, sections 3.6 and 5), and what the supplied names do there is not yet measured against 1.10's documentation.
2. **Drivers read (1, 0x10) as "an NT kernel".** It is the test the Windows 98 DDK's own time left them: Windows 98 and ME answer 1.0 and 1.05, Windows 2000 1.10, so a driver that runs on both asks for 1.10 to learn which kernel it is on. rdc-usb-windows' drivers do (below). It is why the maintainers decided "keep IoIsWdmVersionAvailable answering 1.0" for the VMM backend, and "Report 1.10" for NT.

So the same number is right on NT for the reason it is wrong on Windows 95: on NT the hosted driver is on an NT kernel.

### 7.2 What each use really asks (rdc-usb-windows `src/wdm`, `8d9c4ef`)

87 calls in `.c` and `.h` files, comments aside: 68 of `(1, 0x10)`, 14 of `(6, 0)`, 4 of `(1, 0x20)`, 1 of `(1, 0x30)`.

| What is asked | Where | On Windows 95 if 1.10 were answered |
|---|---|---|
| **Which kernel: how a thread ends** (Windows 98's end of a thread whose image may go) | `rdcu_hcd_ctl.c` 4407, `rdcu_hcd_inj.c` 3274 and 3383, `rdcu_hcd_susp.c` 619 and 4073, `cm/rdcu_cm_thr.c` 841, 857, 872 and 1218 | wrong path; what stage 2's threads need is stage 2's own rule, neither of the two |
| **Which kernel: the shared page** | `rdcu_hcd_pool.c` 48, `cm/rdcu_cm_pool.c` 60, `cm/rdcu_cm_entry.c` 539, `cm/rdcu_cm_reg.c`, `cm/rdcu_cm_filt.c` | a read of `SharedUserData`, where the VMM has no such page: a fault |
| **Which class stack is above** (the cancelled and unplugged statuses, the isochronous release, what a hub's driver expects) | `rdcu_hcd_ctl.c` 789, 801, 972 and 2218, `rdcu_hcd_io.c` 2415, `rdcu_hcd_pdo.c` 1968, 2244, 2415 and 3303, `rdcu_hcd_hubfdo.c` 484, `rdcu_hcd_susp.c` 702 and 4230, `ehci/rdcu_ehci_pnp.c` 1915, `ehci/usbdi.c` 2460 | statuses and timing of Windows 2000's class drivers given to Windows 98's, the ones that run above on Windows 95 |
| **Who owns firmware, interrupts and PCI** (ACPI tables and `_OSC`, interrupt routing, MSI, held lines, `DevicePropertyAddress`) | `rdcu_hcd_acpi.c` 236, `rdcu_hcd_ctl.c` 1703, 2416, 2538, 3341, 3498, 3579, 3975 and 4531, `rdcu_hcd_msg4.c` 53, `rdcu_hcd_msi86.c` 114, `msi4nt.h` 5784, `cm/rdcu_cm_rirqos.c` 589, `cm/rdcu_cm_oscos.c`, `cm/rdcu_cm_oscnt.c`, `cm/rdcu_cm_qryos.c` 149, `cm/rdcu_cm_statos.c` 92 | the driver leaves to an ACPI system and an NT HAL what Windows 95 has not got |
| **What memory is** (map registers, pool) | `rdcu_hcd_dma.c` 1363, `rdcu_hcd_tmr.c` 365 | a check of NT's HALs made of stage 2's adapter |
| **What roles and names the package has** (the connection manager's full role, its unload, device names, texts, the door) | `cm/rdcu_cm_entry.c` 314, 509 and 525, `cm/rdcu_cm_callwk.c` 188, `cm/rdcu_cm_ejectos.c` 1214 and 1239, `cm/rdcu_cm_net.c` 2134, `cm/rdcu_cm_nhi.c` 873 and 910, `cm/rdcu_cm_power.c` 791, `cm/rdcu_cm_reenum.c` 4815, `rdcu_hcd_door.c` 467 and 3749, `rdcu_hcd_stage.c` 537, `hlpr/rdcu_hlpr_entry.c` 254 | the NT package's roles on a system installed as 9x |
| **A fault injector's or test's choice of kernel** | `rdcu_hcd_inj.c` 2891, 2920 and 3331 | as above, in test builds |
| **The level itself** (2000 told from XP: `(1, 0x20)`; XP's successors `(1, 0x30)`; Vista and later `(6, 0)`) | the 19 others, among them `rdcu_hcd_pdo.c` 3750, `rdcu_hcd_urb.c` 2101, `rdcu_hcd_door.c` 472 | the same answer, FALSE, at 1.0 and at 1.10; four of them are the second half of an "is it Windows 2000" test that 1.10 would make true |

Not one use of `(1, 0x10)` asks whether a service of 1.10 is there. (Each group's lines were found by a search of the calls and each group read at some of them, not every line of all; the list is what its work starts from.)

### 7.3 The work now: way 2

1. **The names and the behaviour of 1.10** on the VMM backend (roadmap task 1.4; record 0005). What stays away is listed there by name.
2. **rdc-usb-windows' drivers tell the platform by something else:** a task for that repository, described here and not made here. One routine, asked once at `DriverEntry` and kept, answers which kernel the driver is on (Windows 98 or ME; NT; WINWDM's VMM backend); the calls of section 7.2's first seven rows ask it in place of `(1, 0x10)`, each looked at for what it wants on the third; the calls of the last row stay. What the routine can rest on:
   - the registry path `DriverEntry` is given: with no `\Registry` prefix on Windows 98 and on stage 2 (record 0004, section 3.8), with it on NT. A fact a driver has before its first allocation, and no import;
   - a name that only the VMM backend exports, asked for through `MmGetSystemRoutineAddress`, to tell stage 2 from Windows 98; the routine is itself a 1.10 name, which Windows 98 does not export, so that a driver for both cannot import it: a value stage 2 writes into the registry key it passes is the other way. Which, is that repository's design with this one's agreement;
   - not `PsGetVersion` (no import on Windows 98) and not `SharedUserData` (a fault on the VMM backend).
   Until it is released WINWDM answers those drivers 1.0.
3. **The override** (section 3), by which a third-party driver is given the answer it needs. It lowers today; the per-driver answer of 1.10 of section 8 is its one use upward, and belongs to the revisit.

On Windows 3.x no driver was ever told a level (none loads there yet, roadmap task 2.2); the binaries are the same, so the same order holds and the answer is 1.0 with Windows 95's.

## 8. Way 1, documented for the revisit

What follows is material for when the maintainers take it up again; it is not work now, and nothing of it is decided.

Supplying all 354 names ends one failure only: an image refused for a missing import. A driver that answers itself "NT" from the number goes on to assume what no import shows:

- **NT's class stack above it:** what Windows 2000's hub, storage, HID, audio and network class drivers send, expect completed, and with which statuses; on Windows 95 there is Windows 98's, or WINWDM's, or none.
- **NT's Configuration Manager and registry:** the `Enum` tree's shape, `Device Parameters`, device properties, hardware profiles, setup classes.
- **Completion and IRQL rules:** preemption of a thread at PASSIVE_LEVEL, APCs and critical regions, worker threads that run at once, paged code and data, several processors.
- **Structured exceptions:** a `__try` round a user buffer is how an NT driver refuses a bad one (record 0005, section 3.6).

Grown kind by kind, an answer of 1.10 could be given to one driver, where its kind is hosted end to end, so that every layer it meets is WINWDM's or written for it:

| Kind | What "end to end" needs on Windows 95 |
|---|---|
| Audio (PortCls, KS) | `PORTCLS.SYS` and `KS.SYS` hosted over the VMM backend, and a WinMM bridge (both missing, `src/kernel/vxd_loader.c`) |
| Network | the NDIS host of record 0002 beside Windows 95's NDIS, and the 1.10 services an NDIS 5 miniport's WDM edge uses |
| USB storage | a class driver above the stack and a way to Windows 95's file systems (IOS), which no WDM driver on NT has to bring |
| HID | the HID class and its clients' way to Windows 95's input (VMOUSE, VKD) |

The system-wide answer would come last.

**What "a level is reported only once implemented" means** has two readings, and the revisit needs to say which:

- **Names:** every name a driver of that level can import is supplied. A tool tests it (record 0005, section 2), and a driver that asks in order to import is answered truly.
- **Behaviour:** the names do what that level's documentation says of them on this system, the documented refusals included, and what does not is listed. Under it a driver that takes the number for a kernel is not misled more than it must be.

The decisions so far fit both: NT reports 1.10 with all the names and a Plug and Play manager behind them, with record 0005's list of what is left.

## 9. Names and wording, drafts for the maintainers

None is in any file yet.

| What | Draft |
|---|---|
| NT, one driver | `WdmLevel` (REG_DWORD, the version as `wdm.h` writes it: 0x100, 0x110, 0x120) in `...\Services\WDMHOST\Drivers\<name>`, beside `PortQuirks` |
| NT, system-wide | `WdmLevel` in `...\Services\WDMHOST` |
| Windows 95, one driver | `WdmLevel` in the devnode's software key, beside `NTMPDriver` |
| Windows 95, system-wide | `WdmLevel` in `HKLM\System\CurrentControlSet\Services\WinWdm` |
| Windows 3.x | `SYSTEM.INI`, section `[WinWdm]`: `WdmLevel=100`, and `WdmLevel.<driver>=100` for one driver |
| Ignore them | `IgnoreLevels` (REG_DWORD 1; `IgnoreLevels=1`) in the system-wide place; the mark of section 3, point 8, `LevelsPending` |
| NDIS, later | `NdisLevel`, `NoChecksumOffload`, `NoPowerManagement`, `NoLargeSend`, in the host's entry of the adapter |
| `HOSTCTL level` | `rdcuxhci   1.10 (automatic)` / `xyz   1.0 (its own setting; the host reports 1.10)` / `Level settings were ignored: the last start did not finish.` |
| `HOSTCTL level NAME 1.0`, `HOSTCTL level NAME auto` | `xyz will be told WDM 1.0 from its next start.` / `1.20 is above what this host reports (1.10); nothing was changed.` |

## 10. How it will be tested

- **Host tests:** the choice (a driver's value, the system's, none, not understood, above the level, a system-wide 1.0 on NT) as a pure routine; the mark's states.
- **Guests, on QEMU:** a test driver that prints `IoIsWdmVersionAvailable` for (1,0), (1,0x10), (1,0x20) from `DriverEntry`, from a later request and through `MmGetSystemRoutineAddress`, and `USBD_GetUSBDIVersion`; two such images with different values in one system; a change while loaded (no effect) and after a restart; a driver that stops the system on 1.0, for the mark. NT 3.1, 3.5, 3.51 and 4.0; Windows 95 once 1.10 is reported there.

## 11. Questions

Each is also a numbered question of `docs/roadmap.md`. 50 to 52 taken as recommended, delegated; 53 the maintainers'.

- **50:** per driver by its import (recommended), or by the caller's return address.
- **51:** a system-wide 1.0 on NT 3.1 to 4.0: not honoured (recommended), or honoured.
- **52:** the override and `USBD_GetUSBDIVersion`: together (recommended), or apart.
- **53:** 1.10 on Windows 95: way 2 first, way 1 documented and revisited later (maintainers).
