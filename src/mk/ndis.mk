# The NDIS 5 miniport host, its translators to each system's NDIS and the
# supplicant (docs/roadmap.md, Phase 6; design record 0030), with their host
# tests; included by src/Makefile. So far the host's pure parts with their
# host test, and the check of the layouts an i386 miniport reaches, built by
# the cross compiler as the images are and run by check through the test's
# prerequisite.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/ndis_pure_test

build/ndis/layout.o: ndis/ndislayout.c ndis/wkndisabi.h ndis/ndispure.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -c $< -o $@

build/ndis:
	mkdir -p $@

build/ndis_pure_test: qa/ndis_pure_test.c ndis/ndispure.c ndis/ndispure.h build/ndis/layout.o | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
