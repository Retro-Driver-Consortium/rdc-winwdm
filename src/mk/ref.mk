# The class modules, PORTCLS.SYS, KS.SYS and USBD.SYS, the kernel-mode CNG
# RDCCNG.SYS (design record 0116), the Windows 95
# PORTCLS.SYS (build/WIN95, design record 0025, section 3.6), and their test drivers,
# built by installer/build_msvc.py (groups class and tests; design record
# 0028); their copies for the package and their host test; included by
# src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/portcls_dispatch_test build/portcls_midi_test
# RDCCNG.SYS's BCrypt functions, AES and SHA-1: the FIPS-197, SP 800-38A,
# FIPS 180-4 and RFC 2202 vectors and the contract of each name (record 0116).
CHECK_TESTS += build/wkcng_test
build/wkcng_test: qa/wkcng_test.c kernel/wkcng.c kernel/wkcngalg.c kernel/wkcngtab.c kernel/wkcng.h kernel/wkcngalg.h kernel/wkddk.h kernel/pebind.h qa/cng_host/ntddk.h kernel/rdccng.def | build
	$(CC) -DWK_HOST_TEST -Iqa/cng_host -Ikernel -std=c11 -fshort-wchar -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The guest reading WKCNGT.SYS (qa/cng_drv.c) run on the build host first, and
# altered copies of the functions, each shown to fail its named check.
CHECK_TESTS += build/cng_contract_test
CHECK_SELFTESTS += qa/wkcng_alter.py
build/cng_contract_test: qa/cng_contract_test.c qa/cng_contract.c qa/cng_contract.h qa/cng_expect.h kernel/wkcng.c kernel/wkcngalg.c kernel/wkcng.h kernel/wkcngalg.h kernel/wkddk.h qa/cng_host/ntddk.h | build
	$(CC) -DWK_HOST_TEST -Iqa/cng_host -Ikernel -Iqa -std=c11 -fshort-wchar -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The names the stand-ins answer for the RDC USB drivers (design records 0024
# and 0025, sections 3.6).
CHECK_SELFTESTS += qa/standin_names.py

MSVC_IMAGES += build/STREAM.SYS build/PORTCLS.SYS build/WIN95/PORTCLS.SYS build/WIN95/KS.SYS build/KS.SYS build/USBD.SYS build/RDCCNG.SYS build/WKHID.SYS build/WKPCINT.SYS build/WKKS.SYS build/WKCNGT.SYS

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

build/portcls_midi_test: qa/portcls_midi_test.c host/pcpacket.h host/pcservice.h kernel/wkcc.h | build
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
	$(CC) -DWK_HOST -Iqa/units_host -Ikernel -Iinclude -std=c11 -fshort-wchar -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# STREAM.SYS's WDM side, src/kernel/stream.c itself, over stand-in declarations
# (qa/stream_kern_host/) and a test kernel of coroutine threads, a virtual clock
# and checked locks (qa/stream_kern.c): registration, devices, filters, pins,
# the completion thread, the teardown mutex, the shares of a read's IRP, cancel,
# admission and rundown, the stale timer DPC (design record 0033, section 8,
# step 3a). It needs ucontext, so a Linux build host; the altered copies
# (qa/stream_kern_alter.py) are each shown to fail it. -Wno-int-in-bool-context:
# stream.c tests a product of two counts as a flag, which GCC 15 warns of.
CHECK_TESTS += build/stream_kern_test
build/stream_kern_test: qa/stream_kern_test.c qa/stream_kern.c kernel/stream.c kernel/stream_core.c kernel/stream_core.h kernel/stream_abi.h kernel/wkddk.h qa/stream_kern_host/ntddk.h qa/stream_kern_host/ks.h qa/stream_kern_host/kern.h | build
	$(CC) -Iqa/stream_kern_host -Ikernel -std=c11 -fshort-wchar -Wall -Wextra -Werror -Wno-missing-braces -Wno-int-in-bool-context -O2 qa/stream_kern_test.c qa/stream_kern.c kernel/stream_core.c -o $@

# PortCls's resource lists (kernel/portcls_resources.c), which PORTCLS.SYS and
# the Windows 95 PORTCLS.SYS share: a device started with no hardware
# resources gets an empty list.
CHECK_TESTS += build/portcls_resources_test
build/portcls_resources_test: qa/portcls_resources_test.c kernel/portcls_resources.c kernel/portcls_x86.h kernel/wkddk.h qa/pcres_host/ntddk.h qa/pcres_host/portcls.h | build
	$(CC) -Iqa/pcres_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# Target ABI is compiled by build_msvc.py class. This runs the hosted linker
# and checks the map against both AVStream inventories.
CHECK_TESTS += build/avstream_bind_test
CHECK_TESTS += build/avstream_map9x_test
build/avstream_map9x_test: qa/avstream_map9x_test.c kernel/ks_avstream_map9x.c kernel/wdxp9xpages.h kernel/wdxp9x.h kernel/wkcc.h qa/wkw120_host/ntddk.h | build
	$(CC) -DWK_AVS_MAP9X_TEST -Iqa/wkw120_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
CHECK_SELFTESTS += qa/avstream_imports.py
build/avstream_bind_test: qa/avstream_bind_test.c kernel/wkimpwalk.h host/hxpdata.h kernel/wdxpdata.h \
    host/hload.c host/hkernel2.c host/hmodules.h host/hpure.h host/h600pure.h host/htree.h \
    include/wkwdfroute.h \
    include/wkwdfx_image.h include/wkwdfx_ledger.h rt/rtsha256.c rt/rtsha256.h \
    kernel/wdxpntversion.h kernel/wdxpversion.c kernel/wdxpversion.h \
    kernel/wkpe.h kernel/wkcc.h kernel/wdmmodhook.h kernel/wdmpages.h kernel/wkalias.h \
    kernel/ks_avstream_exports.inc | build
	$(CC) -std=c11 -fshort-wchar -Wall -Wextra -Werror -O2 $< rt/rtsha256.c -o $@

# The production AVStream object and dispatch paths over the deterministic
# stream test kernel, including its fault injection and checked locks.
AVS_TEST_SOURCES = $(wildcard kernel/ks_avstream_*.c)
CHECK_TESTS += build/avstream_objects_test build/avstream_objects_x86_test build/avstream_early_file_test
AVS_TEST_FLAGS = -DWK_AVS_TEST -DWK_AVS_NATIVE_TEST -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_MAP98 -DWK_PCLIB -DWK_HUSB_TEST \
    -Iqa/usb_bridge_host -Iqa/stream_kern_host -Ikernel -std=c11 -fshort-wchar -Wall -Wextra -Werror -Wno-missing-braces -O2
AVS_TEST_X86 = -m32 -maccumulate-outgoing-args -no-pie -DWK_AVS_TEST_X86

# Exercise the standalone file implementation with the same dispatch fixture.
build/ks_avstream_early_file.o: kernel/ks_avstream_file.c kernel/ks_avstream_private.h kernel/ks_avstream.h \
    kernel/ks_avstream_device.h kernel/nt_legacy.h kernel/wkw120_private.h \
    qa/stream_kern_host/ntddk.h qa/stream_kern_host/ks.h | build
	$(CC) $(AVS_TEST_X86) $(AVS_TEST_FLAGS) -DWK_AVS_EARLY_NT -c $< -o $@

build/avstream_early_file_test: build/ks_avstream_early_file.o
build/avstream_early_file_test: AVS_FILE_OBJECT = build/ks_avstream_early_file.o
build/avstream_early_file_test: AVS_TEST_ARCH = $(AVS_TEST_X86) -DWK_AVS_TEST_EARLY_FILE
# Keep outgoing argument space fixed so the ESP samples bracket each call.
# A non-PIE image keeps the 9x fixture's static user buffer below 2 GB.
build/avstream_objects_x86_test: AVS_TEST_ARCH = $(AVS_TEST_X86)
build/avstream_objects_test build/avstream_objects_x86_test build/avstream_early_file_test: qa/avstream_objects_test.c qa/avstream_mini.c qa/avstream_video.c qa/avstream_video.h qa/avstream_pattern.h \
    qa/avstream_rebind_names.h qa/avstream_kern.c qa/stream_kern.c host/husb_urb.c host/husb_bridge.h host/hiso.h $(AVS_TEST_SOURCES) \
    qa/usb_bridge_host/bridge.h qa/usb_bridge_host/usb.h qa/usb_bridge_host/usbioctl.h \
    kernel/ks_connect.c kernel/ks_property.c kernel/ks_intersection.c kernel/ks_avstream_private.h kernel/ks_avstream.h kernel/ks_avstream_device.h kernel/wkw120_private.h \
    kernel/ks_avstream_exports.inc kernel/ks_avstream_trace.h kernel/nt_legacy.h \
    qa/stream_kern_host/ntddk.h qa/stream_kern_host/ks.h qa/stream_kern_host/kern.h | build
	$(CC) $(AVS_TEST_ARCH) $(AVS_TEST_FLAGS) $(filter-out $(if $(AVS_FILE_OBJECT),kernel/ks_avstream_file.c),$(filter %.c,$^)) $(AVS_FILE_OBJECT) -o $@
