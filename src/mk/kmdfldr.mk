# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# WDFLDR.SYS, the own KMDF loader: design record 0101, section 7, item 1.
# build_msvc.py's wdfldr group makes the image; check-imports (run by check)
# holds it to scripts/imports/wdfldr.sys.allow once it is built.
CHECK_TESTS += build/wdfldr_test
CHECK_SELFTESTS += qa/wdfldr_image_test.py
NE_LE_IMAGES += build/WDFLDR.SYS
WDFLDR_TEST_SOURCES = qa/wdfldr_test.c qa/wdfldr_host.h kmdf/ldr/wdfldr.c kmdf/ldr/wdfldr.h kmdf/ldr/wdfbind.h include/wkwdfldr.h mk/kmdfldr.mk
WDFLDR_TEST_FLAGS = -pthread -std=gnu11 -fshort-wchar -Wall -Wextra -Wno-multichar -Werror -O2 -DWDFLDR_TEST -Iqa -Ikmdf/ldr -Iinclude

build/wdfldr_test: $(WDFLDR_TEST_SOURCES) kmdf/ldr/wdfldr.def qa/kmdf_imports_test.py installer/build_kmdf.py installer/build_msvc.py | build
	python3 -IB qa/kmdf_imports_test.py --loader-def
	$(CC) $(WDFLDR_TEST_FLAGS) qa/wdfldr_test.c -o $@

build/wdfldr_seam.o: $(WDFLDR_TEST_SOURCES) | build
	$(CC) $(WDFLDR_TEST_FLAGS) -DWDFLDR_SEAM -Dmain=WdfLdrHostTests -c qa/wdfldr_test.c -o $@
