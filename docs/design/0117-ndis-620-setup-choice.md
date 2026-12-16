# 0117 - NDIS 6.20 as a choice of Setup

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Question 900 is answered by the maintainers. Questions 901 to 908 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick. The blanket decision covers the record once an independent review agrees (`AGENTS.md`, "How work is done"). User-visible strings are drafts. It carries out record [0085](0085-ndis-620-miniports.md)'s Setup box (questions 730 and 735) for route A (records 0085 and [0112](0112-pci-ndis6-miniports-route-a.md)), and records the XP SP3 x86 Setup implementation of route C (record 0089, section 3a). The implementation choices in section 9 were taken on the recommended option while the maintainers were away. The clean-guest readings and release decision remain open (section 12). Server 2003 x86 and the rows taken by Windows version and bitness alone, any service pack, are the maintainers' request (section 9.5). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.25 and 6.25-R, numbered for this record; their lines are written into the release 2 roadmap once task 6.24, numbered for another branch, is there, since the list check fails a number missing from a phase.

## 1. What this record is

The maintainers asked for the NDIS 6 layer as a choice of Setup (maintainers: "have NDIS 6.0 added as an installer option"). The layer hosts NDIS 6.20 miniports, the drivers made for Windows 7, on the systems below it (record 0085), so the choice is named for the level the layer serves and reports, NDIS 6.20, in the form of the other NDIS choices: "NDIS 6.20 (Windows 7)" (main's naming). Record 0085 left the installer's part to main ("Setup's NDIS 6.20 box text", fragments of `fragments/ndis6/`); this record says where the choice appears, what Setup installs and records for it, what the driver is told, how a Windows 7 driver package is bound, how the choice sits beside the NDIS 5.0 and 5.1 levels and the WPA box, the unattended switch, maintenance, removal and roll-back, and what the user sees.

## 2. Where it appears

The route A installers and the WPA child offer the choice as shown below. The child uses the matching route B or C payload and checks the KMDF prerequisite before placement (section 9).

| System | Installer | Route | In this kit | The 6.20 choice |
|---|---|---|---|---|
| Windows 95 retail and OSR2 | DESKTOP | A, `WKNDIS6.SYS` over `WKNDIS.SYS` and `WKNDIS95.SYS` (USB adapters, and PCI bus masters through the scatter-gather DMA provider of record 0120) | yes | offered |
| Windows NT 3.1, 3.50, 3.51 | NT3 wizard | A, over `WKNDIS.SYS` and `WKNDIS3.SYS`/`WKNDIS31.SYS` | yes | offered |
| Windows NT 4.0 | DESKTOP and NT3 wizard | A | yes | offered |
| Windows 98 first edition | DESKTOP | B-FE (record 0089, section 4) | no | greyed, hidden |
| Windows 98 SE, Me | DESKTOP | B (still in development) | no | greyed, hidden |
| Windows 2000 x86, any service pack | `DESKTOP\WPA\SETUP.EXE`, also started by the parent for `/NDISLEVEL=6.20` | B, `WKN6.SYS` over native NDIS 5.0 | embedded in the packaged child | offered as its own optional component (section 9) |
| Windows XP x86 and Server 2003 x86, any service pack | `DESKTOP\WPA\SETUP.EXE`, run by DESKTOP Setup after the kit, which the parent Setup starts (record 0111, section 15; before, the parent started the child alone, record 0036, section 3.13) | C, the XP x86 `WKN6.SYS` over native NDIS 5.1 (Server 2003's reports 5.2) | embedded in the packaged child | selected in DESKTOP Setup, which leaves out its own KMDF (section 9.3) |
| XP x64 and Server 2003 x64, any service pack | WPA child, run by DESKTOP Setup after the kit (record 0111, section 15) | C, x64 carrier loader (record 0121) | embedded in the packaged child | selected in DESKTOP Setup, which also selects the own KMDF (section 13) |
| The Itanium editions of XP and Server 2003 | existing platform rules | no NDIS 6.20 Setup route | no matching payload | unavailable |
| Windows Vista | none | D | no | not offered |

The three greyed rows have no image of their route in the kit; the radio is greyed and hidden there, so no reason is shown, and `/NDISLEVEL=6.20` is refused as any unavailable level is. The state is the gate `NDIS620` of `levels.json` (code `X` in `gen_levels.py`), so a maintainer can grey route A again by setting it to greyed and running `gen_levels.py`. Question 901.

## 3. What Setup installs and records

On route A the choice needs the NDIS layer: the radio is enabled only while the NDIS layer is selected, as the other NDIS levels are. With 6.20 chosen and the NDIS layer installed, Setup places `WKNDIS6.SYS` where its loader looks for it, and nothing else:

- **NT 4.0 (DESKTOP) and NT 3.1 to 4.0 (NT3 wizard):** `System32\Drivers\WKNDIS6.SYS`, the one path `WDMHOST.SYS` loads it from (`src/host/hload.c`, `ndis6Lookup`).
- **Windows 95:** the kit's folder beside `WINWDM.386` and `WKNDIS.SYS`, where the VMM loader finds its libraries (`src/kernel/vxd_loader.c`, `libraryFolders`).

The layer is written whole at the staged name in the kit's `NDIS` folder, `WKNDIS6.NEW`, a fixed name of the kit's that no other kit file has, named by the record before it is made and made new by the call that opens it (`CreateFile` with `CREATE_NEW`, never a file already there); a file at that name that no record names is not the kit's, is neither overwritten nor deleted, and Setup refuses the choice with a message while it is there, so a file anyone left in that folder, under any name, is neither overwritten nor deleted; the copy is then moved, which never replaces a file. A `WKNDIS6.SYS` already in its place that is not the kit's is never replaced or removed, and Setup refuses the choice with a message (question 904), as it refuses a `WKNDIS.SYS` that is not the kit's (question 295). What the kit placed is recorded with the image's identity, its size and SHA-256, as the kit records the copies it owns elsewhere (WKWDFX's journal, record 0095; `HOSTCTL`'s identity record of the NDIS 5.1 stub it deletes): DESKTOP in the kit's uninstall key, `Ndis620` (REG_DWORD: 1 while a placement is pending, 2 once the layer is placed, 3 while it is being removed, 4 while the staged copy of a placement whose move was not made is being deleted), `Ndis620Id` (`SIZE:SHA256`), `Ndis620Stage` (the staged copy's path) and `Ndis620Away` (the private name a removal moves the layer to, written before the state that points to it, so that a run stopped between the two writes leaves the record as it was); the NT3 wizard in the file `NDIS\NDIS620.ID` (a header line, `pending`, `placed`, `removing` or `discarding`, the size, the SHA-256 and the staged copy's or private name's leaf), written whole as its next version, `NDIS\NDIS620.NEW` (a fixed name of the kit's, used for nothing else, made new through one handle, never a file already there), and moved over the old record, so that it is only ever the old record or the new one; a next version a stopped run left (nothing, or the start of a record the wizard writes, read field by field: the header line, a state, the size as the writer writes it (no leading zero), the SHA-256 and that state's scratch name) is deleted when the next run settles the record, before the record is read, and any other file there is left alone, no record being written while it is there; one that cannot be read proves nothing either way and stops the run, as an unreadable record does, and a run's clean-up that cannot delete one it left fails, keeping the kit for Uninstall. The order is the same in both installers: a record naming the staged name as a placement whose move was not made (DESKTOP `Ndis620` 4, the NT3 wizard `discarding`), written before the staged name is made, so that a run stopped once it is made finds it; the copy staged and checked against the payload's identity, which DESKTOP takes from the build (`build/WKNDIS6.ID`, the layer's size and SHA-256 written beside it and compiled in with `!define /file`) and the NT3 wizard from the bytes it writes, through the one handle, sharing nothing, that writes the copy, never from the copy on the disk, which another file could have replaced before it was read; its identity recorded as a pending placement; the move; the moved layer read back against the identity; the record marked placed. A `WKNDIS6.SYS` is the kit's only while it is the one the record names, of the bytes recorded. A run that finds a pending record first looks for the staged copy it names, only the staged name in the kit's `NDIS` folder (`WKNDIS6.NEW`, which no other kit file has and which holds no wildcard): if that copy is still there with the identity recorded, the move was not made, so the record is marked as such (DESKTOP `Ndis620` 4, the NT3 wizard `discarding`) and the copy deleted under it (one literal path), the record going only once the copy is gone, so that a copy that stays at its staged name, where it is checked and deleted and never moved, is found by the next run, and a record so marked never proves the layer's place: whatever is in the layer's place is left alone, even a file of the same bytes put there since. Under a record so marked the staged name is the run's whatever it holds (the copy, the empty name made for it, or a copy part-written by a run stopped while it wrote; nothing, when the run stopped before it made the name), and what it holds is deleted there; a pending record that names no staged copy is not in the kit's form; a pending record's staged name that now holds another file is not the run's copy and is left alone. Otherwise the run finishes the record when the layer there is the one recorded (the move was made, the last write was not) and forgets it when it is not. A record that is not in the kit's form (a staged or private name other than the kit's among them, or an identity that is not `SIZE:SHA256`, one to nine digits, a colon and 64 hexadecimal digits) proves nothing and is deleted, the layer left alone, whatever its state; a record whose layer is gone, or was replaced by another file, is forgotten, and that file is left alone. A record that is there but cannot be read (a registry value whose query is denied, read in one query with its status, so that no read can fail after a check of the value succeeded, its type and byte count held to the kit's form; a record file held without read sharing, or one with a NUL in it, the latter not in the kit's form) proves nothing either way: it is kept and the run stops with its message, so that no ownership is dropped and no level reset is skipped on a read failure. The run's own clean-up deletes the layer only when the run itself moved it there, and only while it is the one recorded (a file in the layer's place after a failed move is not the run's), then a staged copy still there under the record so marked, then the record; where DESKTOP's key takes no write, what the run wrote of the record goes and the copy, checked as the payload or as the empty name made for it, is deleted at its own name with no record. A file is never deleted by its path after a check: every deletion of a recorded layer (Setup, maintenance, roll-back, Uninstall) first moves the file to its private name in its own folder, `WKNDIS6.OLD` (a fixed name of the kit's, named by the record before the move, which makes it and never replaces a file; a file there that no record names is not the kit's, and the removal is not started while it is there), and checks it there, and moves back a file that is not the one recorded or that cannot be deleted, so that a file put at the path after any check is never the one deleted (DESKTOP `Ndis620Take`, the NT3 wizard `ndis6Take`). A staged copy, at the staged name in the kit's own `NDIS` folder, is checked and deleted at that name as a file at a private name is (DESKTOP `Ndis620Take` in place, the NT3 wizard `ndis6DeleteHeld`), never moved, so that no other name holds it at any time; the empty name made for it, its copy never written, is deleted the same way. On NT the file at the private name is checked and deleted through one handle that shares nothing, opened with read and delete access: `NtSetInformationFile` with `FileDispositionInformation` (class 13 of the NT DDK's `FILE_INFORMATION_CLASS`, the DDK's `ZwSetInformationFile`), exported by `NTDLL.DLL` from NT 3.1, marks the file that handle has open for deletion at its close, so that the file deleted is the file checked; Win32 on NT 3.1 to 4.0 has no call that deletes the file a handle has open, `DeleteFile` taking a name (the reason this record uses the native call, as `AGENTS.md` asks; `src/gui/vendor.c` already reads `NtQuerySystemInformation` the same way). Windows 95 has no such call: there the file is checked through a handle that shares nothing and then deleted by its private name, in the kit's own folder, on a system with no other user. A removal is not started over one already recorded (a clean-up run twice keeps the first removal's record). A staged copy that is not the payload (a part-written copy, or one changed after it was written) is neither recorded as pending nor moved, and is deleted at its staged name under the record marked as a placement whose move was not made; the NT3 wizard deletes a copy it could not write whole through the handle that wrote it, so that a failed run leaves no name in the kit's `NDIS` folder and the next Setup finds the `WINWDM` folder as it was. For the layer the private name is recorded as a removal before the move, and the record set back to placed after a move back: a run stopped part way finds the layer at its private name and puts it back and checks the file put back at the layer's path, as any recorded layer is, before it records it as placed; with the private name gone (the layer deleted there or moved back, or the move not made), the layer's path tells, as for a placed record; another file at the private name (a file moved away whose move back failed) keeps the record, and nothing is decided while it is there. No file is deleted unchecked. Every scratch name is a fixed name of the kit's, the staged name and the private name each named by the record before it is made and the record's next version, made new, deleted when the next run settles only while it holds a part of a record, so that a run stopped after any step leaves no file that no record names: the next run, or Uninstall, settles what it left, and Uninstall then leaves no file of the kit's behind and a fresh Setup finds the `WINWDM` folder as it was. A file larger than the hash reads (8 MiB), larger than any layer the kit records, is not the one recorded (DESKTOP gives it an identity no record holds, `LARGE`, its size read whole, both words, so that a file of 4 GiB or more is never taken for its size modulo 4 GiB; a size that cannot be read is unreadable, not large); the file a handle holds at a private or staged name is read the same way (DESKTOP `Ndis620HeldId`), so that a staged name's file too large to hash is still the run's under a record so marked and is deleted there. A file whose attributes cannot be read is not taken for missing; only the system's answer that the file or its folder is not found is. The level is saved as every NDIS level is: `NdisMaxLevel` REG_DWORD `0x614` in the `WDMHOST` service key on NT (where the service is the kit's), `[WINWDM] NdisMaxLevel=6.20` in `SYSTEM.INI` on Windows 95, which `WINWDM.386` publishes to its host key at start. The layer is placed before its level is written, on a first installation of the component as in maintenance, and the NDIS level is the last of the level writes that can fail (on Windows 95 the kit's record `NdisMaxLevelWritten` before the entry, put back as it was if the entry is not written; in the NT3 wizard `NdisMaxLevel` after `WdmMaxLevel` and `WdmApproximate`), so that a failed save leaves the level as it was, in step with the layer it takes back. A level a failed first installation wrote and could not take back keeps the layer it placed, with its record. On Windows 95 the kit's record of the `SYSTEM.INI` entry, `NdisMaxLevelWritten` (REG_SZ), holds the text Setup wrote (`5.0`, `5.1` or `6.20`); it is written before the entry on a first installation as in maintenance, and kept by a clean-up that cannot delete the entry. An entry of the text chosen that the record does not own (one a first installation found and kept) stays unowned: maintenance writes neither it nor the record. While maintenance changes the entry the record holds the entry as it is, only while the record owns it, and the text after, joined by `|` (`6.20|5.1`), never more than those two, each compared whole, and the new text alone once the entry is written, so that a run stopped between the two writes still owns the entry it leaves, which removing the component or Uninstall then takes. Uninstall deletes the entry only while it holds a text recorded, then the record, so that an Uninstall stopped between the two, or a record an earlier run left, never takes an entry of another text written since; it stops, keeping the record, when the record or `SYSTEM.INI` cannot be read or a deletion fails. An entry of the same text written between runs is the one exception the record cannot tell, and is outside the design as a file of the same bytes is (below). Nothing else is written; no INF, no service, no HOSTCTL step.

**The record on the disk before the file.** The order above holds after a power cut only if each record write is on the disk before the file step that depends on it. Windows 95 writes the registry to the disk later than the files: a power cut part way through a placement kept the staged `WKNDIS6.NEW` and lost the whole uninstall key, leaving a file that no record names, which is by design not the kit's, so that Uninstall left it and every later Setup refused 6.20. DESKTOP therefore flushes the uninstall key (`RegFlushKey`, which requests a registry flush on Windows 95 and a hive flush on NT) after each record write that a file step depends on, before that step, the key opened with access mask 3 (`KEY_QUERY_VALUE | KEY_SET_VALUE`). `RegFlushKey` and NT's `NtFlushKey` require only `KEY_QUERY_VALUE` (1). The macro keeps mask 3 because every caller is already in a transaction that writes this key, and a key that cannot be flushed fails the step as a failed write does: once after `Ndis620Id` and `Ndis620Stage` are written with `Ndis620` 4, before the staged name is made; after `Ndis620Away` and `Ndis620` 3, before the move to `WKNDIS6.OLD`, including a retry that finds the matching state 3 already in the registry; after `Ndis620` 1, before the move into the layer's place; and on Windows 95 after `NdisMaxLevelWritten`, before the `SYSTEM.INI` entry (in maintenance a record that cannot be flushed is put back as it was and the entry is not written, the error flag read once after the flush and once after the entry's write, since reading it clears it). DESKTOP also flushes `Ndis620` 2 once it has moved the file and verified and flushed the image at its destination. It then removes the staged name from the record. A power cut that loses the latter deletion or a recovery write can leave the record naming a step that the next run settles as above. The NT3 wizard's record is a file: its next version, `NDIS620.NEW`, is flushed (`FlushFileBuffers`) before it is moved over the record, and the record file is flushed again at its name after the move, before the staged name is made or the move the record names is made; a flush that fails fails the write, and one that fails after the move leaves the new record, the run stopping there as a run stopped after the write does, for the next run to settle. `MOVEFILE_WRITE_THROUGH` is not used: it flushes only a move made as a copy and a deletion, not a rename within a volume (question 909).

Both installers flush the staged payload before recording it as pending, since recovery of a pending record checks the identity of the whole copy. After moving the copy, they flush the layer at its new name before writing the placed record that drops the staged name. A failed payload flush takes the placement's usual clean-up path. The host tests check the flush order and failures. The durability of the renamed directory entry on the target file systems still needs a power-cut reading.

**What this design guards against.** Both installers run elevated and write only into folders an administrator may write (`System32\Drivers`, and the kit's own folder under the Windows folder), on Windows 95 and on NT 3.1 to 4.0 as single-user systems. The design guards against a run that is stopped or fails part way, a registry or file write that fails, and a file the user or another installer leaves or puts in the layer's place or at a recorded name between runs or between Setup's steps. A concurrent process racing Setup, while it runs, for the scratch names Setup uses in those folders is outside it. So are, by the maintainers' decision, a byte-identical copy put at the layer's path or at one of Setup's temporary names between runs, and NT's file-system tunnelling (maintainers: "between-run byte-identical copies at the layer path / Setup temp names, and NT file-system tunneling: OUT OF SCOPE (record 0117 threat model); drop the creation-time check (Ndis620Born); fix gate 7 item 5 (95 stop between DeleteINIStr and marker deletion: record the written value); then re-gate."): a file of the layer's bytes at its path is taken for the kit's while the record names it, the record holding the layer's size and SHA-256 and no creation time, and a file at one of the run's own temporary names, under a record that names it, is taken for the run's. What that leaves is stated as it is: the scratch names are fixed names of the kit's (`WKNDIS6.NEW`, `WKNDIS6.OLD` and the NT3 wizard's `NDIS620.NEW`), the first two named by the record before they are made, all three made by a call that never replaces a file (`CREATE_NEW`, a move that does not replace); DESKTOP then writes the payload over the empty staged name it made (`File`), so a file another process puts at that name in between is written over. Such a process can already write into those folders.

`WkNdis6Disabled`, the layer's off switch (`HOSTCTL ndis6 off`), is the user's and Setup leaves it as found.

On XP SP3 x86 the child places `WKN6.SYS` in `System32\Drivers` and saves `WDMHOST\NdisMaxLevel` after placement. Section 9 records its separate ownership and removal rules. Adapter installation is a later Plug and Play step using the converted INF.

## 4. What the driver is told

The level the user selects is the level reported, at once, with no `HOSTCTL` step (maintainers: "Every driver we serve (Recommended)", question 735), to every driver the kit serves at that level; an NDIS 5 driver, which the kit serves at 5.1 at most, is told 5.1 (question 907):

- `WKNDIS6.SYS` answers `NdisGetVersion` with `0x00060014` (6.20); the `NdisVersion` configuration keyword, which `WKNDIS.SYS` answers for the layer's configuration handles, reads the same with 6.20 saved. With no setting at all the layer reports 6.20 as well (maintainers: "Keep 6.20", question 724), so a layer placed by hand behaves the same.
- `WKNDIS.SYS`, the NDIS 5 host, tells the NDIS 5 miniports it hosts 5.1 when an NDIS 6 level is saved, and admits their registrations up to 5.1 as before: its `NdisGetVersion` answers `0x00050001`, and the `NdisVersion` keyword of an NDIS 5 miniport's own configuration handle is read from the registry as with 5.0 or 5.1 saved (a subkey opened from a handle, by name or by index, keeps whom the handle was opened for), not answered with the NDIS 6 level (`src/ndis/wkndis.c`, `applyCap`, `NdisReadConfiguration`; a configuration handle records whether it was opened for the layer). The cap applies to what the kit itself answers: `NdisGetVersion`, and the keyword it synthesises for the layer's handles. An `NdisVersion` value stored explicitly in an NDIS 5 miniport's configuration key, on the root handle or a subkey, is passed through as stored: a REG_DWORD as it is, a REG_SZ read as decimal or hexadecimal as the read asks; a keyword not stored fails, as with 5.0 or 5.1 saved (main's contract). The layer's handles, root and subkeys, read the saved NDIS 6 level whatever is stored. Until this record the host answered both with the NDIS 6 level (record 0085, section 3.8a, as built), so an NDIS 5 driver could be told 6.20. A driver that tests `NdisGetVersion` for 6.0 or later and then looks up NDIS 6 names (the way a driver written for both XP and Vista can) would take a branch the NDIS 5 host cannot serve, as the host exports no NDIS 6 name, or refuse to start; telling it 5.1, the most the host serves, avoids that. Windows 7 itself tells NDIS 5 miniports 6.20, but there the NDIS 6 names exist. The layer still reads the saved level through the route A interface (`ReadVersion`) and the keyword of its own handles. Host tests: `wkndis_test` (`ndis6-keyword`: with 6.20 saved, an NDIS 5 miniport's `NdisGetVersion` is 5.1, and its keyword on the root handle and on subkeys opened by name and by index is exactly the value stored there, a REG_DWORD 0x00060014 and REG_SZ "393236" and "60014" each read as decimal and as hexadecimal, or fails where none is stored, while the layer's handle reads 0x00060014 over a stored 0x00050001; `max-level`: 6.0, 6.1 and 6.20 saved give 5.1 to NDIS 5 drivers and the level to the layer) and `wkn6routea_test` (an NDIS 5 image bound to the host is told 5.1 while the layer reports 6.1 and 6.20; the layer's adapter handle and its subkeys, by name and by index, read 0x00060014 in both numeric reads over a stored REG_DWORD and REG_SZ 5.1); both fail on the parent commit.
- Admission is independent of the level: the layer takes NDIS 6.0, 6.1 and 6.20 characteristics whatever is reported (record 0085, section 3.9). The level is 6.20 rather than 6.0 because the drivers the layer exists for are Windows 7 drivers that may test `NdisGetVersion` for 6.20 services, and because 6.20 is what the layer implements; `HOSTCTL ndis6 version 6.0` or `6.1` lowers it by hand where a driver needs that.

The system's own NDIS keeps its native answer for every driver outside the kit.

## 5. Binding a Windows 7 driver package

On route A a Windows 7 NDIS 6 driver is a hosted adapter like an NDIS 5 one: the adapter is configured for the kit's NDIS layer as `ndis.md` says (on NT the driver host's entry `WDMHOST\Drivers\SERVICE`, on Windows 95 the adapter's `Net\NNNN` key with the kit's loader), and its image is named with the existing verb `HOSTCTL ndis6 image SERVICE|NNNN FILE.SYS`, the file copied into the system's driver folder. The host selects `WKNDIS6.SYS` for that image by its import of `NdisMRegisterMiniportDriver` (record 0085, section 3.2). The vendor's Windows 7 INF is not run on route A: it is written for the setup of Windows 7, which these systems do not have. Setup does not adopt a driver on route A, as it does not for NDIS 5 drivers there. The RDC INF Converter's import report already classes the NDIS 6 imports as supplied with an option, which it names "NDIS layer and HOSTCTL ndis6 on" (record 0111, I2; `src/qa/infconv/infconv_core.c`), so a user can see before installing whether the driver will bind; naming the Setup choice there instead is left to the converter's own record, its text being user-visible. Question 902.

On route C (section 9) the package is bound by its own INF, rewritten.

## 6. Beside the NDIS 5.0 and 5.1 levels and the WPA box

On route A the choice is the third radio of the **NDIS level** group of **Reported levels**, below NDIS 5.0, in both installers: "NDIS 6.20 (Windows 7)". It is never the default. Choosing it replaces 5.0 or 5.1 as the reported level (section 4), so it is one choice among the three, not a box beside them; the maintainers chose this form (question 900). Like every NDIS level of the group, the radio is enabled only while the NDIS layer is ticked on the components page; the only NDIS level enabled without it is the native NDIS 5.0 entry on Windows 98 SE, Me and 2000. The note under the group says so while the layer is not ticked (drafts: DESKTOP "The NDIS levels, NDIS 6.20 among them, are active only with the NDIS layer ticked on the previous page."; NT3 wizard the same, with "Tick it only if your newer network adapter driver needs it."). Changing back to 5.0 or 5.1 takes the layer away (section 8).

**WDM on Windows 95.** Windows 7 network drivers import kernel names of WDM 1.20 and 6.0 (Windows 7's Intel `E1G60I32.SYS` imports `ZwOpenFile`, found by the Windows 95 PCI work on route A), which Windows 95 serves only with an approximate WDM level (`[WINWDM] WdmApproximate` 1 or 2 in `SYSTEM.INI`). With the NDIS layer and 6.20 chosen on Windows 95, a WDM level below 1.20 is raised to WDM 6.00 (approximate), the level of the drivers the layer runs; a choice of 1.20 or 6.00 stands. The level resolved decides, not the `/WDM120` opt-in (`/WDM=1.00 /WDM120` is raised too), and in maintenance the rule is applied again once the installed NDIS component is selected, so that `/S /NDISLEVEL=6.20` over an installed NDIS layer at WDM 1.00 is raised as a first installation is. The unattended switches and the levels page take the same rule (DESKTOP's `ApplyLevelComponents`), and on Windows 95 the WDM note of the levels page says so (draft: "With NDIS 6.20, Setup reports WDM 6.00 in place of 1.00."). The rule is for Windows 95, where the gap was found; NT 3.1 to 4.0 keep the WDM level chosen. A `[WINWDM] WdmMaxLevel` ceiling in `SYSTEM.INI` below 1.20 that the kit does not own would keep the kernel's level below what the drivers need, whatever Setup chooses: with the NDIS layer and 6.20 chosen, Setup refuses with a message and keeps the entry, interactive and unattended alike (DESKTOP `CheckNdis620Ceiling`, from `CheckWdm95Choice`), where for other choices it asks, or in an unattended run keeps the ceiling. Question 908.

The **WPA and WPA2 for Wi-Fi** box keeps its own rule (record 0036, as the WPA box's branch sets it): choosing 6.20 neither ticks nor clears it. The supplicant drives the NDIS 5.1 802.11 OIDs; an NDIS 6 driver offers them only through the Native 802.11 face of record 0115, which is on its own branch, so with this kit an NDIS 6.20 Wi-Fi driver gives the supplicant nothing to drive. Question 905.

On DESKTOP the radio sits in the left column of the second row; the group's note moves one row down where the radio is shown and keeps its place where it is hidden. The payload-enabled XP SP3 x86 child offers NDIS 6.20 as a separate, initially unticked component beside the supplicant when run directly (section 9).

## 7. The unattended switch

On route A use `/NDISLEVEL=6.20` with `/NDIS` on a first installation, as every NDIS level is chosen (`SETUP.EXE /S /NDIS /NDISLEVEL=6.20`). No new switch: the choice is a level of the NDIS group, the parsers of both installers already take a level by its version text from the generated tables, and the rules that already hold for a level switch hold for this one (it needs the NDIS component, a second level switch is refused, an unavailable level exits 2). A separate `/NDIS6` or `/NDIS620` would be a second way to say the same thing and would sit beside a level switch that could contradict it; both stay refused, as every unknown `/NDIS...` switch is (`setup_levels.nsh`, `ReadLevelSwitches`; `setup_levels.h`, `WkSetupParse`). `6.2`, `6.0` and `6.1` are refused: the level text is exact, and the lower levels are `HOSTCTL ndis6 version`'s. `/NDIS620=SERVICE` is kept for route C's adoption, should it come (section 9), in the form of `/NDIS51=SERVICE`; it is refused. Question 903.

On XP SP3 x86 with the embedded payload, `SETUP.EXE /S /NDISLEVEL=6.20` selects route C from the parent or from `DESKTOP\WPA`. It needs neither `/NDIS` nor `/WPA`. Add `/WPA` to select the supplicant as well, or use `/S /WPA` for WPA alone. The payload-enabled child accepts a single `/NDISLEVEL=6.20` on the eligible target. It refuses duplicate switches, any other level value, malformed level switches and the `/NDIS6` and `/NDIS620` forms. The plain child refuses all such requests, and the payload-enabled child refuses them all on ineligible systems. Validation precedes WPA probing, installation and dispatch of silent removal. Refusals exit 2 and the parent passes through the exit code.

## 8. Maintenance, removal and roll-back

- **A failed run.** A run takes back the placement it began: the staged copy, the layer while it is the one recorded, then the record (DESKTOP `Ndis620Undo`, the NT3 wizard `ndis6Undo`). On DESKTOP the placement is part of the NDIS component's run: if it fails on a first installation of the component, the run is taken back as any NDIS failure is (`NdisCleanup`); in maintenance of an installed component Setup stops with exit code 2 and its maintenance message, and a placement the run made goes when the run stops (`.onInstFailed`), a failed save of the levels included; once the levels are saved the placement is committed and a later stop keeps it. The NT3 wizard takes back the placement before the host and the rest of the run. A layer that cannot be deleted keeps its record (with the kit marker and the uninstaller in the NT3 wizard), which the next run or Uninstall settles.
- **Maintenance.** The layer, its record and the saved level change as one recoverable change. With the NDIS component kept, choosing 6.20 places the layer once (a layer the record names, as it is, is kept; a recorded layer that is gone is placed again) and then saves the level, written again even when it reads as current, so that a level an earlier run failed to save is saved; a failed save takes the placement back. Choosing 5.0 or 5.1 saves the level first and only then deletes the layer the record names, then the record, so that a failed save leaves 6.20 with its layer. A layer in use (loaded by the driver host) is reported and keeps its record, with 5.0 or 5.1 saved, for a retry after a restart; the next run with that level deletes it. DESKTOP writes 6.20 again even when it reads as current, as the NT3 wizard does. The current level shown is the saved level; where an existing `WDMHOST` service keeps its own levels and Setup writes none, it is 6.20 when the record names a placed layer that is still the one recorded (`Ndis620Owned`, read only), not on the record's word alone.
- **Removing the NDIS component** takes the layer with it, before the host, and resets a 6.20 level the kit saved, the level first, so that a layer that cannot go stays recorded with no 6.20 saved: DESKTOP deletes the `WDMHOST` service's `NdisMaxLevel` 0x614 where the service is the kit's, and the `SYSTEM.INI` entry `NdisMaxLevel=6.20` where the kit's key records writing that text, so that the host reports its default (on Windows 95 the kit's record `NdisMaxLevelWritten` goes too once no entry is there, on a retry as well, as after an earlier run that deleted the entry and not the record, so that a record left behind never claims an entry written later); the NT3 wizard saves 5.1, the NDIS default of the systems it runs on, in place of a saved 6.20. Adding the NDIS layer again places the NDIS 6 layer only when 6.20 is chosen again: without the NDIS layer installed, a 6.20 still saved is not shown as current, and the level chosen when the layer is added is saved.
- **Uninstall.** The uninstallers delete the layer only at the one place the kit placed it, `System32\Drivers\WKNDIS6.SYS` on NT and the kit folder's `WKNDIS6.SYS` on Windows 95, and only while it is the one recorded. DESKTOP does so before the kit's key goes and keeps the record until the layer is deleted; otherwise Uninstall stops with exit code 2, the record kept for a retry. A layer in use (loaded by the driver host) is moved back from its private name and keeps its record, and the user restarts Windows and removes the kit again: no deletion is queued for the restart, since a queued deletion names a path, and whatever has that name at the restart would be deleted with no record left to check it against. A layer that cannot be moved back stays recorded at its private name, which the next run puts back. The NT3 wizard deletes the layer before its record, keeping the kit for a retry when the layer is in use.

## 9. Routes B and C on Windows 2000, XP and Server 2003

The converter rule is implemented in `e1351ee9e` and the original XP
child Setup in `fd5716c38`. The child extends the XP x86 transaction
to Windows 2000 x86, Server 2003 x86 and the AMD64 editions of XP and
Server 2003, any service pack.
The Windows 2000 stub uses native NDIS 5.0. Route C uses native NDIS 5.1
on XP and Server 2003's own NDIS, which reports 5.2, on Server 2003.
The XP family x64 gate uses NT version 5.2 and native AMD64. Vista uses
route D and has no choice in this child. Server 2003 x86 takes the XP x86
row, and no row tests the service pack (section 9.5, maintainers).

The following decisions were taken on the recommended option while the
maintainers were away.

### 9.1 Converter binding

- **Opt-in and target.** Use `/WKN6` in `INFCONVC`, or the initially unticked
  "Bind through the WKN6 loader" box in `INFCONV` (draft wording). The selected
  target and architecture gate the option to XP x86 and Windows 2000 x86,
  and to Server 2003 x86, XP x64 and Server 2003 x64 (section 9.4). The
  window offers it only when both match the running system. Native conversion
  is the default.
- **Eligibility.** Keep record 0111's model and install decoration selection,
  including a usable undecorated Windows 2000 models section. Require class
  `Net`, exactly one associated `AddService` per selected install, a common
  service and service-install section across those installs, and a vendor x86
  PE32 image importing `ndis.sys!NdisMRegisterMiniportDriver`. These are the
  conditions the selected INF closure and image can establish before output.
- **Names.** Use `rdcwkn6_<32 vendor SHA-256 hex digits>_<16 input INF SHA-256 hex digits>`
  for the service and append `.sys` for the vendor leaf. The prefix and vendor
  hash keep the names apart from in-box services and unrelated images. The INF
  hash distinguishes packages using the same image with different INF content.
  The two targets get the same names. Refuse reserved names and collisions
  visible in the package, including an existing generated leaf in the input
  media directory. The converter cannot see destination services or files offline.
- **Ownership and service.** Setup owns the shared `System32\Drivers\WKN6.SYS`.
  The adapter INF owns its generated service, its renamed vendor copy and its
  own copy of the loader (question 916), so Plug and Play controls the adapter
  lifecycle and an adapter update does not take ownership of the shared loader.
  A later Setup leaves existing copies as installed. For release 2, a later
  Setup could refresh copies whose SHA-256 matches the recorded hash, or refuse
  to replace `WKN6.SYS` while any service still uses a loader copy.
  Windows loads one image file for one service only: with every converted
  service pointing at the shared `WKN6.SYS`, a second, different converted
  adapter failed with Code 38 while the first was running (XP x64, RTL8157
  converted and passing traffic, `x64kmdf-xp64-auto-r2`). Each package therefore
  ships the loader under a name of its own, `W6` and six characters of
  `0-9A-V` and `.SYS`: the first 30 bits of the SHA-256 of the generated service
  name, five bits a character, most significant first. The name is 8.3 so that
  every copy path of 2000, XP and Server 2003 takes it, is the same for the same
  package on every target, and is reserved like the other generated names.
  Two packages share a name only when 30 bits of their service hashes agree.
  If the running system already has a file of that name in its drivers folder,
  refuse when another service names the file as its image or the services
  key cannot be read; a single service key closed to the user is skipped. The same service can be converted again. Host tests cover
  another owner, the same owner, unreadable services and an absent probe.
  The converter takes the bytes from the running system's
  `System32\Drivers\WKN6.SYS` (through the 64-bit folder on x64), which the
  NDIS 6.20 component placed, so `/WKN6` converts on the system the adapter is
  for, after that component is installed; a system without it, or another
  target than the running one, is refused. The loader is written beside the
  renamed vendor image, with a `SourceDisksFiles` row of the same disk and
  subdirectory and a copy row (or `@` file) in every list or directive that
  copies the vendor image. Emit `ServiceType=1`, `StartType=3` and
  `ServiceBinary=%12%\<loader copy>`, keeping association flags and load-order
  group. The service-install `AddReg` writes
  `HKR,Parameters,WkNdis6Image,0,"<new leaf>"`,
  `HKR,Parameters,WkNdis6Loader,0,"<loader copy>"` and
  `HKR,Parameters,WkNdis6LoaderSha256,0,"<SHA-256 of the copy>"`. Use the new
  service name in `AddService`, `Ndi` service values, KMDF and supported
  service references. The loader reads only its service's `Parameters` and
  makes no assumption about its own file name: its diagnostic device takes
  the next free `WKN6DIAG` number and the x64 carrier is named from the service.
- **Copy and source mapping.** Rename the vendor copy row and `SourceDisksFiles`
  key together, retaining the disk ID, path, subdirectory and vendor bytes.
  An entry decorated for the target architecture takes precedence over the
  corresponding undecorated entry without creating a conflict (record 0111, rule P2).
  Require one vendor copy per selected install, through a list or `@file`
  targeting directory 12, so the INF and media name the same leaf. Refuse
  missing or ambiguous service, section, source or copy mappings, conflicting
  registry overrides, temporary names, different vendor source and destination
  leaves, cabinet-backed vendor media and package-local cross-INF installs.
  Media is cabinet-backed when, on XP and Server 2003, the effective
  (decorated first) `SourceDisksFiles` row carries flag 0x10; the flag on a
  row that a decorated row shadows is ignored. A `.cab` tag file that is
  absent from the folder counts as loose media (Windows 2000 reading owed).
  An unverified external system `Include`/`Needs` pair follows the ordinary
  converter warning policy.
- **Install closure.** Strip only the `netvwifibus.inf` pairs for
  `VWiFiBus.CopyFiles`, `VWiFiBus.Services`, `VWiFiBus.PnPFilterRegistration`
  and `VWiFiBus.PnPFilterRegistration.HW`. This removes Windows 7 virtual Wi-Fi
  dependencies while keeping unrelated pairs and the applicable KMDF coinstaller,
  service metadata, registry and media closure for downlevel installation.
- **Signing.** Carry the applicable catalog and report that it no longer
  matches the rewritten INF. The ordinary unsigned-package policy applies.
  Keeping the vendor bytes intact also keeps the embedded PE signature bytes.

### 9.2 Setup

For the amd64 change to this section, see [the amendment](#13-amendment-own-kmdf-for-the-amd64-row).

- **Target and payload.** The same `DESKTOP\WPA\SETUP.EXE` embeds
  `build/WKN6XP/WKN6.SYS` with `WITH_WKN6XP`, `build/WKN62K/WKN6.SYS`
  with `WITH_WKN62K`, and `build/WKN6X64/WKN6.SYS` with `WITH_WKN6X64`.
  One table maps the runtime target to its payload, the build-generated
  `WKN6.ID` (size and SHA-256), and the KMDF identities. The package
  requires all three defines in `SELECTION` and verifies the payloads and
  identities in the child it stages.
  The package import audit checks all three images and the child against
  their import lists and checks the identities against the build outputs.
  The compile check verifies the bytes embedded by each define and the
  combined build. The archive carries the child with no loose WKN6 image.
- **Independent components.** Start both choices unticked on eligible
  targets. Use `/NDISLEVEL=6.20` and `/WPA` as their respective silent
  opt-ins. The child validates the NDIS switch before probing WPA and
  refuses it if that target's payload is absent. On Windows 2000 the
  parent routes this switch to the WPA child. Only the supplicant checks
  for the kit on that path. When selected, its kit and native NDIS 5.0
  protocol door preflight runs before either component writes its files.
  Keep separate uninstall entries and retry paths. A completed component
  stays installed if the other fails (record 0036, section 3.13).
- **KMDF prerequisite.** Check the pair and its library registration as in
  section 9.3. Windows 2000, XP x86 and Server 2003 x86 use the same build identities.
  The x64 row pins the amd64 own pair the kit ships in `KMDF/amd64/`
  (`build/wdfldr-wdk/amd64/WDFLDR.SYS` and `build/kmdf/amd64/WDF01000.SYS`,
  identities in `build/WKN6X64/WDFLDR.ID` and `WDF01000.ID`), and carries
  that pair, so XP x64 and Server 2003 x64 have no hand-provisioning step
  (question 1041). The x64 row works in the native `System32\Drivers`
  with file-system redirection off and in the 64-bit registry view, as it
  places `WKN6.SYS`:
  - *Refusals first, read only.* It refuses while DESKTOP's own KMDF route
    is installed, pending or loaded: its `KmdfOwnSetup` receipt value or
    the WKWDFX journal `Software\WINWDM\KmdfOwnSetup64` (both in the
    32-bit view DESKTOP and WKWDFX use), the `WkWdfH` or `WkWdfBoot`
    service, the `WkWdfLdr_wkc` or `WkWdf01000_wkc` carrier key, the
    published `ActiveBuild` or the volatile `Control\WkWdf\Boot` key.
    That route serves its clients through a private loader in carriers;
    a native `WDFLDR.SYS` beside it would be a second loader for the same
    WkWdf01000 library service, and its registration has no `ImagePath`.
    It refuses a `WDFLDR.SYS` or `WDF01000.SYS` that is not the pinned
    one, a staged `<name>.WKN` that no record of its own names, a
    private `Service` mapping other than `WkWdf01000`, and a WkWdf01000
    registration other than the one below. Anything it cannot read
    refuses. Each refusal comes before the uninstall entry, with exit code
    2 and the reason in `%TEMP%\WINWDM-NDIS620.LOG`.
  - *Through the kit's Setup.* DESKTOP Setup, which runs the child on these systems, settles its own KMDF against NDIS 6.20 before it installs anything: it refuses a silent `/NDISLEVEL=6.20` with the own KMDF chosen or installed, and asks an interactive user which of the two stays (record 0111, section 15). The child's own refusals are unchanged.
  - *Reuse.* A file that is already the pinned one, and an enabled kernel
    driver registration of WkWdf01000 with the native `ImagePath`, are
    used as they are and never claimed: Uninstall leaves them (a pair
    provisioned by hand as in section 9.3 included).
  - *Placement.* After the retry uninstaller is published and before
    `WKN6.SYS` is placed, each missing file is recorded in the
    `WdmKitNdis620` receipt (`KmdfLoaderId`, `KmdfCoreId`: the identity
    placed) and the record flushed, then written to `<name>.WKN` beside
    the final name, checked against the pin, flushed, moved without
    replacement (`MOVEFILE_WRITE_THROUGH`) and checked again. A missing
    registration is recorded (`KmdfService`), then created through the
    service manager as a demand-start kernel driver with `ImagePath`
    `System32\Drivers\WDF01000.SYS`. The optional mapping is not
    written: the loader's default is `WkWdf01000`. A move that fails (a
    file appeared at the final name since the plan) or a registration that
    cannot be created (one appeared since) deletes the stage and the
    record first, so that nothing takes what appeared there. Each file
    and the registration are planned on their own: Setup makes only the
    missing ones and reuses the others.
  - *Rollback and removal.* A failed placement takes back what this run
    made, as its records name it, then the uninstall entry; the records of
    an earlier installation stay for Uninstall. Uninstall takes the pair back
    after `WKN6.SYS` is gone and before the final phase: each file only
    while it is still the identity recorded, checked and deleted through
    one handle (the placement transaction's take in place), then the
    registration only while it is still a kernel driver naming the native
    path. A file that
    is no longer the one recorded is left and no longer claimed. A file
    still loaded keeps its record, and the service's, and Uninstall asks
    for a restart and a second run; no deletion is queued by path.
  A build
  without the amd64 inputs (an x86-only build) leaves the row unpinned
  (`mk/wpa.mk` defines `WITH_WKN6X64_KMDF` only when the build holds the
  pair), and that row reaches the missing-KMDF refusal before placement.
  The release refuses a kit whose child pins an amd64 pair it does not
  ship, one that ships the pair without the child pinning it (question
  1040), and one whose child does not carry each file of the shipped pair
  exactly once (question 1041). The compile check requires each file
  once, extracted only to its staged name, in the child built with the
  pair, and neither in one built without it.
- **Placement and recovery.** Reuse the placement transaction with a separate
  `WdmKitNdis620` ownership record, a component mutex and the literal
  `WKN6.NEW` and `WKN6.OLD` paths beside the final image on the system volume.
  Flush the journal before dependent file steps and flush the staged and
  moved payload before advancing the record, so retries can settle interrupted
  operations. Keep an owned image of the same identity. Require removal before
  placing a different image, and queue neither replacement nor deletion by
  path for reboot, when the file at that path could have changed.
  Flush the installed private uninstaller on every successful placement
  attempt. To refresh an older owned uninstaller, flush the
  UninstallerRefresh mark before deleting that copy by identity. A retry
  can finish the copy, or the kit's silent remover can finish cleanup
  while the uninstaller file is absent. When placement fails, roll back
  the new uninstaller and entry after the layer and level are taken back.
  An earlier entry or a layer that still needs cleanup keeps its retry path.
- **WOW64 paths.** On x64 disable file-system redirection and use native
  `System32\Drivers` for placement, rollback and removal. Use the 64-bit
  registry view for the ownership record, including direct registry calls.
  The silent remover launches its temporary copy with that context and
  Uninstall establishes its own context. The installed `WKN6UN.EXE` uses
  the Windows directory on x64 so the NSIS bootstrap can copy itself
  before the uninstaller's code runs. On x86 it stays in `System32`.
  Stage the uninstaller beside its final path and remove the stage on exit.
- **Reported level.** After placement, use the reader's existing contract,
  `HKLM\SYSTEM\CurrentControlSet\Services\WDMHOST\NdisMaxLevel` as
  REG_DWORD `0x614`. Use a configuration-only key. Journal the absent
  prior value before claiming it. Keep an equal value already present without
  claiming it. Refuse an unreadable or conflicting value or a foreign
  `WDMHOST` service or service configuration. Roll back the owned value
  and leave the empty configuration key, because ownership of the setting
  does not establish ownership of the key.
- **Removal.** Check registered driver image paths and aliases before
  removing the shared image. For a matching path, check the service's
  `Enum` key. A nonzero `Count` or a listed instance blocks removal, including
  for a stopped adapter. Missing or empty enumeration permits removal.
  An unreadable scan or a failed level rollback keeps the image and record
  for retry. In the XP e1000 emulator reading, Plug and Play removed the
  adapter and its OEM INF, leaving the converted service, its Event Log
  source and the renamed vendor copy. Windows creates all three by applying
  the converter's INF. The delegated removal decision covers artifacts
  whose ownership can be established. The converter writes a package-specific
  `WkNdis6Conversion` mark in the associated service's `Parameters` and,
  for the supported Event Log message-file form, a separate `WkNdis6Event`
  mark. Uninstall requires the generated service name, an `ImagePath` that is
  exactly the service's own loader copy in `System32\Drivers` as its
  `WkNdis6Loader` names it, matching vendor leaf, and an empty or missing `Enum`.
  A service converted before question 916 (image the shared `WKN6.SYS`, no
  `WkNdis6Loader`) is not proven and is logged and kept: no release carried
  that form, and its service is removed by hand if a test system has one. XP can leave a
  running kernel driver after PnP removes its last device. Recheck the
  instances before requesting a stop and poll a stop already in progress.
  A stop rejected with `ERROR_INVALID_SERVICE_CONTROL` (1052) permits
  cleanup for a proven orphan with a fresh empty instance check, followed
  by SCM deletion. The SCM retains a running service until restart. Other
  stop and query errors keep the record for retry.
  Remove the owned vendor image and Event Log source before asking the SCM
  to delete the service. Remove the owned level setting independently of
  pending SCM deletion. If the common image is still in use, queue deletion
  only after moving it to its recorded private path and verifying its
  identity there. Keep the uninstall entry and proof while the SCM or
  filesystem has pending work. Setup refuses a new install while the
  private path has a deferred removal record. If the image cannot be
  moved, keep its record for an ownership-checked retry after restart.
  Completion and accepted deferred removal return 0. Deferred removal
  asks for a restart in the log and interactive dialog and can be retried
  to finish removing the uninstall entry. A refusal returns 2.
  Host cases use XP's empty enumeration, running state, error 1052 and
  the SCM's documented delete-pending response (1072). A new XP reading
  checks the pending operations and their result after restart.
  It checks the Event Log source before deleting the service. The source's name, literal
  message-module list, value types, and contents must match the
  registration emitted by the converter. A source with additional values
  or subkeys is kept. An unproven registration is logged and kept. A
  failed removal of an owned registration keeps the Setup record for retry.
  Flush removal of the Event Log source before deleting the service and
  its ownership marks.
  The maintainers authorize removal of the renamed vendor copy in
  System32\Drivers once the service passes the ownership checks above.
  The leaf must be the service name plus .sys. The file must be a plain
  disk file and its SHA-256 must start with the 32 image digits in the
  generated name. Setup uses its existing hash reader, which accepts
  files up to 8 MiB. Check other services' ImagePath and WkNdis6Image before
  deleting the file through the same handle that was hashed. Log a retained
  copy and keep the service and Setup records for retry until the copy is
  confirmed absent. The service's loader copy is removed the same way after
  the vendor copy and the Event Log source and before the SCM deletes the
  service: a plain disk file whose full SHA-256 equals `WkNdis6LoaderSha256`,
  named by no other service, deleted through the handle that was hashed, and
  otherwise logged and kept with the records for retry. On XP x64 a copy whose
  service was still running (stop refused with 1052) was deleted this way and
  the service then marked for deletion (`wkn6multi-xp64-removal-r1`), so no
  restart-time deletion of the copy is needed. The removal check
  above counts a service whose image is a loader copy (`W6` name) as a user
  of the layer. Converted package directories and OEM INFs remain
  under their existing Windows or user lifecycle. After component cleanup,
  flush the RemovalReady mark before deleting the private uninstaller.
  Keep the mark until the Add or Remove Programs values are gone so a
  silent retry can finish even if the file is already absent.
  On x64 the loader owns the runtime carrier (record 0121). After the
  instance guard, Uninstall logs any `*_wkc.sys` files it finds and leaves
  them in place.
- **Silent removal.** Run the WPA child Setup with `/S /WKN6UNINSTALL`. It
  waits for a private copy of its uninstaller and returns its status. The
  standard NSIS uninstall launcher starts a separate process, so its exit
  status can precede the removal result. A refusal returns a failure
  status and Setup attempts to append the reason to
  `%TEMP%\WINWDM-NDIS620.LOG`. Host policy checks cover the missing and empty
  enumeration, registered instances and unreadable scans, and the silent
  status and log path. A guest reading is needed for the full XP lifecycle.
- **Wording and release.** Keep the new wording as draft and require the
  clean-guest readings before authorizing release use. Build and host checks
  cover the converter output and Setup's policies, but cannot establish XP's
  SetupAPI, SCM and KMDF behaviour or the T2UB Wi-Fi path.

### 9.3 KMDF library registration

For the amd64 change to this section, see [the amendment](#13-amendment-own-kmdf-for-the-amd64-row).

**Status:** agreed under the maintainers' blanket decision. The independent
review agreed the private service lookup and the check before placement. An
independent review agreed the x86 DESKTOP placement and removal design. Setup
and user guide wording is draft.

`WKN6.SYS` imports `WDFLDR.SYS` directly, so every adapter requires the
matching architecture-specific `WDFLDR.SYS` and `WDF01000.SYS` in
`System32\Drivers`. For
KMDF 1.x the own loader (record [0101](0101-own-kmdf-framework.md)) reads
`Service` under `HKLM\SYSTEM\CurrentControlSet\Control\WkWdf\Kmdf\KmdfLibrary\Versions\1`.
If the value is absent, it uses `WkWdf01000`. The native `ZwLoadDriver`
call needs the service registered even when both files are present. The v1.3 page
`docs/using/ndis.md` gave the demand-start kernel driver service command. The WPA child leaves the pair
and registration under the provider's ownership. DESKTOP's KMDF component
is for NT 4.0, and retained vendor coinstaller sections serve the vendor
package's framework requirements. WPA has its own prerequisites. The x64
row is the exception: it places the amd64 pair it carries, and registers
WkWdf01000 as below, when the system has neither, and refuses beside
DESKTOP's own route (section 9.2, question 1041).

On the x64 row the vendor INF carries no Microsoft KMDF coinstaller:
not the `CoInstallers32` entry naming a `WdfCoInstaller` DLL, the DLL's
copy, nor the `.Wdf` section's `KmdfService` and the `KmdfLibraryVersion`
section. `WKN6.SYS` imports the loader directly and binds through the
pair and WkWdf01000 Setup placed, so the coinstaller has no part there.
With it, the device install fails while the own pair is in
`System32\Drivers`: `UpdateDriverForPlugAndPlayDevices` returned error
`0xF00D` on every try, on XP x64 and on Server 2003 x64, and the adapter
stayed at problem 28. The same INF without those rows binds (section 11).
The converter's `/WKN6` for the x64 targets drops them (section 9.4). The
x86 rows keep the coinstaller (section 9.1). No reading has yet combined
the coinstaller with the own pair in `System32\Drivers` on Windows 2000,
XP x86 or Server 2003 x86; the real-device x86 readings let the
coinstaller lay Microsoft's pair, with no own pair present. That reading
is owed (task 6.25).

On x86, `Wkn6CheckX86KmdfRoute` requires the own route to be absent
before checking the pinned files. It checks the kit's own KMDF receipt,
the helper journal, the owner, boot publisher and adopted stub services,
and the active build and boot publication. A present or unreadable
signal gives exit 2 before NDIS files, registration or level changes.
On Windows 2000, XP and Server 2003 x86, the child tells the user to
run DESKTOP Setup, untick KMDF (or run DESKTOP Setup with
`/REMOVE-KMDF`), restart Windows, then run the child again. On Windows
2000, DESKTOP Setup does not offer NDIS 6.20, so the user runs the child
separately. The private own route and the native pair cannot share the
library service.
On 32-bit XP and Server 2003, selecting NDIS 6.20 in DESKTOP Setup
leaves out the private KMDF component (maintainers: "Setup auto-picks").
An installed private route or an explicit silent /KMDF=own request is
refused before installation. A silent /NDISLEVEL=6.20 with no /KMDF
selects native placement.

DESKTOP checks both native paths and the WkWdf01000 service before
changing the installation. It reuses a file that matches the child's
size and SHA-256 pin, and refuses a differing file or service
configuration with exit code 2. After the wizard enters installation,
DESKTOP places any missing members of the kit's x86 KMDF pair in
System32\Drivers and creates WkWdf01000 through the SCM if absent.
The service is a demand-start kernel driver with normal error control
and ImagePath System32\Drivers\WDF01000.SYS. The loader's default
service lookup requires no new Versions\1 Service value.

DESKTOP keeps the ownership and placement state for each file and the
service in the WdmKit uninstall entry. The service's display name carries
an identifier recorded before creation. This lets a retry recognize its
registration if Setup stopped after the SCM created it. A staged file
is reserved with CREATE_NEW. Setup journals its volume serial and file
index before copying bytes through the exclusive handle. Setup verifies
the staged identity and the pinned size and SHA-256 before the
same-volume no-replace move. The flushed pending receipt lets Setup or
Uninstall recover a move interrupted before the completed receipt is
written. When the stage is absent, recovery checks the final file's
digest against the pending receipt. It also checks the file index on
NTFS. On FAT and FAT32 a rename can change the index, so the pending
receipt and matching digest allow recovery at the final path without
the old index. A byte-identical substitution in that pending FAT
window cannot be distinguished by the receipt. The completed receipt
records the index read at the final path. A retry can discard an
incomplete stage when its filesystem identity matches. Cleanup checks
the current index and, for a moved file, the digest on the deletion
handle. Cleanup drops a completed receipt when it finds a different
file and leaves the replacement in place.

On placement or child failure, DESKTOP unwinds its new claims in
reverse order if the removal checks pass. The child rolls back its own
failed NDIS transaction under its lock. When the embedded child places
a new layer, it records DESKTOP's run identifier in the NDIS uninstall
entry. On child failure, DESKTOP passes that identifier to the removal
worker. The worker checks it under the NDIS lock before changing any
layer state. An intervening installer clears the earlier claim before
placement or refresh, so DESKTOP cannot remove another run's layer.

Maintenance that clears NDIS 6.20 and kit Uninstall remove the child
layer first. Before native placement and removal, DESKTOP checks the
pending rename queue for both native paths and their staging paths.
Before removing the registration or either native file, it also checks
for Wdf and Parameters\Wdf subkeys of services with a present device
instance or a loaded driver. It verifies the ownership of any
WkWdf01000 provider and checks its SCM dependencies. DESKTOP keeps the
owned items and their receipts if a dependency, loaded driver, pending
rename or inconclusive check prevents safe cleanup. Kit Uninstall logs
the reason and continues. DESKTOP queues no path-based deletion.
Repair settles an outstanding own-route journal before native
preflight. Silent NDIS 6.20 success with the restart flag set returns
3010 if no component reported a failure.

Before placement, the child checks both files against the build-generated
identities. It accepts the private `Service` value if absent or if it names
`WkWdf01000`. That service must be an enabled kernel driver with an
`ImagePath` of `System32\Drivers\WDF01000.SYS` or
`\SystemRoot\System32\Drivers\WDF01000.SYS`. Missing, unreadable or
conflicting registration gives exit code 2 and a diagnostic in the wizard
and in `%TEMP%\WINWDM-NDIS620.LOG`.

The installer host checks cover a files-only pair, valid registration,
conflicting and unreadable mappings, and invalid service settings. They
check that refusal precedes placement, uninstaller registration and the
NDIS level write. Binding a converted KMDF adapter through the registered
library remains a clean-guest reading (section 11).

### 9.4 The converter on Server 2003 x86, XP x64 and Server 2003 x64

For the amd64 change to this section, see [the amendment](#13-amendment-own-kmdf-for-the-amd64-row).

**Status:** agreed: the maintainers asked for these targets in v1.3.
User-visible strings are drafts.

`/WKN6` also accepts `/os ws03 /arch x86`, `/os xp /arch x64` and
`/os ws03 /arch x64`. Server 2003 x86 takes the XP x86 binding unchanged,
the KMDF closure kept; its converted INF differs from XP x86's only in its
first comment line. On the two x64 targets section 9.1 applies with these
differences:

- **Selection.** The `NTamd64` models and install sections, the `.amd64`
  `SourceDisksNames` and `SourceDisksFiles`, and only the x64 files. An
  INF with no `NTamd64` models is left out, as in any x64 conversion; a
  package with none is refused and nothing is written.
- **Image.** A PE32+ x64 image (machine `0x8664`) importing
  `ndis.sys!NdisMRegisterMiniportDriver`; any other image is refused. The
  names, the service form (`ServiceBinary=%12%\<loader copy>`, the x64
  loader copied from the running system, `WkNdis6Image`, `WkNdis6Conversion`,
  `WkNdis6Loader`, `WkNdis6LoaderSha256`) and the refusals are those of x86.
- **KMDF.** Dropped by record 0111's rule W14, not kept: `.Wdf`,
  `KmdfService`, `KmdfLibraryVersion`, Microsoft's coinstaller registration
  and copy rows, and the DLL. The child Setup places the amd64 pair WKN6
  binds through (section 9.3); beside it Microsoft's `WdfCoInstaller01009`
  failed every device install with `0xF00D` on XP x64 and Server 2003 x64,
  and the same INF without the coinstaller bound and started (lane readings
  of the RTL8157 model and the real T2UB with a hand-made INF of this form).
  A vendor's own coinstaller is kept.
- **Report.** Each change, then the step: choose the INF with Have Disk.
  `DESKTOP\WPA\SETUP.EXE` with NDIS 6.20 (Windows 7) is run before converting,
  since the converter copies the loader it placed.

x86 output was unchanged byte for byte by these targets: the host tests and a comparison of
the converter before and after over the Realtek T2UB and RTL8157 Windows 7
packages for Windows 2000, XP, Server 2003, NT 4.0 and Me, with and without
`/WKN6`. That comparison was taken before question 916's loader copy, which
changes every `/WKN6` output on every target. The host tests cover Server 2003 x86 and both x64 targets, the coinstaller removal,
a vendor coinstaller kept beside it, and the refusals. The guest readings
of converted packages passed (`docs/testing/ndis6-x64-readings.md`, section 4).

### 9.5 Server 2003 x86 and the service packs

**Status:** the maintainers' request: NDIS 6.20 on Windows Server 2003 x86
in v1.3, and the rows taken by Windows version and bitness alone, any
service pack (maintainers). User-visible strings are drafts.

Server 2003 x86 was left out by the child's platform test alone, which had
no row for NT 5.2 on an x86 processor. The route C image was already the
one for both systems: `WKN6XP/WKN6.SYS`'s import list is held to the
`xp-x86` and `w2k3-x86` catalogs (`scripts/imports/wkn6xp-wkn6.sys.allow`),
its start accepts a native `NdisGetVersion` from 5.1 up to but not
including 6.0, so Server 2003 SP2's 5.2 is taken, and record 0122's
Server 2003 SP2 x86 proof readings ran it. The x86 own `WDFLDR.SYS`
imports only names the `xp-x86` and `w2k3-x86` catalogs hold, which its
import list now names (`scripts/imports/wdfldr.sys.allow`). So Server 2003 x86 takes
the XP x86 row: the same payload, the same identities and the same KMDF
prerequisite placed by hand (section 9.3); the converter's Server 2003
x86 target takes the XP x86 binding (section 9.4).

`Wkn6Platform` reads the version (`CurrentVersion`) and the native
processor architecture and no service pack: 5.0 on x86 is the Windows
2000 row, 5.1 and 5.2 on x86 the XP x86 row, and 5.2 on AMD64 the x64 row.
Readings exist only for Windows 2000 SP4, XP SP3, Server 2003 SP2 x86 and
the x64 editions at SP2; earlier service packs are unread. On Server 2003
SP2 x86 the Setup readings are on an emulated RTL8157 adapter (below), and
the real T2UB was read with a hand-made INF
(`docs/testing/native-wifi-readings.md`); a real-T2UB reading through the
converter is not claimed. A kernel or
NDIS name that the kit's own images or a vendor image needs and that an
earlier service pack lacks leaves
the import unresolved: the image is refused, the driver fails to load and
the adapter does not start, as for any unresolved import (record 0089).
The x86 table's guard of `MmGetSystemRoutineAddress`
(`kernel/wkw120ask.h`) is generated from Windows 2000's catalogs; XP
before SP3 and Server 2003 RTM have the same search fault, fixed in XP SP3
and Server 2003 SP1. Release 2 task 6.36
reads the earlier service packs.

Host checks: `tests/test-check-nsis.py` holds the four rows and evaluates
them for every version and architecture, with no `CSDVersion` read, and
`ndis_package.py` catches a dropped Server 2003 x86 row, that row
selecting the x64 image, and a service pack test put back on the XP row.
Guest readings on Server 2003 SP2 x86: Setup with the hand-placed pair,
the emulated RTL8157 package converted for the Server 2003 x86 target
binding, DHCP and pings, the refused removal while bound, device removal
and a clean uninstall after the restart passed. The T2UB was read on
Server 2003 SP2 x86 with a hand-made INF; a real-T2UB reading through the
converter is not claimed.

## 10. What the user sees

- **Reported levels:** "NDIS 6.20 (Windows 7)" below NDIS 5.0, enabled with the NDIS layer on Windows 95 and NT 3.1 to 4.0, hidden on the other route A installer targets; "(current)" in maintenance when 6.20 is the saved level (or, where an existing `WDMHOST` service keeps its own levels, when the kit's record names a placed layer).
- **When the layer is already there and not the kit's** (drafts): DESKTOP "WKNDIS6.SYS is already at PATH. NDIS 6.20 was not installed. Remove that file, or choose NDIS 5.0 or 5.1."; NT3 wizard "WKNDIS6.SYS is already in the system's DRIVERS folder. Remove it, or choose NDIS 5.0 or 5.1, then run Setup again."
- **When the record or the layer cannot be settled** (drafts): DESKTOP maintenance "WKNDIS6.SYS at PATH could not be checked or deleted, perhaps because it is in use. The level was saved and the kit's record of the file was kept. Restart Windows, then run Setup again."; DESKTOP uninstall "WKNDIS6.SYS at PATH could not be checked or deleted, perhaps because it is in use. The installation record was kept. Restart Windows, then remove the kit again."; with 6.20 chosen on a first installation on Windows 95 over an `NdisMaxLevel` entry of another level that Setup did not write, "SYSTEM.INI NdisMaxLevel=VALUE keeps NDIS below 6.20. Remove that entry, or choose NDIS 5.0 or 5.1, then run Setup again."; Uninstall on Windows 95, "Uninstall could not remove the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry." and "Uninstall could not read the kit's record of the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."; NT3 wizard "Setup could not check WKNDIS6.SYS in the system's DRIVERS folder against the kit's record of it, NDIS\NDIS620.ID in the kit's folder. Check that both can be read, then retry.", "WKNDIS6.SYS in the system's DRIVERS folder is in use. Restart Windows, then run Setup again." and "Setup could not save the reported levels, and WKNDIS6.SYS in the system's DRIVERS folder is in use. Restart Windows, then run Setup again."; with a file at the staged name that no record names, DESKTOP "PATH is not the kit's. NDIS 6.20 was not installed. Remove that file, or choose NDIS 5.0 or 5.1." and the NT3 wizard "NDIS\WKNDIS6.NEW in the kit's folder is not the kit's. Remove it, or choose NDIS 5.0 or 5.1, then run Setup again."
- **WDM on Windows 95** (draft): the WDM note of the levels page adds "With NDIS 6.20, Setup reports WDM 6.00 in place of 1.00." (section 6); with a `SYSTEM.INI` ceiling below 1.20 (draft): "SYSTEM.INI WdmMaxLevel=VALUE keeps WDM below 1.20, which NDIS 6.20 needs. Remove that entry, or choose NDIS 5.0 or 5.1, then run Setup again."
- The route A note to add an adapter is the NDIS layer's. The XP child uses its own draft component and refusal wording (section 9).

`docs/using/install.md` and `docs/using/ndis.md` say this for the user; the `fragments/ndis6` draft of `install.md`, which described a separate box, is replaced by them.

## 11. What is tested, and how

For the amd64 change to this section, see [the amendment](#13-amendment-own-kmdf-for-the-amd64-row).

- **Host:** `setup_levels_test` (the generated table's third level, `0x614`; the switch and its refusals; a greyed state refuses it; the WPA offer does not follow it); `install_rollback_ndis_test`, `install_rollback_wpa_test` and `install_maintenance_test` (the NT3 wizard: placement with its record and uninstall, no layer without the choice, a foreign layer kept and refused, a layer replaced after placement kept by Uninstall, a failed move, roll-back and uninstall with the layer in use, a move whose placed record and clean-up both fail proved the kit's by Uninstall, a copy of the same bytes appearing in the layer's place during a failed move kept, a layer changed between the move and its check not recorded, a record that cannot be read kept with the layer, a replacement put in the layer's place after Uninstall's check kept, a layer in use whose move back fails recorded at its private name and removed by the retry, a layer whose attributes cannot be read not taken for missing, a record with a NUL not the kit's, a staged copy written short deleted through the handle that wrote it and the next Setup succeeding, one whose deletion fails kept under a discarding record in the kit's form and deleted by Uninstall, a staged copy replaced after its write neither recorded nor moved, its staged name deleted, and Setup, Setup whose move fails so that its clean-up runs, and Uninstall each stopped after every one of its steps on the layer's names in turn (a file made, written, moved or deleted, as a killed process leaves it), Uninstall then leaving nothing of the kit's and the next Setup placing the layer, and Setup and Uninstall with each flush of the record failing in turn, before the move over the record and after it, the failed Setup taking back all it made and the failed Uninstall finished by its retry; in maintenance a failed save of 6.20 and of 5.1 each taken back and retried, a failed write of the approximate choice leaving 5.1 saved, a layer in use after 5.1 is saved, a replaced layer refused, a pending record whose move was or was not made, a staged copy still there making a copy of the same bytes in the layer's place not the kit's, a staged name holding another file kept with 6.20 refused while it is there, a file at the private name that no record names keeping the layer and its record, records naming a temporary name, a pattern or the other state's scratch name deleting nothing, a record's next version left by a stopped run deleted and another file there (other text, or the header followed by what no record holds) kept with the removal stopped while it is there, a first record write whose move and clean-up deletion both fail keeping the kit for Uninstall, a next version that cannot be read stopping Uninstall with the kit kept, a size with a leading zero not the kit's, a removal stopped with the layer at its private name put back, one whose private name is gone settled by the layer's path, another file at the private name keeping the record, the old fixed staging name left alone, a staged copy that cannot be deleted kept under a discarding record that names no layer and deleted by the retry, a discarding record whose copy is gone proving nothing in the layer's place, a discarding record whose staged name holds a part-written copy deleting it and then the record, a layer put back from its private name and replaced there first kept and not recorded, and removing then adding the NDIS layer again resetting 6.20; SHA-256 against digests computed apart at the padding's boundaries); `setup_level_policy_test.py` (`levels.json`, the gate and the generated includes); `setup_desktop_policy_test.py` (the level switch on route A and its refusals elsewhere, and the WDM raise on Windows 95, in the compiled policy program; NT 4.0 maintenance reading the saved level, the placed layer only where the service keeps its own levels and only while it is the one recorded, and a 6.20 left saved without the NDIS layer not carried over; and `desktop.nsi`'s NDIS 6.20 functions, the NDIS section's placement, the production `SaveMaintenanceLevels`, the add-on result section and `.onInstFailed` compiled and run in 161 cases: a staged payload that cannot be flushed leaving the discarding record and a moved payload that cannot be flushed leaving the pending record; a record that cannot be flushed before the staged name is made, before the move into the layer's place and before the move to the private name (on NT 4.0 and Windows 95) each failing the step, the step not made, and the next run or the retry settling what is left; on Windows 95 a changed record of the `SYSTEM.INI` entry that cannot be flushed put back as it was and a new one deleted, the entry unwritten; a file too large to hash in the layer's place kept and its record forgotten; a Windows 95 maintenance with 6.20 over an unowned 6.20 entry writing nothing and Uninstall keeping the entry; a placement, a placement whose placed record cannot be written so that its clean-up runs, a placement whose staged copy is changed and whose clean-up cannot rewrite the record, and the uninstaller's removal, on NT 4.0 and Windows 95, each stopped after every one of its steps in turn (every file made, written, moved or deleted and every record value written or deleted), the uninstaller's removal then leaving no file of the kit's and no record and the next placement succeeding; placement, keeping, refusal, a replaced layer, pending records, a staged copy still there making the same bytes in the layer's place not the kit's, and kept with a record that cannot be deleted, a pending record naming no staged copy, staged names outside the kit's folder, of another form or with a wildcard, a staged name holding another file kept with 6.20 refused while it is there, a file at the staged name or at the private name that no record names neither written over nor deleted, a layer changed between the move and its check, unreadable record values, the level shown, a failed write of the record before and after the move with a failed clean-up, failed saves in both directions and their retries, 6.20 written again over a saved 6.20 whose layer is gone, Windows 95's record and entry each failing, the Windows 95 ceiling, a layer in use, the uninstaller's private name and move back of a layer in use with its record kept, a failed move back put right by the next run, a second clean-up keeping the first removal's record of a parked layer, a removal stopped before or after its move, a removing record naming another name forgotten with no file touched, another file at the private name keeping the record, a replacement put in the layer's place after its check kept by the uninstaller and by 5.1, and the kept record, the level reset with its values unreadable, a staged copy changed after it is written neither recorded nor moved, its staged name deleted, a clean-up stopped between the record of the private name and the state leaving the pending record as it was, a stopped removal read from its private name and not from a staged name recorded beside it, a staged copy whose move was not made that cannot be deleted kept at its own name, never moved, under a record marked 4 that names no layer and deleted by the next run, a placement stopped before its copy is written, one stopped while it is written and one stopped once it is written each recorded as a copy not moved and its staged name deleted by the next run, whatever it holds, a file put back from the private name checked before it is recorded, Windows 95's check at the private name sharing nothing, the first installation's Windows 95 refusal over another `NdisMaxLevel` entry run as Setup has it, the marker of a `SYSTEM.INI` entry already gone taken by the retry and kept beside an entry of another level, the Windows 95 Uninstall's removal of the entry as the Uninstall section has it (the entry of the text recorded deleted and then the record, a retry after a stop between the two taking the record and keeping an entry of another text written since, an entry of another text or with no record kept, and a record or `SYSTEM.INI` that cannot be read, or an entry that cannot be deleted, stopping it with the record kept, and a record naming both texts of a change in progress taking an entry of either and keeping an entry holding the joined text), a Windows 95 maintenance from 6.20 to 5.1 stopped once the record names both texts leaving the 6.20 entry to the component's removal, a discarding record whose identity is not of the kit's form deleting nothing, and the production record reader run against a registry key of the current user's: a REG_DWORD and a REG_SZ read, each of the other type, a REG_DWORD of eight and of two bytes, a string with a NUL inside and an absent value read as none, each fixture's write and type checked); `check_nsis.py` (every `NdisMaxLevel` operation of the compiled installers, the reset's among them); `ndis_package.py` (the placement, records and removals of both installers, and each record write a file step depends on flushed before that step, with altered copies each caught). All under `make -C src check`. `check_nsis.py` on a build checks that the layer packed is the build's.
- **Guest (task 6.25-R, emulator readings):** NT 4.0, DESKTOP Setup `/S /NDIS /NDISLEVEL=6.20`: `WKNDIS6.SYS` in `System32\Drivers` with its record, `NdisMaxLevel` 0x614; an NDIS 6.20 driver bound with `HOSTCTL ndis6 image` (the Intel `E1G60I32.SYS` of record 0112 on QEMU `e1000`) taking DHCP and pings, `NdisGetVersion` read as 6.20; maintenance back to 5.1 takes the layer away; uninstall. NT 3.51 the same through the NT3 wizard. Windows 95 OSR2 with the test miniport of record 0085 on `usb-net`. Windows 2000 SP4 x86 (route B) and XP SP3 x86 (route C) need installer and converted-package guest readings after section 9 items (2) and (3) are built. The loader build and import lists are already in the tree.
  - **Read on the kit of `c2ac645d1` (QEMU):** Windows XP SP3 refused `/S /NDISLEVEL=6.20` with and without `/WPA`, with exit 2 and no files, keys or services left (`xpsp3-decline-c2ac`). Windows 2000 SP4 refused `/S /NDIS /NDISLEVEL=6.20` with exit 2 and left nothing. Plain `/S /NDIS` installed the NDIS layer, and Uninstall removed it cleanly (`w2ksp4-decline-c2ac`). In a single Windows 95 OSR2 reading, a cut 40 seconds into Setup kept the staged `NDIS\WKNDIS6.NEW` under a record that named it, as section 3 allows. Uninstall removed the staged copy and its record, and the next Setup placed the layer. The harness reported one failure because it expected the staged name to be gone immediately after the cut (`w95osr2-cut40-c2ac`).
  - **Read on the kit of `2a535a7cf` (QEMU, zip 08e1b206):** NT 4.0, `/S /NDIS /NDISLEVEL=6.20` twice: the layer in `System32\Drivers` with `Ndis620` 2 and the payload's identity, each Uninstall leaving no file and no record (`nt40-normal`, 12 of 12). NT 4.0 cut 8 s after the launch: files, receipt, uninstaller and entry kept, the layer in place under a pending record; Uninstall left nothing, the next Setup placed the layer, Uninstall left nothing (`nt40-cut8`, 10 of 10; the rig did not check whether Setup was still running). Windows 95 OSR2 cut at 40 s, inside the NDIS section: the staged `NDIS\WKNDIS6.NEW` under a record marked 4 that names it; Uninstall left nothing, the next Setup placed the layer and saved 6.20, Uninstall left nothing (`w95osr2-cut40`, 10 of 10).
  - **Not read:** NT 3.x through the wizard. Setup run again, without Uninstall, over what a cut leaves. Cuts before and after the placed record's flush and during removal. A post-return cut with the placed record and WDMHOST `NdisMaxLevel` both read back. Repair with the kit's WDMHOST and WKNDIS files and 6.00 or 6.20 selected, and repair with the parent image missing but the translators present. A failed first installation on a guest. A normal XP WPA installation on this build. An NDIS 6.20 driver bound and passing traffic after Setup places the layer. Directory-entry durability of the move.
  - **Repair (record 0031) and 6.20:** Setup verifies ownership of a retained WDMHOST service and compares its image with the kit before applying WDM 6.00 or NDIS 6.20. A missing owned host image is restored during repair. A retained `WKNDIS.SYS` and its translator files must match the kit for NDIS 6.20. If the parent image is missing, Setup retains each byte-identical translator and refuses a different file at that destination. A guest reading of repair with NDIS 6.20 selected and the translators present is owed, including repair with the parent image missing. Repair with WDM 6.00 selected is also owed.
- **Route C host checks.** The recorded `infconv_test` run passed 571 checks
  after the converter change. It covers XP and Windows 2000 x86 output,
  native conversion controls, rejection cases, byte-identical vendor copies,
  and the virtual Wi-Fi and KMDF closure. Both Open Watcom converter builds
  passed `imports-infconv` against their existing lists. Setup adds checks in
  `tests/test-check-nsis.py` for the XP refusal, level and placement ordering,
  removal guard and retry paths, and the embedded XP image. `check_nsis.py`,
  `check_release.py` and the package import audit check the payload and child.
- **Read on the unsigned TEST kit of `88232272f` (QEMU, zip `520cfeeb`, `DESKTOP/WPA/SETUP.EXE` `2e28dc76`, embedded `WKN6.SYS` `3f1a6628`, own `WDFLDR.SYS` `bb2f7a16` and `WDF01000.SYS` `97817831`), Windows XP SP3 x86:**
  - With the own pair placed and `WkWdf01000` absent, `/S /NDISLEVEL=6.20` exited 2, logged the registration refusal and left no layer file, key or service.
  - With the service registered as section 9.3 says, Setup placed `WKN6.SYS` with `NdisMaxLevel` 0x614 and its uninstall entry.
  - The Intel e1000 package converted with `/WKN6` bound and took DHCP and pings.
  - Uninstall refused while the adapter was registered. After the adapter was removed and Windows restarted, the silent Uninstall removed the layer, the proven orphan service, its vendor copy and its Event Log source (`ndis6csetup-xp-e1000-r12`).
  - The same through the interactive child (`ndis6csetup-xp-wizard-r12`).
  - The USB test fixture on the stock carrier, hosted `NdisGetVersion` 0x00060014 (`ndis6csetup-xp-usb-fixture-r12`).
  - The MT7612U package (`netr28u.inf`), on an instrumented face carrier swapped in for the reading: join, DHCP 10.0.2.15 and an echo reply from 10.0.2.2 under Slirp `restrict=on`, then stock carrier restored and cleanup (`ndis6csetup-xp-mt7612u-r12`).
  - Not read: the real T2UB; a power cut during placement or removal; Windows 2000, Server 2003 and x64.
  - Not read: the face-on release `WKN6XP/WKN6.SYS` that v1.3 builds, as embedded in the child after the fold.
- **XP SP3 x86 clean guest (route C, remaining).** Install the matching own KMDF
  pair, register the library as in section 9.3, and select NDIS 6.20 in the child. Read SetupAPI accepting the
  `/WKN6` INF's associated service against its own loader copy (question 916),
  two different converted adapters running together, and the ordinary PnP signing prompt.
  Check that SCM treats the configuration-only `WDMHOST` key as no service,
  through reboot and uninstall, with the level reader seeing `0x614` while
  installed. Read the loader binding to the KMDF pair and a converted
  KMDF adapter starting with the retained metadata. Read the reported level
  and traffic, both independent component selections and failure recovery,
  and guarded removal with a stopped adapter service still registered.
- **T2UB Wi-Fi (owed).** On the clean XP SP3 x86 path, use the TP-Link Archer
  T2UB Nano and a route C build with the Native 802.11 face (record 0115).
  Read binding, scan, open and WPA2-PSK joins, DHCP and traffic. The plain
  Setup payload does not by itself establish Native 802.11 support.
- **Windows 2000 SP4 x86.** Read route B Setup with and without the KMDF
  pair, then bind a converted adapter, check the reported layer level and
  remove both the adapter and component.
- **XP x64 SP2 and Server 2003 x64 SP2.** From a clean system with no
  pair, run only the kit's Setup and read the pair and registration it
  places, `WKN6.SYS`'s placement, the carrier loading through the pair it
  placed, the refusal to uninstall while an adapter is bound, and a clean
  Uninstall that takes back the pair and registration. Read the refusals
  beside a foreign `WDFLDR.SYS` and beside a marker of DESKTOP's own
  route, each leaving the system unchanged, and that a pair provisioned
  by hand is reused and left by Uninstall.
- **Own amd64 pair loaded natively.** The pair the child placed in the
  native `System32\Drivers` is read as loaded, through WkWdf01000 and with
  no Microsoft registration, on the real T2UB on XP x64. The Wi-Fi
  lifecycle passed through it, native and RDC. The usb-rtl8157 QEMU model
  was read on XP x64 and Server 2003 x64 with DHCP and pings (emulator
  readings). Each install
  used an INF of the converter's x64 form made by hand, without the
  Microsoft coinstaller (sections 9.3 and 9.4;
  `docs/testing/ndis6-x64-readings.md`, section 3). The real T2UB was read on
  Server 2003 x64 and XP x64 with hand-made INFs
  (`docs/testing/native-wifi-readings.md`); a real-T2UB reading through the
  converter is not claimed. Readings of INFs the converter itself made, with
  Uninstall's removal, which needs the converter's `WkNdis6Conversion` mark
  the hand-made INFs lack, passed on XP x64 and Server 2003 x64
  (`docs/testing/ndis6-x64-readings.md`, section 4).
- **Installer host checks (x64 row).** The NSIS transaction tests
  (`tests/test-check-nsis.py`) run the plan, the rollback order and the
  take-back with the platform calls (file identity, registry state,
  placement, service creation and deletion) stubbed at the call; the file
  and service calls themselves are read on the guests: a clean system, an exact pair
  reused, every own-route marker and an unreadable one, foreign files,
  stages, mappings and registrations, the order of placement after the
  retry record, rollback after each failing step taking back only that
  run's files, a file in use keeping its record and the service, and
  removal after the carrier.
- **xHCI98:** not affected; it has no NDIS layer and no Setup choice of the kind.

## 12. Questions

Question 1041 records the earlier amd64 provisioning decision. See [the amendment](#13-amendment-own-kmdf-for-the-amd64-row) for the current route.

- **900.** The form of the choice: (a) a third radio, "NDIS 6.20 (Windows 7)", in the NDIS level group; (b) a check box beside the level radios. **Recommended: (a)**: the choice selects the reported level, so it excludes 5.0 and 5.1 as they exclude each other; a box would leave a 5.x radio selected that no longer applies; it keeps what question 730 decided (chosen on its own, never by default, the NDIS component's states and readings unchanged). **Answered** (maintainers): (a), the third radio "NDIS 6.20 (Windows 7)".
- **901.** Where it is offered: (a) route A only (Windows 95, NT 3.1 to 4.0), greyed and hidden elsewhere until the route's image is in the kit; (b) everywhere, refused at install time where no route is. **Recommended: (a)**. Decided, delegated.
- **902.** How a Windows 7 package is bound: (a) route A by the existing `HOSTCTL ndis6 image`, route C by an INF rewrite of the RDC INF Converter; (b) adoption of an installed service on both, as `ndis51`. **Recommended: (a)**: route A's systems cannot run the vendor INF and have no earlier binding; XP installs a device by its INF and has nothing to adopt. Decided, delegated.
- **903.** The switch: (a) `/NDISLEVEL=6.20`; (b) a new `/NDIS6` or `/NDIS620`. **Recommended: (a)** (section 7). Decided, delegated.
- **904.** A `WKNDIS6.SYS` already in its place that is not the kit's: (a) refused, never replaced or removed; (b) taken. **Recommended: (a)**, as question 295 for `WKNDIS.SYS`. Decided, delegated.
- **905.** The WPA box with 6.20: (a) its own rule, untouched by the level; (b) ticked with 6.20. **Recommended: (a)** (section 6). Decided, delegated.
- **907.** What the NDIS 5 host tells NDIS 5 drivers when NDIS 6.20 is chosen: (a) 5.1, the most it serves, the NDIS 6 level going to the layer alone; (b) 6.20, the shared level, as Windows 7 tells NDIS 5 miniports. **Recommended: (a)** (section 4): (b) can send an NDIS 5 driver down an NDIS 6 branch the host cannot serve. It reads question 735's "every driver we serve" as every driver at the level it is served at. Decided, delegated.
- **908.** NDIS 6.20 and the WDM level on Windows 95: (a) Setup raises a WDM 1.00 choice to WDM 6.0 (approximate) with 6.20, a choice of 1.20 or 6.0 standing, and says so on the levels page; (b) Setup refuses 6.20 below WDM 1.20; (c) Setup only warns. **Recommended: (a)** (section 6): the drivers the layer exists for import those names, a refusal sends the user back to find the WDM choice, and a warning leaves a driver that cannot load. Decided, delegated.
- **909.** A record write that a file step depends on, made durable before the step (a Windows 95 power cut kept a staged copy and lost its registry record): (a) DESKTOP flushes the uninstall key (`RegFlushKey`) after each such write and the NT3 wizard flushes its record file (`FlushFileBuffers`) before and after the move over the record; (b) a file made first and recorded after, taken as foreign until recorded; (c) left as it is. **Recommended: (a)** (section 3, "The record on the disk before the file"): (b) reverses the order every settling rule rests on, and (c) leaves a file no record names after a power cut, which Uninstall leaves and every later Setup refuses. Decided, delegated.
- **906.** Route C in Setup now: (a) staged in this record, built when `WKN6.SYS` is in the kit; (b) written now behind its presence. **Recommended: (a)** (section 9). Decided, delegated.

- **916. SetupAPI and the shared loader.** (a) Read a clean XP SP3 x86 install using the adapter INF's `ServiceBinary` pointing to the preplaced `WKN6.SYS`, with no adapter copy directive for the loader. (b) Give each adapter package a loader copy if the preplaced-image form is rejected. **Recommended: (a)**. It preserves Setup's sole ownership of the shared image and reads the ordinary unsigned-package prompt. **Decided: (b)**, by main on the maintainers' standing instruction to take the recommended course while they are away, (a) having been disproved: with one converted adapter running, a second, different converted package pointing at the same `WKN6.SYS` failed with Code 38 on XP x64 (`x64kmdf-xp64-auto-r2`), because Windows loads one image file for one service only. Section 9.1 gives the per-package loader name, its source and its removal.
- **917. Configuration-only WDMHOST key.** (a) On a clean XP guest verify SCM continues to report no `WDMHOST` service after placement and reboot, and verify the level reader and removal. (b) Move the setting and its reader to a separate key. **Recommended: (a)**. It uses the current reader and tests the SCM assumption before release. **Pending maintainers.**
- **918. KMDF prerequisite and binding.** (a) Read the preinstalled matching RDC WinWDM pair binding to the loader and a converted KMDF adapter with its retained closure. (b) Add KMDF provisioning to the XP child. **Recommended: (a)**. It reads the existing identity check and keeps provisioning separate until there is evidence for changing it. **Pending maintainers.**
- **919. T2UB Wi-Fi.** (a) Read the T2UB on clean XP SP3 x86 with the Native 802.11 route C build and the converted adapter package. (b) Close the lane on the Ethernet and converter readings alone. **Recommended: (a)**. Only the Wi-Fi reading exercises scan, association, keys and traffic through the converted package. **Pending maintainers.**
- **920. Windows 2000 route B.** (a) Revisit DESKTOP integration, including `/NDIS` and `/REMOVE-NDIS`, and its own SP4 x86 guest reading after the XP reading. (b) Offer it alongside XP on the strength of offline converter output. **Recommended: (a)**. The native NDIS 5.0 path needs separate placement, binding and removal evidence and must keep its native reporting setting independent. **Pending maintainers.**
- **921. Release use and wording.** (a) Keep the new component and converter wording in draft and decide release use after the clean-guest readings. (b) Approve release use from the host checks. **Recommended: (a)**. Host checks cannot read the target system's installation and binding behaviour. **Pending maintainers.**
- **1040. The x64 row's KMDF pair.** (a) Pin the kit's amd64 own pair, built
  as `build/wdfldr-wdk/amd64/WDFLDR.SYS` and `build/kmdf/amd64/WDF01000.SYS`
  and shipped in `KMDF/amd64/`, provisioned by hand as in section 9.3, and
  check it as the x86 rows check theirs. (b) Keep the x64 row refusing
  until a separate x64 provisioning step exists. (c) Have the child accept
  the own-route registration DESKTOP's own KMDF option makes (integration
  work, later). **Recommended: (a)**. The build produces the pair and the
  kit ships it in `KMDF/amd64/`.
  **Decided: (a)**, taken on the recommended option while the maintainers
  were away. The hand-provisioning step is replaced by question 1041.
- **1041. Who provisions the x64 row's pair.** (a) The child carries the
  pinned amd64 pair and places it, with WkWdf01000, when the system has
  neither, reuses an exact pair, refuses beside DESKTOP's own route and
  beside anything else at those names, and takes back only what it
  placed (section 9.2). (b) DESKTOP's own route loads its pair under the
  real module names, so the child's check accepts it. **Recommended:
  (a)**. The own route serves its clients through a private loader in
  carriers; `WKN6.SYS` imports `wdfldr.sys` through the system loader,
  which no renaming of a carrier, service or driver object reaches, so
  (b) changes the own route's loader, lifecycle and adopted-client
  binding and cannot be proven on a guest at once. (a) changes only the
  child, reuses its placement transaction and is host-tested and read on
  both systems. A system that keeps the own route cannot use the x64 row
  until that route is removed. **Decided: (a)**, taken on the recommended
  option while the maintainers were away (independent second opinion
  agreeing).

## 13. Amendment: own KMDF for the amd64 row

**Status:** proposed, pending independent agreement under the maintainers'
blanket decision. Draft wording for the maintainers.

This amendment supersedes the amd64 placement and coexistence rules in
sections 9.2 and 9.3 and the provisioning decision in question 1041.
The kit continues to ship the amd64 pair in KMDF/amd64/ for DESKTOP Setup.
The WPA child carries and pins WKN6.SYS and its identity, with neither
framework image nor framework identity. Release staging requires all
three WKN6 payloads, rejects the old amd64 KMDF selection and checks that
the child carries and pins neither member of the kit's amd64 pair. The
x86 rows require the native pair and now also refuse any present or
unreadable own-route signal (section 9.3).

On XP x64 and Server 2003 x64, DESKTOP Setup automatically selects the
own KMDF for NDIS 6.20, in interactive Setup and with /S /NDISLEVEL=6.20
(record 0111, section 15). An explicit silent choice of another KMDF
route or /REMOVE-KMDF alongside NDIS 6.20 is refused with exit 2 before
changes. Both interactive and silent DESKTOP Setup also exit 2 before
installation if the kit has a Microsoft KMDF route installed or pending.
This includes a Microsoft cleanup record. A pending own install is
recognized by its own receipt and can resume. When started directly,
the amd64 child needs the installed own KMDF and its owner and
boot-publisher registration. It refuses with exit 2 before placement
if that prerequisite is missing. The child creates
no WkWdf01000 library service and places neither native-name framework
file in System32\Drivers. Restart Windows to capture the own pair before
using NDIS 6.20. On successful installation the child returns 3010
for the pending restart and DESKTOP flags the restart. A native Microsoft
KMDF installation is left untouched.

The converter in section 9.4 still drops Microsoft's KMDF coinstaller
rows and DLL on both x64 targets. The converted driver's WDF loader
imports are served by the own boot pair through WKN6.SYS (record 0101,
amendment). An unavailable own boot pair refuses the vendor bind. There
is no native fallback.

Remove the converted adapters and NDIS 6.20 before removing the own
KMDF. A direct request to remove the own KMDF while NDIS 6.20 is still
installed or its removal awaits a restart is refused with exit 2.
Removing the whole kit removes the child's WPA and NDIS 6.20 components
before the framework.

The amd64 readings in section 11 describe the former child-placed pair.
The planned readings for this amendment cover combined and staged
installs, restart and boot selection, two concurrent clients, adapter
traffic, explicit-decline, installed-route and removal refusals, and
an existing native Microsoft pair on XP x64 SP2 and Server 2003 x64 SP2. See
[NDIS 6 x64 readings](../testing/ndis6-x64-readings.md#planned-readings) and
[own KMDF x64 readings](../testing/kmdf-own-framework-x64.md#planned-readings).
