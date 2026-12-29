# The WDM level surface: the drivers that import every name of a level's
# wdm.lib (design record 0005) and the check of the surface script; included
# by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/wdm_level_surface.py qa/xp_surface.py qa/wkw69t_judge.py qa/wdm600_alter.py
# The surface check and the readiness gate of the levels the backends
# report (design record 0040, section 5): WK_WDM_IMPLEMENTED, WH_WDM_MINOR
# and WH_WDM_MINOR_OPTED held to the tracked surface and readiness lists.
.PHONY: levelcheck xp-completion
levelcheck:
	python3 -I -B qa/wdm_level_surface.py levelcheck
	python3 -I -B qa/wdm_full_surface.py check
	python3 -I -B qa/wdm_driver_imports.py check
	python3 -I -B qa/xp_surface.py levelcheck --inventory
check: levelcheck

# Final readiness fails while the landed inventory has unresolved pairs.
xp-completion:
	python3 -I -B qa/xp_surface.py levelcheck
# The WDM 1.0 surface: the names Windows 98's VxDs register (design record 0022).
CHECK_SELFTESTS += qa/vxd_export_tables.py qa/wdm_full_surface.py qa/wdm_driver_imports.py
# The WDM 1.20 pairs each system with a WDM of its own lacks (design record 0039, section 2).
CHECK_SELFTESTS += qa/native_surface.py
# The generator of WKW120.SYS's tables (design record 0041, section 10).
CHECK_SELFTESTS += installer/mkw120sys.py qa/wkw120_alias_test.py qa/wkw120_data_test.py
WKW120_PLAT_TESTS = build/wkw120plat_test build/wkw120plat_candidate_test build/wkw120plat_route_0150_test
build/wkw120_test: kernel/wdxpbus.h kernel/wdxpeisabus.h kernel/wdxpcmbus.h kernel/wdxpbusquery.h qa/wdxpbusquery_model.h
$(WKW120_PLAT_TESTS): kernel/wdxpcmbus.h kernel/wkw120vxd_pci.h kernel/vxd_pci1.h kernel/wdxppciread.h
build/wkw120_test: kernel/wdxppciread.h
# The generator of the 2000 stub's import tables (design record 0039, section 3.2).
CHECK_SELFTESTS += installer/mkw120stub.py installer/mkavstream.py qa/avstream_native_read.py qa/avstream_build_test.py
# The per-name native table of design record 0041: the tracked native.csv
# held to the kinds table it was generated from (no catalog is read here).
.PHONY: nativecheck
nativecheck:
	python3 -I -B qa/native_surface.py verify
check: nativecheck
# The common import set of record 0041, section 3, held to its form and counts.
.PHONY: commoncheck
commoncheck:
	python3 -I -B qa/native_surface.py verifycommon
check: commoncheck

# Every name of WDM 1.10's wdm.lib imported, a selection called (design record
# 0005): WKW110.SYS and WKW110V.SYS, built by installer/build_msvc.py (group
# tests; design record 0028).
MSVC_IMAGES += build/WKW110.SYS build/WKW110V.SYS

# WKW120.VXD, the static VxD that registers WKW120.SYS's WDM 1.20 names beside
# the system's own WDM on the 98 family (design records 0039, sections 3.5 and
# 3.6, 0041, sections 6 and 7, and 0042, section 4.9): built by
# installer/build_msvc.py (group wkw120vxd), held to its list of VMM,
# VXDLDR and CONFIGMG services by make imports.
MSVC_IMAGES += build/WKW120.VXD
imports: build/WKW120.VXD
# The name list (installer/wkw120list.py) and the detector images
# (installer/mkdetect.py), each with its self-test.
CHECK_SELFTESTS += installer/wkw120list.py installer/mkdetect.py qa/wkw120_vxd_control_test.py
# NTKERN exception delivery on 98 FE/SE/Me (design record 0090, section 3.20).
CHECK_TESTS += build/wkw120seh_test
CHECK_SELFTESTS += qa/wkw120seh_alter.py
build/wkw120seh_test: qa/wkw120seh_test.c kernel/wkw120vxd_seh.c kernel/wkcc.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel $< -o $@
# Version buffer handling and the x86 queued-lock protocol (0063, step 1).
CHECK_TESTS += build/wdxpversion_test build/wdxpqlock_test build/wdxp9xversion_test build/hxpversion_test
build/hxpversion_test: qa/hxpversion_test.c host/hxpversion.c host/hxpidentity.h host/hproduct.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdxpnls.h qa/wkw120_host/ntddk.h | build
	$(CC) -fshort-wchar -Iqa/wkw120_host -std=c11 -Wall -Wextra -Werror -O2 $< kernel/wdxpversion.c -o $@
build/wdxp9xversion_test: qa/wdxp9xversion_test.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdxp9xversion.h host/hproduct.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
CHECK_TESTS += build/wwxppft_test
build/wwxppft_test: qa/wwxppft_test.c qa/wwxppft.c qa/wkw120_host/ntddk.h | build
	$(CC) -fshort-wchar -Iqa/wkw120_host -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
CHECK_SELFTESTS += qa/wdxp_step1_alter.py qa/wdxp_step1_manifest.py
CHECK_SELFTESTS += qa/wdxp_step2_alter.py qa/wdxp_step2_manifest.py
CHECK_SELFTESTS += qa/wdxp_step3_manifest.py
CHECK_SELFTESTS += qa/wdxp_step3_gate_manifest.py qa/wdxp_step3_gate_alter.py
CHECK_SELFTESTS += qa/wdxp_step4_alter.py qa/wdxp_step4_manifest.py
CHECK_SELFTESTS += qa/wdxp_step5_alter.py qa/wdxp_step5_manifest.py
CHECK_SELFTESTS += qa/wdxp_step6_alter.py qa/wdxp_step6_manifest.py
CHECK_SELFTESTS += qa/wdxp_step7_alter.py qa/wdxp_step7_manifest.py
CHECK_SELFTESTS += qa/wdxp_step8_alter.py qa/wdxp_step8_manifest.py
CHECK_SELFTESTS += qa/wdxp_step9_alter.py qa/wdxp_step9_manifest.py qa/wdxp_step9_judge.py
CHECK_SELFTESTS += qa/wdxp_step10_alter.py qa/wdxp_step10_manifest.py qa/wdxp_step10_judge.py
CHECK_SELFTESTS += qa/wdxp_step11_alter.py qa/wdxp_step11_manifest.py qa/wdxp_step11_judge.py
CHECK_TESTS += build/wdxpframe_test
build/wdxpframe_test: qa/wdxpframe_test.c kernel/wdxpframe.h kernel/vxd_xpframe_capture.h host/hxpuserframe.h | build
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
CHECK_SELFTESTS += qa/wdxp_step12_alter.py qa/wdxp_step12_manifest.py qa/wdxp_step12_judge.py
CHECK_SELFTESTS += qa/wdxp_step13_alter.py
CHECK_TESTS += build/wdxp_memory_test build/wdxp_step9_test
build/wdxp_memory_test build/wkw120_test $(WKW120_PLAT_TESTS): kernel/wdxp9xpages.h
build/wdxp_memory_test build/wkw120_test: kernel/wkddk.h

build/wdxp_memory_test: qa/wdxp_memory_test.c kernel/wkw120mem.c host/hxpmemory.c kernel/wdxpmemory.h kernel/vxd_xpvideo.h kernel/wkcc.h qa/wkw120_host/ntddk.h | build
	$(CC) -DWK_XP_MEMORY_TEST -DWKW120_TEST_HOOKS -Iqa/wkw120_host -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wdxp_step9_test: qa/wdxp_step9_test.c kernel/wdxpreinit.h kernel/wdxpzone.h host/hxptimer.h qa/wkw120_host/ntddk.h | build
	$(CC) -m32 -Iqa/wkw120_host -Ikernel -Ihost -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/wdxpversion_test: qa/wdxpversion_test.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wdxpqlock_test: qa/wdxpqlock_test.c kernel/vxd_xplock.c kernel/vxd_host.h kernel/wdxpqlock.c kernel/wdxpqlock.h kernel/wkcc.h kernel/wkddk.h qa/vmm_sched_host/ntddk.h kernel/vxd_plat31.h | build
	$(CC) -m32 -DWK_XP_QUEUE_HOST_TEST -Iqa/vmm_sched_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $< kernel/vxd_xplock.c -o $@

CHECK_TESTS += build/wkw120cold_test
build/wkw120cold_test: qa/wkw120cold_test.c kernel/wkw120cold.c kernel/wkw120cold.h kernel/wkw120vxd.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Ikernel $(filter %.c,$^) -o $@

# The table list's core over a fake loader (0039, section 8; 0041, section 10).
CHECK_TESTS += build/wkw120vxd_test build/wkw120vxd_candidate_test
build/wkw120vxd_candidate_test: THREAD_WAIT_TEST_FLAGS = -DWK_W120_THREAD_CANDIDATE
build/wkw120vxd_test build/wkw120vxd_candidate_test: qa/wkw120vxd_test.c kernel/wkw120vxd.c build/wkw120vxdlist-test.c kernel/wkw120vxd.h kernel/wkw120thread_platform.h kernel/wkmoduleinfo.h kernel/wkcc.h kernel/wkw120cold.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel $(THREAD_WAIT_TEST_FLAGS) $(filter %.c,$^) -o $@
build/wkw120vxdlist-test.c: installer/wkw120list.py kernel/wdmkmdf.c ../docs/testing/wdm-120-surface/native.csv $(wildcard installer/wkw120list-*.txt) | build
	python3 -I -B installer/wkw120list.py $@
CHECK_TESTS += $(WKW120_PLAT_TESTS)
$(WKW120_PLAT_TESTS): include/wk_diag_snapshot.h include/wk_evlog.h
build/wkw120plat_candidate_test: THREAD_WAIT_TEST_FLAGS = -DWK_W120_THREAD_CANDIDATE
build/wkw120plat_route_0150_test: THREAD_WAIT_TEST_FLAGS = -DWK_W120_THREAD_CANDIDATE -DWK_W120_THREAD_ROUTE_0150
$(WKW120_PLAT_TESTS): build/wkavs9x_names.h kernel/wkw120thread_platform.h kernel/wkmoduleinfo.h include/wkwdfx_ledger.h include/wkwdfx_image.h include/wkwdfx_layout.h qa/wkw120plat_test.c qa/avstream_rebind_names.h kernel/wkw120vxd_plat.c kernel/wkw120vxd.c kernel/wkw120vxd.h kernel/wdxp9xversion.h \
    kernel/vxd_kmdf.h kernel/vxd_modlib.h kernel/wkw120cold.c kernel/wkw120cold.h rt/rtsha256.c rt/rtsha256.h \
    kernel/wkavs9x.h kernel/wkcc.h kernel/ks_avstream_trace.h include/wkvercap.h installer/mkavstream.py installer/mkdetect.py \
    kernel/wklog.c kernel/wklog.h kernel/wklogfile.c kernel/wklogfile.h kernel/wkhang.c kernel/wkhang.h include/wk_log.h include/wk_hang.h \
    kernel/wkevlog.c kernel/wkw120vxd_types.h include/wk_evlog.h \
    ../docs/testing/avstream-surface/demand.csv | build
	$(CC) $(WKW120_PLAT_FLAGS) $(THREAD_WAIT_TEST_FLAGS) $(WKW120_PLAT_SOURCES) -o $@

build/wkavs9x_names.h: installer/mkavstream.py ../docs/testing/avstream-surface/demand.csv | build
	python3 -I -B installer/mkavstream.py probe9x $@ build/avstream-probe-test

WKW120_PLAT_FLAGS = -DWKW120_TEST_HOOKS -m32 -std=c99 -Wall -Wextra -Werror -O2 -DWK_AVS_9X -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_TRACE -DWK_AVS_TRACE_TEST -DWK_W120_THREAD_TRACE -Ikernel -Iinclude -Ibuild -DWK_EVLOG_VXD
WKW120_PLAT_SOURCES = qa/wkw120plat_test.c kernel/wkw120vxd.c kernel/wklog.c kernel/wklogfile.c kernel/wkhang.c kernel/wkevlog.c kernel/wkw120cold.c rt/rtsha256.c

# Record 0180, section 5: each VxD's Microsoft route served again fails its test.
check: check-kmdf-route-alterations
.PHONY: check-kmdf-route-alterations
check-kmdf-route-alterations: qa/kmdf_route_alter.py build/wkw120plat_test build/vmm_modlib_test
	PLAT_CC='$(CC) $(WKW120_PLAT_FLAGS)' PLAT_SOURCES='$(filter-out qa/wkw120plat_test.c,$(WKW120_PLAT_SOURCES)) qa/wkw120plat_test.c' \
	    MODLIB_CC='$(VMM2_HOST_CC) -Iqa/vmm_reg_host' python3 -B qa/kmdf_route_alter.py selftest

check: check-wkw120provider-mutations
.PHONY: check-wkw120provider-mutations
check-wkw120provider-mutations: build/wkw120plat_test build/wkw120_test
	@ulimit -c 0; set -e; mutant_dir=$$(mktemp -d build/wkw120provider.XXXXXX); \
	    trap 'rm -f "$$mutant_dir/test"; rmdir "$$mutant_dir"' EXIT; \
	    for name in DROP_SCHEDULE_RETRY DROP_DRAIN_RETRY DROP_REENTRY SKIP_RESIDENCY RELEASE_MASK IRQ_RESTORE POOL_PAGED; do \
	    case $$name in POOL_*) flags='$(WKW120_TEST_FLAGS)'; sources='$(WKW120_TEST_SOURCES)';; \
	        *) flags='$(WKW120_PLAT_FLAGS)'; sources='$(WKW120_PLAT_SOURCES)';; esac; \
	    $(CC) $$flags -DMUTATE_THREAD_$$name $$sources -o "$$mutant_dir/test"; \
	    status=0; output=$$("$$mutant_dir/test" 2>&1) || status=$$?; \
	    if test $$status -ne 1 || ! printf '%s\n' "$$output" | grep -q '^FAIL'; then \
	        printf '%s\n' "$$output"; echo "MUTATE_THREAD_$$name: expected a test assertion, got exit $$status" >&2; exit 1; \
	    fi; \
	    printf 'MUTATE_THREAD_%s: %s\n' "$$name" "$$(printf '%s\n' "$$output" | grep -m 1 '^FAIL')"; \
	done

# Shared registry notification lifetime and set-file class rules (0040, 3.4-3.5, 4.6).
CHECK_TESTS += build/regcb_test build/fileclass_test build/ntreg_test build/hvolatile_test
build/regcb_test: qa/regcb_test.c kernel/wdmregcb.h kernel/wdmregabi.h kernel/wkcc.h kernel/wdmregstr.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -Ikernel -Iqa/vmm_reg_host $< -o $@
# The NT host's walk against the lines the system's own routine gave on the guests (design record 0066).
build/ntreg_test: qa/ntreg_test.c qa/qrv_vectors.h host/hregnt.h host/hregaccess.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_reg_host $< -o $@

build/hvolatile_test: qa/hvolatile_test.c host/hreg.c host/hvolatile.h host/hregnt.h qa/vmm_reg_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_reg_host $< -o $@

.PHONY: check-ntreg-fixtures
check: check-ntreg-fixtures
check-ntreg-fixtures: build/ntreg_test
	cd build && { ./ntreg_test >/dev/null; test $$? -eq 1; } && ./ntreg_test --skip-fixtures

build/fileclass_test: qa/fileclass_test.c kernel/wdmfile.h qa/vmm_file_host/ntddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ikernel -Iqa/vmm_file_host $< -o $@

# WKW120.SYS over a fake system (design record 0041, section 10): the
# supplement's forms and its private interfaces, over the generated table.
build/wkw600_line_under_test.h: kernel/wkw600plat.c | build
	sed -n '/^NTSTATUS Wk600InterruptLine(/,/^}/p' $< > $@

CHECK_TESTS += build/wkw120_test build/wkw120_route_0150_test

# The system-thread sidecar with a fake native dispatcher (record 0137).
CHECK_TESTS += build/wkw120thread_test build/wkw120thread_candidate_test
CHECK_TESTS += build/wkw120thread_route_0150_test build/wkw120thread_route_0150_translate_test
CHECK_TESTS += build/wkw120thprint_test
WKW120_THREAD_PRINT_SOURCE = kernel/wkw120thprint.c
WKW120_THREAD_PRINT_DEPS = $(WKW120_THREAD_PRINT_SOURCE) kernel/wkw120thprint.h kernel/wkw120thprint_data.h kernel/wkw120thread_platform.h kernel/wkcc.h

build/wkw120thprint_test: qa/wkw120thprint_test.c $(WKW120_THREAD_PRINT_DEPS) mk/w120.mk | build
	$(CC) -Ikernel -std=c89 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

WKW120_THREAD_SOURCES = qa/wkw120thread_test.c kernel/wkw120thread.c
WKW120_THREAD_DEPS = $(WKW120_THREAD_SOURCES) kernel/wkw120thread.h kernel/wkw120thread_if.h kernel/wkw120thread_platform.h kernel/wkw120vxd.h kernel/wkcc.h qa/wkw120_host/ntddk.h
WKW120_THREAD_FLAGS = -m32 -DWK_W120_THREAD_HOST -DWKW120_ELF_TEST -Iqa/wkw120_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 -pthread
build/wkw120thread_test: $(WKW120_THREAD_DEPS) mk/w120.mk | build
	$(CC) $(WKW120_THREAD_FLAGS) $(WKW120_THREAD_SOURCES) -o $@

build/wkw120thread_candidate_test: $(WKW120_THREAD_DEPS) mk/w120.mk | build
	$(CC) $(WKW120_THREAD_FLAGS) -DWK_W120_THREAD_CANDIDATE $(WKW120_THREAD_SOURCES) -o $@

build/wkw120thread_route_0150_test build/wkw120thread_route_0150_translate_test: $(WKW120_THREAD_DEPS) mk/w120.mk | build
	$(CC) $(WKW120_THREAD_FLAGS) -DWK_W120_THREAD_CANDIDATE -DWK_W120_THREAD_ROUTE_0150 $(WKW120_ROUTE_REF_FLAGS) $(WKW120_THREAD_SOURCES) -o $@

build/wkw120thread_route_0150_translate_test: WKW120_ROUTE_REF_FLAGS = -DWK_ROUTE0150_REF_TRANSLATE=1

CHECK_TESTS += build/wkthcand_test
build/wkthcand_test: qa/wkthcand_test.c qa/wkthcand.c qa/wkw120_host/ntddk.h kernel/wkcc.h | build
	$(CC) $(WKW120_THREAD_FLAGS) $< -o $@

check: check-wkw120thread-mutations
.PHONY: check-wkw120thread-mutations
check-wkw120thread-mutations: build/wkw120thread_test
	./build/wkw120thread_test
	@ulimit -c 0; set -e; mutant_dir=$$(mktemp -d build/wkw120thread.XXXXXX); \
	    trap 'rm -f "$$mutant_dir/test"; rmdir "$$mutant_dir"' EXIT; \
	    for n in $$(seq 1 64); do \
	    $(CC) $(WKW120_THREAD_FLAGS) -DMUTATE_$$n $(WKW120_THREAD_SOURCES) -o "$$mutant_dir/test"; \
	    status=0; output=$$("$$mutant_dir/test" 2>&1) || status=$$?; \
	    if test $$status -ne 1 || ! printf '%s\n' "$$output" | grep -q '^wkw120thread_test:[0-9][0-9]*:'; then \
	        printf '%s\n' "$$output"; echo "MUTATE_$$n: expected a test assertion, got exit $$status" >&2; exit 1; \
	    fi; \
	    printf 'MUTATE_%s: %s\n' "$$n" "$$output"; \
	done

CHECK_TESTS += build/wdmrange_callback_test
CHECK_TESTS += build/sdk_remove_lock_test
build/sdk_remove_lock_test: qa/sdk_remove_lock_test.c kernel/remove_lock.c kernel/wdremovedbg.c kernel/wdremovedbg.h include/wdm_remove_lock.h qa/wkw120_host/ntddk.h | build
	$(CC) -D_NTDDK_ -DWK_SDK_REMOVE -include qa/wkw120_host/ntddk.h -Iqa/wkw120_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wdmrange_callback_test: qa/wdmrange_callback_test.c kernel/wdmrange.c kernel/wdmrange.h kernel/wdmrtl.h kernel/wdmsd.h | build
	$(CC) -m32 -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

WKW120_TEST_DEPS = kernel/wkw120cold.h kernel/wkw120thread_if.h kernel/wkw120thread_platform.h qa/wkw120mdl2k_test.h kernel/wkw120mdl2k.c kernel/wkw120mdl2k.h kernel/controller.c kernel/halbeep.c qa/controller_test.h qa/halbeep_test.h kernel/wdxp9xframe.h kernel/wdxpframe.h kernel/wkw120mem.c kernel/wdxpmemory.h kernel/wdxplog.c kernel/wdxpqueue.c kernel/wdxpshutdown.c kernel/wdmshutdown.h kernel/wdxppower.c kernel/wdxppower.h kernel/wdxp9x.h kernel/wdxp9xapi.h kernel/wdxpupcase.h kernel/wdxpupcase.inc kernel/wdxpnls.h qa/wkw120_test.c kernel/wkw120vxd.c kernel/wkw120kmdf.c kernel/wdmkmdf.c kernel/wdmkmdf.h kernel/wkmoduleinfo.h build/wkw120vxdlist-test.c kernel/wkw120vxd.h kernel/wdmrange.h kernel/wdremovedbg.h kernel/wkw120.c kernel/wdxpirp.h kernel/wdxpstandalone.h kernel/wdxpdebug.h kernel/wkw120_private.h kernel/wkw120downcase.h kernel/wdxpzone.h qa/wkw69t/resource.h kernel/wdm600.c kernel/wdmscanf.h kernel/wdm7rt.h kernel/wdmcrts.h kernel/wdmpcw.h kernel/wdm600.h kernel/wdm600irq.h kernel/wkddk.h kernel/wkw120opt.c kernel/wkw120opt.h kernel/wdmcpu.c kernel/wdxpversion.c kernel/wdxpversion.h kernel/wdxpntversion.h kernel/wdmrtl.c kernel/wkcharint.h kernel/xpuppercase.h kernel/wdmfmt.h kernel/wdmdpnt.h kernel/wdmdpfilter.h kernel/wdmsvc.c kernel/wdmpower.c kernel/wdmext.c kernel/wdmrange.c kernel/wdmsd.c kernel/bitmap.c kernel/csq.c kernel/remove_lock.c kernel/wdremovedbg.c kernel/memory.c host/hmathc.c kernel/wkcc.h kernel/wkw120ask.h kernel/wdmpages.h kernel/wdmcpu.h kernel/wdmrtl.h kernel/wdmsvc.h kernel/wdmext.h kernel/wdmsd.h include/wdm_bitmap.h include/wdm_csq.h include/wdm_remove_lock.h qa/wkw120_host/ntddk.h installer/mkw120sys.py installer/wkw120list.py installer/wkw120list-600.txt ../docs/testing/wdm-120-surface/native.csv ../docs/testing/wdm-600-surface/win7-delta.csv kernel/wkw120.common build/wkw600_line_under_test.h kernel/wdm600compat.h kernel/wdm600memory.h kernel/wdm600p2.h kernel/wdm600more.h qa/wdm600_host/resource.h
WKW120_TEST_SOURCES = kernel/wkw120mem.c kernel/wkw120mdl2k.c qa/wkw120_test.c kernel/wkw120vxd.c build/wkw120vxdlist-test.c kernel/wkw120.c kernel/wkw120opt.c kernel/wdm600.c kernel/wdmcpu.c kernel/wdxpversion.c build/W120/wkw120tab.c kernel/wdmrtl.c kernel/wdmsvc.c kernel/wdmpower.c kernel/wdmext.c kernel/wdmrange.c kernel/wdmsd.c kernel/bitmap.c kernel/csq.c kernel/remove_lock.c kernel/wdremovedbg.c kernel/memory.c host/hmathc.c
WKW120_TEST_FLAGS = -D_NTDDK_ -DWK_W120 -DWK_W120_REMOVE -DWKW120_TEST_HOOKS -DWK_W600_98 -DWK_HOST_TEST -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_MAP98 -include qa/wkw120_host/ntddk.h -DWK_W600_LINE_TEST -Ibuild -Iqa/wkw120_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 -pthread
build/wkw120_test: $(WKW120_TEST_DEPS) | build
	python3 -I -B installer/mkw120sys.py --out build/W120
	$(CC) $(WKW120_TEST_FLAGS) $(WKW120_TEST_SOURCES) -o $@

build/wkw120_route_0150_test: build/wkw120_test $(WKW120_THREAD_PRINT_DEPS) mk/w120.mk
	$(CC) $(WKW120_TEST_FLAGS) -DWK_W120_THREAD_CANDIDATE -DWK_W120_THREAD_ROUTE_0150 $(WKW120_TEST_SOURCES) $(WKW120_THREAD_PRINT_SOURCE) -o $@

CHECK_TESTS += build/wkw120_thunk_test
# The ELF32 trap test uses glibc's REG_EIP. Define _GNU_SOURCE before
# the forced ntddk.h include pulls in system headers.
build/wkw120_thunk_test: build/wkw120_test mk/w120.mk
	$(NASM) -f elf32 -DWKW120_ELF_TEST build/W120/wkw120x.asm -o build/wkw120x-test.o
	$(CC) -m32 -no-pie -D_GNU_SOURCE -DWKW120_ELF_TEST $(WKW120_TEST_FLAGS) $(WKW120_TEST_SOURCES) build/wkw120x-test.o -o $@

# WKW120.SYS's approximations under the option (design record 0042, sections
# 4.4 and 4.8), each over a fake system of its own.
CHECK_TESTS += build/wkw120opt_test
build/wkw120_test build/wkw120opt_test: kernel/wdxpmdl.h kernel/wdxpreserved.h kernel/wdxp9xpages.h kernel/wdxpmdlcache.h
build/wkw120opt_test: qa/wkw120opt_test.c kernel/wkw120opt.c kernel/wkw120mdl2k.h kernel/wdmpower.c kernel/wdmsvc.h kernel/wkw120opt.h kernel/wdmrtl.h kernel/wkcc.h qa/wkw120_host/ntddk.h | build
	$(CC) -DWK_POWER_TEST -D_NTDDK_ -include qa/wkw120_host/ntddk.h -Iqa/wkw120_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 	    qa/wkw120opt_test.c kernel/wkw120opt.c kernel/wdmpower.c -o $@

# The Windows 2000 loader stubs (design record 0039, sections 3.2 and 3.4),
# built by installer/build_msvc.py (group w120); held to their import lists by
# make imports (mk/bld.mk).
MSVC_IMAGES += build/W120/WKW120L.SYS build/W120/WKW120U.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS
imports: build/W120/WKW120L.SYS build/W120/WKW120U.SYS build/W120/WKW120A.SYS build/W120/WKW1209.SYS

# The stub over a fake 2000 (design record 0039, section 8): the Safe Mode
# rule, the option, the supplement's private interfaces, the resolver order,
# the target's DriverEntry, the unload wrap and two driver objects' state.
CHECK_TESTS += build/wkw120stub_test
build/wkw120stub_test: qa/wkw120stub_test.c qa/wkw120stub_host.h w120/wkw120stub.c w120/wkw120stubdata.c w120/wkwdfmod.h kmdf/wkwdfclient.h kmdf/wkwdfboot.h include/wkwdfldr.h include/wkwdfroute.h kernel/wdxproute.h kernel/wdxpdata.h kernel/pebind.c kernel/pebind.h kernel/wkw120ask.h kernel/wdmrtl.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/wkcc.h include/wkvercap.h include/wkvercap_registry.h w120/wkstubreg.c w120/wkstubreg.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -DWKW120_TEST -DWKW120_W600 -DWKW120_KMDF -DWK_WDF_NATIVE_ROUTE qa/wkw120stub_test.c kernel/wdxpversion.c -o $@

# The adopted KMDF module binding: export reader, loader record, wdfldr.sys resolver, lookup wrapper (record 0099).
CHECK_TESTS += build/wkwdfmod_test build/wkwdfmod_test_native build/wkwdfboot_test
CHECK_TESTS += build/wkwdfmod_test64 build/wkwdfboot_test64 build/wkwdfunwind_test64
# WKWDFB.SYS's publisher in the 64-bit test, WDMHOST's (WK_WDF_HOST_ROUTE) in
# the 32-bit one.
build/wkwdfboot_test64: qa/wkwdfboot_test.c qa/wkwdfboot_host/ntddk.h kmdf/wkwdfbootsys.c kmdf/wkwdfboot.c kmdf/wkwdfboot.h include/wkwdflegacy.h kmdf/wkwdfclient.c kmdf/wkwdfclient.h include/wkwdfldr.h include/wkwdfroute.h | build
	$(CC) -m64 -D_WIN64 -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkwdfboot_host -DWK_WDF_PUBLISH_BOOT $(filter %.c,$^) -o $@
# The module test includes wkwdfmod.c for its private module-list fixture.
build/wkwdfmod_test64: qa/wkwdfmod_test.c qa/wks600stub_host.h w120/wkwdfmod.c w120/wkwdfmod.h kmdf/wkwdfclient.h kmdf/wkwdfboot.h include/wkwdfldr.h include/wkwdfroute.h kernel/wkw120ask.h | build
	$(CC) -m64 -D_WIN64 -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKWDF_TEST -DWK_WDF_NATIVE_ROUTE $< -o $@
build/wkwdfunwind_test64: qa/wkwdfunwind_test.c qa/wkwdfboot_host/ntddk.h qa/wkwdfboot_host/ntimage.h kmdf/wkwdfunwind.h include/wkwdfroute.h kernel/pebind.c kernel/pebind.h kernel/wkcarrier.c kernel/wkcarrier.h | build
	$(CC) -m64 -D_WIN64 -DWK_PE64 -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkwdfboot_host $(filter %.c,$^) -o $@
build/wkwdfboot_test: qa/wkwdfboot_test.c qa/wkwdfboot_host/ntddk.h kmdf/wkwdfbootsys.c kmdf/wkwdfboot.c kmdf/wkwdfboot.h include/wkwdflegacy.h kmdf/wkwdfclient.c kmdf/wkwdfclient.h include/wkwdfldr.h include/wkwdfroute.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkwdfboot_host -DWK_WDF_PUBLISH_BOOT -DWK_WDF_HOST_ROUTE $(filter %.c,$^) -o $@
build/wkwdfmod_test: qa/wkwdfmod_test.c qa/wks600stub_host.h w120/wkwdfmod.c w120/wkwdfmod.h kernel/wkw120ask.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKWDF_TEST qa/wkwdfmod_test.c -o $@

build/wkwdfmod_test_native: qa/wkwdfmod_test.c qa/wks600stub_host.h w120/wkwdfmod.c w120/wkwdfmod.h kmdf/wkwdfclient.h kmdf/wkwdfboot.h include/wkwdfldr.h include/wkwdfroute.h kernel/wkw120ask.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKWDF_TEST -DWK_WDF_NATIVE_ROUTE $< -o $@

# The PE32+ binder over an in-memory x64 image (record 0088, section 4.1).
CHECK_SELFTESTS += installer/pe_layout.py qa/peldr_images_test.py
CHECK_SELFTESTS += qa/vpowerd_check_test.py

CHECK_TESTS += build/pebind_test
build/pebind_test: qa/pebind_test.c kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The shared x64 carrier and KMDF pair transaction (design records 0121 and 0127).
WK_CARRIER_TESTS = build/wkcarrier_test
CHECK_TESTS += $(WK_CARRIER_TESTS)

$(WK_CARRIER_TESTS): qa/wkcarrier_test.c qa/wkcarrier_host.h qa/wdm_host/ntddk.h kmdf/wkwdfpair.h kmdf/wkwdfverify.h rt/rtsha256.c rt/rtsha256.h kernel/wkcarrier.c kernel/wkcarrier.h kernel/wkcarload.c kernel/wkcarload.h kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK_PE64 -Iqa/wdm_host qa/wkcarrier_test.c rt/rtsha256.c kernel/wkcarrier.c kernel/pebind.c -o $@

CHECK_TESTS += build/pebind64_test
build/pebind64_test: qa/pebind64_test.c kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c11 -DWK_PE64 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The AVStream bindings over fake 2000 and 98-family resolvers (record 0050):
# the release 9x stub, the 9x stub with the KS start fixture and the trace,
# and the 9x stub's private AVStream group under the qualification fixtures.
CHECK_TESTS += build/avstream_stub_test build/avstream_stub9x_test build/avstream_stub9x_release_test build/avstream_stub9x_private_test
build/avstream_stub_test build/avstream_stub9x_test build/avstream_stub9x_private_test: AVS_FIXTURE_DEFINES = -DWK_AVS_QUALIFICATION -DWK_AVS_QEMU_WPP
build/avstream_stub9x_release_test build/avstream_stub9x_private_test: AVS_STUB_DEFINES = -DWKW120_9X
build/avstream_stub9x_test: AVS_STUB_DEFINES = -DWKW120_9X -DWK_AVS_QEMU_KS_START -DWK_AVS_QEMU_TRACE -DWK_AVS_TRACE_TEST
build/avstream_stub9x_test build/avstream_stub9x_release_test build/avstream_stub9x_private_test: kernel/wkavs9x.h kernel/wkcc.h kernel/ks_avstream_device.h kernel/ks_avstream_trace.h
build/avstream_stub_test build/avstream_stub9x_test build/avstream_stub9x_release_test build/avstream_stub9x_private_test: qa/wkw120stub_test.c qa/avstream_rebind_names.h qa/wkw120stub_host.h w120/wkw120stub.c w120/wkw120stubdata.c kernel/wdxproute.h kernel/wdxpdata.h kernel/pebind.c kernel/pebind.h kernel/wkw120ask.h include/wkvercap.h include/wkvercap_registry.h w120/wkstubreg.c w120/wkstubreg.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -DWKW120_TEST -DWKW120_BOOLEAN_OPTIN -DWKW120_AVS $(AVS_FIXTURE_DEFINES) $(AVS_STUB_DEFINES) qa/wkw120stub_test.c -o $@

# The qualification trace tag (record 0050, AVStream step 6).
CHECK_TESTS += build/avstream_trace_test
CHECK_SELFTESTS += installer/qualscan.py
build/avstream_trace_test: qa/avstream_trace_test.c kernel/ks_avstream_trace.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/avstream_trace_test.c -o $@

# The x86 NT backend over the Windows 2000 primitives.
CHECK_TESTS += build/wk600nt_test
WK600NT_TEST_INPUTS = qa/wk600nt_test.c w120/wk600nt.c qa/wk600nt_host/ntddk.h qa/wkw120_host/ntddk.h qa/wdm600_host/resource.h kernel/wdm600.h kernel/wdm600irq.h kernel/wdmsvc.h kernel/wkmodquery.h
build/wk600nt_test: $(WK600NT_TEST_INPUTS) | build
	$(CC) -U_WIN64 -Iqa/wk600nt_host -std=c11 -Wall -Wextra -Werror -Wno-cast-function-type -O2 -ffunction-sections -Wl,--gc-sections $(filter %.c,$^) -o $@

# XP-to-Vista adoption with the PE32+ binder and fake NT and USBD exports.
CHECK_TESTS += build/wks600stub_test
build/wks600stub_test: qa/wks600stub_test.c qa/wks600stub_host.h w120/wkw600stub.c kernel/pebind.c kernel/pebind.h kernel/wkcarload.c kernel/wkcarload.h kernel/wkunwv1.c kernel/wkunwv1.h kernel/wkcarrier.c kernel/wkcarrier.h kernel/wdm600.h kernel/wdmrtl.h kernel/wdxpdata.h kernel/wkw120ask.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/wkcc.h include/wkvercap.h include/wkvercap_registry.h w120/wkstubreg.c w120/wkstubreg.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK_PE64 -DWKS600_TEST -DWKS600_USBD qa/wks600stub_test.c kernel/pebind.c kernel/wdxpversion.c kernel/wkunwv1.c kernel/wkcarrier.c -o $@

# The translated unwind table of the x64 carriers and the model of the NT 5.2 unwinder (record 0127).
CHECK_TESTS += build/wkunwv1_test
build/wkunwv1_test: qa/wkunwv1_test.c kernel/wkunwv1.c kernel/wkunwv1.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 qa/wkunwv1_test.c kernel/wkunwv1.c -o $@
CHECK_SELFTESTS += qa/wwe9build.py


CHECK_TESTS += build/wdxppower_test build/wdxpkd_test
build/wdxppower_test: qa/wdxppower_test.c kernel/wdxppower.c kernel/wdxppower.h kernel/wdxproute.h qa/wkw120_host/ntddk.h | build
	$(CC) -DWKW120_TEST_HOOKS -Iqa/wkw120_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
build/wdxpkd_test: qa/wdxpkd_test.c kernel/wdxpkd.h qa/wkw120_host/ntddk.h | build
	$(CC) -Iqa/wkw120_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $< -o $@
