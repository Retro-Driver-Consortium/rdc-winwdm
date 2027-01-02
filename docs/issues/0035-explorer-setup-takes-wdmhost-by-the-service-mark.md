# 0035 - Explorer Setup on NT 4.0 takes WDMHOST.SYS for its own by the service mark, not by its content

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0, held by a host test and [read on QEMU](../testing/release-1.11.0.0-readings.md) on NT 4.0. Found by reading the code; 1.7 to 1.10 do it.

## How it is met

Setup records `HostService` when it registers the driver host. While the service still names `System32\drivers\WDMHOST.SYS`, an upgrade or repair treats that file as the kit's whatever it holds (`SystemHostOwned` in `src/installer/desktop.nsi`). Someone has to have put another file under that name since the kit's Setup ran, without changing the service.

## What was lost

That other file was overwritten by the kit's `WDMHOST.SYS`.

## What is done

The service names the file, so Setup still puts its own in place. Where the file there is not this kit's, the installed kit's or one of a released kit, by its bytes or its size and SHA-256, Setup first keeps it beside it as `WDMHOST.B01`, or the next free number up to `.B99`, and says so in its log. Where that cannot be done, Setup stops and the file stays. Uninstall leaves the copy. A damaged file of the kit's is kept the same way.

## What stays

On FAT, a power cut right after the copy is made can lose the copy's name while the kit's file is in place.
