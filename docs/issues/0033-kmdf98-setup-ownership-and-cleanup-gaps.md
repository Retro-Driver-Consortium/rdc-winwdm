# 0033 - Windows 98 SE and Me: three gaps in Setup's own KMDF component

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Closed: none of the three is left. They were found by reading v1.3 to v1.5 and have since gone with other work; read again in the source of 1.10. (1) `Kmdf98Owned` checks the key and the folder of the incoming build unless the record names it, whether another build is recorded or not; a host case has it ("another build's upgrade"). (2) The supplement of a run with the same version is compared with this kit's and replaced where it differs, at any level (`Supplement98Current`, records 0177 and 0179). (3) `Kmdf98Remove` and `Kmdf98DropBuild` read back that the build key, the service key and the library registration are gone, and keep the record where one is not. What follows is the text as it was. Found by reading `src/installer/setup_kmdf98.nsh` (design record [0146](../design/0146-setup-own-kmdf-98-cold-payload.md)) while the refused-start fix of record [0175](../design/0175-kmdf-starts-refused-before-ifsmgr-98.md) was reviewed. Present since v1.3, where record 0146 added the component, and in v1.5 unchanged. Not seen in a guest. No user report.

## 1. A destination build that exists already is not checked when another build is recorded

- **What the user does.** With the KMDF component of one build installed by Setup, run the Setup of a kit of the same version that carries another KMDF pair, while that other build's folder `KMDF\<ID>` or key `Control\WkWdf\Builds\<ID>` already exists and was not made by Setup.
- **What goes wrong.** `Kmdf98Check` checks the destination for that only when no build is recorded. Setup removes the recorded build, writes into the existing destination, and a failure afterwards removes the destination's files and key with its own rollback. Windows still starts; the route is the new build or none; the kit can be removed.
- **How likely.** Very unlikely for users. The build ID is derived from the pair, so one version's public kit has one ID; a second ID of the same version comes only from test kits, and a destination that exists unowned only from hand staging (record 0146, "The manual staging contract"). A kit of another version is refused before this check.
- **Fix.** Check the destination for the new ID in both branches of `Kmdf98Check` before the recorded build is removed, with a host case: about 5 to 10 lines.

## 2. No refresh of the supplement on the same version

On Windows 98 or Me with the supplement installed (`Wdm120Supplement` is 1) and WDM 6.00 selected (`$Approximate` is 2), the supplement section attempts to refresh its files before the KMDF check if `Wdm600Files` is absent or reads as a value other than 1. If `Wdm600Files` is already 1, Setup skips that refresh. The supplement section can still update `WdmApproximate` when the selected value differs from the current one. With `Wdm600Files` already 1 and WDM 6.00 selected, a differing installed `WKW120.VXD` causes the KMDF check to leave out the own KMDF component. Setup reports the reason, or returns a component failure with `/KMDF=own`. The same-version refresh of a supplement already marked with `Wdm600Files` 1 is the one roadmap task 7.19 needs.

## 3. Registry deletions in the removal are not all checked

If the files are removed, `Kmdf98Remove` drops the receipt without checking whether it deleted the build key, service key and library service value. The next Setup handles the residues differently:

- An orphaned `WkWdf01000` service key is accepted. Because the key already exists, Setup leaves the service ownership bit clear in `Kmdf98Created`. A later uninstall can leave the key behind again.
- An orphaned `Versions\1\Service=WkWdf01000` is also accepted. Because the value already exists, Setup leaves the library ownership bit clear in `Kmdf98Created`. A later uninstall can leave the value behind again.
- An orphaned destination `Builds\<ID>` key with no recorded build makes Setup refuse the build as foreign.

**Proposed fix.** Check the deletions and keep the ownership receipt if one fails so a later uninstall can retry. The estimate is about 10 lines with a host case.
