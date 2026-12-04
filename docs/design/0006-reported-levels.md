# 0006 - The WDM and NDIS levels WINWDM reports, and an override of them

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it was merged into `dev`, design only, the independent review held before the merge agreeing: it came, with every change it had until then, by the merge `418d248`, whose message says "an independent review found no remaining defect". A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"); section 12, its code on the driver host, is such a change, agreed so, an independent review agreeing with it, and read on NT 3.1 to 4.0 (`docs/testing/wdm-110-notify.md`, sections 8 to 12). Section 13, the maximum reported level, is agreed under the maintainers' decision on proposed design records (roadmap question 11), on the documented ceiling the maintainers decided at the head of that section and the independent review's agreement. Section 8 is the maintainers' answer, and so is the decision at the head of section 13. The details of sections 3 to 6 are proposals, delegated; they are not the maintainers' picks. The Windows 95 NDIS boot-cap amendment in sections 13.3 and 13.4 is confirmed by the maintainers (maintainers: "Confirm").

## 1. What was asked and answered

The maintainers asked: "For WINWDM, should users get a choice between WDM and NDIS versions that is reported to help in troubleshooting?" They were recommended a hidden troubleshooting override, and answered: "Put in design work."

They asked further: "Why NT 3.1-4 reports WDM 1.1 but Windows 95 reports 1.0? Can't just all report 1.10?" (section 7), and "What if supply all the functions required of 1.10 on Win 95?" (section 8). On that two ways were put to them:

- "1. Make winwdm behave like NT all the way up, so those assumptions hold. Then even unchanged Windows 2000 drivers could work, within what you host above them."
- "2. Supply the functions, and have drivers ask the platform separately. Works for our drivers soon. For others, the per-driver override decides."

The recommendation was "2 first, and 1 grown kind by kind". They answered first (maintainers: "ok 2 first have this documented and revisited later."), and then, in place of the revisit (maintainers: "I think Windows 95 should still report WDM 1.0 because there are other drivers that we do not control. For our own class drivers, we can control those."). So Windows 95 answers 1.0; 1.10's services stay supplied by name; no driver is raised to 1.10 there (section 8; roadmap question 53).

They asked as well: "Can we fix the arrived drivers to not tell 9x and NT apart by the 1.10 vs 1.0 method?" (section 7.3).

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

**A troubleshooting setting, hidden** (section 13 adds a documented ceiling over it): not in setup, not in the programs; a value a support text names. It exists to answer "does this driver work when it takes its Windows 98 paths?" without a build.

1. **Automatic by default.** Without a value, or with one that is not understood (the log says which), a driver gets what the host reports.
2. **It can only lower.** The answer is the lower of the value and the host's level. A value above it is the host's level, logged as not raised: a level is reported only once implemented.
3. **Per driver, with a system-wide value behind it:** the driver's own value first, the system-wide one where it has none, then automatic.
4. **Read once, when the driver is loaded,** and kept for that load. A driver asks many times and keeps decisions between the calls (section 2), so an answer that changed under it would leave it on both paths; a change therefore needs the driver loaded again, in practice a restart.
5. **Told per image by its import.** The service has no driver argument. The loader links each image's `IoIsWdmVersionAvailable` import to one of a few fixed routines, one for each level (1.00, 1.05, 1.10 and 1.20), chosen at its load. No address is compared at run time. `MmGetSystemRoutineAddress("IoIsWdmVersionAvailable")` gives the system-wide answer.

   **A library** (a hosted image that other hosted images import from) is one image, loaded and bound once, and what it makes of the answer it keeps for everyone that uses it. So it inherits from none of its users, whichever was loaded first: its answer is its own entry's, else the system-wide one, else automatic, and two users with different values are no conflict, since neither reaches it. The limit is stated: a driver that asks through a library gets the library's answer, and an entry for the library is for all its users. The log says so when a driver with an entry imports from a hosted library, and names the library; `HOSTCTL` shows a library's users. The host's own stand-ins (`PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` in the host) ask no level and have no entry. Inheriting from a sole user, or from the first, was looked at and left: the second user, or the order of loading, would change the first one's answer.
6. **Logged:** one line for a driver whose answer is not automatic, with the value, where it came from and what was answered.
7. **Shown:** `HOSTCTL` lists each loaded driver with its answer and why (automatic, its own value, the system-wide one).
8. **A boot-safe way to ignore it.** On NT 4.0 the system has no safe mode, and a hosted boot driver that fails on a lowered level could stop the system: the value is ignored in the start that follows one that did not finish. The host writes a mark before it loads the first driver that has an override, and takes it away once its drivers have been loaded and its devices started; a mark found at load means the last start did not get there, and the overrides are ignored for that start, which the log says. NT's Last Known Good is not enough alone: the value is in the host's own key, which a control set also keeps, but a change made by hand is in the set that was made good by the logon before it. On Windows 95 there is nothing to ignore (section 4.2).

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

The level answered is 1.0 and nothing is below it: the override has nothing to do there, and it does not raise (section 8).

## 5. The other places a driver learns the level or the system

| What | What it says here | Does the override change it? |
|---|---|---|
| `IoIsWdmVersionAvailable` | the level | yes |
| `PsGetVersion` | the system: 3.10 to 4.0 by the host, 4.0's own; no VMM service (not in `wdm.lib` of 1.10) | no: it is the system's version, not the level, and a driver that reads it is asking about the system |
| `RtlGetVersion` | exported by no system of the scope, and above 1.10 in the kits | no; not supplied while the level is 1.10 |
| `SharedUserData->NtMajorVersion` | the kernel's own page on NT; not there on the VMM backend (a read faults) | cannot: the page is the kernel's (record 0003, section 3.7) |
| A name's presence, by import or `MmGetSystemRoutineAddress` | what the host supplies | no: taking a name away would refuse the image. `KeEnterCriticalRegion` and the rest of 1.10's names stay for a driver told 1.0, as Windows 98 Second Edition's floor kit has names its level number does not say (record 0005, section 2) |
| `USBD_GetUSBDIVersion` | the version of the USB driver interface that is supplied: 0x300 by the host's stand-in, which is Windows 2000's interface (record 0003, section 3.7) | no: it is another interface's version. It follows no level: the kits' headers have `USBDI_VERSION` 0x300 (Windows 2000 DDK, `usbdi.h`, SHA-256 `9bae54984cb0a16e61f5310fb943cb899729f948ca0ed680ee12aff655e4736f`) and 0x101 (Windows 98 Second Edition DDK, `INC_WIN98_USBDI.H`, `fb1236c07a15676123b0969378f55f85c1bc4b254b950de6c77a33ded1cb9f33`), the constant a driver is built with. What the systems' own `USBD.SYS` answer at run time is not read: no list of it is held here and no system was asked, so nothing here rests on it, and a setting that would reads it first. The headers alone do not tie an interface version to a WDM level |
| `KeNumberProcessors`, the registry paths, device properties | the system | no |
| The DDK macro a driver was built with | fixed in the image | no |

So the override reaches the one service, and no other place is made to agree with it. The USB interface's version follows what USB interface is supplied and changes when that does; the imported stand-in's 0x101 outside the host (`src/kernel/usbd_legacy.c`) is that image's own and not looked at here. A driver that puts together the level and `PsGetVersion` sees 1.0 on version 4.0, a pair no real system gives; the support text says that a driver which reads both may not understand it.

## 6. NDIS

The NDIS host of record 0002 is built (record 0030); of this section only the system-wide cap is, as `NdisMaxLevel` (section 13), and a per-driver NDIS setting is not.

- **The host follows what a miniport registers.** A miniport says its NDIS version when it registers (`MajorNdisVersion` and `MinorNdisVersion` of its characteristics); the host gives it that interface, 5.0 or, once built, 5.1. There is no system-wide NDIS version to report to it, and none is invented: `NdisGetVersion` answers the highest the host implements, capped by the override.
- **5.0 for 5.1, once both exist:** the cap is per driver, with a system-wide one behind it, as section 3 has it. A miniport registers its version once, for the driver (`NdisMRegisterMiniport` in `DriverEntry`, before any adapter is known), so no adapter's setting can choose it: two adapters of one driver have one version. A miniport that registers 5.1 and is capped at 5.0 is refused that registration with the documented status (`NDIS_STATUS_BAD_VERSION`); it registers 5.0 in its turn, or does not load, on every adapter of its own.
- **Off-switches of features, which are per adapter:** checksum offload, power management (wake included), large send offload. Each only takes away: the translator does not report the capability up, and refuses the OID that turns it on. These are what is at fault in practice, more often than the version. They are the documented offload keywords' business (`*IPChecksumOffload` and others are of later systems): here a switch is the host's own value, beside the adapter's parameters, never among them, where the miniport's installer owns the names.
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

### 7.3 The work now

1. **The names and the behaviour of 1.10** on the VMM backend (roadmap task 1.4; record 0005). What stays away is listed there by name.
2. **The arrived drivers tell 9x from NT by something other than the level:** the maintainers' request of section 1, work of the class and Windows repositories (their `wt/platfact` branches), not made here. It changes the analysis of section 7.2: once it is in, the calls of that section's first seven rows ask a platform fact and not `(1, 0x10)`, so the level those drivers are told no longer chooses their paths on either kind of system. What a platform fact can rest on, as seen from here:
   - the registry path `DriverEntry` is given: with no `\Registry` prefix on Windows 98 and on stage 2 (record 0004, section 3.8), with it on NT. A driver has it before its first allocation, without an import;
   - to tell stage 2 from Windows 98, a value stage 2 writes into the registry key it passes. A name that only the VMM backend exports would need `MmGetSystemRoutineAddress`, a 1.10 name, which Windows 98 does not export, so that a driver for both cannot import it;
   - not `PsGetVersion` (no import on Windows 98) and not `SharedUserData` (a fault on the VMM backend).
   Until a driver is so changed, 1.0 on Windows 95 and 1.10 on NT is what gives it the right paths; afterwards the same answers do it no harm.
3. **The override** (section 3), lower-only.

On Windows 3.x no driver was ever told a level (none loads there yet, roadmap task 2.2); the binaries are the same, so the answer is 1.0 with Windows 95's.

## 8. Windows 95 answers 1.0

**Decided** (maintainers: "I think Windows 95 should still report WDM 1.0 because there are other drivers that we do not control. For our own class drivers, we can control those."). Windows 95 answers 1.0 by default and to every driver: the override only lowers, so nothing raises one to 1.10 there. 1.10's services stay supplied by name, for a driver that imports them. Way 1 of section 1 is not taken up; what was found on it is the reason of the answer:

Supplying all 354 names ends one failure only, an image refused for a missing import. A driver that answers itself "NT" from the number, and nobody here can change, goes on to assume what no import shows:

- **NT's class stack above it:** what Windows 2000's hub, storage, HID, audio and network class drivers send, expect completed, and with which statuses; on Windows 95 there is Windows 98's, or WINWDM's, or none.
- **NT's Configuration Manager and registry:** the `Enum` tree's shape, `Device Parameters`, device properties, hardware profiles, setup classes.
- **Completion and IRQL rules:** preemption of a thread at PASSIVE_LEVEL, APCs and critical regions, worker threads that run at once, paged code and data, several processors.
- **Structured exceptions:** a `__try` round a user buffer is how an NT driver refuses a bad one (record 0005, section 3.6).

**The same reasoning on NT 3.1 to 4.0,** where 1.10 is answered: a driver nobody here controls reads (1, 0x10) as "an NT kernel", and is on one. Its assumptions of the second and third kind hold but for the parts Windows 2000 added, which record 0003's host gives or lists as not given. Nothing was found there that conflicts with the answer, so no question is raised and nothing changes.

## 9. Names and wording

The driver host implements the WDM names and wording below (section 12). Wording approval is recorded in roadmap question 566. The NDIS settings remain proposed.

| What | Wording |
|---|---|
| NT, one driver | `WdmLevel` (REG_DWORD, the version as `wdm.h` writes it: 0x100, 0x105, 0x110, 0x120) in `...\Services\WDMHOST\Drivers\<name>`, beside `PortQuirks` |
| NT, system-wide | `WdmLevel` in `...\Services\WDMHOST` |
| Windows 95, Windows 3.x | none: nothing is below the 1.0 they answer |
| Ignore them | `IgnoreLevels` (REG_DWORD 1) in the system-wide place; the mark of section 3, point 8, `LevelsPending` |
| NDIS, later | `NdisLevel` in the driver's entry and the system-wide place (the system-wide one is built as `NdisMaxLevel`, section 13; the per-driver one is not); `NoChecksumOffload`, `NoPowerManagement`, `NoLargeSend` in the host's entry of the adapter |
| `HOSTCTL level` | `rdcuxhci   1.10 (automatic)` / `xyz   1.0 (its own setting; the host reports 1.10)` / `Level settings were ignored: the last start did not finish.` |
| `HOSTCTL level NAME 1.0`, `HOSTCTL level NAME auto` | `xyz will be told WDM 1.0 from its next start.` / `1.20 is above what this host reports (1.10); nothing was changed.` |

## 10. How it will be tested

- **Host tests:** the choice (a driver's value, the system's, none, not understood, above the level, a system-wide 1.0 on NT) as a pure routine; the mark's states; a library's answer with users of different values, in both orders of loading, with and without an entry of its own.
- **Guests, on QEMU:** a test driver that prints `IoIsWdmVersionAvailable` for (1,0), (1,0x10), (1,0x20) from `DriverEntry`, from a later request and through `MmGetSystemRoutineAddress`, and `USBD_GetUSBDIVersion`; two such images with different values in one system; the same two importing from one hosted library that asks for them (each is told its own value directly and the library's through it, in both orders of loading; with an entry for the library, both are told that through it); `USBD_GetUSBDIVersion` the same with and without a value; a change while loaded (no effect) and after a restart; a driver that stops the system on 1.0, for the mark. NT 3.1, 3.5, 3.51 and 4.0; on Windows 95 that a value changes nothing.

## 11. Questions

Each is also a numbered question of `docs/roadmap.md`. 50 to 52 delegated; 53 the maintainers'.

- **50:** per image by its import (taken), or by the caller's return address; a library has its own answer and inherits none; an independent review agreed.
- **51:** a system-wide 1.0 on NT 3.1 to 4.0: not honoured (recommended), or honoured.
- **52:** the override and `USBD_GetUSBDIVersion`: apart (taken, after an independent review, which agreed it), or together.
- **53:** Windows 95 answers 1.0 (maintainers).

## 12. What is built

The override of sections 3 and 4.1 on the driver host, with the names and wording of section 9; nothing on the VMM backend, where there is nothing below 1.0 to give (section 4.2), and nothing of NDIS (section 6).

- **The choice** (`WhLevelChoose`, `src/host/htree.c`): a pure routine, host-tested in `htree_test`. A value is a level when it is 0x100, 0x105, 0x110 or 0x120; any other is not understood and taken as none. The image's own value first, then the system-wide one, then automatic; a value above the host's level gives the host's level and a note; a system-wide 1.0 is not honoured (question 51); with the values ignored every image is automatic, and noted where a value was there.
- **The binding** (`src/host/hload.c`, `hkernel.c`): the level is chosen from the driver's entry under `Drivers` before its image is mapped, kept in the image's module, and the image's `IoIsWdmVersionAvailable` import bound to one of four fixed routines, one per level. A library loaded for an image is chosen from its own entry, named by its file name without the extension, or the system-wide value; the importing image's choice is put back after it. The name in the host's tables, which `MmGetSystemRoutineAddress` gives, answers the system-wide level.
- **The log:** one line for an image whose answer is not automatic or that has a note; a line when an image with a level of its own imports a hosted library; a line at the start when the values are ignored and why.
- **The mark:** `LevelsPending` is written, and the key flushed, before the first image whose level differs from the host's is mapped; it is taken away, and the key flushed, once every driver's entry has been read, the devices started and each driver's result written (`DriverEntry` of `src/host/hmain.c`); found at a start, the values are ignored for that start, and it is taken away at that start's end. If it cannot be written, or its key cannot be flushed, the image is told the host's level, the values are ignored for the rest of that start and the log says so, so that a start that stops is not repeated at the next (`WhLevelAfterMark`, `htree.c`, host-tested); a mark written whose flush failed is taken away at the start's end as well. `IgnoreLevels` set to 1 ignores them as well. The WINUSB bridge's USB devices, started after that point, are not covered by the mark.
- **`HOSTCTL level`** lists every hosted image with its level and why, and for a library the images that use it; `HOSTCTL level NAME 1.00|1.05|1.10|1.20|auto` writes or removes the driver's `WdmLevel` (1.0 is also accepted). HOSTCTL refuses a level above the host's configured WDM level. WDM 1.20 requires the approximate opt-in. HOSTCTL makes an entry for a library in `System32\Drivers` if it has none. A value it cannot write is reported as a failure. The users of a library are read from each hosted image's import descriptors when the list is made.
- **The test images** of section 10: `WKLVLA.SYS` and `WKLVLB.SYS`, from `src/qa/level_drv.c`, print the three answers of their own import, of the routine `MmGetSystemRoutineAddress` gives and of the library `WKLVLIB.SYS` (the same source), and `USBD_GetUSBDIVersion`'s version, from `DriverEntry` and two seconds later. Their readings are `docs/testing/wdm-110-notify.md`, sections 8 to 12; the mark found at a start and `IgnoreLevels` are not read there.

## 13. The maximum reported level: a documented setting and an installer choice

**Earlier decision** (maintainers): Setup gave no choice of ceilings. Question 565 supersedes that installer decision. A maximum still only lowers what the backend implements.

### 13.1 What there was

- **WDM:** section 3's override and section 12's code on the driver host: a driver's own `WdmLevel`, the system-wide `WdmLevel`, `IgnoreLevels` and the mark `LevelsPending`. It is a hidden setting for one driver or for every driver without its own; it exists for a support text to name. The maximum reported level is not a replacement for it: it is the ceiling over it (13.3). On the VMM backend there was nothing, since nothing is below the 1.0 it reports (section 4.2).
- **NDIS:** section 6 proposed per-driver and system-wide settings. The host implements one system-wide setting, NdisMaxLevel.

### 13.2 Where a level is reported, on each backend

Only these places answer a level; the setting is applied at each and at no other (section 5 lists the places that are the system's, not the level's):

| Backend | The level reported by default | Where it is answered |
|---|---|---|
| Driver host, NT 3.1 to 4.0 | WDM 1.10 | `IoIsWdmVersionAvailable`, in the host's table (`MmGetSystemRoutineAddress` and an image bound to no choice of its own get that answer) and in the fixed routine the loader binds to each image's import, one for each level (section 3, point 5; `src/host/hkernel.c`, `src/host/hload.c`) |
| `WINWDM.386`, Windows 95 and Windows 3.x | WDM 1.0 | `IoIsWdmVersionAvailable` (`src/kernel/vxd_hio.c`), one routine for every image (section 8) |
| `WKNDIS.SYS`, on NT and on the VMM backend | NDIS 5.1, the level implemented | `NdisGetVersion` (answers `WkVerCapNdisApi(`WkNdisReported()`)`, the major version in the high word of the UINT and the minor in the low, 0x00050001 for 5.1 and 0x00050000 for 5.0) and the version a miniport registers in `NdisMRegisterMiniport` (`src/ndis/wkndis.c`) |

The translators present each adapter to the system's own NDIS as that system's own version (3.0 or 4.0; record 0030, section 3.7); that version is the system's, not the level this host reports, and the setting does not change it. `USBD_GetUSBDIVersion` and `PsGetVersion` are other interfaces' versions and the setting does not change them (section 5, question 52).

### 13.3 The setting

| Setting | Where | Form |
|---|---|---|
| WDM, NT 3.1 to 4.0 | `WdmMaxLevel` in `...\Services\WDMHOST` | REG_DWORD: 0x100, 0x105, 0x110, 0x120 (as `wdm.h` writes the version, as `WdmLevel` does) |
| NDIS, NT 3.1 to 4.0 | `NdisMaxLevel` in `...\Services\WDMHOST` | REG_DWORD: 0x500, 0x501 |
| WDM and NDIS, Windows 95 and Windows 3.x | `WdmMaxLevel=` and `NdisMaxLevel=` in the `[WINWDM]` section of `SYSTEM.INI` | text: 1.00 (or 1.0), 1.05, 1.10, 1.20 and 5.0, 5.1; the registry's number (0x110) is taken as well |

- **Where the VMM backend reads settings.** Windows 3.x has no registry, so the platform reads the `Entry=` lines of `[WINWDM]` at `Device_Init` with `Get_Profile_String` into a registry in memory (record 0009, section 3.4); Windows 95 reads no `SYSTEM.INI` and uses the system's registry. The maximum reported level is a line of its own name, not an `Entry`, and is read on both platforms at `Device_Init`, the one time `Get_Profile_String` can be asked, by the platform's first step (`WkPlat31Start`, `src/kernel/vxd_plat31.c`): one more pair of calls of a service of VMM 3.0's table, which Windows 95's VMM also has. It was chosen over a registry value on Windows 95 because the maintainers named `SYSTEM.INI` for both (13.7, question 355).
- **How `WKNDIS.SYS` gets the NDIS value on each system.** It is a library of the WDM surface and is given, at `DllInitialize`, the registry path of its host: the driver host's service key on NT, `System\CurrentControlSet\Services\WinWdm` on the VMM backend (`src/kernel/vxd_loader.c`). It reads `NdisMaxLevel` there and `IgnoreLevels` beside it, with the Windows 95 handoff in section 13.4. On the VMM backend the platform puts the value from `SYSTEM.INI` there before the first driver is started (at the first devnode or `Init_Complete`: Windows 3.x's settings in memory, Windows 95's registry), and takes away a value that an earlier start left when `SYSTEM.INI` has none, so that `SYSTEM.INI` alone decides there.
- **Windows 95 registry context.** Retail returned `ERROR_LOCK_FAILED` on the hosted key open in a QEMU reading. The miniport had queried and registered its version before the file worker was made. Section 13.4 takes the snapshot on the native control path. Hosted registry calls can retry a lock failure on a running native worker. Other early hosted reads can still fail before that worker runs (record 0021, section 3.3).
- **The shared rule** is one small header, `src/include/wkvercap.h`, built into each image that needs it and host-tested once (`src/qa/vercap_test.c`): `WkVerCapIsLevel`, `WkVerCapParseText`, `WkVerCapApply` (the level to report for what is implemented and a setting, with a note: not understood, above, or lowered) and `WkVerCapFromText`, `WkVerCapName`, `WkVerCapAllows`. WDM accepts 1.00, 1.05, 1.10 and 1.20. NDIS accepts 5.0 and 5.1. In the hosted WKNDIS, both `WKN_NDIS_IMPLEMENTED` and `WKN_NDIS_ACCEPTED` are 0x501 (src/ndis/ndispure.h). The ceiling applies to `WkNdisReported()` and `WkNdisAccepted()` independently.

### 13.4 The rules

1. **Lowers only.** A value at or above what is implemented changes nothing. Above it, the value is a level but not an implemented one: ignored, with the log's line naming both. A value that is not a level of its kind (WDM 0x106, NDIS 0x400, a text that is not one of the forms, another type of registry value) is ignored, with the log's line. Nothing is below the lowest level of a kind: WDM 1.0 is the floor, and NDIS 5.0, since the host hosts NDIS 5 miniports; NDIS 4.0 and 3.0 are not values, and a setting that stopped every hosted miniport is not offered.
2. **On NT, WDM:** the setting lowers the level the host reports and is the ceiling of every choice of section 3: an image's own `WdmLevel` or the system-wide one above it is lowered to it (logged as above the maximum reported level, not as above the host's); one below it stands. Every image is told the lowered level unless a value of its own lowers it further, libraries included, and so is the system-wide answer. `HOSTCTL level` shows it. The choice is `WhLevelChooseCapped` (`src/host/htree.c`), a pure routine, host-tested.
3. **1.0 as the maximum, on NT.** Section 4.1's rule that a system-wide `WdmLevel` of 1.0 is not honoured stays for that setting: it is a value for one driver. The maximum reported level of 1.0 is honoured, since it is the user's explicit ceiling, with the log naming it, and `HOSTCTL level` says so. It puts every hosted driver on Windows 98's paths, and rdc-usb-windows' drivers fail at the first stop of a device on them (section 4.1); the user page says so (question 354).
4. **The mark.** A level the setting lowers differs from the host's, so it is covered by the mark of section 3, point 8: written and flushed before the first image that is told it, and with it unwritable the setting is ignored for that start, logged, the system-wide answer going back to the host's level with every image's; found at a start, the setting is ignored for that start with the other level settings, and `IgnoreLevels` ignores it too. The NDIS value is not under the mark: refusing a miniport's registration stops no start, and it is under `IgnoreLevels`, which is obtained beside it under rules 7 and 10.
5. **VMM backend, WDM:** Without the approximate opt-in the VMM backend implements 1.00. The 1.00 ceiling leaves it there, and 1.05, 1.10 and 1.20 are ignored and logged as above the implemented level. With `WdmApproximate` enabled, `WkPlat31WdmImplemented` supplies 1.20 as the implemented level. `WkIoSetReportedLevel` can then report 1.00, 1.05 or 1.10 under the corresponding ceiling, or 1.20 with a 1.20 ceiling.
6. **NDIS:** The hosted WKNDIS reports 5.1 through `NdisGetVersion` and accepts 5.1 characteristics by default. `NdisMaxLevel` of 5.0 lowers the answer to 5.0 and makes `NdisMRegisterMiniport` refuse 5.1 with `NDIS_STATUS_BAD_VERSION`. The miniport can register 5.0 in its turn for all its adapters. A ceiling of 5.1 leaves both answers at 5.1. The WKN51 compatibility layer over native NDIS 5.0 has its own reporting path (record 0044).
7. **Read once**, when the host starts (NT), at `DllInitialize` (`WKNDIS.SYS`, subject to rule 10) and at `Device_Init` (VMM), as section 3, point 4, has it: a change takes effect at the next start of the system.
8. **Logged:** one line for a value in force, with the level; one for a value ignored, with the reason. A value that is not a REG_DWORD of four bytes (NT, WKNDIS) is a value ignored, not read as absent or as a short number (`WhLevelValueOf`).
9. **HOSTCTL maxlevel** (NT): With no arguments it shows both values. Use `maxlevel wdm 1.00|1.05|1.10|1.20|auto` or `maxlevel ndis 5.0|5.1|auto` to write or remove them. HOSTCTL refuses a WDM ceiling above the host's configured level. WDM 1.20 requires the approximate opt-in. Both settings take effect at the next start.
10. **Windows 95 publication and capture.** The lane chose the native path recommended by option analysis. The maintainers confirmed it (maintainers: "Confirm"). On both editions, SYSTEM.INI is authoritative for the handoff. The native control path mirrors its parsed cap to the host key and checks the read-back before dispatching a boot devnode or the boot starts at `Init_Complete`. If SYSTEM.INI clears the cap, the path deletes any old value and accepts a missing key or value as clear. A publication failure or a missing, stale, malformed or unreadable read-back when a cap is expected is logged. The handoff retains the parsed cap (zero if cleared), including when the key cannot be opened, written or read. Only a four-byte DWORD of 1 read from `IgnoreLevels` after a verified publication suppresses the cap. A failed or malformed `IgnoreLevels` read is logged and leaves the cap in force. Publication and read I/O failures can be retried at the next native control entry that publishes caps.
11. **Windows 95 library handoff.** When `WKNDIS.SYS` exposes the private `WkNdisSetBootLevels` export, the VMM library loader passes the parsed cap and captured override through it just before calling `DllInitialize`. A cleared cap is handed off explicitly. `DllInitialize` consumes the handoff without a hosted registry read and keeps that choice for the load. A later publication or capture affects a later load only. A library or loader without the handoff uses the original registry path, which can fail early in boot. NT and Windows 3.x retain their registry and virtual settings reads respectively, and the VMM publication is retried at the same control points. Levels in the images use the compact form (0x500 or 0x501); `NdisGetVersion` returns `WkVerCapNdisApi` of it (major in the high word).

### 13.5 What is not changed

DESKTOP and NT3 save the same ceilings as the manual settings for installed legacy hosts. NT3 stages REG_DWORD values for HOSTCTL to apply when it creates WDMHOST. DESKTOP writes the NT values to the new host's service key, or writes dotted strings in SYSTEM.INI on Windows 95. Setup keeps existing manual entries and names the kept values in its installation details. A pre-existing NT 4.0 WDMHOST service retains its settings, and the NDIS component can install alongside it. Setup removes only entries it wrote. The native supplements use their existing opt-in and adoption mechanisms. Native defaults perform no component installation and write no ceilings.

`HOSTCTL level NAME 1.05` writes a per-image `WdmLevel` of 0x105. It uses the same level parser as `HOSTCTL maxlevel wdm` and `auto` removes the per-image setting.

NT3 Setup uses `GetVersion` to distinguish NT 4.0 from NT 3.x. On NT 4.0 it resolves `GetVersionExA` at run time and reads the service pack from `OSVERSIONINFOA.szCSDVersion`, the Win32 SDK version information string. SP3 and later select the NT4SP3 row. If the query is unavailable or fails, Setup uses the NT4 row. The detected row supplies the native caption, defaults and availability for both the page and the command line.

The installer policy is in `src/installer/levels.json`. After the required backend work and any readings required for Setup availability, change the applicable gate's state from `greyed` to `offered`, update its reason and run `python src/installer/gen_levels.py`. This regenerates the C and NSIS includes. `gen_levels.py --check` verifies consistency. The gates control Setup availability.

- **WDM98:** Offered, as an approximate level: First Edition reports 1.20 with it, Second Edition and Me add the functions and keep reporting 1.00 and 1.05 (question 503, stated on the Setup page). The question 502 names pass their guest readings on FE, SE and Me; the question 503 names stay split by design (record 0041, section 4.5). Setup selects WKW120 when offered.
- **NDIS98FE:** Setup offers the First Edition NDIS 5.0 supplement after the readings in section 28 of [ndis-host.md](../testing/ndis-host.md#28-ndis-51-names-on-windows-98-first-edition-wkn50fsys). Record 0044 section 3.3.2 names the imports that `WKN50F.SYS` supplies and refuses. The supplement supplies NDIS 5.1 names and keeps native registration at 5.0. The WIN98 branch of `SecNdis` selects the payload and uses the kit's ownership, rollback and removal. The 5.1 radio stays greyed.
- **NDIS51:** Setup offers 5.1 on Windows 98 SE, Me and 2000 (maintainers: "enable now, check alongside"). This supersedes the Setup gate in question 565 and the earlier condition "wkn51 records completion" (maintainers). The [guest readings](../testing/ndis-final-round-readings.md#routed-wkn51-setup-readings) follow. On Windows 2000, selecting 5.1 requires a target service on the level page or `/NDIS51=SERVICE /NDISLEVEL=5.1`. Setup adopts the service, calls HOSTCTL ndis51 version and releases the adoption if the write fails. On 98 SE and Me, Setup stages the supplement and offers the 5.1 radio. After installation, prepare and adopt the Net instance with the installed kit and use HOSTCTL ndis51 version as described in record 0044 and the NDIS guide. HOSTCTL writes the per-driver WkNdis51ReportVersion DWORD (1 for 5.1 or 0 for 5.0). It persists across release and readoption as in record 0044. To grey the radios again, set the gate to `greyed`, update its reason and rerun `gen_levels.py`.

Records 0040 and 0042 describe the approximate option and its recovery behavior. Question 565 resolves the conflict with question 53 in favor of record 0042 for the Windows 95 opt-in ceilings.

### 13.6 How it is tested

- **Host tests, one for each backend,** with altered copies that must fail: `vercap_test` (the shared rule: the levels of each kind, every text form, a cap that does not lower, raises, takes a value that is no level, takes a hex number that wraps, a text with trailing words; the version test one off); `htree_test` (the NT choice: no setting, a lowered automatic level, a system-wide 1.0 beside a cap of 1.0, an own value above and below it, a per-image and system-wide value of 1.05, a cap that is above or no level, the settings ignored, the mark); `vmm_hio_test` and `vmm_plat31_test` (the VMM backend: the answer follows the level and never takes one above what is implemented; the two keys read on Windows 95 and on Windows 3.x, each form and each refusal, the two kinds apart; the NDIS value given through the registry once on Windows 95 and through the settings on Windows 3.x, a stale value taken away, a refused registry logged); `ndis_pure_test` and `wkndis_test` (5.1 reporting and registration by default, 5.0 reporting and refusal of 5.1 under the 5.0 ceiling; `DllInitialize` reading the value, the ones ignored and logged, `IgnoreLevels`, a key that is not there, a path of nothing, no key left open).
- **Installer host tests:** `setup_levels_test` checks the selected NT3/NT4/NT4SP3 rows and the NT3 switch parser. `setup_level_policy_test` checks the shared table. `setup_storage_test` checks the NT3 pending and service keys, DWORD size and values, and preservation and rollback. `setup_desktop_policy_test` compiles the DESKTOP policy and exercises switches, native skips, selected add-ons, the existing NT 4.0 service and rollback with simulated system identities. Its page probe reads the radio controls and the native caption, reasons and note. The NSIS compile check verifies the ceiling writes and uninstall removal.
- **Windows 95 amendment:** host tests model native capture of a cap and its removal, stale data, read and publication failures, and consumption of the handoff before the version is reported. The retail and OSR2 emulator reruns are to check capped reporting and 5.1 registration refusal with 5.0 fallback, then uncapped reporting. See [host results and guest readings owed](../testing/maximum-level.md#windows-95-boot-handoff).
- **Not read:** no guest was run for this section. The NT host's reading of `WdmMaxLevel` (the mark, `HOSTCTL level`), the platform's reading of `SYSTEM.INI` on Windows 95 and Windows 3.x, and `WKNDIS.SYS` reading `NdisMaxLevel` on each system are owed to the guest rounds; `src/host/hload.c`'s use of the pure choice is not host-tested apart from it.

### 13.7 Questions

Each is also a numbered question of `docs/roadmap.md`; delegated.

- **354: the maximum reported level of 1.0 on NT** (rule 3). (a) Honoured, under the mark, with the log and `HOSTCTL level` naming it and the user page warning what it does; (b) not honoured, as a system-wide `WdmLevel` of 1.0 is (question 51). **Recommended: (a)**: a ceiling that cannot be set at its lowest level is not the setting the maintainers asked for, and the mark and the page keep it from stopping a start.
- **355: where Windows 95 reads the setting** (13.3). (a) `SYSTEM.INI`'s `[WINWDM]` on both platforms, at `Device_Init`; (b) the registry on Windows 95 and `SYSTEM.INI` on Windows 3.x only. **Recommended: (a)**: the maintainers named `SYSTEM.INI` for both, one place to document, and `Get_Profile_String` is in VMM 3.0's table that Windows 95's VMM keeps.
- **356: how `WKNDIS.SYS` learns the NDIS value on the VMM backend** (13.3). (a) The platform puts the value in the key `WKNDIS.SYS` already reads at `DllInitialize` (the registry on Windows 95, the settings on Windows 3.x), rewritten at each start; (b) `WKNDIS.SYS` asks the platform through a name only that backend supplies. **Recommended: (a)**: one reading in `WKNDIS.SYS` on every system, no new import and no name for one backend alone.
- **357: how the Windows 95 and 3.x values are written** (13.5). (a) Enter the ceilings by hand, like the `[WINWDM]` `Entry` lines; (b) have Setup write the chosen ceilings. **Earlier answer: (a).** Question 565 supersedes it for Windows 95. DESKTOP writes the selected ceilings and preserves existing manual entries. WIN3 has no level page and the settings remain manual there.
- **565:** **Which reported levels does Setup offer?** (task 1.6). (a) Radio buttons and unattended switches; (b) manual settings alone. **Recommended: (a).** **Decided** (maintainers): (a). DESKTOP and NT3 show the native WDM and NDIS levels with the Windows release names and mark and select the fully supported defaults. Release 1 offers WDM 1.00 (Windows 98), 1.05 (Windows Me), 1.10 (Windows 2000) and 1.20 (Windows XP), and NDIS 5.0 (Windows 98 SE/Me/2000) and 5.1 (Windows XP), subject to system support. Grey choices show why; approximate choices require consent and show a warning. Windows 95 defaults to 1.00 and offers 1.05, 1.10 and 1.20 with the approximate opt-in, following record 0042 where question 53 differed. NT 3.x and 4.0 default to 1.10, offer 1.00 and 1.05, and offer 1.20 with the opt-in. The optional WKNDIS host defaults to 5.1 on 95/NT and offers 5.0. On 98 FE/SE, Me and 2000 Setup leaves the native defaults in place and installs no provider for them. WKW120 and WKN51 are separate opt-ins, with HOSTCTL adoption on 2000. Keep 98 FE/SE/Me WDM 1.20, 98 FE NDIS 5.0 and 98 SE/Me/2000 NDIS 5.1 reporting greyed in the shared table pending their readings or completion. The existing WKN51 compatibility option on native NDIS 5.0 systems leaves reporting at 5.0. Keep the level page out of WIN3. Save the documented maximum settings for installed legacy hosts and keep manual configuration. Both installers reject unavailable levels, including WDM 1.30 and 6.0.
