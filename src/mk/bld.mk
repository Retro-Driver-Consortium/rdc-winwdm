# The SDK archives, the package (the GUI programs, the Explorer installer) and
# the media; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

sdk: build/winwdm.lib build/winwdm-vmm.lib

.PHONY: package
package: kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/WIN95/PORTCLS.SYS \
    build/FEAUDIO/QEMUAUD.INF build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE
	python3 installer/build_gui.py
	mkdir -p build/DESKTOP
	makensis -V2 installer/desktop.nsi

# The checks of the repository (docs/roadmap.md, task 0.4; scripts/README.md).
# tree-check: the text rule, the roadmap's lists and the kits' tools folder
# fallback (check-kits.py), over the git tree, so it
# needs git and runs from a clone. imports: each image of the release held
# to its list in scripts/imports, the PE images and the VMM images (LE);
# imports-package does the same for the programs and the installer that the
# package target builds, the Win16 programs (NE) among them.
.PHONY: tree-check imports imports-package
tree-check:
	python3 -I -B ../scripts/check-text.py
	python3 -I -B ../scripts/check-lists.py
	python3 -I -B ../scripts/check-kits.py
IMPORT_IMAGES = $(NT_IMAGES) $(VMM_IMAGES) build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/KS.SYS build/USBD.SYS build/WDMHOST.SYS build/WKNDIS.SYS build/HOSTCTL.EXE \
    build/WDMWAVE.DLL build/WAVETEST.EXE build/KITCHK.EXE
imports: $(IMPORT_IMAGES)
	python3 -I -B ../scripts/check-imports.py $^
imports-package: package
	python3 -I -B ../scripts/check-imports.py $(patsubst %,build/NT3/%,$(notdir $(NT_IMAGES)) SETUP.EXE INFO.EXE UNINST.EXE NTSVC.EXE) \
	    $(patsubst %,build/WIN3/%,$(notdir $(VMM_IMAGES)) SETUP.EXE INFO.EXE UNINST.EXE) build/DESKTOP/SETUP.EXE
