# KMDF 1.9 and 1.11 imports against NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Draft record. What this is: a static audit of every `ntoskrnl.exe` and `hal.dll` name that Microsoft's framework files and four vendor drivers import, against the export tables of the four systems' own `ntoskrnl.exe` and `hal.dll` and against the names the driver host's tables supplied before design record 0086's work. It reads names, not behaviour: that the framework binds and runs under the host is read in a guest (`docs/testing/wdm-600-nt-readings.md`). It is the evidence of design record 0086, section 5.1.

What it was made from: the export tables are those of the guests' own installation media (Microsoft files, supplied by the tester, not tracked); `src/qa/kmdf_nt_audit.py audit` makes the rows from them. The files audited: KMDF 1.9.7600 `wdf01000.sys` and `wdfldr.sys` (the study `kmdfstudy`; hashes in design record 0071); KMDF 1.11 (7601.17803) `wdf01000.sys` SHA-256 `b20f7caeea790290072bc170ebeeadb4c19e1c40db0b3fe0d4a640d0d82300d6` and `wdfldr.sys` SHA-256 `149de723bf02d8449fb63b71406857db54decf2dae7be0d51d003fbcf5c2a39b`, taken for the audit from the Windows 7 servicing package inside `WdfCoInstaller01011.dll` (SHA-256 `c7649879a10c9332fc0f9744c7e3224647aee9e7e62c7e21cf9e987462e3dd06`) of the Windows Driver Kit 8.1 redistributable, read and deleted; the four vendor builds of design record 0071. The host's names are the table rows of `src/host` as they were before this record, so a name the host supplied in a form its rows do not show reads as not supplied.

## Counts

| Set | System | Names | Exported by the system | Not exported, host supplied | Neither |
|---|---|---|---|---|---|
| 1.9 wdf01000+wdfldr | NT 3.1 | 184 | 89 | 85 | 10 |
| 1.9 wdf01000+wdfldr | NT 3.50 | 184 | 118 | 56 | 10 |
| 1.9 wdf01000+wdfldr | NT 3.51 | 184 | 127 | 49 | 8 |
| 1.9 wdf01000+wdfldr | NT 4.0 | 184 | 146 | 34 | 4 |
| 1.11 wdf01000 | NT 3.1 | 181 | 81 | 84 | 16 |
| 1.11 wdf01000 | NT 3.50 | 181 | 106 | 59 | 16 |
| 1.11 wdf01000 | NT 3.51 | 181 | 113 | 54 | 14 |
| 1.11 wdf01000 | NT 4.0 | 181 | 127 | 43 | 11 |
| 1.11 wdfldr | NT 3.1 | 39 | 20 | 15 | 4 |
| 1.11 wdfldr | NT 3.50 | 39 | 31 | 4 | 4 |
| 1.11 wdfldr | NT 3.51 | 39 | 32 | 3 | 4 |
| 1.11 wdfldr | NT 4.0 | 39 | 36 | 2 | 1 |
| four vendor drivers | NT 3.1 | 35 | 17 | 18 | 0 |
| four vendor drivers | NT 3.50 | 35 | 32 | 3 | 0 |
| four vendor drivers | NT 3.51 | 35 | 32 | 3 | 0 |
| four vendor drivers | NT 4.0 | 35 | 32 | 3 | 0 |

## The names neither the system nor the host gave

Each is supplied now: by `src/host/hwdmwdf.c` (always on, only where the kernel does not export the name), by `src/host/hsecurity.c` for `SeCaptureSecurityDescriptor`, `ZwSetSecurityObject` and `RtlGetSaclSecurityDescriptor` (design record 0107, at every level) or by the 6.00 table of `src/host/hwdm600.c` (the Etw names, `PoSetSystemWake`, `KeFlushQueuedDpcs`; `PoGetSystemWake` and `RtlGetVersion` are in the always-on fallbacks); design record 0086, section 5.1 gives each form. The last column is the audited sets that import it.

| Name | NT 3.1 | NT 3.50 | NT 3.51 | NT 4.0 | Imported by |
|---|---|---|---|---|---|
| ntoskrnl!EtwRegister | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!EtwUnregister | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!EtwWrite | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!IoRegisterLastChanceShutdownNotification | absent | absent | absent | absent | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!KeFlushQueuedDpcs | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!KeRevertToUserAffinityThread | absent | absent | absent | absent | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!KeSetTargetProcessorDpc | absent | absent | system | system | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!KiBugCheckData | absent | absent | absent | system | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!PoGetSystemWake | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!PoSetSystemWake | absent | absent | absent | absent | 1.11 wdf01000 |
| ntoskrnl!RtlAnsiCharToUnicodeChar | absent | absent | absent | system | 1.11 wdf01000, 1.11 wdfldr, 1.9 wdf01000+wdfldr |
| ntoskrnl!RtlGetSaclSecurityDescriptor | absent | absent | absent | absent | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!RtlGetVersion | absent | absent | absent | absent | 1.11 wdf01000, 1.11 wdfldr |
| ntoskrnl!SeCaptureSecurityDescriptor | absent | absent | system | system | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!ZwQuerySystemInformation | absent | absent | absent | system | 1.11 wdf01000, 1.11 wdfldr, 1.9 wdf01000+wdfldr |
| ntoskrnl!ZwSetSecurityObject | absent | absent | absent | absent | 1.11 wdf01000, 1.9 wdf01000+wdfldr |
| ntoskrnl!ZwUnloadDriver | absent | absent | absent | system | 1.11 wdfldr, 1.9 wdf01000+wdfldr |

A follow-up PE export and code inspection found `NtSetSecurityObject` and
`KeGetPreviousMode` on all four kernels. The getter's x86 instruction sequence
gives the PreviousMode offset used by the host to reproduce the Zw service's
kernel-mode call. The four sequences are fixtures in `src/qa/hpure_test.c`.
The SDDL control-device path was read on a system thread on all four systems
(`kmdf-nt-readings.md`, third round), and a call on a user thread (an IOCTL
from WKKUSR.EXE) on all four systems (fifth and sixth rounds). Callers at APC_LEVEL were
not read; that acceptance rests on the code (record 0086, section 5.1).
