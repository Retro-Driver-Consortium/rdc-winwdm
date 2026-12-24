# 0201 - The Program Manager wizard installs the driver host

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Amends records [0006](0006-reported-levels.md) (section 13.5), [0031](0031-desktop-installer-components.md) and [0177](0177-upgrade-in-place.md).

## 1. The decision and what was there

1.8's NT 3.x Setup installs `WDMHOST.SYS` and registers the host itself, as Explorer Setup does on NT 4.0, so that no command has to be typed (maintainers). The case that showed the need: rdc-usb-windows' Setup, run right after the wizard on NT 3.51, answers that rdc-winwdm was not found, since no `WDMHOST` service is there.

The wizard never did this. It places the kit's files and the `WdmKit` service, and stages its level and audio choices under the kit's uninstall key for `HOSTCTL install` or `HOSTCTL host register` to apply (record 0006, section 13.5; `docs/using/install.md`). No record and no commit message gives a reason against registering.

The wizard also runs on NT 4.0, from Program Manager. Everything below holds there too: the host runs on NT 3.1 to 4.0.

## 2. What Setup does

In every run that ends with an installed kit (first installation, upgrade, repair or change), after every other part of the kit and before `HOSTCTL early auto` (record 0190, section 3), the wizard runs

    host\HOSTCTL.EXE host register /setup

from the folder it was started from, where `WDMHOST.SYS` is. It is the command itself, not a second copy of it, and the one Explorer Setup runs on NT 4.0. Its exit code:

| Code | Meaning | The wizard |
|---|---|---|
| 0 | the service was made | the host is the kit's (section 3) |
| 1 | a service of the name was already there | leaves it: its drivers, levels and start stay |
| 2 | the image or the service could not be made | says so and ends with a failure; the rest of the kit stays |

The command copies the staged levels and audio choices into a service it makes. In a service that is there it leaves the levels, and copies an audio choice only where the service has none, as it does today. `/setup` leaves early start to the call of `early auto` that follows, which the wizard already makes under record 0190's rules.

The command makes the service first and writes the levels after. A cut between the two leaves a service without the chosen levels; the next run finds it there and does not copy them. The host then reports its defaults, and the level is set by running Setup again and choosing it. Explorer Setup on NT 4.0 has the same moment.

## 3. Whose the host is

As Explorer Setup, the wizard records a host that it made as `HostService` = `1` under the kit's uninstall key. From then on the wizard reads and writes the levels at the service's key (`hostOwnership`, `src/gui/service.c`).

The wizard writes the value before it runs the command, and only when no `WDMHOST` service is there, and flushes it. A run that is cut after that leaves either the mark and the service, which is the kit's, or the mark and no service, and the next run registers. When a run that wrote the mark gets the answer 1, or any other failure with no service there afterwards, it takes the mark back. A failure after the service was made leaves the mark. The wizard waits for the command to end, as Explorer Setup does, so that it never reads the answer of a command that still runs.

A host registered before, by `HOSTCTL` or by another program, has no mark and gets none. A mark that a cut left without a service is taken over by whatever service is made next, so a `HOSTCTL host register` typed between the cut and the next run of Setup counts as the kit's.

## 4. Upgrade, repair and removal

- **From 1.7 without a registered host:** the upgrade ends with the step of section 2, so the host is there after it.
- **From 1.7 with one:** record 0177 replaces its `WDMHOST.SYS` as before; the command answers 1 and leaves the service, its levels and its drivers.
- **Repair:** a kit's host that was removed by hand is registered again.
- **Uninstall of a kit whose host is the kit's and has no driver:** after `early restore` and `winmm remove`, the installed `HOSTCTL.EXE` runs `midi remove`, `wave remove` and `host unregister`, as Explorer Setup's uninstaller does. While Windows starts from a USB disk through the host (its `Start` is 0, or that cannot be read) Uninstall stops before it removes anything. It also stops when `HOSTCTL.EXE` is missing: only that removes the host.
- **A host with drivers stays.** Both uninstallers, the Program Manager wizard and Explorer Setup's, keep a host of the kit's own that has a subkey under `Drivers`, and say so: deleting the service would delete the keys another program or the user wrote there. This changes Explorer Setup's uninstaller, which removed the host and those keys with it (record 0172, section 6). Both uninstallers refuse, before removing anything, while Windows starts through the host, whoever made it (record 0190).
- **Uninstall otherwise:** as today: the host stays, with the start it had.

## 5. A failed or cut-off Setup

The command copies `WDMHOST.SYS` under another name, moves it into place and flushes the volume before it makes the service, and commits the registry right after (`hostPrepare`, `wkhiveflush.h`). The service is made with demand start, so a Windows that starts from a cut at any point does not load a half-written file. Early start is set afterwards by `early auto`, under record 0190's own order. The registry commit on NT 3.1 to 4.0 is the shared one, with its limits: a volume that cannot be flushed fails nothing, and a cut inside the flush can leave a `SYSTEM` hive unreadable for that instant ([the readings](../testing/kmdf-nt3-own-route.md)). A change to the shared commit reaches this path too.

A Setup that fails before the step has registered nothing. The step is after the last step that rolls a first installation back.

## 6. Tests

- Host tests over `gui/install.c` (`src/qa/install_rollback_test.c`): the command run and its place in the order; the mark before it and taken back on 1 and 2; a failure reported with the kit kept; upgrade with and without a service; uninstall of an own host, of another's and of one with drivers; the refusal under USB boot.
- Guests, NT 3.1, 3.50 and 3.51 on NTFS: a first installation with a power cut right after it, then a start; rdc-usb-windows 0.2.1.0's Setup right after; upgrade from 1.7 with and without a registered host; uninstall. FAT is the extra case.
