# 0070 - Full NDIS.VXD table lookup on Windows 98 and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its questions are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"); the blanket decision covers the record once an independent review agrees. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** 6.12 and 6.12-R (question 578, maintainers: "#23 keep, release-2 task to do the full NDIS.VXD table lookup").

## 1. What this record is

Record 0044, section 3.3, adds the 5.1 names to `ndis.sys` on Windows 98 Second Edition and Me by a static VxD (`WKN51.VXD`). To keep a name the system already has from being shadowed, it finds absence by detector images: a small PE image per name that imports it from `ndis.sys`, loaded and freed before the table is registered (record 0039, section 3.6). That answers one name at a time and only for the names a detector exists for. The system's `NDIS.VXD` is a VxD in LE format with no export directory: it registers its table by `_PELDR_AddExportTable`, and the loader answers no module handle for `ndis.sys` (record 0039, section 2; record 0044, section 3.3), so the table cannot be listed by a handle. The offline reader `src/qa/vxd_export_tables.py` does list it: it finds every call of the service whose nine arguments are pushed as immediates and takes the names from the file's own fixups.

This record chooses how the layer reads the whole table at run time, so that it knows every name and ordinal `NDIS.VXD` registers, the 5.1 names it lacks included, and how that reading is validated.

## 2. What it rests on

- Record 0039, sections 2, 3.5 and 3.6 (no module handle for `ndis.sys`; table registered last wins; absence found by detector images) and record 0044, sections 3.3 to 3.3.2 (the late static loader at order `54002001h`, the gate detector `NdisMRegisterDevice`, the Me build chosen by `NdisQueryBufferSafe`).
- `src/qa/vxd_export_tables.py`: the service call is `int 20h` followed by the dword `0027000Ch`; its nine arguments are the table's handle, the module's name, the counts of functions and of names, the ordinal base, and the name, ordinal and address arrays and a list.
- Not read for this record: a Windows 98 or Me guest. Section 5 names the readings.

## 3. The design

### 3.1 The options

- **(a) Scan the loaded `NDIS.VXD` in memory.** A static VxD stays resident, its fixups applied. The layer finds the image, scans its code objects for the service call, decodes each call's pushed arguments with the same rules as the offline reader, and builds a full table of (name, ordinal) from the registrations under the module name `ndis.sys`, with no file access and no dependence on when `NDIS.VXD` initialises.
- **(b) Read `NDIS.VXD` from its file** (the system folder, or inside `VMM32.VXD`, a W3 container) after the file system is up, with the offline rules and the file's fixups. Exact for the file, but later than the order at which the layer registers its table and dependent on a file the running image may not equal.
- **(c) Keep detector images and add a built-in catalog of the three systems' tables** (from the offline reader) selected by the system's identity. Rejected by `AGENTS.md`, "Detect, do not assume", and by record 0039, section 3.6, "Not taken": a system file updated since the catalog was read would have a name of its replaced.

**Recommended (question 629): (a)**, with the detector images kept as the cross-check and the fallback of section 3.3.

### 3.2 The reading

1. The VxD finds the image of `NDIS.VXD` by its device descriptor block (`Get_DDB` for device id 0028h) and from it the extent of the image's objects. The extent is the one the image's own LE header gives for its objects (the header is found in memory from the descriptor block), checked before any byte is read, and a pointer that falls outside the objects stops the scan with the whole reading refused.
2. It scans the code objects for the six bytes `CD 20 0C 00 27 00`. For each hit it decodes the `push` immediates that precede the call within a bounded window (nine arguments) and accepts the call only if all nine are immediates and every pointer lies inside the image's objects. A `push` is read in its `68h` (32-bit immediate) and `6Ah` (8-bit immediate, sign-extended) forms within the 64 bytes before the call, and the nine pushes are taken in reverse order of their execution; a hit with fewer than nine such pushes, or whose arguments include anything else, is not guessed at: it refuses the whole reading, because a table the scan could not read would leave a system name looking absent and the layer would add it over the system's.
3. For each accepted call whose module name is `ndis.sys` (compared without case) it reads the name, ordinal and address arrays and keeps (name, ordinal, address). A name given twice, an ordinal outside `base` to `base + functions - 1`, a name count above the function count, or a name or address outside the image refuses that call's table and the whole reading.
4. The result is the system's full set of names under `ndis.sys`, in ascending name order, with each ordinal, and the highest ordinal of any of them.

The reading is made once at the layer's start, before record 0044's section 3.3 registers anything, and is held in the VxD's locked data. It touches no file and writes nothing.

### 3.3 What it replaces, and what it keeps

- **Names the layer adds** are the names of record 0044, section 3.2, that the full set lacks. This is exact for the names with no detector image too.
- **Ordinals.** The layer's table is registered as record 0044, section 3.3, has it (names ascending, list NULL) with one amendment to its ordinals, which the full set makes possible: the ordinal base is one above the highest ordinal of the system's table, named or not (base plus the function count). With multiple tables, the layer uses the largest such value. If that value would overflow, the scan refuses the whole reading. This keeps system imports by ordinal in the system's tables. The table registered last wins by name, and the system's table stays registered under its own ordinals.
- **Detector images stay as the cross-check.** When a detector exists for a name, the layer still loads it, and the scan and the detector must agree. A disagreement (the scan says present and the detector says absent, or the reverse) is logged by name, the name is treated as present (never shadowed), and the layer carries on. When the whole reading is refused (section 3.2, items 1 to 3) the layer behaves exactly as record 0044 does today, by detectors alone, and logs that the full lookup was not available. The lookup never stops the system's start (record 0044, section 3.3).
- **Missing exports.** A name that record 0044 requires of `ndis.sys` and that the full set lacks is a missing export: the layer adds it, which is its purpose. A name that the full set has and the layer's library also exports is left to the system. A name the system registers that is not in the layer's list is of no concern to the layer and is only counted, in the one log line the layer writes with the system's count of names, its own count and the highest ordinal.

### 3.4 Validation

- The offline reader's output for the files of Windows 98 first and second edition and Me is the oracle. A host test (`src/qa`) runs the layer's decoder over those files' images laid out as the loader lays them (a fixture built from the file's objects and fixups), over made-up images and over damaged ones (a pointer outside, a duplicate name, an ordinal out of range, a call with a non-immediate argument, a truncated array), and requires the same names and ordinals as the reader, or a refusal for the damaged ones. Altered copies of each rule are caught (the existing pattern, `docs/testing/ndis-host.md`).
- Where the decoder and the reader differ in language, a test feeds both the same bytes.
- Guest: on 98 first edition, 98 second edition and Me, the layer logs the full set's count and a hash of its (name, ordinal) pairs; the count and hash are compared with the offline reader's for the same `NDIS.VXD` (by its SHA-256). Every name a detector exists for agrees. The readings are task 6.12-R.

## 4. What changes, what stays

Changes: `WKN51.VXD` gains the reading; `src/qa` gains the decoder's host test. Stays: the 5.0 registration of the system, the layer's library and names, record 0044's gate and its supplement for First Edition, the 2000 loader stub, and the rule that nothing already present is shadowed.

## 5. How it will be tested

- Host: section 3.4, and the existing host suites (`make check`) unchanged.
- Guest, Windows 98 first edition, Second Edition and Me on QEMU: the log lines of section 3.4, the layer's imports still binding, a 5.1 miniport (the project's own test miniport) loading and passing traffic as before. The first guest reading is a probe: it logs where the descriptor block places the image, its objects, and the count of hits and of accepted calls, with no registration changed, and decides whether option (a) stands. If the image cannot be bounded, option (b) at a later order is the fallback and this record is amended before code.

## 6. Questions

629. **How the full table is read** (task 6.12; section 3.1). (a) By a scan of the loaded `NDIS.VXD`; (b) by reading its file; (c) by a built-in catalog. **Recommended: (a)**: no file access at the layer's early order, the running image's own bytes (record 0039, section 3.6), and the offline reader already decodes the same calls. **Decided** by the maintainers: (a) (maintainers: "Confirm all (Recommended)"), first taken under their standing instruction.
630. **When the scan and a detector disagree** (section 3.3). (a) The name is treated as present and logged; (b) the detector wins; (c) the scan wins. **Recommended: (a)**: a disagreement means one of the two readings is wrong, and the only safe error is never to shadow a system name. **Decided** by the maintainers: (a) (maintainers: "Confirm all (Recommended)"), first taken under their standing instruction.

## 7. Open points

How the descriptor block and the loader's bounds describe the image of a static VxD on these three systems is not read: it is the first guest reading of section 5, and a refused probe amends this record. Windows 98 first edition's `NDIS.VXD` is read only for its table; whether the layer is served there is record 0044, section 3.3.2.

The probe is built into `WKN51.VXD`, and its guest result decides between the loaded-image scan, the service hook and the file reading.

### Boot probe gate diagnostic

The first Second Edition and Me emulator boots produced no probe output.
A separate non-executable LE object prevented VMM from reaching control
dispatch. The probe state belongs in the single resident code object,
whose flags are checked after linking.

The probe reports the registry results at both Sys_Critical_Init and
Device_Init. Only a successful DWORD 1 read at Sys_Critical_Init installs
the live hook. Device_Init stops the hook if installed and runs the scan
if the read at that phase succeeds with DWORD 1. The supplement's
registration remains independent of the probe.

The host fake exercises open, query and close failures and a successful
Device_Init read after each early failure. The next guest reading checks
control dispatch, the two gate lines and any live hook observations.

## 8. The first guest reading (task 6.12-R)

The probe of section 5 was read on Windows 98 Second Edition and Me (`docs/testing/ndis-host.md`, section 25). Result: option (a) does not stand. The present pages around the descriptor block of `NDIS.VXD` (c0001000 to c007cfff on 98 SE) hold no call of the registration service for the `ndis.sys` table; the table is registered during Device_Init by code outside them, in memory the system later reuses, and the standalone `NDIS.VXD` of the 98 SE CD has no immediate-push call the offline reader can read. What worked is a different way, not among section 3.1's options: hook the registration service itself (`Hook_Device_Service` on `_PELDR_AddExportTable`, VXDLDR 27h, service 0Ch) at the layer's `Sys_Critical_Init`, which comes before any `Device_Init`, and read each call's nine arguments as they are made. On both systems the hook saw the `NDIS.SYS` table whole (98 SE: 277 names, highest ordinal 115h; Me: 272 names, highest ordinal 110h) before the layer's own registration at order 54002001h. Proposed amendment, not yet taken as a decision (the maintainers or a delegated pick by the usual rule): option (d) hook the service, with the detector images kept as the cross-check (section 3.3 unchanged otherwise); the decoder of `src/ndis/ndisexp.c` stays for the offline oracle and tests. The code of the probe is the first step toward it; applying the table (`FullLookupApply`, section 3.3) is the next step.

## 9. Decision on the section 8 amendment

640. **Option (d): hook the registration service** (section 8) in place of the scan of option (a). (a) Keep the scan; (b) hook `_PELDR_AddExportTable` and apply the table it saw, the detector images kept as the cross-check; (c) neither. **Recommended: (b)**: the scan provably finds no `NDIS.SYS` registration on 98 SE or Me, the hook sees it whole on both. **Decided** under the maintainers' standing instruction (delegated, the recommended option; not a pick of the maintainers). The apply step (`FullLookupApply`) is bound by three rules: it is off by default behind a setting until 98 SE and Me guest readings pass; it never shadows a name the system itself supplies (section 3.3's rule); a disagreement between the hook's table and the detectors is logged. The code of the apply step is not written here.
