# Collect a diagnostic report

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

From the installed RDC WinWDM folder, run:

~~~text
HOSTCTL log collect REPORT.TXT
~~~

The unpacked kit provides `tools\HOSTCTL.EXE`. The
installed kit provides it in its main folder, including a base install
with optional components off.
On Windows 98 and Me, Setup installs the kit's main folder too, with
no component ticked.

Use a new filename in an existing folder. HOSTCTL writes a complete
plain-text report and keeps any file already at that name. Exit code 0
means the report was saved, 1 means it could not be saved, and 2 means
the command was entered with the wrong arguments.

The attachment starts with the collector and system versions. It
contains two sections.

- **Event log rings** includes safe projections of the available live
  rings and the saved `WINWDM.LOG` and `WINWDM.OLD` snapshots on Windows
  9x. See [The Windows 9x log and trace switch](windows-9x-log.md).
- **Install/config snapshot** includes selected kit settings, installed
  image hashes and available file versions, and safe projections of the
  Setup logs in the caller's temporary folder. For WDM drivers,
  `Binding` identifies current adoptions. `File` can also identify a
  stale or pending adoption. `Kmdf=1` identifies a current WDM adoption
  whose driver imports the KMDF loader. Its `Framework` field reports
  the selected framework when available. `Kmdf=not available: read failed`
  means the import scan could not read the driver image.

On Windows 98, Me, 2000, XP and Server 2003, RDC WinWDM Info displays
selected WDM and KMDF details and log excerpts from the same report.

The report is limited to 1 MiB. When a source reaches its input or
section limit, its output ends at a complete line and its status reads
`not available: size limit`. Collection continues with the other sources.
Exit code 0 still means the bounded report was saved. HOSTCTL publishes
the report only after the complete write and close succeed. Lines marked
`not available` give the reason a source or field was omitted. Collection leaves drivers,
log settings and saved logs alone. Review the report
before attaching it to a field report.
