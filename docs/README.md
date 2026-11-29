# Documentation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The documents of this repository:

- [Building](build.md): the build, the PCI test device and QEMU
- [Using WINWDM](using/install.md): installing, the source interface and the WDM driver host, with [the NDIS layer](using/ndis.md), [AVStream capture drivers](using/avstream.md) and the other pages of `using/`
- [Roadmap](roadmap.md): RDC USB release scope, later-release WINWDM phases and tasks, decisions and open questions; [Roadmap, release 2](roadmap-release-2.md): additional tasks of release 2 and later
- [Design records](design/README.md)
- [Test records](testing/README.md)
- [Legal and provenance](legal-provenance.md)
- [Issues](issues/README.md)
- [References](references/README.md): where each third-party document is fetched

How to install and use WINWDM is summarised in `README.md` at the repository's root, with the detail in [using/install.md](using/install.md), [using/source-interface.md](using/source-interface.md) and [using/wdm-driver-host.md](using/wdm-driver-host.md), and how to build it in [build.md](build.md) (the sections the imported README carried keep their titles there); its guest results are in `src/qa/RESULTS.md` and `src/qa/evidence/`. The checks of this repository are in `scripts/README.md`.
