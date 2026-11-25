# The class modules, PORTCLS.SYS, KS.SYS and USBD.SYS, and their test drivers,
# built by installer/build_msvc.py (groups class and tests; design record
# 0028); their copies for the package and their host test; included by
# src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/portcls_dispatch_test

MSVC_IMAGES += build/PORTCLS.SYS build/KS.SYS build/USBD.SYS build/WKHID.SYS build/WKPCINT.SYS build/WKKS.SYS

build/USB/USBD.SYS: build/USBD.SYS
	mkdir -p build/USB
	cp $< $@

build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS: build/AUDIO/%.SYS: build/%.SYS
	mkdir -p build/AUDIO
	cp $< $@

build/FEAUDIO/QEMUAUD.INF: installer/QEMUAUD.INF | build
	mkdir -p build/FEAUDIO
	awk '{printf "%s\r\n", $$0}' $< > $@

build/portcls_dispatch_test: qa/portcls_dispatch_test.c kernel/portcls_dispatch.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
