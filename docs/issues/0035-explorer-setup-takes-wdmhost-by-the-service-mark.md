# 0035 - Explorer Setup on NT 4.0 takes WDMHOST.SYS for its own by the service mark, not by its content

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Found by reading the code; not read in a guest. The released 1.7 does the same.

## How it is met

Setup records `HostService` when it registers the driver host. While the service still names `System32\drivers\WDMHOST.SYS`, an upgrade or repair treats that file as the kit's whatever it holds (`SystemHostOwned` in `src/installer/desktop.nsi`). Someone has to have put another file under that name since the kit's Setup ran, without changing the service.

## What is lost

That other file is overwritten by the kit's `WDMHOST.SYS`.
