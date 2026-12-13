# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Test miniport radio: design record 0036 section 5;
# docs/testing/wpa-test-miniport.md.
CHECK_TESTS += build/wkwlpure_test build/wkwlreg51_test build/wkwlprobeio_test
CHECK_SELFTESTS += qa/wkwltest/wkwl_inf_test.py
# check-imports (run by check) holds the image to its list and to the
# export catalogs its systems line names, once build_msvc.py has made it.
NE_LE_IMAGES += build/WKWLTEST.SYS build/ndis51/WKWLTEST.SYS build/ndis51host/WKWLTEST.SYS \
    build/ndisfe/WKWLTEST.SYS build/WKWLCANC.EXE
build/wkwlpure_test: qa/wkwltest/wkwlpure_test.c qa/wkwltest/wkwlpure.c qa/wkwltest/wkwlpure.h qa/wkwltest/wkwlwire.h mk/wkwltest.mk qa/wifi_fixture.h | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror -Iqa $(filter %.c,$^) -o $@
build/wkwlreg51_test: qa/wkwltest/wkwlreg51_test.c qa/wkwltest/wkwlreg51.h mk/wkwltest.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror $< -o $@

build/wkwlprobeio_test: qa/wkwltest/wkwlprobeio_test.c qa/wkwltest/wkwlprobeio.h mk/wkwltest.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror $< -o $@

.PHONY: wkwl-alter
wkwl-alter:
	python3 qa/wkwltest/wkwl_alter.py
