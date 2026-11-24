# The Win16 and Win32 programs built with Open Watcom: the QA programs,
# HOSTCTL.EXE and WDMWAVE.DLL (Setup, Info and Uninstall are built by
# installer/build_gui.py); included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

build/KITCHK.EXE: qa/guest_check.c include/protocol.h include/wdm_target.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -i=include -fo=build/guest_check.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/guest_check.obj

build/UNTEST.EXE: qa/desktop_remove.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/desktop_remove.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/desktop_remove.obj

build/PMCHECK.EXE: qa/program_manager_check.c include/wdm_target.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -i=include -fo=build/program_manager_check.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/program_manager_check.obj

build/HDALOAD.EXE: qa/wdmhda_load.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/wdmhda_load.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/wdmhda_load.obj

build/W9DEVS.EXE: qa/win9x_devices.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/win9x_devices.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/win9x_devices.obj

build/ICHWAVE.EXE: qa/ich_wave.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/ich_wave.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/ich_wave.obj library winmm

build/PCTEST.EXE: qa/portcls_service.c qa/ks_pin_test.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/portcls_service.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/portcls_service.obj

build/VENDTEST.EXE: qa/vendor_lifecycle.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/vendor_lifecycle.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/vendor_lifecycle.obj

build/NTCHECK.EXE: qa/native_controls.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/native_controls.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/native_controls.obj

build/W16CHECK.EXE: qa/win16_target_check.c gui/probe.c gui/target.c gui/kit.h include/protocol.h include/wdm_target.h | build
	mkdir -p build/w16check
	cd build/w16check && for source in $(addprefix ../../,$(filter %.c,$^)); do \
	    stem=$${source##*/}; \
	    INCLUDE="$(WATCOM)/h/win:$(WATCOM)/h" wcc -zq -bt=windows -ml -zw -2 -i=../../include -i=../../gui -fo="$${stem%.c}.obj" "$$source" || exit 1; \
	done
	cd build/w16check && wlink system windows option quiet,stack=16000,version=3.0 name ../W16CHECK.EXE file win16_target_check.obj,probe.obj,target.obj

build/HOSTCTL.EXE: qa/hostctl.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/hostctl.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/hostctl.obj library advapi32

# WinMM wave driver (user mode) that plays and records through the host.
build/WDMWAVE.DLL: mmdrv/wdmwave.c mmdrv/wdmwave.lnk | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -bd -3r -ox -wx -we -fo=build/wdmwave.obj $<
	wlink @mmdrv/wdmwave.lnk name $@ file build/wdmwave.obj
	python3 installer/pe_checksum.py $@

# The Win32 client of the VMM backend's PE loader test (WKLOADT.SYS, mk/v95.mk).
build/LOADTEST.EXE: qa/load_client.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/load_client.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/load_client.obj

build/WAVETEST.EXE: qa/wave_client.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/wave_client.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/wave_client.obj library winmm

build/QAAGENT.EXE: qa/qaagent.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/qaagent.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/qaagent.obj library advapi32
