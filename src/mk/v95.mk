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
MSVC_IMAGES += build/winwdm-vmm.lib build/fsdiag/WINWDM.386 build/kitload/WINWDM.386 build/pldrprobe/WINWDM.386 build/WKPRBSYS.SYS build/WKPRBIMP.SYS     build/WKLOADT.SYS build/WKRRA.SYS build/WKRRB.SYS build/WKRRC.SYS build/WKRRD.SYS build/WKGATE.SYS build/WKSTRML.SYS build/WKAVST.SYS build/WKEDUPNP.SYS build/WKSTOPF.SYS build/WKDIO.SYS build/WKWMIT.SYS build/WKSEHT.SYS build/WKSEHC.SYS build/WKSEHF.SYS build/WKSEHS.SYS build/WKLIBT.SYS build/WKLIBU.SYS build/WKLIBV.SYS
# The APM and shutdown reading of design record 0038.
MSVC_IMAGES += build/cmtrace/WINWDM.386 build/WKCMPOW.SYS build/WKWWXIO.SYS build/WWXPLOCK.SYS build/WWXPPCI.SYS build/WWXPBUS.SYS build/WWXPRES.SYS build/WWXPDET.SYS build/WWXPCACH.SYS
# Record 0184's QA image and guest drivers.
MSVC_IMAGES += build/fpu3x/WINWDM.386 build/WKFP95.SYS build/WKTR95.SYS build/WKFPLOW.SYS build/WKFPTS.SYS
fpu3x: build/fpu3x/WINWDM.386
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
VMM2_TESTS = build/wmilib_test build/wmilib_vmm_test build/vmm_sched_test build/vmm_reg_test build/vmm_mem_test build/vmm_pci_test build/vmm_dma_test build/vmm_obj_test build/vmm_hio_test build/vmm_res_test build/vmm_irq_test build/vmm_pnp_test build/vmm_pnplife_test build/vmm_wdm_test build/wdmrtl_test build/vmm_seh_test build/vmm_file_test build/vmm_modlib_test build/vmm_sync_test build/vmm_gate_test build/vmm_gate_load_test build/edu_pnp_test
CHECK_TESTS += $(VMM2_TESTS) build/vmm_halt_test build/wdxppool_test build/wdxpsecurity_test
build/wdxpsecurity_test: qa/wdxpsecurity_test.c qa/vmm_obj_test.c kernel/vxd_obj.c kernel/wdxpsecurity.h kernel/wdmsd.c kernel/wdmsd.h kernel/wdmrtl.c kernel/wkcharint.h kernel/wdmrtl.h host/hmathc.c kernel/vxd_host.h qa/vmm_sched_host/ntddk.h kernel/vxd_sched.c kernel/vxd_xptimers.h kernel/vxd_timerapc.h kernel/vxd_identity.h kernel/wkcc.h kernel/vxd_plat31.h | build
	$(VMM2_HOST_CC) -DWK_XP_SECURITY_TEST -DWK_XP_PRIVATE_TIMERS -Iqa/vmm_sched_host $(filter-out qa/vmm_obj_test.c,$(filter %.c,$^)) -o $@
# The script that lays out the resident sections of the MSVC build's VMM objects (design record 0028, section 4.6).
CHECK_SELFTESTS += installer/coff_res.py qa/pldrprobe_check_test.py qa/vmm_res_alter.py qa/vmm_95ke_test.py qa/vmm_paging95_alter.py

VMM2_HOST_CC = $(CC) -DWK_HOST_TEST -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2

build/vmm_sched_test build/vmm_hio_test build/vmm_pnplife_test build/vmm_gate_test \
build/vmm_gate_load_test build/vmm_gate_video_test build/vmm_file_test build/vmm_sync_test \
build/vmm_wdm_test build/wdxptimers_test: qa/vmm_sched_model.c kernel/vxd_plat31.h kernel/wkseh.h kernel/wkseh_disp.h
# The worker's event, cancel and lock glue (kernel/vxd_worker.c), over the
# platform services the stage-2 host tests stand in for and this test's own.
CHECK_TESTS += build/vxd_worker_test
CHECK_TESTS += build/wdxpbus_test
CHECK_TESTS += build/vxd_resassign_test
build/vxd_resassign_test: qa/vxd_resassign_test.c kernel/vxd_resassign.c kernel/vxd_pnpid.c kernel/vxd_tree.h kernel/wdxpbusquery.h kernel/wdxpcmbus.h qa/wdxpbusquery_model.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $< kernel/vxd_pnpid.c -o $@

build/wdxpbus_test: qa/wdxpbus_test.c kernel/wdxpbus.h kernel/wdxpeisabus.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $< -o $@

build/vxd_worker_test: qa/vxd_worker_test.c kernel/vxd_worker.c kernel/queue.h kernel/wkcc.h qa/units_host/ntddk.h | build
	$(VMM2_HOST_CC) -D_NTDDK_ -include qa/units_host/ntddk.h -Iqa/units_host $(filter %.c,$^) -o $@
# Build the platform halt body over fake port, clock and halt primitives.
build/vmm_sched_test build/vmm_hio_test build/vmm_pnplife_test build/vmm_file_test build/vmm_sync_test \
build/vmm_wdm_test build/vmm_gate_test build/vmm_gate_load_test build/vmm_gate_video_test: kernel/vxd_identity.h

build/vmm_halt_test.inc: kernel/vxd_plat.c | build
	sed -n '/^BOOLEAN WkPlatHalt(/,/^}/p' $< > $@
build/vmm_platform_dma_test.inc: kernel/vxd_plat.c | build
	sed -n '/^static BOOLEAN freeDmaChannel(/,/^VOID WkPlatDmaProgram(/ { /^VOID WkPlatDmaProgram(/!p; }' $< > $@
build/vmm_halt_test: qa/vmm_halt_test.c build/vmm_halt_test.inc build/vmm_platform_dma_test.inc kernel/vxd_host.h kernel/vxd_plat31.h kernel/vxd_vmm.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host -Ibuild $< -o $@
CHECK_SELFTESTS += qa/wdxp_b3_alter.py
CHECK_TESTS += build/wdxptimers_test build/wdxpaccess_test
build/wdxpaccess_test: qa/wdxpaccess_test.c kernel/wdxpaccess.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
build/vmm_sched_test build/wdxptimers_test build/vmm_hio_test build/vmm_pnplife_test \
build/vmm_gate_test build/vmm_gate_load_test build/vmm_gate_video_test build/vmm_file_test \
build/vmm_sync_test build/vmm_wdm_test: kernel/vxd_identity.h
build/wdxptimers_test: qa/wdxptimers_test.c qa/vmm_sched_test.c qa/wwxpsch.c kernel/vxd_xptimers.h kernel/vxd_timerapc.h kernel/vxd_sched.c host/hmathc.c kernel/vxd_host.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_XP_PRIVATE_TIMERS -Iqa/vmm_sched_host $(filter-out qa/vmm_sched_test.c qa/wwxpsch.c,$(filter %.c,$^)) -o $@

build/vmm_sched_test: qa/vmm_sched_test.c qa/wwxpdpc.c qa/wwxpsch.c kernel/vxd_sched.c host/hmathc.c kernel/vxd_host.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter-out qa/wwxpdpc.c qa/wwxpsch.c,$(filter %.c,$^)) -o $@
build/vmm_obj_test: qa/vmm_obj_test.c kernel/vxd_obj.c kernel/wdmfmt.h kernel/wdmdpfilter.h host/hmathc.c kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $(filter %.c,$^) -o $@
build/vmm_reg_test: kernel/wdmdpfilter.h kernel/wdmfmt.h kernel/vxd_plat31.h kernel/wdmregabi.h kernel/wdmregcb.h kernel/wdmregwrap.h kernel/wdmregrtl.h kernel/wdmregroot.h kernel/wdmregstr.h qa/qrv_8260.h qa/vmm_reg_test.c kernel/vxd_reg.c kernel/vxd_obj.c kernel/vxd_ansi.c kernel/xp1252.h kernel/vxd_version.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdmrtl.c kernel/wkcharint.h kernel/wdmrtl.h kernel/xpuppercase.h host/hmathc.c kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@
CHECK_TESTS += build/vmm_section_test
CHECK_SELFTESTS += qa/vmm_section_alter.py qa/vmm_dma_memory_alter.py
build/vmm_section_test: qa/vmm_section_test.c kernel/vxd_section.c kernel/vxd_imagesection.c kernel/vxd_imagesection.h kernel/wkpe.h kernel/vxd_plat31.h kernel/vxd_host.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_PE_HOST_TEST -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_mem_test build/vmm_dma_test: kernel/vxd_plat31.h

build/vmm_mem_test: qa/vmm_mem_test.c kernel/vxd_mem.c kernel/wdxpzone.h kernel/vxd_host.h kernel/wdmpages.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_pci_test: qa/vmm_pci_test.c kernel/vxd_pci.c kernel/vxd_pci1.h kernel/vxd_cmos.h kernel/vxd_host.h kernel/vxd_plat31.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_dma_test: qa/vmm_dma_test.c kernel/vxd_dma.c kernel/vxd_vdmad.c kernel/vxd_crashdma.c kernel/vxd_mem.c kernel/vxd_vdmad.h kernel/vxd_crashdma.h kernel/wdxpzone.h kernel/vxd_host.h kernel/wdmpages.h qa/vmm_mem_host/model.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
build/vmm_mem_test build/vmm_dma_test: kernel/wdxpcache.c kernel/wdxppool.c kernel/vxd_xpvideo.h kernel/wdxpmemory.h kernel/vxd_plat31.h kernel/wkcc.h
build/wdxppool_test: qa/wdxppool_test.c kernel/wdxppool.c kernel/vxd_plat31.h kernel/vxd_host.h kernel/wkcc.h qa/vmm_mem_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_mem_host $(filter %.c,$^) -o $@
# WMILIB.SYS's routines (design record 0213).
CHECK_SELFTESTS += qa/wmilib_alter.py
build/wmilib_test: qa/wmilib_test.c kernel/wdmwmilib.c kernel/wdmwmilib.h qa/wmilib_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/wmilib_host -fno-strict-aliasing $(filter %.c,$^) -o $@
build/wmilib_vmm_test: qa/wmilib_test.c kernel/wdmwmilib.c kernel/wdmwmilib.h qa/wmilib_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_VMM -DFASTCALL= -Iqa/wmilib_host -fno-strict-aliasing $(filter %.c,$^) -o $@
build/vmm_hio_test: qa/vmm_hio_test.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c kernel/wdmfmt.h kernel/wdmdpfilter.h host/hmathc.c kernel/vxd_host.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
build/vmm_res_test: qa/vmm_res_test.c kernel/vxd_res.c kernel/vxd_pnpid.c kernel/vxd_res.h kernel/vxd_host.h kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@
build/vmm_irq_test: qa/vmm_irq_test.c kernel/vxd_irq.c kernel/vxd_host.h kernel/vxd_vmm.h kernel/wdxppic.h qa/vmm_irq_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_irq_host $(filter %.c,$^) -o $@
build/vmm_pnplife_test: qa/vmm_pnplife_test.c kernel/wkalias.h kernel/vxd_pnp.c kernel/vxd_cm95.c kernel/vxd_seh.c kernel/wdmnotify.c kernel/vxd_pnpid.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/wdxppic.h kernel/vxd_sched.c kernel/vxd_obj.c kernel/wdmfmt.h kernel/wdmdpfilter.h host/hmathc.c kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_host.h kernel/vxd_vmm.h include/wk_gate.h include/wk_audio.h include/wkdevcap.h qa/vmm_pnplife_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnplife_host $(filter %.c,$^) -o $@
# The Plug and Play test driver for the edu device (docs/design/0009-vmm-windows-3x.md, section 5.4): its logic over a model of the device.
build/edu_pnp_test: qa/edu_pnp_test.c qa/edu_pnp_core.c qa/edu_pnp_core.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@
# The gateway for Win32 programs (docs/design/0029-vmm-win32-gateway.md,
# section 5): its release build and its WK_KIT_LOAD build.
build/vmm_gate_test build/vmm_gate_load_test build/vmm_gate_video_test: include/wk_diag_snapshot.h include/wk_evlog.h

VMM_GATE_SOURCES = qa/vmm_gate_test.c kernel/vxd_gate.c kernel/vxd_file.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c
VMM_GATE_HEADERS = kernel/wdmfmt.h kernel/wdmdpfilter.h kernel/wdxpreinit.h kernel/vxd_gate_video.inc qa/vmm_gate_video_test.inc qa/vmm_gate_host/ks.h qa/vmm_gate_host/ksmedia.h
VMM2_TESTS += build/vmm_gate_video_test
build/vmm_gate_video_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) qa/stream_pin_property.h qa/stream_pattern.h kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_GATE_VIDEO_TEST -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
build/vmm_gate_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
build/vmm_gate_load_test: $(VMM_GATE_SOURCES) $(VMM_GATE_HEADERS) kernel/vxd_host.h include/wk_gate.h include/protocol.h qa/vmm_gate_host/ntddk.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_KIT_LOAD -Iqa/vmm_gate_host $(filter %.c,$^) -o $@
# Files for hosted drivers (docs/design/0008-vmm-file-services.md, section 5).
CHECK_SELFTESTS += qa/vmm_file_alter.py
# Compile the shutdown body over the existing file worker and IFSMgr model.
build/vmm_log_exit.inc: kernel/vxd_plat.c | build
	sed -n '/^void WK_CDECL WkStage2Exit(void)/,/^}/p' $< > $@
build/vmm_file_test: build/vmm_log_exit.inc kernel/vxd_plat31.h kernel/vxd_tree31.h kernel/wklog.c kernel/wklogfile.c kernel/wkhang.c kernel/wklog.h kernel/wklogfile.h kernel/wkhang.h include/wk_log.h include/wk_hang.h
build/vmm_file_test: qa/vmm_file_test.c kernel/vxd_file.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c kernel/wdmfmt.h kernel/wdmdpfilter.h host/hmathc.c kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_file_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_VMM_LOG_HOST_TEST -DWK_QA_LOG_PORT -Iqa/vmm_file_host -Ibuild $(filter %.c,$^) -o $@
# Names beyond WDM 1.0 in task 3.2's groups (docs/design/0025-vmm-stage-2-names.md, section 6).
build/vmm_sync_test: $(WK_CC_HEADERS)
build/vmm_sync_test: qa/vmm_sync_test.c kernel/vxd_sync.c kernel/vxd_sched.c kernel/vxd_obj.c kernel/wdmfmt.h kernel/wdmdpfilter.h host/hmathc.c kernel/vxd_host.h qa/vmm_sync_host/ntddk.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sync_host $(filter %.c,$^) -o $@
build/vmm_wdm_test: kernel/devqueue.c kernel/controller.c kernel/halbeep.c qa/controller_test.h qa/halbeep_test.h
build/vmm_wdm_test: qa/vmm_wdm_test.c kernel/vxd_wdm.c kernel/wdremovedbg.c kernel/wdremovedbg.h kernel/wdmsvc.c kernel/wdmpower.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/wdmfmt.h kernel/wdmdpfilter.h kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/wdmsvc.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_VMM_REMOVE_TEST -DWK_PO_IDLE -Iqa/vmm_wdm_host $(filter-out kernel/devqueue.c kernel/controller.c kernel/halbeep.c,$(filter %.c,$^)) -o $@
CHECK_TESTS += build/wdmrtl_vmm_test
CHECK_SELFTESTS += qa/wdsdguard_alter.py
build/wdmrtl_test build/wdmrtl_vmm_test: qa/wdmrtl_test.c kernel/wdmrtl.c kernel/wkcharint.h kernel/wdmfmt.h kernel/wdxpupcase.h kernel/wdxpupcase.inc kernel/wdxpnls.h kernel/wdmsd.c host/hmathc.c kernel/wdmrtl.h kernel/wdmsd.h kernel/xpuppercase.h | build
build/wdmrtl_test:
	$(VMM2_HOST_CC) -DWK_SD_READ_TEST $(filter %.c,$^) -o $@
build/wdmrtl_vmm_test:
	$(VMM2_HOST_CC) -DWK_VMM -DWK_SD_GUARD_TEST -DWK_SD_READ_TEST $(filter %.c,$^) -o $@
# The shared processor-feature core (record 0042, section 3.4).
CHECK_TESTS += build/wdmcpu_test
build/wdmcpu_test: qa/wdmcpu_test.c kernel/wdmcpu.c kernel/wdmcpu.h | build
	$(VMM2_HOST_CC) -DWK_CPU_STATE_TEST $(filter %.c,$^) -o $@
# The 6.00 service object is linked into the VMM images by group_vmm.
CHECK_TESTS += build/wdm600_test
WDM600_TEST_INPUTS = qa/wdm600_test.c kernel/wdm600.c kernel/wdmbugreason.h kernel/wdm600p2.h kernel/wdm600more.h qa/wdm600_host/resource.h kernel/wdmscanf.h kernel/wdm7rt.h kernel/wdmcrts.h kernel/wdmpcw.h kernel/wdmfmt.h kernel/wkw120downcase.h kernel/wdm600.h kernel/wdm600irq.h kernel/wdmrtl.h kernel/wdmsvc.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/vxd_lookup.c kernel/vxd_approx.c kernel/wdmcpu.c kernel/csq.c include/wdm_csq.h qa/wdm600_host/ntddk.h qa/vmm_hio_host/ntddk.h kernel/vxd_plat31.h
build/wdm600_test: $(WDM600_TEST_INPUTS) | build
	$(VMM2_HOST_CC) -D_NTDDK_ -include qa/wdm600_host/ntddk.h -Iqa/wdm600_host -pthread $(filter %.c,$^) -o $@
# Portable KMDF additions and backend contracts (record 0084).
CHECK_TESTS += build/wdmkmdf_test
build/wdmkmdf_ansi_under_test.h: kernel/vxd_wdm.c | build
	sed -n '/^WCHAR NTAPI WkKmdfAnsiCharToUnicodeChar(/,/^}/p' $< > $@
build/wdmkmdf_test: build/wdmkmdf_ansi_under_test.h
build/wdmkmdf_test: qa/wdmkmdf_test.c kernel/wdmkmdf.c kernel/wdmkmdf.h kernel/wdmsd.c kernel/wdmsd.h kernel/wdmrtl.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdxpntversion.h kernel/wkcc.h qa/wdm600_host/ntddk.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -D_NTDDK_ -include qa/wdm600_host/ntddk.h -Iqa/wdm600_host -Ibuild $(filter %.c,$^) -o $@
# The same source compiled once more with the system's PROCESSOR_CACHE_TYPE
# declared as the WDK 7.1 and 8.1 headers declare it (qa/wdm600_host/kitcache.h),
# so that a name the kits own fails here and not only on the build host.
build/wdm600_test: build/wdm600_kitcache.o kernel/wdm600compat.h kernel/wdm600memory.h
build/wdm600_kitcache.o: kernel/wdm600.c kernel/wdmbugreason.h kernel/wdm600p2.h kernel/wdm600more.h qa/wdm600_host/resource.h kernel/wdm600compat.h kernel/wdm600memory.h kernel/wdmscanf.h kernel/wdm7rt.h kernel/wdmcrts.h kernel/wdmpcw.h kernel/wdmfmt.h kernel/wdm600.h qa/wdm600_host/ntddk.h qa/wdm600_host/kitcache.h | build
	$(VMM2_HOST_CC) -D_NTDDK_ -include qa/wdm600_host/ntddk.h -include qa/wdm600_host/kitcache.h -Iqa/wdm600_host -c $< -o $@
MSVC_IMAGES += build/WKGIDLE.SYS build/WKGTYPE.SYS build/WKGRAISE.SYS build/WKGRIRQL.SYS build/WKGRDPC.SYS build/WKGPROF.SYS build/WKGPCTL.SYS build/WKGVIEW.SYS
CHECK_SELFTESTS += qa/vmm_mutant_alter.py qa/vmm_spin_alter.py qa/vmm_power_alter.py qa/vmm_view_alter.py qa/vmm_profile_alter.py qa/vmm_native_alter.py
$(VMM2_TESTS): kernel/wdm600.h kernel/wdmsvc.h
build/vmm_irq_test: kernel/wdm600irq.h
build/vmm_pnplife_test: kernel/wdm600.h host/h600pure.h kernel/wdmnotify.h include/wkaudpol.h kernel/wdmcpu.h
CHECK_TESTS += build/vmm_range_test
build/vmm_range_test: qa/vmm_range_test.c kernel/vxd_range.c kernel/vxd_host.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
CHECK_TESTS += build/vmm_fpu_test build/vmm_timeres_test build/wkfpuse_test
CHECK_SELFTESTS += qa/vxd_fpgate_test.py qa/vmm_fpu_alter.py
# Floating-point pairs and the timer hold of record 0184.
build/vmm_fpu_test: qa/vmm_fpu_test.c kernel/vxd_fpu.c kernel/vxd_fpu.h kernel/vxd_host.h kernel/wdmcpu.h kernel/vxd_plat31.h kernel/vxd_vmm.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host qa/vmm_fpu_test.c -o $@
build/wkfpuse_test: qa/wkfpuse_test.c qa/wkfpuse.h qa/wkfpdos.asm | build
	$(CC) -std=gnu99 -Wall -Wextra -Werror -O2 -mfpmath=387 $< -o $@
build/vmm_timeres_test: qa/vmm_timeres_test.c kernel/vxd_timeres.c kernel/vxd_host.h qa/vmm_hio_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_hio_host qa/vmm_timeres_test.c -o $@
CHECK_TESTS += build/vmm_approx_test
build/vmm_approx_test: qa/vmm_approx_test.c kernel/vxd_lookup.c kernel/vxd_approx.c kernel/vxd_uuid.c kernel/wdmcpu.c kernel/wdmrtl.c kernel/wkcharint.h kernel/wdmsd.c host/hmathc.c kernel/wdmrtl.h kernel/wdmcpu.h kernel/vxd_host.h kernel/wkcc.h qa/vmm_hio_host/ntddk.h kernel/vxd_plat31.h | build
	$(VMM2_HOST_CC) -pthread -Iqa/vmm_hio_host $(filter %.c,$^) -o $@
build/vmm_pnp_test: qa/vmm_pnp_test.c kernel/vxd_pnpid.c kernel/vxd_pnp.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@

CHECK_TESTS += build/vmm_fault_test
CHECK_SELFTESTS += qa/vmm_fault_alter.py
build/vmm_fault_test: qa/vmm_fault_test.c kernel/vxd_fault.c kernel/vxd_fault.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@

build/vmm_seh_test: qa/vmm_seh_test.c kernel/vxd_seh.c kernel/vxd_seh.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
# Libraries for the loader (docs/design/0020-vmm-module-lookup.md, section 5).
build/vmm_modlib_test: qa/vmm_modlib_test.c kernel/wkalias.h kernel/vxd_libinit.h kernel/vxd_kmdf.h kernel/vxd_modlib.h kernel/vxd_plat31.h kernel/vxd_host.h include/wkwdfx_ledger.h qa/vmm_reg_host/ntddk.h rt/rtsha256.c rt/rtsha256.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $< rt/rtsha256.c -o $@
CHECK_TESTS += build/vmm_usbd_test
build/vmm_usbd_test: kernel/wkimpwalk.h kernel/wkmoduleinfo.h kernel/wkalias.h qa/vmm_usbd_test.c kernel/wdmwmilib.h kernel/usbd_legacy.c kernel/usbd_w7.c kernel/usbd_w7.h qa/usbd_w7_vectors.h kernel/vxd_lookup.c kernel/vxd_loader.c kernel/vxd_imagesection.h kernel/vxd_libinit.h rt/rtsha256.h kernel/vxd_host.h kernel/vxd_modlib.h kernel/wkpe.h kernel/wkddk.h include/wkwdfx_ledger.h qa/usbd_host/vmm/ntddk.h qa/vmm_reg_host/ntddk.h qa/usbd_host/usb.h qa/usbd_host/usbdlib.h kernel/vxd_plat31.h | build
	$(VMM2_HOST_CC) -DWK_VMM -Iqa/usbd_host/vmm -Iqa/usbd_host $(filter-out kernel/vxd_loader.c,$(filter %.c,$^)) -o $@

build/vmm_file_test build/vmm_gate_test build/vmm_gate_load_test build/vmm_gate_video_test: kernel/wdmfile.h
# One shutdown deadline and identified runtime fields (record 0040, steps 8, 10).
CHECK_TESTS += build/wdm_shutdown_test
CHECK_SELFTESTS += qa/vmm_entry_test.py
build/wdm_shutdown_test: qa/wdm_shutdown_test.c kernel/wdmshutdown.h host/hruntime.h kernel/vxd_host.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_sched_host $< -o $@
# Rebuild users of the scheduler when its shared policy changes.
$(VMM2_TESTS): kernel/wdmshutdown.h kernel/wdxpversion.h

CHECK_TESTS += build/cmss_test
CHECK_SELFTESTS += qa/cmss_log.py qa/cmss_abi_test.py
build/cmss_test: qa/cmss_test.c qa/cmss_vxd.c qa/cmss.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< -o $@

# The log ring of the 9x images: stamps, wrap, the trace mask and the save's rotation (record 0093).
CHECK_TESTS += build/wklog_test
build/wklog_test: qa/wklog_test.c kernel/wklog.c kernel/wklog.h include/wk_log.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iinclude qa/wklog_test.c kernel/wklog.c -o $@

# The log that survives a hang: its file, its runs and its writer (record 0198).
CHECK_TESTS += build/wkhang_test
CHECK_SELFTESTS += qa/wkhang_alter.py
build/wkhang_test: qa/wkhang_test.c kernel/wkhang.c kernel/wkhang.h kernel/wklog.c kernel/wklog.h kernel/wklogfile.h include/wk_hang.h include/wk_log.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iinclude qa/wkhang_test.c kernel/wkhang.c kernel/wklog.c -o $@

# WINWDM.386's side of it: the log's thread, the pumping caller and the waits (section 4).
CHECK_TESTS += build/vmm_hang_test
build/vmm_hang_test: qa/vmm_hang_test.c qa/vmm_sched_test.c qa/vmm_sched_model.c kernel/vxd_hang.c kernel/wkhang.c kernel/wklog.c kernel/vxd_sched.c host/hmathc.c kernel/wkhang.h kernel/wklog.h include/wk_hang.h kernel/vxd_host.h kernel/vxd_xptimers.h kernel/vxd_timerapc.h kernel/wdm600.h kernel/vxd_plat31.h qa/vmm_sched_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_VMM_HANG_HOST_TEST -DWK_XP_PRIVATE_TIMERS -Iqa -Iqa/vmm_sched_host $(filter-out qa/vmm_sched_test.c,$(filter %.c,$^)) -o $@

CHECK_TESTS += build/wklog_privacy_test build/wklog_privacy_trace_test
build/wklog_privacy_trace_test: VMM2_HOST_CC += -DWK_CM_TRACE
build/wklog_privacy_test build/wklog_privacy_trace_test: qa/wklog_privacy_test.c qa/vmm_sched_model.c kernel/vxd_plat31.h kernel/wklog.c kernel/vxd_pnp.c kernel/vxd_cm95.c kernel/vxd_seh.c kernel/wdmnotify.c kernel/vxd_pnpid.c kernel/vxd_hio.c kernel/wdxpreinit.h kernel/vxd_sched.c kernel/vxd_obj.c kernel/wkalias.h kernel/wdmfmt.h kernel/wdmdpfilter.h include/wk_audio.h host/hmathc.c kernel/vxd_pnp.h kernel/vxd_tree.h kernel/vxd_host.h kernel/vxd_vmm.h include/wk_gate.h include/wkdevcap.h qa/vmm_pnplife_host/ntddk.h kernel/wklog.h include/wk_log.h kernel/wdm600.h kernel/wdmshutdown.h kernel/wdxpversion.h qa/vmm_pnplife_test.c | build
	$(VMM2_HOST_CC) -DWK_VMM_LOG_HOST_TEST -DWK_VMM_HANG_HOST_TEST -DWK_QA_LOG_PORT -Iqa/vmm_pnplife_host $(filter-out qa/vmm_pnplife_test.c,$(filter %.c,$^)) -o $@
CHECK_SELFTESTS += qa/shadow_check.py

# Portable event ring (record 0140), with release and trace startup defaults.
CHECK_TESTS += build/wkevlog_test build/wkevlog_trace_test
CHECK_SELFTESTS += qa/wkevlog_alter.py
build/wkevlog_trace_test: WKEVLOG_FLAGS = -DWK_CM_TRACE
build/wkevlog_test build/wkevlog_trace_test: qa/wkevlog_test.c kernel/wkevlog.c include/wk_evlog.h host/heventctl.h qa/units_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(WKEVLOG_FLAGS) -Iqa/units_host -Ikernel -Iinclude -Ihost $< -o $@

.PHONY: wkevlog-check
wkevlog-check: build/wkevlog_test build/wkevlog_trace_test build/hostctl_test
	./build/wkevlog_test
	./build/wkevlog_trace_test
	CC="$(CC)" python3 -B qa/wkevlog_alter.py selftest
