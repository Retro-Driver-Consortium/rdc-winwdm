# cng.sys on the 98 family and the First Edition names: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design records 0116, section 8, and 0109, section 12. Every reading is on an emulator, QEMU 11.1.0 (commit e470268ff4) with TCG; each result below is a single reading unless a count is given.

## What was run

- **Kits.** The kit read is the 98ME Setup built at commit a885cf740, SHA-256 `a03db2c05f5008c76285b920a95657e42d38b96eeb8d81178804b03a41bbb1aa`. It was installed with `/S` over an earlier 1.8 kit, SHA-256 `a93d3a3cda29ded162d65494c9debebfab7fce3ce2a4c7e34af0c36ea0534b92`, installed with `/S /WDM=6.00`.
- **Guests.** Windows 98 Second Edition (base `w98se-nonusb.qcow2`, SHA-256 `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`), `-machine pc -cpu pentium3 -m 256`; Windows 98 First Edition (base `w98fe-pci.img`, SHA-256 `8d4bef774220c5789c28903bd84758995ac13652283e6a8fe589c152c851f9e5`), `-machine pc,acpi=off -cpu pentium3 -m 256 -icount shift=auto,sleep=on -action reboot=shutdown`. Private overlays; the bases are not written.
- **Probes** (SHA-256): `WKCNGT.SYS` `9ce6c59d398050dac25d12625ca6e2557955b7f7cb4bee25d4cb22c997868469`, the contract of `src/qa/cng_contract.c` (FIPS 197, SP 800-38A, FIPS 180-4 and RFC 2202 known answers) imported from `cng.sys`; `WKMISS.SYS` `8c98527ee20092e83bcdfab2e9cd2b4689b9d98cff1ae9d9ac60815a8a8e391f`, which imports `BCryptGenRandom`; `WWE9FE.SYS` `c54e40fb74594a9ffb923778cb2708f951a2dd4dba4a8bc84fd7e3b22f271deb` (`src/qa/wwe9fe.c`).
- **Steps.** Install the earlier kit, restart; place the probes and their devices, restart; install the kit under test, restart; uninstall, restart; list what is left.

## Read

| Job | System | Probes under the earlier kit | Probes under the kit at a885cf740 | After uninstall |
| --- | --- | --- | --- | --- |
| `wwlimits-b3-98se` | 98 SE | `WKCNGT` refused; `WWE9FE` passes | `WKCNGT` 146 checks, 0 failed; `WKMISS` refused with the line naming `BCryptGenRandom`; `WWE9FE` failures=0 | `System\WKW120` and the kit's folder empty |
| `wwlimits-b4-98fe` | 98 FE | `WKCNGT` and `WWE9FE` refused | the same three results | the same |

- The log lines were `WKW120: cng.sys served by RDCCNG.SYS` and `WKW120: cng.sys BCryptGenRandom is not served by RDCCNG.SYS`.
- On both systems `WWE9FE` read version 6.1.7601 under the 6.00 level, `MmHighestUserAddress` BFFFFFFFh, and `MmIsAddressValid(0)` TRUE (page 0 is present on 9x).
- Debug output SHA-256, in the order of the starts that printed: 98 SE `7d7b273c1b102623d609c96f870ba0aa8c951e5f5737f9ccbcca80eaa408703d`, `e6d998ee548db907472f77cae065b06278f52ca289f0121304fe18869290bd76`, `80a9ef804f21bc30c917c8d8cc7655848dad6e527bd7bc056279a47ec27f291c`; 98 FE `c3a2f45bdbb0c5375f136cc40a09a95bfd573ca499862480eaaa01393ee3011e` (two starts alike), `4401112a80dc55ee196190f42391c2e9fc2046b8eef887ce1441b51cdadfad0b`.
- **Read again** with a Setup whose supplement files and detector images are those of commit 3a2326c99, built without the KMDF cold-load kit, SHA-256 `edd724161a39ddb2d44295d96323312148ed2759d69d5ccf39e9f63ebe2a8021`, the same steps (jobs `wwlimits-f-98se` and `wwlimits-f-98fe`): 146 checks, 0 failed, the refused-name line, `WWE9FE` failures=0 and nothing left after uninstall, on both systems. So the `cng.sys` detector images did not keep `RDCCNG.SYS` out where no other provider is.
- Windows Me was read with the same probes at commit 863495569 only (job `wwlimits-fe-me-r3`): `WKCNGT` 146 checks, 0 failed, the refused-name line, `WWE9FE` failures=0.

## The restart after the update on 98 First Edition

The job `wwlimits-b3-98fe` stopped at the restart that follows the update: Windows showed "RDGO is not responding" for the MS-DOS window of the rig's own batch file and waited. The guest was TCG and ended at a restart, so it was not an accelerator stopping at a restart in place.

- Repeated over one disk state (job `wwlimits-rep-98fe`): of 6 updates, 3 showed the same window.
- Control without the update, the step waiting instead (job `wwlimits-ctl-98fe`): of 3 restarts, 1 showed the same window.

So the wait also occurs without the update; whether the update makes it more frequent is not established by these counts. After a run that was ended at that window, the next start did not always have the updated files: the probes did not load in the three starts that followed such an end in the repeated job (the three after a clean restart passed: 146 checks, 0 failed, and failures=0), and in `wwlimits-b3-98fe` the supplement logged nothing. A power-off with writes still cached explains this; it was not established.

## Not read

- `PsGetVersion` without the option, the refusal of an older `WKW120.SYS`, the yield to another VxD's `cng.sys` table and Setup's recovery have host tests only; the guests were read with the 6.00 option and no such pair or provider.
- A second `cng.sys` provider in a guest; an update cut short in a guest; a real driver that needs `cng.sys` on the 98 family (none is known).
- Real hardware.
