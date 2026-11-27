# MSI4HLPR helper device checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record: [0046](../design/0046-msi4nt-helper-device.md), proposed.
Not read in a guest. No MSI delivery, kernel build or guest load is claimed.

## Native host test

The requested WSL make invocation was attempted, but WSL refused startup
with `Wsl/Service/E_ACCESSDENIED`. The test was compiled and run natively
with MSYS2 MinGW-w64 GCC 16.1.0 on Windows, using:

```
gcc -std=c11 -Wall -Wextra -Werror -O2 src/qa/hmsihlpr_test.c -o src/build/hmsihlpr_test.exe
src/build/hmsihlpr_test.exe
```

Observed: `hmsihlpr: 250 checks, 0 failures`.

The shared pure query/dispatch and Unicode lookup core was executed.
It covers every query rejection class, unchanged buffer and zero bytes
on failure, exact and excess output capacities, all reply fields,
create/close, wrong majors and codes, unaligned storage, a callable
resolver pointer, host/system table entries and unknown names. The fake
IRQL supplies PASSIVE_LEVEL and DISPATCH_LEVEL queries, PASSIVE_LEVEL
lookup success and elevated lookup refusal before the fake export table
is called. No real IRP dispatch, device creation or kernel export table
was exercised by this test. Separate hosted lookup tests cover the old
MaximumLength tolerance, counted trailing and embedded NULs, odd lengths,
byte casts, empty input and truncation to 63 characters, alongside strict
helper rejection. The pure creation decision skips name collisions and
rejects success and other failure statuses as skip candidates.
The affinity test was also compiled with the same flags and run:
`haffinity_test` passed all 60 checks.
The native executable has 64-bit pointers;
a separate GCC `-m32` compile-only check of hmsihlpr.h passed the
16-byte query and 20-byte x86 reply assertions. The production adapter
still awaits the kernel build. The changed build_msvc.py passed a Python
AST syntax parse.

## Repository checks and imports

`python scripts/check-text.py` and `python scripts/check-lists.py` pass.
The latter reads the roadmap with fragments gathered in memory; the
shared roadmap file is not edited. Question 538 records the implemented
collision policy; questions 539 and 540 remain open.

No new external routine is called by the adapter: IoCreateDevice,
IoDeleteDevice, IoCompleteRequest, RtlInitUnicodeString and
KeGetCurrentIrql are already used by WDMHOST.SYS. Its allowed-import list
`scripts/imports/wdmhost.sys.allow` therefore stays unchanged. The MSVC
kernel build cannot be run in this task; checking the built binary's
imports is owed with that build.

## Owed readings

The MSVC build with warnings fatal, import verification, startup failure
and name collision skip, publication after level setup, actual dispatch
at both IRQLs, and all NT
3.1, 3.5, 3.51 and 4.0 guest rows of design record 0046, section 7 remain
owed. In each guest no separate MSI4HLPR.SYS is installed. Read the
callable reply, compare lookup with hosted imports, unknown NULL, MSI
connect/delivery/disconnect and host residency for retained pointers.
