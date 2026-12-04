# 0060. Import lists for the NT 3.x wizard builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' decision on proposed design records
(roadmap question 11) and the independent review's agreement.

**Roadmap:** task 0.4, the import checks.

The w32 group builds the plain NT 3.x wizard. build_gui.py can put
an NDIS wizard, or the package's NDIS and WPA wizard, at the same
NT3 paths. The WPA service setup and removal code in src/gui/install.c and the
WPA control handling in src/gui/gui.c change the imports.
The audit needs the same build choice as the producer.

Keep one exact import list for each distinct NT3 import surface.
Use plain lists by default. Accept an explicit --nt3-variant with
plain, ndis and wpa values. The packaging audit selects wpa and the
build guide gives the selection for each Watcom audit. The NDIS
cycle fixture takes the ndis selection for both its NT3 and FAIL
folders. Assign the variant from the build command, independent of
the image's import table and the contents of its staging folder.
Other images retain their existing list selection. Refresh the separate
QAINFO list from the documented info-probe build so make check can
also audit that image. The audit still
fails on an unexpected import and on an expected import that is absent.

Exercise list selection and both comparison failures in the reader's
host tests. Build and audit the plain, NDIS, NDIS cycle and WPA wizards
with Open Watcom, and run make check, make imports and the tree checks.
The audit changes no wizard code or installed files.
