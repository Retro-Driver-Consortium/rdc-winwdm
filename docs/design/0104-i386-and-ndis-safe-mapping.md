# 0104 - Intel386 interlocked operations and safe NDIS buffer mapping

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed after independent design review under the maintainers' blanket decision.

## Interlocked operations

XP SP3 x86 ntoskrnl.exe (5.1.2600.5512, SHA-256 6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf) returns the full new value from InterlockedIncrement and InterlockedDecrement (RVAs 0xbea8 and 0xbeb4) and the old value from InterlockedCompareExchange and InterlockedExchangeAdd (RVAs 0xbec0 and 0xbf04). XP SP3 NDIS.SYS (5.1.2600.5512, SHA-256 fe0dcb728471465b39a42a7511f4133021fba5df88f88bcb5fe2ff34cfd713f9) increments its cancel counter with LOCK XADD and returns its low byte (RVA 0x15b9). WINWDM keeps the nonzero cancel-id sequence of record 0043.

Share the writable EFLAGS.AC probe already used by the NT page-cache code. Sample once at initialization in WDMHOST and WKNDIS. Keep the lock-prefixed instructions on 486 and later. On a single 386, save flags, mask interrupts, perform the update and restore the saved flags. On a 386 with any other processor count, WDMHOST refuses the four named imports through the NT kernel or HAL namespaces and logs the refusal once. WDMHOST refuses to bind WKNDIS before mapping it. WKNDIS initialization also refuses that configuration because it exports interlocked updates to caller-owned variables. InterlockedExchange uses the 386-compatible XCHG. A private lock could serialize the private cancel counter but could not synchronize caller-owned variables with legacy kernel interlocked operations.

## Safe NDIS mapping

The XP DDK ndis.h query and first-buffer macros (lines 7871 and 7917) read byte counts independently of mapping. The first-buffer macro maps only the head. XP SP3 NDIS.SYS query at RVA 0x3f40 agrees, including a NULL address-output pointer. Its copy at RVA 0x3bca maps the destination and source with the supplied priority and reports its running byte count at RVA 0x3d78 after a later mapping fails. Failure before copying gives zero. The XP DDK network.chm topic NdisCopyFromPacketToPacketSafe (103ndisx_2ulu.htm) specifies the actual byte count under low resources. Both routines use MmMapLockedPagesSpecifyCache with KernelMode, MmCached, NULL base and BugCheckOnFailure clear for a buffer that needs a mapping.

WKNDIS uses that mapper through either WDMHOST or WINWDM.386. The legacy mappers on both hosted paths have no priority-aware reservation policy. WKN51's Windows 2000 stubs and the native Me library use the system's NdisQueryBufferSafe. The routed Me stub takes that same function from the selected Me library through its existing native probe interface. Native 98 FE and SE do not export either safe mapping routine. Their NdisQueryBuffer maps nothing: it returns the buffer's existing virtual address and length and cannot fail, so the shared library and the SE routed stub use it and give the address XP's safe query gives for a buffer that maps. Lengths of the other buffers come from NdisQueryBufferOffset, which does not assume the NT MDL layout.

Non-Safe NDIS entry points keep their mapping behavior. Host tests cover the CPU decision, interrupt-state restoration and exact arithmetic, plus mapping calls, returned lengths, priority, first failure and partial copies on a later failure. Build and import-check all affected images, including the native NDIS supplements.
