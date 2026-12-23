# 0095 - Recovering a standalone WKWDFX installation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing. An independent review asked for it (standalone install could leave a truncated image, a mixed framework pair, or backups with no ownership record after an interruption); the design follows that review's fix, decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done").

**Amended** by record [0180](0180-microsoft-kmdf-pair-ends-on-9x.md): on Windows 95, 98 and Me the install and its flat layout (section 6) are gone; removal, verification and recovery stay there, and Setup and the uninstaller retire an earlier pair with `WKWDFX /SETUP retire9x`.

This extends the KMDF file placement work in design record 0086, section 11.
Before it, standalone `WKWDFX install` wrote each framework file in place
and wrote the ownership marker after the files and the routing values. An
interruption during a write could leave a truncated image; one between the
two files, a mixed pair with backups on disk and no record for `remove`.

## 1. The pending record

Before their first change, standalone install, remove and HOSTCTL extraction write the shared pending record `KmdfPending` and flush it:
the binary value `KmdfPending` beside the ownership marker. On Windows 95,
98 and Me the key is `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`.
On NT both records use `HKLM\System\CurrentControlSet\Control\WkWdf\Microsoft`.
Recovery can write service and integrity values from the journal, so NT
reads the protected journal and ownership marker exclusively. It holds the version, the kind (a standalone install, a remove, a pair extraction, or one of the two fixed KMDF 1.11 cabinet names), the state (prepared or committed), the destination folder, whether this attempt makes the folder, and for each of the two files the action (none, create or replace), whether a new backup of the original is made, and the SHA-256 of the file it replaces and of the new file. A version 3 byte that was unused records the artifact names preflight found free (section 3); older records carry no such reservation. It holds
both snapshots of the registry values: as found and as the attempt
writes them, the ownership marker last. Every path follows from the folder:
the file, its staged copy (`WKWD-LDR.NEW`, `WKWD-LIB.NEW`), the original
renamed aside (`WKWD-LDR.OLD`, `WKWD-LIB.OLD`), the kept backup
(`WKWD-LDR.BAK`, `WKWD-LIB.BAK`) and the folder's proof file
(`WKWD-DIR.OWN`). Version 2 adds the kind and the discard slot of section
2.2. Version 3 adds the Windows 9x image values (record 0084, question 716)
and stores registry snapshots at their recorded lengths. NT uses version 4,
which snapshots the entry RVA, image size and SHA-256 of each installed
image. WKWDFX writes these values before publishing the protected ownership
marker. WDMHOST refuses to load either Microsoft image while the protected
journal is present or unreadable. Version 1 and 2 journals decode into
the 9x version 3 form with their snapshots at their fixed legacy size, the
kind and discard slot of version 1 zero, and the four image slots empty.
The host test decodes both older journal versions and checks install and
remove recovery. It also checks that 9x removal deletes the RVA and size
values when the installed digests match a version 1 `KmdfFiles` ledger
(`src/qa/wkwdfx_test.c`).

On NT, WKWDFX and HOSTCTL extraction refuse to proceed if the legacy Software-hive `KmdfPending` is present or unreadable, because ordinary users could have written its snapshots. The protected
NT key accepts only version 4. For a leftover non-version-4 protected
journal, an administrator saves the journal and backs up the affected
files and registry values, then reconciles the interrupted operation by
restoring the previous consistent state or completing the intended changes
from known-good files and settings. Once the state is consistent, the
administrator deletes only the obsolete KmdfPending value from
HKLM\System\CurrentControlSet\Control\WkWdf\Microsoft and retries.
A legacy Software-hive journal requires the same manual reconciliation and
removal of the obsolete value from its Software key. A new
install can repair a matching legacy System-hive service registration
from the trusted source. It accepts the existing files only when their
digests match the supplied pair and leaves earlier files and backups
outside the scope of the new ownership record. It can recreate a missing
primary from the trusted pair and owns that newly created file. If no
protected ownership record exists, removal refuses an existing Wdf01000
ImagePath because it cannot establish ownership of the registration.
For a foreign registration, the administrator should use the owning
product's removal procedure. If the registration is orphaned, the
administrator should back up the service settings and remove the stale
registration after confirming that no driver depends on it. Use
WKWDFX install for repair only when the service points at the destination
library and the supplied trusted pair matches the existing files. To
repair a matching Setup registration, use the kit's KMDF folder as the
destination and /OWNER=WdmKit with the original source form
(/VERSION=1.9 /SOURCE=coinstaller or /VERSION=1.11 /SOURCE=folder).
Then retry Setup removal.

## 2. The order

Record (prepared); folder and proof file, when made; new backups; staged
copies, each written as a new file, flushed and read back against its
digest; publication by rename on the same volume: a created file is the
staged copy renamed to its name (never over an existing file), a replaced
file is first renamed aside and checked against its recorded digest, and
the staged copy then renamed in; the registry values, each key flushed,
the ownership marker last; the record rewritten as committed; the
renamed-aside originals deleted (only while they still hold the recorded
bytes); the record deleted. The commit point is the committed record. Before preparing it, install and extraction also require every new backup and directory proof name to be free. Extraction uses the same order with every registry row equal before and after, so it writes only the pending record; once extraction is committed and its destinations are verified, its temporary backups and directory proof are discarded.
A folder that appears between the check and its creation is someone
else's: the record is rewritten without it before the undo. A file that
replaces the original between its check and the rename is renamed back.
When the committed record cannot be written, the prepared one is written
again before any undo; if that fails too, nothing is undone and the next
run reads whichever record is on disk.

A rename that publishes or restores a file is made with `MoveFileExA` and
`MOVEFILE_WRITE_THROUGH`; only when that call is refused as unsupported
(invalid parameter, invalid function, not supported, not implemented) is
`MoveFileA` used, which carries no write-through request. After each
publication the destination file is flushed through a write handle opened
on its new name, and a flush that fails stops the attempt before the
committed record is written. The flush covers the file's data; where the
fallback rename was used, the directory entry's durability is only what the
system gives an ordinary rename. The design therefore relies on recovery,
not on every rename being on disk: a committed record that finds a
destination or a rename lost is repaired from the staged copy under the
rules of section 3 (or the record is kept and the path named).

### 2.1 Remove

`remove` is journaled the same way. Before its first change it writes a
remove record and flushes it: each file with its installed digest, the
original's digest and its backup name, and the routing values and the
ownership marker it will delete. Each original comes back from its verified backup through a staged copy, checked against its digest, and a rename (never by writing over the live file); recovery discards a partial staged copy at a name the remove record reserved and stages the backup again; the installed file is renamed aside first and
checked against its digest. The backups stay until every file is back.
The registry values go only after the files, the ownership marker last,
then the record.

Before it writes the remove record, `remove` checks each file it owns as
it is on disk. A file WKWDFX created that now holds other bytes is left
where it is and no longer owned (`Kept changed file PATH. WKWDFX no longer
owns it.`); the rest is removed as usual. A file WKWDFX replaced that holds
neither the installed bytes nor the original's stops the remove before
anything is written or changed: no remove record, no file and no registry
value touched, and the message names the file (`Removal refused for PATH.
Restore the installed or original file, or delete the file by hand, then
retry WKWDFX remove.`). Restoring the file, or deleting it by hand, lets
the next `remove` run; a replaced file that is absent, or still holds the
installed bytes, gets its original back from the backup, which is checked
against the original's digest before the record is written (a backup that
is missing or holds other bytes refuses the same way: `Removal requires a
verified original backup at PATH. Restore the original backup, then retry
WKWDFX remove.`). A live file or backup that cannot be read also refuses
before the record, naming it (`Cannot read PATH while checking KMDF
removal. Resolve the read error, then retry WKWDFX remove.`). Because no
record is written, a refused remove does not stop a
later `install` or `HOSTCTL kmdf extract`. A file that someone changes
after that check, while the remove runs, is still never deleted (every
step checks its digest), but it then blocks with the record and the backup
kept and the path named; until it is restored or deleted, `install`,
`remove` and `HOSTCTL kmdf extract` refuse and name `KmdfPending` and that
path (section 3).

On Windows 95, 98 and Me a remove that cannot tell from the installed
bytes that the image values beside `KmdfFiles` are its own leaves them; a
later standalone install accepts such values when their type and bytes are
exactly those it would write, and any other value there still refuses the
install without an ownership marker (as before, `/FORCE` is needed to
replace a file that differs). Such an install records no earlier state for
those values: like the values it wrote itself, a later remove deletes each
image value that is exactly what it would write for an image it recognises
from the installed file's bytes, and leaves any other (a changed value, or
one beside a file whose bytes it cannot tell as its own) as above.

On NT the protected binary ownership marker identifies each image's
metadata by its installed digest even when the file is missing or has
already been restored. Removal snapshots all six fields. For each image,
if the ledger supplies a hash and it matches the stored hash row, the
transaction deletes that image's hash, entry RVA and size together.
Otherwise the transaction keeps all three rows for that image. A registry
value changed after the snapshot is kept by the same snapshot comparison
used for the service values. If retained values block loading or a new
install, an administrator backs up the protected key and verifies which
installation owns the values. Restore the complete triplet for a verified
installation, or clear all three values for an orphaned image before
retrying.
Setup and its uninstaller call this operation with the same owner and
destination used for installation.

### 2.2 Discarding a file

A file is never deleted under its own name. Before it is renamed to a
scratch name `WKWRnnnn.TMP` in the same folder, the scratch name, the name
it came from and the digest it must hold are written into the record and
flushed. The scratch file is then deleted when it holds that digest, and
renamed back to its own name when it holds anything else.

## 3. Recovery

Under the same mutex, `WKWDFX install`, `WKWDFX remove` and `HOSTCTL kmdf extract` first look for the record; a command that cannot recover it stops and names `KmdfPending` and the blocking path or value. Extraction and its recovery use canonical local folders without reparse points.
A record that does not validate, or whose folder fails the destination
checks, is not acted on: the command stops and names the value.

- A recorded scratch name is handled first: the file under it is deleted
  when it holds the recorded digest and renamed back to its own name when
  it holds anything else; when both names are taken, both are kept and the
  record stays.
- Committed install: each destination is checked against the installed
  digest. A destination that holds it is flushed and kept. A destination
  that is absent, or holds the recorded prior bytes, is published again
  from its staged copy when that holds the installed digest. A destination
  that holds any other bytes (a conflicting file) is not overwritten, even
  when the staged copy is intact: the record is kept and the path named.
  A missing staged copy with a missing or mismatched destination keeps the
  record likewise. Then the renamed-aside originals and any staged copy
  left with the installed bytes are deleted and the record goes.
- Remove: recovery runs forward from the record (backups checked, originals
  staged and renamed in, cleanup of files, then the registry values, the
  ownership marker last). An installed file that was renamed aside comes
  back to its name when the publication is blocked, it holds the installed
  bytes and the name is free.
- Prepared: the attempt is undone in reverse. A registry value goes back to
  its first snapshot only while it still holds what the attempt wrote; any
  other value is someone else's and is kept. A created file goes only while
  it holds the new bytes; a different file there is kept. A replaced file
  is put back from its renamed-aside original: the new file there is
  deleted (only while it holds the new bytes) and the original renamed
  back; a file that is neither blocks, the original staying aside. Staged
  copies and new backups go only while they hold the recorded bytes. A
  folder the attempt made goes when its proof file is ours or already gone
  and the folder is empty. Then the record goes.

Ownership is decided by content, not by who wrote a file: a file at a
reserved name (a destination, a staged copy, a backup) that holds exactly
the bytes WKWDFX would have written is treated as WKWDFX's, so a
byte-identical file someone else put there in the window after the check
can be deleted. A folder the record says the attempt made is removed when
it is empty and its proof file is ours or gone, even if someone else made it
in the window after the prepared record and before the folder step; such a
folder is empty and has the destination's name. A remove claims the folder only when the proof file matched at its start.

A write stopped inside a tool-named artifact (a staged copy, a new backup,
the folder's proof file) leaves a partial file at a name the prepared record
reserved: preflight found the name free and recorded it before the record
was saved. Recovery discards such a file through the recorded scratch name
with the digest found, checks that digest again under the scratch name, and
restores changed bytes while giving up the reservation. This relies on the
recorded absence check and the shared mutex: an unrelated writer that
bypasses the mutex and creates a file at that name after preflight cannot be
told from the interrupted write. A live destination is still judged by
content alone.

Every step is checked against the disk and registry as found, so a recovery
that is itself interrupted is run again from the start with the same
result. Where recovery cannot finish it keeps the record, names the path or
value that blocks it, and `install` and `remove` refuse until it can. A
failure inside the install before the commit point runs the same undo from
the same record, so the live path and a later run cannot differ.

## 4. What stays as it was

The destination checks, the no-clobber publication, the /FORCE requirement
for changing a pre-existing file, the ownership marker's layout and the
earlier markers `remove` reads.

## 5. Tests and readings

`src/qa/wkwdfx_test.c` runs the real install sequence (`WkwdfxInstallRun`)
and the real remove sequence over a fake disk and registry, interrupted at
every step in turn, both for a fresh folder and for a replaced original;
a discard stopped between its rename and its delete or rename-back, for
our bytes and for someone else's; and a power cut that keeps the record
and loses a rename. Each interrupted state is
recovered, with the recovery itself interrupted at every step and run
again, and ends as before the attempt or, past the commit point, as after
it. After the first publication a foreign file put at the replaced name
blocks and keeps the record; just before the final marker a value changed
by someone else is kept. The host fixtures also stop inside the writes of
staged copies, new backups and the proof file, and stop pair and cabinet
extraction at every journaled step; the next extraction recovers and
completes without writing a registry row. The guest reading runs the standalone install and
remove on NT 3.1 to 4.0 with the tester's pair, and, with the test build
`WKWDFXT.EXE` (built by `src/mk/wkwdfx.mk`, never in a package; the
variable `WKWDFX_STOP=N` ends it with exit code 9 right after step N of
the host test's numbering), an install stopped after the prepared record,
after the first publication and after the committed record, and a remove
stopped after its first restore, each finished or undone by the next run.
The guest readings (`docs/testing/kmdf-nt-readings.md`, fifth and sixth
rounds) took those four stops on NT 3.1 (`kmdfnt2-nt31-9w-f1`,
`kmdfnt3-nt31-9w-f2`) and NT 4.0 (`kmdfnt2-nt40-11w-f1`,
`kmdfnt3-nt40-11w-f2`; the sixth round on this shared program, whose
committed stop is step 20): exit code 9 and the stop's own message each time,
each recovery returning 0, the install over two foreign files replacing both
only under `/FORCE`, and both foreign files equal to the originals after the
stopped remove was finished. The interrupted-install readings on NT 3.50 and
3.51 were not taken (the same code path, two systems read).

## 6. One copy

WKWDFX (`src/qa/wkwdfx/`, `src/qa/wkwdfx_test.c`, `src/mk/wkwdfx.mk`) is one
program with shared recovery code for Windows NT 3.1 to 4.0 and
Windows 95, 98 and Me. The Windows 9x image values of record 0084 are
written on Windows 9x and read by WKW120.VXD.
On Windows 95, 98 and Me the new file of each pair is the copy whose file
layout is its virtual layout (record 0084, section 3.2, question 719), made
from the source before the record is written, so the record's and
`KmdfFiles`' installed digests are those of the copy and recovery and
`remove` work on it unchanged; on Windows NT the new file is the source's
file as it is.

The copy rewrites the PE headers and section layout of Microsoft's files,
which `AGENTS.md` otherwise forbids ("patch no binary that is not this
project's own"). The maintainers allowed it as a limited exception
(maintainers: "Allow until own KMDF"): WKWDFX may rewrite only the local
copies it lays on the user's machine from the user's own coinstaller, and
those copies are never distributed. The exception holds until the
project's own KMDF, built from Microsoft's MIT-licensed WDF source (design
record 0101), serves Windows 95, 98 and Me; then the rewriting is removed
from WKWDFX. It has ended (maintainers: "End it, own KMDF only"; record
0180): WKWDFX lays no pair on these systems.
