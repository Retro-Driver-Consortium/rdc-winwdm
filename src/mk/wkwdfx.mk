# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/wkwdfx_test build/wkcab_test build/wkclaim_test
CHECK_SELFTESTS += qa/check_wkwdfx_win_compile.py qa/wkwdfx_retire_alter.py
# Planted faults in the own KMDF on NT 3.1 to 4.0 and in HOSTCTL's repair rule
# (record 0101, amendment for NT 3.1 to 3.51).
CHECK_SELFTESTS += qa/wkclaim_win_alter.py qa/hostctl_kmdf_route_alter.py
NE_LE_IMAGES += build/WKWDFX.EXE build/WKWDFXG.EXE
RT_PROGRAMS += build/WKWDFX.EXE build/WKWDFXG.EXE

WKWDFX_CORE = qa/wkwdfx/wkwdfx_core.c
WKWDFX_HEADER = qa/wkwdfx/wkwdfx_core.h include/wkwdfx_ledger.h
WKWDFX_WIN_HEADER = qa/wkwdfx/wkwdfx_win.h $(WKWDFX_HEADER)

build/wkwdfx_test: qa/wkwdfx_test.c $(WKWDFX_CORE) $(WKWDFX_HEADER) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wkcab_test: qa/wkcab_test.c qa/wkwdfx/wkcab.c qa/wkwdfx/wkcab.h $(WKWDFX_CORE) rt/rtsha256.c rt/rtsha256.h $(WKWDFX_HEADER) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -I. -DWKCAB_CHECK $(filter %.c,$^) -o $@

build/wkclaim_test: qa/wkclaim_test.c qa/wkwdfx/wkclaim.c qa/wkwdfx/wkclaim.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wkclaim.obj: qa/wkwdfx/wkclaim.c qa/wkwdfx/wkclaim.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkclaim_win.obj: qa/wkwdfx/wkclaim_win.c qa/wkwdfx/wkclaim.h qa/wkwdfx/wkwdfx_win.h $(WKWDFX_HEADER) rt/wkrt.h rt/rtsha256.h kernel/wkcarrier.h include/wkwdflegacy_win.h include/wkwdflegacy.h include/wkwdfroute.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkclaim_carrier.obj: kernel/wkcarrier.c kernel/wkcarrier.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkwdfx.obj: qa/wkwdfx/wkwdfx.c $(WKWDFX_HEADER) qa/wkwdfx/wkwdfx_win.h rt/wkrt.h rt/rtsha256.h kernel/wkcarrier.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkwdfx_core.obj: $(WKWDFX_CORE) $(WKWDFX_HEADER) | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkcab.obj: qa/wkwdfx/wkcab.c qa/wkwdfx/wkcab.h $(WKWDFX_HEADER) | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/wkwdfx_win.obj: qa/wkwdfx/wkwdfx_win.c $(WKWDFX_WIN_HEADER) qa/wkwdfx/wkcab.h rt/wkrt.h rt/rtsha256.h include/wkwdfroute.h | build
	$(W32CC) $(RT_WARN) -fo=$@ $<

build/WKWDFX.EXE: build/wkwdfx.obj build/wkwdfx_core.obj build/wkwdfx_win.obj build/wkcab.obj build/wkclaim.obj build/wkclaim_win.obj build/wkclaim_carrier.obj $(WKWDFX_WIN_HEADER) $(RT32) $(RT_CON32)
	$(W32_CON) name $@ option map=build/WKWDFX.map file build/wkwdfx.obj,build/wkwdfx_core.obj,build/wkwdfx_win.obj,build/wkcab.obj,build/wkclaim.obj,build/wkclaim_win.obj,build/wkclaim_carrier.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

# DESKTOP Setup carries the same program linked for the GUI subsystem, so a
# silent Setup shows no console, and holds the copy it unpacks to this digest.
build/WKWDFXG.EXE: build/wkwdfx.obj build/wkwdfx_core.obj build/wkwdfx_win.obj build/wkcab.obj build/wkclaim.obj build/wkclaim_win.obj build/wkclaim_carrier.obj $(WKWDFX_WIN_HEADER) $(RT32) $(RT_CON32)
	$(W32_CONGUI) name $@ option map=build/WKWDFXG.map file build/wkwdfx.obj,build/wkwdfx_core.obj,build/wkwdfx_win.obj,build/wkcab.obj,build/wkclaim.obj,build/wkclaim_win.obj,build/wkclaim_carrier.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

build/WKWDFXG.SHA: build/WKWDFXG.EXE
	python3 -c "import hashlib,sys; open(sys.argv[2],'w').write(hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest().upper())" $< $@

# Guest interruption readings use this executable directly.
build/wkwdfxt.obj: qa/wkwdfx/wkwdfx.c $(WKWDFX_HEADER) qa/wkwdfx/wkwdfx_win.h kernel/wkcarrier.h rt/wkrt.h | build
	$(W32CC) $(RT_WARN) -dWKWDFX_TEST_STOP -fo=$@ $<

build/WKWDFXT.EXE: build/wkwdfxt.obj build/wkwdfx_core.obj build/wkwdfx_win.obj build/wkcab.obj build/wkclaim.obj build/wkclaim_win.obj build/wkclaim_carrier.obj $(RT32) $(RT_CON32)
	$(W32_CON) name $@ option map=build/WKWDFXT.map file build/wkwdfxt.obj,build/wkwdfx_core.obj,build/wkwdfx_win.obj,build/wkcab.obj,build/wkclaim.obj,build/wkclaim_win.obj,build/wkclaim_carrier.obj library $(RT32),advapi32
	$(PE_NORMALISE) $@

imports: build/WKWDFX.EXE build/WKWDFXG.EXE
rt-check: build/WKWDFX.EXE build/WKWDFXG.EXE
