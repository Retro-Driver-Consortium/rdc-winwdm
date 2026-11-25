# The class modules, PORTCLS.SYS, KS.SYS and USBD.SYS, their copies for the
# package, their test drivers and their host test; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/portcls_dispatch_test

build/PORTCLS.SYS: kernel/portcls.c kernel/portcls_resources.c kernel/portcls_x86.h kernel/portcls_dispatch.h kernel/portcls.def build/ks_memory.o | build
	$(CC32) $(DDK_CFLAGS) $(NT_DRIVER_LDFLAGS) -Wl,--kill-at -o $@ $(filter %.c,$^) kernel/portcls.def build/ks_memory.o -lntoskrnl -lhal

build/ks_intersection.o: kernel/ks_intersection.c kernel/nt_legacy.h | build
	$(CC32) $(DDK_CFLAGS) -c $< -o $@

build/KS.SYS: kernel/ks_property.c kernel/ks_connect.c kernel/ks.def kernel/nt_legacy.h build/ks_memory.o build/ks_intersection.o | build
	$(CC32) $(DDK_CFLAGS) $(NT_DRIVER_LDFLAGS) -Wl,--kill-at -o $@ $(filter %.c,$^) kernel/ks.def $(filter %.o,$^) -lntoskrnl

build/USBD.SYS: kernel/usbd_legacy.c kernel/usbd.def build/ks_memory.o | build
	$(CC32) $(DDK_CFLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $^ -lntoskrnl

build/USB/USBD.SYS: build/USBD.SYS
	mkdir -p build/USB
	cp $< $@

build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS: build/AUDIO/%.SYS: build/%.SYS
	mkdir -p build/AUDIO
	cp $< $@

build/FEAUDIO/QEMUAUD.INF: installer/QEMUAUD.INF | build
	mkdir -p build/FEAUDIO
	awk '{printf "%s\r\n", $$0}' $< > $@

build/libportcls-legacy.a: kernel/portcls.def | build
	$(CROSS)dlltool -k -d $< -l $@

build/libks-legacy.a: kernel/ks.def | build
	$(CROSS)dlltool -k -d $< -l $@

build/libhidparse-qa.a: qa/hid_client.def | build
	$(CROSS)dlltool -k -d $< -l $@

build/WKHID.SYS: qa/hid_client.c build/libhidparse-qa.a build/ks_memory.o | build
	$(CC32) $(NT_CFLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $^ -lntoskrnl -lhal

build/WKPCINT.SYS: qa/edu_dma.c qa/edu_interrupt.c qa/portcls_interrupt.c kernel/portcls_x86.h include/wdm_interrupt.h include/wdm_dma.h build/libwinwdm.a build/libportcls-legacy.a | build
	$(CC32) $(DDK_CFLAGS) -DWK_EDU_INTERRUPT -DWK_EDU_PORTCLS $(NT_DRIVER_LDFLAGS) -o $@ $(filter %.c,$^) build/libwinwdm.a build/libportcls-legacy.a -lntoskrnl -lhal

build/ks_intersection_test.o: qa/ks_intersection_test.c | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/ks_pin_test.o: qa/ks_pin_io.c qa/ks_pin_test.h kernel/nt_legacy.h | build
	$(CC32) $(DDK_CFLAGS) -c $< -o $@

build/WKKS.SYS: qa/ks_property_test.c build/ks_intersection_test.o build/ks_pin_test.o build/libks-legacy.a build/ks_memory.o | build
	$(CC32) $(NT_CFLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $^ -lntoskrnl -lhal

# WKHID.SYS and WKKS.SYS link $^, so their objects' rules carry the headers instead.
build/PORTCLS.SYS build/KS.SYS build/ks_intersection.o build/WKPCINT.SYS build/ks_intersection_test.o build/ks_pin_test.o: $(WK_CC_HEADERS)

build/portcls_dispatch_test: qa/portcls_dispatch_test.c kernel/portcls_dispatch.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
