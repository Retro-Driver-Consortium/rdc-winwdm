# The WDM level surface: the drivers that import every name of a level's
# wdm.lib (design record 0005) and the check of the surface script; included
# by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/wdm_level_surface.py qa/xp_surface.py
# The surface check and the readiness gate of the levels the backends
# report (design record 0040, section 5): WK_WDM_IMPLEMENTED, WH_WDM_MINOR
# and WH_WDM_MINOR_OPTED held to the tracked surface and readiness lists.
.PHONY: levelcheck xp-completion
levelcheck:
	python3 -I -B qa/wdm_level_surface.py levelcheck
	python3 -I -B qa/xp_surface.py levelcheck --inventory
check: levelcheck

# Final readiness fails while the landed inventory has unresolved pairs.
xp-completion:
	python3 -I -B qa/xp_surface.py levelcheck
# The WDM 1.0 surface: the names Windows 98's VxDs register (design record 0022).
CHECK_SELFTESTS += qa/vxd_export_tables.py
# The WDM 1.20 pairs each system with a WDM of its own lacks (design record 0039, section 2).
CHECK_SELFTESTS += qa/native_surface.py
# The generator of WKW120.SYS's tables (design record 0041, section 10).
CHECK_SELFTESTS += installer/mkw120sys.py qa/wkw120_alias_test.py qa/wkw120_data_test.py
# The generator of the 2000 stub's import tables (design record 0039, section 3.2).
CHECK_SELFTESTS += installer/mkw120stub.py installer/mkavstream.py qa/avstream_native_read.py qa/avstream_build_test.py
# The per-name native table of design record 0041: the tracked native.csv
# held to the kinds table it was generated from (no catalog is read here).
.PHONY: nativecheck
nativecheck:
	python3 -I -B qa/native_surface.py verify
check: nativecheck
# The common import set of record 0041, section 3, held to its form and counts.
.PHONY: commoncheck
commoncheck:
	python3 -I -B qa/native_surface.py verifycommon
check: commoncheck

# Every name of WDM 1.10's wdm.lib imported, a selection called (design record
# 0005): WKW110.SYS and WKW110V.SYS, built by installer/build_msvc.py (group
# tests; design record 0028).
MSVC_IMAGES += build/WKW110.SYS build/WKW110V.SYS

# WKW120.VXD, the static VxD that registers WKW120.SYS's WDM 1.20 names beside
# the system's own WDM on the 98 family (design records 0039, sections 3.5 and
# 3.6, 0041, sections 6 and 7, and 0042, section 4.9): built by
# installer/build_msvc.py (group wkw120vxd), held to its list of VMM and
# VXDLDR services by make imports.
MSVC_IMAGES += build/WKW120.VXD
imports: build/WKW120.VXD
# The name list (installer/wkw120list.py) and the detector images
# (installer/mkdetect.py), each with its self-test.
CHECK_SELFTESTS += installer/wkw120list.py installer/mkdetect.py
# Version buffer handling and the x86 queued-lock protocol (0063, step 1).
CHECK_TESTS += build/wdxpversion_test build/wdxpqlock_test
CHECK_SELFTESTS += qa/wdxp_step1_alter.py qa/wdxp_step1_manifest.py
CHECK_SELFTESTS += qa/wdxp_step2_alter.py qa/wdxp_step2_manifest.py
CHECK_SELFTESTS += qa/wdxp_step3_manifest.py
CHECK_SELFTESTS += qa/wdxp_step3_gate_manifest.py qa/wdxp_step3_gate_alter.py
CHECK_SELFTESTS += qa/wdxp_step4_alter.py qa/wdxp_step4_manifest.py
CHECK_SELFTESTS += qa/wdxp_step5_alter.py qa/wdxp_step5_manifest.py
CHECK_SELFTESTS += qa/wdxp_step6_alter.py qa/wdxp_step6_manifest.py
CHECK_SELFTESTS += qa/wdxp_step7_alter.py qa/wdxp_step7_manifest.py
CHECK_SELFTESTS += qa/wdxp_step8_alter.py qa/wdxp_step8_manifest.py
CHECK_SELFTESTS += qa/wdxp_step9_alter.py qa/wdxp_step9_manifest.py qa/wdxp_step9_judge.py
CHECK_SELFTESTS += qa/wdxp_step10_alter.py qa/wdxp_step10_manifest.py qa/wdxp_step10_judge.py
CHECK_SELFTESTS += qa/wdxp_step11_alter.py qa/wdxp_step11_manifest.py qa/wdxp_step11_judge.py
CHECK_SELFTESTS += qa/wdxp_step12_alter.py qa/wdxp_step12_manifest.py qa/wdxp_step12_judge.py
CHECK_SELFTESTS += qa/wdxp_step13_alter.py
CHECK_TESTS += build/wdxp_step9_test

build/wdxp_step9_test: qa/wdxp_step9_test.c kernel/wdxpreinit.h kernel/wdxpzone.h host/hxptimer.h qa/wkw120_host/ntddk.h | build
	$(CC) -m32 -Iqa/wkw120_host -Ikernel -Ihost -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/wdxpversion_test: qa/wdxpversion_test.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wdxpqlock_test: qa/wdxpqlock_test.c kernel/vxd_xplock.c kernel/vxd_host.h kernel/wdxpqlock.c kernel/wdxpqlock.h kernel/wkcc.h kernel/wkddk.h qa/vmm_sched_host/ntddk.h | build
	$(CC) -m32 -DWK_XP_QUEUE_HOST_TEST -Iqa/vmm_sched_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $< kernel/vxd_xplock.c -o $@

# The table list's core over a fake loader (0039, section 8; 0041, section 10).
CHECK_TESTS += build/wkw120vxd_test
build/wkw120vxd_test: qa/wkw120vxd_test.c kernel/wkw120vxd.c kernel/wkw120vxd.h kernel/wkcc.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel $(filter %.c,$^) -o $@
CHECK_TESTS += build/wkw120plat_test
build/wkw120plat_test: qa/wkw120plat_test.c kernel/wkw120vxd_plat.c kernel/wkw120vxd.c kernel/wkw120vxd.h \
    kernel/wkavs9x.h kernel/wkcc.h include/wkvercap.h installer/mkavstream.py installer/mkdetect.py \
    ../docs/testing/avstream-surface/demand.csv | build
	python3 -I -B installer/mkavstream.py probe9x build/wkavs9x_names.h build/avstream-probe-test
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWK_AVS_9X -Ikernel -Iinclude -Ibuild \
	    qa/wkw120plat_test.c kernel/wkw120vxd.c -o $@

# Shared registry notification lifetime and set-file class rules (0040, 3.4-3.5, 4.6).
CHECK_TESTS += build/regcb_test build/fileclass_test build/ntreg_test
build/regcb_test: qa/regcb_test.c kernel/wdmregcb.h kernel/wdmregabi.h kernel/wkcc.h kernel/wdmregstr.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -Ikernel -Iqa/vmm_reg_host $< -o $@
# The NT host's walk against the lines the system's own routine gave on the guests (design record 0066).
build/ntreg_test: qa/ntreg_test.c qa/qrv_vectors.h host/hregnt.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_reg_host $< -o $@

.PHONY: check-ntreg-fixtures
check: check-ntreg-fixtures
check-ntreg-fixtures: build/ntreg_test
	cd build && { ./ntreg_test >/dev/null; test $$? -eq 1; } && ./ntreg_test --skip-fixtures

build/fileclass_test: qa/fileclass_test.c kernel/wdmfile.h qa/vmm_file_host/ntddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_file_host $< -o $@

# WKW120.SYS over a fake system (design record 0041, section 10): the
# supplement's forms and its private interfaces, over the generated table.
CHECK_TESTS += build/wkw120_test
build/wkw120_test: qa/wkw120_test.c kernel/wkw120.c kernel/wkw120_private.h kernel/wdxpzone.h kernel/wkw120opt.c kernel/wkw120opt.h kernel/wdmcpu.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdxpntversion.h kernel/wdmrtl.c kernel/wdmsvc.c kernel/wdmext.c kernel/wdmsd.c kernel/bitmap.c kernel/csq.c kernel/remove_lock.c kernel/memory.c host/hmathc.c kernel/wkcc.h kernel/wkw120ask.h kernel/wdmpages.h kernel/wdmcpu.h kernel/wdmrtl.h kernel/wdmsvc.h kernel/wdmext.h kernel/wdmsd.h include/wdm_bitmap.h include/wdm_csq.h include/wdm_remove_lock.h qa/wkw120_host/ntddk.h installer/mkw120sys.py ../docs/testing/wdm-120-surface/native.csv kernel/wkw120.common | build
	python3 -I -B installer/mkw120sys.py --out build/W120
	$(CC) -D_NTDDK_ -DWKW120_TEST_HOOKS -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_MAP98 -include qa/wkw120_host/ntddk.h -Iqa/wkw120_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 -pthread \
	    qa/wkw120_test.c kernel/wkw120.c kernel/wkw120opt.c kernel/wdmcpu.c kernel/wdxpversion.c build/W120/wkw120tab.c kernel/wdmrtl.c kernel/wdmsvc.c kernel/wdmext.c kernel/wdmsd.c kernel/bitmap.c kernel/csq.c kernel/remove_lock.c kernel/memory.c host/hmathc.c -o $@

# WKW120.SYS's approximations under the option (design record 0042, sections
# 4.4 and 4.8), each over a fake system of its own.
CHECK_TESTS += build/wkw120opt_test
build/wkw120opt_test: qa/wkw120opt_test.c kernel/wkw120opt.c kernel/wkw120opt.h kernel/wdmrtl.h kernel/wkcc.h qa/wkw120_host/ntddk.h | build
	$(CC) -D_NTDDK_ -include qa/wkw120_host/ntddk.h -Iqa/wkw120_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 	    qa/wkw120opt_test.c kernel/wkw120opt.c -o $@

# The Windows 2000 loader stubs (design record 0039, sections 3.2 and 3.4),
# built by installer/build_msvc.py (group w120); held to their import lists by
# make imports (mk/bld.mk).
MSVC_IMAGES += build/W120/WKW120L.SYS build/W120/WKW120U.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS
imports: build/W120/WKW120L.SYS build/W120/WKW120U.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS

# The stub over a fake 2000 (design record 0039, section 8): the Safe Mode
# rule, the option, the supplement's private interfaces, the resolver order,
# the target's DriverEntry, the unload wrap and two driver objects' state.
CHECK_TESTS += build/wkw120stub_test
build/wkw120stub_test: qa/wkw120stub_test.c qa/wkw120stub_host.h w120/wkw120stub.c w120/wkw120stubdata.c kernel/wdxpdata.h kernel/pebind.c kernel/pebind.h kernel/wkw120ask.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -DWKW120_TEST qa/wkw120stub_test.c -o $@

# The AVStream bindings over fake 2000 and 98-family resolvers (record 0050).
CHECK_TESTS += build/avstream_stub_test build/avstream_stub9x_test
build/avstream_stub9x_test: AVS_STUB_DEFINES = -DWKW120_9X -DWK_AVS_QEMU_KS_START
build/avstream_stub9x_test: kernel/wkavs9x.h kernel/wkcc.h kernel/ks_avstream_device.h
build/avstream_stub_test build/avstream_stub9x_test: qa/wkw120stub_test.c qa/wkw120stub_host.h w120/wkw120stub.c w120/wkw120stubdata.c kernel/wdxpdata.h kernel/pebind.c kernel/pebind.h kernel/wkw120ask.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -DWKW120_TEST -DWKW120_AVS -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_WPP $(AVS_STUB_DEFINES) qa/wkw120stub_test.c -o $@
