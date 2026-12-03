# 0077. Early NT host common-buffer reserve

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: pending independent review.

**Roadmap:** tasks 4.6 and 4.6-R. This record extends [0003](0003-wdmhost-bus-drivers.md), section 3.10.

## 1. Existing path and evidence

Codex disassembly of the local Windows NT 3.5 x86 `HAL.DLL`, RVAs `0x2E0E` through `0x2EC8`, shows `HalAllocateCommonBuffer` calling `MmAllocateContiguousMemory` with highest physical address `0x00FFFFFF`. `Dma32BitAddresses` does not raise the limit. The NT 3.1 HAL has the same ceiling and succeeded in the reading in record 0003. The NT 3.51 HAL honours the 32-bit master flag.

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

Repeat the NT 3.5 QEMU runs at 64 MB and 128 MB. Check the reserve acquisition before hosted image loading, the allocation trace, controller start, USB enumeration, removal and restart. Check the same package on NT 3.1 at 64 MB and confirm the HAL-only path on NT 3.51 and 4.0. The early reserve has no guest reading yet.
