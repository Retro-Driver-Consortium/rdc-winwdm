# kmdf.mk - host checks of the own KMDF framework's port (design record 0101).
#
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

# Build the KMDF fallback against the host stand-in for the DDK.
build/kmdf_sec_test: qa/kmdf_sec_test.c qa/kmdf_sec_host.h kmdf/port/rdckmdfsec.c kernel/wkdevicesec.c kernel/wkdevicesec.h | build
	$(CC) -DRDC_KMDF_SECURITY_HOST_TEST -Iqa -std=c11 -fshort-wchar -Wall -Wextra -Werror -Wno-multichar -O2 qa/kmdf_sec_test.c kmdf/port/rdckmdfsec.c kernel/wkdevicesec.c -o $@

# The auxiliary library's module list as Windows 2000 and later answer it (issue 0009).
CHECK_TESTS += build/kmdf_aux_test build/kmdf_aux_test64
CHECK_SELFTESTS += qa/wkwdf_owner_image_test.py qa/check_i386_test.py
# No plain RegFlushKey in a program that runs on NT 3.1 to 4.0.
CHECK_SELFTESTS += qa/hive_flush_source_test.py

# Windows Python uses WK_WDK71 to find the kit. The default host-only check
# needs neither Windows Python nor the kit. WK_WDK71 may also be passed to make.
ifneq ($(strip $(WK_WDK71)),)
.PHONY: kmdf-owner-amd64
kmdf-owner-amd64:
	python.exe -IB installer/build_wkwdfh_wdk.py --wdk "$(WK_WDK71)" $(WKWDFH_WDK_OPTIONS)
check: kmdf-owner-amd64
check-imports: kmdf-owner-amd64
endif

CHECK_SELFTESTS += qa/kmdf_imports_test.py qa/kmdf_bind_abi_test.py qa/kmdf_unwind_test.py
build/kmdf_aux_test64: qa/kmdf_aux_test.c qa/kmdf_aux_host/aux_klib.h kmdf/port/rdckmdfaux.c kernel/wkmodquery.h | build
	$(CC) -m64 -D_WIN64 -Iqa/kmdf_aux_host -std=c11 -Wall -Wextra -Werror -Wno-multichar -O2 $(filter %.c,$^) -o $@
build/kmdf_aux_test: qa/kmdf_aux_test.c qa/kmdf_aux_host/aux_klib.h kmdf/port/rdckmdfaux.c kernel/wkmodquery.h | build
	$(CC) -m32 -Iqa/kmdf_aux_host -std=c11 -Wall -Wextra -Werror -Wno-multichar -O2 $(filter %.c,$^) -o $@

# Each first-call path needs its own process.
.PHONY: check-kmdf-security
check: check-kmdf-security
check-kmdf-security: build/kmdf_sec_test
	./build/kmdf_sec_test
	./build/kmdf_sec_test native
	./build/kmdf_sec_test probe
	./build/kmdf_sec_test diag-class

# The library's bind routines, copied unchanged from the imported framework
# source by qa/kmdf_bind_extract.py and run on the host (record 0101, step 1).
CXX ?= g++
KMDF_BIND_SOURCES = kmdf/upstream/src/framework/shared/inc/private/common/fxldr.h kmdf/upstream/src/framework/shared/inc/private/common/fxverifier.h kmdf/upstream/src/framework/kmdf/inc/private/fxdynamics.h kmdf/upstream/src/framework/kmdf/inc/private/fxlibrarycommon.h $(wildcard kmdf/upstream/src/framework/kmdf/inc/private/wdf1*.h) kmdf/upstream/src/framework/kmdf/src/dynamic/version/version.cpp kmdf/upstream/src/framework/kmdf/src/librarycommon/fxlibrarycommon.cpp kmdf/upstream/src/publicinc/wdf/kmdf/1.17/wdffuncenum.h installer/build_kmdf.py
build/kmdf_bind_lib.cpp: qa/kmdf_bind_extract.py $(KMDF_BIND_SOURCES) | build
	python3 -B qa/kmdf_bind_extract.py build/kmdf_bind_lib
CHECK_TESTS += build/kmdf_bind_test
build/kmdf_bind_test: build/kmdf_bind_lib.cpp qa/kmdf_bind_test.cpp qa/kmdf_bind_host.h build/wdfldr_seam.o | build
	$(CXX) -pthread -std=c++11 -fshort-wchar -Iqa -Ibuild -Wall -Wextra -Werror -Wno-missing-field-initializers -fno-strict-aliasing -O2 build/kmdf_bind_lib.cpp qa/kmdf_bind_test.cpp build/wdfldr_seam.o -o $@
