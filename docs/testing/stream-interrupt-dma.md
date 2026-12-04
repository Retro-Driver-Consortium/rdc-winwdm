# Stream class interrupt and DMA checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The host checks exercise the proposed interrupt and DMA amendment in
[design record 0033](../design/0033-stream-class-library.md#33-starting-stopping-removal-and-power).
The stream kernel test uses the class code over a simulated interrupt line and
DMA adapter. It checks translated interrupt configuration, claims and
shared-line refusals, Dispatch, Low, LowToHigh and High, and completion outside
the ISR. It checks common-buffer offset translation, physical page and
scatter-gather element counts, split mappings, read bounce copyback and cleanup
after partial mapping and failed initialization. The VMM DMA test exercises
the backend's constrained mappings and resource cleanup. The stream kernel
test passed 5766 checks, the core test passed 937, and the VMM DMA test
reported no leaked resources.

The build compiles the Windows 2000 DDK layout checks with MSVC 6.0.
`STREAM.SYS` is one image for both backends. The NT host returns the legacy
HAL handle owned by its WDM adapter. The VMM gives both adapter interfaces on
one object. The import lists cover the class and both guest fixture images.

## Guest readings owed (task 5.6-R)

`WKSTRMD.SYS` uses the Windows 2000 DDK stream miniport interface. It runs
on the QEMU edu PCI device and stages DMA from the class's common buffer
into the device, then back into the stream's scatter-gather mappings.
Each half raises INTx. The minidriver requests a 24-bit address limit, counts
completions in both directions, and logs mapping and callback faults.
The Windows 95 OSR2 leg uses `WKSTRDC.SYS` to open a relative pin, read and
verify six patterned samples, and close. The NT 3.1, 3.50, 3.51 and 4.0 legs
use `STRMTEST.EXE` to verify single- and multi-header reads, a short read and
the buffer guards. The legs require matching interrupt counts and successful
device removal. Guest media have been prepared. The emulator readings are
owed.
