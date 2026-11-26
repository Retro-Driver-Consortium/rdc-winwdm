# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Test miniport radio: design record 0036 section 5;
# docs/testing/wpa-test-miniport.md.
CHECK_TESTS += build/wkwlpure_test
build/wkwlpure_test: qa/wkwltest/wkwlpure_test.c qa/wkwltest/wkwlpure.c qa/wkwltest/wkwlpure.h qa/wkwltest/wkwlwire.h mk/wkwltest.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror $(filter %.c,$^) -o $@

.PHONY: wkwl-alter
wkwl-alter:
	python3 qa/wkwltest/wkwl_alter.py
