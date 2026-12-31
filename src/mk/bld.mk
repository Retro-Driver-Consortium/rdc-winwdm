# The SDK archives, the package (the GUI programs, the Explorer installer) and
# the media; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

sdk: build/winwdm.lib build/winwdm-vmm.lib

.PHONY: package stage-kmdf wks600-inputs imports-wks600
PACKAGE_NO_AMD64 = $(filter --no-amd64,$(KMDF_PACKAGE_OPTIONS))

# Built on Windows by build_msvc.py w600s and build_x64.py wks600l wks600u.
WKS600_IMAGES = build/W600S/WKS600L.SYS build/W600S/WKS600U.SYS
ifeq ($(PACKAGE_NO_AMD64),)
WKS600_IMAGES += build/W600SX64/WKS600L.SYS build/W600SX64/WKS600U.SYS
endif
wks600-inputs: $(WKS600_IMAGES)
	python3 -I -B installer/check_nsis.py --wks600-inputs $(PACKAGE_NO_AMD64)

imports-wks600: wks600-inputs
	python3 -I -B ../scripts/check-imports.py $(WKS600_IMAGES)

stage-kmdf:
	@if ! python3 installer/stage_kmdf.py --verify --quiet; then \
	    test -n "$(WDF_REDIST)" || { echo "Set WDF_REDIST to the WDK 8.1 redist/wdf folder." >&2; exit 1; }; \
	    python3 installer/stage_kmdf.py --wdf "$(WDF_REDIST)"; \
	fi

PACKAGE_SETUP_LEVELS = 95:95 98-me:98ME nt4:NT4 nt-x86:NT5X86
ifeq ($(PACKAGE_NO_AMD64),)
PACKAGE_SETUP_LEVELS += nt-x64:NT5X64
endif
PACKAGE_SETUPS = $(foreach level,$(PACKAGE_SETUP_LEVELS),build/setup/$(word 1,$(subst :, ,$(level)))/SETUP.EXE)

package: build/SETUP.EXE build/KITCHK.EXE

# KMDF_PACKAGE_OPTIONS supplies the positive, per-architecture build sequence
# and any expected owner bounds (package_own_kmdf.py --help).
# Ignore the retired lane-only option in existing build invocations.
package: route-0150-inputs imports-wks600 stage-kmdf build/WKWDFX.EXE build/WKWDFXG.EXE build/WKWDFXG.SHA kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS \
    build/FEAUDIO/QEMUAUD.INF build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/RDCSHA.DLL build/WAVETEST.EXE build/STREAM.SYS \
    build/WIN95/WDMWAV16.DRV build/RDCCNG.SYS build/RDCCNG.ID build/W120/WKW120A.SYS build/W120/WKW1209.SYS
	python3 installer/stage_kmdf.py --verify
	python3 -B installer/package_own_kmdf.py $(filter-out --allow-no-owner,$(KMDF_PACKAGE_OPTIONS))
	python3 installer/build_gui.py --nt3-only --require-kmdf $(PACKAGE_NO_AMD64)
	python3 -I -B installer/kmdf98.py check
	python3 -I -B installer/kmdf98.py check --family 95
	@set -e; for level in $(PACKAGE_SETUP_LEVELS); do \
	        folder=$${level%:*}; define=$${level#*:}; \
	        mkdir -p "build/setup/$$folder"; \
	        options=; \
	        if [ "$$define" = NT5X86 ] && [ -n "$(PACKAGE_NO_AMD64)" ]; then options=-DKIT_NO_AMD64; fi; \
	        makensis -V2 -DKMDF_OWN_PAIR -DKIT_FOLDER_LEVEL=$$define $$options installer/desktop.nsi \
	            "-XOutFile ../build/setup/$$folder/SETUP.EXE"; \
	    done
	python3 -I -B installer/route0150.py --setups $(patsubst build/%,%,$(PACKAGE_SETUPS))
	python3 -I -B installer/check_upgrade.py $(PACKAGE_NO_AMD64)
	python3 -I -B installer/check_wide.py build/NT3 build/HOSTCTL.EXE build/INFCONV.EXE build/INFCONVC.EXE build/WDMWAVE.DLL build/RDCSHA.DLL build/WAVETEST.EXE build/KITCHK.EXE build/WKWDFX.EXE build/SETUP.EXE

CHECK_SELFTESTS += installer/check_upgrade.py installer/check_wide.py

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
route-0150-inputs: build/W120/WKW120.SYS build/WKW120.VXD
	python3 -I -B installer/route0150.py

build/RDCCNG.ID: build/RDCCNG.SYS
	python3 -c "import hashlib,sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'w').write('%d:%s' % (len(d),hashlib.sha256(d).hexdigest().upper()))" $< $@

# Production packages require and audit both x86 native service images.
build/WKWDFH.SYS build/WKWDFB.SYS:
	@echo "$@ is missing: build it with src/installer/build_msvc.py wkwdfh on the Windows build host and copy its build folder here" >&2; exit 1

package: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS

# The own KMDF cold payload of Setup on 98 SE and Me (design record 0146):
# the 98-family pair from build_kmdf.py --peldr-loader and the WKW120.VXD
# from build_msvc.py --kmdf-cold-kit are checked against each other by
# kmdf98.py, which writes build/KMDF98. A kit without it is refused.
KMDF98_INPUTS = build/kmdf/peldr-x86/WDFLDR.SYS build/kmdf/peldr-x86/WDF01000.SYS \
    build/kmdf/peldr-x86/build-metadata.json build/WKW120.VXD
build/kmdf/peldr-x86/WDFLDR.SYS build/kmdf/peldr-x86/WDF01000.SYS build/kmdf/peldr-x86/build-metadata.json:
	@echo "$@ is missing: build it with src/installer/build_kmdf.py --peldr-loader build/WDFLDR.SYS on the Windows build host and copy build/kmdf/peldr-x86 here" >&2; exit 1
build/KMDF98/KMDF98.NSH: $(KMDF98_INPUTS) installer/kmdf98.py
	python3 -I -B installer/kmdf98.py package
package: build/KMDF98/KMDF98.NSH
# The Windows 95 own KMDF payload (design record 0123, section 5): the kit's
# x86 pair, packed from its build paths, and KMDF95.NSH, its build ID and each
# image's size and SHA-256, which kmdf98.py --family 95 writes.
build/KMDF95/KMDF95.NSH: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS installer/kmdf98.py
	python3 -I -B installer/kmdf98.py package --family 95
package: build/KMDF95/KMDF95.NSH
.PHONY: imports-own-kmdf
imports-own-kmdf: build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS build/WKWDFH.SYS build/WKWDFB.SYS build/WKWDFX.EXE
	python3 -I -B ../scripts/check-imports.py $^
imports-package: imports-own-kmdf
# Require the full amd64 payload for a package. The ordinary import audit
# can run before that payload has been staged.
KMDF_AMD64_PAYLOAD = build/wdfldr-wdk/amd64/WDFLDR.SYS build/kmdf/amd64/WDF01000.SYS \
    build/kmdf/amd64/WKWDFH.SYS build/kmdf/amd64/WKWDFB.SYS
.PHONY: imports-own-kmdf-amd64
imports-own-kmdf-amd64: $(KMDF_AMD64_PAYLOAD)
	python3 -I -B ../scripts/check-imports.py $^
ifeq ($(PACKAGE_NO_AMD64),)
imports-package: imports-own-kmdf-amd64
endif
ifeq ($(PACKAGE_NO_AMD64)$(wildcard $(KMDF_AMD64_PAYLOAD)),$(KMDF_AMD64_PAYLOAD))
imports: imports-own-kmdf-amd64
endif

# The Explorer installer compiled from the package's images, with every file
# it packs held to the build's by size and SHA-256 (task 7.4;
# docs/testing/installer-compile-check.md). makensis on
# Windows refuses the script's forward-slash File paths, which the Linux build
# reads (question 239), so there the check compiles a scratch copy with
# backslashes; on Linux it compiles the script as it stands. It needs the
# images build_msvc.py writes.
nsis-check: wks600-inputs build/WDFLDR.SYS build/kmdf/x86/WDF01000.SYS \
    build/WKWDFH.SYS build/WKWDFB.SYS build/RDCCNG.ID build/KMDF98/KMDF98.NSH build/KMDF95/KMDF95.NSH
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
.PHONY: tree-check imports imports-package check-imports nsis-check
tree-check:
	python3 -I -B ../scripts/check-text.py
	python3 -I -B ../scripts/check-lists.py
	python3 -I -B ../scripts/check-kits.py
NE_LE_IMAGES = build/kmdf/x86/WDF01000.SYS build/W16CHECK.EXE build/WIN95/WDMWAV16.DRV build/WIN3/SETUP.EXE build/WIN3/INFO.EXE build/WIN3/UNINST.EXE \
    $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/fpu3x/WINWDM.386 build/cmtrace/WINWDM.386 build/WKW120.VXD build/W120/WKW120.SYS build/W120/WKW1209.SYS build/RDCCNG.SYS \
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
    build/WWXPFIL.SYS build/WWXPOPT.SYS build/WWXPSEH.SYS build/WWXPDBG.SYS build/WWXPDSK.SYS build/WWXPDSX.SYS build/WWXPVOL.SYS \
    build/WWXPBUG.SYS build/WWXPRNG.SYS build/WWXPRSN.SYS build/WKKE.SYS build/WKKEX.SYS build/WKKE2.SYS build/KE2CALL.EXE build/WKRES.SYS build/WKRES40.SYS build/WKRES351.SYS
# The WDM 6.00 probes are optional QA images built by group w600t.
NE_LE_IMAGES += build/detect/WKDUSBP.SYS
NE_LE_IMAGES += build/WKW69T.SYS build/WKW69L.SYS build/WKW69B.SYS build/WKW69R.SYS build/WKW69V.SYS
IMPORT_IMAGES = $(NT_IMAGES) $(VMM_IMAGES) build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/fpu3x/WINWDM.386 build/cmtrace/WINWDM.386 build/WKCMPOW.SYS build/WKWWXIO.SYS build/CMSHUT.EXE build/W16CHECK.EXE \
    build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS build/KS.SYS build/USBD.SYS build/RDCCNG.SYS build/STREAM.SYS build/WKSTRML.SYS build/WKSTRMD.SYS build/WKSTRDC.SYS build/WKAVST.SYS build/WDMHOST.SYS build/WKSCSIT.SYS build/W120/WKW120.SYS build/HOSTCTL.EXE \
    build/WDMWAVE.DLL build/RDCSHA.DLL build/WIN95/WDMWAV16.DRV build/WAVETEST.EXE build/KITCHK.EXE build/STRMTEST.EXE build/AVSTEST.EXE
# Record 0185's guest drivers and programs.
IMPORT_IMAGES += build/WKGIDLE.SYS build/WKGTYPE.SYS build/WKGRAISE.SYS build/WKGRIRQL.SYS build/WKGRDPC.SYS build/WKGPROF.SYS build/WKGPCTL.SYS build/WKGVIEW.SYS build/WKGHAND.EXE build/WKGBCAST.EXE
NE_LE_IMAGES += build/WKGIDLE.SYS build/WKGTYPE.SYS build/WKGRAISE.SYS build/WKGRIRQL.SYS build/WKGRDPC.SYS build/WKGPROF.SYS build/WKGPCTL.SYS build/WKGVIEW.SYS build/WKGHAND.EXE build/WKGBCAST.EXE
# The optional wkwdfh group builds the owner and boot route publisher.
KMDF_AMD64_OWNER = build/kmdf/amd64/WKWDFH.SYS build/kmdf/amd64/WKWDFB.SYS
IMPORT_IMAGES += $(wildcard build/WKWDFH.SYS build/WKWDFB.SYS)
# Record 0183's guest driver.
IMPORT_IMAGES += build/WKNPX.SYS
NE_LE_IMAGES += build/WKNPX.SYS
# Record 0184's.
IMPORT_IMAGES += build/WKFPUSE.EXE build/WKFP95.SYS build/WKTR95.SYS build/WKFPLOW.SYS build/WKFPTS.SYS
NE_LE_IMAGES += build/WKFPUSE.EXE build/WKFP95.SYS build/WKTR95.SYS build/WKFPLOW.SYS build/WKFPTS.SYS
ifeq ($(PACKAGE_NO_AMD64),)
IMPORT_IMAGES += $(wildcard $(KMDF_AMD64_OWNER))
NE_LE_IMAGES += $(wildcard $(KMDF_AMD64_OWNER))
endif

# (The amd64 payload's own check, a prerequisite above, is no image.)
imports: $(IMPORT_IMAGES)
	python3 -I -B ../scripts/check-imports.py $(filter-out imports-own-kmdf-amd64,$^)
imports-package: imports-wks600
imports-package: package
	python3 -I -B ../scripts/check-imports.py $(patsubst %,build/NT3/%,$(notdir $(NT_IMAGES)) SETUP.EXE INFO.EXE UNINST.EXE NTSVC.EXE) \
	    $(VMM_IMAGES) $(PACKAGE_SETUPS) build/RDCCNG.SYS build/WIN95/WDMWAV16.DRV build/WIN95/KS.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS

check-imports:
	@images="$(wildcard $(NE_LE_IMAGES))"; missing="$(filter-out $(wildcard $(NE_LE_IMAGES)),$(NE_LE_IMAGES))"; \
	if [ -n "$$missing" ]; then echo "check-imports: not built, not read: $$missing"; fi; \
	if [ -n "$$images" ]; then python3 -I -B ../scripts/check-imports.py $$images; \
	else python3 -I -B ../scripts/check-imports.py --self-test; fi
check: check-imports
