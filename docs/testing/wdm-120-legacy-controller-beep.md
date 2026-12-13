# Legacy XP controller and speaker checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0063, section 3.11, specifies one owner for the controller
family, the timer/speaker path, and the crash-resource gate.

## Windows XP SP3 reference

The Windows XP SP3 x86 installation media's `I386/SP3.CAB` has SHA-256
`0342bd87770400b214003e18abb6026adec6d28943cb6e10582557377415256a`.
The inputs used for comparison were:

| Member | SHA-256 |
| --- | --- |
| `hal.dll` | `77263ad2c7b56ca964f6055a21a303bf7f031794a8ab27d251d9d2888fe5cfba` |
| `halacpi.dll` | `a42d3849073b8c17b06122fbbcd91c9c81bda086bb60b7965a79de3a0896ed39` |
| `ntoskrnl.exe` | `6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf` |

Read export addresses with `objdump -p`. Read the PC HAL with
`objdump -d --start-address=0x80018234 --stop-address=0x80018288 hal.dll`
and the ACPI HAL with the corresponding range `0x80016c24` to
`0x80016c78`. Both clear the two speaker-enable bits before testing the
frequency. Zero returns TRUE after clearing them. For nonzero frequency,
the quotient is integer division of 1193167 by the frequency. A quotient
above 65535 returns FALSE with the speaker off. Other quotients, including
zero, reach timer channel 2 and reenable the speaker.

Use `objdump -d` with the same range options on `ntoskrnl.exe` for
`0x43048c` to `0x4304fd`, `0x444dea` to `0x444dfe`,
`0x4f00f2` to `0x4f01ac`, and `0x4a8e07` to `0x4a8e18`.
Creation zeroes the nonpaged controller and inline extension and initializes
the device queue. Allocation calls the routine immediately or queues the
device's wait block. Both immediate and queued calls pass the device's
current IRP, a NULL map-register argument and the driver's context. Both
release the controller only for `DeallocateObject`.
`DeallocateObjectKeepRegisters` is specified for DMA adapters and
leaves the controller held when returned by a controller callback on
this XP build. Deletion drops the controller's object reference.

[Controller allocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioallocatecontroller)
[Controller creation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iocreatecontroller)
[Controller deletion](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iodeletecontroller)
[Allocation actions](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ne-wdm-_io_allocation_action)

`HalAllocateCrashDumpRegisters` (`hal.dll`, `0x80013492` to
`0x80013502`) uses the HAL's preexisting map-register pool. When a free
run cannot be found, it marks a run beginning at the base of that pool,
reusing registers occupied during normal operation. Oversize requests
return NULL. An adapter that needs no map registers also returns NULL.
A crash-time allocation from ordinary pool cannot emulate this.

## Host checks

`make -C src check` runs the VMM, supplement and supplement-publication
tests. The tests cover the speaker byte sequence, stopping, refusal at 18 Hz,
the 19 Hz edge, a normal tone and a zero quotient. All port accesses go
through host mocks. Controller tests cover zero and nonzero extensions,
exhausted pool and overflow, callback argument and IRQL checks, FIFO
handoffs, all three action values, and deletion without callback dispatch.
Publication tests cover both option modes and refusal on a missing or
indeterminate native prerequisite or a partially present or
indeterminate native controller family.

The full `make -C src check` run under WSL exited 0.
The focused host run passed 470 VMM service checks, 2095 WKW120.SYS
checks and 152 WKW120.VXD checks. The MSVC 6 VMM, WKW120.SYS and
WKW120.VXD build groups linked. The six standard VMM images and the
two supplement images passed their existing import allowlists.

The providers are scoped to 95 retail and OSR2, 98 SE, and Me.
The 98 SE and Me controller allocation belongs to the supplement. Those
systems expose no native controller object type, so the supplement's
controller pointer cannot be managed by native generic object-manager
calls. Drivers using the four controller DDIs use the supplement's
queue and lifetime.

The crash-register binding remains held on 95, 98 SE, Me, and NT 3.1.
On 95, the VMM DMA provider allocates bounce pages on demand and has no
preexisting crash-safe pool or shared normal/crash allocation state.
On 98 SE, Me, and NT 3.1, the native HAL owns the adapter's map-register
pool, and its export catalogue provides neither the crash reservation
nor another exported operation with its crash-time guarantees. The
presence of a dump writer is independent of this reservation contract.
Guest runs and physical speaker output are outside these host checks.

