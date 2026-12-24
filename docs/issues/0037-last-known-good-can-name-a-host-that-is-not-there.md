# 0037 - USB boot: the Last Known Good set can name a driver host file that is not there

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, a limit taken in [record 0177](../design/0177-upgrade-in-place.md). Not read in a guest for this case. The released 1.7 does the same.

## How it is met

Only on a computer whose Windows NT starts from a USB disk through `WDMHOST` (`Start` 0), with Windows on FAT. Setup replaces `WDMHOST.SYS` with the service pointed at the second copy, `RDCWDMH.SYS`, and writes only the current control set. A power cut in the move can lose the name `WDMHOST.SYS`, which the Last Known Good set can still name. After a start from the copy, the next Setup or Uninstall can also delete the copy while Last Known Good names it.

## What is lost

A start with Last Known Good chosen then does not find the driver host, and Windows does not start from the USB disk. The normal start works until the files are put back.
