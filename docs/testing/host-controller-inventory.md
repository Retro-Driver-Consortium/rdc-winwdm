# Hosted PCI USB controller inventory host checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0056](../design/0056-host-controller-inventory.md),
roadmap task 4.10. The implementation read was
`b48a314543f5e1a9257b158379e3db8770e06c5b`.

- `make -C src check` exited zero on x86_64 Ubuntu 26.04.1 under WSL
  with GCC 15.2.0. The inventory test exercised both PCI class flips
  after capture, the controller association taken from the staged
  rows, the exact row limit and an untouched guard row. It also
  checked the stable prefix on a grown-header reply, full and short
  replies, zeroing, port names, formatting and the new write-access
  code values. The same test passed with AddressSanitizer and
  UndefinedBehaviorSanitizer.
- The `nt` and `host` groups of `src/installer/build_msvc.py` built on
  the Windows host with MSVC 6.0, the Windows 2000 DDK headers and
  the NT 4.0 DDK import libraries. Open Watcom 2.0 under WSL rebuilt
  `HOSTCTL.EXE` with `make -C src build/HOSTCTL.EXE`.
- `make -C src imports` checked 54 images with zero failures.
  The two changed images matched their allowlists. The rebuilt NT
  kernel images' import sets matched their staged NT3 copies.
- `src/qa/check_nt_imports.py` checked the 13 kit and host images
  against the USBNT catalogs for NT 3.1 RTM, 3.1, 3.5, 3.51 and 4.0.
  All 65 image and catalog pairs passed.
- `scripts/check-text.py`, `scripts/check-kits.py`,
  `scripts/check-lists.py` and `scripts/gather-fragments.py check`
  passed.

Task 4.10-R covers the outstanding live port associations, timeout
and control-device access checks. No guest was started.

The grown-header regression test simulates a 36-byte header. A 32-byte
probe returns the required size and leaves the remaining bytes untouched.
A retry with 36 bytes returns the full header, with the reserved bytes
zeroed and the byte past the reply untouched. The test passed under WSL
with AddressSanitizer and UndefinedBehaviorSanitizer. `make -C src check`
also exited zero under WSL.
