# The SDK archives, the package (the GUI programs, the Explorer installer) and
# the media; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

sdk: build/winwdm.lib build/winwdm-vmm.lib

# The package carries the optional NDIS component and, with it, the WPA
# supplicant (design record 0031, section 3.5, question 293, and record 0036,
# section 3.13): the NT 3.x wizard built with --ndis --wpa and the Explorer
# installer with /DWITH_NDIS /DWITH_WPA, each component off by default.
NDIS_PACKAGE = build/WKNDIS.SYS build/WKNDIS3.SYS build/WKNDIS31.SYS build/WKNDIS95.SYS \
    build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS $(NDIS51_9X_IMAGES) ndis/oemsetup.inf ndis/wkndis95.inf
WPA_PACKAGE = build/WPADET.EXE build/WKWPA.EXE build/WKWPASVC.EXE build/DESKTOP/WPA/SETUP.EXE
.PHONY: package
package: kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS \
    build/FEAUDIO/QEMUAUD.INF build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE build/STREAM.SYS \
    build/WIN95/WDMWAV16.DRV build/WIN95/WDMWAV16.INF $(NDIS_PACKAGE) $(WPA_PACKAGE) build/W120/WKW120A.SYS build/W120/WKW1209.SYS
	python3 installer/build_gui.py --nt3-only --ndis --wpa
	mkdir -p build/DESKTOP
	makensis -V2 -DWITH_NDIS -DWITH_WPA installer/desktop.nsi

# The Explorer installer compiled from the package's images, plain and with
# the NDIS component, and every file it packs held to the build's by size and
# SHA-256 (task 7.4; docs/testing/installer-compile-check.md). makensis on
# Windows refuses the script's forward-slash File paths, which the Linux build
# reads (question 239), so there the check compiles a scratch copy with
# backslashes; on Linux it compiles the script as it stands. It needs the
# images build_msvc.py writes.
nsis-check:
	python3 -I -B installer/check_nsis.py

# The checks of the repository (docs/roadmap.md, task 0.4; scripts/README.md).
# tree-check: the text rule, the roadmap's lists and the kits' tools folder
# fallback (check-kits.py), over the git tree, so it
# needs git and runs from a clone. imports: each image of the release held
# to its list in scripts/imports, the PE images, the VMM images (LE) and the
# Win16 program (NE); imports-package does the same for the programs and the
# installer that the package target builds. check-imports, run by check,
# reads the reader's cases and the listed NE, LE and PE images the build
# has made under build/, holding each to its list; each image the build has
# not made is printed and not read, since a host with no Open Watcom or no
# Windows build host has none. It reads the images the build has made and
# makes none, so it must not run in the same parallel invocation as an image
# producer: src/installer/cloud-build.sh builds first and runs check in a
# second invocation.
.PHONY: tree-check imports imports-package check-imports nsis-check
tree-check:
	python3 -I -B ../scripts/check-text.py
	python3 -I -B ../scripts/check-lists.py
	python3 -I -B ../scripts/check-kits.py
NE_LE_IMAGES = build/W16CHECK.EXE build/WIN95/WDMWAV16.DRV build/WIN3/SETUP.EXE build/WIN3/INFO.EXE build/WIN3/UNINST.EXE \
    $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/cmtrace/WINWDM.386 build/WKW120.VXD build/W120/WKW120.SYS build/W120/WKW1209.SYS $(NDIS51_9X_IMAGES) build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS \
    $(patsubst build/%,build/WIN3/%,$(VMM_IMAGES)) \
    build/WKCLASS.SYS build/WKMISS.SYS build/WKNOTIFY.SYS build/WKSHARE.SYS build/WKSTOP.SYS \
    build/WKMSIQ.SYS build/MSIQ.EXE build/WKMSICM.SYS build/WKMSICR.SYS build/WDMHOSTF.SYS \
    build/WKUSBD.SYS build/WWXPLOCK.SYS build/WWXPPCI.SYS build/WWXPCACH.SYS build/WKLVREG.EXE build/WKCMSS.VXD build/CMSS.EXE build/QAINFO/INFO.EXE build/PMCHECK.EXE build/GATETEST.EXE \
    build/WWXPMEM.SYS build/WWXPVAL.SYS build/WWXPOWN.SYS build/WWXPNC.SYS build/WWXPSECT.SYS build/WWXPCX8.SYS build/WWXPDSP.SYS build/WWXPDPC.SYS \
    build/WWXPID.SYS build/WWXPCOND.SYS build/WWXPVER.SYS build/WWXPSKU.SYS build/WWXPPID.SYS \
    build/WWXPRTL.SYS build/WWXPNLS.SYS build/WWXPUP.SYS build/WWXPGTH.SYS build/WWXPGTM.SYS build/WWXPDIV.SYS build/WWXPDVF.SYS \
    build/WWXPZON.SYS build/WWXPREG.SYS build/WWXPTMR.SYS build/WWXPCAN.SYS \
    build/WWXPUUI.SYS build/WWXPBST.SYS build/WWXPREN.SYS \
    build/WWXPSEC.SYS build/WWXPCPU.SYS build/WWXPADR.SYS build/WWXPVFY.SYS build/WWXPHRD.SYS build/WWXPVDV.SYS build/WWXPSYS.SYS \
    build/WWXPFIL.SYS build/WWXPSEH.SYS build/WWXPDBG.SYS build/WWXPDSK.SYS build/WWXPDSX.SYS build/WWXPVOL.SYS \
    build/WWXPBUG.SYS build/WWXPRNG.SYS build/WWXPRSN.SYS
IMPORT_IMAGES = $(NT_IMAGES) $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/cmtrace/WINWDM.386 build/WKCMPOW.SYS build/CMSHUT.EXE build/W16CHECK.EXE \
    build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS build/KS.SYS build/USBD.SYS build/STREAM.SYS build/WKSTRML.SYS build/WKSTRMD.SYS build/WKSTRDC.SYS build/WKAVST.SYS build/WDMHOST.SYS build/WKSCSIT.SYS build/WKNDIS.SYS build/W120/WKW120.SYS build/HOSTCTL.EXE \
    build/WDMWAVE.DLL build/WIN95/WDMWAV16.DRV build/WAVETEST.EXE build/KITCHK.EXE build/STRMTEST.EXE build/AVSTEST.EXE
imports: $(IMPORT_IMAGES)
	python3 -I -B ../scripts/check-imports.py $^
imports-package: package
	python3 -I -B ../scripts/check-imports.py --nt3-variant wpa $(patsubst %,build/NT3/%,$(notdir $(NT_IMAGES)) SETUP.EXE INFO.EXE UNINST.EXE NTSVC.EXE) \
	    $(VMM_IMAGES) build/DESKTOP/SETUP.EXE build/WIN95/WDMWAV16.DRV build/WIN95/KS.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS
check-imports:
	@images="$(wildcard $(NE_LE_IMAGES))"; missing="$(filter-out $(wildcard $(NE_LE_IMAGES)),$(NE_LE_IMAGES))"; \
	if [ -n "$$missing" ]; then echo "check-imports: not built, not read: $$missing"; fi; \
	if [ -n "$$images" ]; then python3 -I -B ../scripts/check-imports.py $$images; \
	else python3 -I -B ../scripts/check-imports.py --self-test; fi
check: check-imports
