# NT 3.50 and 3.51: the Services volatile key and the SYSTEM file size

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The readings behind design record [0092](../design/0092-nt35-volatile-services-key.md). Every reading is a single emulator reading (QEMU, TCG, the systems' own machine with a `qemu-xhci` at slot 5); no real machine was read. The disk edits were made offline on copies of the installed FAT16 bases with `ntboot.py` of the RDC USB test rigs (the hive editor and FAT16 reader), the harness is `leg.py` and `probe.py` beside it in the lane's scratch folder (not tracked).

## Inputs

The commits named in this record are the branch's commits as they stand on the rdc-winwdm v1.3 line. Every binary up to `16549893...` was built from the same changes on the earlier base, before the branch was moved onto v1.3 (the branch's own changes are unchanged by the move); section 3g is the build on the current base.

| Input | SHA-256 |
| --- | --- |
| NT 3.50 base `nt35b/base.img` | `16f20f6489a3089873d773cfc28a5bb74414a68503171b6d889fbefd197cb7eb` |
| NT 3.51 base `nt351/base.img` | `ece7cfbda07969ab9fedfd5c00811a7350cd85123aba67aef100b7fae38414be` |
| NT 4.0 base `nt40/base.img` | `433b8135de12e9e7...` (first 16 hexadecimal digits recorded) |
| NT 3.1 base `nt31/base.img` | NTFS, which the offline editor cannot write: no offline reading; the change is behind a run-time version guard (NT 3.50 and 3.51 only) |
| `WDMHOST.SYS` of rdc-winwdm 1.2 (released, the control) | `55ca18499321907b...` |
| `WDMHOST.SYS` of this branch, first form (name-only ownership, readings of section 2) | `46be8937c7a90fc619fd831fc4f733a5b7874e6fbd9fb4afce7cb61cf73ccb80` (commit `c7d5e844` before the move onto v1.3, which is `eca199e5` on the v1.3 base) |
| `WDMHOST.SYS` of this branch, final form (per-creation token, readings of section 3; historical, superseded by the later binaries below) | `a3eac95f7f97d94f30cc94461bc63698e67bcd0fa5699ac9fa418f51930c5b6d` (built from commit `95bf0af7` before the move onto v1.3, which is `454862e9` on the v1.3 base; MSVC 6, `build_msvc.py host`; the readings of section 3) |
| `WDMHOST.SYS` of this branch from commit `f4cf396b` (full-path name check, token query errors, section 3c) | `99a40822d4acc400ad3ebec9079b3cc8a01a39105dfb4b5f7a06bd6af8e43d5b` (MSVC 6, `build2.ps1 host`; built from the source of commit `4db91c0c` before the move onto v1.3, which is `f4cf396b` on the v1.3 base, a clean tree) |
| `WDMHOST.SYS` of this branch from commit `57713fa4` (the created key is marked through a handle opened by object pointer in the System process, directly or on a system worker thread; backup/restore creates go to the native create untouched; section 3d) | `3dc6a57efaddf3f3454a99149c27268998a27b6f1ac31f497af29ef6bf447fa9` (MSVC 6, `build2.ps1 host`; 364,544 bytes; built from the source of commit `97fe31d9` before the move onto v1.3, which is `57713fa4` on the v1.3 base) |
| `WDMHOST.SYS` of this branch from commit `259139d3` (the marker of a caller outside the System process runs on a system thread the host creates for it, not on a system worker queue; section 3e) | `342bc4fe1ff232037e3d19b653770f81a0ca460c6f41b8b54f0e6159833c6fae` (MSVC 6, `build_msvc.py host`; 364,544 bytes; built from the source of commit `7494d09a` before the move onto v1.3, which is `259139d3` on the v1.3 base) |
| `WDMHOST.SYS` of this branch from commit `892901b9` on the v1.3 base (every handle of the host's on the conversion path in the System process: one host thread made at the host's start, the probe, record, create, marker and rollback there, the image's handle made by object pointer; section 3h) | `f680c5cd058e8a4a23f4bca17805ee812ac8cd16db4c7973745d2c9ed9cc939b` (MSVC 6, `build_msvc.py host`; 401,408 bytes; built from the source of commit `892901b9`; every run of section 3h prints this hash of the binary it staged) |
| `WDMHOST.SYS` of this branch from commit `1bcadc75` (the PortCls key object of a qualifying create in the System process, the create on the host's thread under the caller's subject, the inputs copied before the step, no mutex object on a caller's thread; section 3i) | `a4e8350f1c5b7bfd3b7b83521984ce9adebafa8a91c6b0f5de09cd412c519946` (MSVC 6, `build_msvc.py host`; 405,504 bytes; built from the source of commit `1bcadc75`) |
| Test driver `WKHVPROBE.SYS` (`src/qa/wkhvprobe.c`, `build_msvc.py wkhvprobe`; staged as `WKHVPRB.SYS`, an 8.3 name) and the rig's helpers | `675138d79fab4840f99f74f64269a502deede97880e09071a72cafc5b829813a` (24,576 bytes); `HOSTCTL.EXE` `59ebde717baf8500df7d84da7d0c2a1239035bd82bde17b842cd5304847dbcdb` (from the WDM 6.00 NT readings' package); the rig's own console programs `SECQ.EXE` `d44e2accb99434a866d141cbbe5efbd8121e2785de214a0547ea6377a9b8b738` (prints the program token's user, default owner and primary group, and each named `Services` key's owner, group and DACL) and `WR.EXE` `3d45691f98dca4e5f606f8cfca7e640883b5cc4e1ce15a7e2e58bbe8c4606079` (opens a device and writes one byte), not tracked |
| `WDMHOST.SYS` of this branch from commit `7433dc21` (the posted PortCls `QueryRegistryValues` as the native routine does it: no check of the borrowed handle, `SUBKEY` opened with `MAXIMUM_ALLOWED`, `REG_EXPAND_SZ` with no environment expanded against the calling process's environment; faults in a posted step or the impersonated create cleaned up and raised again on the caller's thread; the quality of service copied whole; section 3j) | `808c287af8b2d615a25405e0887cd547f5874a4feb9020b41fca8b140799310c` (MSVC 6, `build_msvc.py host`; 409,600 bytes; the source tree of commit `7433dc21`) |
| Test driver `WKHVPROBE.SYS` of commit `7433dc21` (adds expansion, `NOVALUE` on a live and a deleted key, and `SUBKEY`; 48 checks; staged as `WKHVPRB.SYS`; section 3j) | `c59b006f878c76d2ec7d64d54006f8561f37d6ccbf7b1d2c8473d6ff31c9e2a3` (24,576 bytes; the other rig files as in the row above) |
| `WDMHOST.SYS` of this branch at commit `8b58ed99` on the v1.3 base (the same changes with the WDM 6.00 work of v1.3 beneath them; section 3g) | `e3a1d4256920c0304a8910958ade613a20b458e82c99cb22c10913597c026b53` (MSVC 6, `build_msvc.py host`; 401,408 bytes; the source tree of the branch head on v1.3) |
| `WDMHOST.SYS` of this branch from commit `8b58ed99` (`99c5fba5` before the move onto v1.3; the host's own key opened only in the System process, the marker checks the key's own name before it opens it, one NT 3.50 and 3.51 version rule on every entry; section 3f) | `16549893e39d4a32d9c44958a8cf95de284ec937a4315aa84c95b9a6c1f00f61` (MSVC 6, `build_msvc.py host`; 364,544 bytes; built from the source of commit `99c5fba5`, which became `8b58ed99` on the v1.3 base; every run of section 3f prints this hash of the binary it staged) |
| `WDMHOST.SYS` of this branch from commit `402fe44f` (section 3b) | `002da11981d4bf237a9ca8cffa1fe35a524fd98407654469afbfe71b9342ccaa` (MSVC 6; built from the source of commit `698f237d` before the move onto v1.3, which is `402fe44f` on the v1.3 base; historical, superseded by `99a40822...` above) |
| `WDMHOST.SYS` of this branch from commit `ef7aff39` (stray token sweep, access reopen, admission closed at the shutdown dispatch, removal by position, PortCls through the host hook, one shutdown status; readings of section 3a) | `ea6c2910bbbaf12982725373c995981f4ed7700e6da4208475444f4c15a0e3ce` (built from commit `790b2283` before the move onto v1.3, which is `ef7aff39` on the v1.3 base; MSVC 6) |
| class drivers (`rdcuxhci`, `rdcuhdu`, `rdcumsc`, `rdcucm`, `hidclass`) | from the Windows 95 lane's build output (the same images of both hosts): `rdcuxhci.sys` `d5333f59...`, `rdcuhdu.sys` `26580238...`, `rdcumsc.sys` `64a06e1d...`, `rdcucm.sys` `8f502ba2...`, `hidclass.sys` `311e8e8f...` |

## 1. The limit that was suspected is not a size limit

Hive files made from the base SYSTEM file by appending free bins (the hive's own bins length grown, nothing else changed), then started once each:

| System | Hive file size | Result |
| --- | --- | --- |
| NT 3.50 | 1,028,096 / 1,040,384 / 1,052,672 / 1,064,960 bytes | all start (the stopped run's size and above) |
| NT 3.50 | 2, 4, 8, 16 MB | all start |
| NT 3.51 | 2, 4, 8, 16 MB | all start |
| NT 4.0 | 4, 16 MB | all start |
| NT 3.50 | the stopped run's file (1,040,384, `237f9a16...`) | stops: `OS Loader V3.5`, `TRAP 0000000E`, cr2 `00000FFC`, eip `0029B50A` |
| NT 3.50 | the started run's file (1,028,096, `9be4e95c...`) | starts |
| NT 3.50 | the stopped run's WDMHOST `Devices` and `Interfaces` keys added to the started run's file (size and bins unchanged) | starts |
| NT 3.50 | a 3000-byte value placed in a free cell at offsets `F0000`, `FA000`, `FC000`, `100000`, `140000` | all start |
| NT 3.50 | the started run's file with `Services` volatile count 0 changed to 1 | stops |
| NT 3.50 | the stopped run's file with only that count set to 0 | starts |
| NT 3.51 | base with count 1 | stops |
| NT 4.0 | base with count 1 | starts |

The count is the `Services` key's volatile-subkey count (key node offset 24) in the SYSTEM file: 1 in the stopped run, 0 in the started one. The loader's faulting routine was read from a memory dump of the stopped NT 3.50 loader (`eip 0029B50A`, the cell lookup that follows a cell index through the hive's directory, called from the loop over the Services subkeys reading `Start`); the volatile entry has no cell in the file.

## 2. The cause, found in the guest (first form of the host, historical)

`rdcumsc.sys` creates `Services\RdcUsbDiskClassAlias` with `REG_OPTION_VOLATILE` to load a second copy of the disk class (function drivers' record 0029, section 11.3) and keeps it for the boot. The control runs with the released host show the volatile count 1 in the file after the first start (the key itself has no cell in the file).

| Run | System | Host | Start 1 | Start 2 | Start 3 | Services volatile count after start 1 |
| --- | --- | --- | --- | --- | --- | --- |
| `wwhive-nt35-old-r2` | NT 3.50 | 1.2 | starts, drive D: | stops in the loader | stops in the loader | 1 |
| `wwhive-nt351-old-r2` | NT 3.51 | 1.2 | starts, drive E: | stops in the loader | stops in the loader | 1 |

Runs on the host of this branch (record 0092), same rig, same images, three starts each, each start ended by quitting the emulator without a shutdown (the file is what the lazy flush had written):

| Run | System | Start 1 | Start 2 | Start 3 | Services volatile count after each start | Hive file after each start |
| --- | --- | --- | --- | --- | --- | --- |
| `wwhive-nt35-new-r4` | NT 3.50 | starts, drive D: | starts, drive D:, "removed 1 converted Services keys" in the host's log | same | 0, 0, 0 | 225,280 bytes, bins `0x36000` |
| `wwhive-nt351-new-r4` | NT 3.51 | starts, drive E: | starts, drive E: | starts, drive E: | 0, 0, 0 | 249,856 bytes, bins `0x3c000` |
| `wwhive-nt40-new-r4` | NT 4.0 | starts, drive E: | starts, drive E: | starts, drive E: | 0, 0, 0 (no such key made on NT 4.0) | 507,904 bytes, bins `0x7b000` |

- The same pass rule for all three: every start reaches the graphical screen, the count is 0 in the file, five hosted nodes started, a drive letter assigned to the stick. `wwhive-nt35-old-r2` and `wwhive-nt351-old-r2` are the controls that reproduce the stop on the released host (count 1, loader stop from start 2). Hive sizes before and after the change are the same (225,280 and 249,856 bytes): the host's per-device keys are not what the file grows by on this rig, and the stop does not depend on its size (section 1).
- One converted key stays in the file between starts (`Services` stable subkeys 78 against 77 on NT 3.50, 82 against 81 on NT 3.51); the host deletes it at its next start, or at its early shutdown notice on a clean shutdown. The clean-shutdown deletion was not read in a guest (these runs end without a shutdown, the case that stopped before); the start-time deletion was.
- NT 3.1: not read. Its base is NTFS, which the offline editor of these readings cannot write, and the host's change is behind the version guard (`0x0350` and `0x0351`), so its behaviour is the released host's. The earlier NT 3.1 readings of the Windows lane (key and stick, same host) started normally.
- Host test: `src/qa/hvolatile_test.c`, 42 checks, run under WSL gcc with `-std=c11 -Wall -Wextra -Werror`; `ntreg_test --skip-fixtures` (16 checks) and `regcb_test` (31 checks) pass beside it. `WDMHOST.SYS` builds clean with MSVC 6 (`build_msvc.py host`).
- Guest jobs: ids above in the guest queue's log; the runs were made on an emulator host. The raw captures (screens, host logs, the SYSTEM files after each start) are kept in the lane's scratch folder until the merge is confirmed.
- Hashes: the offline SYSTEM files of section 1 are `nt35-mouse-run-BOOTS.SYSTEM` `9be4e95c3c0267d1...`, `nt35-stick-run-TRAPS.SYSTEM` `237f9a162cbbf453...`, `nt35-base.SYSTEM` `19c029aa256731b2...`.

## 3. The final host: token ownership, planted records

The merge checks found that the first form owned a listed key by its name alone, let a recording failure run the create volatile, and did not close creation at shutdown. The final host (`WDMHOST.SYS` `a3eac95f...`, record 0092 section 4) writes a per-creation token, deletes a listed key only if the key's token equals the one recorded in the host's key, and refuses a qualifying create it cannot record. Same rig and images as section 2 (inputs unchanged, the five class drivers `rdcuxhci.sys` `d5333f59...`, `rdcuhdu.sys` `26580238...`, `rdcumsc.sys` `64a06e1d...`, `rdcucm.sys` `8f502ba2...`, `hidclass.sys` `311e8e8f...`). Every run ended its starts by quitting the emulator without a shutdown.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix2-r10` | NT 3.50 | 3 starts, normal | PASS: every start graphical, Services volatile count 0, 5 nodes started, drive D:; "removed 1 converted Services keys" at starts 2 and 3; the host key holds one `Token.RdcUsbDiskClassAlias` value (12 bytes) |
| `wwhive-nt351-fix2-r10` | NT 3.51 | same | PASS, drive E:, same log lines |
| `wwhive-nt40-fix2-r10` | NT 4.0 | same (regression) | PASS, drive E:; no `ConvertedKeys` value and no token (the change is not used on NT 4.0) |
| `wwhive-nt35-foreign-r4` | NT 3.50 | planted before the first start: `ConvertedKeys` = `Foreign1`, `Foreign2`, `Gone3`; `Services\Foreign1` (stable key, no token), `Services\Foreign2` (a copied `RdcHostConverted` of another token), `Token.Foreign2` in the host key | PASS: both foreign keys still exist after start 1, the planted list and token value are gone, the log says the records were dropped without a matching ownership marker twice and "removed 0 converted Services keys", every start graphical with a drive letter |
| `wwhive-nt351-foreign-r4` | NT 3.51 | same | PASS |
| `wwhive-nt35-malformed-r4` | NT 3.50 | `ConvertedKeys` planted as a `REG_SZ` | PASS: the log says "ConvertedKeys value malformed, reset", the host then records and converts as normal (the value afterwards is the new list), every start graphical, drive letter assigned |

- The readings were made by the guest queue on emulator hosts. Each job's result names its host; the staged folder is hash-checked by the stager.
- The first run of this form on NT 3.50 (`wwhive-nt35-fix2-r8`) failed: its cleanup opened the key with the open-link attribute, which NT 3.50 and 3.51 refuse (`c000000d`); the key stayed and the next start did not assign the drive letter. The attribute was removed (the child sweep that used it was removed too) and the runs above are the rerun. Keeping that failed run in the record is deliberate: the host test cannot see it.
- The `-foreign-r1` to `-r3` runs checked a condition that the rig made impossible to meet (the host also converts and lists its own key during start 1); the host's behaviour in them (foreign keys kept, records dropped) was the same, and the check was corrected for `-r4`.
- Host test: `src/qa/hvolatile_test.c`, 49 checks (name rule, one trailing backslash and the leaf span added), under WSL gcc with `-Wall -Wextra -Werror`; the whole `make -C src check` passes. `WDMHOST.SYS` builds clean with MSVC 6 and `check-imports.py` passes (120 imports, list `wdmhost.sys.allow`).
- Not read in a guest: the clean-shutdown sweep and the shutdown refusal (the runs end without a shutdown), a rollback after a failed token write, a registry error in the cleanup, NT 3.1.
- Raw captures (screens, host logs, the SYSTEM files after each start) of every run above are kept in the lane's scratch folder until the merge is confirmed.

## 3a. The host from commit `ef7aff39` (`WDMHOST.SYS` `ea6c2910...`)

Same rig and images as section 3, same class drivers. Normal runs end their starts by quitting the emulator without a shutdown; the shutdown runs end each start with a logon, Shutdown (Alt+S) and Enter on the guest's own keyboard.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix3-r1` | NT 3.50 | 3 starts, normal | PASS: Services volatile count 0, "removed 1 converted Services keys" at starts 2 and 3, drive letter assigned |
| `wwhive-nt351-fix3-r1` | NT 3.51 | same | PASS |
| `wwhive-nt40-fix3-r1` | NT 4.0 | same (regression) | PASS: no `ConvertedKeys` value, no token |
| `wwhive-nt35-fix3-sd3` | NT 3.50 | every start ended by a clean shutdown (2 starts) | the sweep runs at the shutdown: after each start `Services` has 77 stable subkeys (the base's count, 78 without the sweep), no `ConvertedKeys` and no token value, `SavedLog` present, the debug console says "removed 1 converted Services keys"; both starts graphical, drive D:. The job's own verdict is FAIL only on its fixed rule of five started nodes: the keyboard of this mode is the PS/2 one, so the USB keyboard node is absent (4 nodes). |
| `wwhive-nt351-fix3-sd3` | NT 3.51 | same | the same: 81 stable subkeys after each start (base), no `ConvertedKeys`, "removed 1 converted Services keys", drive E:; verdict FAIL on the same node rule only |

- Both `-sd3` runs ended every start with the logon, Shutdown and Enter (the harness's `--shutdown` mode shuts down at the end of each start, not only the first), so the sweep at shutdown was read twice per system: after start 1 and after start 2 the stable subkey count is the base's (77 and 81) and `ConvertedKeys` is absent, where a start ended by quitting leaves 78 and 82 and the list (`wwhive-nt35-fix3-r1`, `wwhive-nt351-fix3-r1`).
- The line "removed 1 converted Services keys" comes from the debug console capture (`debugcon`), not from the saved log. `SavedLog` is written after the sweep and is present only in the shutdown runs (absent in `wwhive-nt35-fix3-r1` and `wwhive-nt351-fix3-r1`), which supports the order; the saved log's own text was not read (the harness decodes it as UTF-16, the host writes it as ANSI, so no line of it was matched).
- The first two shutdown attempts (`wwhive-nt35-fix3-sd1`, `wwhive-nt351-fix3-sd1`, `wwhive-nt35-fix3-sd2`) did not test shutdown: the keys were sent to the USB keyboard, which NT 3.50 and 3.51 do not read at the logon screen (all screens identical, the guest stayed at the Welcome box). They passed only by the start-time sweep. The `-sd3` runs removed the USB keyboard from the emulator so the keys reach the PS/2 keyboard.
- Not read in a guest: the stray-token sweep, the reopen after a lost create race, the shutdown refusal (admission closed), a rollback after a failed token write, a registry error in the cleanup (fault-injection paths, checked by reading the code; the 63-check host test covers the name rule and the list and position helpers only, not registry input and output), NT 3.1.

## 3b. The host from commit `402fe44f` (`WDMHOST.SYS` `002da11981d4bf237a9ca8cffa1fe35a524fd98407654469afbfe71b9342ccaa`)

Built with MSVC 6 from the source of commit `402fe44f` (registry-link name check, lock-free admission close, relative reopen after a lost race, PortCls creates only through the conversion when they qualify, the registry's case rule); `check-imports.py` passes (120 imports). Same rig, images and class drivers as section 3. Host test `src/qa/hvolatile_test.c`: 68 checks (the earlier 63 and 5 for a non-ASCII case pair), the whole `make -C src check` passes.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix5b-r1` | NT 3.50 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive D:; the debug console says "removed 1 converted Services keys" at starts 2 and 3; `ConvertedKeys` and one `Token.RdcUsbDiskClassAlias` present between starts. That removal proves the new name check passes for the real key on NT 3.50. |
| `wwhive-nt351-fix5b-r1` | NT 3.51 | same | PASS, drive E:, same lines |
| `wwhive-nt40-fix5b-r1` | NT 4.0 | same (regression) | PASS: no `ConvertedKeys`, no token |
| `wwhive-nt35-fix5b-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | the sweep runs at the shutdown: 77 stable subkeys after each start, no `ConvertedKeys`, no token value, `SavedLog` present, "removed 1 converted Services keys"; both starts graphical, drive D:. The job's verdict is FAIL only on its five-node rule (4 nodes, no USB keyboard in this mode). |
| `wwhive-nt351-fix5b-sd1` | NT 3.51 | same | the same with 81 stable subkeys, drive E:; FAIL on the node rule only |

- Not read in a guest: the link refusal (no registry link was planted), the relative reopen after a lost create race (a lost race cannot be made on demand; that an open with an empty name relative to a key handle works on NT 3.50 and 3.51 is therefore also unread), the shutdown refusal, the stray-token sweep, a PortCls create (the rig has no PortCls image), a rollback after a failed token write, a registry error in the cleanup, NT 3.1.

## 3c. The host from commit `f4cf396b` (`WDMHOST.SYS` `99a40822d4acc400ad3ebec9079b3cc8a01a39105dfb4b5f7a06bd6af8e43d5b`)

Built with MSVC 6 from the tree of commit `f4cf396b` (the cleanup compares the full resolved name of the opened key with the resolved name of `CurrentControlSet\Services` plus the leaf; a native token query error keeps the record, separate from a missing or malformed token; the redundant flag set in the sweep is gone); `check-imports.py` passes (120 imports). Same rig, images and class drivers as section 3. Host test `src/qa/hvolatile_test.c`: 80 checks (the earlier 68 and 12 for the full-path comparison), the whole `make -C src check` passes.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix6-r1` | NT 3.50 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive D:; "removed 1 converted Services keys" at starts 2 and 3; `ConvertedKeys` and one `Token.RdcUsbDiskClassAlias` present between starts. The removal proves the full-path check passes for the real key (inference, not printed in the logs: the removal shows that the opened key's name and the parent's name come out of `ObQueryNameString` in the same form; that this form is the name after a link was followed, which a rejection of a link to `ControlSet002` depends on, is not read) on NT 3.50. |
| `wwhive-nt351-fix6-r1` | NT 3.51 | same | PASS, drive E:, same lines |
| `wwhive-nt40-fix6-r1` | NT 4.0 | same (regression) | PASS: no `ConvertedKeys`, no token |
| `wwhive-nt35-fix6-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | the sweep runs at the shutdown: 77 stable subkeys after start 2, no `ConvertedKeys`, no token value, `SavedLog` present, "removed 1 converted Services keys"; both starts graphical, drive D:. The job's verdict is FAIL only on its five-node rule (4 nodes, no USB keyboard in this mode). |
| `wwhive-nt351-fix6-sd1` | NT 3.51 | same | the same with 81 stable subkeys, drive E:; FAIL on the node rule only |

- Not read in a guest: the link refusal (no registry link was planted; the comparison is covered by the host test only), the parent resolution failing, a native token query error, the lost-race reopen and the handle interval of this host (both replaced by later commits; section 3f lists what is not read for the current host), the shutdown refusal, the stray-token sweep, a Last Known Good boot (the control set was unchanged after a logon in these runs), a PortCls create, a rollback after a failed token write, a registry error in the cleanup, NT 3.1.
- Source commit: the binary above is built from `f4cf396b`; `402fe44f` is the source of `002da119...` and `577bcba7` and earlier are historical.
- The raw captures are kept in the lane's scratch folder until the merge is confirmed.

## 3d. The host from commit `57713fa4` (`WDMHOST.SYS` `3dc6a57efaddf3f3454a99149c27268998a27b6f1ac31f497af29ef6bf447fa9`)

Built with MSVC 6 from the source of commit `57713fa4` (the image's create keeps its own access and no widened handle exists; a new key is referenced by the image's handle and then marked, or rolled back, through a handle opened by object pointer in the System process, directly or on a system worker thread of the `CriticalWorkQueue`; backup/restore creates go to the native create untouched); `check-imports.py` passes (120 imports). Same rig, images and class drivers as section 3 (`rdcuxhci.sys` `d5333f59...`, `rdcuhdu.sys` `26580238...`, `rdcumsc.sys` `64a06e1d...`, `rdcucm.sys` `8f502ba2...`, `hidclass.sys` `311e8e8f...`, checked against the staged package before the runs). Host test `src/qa/hvolatile_test.c`: 111 checks (the earlier 80 and 31 for the marker operations and the backup/restore exclusion), the whole `make -C src check` passes.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix7-r1` | NT 3.50 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes (99 to 100 debug lines), drive D:; `ConvertedKeys` and one `Token.RdcUsbDiskClassAlias` present after every start; "removed 1 converted Services keys" at starts 2 and 3; the create status 00000000 and "made stable" at every start. The token is written through the new marking path on a real NT 3.50, so the reference by the image's handle and the open by object pointer work there. |
| `wwhive-nt351-fix7-r1` | NT 3.51 | same | PASS, drive E:, same lines (98 debug lines) |
| `wwhive-nt40-fix7-r1` | NT 4.0 | same (regression) | PASS: no `ConvertedKeys`, no token, 5 nodes, drive E: |
| `wwhive-nt35-fix7-sd1` | NT 3.50 | submitted as a clean-shutdown run (2 starts); it was not one | PASS as a run of two starts each ended by quitting: both starts graphical, 5 nodes, drive D:. The harness copy staged for this job had lost its shutdown mode, so each start was ended by quitting the emulator with the USB keyboard present (5 nodes): `ConvertedKeys` and the token are in the file after both starts, no `SavedLog` is written, and the one "removed 1 converted Services keys" at start 2 comes before that start's own conversion, which makes it the startup cleanup. The shutdown sweep is not read for this host. |
| `wwhive-nt351-fix7-sd1` | NT 3.51 | same | the same: PASS as two quit starts, drive E:, the list and token after both starts, no `SavedLog`; not a shutdown reading |

- Not read in a guest: the clean-shutdown sweep of this host (see the two `-sd1` rows); whether the marker ran directly or on the worker (the host logs neither; the create comes from a hosted driver's start, which the host runs in the System process, so the direct path is inferred, and the worker path, under contention or not, is covered by the host test only); the lost-race disposition (the image gets the native handle and disposition, and the leaf's record and token are removed again; a lost race cannot be made on demand); backup/restore forwarding (a name-rule check in the host test only); a failed reference by the image's handle or a failed open by object pointer; a failed marker write, its rollback and a failed rollback; the link refusal (no registry link was planted; covered by the host test only); a Last Known Good boot (record 0092; no Last Known Good start was made); the shutdown refusal, the stray-token sweep, a PortCls create, a registry error in the cleanup, NT 3.1.
- Source commit: the binary above is built from `57713fa4`; `f4cf396b` is the source of `99a40822...` (section 3c) and earlier commits are historical.
- The raw captures (guest logs of the five jobs) are kept in the lane's scratch folder and the guest queue's log folder until the merge is confirmed.

## 3e. The host from commit `259139d3` (`WDMHOST.SYS` `342bc4fe1ff232037e3d19b653770f81a0ca460c6f41b8b54f0e6159833c6fae`)

Built with MSVC 6 from the source of commit `259139d3` (a caller outside the System process runs the marker on a system thread that the host creates for that marker and waits for until it has ended; no system worker queue is used, so a critical worker pool whose workers wait for the conversion mutex cannot hold the marker up; record 0092, section 4); `check-imports.py` passes (120 imports). Same rig, images and class drivers as section 3 (`rdcuxhci.sys` `d5333f59...`, `rdcuhdu.sys` `26580238...`, `rdcumsc.sys` `64a06e1d...`, `rdcucm.sys` `8f502ba2...`, `hidclass.sys` `311e8e8f...`, checked against the staged package before the runs). Host test `src/qa/hvolatile_test.c`: 144 checks (the earlier 111 and 33 for the thread marker and the model of a blocked critical pool, with a caller outside the pool and one that is a pool worker), the whole `make -C src check` passes. The harness's shutdown mode was rebuilt for these runs (no USB keyboard, so the keys reach the PS/2 keyboard; each start ends with Ctrl+Alt+Del, Alt+S and Enter, then the emulator is quit) and now checks the shutdown sweep itself after each start: a removal logged after that start's own conversion (the startup cleanup comes before it), no `ConvertedKeys` and no token in the file, and `SavedLog` present.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-fix8-r1` | NT 3.50 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive letter; `ConvertedKeys` and one `Token.RdcUsbDiskClassAlias` present after every start (78 stable subkeys against the base's 77); "made stable" at every start and "removed 1 converted Services keys" at starts 2 and 3 (the startup cleanup, before that start's conversion) |
| `wwhive-nt351-fix8-r1` | NT 3.51 | same | PASS, the same lines (82 stable subkeys against 81) |
| `wwhive-nt40-fix8-r1` | NT 4.0 | same (regression) | PASS: no `ConvertedKeys`, no token, 5 nodes, 113 stable subkeys unchanged |
| `wwhive-nt35-fix8-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | PASS: after each start 77 stable subkeys (the base's), no `ConvertedKeys`, no token value, `SavedLog` present; the debug console has "made stable" and then "removed 1 converted Services keys" in the same start, so the removal is the shutdown sweep; both starts graphical, drive letter, 4 nodes (no USB keyboard in this mode, which the harness now allows for) |
| `wwhive-nt351-fix8-sd1` | NT 3.51 | same | PASS: the same with 81 stable subkeys |

- The verdict line of the two shutdown logs still states the rule as "5 nodes started" (`>= 5 nodes`), while the harness's check for this mode accepted 4 (each log's per-start lines say "4 node start(s) ok"); the logs of section 3f state the four-node allowance in the verdict line itself.
- The shutdown sweep of this host is read on NT 3.50 and 3.51, twice per system. The two runs `wwhive-nt35-fix7-sd1` and `wwhive-nt351-fix7-sd1` of section 3d were not shutdown readings.
- Not read in a guest: which marker path ran (not logged; the create comes from a hosted driver's start in the System process, so the direct path is inferred, and the thread path, the blocked-pool case included, is covered by the host test only); the lost-race disposition and the removal of its record and token; backup/restore forwarding; a failed reference by the image's handle, a failed open by object pointer and a thread that cannot be created; a failed marker write, its rollback and a failed rollback; the link refusal; a Last Known Good boot; the shutdown refusal, the stray-token sweep, a PortCls create, a registry error in the cleanup, NT 3.1.
- The raw captures (the guest logs of the five jobs, with each start's hive and debug console report) are kept in the guest queue's log folder until the merge is confirmed.

## 3f. The host from commit `8b58ed99`, built as `99c5fba5` (`WDMHOST.SYS` `16549893e39d4a32d9c44958a8cf95de284ec937a4315aa84c95b9a6c1f00f61`)

Built with MSVC 6 from the source of commit `99c5fba5` on the earlier base, which became `8b58ed99` when the branch was moved onto v1.3 (the recording, the removal after a lost race or a failed marker, and the cleanup open the host's own service key only in the System process, directly or on a system thread the host creates for that step; before the marker opens the new key by object pointer it checks that the object's own name is the resolved `Services` parent plus the leaf; one version rule, NT 3.50 and 3.51 only, gates every entry and the open by object pointer itself, because that open of a key stops NT 3.1; record 0092, section 4); `check-imports.py` passes (120 imports). Same rig, images and class drivers as section 3. Host test `src/qa/hvolatile_test.c`: 204 checks (the earlier 144, and 60 for the identity check, the routing of the recording, removal and cleanup steps, and the version rule on NT 3.1, 3.50, 3.51, 4.0 and 5.0), the whole `make -C src check` passes. The harness now prints the SHA-256 and size of every binary it stages into the guest, so each run below names its build in its own log: `WDMHOST.SYS` `16549893...` (364,544 bytes), `rdcuxhci.sys` `d5333f59...`, `rdcuhdu.sys` `26580238...`, `rdcumsc.sys` `64a06e1d...`, `rdcucm.sys` `8f502ba2...`, `hidclass.sys` `311e8e8f...` in all five.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt35-h1654-r1` | NT 3.50 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive letter; 78 stable subkeys after every start (the base's 77 and the converted key); "made stable" at every start, so the identity check passed for the real key; "removed 1 converted Services keys" at starts 2 and 3 (the startup cleanup) |
| `wwhive-nt351-h1654-r1` | NT 3.51 | same | PASS, the same lines (82 stable subkeys against 81) |
| `wwhive-nt40-h1654-r1` | NT 4.0 | same (regression) | PASS: no conversion line, 113 stable subkeys unchanged, 5 nodes |
| `wwhive-nt35-h1654-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | PASS: after each start 77 stable subkeys, no `ConvertedKeys`, no token value, `SavedLog` present; "made stable" and then "removed 1 converted Services keys" in the same start (the shutdown sweep) |
| `wwhive-nt351-h1654-sd1` | NT 3.51 | same | PASS: the same with 81 stable subkeys |

- The guest logs (the guest queue's log folder) have these SHA-256 values: `wwhive-nt35-h1654-r1.log` `e427427177e8778f...`, `wwhive-nt351-h1654-r1.log` `246b851a996e6c5f...`, `wwhive-nt40-h1654-r1.log` `65abf8c4dcb2b7e2...`, `wwhive-nt35-h1654-sd1.log` `7d9709c200ca974a...`, `wwhive-nt351-h1654-sd1.log` `28f338ad6f1dd7da...`.
- A marked key on NT 3.50 and 3.51 shows that the name check before the marker passes for the key just made (the object's name and the parent's name come out of `ObQueryNameString` in the same form) and that the recording and removal steps write the host's key on these systems; which path ran (directly in the System process or on a step thread) is not logged.
- Not read in a guest: the thread paths of the marker, the recording, the removal and the cleanup (the create comes from a hosted driver's start in the System process, so the direct path is inferred; the thread paths and the blocked-pool model are covered by the host test only); an identity mismatch; the lost-race disposition and the removal of its record and token; backup/restore forwarding; a failed reference by the image's handle, a failed open by object pointer and a thread that cannot be created; a failed marker write, its rollback and a failed rollback; the link refusal; a Last Known Good boot; the shutdown refusal, the stray-token sweep, a PortCls create, a registry error in the cleanup; NT 3.1 (the version rule keeps every part of the change off there; a host test only, with the host's NT 3.1 detection read in an earlier NT 3.1 run, record 0092 section 4).
- The raw captures are kept in the guest queue's log folder until the merge is confirmed.

## 3g. The same changes on the v1.3 base (`WDMHOST.SYS` `e3a1d4256920c0304a8910958ade613a20b458e82c99cb22c10913597c026b53`)

The branch was moved onto the v1.3 line, which brought the WDM 6.00 work of the host beneath it; the only overlap is the host's start, where the cleanup of converted keys now runs after the WDM 6.00 settings are read (both kept). Built with MSVC 6 from the branch head; `check-imports.py` passes (120 imports); host test `src/qa/hvolatile_test.c` 204 checks and the whole `make -C src check` pass on this tree. Same rig, images and class drivers as section 3f, the hashes printed by each run.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt351-he3a1-r2` | NT 3.51 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive letter; 82 stable subkeys after every start; "made stable" at every start and "removed 1 converted Services keys" at starts 2 and 3; log SHA-256 `e809a3554fa50191...` |
| `wwhive-nt40-he3a1-r2` | NT 4.0 | same (regression) | PASS: no conversion line, 113 stable subkeys unchanged, 5 nodes; log SHA-256 `ff3a61fe6a59633a...` |

- NT 3.50 and the clean-shutdown sweep were not read on this build: they were read on the `16549893...` build of the same conversion code on the earlier base (section 3f), not on this build.
- What is not read in a guest is as listed in section 3f.

## 3h. The host from commit `892901b9` (`WDMHOST.SYS` `f680c5cd058e8a4a23f4bca17805ee812ac8cd16db4c7973745d2c9ed9cc939b`)

Built with MSVC 6 from the source of commit `892901b9` on the v1.3 base: every handle the host opens, uses or closes on the conversion path is in the System process (one host-owned system thread made when the host starts in the System process; the probe, the record, the stable create, the marker through the create's own handle, the reference and the rollback run there, directly when the caller is the System process; the image's handle is made by object pointer in the image's context and never closed by the host; record 0092, section 4). Before it, the host's probe handle, the handle of each step thread and, after a failed marker, the image's own handle were closed by the host in the caller's process, where a kernel-mode close of a value already closed by another thread of that process stops NT 3.51. `check-imports.py` passes (120 imports). Host test `src/qa/hvolatile_test.c`: 492 checks (the flow with fake operations that record where each operation ran and which process's table holds each handle, for a caller in the System process and one outside it, over the probe that finds the key, a new key, the lost race, a failed marker write, rollback, reference and open by pointer, a missing thread, and NT 3.1 and 4.0; the same checker rejects the earlier order; the checks of the removed per-step thread, the identity check before the marker and the blocked-pool model went with that code), the whole `make -C src check` passes. Same rig, images and class drivers as section 3f.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-nt351-hf680-r3` | NT 3.51 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 5 nodes, drive letter; 82 stable subkeys after every start; `ConvertedKeys` and `Token.RdcUsbDiskClassAlias` present; "made stable" at every start and "removed 1 converted Services keys" at starts 2 and 3; no host failure line; log SHA-256 `2b7788abed03b0ed...` |
| `wwhive-nt40-hf680-r3` | NT 4.0 | same (regression) | PASS: no conversion line, 113 stable subkeys unchanged, 5 nodes; log SHA-256 `d1cea76192596e4c...` |
| `wwhive-nt35-hf680-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | PASS: after each start 77 stable subkeys, no `ConvertedKeys`, no token value, `SavedLog` present; "made stable" and then "removed 1 converted Services keys" in the same start (the shutdown sweep); 4 nodes (no USB keyboard in this mode); log SHA-256 `ce43cc768757a993...` |

- On NT 3.50 and 3.51 the host's thread is taken to have been made at every start because no log has the line that its failure writes (inferred; a made thread is not logged); on NT 4.0 no thread is made (the conversion is off there). The creates of these runs come from a hosted driver's start in the System process, so they took the direct path (inferred; the path is not logged). The posted path to the host's thread and the open by object pointer in a process other than System are covered by the host test only on this build (read in section 3i on the later host).
- Not read in a guest: as listed in section 3f, with the posted path in place of the step threads and without the identity check (removed with the marker's open by pointer); NT 3.51 with a clean shutdown and NT 3.50 with quitting were not read on this build (read on the same conversion steps' earlier forms in sections 3e and 3f).
- The raw captures are kept in the guest queue's log folder until the merge is confirmed.

## 3i. The host from commit `1bcadc75` (`WDMHOST.SYS` `a4e8350f1c5b7bfd3b7b83521984ce9adebafa8a91c6b0f5de09cd412c519946`)

Built with MSVC 6 from the source of commit `1bcadc75`: a PortCls key object made by a qualifying general-key create, and every subkey made through it, holds its handle in the System process and runs every method there; `QueryRegistryValues` calls the image's routines on the image's thread; the stable create on the host's thread runs under the caller's captured subject; the name, class, descriptor and quality of service are copied before the step and the name rule is decided on the copy; the conversion lock is an event taken in a critical region and the host's thread takes requests from a list guarded by a spin lock, so no mutex object is waited on by a caller's thread (record 0092, section 4). `check-imports.py` passes (120 imports). Host test `src/qa/hvolatile_test.c`: 782 checks (adds the PortCls key object with each method, the last release, a failed allocation and `QueryRegistryValues`; the subject of each create; the copies; the request list and a source check that no mutex object remains in the conversion; models of the earlier forms are rejected by the same checkers), the whole `make -C src check` passes.

The posted path is read with a test driver called from a program's process. The rig (lane scratch, not tracked) boots the base with QEMU's `pci-testdev`, logs on as Administrator, and from a command prompt runs `HOSTCTL install wkhvprobe A:\WKHVPRB.SYS "PCI\VEN_1B36&DEV_0005"`, `HOSTCTL start`, `WR \\.\WKHVPROBE` (the write's dispatch runs in the process of `WR.EXE`, the program that makes the write), `SECQ WkHvProbeA WkHvProbeB WkHvProbeC WDMHOST` and `HOSTCTL log`, then shuts the guest down. The rig of these runs took a screen that stopped changing as the end of the shutdown; the shutdown itself is read by the separate `sd1` run (removal logged, the saved hive without the list or a token). In the write the driver logs whether its process is System, makes `Services\WkHvProbeA` with `ZwCreateKey` (volatile, no descriptor) and writes and reads a value, then makes `Services\WkHvProbeB` with `PcNewRegistryKey` (general key, volatile), sets and reads a value, queries the key, makes the stable subkey `Sub` and sets a value in it, and calls `QueryRegistryValues` with one routine that checks it runs on the write's thread and process and itself makes `Services\WkHvProbeC` with `ZwCreateKey` (volatile); 25 checks. The verdict needs 0 failed, the dispatch outside System, the "made stable" line for all three keys, no host failure line, and each key's owner and group equal to the program token's default owner and primary group (as `SECQ` prints them).

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-pp-nt351-ha4e8-r1` | NT 3.51 | create from a program's process | PASS: dispatch not in System; 25 checks, 0 failed (the routine on the write's thread, called with no post outstanding; its own create of C posted to the host's thread and waited for it); A, B and C made stable; owner `S-1-5-32-544` and group `...-513` (the token's default owner and primary group) on all three; log SHA-256 `24974333d8d982cc...` |
| `wwhive-pp-nt35-ha4e8-r1` | NT 3.50 | same | PASS: as on NT 3.51; log SHA-256 `2c73a0dc559f2fe3...` |
| `wwhive-nt351-ha4e8-r4` | NT 3.51 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 82 stable subkeys, 5 nodes, drive letter; "made stable" at every start and "removed 1 converted Services keys" at starts 2 and 3; log SHA-256 `189946e1984b28e0...` |
| `wwhive-nt40-ha4e8-r4` | NT 4.0 | same (regression) | PASS: no conversion line, 113 stable subkeys unchanged, 5 nodes; log SHA-256 `625705b3e57dfad5...` |
| `wwhive-nt35-ha4e8-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | PASS: 77 stable subkeys after each, no `ConvertedKeys`, no token value, `SavedLog` present; "made stable" and then "removed 1 converted Services keys" in the same start; 4 nodes; log SHA-256 `a9d64ba502b7e78b...` |

- Control on the host of section 3h (`f680c5cd...`), same rig and package otherwise: `wwhive-pp-nt351-hf680-c4` (NT 3.51), 25 checks, 0 failed, but all three keys have the group `S-1-5-18` (System) instead of the token's primary group: the check fails on the earlier host as it should (log SHA-256 `7a25582c812f96c0...`).
- A build before the last two changes (`4dce6774...`) failed `QueryRegistryValues` with `STATUS_INVALID_HANDLE` on NT 3.50 and 3.51 (`wwhive-pp-nt35-h4dce-r4`, `wwhive-pp-nt351-h4dce-r4`): the walk checked the key's handle in the caller's process although it lives in the System process; fixed in this build and covered by a host check. A build with that fix but the earlier mutex (`065e4c24...`) read the same as this section's five runs.
- Each run's log carries the staged files' hashes.
- Not read in a guest: as listed in section 3f, without the posted path and the open by pointer, now read here; the PortCls failure and allocation paths, `DeleteKey`, `EnumerateKey`, a caller impersonating at Identification or Anonymous level, a caller with an explicit owner, and NT 3.1 (where none of this runs).
- The raw captures are kept in the guest queue's log folder until the merge is confirmed.

## 3j. The host from commit `7433dc21` (`WDMHOST.SYS` `808c287af8b2d615a25405e0887cd547f5874a4feb9020b41fca8b140799310c`)

Built with MSVC 6 from the source of commit `7433dc21`: the posted walk of a PortCls key object's `QueryRegistryValues` uses the key's handle as given (no check before the table), opens `SUBKEY` entries with `MAXIMUM_ALLOWED`, and with no environment expands a `REG_EXPAND_SZ` value against the calling process's environment, read on the caller's thread from its TEB, PEB and process parameters and copied (record 0092, section 4); a fault in a step on the host's thread, or in the create made under the caller's subject, always drops the subject and signals the step, and the caller raises it again after releasing the lock, the subject and the copies; the quality of service is copied whole without a `Length` check. `check-imports.py` passes (120 imports). Host test `src/qa/hvolatile_test.c`: 936 checks (adds the walk with no probe and `MAXIMUM_ALLOWED`, the environment capture only outside System and only for no environment, its bound and its release, a fault in the capture, in a posted step and in the create, each with the subject dropped and the step signalled), the whole `make -C src check` passes.

The posted path is read with the rig of section 3i and the test driver extended to 48 checks: after the earlier checks, key B gets the `REG_EXPAND_SZ` values `Exp` = `%SystemRoot%\x` and `ExpNone` = `%WkHvNoSuchVar%y` and one `QueryRegistryValues` reads both (the routine must get `REG_SZ`, `Exp` expanded with no percent sign left, `ExpNone` as stored); a `NOVALUE` entry is called once with no name, also on a subkey `Del` that was made and then deleted; a `SUBKEY` entry reads `Sub`'s own `Probe` value while B holds another. The rig now counts a shutdown only when QEMU reports the guest stopped or the screen shows the Shutdown Computer box's message ("It is now safe to turn off your computer.", matched pixel for pixel against the earlier runs' last screens), and the control's verdict needs `SECQ` to have read the token and all three keys.

| Run | System | What | Result |
| --- | --- | --- | --- |
| `wwhive-pp-nt351-h808c-r1` | NT 3.51 | create from a program's process | PASS: dispatch not in System; 48 checks, 0 failed; `Exp` delivered as `C:\WINNT35\x`, `ExpNone` as stored; `NOVALUE` once on B and on the deleted `Del`; `SUBKEY` read `Sub`; A, B and C made stable with the token's owner and group; the safe-to-turn-off screen shown; log SHA-256 `f28a929dca0dc863...` |
| `wwhive-pp-nt35-h808c-r1` | NT 3.50 | same | PASS: as on NT 3.51; log SHA-256 `c0076094cad01081...` |
| `wwhive-nt351-h808c-r1` | NT 3.51 | 3 starts, each ended by quitting | PASS: every start graphical, Services volatile count 0, 82 stable subkeys, 5 nodes, drive letter; "removed 1 converted Services keys" at starts 2 and 3; log SHA-256 `40b94d4fe24ecdb5...` |
| `wwhive-nt40-h808c-r1` | NT 4.0 | same (regression) | PASS: no conversion line, 113 stable subkeys, 5 nodes; log SHA-256 `2f76e2e12201697d...` |
| `wwhive-nt35-h808c-sd1` | NT 3.50 | every start ended by a clean shutdown (2 starts) | PASS: 77 stable subkeys after each, no `ConvertedKeys`, no token value, `SavedLog` present; the removal logged after each start's own conversion; log SHA-256 `699a3a2c2cebb559...` |

- The native behaviour that the three walk changes follow was read from the NT 3.50 and 3.51 kernel images (record 0092), not from a native run in a guest: the native `RtlQueryRegistryValues` is not called on this path (the host's walk replaces it outside System), so the guest shows the host's behaviour only.
- An earlier build of the same changes without the quality-of-service change (`0038aea5...`) read the same on NT 3.51 and 4.0 (3 starts) and NT 3.50 (clean shutdown): `wwhive-nt351-h0038-r1`, `wwhive-nt40-h0038-r1`, `wwhive-nt35-h0038-sd1`.
- Each run's log carries the staged files' hashes.
- Not read in a guest: a fault in a posted step, in the create or in the environment capture (none can be made to happen in these readings); an environment changed by another thread during the call; a caller with a nonstandard quality-of-service length or an invalid descriptor; otherwise as listed in section 3i.
- The raw captures are kept in the guest queue's log folder until the merge is confirmed.

## 4. What is not covered

- The stop needs no particular key: any volatile entry under `Services` stops NT 3.50 and 3.51 (reading section 1). A driver other than the hosted ones that does the same is out of the host's reach.
- A converted key that gains subkeys is not removed (the host does not delete subkeys); the limits of record 0092 section 4 apply: the host removed or disabled after a reset, a key made unmarked by two failed registry writes, a reset between the create and the token write.
- Not read: real hardware; the paths listed as not read in sections 3i and 3j (the current changes); NT 3.1.
