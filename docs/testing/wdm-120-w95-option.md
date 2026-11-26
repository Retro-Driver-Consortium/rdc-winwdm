# WDM 1.20, step 1 of record 0042: the option on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What step 1 of design record 0042 built (section 3, the option on Windows 95), what each test checks, the altered copies, and what was not run. Host-only; not read in a guest.

## 1. What was built

- **The setting.** `[WINWDM] WdmApproximate=1` in `SYSTEM.INI`, beside `WdmMaxLevel`, read once at `Device_Init` by `WkPlat31ReadCaps` (`src/kernel/vxd_plat31.c`) through the pure `WkVerCapOptInIni` (`src/include/wkvercap.h`): `1` opts in, no entry and `0` are the default, any other text is ignored and logged; on Windows 3.x the entry is ignored with a log line. `WkPlat31WdmOptedIn` exposes it.
- **The level.** `WK_WDM_IMPLEMENTED_OPTED` (`src/kernel/vxd_host.h`) is 0x120; `WkPlat31WdmImplemented(optedIn)`, pure, gives it with the option and `WK_WDM_IMPLEMENTED` without, and is the `implemented` argument of `WkVerCapFromText` and the ceiling of `WkIoSetReportedLevel` (`src/kernel/vxd_hio.c`). `WdmMaxLevel` stays a ceiling; the log names the level reported here.
- **The approximation table.** `WkApproximateExports` (`src/kernel/vxd_approx.c`): `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` as the identity (the VMM's system time is the CMOS clock's local time), and `ExIsProcessorFeaturePresent` over the shared core `WkCpuFeature` (`src/kernel/wdmcpu.c`, `wdmcpu.h`) from CPUID and CR4 gathered once by a NASM helper (`src/kernel/vxd_plat.asm`). The loader's lookup of the kernel names searches the stage-2 tables and then, with the option alone, the approximations, in `WkLoaderLookupTables` (`src/kernel/vxd_lookup.c`), which the host test runs; `vxd_loader.c` calls it for every kernel name, the stage-2 ones included, and adds only its own first-stage names after it.
- **The driver host.** Its `exIsProcessorFeaturePresent` (`src/host/hkernel2.c`) now calls the shared core, reading the leaves and CR4 as before but the extended leaf and CR4 added; its answers for the base features are unchanged.
- **The gate.** In `wdm120-state.csv` the 13 VMM rows not exact carry `option` (10 partial, 3 missing; `ExAllocatePoolWithTagPriority` and `RtlHashUnicodeString` moved from exact to partial). `wdm_level_surface.py levelcheck` reads `WK_WDM_IMPLEMENTED_OPTED` and holds it at 0x120 only if the surface check passes over the VMM tables with `WkApproximateExports` and every VMM row is exact or carries `option`; `WK_WDM_IMPLEMENTED` at 0x120 still needs every row exact.
- **Setup.** The Explorer installer's unselected section `Report WDM 1.20 (approximate)` (`src/installer/desktop.nsi`) is offered on Windows 95 as on NT 4.0; there it writes `WdmApproximate=1` into `SYSTEM.INI`'s `[WINWDM]` and records `WdmApproximate` = 1 in the kit's key, and the uninstaller removes the INI entry only under the key's record, before the key. `check_nsis.py` holds the INI write to the section's code and the removal to the key's test.
- **The user documents.** `docs/using/maximum-level.md` (1.0 by default, 1.20 with the option, `WdmMaxLevel` lowering it, the three approximations, the recovery at "Command prompt only"), `docs/using/install.md` (the section on Windows 95), and record 0006, section 13.5's "offers no choice" corrected.

## 2. Tests

- `vercap_test`: `WkVerCapOptInIni`'s forms: NULL, `0`, `1`, and the ignored texts, each with its note.
- `vmm_plat31_test`: the entry `1`, absent, `0` and other text on Windows 95 and on Windows 3.x (the last two ignored and logged); `WkPlat31WdmImplemented` both ways; `WkPlat31ApproximateTable` both ways; `WdmMaxLevel` 1.20, 1.10 and 1.0 with and without the option.
- `vmm_hio_test`: `WkIoSetReportedLevel` clamps to the level implemented for the start, which its caller gives (`WkPlat31WdmImplemented` of the option): 1.20 asked without the option gives 1.0, and with it 1.10 and 1.20 pass.
- `vmm_approx_test`: the loader's lookup `WkLoaderLookupTables` over stand-in stage-2 tables: a stage-2 name either way and in any case, the approximations only with the option; `WkApproximateLookup` answers nothing without the option; with it the three names, each called through the address returned: the time conversions the identity, the processor features from the gathered leaves and CR4, gathered once.
- `wdmcpu_test`: each `PF_` feature over a fake CPUID/CR4 info; the SSE forms and PAE by CR4, 3DNow by the extended leaf, the errata always false, a NULL info.
- `wdm_level_surface.py` selftest: the opted VMM constant passing with option rows and failing with a row unmarked and when an approximation name is taken out of the table.
- `nsis_option_test.py` and `tests/test-check-nsis.py`: the section's code writing the `SYSTEM.INI` entry, the compiled reader holding the write to the section, and the uninstaller's removal under the kit's record and before the key.

## 3. Altered copies

Each is a copy of `src` (and `tests` for the last two) with one change, its one test run under a 60 s bound; caught when the run fails. 17 of 17 caught; rows 6 to 8 were run again with the self-test as `make check` runs it, each failing on the gate's own expectation (the default constant at 1.20 with an option row is now one of them) (rows 9 and 10 run again on the source check as it now stands). Rows 6 to 8 were caught by the self-test's own checks; the installer's rows by `tests/test-check-nsis.py`, which holds `check_nsis.py`'s source checks.

| # | test | alteration | Caught |
|---|---|---|---|
| 1 | vmm_plat31_test | the option read as on for `0` | check |
| 2 | vmm_plat31_test | the entry taken on Windows 3.x | check |
| 3 | vmm_plat31_test | `WdmMaxLevel` 1.20 taken without the option | check |
| 4 | vmm_plat31_test | the approximation table read without the option | check |
| 5 | wdmcpu_test | an SSE feature answered from CPUID without CR4's bit | check |
| 6 | wdm_level_surface.py selftest | an option row counted for `WK_WDM_IMPLEMENTED` | check |
| 7 | wdm_level_surface.py selftest | a VMM row not marked option | check |
| 8 | wdm_level_surface.py selftest | an approximation name taken out of the table | check |
| 9 | tests/test-check-nsis.py | the INI write outside the section | check |
| 10 | tests/test-check-nsis.py | the uninstaller removing the INI entry without the key's record | check |
| 11 | vmm_approx_test | the approximations answered without the option | check |
| 12 | vmm_hio_test | the setter's ceiling the opted level whatever the start | check |
| 13 | tests/test-check-nsis.py | the uninstaller's comparison taken as any StrCmp | check |
| 14 | tests/test-check-nsis.py | the INI write's Windows 95 block not checked | check |
| 15 | vmm_approx_test | the loader's lookup without the approximations | check |
| 16 | tests/test-check-nsis.py | the INI write in the Else arm taken | check |
| 17 | vmm_approx_test | the loader's lookup without its case folding | check |

## 4. Not run, and owed

- No guest reading. Owed: a Windows 95 start with the option reporting 1.20; a driver importing `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` and `ExIsProcessorFeaturePresent` loading with the option, and a start without it refusing that driver naming them; and the Explorer installer's section on Windows 95 writing the line, and its uninstaller taking it out under the key's record.
- The VMM's CPUID and CR4 gather (`src/kernel/vxd_plat.asm`) is read by the build, not host-tested: the host test of `WkCpuFeature` gives the fake leaves and CR4.
