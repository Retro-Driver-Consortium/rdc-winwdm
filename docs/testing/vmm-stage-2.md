# The VMM backend's second stage

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0004 (roadmap task 3.2) and for the part of task 0.7 it needs: the VMM images built again from source, the stage-2 services' host tests, and the guest readings. Every reading here was taken once, a single reading, unless it says otherwise. Each section names the commit it read.

## 1. The toolchain, and the first stage's image built again

**Toolchain,** in a folder outside the repository, on Ubuntu 26.04 under WSL 2, nothing installed into the system:

| Tool | Version | From |
|---|---|---|
| i686 MinGW-w64 GCC | 13.2.0 (`i686-w64-mingw32-gcc-posix`) | Ubuntu 26.04 packages `gcc-mingw-w64-i686-posix` and `gcc-mingw-w64-i686-posix-runtime` 13.2.0-6ubuntu1+26.1 (SHA-256 `8c63daeb59c96044c2a5c26b5a3a2b793237f3e10d3428bb659401122b8e501c` and `650bcd76e0c56c713428950aec8823fd517f911eaad80406907379a69d36ad0a`), `gcc-mingw-w64-base` (`a30c07e807e9874ea93909448c5d6d37f9569ebe60ad32de8e490aad198538a3`) |
| i686 MinGW-w64 binutils | 2.45.90.20260125 | `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3 (`f80c4b88b182bcbe94ea1e0d5f2e172f85f9fc280d47d04077349c67bf901a58`) |
| MinGW-w64 headers, the DDK headers among them | 13.0.0 | `mingw-w64-i686-dev` and `mingw-w64-common` 13.0.0-2ubuntu1 (`abd55207c0b9f35dcca53666bc932327e7eb73e6839218801dd5c70296d0661d`, `da9b2cb14134ca0ef3a31302df50295a2dd6fee7aa4fd888b11c6f72f8ab939e`) |
| NASM | 3.01 | `nasm` 3.01-1 (`a611d0d8f35d49e8c9f4b76ff6ef77fba2183ef1b46d0699431a848ba8d2cb46`) |
| JWlink | 1.9beta 13 | https://github.com/JWasm/JWlink, commit `0613199039ec83adab3a9422523eabb991b7131b` (the archive of `master`, SHA-256 `a14d123f9cc0179ad035eb1649aa2b5ab01ede17a851616389e8958acc401ff0`), built with its `GccUnix.mak` files by the host's gcc 15.2.0 with `CC="gcc -std=gnu99 -fcommon -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-pointer-types"` (its sources predate C23's `bool`); the binary's SHA-256 `8d5e8bd35c573301fab3bb3ee6f2acf4f740985a63e8fac0f3f26ce34a4f5381` |
| GNU Make | 4.4.1 | the host's |

The packages were fetched with `apt-get download` and unpacked with `dpkg -x`; the compiler runs from where it was unpacked (`PATH` set to it, `DDK_INCLUDE` to its `i686-w64-mingw32/include/ddk`). None of it is tracked.

**Run:** `make build/WINWDM.386 build/W100.386 build/W105.386 build/W110.386 build/W120.386 build/W130.386` in a copy of `src` at this branch's base, commit `4e8187a`.

**Observed:** all six images built, 26,305 bytes each. `build/WINWDM.386` has SHA-256 `3e3f140d0ef324ec13e7d8425c8e14a6578c737b081a1c4d2f56cf20b839deea`, the hash `src/qa/evidence/vmm-pe-loader.txt` gives for the image of the first stage's guest readings: the same bytes. The other five carry the other targets; their hashes are in the table. The images under `bin/WIN3` are different files, 19,457 bytes, and carry none of the loader's strings: they were built before the loader was added (roadmap question 13 lists `vxd_loader.c` among the files outside `SHA256SUMS`), so they are not what this build is compared with.

| Image | SHA-256 |
|---|---|
| `WINWDM.386` | `3e3f140d0ef324ec13e7d8425c8e14a6578c737b081a1c4d2f56cf20b839deea` |
| `W100.386` | `f0722bb0ce6d514882eb0a1fee4457f374d0ce83deb7c34d5c021ad9217b4a8f` |
| `W105.386` | `a84c41cb252e30ad4f95acfa27ac6852020609f9db7e8a41807938aa0dd5a8de` |
| `W110.386` | `ba6a84a28bd22126c48a414e0003c7da858d177ef66e5eb4f5ebdd3b7de167e0` |
| `W120.386` | `499ef7fc284f8ef5dff2be1f6410c15b26845502399439cfdf167542d6cf206e` |
| `W130.386` | `4a2f6a0b87b15643f9ed70835f070811bf5876260234be1726688d871f5cdc7e` |

So this toolchain gives the first stage's image byte for byte, though its GCC (13.2.0), headers (13.0.0) and NASM (3.01) are not the versions `README.md`, "Build on Linux", names: neither difference reaches the VMM image. The NT images, the host, the programs and the media were not built (task 0.7 stays open for them).

## 2. The stage-2 services on the build host

**Run:** `make check` in `src` with the host's gcc 15.2.0; each stage-2 module compiled for the VxD as well (`build/vxd2_<module>.o`, the VMM flags, `-Werror`).

**Observed,** each module's object built with no warning, and the tests printed:

| Program | Its line |
|---|---|
| `vmm_sched_test` | PASS: 92 scheduler checks: DPC order and importance, timers relative, absolute, periodic and cancelled, events, semaphores, mutexes, fast mutexes, waits on several objects, timeouts, sleeps, thread ends, work items, spin locks, interrupts masked above DISPATCH_LEVEL and the tick count. |
| `vmm_obj_test` | PASS: 48 object checks: references and removal, handles of both kinds and their table's limit, names and links with both DOS prefixes, callback objects, DbgPrint formats. |
| `vmm_hio_test` | PASS: 81 I/O manager checks: sends refused where no wait is possible (DISPATCH_LEVEL, a DPC), devices, names and collisions, stacks attached and detached, links, IoGetDeviceObjectPointer with CREATE, CLEANUP, CLOSE and a failing CREATE, each IoBuild request and its copy-back, pending from a DPC and the work queue, completion routines and PendingReturned, cancellation, waits in and outside threads, power requests and states, the WDM version, shutdown order, driver extensions, deletion with references held; nothing leaked. |
| `vmm_irq_test` | PASS: 34 interrupt checks: one VPICD virtualization per IRQ, shared joins and refusals, ISRs in order until one claims at the line's IRQL, EOI only when claimed, synchronization and the interrupt lock masked at the synchronize level, the IRQ released with its last interrupt, nothing leaked. |
| `vmm_pnp_test` | PASS: 38 Plug and Play checks: raw and translated resource lists and requirements from CONFIGMG configurations, Windows 95 PCI device ids, NT's PCI hardware and compatible ids, devnode ids and comma lists. |
| `vmm_pnplife_test` | PASS: 139 Plug and Play lifecycle checks: start deferred to Init_Complete and one DriverEntry, a child's devnode through the enumerator, a vetoed and an agreed stop, a restart without AddDevice, children kept on a failed relations answer, a refusal inside a pass, a vetoed removal cancelled children first, a stale relations request dropped, removal children first with the PDO's name gone, shutdown power once, a pended answer, timeout withdrawal and late service, CONFIG_TEST_FAILED, PREREMOVE stopping children first, its veto, its timeout and a stop held past it, a three-level cancel, Remove_SubTree callbacks. |
| `vmm_reg_test` | PASS: 154 registry and string checks: every RelativeTo mapped, Zw keys and values with short buffers, RtlQueryRegistryValues direct, routines, defaults, subkeys, deletion and optional keys, string conversions (ASCII only at the registry boundary), no pool block or key left open. |
| `vmm_mem_test` | PASS: stage-2 memory: pool, contiguous limits (4 GB, 16 MB, lower and boundary), physical addresses, MMIO rounding and refusals, full, partial, chained, mapped and unmapped MDLs, page locks (dirty for device writes, failures marked and refused), registers and run-time routines; nothing leaked. |
| `vmm_pci_test` | PASS: stage-2 PCI: byte-exact reads and narrow writes at odd offsets and lengths, a multi-function device, clipping at 256, empty slots and functions, bus out of range and other bus types; every access masked and within one dword. |
| `vmm_dma_test` | PASS: stage-2 DMA: 32-bit, 64-bit and 24-bit limits, map registers (17, 256, 1), common buffers, identity transfers clipped to physical runs, 24-bit pages bounced both ways and refused when no register is left, slave DMA refused, the channel at DISPATCH_LEVEL and its limit, a held channel queuing later allocations in order, map registers reserved at acceptance and given back when the waiter cannot be made, nested requests drained in order, MDLs without locked pages refused, merged scatter/gather lists; nothing leaked. |

The rows are those of commit `ce27b2b` and after. The memory, PCI and DMA tests were also run once each with a fault planted in their module (in a scratch copy): each then failed with exit 1.

## 3. The image with the second stage, and the drivers' imports

**Run:** `make build/WINWDM.386 build/W100.386` with the toolchain of section 1, the second stage linked in; then every import of rdc-usb-windows' `rdcuxhci.sys` read from its PE import table and looked up in the export tables of the loader's two stages (`src/kernel/vxd_*.c`).

**Observed:** the images link with no unresolved symbol, 114,913 bytes each (`WINWDM.386` SHA-256 `708fc176f1020ac20cf9aee84f743524a87462c976e5c1121b4d0ddcef5e75cd` at the commit that joined the Plug and Play manager). Of `rdcuxhci.sys` as rdc-usb-windows' build left it (`out/wdm/x86/release`, SHA-256 `3618fd849546f545a343b7dcf63ee543abe2d35f284bd2d194feb491a542c554`, 74 imports; `out/wdm/x86/qemu`, `c46e241277aa5bc178a17daac76dd578306f49805270672bf1cf3be6e18422e6`, 75 imports) every import is supplied; of the 91 distinct names of the three import lists of section 2 of design record 0004 (`rdcuxhci.sys`, `rdcuehci.sys`, `rdcucm.sys`), every one is supplied. This is a reading of names, not of behaviour: the guest readings are section 4.

## 4. The guest readings

All on QEMU 11.1.0 (`qemu-system-i386 -machine pc,usb=off -cpu pentium -m 64 -vga std -icount shift=2`, as the Windows 95 bases are run), each boot a single reading. Each guest is a qcow2 overlay over a read-only Windows 95 base image; the base images were not written. Before the first boot of each overlay a DOS 7.1 floppy copied `WINWDM.386` to `C:\WINDOWS\SYSTEM` (with `device=WINWDM.386` in `[386Enh]`), `rdcuxhci.sys` (rdc-usb-windows' qemu flavour, SHA-256 `c46e241277aa5bc178a17daac76dd578306f49805270672bf1cf3be6e18422e6`, which also writes its trace to port E9h) to `C:\WINDOWS\SYSTEM32\DRIVERS`, and imported, with the real-mode `REGEDIT`, a registry file giving the controller's devnode (`PCI\VEN_1B36&DEV_000D\BUS_00&DEV_05&FUNC_00`) a driver key `USB\0000` with `DevLoader` `*WDMKIT` and `NTMPDriver` `rdcuxhci.sys`, and from the second boot on the root hub's devnode (`USB\RDCUXHCI_ROOT_HUB\0`) a key `USB\0001` with the same two values: the readings set those values directly until question 40 is answered. The machine: `-device qemu-xhci,addr=0x5 -device usb-tablet` on that controller.

### 4.1 Windows 95 OSR2 (4.00.1111): the controller started, the root hub hosted, the tablet enumerated

**Boot 1** (`WINWDM.386` SHA-256 `708fc176f1020ac20cf9aee84f743524a87462c976e5c1121b4d0ddcef5e75cd`, the commit that joined the Plug and Play manager): CONFIGMG gave the controller's devnode to `WINWDM.386` (`PNP_NEW_DEVNODE`, `Register_Device_Driver` 0); at `Init_Complete` the image was read from `SYSTEM32\DRIVERS`, mapped with its 75 imports all linked, and `DriverEntry`, `AddDevice`, `START_DEVICE` (one 16 KB memory window at FEBF0000h, IRQ 10 shared and level-triggered, from CONFIGMG's allocation), `QUERY_CAPABILITIES`, `QUERY_PNP_DEVICE_STATE` and system power S0 each returned success. The driver read the controller's capabilities, ran its command ring (its No Op self-test completed with code 1) and reported its root hub in `BusRelations`; stage 2 made the child devnode `USB\RDCUXHCI_ROOT_HUB\0` (`Create_DevNode` 0), and Windows 95 showed its Update Device Driver Wizard for "USB 3 Root Hub (RDC)", the name the driver gave in `QUERY_DEVICE_TEXT`. `FILTER_RESOURCE_REQUIREMENTS` returned `C00000BB` (not supported by the driver), which NT also accepts.

**Boot 2** stopped at "Windows was not properly shut down ... Press any key to run ScanDisk", boot 1 having been ended by QEMU's `quit`; `AutoScan=0` was put in `MSDOS.SYS` for the boots after it. Nothing of stage 2 is read from it.

**Boot 3** (`WINWDM.386` SHA-256 `3096bd496811844a299a8276e4f2732bf7a61da8d4df9fa9ff1bf64b5a2aae51`, `DriverEntry` given the registry path in NTKERN's 9x form): as boot 1 for the controller, with `DriverEntry` given `System\CurrentControlSet\Services\Class\USB\0000`; then CONFIGMG gave the root hub's devnode to `WINWDM.386`, the same image (no second `DriverEntry`) took `AddDevice` and `START_DEVICE` on the driver's own root hub PDO with no resources, the hub reported one device, and stage 2 made its devnode, `USB\VID_0627&PID_0001\28754-0000:00:05.0-1`, hardware ids `USB\VID_0627&PID_0001&REV_0000,USB\VID_0627&PID_0001`: QEMU's USB tablet, enumerated through the hosted xHCI driver and its hub. Windows 95 then showed its Update Device Driver Wizard for "QEMU USB Tablet", the product string the driver read from the device. Evidence: `docs/testing/evidence/vmm-stage-2-osr2-xhci.txt` (boot 3's debug console).

**Not read here:** whether the controller's interrupt reached the driver through VPICD or the driver polled (boot 3's image had no line for it; section 4.4 reads it); a class driver on the tablet's devnode; removal and shutdown (each boot ended by QEMU's `quit`).

### 4.2 Windows 95 first release (4.00.950): stage 2 started, no devnode given

`WINWDM.386` (SHA-256 `409e8ff057c6b77dd021ac293e5d933173254d67415a1258a2f5e07e417caa63`) loaded at boot: the kit's own start-up checks passed as on OSR2 and stage 2 started. No devnode was given to it: the controller came up as "New Hardware Found: PCI Card". The cause is the reading's set-up, not stage 2: the overlay's `SYSTEM.DAT` held no `*WDMKIT` afterwards, so the real-mode `REGEDIT` of this release had not imported the registry file (a second attempt through the StartUp folder failed to copy its batch file). Evidence: `docs/testing/evidence/vmm-stage-2-retail-xhci.txt`. The reading is to be taken again with the values imported inside Windows.

### 4.3 The first stage's readings

Not run again with `LOADTEST.EXE` (it needs Open Watcom, not set up for this record). At every boot above the kit's own start-up checks printed their PASS lines unchanged ("DriverEntry and control device ready, seven-device stack and 5000-byte extension verified", "filter stack, deferred completion and cancellation PASS").

### 4.4 Windows 95 OSR2 again, at commit `5bbaeb6`

`WINWDM.386` SHA-256 `db72ccb3f3146299305967407cb2717fa80069b0baf801c2b0a14a6f640fa107` (commit `5bbaeb6`), a fresh overlay over the OSR2 base, both registry entries (controller and root hub) imported before the first boot; one boot. Read: the same sequence as section 4.1's boot 3 in this one boot, from `PNP_NEW_DEVNODE` to the tablet's devnode `USB\VID_0627&PID_0001\28754-0000:00:05.0-1` and the Update Device Driver Wizard for "QEMU USB Tablet"; and "WINWDM: hosted interrupt claimed": the controller's interrupt on IRQ 10 reached the driver's ISR through VPICD and was claimed. Evidence: `docs/testing/evidence/vmm-stage-2-osr2-xhci-reviewed.txt`. Removal, a stop or a restart from CONFIGMG and shutdown were not exercised in the guest; they are read by `vmm_pnplife_test` only.

### 4.5 Windows 95 first release again: the set-up still does not reach the devnode

The same image, a fresh overlay over the first release's base. The floppy put a batch file in the StartUp group (`C:\WINDOWS\STARTM~1\PROGRAMS\STARTUP`, listed on COM1) to import the registry file with `REGEDIT /S` inside Windows. Two boots: in each, stage 2 started (the kit's checks passed, "stage 2 started", `Init_Complete` with no devnode owned) and the screen showed "New Hardware Found: PCI Card" for the controller; the batch file reported nothing on COM1, so it had not run: this release shows its New Hardware Found box before the StartUp group runs, and the box waits for an answer. Stage 2 on this release is therefore read as far as its start only. To be taken again with the box answered ("Do not install a driver") before the import, or with the import done from a release whose registry tools work in real mode.

### 4.6 Windows 95 OSR2 again, at commit `ce27b2b`

`WINWDM.386` SHA-256 `a3bcba56fec30e2c4cbc8a3226c02e474a7865c88898978a03aeb7356ef9cf92` (commit `ce27b2b`), a fresh overlay over the OSR2 base set up as in section 4.4, one boot. Read: the same sequence as section 4.4, from `PNP_NEW_DEVNODE` to the tablet's devnode `USB\VID_0627&PID_0001\28754-0000:00:05.0-1`, and "WINWDM: hosted interrupt claimed" once. Evidence: `docs/testing/evidence/vmm-stage-2-osr2-xhci-interrupt-claimed.txt`. As before, stop, removal, PREREMOVE, restart and shutdown are read by `vmm_pnplife_test` only; the first release was not run again.

## 5. Removal after the scheduler pass

For design record 0004, section 3.9.1, `build_msvc.py vmm` built the VMM
images with MSVC 6.0, the Windows 2000 and NT 4.0 DDKs, NASM and JWlink.
The MSVC self-tests passed. All nine VMM images passed their import lists.
The native surface check, text check and lists check passed.

The PnP life model exercised a refused appy submission, delivery during an
active pass, CONFIGMG's callbacks during removal, DPC progress with the PnP
worker parked, a queued replug with the same device ID and shutdown with
an appy callback still queued. This was a Windows host run using fibers
in place of the test's POSIX contexts and separate invocations in place of
fork. The main lifecycle path passed 962 checks and both new isolated
scenarios passed. The initial run timed out in six existing isolated
scenarios. Two also timed out in the initial comparison with the
unchanged tree (`eb540d4`), `shutdownStacks` and `shutdownBusy`. The four
initially run only against the changed tree were `shutdownTelling`,
`shutdownDuringApm`, `shutdownStartDuring` and `shutdownMajorLateCase`.
Forty-nine other host suites ran successfully with native Windows GCC.

The follow-up MSVC 6.0 build and all nine VMM import checks passed, along
with check-text and check-lists. The Windows fiber harness passed the 962
main-path checks and all six isolated unplug scenarios, including
persistent removal failure, expired callbacks, a changed parent devnode
ID and overlap with gateway removal. The six shutdown scenarios were also
run from an earlier fixture point, with the same controller setup and
per-case reset as the forked tests. All six passed on both the unchanged
tree and the follow-up tree, as did `shutdownAtCheckpoint`. The original
Windows harness timeouts were separate from the shutdown assertions.
The standard `make check` could not start under MSYS2 or WSL because of
sandbox access errors. The guest readings in record 0004, section 3.9.1,
are still owed.

With a single appy slot, the MSVC 6.0 VMM rebuild and self-tests passed,
as did the import checks on all nine images, the VMM entry check,
check-text and check-lists. The Windows fiber harness passed 970
main-path checks and nine isolated unplug cases. They covered refusal and inline
delivery, delivery inside a pass, removal that failed three times before
succeeding, delivery held for more than four simulated seconds, and
same-ID replug while the old devnode still existed. The model returned
CR_ALREADY_SUCH_DEVNODE, checked that the old CONFIG_START failed, and
started the replacement after native removal. It also checked shutdown
before delivery and during native removal, a changed parent ID, a same-ID handle recycled
to a live node, the in-process Windows 3.x branch, and gateway overlap.
All seven existing isolated shutdown cases passed in the fiber harness
from the earlier fixture point. The standalone PnP model passed 56
checks. The standard POSIX lifecycle binary
could not be run because MSYS2 make could not create its signal pipe
and WSL denied access.

The MSVC 6.0 VMM rebuild and self-tests, all nine VMM import checks,
the VMM entry check, check-text and check-lists passed after the
stop/restart fix. The Windows fiber harness passed 970 main-path
checks, 11 isolated unplug cases and all seven existing shutdown cases
from the earlier fixture point. Both new cases failed against the
prior driver: a parent stop before child removal and a parent stop
after reenumeration was queued. Both passed with the fix and started
the replacement after restart. The standalone PnP model passed 56
checks.

At `3baa636`, the Windows fiber harness passed 13 isolated unplug
cases. The two added cases covered a parent stop before appy submission
and successful gateway removal while a descendant's native removal
was waiting to retry. Each case failed when its corresponding driver
guard or state clearing was removed.

A Windows fiber run with the CONFIG_REMOVE case passed 970 main-path
checks, 14 isolated unplug cases, and all seven existing shutdown cases
from the earlier fixture point. The new case retired a devnode during
the retry interval, then checked that the parent's owed reenumeration
started a same-ID replacement without another removal attempt. It failed
when the removal flag and retry deadline were left set. The main path
used per-check tracing after the untraced fiber run timed out. The
standard POSIX target could not start because MSYS2 make could not
create its signal pipe and WSL denied access. The standalone PnP model
passed 56 checks. The MSVC 6.0 VMM rebuild, all nine import checks, the
VMM entry test, check-text and check-lists passed.

The first build (`3a4ca58`) was read in two single Windows 95 OSR2 QEMU
runs.

- `wwrel3-w95-usbnet-1` (xHCI USB networking). The earlier scheduler
  stall did not recur during the replug. The unplug reached WINWDM,
  the old WKNDIS95 miniport halted, and the hosted adapter came back
  with a fresh devnode. The batch was still at DOS CHOICE when the rig
  timed out, leaving the post-replug ping and TCP/IP rebind unread.
- `wwrel3-w95-ser-uhci-1` (UHCI FTDI serial). The guest passed 26 of
  27 rig checks. COM3 refused an open with error 31 while the adapter
  was away, reopened and was served again after replug, and the session
  reached SR RUN-END. The sole miss was the rig's pending-read check.
  Replaying the saved output with the corrected check passed all 27.
  A write while the adapter was away, bytes received before removal,
  and Windows shutdown were unread.

At `ef28df4`, running `pnplife-final.exe` without arguments on Windows
passed all 1,025 lifecycle checks. The harness uses Windows fibers for
POSIX contexts and invokes the same executable with the case name for
each isolated case in place of fork. Rebuilding both copies with MinGW GCC and running
`pnplife-recheck.exe` reproduced the results. The mutant differs only
in the removal of the new relations-pass gate. It exited 1 with one
failed check out of 1,025, the isolated late-appy same-ID replug case. Three assertions in that case observed the extra
parent reenumeration before native removal retired the old devnode.

Two single QEMU runs read the ordering change on Windows 95 OSR2 with
the UHCI FTDI serial fixture:

- `wwrel4-r0004-osr2-delayed-3` passed all 12 rig checks. The delayed
  WINWDM.386 SHA-256 was
  `13e1065274930dc1aeae4d49f29db4545613b93e795517c47565e052cd00d126`.
  The diagnostic held the native slot before submission for 30,002
  guest ms. Scheduler passes, timers, DPCs and thread slices advanced
  and the gateway returned error 170 (busy). The same-ID FTDI PDO
  appeared during the hold without eager parent registration or
  reenumeration. Native removal ran after the pass, retired the old
  handle without UI, and was followed by parent reenumeration and a
  successful replacement start. COM3 reopened and echoed 4,096 bytes
  at each of 9,600 and 115,200 baud. A later gateway query and removal
  completed outside the pass without UI.
- `wwrel4-r0004-osr2-normal-3` passed the serial and PnP checks,
  including native removal, replacement start, COM3 reopening and
  the gateway control. The log reports 26 passing checks across the
  serial/PnP harness (8) and the separate network rider (18). The sole
  top-level failure was the separate OSR2 USB network rider and
  post-replug traffic check. Within that rider,
  the pre-replug 8,000-byte ping batch returned 99 of 100 replies.
  The recreated adapter had its MSTCP binding, the post-replug batch
  completed, and all 100 post-replug 32-byte pings returned. The rider
  has its own USB network replug investigation.

The initial Windows 98 SE and Me QEMU runs reached the xHCI loader
callback and read NTMPDriver. CONFIGMG already reported DN_DRIVER_LOADED
on the controller, so WINWDM left it alone. Section 6 records the
subsequent runs with the resident devloader amendment.

For a real delayed appy delivery, leave the
device installation wizard open beyond three seconds, unplug and replug
the same device, and verify that closing the wizard lets appy remove
the retired devnode and lets the replacement start. On Windows 95 retail
and OSR2, and Windows 98 and Me using WINWDM's CONFIGMG backend, trace the
full appy-time call set in record 0004, section 3.9.1, including inline
enumeration, registry accesses and new devnode delivery. Verify that
passes and DPCs continue if appy delivery is inline and the native call
is still outstanding. Verify that a parent restart resumes reenumeration
and starts the same-ID replacement after a stop with native work queued.

## 6. Resident devloader premark on Windows 98 SE and Me

The single r0004 QEMU debugger reading on Windows 98 SE observed native
`DLVXD_LOAD_DEVLOADER` dispatch to WDMKIT with node status 08000222,
CONFIGMG's fallback configuration handler and zero driver reference.
The baseline WINWDM refused the callback. In a one-shot probe, the
debugger continued past the guard. CONFIGMG returned `CR_SUCCESS` from
`Register_Device_Driver` with flags 3, stored the handler and reference,
and reported status 08006a4a. The debugger read the reference from the
guest's node. The probe exercised the registration service.

The single r0004 QEMU reading `wwrel4-r0004-98se-normal-8`, using
337f6f7, passed. The hosted xHCI controller, root hub and FTDI device
started. The same FTDI ID started after unplug and replug, COM3 reopened,
and the harness echoed 4096 bytes at each baud rate. The gateway
reported successful removal.

The following are single QEMU readings with this branch's diagnostic
`WINWDM.386`. The normal image (no forced hold) had SHA-256
`fa6b991224806d0a6a77ed7ab6b869a754b432e7bfcc89a1ef563106ad15c2f3`.
The forced-delay image had SHA-256
`c64cd9e9a44a32834943ce355212b0c1d6f2b4de127b015cd02bb25b97383250`.

| Guest and mode | Run log | Result |
|---|---|---|
| Windows 98 SE normal | `wwrel4-r0004-98se-normal-9.log` | 7 of 7 checks passed |
| Windows 98 SE forced delay | `wwrel4-r0004-98se-delayed-9.log` | 14 of 14 checks passed |
| Windows Me normal | `wwrel4-r0004-me-normal-9.log` | 7 of 7 checks passed |
| Windows Me forced delay | `wwrel4-r0004-me-delayed-9.log` | 14 of 14 checks passed |
| Windows 95 OSR2 normal | `wwrel4-r0004-osr2-normal-9.log` | Queue PID only. No guest result or network rider result in the log. |
| Windows 95 OSR2 forced delay | `wwrel4-r0004-osr2-delayed-9.log` | 12 of 12 serial and PnP checks passed |

On Windows 98 SE and Me, the marked xHCI controller's callback logged
`CONFIGMG loaded-node reference query 0, ref 0` before successful
registration and start. The hosted controller, root hub and FTDI
started. The same FTDI ID started again after replug, COM3 reopened and
echoed 4,096 bytes at each baud rate, and gateway removal succeeded.

The forced-delay runs on Windows 98 SE, Me and OSR2 held the native slot
before CONFIGMG submission. The same-ID replacement waited behind the
old devnode while passes, timers, DPCs and threads progressed for more
than three guest seconds. Native submission ran outside the scheduler
pass and appy removal finished without UI. Reenumeration started the
replacement and a later gateway query and removal succeeded outside
the pass without UI. The delayed checks accept the `gateway-busy` trace
during the hold. COM1 error 170 is optional. OSR2 used the UHCI FTDI
fixture and resumed serial I/O after replug. Its raw CONFIGMG version
was not logged.

Section 5 lists the outstanding interactive timing and parent-restart
checks. The forced hold exercises the interval before native submission.

## Windows 95 OSR2 storage child enumeration

A saved QEMU xHCI storage reading with WINWDM from commit
`979c50d469025bf2eed4ab220b8dcfb63df07c04` shows the USB function
start, one GenDisk PDO in BusRelations and a successful CONFIGMG
reenumeration request. The result of Create_DevNode and the IOS
port driver's entry are both absent. A fault-injection control
using the same WINWDM image reached both and read the disk before
injection. The function-driver record is
`docs/testing/storage-upper-side-95.md`, "The storage batch's
launch during child installation".

The `cmtrace/WINWDM.386` diagnostic image records the reenumeration
call with the parent handle and scheduler context. It records the
enumerator's arguments, parent lookup and normal completion, and
prints the child's Create_DevNode entry and immediate return.
The latter precedes any lookup of a devnode that already exists.
Compare the parent handle to tell a callback for the USB function
from callbacks for its controller and hub.

A single traced QEMU xHCI reading on a clean OSR2 base with the
default IDE CD-ROM records the hub's driver registration return at
run-debugcon.log:46, its enumeration request at lines 52-54 and its
CONFIG_ENUMERATE at line 56. The hub created the USB storage function
at lines 58-60. The storage stack started at line 150 and reported its
disk PDO at lines 159-166. The enumerator registration and request at
lines 167-169 succeeded on the storage function's devnode. The log has
no driver registration return or CONFIG_ENUMERATE for that function.
In the separate split211-reg-95-osr2-fault control, run-debugcon.log:465,826
shows disk creation before the driver registration return. This demonstrates
delivery in the same window. The reason for the traced omission remains
open, and a shipping guest reading must establish whether the current
protocol restores attachment.

Record 0059 lets CONFIGMG pull BusRelations and publish children during
driver registration. CONFIG_START reports the hosted start result when
it can wait safely. At nested registration depth the callback defers
startup so driver registration can return. If CONFIGMG does not complete
publication, the worker can discover children after the deadline and
request ordinary reenumeration at appy time, with bounded retries.

At commit 78363aa9 the host PnP lifecycle suite passed 1,549 checks per
build with tracing disabled and enabled. The eleven isolated cases at
that commit exercised the then-current registration gate and publication
retry handling. The previous code from commit `b38bf97d` failed all eleven cases with
the same tests. The full host check ran 105 test binaries and 27
scripted self-tests, checked 36 images, and passed the import reader's
88 self-test cases.

A single OSR2 QEMU stick reading with the earlier registration gate and
default IDE CD-ROM (fdstor-95-osr2-msc-fix2) shows a successful hub
registration at run-debugcon.log:36. The storage stack completes
START_DEVICE at line 127, capabilities, PnP state and S0 at lines
129-132, and BusRelations with the GenDisk PDO at lines 135-145.
The storage registration result and the native GenDisk devnode are
absent. Registration completed late in the separate fault control.

In the earlier traced stick leg, the ancestor callbacks for functions
0 and 1 exit with CR_DEFAULT. The old exit marker was on the
CONFIG_ENUMERATE path, so its absence after those calls cannot locate
a stall. The device's CONFIG_START queues WDM startup and returns.
The lifecycle test delivers ancestor FILTER and START and the
child's START during fake registration, then runs the worker after
that call returned. The model cannot reproduce the OSR2 stall.

The next diagnostic image records every enumerator and device callback
entry and C exit, start queue and wake, synchronous PnP dispatch and
wait, hardware key lookup, native appy delivery, and the raw return
from CM_Register_Device_Driver before the usual summary. The trace
is owed on OSR2 with the default IDE CD-ROM. A shipping reading then
needs the disk devnode, the IOS attachment and drive, both compares,
and pull and replug on one boot.

Single emulator readings with `WINWDM.386` of `dev` `db916e98` have
since read all of it on OSR2 and on retail, with the default IDE CD-ROM:
the trace of both registrations returning around the disk's creation,
the shipping image's drive, compares, letter withdrawal, replug and the
letter's return, and the late depth-one insertion with a cold
`rdcumsc.sys` image ([Windows 95 USB readings](w95usb-readings.md#usb-storage-record-0059-tasks-32--33-r)).
