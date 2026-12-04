# 0077. Early NT host common-buffer reserve

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), the independent read-only review of the reserve (its findings are applied in sections 2 and 3) and the independent check of the branch agreeing, as it stood on branch `wt/nt35start` when it was submitted for merge into `dev`.

**Roadmap:** tasks 4.6 and 4.6-R. This record extends [0003](0003-wdmhost-bus-drivers.md), section 3.10.

## 1. Existing path and evidence

Disassembly of the local Windows NT 3.5 x86 `HAL.DLL`, RVAs `0x2E0E` through `0x2EC8`, shows `HalAllocateCommonBuffer` calling `MmAllocateContiguousMemory` with highest physical address `0x00FFFFFF`. `Dma32BitAddresses` does not raise the limit. The NT 3.1 HAL has the same ceiling and succeeded in the reading in record 0003. The NT 3.51 HAL honours the 32-bit master flag.

The existing [bus driver readings](../testing/wdmhost-bus-drivers.md) record the second controller failing to allocate its 409600-byte buffer on NT 3.5. The following single QEMU readings of the existing host show the first controller can fail at the same allocation. The identities are the SHA-256 hashes of the supplied `debugcon1.log` captures.

| QEMU run | Capture SHA-256 | Observation |
|---|---|---|
| NT 3.5, 64 MB, `fe95nt-nt31-c35-r3` | `528c2f9f01baf48d31206718287e06a6fb508405e33275c2f127badae7ae1eff` | HAL returns NULL for 409600 bytes (100 pages). Start returns `STATUS_INSUFFICIENT_RESOURCES` (`0xC000009A`). |
| NT 3.5, 64 MB, `b64` | `53fe3490d067a748634f252764d7321e3f745ad4b4c0c58086a94c2ec9e22b29` | Same allocation and start failure. |
| NT 3.5, 128 MB, `m128` | `063f39029abe7a47bf9be215a5333751da4e1eb51ed7da45f12967831acc5748` | HAL returns logical address `0x535000` for the same request. The controller starts. |

A first single NT 3.5 QEMU reading with 64 MB, using the first fallback build, showed the HAL return NULL for 409600 bytes and the host log `common buffer path failed`. A second single reading (`c35-fix2`, `debugcon1.log` SHA-256 `59be181f7ed8907a6d56327e11cfd9ab60353b89b966e2aead3c27ebfed9bb0a`) identified the failing call: `MmAllocateContiguousMemory` also returned NULL when given the 4 GiB ceiling. The 16 MiB ceiling alone therefore does not explain the failure. The working explanation is that by controller start a 100-page run is unavailable after the host has mapped about 2.5 MiB of images in nonpaged pool (`src/host/hload.c`, `WhAlloc(NonPagedPool, imageSize)`). The NT 3.5 128 MB reading above and the reported NT 3.1 64 MB reading of the same package at logical address `0x4AA000` both succeeded.

## 2. Reserve, allocation and free

During `DriverEntry`, once the kernel is identified and before any hosted image is loaded, attempt the reserve on every NT 3.1 and 3.5 host. This covers controllers matched by hardware ID, controllers behind bridges outside the initial PCI inventory, and later arrivals. The cost on those kernels is up to 1 MiB of nonpaged contiguous memory for the host's lifetime. NT 3.51 and 4.0 keep the HAL path.

Try one block at 1 MiB, then 768 KiB, then 512 KiB with `MmAllocateContiguousMemory` and highest physical address `0xFFFFFFFF`. Log each failure and the size and address of a successful reserve. A failed reserve leaves the host running with the HAL path. A failed host start releases the reserve with `MmFreeContiguousMemory`. A successful host load retains the block for its lifetime. `WDMHOST.SYS` has no native unload callback (record 0048). A host teardown that has drained its DMA clients can release the block through the same release routine.

Call the HAL first with the existing arguments. Initialise the temporary logical address to all ones and log the returned pointer, logical address and requested page count. After NULL, try only the reserve. The request must be nonempty and at PASSIVE_LEVEL and the normalised HAL description must set both `Master` and `Dma32BitAddresses`. The host sets the latter for every master, including one that declares only `Dma64BitAddresses`. Slave DMA and masters with apertures narrower than 32 bits stay on the HAL path. The legacy `DEVICE_DESCRIPTION` encodes a narrow aperture with both address capability flags clear. Preserve that information before normalising the HAL description, just as the stream class clears `Dma32BitAddresses` when its separate miniport description specifies `Dma24BitAddresses`. The HAL adapter is opaque, so the host uses the width it records from the normalised description and the original aperture declaration. [Microsoft DEVICE_DESCRIPTION reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_device_description). The call level follows the [source interface](../using/source-interface.md), under "Native NT common-buffer DMA".

Initialise the spin lock before publishing the reserve. Round the length to pages and claim the first free run in a spin-lock-protected bitmap. Use `MmGetPhysicalAddress` to get the logical address and verify page alignment, successive physical page addresses and the below-4-GiB span. Return refused runs to the bitmap. Zero the requested bytes before returning. Log the path, the eligibility fields when skipped, an absent reserve, a request with no free run, and the address and page index when span validation fails.

For a pointer inside the reserve, release its run to the bitmap only if the pointer is at the start of a live run and the length exactly matches the original request. Log a mismatched free and leave the run allocated. Pass other buffers to `HalFreeCommonBuffer`. The [system-start import reading](../testing/host-at-system-start.md) checked the WDMHOST imports against NT 3.1 through 4.0. The three memory routines already appear in the WDMHOST import allowlist. The adapter's transfer and map-register operations keep using the HAL.

## 3. Tests

In `make check`, fake reserve creation and its size retries, the kernel gate and lock initialisation, HAL and reserve success, first fit and reuse, zeroing, HAL buffers at both reserve boundaries, mixed HAL and reserve free ordering, mismatched lengths, exhaustion, reserve release on cleanup, slave DMA, narrow masters, and rejection of an unaligned, high or noncontiguous span. Check the import list of the rebuilt host.

The guest readings are in section 4. Removal and restart are read as the rig reads them (no node on `rdcuxhci` after the restart); a leak check of the reserve is not made.

## 4. Readings with the reserve

Single QEMU readings with `WDMHOST.SYS` built from the reviewed source (SHA-256 `634dc753224942cb99bb99c0f7bc19f3a41357ecda193e2b02e8feb5b634bbf9`), the installer package on the NT 3.1 and NT 3.5 test bases, one xHCI controller with a keyboard. Each identity below is the SHA-256 of the run's `debugcon1.log`. Only the DMA result is claimed.

| QEMU run | Capture SHA-256 | Observation |
|---|---|---|
| NT 3.5, 64 MB, console (`c35-fix4`) | `5094a7074fdd88275440e32c5a386f769a914d8194565774c66be4fb305e5c8c` | Reserve of 1048576 bytes taken before the first image loaded. HAL returns NULL for 409600 bytes (100 pages); the reserve serves it (logical `0x4b5000`); the 4608-byte buffer comes from the HAL. Controller, root hub and keyboard started. |
| NT 3.5, 64 MB, window (`w35-fix4`) | `3ac08d70e92a9482abaf065f83f1b78b75d683d493366cc191d9a46817e06b1d` | The same sequence (logical `0x4b3000`). |
| NT 3.1, 64 MB, console (`c31-fix4`) | `4d3488266391d6b04c4db23505658485859a7eee03f9dc3015ecc684a4efafe5` | Reserve taken. The 409600-byte buffer is served by the reserve (logical `0x652000`) and the controller, root hub and keyboard start. |
| NT 3.1, 64 MB, window (`w31-fix4`) | `bc6e46d9b6649ee809742eb2a577f611784f9dea6a5b6cc79e6ba51ad0ca5d4e` | The same (logical `0x68e000`). |
| NT 3.5, 128 MB, console (`c35-r128`) | `e35c503e68cd723e64b7661b00cb90b2728af2955f3bfbd7831f139022affff3` | Reserve taken, and the HAL then returns both buffers itself (409600 bytes at logical `0x435000`), so reserve and HAL success coexist; the controller, root hub and keyboard started. |
| NT 3.51, 64 MB, window route with keys (`c351-fix4e`; the fe95nt j2k leg and its older package) | `0d1c8c26f0a400d057ecb14e9172c2e5f5ec0dbd3dc81d7ae49a90b72a63f7c9` | Kernel 3.51: no reserve taken (the gate is NT 3.1 and 3.5 only). The HAL serves both buffers (409600 bytes at logical `0x31c000`, 4608 bytes at `0x469000`). Controller, root hub and keyboard started; no check of this run failed. NT 4.0 is not read. |

In every run above the controller, root hub and keyboard started in the host's tree, and after the restart the host's start and tree answered and no node was on `rdcuxhci`. The runs are not claimed as passes overall: in each NT 3.1 and NT 3.5 run the same 13 or 14 registry and install-record checks of the rig failed (the host's service key and the drivers' keys, the install folder value and the key read after removal). They are unrelated to DMA, fail alike on both systems, and are not investigated here. The reserve is not freed at host unload (the host has no unload callback), so removal and restart read here shows no leak check for it.

## 5. Regression read after the merge: a second REMOVE of a failed child (not the reserve)

After the reserve merged, NT 4.0 and NT 3.51 guests with the USB 2.0 controller set (EHCI plus three UHCI companions, one keyboard) bugchecked in about half of the runs (STOP 0x1E, C0000005, inside the kernel's IoDeleteDevice), with the `WDMHOST.SYS` of the merged tree (SHA-256 `634dc753224942cb99bb99c0f7bc19f3a41357ecda193e2b02e8feb5b634bbf9`). It is not the reserve: the reserve is not taken on NT 3.51 and 4.0, and builds of the tree before the reserve commits failed the same way.

**Cause.** The keyboard's port is handed from the EHCI to its companion while the keyboard child is starting. When that makes the function driver's start fail, `WhNodeStart` marks the node failed and sends the final REMOVE; the bus then stops reporting the child, and `depart` reached `removeAll`, which sent a second REMOVE through a stack whose devices were already deleted (the kernel then deleted an unlinked device object). Whether the handover lands before or after the child's start is a matter of timing, so a build passes or fails by chance; the same source passed in some runs. `hbus.c` was unchanged between the earlier passing build and the failing builds.

**Bisect (single readings, NT 4.0 ICH9, console).** Earlier WDMHOST (SHA-256 `b7d461083f2d1ef4a4e2d9442e6d52fda04bb3f0de4b8808595eb8e2e946b77d`, built from `4da3557c`, host sources identical at `152b90c5`): pass (on the second box). `e517089c` (hash starts `5051f32a`): pass. `98392008` (starts `feeb2988`): bugcheck. `777f542f` (starts `b29fa952`): pass. The merged tree: bugcheck on NT 4.0 and NT 3.51. The same trace line sequence (child AddDevice succeeds, start returns not-ready, port handed to companion, child gone, then the stop) is in the failing captures; the passing captures have the handover before the child is created.

**Fix.** `WH_NODE.RemoveComplete`: set by `finalRemove` when the REMOVE completed and no unload membership still needs one, cleared when `buildStack` builds a new stack; `finalRemove` returns at once for a node already removed, so the second tell-gone and second REMOVE do not happen; the attachment chain of a removed node is not walked (lookups, open-handle count, surprise removal); the "remove" log line moves into `finalRemove`. Test: `src/qa/hbus_remove_test.c` with `hbus_remove_test.py` (five scenarios over a simulated PDO and stack; two altered copies, "repeat REMOVE (guard removed)" and "accept an incomplete REMOVE", are caught; the original `hbus.c` fails the duplicate-REMOVE check). `htree_test` and `hunload_test` pass.

**Readings with the fix** (`WDMHOST.SYS` SHA-256 `0a5b779791e22cdb4a5d4f270343134c4b430d792da98abdcc6cbb349e8d594b`; single QEMU readings, local box): NT 4.0 ICH9 five runs pass, NT 3.51 ICH9 one run passes, NT 4.0 OHCI passes, NT 3.5 and NT 3.1 take the reserve and start the xHCI controller (NT 3.5: reserve 1048576 bytes, buffer served from it) with every rig check passing. In none of these runs did the child's start fail, so the failed-start path is proven by the host test only; no guest run hit the race after the fix; the bugcheck was seen three times before it.
