# RDC WinWDM Info readings on every system

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These are single QEMU emulator readings for design record 0170, which
amends 0145. The final TEST kits were built from the branch at
`f625232b1` and `2fdb532c3` for the NT5 and Adopt and Release legs,
and `ee18c7a0d` for the other legs. The Windows 2000 base-only leg
used `2fdb532c3`. After the merge review, Adopt and Release were read
again on Windows 2000, XP and XP x64 with the kit built from
`232355f5b`, and Setup maintenance with Info open was read again on
Windows XP and Windows 98 Second Edition with the final kit built from
`0804f3668`.

## 1. Read and passed

| System | State read | Result |
| --- | --- | --- |
| Windows 98 First Edition, 98 Second Edition, Me, 2000, XP, XP x64 and Server 2003 | Base-only Setup, then Info | Info opens, shows Summary, Drivers, KMDF and Logs, and Refresh works. |
| Windows 98 First Edition | WDM 1.20 option installed | Drivers and the WKW120 ring in Logs agree with the independent `HOSTCTL log collect` report. |
| Windows 95 OSR2, NT 4.0 and NT 3.51 | Old page | The old Info page opens. |
| Windows 98 Second Edition | Uninstall during Refresh | The Info window closes and Uninstall removes its files. |
| Windows 98 Second Edition and XP | Maintenance with Info open | Setup sends `WM_CLOSE` to Info and continues. Setup exits with 0 or 3010, Info is gone, and maintenance restores `INFO.EXE` byte for byte from a marked copy. |
| Windows XP | Adopt and Release as administrator through Info | Passed. The ImagePath and in-use list changed on Adopt and returned to their original states on Release. |
| Windows XP x64 | Adopt and Release as administrator through Info | Passed by replaying the saved run through the corrected judge. The judge originally failed to match the UTF-16 `cscript` output on the serial port. The saved log showed the expected states. |
| Windows 2000 | Adopt and Release as administrator through Info | Passed. The ImagePath and in-use list changed on Adopt and returned to their original states on Release. The test service was registered through setupapi, because 2000 has no `sc.exe`. The direct HOSTCTL sequence on a second service also passed with exit code 0 for both writes. |
| Windows 2000, XP and XP x64 | Adopt and Release as administrator through Info, kit `232355f5b` | Passed on all three. The adopted check, the released check and Setup all passed. Info parsed the per-line `HOSTCTL wdm120 inuse` output. |
| Windows XP and Windows 98 Second Edition | Maintenance with Info open, final kit `0804f3668` | Passed. On XP all six checks passed. On 98 Second Edition Setup and the maintenance exited 0 and the old Info process had exited, in 77 seconds. This exercises Setup's bounded retry before it would abort over a locked `INFO.EXE`. |

For Adopt and Release, the guests ran
`Setup /S /KMDF=none /WDM120 /WDM=6.00`. On XP and XP x64 the test used `sc.exe` to
create the throwaway service `RDCINFOA` from a copy of `beep.sys`.
Typing the service name in Info and choosing Adopt set its ImagePath
to `System32\Drivers\WKS600L_RDCINFOA.SYS` and listed the service in
`HOSTCTL wdm120 inuse`. Release restored the original ImagePath and
`inuse` listed nothing. The same Adopt, in-use and Release sequence
run directly with HOSTCTL on a second service passed, with exit code 0
for both writes. See [record 0170, section 12](../design/0170-info-on-every-system.md#12-amendment---adopt-and-release-inside-info).

The guest readings found that making every tab button a tab stop kept
keyboard users from reaching the Service name drop-down. Only the
first tab button is now a tab stop. Collection could also leave focus
on no control. Focus now returns to Refresh. The adoption leg needs
the WDM loader stubs, which Setup places only with `/WDM120 /WDM=6.00`.

The maintenance result covers the installed kit version. Setup
refuses an installed different kit version with exit code 2 and the
message "Unrecognized or unreadable installation record". An upgrade
across kit versions has no reading. See [record 0153](../design/0153-release-kit-by-windows-level.md).

## 2. Readings still owed

- The [install.md](../using/install.md) captures for Windows 98 First
  Edition, 98 Second Edition, Me, 2000 and Server 2003. The
  `TODO(infoall)` markers remain. The retaken XP, XP x64 and Windows
  95 captures are in [README.md](../../README.md).
- The x64 KMDF block against `HOSTCTL kmdf status` with a WDM
  adoption that uses KMDF. Check the selected framework and the
  "Used by:" list.
- The Windows 98 Second Edition collection timing under TCG with WDM
  and KMDF installed, to set the shipping limit with margin.
- On the final kit, the non-administrator note and the disabled
  Service name field and Adopt and Release buttons for a standard
  user. The host tests cover this, and an earlier standard-user
  reading was run on Windows XP.
- In a guest, verify that the tabs and Refresh are locked and Cancel
  is unavailable during an Adopt or Release write. The host tests
  cover this.

## Audio page: two findings left open in 1.7

The maintainers accept these for 1.7; both go to 1.8.

- Medium. With a large system font (20 pixels) on a 640x480 display, and
  several rare states at once, Info leaves out one line of the Audio page, so
  that nothing lies on the footer: the standing "Changes take effect" line,
  or the reason the page is read-only when there is also a result. With the
  normal 16-pixel font nothing is left out, except the group's explanation if
  write access is lost during an Apply.
- Low, test only. The host test does not run Setup's own window moves; NT 3.1
  Setup's real page was checked by picture.
