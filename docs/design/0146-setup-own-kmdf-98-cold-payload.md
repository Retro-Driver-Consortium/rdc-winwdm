# 0146 - Setup stages the own KMDF cold payload on Windows 98 SE and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed (independent design review, with conditions that this revision meets). Amends record
[0101](0101-own-kmdf-framework.md), section 11, steps 7 and 9, for the
98 family, and replaces the closing paragraph of
`docs/using/kmdf-98-own-route.md`.

## 1. The decision

The maintainers put this in v1.3, and the cut waits for it. Setup stages
the own KMDF cold-map payload on Windows 98 Second Edition and Windows Me,
so that a vendor KMDF driver adopted through route B binds at its first
native start. The MT7612U (TP-Link T2UB) is the first such driver.

Without this record the cold route of record 0101 section 9 runs only
for a hand-staged guest. `WKW120.VXD` must be built with
`--kmdf-cold-build`, and the pair, the provider detector, the registry
metadata and the route values are copied by hand. Setup offers the own
framework only on NT 4.0 and 2000 to Vista
(`src/installer/setup_kmdf.nsh`, `KmdfAvailable`). An ordinary own
build on SE and Me without the cold table fails at boot. The first native
Net DriverEntry returns 0xc00000a3 before IFSMgr is ready, and the node
stays at Device Manager problem 2. A ConfigMgr retry does not cause a
second DriverEntry (record 0101 section 9, "Cold Plug and Play on the
98 family").

## 2. What the kit carries

**One `WKW120.VXD` for the whole 98 family, always the cold build.** The
release build compiles `WKW120.VXD` with the kit's own 98-family pair in
its cold table. Setup never switches the VxD at install. The table is
inert unless three conditions hold at `Device_Init`:

- `WkColdEdition` accepts the system. It accepts only VMM 4.10 build 2222
  (98 SE) and VMM 4.90 build 3000 (Me) (`src/kernel/wkw120cold.c`).
- `Control\WkWdf` `Route` is `own`.
- `ActiveBuild` names the compiled row.

With any other route, on 98 FE, or with an unknown build ID, the VxD
behaves as the ordinary build. An unknown ID on the cold route is refused
and may still use valid registry metadata once IFSMgr is ready (record
0101 section 9). One VxD avoids two VxD payloads, a choice at install
time, and a second VxD replacement path in upgrade and recovery. It also
gives every 98-family system the same bytes, so FE carries the code but
not the payload (section 6).

**The build ID is derived from the pair.** The ID is `K` followed by the
first seven upper-case hexadecimal digits of the SHA-256 of the loader
bytes followed by the framework bytes. It is a valid 8.3 component under
`WkColdComponent` and `kmdf_cold_header`. A new pair gives a new ID and a
new folder. A rebuilt kit with the same pair keeps the ID. The full sizes
and digests in the compiled row identify the files, so the short ID does
not need to resist collisions.

**The payload.** It is built and checked by
`src/installer/kmdf98.py`, which the package step runs:

| Kit file | Source | Installed as |
|---|---|---|
| `build/KMDF98/WDFLDR.SYS` | `build/kmdf/peldr-x86/WDFLDR.SYS` (`build_kmdf.py --peldr-loader`) | `<InstallLocation>\KMDF\<ID>\WDFLDR.SYS` |
| `build/KMDF98/WDF01000.SYS` | `build/kmdf/peldr-x86/WDF01000.SYS` | `<InstallLocation>\KMDF\<ID>\WDF01000.SYS` |
| `build/KMDF98/WKDPROV.SYS` | `build/kmdf-providers/<ID>/WKDPROV.SYS` (written by the cold `wkw120vxd` build) | `<InstallLocation>\KMDF\<ID>\WKDPROV.SYS` |
| `build/KMDF98/KMDF98.NSH` | generated | compiled into Setup: the ID, each file's size and SHA-256, each image's entry RVA and image size |

Before writing the payload the packager does the following:

- Checks that the pair's `build-metadata.json` agrees with both images and
  that both are PELDR-ready PE32 x86 images. These are the checks of
  `build_kmdf.py peldr_metadata` and `build_msvc.py kmdf_cold_header`.
- Regenerates the detector from both images' imports with
  `wkn51probe.companion` and requires the built `WKDPROV.SYS` to match it
  byte for byte.
- Requires `build/WKW120.VXD` to carry the ID, each image's compiled row
  (length, SHA-256, entry RVA and image size) and the detector's SHA-256.

A VxD built without the cold table, or for another pair, stops the
package with a message that names `--kmdf-cold-kit`. `release.py` repeats
the VxD and payload check on the staged tree.

**The build order on the Windows build host.** The steps are:

1. `build_msvc.py wdfldr`.
2. `build_kmdf.py --peldr-loader build/WDFLDR.SYS`, which writes
   `build/kmdf/peldr-x86`.
3. `build_msvc.py --kmdf-cold-kit build/kmdf/peldr-x86 wkw120vxd`, or the
   whole build with that option. The option derives the ID with
   `kmdf98.py` and passes it to the existing `--kmdf-cold-build`
   machinery.

`docs/build.md` lists the transfer of `build/kmdf/peldr-x86`,
`build/kmdf-providers` and `build/WKW120.VXD` to the package host.

## 3. Setup on 98 SE and Me

**Eligibility.** On a kit built with the payload (`KMDF_OWN_98`),
`KmdfAvailable` offers the own route on `WIN98SE` and `WINME` and marks it
as the 98-family route (`$KmdfOwnArch` = `x86-98`). These systems have no
Microsoft route, so the route page is skipped and `/KMDF=1.9` and
`/KMDF=1.11` stay refused. On SE and Me the own route is opt-in
(maintainers): Setup offers the KMDF component but leaves it unticked. A
silent Setup without `/KMDF=own` installs no KMDF payload and does not
raise the WDM level. Ticking the component (the route page then takes the
own route, the only one there) or `/KMDF=own` selects it, and `/KMDF=none`
leaves it out. (Since record 0101, section 16, every system does so.)
`KmdfConfigure` reads the kit's record `Kmdf98Setup` (below) as an
installed own route, so a maintenance run keeps it selected and
`/REMOVE-KMDF` accepts it.

**Own route raises the WDM level.** As on XP to Vista,
`KmdfUpdateLevel600` raises the WDM level to 6.00 on SE and Me when the own
route is selected and the user chose no WDM level (no `/WDM=` switch and no
choice on the level page). The 6.00 choice selects the supplement. A fresh
SE or Me Setup therefore keeps its usual WDM default and installs no KMDF
payload unless the route is chosen. With the route chosen, it gets WDM 6.00,
the supplement and the cold payload. An explicit lower level stands, and the
precondition below then leaves the payload out.

**Separate 98-family branches.** `KmdfInstall`, `KmdfRemove` (Setup's and
the uninstaller's) and the maintenance of the own route each branch first
on the 98-family route and call `Kmdf98Install` or `Kmdf98Remove`, which
`src/installer/setup_kmdf98.nsh` holds. These never call `KmdfStage`, so
WKWDFX is never staged for the own pair on the 98 family; Setup and Uninstall
stage it there only to remove an earlier kit's Microsoft pair (`retire9x`,
record 0180, section 3.3). The uninstaller calls the 98-family
removal when `Kmdf98Setup` is present, before any other KMDF or WDM
removal. `check_nsis.py` holds the source to this.

**Preconditions, checked when the section runs.** The KMDF section runs
after the WDM supplement section, so the supplement's outcome is known.

1. This kit's supplement is installed and is this kit's VxD.
   `Wdm120Supplement` is 1, `Wdm600Files` is 1, and
   `$SYSDIR\WKW120\WKW120.VXD` has the size and SHA-256 of this kit's
   `WKW120.VXD`. These are compiled into Setup by the packager. A
   supplement from another kit, which the supplement section keeps, fails
   this check. That VxD may not carry this kit's row.
2. The WDM 6.00 option is chosen: `WdmApproximate` is 2. The own pair
   resolves its imports on the 98 family only with the WDM 6.00 supply
   (`docs/testing/kmdf-98-own-route.md`, `kmdf_98_imports_test.py
   --own-pair`).
3. `InstallLocation` is usable by the cold reader. It is drive-rooted
   (`X:\`), has no trailing backslash, is at most 200 characters long, and
   every component is an ordinary 8.3 name by the rule of
   `WkColdComponent`. The other rules that read it are
   `WkLibKmdfOwnFolder`, `WkColdPaths` (at most 260 characters with
   `\WDF01000.SYS`) and the provider path in `wkKmdfInstalled`. The
   200-character bound leaves room for `\KMDF\<ID>\WDF01000.SYS` under all
   three. The default `$WINDIR\WINWDM` meets the rule when the Windows
   folder does. The rule refuses an install at a drive root (`C:\`).
4. No foreign state exists. Without a `Kmdf98Setup` record for this ID,
   none of these may exist: `Control\WkWdf` `Route` or `ActiveBuild`,
   `Builds\<ID>`, or the folder `<InstallLocation>\KMDF\<ID>`. With the
   record, `Route` and `ActiveBuild` are absent or exactly `own` and the
   recorded ID. An existing `Versions\1` `Service` value is accepted only
   if it is `WkWdf01000`. Any other value is refused.

If any precondition fails, Setup does not install the payload and makes
no change for it. When the own route was ticked without `/KMDF=own`, Setup writes
one line to the setup log, shows the reason in a notice (not in a silent
Setup) and goes on. This covers the component ticked with a WDM level below
6.00 chosen on the level page. The other components are kept, and Setup's
exit code is unchanged. When `/KMDF=own` was given, the KMDF
section fails, Setup exits with code 2 and shows the reason, and the
other chosen components are kept. These are the existing section-failure
semantics.

**Installation, in this order.**

1. Write the kit's record `Kmdf98Setup` = `pending` and `Kmdf98Build` =
   `<ID>` under the kit's uninstall key. Write them before any file, so
   that a failed or interrupted run can be cleaned by removal (section 5).
2. Create `<InstallLocation>\KMDF\<ID>`. Add to `Kmdf98Created` the bits
   of what this run creates. Bit 1 is the `Services\WkWdf01000` key. Bit 2
   is the `Versions\1` `Service` value. Each bit is added to the record
   before its key or value is created, so an interruption between the two
   cannot lose the ownership. A run only adds bits and never clears one,
   so a repeat run keeps the ownership an earlier run recorded.
3. Unpack the three files into that folder. Hash each file with the
   Setup SHA-256 routine (`setup_sha256.nsh`, which needs no system
   cryptography on the 98 family), compare it with the compiled size and
   digest, and fail on a mismatch.
4. Write `Control\WkWdf\Builds\<ID>`. Its eight values are the `WdfLdr*`
   and `Wdf01000*` size, SHA-256, entry RVA and image size, as
   `docs/using/kmdf-98-own-route.md` gives them. Write the
   `Services\WkWdf01000` key, and `Versions\1` `Service` = `WkWdf01000`
   when it is absent. WKW120 reads `Route`, `ActiveBuild` and
   `InstallLocation` at `Device_Init`. It reads `Builds\<ID>` only for an
   ID that is not in its compiled table. WDFLDR reads the service key at
   bind time. Writing all of them before `Route` is therefore enough.
5. Write `ActiveBuild` = `<ID>`, then `Route` = `own`. `Route` is written
   last and is the commit point. Before it, WKW120 sees no own route.
6. Write `Kmdf98Setup` = `installed`.
7. Flush and verify the registration. Call `RegFlushKey` on the kit key, the
   `WkWdf01000` service key, `Versions\1`, `Builds\<ID>` and `Control\WkWdf`.
   The registry flush is Setup's durability step. A Windows Me guest
   reading logged "Windows drive commit not confirmed, error 1 (carry set, AX=0x0001)"
   for the Int 21h 710Dh call through VWIN32. The drive commit was removed
   after that reading. It reads the same on Windows 95 and 98: VWIN32 takes the
   call, and the answer is in the carry flag and AX, not in DeviceIoControl's
   return value (record 0179, section 3.4).
   Read back the record, the build, the service and mapping, each metadata
   DWORD, both digests, `ActiveBuild` and `Route` without another registry
   write. A digest read-back returns 1 only for matching 32-byte `REG_BINARY`
   data and 0 for any API failure or mismatch. The earlier read-back
   failure came from the NSIS System plug-in's parameter form, which
   dropped the output registers for the value type and the byte count on
   any Windows version. A digest byte mismatch logs "KMDF: digest <name>
   not confirmed (bytes differ)". An API, type or size failure logs
   "KMDF: digest <name> not confirmed (API error N, type T, size S)"
   (draft wording for the maintainers).
   A registry flush error or a failed read-back fails the section
   with a named reason in the log ("registration failed: ...") and in the
   message. Setup runs the removal of section 5 and passes the failure to
   the final registry durability section, which stops Setup and clears the
   reboot flag. Only a successful step 7 sets the KMDF reboot flag. WKW120
   reads the selection only at `Device_Init`.

If any step from 2 to 7 fails, Setup runs the removal of section 5 and
reports the KMDF section as failed.

**No WKWDFX journal on the 98 family.** The NT helper protects a
published pair against users who are not administrators, through file
identity and ACL checks. The 98 family has neither. Setup's own record,
the commit-last order and removal by recorded ownership are enough.

## 4. Maintenance and upgrade

**The same kit.** A maintenance run that finds `Kmdf98Setup` set and
`Kmdf98Build` equal to the kit's ID repeats steps 2 to 7. The repeat is
idempotent. It also repairs a missing or changed file and missing
registry metadata. A `pending` record means the previous run was
interrupted, and the repeat completes it.

**The supplement or the 6.00 level leaving.** On SE and Me a maintenance
run can untick the supplement or change the level from 6.00. In that case
the 98-family KMDF removal runs after every removal refusal (an adopted
NDIS adapter that keeps the supplement, for one), so a refused maintenance
changes nothing, and before the supplement or level change. If the removal
fails, the maintenance run fails and changes nothing else, as other refused
maintenance does. `Route` = `own` is never
left without its base.

**A later kit with a new pair (new ID).** The later kit's supplement
section must first make the installed VxD its own, because precondition 1
requires it. The KMDF section then finds `Kmdf98Build` naming another ID.
It runs the full removal of section 5 for the recorded ID, and then the
installation of section 3 for the new ID. The record of the old ID stays
until its removal finishes. If the run stops between the two, the system
has no own route. An adopted KMDF device then shows problem 2 at the next
start, but the system starts. Running Setup again installs the new ID. The
earlier row is not kept in the new VxD. The v1.3 supplement section
refreshes the 98-family VxD only when `Wdm600Files` is not 1, so a later
kit fails precondition 1 and keeps the old ID (safely) until it adds a
refresh when the installed VxD differs from its own. The next kit owes that
supplement change. No earlier public rdc-winwdm
release exists, so v1.3 has no upgrade-from gate. This paragraph is the
contract for the next kit.

**Amendment (record 0123, section 9.2).** The installation shared with Windows 95 no longer removes the old ID first: it lays and publishes the new ID beside it, takes the old one out of use only once the new one is flushed and read back: its key goes at once and its images are queued in `WININIT.INI` for the next start of Windows, never deleted by Setup itself (also in a rollback, a removal or the uninstaller), and a later run takes its folder once they are gone (a full uninstall keeps that list in a key of its own for the next Setup in the folder), so that the running boot keeps them (question 1083); a failure or a cut leaves the selection naming a whole build, decided at the next run by the selection. The paragraph above describes the earlier order. The 98 family's preconditions that need no write of Setup's own (precondition 3, the kit folder; the ownership checks) also run before any write (record 0123, section 9.2), and a key Setup cannot read counts as there.

## 5. Removal

`Setup /REMOVE-KMDF`, the uninstaller, the maintenance cases of section 4
and the rollback of a failed run share one removal path. Steps 2 and 3 as
written here were the first order; record 0123, section 9.2, which this
record's amendment adopts, replaces them as noted in each step.

1. If `Route` is `own` and `ActiveBuild` equals `Kmdf98Build`, delete
   `Route` and then `ActiveBuild`. `Route` = `own` with no `ActiveBuild`
   selects nothing and is removed with the record. A selection the user
   changed is left in place.
2. Delete `Builds\<ID>`. Precondition 4 guarantees that Setup created it.
   (Amended: every build the record names joins the record's list first,
   `Kmdf98Retired`, so that it stays the record's until its files are gone.)
   Delete the `Versions\1` `Service` value only if bit 2 is set. Delete
   `Services\WkWdf01000` recursively, with the framework's `Parameters`,
   only if bit 1 is set. Then delete `Builds`, `Versions\1`, `Versions`,
   `KmdfLibrary`, `Kmdf` and `Control\WkWdf` only when each is empty.
3. (Amended; the first order deleted the files at once and queued
   nothing.) Setup deletes no image itself: each build's two images are
   queued in `WININIT.INI` for the next start of Windows, the queue read
   again to confirm it, and the folder goes at a later run once the files
   are gone. A build whose images are queued is refused until that start,
   so a reinstall made before the restart cannot lose its files to the
   queue. Setup's staging names (`.N16`, `.O15`) are deleted at once.
4. Delete `Kmdf98Setup`, `Kmdf98Build` and `Kmdf98Created`. (Amended:
   while the list names builds whose files wait for that start, the record
   keeps only the list, `Kmdf98Setup` = `retired`; a full uninstall keeps it
   in a key of its own for the next Setup in the folder.)

The record is deleted last. A removal that fails keeps the record for a
retry.

**Limitation: adopted KMDF clients.** Neither `/REMOVE-KMDF` nor a
maintenance run that leaves WDM 6.00 checks whether a route B adapter
still binds a KMDF vendor driver. After the removal that adapter's driver
finds no framework at its next start and the adapter shows problem 2 until
the own route is installed again (`Setup /KMDF=own`, which also restores
WDM 6.00) or the adapter's adoption is removed. Nothing else is affected,
and reinstalling recovers it.

## 6. Windows 98 First Edition

Amended by record [0179](0179-own-kmdf-98-first-edition.md): FE version 4.10.1998 gets the payload and Setup's route as SE and Me do. The text below is the state this record left.

98 FE gets the same `WKW120.VXD`, with the table inert
(`WkColdEdition`). Setup does not offer the own route on FE, and
`/KMDF=own` is refused there with exit code 2 and its own message
("The own KMDF is not offered on Windows 98 First Edition. Nothing was
installed."). Route B and the
Wi-Fi face on FE are planned for the next release (record 0128). FE's
own-route payload and its readings belong to that release. No FE-specific
installer path is added now.

## 7. Testing

**Host.**

- `src/qa/kmdf98_payload_test.py` covers the following, using synthetic
  PE32 images:
  - the ID derivation;
  - the refusal of a metadata mismatch, a non-PELDR image and a detector
    mismatch;
  - the refusal of a VxD without the row, with a stale row, or with
    another detector digest;
  - the exact `KMDF98.NSH`.
- `build_msvc.py --kmdf-cold-kit` requires the `wkw120vxd` group and uses
  `kmdf98.py` for the ID. The payload test checks that both give the same
  ID.
- `setup_kmdf_policy_test.py` adds a `KMDF_OWN_98` variant. It checks the
  opt-in on `WIN98SE` and `WINME` (offered and unticked by default, the
  level untouched; `/KMDF=own` selects it with the level raised),
  `/KMDF=none`, an installed record kept and removable, refusal on
  `WIN98` and `WIN95`, and refusal of `/KMDF=1.9` and `/KMDF=1.11` on SE
  and Me.
- `src/qa/setup_kmdf98_test.py` compiles `setup_kmdf98.nsh` with the
  registry root moved to `HKCU` and the folders to a scratch tree. It runs
  each interrupt point of installation (after the record, after each file,
  after the metadata, after `ActiveBuild`), followed by a repeat run and a
  removal. It checks the record, the `Kmdf98Created` bits and the final
  state. It also covers the foreign-state refusals of precondition 4, a
  VxD from another kit, a non-8.3 or too long `InstallLocation`, and a
  locked file at removal, an upgrade interrupted between the old-ID
  removal and the new-ID install followed by a rerun, and the maintenance
  removal when the level leaves 6.00. A case in which `Route` vanishes
  just before the read-back and cases with a changed or absent digest
  expect the named failure and removal.
- `check_nsis.py` requires the flushes after `installed`, the three digest
  outcomes, the read-back before the reboot flag and no registry write
  after the flushes.
- `wkw120plat_test.c` checks the warning and flag for a missing `WkWdf` key
  or `Route` value after installation and exercises the Microsoft fallback
  in both cases. It checks that a missing `ActiveBuild` reaches the cold-table
  path on 98 SE and clears the flag, and that pending or absent Setup records
  produce no warning.
- `check_nsis.py` adds source checks of section 3. Verification comes
  before metadata, `ActiveBuild` before `Route`, `Route` last and the
  record first. No 98-family branch reaches `KmdfStage`. The uninstaller
  calls the 98-family removal before the supplement removal, and a
  maintenance run calls it before the supplement or level change. Existing
  per-file parity covers the packed `KMDF98` files.

The NSIS runtime tests run once at the cut, by the standing rule.
`make check` exits 0.

**Guests (QEMU MT7612U model, 98 SE and Me).** One leg per system. Each
leg runs from a kit built from this branch:

1. `SETUP.EXE /S /KMDF=own` with the WDM 6.00, NDIS and WPA options.
2. Check that the record, files, metadata and route are as in section 3,
   and record how long Setup's SHA-256 of `WDF01000.SYS` took on the guest.
3. Reboot, with the MT7612U model attached.
4. Read the cold route on the debug console. Check for exactly one vendor
   DriverEntry with status 0, WdfVersionBind 0 and adapter initialize 0.
   Check that the adapter node is at problem 0.
5. Open association, then WPA2-PSK association with the emulated access
   point.
6. DHCP, then ping, then 1 MiB in each direction.
7. Uninstall, and check that the KMDF values, keys and files are gone.
8. Reboot, and check that the system starts with no WKW120.

The canary is the 98 SE leg. The following legs also run:

- A default install on SE (`SETUP.EXE /S` with NDIS and WPA and no
  `/KMDF` or `/WDM` switch): no `Kmdf98*` record, no `Control\WkWdf`
  values, no `KMDF` folder, and the WDM level not raised to 6.00.
- A maintenance repair on SE: delete `WKDPROV.SYS`, run Setup again, and
  reboot into the cold route.
- An inertness boot of the always-cold VxD on 98 FE (Setup with WDM 6.00,
  no KMDF offered) and on SE with `/KMDF=none`. Each must reach the
  desktop with no KMDF cold line on the debug console.

These legs replace "MT7612U/T2UB on 98 SE/Me owed" in the release notes
when they pass.

**Packaging gate.** `make package` depends on `build/KMDF98/KMDF98.NSH`.
`desktop.nsi` defines `KMDF_OWN_98` whenever `KMDF_OWN_PAIR` is defined,
and the compile fails without the payload. `release.py` refuses a stage
whose `WKW120.VXD` does not carry the payload's row. A kit without the
payload cannot ship.

**Registry durability on Windows 95, 98 and Me.** Before offering a
restart, DESKTOP Setup flushes HKLM\System and HKLM\Software and reads back
the completed boot registrations and their kit records. A failed check
stops Setup and keeps its files and receipts together for repair.
The standalone WPA installer flushes the same keys after installation
and removal and checks its startup and uninstall entries on installation.

<!-- Draft wording for the maintainers. -->
At Device_Init, WKW120 logs "own KMDF registration missing" and asks
the user to re-run Setup if Setup recorded an installed own KMDF but
the `Control\WkWdf` key or its `Route` value is missing. The diagnostic
leaves route selection unchanged. WKW120 sets `KmdfRegistrationMissing`
in the kit record for KITCHK. Removing own KMDF or the kit clears it.
KITCHK shows the warning and also reports
"WKW120 registration missing" or "WKN51 registration missing" when the
corresponding VxD file is present without its boot registration.

## 8. Amendments

- Record 0101, section 11, step 7: on 98 SE and Me the kit's own pair and
  its cold table are installed by Setup as this record says. Hand staging
  stays a test-builder procedure.
- Record 0101, section 11, step 9: the 98-family upgrade contract is
  section 4 of this record.
- `docs/using/kmdf-98-own-route.md`: the final paragraph ("Setup still
  needs to publish ...") is replaced by a pointer to Setup's KMDF
  component on 98 SE and Me.
