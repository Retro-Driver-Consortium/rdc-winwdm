# The WDM level surface: the drivers that import every name of a level's
# wdm.lib (design record 0005) and the check of the surface script; included
# by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/wdm_level_surface.py
# The surface check and the readiness gate of the levels the backends
# report (design record 0040, section 5): WK_WDM_IMPLEMENTED, WH_WDM_MINOR
# and WH_WDM_MINOR_OPTED held to the tracked surface and readiness lists.
.PHONY: levelcheck
levelcheck:
	python3 -I -B qa/wdm_level_surface.py levelcheck
check: levelcheck
# The WDM 1.0 surface: the names Windows 98's VxDs register (design record 0022).
CHECK_SELFTESTS += qa/vxd_export_tables.py
# The WDM 1.20 pairs each system with a WDM of its own lacks (design record 0039, section 2).
CHECK_SELFTESTS += qa/native_surface.py
# The per-name native table of design record 0041: the tracked native.csv
# held to the kinds table it was generated from (no catalog is read here).
.PHONY: nativecheck
nativecheck:
	python3 -I -B qa/native_surface.py verify
check: nativecheck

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
# The table list's core over a fake loader (0039, section 8; 0041, section 10).
CHECK_TESTS += build/wkw120vxd_test
build/wkw120vxd_test: qa/wkw120vxd_test.c kernel/wkw120vxd.c kernel/wkw120vxd.h kernel/wkcc.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel $(filter %.c,$^) -o $@
CHECK_TESTS += build/wkw120plat_test
build/wkw120plat_test: qa/wkw120plat_test.c kernel/wkw120vxd_plat.c kernel/wkw120vxd.h kernel/wkcc.h include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iinclude qa/wkw120plat_test.c -o $@

# Shared registry notification lifetime and set-file class rules (0040, 3.4-3.5, 4.6).
CHECK_TESTS += build/regcb_test build/fileclass_test
build/regcb_test: qa/regcb_test.c kernel/wdmregcb.h kernel/wdmregabi.h kernel/wkcc.h kernel/wdmregstr.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -Ikernel -Iqa/vmm_reg_host $< -o $@
build/fileclass_test: qa/fileclass_test.c kernel/wdmfile.h qa/vmm_file_host/ntddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_file_host $< -o $@
