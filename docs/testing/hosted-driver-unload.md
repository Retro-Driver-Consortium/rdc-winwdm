# Hosted driver unload policy

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0046 records the source diagnosis and proposed unload rule. This is a policy test only: production removal, rundown, loader reclamation and reload are not connected to it. The reported guest finding is not fixed by this patch.

## Native test

From the repository root, with a native GCC and its pthread runtime available:

```
gcc -std=c11 -Wall -Wextra -Werror -O2 -pthread src/qa/hunload_test.c -o src/build/hunload_test.exe
src/build/hunload_test.exe
```

The executable runs the same `src/host/hunload.h` that a runtime integration would use. Cases cover a final removal still in progress; a completed last removal; two devices with one removed; a missing unload routine; unknown rundown and dependency ownership; open handles, IRPs, work, device objects, dependents, notifications and retained state; deferred work then drain; double removal; failed addition; addition winning before an unload claim; unload winning before addition; reentry during the unload callback; callback before mapping release; a fresh mapping's independent state; a membership count overflow; and an addition and unload claim on competing native threads under the owner mutex. Both admission orders are also exercised deterministically. The callback and mapping release are fakes, not calls into a hosted image.

The test is registered in `src/mk/nt.mk`'s CHECK_TESTS. The requested WSL invocation of `make build/hunload_test && ./build/hunload_test` was attempted from `src`, but the service refused startup with `Wsl/Service/E_ACCESSDENIED`. The Make target was therefore not run through WSL. The native command above is the fallback actually run, with warnings as errors.

## Limits

Not read in a guest. No driver image was built with the driver compiler. No import list changed: the isolated header calls only its supplied callbacks and adds no kernel imports.

The native test does not establish that production code accounts for outstanding IRPs, class or filter dependencies, driver-object references or every callback. Those missing facts are detailed in design record 0046, "Runtime integration still required". Neither the fake mapping release nor the fresh policy proves a real image reload. NT 3.1, 3.5, 3.51 and 4.0 removal and replug, including open handles, pending IRPs, filter dependencies and WKNDIS retained instances, remain owed.

## Repository checks

Run from the repository root:

```
python scripts/check-text.py
python scripts/check-lists.py
```

The native test reported `hunload_test: 171 checks, 0 failures`. The text check passed its 60 self-test cases and the repository ASCII, CRLF and document-notice checks. The list check passed with 41 ticked tasks, consistent summaries and unique task numbers, including gathered fragments. The WSL test remains unrun because of the service denial above.
