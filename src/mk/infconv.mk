# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/infconv_test
# The Windows 95 kernel and HAL import cells against the loader tables.
CHECK_SELFTESTS += qa/drvnames_kernel_test.py
# Record 0178: its host tests against altered copies of what they guard.
CHECK_SELFTESTS += qa/wdmhda_alter.py
# Record 0111, rules W8 and I8: altered copies of what they decide.
CHECK_SELFTESTS += qa/infconv_alter.py
# The icon of INFCONV.EXE against the drawing that makes it.
CHECK_SELFTESTS += resources/infconvicons.py resources/setupicons.py

INFCONV_CORE = qa/infconv/infconv_core.c
INFCONV_HEADER = qa/infconv/infconv_core.h
INFCONV_VERSION_INPUTS = include/rdckver.h installer/kit_version.nsh
INFCONV_VERSION_FLAG = -dWK_KIT_VERSION=$(KIT_VERSION)
INFCONV_NAMES = qa/infconv/drvnames.h
INFCONV_GENERATOR = installer/mkdrvnames.py
INFCONV_INPUTS = $(wildcard ../scripts/imports/systems/*/*.exp) \
    $(addprefix ../docs/testing/wdm-120-surface/,xp-step13-bindings.csv xp-surface.csv) \
    host/hwdm600.c host/h600pure.h host/hkernel.c host/hkernel2.c installer/wkw120list-600.txt installer/wkw120list.py \
    host/pcadapter.c host/hksusb.c kernel/ks_avstream_exports.inc \
    kernel/vxd_hio.c kernel/vxd_loader.c kernel/vxd_obj.c kernel/vxd_sched.c kernel/vxd_sync.c \
    kernel/vxd_section.c kernel/wdmwmilib.c kernel/vxd_xpaccess.h kernel/wdmkmdf.c kernel/wdxpdata.h kernel/wkcngtab.c kmdf/ldr/wdfldr.def \
    kernel/wdm600.c \
    $(addprefix kernel/,usbd.def ks.def portcls.def portcls95.def stream.def rdccng.def)

build/drvnames.h: $(INFCONV_GENERATOR) $(INFCONV_INPUTS) | build
	python3 -I -B $(INFCONV_GENERATOR) $@

build/drvnames-checked: build/drvnames.h qa/infconv/drvnames.h
	cmp $^
	touch $@

build/infconv_test: qa/infconv_test.c $(INFCONV_CORE) rt/rtsha256.c \
        $(INFCONV_HEADER) include/rdckver.h $(INFCONV_NAMES) rt/rtsha256.h rt/wkrt.h qa/hostctl_inf.h qa/hostctl_noclobber.h build/drvnames-checked | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

.PHONY: check-infconv
check-infconv: build/infconv_test
	./build/infconv_test

build/infconv_core.obj: $(INFCONV_CORE) $(INFCONV_HEADER) $(INFCONV_NAMES) rt/rtsha256.h rt/wkrt.h $(INFCONV_VERSION_INPUTS) | build
	$(W32CC) $(RT_WARN) $(INFCONV_VERSION_FLAG) -fo=$@ $<

# RDC INF Converter's two programs (design record 0111, section 2) and
# INFREAD.EXE, the SetupAPI reading of its output (section 12; a QA program,
# not in the kit).
NE_LE_IMAGES += build/INFCONV.EXE build/INFCONVC.EXE build/INFREAD.EXE
RT_PROGRAMS += build/INFCONV.EXE build/INFCONVC.EXE build/INFREAD.EXE
INFCONV_OBJS = build/infconv_core.obj build/infconv_win.obj

build/infconv_win.obj: qa/infconv/infconv_win.c qa/infconv/infconv_win.h $(INFCONV_HEADER) rt/wkrt.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/infconv.obj: qa/infconv/infconv.c include/wkdrvset.h qa/infconv/infconv_win.h $(INFCONV_HEADER) gui/drvtext.h rt/wkrt.h $(INFCONV_VERSION_INPUTS) | build
	$(W32CC) $(RT_WARN) $(INFCONV_VERSION_FLAG) -fo=$@ $<

build/infconvc.obj: qa/infconv/infconvc.c include/wkdrvset.h qa/infconv/infconv_win.h $(INFCONV_HEADER) gui/drvlogic.h gui/drvtext.h gui/hosted.h rt/wkrt.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/drvlogic.obj: gui/drvlogic.c include/wkdrvset.h gui/drvlogic.h gui/drvtext.h gui/hosted.h rt/wkrt.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/INFCONV.EXE: build/infconv.obj $(INFCONV_OBJS) $(RT32) $(RT_GUI32) qa/infconv/infconv.rc qa/infconv/infconv.manifest resources/infconv.ico
	$(W32_WIN) name build/INFCONV.tmp option map=build/INFCONV.map file build/infconv.obj,build/infconv_core.obj,build/infconv_win.obj library $(RT32),user32,gdi32,comdlg32
	wrc -q -r -bt=nt -fo=build/infconv.res qa/infconv/infconv.rc
	wrc -q -bt=nt build/infconv.res build/INFCONV.tmp
	$(PE_NORMALISE) build/INFCONV.tmp
	mv build/INFCONV.tmp $@

build/INFCONVC.EXE: build/infconvc.obj $(INFCONV_OBJS) build/drvlogic.obj $(RT32) $(RT_CON32)
	$(W32_CON) name $@ option map=build/INFCONVC.map file build/infconvc.obj,build/infconv_core.obj,build/infconv_win.obj,build/drvlogic.obj library $(RT32)
	$(PE_NORMALISE) $@

build/infread.obj: qa/infread.c rt/wkrt.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/INFREAD.EXE: build/infread.obj $(RT32) $(RT_CON32)
	$(W32_CON) name $@ option map=build/INFREAD.map file build/infread.obj library $(RT32)
	$(PE_NORMALISE) $@

# INFREAD9.EXE, the SETUPX reading of its output on 98 SE and Me (section 12;
# a Win16 QA program, not in the kit).
NE_LE_IMAGES += build/INFREAD9.EXE
RT_PROGRAMS += build/INFREAD9.EXE

build/infread9.obj: qa/infread9.c rt/wkrt.h | build
	$(W16CC) $(RT_WARN) -fo=$@ $<

build/INFREAD9.EXE: build/infread9.obj $(RT16) $(RT_GUI16)
	cd "$(@D)" && wlink system windows option quiet,nodefaultlibs,stack=8192,version=3.10,map=INFREAD9.map name "$(@F)" \
	    file "$(patsubst $(abspath $(@D))/%,%,$(abspath $(RT_GUI16)))",infread9.obj \
	    library "$(patsubst $(abspath $(@D))/%,%,$(abspath $(RT16)))"

imports: build/INFCONV.EXE build/INFCONVC.EXE
# The kit carries both programs (src/installer/release.py): the package builds
# them and its import audit holds each to its list, so that a missing or stale
# program is not staged. INFREAD.EXE is not in the kit.
package: build/INFCONV.EXE build/INFCONVC.EXE
.PHONY: imports-infconv
imports-infconv: build/INFCONV.EXE build/INFCONVC.EXE
	python3 -I -B ../scripts/check-imports.py $^
imports-package: imports-infconv
rt-check: build/INFCONV.EXE build/INFCONVC.EXE build/INFREAD.EXE build/INFREAD9.EXE
