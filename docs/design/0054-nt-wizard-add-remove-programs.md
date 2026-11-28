# 0054. Add/Remove Programs entry for the NT wizard

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** behavior directed by the maintainers.

**Roadmap:** task 0.10-R, the NT wizard on NT 4.0.

The NT wizard "must write the Add/Remove Programs entry (HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit, DisplayName WINWDM, UninstallString to the installed UNINST.EXE, exactly what KITCHK src/qa/guest_check.c:121 checks) when it runs on NT 4.0 or later, and its uninstaller must remove it. On NT 3.x it writes none." (maintainers)

Use the runtime NT family and major version from GetVersion, as read by
KITCHK. Write both values as REG_SZ and quote the installed executable path
so that Windows can launch it from a directory with spaces. Publish the
entry after Program Manager registration succeeds. If a registry write
fails, roll back the entry and the install. If deletion fails, retain the
kit and its installation marker for an uninstall retry. An absent entry
during uninstall is success, including for kits installed before this
change. The existing approximate WDM choice is still written and removed
when selected, including on NT 3.x, with its own ownership marker.

Extend the install rollback host test to check NT 3.x, NT 4.0 and later,
the registry values and their termination, partial writes, and a deletion
failure followed by retry. Build the plain NT kit and check its imports.
Read the NT 4.0 wizard cycle and Info target cycle using the new kit,
including the Add/Remove Programs check in KITCHK.
