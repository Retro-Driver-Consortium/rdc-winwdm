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
NDIS_PACKAGE = build/WKNDIS.SYS build/WKNDIS3.SYS build/WKNDIS31.SYS build/WKNDIS95.SYS build/RDCN95.SYS build/WKNDIS6.SYS build/WKNDIS6.ID build/RDCCNG.SYS build/RDCCNG.ID \
    build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS $(NDIS51_9X_IMAGES) $(NDIS6_NETDI_IMAGES) ndis/oemsetup.inf ndis/wkndis95.inf
WPA_PACKAGE = build/WPADET.EXE build/WKWPA.EXE build/RDCWPA3.EXE build/WKWPASVC.EXE
.PHONY: package stage-kmdf wks600-inputs imports-wks600
# Built on Windows by build_msvc.py w600s and build_x64.py wks600l wks600u.
wks600-inputs: build/W600S/WKS600L.SYS build/W600S/WKS600U.SYS build/W600SX64/WKS600L.SYS build/W600SX64/WKS600U.SYS
	python3 -I -B installer/check_nsis.py --wks600-inputs

imports-wks600: wks600-inputs
	python3 -I -B ../scripts/check-imports.py build/W600S/WKS600L.SYS build/W600S/WKS600U.SYS build/W600SX64/WKS600L.SYS build/W600SX64/WKS600U.SYS

stage-kmdf:
	@if ! python3 installer/stage_kmdf.py --verify --quiet; then \
	    test -n "$(WDF_REDIST)" || { echo "Set WDF_REDIST to the WDK 8.1 redist/wdf folder." >&2; exit 1; }; \
	    python3 installer/stage_kmdf.py --wdf "$(WDF_REDIST)"; \
	fi

package: build/DESKTOP/WPA/SETUP.EXE
package: build/WKN6XP/WKN6.SYS build/WKN6XP/WKN6.ID
package: build/WKN62K/WKN6.SYS build/WKN62K/WKN6.ID
package: build/WKN6X64/WKN6.SYS build/WKN6X64/WKN6.ID


# KMDF_PACKAGE_OPTIONS supplies the positive, per-architecture build sequence
# and any expected owner bounds (package_own_kmdf.py --help).
# Ignore the retired lane-only option in existing build invocations.
package: route-0150-inputs imports-wks600 stage-kmdf build/WKWDFX.EXE build/WKWDFXG.EXE build/WKWDFXG.SHA kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS \
    build/FEAUDIO/QEMUAUD.INF build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE build/STREAM.SYS \
    build/WIN95/WDMWAV16.DRV $(NDIS_PACKAGE) $(WPA_PACKAGE) build/W120/WKW120A.SYS build/W120/WKW1209.SYS
	python3 installer/build_gui.py --nt3-only --ndis --wpa
	mkdir -p build/DESKTOP
	python3 installer/stage_kmdf.py --verify
	python3 -B installer/package_own_kmdf.py $(filter-out --allow-no-owner,$(KMDF_PACKAGE_OPTIONS))
	python3 -I -B installer/kmdf98.py check
	makensis -V2 -DWITH_NDIS -DWITH_WPA -DKMDF_OWN_PAIR installer/desktop.nsi
	python3 -I -B installer/route0150.py --desktop

# The loose kit requires both prebuilt x86 KMDF images (design record 0101,
# question 786). The loader uses the separate MSVC group and the library
# uses WDK 7.1.
build/WDFLDR.SYS:
	@echo "$@ is missing: build it with src/installer/build_msvc.py wdfldr on the Windows build host and copy its build folder here" >&2; exit 1

build/kmdf/x86/WDF01000.SYS:
	@echo "$@ is missing: build it with src/installer/build_kmdf.py and WDK 7.1 on the Windows build host and copy its build folder here" >&2; exit 1

# The Desktop installer embeds this set together. The receipts also travel
# with a Windows build tree copied to the cloud packager.
.PHONY: route-0150-inputs
route-0150-inputs: build/W120/WKW120.SYS build/WKW120.VXD build/N51/WKN6R.SYS
	python3 -I -B installer/route0150.py

# Production packages require and audit both x86 native service images.
build/WKWDFH.SYS build/WKWDFB.SYS:
	@echo "$@ is missing: build it with src/installer/build_msvc.py wkwdfh on the Windows build host and copy its build folder here" >&2; exit 1

package: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS

# The own KMDF cold payload of Setup on 98 SE and Me (design record 0146):
# the 98-family pair from build_kmdf.py --peldr-loader and the WKW120.VXD and
# provider detector of build_msvc.py --kmdf-cold-kit, checked against each
# other by kmdf98.py, which writes build/KMDF98. A kit without it is refused.
KMDF98_INPUTS = build/kmdf/peldr-x86/WDFLDR.SYS build/kmdf/peldr-x86/WDF01000.SYS \
    build/kmdf/peldr-x86/build-metadata.json build/WKW120.VXD
build/kmdf/peldr-x86/WDFLDR.SYS build/kmdf/peldr-x86/WDF01000.SYS build/kmdf/peldr-x86/build-metadata.json:
	@echo "$@ is missing: build it with src/installer/build_kmdf.py --peldr-loader build/WDFLDR.SYS on the Windows build host and copy build/kmdf/peldr-x86 here" >&2; exit 1
build/KMDF98/KMDF98.NSH: $(KMDF98_INPUTS) installer/kmdf98.py
	python3 -I -B installer/kmdf98.py package
package: build/KMDF98/KMDF98.NSH
.PHONY: imports-own-kmdf
imports-own-kmdf: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS build/WKWDFX.EXE
	python3 -I -B ../scripts/check-imports.py $^
imports-package: imports-own-kmdf
# The amd64 package is required unless KMDF_PACKAGE_OPTIONS has --no-amd64. The packager rejects partial amd64 inputs.
KMDF_AMD64_PAYLOAD = build/wdfldr-wdk/amd64/WDFLDR.SYS build/kmdf/amd64/WDF01000.SYS \
    build/kmdf/amd64/WKWDFH.SYS build/kmdf/amd64/WKWDFB.SYS
ifneq ($(wildcard $(KMDF_AMD64_PAYLOAD)),)
.PHONY: imports-own-kmdf-amd64
imports-own-kmdf-amd64: $(KMDF_AMD64_PAYLOAD)
	python3 -I -B ../scripts/check-imports.py $^
imports-package: imports-own-kmdf-amd64
endif

# The Explorer installer compiled from the package's images, plain and with
# the NDIS component, and every file it packs held to the build's by size and
# SHA-256 (task 7.4; docs/testing/installer-compile-check.md). makensis on
# Windows refuses the script's forward-slash File paths, which the Linux build
# reads (question 239), so there the check compiles a scratch copy with
# backslashes; on Linux it compiles the script as it stands. It needs the
# images build_msvc.py writes.
nsis-check: wks600-inputs build/RDCN95.SYS build/WKNDIS6.ID build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS \
    build/WKWDFH.SYS build/WKWDFB.SYS build/RDCCNG.ID build/WKN6XP/WKN6.ID build/WKN62K/WKN6.ID build/WKN6X64/WKN6.ID \
    build/WKN6XP/WDFLDR.ID build/WKN6XP/WDF01000.ID build/KMDF98/KMDF98.NSH $(NDIS6_NETDI_IMAGES)
	python3 -B installer/package_own_kmdf.py $(filter-out --allow-no-owner,$(KMDF_PACKAGE_OPTIONS))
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
.PHONY: tree-check imports imports-package imports-native-wifi check-imports nsis-check
tree-check:
	python3 -I -B ../scripts/check-text.py
	python3 -I -B ../scripts/check-lists.py
	python3 -I -B ../scripts/check-kits.py
NE_LE_IMAGES = build/kmdf/x86/WDF01000.SYS build/W16CHECK.EXE build/WIN95/WDMWAV16.DRV build/WIN3/SETUP.EXE build/WIN3/INFO.EXE build/WIN3/UNINST.EXE \
    $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/cmtrace/WINWDM.386 build/WKW120.VXD build/W120/WKW120.SYS build/W120/WKW1209.SYS $(NDIS51_9X_IMAGES) build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS build/RDCCNG.SYS build/WKWPA.EXE build/RDCWPA3.EXE \
    $(patsubst build/%,build/WIN3/%,$(VMM_IMAGES)) \
    build/WKCLASS.SYS build/WKMISS.SYS build/WKNOTIFY.SYS build/WKNTIO.SYS build/WKSHARE.SYS build/WKSTOP.SYS \
    build/WKMSIQ.SYS build/MSIQ.EXE build/WKMSICM.SYS build/WKMSICR.SYS build/WDMHOSTF.SYS \
    build/WKUSBD.SYS build/WWXPLOCK.SYS build/WWXPPCI.SYS build/WWXPCACH.SYS build/WKLVREG.EXE build/WKCMSS.VXD build/CMSS.EXE build/QAINFO/INFO.EXE build/PMCHECK.EXE build/GATETEST.EXE \
    build/WWXPMEM.SYS build/WWXPVAL.SYS build/WWXPOWN.SYS build/WWXPNC.SYS build/WWXPSECT.SYS build/WWXPCX8.SYS build/WWXPDSP.SYS build/WWXPDPC.SYS \
    build/WWXPID.SYS build/WWXPCOND.SYS build/WWXPVER.SYS build/WWXPSKU.SYS build/WWXPPID.SYS \
    build/WWXPRTL.SYS build/WWXPNLS.SYS build/WWXPUP.SYS build/WWXPGTH.SYS build/WWXPGTM.SYS build/WWXPDIV.SYS build/WWXPDVF.SYS build/WWXPVLD.SYS build/WWXPPFT.SYS \
    build/WWXPFMX.SYS build/WWXPSLF.SYS build/WWXPHEV.SYS build/WWXPSCH.SYS \
    build/WWXPZON.SYS build/WWXPREG.SYS build/WWXPTMR.SYS build/WWXPCAN.SYS \
    build/WWXPUUI.SYS build/WWXPBST.SYS build/WWXPREN.SYS \
    build/WWXPSEC.SYS build/WWXPCPU.SYS build/WWXPADR.SYS build/WWXPVFY.SYS build/WWXPHRD.SYS build/WWXPVDV.SYS build/WWXPSYS.SYS \
    build/WWXPFIL.SYS build/WWXPSEH.SYS build/WWXPDBG.SYS build/WWXPDSK.SYS build/WWXPDSX.SYS build/WWXPVOL.SYS \
    build/WWXPBUG.SYS build/WWXPRNG.SYS build/WWXPRSN.SYS build/WKKE.SYS build/WKKEX.SYS build/WKKE2.SYS build/KE2CALL.EXE build/WKRES.SYS build/WKRES40.SYS build/WKRES351.SYS
# Record 0122's normal face builds are required for the strict release audit.
NATIVE_WIFI_IMAGES = build/WKNDIS6.SYS build/N51/WKN6R.SYS build/WKN62K/WKN6.SYS \
    build/WKN6XP/WKN6.SYS build/WKN6X64/WKN6.SYS
# The host check also audits the retained amd64 qualification image when present.
NE_LE_IMAGES += $(filter-out $(NDIS51_9X_IMAGES),$(NATIVE_WIFI_IMAGES)) build/WKN6X64WIFI/WKN6.SYS
# The WDM 6.00 probes are optional QA images built by group w600t.
NE_LE_IMAGES += build/detect/WKDUSBP.SYS
NE_LE_IMAGES += build/WKW69T.SYS build/WKW69L.SYS build/WKW69B.SYS build/WKW69R.SYS build/WKW69V.SYS
NE_LE_IMAGES += $(NDIS6_NETDI_IMAGES)
IMPORT_IMAGES = $(NT_IMAGES) $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/cmtrace/WINWDM.386 build/WKCMPOW.SYS build/WKWWXIO.SYS build/CMSHUT.EXE build/W16CHECK.EXE \
    build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS build/KS.SYS build/USBD.SYS build/RDCCNG.SYS build/STREAM.SYS build/WKSTRML.SYS build/WKSTRMD.SYS build/WKSTRDC.SYS build/WKAVST.SYS build/WDMHOST.SYS build/WKSCSIT.SYS build/WKNDIS.SYS build/W120/WKW120.SYS build/HOSTCTL.EXE \
    build/WDMWAVE.DLL build/WIN95/WDMWAV16.DRV build/WAVETEST.EXE build/KITCHK.EXE build/STRMTEST.EXE build/AVSTEST.EXE \
    build/WKWPA.EXE build/RDCWPA3.EXE $(NDIS6_NETDI_IMAGES)
# The optional wkwdfh group builds the owner and boot route publisher.
KMDF_AMD64_OWNER = build/kmdf/amd64/WKWDFH.SYS build/kmdf/amd64/WKWDFB.SYS
IMPORT_IMAGES += $(wildcard build/WKWDFH.SYS build/WKWDFB.SYS $(KMDF_AMD64_OWNER))
NE_LE_IMAGES += $(wildcard $(KMDF_AMD64_OWNER))

imports: $(IMPORT_IMAGES)
	python3 -I -B ../scripts/check-imports.py $^
imports imports-package: | imports-native-wifi
imports-native-wifi:
	python3 -I -B qa/wkn6release_wifi_test.py
	python3 -I -B ../scripts/check-imports.py $(NATIVE_WIFI_IMAGES)
imports-package: imports-wks600
imports-package: package
	python3 -I -B ../scripts/check-imports.py --nt3-variant wpa $(patsubst %,build/NT3/%,$(notdir $(NT_IMAGES)) SETUP.EXE INFO.EXE UNINST.EXE NTSVC.EXE) \
	    $(VMM_IMAGES) build/DESKTOP/SETUP.EXE build/WIN95/WDMWAV16.DRV build/WIN95/KS.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS \
	    build/NT3/RDCWPA3.EXE build/WKWPA.EXE $(NDIS6_NETDI_IMAGES)
.PHONY: imports-wpa-setup
imports-package: imports-wpa-setup
imports-wpa-setup: build/DESKTOP/WPA/SETUP.EXE
imports-wpa-setup: build/WKN6XP/WKN6.SYS build/WKN6XP/WKN6.ID
imports-wpa-setup: build/WKN62K/WKN6.SYS build/WKN62K/WKN6.ID
imports-wpa-setup: build/WKN6X64/WKN6.SYS build/WKN6X64/WKN6.ID
	python3 -I -B ../scripts/check-imports.py $(filter-out %.ID,$^)
	python3 -I -B installer/check_nsis.py --wkn6-identities
# Without an MSVC build only pe_layout's selftest runs (ndis.mk).
check-imports:
	python3 -I -B qa/wkn6release_wifi_test.py --allow-missing
	@images="$(wildcard $(NE_LE_IMAGES))"; missing="$(filter-out $(wildcard $(NE_LE_IMAGES)),$(NE_LE_IMAGES))"; \
	if [ -n "$$missing" ]; then echo "check-imports: not built, not read: $$missing"; fi; \
	if [ -n "$$images" ]; then python3 -I -B ../scripts/check-imports.py $$images; \
	else python3 -I -B ../scripts/check-imports.py --self-test; fi
	@peldr="$(wildcard build/N51/*.SYS)"; \
	if [ -n "$$peldr" ]; then python3 -I -B installer/pe_layout.py check $$peldr; fi
check: check-imports
