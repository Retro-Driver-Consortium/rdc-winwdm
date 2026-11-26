# Published PCI functions and the buses behind a walked bridge: host tests, altered copies and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0037: the driver host's publish, withdraw and query requests on a PCI-to-PCI bridge's host PDO (W1), the HAL configuration calls on the buses a walked bridge forwards (W2), and the walk finishing before any stack starts. Host tests, altered copies and the MSVC 6.0 build of the images. No guest was run; every guest reading is owed (task 4.7-R). Host only; not read in a guest.

## 1. Host tests

`make check` in `src` under WSL 2 (`gcc`) in the branch's worktree, with the MSVC images built: exit 0; its `check-imports`: 18 images, 0 failed. The suite the change touches, `htree_test`, built from `dev` (`b7c7f98`) and from the branch:

| Suite | Before | After | What the new checks hold |
|---|---|---|---|
| `htree_test` | 141 checks | 280 checks, 0 failures | `WhPubLayout`: the 32-byte structure, each of its length, `Size`, `Version`, bus, device and function refused; the three control codes' arithmetic; `WhPubRangeHas`: both ends in, below and above out, secondary 0, at or below the bridge's own bus, above subordinate; `WhPubCheck`: each refusal of record 0037's checks 1 to 7 alone, check 1 alone (`WhPubCheckBridge`, made before the location is reserved, passing a function that would fail every later check), the three Command bits each, a multi-function header type 0 taken, several refusals together with the first in the record's order winning; `WhPubBars` over a model of a function's six BARs: a 64-bit and a 32-bit prefetchable memory BAR carried with their index, base and length, an I/O BAR never written, unimplemented registers passed over, every value written back, unplaced BARs by their decoded address (0, a prefetchable `00000008h`, a 64-bit `00000004h` with an upper half of 0), a low and a high half that do not read back, a sizing write that does not take, a read, a write and a read back that do not complete, a sizing write that changes part of the register and then fails (the value written back), a 64-bit BAR at 4 GB, the register index in the reason; `WhPubStep` and `WhPubState`: a walk's PDO, a new entry reserved and cancelled, a publication reserved, committed, taken, installed, withdrawn twice, its withdrawal taken and held, not reused before its node's last release, then `GONE`; a withdrawal before the take (dropped, `GONE`), in flight (`WITHDRAWING`, the install turning it into a queued withdrawal and the node not started), after the install; a drop in flight with a cancellation mark; a reused entry; every step its state does not allow changing nothing; the queued count after each; `WhPubStatus` of each reason; `WhPubKeyName`, the longest name and a short buffer; `WhWaitHold` and `WhWaitRelease`: a first hold counted, one taken over and a second not counted again, the release back to 0; `WhPubBusForwarded`: a bus inside a bridge's range at both ends, outside every range, no bridges, a range changed between two calls, secondary 0, secondary at its own bus, a bridge that does not answer; `WhPciRoute`: a walked bus with and without a HAL handler, a hidden function, mechanism 1 working or not, `legacyConfig` with and without mechanism 1, a bus not walked and forwarded or not, with and without `legacyConfig`, a bus above 255 |

The rest of `make check` passed unchanged; its suites' summary lines are in `published-pci-functions/make-check.txt`.

## 2. Altered copies

Each copy changes one place of a copy of the branch's `src/host/htree.c`, rebuilds `htree_test` and runs it (a copy that does not build would count as not caught). 16 were run; each built, and each made the suite fail, by 1 to 27 of its checks (`published-pci-functions/altered.txt`):

| Copy | Failing checks |
|---|---|
| the Command check left out | 4 |
| the identity check before the busy check | 2 |
| I/O BARs sized | 1 |
| an unplaced BAR taken by its raw value | 2 |
| the read-back check left out | 2 |
| a write back or read back that did not complete not refused | 1 |
| a held withdrawal answered `GONE` | 1 |
| a withdrawal in flight answered `GONE` | 2 |
| the install starting a cancelled publication | 9 |
| a reservation over a node not yet released | 27 |
| a taken-over hold counted again | 6 |
| the range with its upper end exclusive | 5 |
| the route serving a bus not walked that no bridge forwards | 2 |
| the route sending a hidden function to the HAL | 1 |
| a sizing write that failed not written back | 1 |
| check 1 without the range | 2 |

The write back or read back copy was first not caught (no case failed only that access); a case where the third read of a register fails was added, and the copy was then caught.

Not caught by a host test, as no host suite builds them: the kernel parts in `src/host/hpnp.c` and `src/host/hbus.c` (the request's dispatch, the publication lock and the table's reservations, a PDO's reuse and its resource lists, the PnP work's run of the queue, the node's install and start, the departure on withdrawal, the walk's split into its two passes, `enumerate` passing over a host PDO's node, `WhNodeRelease`'s clearing of the node pointer, the state answered when the request's own allocation fails, a configuration read short of 256 bytes refused with `CONFIG`), which the build compiles.

## 3. Builds

`src/installer/build_msvc.py nt host vmm w32`, locally, MSVC 6.0 with the Windows 2000 and NT 4.0 DDKs, NASM, JWlink and Open Watcom 2: exit 0, no warning or error in its console output. The tools' own logs (`src/build/msvc-logs/`) hold one warning for `WDMHOST.SYS`, the linker's `LNK4078` (multiple `.data` sections with different attributes), which the same log of the batch build of `dev` before this branch holds too. `WDMHOST.SYS` SHA-256 `8062c9801ae515c5a90179c43f88d825829f2c1310e49f3507b4672b1c361f39`, after the fixes of the reviews of this branch's code (the build of the first commit gave `bf956122f01d895b815457237898846d8eb707a1b8cd1fef73d63466ee7e943a`). `check-imports` (in `make check`): 18 images, 0 failed; no import list changed.

## 4. Not read

No guest. Owed, each an emulator reading (task 4.7-R): on Windows NT 4.0 on QEMU under the driver host, with rdc-usb-windows' `rdcucm.sys` and a USB4 host interface model, an xHCI behind a tunnel published, started, read and withdrawn (rdc-usb-windows' reading 18.5-R1); a hosted driver's configuration read on a bus numbered after the host's start, behind a bridge the walk found; the walk's PDOs started after the walk on Windows NT 3.1, 3.50, 3.51 and 4.0, as before.

## 5. Later starts (question 409)

After the batch's review found that the boot provider's request ran the walk again, the first walk's inventory was added (record 0037, section 3.7). `htree_test` 280 to 306 checks, 0 failures: `WhInvAdd` (the walk's order, each entry's parent bridge, a bridge naming its own bus, a function found again not added twice, a full inventory) and `WhInvMayConfigure` (no bridge driven: every function; a rerun with a running bridge driver on the nearer bridge: what lies behind it left alone, the bridge itself and the rest not; a driver on the farther bridge: everything below it; an index outside and a cycle refused; the walk's real order with a HAL root bus behind a bridge, buses 0 and 2 queued first, the function on bus 2 still behind both bridges; a bus with no bridge in the inventory that the walk did not begin from refused; a full inventory with a function left out refusing every function). Four altered copies run, four caught, by 2 to 4 checks: a driven bridge not looked at, only the nearest bridge looked at, a function found again added twice, the parent not taken (a fifth, the cycle's bound taken out, did not build and was not run). `make check` exit 0, its `check-imports` 18 images, 0 failed; `build_msvc.py nt host vmm w32` exit 0, the same `LNK4078` in the linker's log; `WDMHOST.SYS` SHA-256 `ae7e79cc0d63eaf7ad4835ed8b4f37a5934c7be2ed7ba8a1fc09827329635fe1` (after the checks' fixes: each function's bridges found over the whole inventory, every function refused once the inventory left one out). The kernel part (`matchInventory`, `bridgeDriven`, the first walk's inventory in `walkVisit`, `WhPnpStartAll` walking once) has no host test; the build compiles it. Not read in a guest: the boot provider's request on Windows NT 4.0 with a bridge's driver running.
