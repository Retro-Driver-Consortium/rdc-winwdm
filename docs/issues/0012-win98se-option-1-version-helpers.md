# 0012 - Windows 98 SE option 1 version helpers return the installed version

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed and verified on a Windows 98 SE QEMU emulator
with option 1 in `fu13b-0012-98se-o1-v`. Both version helpers
returned 5.1.2600 through static imports and run-time lookup.
`RtlGetVersion` reported platform 2 and no service pack.
`RtlVerifyVersionInfo` accepted the reported identity and rejected a
requirement for a newer major version through both call paths. The
native WDM replies and guest image hashes matched expectations.
[Fix reading and SHA-256s](../testing/followups13-emulator-readings.md#issue-0012-fix).

On Windows 98 SE with `WdmApproximate=1`, the
`fu13-a-98se-o1-l` QEMU emulator reading completed on two boots.
`PsGetVersion` and `RtlGetVersion` both returned 4.10.2222, and
`RtlGetVersion` returned platform 1. Design record
[0042, section 4.2](../design/0042-wdm-120-opt-in.md#interim-wdm-level-on-windows-98-and-me)
specifies 5.1.2600 when the required bindings are complete. The guest
registry and staged image identities matched. The native WDM replies
and `win7=0` passed. The full WKW69T probe was the option 1 negative
load control because it imports option 2 services. The positive reading
used run-time lookup. The option 2 static and lookup controls on 98 SE
and Me returned 6.1.7601 SP1. [Jobs and image SHA-256s](../testing/followups13-emulator-readings.md)

## Cause

In the tested source, `src/qa/wkw69t/probe.c` selects the
`WK_LEVEL_ONLY` path for WKW69L. Its import table names `ntoskrnl.exe!MmGetSystemRoutineAddress` and
`IoIsWdmVersionAvailable`. It calls the version helpers through
the returned pointers. In `src/kernel/wkw120.c`,
`W120_MmGetSystemRoutineAddress` finds the published supplement
names before trying the resident fallback and keeps the native WDM
query path separate.

The VxD supplies the detected 9x version to `WkW120Set9xFacts`.
With known build 2222 and option 1, `WkW120Choose` falls through to
the ordinary 9x forms of `PsGetVersion`, `RtlGetVersion` and
`RtlVerifyVersionInfo`. Its branch to `Wk600VersionExports` takes
an unknown build or option 2 on the 98 family. The ordinary
`W120_PsGetVersion` and `W120_RtlGetVersion` return the installed
version, and the Rtl form supplies platform 1. This selection is
independent of whether the VxD publishes a complete tier. The earlier
single `wwapprox3-r2-98se-facts` and `wwapprox3-r2-me-facts` QEMU
emulator readings on earlier builds used static imports at option 1
and returned 4.10.2222 and 4.90.3000 respectively. Those probes
checked the installed-system answers.

## Proposed fix

Route the three supplemental thunks through the tier-aware forms in
`src/kernel/wdm600.c` when option 1 publishes its complete tier,
as for option 2. Take the reported tier from successful publication
and fall back to the existing installed 9x version and CSD behavior
when the tier is unavailable. Keep `IoIsWdmVersionAvailable` on its
native path.

Use an option 1 probe that has no option 2 imports and reads both direct
imports and run-time lookup. Check the XP identity and
`RtlVerifyVersionInfo`, the native WDM replies, the option 2 SP1
controls and the option-off behavior.
