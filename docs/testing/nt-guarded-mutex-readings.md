# The guarded mutex on NT 3.51 and NT 4.0 under WDMHOST.SYS: emulator readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0086, section 3.5 (the guarded mutex supplied over the fast mutex), on what, and what was seen. Each reading is a single QEMU emulator reading (one processor, QEMU's `pci-testdev` as the test driver's device) on a read-only overlay of the NT base image, through the shared guest queue. The method is that of the earlier WDM 6.00 readings on these systems: `HOSTCTL install wkw600t WKW600T.SYS "PCI\VEN_1B36&DEV_0005"`, `HOSTCTL wdm120 600`, `HOSTCTL start`, `HOSTCTL selftest`, `HOSTCTL log`.

| System | Job | Result |
|---|---|---|
| NT 4.0 | athnt4mutex-nt40-600-1 | host level 6.00; `WKW600T: 72 checks, 0 failed`; the host self-test reports one failure, `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)`, which needs an audio device the guest lacks |
| NT 3.51 | athnt4mutex-nt351-600-1 | the same: 72 checks, 0 failed; the same single self-test failure |

The probe's guarded mutex checks all passed on both: the four names (`KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex`, `KeTryToAcquireGuardedMutex`) resolved and the five others (`KeAcquireGuardedMutexUnsafe`, `KeReleaseGuardedMutexUnsafe`, `KeEnterGuardedRegion`, `KeLeaveGuardedRegion`, `KeAreAllApcsDisabled`) did not; `Count` is 1 after initialisation and 0 while owned; `KeGetCurrentIrql` reads `APC_LEVEL` while the mutex is held and the caller's level after the release and after a try-acquire released. Contention between threads was not read on a guest (the host tests cover it).

Images (SHA-256): `WDMHOST.SYS` `985df4cc02ebf0789cf7cad778952ea9211f3f52f18979eb0d6ec44ab6e05fbe`, `WKW600T.SYS` `9d4a18f68a404d232719661b5960e4a25a1b784298e36c0b6623c25d7c114eb2`, `HOSTCTL.EXE` `59ebde717baf8500df7d84da7d0c2a1239035bd82bde17b842cd5304847dbcdb` (an earlier build of the tool, unchanged). NT 3.1 and NT 3.50 were not read.
