# The class modules, PORTCLS.SYS, KS.SYS and USBD.SYS, the Windows 95
# PORTCLS.SYS (build/WIN95, design record 0025, section 3.6), and their test drivers,
# built by installer/build_msvc.py (groups class and tests; design record
# 0028); their copies for the package and their host test; included by
# src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/portcls_dispatch_test
# The names the stand-ins answer for the RDC USB drivers (design records 0024
# and 0025, sections 3.6).
CHECK_SELFTESTS += qa/standin_names.py

MSVC_IMAGES += build/STREAM.SYS build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/KS.SYS build/USBD.SYS build/WKHID.SYS build/WKPCINT.SYS build/WKKS.SYS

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

# STREAM.SYS's core, the stream class's queues, synchronization, timers and
# priority routines (design record 0033, section 8, step 3).
CHECK_TESTS += build/stream_test
build/stream_test: qa/stream_test.c kernel/stream_core.c kernel/stream_core.h kernel/stream_abi.h qa/stream_host/wks_types.h | build
	$(CC) -DWK_HOST_TEST -Iqa/stream_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 qa/stream_test.c kernel/stream_core.c -o $@

# The static pin and topology properties (kernel/ks_property.c), which KS.SYS
# exports and the driver host links without an entry of its own (-DWK_HOST).
CHECK_TESTS += build/ks_property_host_test
build/ks_property_host_test: qa/ks_property_host_test.c kernel/ks_property.c qa/units_host/ks.h qa/units_host/ntifs.h qa/units_host/ntddk.h | build
	$(CC) -DWK_HOST -Iqa/units_host -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
