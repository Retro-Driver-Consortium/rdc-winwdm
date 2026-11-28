# 0054. Add/Remove Programs entry for the NT wizard

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It is agreed once an independent review agrees it under the
maintainers' blanket decision (maintainers: "Existing and future"; maintainers:
"Yes, covers rdc-winwdm (Recommended)"; `docs/roadmap.md`, question 11).

**Roadmap:** task 0.10-R, the NT wizard on NT 4.0.

The NT wizard "must write the Add/Remove Programs entry (HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit, DisplayName WINWDM, UninstallString to the installed UNINST.EXE, exactly what KITCHK src/qa/guest_check.c:121 checks) when it runs on NT 4.0 or later, and its uninstaller must remove it. On NT 3.x it writes none." (maintainers)

Use GetVersion to require the NT family and a major version of at least 4
in the NT wizard. KITCHK requires the entry in /pci mode on systems with
major version 4 or later. This also covers Windows 95 and 98, where the
Explorer installer writes the entry. Write both values as REG_SZ and quote
the installed executable path so that Windows can launch it from a
directory with spaces. Publish the entry after Program Manager
registration succeeds. If a registry write fails, roll back the entry
and the install. If deletion fails, retain the
kit and its installation marker for an uninstall retry. An absent entry
during uninstall is success, including for kits installed before this
change. The existing approximate WDM choice is still written and removed
when selected, including on NT 3.x, with its own ownership marker.
WdmApproximate shares the Uninstall\WdmKit key with DisplayName and
UninstallString. Rollback and uninstall remove the owned choice before
deleting the whole key, which also removes any remaining values in it.

Extend the install rollback host test to check NT 3.x, NT 4.0 and later,
and that a Windows 95 version leaves the entry untouched. Check the registry
values and their termination, partial writes, and a deletion failure followed
by retry. Build the plain NT kit and check its imports.
Read the NT 4.0 wizard cycle and Info target cycle using the new kit,
including the Add/Remove Programs check in KITCHK.
