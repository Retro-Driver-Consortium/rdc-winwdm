# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/wkn6tpure_test

build/wkn6tpure_test: qa/wkn6test/wkn6tpure_test.c qa/wkn6test/wkn6tpure.c qa/wkn6test/wkn6tpure.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror $(filter %.c,$^) -o $@
