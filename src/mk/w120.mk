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

# Every name of WDM 1.10's wdm.lib imported, a selection called (design record
# 0005): WKW110.SYS and WKW110V.SYS, built by installer/build_msvc.py (group
# tests; design record 0028).
MSVC_IMAGES += build/WKW110.SYS build/WKW110V.SYS
