# Diagnostic collector host checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The host checks for [record 0145](../design/0145-shipped-log-collector.md)
are `make -C src check-hostctl-collect` and
`make -C src check-hostctl-collect-formats`.

The collector check runs the Win32 reader and publisher against fake
registry keys, control devices, files, a supplicant status pipe and a
window. The fakes constrain source opens to read access and admit
only the expected control requests. The report sink models an exclusive
temporary file, a checked close and a rename that fails if the
destination exists. The check covers missing sources, the 9x ring
retry, invalid adapter replies, stale bindings, native file and registry
selection, file versions, projection of private data, independent log
bounds and the publish race.

Both targets passed under WSL with GCC. The reader check exercised all
five adapter control families and both event formats. The format check
reported 239 text producer entries and five structured producer calls.
Open Watcom linked the Win32 HOSTCTL through the Makefile and the
HOSTCTL portion of build_w32.py. The import audit accepted all 69
imports against hostctl.exe.allow.

The format check extracts ring-writing sites and their surrounding
formatting code from the shipped producers and audits the structured
tags, IDs, counts and arguments. Changes to those sites require a
privacy review of the collector projections. Guest readings and the
driver endpoints remain separate from these host checks.

## Collector fixes

The two collector targets passed under WSL with GCC. The reader check
injects failures in file reads and file information, device control,
registry enumeration, key opens and marker reads. It checks that later
sources are still included. It also covers a saved log tail above 2 GiB,
budget exhaustion, complete lines, exact 9x window states, and omission
of arbitrary text from all four saved logs. The format check passed with
239 text producer entries and five structured calls. The changed WDMKIT
dispatch and WKW120 loader inventory entries add scalar snapshot routing
and publisher binding without changing their log inputs.

The four install rollback executables and the install maintenance
executable passed. The Win32 rollback cases include removing an older
kit without HOSTCTL.EXE. The release self-test passed with missing root
and NT3 collector fixtures. NSIS preprocessing of the standalone
supplicant installer passed.

Open Watcom linked HOSTCTL with the test value 1.2.3. The executable
contains that exact CollectorVersion line. Its 69 static imports passed
the import audit, and objdump -p found each imported name in the local
Windows 95 retail (4.00.950) and Windows NT 3.1 (3.10) KERNEL32.DLL and
ADVAPI32.DLL export tables. The pairs had these SHA-256 digests:

| System | File | SHA-256 |
| --- | --- | --- |
| Windows 95 retail | KERNEL32.DLL | fb1a1fd3964711aced753c6fb921023066579c792be42ec3b30da4d20f372888 |
| Windows 95 retail | ADVAPI32.DLL | 3f5fa2a030f5c6d4f047658efded2bb5db83d433116f642e1ab00ef85d4a7acd |
| Windows NT 3.1 | KERNEL32.DLL | 640af46e83aafb1d75f6cd5de9a603fd1a9ac878e51f65586a706f6036ba156f |
| Windows NT 3.1 | ADVAPI32.DLL | 143285c00de713b9b95dbd8a59db8eb5cb780088e7ed79584a0cffaafc992ebc |

The compatibility check read export tables. Guest execution remains
owed.

## Driver endpoint host checks

The following single-target builds and host executions passed under WSL
with GCC. Each executable returned zero.

- `wk_diag_table_test`
- `wkndis_test` (2,001 scenario runs, including 24 for diagnostic BSS parsing)
- `wkn6routea_wifi_test`
- `wkn6sys_test`, `wkn6sys50_wifi_test`, `wkn6wglue_test`
- `wkn51_test`, `wkn51nt_diag_test`, `wkn51route_diag_test`, `wkn51vxd_diag_test`
- `wkn6sys_diag_test`, `wkn6sys9x_diag_test`
- `kmdf_sec_test` (default, native, probe and diag-class)
- `vmm_gate_test`, `wkw120plat_test`, `hostctl_collect_test`

The Route A fixture deletes a vendor control while the snapshot row is
live, then verifies withdrawal on adapter removal. The native WKN6
fixture exercises setup retry, short and elevated reads, old handles
across halt and restart, and final close. The Windows 2000 WKN51
fixture covers failed initialization, name collision and name lifetime,
admission, adapter backfill, last halt and a subsequent first initialize.
The security fixture checks a diagnostic class override without a DACL,
short DWORDs, oversized ACLs and rejection above PASSIVE_LEVEL.

The WKN51 VxD dispatch source check and the repository text check also
returned zero. These readings used host fakes with no guest driver
execution.

## WKN51 VxD snapshot host checks

The WKN51 VxD fixture checks that the reply is untouched when the
interrupt mask is restored after the table copy. It injects a competing
read and an adapter update at that point. The competing read returns
busy and the admitted read returns the original rows. It also checks
publication rollback and retry, invalid request sizes and short output.
The routed WKN51 fixture checks repeated attribute calls, including
replacement of a native callback and restoration at halt.

Under WSL with GCC, wkn51vxd_diag_test, wkn51route_diag_test,
wkn6sys9x_diag_test, wkn51vxd_test, wkn51route_test, wkn51_test,
wkw120plat_test and wk_diag_table_test returned zero. The NASM dispatch
check returned zero for the production and both host configurations.
The register contract ran with the diagnostic host configuration.
