# FSD request builders on the driver host

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record covers the WDMHOST fix in design record 0005, section 3.9.

## Kernel inspection

Read the x86 `I386` kernels from the Workstation installation media,
expanding the compressed files where needed. Locate the two FSD request
builders by PE export name. Read the synchronous builder's call to the
asynchronous builder and its event and thread-queue setup after that call.
In the asynchronous builder, trace the major-function branches, the
device-flag branches, and the copy into the next stack location.

| NT version | Image | SHA-256 |
|---|---|---|
| 3.10.511.1 | NTOSKRNL.EXE | `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f` |
| 3.10.511.1 | NTKRNLMP.EXE | `7848c8e6dc7348ff1cb121b9f638fd9d0a5b5b0bc19c94ad618d9d6cd766dbaf` |
| 3.50.807 | NTOSKRNL.EXE | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` |
| 3.50.807 | NTKRNLMP.EXE | `7f14444861ff70d7998b351d3f570889d8b1425997398871a785e2b3a6c7a0be` |
| 3.51.1057.1 | NTOSKRNL.EXE | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` |
| 3.51.1057.1 | NTKRNLMP.EXE | `4e8a5b5e3c61bf6cd04cf31a6b0df3a2da784bcaeaa2cfafc7aa72718c9bc4dd` |
| 4.00.1381 SP1 | NTOSKRNL.EXE | `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af` |
| 4.00.1381 SP1 | NTKRNLMP.EXE | `5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1` |

All eight export both names. Flush and shutdown branch past the buffer and
offset handling. PnP and power can reach a zero-byte pool allocation or
call `IoAllocateMdl` with the original buffer and length, followed by
`MmProbeAndLockPages` if allocation succeeds. The subsequent offset copy
reads both words from the supplied pointer. This is a static reading.

## Build and checks

- `hfsdpure_test` ran on the Windows build host with the C11 and strict
  warning flags of its make rule. All 30 checks passed.
- `src/qa/host_resolve.py` classified both kernel imports of a hosted
  image as supplied by the host on each of the four NT versions.
- The `host` build group in `docs/build.md` produced `WDMHOST.SYS`.
  The import allowlist check passed for all 107 imports. The two FSD
  builders were the added imports.
- Of the 87 C host test targets attempted with the native Windows compiler,
  48 passed, including the 30-check FSD test. The other targets hit build
  errors or lacked the 32-bit C runtime, and the rundown test timed out.
  The Linux test environment was unavailable.
- The repository text and shared-list checks passed.

## Zero-length buffer handling

- The native `hfsdpure_test` passed all 54 checks, including PnP and power
  requests with a non-NULL buffer and zero length.
- `wdm_level_surface.py cover` and `resolve` regenerated both FSD builder
  rows using the XP and Windows 2000 DDK libraries and all four systems'
  export files. The host supplies both names on every listed NT release.
  The surface self-test passed with a writable scratch directory, and
  `levelcheck` passed for all 466 names.
- The MSVC 6.0 host build and the import allowlist check passed again.
  `WDMHOST.SYS` has 107 imports. The text and list checks passed.

## Guest readings

Single emulator readings on Windows NT 4.0 SP1 (`halmps`, 2 CPUs) and
Windows NT 3.51 (Standard PC HAL) used the unchanged msi4nt 1.0.0
sample at `3596f53`.
With `WDMHOST.SYS` built from the earlier rdc-winwdm head `bc6a8cc`,
which lacks section 3.9, both guests stopped with `STOP 0x1E`.
With `WDMHOST.SYS` built from rdc-winwdm `290bb96`, which includes the
FSD builder fix, `hostctl start` and `START_DEVICE` passed on both.

On each guest at `290bb96`, the sample's own path through the host-owned
`\Device\Msi4Hlpr` delivered 1000/1000 interrupts on the fake-IRQ path
(msi4nt's MSI-mode delivery on these systems). The INTx fallback also
delivered 1000/1000 interrupts. Each mode had zero lost, duplicate or
late interrupts. The sample recorded the fake IRQ at vector `b2` on CPU0
on NT 4.0 and the fake IRQ at vector `3a` on CPU0 on NT 3.51. The
[helper device test record](msi4nt-helper-device.md#guest-readings)
records the companion helper collision observation.
