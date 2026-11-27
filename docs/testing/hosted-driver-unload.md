# Hosted driver unload policy

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0047 records the source diagnosis and proposed unload rule. These readings cover the isolated policy and the merged host build. Runtime integration awaits independent agreement on the design.

## Native test

From the repository root, with a native GCC and its pthread runtime available:

```
gcc -std=c11 -Wall -Wextra -Werror -O2 -pthread src/qa/hunload_test.c -o src/build/hunload_test.exe
src/build/hunload_test.exe
```

The executable runs the same `src/host/hunload.h` that a runtime integration would use. Cases cover a final removal still in progress; a completed last removal; two devices with one removed; a missing unload routine; unknown rundown and dependency ownership; open handles, IRPs, work, device objects, dependents, notifications and retained state; deferred work then drain; double removal; failed addition; addition winning before an unload claim; unload winning before addition; reentry during the unload callback; callback before mapping release; a fresh mapping's independent state; a membership count overflow; and an addition and unload claim on competing native threads under the owner mutex. Both admission orders are also exercised deterministically. The callback and mapping release are fakes, not calls into a hosted image.

The test is registered in `src/mk/nt.mk`'s CHECK_TESTS. The WSL invocation of `make build/hunload_test && ./build/hunload_test` from `src` failed to start with `Wsl/Service/E_ACCESSDENIED`. Native Make also failed to start. The native compiler command above reported `hunload_test: 171 checks, 0 failures`.

## Merged host

The `host` group in `src/installer/build_msvc.py` built WDMHOST.SYS using the kits in `docs/build.md`. The import check passed all 105 imports, with 88 self-test cases passing and one image checked. The build contains the merged host code. The unload header is only exercised by its host test and adds no imports.

The native compiler built and ran 40 of 87 C host test targets, including the unload policy. The other 47 failed to compile or link on the native toolchain. Limits encountered included POSIX-only headers, pointer and long widths, and missing 32-bit link libraries. The separate 32-bit NDIS layout compile passed. Of the 17 script self-tests, 15 passed. The hosted fallback self-test hit the native pointer-width mismatch, and the loader probe self-test could not launch its checker.

Not read in a guest. Neither the fake mapping release nor the fresh policy proves a real image reload. Production tracking for pending IRPs, dependent images and asynchronous callbacks remains to be implemented, as set out in design record 0047. The NT 3.1, 3.5, 3.51 and 4.0 readings remain owed.

## Repository checks

Run from the repository root:

```
python scripts/check-text.py
python scripts/check-lists.py
```

The text check passed its 60 self-test cases and the repository ASCII, CRLF and document-notice checks. The list check passed with 41 ticked tasks, consistent summaries and unique task numbers, including gathered fragments.
