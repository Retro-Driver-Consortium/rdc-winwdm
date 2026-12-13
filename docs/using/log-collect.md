# Collect a diagnostic report

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

From the installed RDC WinWDM folder, run:

~~~text
HOSTCTL log collect REPORT.TXT
~~~

The unpacked kit provides `HOSTCTL.EXE` in its top-level folder. The
installed kit provides it in its main folder, including a base install
with optional components off. The standalone supplicant on Windows XP
and Server 2003 provides it in `%WINDIR%\WKWPASVC`. For a standalone
NDIS 6.20 install, use the copy at the top of the unpacked kit.
On Windows 98 and Me, Setup installs the kit's main folder too, with
no component ticked. (Draft wording for the maintainers.)

Use a new filename in an existing folder. HOSTCTL writes a complete
plain-text report and keeps any file already at that name. Exit code 0
means the report was saved, 1 means it could not be saved, and 2 means
the command was entered with the wrong arguments.

The attachment starts with the collector and system versions. It
contains three sections.

- **Event log rings** includes safe projections of the available live
  rings and the saved `WINWDM.LOG` and `WINWDM.OLD` snapshots on Windows
  9x. See [The Windows 9x log and trace switch](windows-9x-log.md).
- **NDIS and Wi-Fi state** includes the running providers' adapter
  status and counters and the supplicant's observed state. On the NT
  family the adapter status and counters need an administrator: run
  HOSTCTL from an administrator account, or the report marks them
  `not available: access denied`. On the NT family a known network name is represented by the first eight hex
  digits of its unsalted SHA-256. Common network names can be guessed
  from the digest. On Windows 9x the report records only the last
  supported state from the wireless window, including while it is
  hidden. The report omits the window's network name and suffixes.
- **Install/config snapshot** includes selected kit settings, installed
  image hashes and available file versions, and safe projections of the
  Setup logs in the caller's temporary folder.

The report is limited to 1 MiB. When a source reaches its input or
section limit, its output ends at a complete line and its status reads
`not available: size limit`. Collection continues with the other sources.
Exit code 0 still means the bounded report was saved. HOSTCTL publishes
the report only after the complete write and close succeed. Lines marked
`not available` give the reason a source or field was omitted. Collection leaves drivers,
adapter state, log settings and saved logs alone. Review the report
before attaching it to a field report.
