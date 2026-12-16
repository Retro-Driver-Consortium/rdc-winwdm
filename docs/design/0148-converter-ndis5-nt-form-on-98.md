# 0148 - NT-form NDIS 5 miniports on Windows 98 SE and Me through the INF Converter and Have Disk

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. An independent review has not yet agreed it. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.37 and 6.37-R; questions 1042 to 1045.

## 1. What the maintainers decided

The maintainers put this path in v1.3 (maintainers: "Still do option 2"): an end user installs an NDIS 5.0 miniport built for Windows NT, which on Windows 98 Second Edition and Me needs the NT-form buffer translation of the routed stub `WKN51R.SYS` (record [0129](0129-wkn51r-mdl-buffers.md)), with three steps: the kit's Setup with the NDIS layer, the RDC INF Converter, and Add New Hardware, Have Disk. No Python, no host build, no file copied by hand. The first drivers are Realtek's Rtenic 5.780 and 5.836 for the RTL8111E/F family.

## 2. What exists

- **The routed path.** `WKN51.VXD` loads the per-instance stub named in the Net key's `NTMPDriver` and `DeviceVxDs`. `WKN51R.SYS` reads `WkNdis51Image` and `WkNdis51Companion` from that key, opens the companion `<vendor>.SYS.W51.SYS` through the system's PE loader, takes the vendor image from the companion's `WkN51ImageStart` to `WkN51ImageEnd` extent, and binds it (`src/ndis/wkn51.c`, record [0044](0044-ndis-51-beside-ndis-50.md) section 3.2.1 and record 0129).
- **The companion builder.** Only `src/installer/wkn51probe.py` writes the NDIS 5 companion, on a build machine. Its import rows are the vendor image's imports less the names `WKN51R.SYS` serves itself: the untagged `E("...")` entries of `wkn51.c`, the `/* me */` entries unless the companion is for Me, the `K("...")` kernel names for `ntoskrnl.exe`, and, for an image with the NT-form signature of record 0129 section 2 (`ndis.sys!NdisAllocateBuffer` and `ntoskrnl.exe!IoFreeMdl` imported, `ndis.sys!NdisFreeBuffer` not), the `M("...")` translation names for `ndis.sys`. Three kernel rows `WKN51R.SYS` always uses are added. Delay imports and NDIS ordinal imports are refused.
- **The manual adoption.** `HOSTCTL ndis51 adopt NNNN` checks that the companion and a hand-made `SYSTEM\WK51NNNN.SYS` copy of the template exist and writes the binding (`docs/using/ndis.md`, "NDIS 5.1 drivers on Windows 98 Second Edition and Me").
- **Route B's automatic adoption** (records [0119](0119-ndis6-route-b-98-family.md) and [0135](0135-route-b-automatic-adoption.md)). For an NDIS 6 image the converter writes `HKR,Ndi,NdiInstaller,,"WKN6ADPT.DLL,WkN6AdoptNdi"` and `HKR,Ndi,WkN6Adopt,,"<SHA-256>"`. At the native install NetDi calls the kit's callback; its Win32 half `WKN6A32.DLL` runs the journalled transaction `HOSTCTL` shares (`src/qa/hostctl_ndis6_net.h`): it hashes the installed vendor file, generates the NDIS 6 companion in C (`HcNdis6Companion`, `src/qa/hostctl_ndis6_probe.h`, held byte-identical to `wkn51probe.py --ndis6`), copies the template `SYSTEM\WKN51\WKN6R.SYS` to `SYSTEM\WK6RNNNN.SYS`, records both files' hashes in a cleanup record and binds the Net key. Device Manager removal, `HOSTCTL ndis6 release` and the restart after a removal clean the files the record owns.
- **The converter** writes the route B hook only for NDIS 6 images and only on the loader section it adds to an NT install section (rule W9). A vendor 9x install section kept as written (Rtenic's `[RTL8168E.ndi]`, whose `DeviceVxDs` names `Rtenic.sys`) gets no hook, and the NT-form image loads natively, where it fails (record 0129 section 1).

## 3. The design

### 3.1 Where the companion is generated: at adoption, on the 98 machine

**Proposed:** by the adoption transaction, in `WKN6A32.DLL` at the native install (and in `HOSTCTL` for the manual commands), not by the converter.

- The companion carries the exact bytes of the vendor file Windows copied into `SYSTEM`. At conversion time that copy does not exist yet; the adoption hashes the installed file and checks it against the SHA-256 the converted INF carries, then builds the companion from those held bytes.
- One transaction owns both generated files. Their hashes go into the cleanup record before they are placed, so removal deletes only what this kit placed and still matches. A companion in the converted package would be copied by the setup engine like any vendor file, with no ownership record, and stay behind at removal.
- Me's companion keeps the Me-only native providers (`--me`); the transaction knows the system it runs on.
- The companion's DOS name, which `WkNdis51Companion` must hold, is known only after it is placed.
- Route B already works this way; its journal, sharing, pending-removal and Setup checks are reused, not duplicated.

The converter's part is to detect the case and write the hook (section 3.4).

### 3.2 The C companion builder

`HcNdis5Companion(driver, length, leaf, me, &size, &why)` in `src/qa/hostctl_ndis5_probe.h` ports `wkn51probe.py`'s `required_imports` and `NDIS5_SHARED_PROVIDERS`, and writes with route B's writer (`hcN6Write`), which already reproduces `companion()` byte for byte. Its tables (the untagged, Me and kernel names and the translation names) are C arrays; a host test holds each to the names `wkn51probe.py` reads from `src/ndis/wkn51.c`, so a change of `wkn51.c` that the C tables miss fails `make check`. The PE import walk is shared with the NDIS 6 builder, its NDIS 6 filter unchanged.

The builder refuses, as the Python does: delay imports, an `ndis.sys` import by ordinal, an image over 16 MiB, malformed import tables, too many rows.

### 3.3 The adoption: an NDIS 5 scheme beside the NDIS 6 one

The transaction of record 0135 becomes one of two schemes, chosen by the caller:

| | NDIS 6 (unchanged) | NDIS 5 (new) |
|---|---|---|
| Package value | `Ndi\WkN6Adopt` | `Ndi\WkN51Adopt` |
| Image class required | `WK6_IMPORT_NDIS6` | `WK6_IMPORT_LEGACY` (registers through `NdisMRegisterMiniport`) |
| Companion | `HcNdis6Companion` | `HcNdis5Companion`, Me form on Me |
| Template | `SYSTEM\WKN51\WKN6R.SYS` | `SYSTEM\WKN51\WKN51R.SYS` |
| Private stub | `WK6RNNNN.SYS` | `WK51NNNN.SYS` |
| Image, companion alias | `WkNdis6Image`, `WkNdis6Companion` | `WkNdis51Image`, `WkNdis51Companion` (what `WKN51R.SYS` reads) |
| Saved binding | `WkNdis6OriginalDriver`, `WkNdis6OriginalVxDs` | `WkNdis51OriginalDriver`, `WkNdis51OriginalVxDs` (as `ndis51 adopt`) |
| Cleanup record, intent | `WkNdis6Cleanup`, `WkNdis6Intent` | `WkNdis51Cleanup`, `WkNdis51Intent` |
| Pending removal | `Software\WINWDM\Ndis6Pending` | `Software\WINWDM\Ndis51Pending` |
| Enum identity | `Ndi\WkN6BoundEnum` | `Ndi\WkN51BoundEnum` |
| `RunServicesOnce` value | `WkN6RemoveNNNN` | `WkN51RemoveNNNN` (both run `HOSTCTL ndis6 settle-removed NNNN`) |
| Conflicting values refused | the `WkNdis51*` values | the `WkNdis6*` values |

`NetCfgInstanceId` is common to both. Each scheme keeps its own Enum identity so that one scheme's owner scan, reading another instance, never takes the other scheme's adoption for a half-made one of its own. The companion's name `<vendor>.SYS.W51.SYS` is the same in both schemes. Every other step, check and order of record 0135 is the scheme's own copy of the NDIS 6 one: the held read and hash of the installed file, the template check, the intent flushed before the first write, staging and no-replace placement, the cleanup mask, sharing of a companion between instances only when every owner agrees, the identical-repeat check, rollback, recovery on the next call, release, Device Manager removal through the pending record and `RunServicesOnce`, and cancellation of a capture whose removal failed. The NDIS 6 scheme's bytes, values and order are unchanged.

Across schemes:

- The owner scan of a shared companion reads every other Net instance under both schemes, so neither scheme deletes or reuses a companion the other references.
- The callback's removal capture, its cancellation and its native-undo check find the scheme from the instance: the NDIS 5 scheme where `WkNdis51Cleanup` or `WkNdis51Intent` is present, else the NDIS 6 one. An instance with both schemes' records is refused.
- `HOSTCTL ndis6 settle-removed NNNN` settles both pending keys; `HOSTCTL ndis6 release NNNN` releases an instance of either scheme.
- `HOSTCTL ndis51 adopt` and `release` (the manual path) refuse an instance that has `WkNdis51Cleanup` or `WkNdis51Intent`, so the hand path never half-undoes a managed adoption.

The level a routed NDIS 5 miniport is told is the one Setup chose (record 0043; `Ndis51ReportVersion`), as for a manual adoption.

### 3.4 The converter

Rule W25 (98 SE and Me, x86, `Class=Net`). For each install section the conversion writes for these systems, the effective binding image is found:

- on W9's loader section (an NT install section converted), the `.Services` sibling's image, as for the NDIS 6 hook;
- on a vendor 9x install section kept as written, the one leaf the section's `AddReg` closure (its own lines, `Needs` within the INF) writes to `HKR,,DeviceVxDs` (and to `HKR,,NTMPDriver` when the section writes that value too; Rtenic's does not) with `HKR,,DevLoader` `*ndis`.

The image is the file the section's copy closure copies to that leaf in directory 11. It qualifies when `Wk6ClassifyRawImports` classes it `WK6_IMPORT_LEGACY` and it has the NT-form signature of record 0129 section 2: then the conversion adds, to that install section's `AddReg` line, a section of its own (named under W19, joined under W20) writing

```
HKR,Ndi,NdiInstaller,,"WKN6ADPT.DLL,WkN6AdoptNdi"
HKR,Ndi,WkN51Adopt,,"<SHA-256 of the image, 64 lower-case hex digits>"
```

and the report gives each change as a W25 line (draft wording). An NDIS 5 image without the signature (the binary-compatible form, which loads natively) and every NDIS 6 image are converted as before; every INF outside the new case is written byte for byte as before. An image with one of the forms record 0129's table calls ambiguous (`NdisAllocateBuffer` with neither free or with both, or `NdisCopyBuffer` with no native free) is also converted as before, the report carrying a W25 warning that its buffer form cannot be told from its imports: `WKN51R.SYS` refuses such an image before entry, so routing it would fail for certain, while the native load works for a binary-compatible image. A section whose binding is not one leaf (two leaves, a list in `DeviceVxDs`, no `DeviceVxDs` (`NTMPDriver` alone), a non-string or deleted value, no `DevLoader` or one other than `*ndis`) is left as written. The kept section's `AddReg` line is written again from its fields with the added name last, so a comment on that line is not kept; the report shows the line before and after.

Refused, with nothing written, each with a report line naming the section (draft wording):

- an `ndis.sys` import by ordinal or a delay import;
- an image over 16 MiB;
- no single image once the leaf is known: two copies, a copy outside directory 11, `RenFiles` or `DelFiles` in the closure, or a section the INF does not have;
- an existing `Ndi` `NdiInstaller`, `WkN6Adopt` or `WkN51Adopt` write, or a `DelReg` of them, in the closure;
- a leaf the loader cannot take (not 8.3 after W23, a reserved route B name).

### 3.5 Setup and the uninstallers

No generated file is Setup's: the cleanup record owns `WK51NNNN.SYS` and the companion, and the adapter's removal or `HOSTCTL ndis6 release` deletes them. Setup's NDIS removal check (`CheckNdis9xRemoval`) refuses while an adapter holds either scheme's records: it adds `WkNdis51Companion`, `WkNdis51Cleanup`, `WkNdis51Intent`, `WkNdis51OriginalDriver` and `WkNdis51OriginalVxDs` to the markers it already reads (`WkNdis51Image` is there), a binding naming `WK51NNNN.SYS` or `WKN51R.SYS`, and a non-empty `Software\WINWDM\Ndis51Pending`. Its message stays as it is (draft wording).

### 3.5a Amendment: the placeholder binding (record 0161, section 8; agreed by independent review)

Record 0161 section 8 found that a W25 package as written above lets Device Manager start the vendor image through the system's NDIS, un-routed, in the boot it is installed in. It changes this record's contract as follows; where the two differ, 0161 section 8 governs.

- **Converter (section 3.4).** The added section also writes `HKR,,DeviceVxDs,,RDCN51P.SYS` (and `NTMPDriver` with the same leaf when the closure writes `NTMPDriver`) and `HKR,Ndi,WkN51Vendor,,"<vendor 8.3 leaf>"`, and comes last on the `AddReg` line, so the binding is the placeholder; the generated W9 section writes the same. Added to section 3.4's refusals: an existing `Ndi` `WkN51Vendor` write, or a `DelReg` of it, in the closure; a `DeviceVxDs` or `NTMPDriver` write in a `Needs` or `Include` section of the closure; a `DelReg` of `DeviceVxDs` or `NTMPDriver`; a copy or rename to `RDCN51P.SYS`.
- **Adoption (section 3.3).** The scheme's table gains: package values `Ndi\WkN51Adopt` and `Ndi\WkN51Vendor`; binding before adoption `RDCN51P.SYS`; saved binding the placeholder pair. Release, rollback, recovery and the pending removal restore the placeholder. A binding lost to a reinstall the hook did not see is re-adopted from the scheme's records or refused; `CONFIGFLAG_REINSTALL` and `CONFIGFLAG_FAILEDINSTALL` are cleared when the private stub is published. Bindings written by earlier converters are moved to the placeholder at install by the hook, and otherwise migrated in a fixed order, verified, and never written back; the manual `ndis51 adopt` and `release` follow the same rule for images of the W25 kind (0161 section 8.2 items 3 and 4).
- **Setup (section 3.5).** `RDCN51P.SYS` is Setup's file: placed in `SYSTEM` with the NDIS layer, restored by repair, deleted by NDIS removal. Repair also restores a missing `SYSTEM\WKN51\WKN51R.SYS`. The removal check also refuses while a binding names `RDCN51P.SYS`, and while an instance has `Ndi\WkN51Adopt` and a binding naming a plain leaf (a waiting instance of an earlier converter). Since release now leaves the placeholder, which still blocks NDIS removal, the check's message (draft wording) tells the user to remove the adapter in Device Manager first.
- **Tests (section 4).** As 0161 section 8.4.

### 3.6 What stays

The NDIS 6 route B transaction, values and files; the manual `ndis51 adopt` path and its documentation; `wkn51probe.py`, kept for the build-machine path and as the reference the C builder is tested against; `WKN51R.SYS`, `WKN51.VXD` and the callback DLLs' interfaces; every conversion outside rule W25.

## 4. How it is tested

Host (`make check`):

1. Byte identity: `hostctl_test --ndis5-probe [--me]` against `wkn51probe.py [--me]` on synthetic PE fixtures (all three table kinds hit and missed, the NT-form signature present, absent and partial, Me-only names, mixed-case module names, a module that prefixes another, a non-NDIS ordinal, the 16 MiB boundary) and on any vendor files named on the command line, which are never committed; the refusals in both tools; the tables against `wkn51.c`.
2. The transaction under the NDIS 5 scheme with the route B test doubles: adoption values, files and order; repeat; second-instance sharing; release; recovery at every interrupted write; the cross-scheme refusals; the NDIS 6 tests unchanged.
3. The converter: a synthetic Net INF with a kept 9x section and an NT section, with NT-form, native-form, ambiguous, ordinal and oversized images; the hook's lines and their place on the `AddReg` line; the INF converter host matrix byte-identical outside the new case.

Guest (task 6.37-R, emulator): Windows 98 SE on QEMU's rtl8168 model with the unmodified Rtenic 5.836 (and 5.780) package: kit Setup with the NDIS layer, the converter in the guest, Add New Hardware with Have Disk, restart; the adapter bound through `WK51NNNN.SYS`, a DHCP lease and a ping. Then the same on Me.

## 5. Questions

- **1042.** Where the companion is generated. (a) at adoption, by the transaction on the 98 machine; (b) by the converter, shipped in the converted package. **Recommended: (a)**, section 3.1. Delegated: taken under the maintainers' standing instruction.
- **1043.** Which NDIS 5 images the converter routes. (a) only the NT-form signature of record 0129; (b) every NDIS 5 image on these systems. **Recommended: (a)**: the native-form images load through the system's NDIS as today, and their INFs stay byte-identical. Delegated: taken.
- **1044.** The value names of the managed NDIS 5 adoption. (a) the manual path's `WkNdis51*` names plus `WkNdis51Cleanup`, `WkNdis51Intent` and `Ndis51Pending`; (b) route B's `WkNdis6*` names with only the two `WKN51R.SYS` reads added. **Recommended: (a)**: `WKN51R.SYS` and the existing Setup and manual checks already read the `WkNdis51*` names; one instance never carries both schemes' names. Delegated: taken.
- **1045.** The user-visible wording of the W25 report line, the refusals and the steps in `docs/using/ndis.md`. Drafts until the maintainers approve them.
