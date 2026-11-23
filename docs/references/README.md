# references

Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Specifications, driver kits and other third-party documents are not tracked (`AGENTS.md`, "Third-party material and provenance"). This file records where to fetch each one: filename, version, SHA-256, URL. Anything placed in this folder but this file is git-ignored.

Named by the imported tree and not yet recorded with a SHA-256:

| What | Named in | Source |
|---|---|---|
| `wdm.h` of the Microsoft.Windows.WDK.x64 package, version 10.0.28000.2526 (WDM 6.0), the tree's reference for its version constants | `README.md`, first paragraph | https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526 |
| Microsoft's `IoIsWdmVersionAvailable` table of WDM versions | `README.md`, second paragraph | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable |
| `ScsiPortInitialize` | `README.md`, "Native NT SCSI miniports" | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/srb/nf-srb-scsiportinitialize |
| `KsPinDataIntersection` | `README.md`, "Kernel Streaming on native NT" | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspindataintersection |
| QEMU's `pci-testdev` specification | `README.md`, "PCI test device" | https://www.qemu.org/docs/master/specs/pci-testdev.html |

The WDM 1.0 surface of roadmap task 1.1 and the NDIS documents of design record 0002 are recorded here, each with its SHA-256, when a record first cites a section of them. The toolchain's sources (NSIS 3.11, Open Watcom, JWlink) are named in `README.md`, "Build on Linux", and are recorded with their versions and hashes by roadmap task 0.7.

To check a copy: `sha256sum <file>`, or `certutil -hashfile <file> SHA256`.
