# WDMHOST shutdown order

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0048. The change was not read in a guest.

- The native Windows build of `hshutdown_test` ran 39 checks in seven cases with no failures. The cases cover an empty tree, the early notification, a disk and its controller, nested hubs with siblings, multiple roots, an unanswered child, and an unanswered root. An unanswered child leaves its ancestors and all hardware roots available while the other trees' child passes proceed.
- The x86 `WDMHOST.SYS` build succeeded. Its 105 imports match `scripts/imports/wdmhost.sys.allow`. The import reader's 88 self-test cases passed.
- Six kernel PE export directories were read. All export `IoRegisterShutdownNotification` and `IoUnregisterShutdownNotification` and omit `IoRegisterLastChanceShutdownNotification`. SHA-256 prefixes for the binaries read are NT 3.1 `3a73765d37b3`, NT 3.5 `53fbab64fc65`, NT 3.51 `16a0f9e28f3e`, NT 4.0 `50732823246e`, and NT 4.0 SP6a `a019784c86f2` (UP) and `5013668d9d88` (MP). The repository's Windows 2000 RTM export catalog includes the last-chance name.

The bootmore failure preceded this change. The two-start NT 4.0 UHCI write and reread, the native disk shutdown trace, and restart with firmware hand-back omitted on NT 3.1 through 4.0 are still owed.
