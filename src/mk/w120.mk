# The WDM level surface: the drivers that import every name of a level's
# wdm.lib (design record 0005) and the check of the surface script; included
# by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/wdm_level_surface.py
# The WDM 1.0 surface: the names Windows 98's VxDs register (design record 0022).
CHECK_SELFTESTS += qa/vxd_export_tables.py

# Every name of WDM 1.10's wdm.lib imported, a selection called (design record 0005).
build/libwdm110-%.a: qa/wdm110_%.def | build
	$(CROSS)dlltool -d $< -l $@
build/libwdm110v-%.a: qa/wdm110v_%.def | build
	$(CROSS)dlltool -d $< -l $@
build/WKW110V.SYS: qa/wdm110_test.c qa/wdm110v_names.h build/libwdm110v-ntoskrnl.a build/libwdm110v-hal.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_VMM_NAMES $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwdm110v-ntoskrnl.a build/libwdm110v-hal.a
build/WKW110.SYS: qa/wdm110_test.c qa/wdm110_names.h build/libwdm110-ntoskrnl.a build/libwdm110-hal.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwdm110-ntoskrnl.a build/libwdm110-hal.a
