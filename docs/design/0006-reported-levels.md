# 0006 - The WDM and NDIS levels WINWDM reports, and an override of them

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it was merged into `dev`, design only, the independent review held before the merge agreeing: it came, with every change it had until then, by the merge `418d248`, whose message says "an independent review found no remaining defect". A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"); section 12, its code on the driver host, is such a change, agreed so, an independent review agreeing with it, and read on NT 3.1 to 4.0 (`docs/testing/wdm-110-notify.md`, sections 8 to 12). Section 8 is the maintainers' answer. The details of sections 3 to 6 are proposals, delegated; they are not the maintainers' picks.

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

**A troubleshooting setting, hidden:** not in setup, not in the programs; a value a support text names. It exists to answer "does this driver work when it takes its Windows 98 paths?" without a build.

1. **Automatic by default.** Without a value, or with one that is not understood (the log says which), a driver gets what the host reports.
2. **It can only lower.** The answer is the lower of the value and the host's level. A value above it is the host's level, logged as not raised: a level is reported only once implemented.
3. **Per driver, with a system-wide value behind it:** the driver's own value first, the system-wide one where it has none, then automatic.
4. **Read once, when the driver is loaded,** and kept for that load. A driver asks many times and keeps decisions between the calls (section 2), so an answer that changed under it would leave it on both paths; a change therefore needs the driver loaded again, in practice a restart.
5. **Told per image by its import.** The service has no driver argument. The loader links each image's `IoIsWdmVersionAvailable` import to one of a few fixed routines, one for each level there is (1.0, 1.10, later 1.20), chosen at its load. No address is compared at run time. `MmGetSystemRoutineAddress("IoIsWdmVersionAvailable")` gives the system-wide answer.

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

The NDIS host of record 0002 is not built, and nothing of this section is until it exists.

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

## 9. Names and wording, drafts for the maintainers

The driver host implements the WDM names and wording below as drafts (section 12); the NDIS names remain proposals.

| What | Draft |
|---|---|
| NT, one driver | `WdmLevel` (REG_DWORD, the version as `wdm.h` writes it: 0x100, 0x110, 0x120) in `...\Services\WDMHOST\Drivers\<name>`, beside `PortQuirks` |
| NT, system-wide | `WdmLevel` in `...\Services\WDMHOST` |
| Windows 95, Windows 3.x | none: nothing is below the 1.0 they answer |
| Ignore them | `IgnoreLevels` (REG_DWORD 1) in the system-wide place; the mark of section 3, point 8, `LevelsPending` |
| NDIS, later | `NdisLevel` in the driver's entry and the system-wide place; `NoChecksumOffload`, `NoPowerManagement`, `NoLargeSend` in the host's entry of the adapter |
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

The override of sections 3 and 4.1 on the driver host, with the names and wording of section 9 as drafts; nothing on the VMM backend, where there is nothing below 1.0 to give (section 4.2), and nothing of NDIS (section 6).

- **The choice** (`WhLevelChoose`, `src/host/htree.c`): a pure routine, host-tested in `htree_test`. A value is a level when it is 0x100, 0x110 or 0x120; any other is not understood and taken as none. The image's own value first, then the system-wide one, then automatic; a value above the host's level gives the host's level and a note; a system-wide 1.0 is not honoured (question 51); with the values ignored every image is automatic, and noted where a value was there.
- **The binding** (`src/host/hload.c`, `hkernel.c`): the level is chosen from the driver's entry under `Drivers` before its image is mapped, kept in the image's module, and the image's `IoIsWdmVersionAvailable` import bound to one of three fixed routines, one per level. A library loaded for an image is chosen from its own entry, named by its file name without the extension, or the system-wide value; the importing image's choice is put back after it. The name in the host's tables, which `MmGetSystemRoutineAddress` gives, answers the system-wide level.
- **The log:** one line for an image whose answer is not automatic or that has a note; a line when an image with a level of its own imports a hosted library; a line at the start when the values are ignored and why.
- **The mark:** `LevelsPending` is written, and the key flushed, before the first image whose level differs from the host's is mapped; it is taken away, and the key flushed, once every driver's entry has been read, the devices started and each driver's result written (`DriverEntry` of `src/host/hmain.c`); found at a start, the values are ignored for that start, and it is taken away at that start's end. If it cannot be written, or its key cannot be flushed, the image is told the host's level, the values are ignored for the rest of that start and the log says so, so that a start that stops is not repeated at the next (`WhLevelAfterMark`, `htree.c`, host-tested); a mark written whose flush failed is taken away at the start's end as well. `IgnoreLevels` set to 1 ignores them as well. The WINUSB bridge's USB devices, started after that point, are not covered by the mark.
- **`HOSTCTL level`** lists every hosted image with its level and why, and for a library the images that use it; `HOSTCTL level NAME 1.0|1.10|auto` writes or removes the driver's `WdmLevel`, and refuses 1.20, which this host does not report; for a library with no entry yet that is in `System32\Drivers` it makes the entry; a value it cannot write is reported as a failure. The users of a library are read from each hosted image's import descriptors when the list is made.
- **The test images** of section 10: `WKLVLA.SYS` and `WKLVLB.SYS`, from `src/qa/level_drv.c`, print the three answers of their own import, of the routine `MmGetSystemRoutineAddress` gives and of the library `WKLVLIB.SYS` (the same source), and `USBD_GetUSBDIVersion`'s version, from `DriverEntry` and two seconds later. Their readings are `docs/testing/wdm-110-notify.md`, sections 8 to 12; the mark found at a start and `IgnoreLevels` are not read there.
