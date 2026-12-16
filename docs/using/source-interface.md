# The source interface and the optional modules

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md: the sections "Source interface", "Native NT SCSI miniports", "Native NT common-buffer DMA", "Native NT line interrupts", "PortCls on native NT", "Kernel Streaming on native NT" and "Native USB descriptor helpers". The wording is unchanged. Wording approval is recorded in roadmap question 566.

## Source interface

The same PCI function-driver source builds for NT and VMM. It shows device-start and power requests, a removal lock and I/O against an assigned resource. `src/installer/build_msvc.py` compiles this file into the NT images and, with the VMM rules of `src/mk/v95.mk` and `src/mk/w3x.mk`, into the VMM images, with the appropriate declarations. The NT output is a native SYS. Enhanced-mode Windows uses the VxD output. [PCI function-driver example](../../src/kernel/pci_device.c) - [Build rules](../../src/installer/build_msvc.py)

`src/include/wdm_bitmap.h` maps the following WDM names to the kit's statically linked symbols. Define `WK_NATIVE_TYPES` before including the header in a WDM driver to use the DDK's type declarations. Link the x86 COFF archive for your backend, or compile `src/kernel/bitmap.c` into the driver. Keep the bitmap buffer DWORD-aligned and supply in-range indices to the update and count operations.

| Operation | Available functions |
| --- | --- |
| Initialize, read and modify | RtlInitializeBitMap, RtlTestBit, RtlSetBit, RtlClearBit, RtlSetBits, RtlClearBits, RtlSetAllBits, RtlClearAllBits |
| Test and count ranges | RtlAreBitsSet, RtlAreBitsClear, RtlNumberOfSetBits, RtlNumberOfClearBits, RtlNumberOfSetBitsInRange, RtlNumberOfClearBitsInRange |
| Locate and claim bits | RtlFindSetBits, RtlFindClearBits, RtlFindClearBitsAndSet, RtlFindSetBitsAndClear |
| Enumerate clear runs | RtlFindNextForwardRunClear, RtlFindLastBackwardRunClear, RtlFindFirstRunClear, RtlFindLongestRunClear, RtlFindClearRuns |
| Scan integers | RtlFindLeastSignificantBit, RtlFindMostSignificantBit, RtlNumberOfSetBitsUlongPtr |

Include `src/include/wdm_csq.h` after the DDK declarations. Link `sdk/winwdm.lib` from the kit for a native NT driver or `sdk/winwdm-vmm.lib` from the kit for the enhanced-mode VMM backend. The two archives provide the same 37 source-level routines using their host's synchronization primitives. The six queue routines are `IoCsqInitialize`, `IoCsqInitializeEx`, `IoCsqInsertIrp`, `IoCsqInsertIrpEx`, `IoCsqRemoveIrp` and `IoCsqRemoveNextIrp`. The queue uses the driver's locking callbacks. Cancellation and dequeue compete for ownership of each IRP.

The software driver attaches an unnamed filter to its named base device. Both layers handle live I/O. The base sets one reply bit and the filter's completion routine sets the second bit while unwinding the IRP. The asynchronous path arms a cancel routine and returns `STATUS_PENDING`. NT completes requests on a system thread. The VMM completes them in a scheduled global event. The Win16 protected-mode API and the synchronous Win9x device-control entry point wait on a VMM semaphore for deferred work. NT also accepts overlapped I/O. The VMM backend uses locked system pages for variable-sized devices and extensions, per-request completion data and uncharged IRPs with 1 to 126 stack locations. On NT the I/O manager owns the underlying allocation. Include `wdm_remove_lock.h` for the four removal operations and `wdm_irp.h` for `IoReuseIrp`. Device removal closes admission to new I/O and waits for earlier requests to release their locks.

### Native NT SCSI miniports

Source-built x86 SCSI miniports can call `WkScsiPortInitialize` from DriverEntry. Include the NT DDK, `srb.h` and then `src/include/wdm_scsi.h`. Link `sdk/winwdm.lib` from the kit and the platform SCSIPORT import library. The helper chooses a 64-byte descriptor for ISA, EISA, Micro Channel or internal adapters when their extended fields are unused. It retains the 76-byte layout for PCI matching, preserves an active adapter-control callback and passes unfamiliar descriptor sizes to the system unchanged. It leaves the caller's original descriptor intact.

Existing vendor binaries continue to use the functions named in their import tables. [Microsoft miniport registration interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/srb/nf-srb-scsiportinitialize)

### Native NT common-buffer DMA

An x86 NT bus-master driver can obtain an adapter from the system HAL and pass it to `WkDmaAllocateCommonBuffer`. Include `ntddk.h` and `src/include/wdm_dma.h`, link `sdk/winwdm.lib` from the kit and the HAL import library, and initialize a `WK_DMA_COMMON_BUFFER` to zero. Supply the transfer length, the highest bus address the hardware accepts and the cache setting. A successful allocation returns the CPU address and the device-visible logical address. The helper checks the full address range. Call at PASSIVE_LEVEL, stop device DMA before freeing, and release with `WkDmaFreeCommonBuffer`. The driver owns synchronization for its buffer.

This interface supports source-built common-buffer users. Scatter/gather DMA and the general WDM `IoGetDmaAdapter` interface remain open. [DMA driver example](../../src/qa/edu_dma.c)

### Native NT line interrupts

Source-built x86 NT drivers can call `IoConnectInterruptEx` and `IoDisconnectInterruptEx` for a fully specified hardware interrupt. Include `src/include/wdm_interrupt.h` after the DDK and link `sdk/winwdm.lib` from the kit. At PASSIVE_LEVEL, supply the device object, translated vector, IRQLs, affinity, sharing mode and resident interrupt service routine with `Version = CONNECT_FULLY_SPECIFIED`. Keep the service routine and its context resident until the device has stopped generating interrupts and disconnection completes. Other connection types return `STATUS_NOT_SUPPORTED` and the supported version.

[Driver and source-level interface](../../src/kernel/interrupt.c)

### Processor affinity under the host

A hosted driver on NT 3.1 to 4.0 may resolve the standard names `KeSetSystemAffinityThread`, `KeQueryActiveProcessors` and `KeGetCurrentProcessorNumber` through `MmGetSystemRoutineAddress`. They supply real affinity and processor information for one processor and for several. The host exports no private word for these routines (design record 0045, sections 3.3 and 3.9).

Call `KeSetSystemAffinityThread` at `PASSIVE_LEVEL` on a dedicated thread that is bound and never reverted, with a non-empty mask of active processors. With several processors the host uses `ZwSetInformationThread` and checks arrival with at most 16 waits. A missing or failed system service, or exhausted arrival loop, is logged and leaves affinity unspecified; above `PASSIVE_LEVEL` it does nothing. The method overwrites the thread's own affinity and supplies no revert. After binding, check `KeGetCurrentProcessorNumber` at `DISPATCH_LEVEL` to confirm arrival on the target processor. `KeQueryActiveProcessors` supplies the active mask; msi4nt requires that mask to equal 1 for PIC mode and performs its own HAL, local APIC and line checks.

The host clears `OBJ_KERNEL_HANDLE` on a copy for `PsCreateSystemThread`, `ZwOpenKey` and `ZwCreateKey` on these systems. Handles belong to the current process; the caller must arrange a safe process context for creating, using and closing them. The host provides no System-process assurance.

### Native driver loading from a hosted NT driver

Wording approval is recorded in roadmap question 566.

A driver hosted by WDMHOST.SYS on NT 3.1 to 4.0 can import
`ntoskrnl.exe!ZwLoadDriver` by name. WDMHOST resolves the running kernel's
export and binds the import to its address. At the WDM 6.00 level the
import binds the host's routine, which goes to the system's for every
service except a registered KMDF library's, apart from the refusals listed in
[Approximate WDM names](approximate-apis.md).
Use the DDK declaration and the
NT kernel import library. Call at PASSIVE_LEVEL from a kernel system thread
with the full Unicode registry path of the installed driver service.
WINWDM.386 binds the same import for a shared image and returns
STATUS_NOT_IMPLEMENTED if called.
[Design record 0055](../design/0055-hosted-zwloaddriver.md) records the contract and ABI sources.

### PortCls on native NT

The optional x86 driver `nt3-4/audio/PORTCLS.SYS` provides `PcGetTimeInterval`, `PcNewInterruptSync`, `PcNewResourceList` and `PcNewResourceSublist`. The resource objects copy raw and translated descriptors, preserve their association, and support bounded sublists.

### Kernel Streaming on native NT

The optional x86 module `nt3-4/audio/KS.SYS` implements seven static pin queries through `KsPinPropertyHandler` and three topology queries through `KsTopologyPropertyHandler`. A driver can query pin count, direction, communication type, category, interfaces, media and supported data ranges. The topology handler returns categories, node types and directed connections. Both handlers receive the captured property and system-mapped output from their caller. They report the required buffer size and leave IRP completion to the caller. Extended data ranges retain their format bytes and eight-byte alignment. Attribute lists, localized names and dynamic pin queries remain unsupported.

`KsPinDataIntersection` matches a caller's ordered data ranges to the selected pin descriptor and invokes the minidriver's x86 callback. Attribute lists remain unsupported. [Microsoft KS intersection contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspindataintersection)

The native `KsCreatePin` and `KsValidateConnectRequest` implementations open a pin relative to a filter handle and validate the interface, medium, communication type and format.

General packet capture and queuing, the PortCls Wave and Topology ports, adapter registration, hardware playback on pre-WDM NT and a Win3.x/Win95 PE loader equivalent to NTKERN remain open. Use the optional class modules on a native NT test disk without an existing provider of the same name.

### Native USB descriptor helpers

`nt3-4/usb/USBD.SYS` is an experimental x86 NT module for parsing USB configuration descriptors and constructing select-configuration requests. The kit provides it in `nt3-4/usb/` for manual installation.

## Debug print filters

WINWDM, WDMHOST and the Windows 98-family supplement read
`HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Debug Print Filter`
when they start. Use DWORD values named for the XP debug components,
such as `IHVDRIVER` or `IHVNETWORK`. The `WIN2000` value supplies bits
shared across components. With no values set, only the error bit is
enabled by the shared mask. The debugger print calls with component
`0xffffffff` bypass filtering, and changes by `DbgSetDebugFilterState`
apply to the current session.
