# 0005 - NT 4.0 and NT 3.51: the driver host blue-screens on a second REMOVE of a failed hosted child

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in `dev` by `WH_NODE.RemoveComplete` (branch commit `5ae2677d`, merged as `b69b7ee1`). The failed-start path itself is proven by the host test only; no guest run hit the race after the fix. The NT 4.0 and NT 3.51 readings are single QEMU readings (emulator; not read on a real machine).

## On what

NT 4.0 and NT 3.51 in QEMU with an Intel ICH9 USB 2.0 controller set (an EHCI controller with three UHCI companions and one keyboard), hosted by `WDMHOST.SYS`. The `WDMHOST.SYS` of the merged tree before the fix has SHA-256 `634dc753224942cb99bb99c0f7bc19f3a41357ecda193e2b02e8feb5b634bbf9` (design record 0077, section 5).

## What was observed

The host blue-screened during the host start with `STOP 0x0000001E (0xC0000005, ...)`, the exception inside the kernel's `IoDeleteDevice`. It came in about half of the runs, and the same source passed in others, so a build passes or fails by chance. Three guestq jobs read it before the fix (queue logs under `E:/rdc-usb-scratch/guestq/logs/`, results under `failed/`; each log says "GUEST STOPPED during the command: blue screen" and the rig checks after it fail):

- `fe95nt-fin-c1-r3` (NT 4.0 ICH9): `STOP 0x0000001E (0xC0000005,0x80160882,0x00000000,0x0000000C)`, exit 3, 156 s.
- `fe95nt-fin-c3-r3` (NT 3.51 ICH9): `STOP 0x0000001E (0xC0000005,0x8015224F,0x00000000,0x0000000C)`, exit 3, 333 s.
- `wdmreg-bis-98392008-c1-r1` (NT 4.0 ICH9, `WDMHOST` built at `98392008`, the bisect reading): `STOP 0x0000001E (0xC0000005,0x80160882,0x00000000,0x0000000C)`, exit 3, 154 s.

## Cause

A latent race in `src/host/hbus.c`, not the common-buffer reserve (the reserve is not taken on NT 3.51 and 4.0, and builds from before the reserve commits failed the same way; `hbus.c` was unchanged between the passing and the failing builds). The keyboard's port is handed from the EHCI controller to its UHCI companion while the keyboard child is starting. When that makes the function driver's start fail, `WhNodeStart` sends the final REMOVE and leaves the node failed; the bus then stops reporting the child, and `depart` reaches `removeAll`, which sent a second REMOVE through a stack whose devices were already deleted, so the kernel deleted an unlinked device object. Whether the handover lands before or after the child's start is a matter of timing; the passing captures have the handover before the child is created (design record 0077, section 5).

## Fix

`WH_NODE.RemoveComplete`: set by `finalRemove` when the REMOVE completed and no unload membership still needs one, cleared when `buildStack` builds a new stack. `finalRemove` returns at once for a node already removed, so a second tell-gone and a second REMOVE do not happen, and the attachment chain of a removed node is not walked. Host test `src/qa/hbus_remove_test.c` with `hbus_remove_test.py` (five scenarios; two altered copies are caught, and the original `hbus.c` fails the duplicate-REMOVE check). Described in design record 0077, section 5; merged into `dev` as `b69b7ee1`.

## Readings after the fix

`WDMHOST.SYS` SHA-256 `0a5b779791e22cdb4a5d4f270343134c4b430d792da98abdcc6cbb349e8d594b` (record 0077, section 5). Jobs `wdmreg-fix-*` that ended `done`, exit 0 (results under `E:/rdc-usb-scratch/guestq/done/`):

- NT 4.0 ICH9, five runs: `wdmreg-fix-c1-r1`, `-c1-r3`, `-c1-r4`, `-c1-r5`, `-c1-r6`.
- NT 3.51 ICH9, one run: `wdmreg-fix-c3-r2`.
- NT 4.0 OHCI: `wdmreg-fix-c2-r1`.
- NT 3.5: `wdmreg-fix-j3-r1`. NT 3.1: `wdmreg-fix-j4-r2`.

Three other `wdmreg-fix-*` jobs (`-c1-r2`, `-c3-r1`, `-j4-r1`) ended `failed` with exit -1 after 0 s on the second box, before any guest ran; they are not readings, and the reruns above replaced them.

## Not known

No guest run after the fix had the child's start fail, so the failed-start path is proven by the host test only. The fe95nt lane's reruns `fe95nt-fix-c1-a`, `-c1-b`, `-c1-c` and `-c3-a` were pending when this was written; their results are not recorded here.
