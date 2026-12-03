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

## Version 2 host checks

WSL `make -C src check` exited zero. The inventory host test passed with GCC 15.2.0 under WSL, both in the
normal build and with AddressSanitizer and UndefinedBehaviorSanitizer.
It exercised the deployed v1 parser against the v2 host's original
request, and the v2 client's fallback against a simulated v1 host.
It checked that a busy v2 request stays a failure. The v2 cases covered
a 32-byte probe, a grown header, exact buffer bounds and zeroing, bad
disk counts and strides, human and machine disk output, two LUNs on
one port, two controllers, and rejection of duplicate, retired, changed
and unrepresentable associations. The original test omitted a port
with no recorded origin. It did not distinguish a shared port with one
recorded creation origin from a dedicated port.

MSVC 6.0 rebuilt the NT and host groups with Windows 2000 DDK headers
and NT 4.0 DDK import libraries. Open Watcom 2.0 rebuilt HOSTCTL.EXE
under WSL. The NT export check passed all 65 image and catalog pairs,
covering the rebuilt images and the NT kit with the USBNT catalogs
for NT 3.1 RTM, 3.1, 3.5, 3.51 and 4.0. `make -C src imports`
checked 55 images, including staged outputs for unchanged groups, with
zero failures. The repository text, kits, lists and fragment checks
passed.

The shared-port join test passed in the WSL build and with
AddressSanitizer and UndefinedBehaviorSanitizer. It exercises two
registered functions on one port below different controllers, distinct
path, target and LUN fields, suppression of a supplied creation origin
when the port is marked shared, absent registrations, conflicting
registrations and port numbers, and a registration change between
snapshots. The test supplies the shared flag directly.

The registration helper checks a missing attachment, a wrong function
device and a wrong owning driver. It also covers shared-port marking,
duplicate and conflicting claims, a full table, withdrawal, clearing
units on port retirement and clearing units on final node removal.

Task 4.10-R covers the native Disk and ScsiDisk classes on the target
NT kernels. Compare the whole-disk name and address with each D row.
Check multiple shared targets on two controllers, missing registrations,
removal and reuse, the Partition0 open, class address handling, and gaps
in disk ordinals. Read both HOSTCTL/WDMHOST version pairs and both waits.
No guest was started.

## Late ScsiDisk class alias

The controller inventory host test was compiled with GCC 15.2.0 under
WSL, using -std=c11 -Wall -Wextra -Werror -O2. It checks the unnumbered
alias, case-insensitive spelling, the positive decimal suffix range and
rejection of lookalikes, malformed suffixes and a counted trailing NUL.
The regular run and the AddressSanitizer/UndefinedBehaviorSanitizer
run each printed:

```text
WDMHOST controller inventory checks passed
```

The host group of build_msvc.py linked WDMHOST.SYS with MSVC 6.0,
Windows 2000 DDK headers and NT 4.0 DDK import libraries. The import
check matched all 119 imports against wdmhost.sys.allow.

### Inventory diagnostic checks

GCC 15.2.0 under WSL rebuilt hostinv_test with -std=c11 -Wall -Wextra
-Werror -O2 and again with -fsanitize=address,undefined. Both runs printed:

```text
WDMHOST controller inventory checks passed
```

The counted NUL case uses a short, otherwise accepted numbered alias,
so the extra character reaches the digit loop. Cases also cover a
non-digit in the final position of a ten-character suffix, a ten-digit
decimal overflow, the unnumbered full alias and the short name Alias.
The summary test covers the first tuple, repeated tuples, changes to
each count and a return to a prior tuple. These host tests exercise
the pure helpers. The IRP completion, worker wait and class-device
checks were read in the guest afterwards (NT 3.51 port 1 and NT 4.0 port 2,
`wwusb4-nt351-xhci-msc-inv-r3` and `wwusb4-nt40-xhci-msc-inv-r3`, in
`wwusb4-usb-readings.md`): the disk row is listed on both. A mount or media
read during the query window was not traced.

The MSVC 6.0 host build reported `build_msvc: host done` and
`build exit 0`. The WDMHOST.SYS SHA-256 was
`0eaa8c65535953e286b1844ac49292e5ed5d0226071061a9116361a9fd42a1fa`.
The import check reported 95 self-test cases with zero wrong, and
119 imports matching wdmhost.sys.allow with zero failed images.

The scan and join summaries now emit on the first tuple and on count
changes. Their text and the class alias breadcrumb are unchanged.
Address diagnostics distinguish wait timeouts, other wait statuses,
unsuccessful completions, and invalid sizes on successful completion.

The earlier task 4.10-R reading found a working NT 3.51 drive with no
disk row. Static checks of the native class and the storage payload
identify the late class alias rejected by the old name check. The
reading did not capture the class object name. The rerun should show
the inventory's class alias breadcrumb for the stick's HarddiskN,
a joined disk row on port 1, and the NT 4.0 disk row on port 2. Check
that the queries alone issue no media commands. No guest rerun has
been made for this amendment.
