# 0211 - The lists of driver imports, and a hosted direct transfer's MDL

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

## 1. The lists of driver imports

[`wdm-driver-imports`](../testing/wdm-driver-imports) holds what the import tables of 30 third-party drivers name: the images by package path, source commit and SHA-256, their imports, and two tables written from those and the [full WDM surface](../testing/wdm-full-surface.md) by `src/qa/wdm_driver_imports.py`. The driver files are not tracked. `make check` runs its `check`, which fails when a table is not what the lists and the surface tables give. It needs no driver file.

## 2. The MDL of a hosted direct transfer

On Windows 95, `ZwReadFile` and `ZwWriteFile` to a hosted device with `DO_DIRECT_IO` make an IRP and an MDL for each call (`vxd_file.c`, `hostedRequest`). The request was freed and the MDL was not: 28 bytes for the MDL and 4 for each page of the buffer, and the pool's own header of up to 15, lost on each call.

**Change.** After the request is waited for, its MDL is taken off the head of `Irp->MdlAddress` and freed, as Windows frees it at completion. It is left as before where the driver freed it or took it out of that place. The request's block is watched to its free (`WkPoolOwn`), so a later allocation at the same address is not taken for it, and no other MDL of the chain is read. A driver that freed it with `ExFreePool` counts too.

**What could change for a driver.** One that keeps the MDL's address, completes the request with the MDL still attached and frees it later now frees a pool block a second time. Such a driver stops Windows, which frees that MDL itself. On Windows 95 here the pool does not catch it: `WkPoolFree` passes an address it does not hold to the VMM's `_HeapFree` unchanged, and what `_HeapFree` then does has not been read. Where the block was given out again meanwhile, the second free frees the new owner's block.

**Tests.** `src/qa/vmm_file_test.c`: a read and a write leave no block, and a driver that frees the MDL, puts its own at the same address or chains one behind it keeps what it had before; and a driver that takes the MDL out of the request and frees it after the read finds it whole, whether the read ends at once, later, with an error or cancelled. `src/qa/vmm_file_alter.py` holds the altered copy that frees it all the same. `src/qa/vmm_mem_test.c`: the watch ends with the block.
