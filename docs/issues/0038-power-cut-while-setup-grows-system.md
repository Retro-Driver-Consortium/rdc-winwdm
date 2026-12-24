# 0038 - NT 3.1 to 4.0: a power cut while SYSTEM has just grown can leave Windows without a start

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, a known limit; see also [issue 0034](0034-nt31-power-cut-at-driver-host-first-start.md). The released 1.7 does the same.

## How it is met

Setup, Uninstall and HOSTCTL flush the registry and then the volume after each step that adds to `HKEY_LOCAL_MACHINE\SYSTEM` ([record 0177](../design/0177-upgrade-in-place.md)). When `SYSTEM` has grown, its new length is on the disk only with the file record, and `SYSTEM.ALT` grows with it. A power cut between the two flushes can leave both unreadable to the loader. A volume flush that fails is passed over. Any program that adds to the registry opens the same gap.

## What is lost

Windows does not start. The files can be repaired only from another system or by installing Windows again.
