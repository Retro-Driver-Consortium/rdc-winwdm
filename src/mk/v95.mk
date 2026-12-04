# The VMM backend: its kernel images (WINWDM.386 and the W1xx.386 targets) with
# the PE loader, the SDK's VMM library, the FS test build, the test image of the
# gateway's load route and the test drivers, all built by
# installer/build_msvc.py (groups vmm and tests; design record 0028), and the
# host tests of the stage-2 modules; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

# The SDK's VMM library (winwdm-vmm.lib, record 0028, question 177); the FS
# readings' image (design record 0007: WINWDM.386 with the VMM entry counters
# of vxd_plat.asm and the lines that report them, built only with
# WK_FS_COUNT); the test image of WK_IOCTL_LOAD, which maps and runs an image
# a program supplies (option WK_KIT_LOAD; design record 0029, section 8, the
# maintainers' answer: test builds only), which build/WINWDM.386 and the
# W1xx.386 targets answer as an unknown control; and the test drivers: the PE
# loader's (its Win32 client LOADTEST.EXE in mk/gui.mk), the gateway's (hosted
# by stage 2 on a root devnode; GATETEST.EXE in mk/gui.mk), a driver with a
# frame of its own at FS:[0] (design record 0007), and a library and two
# drivers that import it (design record 0020, section 5). The probe image of
# design record 0039, step 0: WINWDM.386 with qa/pldrprobe.c, which asks
# VXDLDR's PE loader at Device_Init and Init_Complete how it looks names up
# and registers export tables (option WK_PELDR_PROBE; test builds only),
# and the two test images it loads, WKPRBSYS.SYS and WKPRBIMP.SYS
# (qa/pldrprobe_img.c, the tests group).
MSVC_IMAGES += build/winwdm-vmm.lib build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/WKPRBSYS.SYS build/WKPRBIMP.SYS     build/WKLOADT.SYS build/WKRRA.SYS build/WKRRB.SYS build/WKRRC.SYS build/WKRRD.SYS build/WKGATE.SYS build/WKSTRML.SYS build/WKAVST.SYS build/WKEDUPNP.SYS build/WKSEHT.SYS build/WKSEHC.SYS build/WKSEHF.SYS build/WKSEHS.SYS build/WKLIBT.SYS build/WKLIBU.SYS build/WKLIBV.SYS
# The APM and shutdown reading of design record 0038.
MSVC_IMAGES += build/cmtrace/WINWDM.386 build/WKCMPOW.SYS build/WWXPLOCK.SYS build/WWXPPCI.SYS build/WWXPBUS.SYS build/WWXPRES.SYS build/WWXPDET.SYS build/WWXPCACH.SYS
fsdiag: build/fsdiag/WINWDM.386
kitload: build/kitload/WINWDM.386
pldrprobe: build/pldrprobe/WINWDM.386
# kitload-check reads the link maps build_msvc.py writes beside the images: no
# release VMM image holds WkVxdLoad, the test image does (build_msvc.py reads
# them the same way after its link).
kitload-check: $(VMM_IMAGES) build/kitload/WINWDM.386
	for m in $(VMM_IMAGES:.386=.map); do if grep -qw _WkVxdLoad $$m; then echo "$$m holds WkVxdLoad"; exit 1; fi; done
	grep -qw _WkVxdLoad build/kitload/WINWDM.map
	@echo "kitload-check: no release VMM image holds WkVxdLoad; build/kitload/WINWDM.386 does"
# pldrprobe-check: the same for the probe of design record 0039, step 0.
pldrprobe-check: $(VMM_IMAGES) build/pldrprobe/WINWDM.386
	for m in $(VMM_IMAGES:.386=.map); do grep -qw _WkPeldrProbe "$$m"; status=$$?; case $$status in 1) ;; 0) echo "$$m holds WkPeldrProbe"; exit 1 ;; *) echo "$$m could not be checked (grep status $$status)"; exit 1 ;; esac; done
	grep -qw _WkPeldrProbe build/pldrprobe/WINWDM.map
	@echo "pldrprobe-check: no release VMM image holds WkPeldrProbe; build/pldrprobe/WINWDM.386 does"

# The stage-2 host tests (docs/design/0004-vmm-stage-2.md, section 5).
VMM2_TESTS = build/vmm_sched_test build/vmm_reg_test build/vmm_mem_test build/vmm_pci_test build/vmm_dma_test build/vmm_obj_test build/vmm_hio_test build/vmm_res_test build/vmm_irq_test build/vmm_pnp_test build/vmm_pnplife_test build/vmm_wdm_test build/wdmrtl_test build/vmm_seh_test build/vmm_file_test build/vmm_modlib_test build/vmm_sync_test build/vmm_gate_test build/vmm_gate_load_test build/edu_pnp_test
CHECK_TESTS += $(VMM2_TESTS) build/vmm_halt_test
# The script that lays out the resident sections of the MSVC build's VMM objects (design record 0028, section 4.6).
CHECK_SELFTESTS += installer/coff_res.py qa/pldrprobe_check_test.py qa/vmm_res_alter.py

VMM2_HOST_CC = $(CC) -DWK_HOST_TEST -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2
# The worker's event, cancel and lock glue (kernel/vxd_worker.c), over the
# platform services the stage-2 host tests stand in for and this test's own.
CHECK_TESTS += build/vxd_worker_test
build/vxd_worker_test: qa/vxd_worker_test.c kernel/vxd_worker.c kernel/queue.h kernel/wkcc.h qa/units_host/ntddk.h | build
	$(VMM2_HOST_CC) -D_NTDDK_ -include qa/units_host/ntddk.h -Iqa/units_host $(filter %.c,$^) -o $@
# Build the platform halt body over fake port, clock and halt primitives.
build/vmm_halt_test.inc: kernel/vxd_plat.c | build
	sed -n '/^BOOLEAN WkPlatHalt(/,/^}/p' $< > $@
build/vmm_halt_test: qa/vmm_halt_test.c build/vmm_halt_test.inc kernel/vxd_host.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host -Ibuild $< -o $@
build/vmm_sched_test: qa/vmm_sched_test.c qa/wwxpdpc.c kernel/vxd_sched.c host/hmathc.c kernel/vxd_host.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter-out qa/wwxpdpc.c,$(filter %.c,$^)) -o $@
build/vmm_obj_test: qa/vmm_obj_test.c kernel/vxd_obj.c kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter %.c,$^) -o $@
build/vmm_reg_test: kernel/vxd_plat31.h kernel/wdmregabi.h kernel/wdmregcb.h kernel/wdmregwrap.h kernel/wdmregrtl.h kernel/wdmregroot.h kernel/wdmregstr.h qa/vmm_reg_test.c kernel/vxd_reg.c kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@
build/vmm_mem_test: qa/vmm_mem_test.c kernel/vxd_mem.c kernel/wdxpzone.h kernel/vxd_host.h kernel/wdmpages.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_pci_test: qa/vmm_pci_test.c kernel/vxd_pci.c kernel/vxd_host.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_dma_test: qa/vmm_dma_test.c kernel/vxd_dma.c kernel/vxd_mem.c kernel/wdxpzone.h kernel/vxd_host.h kernel/wdmpages.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_hio_test: qa/vmm_hio_test.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
build/vmm_res_test: qa/vmm_res_test.c kernel/vxd_res.c kernel/vxd_pnpid.c kernel/vxd_res.h kernel/vxd_host.h kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@
build/vmm_irq_test: qa/vmm_irq_test.c kernel/vxd_irq.c kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_irq_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_irq_host $(filter %.c,$^) -o $@
build/vmm_pnplife_test: qa/vmm_pnplife_test.c kernel/vxd_pnp.c kernel/vxd_cm95.c kernel/vxd_seh.c kernel/wdmnotify.c kernel/vxd_pnpid.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_host.h kernel/vxd_vmm.h include/wk_gate.h include/wkdevcap.h qa/vmm_pnplife_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnplife_host $(filter %.c,$^) -o $@
# The Plug and Play test driver for the edu device (docs/design/0009-vmm-windows-3x.md, section 5.4): its logic over a model of the device.
build/edu_pnp_test: qa/edu_pnp_test.c qa/edu_pnp_core.c qa/edu_pnp_core.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@
# The gateway for Win32 programs (docs/design/0029-vmm-win32-gateway.md,
# section 5): its release build and its WK_KIT_LOAD build.
VMM_GATE_SOURCES = qa/vmm_gate_test.c kernel/vxd_gate.c kernel/vxd_file.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c
VMM_GATE_HEADERS = kernel/wdxpreinit.h kernel/vxd_gate_video.inc qa/vmm_gate_video_test.inc qa/vmm_gate_host/ks.h qa/vmm_gate_host/ksmedia.h
VMM2_TESTS += build/vmm_gate_video_test
build/vmm_gate_video_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) qa/stream_pin_property.h qa/stream_pattern.h kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_KIT_LOAD -DWK_GATE_VIDEO_TEST -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
build/vmm_gate_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
build/vmm_gate_load_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_KIT_LOAD -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
# Files for hosted drivers (docs/design/0008-vmm-file-services.md, section 5).
CHECK_SELFTESTS += qa/vmm_file_alter.py
build/vmm_file_test: qa/vmm_file_test.c kernel/vxd_file.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_file_host $(filter %.c,$^) -o $@
# Names beyond WDM 1.0 in task 3.2's groups (docs/design/0025-vmm-stage-2-names.md, section 6).
build/vmm_sync_test: $(WK_CC_HEADERS)
build/vmm_sync_test: qa/vmm_sync_test.c kernel/vxd_sync.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h qa/vmm_sync_host/ntddk.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sync_host $(filter %.c,$^) -o $@
build/vmm_wdm_test: kernel/devqueue.c
build/vmm_wdm_test: qa/vmm_wdm_test.c kernel/vxd_wdm.c kernel/wdmsvc.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/wdmsvc.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host $(filter-out kernel/devqueue.c,$(filter %.c,$^)) -o $@
build/wdmrtl_test: qa/wdmrtl_test.c kernel/wdmrtl.c kernel/wdmsd.c host/hmathc.c kernel/wdmrtl.h kernel/wdmsd.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
# The shared processor-feature core (record 0042, section 3.4).
CHECK_TESTS += build/wdmcpu_test
build/wdmcpu_test: qa/wdmcpu_test.c kernel/wdmcpu.c kernel/wdmcpu.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
CHECK_TESTS += build/vmm_approx_test
build/vmm_approx_test: qa/vmm_approx_test.c kernel/vxd_lookup.c kernel/vxd_approx.c kernel/wdmcpu.c kernel/wdmcpu.h kernel/vxd_host.h kernel/wkcc.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -pthread -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
build/vmm_pnp_test: qa/vmm_pnp_test.c kernel/vxd_pnpid.c kernel/vxd_pnp.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@

build/vmm_seh_test: qa/vmm_seh_test.c kernel/vxd_seh.c kernel/vxd_seh.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
# Libraries for the loader (docs/design/0020-vmm-module-lookup.md, section 5).
build/vmm_modlib_test: qa/vmm_modlib_test.c kernel/vxd_libinit.h kernel/vxd_modlib.h kernel/vxd_plat31.h kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $< -o $@
CHECK_TESTS += build/vmm_usbd_test
build/vmm_usbd_test: qa/vmm_usbd_test.c kernel/usbd_legacy.c kernel/vxd_lookup.c kernel/vxd_loader.c kernel/vxd_libinit.h kernel/vxd_host.h kernel/vxd_modlib.h kernel/wkpe.h kernel/wkddk.h qa/vmm_reg_host/ntddk.h qa/usbd_host/usb.h qa/usbd_host/usbdlib.h | build
	$(VMM2_HOST_CC) -DWK_VMM -Iqa/vmm_reg_host -Iqa/usbd_host $(filter-out kernel/vxd_loader.c,$(filter %.c,$^)) -o $@

build/vmm_file_test build/vmm_gate_test build/vmm_gate_load_test build/vmm_gate_video_test: kernel/wdmfile.h
# One shutdown deadline and identified runtime fields (record 0040, steps 8, 10).
CHECK_TESTS += build/wdm_shutdown_test
CHECK_SELFTESTS += qa/vmm_entry_test.py
build/wdm_shutdown_test: qa/wdm_shutdown_test.c kernel/wdmshutdown.h host/hruntime.h kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $< -o $@
# Rebuild users of the scheduler when its shared policy changes.
$(VMM2_TESTS): kernel/wdmshutdown.h

CHECK_TESTS += build/cmss_test
CHECK_SELFTESTS += qa/cmss_log.py qa/cmss_abi_test.py
build/cmss_test: qa/cmss_test.c qa/cmss_vxd.c qa/cmss.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< -o $@
