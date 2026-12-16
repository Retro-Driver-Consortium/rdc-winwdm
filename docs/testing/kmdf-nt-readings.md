# KMDF 1.9 and 1.11 on NT 3.1 to 4.0: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Draft record. What it shows: the first guest readings of design record 0086 section 5 on the four NT guests (NT 3.1, 3.50, 3.51, 4.0): the framework files laid with `HOSTCTL kmdf extract`, registered with `HOSTCTL kmdf register 1`, and a small KMDF client (`src/qa/wkkmdft/`, built as WKKMDF9.SYS against KMDF 1.9 and WKKMDF11.SYS against KMDF 1.11) run by the host. The framework files are Microsoft's, supplied by the tester and not tracked.

## The rig

The lane's scratch rig (not tracked): a floppy with HOSTCTL, WDMHOST.SYS, the client and RUN.CMD, run through the guest queue as machine "either". For KMDF 1.9 the coinstaller `WdfCoInstaller01009.dll` (WDK 8.1 redistributable, renamed WDFCO9.DLL) is also offered on a second disk (QEMU vvfat folder, drive D:), and the framework files themselves are on the floppy for the folder form. RUN.CMD: `kmdf extract` of the coinstaller (1.9 only), `kmdf extract A:\`, a byte compare of the laid files against the floppy, `kmdf register 1`, `kmdf status`, `install` of the client against the emulator's PCI test device, `wdm120 600`, `start`, `log`.

The PnP clients `WKKMDP9.SYS` and `WKKMDP11.SYS` send the summary through `DbgPrint`. The fixture builder's `--e9-summary` option also sends the same line to QEMU's debug console at port 0xE9 for Windows 98 SE and Me guests.

## Readings, eleventh round (the stricter exit-code check and the revised refusal text)

Why this round: the batch of the previous round checked an expected-zero exit with `if errorlevel 1`, which does not see a negative exit code. The batch now also tests `if not errorlevel 0` (a negative exit fails the leg), and HOSTCTL's "still has subkeys" refusal now qualifies its first remedy. The four 9l and 9p legs were read again on that batch and on the rebuilt HOSTCTL; the five logs of the previous round were also replayed through the judge unchanged (all PASS), which shows only that their saved outputs hold the expected texts, not their exit codes.

Binaries (SHA-256): WDMHOST.SYS 98962d88c009efa889f5fef99fa14ea90fc43ff2f264c1496421df54fa8530f8 (MSVC 6.0, as before); HOSTCTL.EXE cdf6ebf3bbf192a132a995ef31e2c8f689d201773d7ec72812e2a396b447935a (Open Watcom 2). Every job's log holds the hashes of the files it put on the floppy and of the rig files (mkrun.py 063080c8029e86ea26555c4579f3b0505f55bd986daf87ff958ef3807c92eb3d). Two first runs of the 9l legs (kmdfnt10-nt40-9l-f10, kmdfnt10-nt31-9l-f10) carried the earlier HOSTCTL from a staged copy that was not yet current; they are not counted, and the 9l rows below are their reruns.

| Job | System | Mode | Verdict | Log SHA-256 |
|---|---|---|---|---|
| kmdfnt10-nt40-9l-f10-r2 | NT 4.0 | 9l | PASS | d3f9d664b13985e5c2ae981ec188215dde79a8ee624954accd447d2f70aa937b |
| kmdfnt10-nt31-9l-f10-r2 | NT 3.1 | 9l | PASS | e500cf32acecca78c139a27e19725d2d29b53bad66871465f541f92ef096bc0e |
| kmdfnt10-nt40-9p-f10 | NT 4.0 | 9p | PASS | c65c938f636d07e8439a19cfdd858569fde4c14addd58dd5a8afa7b83b75313c |
| kmdfnt10-nt31-9p-f10 | NT 3.1 | 9p | PASS | e1255fa282f1481584702315807807f6a4d5665239e7edff314804349110135d |

What they read: the same commands as the previous round, with no leg recording a failed exit (positive or negative). The coverage of the host's admission is the one stated for the previous round: only `unregister` and, in the 9l legs, the late `trace on` and the second `register` and `unregister` ran with the host up. Not read: `trace off` and `repair`, the new refusal text (a host fixture checks it; no leg reaches the refusal), the two-processor leg (the HOSTCTL change is a message text only; that leg's exit codes rest on the previous round's `if errorlevel 1` check), the race and the recovery of a stranded deletion, and the vendor AX88179 driver (needs the maintainers' consent for a real device).

xHCI98: not applicable (xHCI98 registers no KMDF framework; vendor coinstallers do).

## Readings, tenth round (the KMDF commands hold the host's loading)

Why this round: the fix round on commit 77770543: `register`, `unregister`, `trace on`, `trace off` and `repair` take the host's loader admission (WDMHOST control 0x0022A43C, administrators and SYSTEM only) for their whole run, so a hosted framework load cannot make the framework's `Parameters` between `unregister`'s subkey count and its first value deletion; `unregister` finishes a service deletion stranded that way when `Parameters` holds only the framework's three values; the "still has subkeys" refusal names the ways out (record 0086). WDMHOST changed, so the four legs of the ninth round are taken again with the two-processor NT 4.0 leg.

Binaries (SHA-256): WDMHOST.SYS 98962d88c009efa889f5fef99fa14ea90fc43ff2f264c1496421df54fa8530f8 (MSVC 6.0); HOSTCTL.EXE 295555a2b534a271eec4f420ffcc2dd4ecbdff7a6f7a87c2abc0d963471c9ca7 (Open Watcom 2), from commit 77770543; WKWDFX.EXE, WKWDFXT.EXE, the test clients and the framework files as in the ninth round. Every job's log holds the hashes of the files it put on the floppy and of the rig files.

| Job | System | Mode | Verdict | Log SHA-256 |
|---|---|---|---|---|
| kmdfnt9-nt40-9l-f9 | NT 4.0 | 9l | PASS | 4916a1d61b74becb9a21b644752be0fb24032ad9c5545f2c7448201d29829988 |
| kmdfnt9-nt31-9l-f9 | NT 3.1 | 9l | PASS | a87c50e9cb90d0662c374dd66790c2cd33e3b28f39422b23534164f2a638f891 |
| kmdfnt9-nt40-9p-f9 | NT 4.0 | 9p | PASS | 4208a7aae9b84deef19ae05db3232f350f4f3c6b2cba1ccdf7d4c802f1b62ce8 |
| kmdfnt9-nt31-9p-f9 | NT 3.1 | 9p | PASS | ebb669a2928b6624e57f88108cecc9e286cebc21672e3c1c783197737c383f8a |
| kmdfnt9-nt40-11ps-f9 | NT 4.0, two processors | 11ps | PASS | 73f46e2813f28d648bf1e7303274fd229ccec871dc47032a3bd8b159c72f3914 |

What they read: the same as the ninth round on the new host and HOSTCTL. What the legs establish about the host's admission: the first `register` and the early `trace on` of the 9p and 11ps legs run before the host starts, so they ran with no host and took no admission. Only `unregister` (every leg), the 9l legs' late `trace on` and their second `register` and `unregister` ran with the host up and took and gave back its admission (none printed a refusal of the host's). `trace off` and `repair` are not run by the legs. The batch of these five jobs checked an expected-zero exit with `if errorlevel 1`, which does not see a negative exit code (NT 4.0 can return one for an unhandled exception), so the exit-code checks of these tenth-round jobs are not relied on; the eleventh round above reads the legs again with the stricter check. The legs ran on NT 3.1 and on NT 4.0 with one and two processors (the host logged 2 processors and the supplied multiprocessor kernel). The 9l legs refuse `trace on` with 1021 as before, the 9p and 11ps legs find the registry as found after `unregister`, and no leg printed the "still has subkeys" refusal. Not read: the race itself and the recovery of a stranded deletion, which the host fixtures carry (a guest cannot place a framework load at that point); the vendor AX88179 driver (needs the maintainers' consent for a real device).

xHCI98: not applicable (xHCI98 registers no KMDF framework; vendor coinstallers do).

## Readings, ninth round (final HOSTCTL of the second fix round: unregister keeps a service value above a subkey)

Why this round: the fix round on commit dbbfbfbb: a key that fails in the unregister or repair walk defers every key above it, so a failed `Parameters\Wdf` no longer strands the service; `unregister` reconciles children first and never deletes a service value while the service key has a subkey; `repair` checks the framework's state again after finishing a pending `Parameters\Wdf` or `Parameters` change and keeps the parent it explains, and goes on past a framework-read error (record 0086). The host fixtures carry the interruptions; these four readings take the same four legs as the eighth round on the final binaries.

Binaries (SHA-256): WDMHOST.SYS 1b0ffb910c620e900da0854b53b21dfa912677967c5902419b8ead3befb2afb8 (MSVC 6.0); HOSTCTL.EXE 6f49d6b20d7959c40b78abcc7b9f348710bc2d75ea97993dc66b848e2ac854e6, WKWDFX.EXE 18f3cae615b7fa063e3106db66907af83e41b643ddb62fe52636f43b1cba0e1f, WKWDFXT.EXE d06fb1141ed8a5259850d038bed8bd96b9e9ac1c74ec60efb41ed9ddc7c1fc11 (Open Watcom 2), from commit dbbfbfbb; the test clients and framework files as in the sixth round. Every job's log holds the hashes of the files it put on the floppy and of the rig files.

| Job | System | Mode | Verdict | Log SHA-256 |
|---|---|---|---|---|
| kmdfnt7-nt40-9l-f8 | NT 4.0 | 9l | PASS | e7ee7d2e5bb3d9e33e467ac0ca6acab8355f22c2f671ceb99083ef26d1cd1e07 |
| kmdfnt7-nt31-9l-f8 | NT 3.1 | 9l | PASS | 19f3c4e82ed6424b522375885dbfd412371d585a7299c4147aa81610d49819ca |
| kmdfnt7-nt40-9p-f8 | NT 4.0 | 9p | PASS | 09e4dbd8b91e98cd89cbb710268ac03f6744e69b2a278eaf6aecf0477aaae6c4 |
| kmdfnt7-nt31-9p-f8 | NT 3.1 | 9p | PASS | 64e4547942574ecf9a6717447c5a3c9b173527dd561f1460cf8988b6cf8a39c7 |

What they read: the same as the eighth round on the new HOSTCTL. The 9l legs refuse `trace on` with 1021 after the framework has loaded (Parameters then held BuildNumber, MajorVersion and MinorVersion), with the line that the framework made Parameters a volatile key, and leave the status as it was; the 9p legs (eject) find Parameters moved only by the framework's three version values, accepted as framework state, and the registry as found after `unregister`. No leg printed the "still has subkeys" refusal. Library availability was 1.9 only (runtime 9) on all four. Not read: the host fixtures' interruptions, which are read on the host only, and the vendor AX88179 driver (needs the maintainers' consent for a real device).

xHCI98: not applicable (a KMDF host question on NT; xHCI98 does not host KMDF drivers).

## Readings, eighth round (final HOSTCTL of the fix round: trace refusal and eject legs)

Why this round: the fix round on commit 5a3a9279 (and the record 0086 wording of commit 6f4af78b): `trace on` makes the service trace key before it writes Diagnostics, so an interrupted or refused `trace on` never reads back its own DbgPrintOn as the prior state; `repair` checks the framework's version values first and keeps the service and Parameters records they explain; `unregister` cleans every independent key past any per-key or framework error and returns the first; the framework-delete conflict names the manual way out (records 0086 and 0095). The host fixtures carry the interruptions; these four readings take the legs that touch the framework's values on the final binaries.

Binaries (SHA-256): WDMHOST.SYS 1b0ffb910c620e900da0854b53b21dfa912677967c5902419b8ead3befb2afb8 (MSVC 6.0); HOSTCTL.EXE 9442443c9b890070f0a9f23cbcd37dd673bae5050df332e321d482e7659b652e, WKWDFX.EXE 18f3cae615b7fa063e3106db66907af83e41b643ddb62fe52636f43b1cba0e1f, WKWDFXT.EXE d06fb1141ed8a5259850d038bed8bd96b9e9ac1c74ec60efb41ed9ddc7c1fc11 (Open Watcom 2), from commit 5a3a9279 (the sources after it changed records only); the test clients and framework files as in the sixth round. Every job's log holds the hashes of the files it put on the floppy and of the rig files.

| Job | System | Mode | Verdict | Log SHA-256 |
|---|---|---|---|---|
| kmdfnt5-nt40-9l-f7 | NT 4.0 | 9l | PASS | ca32a9206b26cf696ba802a9cb7c06d25dea01e91d2479a056e4f0eba2358e9b |
| kmdfnt5-nt31-9l-f7 | NT 3.1 | 9l | PASS | 04e0a374de9c2d39b5b6af30abbcba705d50ad11c32272bd7f4ca478a3aa0cf1 |
| kmdfnt5-nt40-9p-f7 | NT 4.0 | 9p | PASS | 2c8af5fee9f9c58d90aa986b05e13405cc6ee16eb8a71daa6ce66da9c5fdcc4b |
| kmdfnt5-nt31-9p-f7 | NT 3.1 | 9p | PASS | 654fc02b08cf96951122e005dafe71768480663464e3177392686fe90b15ccbc |

What they read: the 9l legs again refuse `trace on` with 1021 after the framework has loaded (Parameters then held BuildNumber, MajorVersion and MinorVersion), with the line that the framework made Parameters a volatile key, and leave the status as it was; the 9p legs (eject) again find Parameters moved only by the framework's three version values, accepted as framework state, and the registry as found after `unregister`. Library availability was 1.9 only (runtime 9) on all four. Not read: the host fixtures' interruptions (a stop inside `trace on`, `repair` over framework-written values, a per-key error in `unregister`), which are read on the host only, and the vendor AX88179 driver (needs the maintainers' consent for a real device).

## Readings, seventh round (journaled framework values, load before trace, WKWDFX remove check)

Why this round: `unregister` now journals the deletion of the framework's version values, handles a `Parameters` key the framework made before `trace on`, and WKWDFX `remove` checks the files and the backup on disk before it writes its record (records 0086, amendment 5, and 0095, section 2.1); the host's wdfldr version wrappers now call the routine bound at link time (section 3.4). The host fixtures carry the interruptions; these readings take a short set on the final binaries and a new leg.

What changed in the rig: a mode letter `l` (load before trace): `kmdf trace on` runs only after the client has started, so the framework has already written its values under a `Parameters` key HOSTCTL did not make; after `unregister`, `register` and `unregister` run a second time. The judge requires the framework's three values in `Parameters` and no trace key before `trace on`, the refusal of `trace on` with 1021 and the status after it equal to the status before it, every key after each `unregister` as it was before `register`, and the service registered again by the second `register`.

What the first try showed (`kmdfnt4-nt40-9l-f4`, `kmdfnt4-nt31-9l-f4`, verdict FAIL, taken with the HOSTCTL of commit 2b500b91 and an earlier judge that expected the trace key): `trace on` printed only "KMDF registry operation failed (1021)". 1021 is ERROR_CHILD_MUST_BE_VOLATILE: `wdf01000.sys` makes `Parameters` a volatile key when it loads, and NT refuses a stable subkey under it. Nothing was left behind: the status after the refused `trace on` was the status before it, `unregister` reported nothing and left every key absent, and the second `register` and `unregister` worked. HOSTCTL now names the cause in its refusal (record 0086, amendment 5); the judge was changed to expect the refusal and replayed over the floppy files of `kmdfnt4-nt40-9l-f4`, where every load-before-trace check passed (the batch's own failure line for the nonzero `trace on` aside, which the new batch no longer writes). The four other `-f4` readings (`kmdfnt4-nt40-9p-f4`, `kmdfnt4-nt40-11ps-f4`, `kmdfnt4-nt31-9p-f4`, `kmdfnt4-nt40-11w-f4`) passed on HOSTCTL 0f985464... and were taken again on the final binaries below.

Binaries (SHA-256): WDMHOST.SYS 1b0ffb910c620e900da0854b53b21dfa912677967c5902419b8ead3befb2afb8 (MSVC 6.0); HOSTCTL.EXE 6cc0bcb4b732c71ccb3ac2ac0f22ae9e2bddebf8dd93827c0e5975f30957bae3, WKWDFX.EXE 18f3cae615b7fa063e3106db66907af83e41b643ddb62fe52636f43b1cba0e1f, WKWDFXT.EXE d06fb1141ed8a5259850d038bed8bd96b9e9ac1c74ec60efb41ed9ddc7c1fc11 (Open Watcom 2), from commit f14c7a6b (WDMHOST.SYS from commit 021cca05, the host sources unchanged after it); the same six readings had passed on the binaries of commit 021cca05 (`-f5`: HOSTCTL.EXE 50e8f9e5..., WKWDFX.EXE d0a47a05...) before the trace refusal and the remove's backup check were tightened; the test clients and framework files as in the sixth round. Every job's log holds the hashes of the files it put on the floppy and of the rig files.

| Job | System | Mode | Verdict |
|---|---|---|---|
| kmdfnt4-nt40-9p-f6 | NT 4.0 | 9p | PASS |
| kmdfnt4-nt40-11ps-f6 | NT 4.0, two processors | 11ps | PASS |
| kmdfnt4-nt31-9p-f6 | NT 3.1 | 9p | PASS |
| kmdfnt4-nt40-9l-f6 | NT 4.0 | 9l | PASS |
| kmdfnt4-nt31-9l-f6 | NT 3.1 | 9l | PASS |
| kmdfnt4-nt40-11w-f6 | NT 4.0 | 11w | PASS |

What they read: they repeat the sixth round's findings only for the systems and modes in the table (NT 3.1 and 4.0; no cabinet-backed coinstaller leg, no user-thread leg, no NT 3.50 or 3.51; those stay as the sixth round read them on earlier binaries). `kmdf status` lists the names of the framework's values and each record's claim, not the values' bytes, so "the registry as found" below means the same keys, value names and ownership lines, not byte-for-byte equality. Beyond that: on the final binaries `unregister` after `trace on` (trace before the framework loads) still gives back the registry as found, with the framework's values deleted under the journaled step; with the framework loaded before `trace on`, on NT 3.1 and 4.0 `trace on` refuses with 1021 and its own line ("The framework made Parameters a volatile key when it loaded"), changes nothing, `unregister` leaves every key absent and a second `register` and `unregister` work; the interrupted standalone install and remove are finished or undone as before. Not read: a stable framework-made `Parameters` holding HOSTCTL's trace key (no NT system read makes one; host fixtures only), a stop inside the framework-value deletion (host fixtures only), a WKWDFX remove refused for a changed or missing file (host fixtures only), the vendor AX88179 driver (needs the maintainers' consent for a real device).

## Readings, sixth round (on v1.3 with the WDM 6.00 NT work, one ledger, shared WKWDFX)

Why this round: the KMDF work was moved onto v1.3 after the WDM 6.00 NT work merged there, the two KMDF registration ledgers were made one (record 0086, amendment 5), WKWDFX became the one shared program with pending record version 3 (record 0095), and a second look at the fifth-round readings found that every one of them still showed `Services\Wdf01000` and its five values after `kmdf unregister`, while the judge checked only `Versions\1`.

What changed in the rig: `kmdf status` is taken before `register` (KSTAT0), after `install`, after `wdm120 600`, while the client runs (KSTAT1) and after the eject (KSTAT3), besides the two of the fifth round; `kmdf status` now also names each key's subkeys, what the record claims there and whether the record still matches the key. The judge compares every key `register` or `trace on` writes (`Versions\1`, the `Wdf01000` service key itself, `Parameters`, `Parameters\Wdf`, both safe-mode keys, `Diagnostics`) after `unregister` with the status before `register`, requires `unregister` to report nothing, and fails a record that does not match its key, except, in the status taken while the client runs or after the eject (before `unregister`), a `Parameters` key whose only change is the framework's three version values (recorded as a note); after `unregister` that key, like every other, must be absent. WKWDFX's test stop after the committed record is step 20 (the shared program journals more steps).

What the earlier service key was: KSTAT0 shows `Services\Wdf01000` absent before `register` on every system, so the service was HOSTCTL's. KSTAT1 shows that `wdf01000.sys`, when it loads, writes `MajorVersion`, `MinorVersion` and `BuildNumber` (REG_DWORD) under `Services\Wdf01000\Parameters`: the write time of `Parameters` (which `trace on` had made) moved, the old ledger gave `Parameters` up without a word, and the service key, now holding a subkey HOSTCTL no longer owned, was kept with its values and its record dropped. Diagnostic readings (not in the table below; their verdicts were FAIL, which is what they were taken to show) `kmdfnt3-nt40-9p-d1`, `kmdfnt3-nt31-9p-d1` (the one ledger refusing both keys with error 13 instead) and `kmdfnt3-nt40-9p-d3` (the three values first seen in KSTAT1, not after `install` or `wdm120 600`) showed it; HOSTCTL now takes those three values alone as the framework's state of its own registration, not as a foreign change (record 0086, amendment 5; any other change still keeps the record with error 13) and `kmdfnt3-nt40-9p-d4` and `kmdfnt3-nt31-9u-d4` were the first readings with every key absent after `unregister` (judged PASS once the judge recorded the mid-run `Parameters` change as a note).

Binaries (SHA-256): WDMHOST.SYS 462b8ece88ee810ba4046b20a3b930c8ab6c85e5c5bacdf1274434520b03835f (built with MSVC 6.0 from commit 105b6e5f; the host sources did not change after it); round `-f2` (18 readings) HOSTCTL.EXE 2ef5037cdba62e6fd0dfac8c6de53a3797e5e863419c94a67c0d8cdbf781160b, WKWDFX.EXE b23caa7f59e383c80b26cba27e32509e4d576ff76467d636c25da618c00e7154, WKWDFXT.EXE f9ab8fdd6befec8beea8145801baa210f3a8b55ce9244ecd88938be770e5037e (Open Watcom 2, commit 6e511483); round `-f3` (three readings on the final HOSTCTL, commit b7ce7cd8, which after 6e511483 checks the framework's values before deleting any and accepts `Parameters\Wdf` beside them only as HOSTCTL's own created trace key with no change pending: a pending trace record, or one HOSTCTL did not create, now refuses where any record passed before) HOSTCTL.EXE 3fce467f778224449748f37439bf4081bc22cfe686c990d140328cd73b40f8ec; the test clients as in the fifth round (WKKMDF9.SYS 80e47813..., WKKMDF11.SYS 208e1524..., WKKMDP9.SYS 8b281651..., WKKMDP11.SYS 1e4d3210..., WKKUSR.EXE b01a2a31...); framework files as in the earlier rounds; the NT 4.0 two-processor base `nt40-mps2.img` with its MP kernel (`NTKRNLMP.EXE` 5b68d9e7..., image 3255a937 000e76ab, the same image the host log names). Every job's log holds the hashes of the files it put on the floppy. The binaries were built from these commits before the branch was moved onto the later v1.3 (its Windows 95 NDIS merge), which changed none of their sources.

| Job | System | Mode | Verdict |
|---|---|---|---|
| kmdfnt3-nt40-9cu-f2 | NT 4.0 | 9cu | PASS |
| kmdfnt3-nt40-9p-f2 | NT 4.0 | 9p | PASS |
| kmdfnt3-nt40-11u-f2 | NT 4.0 | 11u | PASS |
| kmdfnt3-nt40-11p-f2 | NT 4.0 | 11p | PASS |
| kmdfnt3-nt40-9m-f2 | NT 4.0 | 9m | PASS |
| kmdfnt3-nt40-9us-f2 | NT 4.0, two processors | 9us | PASS |
| kmdfnt3-nt40-11ps-f2 | NT 4.0, two processors | 11ps | PASS |
| kmdfnt3-nt40-11w-f2 | NT 4.0 | 11w | PASS |
| kmdfnt3-nt351-9nu-f2 | NT 3.51 | 9nu | PASS |
| kmdfnt3-nt351-9np-f2 | NT 3.51 | 9np | PASS |
| kmdfnt3-nt351-11p-f2 | NT 3.51 | 11p | PASS |
| kmdfnt3-nt35b-9cu-f2 | NT 3.50 | 9cu | PASS |
| kmdfnt3-nt35b-9p-f2 | NT 3.50 | 9p | PASS |
| kmdfnt3-nt35b-11p-f2 | NT 3.50 | 11p | PASS |
| kmdfnt3-nt31-9u-f2 | NT 3.1 | 9u | PASS |
| kmdfnt3-nt31-9p-f2 | NT 3.1 | 9p | PASS |
| kmdfnt3-nt31-11p-f2 | NT 3.1 | 11p | PASS |
| kmdfnt3-nt31-9w-f2 | NT 3.1 | 9w | PASS |
| kmdfnt3-nt40-9p-f3 | NT 4.0 | 9p | PASS |
| kmdfnt3-nt31-9p-f3 | NT 3.1 | 9p | PASS |
| kmdfnt3-nt40-11ps-f3 | NT 4.0, two processors | 11ps | PASS |

What they read, beyond the fifth round's findings (which every reading repeats): `unregister` after `trace on` gives back the registry as found on NT 3.1, 3.50, 3.51 and 4.0, the `Wdf01000` service key and `Parameters` included (all keys absent, as before `register`), and reports nothing; the framework's version values appear in `Parameters` once the client has started and are removed with the service; `HOSTCTL kmdf extract` (now through the shared KmdfPending transaction) lays both files byte-identical to the source on all four systems, and from the coinstaller on NT 3.50 and 4.0 with the supplied `cabinet.dll`; the interrupted standalone install (stops after the prepared record, after the first publication and after the committed record) and remove (stop after the first restore) are each finished or undone by the next run on NT 3.1 and 4.0, the two foreign files coming back byte for byte. Not read: an interruption inside a file write (host fixtures only), an interrupted `kmdf extract` in a guest (host fixtures only), the vendor AX88179 driver (needs the maintainers' consent for a real device).

## Readings, fifth round (judged rig)

Why this round: the fourth round left readings the earlier rig did not take: the interrupted WKWDFX install and remove, KMDF 1.11 on NT 3.50, 3.51 and 3.1, the KMDF 1.9 client on the 1.11 runtime, the coinstaller form with a `cabinet.dll` on the target, unregister after trace, a call from a user thread and the multiprocessor kernel. The rig was rebuilt so that a reading has a verdict (a second scratch rig, not tracked): `kmode.py` parses the mode (a lower-case `9` or `11` and the letters `p` PnP client, `u` user-thread call, `m` 1.9 client on the 1.11 runtime, `c` coinstaller form, `s` two processors, `w` interrupted WKWDFX; combinations that mean nothing are refused at both entry points), `mkrun.py` writes the NT batch (every command's output in a file of its own; a failure line for any exit code other than the expected one, 9 for a test stop; the verdict file is FAIL when any line exists; no digit stands before a redirection and the written lines carry no trailing blank), `judge.py` reads the files the batch left on the floppy on the host and exits nonzero unless every expected text is there, and `run.ps1` returns that verdict as the job's exit code (6 when the guest finished and the judge refused). The job log carries the SHA-256 of every package file, of the rig files, of the generated RUN.CMD and the size and write time of the base image. Eject finds the node by the device ID (`HOSTCTL eject "PCI\VEN_1B36&DEV_0005&SUBSYS_11001AF4&REV_00"`), and the tree before and after is read.

Binaries of the final readings (SHA-256): WDMHOST.SYS 802ec746b1240943e199aff7d146cffb366fd5f9980295200aed37bbd94864b4; HOSTCTL.EXE bf15a2e61a715ac43f5522b2e12b35777f6f8eaddbc2bf8b911570d274def872; WKWDFX.EXE b7e0423765f98e4ac86e330788c93a929a2db33a3652290c4e5d5834a98320a3; WKWDFXT.EXE 56f3f105686b7556d6a53b077dcbc11abee967409b3a3ae1bf5d9e3512b7e002; WKKMDF9.SYS 80e47813404dce534bf43add2dbca0ba5a015e17d297c9471fe1bbed724a64c7; WKKMDF11.SYS 208e15240b39e689da99c123ca1d719b09da89d0298bf3692e74e96bb5a2f5f0; WKKMDP9.SYS 8b281651acf2817e1e56f5a3d0e7fd23bf57d4aa57cecbe097af699c2a523c7c; WKKMDP11.SYS 1e4d321074d633bb4a6405ef4b961d2de166b7c4b2e80595a0380e18e8a03a0b; WKKUSR.EXE b01a2a319d76af9c8bb0100a2aff884cb191c4211b0ae5c8a8d5de98265b4cdf; framework files as in the earlier rounds (1.9 wdfldr.sys d2d9b914..., wdf01000.sys 407284d3...; 1.11 wdfldr.sys 149de723..., wdf01000.sys b20f7cae...). `cabinet.dll` for the `c` readings is the one of the user's Windows 98 SE media (SHA-256 0e6965a2e6ebef00d3fd3121b24ebc0ab6bf4921699fcdb43fb01e6af864628c), copied into System32 of the test guest only and never shipped. The two-processor reading used the maintainers' prepared NT 4.0 base with the multiprocessor HAL (`nt40-mps2.img`, SHA-256 8a5771ce3a7472404ccadfb726588071d57271f11bc05241b6a2202c2487048b) and `-cpu pentium,-pse -smp 2,sockets=2,cores=1,threads=1` (QEMU's `pentium` alone has no local APIC and the MP HAL then sees one processor: the lane's own first two-processor attempts showed NUMBER_OF_PROCESSORS 1).

| Job | System | Mode | Verdict |
|---|---|---|---|
| kmdfnt2-nt40-11p-g1 | NT 4.0 | 11p | PASS |
| kmdfnt2-nt40-11ps-g1 | NT 4.0 | 11ps | PASS |
| kmdfnt2-nt40-11u-g1 | NT 4.0 | 11u | PASS |
| kmdfnt2-nt40-11w-f1 | NT 4.0 | 11w | PASS |
| kmdfnt2-nt40-9cu-g1 | NT 4.0 | 9cu | PASS |
| kmdfnt2-nt40-9m-g1 | NT 4.0 | 9m | PASS |
| kmdfnt2-nt40-9p-g1 | NT 4.0 | 9p | PASS |
| kmdfnt2-nt40-9us-g1 | NT 4.0 | 9us | PASS |
| kmdfnt2-nt351-11p-g1 | NT 3.51 | 11p | PASS |
| kmdfnt2-nt351-9np-g1 | NT 3.51 | 9np | PASS |
| kmdfnt2-nt351-9nu-g1 | NT 3.51 | 9nu | PASS |
| kmdfnt2-nt35b-11p-g1 | NT 3.50 | 11p | PASS |
| kmdfnt2-nt35b-9cu-g1 | NT 3.50 | 9cu | PASS |
| kmdfnt2-nt35b-9p-g1 | NT 3.50 | 9p | PASS |
| kmdfnt2-nt31-11p-g1 | NT 3.1 | 11p | PASS |
| kmdfnt2-nt31-9p-g1 | NT 3.1 | 9p | PASS |
| kmdfnt2-nt31-9u-g1 | NT 3.1 | 9u | PASS |
| kmdfnt2-nt31-9w-f1 | NT 3.1 | 9w | PASS |

The jobs ran under the judge as it stood when each was submitted; afterwards the judge was made stricter (the post-eject tree row must read removed, the multiprocessor kernel must be the exact image, the coinstaller must come from the second disk, the standalone readings must show the framework version and each recovery message, a reused job id starts from empty result folders) and was replayed over the floppy files of all 18 readings kept in scratch: all 18 still pass.

A PASS here means: the batch's failure file did not exist, DONE.TXT and a PASS STATUS.TXT were written, and the judge found, for every mode, the verified framework pair of the right version laid byte for byte as the folder's (and, for `c`, as the coinstaller's), `kmdf status` showing the `Wdf01000` service after register and trace, the install and start texts, the client's SUMMARY lines with fail=0 (the PnP summary for `p` and `m`), the client's library report (1.9 available; 1.11 available exactly on the 1.11 runtime), and after `kmdf unregister` the `Versions\1` key absent and the `Wdf01000` service value gone. Per mode: `p` and `m`: the tree before shows the test device started with the `wkkmdft` function, the eject answers status 00000000 for that node, the host log shows the node's query-remove and remove with 0, the tree afterwards shows it removed; `u`: `WKKUSR.EXE` prints `WKKMDFT IOCTL 00000000` and the client's debug line reads `KMDFT security before=1 status=00000000 after=1` on all four systems (`check_wkkusr.py`; the same line in all six readings); `c`: the coinstaller form lays both files from `WDFCO9.DLL` on the second disk and they equal the folder's; `s`: NUMBER_OF_PROCESSORS is 2 and the host log's kernel image line is the multiprocessor kernel (time stamp 3255a937, checksum 000e76ab, the same image as the NT 4.0 SP1 `NTKRNLMP.EXE` of record 0086); `w` (WKWDFX standalone, with the test build `WKWDFXT.EXE`): the install stops with exit code 9 after steps 1, 6 and 16 and each is finished by the next normal install, the install over two foreign files needs and uses `/FORCE` (both reported replaced, both now equal the framework files), the remove stopped after step 4 is finished by the next remove, and the two foreign files are back byte for byte.

What the first judged readings found, and what was done (every item was a defect of the test client, the rig or the tool, not of the host's behaviour under test, except where said):

- The user-thread reading's first answer was `c00000d7` (STATUS_NO_SECURITY_ON_OBJECT): the test object, an unnamed event, has no security descriptor on NT 4.0. The client now uses a volatile registry key made by a system worker.
- The next answer differed between systems (PreviousMode 0 after an attach to System on NT 3.50, 3.51 and 3.1): NT 3.x do not export `ExGetPreviousMode`, so the host answers it from the current process, which an attach changes; NT 4.0 exports it and read 1. The client now reads the thread's own field through `KeGetPreviousMode`, which every release of the scope exports, at four points (entry, after the worker, after the attach, after the detach; all 1 on all four systems).
- The version check of the PnP client assumed a runtime: a 1.9 client on the 1.11 runtime reports 1.11 available. The client now checks the version it was built for and the reading judges the runtime's report.
- The coinstaller form failed with the supplied `cabinet.dll` on NT 4.0 although `cabinet.dll` loaded and exported FDICreate, FDICopy and FDIDestroy (`CABPROBE.EXE`, a rig tool that only loads it): the FDI handles of one cabinet shared a single file cursor, so FDICopy ended in an error after the member and the final copy refused the result. Each handle now has its own cursor (`WkwdfxCabOpen`, `WkwdfxCabRead`, `WkwdfxCabSeek`; a host test reads two handles in the order FDI uses them); the coinstaller form then laid both files on NT 4.0 and NT 3.50 (the readings `kmdfnt2-nt40-9cu-g1` and `kmdfnt2-nt35b-9cu-g1`). The same defect was found independently on the Windows 9x side.
- The eject reading: the node is removed (tree state `removed`, host log `node 0 remove -> 0`), but the hosted client and the framework stay mapped: the host's log and the debug console show no unload of the client or of `Wdf01000` at the eject (only the shutdown line at the end). That is the host's design (a hosted driver is kept until the host stops); the framework service's `ZwUnloadDriver` answer is therefore not exercised by an eject and is not read here.
- The rig's own errors found by the first readings (a coinstaller attempt on guests that have no `cabinet.dll`, a second processor missing on the Pentium model, an unconditional PASS) were fixed before the table above.

Not read in a guest here: the vendor AX88179 KMDF 1.9 driver (design record 0086 section 8, route (2)); it needs a real device and an NDIS and USB stack on the NT guest that this lane does not have (see the record). The ledger stop wording of the user guide is checked by the host tests, not by a guest.

xHCI98: not applicable (framework tools and a framework host; no controller path).

## Readings, fourth round (fixes, rebuilt host and tools)

Changes of this round (commits 503953e0 to e971393f): the host carries a boot provider's refusal out instead of reading it as absence, resolves `usbd.sys` imports and forwarders only through a ready file or the importing link's own table decision, and checks PE header and section-table bounds before use; HOSTCTL's registration ledger, `kmdf trace on` (now requires a valid `Wdf01000` service) and the shared cabinet adapter changed; standalone WKWDFX installs through a pending record (design record 0095). The five KMDF readings were run again on the rebuilt host, and the standalone WKWDFX install, a second install over it and its removal were read on NT 3.1 and 4.0 (RUN.CMD of the rig's `9w`/`11w` mode: `WKWDFX install A:\ C:\WKWDT`, `dir`, the same install again, `WKWDFX remove`, `dir`).

Host WDMHOST.SYS SHA-256 b849930c8bfedc4f00b314798a95ff0e44086b6342f767b81def4d451739ec7a; HOSTCTL.EXE b6785339cc66b33c2718e38ba446e01c6d0627e5916f8fdd59400bc658a9459e; WKWDFX.EXE bca05a9b1f2ab216711bc727d85f7d17f5602f660123296d3af92ea3c3387cd4; WKKMDP9.SYS e02a56ecccd8bf6320466efc1f6ec4efeb8a9ee450a88effab9e659054030ff7; WKKMDP11.SYS 3cf057c99af562bee754e3c49ff9f15d8cd526f43e023f675f4600ae1d65e238; the framework pairs as in the third round.

| Job | System | Framework | Result |
|---|---|---|---|
| kmdfnt-nt40-9p-m1 | NT 4.0 | 1.9 | 12 of 12 PASS; `kmdf register 1` and `kmdf trace on` silent (success) |
| kmdfnt-nt40-11p-m1 | NT 4.0 | 1.11 | 12 of 12 PASS |
| kmdfnt-nt351-9np-m1 | NT 3.51 | 1.9 | 12 of 12 PASS |
| kmdfnt-nt35b-9p-m1 | NT 3.50 | 1.9 | 12 of 12 PASS |
| kmdfnt-nt31-9p-m1 | NT 3.1 | 1.9 | 12 of 12 PASS |
| kmdfnt-nt31-9w-m1 | NT 3.1 | 1.9 pair | WKWDFX: folder made, both files written, six values registered; the second install reports both files already matching; remove takes both files, the proof file, the folder and the six values; no staged, renamed-aside or backup file left; every step returned 0 |
| kmdfnt-nt40-11w-m1 | NT 4.0 | 1.11 pair | as on NT 3.1 |

An interrupted install is exercised only by the host test (`src/qa/wkwdfx_test.c`), not in a guest. xHCI98: not applicable (framework tools and a framework host; no controller path).

## Readings, third round (exact ZwSetSecurityObject, rebuilt host)

Host changes of this round (commits 2b728b34 and 0ba4f837): `ZwSetSecurityObject` is exact on NT 3.1 to 4.0 for a caller on a system thread (the Nt service run with the thread's PreviousMode forced to KernelMode, the offset read from `KeGetPreviousMode`'s own code; a call on a user thread is not read and stays open, record 0086); a dependency's outcome (absent or refused, with the exact status) is carried to the linker. The PnP form of the client (12 checks) was run on all five systems; every check passed.

Host WDMHOST.SYS SHA-256 313fae1bfe8f19d24d9932b8b74aa054d85476457d7e0dfbc6b9dba2bf498c26; WKKMDP9.SYS e02a56ecccd8bf6320466efc1f6ec4efeb8a9ee450a88effab9e659054030ff7; WKKMDP11.SYS 3cf057c99af562bee754e3c49ff9f15d8cd526f43e023f675f4600ae1d65e238; KMDF 1.9 WDFLDR.SYS d2d9b914... and WDF01000.SYS 407284d3...; KMDF 1.11 WDFLDR.SYS 149de723... and WDF01000.SYS b20f7cae.... HOSTCTL.EXE 9d6cde2e1e6fe7f8007d663a4b7e91666951e9286ede4d26d7205bb3e6a314f8 (NT 4.0 and 3.51), cff9978882fe45930ec2a99de328a3e64665c5c2c295d76793abc126c2c04631 (NT 3.50 and 3.1, with the RegQueryInfoKey class buffer).

| Job | System | Framework | Result |
|---|---|---|---|
| kmdfnt-nt40-9p-k1 | NT 4.0 | 1.9 | 12 of 12 PASS (control device with SDDL, pnp-device, timer, work item included) |
| kmdfnt-nt40-11p-k1 | NT 4.0 | 1.11 | 12 of 12 PASS |
| kmdfnt-nt351-9np-k1 | NT 3.51 | 1.9 | 12 of 12 PASS |
| kmdfnt-nt35b-9p-k2 | NT 3.50 | 1.9 | 12 of 12 PASS (binds; the earlier c000009a is gone) |
| kmdfnt-nt31-9p-k2 | NT 3.1 | 1.9 | 12 of 12 PASS |

The registry check passes with c0000034 by design (no key to read). xHCI98: not applicable (a framework host, no controller path).

## Readings, second round (after the host changes of this round)

Three host changes came out of the instrumented run (`kmdfnt-nt40-9-i1`, `Diagnostics\DbgPrintOn` = 1 and the new `DllInitialize` log line):

1. The run confirmed the first diagnosis: `WdfLdr: FxDllInitialize - ERROR: AuxKlibInitialize failed with Status 0xc00000bb` and `host: WDFLDR.SYS: DllInitialize returned c00000bb`. The host now logs every dependency's `DllInitialize` status and fails the load when it fails (the client then reports the dependency as found and not loaded).
2. `wdfldr.sys` alone is told NT 5.0 by `PsGetVersion` (record 0086, amendment 2). After it `FxDllInitialize` logs `OsVersion(0.0)`, `DllInitialize returned 0`, `WdfVersionBind` runs through `wdf01000.sys` (`Wdf01000: DriverEntry`, `LibraryCommission`, `OsVersion(4.0)`: the framework library itself sees the real version) and returns 0.
3. The next failure was a blue screen, STOP 0x1E, access violation in `RtlLengthSid` (NT 4.0 job `kmdfnt-nt40-9-f1`, NT 3.51 job `kmdfnt-nt351-9n-f1`): KMDF's SDDL reader loads well-known SIDs from `SeExports` at offsets of the Windows 7 layout (0x104 and above), which the NT 3.1 to 4.0 structure does not have. Hosted images on NT below 5.0 now get an extended `SeExports` block (the system's first 0x104 bytes plus the Authenticated Users, Restricted, Anonymous Logon, Local Service and Network Service SIDs).

| Job | System | Framework | Result |
|---|---|---|---|
| kmdfnt-nt40-9-g1 | NT 4.0 | 1.9.7600.16385 | client binds; 8 of 11 checks pass (version, memory, spinlock, waitlock, collection, string, registry, lookaside); control device fails c0000002, timer and work item fail (no device to run under) |
| kmdfnt-nt40-11-f1 | NT 4.0 | 1.11.9200.16384 | same 8 pass, 3 fail; reported 1.9 and 1.11 available (taken before the SeExports change; its control-device failure was already c0000002) |
| kmdfnt-nt351-9n-g1 | NT 3.51 | 1.9 | client binds; same 8 pass, 3 fail |
| kmdfnt-nt35b-9-g1 | NT 3.50 | 1.9 | `DllInitialize returned 0`, then the client's `DriverEntry` returns c000009a before any output; cause not read (no framework trace line; `DbgPrintOn` was set only on NT 4.0) |
| kmdfnt-nt31-9-g1 | NT 3.1 | 1.9 | as NT 3.50 |
| kmdfnt-nt40-9p-h1 | NT 4.0 | 1.9 | PnP form of the client: the host calls `AddDevice`; `WdfDeviceCreate` for the function device returns c0000002 (STATUS_NOT_IMPLEMENTED), so the timer and work item still did not run |
| kmdfnt-nt40-11p-h1 | NT 4.0 | 1.11.9200.16384 | PnP form: the host calls `AddDevice` (returns 0), the function device is created, the timer and the work item run and PASS; 11 of 12 checks pass (only the SDDL control device fails, c0000002) |

The control-device failure c0000002 is the documented `ZwSetSecurityObject` answer (record 0086, section 5.1): the control device's SDDL string needs a security-set service no NT 3.1 to 4.0 kernel exports. The PnP form on KMDF 1.9 (job above) returns c0000002 from `WdfDeviceCreate` for the function device while KMDF 1.11 creates it; the 1.9 cause is not yet read.

Not yet done: the timer and work item exercised on KMDF 1.9 (they pass on 1.11 through the PnP form); the control device with its SDDL string; NT 3.1 and 3.50 binding (c000009a); the real device; NT 4.0's native class-11 module query not seeing host-mapped images was not hit by these readings.

Earlier readings (first round, before these changes) bound nothing: every system returned c000009a from the client's `DriverEntry`.

## Readings, first round

| Job | System | Framework | Coinstaller extract | Folder extract and compare | Register | Client |
|---|---|---|---|---|---|---|
| kmdfnt-nt40-9-r2 | NT 4.0 | 1.9.7600.16385 | refused: no cabinet.dll in the system | verified, written, identical | all entries made | image loaded, `WdfVersionBind` fails: DriverEntry returned c000009a |
| kmdfnt-nt35b-9 | NT 3.50 | 1.9.7600.16385 | refused: no cabinet.dll | as above | as above | as above, c000009a |
| kmdfnt-nt31-9 | NT 3.1 | 1.9.7600.16385 | refused: no cabinet.dll | as above | as above | as above, c000009a |
| kmdfnt-nt40-11 | NT 4.0 | 1.11.9200.16384 | not offered | verified, written, identical | all entries made | image loaded, DriverEntry returned c000009a |
| kmdfnt-nt351-9-r3 | NT 3.51 | 1.9.7600.16385 | not offered (the drive probe for it hung the first run, kmdfnt-nt351-9, on NT 3.51) | verified, written, identical | all entries made | image loaded, c000009a |

SHA-256 of what the readings used: wdfldr.sys 1.9 d2d9b91438d5cc4915d1e24ae2727c9210153f48cc09339351744e465fd491fd, wdf01000.sys 1.9 407284d3055dc11944d4ee7e4357e7cf9caf8ca40ca50633ab6fd4a82cb7eea6, wdfldr.sys 1.11 149de723bf02d8449fb63b71406857db54decf2dae7be0d51d003fbcf5c2a39b, wdf01000.sys 1.11 b20f7caeea790290072bc170ebeeadb4c19e1c40db0b3fe0d4a640d0d82300d6, WdfCoInstaller01009.dll 7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77, HOSTCTL.EXE ab1f16575aade8a44f798bf0eb7c0cb430d26b08a32f805d07145b3f3cb90174, WDMHOST.SYS 8b98298af129891e73f96e9f95fc1030c29d043a74bb44df78f616d18f6241f4, WKKMDF9.SYS 50277d2f93aacf3962f68976b3ffc66daa0ada8d869f6212cc9397e19d1696af, WKKMDF11.SYS d35fdac9d3f9bf22101b9b8432bdb387e343a79c638b79842a454b480e835359.

## What the readings found

1. `HOSTCTL kmdf extract` of a coinstaller needs the system's `cabinet.dll` (the framework's cabinet reader). The NT 4.0, 3.51, 3.50 and 3.1 guests do not have it, so below Windows 2000 the coinstaller form refuses and says so; the folder form (two files already unpacked) works on all four and the laid files are byte-identical to the source. The KMDF 1.9 coinstaller's own cabinet is LZX-compressed, so a stored-cabinet fallback does not help; a built-in decompressor is the open question put to the maintainers.
2. The client does not bind yet. The host maps the client and `WDFLDR.SYS` and then the client's `DriverEntry` returns STATUS_INSUFFICIENT_RESOURCES (c000009a) before any line of the client is printed, and no line about loading `wdf01000.sys` appears. The static reading of `wdfldr.sys` 1.9 points at its internal AuxKlib initialisation, which fails for an NT major version below 5 (c00000bb) and which the host's loader ignores; the library-record set-up then fails and `WdfVersionBind` reports c000009a. Not yet confirmed by an instrumented run.
3. Registration is complete on every system: the `Wdf01000` service, `KmdfLibrary\Versions\1` and the safe-mode entries are all present after `kmdf register 1`.

xHCI98: not applicable (a KMDF host question on NT; xHCI98 does not host KMDF drivers).

## Extraction and registration host checks

The HOSTCTL and WKWDFX host suites passed, and both executables linked with
Open Watcom 2. Each executable's imports were found in the export
catalogs of the system DLLs of NT 3.1 RTM, NT 3.1, 3.50, 3.51 and 4.0.

The tester's two native x86 PE32 images had file version 1.9.7600.16385 in
the KMDF 1.9 pair and 1.11.9200.16384 in the KMDF 1.11 pair. On the Windows
build host, HOSTCTL's output from the 1.9 coinstaller matched both files of
the 1.9 pair by SHA-256. Extraction of the 1.11 pair over that output
returned 2 without /FORCE and produced the two 1.11 hashes with /FORCE.

The x86 KMDF 1.11 coinstaller returned 3 and laid
`Windows6.1-KB2685811-x86.cab`. With different bytes put at that filename,
it returned 2 and left those bytes in place. With /FORCE it returned 3
and reproduced the original cabinet SHA-256.
