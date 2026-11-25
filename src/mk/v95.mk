# The VMM backend: its kernel images (WINWDM.386 and the W1xx.386 targets) with
# the PE loader, the SDK's VMM library, the stage-2 modules, the FS test build,
# their test drivers and their host tests; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

build/libwinwdm-vmm.a: build/bitmap.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o
	$(CROSS)ar rcs $@ $^

build/vxd_io.o: kernel/vxd_io.c include/protocol.h include/wdm_remove_lock.h kernel/queue.h kernel/resident.h kernel/vmm_event.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_control.o: kernel/control.c include/protocol.h kernel/queue.h kernel/pci_device.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_remove_lock.o: kernel/remove_lock.c include/wdm_remove_lock.h kernel/vmm_event.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_irp.o: kernel/irp.c include/wdm_irp.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_resident.o: kernel/resident.c kernel/resident.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_queue.o build/vxd_csq.o: build/vxd_%.o: kernel/%.c include/wdm_csq.h kernel/queue.h include/protocol.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_worker.o: kernel/vxd_worker.c kernel/queue.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_loader.o: kernel/vxd_loader.c include/protocol.h kernel/resident.h kernel/vxd_host.h kernel/wdmmodhook.h kernel/vxd_modlib.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_hmathc.o: host/hmathc.c | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/vxd_pci_bus.o build/vxd_pci_device.o: build/vxd_%.o: kernel/%.c kernel/pci_device.h include/wdm_remove_lock.h include/protocol.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd.obj: kernel/vxd.asm | build
	$(NASM) -f win32 $< -o $@

$(VMM_IMAGES): $$(TARGET_OBJ) build/vxd.obj build/vxd_io.res.o build/vxd_control.res.o build/vxd_queue.res.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o build/vxd_resident.res.o build/vxd_worker.res.o build/vxd_loader.res.o build/host/hmath.res.o build/vxd_hmathc.res.o build/vxd_pci_device.res.o build/vxd_pci_bus.res.o build/check.o build/bitmap.o build/memory.o $$(VMM2_OBJECTS) kernel/vxd.lnk
	$(JWLINK) @kernel/vxd.lnk name $@ option map=$(basename $@).map file $(TARGET_OBJ)

# The stage-2 host tests (docs/design/0004-vmm-stage-2.md, section 5).
VMM2_TESTS = build/vmm_sched_test build/vmm_reg_test build/vmm_mem_test build/vmm_pci_test build/vmm_dma_test build/vmm_obj_test build/vmm_hio_test build/vmm_irq_test build/vmm_pnp_test build/vmm_pnplife_test build/vmm_wdm_test build/wdmrtl_test build/vmm_seh_test build/vmm_file_test build/vmm_modlib_test build/vmm_sync_test build/vmm_gate_test build/vmm_gate_load_test
CHECK_TESTS += $(VMM2_TESTS)
# The MSVC build's stand-in for the %.res.o rule's objcopy (design record 0028, section 4.6).
CHECK_SELFTESTS += installer/coff_res.py

# Stage 2 of the VMM backend (docs/design/0004-vmm-stage-2.md): the services
# hosted WDM drivers import, each module built for the VxD and tested on the
# build host against a stand-in platform of its own test's.
VMM2_MODULES = sched obj hio mem pci dma reg irq pnp pnpid seh plat wdm file cm95 sync gate
VMM2_OBJECTS = $(patsubst %,build/vxd2_%.res.o,$(VMM2_MODULES)) build/vxd_wdmsvc.res.o build/vxd_wdmnotify.res.o build/vxd_wdmrtl.res.o build/vxd2_platasm.obj
build/vxd_wdmrtl.o: kernel/wdmrtl.c kernel/wdmrtl.h | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_VMM -c $< -o $@
build/vxd_wdmsvc.o build/vxd_wdmnotify.o: build/vxd_%.o: kernel/%.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@
build/vxd2_seh.o build/vxd2_pnp.o build/vxd_loader.o: kernel/vxd_seh.h
build/vxd2_gate.o build/vxd2_pnp.o: include/wk_gate.h
build/vxd2_gate.o: include/protocol.h
build/vxd2_wdm.o build/vxd2_pnp.o build/vxd_loader.o: kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h
build/vxd2_%.o: kernel/vxd_%.c kernel/vxd_host.h kernel/vxd_vmm.h kernel/vxd_pnp.h kernel/vxd_tree.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@
build/vxd2_platasm.obj: kernel/vxd_plat.asm | build
	$(NASM) -f win32 $< -o $@

# The FS readings (docs/design/0007): WINWDM.386 with the VMM entry counters of
# vxd_plat.asm and the lines that report them, built only with WK_FS_COUNT. The
# option is off in every other target; the objects and the image go in
# build/fsdiag, so that a release build never takes them. The stage-2 objects
# are read at the second expansion, so that modules another fragment adds to
# VMM2_MODULES become prerequisites here too. Their objects must also be
# listed in kernel/vxd.lnk to be linked.
fsdiag: build/fsdiag/WINWDM.386
build/fsdiag:
	mkdir -p $@
build/fsdiag/vxd2_plat.o: kernel/vxd_plat.c kernel/vxd_host.h kernel/vxd_vmm.h kernel/vxd_pnp.h | build/fsdiag
	$(CC32) $(VMM_CFLAGS) -DWK_FS_COUNT -c $< -o $@
build/fsdiag/vxd2_platasm.obj: kernel/vxd_plat.asm | build/fsdiag
	$(NASM) -f win32 -dWK_FS_COUNT $< -o $@
build/fsdiag/vxd.lnk: kernel/vxd.lnk | build/fsdiag
	sed -e 's#build/vxd2_plat\.res\.o#build/fsdiag/vxd2_plat.res.o#' -e 's#build/vxd2_platasm\.obj#build/fsdiag/vxd2_platasm.obj#' $< > $@
build/fsdiag/WINWDM.386: build/target600.o build/vxd.obj build/vxd_io.res.o build/vxd_control.res.o build/vxd_queue.res.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o build/vxd_resident.res.o build/vxd_worker.res.o build/vxd_loader.res.o build/host/hmath.res.o build/vxd_hmathc.res.o build/vxd_pci_device.res.o build/vxd_pci_bus.res.o build/check.o build/bitmap.o build/memory.o $$(filter-out build/vxd2_plat.res.o build/vxd2_platasm.obj,$$(VMM2_OBJECTS)) build/fsdiag/vxd2_plat.res.o build/fsdiag/vxd2_platasm.obj build/fsdiag/vxd.lnk
	$(JWLINK) @build/fsdiag/vxd.lnk name $@ option map=$(basename $@).map file build/target600.o
# WK_IOCTL_LOAD, which maps and runs an image a program supplies, is built
# only into this test image (option WK_KIT_LOAD; design record 0029, section
# 8, the maintainers' answer: test builds only); build/WINWDM.386 and the
# W1xx.386 targets answer it as an unknown control. kitload-check reads the
# link maps: no release VMM image holds WkVxdLoad, the test image does.
kitload: build/kitload/WINWDM.386
build/kitload:
	mkdir -p $@
build/kitload/vxd.obj: kernel/vxd.asm | build/kitload
	$(NASM) -f win32 -dWK_KIT_LOAD $< -o $@
build/kitload/vxd_loader.o: kernel/vxd_loader.c include/protocol.h kernel/resident.h kernel/vxd_host.h kernel/wdmmodhook.h kernel/vxd_modlib.h kernel/vxd_seh.h kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h | build/kitload
	$(CC32) $(VMM_CFLAGS) -DWK_KIT_LOAD -c $< -o $@
build/kitload/vxd2_gate.o: kernel/vxd_gate.c kernel/vxd_host.h include/wk_gate.h include/protocol.h | build/kitload
	$(CC32) $(VMM_CFLAGS) -DWK_KIT_LOAD -c $< -o $@
build/kitload/vxd.lnk: kernel/vxd.lnk | build/kitload
	sed -e 's#build/vxd\.obj#build/kitload/vxd.obj#' -e 's#build/vxd_loader\.res\.o#build/kitload/vxd_loader.res.o#' -e 's#build/vxd2_gate\.res\.o#build/kitload/vxd2_gate.res.o#' $< > $@
build/kitload/WINWDM.386: build/target600.o build/kitload/vxd.obj build/vxd_io.res.o build/vxd_control.res.o build/vxd_queue.res.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o build/vxd_resident.res.o build/vxd_worker.res.o build/kitload/vxd_loader.res.o build/host/hmath.res.o build/vxd_hmathc.res.o build/vxd_pci_device.res.o build/vxd_pci_bus.res.o build/check.o build/bitmap.o build/memory.o $$(filter-out build/vxd2_gate.res.o,$$(VMM2_OBJECTS)) build/kitload/vxd2_gate.res.o build/kitload/vxd.lnk
	$(JWLINK) @build/kitload/vxd.lnk name $@ option map=$(basename $@).map file build/target600.o
kitload-check: $(VMM_IMAGES) build/kitload/WINWDM.386
	for m in $(VMM_IMAGES:.386=.map); do if grep -qw _WkVxdLoad $$m; then echo "$$m holds WkVxdLoad"; exit 1; fi; done
	grep -qw _WkVxdLoad build/kitload/WINWDM.map
	@echo "kitload-check: no release VMM image holds WkVxdLoad; build/kitload/WINWDM.386 does"
VMM2_HOST_CC = $(CC) -DWK_HOST_TEST -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2
build/vmm_sched_test: qa/vmm_sched_test.c kernel/vxd_sched.c host/hmathc.c kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter %.c,$^) -o $@
build/vmm_obj_test: qa/vmm_obj_test.c kernel/vxd_obj.c kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter %.c,$^) -o $@
build/vmm_reg_test: qa/vmm_reg_test.c kernel/vxd_reg.c kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@
build/vmm_mem_test: qa/vmm_mem_test.c kernel/vxd_mem.c kernel/vxd_host.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_pci_test: qa/vmm_pci_test.c kernel/vxd_pci.c kernel/vxd_host.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_dma_test: qa/vmm_dma_test.c kernel/vxd_dma.c kernel/vxd_mem.c kernel/vxd_host.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_hio_test: qa/vmm_hio_test.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
build/vmm_irq_test: qa/vmm_irq_test.c kernel/vxd_irq.c kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_irq_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_irq_host $(filter %.c,$^) -o $@
build/vmm_pnplife_test: qa/vmm_pnplife_test.c kernel/vxd_pnp.c kernel/vxd_cm95.c kernel/vxd_seh.c kernel/wdmnotify.c kernel/vxd_pnpid.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnplife_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnplife_host $(filter %.c,$^) -o $@
# The gateway for Win32 programs (docs/design/0029-vmm-win32-gateway.md,
# section 5): its release build and its WK_KIT_LOAD build.
VMM_GATE_SOURCES = qa/vmm_gate_test.c kernel/vxd_gate.c kernel/vxd_file.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c
build/vmm_gate_test: $(VMM_GATE_SOURCES) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
build/vmm_gate_load_test: $(VMM_GATE_SOURCES) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_KIT_LOAD -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
# Files for hosted drivers (docs/design/0008-vmm-file-services.md, section 5).
build/vmm_file_test: qa/vmm_file_test.c kernel/vxd_file.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_file_host $(filter %.c,$^) -o $@
# Names beyond WDM 1.0 in task 3.2's groups (docs/design/0025-vmm-stage-2-names.md, section 6).
build/vmm_sync_test: $(WK_CC_HEADERS)
build/vmm_sync_test: qa/vmm_sync_test.c kernel/vxd_sync.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h qa/vmm_sync_host/ntddk.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sync_host $(filter %.c,$^) -o $@
build/vmm_wdm_test: qa/vmm_wdm_test.c kernel/vxd_wdm.c kernel/wdmsvc.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/wdmsvc.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host $(filter %.c,$^) -o $@
build/wdmrtl_test: qa/wdmrtl_test.c kernel/wdmrtl.c host/hmathc.c kernel/wdmrtl.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
build/vmm_pnp_test: qa/vmm_pnp_test.c kernel/vxd_pnpid.c kernel/vxd_pnp.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@

build/vmm_seh_test: qa/vmm_seh_test.c kernel/vxd_seh.c kernel/vxd_seh.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
# Libraries for the loader (docs/design/0020-vmm-module-lookup.md, section 5).
build/vmm_modlib_test: qa/vmm_modlib_test.c kernel/vxd_modlib.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@

# PE loader of the VMM backend: a test driver image and its Win32 client
# (the client, LOADTEST.EXE, is built in mk/gui.mk).
build/WKLOADT.SYS: qa/vmm_load_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl
# The test driver of the gateway's guest readings (design record 0029,
# section 5), hosted by stage 2 on a root devnode; GATETEST.EXE is built in
# mk/gui.mk.
build/WKGATE.SYS: qa/gate_drv.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl
# A driver with a frame of its own at FS:[0] (design record 0007).
build/WKSEHT.SYS: qa/seh_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl -lhal
# A library and two drivers that import it (design record 0020, section 5);
# WKLIBX.SYS, the second one's other library, is never built.
build/WKLIBT.SYS build/libwklibt.a &: qa/vmm_lib_drv.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_LIB_LIBRARY $(NT_DRIVER_LDFLAGS) -Wl,--kill-at -shared -Wl,--out-implib,build/libwklibt.a -s -o build/WKLIBT.SYS $< -lntoskrnl
build/libwklibx.a: qa/vmm_lib_absent.def | build
	$(CROSS)dlltool -k -d $< -l $@
build/WKLIBU.SYS: qa/vmm_lib_drv.c build/libwklibt.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_LIB_USER=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwklibt.a -lntoskrnl
build/WKLIBV.SYS: qa/vmm_lib_drv.c build/libwklibt.a build/libwklibx.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_LIB_USER=2 $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwklibt.a build/libwklibx.a -lntoskrnl
