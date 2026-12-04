# Hosted driver unload policy

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0047 records the agreed rule, the host wiring and the rundown limits.

## Native tests

From the repository root, with native GCC and its pthread runtime:

```
gcc -std=c11 -Wall -Wextra -Werror -O2 -pthread src/qa/hunload_test.c -o src/build/hunload_test.exe
src/build/hunload_test.exe
```

`hunload_test` passed 297 checks. The fixtures exercise partial stack construction, REMOVE allocation failure and retry for an already removed node with live membership, duplicate and stale tokens, aggregate object, IRP and work counts, unresolved rundown and dependency evidence, and admission after reload mapping failure, clean entry failure and a successful retry. They verify that failed entry keeps the service resident when any rundown blocker remains. They also check both AddDevice and unload race orders and one callback before release, including retention when a callback leaves unresolved work. The fixtures exercise the policy and executor with simulated driver callbacks.

Of 87 C host-test targets attempted with native GCC, 48 passed. Of the other 39, 35 failed to compile or link, three needed the unavailable 32-bit C runtime, and `hrundown_test` timed out. The separate 32-bit NDIS layout compile passed. Of 17 script self-tests, 15 passed using inherited permissions for temporary directories. The hosted fallback still failed to compile with the native pointer widths, and the loader probe could not launch its checker.

## Driver host

The `host` group in `src/installer/build_msvc.py` built WDMHOST.SYS with MSVC 6.0 and the Windows 2000 and NT 4.0 DDKs. `python -I -B scripts/check-imports.py src/build/WDMHOST.SYS` passed with 88 self-test cases and 105 imports against the existing list.

Source inspection found all five final REMOVE sends using the common membership boundary in `hbus.c`. Claims run on the PnP system worker. Ordinary hosted stacks remain resident when object-manager references or other asynchronous execution cannot be proven clear. No actual DriverUnload, image reclamation or replug after reclamation was observed. Not read in a guest.

## Repository checks

```
python scripts/check-text.py
python scripts/check-lists.py
```

The text check passed its 60 self-test cases and the repository ASCII, CRLF and document-notice checks. The list check passed with 41 ticked tasks, consistent summaries and unique task numbers, including gathered fragments.
