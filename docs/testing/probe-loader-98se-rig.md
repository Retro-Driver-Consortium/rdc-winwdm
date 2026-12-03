# Probe loader rig on Windows 98 SE

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Rig finding.** A rig bring-up on QEMU, single readings on Windows 98 SE with the option `WdmApproximate` absent (off). Nothing here is a verdict on a release image. Windows 98 first edition, Windows Me and the option on were not run; they are WinWDM release 2.

## Rig

The rig is kept outside the repository (scratch folder `wwnames5/w9x`; raw evidence in `wwnames5/w9x-evidence`). It loads the small WDM probe images (`WWXPGTH` for `RtlHashUnicodeString`, `WWXPGTM` for `MmAdvanceMdl`, `WWXPUP` for `RtlUpcaseUnicodeChar`) on Windows 98 SE through the Plug and Play manager's NTKERN, either directly or behind the loader stub `WKW1209.SYS`, with `WKW120.VXD` present. A first boot installs the seeded root devnodes; a second boot is the reading. `WWCMST.EXE` prints each devnode's configuration manager status and problem code. Three copies of the probes (`WWE9GTH`, `WWE9GTM`, `WWE9UP`) are rig-local builds that print to the E9 debug console instead of `DbgPrint`; they are not the repository images.

## What was read

1. A root devnode seeded offline loads a driver only when its key is `Enum\Root\*NAME` (asterisk) with hardware ID `*NAME` and an INF in `WINDOWS\INF` whose model is `*NAME`. Without the asterisk Windows rewrote the hardware ID and class and the wizard found no driver (problem 28). A binary `ConfigFlags` in the seed hung the second boot twice; it stays a DWORD.
2. Stub path: `WKW1209.SYS` resolves imports only through the VxD's table of AVStream names, so it is not a general probe loader. The unmodified `WWXPGTH` and `WWXPGTM` were refused at `ntoskrnl.exe!DbgPrint`, `WWXPUP` at `RtlUpcaseUnicodeChar`. The E9 copies were refused at `RtlHashUnicodeString`, `MmAdvanceMdl` and `RtlUpcaseUnicodeChar` respectively.
3. Direct NTKERN path: all six devnodes ended problem 2 (device loader failed, status 088006a5) whatever the entry returned, because the probes have no `AddDevice`; the start status alone does not judge them. `WWE9GTH` ran `DriverEntry` on both boots and printed `failures=2`: NTKERN bound `RtlHashUnicodeString` and the values were wrong on 98 SE with the option off. `WWE9GTM` and `WWE9UP` printed nothing (import unresolved, image refused). The unmodified images print through `DbgPrint`, which does not reach E9, so they give the problem code only.
4. The second boot hung at the splash with an empty or nearly empty debug log in four runs: off-4 and off-5 (binary `ConfigFlags`, empty log), off-9 (a mis-flagged first boot with a DWORD `ConfigFlags`, log only `Device_Init`) and off-stub-1 (stub flavour; its second-boot debug log holds `Device_Init` and the AVStream probe `DriverEntry` only). Cause unknown.

## Open questions for the maintainers

- Is `WWXPGTH`'s `failures=2` on Windows 98 SE with the option off expected (the name bound by NTKERN with partly wrong results) or a defect?
- Is the `WKW1209.SYS` stub's AVStream-only name table the intended limit for non-USB probes (then the direct NTKERN route is the only one for a probe), or should the stub resolve the general supplement names? A probe loader that 98 can really read also needs an `AddDevice` or an E9 line in the repository probes: which?

## Not run (release 2)

Windows 98 first edition and Windows Me with the same rig (it is staged; 98 FE needs `-icount`, Me needs `BOOTME.IMG`); the option on and set to zero; why the second boot hangs for the stub flavour; the `LevelsPending` lines before calling the option in force.
