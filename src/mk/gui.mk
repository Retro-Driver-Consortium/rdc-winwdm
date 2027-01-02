# The Win16 and Win32 programs built with Open Watcom: the run time of the
# project's own that they link in place of Open Watcom's (rt/, design record
# 0023), the QA programs, HOSTCTL.EXE and WDMWAVE.DLL (Setup, Info and
# Uninstall are built by installer/build_gui.py, with the run time built
# here); included by src/Makefile.
#
# Every program is compiled with -zl (no default library named in its
# objects) and -s (no stack checks, which call into the library) and linked
# with "option nodefaultlibs", its start-up from rt/ and rt/'s library; the
# libraries the linker's system names add (kernel32 and the rest for Win32,
# windows for Win16) are import libraries. installer/check_rt.py reads each
# link map and fails a module taken from any other library.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

W32CC = INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -zl -s -i=rt
W16CC = INCLUDE="$(WATCOM)/h/win:$(WATCOM)/h" wcc -zq -bt=windows -ml -zw -2 -zl -s -i=rt
RT_WARN = -wx -we -os

RT32_OBJS = $(addprefix build/rt/32/,rtstr.obj rtconv.obj rtfmt.obj rtfile.obj rtargs.obj rtw32.obj \
    rtpath32.obj rtren32.obj rtfind32.obj rtmem32.obj rtsha256.obj rthelp32.obj)
RT16_OBJS = $(addprefix build/rt/16/,rtstr.obj rtfmt.obj rtfile.obj rtw16.obj rtint16.obj)
RT32 = build/rt/wkrt32.lib
RT16 = build/rt/wkrt16.lib
RT_GUI32 = build/rt/gui32.obj
RT_CON32 = build/rt/con32.obj
RT_DLL32 = build/rt/dll32.obj
RT_GUI16 = build/rt/gui16.obj

# The link lines: a windowed or console Win32 program. "option dosseg"
# orders the segments as MS-DOS's convention has them, the uninitialized
# data last, so that the linker leaves it out of the file (the runtime's
# start-up asked for that order before).
PE_NORMALISE = python3 -I -B installer/pe_normalise.py
W32_WIN = wlink system nt_win option quiet,nodefaultlibs,dosseg runtime windows=3.10 option start=_wstart_ file $(RT_GUI32)
W32_CON = wlink system nt option quiet,nodefaultlibs,dosseg runtime console=3.10 option start=_cstart_ file $(RT_CON32)
# A console program's main() linked for the GUI subsystem: no console is made.
W32_CONGUI = wlink system nt_win option quiet,nodefaultlibs,dosseg runtime windows=3.10 option start=_cstart_ file $(RT_CON32)

.PHONY: rt rt-check

CHECK_TESTS += build/native_parse_test build/native_collect_test build/native_adopt_test

build/native_parse_test: qa/native_parse_test.c gui/nativeparse.c gui/nativeparse.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/native_parse_test.c gui/nativeparse.c -o $@
	# The Watcom build is C89: a non-constant aggregate initializer is an error there (E1054).
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -fsyntax-only -Igui gui/nativeparse.c gui/nativecollect.c

build/native_collect_test: qa/native_collect_test.c qa/native_win_fake.h gui/native.c \
    gui/nativecollect.c gui/nativecollect.h gui/nativeparse.c gui/nativeparse.h \
    gui/nativeadopt.c gui/nativeadopt.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Iqa qa/native_collect_test.c \
	    gui/nativecollect.c gui/nativeparse.c gui/nativeadopt.c -o $@

build/native_adopt_test: qa/native_adopt_test.c gui/nativeadopt.c gui/nativeadopt.h gui/nativeparse.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/native_adopt_test.c gui/nativeadopt.c gui/nativeparse.c -o $@
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -fsyntax-only -Igui gui/nativeadopt.c

.PHONY: check-info-native check-info-native-imports
check-info-native: build/native_parse_test build/native_collect_test build/native_adopt_test
	./build/native_parse_test
	./build/native_collect_test
	./build/native_adopt_test

check-info-native-imports:
	python3 -I -B ../scripts/check-imports.py build/NT3/INFO.EXE
rt: $(RT32) $(RT16) $(RT_GUI32) $(RT_CON32) $(RT_DLL32) $(RT_GUI16)
package: rt build/WKLVREG.EXE
CHECK_SELFTESTS += installer/check_release.py
CHECK_SELFTESTS += installer/check_rt.py ../tests/test-ar-normalise.py ../tests/test-release-history.py ../tests/test-release-layout.py
CHECK_TESTS += build/hosted_test
build/hosted_test: qa/hosted_test.c gui/hosted.c gui/hosted.h host/htree.c host/htree.h include/wkvercap.h | build
	$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 qa/hosted_test.c gui/hosted.c host/htree.c -o $@
	$(CC) -std=gnu89 -Wall -Wextra -Werror -fsyntax-only gui/hosted.c

CHECK_TESTS += build/drvlogic_test
build/drvlogic_test: qa/drvlogic_test.c gui/drvlogic.c gui/drvlogic.h gui/drvtext.h gui/hosted.h include/wkdrvset.h | build
	$(CC) -Iinclude -Igui -std=c99 -Wall -Wextra -Werror -O2 -DWK_DRIVER_SETUP_ON=1 qa/drvlogic_test.c -o $@

CHECK_TESTS += build/audiopage_test
CHECK_SELFTESTS += qa/audiopage_alter.py
build/audiopage_test: qa/audiopage_test.c gui/audiopage.c gui/audiopage.h include/wkaudpol.h | build
	$(CC) -Iinclude -Igui -std=c99 -Wall -Wextra -Werror -O2 qa/audiopage_test.c gui/audiopage.c -o $@

# Info's Load SYS and Unload SYS commit the registry (design record 0177);
# the script builds the test and its altered copies itself.
CHECK_SELFTESTS += qa/vendor_commit_test.py

CHECK_TESTS += build/audiowin_test
build/audiowin_test: qa/audiowin_test.c qa/audiowin_fake/windows.h qa/audiowin_fake/winioctl.h gui/audiowin.c gui/audiowin.h \
    gui/audiorows.h gui/audiopage.c gui/audiopage.h gui/kit.h include/wkdrvset.h include/wkmixio.h include/wkaudpol.h | build
	$(CC) -Iqa/audiowin_fake -Iinclude -Igui -std=c99 -Wall -Wextra -Werror -O2 qa/audiowin_test.c gui/audiopage.c -o $@

CHECK_TESTS += build/rt_test

# Every program of the package and of this fragment read by check_rt.py.
RT_PROGRAMS = build/KITCHK.EXE build/SETUP.EXE build/UNTEST.EXE build/PMCHECK.EXE build/HDALOAD.EXE build/W9DEVS.EXE \
    build/ICHWAVE.EXE build/PCTEST.EXE build/VENDTEST.EXE build/NTCHECK.EXE build/W16CHECK.EXE build/HOSTCTL.EXE \
    build/WDMWAVE.DLL build/RDCSHA.DLL build/WIN95/WDMWAV16.DRV build/LOADTEST.EXE build/WAVETEST.EXE build/QAAGENT.EXE build/RTTEST.EXE build/GATETEST.EXE \
    build/STRMTEST.EXE build/AVSTEST.EXE build/CMSHUT.EXE build/CMSS.EXE build/REBOOT95.EXE build/WKLVREG.EXE
# Setup, Info and Uninstall as the package builds them (without the NSIS
# installer, so that a build host with no NSIS can check them).
.PHONY: gui
gui: kernel rt build/HOSTCTL.EXE build/INFCONV.EXE build/INFCONVC.EXE
	python3 installer/build_gui.py
rt-check: gui $(RT_PROGRAMS)
	python3 -I -B installer/check_rt.py --root . $(patsubst %.EXE,%.map,$(filter %.EXE,$(RT_PROGRAMS))) build/WDMWAVE.map build/RDCSHA.map build/WIN95/WDMWAV16.map \
	    $(foreach p,WIN3/INFO WIN3/SETUP WIN3/UNINST NT3/INFO NT3/SETUP NT3/UNINST NT3/NTSVC,build/obj/$(p)/link.map)

build/rt/32 build/rt/16:
	mkdir -p $@

build/rt/32/%.obj: rt/%.c rt/wkrt.h | build/rt/32
	$(W32CC) $(RT_WARN) -fo=$@ $<
build/rt/32/rtsha256.obj: rt/rtsha256.h
build/rt/16/%.obj: rt/%.c rt/wkrt.h | build/rt/16
	$(W16CC) $(RT_WARN) -fo=$@ $<
build/rt/32/rthelp32.obj: rt/rthelp32.asm | build/rt/32
	$(NASM) -f obj $< -o $@
build/rt/16/rtint16.obj: rt/rtint16.asm | build/rt/16
	$(NASM) -f obj $< -o $@
$(RT_GUI16): rt/rtstart16.asm | build/rt/16
	$(NASM) -f obj $< -o $@
$(RT_GUI32): rt/rtstart.c rt/wkrt.h | build/rt/32
	$(W32CC) $(RT_WARN) -dWK_GUI -fo=$@ $<
$(RT_CON32): rt/rtstart.c rt/wkrt.h | build/rt/32
	$(W32CC) $(RT_WARN) -dWK_CONSOLE -fo=$@ $<
$(RT_DLL32): rt/rtstart.c rt/wkrt.h | build/rt/32
	$(W32CC) $(RT_WARN) -dWK_DLL -fo=$@ $<
$(RT32): $(RT32_OBJS) installer/ar_normalise.py
	rm -f "$@"
	cd "$(@D)" && wlib -q -n -b -t -zld "$(@F)" $(addprefix +,$(patsubst $(abspath $(@D))/%,%,$(abspath $(RT32_OBJS))))
	python3 -I -B installer/ar_normalise.py "$@"
$(RT16): $(RT16_OBJS) installer/ar_normalise.py
	rm -f "$@"
	cd "$(@D)" && wlib -q -n -b -t -zld "$(@F)" $(addprefix +,$(patsubst $(abspath $(@D))/%,%,$(abspath $(RT16_OBJS))))
	python3 -I -B installer/ar_normalise.py "$@"

# The run time's test, qa/rt_test.c: built with the run time alone, a Win32
# console program run where Win32 programs run; and for make check with the
# host's compiler, 32-bit, the run time's portable files under renamed names
# (qa/rt_host/names.h) over POSIX files (qa/rt_host/wkos.c).
RT_HOST_SOURCES = rt/rtstr.c rt/rtconv.c rt/rtfmt.c rt/rtfile.c rt/rtargs.c qa/rt_host/wkos.c qa/rt_test.c
build/rt_test: $(RT_HOST_SOURCES) rt/wkrt.h qa/rt_host/names.h | build
	$(CC) -m32 -std=gnu99 -O1 -fno-builtin -Wall -Wextra -Werror -Wno-sign-compare -D__NO_CTYPE -include qa/rt_host/names.h -Irt \
	    $(RT_HOST_SOURCES) -lm -o $@
build/RTTEST.EXE: qa/rt_test.c rt/wkrt.h $(RT32) $(RT_CON32) | build
	$(W32CC) -wx -we -fo=build/rt_test.obj $<
	$(W32_CON) name $@ option map=build/RTTEST.map file build/rt_test.obj library $(RT32)
	$(PE_NORMALISE) $@

W32_PROGRAMS = KITCHK UNTEST PMCHECK HDALOAD W9DEVS ICHWAVE PCTEST VENDTEST NTCHECK HOSTCTL LOADTEST WAVETEST QAAGENT GATETEST WKFPUSE \
    STRMTEST AVSTEST WKLVREG SETUP
$(addprefix build/,$(addsuffix .EXE,$(W32_PROGRAMS))): rt/wkrt.h $(RT32) $(RT_GUI32) $(RT_CON32)

CHECK_TESTS += build/guest_check_log_test
build/guest_check_log_test: qa/guest_check_log_test.c qa/guest_check.c include/wk_log.h include/wk_hang.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Iinclude $< -o $@

build/KITCHK.EXE: qa/guest_check.c include/protocol.h include/wdm_target.h include/wk_log.h include/wk_hang.h | build
	$(W32CC) -i=include -fo=build/guest_check.obj $<
	$(W32_WIN) name $@ option map=build/KITCHK.map file build/guest_check.obj library $(RT32)
	$(PE_NORMALISE) $@

build/SETUP.EXE: gui/setup_launcher.c gui/setup_launcher.h gui/setup_redist.h gui/setup_redist_run.h installer/kit_version.nsh \
    resources/gui.rc resources/setup.ico resources/setup.manifest | build
	$(W32CC) $(RT_WARN) -dWK_KIT_VERSION=$(KIT_VERSION) -fo=build/setup_launcher.obj $<
	$(W32_WIN) name build/SETUP.tmp option map=build/SETUP.map file build/setup_launcher.obj library $(RT32),advapi32
	wrc -q -r -bt=nt -dWK_SETUP -dWK_STARTER -fo=build/setup_launcher.res resources/gui.rc
	wrc -q -bt=nt build/setup_launcher.res build/SETUP.tmp
	$(PE_NORMALISE) build/SETUP.tmp
	mv build/SETUP.tmp $@

build/UNTEST.EXE: qa/desktop_remove.c | build
	$(W32CC) -fo=build/desktop_remove.obj $<
	$(W32_WIN) name $@ option map=build/UNTEST.map file build/desktop_remove.obj library $(RT32)
	$(PE_NORMALISE) $@

build/PMCHECK.EXE: qa/program_manager_check.c include/wdm_target.h | build
	$(W32CC) -i=include -fo=build/program_manager_check.obj $<
	$(W32_WIN) name $@ option map=build/PMCHECK.map file build/program_manager_check.obj library $(RT32)
	$(PE_NORMALISE) $@

build/WKLVREG.EXE: qa/level_registry.c | build
	$(W32CC) $(RT_WARN) -fo=build/level_registry.obj $<
	$(W32_CON) name $@ option map=build/WKLVREG.map file build/level_registry.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

build/HDALOAD.EXE: qa/wdmhda_load.c | build
	$(W32CC) -fo=build/wdmhda_load.obj $<
	$(W32_WIN) name $@ option map=build/HDALOAD.map file build/wdmhda_load.obj library $(RT32)
	$(PE_NORMALISE) $@

build/W9DEVS.EXE: qa/win9x_devices.c | build
	$(W32CC) -fo=build/win9x_devices.obj $<
	$(W32_WIN) name $@ option map=build/W9DEVS.map file build/win9x_devices.obj library $(RT32)
	$(PE_NORMALISE) $@

build/ICHWAVE.EXE: qa/ich_wave.c | build
	$(W32CC) -fo=build/ich_wave.obj $<
	$(W32_WIN) name $@ option map=build/ICHWAVE.map file build/ich_wave.obj library $(RT32),winmm
	$(PE_NORMALISE) $@

build/PCTEST.EXE: qa/portcls_service.c qa/ks_pin_test.h | build
	$(W32CC) -fo=build/portcls_service.obj $<
	$(W32_WIN) name $@ option map=build/PCTEST.map file build/portcls_service.obj library $(RT32)
	$(PE_NORMALISE) $@

build/VENDTEST.EXE: qa/vendor_lifecycle.c | build
	$(W32CC) -fo=build/vendor_lifecycle.obj $<
	$(W32_WIN) name $@ option map=build/VENDTEST.map file build/vendor_lifecycle.obj library $(RT32)
	$(PE_NORMALISE) $@

build/NTCHECK.EXE: qa/native_controls.c | build
	$(W32CC) -fo=build/native_controls.obj $<
	$(W32_WIN) name $@ option map=build/NTCHECK.map file build/native_controls.obj library $(RT32)
	$(PE_NORMALISE) $@

build/W16CHECK.EXE: qa/win16_target_check.c gui/probe.c gui/target.c gui/kit.h include/protocol.h include/wdm_target.h rt/wkrt.h $(RT16) $(RT_GUI16) | build
	mkdir -p build/w16check
	cd build/w16check && for source in $(addprefix ../../,$(filter %.c,$^)); do \
	    stem=$${source##*/}; \
	    INCLUDE="$(WATCOM)/h/win:$(WATCOM)/h" wcc -zq -bt=windows -ml -zw -2 -zl -s -i=../../rt -i=../../include -i=../../gui -fo="$${stem%.c}.obj" "$$source" || exit 1; \
	done
	wlink system windows option quiet,nodefaultlibs,stack=16000,version=3.0,map=build/W16CHECK.map name build/W16CHECK.EXE \
	    file build/rt/gui16.obj,build/w16check/win16_target_check.obj,build/w16check/probe.obj,build/w16check/target.obj \
	    library build/rt/wkrt16.lib

# Setup and Uninstall's failure paths, install.c read by a host test over a
# fake disk (qa/install_host/shim.h): the WDM copies, the marker, the driver
# and group registration.
INSTALL_TEST_SOURCES = include/wkdrvset.h qa/install_rollback_test.c qa/install_host/shim.h gui/install.c gui/kmdfnt3w.h gui/kmdfnt3.h gui/setup_levels.h gui/setup_level_data.h include/wkwdfroute_reg.h include/wkwdfroute_str.h include/wkwdfroute.h rt/rtsha256.c rt/rtsha256.h installer/kit_version.nsh
INSTALL_TEST_CC = $(CC) -fno-builtin -Irt -std=c11 -Wall -Wextra -Werror -O2
CHECK_TESTS += build/install_rollback_test build/install_rollback16_test build/install_rollback_nohost_test build/install_maintenance_nohost_test

build/install_rollback_test: $(INSTALL_TEST_SOURCES) | build
	$(INSTALL_TEST_CC) -DWK_INSTALL_TEST_WIN32 -DWK_INSTALL_TRACE qa/install_rollback_test.c rt/rtsha256.c -o $@

# With the switch of design record 0197 (include/wkdrvset.h) the other way.
build/install_rollback_nohost_test: $(INSTALL_TEST_SOURCES) | build
	$(INSTALL_TEST_CC) -DWK_DRIVER_SETUP_ON=0 -DWK_INSTALL_TEST_WIN32 -DWK_INSTALL_TRACE qa/install_rollback_test.c rt/rtsha256.c -o $@

build/install_maintenance_nohost_test: $(INSTALL_TEST_SOURCES) build/install_maintenance_levels.h | build
	$(INSTALL_TEST_CC) -DWK_DRIVER_SETUP_ON=0 -DWK_INSTALL_TEST_WIN32 -DWK_INSTALL_TRACE -Ibuild -DWK_INSTALL_MAINT_TEST -DWK_KIT_VERSION=$(KIT_VERSION) qa/install_rollback_test.c rt/rtsha256.c -o $@

build/install_rollback16_test: $(INSTALL_TEST_SOURCES) | build
	$(INSTALL_TEST_CC) qa/install_rollback_test.c rt/rtsha256.c -o $@

CHECK_TESTS += build/install_maintenance_test
# The NT 3.x wizard's KMDF component and its altered copies (record 0101).
CHECK_SELFTESTS += qa/kmdfnt3_wizard_test.py
build/install_maintenance_levels.h: qa/setup_level_policy_test.py gui/service.c | build
	python3 -B $< --maintenance-source > $@.tmp && mv $@.tmp $@

build/install_maintenance_test: $(INSTALL_TEST_SOURCES) build/install_maintenance_levels.h | build
	$(INSTALL_TEST_CC) -DWK_INSTALL_TEST_WIN32 -DWK_INSTALL_TRACE -Ibuild -DWK_INSTALL_MAINT_TEST -DWK_KIT_VERSION=$(KIT_VERSION) qa/install_rollback_test.c rt/rtsha256.c -o $@

CHECK_TESTS += build/dde_group_test
build/dde_group_test: qa/dde_group_test.c qa/dde_host/ddeml.h gui/dde.c | build
	$(CC) -Iqa/dde_host -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/wavemix_nt_test
build/wavemix_nt_test: qa/wavemix_nt_test.c mmdrv/wdmwave.c mmdrv/wavemix_nt.h mmdrv/wavepcm.c mmdrv/wkmix.c mmdrv/wkmxd.h \
    include/wkmixio.h include/wkaudpol.h | build
	$(CC) -Iinclude -std=c11 -Wall -Wextra -Werror -O2 qa/wavemix_nt_test.c mmdrv/wavepcm.c mmdrv/wkmix.c -o $@
CHECK_TESTS += build/hostearly_test build/hostearly_win_test build/hostctl_test build/wavemidi_test build/hostctl_kmdf_route_test
build/hostctl_kmdf_route_test: qa/hostctl_kmdf_route_test.c qa/hostctl_kmdf_route.h include/wkwdfroute.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
build/wavemidi_test: mmdrv/wavemix_nt.h mmdrv/wkmix.h mmdrv/wkmxd.h include/wkmixio.h include/wkaudpol.h
build/wavemidi_test: qa/wavemidi_test.c mmdrv/wdmwave.c mmdrv/wavemidi_nt.h mmdrv/wavemidi_bytes.h \
    mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h | build
	$(CC) -Iinclude -std=c11 -Wall -Wextra -Werror -O2 qa/wavemidi_test.c mmdrv/wavepcm.c mmdrv/wkmix.c -o $@

# The mixer core of design record 0181 (M1): its host test as the host's
# types give it, and 32-bit with the Win16 build's types and int defined as
# short in wkmix.c, so a value held in an int is held in 16 bits, as in
# WDMWAV16.DRV (promotion stays the host's; qa/wkmix_alter.py holds the
# core to types of spelled-out width); and its altered copies.
CHECK_TESTS += build/wkmix_test build/wkmix16_test
CHECK_SELFTESTS += qa/wkmix_alter.py
WKMIX_TEST_INPUTS = qa/wkmix_test.c mmdrv/wkmix.c mmdrv/wkmix.h mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h
build/wkmix_test: $(WKMIX_TEST_INPUTS) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 qa/wkmix_test.c mmdrv/wkmix.c mmdrv/wavepcm.c -lm -o $@
build/wkmix16_test: $(WKMIX_TEST_INPUTS) | build
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 -DWK_MIX_LONG_TYPES -Dint=short -c mmdrv/wkmix.c -o build/wkmix16.o
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 -DWK_MIX_LONG_TYPES -DWK_MIX_TEST_INT16 qa/wkmix_test.c mmdrv/wavepcm.c \
	    build/wkmix16.o -lm -o $@

# The rate converter of design record 0181 (C1): its host test as the
# host's types give it, and 32-bit with the Win16 build's types and int
# defined as short in wavepcm.c, as wkmix16_test builds the mixer core; and
# its altered copies, with those of the callers in wdmwav16.c and wdmwave.c
# (the last only with a Win32 compiler, WK_W32_CC).
CHECK_TESTS += build/wavepcm_test build/wavepcm16_test
CHECK_SELFTESTS += qa/wavepcm_tables.py qa/wavepcm_alter.py
WAVEPCM_TEST_INPUTS = qa/wavepcm_test.c mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h
build/wavepcm_test: $(WAVEPCM_TEST_INPUTS) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 qa/wavepcm_test.c mmdrv/wavepcm.c -lm -o $@
build/wavepcm16_test: $(WAVEPCM_TEST_INPUTS) | build
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 -DWK_PCM_LONG_TYPES -Dint=short -c mmdrv/wavepcm.c -o build/wavepcm16.o
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 -DWK_PCM_LONG_TYPES -DWK_PCM_TEST_INT16 qa/wavepcm_test.c \
	    build/wavepcm16.o -lm -o $@

build/hostearly_test: qa/hostearly_test.c include/wkhostearly.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_SELFTESTS += qa/hostearly_alter.py

build/hostearly_win_test: qa/hostearly_win_test.c qa/hostctl_early.h include/wkhostearly.h include/wkhostwait.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -D_GNU_SOURCE -O2 $< -o $@

build/hostctl_test: qa/hostctl_audio.h include/wkaudreg.h include/wkaudpol.h include/wkmixio.h
build/hostctl_test: qa/hostctl_test.c include/wkwdfx_ledger.h include/wkwdfroute_reg.h include/wkwdfroute_str.h qa/hostctl_win.h qa/hostctl_registry_test.c qa/hostctl_kmdf_win.h qa/hostctl_kmdf_registry.h qa/hostctl_registry_paths.h include/wkwdfroute.h qa/hostctl_lib.h qa/hostctl_inf.h qa/hostctl_noclobber.h qa/hostctl_midi_profile.h qa/hostctl_remove.h qa/hostctl_early.h include/wkhostearly.h include/wkhostwait.h qa/hostctl.c qa/hostctl_events.h include/wk_evlog.h host/hcontrol.h installer/desktop.nsi include/wkvercap.h rt/rtsha256.c rt/rtsha256.h include/wkdebugfilter.h qa/wkwdfx/wkwdfx_win.c | build
	$(CC) -std=c11 -Wall -Wextra -Werror -Iinclude -O2 qa/hostctl_test.c rt/rtsha256.c -o $@

HOSTCTL_COLLECT = qa/hostctl_collect.h qa/hostctl_kmdf_registry.h qa/hostctl_registry_paths.h include/wk_diag_snapshot.h include/wk_evlog.h \
    include/wk_log.h include/wkwdfroute.h include/wkwdfroute_str.h include/wkwdfx_ledger.h
CHECK_TESTS += build/hostctl_collect_test
CHECK_SELFTESTS += qa/hostctl_collect_formats_test.py

# The test includes the Win32 reader with fake calls. Use fixed-width
# DDK types for the shared renderer on an LP64 test host.
build/hostctl_collect_test: qa/hostctl_collect_test.c qa/hostctl_collect_fake.h qa/hostctl_collect.c \
    qa/hostctl_collect_win.c $(HOSTCTL_COLLECT) qa/hostctl_lib.h \
    kernel/wkevlog.c qa/wdm_host/ntddk.h qa/wkwdfx/wkwdfx_core.c qa/wkwdfx/wkwdfx_core.h \
    rt/rtsha256.c rt/rtsha256.h installer/kit_version.nsh | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -DWK_KIT_VERSION=$(KIT_VERSION) -DWK_WDM_HOST_LLP64 -Iqa/wdm_host -Iinclude \
	    qa/hostctl_collect_test.c qa/hostctl_collect.c qa/wkwdfx/wkwdfx_core.c kernel/wkevlog.c rt/rtsha256.c -o $@

.PHONY: check-hostctl-collect check-hostctl-collect-formats
check-hostctl-collect: build/hostctl_collect_test
	./build/hostctl_collect_test

check-hostctl-collect-formats: build/hostctl_collect_test
	python3 -B qa/hostctl_collect_formats_test.py selftest

HOSTCTL_COLLECT_OBJS = build/hostctl_collect.obj,build/hostctl_collect_win.obj,build/hostctl_collect_evlog.obj
KIT_VERSION = $(shell sed -n 's/^!define KIT_VERSION "\([0-9.][0-9.]*\)".*/\1/p' installer/kit_version.nsh)

build/HOSTCTL.EXE: qa/hostctl.c qa/hostctl_collect.c qa/hostctl_collect_win.c $(HOSTCTL_COLLECT) \
    installer/kit_version.nsh kernel/wkevlog.c kernel/wkw120vxd_types.h \
    qa/hostctl_audio.h include/wkaudreg.h include/wkaudpol.h include/wkmixio.h include/protocol.h qa/hostctl_win.h qa/hostctl_lib.h qa/hostctl_inf.h qa/hostctl_noclobber.h qa/hostctl_midi_profile.h qa/hostctl_remove.h qa/hostctl_early.h include/wkhostearly.h include/wkhostwait.h \
    qa/hostctl_inventory.h qa/hostctl_nodekey.h include/wkhostkey.h qa/hostctl_events.h include/wk_evlog.h qa/hostctl_kmdf_win.h qa/hostctl_kmdf_route.h include/wkwdfroute_reg.h include/wkwdfroute_str.h include/wkwdfroute.h \
    include/wkhostinv.h host/hcontrol.h host/htree.h include/wkvercap.h include/wkwdfx_ledger.h qa/wkwdfx/wkwdfx_win.h build/wkwdfx_win.obj build/wkcab.obj qa/wkwdfx/wkwdfx_core.c qa/wkwdfx/wkwdfx_core.h include/wkdebugfilter.h | build
	$(W32CC) -i=include -fo=build/hostctl.obj $<
	$(W32CC) $(RT_WARN) -fo=build/hostctl_collect.obj qa/hostctl_collect.c
	$(W32CC) $(RT_WARN) -dWK_KIT_VERSION=$(KIT_VERSION) -fo=build/hostctl_collect_win.obj qa/hostctl_collect_win.c
	$(W32CC) $(RT_WARN) -dWK_EVLOG_VXD -i=include -fo=build/hostctl_collect_evlog.obj kernel/wkevlog.c
	$(W32CC) $(RT_WARN) -fo=build/hostctl_wkwdfx_core.obj qa/wkwdfx/wkwdfx_core.c
	$(W32_CON) name $@ option map=build/HOSTCTL.map file build/hostctl.obj,$(HOSTCTL_COLLECT_OBJS),build/wkwdfx_win.obj,build/wkcab.obj,build/hostctl_wkwdfx_core.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

build/KE2CALL.EXE: qa/ke2call.c $(RT32) $(RT_CON32) | build
	$(W32CC) -fo=build/ke2call.obj $<
	$(W32_CON) name $@ option map=build/KE2CALL.map file build/ke2call.obj library $(RT32)
	$(PE_NORMALISE) $@

# WinMM wave and MIDI driver (user mode) through the NT host.
build/WDMWAVE.DLL: mmdrv/wavemix_nt.h mmdrv/wkmix.c mmdrv/wkmix.h mmdrv/wkmxd.h include/wkmixio.h include/wkaudpol.h
build/WDMWAVE.DLL: mmdrv/wdmwave.c mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h mmdrv/wavemidi_nt.h mmdrv/wavemidi_bytes.h mmdrv/wdmwave.lnk rt/wkrt.h $(RT32) $(RT_DLL32) | build
	$(W32CC) -bd -ox -wx -we -i=include -fo=build/wdmwave.obj mmdrv/wdmwave.c
	$(W32CC) -bd -ox -wx -we -fo=build/wavepcm32.obj mmdrv/wavepcm.c
	$(W32CC) -bd -ox -wx -we -fo=build/wkmix32.obj mmdrv/wkmix.c
	wlink @mmdrv/wdmwave.lnk option nodefaultlibs,dosseg,map=build/WDMWAVE.map \
	    name $@ file $(RT_DLL32),build/wdmwave.obj,build/wavepcm32.obj,build/wkmix32.obj library $(RT32)
	$(PE_NORMALISE) $@

# SHA-256 for DESKTOP Setup, which carries it and does not install it.
build/RDCSHA.DLL: rt/rdcsha.c rt/rdcsha.lnk rt/rtsha256.h rt/wkrt.h $(RT32) $(RT_DLL32) | build
	$(W32CC) -bd -ox -wx -we -fo=build/rdcsha.obj rt/rdcsha.c
	wlink @rt/rdcsha.lnk option nodefaultlibs,dosseg,map=build/RDCSHA.map \
	    name $@ file $(RT_DLL32),build/rdcsha.obj library $(RT32)
	$(PE_NORMALISE) $@

# The programs of design record 0185's guest readings.
build/WKGHAND.EXE build/WKGBCAST.EXE: rt/wkrt.h $(RT32) $(RT_CON32)
build/WKGHAND.EXE: qa/wkgaps_client.c qa/wkgtype.h | build
	$(W32CC) -wx -we -dWK_GAPS_TYPE -fo=build/wkghand.obj $<
	$(W32_CON) name $@ option map=build/WKGHAND.map file build/wkghand.obj library $(RT32)
	$(PE_NORMALISE) $@
build/WKGBCAST.EXE: qa/wkgaps_client.c qa/wkgtype.h | build
	$(W32CC) -wx -we -fo=build/wkgbcast.obj $<
	$(W32_CON) name $@ option map=build/WKGBCAST.map file build/wkgbcast.obj library $(RT32)
	$(PE_NORMALISE) $@

# The Win32 client of the VMM backend's PE loader test (WKLOADT.SYS, mk/v95.mk).
build/LOADTEST.EXE: qa/load_client.c | build
	$(W32CC) -fo=build/load_client.obj $<
	$(W32_CON) name $@ option map=build/LOADTEST.map file build/load_client.obj library $(RT32)
	$(PE_NORMALISE) $@

# The Win32 client of the gateway's guest readings (WKGATE.SYS, mk/v95.mk;
# design record 0029, section 5).
build/GATETEST.EXE: qa/gate_client.c include/wk_gate.h | build
	$(W32CC) -i=include -fo=build/gate_client.obj $<
	$(W32_CON) name $@ option map=build/GATETEST.map file build/gate_client.obj library $(RT32)
	$(PE_NORMALISE) $@

# The programs of design record 0184's guest reading (section 7.4).
build/WKFPUSE.EXE: qa/wkfpuse.c qa/wkfpuse.h | build
	$(W32CC) -wx -we -fo=build/wkfpuse.obj $<
	$(W32_CON) name $@ option map=build/WKFPUSE.map file build/wkfpuse.obj library $(RT32)
	$(PE_NORMALISE) $@
build/WKFPDOS.COM: qa/wkfpdos.asm | build
	$(NASM) -f bin $< -o $@

# The Win32 client of STREAM.SYS's guest readings (WKSTRM.SYS, qa/stream_mini.c;
# design record 0033, section 8, step 6), and the host test of the frame
# pattern and sentinels it and the minidriver share (qa/stream_pattern.h).
GATE_VIDEO_CLIENT = qa/gate_video_client.h include/wk_gate.h
build/gate_video_client.obj: qa/gate_video_client.c $(GATE_VIDEO_CLIENT) | build
	$(W32CC) -wx -we -fo=$@ $<

build/camera_sample.obj: qa/camera_sample.c qa/camera_sample.h qa/qa_number.h rt/rtsha256.h rt/wkrt.h | build
	$(W32CC) -wx -we -ox -fo=$@ $<

build/STRMTEST.EXE: qa/stream_client.c qa/camera_sample.h build/camera_sample.obj qa/stream_pattern.h qa/stream_pin_property.h qa/stream_section11.h $(GATE_VIDEO_CLIENT) build/gate_video_client.obj | build
	$(W32CC) -wx -we -fo=build/stream_client.obj $<
	$(W32_CON) name $@ option map=build/STRMTEST.map file build/stream_client.obj,build/gate_video_client.obj,build/camera_sample.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

build/AVSTEST.EXE: qa/avstream_client.c qa/camera_sample.h qa/qa_number.h build/camera_sample.obj qa/avstream_pattern.h qa/avstream_format.h $(GATE_VIDEO_CLIENT) build/gate_video_client.obj | build
	$(W32CC) -wx -we -fo=build/avstream_client.obj $<
	$(W32_CON) name $@ option map=build/AVSTEST.map file build/avstream_client.obj,build/gate_video_client.obj,build/camera_sample.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

# Triggers the two appy-time phases of the CONFIGMG reading.
build/CMSS.EXE: qa/cmss_client.c qa/cmss.h $(RT32) $(RT_GUI32) | build
	$(W32CC) -wx -we -fo=build/cmss_client.obj $<
	$(W32_WIN) name $@ option map=build/CMSS.map file build/cmss_client.obj library $(RT32)
	$(PE_NORMALISE) $@

# Requests an orderly Windows 95 shutdown for the pending-IRP reading.
build/CMSHUT.EXE: qa/cm_shutdown.c $(RT32) $(RT_GUI32) | build
	$(W32CC) -wx -we -fo=build/cm_shutdown.obj $<
	$(W32_WIN) name $@ option map=build/CMSHUT.map file build/cm_shutdown.obj library $(RT32)
	$(PE_NORMALISE) $@

# Restarts the OSR2 guest after its stream library placement check.
build/REBOOT95.EXE: qa/stream_reboot95.c | build
	$(W32CC) -wx -we -fo=build/stream_reboot95.obj $<
	$(W32_WIN) name $@ option map=build/REBOOT95.map file build/stream_reboot95.obj library $(RT32)
	$(PE_NORMALISE) $@

CHECK_SELFTESTS += qa/stream_install_read.py qa/stream_remaining_read.py qa/gateway_capture_read.py
CHECK_SELFTESTS += qa/stream_section11_read.py
CHECK_SELFTESTS += qa/avstream_k1_read.py
CHECK_SELFTESTS += qa/ks_file_read.py
CHECK_TESTS += build/stream_pattern_test
build/stream_pattern_test: qa/stream_pattern_test.c qa/stream_pattern.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/stream_pattern_test.c -o $@

CHECK_TESTS += build/soak_analysis_test build/camera_sample_test
CHECK_SELFTESTS += qa/camera_verdict.py
build/soak_analysis_test: qa/soak_analysis_test.c qa/soak_analysis.c qa/soak_analysis.h qa/qa_number.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -lm -o $@

build/camera_sample_test: qa/camera_sample_test.c qa/camera_sample.c qa/camera_sample.h qa/qa_number.h rt/rtsha256.c rt/rtsha256.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Irt $(filter %.c,$^) -o $@

build/soak_analysis.obj: qa/soak_analysis.c qa/soak_analysis.h | build
	$(W32CC) -wx -we -ox -fo=$@ $<
build/wave_soak.obj: qa/wave_soak.c qa/wave_soak.h qa/soak_analysis.h qa/qa_number.h rt/wkrt.h | build
	$(W32CC) -wx -we -ox -fo=$@ $<
build/WAVETEST.EXE: qa/wave_client.c qa/wave_soak.h build/wave_soak.obj build/soak_analysis.obj | build
	$(W32CC) -wx -we -fo=build/wave_client.obj $<
	$(W32_CON) name $@ option map=build/WAVETEST.map file build/wave_client.obj,build/wave_soak.obj,build/soak_analysis.obj library $(RT32),winmm
	$(PE_NORMALISE) $@

build/QAAGENT.EXE: qa/qaagent.c | build
	$(W32CC) -fo=build/qaagent.obj $<
	$(W32_CON) name $@ option map=build/QAAGENT.map file build/qaagent.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

CHECK_SELFTESTS += qa/nsis_option_test.py ../tests/test-check-nsis.py
CHECK_SELFTESTS += qa/nsis_version_probe_test.py

build/rt/dll16.obj: rt/rtstart16dll.asm | build
	mkdir -p build/rt
	nasm -f obj $< -o $@

build/WIN95/WDMWAV16.DRV: mmdrv/wdmwav16.c mmdrv/wdmwav16.def mmdrv/wdmwav16.lnk \
    mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h mmdrv/wavepos.h mmdrv/midibytes.h mmdrv/winmm16.h \
    mmdrv/wavmix16.h mmdrv/wavmxd16.h mmdrv/wkmxd.h mmdrv/wkmix.c mmdrv/wkmix.h \
    include/wk_audio.h include/protocol.h $(RT16) build/rt/dll16.obj | build
	mkdir -p build/WIN95
	$(W16CC) -3 -bd -zu -i=include -wx -we -fo=build/wdmwav16-16.obj $<
	$(W16CC) -3 -bd -zu -i=include -wx -we -fo=build/wavepcm-16.obj mmdrv/wavepcm.c
	$(W16CC) -3 -bd -zu -i=include -wx -we -fo=build/wkmix-16.obj mmdrv/wkmix.c
	wlink @mmdrv/wdmwav16.lnk name $@ option map=build/WIN95/WDMWAV16.map \
	    file build/rt/dll16.obj,build/wdmwav16-16.obj,build/wavepcm-16.obj,build/wkmix-16.obj library $(RT16)

CHECK_SELFTESTS += qa/winmm95_setup_test.py
# WININIT.INI behind the profile cache (issue 0041).
CHECK_SELFTESTS += qa/setup_rename_queue_test.py
CHECK_TESTS += build/winmm95_test build/winmm95_ks_test
build/winmm95_test: qa/winmm95_test.c qa/winmm95_win16.c qa/winmm95_win16.h qa/winmm95_mix.h mmdrv/wdmwav16.c \
    mmdrv/wavmix16.h mmdrv/wavmxd16.h mmdrv/wkmxd.h mmdrv/wkmix.c mmdrv/wkmix.h \
    mmdrv/wavepcm.c mmdrv/wavepcm.h mmdrv/wavepcmt.h mmdrv/wavepos.h \
    mmdrv/midibytes.h kernel/vxd_audio_pm.h include/wk_audio.h include/protocol.h | build
	$(CC) -Iinclude -std=c99 -Wall -Wextra -Werror -O2 $(filter-out mmdrv/wdmwav16.c,$(filter %.c,$^)) -o $@

build/winmm95_ks_test: qa/winmm95_ks_test.c qa/winmm95_ks.h qa/vmm_pnplife_host/ntddk.h \
    kernel/vxd_audio.c kernel/vxd_host.h kernel/vxd_audio_pm.h include/wk_audio.h include/wkaudpol.h include/protocol.h | build
	$(CC) -Iinclude -Iqa/vmm_pnplife_host -fshort-wchar -std=c99 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/setup_launcher_test build/setup_levels_test build/setup_desktop_policy_test build/setup_kmdf_policy_test build/setup_kmdf_files_test build/setup_kmdf98_test build/setup_kmdf95_test build/setup_kmdf_legacy_test build/setup_upgrade_test build/setup_storage_test build/setup_supplement98_test build/setup_wininit_test
build/setup_launcher_test: qa/setup_launcher_test.c gui/setup_launcher.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/setup_redist_test
build/setup_redist_test: qa/setup_redist_test.c gui/setup_redist.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/setup_desktop_policy_test: qa/setup_desktop_policy_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
build/setup_kmdf_policy_test: qa/setup_kmdf_policy_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
build/setup_kmdf_files_test: qa/setup_kmdf_files_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
# The 98 SE and Me cold payload's install, interruption and removal (record 0146).
build/setup_kmdf98_test: qa/setup_kmdf98_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
# The same installation on Windows 95 (record 0123, section 5).
build/setup_kmdf95_test: qa/setup_kmdf95_test.py qa/setup_kmdf98_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
# Microsoft's pair of an earlier kit on Windows 95, 98 and Me (record 0180).
build/setup_kmdf_legacy_test: qa/setup_kmdf_legacy_test.py qa/setup_kmdf98_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
build/setup_upgrade_test: qa/setup_upgrade_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@
# The 98-family supplement refresh under the second VxD name (records 0177, 0179).
build/setup_supplement98_test: qa/setup_supplement98_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@

# The reading of WININIT.INI beside other programs (record 0221).
build/setup_wininit_test: qa/setup_wininit_test.py | build
	tr -d '\r' < $< > $@
	chmod +x $@

# Another converter leaves every Explorer Setup as it was (record 0219); needs makensis.
.PHONY: converter-apart
converter-apart:
	python3 -B qa/converter_apart.py

.PHONY: setup-kmdf-files-compile-check
setup-kmdf-files-compile-check: build/setup_kmdf_files_test build/setup_kmdf98_test build/setup_kmdf95_test build/setup_kmdf_legacy_test
	./build/setup_kmdf_files_test --compile-only
	./build/setup_kmdf98_test --compile-only
	./build/setup_kmdf95_test --compile-only
	./build/setup_kmdf_legacy_test --compile-only

CHECK_SELFTESTS += qa/setup_level_policy_test.py
CHECK_SELFTESTS += installer/gen_setup_sha256.py
build/setup_levels_test: qa/setup_levels_test.c gui/setup_levels.h gui/setup_level_data.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
build/setup_storage_writers.h: qa/setup_level_policy_test.py gui/service.c qa/hostctl.c qa/hostctl_lib.h | build
	python3 -B $< --storage-source > $@.tmp && mv $@.tmp $@
build/setup_storage_test: qa/setup_storage_test.c build/setup_storage_writers.h include/wkvercap.h include/wkaudreg.h include/wkaudpol.h | build
	$(CC) -Ibuild -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
