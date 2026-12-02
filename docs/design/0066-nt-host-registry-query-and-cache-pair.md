# 0066. NT host: RtlQueryRegistryValues and the SpecifyCache pair

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It is agreed once an independent review agrees it (roadmap question 11).

**Roadmap:** task 1.8 and its reading task, record 0063 step 2 ("exact bindings required for default loading"), the NT rows: `RtlQueryRegistryValues` and the Allocate/Free SpecifyCache pair on NT 3.1 to 4.0. The Windows 95 rows of the same step belong to other records.

## 1. What was open

Record 0063 step 2 makes NT's `RtlQueryRegistryValues` exact, "including the watched path in `src/host/hreg.c`", and the SpecifyCache pair exact where possible on each backend (section 3.4, "NT"; question 592). Two facts found at the start:

- The host's `RtlQueryRegistryValues` is the system's own routine while no registry callback is registered (`regWatched()` false), so on that path it is exact by construction. While a callback is registered the host answers with the shared table walk of `kernel/wdmregrtl.h`, written for the VMM backend, so that every `Zw` call is seen. That walk is the partial row (`docs/testing/wdm-120-s5.md`, section 1: "has no environment to expand a REG_EXPAND_SZ against").
- The SpecifyCache pair (`host/hwdm.c`) served `MmCached` only and filtered placement after one allocation.

"Exact" is taken here as: the same results as the system's own routine, read on the guests, for every case the system answers; and for the pair, the placement and cache contract of the XP routine, with a matched free.

## 2. RtlQueryRegistryValues

**Reference.** The system's routine, read on the guests. `src/qa/qrv_vectors.h` is a battery of 129 table vectors (every flag of `RTL_QUERY_REGISTRY_TABLE`, defaults of every type, every value type delivered by routine and by `DIRECT`, `REG_MULTI_SZ` and `REG_EXPAND_SZ` forms, every `RelativeTo`, routine failures, a nested call, invalid tables), and `src/qa/qrvprobe.c` (`WKQRV.SYS`, hosted by `WDMHOST.SYS`) runs it twice in one driver: phase N with no callback registered (the system's routine) and phase W after `CmRegisterCallback` (the walk). The system's lines are kept as evidence (`docs/testing/evidence/qrv-nt40-native.txt`, `qrv-nt351-native.txt`).

**Finding.** The VMM's walk differed from the system's on 51 of 129 vectors on NT 4.0. Among them: a table ends at the first entry with no routine and neither `SUBKEY` nor `DIRECT`; a missing subkey ends the call with `STATUS_OBJECT_NAME_NOT_FOUND` whether required or not; a missing value takes its default even when `REQUIRED`; the routine is given the value's name as stored and its data as stored (no terminators added, odd lengths kept); `REG_NONE` values are skipped; `REG_MULTI_SZ` goes to a routine one `REG_SZ` per string (the list's last terminator not a string) and, under `NOEXPAND`, whole with one more terminator; `DIRECT` multi strings fill an array of `UNICODE_STRING`; `DIRECT` with no name or with a routine is `STATUS_INVALID_PARAMETER`; an optional or missing key is `STATUS_OBJECT_NAME_NOT_FOUND`; an absolute path needs its leading backslash.

**Releases differ.** NT 3.51 delivers nothing for a `REG_MULTI_SZ` list that starts with the empty string (no routine call, no `DIRECT` copy); NT 4.0 delivers it as one empty string. The walk asks the host's `WhNtVersion`. NT 3.1 and 3.5 were not read: the walk follows NT 3.51 on them (same code line; an assumption, not a reading).

**Change.** `src/host/hregnt.h` is a walk of its own for the host, used by `hostRtlQueryRegistryValues` while a callback is registered. It follows those readings, still through the notified `Zw` names. The VMM backend keeps `kernel/wdmregrtl.h` (record 0004's rules and `vmm_reg_test` are untouched). `kernel/wdmregrtl.h` still serves the host's four other `Rtl` registry names.

**Not exact, and why.**

- *REG_EXPAND_SZ.* The system's routine faulted (`c0000005`) on every value holding a complete `%NAME%` and on a string default given no data, on the hosted driver's system thread, on NT 4.0 with an environment given or not, and stopped NT 3.51 (STOP 0x50); a string with no complete `%NAME%` (an unmatched or doubled percent sign) came back unchanged, typed `REG_SZ`, as the walk gives it. There is no answer to match for the rest. The walk expands `%NAME%` against the environment the caller passes (case-insensitive, an unknown name left as written, the result typed `REG_SZ`) and leaves the string as stored where none is passed. This is a decision for the maintainers (question 620).
- *A NULL table* faults on NT 4.0; the walk returns `STATUS_INVALID_PARAMETER`.
- *RTL_REGISTRY_USER* depends on the thread's token; the guest's own hive answered `STATUS_OBJECT_NAME_NOT_FOUND`. The walk keeps the host's `.Default` fallback.
- The shared header's `RTL_REGISTRY_OPTIONAL` rule (success on a missing key) is not the system's; the host walk drops it.

**Guest readings (emulator, single per release).** On NT 4.0 the walk matched the system's routine on every vector the system answered: 110 of 129 identical, the other 19 being 18 vectors the system faulted on (listed above; the walk returns the results described there) and the user-hive vector. On NT 3.51 the system's routine stops the machine (STOP 0x50) on the first expandable string, so `WKQRS.SYS` skips the 18 faulting vectors; the 111 remaining match after the release rule above. Job ids and logs: section 6.

**Test.** `src/qa/ntreg_test.c` runs the same battery over an in-memory registry and compares each vector's lines with the evidence files; the faulting and user-hive vectors are skipped by name, each with its reason. It passes under gcc and clang with `-Wall -Wextra -Werror` (`make check` runs it).

The walk retries a growing value up to three times after the first data query. It refuses an environment entry that reaches the shared length scan's 32768-WCHAR limit. Host checks inject value growth and exercise both sides of the entry limit. The default fixture run requires both evidence files.

## 3. The SpecifyCache pair

`host/hwdm.c` and `host/hpure.h`, with the pure parts tested in `src/qa/hpure_test.c`.

- **Placement.** A search, not one try: candidates from the system's `MmAllocateContiguousMemory(bytes, highest)` are held while a block fitting lowest address and boundary is looked for (at most 16 tries and 16 MiB), then every rejected one is given back. `highest` is clamped to 4 GB less one.
- **Cache types.** `MmCached` and `MmHardwareCoherentCached` are the cached block. `MmNonCached` and `MmNonCachedUnordered` retag the page table entries of that block's own mapping to uncached on a verified uniprocessor, non-PAE x86 host, after checking the self-map, every entry and the active directory for a second mapping, with the block rounded up to whole pages; no I/O mapping of cached RAM is made. `MmWriteCombined` and `MmUSWCCached` are refused (NULL): they need the PAT programmed and an alias proof.
- **Free.** A 64-entry table keyed by base holds size, cache type and physical start; the free needs the same cache type, restores the entries to cached, flushes, then calls the system's free. An unknown or mismatched free is logged and does nothing.

The placement budget is shared by all retries, including when earlier candidates are held after a failed retag. A native request larger than 16 MiB still gets one attempt. The active-directory alias scan and leaf validation precede the interrupt-masked updates. Each update masks interrupts for at most 64 pages and one cache flush, with the block private throughout the transition on the supported UP host. Host checks exercise the shared attempt budget and the update batch size. Cache and TLB transitions require guest readings.

**Readings (emulator, single; `-cpu pentium`, uniprocessor).** NT 3.51: `WKQCP.SYS` 21 checks, 0 failures: cached blocks pass; `MmNonCached` and `MmNonCachedUnordered` blocks (a sub-page request rounded to a page) read back with PCD and PWT set, the same pages read back cached after the free, and write-combined requests are refused. NT 4.0: every `MmNonCached` block refused, because the system maps low contiguous memory with a 4 MB page (KSEG0, "large page alias" in the host log) and eight tries land in it too. The cached pair stays partial on NT 4.0 for those types until a page-splitting mapping is written. NT 3.1 and 3.5 were not read.

**Readings at head 6f769e4a (retag batching of 64 pages, one shared 16 MiB search budget, an empty value's data in the zero-filled tail; emulator, single).** Package: `WDMHOST.SYS` `6049cad21dd0e10311008e831c0afb99d1e4e41fec7e8de902156cd30141f37c`, `HOSTCTL.EXE` `25cd2498fa34d0e1934202d9b3ad511173097490a028e5b9ed71a9ed96168e28`, `WKQRV.SYS` `fdaf8b933204c27447d695cc7e64de89cedf4e55b60a0d13af78597034638a53`, `WKQRS.SYS` `fb22c4b671f465558e1102738ab7e5bace5a2916a680c4bc3c6ec2e95a8d13a3`, `WKQCP.SYS` `a01da132fe01e73309e9ec361c11efdb520bd3e54b0c0fdbde8b630737c89c77`. NT 4.0: `WKQRV.SYS` 129 vectors completed in both phases, 200 differences (the same count as before the change; the differences are the system's faults listed above); `WKQCP.SYS` 21 checks, 6 failures, the six `MmNonCached` and `MmNonCachedUnordered` refusals of the large page alias (question 621). NT 3.51: `WKQRS.SYS` (the safe variant; the full `WKQRV.SYS` stops native NT 3.51 with STOP 0x50 as above) 129 vectors, 111 completed, 172 differences, the same numbers as before the change; `WKQCP.SYS` 21 checks, 0 failures. Default load on the changed host (`USBSTOR.SYS` `b92a6a1582287867d4950495c0a746f0f5d8831bc311061423f8645073e42d8c` from Windows Me with `STORBULK.INF` `c30813d34c17b21f6ab8945c3b3f8766dcdf93c081a95a2048df9ffa2cee88c2` beside `rdcuehci.sys` on QEMU `usb-storage` behind UHCI): started with status 0 on NT 4.0 and NT 3.51. The behaviour of Windows 2000 and XP is unread.

## 4. What stays partial, for the maintainers

| Name | Release | Missing |
|---|---|---|
| `RtlQueryRegistryValues` | NT 3.1 to 4.0, callback registered | the system's own behaviour for `REG_EXPAND_SZ` and string defaults with no data (it faults); question 620 |
| `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | NT 4.0 | `MmNonCached`, `MmNonCachedUnordered`: low blocks are large-page mapped; question 621 |
| the same pair | all four | `MmWriteCombined`, `MmUSWCCached` (PAT programming and alias proof); multiprocessor and PAE hosts (shootdown, a PAE walk); question 622 |

## 5. Questions

- **620: REG_EXPAND_SZ while a callback is registered. Answered (a), as written.** The system's routine faults here, so there is nothing to match. The walk expands `%NAME%` against the environment the caller gives and leaves the string as stored, typed `REG_SZ`, where it gives none. The maintainers asked for the widest support and left the call to main, which first asked whether, with no environment given, expanding against the system environment (`HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment`) matches Windows 2000 and XP. A read-only Codex answer from memory, not from a source, said that on 2000 and XP the call leaves `%NAME%` as written when no environment is given, and that substituting the system environment would add substitutions the system does not make; it could not say how NT 3.51 and 4.0 differ. That is a recollection with no reading behind it, so the fall-back (a) stands and no system-environment expansion is added. The behaviour of Windows 2000 and XP in this case has not been read on a guest and is unread.
- **621: NT 4.0 uncached contiguous blocks. Answered (b): split the 4 MB large page so `MmNonCached` works; follow-up record to come.** Until it lands, `MmNonCached` stays refused on NT 4.0 as listed in section 4.
- **622: WC, USWC, MP, PAE. Answered (b): PAT programming for `MmWriteCombined` and `MmUSWCCached`, multiprocessor shootdown and PAE walks; follow-up records to come.** Until they land, those cases stay refused as listed in section 4.

## 6. Readings and checks

Guest jobs (queue ids; Windows NT 4.0 and 3.51 bases, QEMU TCG, `-cpu pentium`, the PCI test device as the hosted drivers' device; each `WDMHOST.SYS` image with the SHA-256 it ran under):

- The battery, system against walk: `wwntreg-nt40-qrv-r3` and `-r4` (earlier images), `wwntreg-nt40-qrv-r9` and `wwntreg-nt351-qrs-r9` (final walk, `WDMHOST.SYS` `054b89d7a1fb71fe7874f5fd2db01bb994431d82d48b97baf18a5e08f9e715c1`; `WKQRV.SYS` `8341e6f07b3ae73f30cf8f580509068d1757555281a14b41189e061b2e39dc99`, `WKQRS.SYS` `8ed05cd62bcb6efd585a32fc327265b476aafe503facbbc79d9598d0076345c4`). NT 4.0: 110 of 129 identical, 19 differ (18 faulting, 1 user hive). NT 3.51: 110 of the 111 run identical, 1 differs (the user hive).
- The pair: `wwntreg-nt351-qcp-r8` (same host image, `WKQCP.SYS` `a01da132fe01e73309e9ec361c11efdb520bd3e54b0c0fdbde8b630737c89c77`): 21 checks, 0 failures. `wwntreg-nt40-qcp-r8`: 21 checks, 6 failures, the `MmNonCached` and `MmNonCachedUnordered` blocks refused as section 3 says (that probe's exit 1 is that reading, not a fault of the image).
- Earlier jobs found what the changes above answer: `wwntreg-nt351-qrv-r3` (NT 3.51 stopped on the first expandable value), `wwntreg-nt40-qrv-r2` (the Cm names imported decorated and unresolved), `wwntreg-nt351-qrs-r6` (an empty stored value refused by a length check, fixed in the next image).

The system's lines are `docs/testing/evidence/qrv-nt40-native.txt` and `qrv-nt351-native.txt`. Host checks: `make check` (including `ntreg_test`, 30 checks against both releases' lines) under gcc; `ntreg_test` also under clang with `-Wall -Wextra -Werror`; `hpure_test` (1196 checks) under gcc (clang stops on two unused tables of `hpure_test.c` that this record did not touch). The rdc-usb-windows drivers were not loaded: they call the system's routine directly and do not pass through the host; the host itself loaded and ran the hosted probes on both releases after the change.
