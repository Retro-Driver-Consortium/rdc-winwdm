# The NT backend: its kernel images (WINWDM.SYS and the W1xx.SYS targets), the
# SDK's NT library, WDMHOST.SYS and their test drivers, all built by
# installer/build_msvc.py (groups nt, host and tests; design record 0028), and
# their host tests; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/kmdf_nt_audit.py qa/hwdm_test.py qa/avstream_camera_read.py qa/ntke_integration_test.py
CHECK_SELFTESTS += qa/hbus_remove_test.py qa/host_kmdf_hold_test.py qa/nt_host_services_test.py qa/hsection_test.py qa/nt35_release_test.py
CHECK_SELFTESTS += qa/kmdf_nt3_host_test.py qa/wkwdfboot_alter.py
CHECK_SELFTESTS += qa/hxptimernt_alter.py
CHECK_SELFTESTS += qa/hstack_test.py qa/hpnp_interface_test.py qa/hpnp_driverkey_test.py qa/hntio_b4_test.py
CHECK_SELFTESTS += qa/h600use_alter.py
CHECK_SELFTESTS += qa/h600more_alter.py
CHECK_SELFTESTS += qa/hapcfind_alter.py qa/hmutex31_alter.py
CHECK_TESTS += build/hiso_test build/avstream_format_test
CHECK_TESTS += build/hdma_test build/hdma_x86_test build/hwdm_test
CHECK_TESTS += build/hresource_test
CHECK_TESTS += build/hresassign_test build/hxptimernt_test

# Record 0183: floating point state and timer resolution under the host.
CHECK_TESTS += build/hnpx_test build/htimerres_test
CHECK_SELFTESTS += qa/hnpxtimer_text.py qa/hnpx_alter.py qa/htimerres_alter.py qa/hnpxtimer_test.py qa/wknpx_logic_test.py
MSVC_IMAGES += build/WKNPX.SYS

build/hnpx_test: qa/hnpx_test.c host/hnpx.h | build
	$(CC) -Ihost -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/htimerres_test: qa/htimerres_test.c qa/htimerres_image.h host/htimerres.h | build
	$(CC) -Ihost -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hxptimernt_test: qa/hxptimernt_test.c host/hxptimernt.c qa/wkw120_host/ntddk.h | build
	$(CC) -Ihost -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hresassign_test: qa/hresassign_test.c host/hresassign.c host/hresassign.h host/hresselect.h qa/vmm_pnp_host/ntddk.h | build
	$(CC) -Iqa/vmm_pnp_host -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hwdm_under_test.h: qa/hwdm_test.py host/hwdm.c host/hdma.c host/hexport.c host/hkernel.c | build
	python3 -B $< --wrapper-source > $@.tmp && mv $@.tmp $@

build/hwdm_test: qa/hwdm_test.c build/hwdm_under_test.h host/hpure.h host/hiopure.h host/htree.h \
    kernel/wdmpages.h kernel/wkcc.h include/wkdevcap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -Ibuild $< -o $@

build/hdma_test: qa/hdma_test.c host/hdma.c qa/dma_host/ntddk.h kernel/bitmap.c include/wdm_bitmap.h | build
	$(CC) -Iinclude -std=c11 -Wall -Wextra -Werror -O2 qa/hdma_test.c kernel/bitmap.c -o $@

# The same test with x86's 32-bit pointers, the host's own target (record 0112:
# a list's size must not wrap there).
build/hdma_x86_test: qa/hdma_test.c host/hdma.c qa/dma_host/ntddk.h kernel/bitmap.c include/wdm_bitmap.h | build
	$(CC) -m32 -Iinclude -std=c11 -Wall -Wextra -Werror -O2 qa/hdma_test.c kernel/bitmap.c -o $@

build/hresource_test: qa/hresource_test.c host/hresource.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/avstream_format_test: qa/avstream_format_test.c qa/avstream_format.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hiso_test: qa/hiso_test.c host/hiso.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/hostinv_test
build/hostinv_test: qa/hostinv_test.c qa/hostctl_inventory.h host/hinventory.h include/wkhostinv.h host/hcontrol.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/hostinv_test.c -o $@

# Record 0188: no-clobber INF values across the host's replay, and the node key request.
CHECK_TESTS += build/hostkey_test
CHECK_SELFTESTS += qa/hostctl_template_test.py qa/hostctl_record_test.py qa/hostctl_winmm_test.py qa/hostctl_wave_test.py qa/hostctl_image_test.py qa/hostctl_delete_test.py qa/hpnp_addreg_test.py qa/hbus_nodekey_test.py qa/hbus_childkey_test.py qa/hostkey_alter.py qa/nodekey_judge.py
build/hostkey_test: qa/hostkey_test.c qa/hostctl_nodekey.h host/hnodekey.h include/wkhostkey.h include/wkhostinv.h host/hcontrol.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/hostkey_test.c -o $@

CHECK_TESTS += build/htree_test build/hwdm600_test build/hsdpure_test build/hrundown_test build/hpure_test build/wdmsvc_test build/wdmext_test build/hmath_test build/usbd_legacy_test build/vercap_test build/haffinity_test build/hmsihlpr_test build/hunload_test

# The SDK's NT library (winwdm.lib, record 0028, question 177), the driver
# host, and the test drivers: the SCSI registration drivers (WKS064, WKS076,
# WKSADPT, WKSPCI, WKSCTRL), the edu device's DMA and interrupt drivers, the
# USB function driver of the WINUSB bridge test (QEMU usb-bulkperf, HOSTCTL
# usbtest), the USBSTOR disk probe (4.3-R), the Plug and Play test driver of the host's device tree (design
# record 0003: a bus FDO with child PDOs, their function driver and a filter,
# HOSTCTL install wkbus / wkfilt), and the override of the WDM level (design
# record 0006, sections 10 and 12: a library and two drivers that import it).
MSVC_IMAGES += build/winwdm.lib build/WDMHOST.SYS     build/WKS064.SYS build/WKS076.SYS build/WKSADPT.SYS build/WKSPCI.SYS build/WKSCTRL.SYS     build/WKEDUDMA.SYS build/WKEDUIRQ.SYS build/WKUSBT.SYS build/WKSCSIT.SYS build/WKBUS.SYS     build/WKLVLIB.SYS build/WKLVLA.SYS build/WKLVLB.SYS build/WKQRV.SYS build/WKQRS.SYS build/WKQCP.SYS
MSVC_IMAGES += build/WKW600T.SYS build/WK6USE.SYS build/WK6MORE.SYS
MSVC_IMAGES += build/WKHCF.SYS

.PHONY: wkhcf-check
wkhcf-check: build/WKHCF.SYS build/usb_bridge_test
	PYTHONPATH=qa python3 -B -c 'from pathlib import Path; from check_nt_imports import imports; names = imports(Path("$<"))["usbd.sys"]; assert names == {"USBD_RegisterHcFilter", "_USBD_CreateConfigurationRequestEx@8", "_USBD_ParseConfigurationDescriptorEx@28"}, names; print("WKHCF.SYS: USBD_RegisterHcFilter imported by plain name")'
	./build/usb_bridge_test

# The maximum reported level (record 0006, section 13): the header the driver host,
# the VMM backend shares.
build/vercap_test: qa/vercap_test.c include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/htree_test: qa/htree_test.c host/htree.c host/htree.h include/wkvercap.h include/wkpcipub.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

CHECK_TESTS += build/hpcitun_test
build/hpcitun_test: qa/hpcitun_test.c host/htree.c host/hpcitun.h host/htree.h include/wkpcipub.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/hsdpure_test: qa/hsdpure_test.c host/hsdpure.h | build
	$(CC) -std=c89 -Wall -Wextra -Werror -O2 $< -o $@

build/h600bugreason_under_test.h: host/hwdm600.c mk/nt.mk | build
	sed -n '/^\/\* WDK 7[.]1 wdm[.]h: KBUGCHECK_REASON_CALLBACK_RECORD/,/^typedef NTSTATUS (NTAPI \*POWER_CALLBACK)/{ /^typedef NTSTATUS (NTAPI \*POWER_CALLBACK)/!p; }' $< > $@

build/hwdm600_test: qa/hwdm600_test.c host/h600pure.h host/hunload.h kernel/wdxpversion.h include/wkwdfroute.h qa/stream_kern_host/ntddk.h build/h600bugreason_under_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -Ibuild $< -o $@

CHECK_TESTS += build/h600gmutex_test
H600GMUTEX_FLAGS = -std=c99 -Wall -Wextra -Werror -O2 -Iqa/wkw120_host
build/h600fast_under_test.h: host/hkernel.c host/hkernel2.c host/hmain.c host/hqlock.h host/hkelegacy.h host/hexport.c mk/nt.mk | build
	sed -n '/^static WK_X86_INTERLOCK interlockMode;/p; /^BOOLEAN WhInterlockedSupported(/,/^}/p; /^BOOLEAN WhInterlockedInit(/,/^}/p; /^LONG WhInterlockedAdd(/,/^}/p; /^LONG WhInterlockedFetchAdd(/,/^}/p; /^LONG WhInterlockedCompareExchange(/,/^}/p; /^static VOID __fastcall ex.*FastMutex.*(/,/^}/p' host/hkernel.c > $@
	sed -n '/^static BOOLEAN __fastcall exTryToAcquireFastMutex(/,/^}/p' host/hkelegacy.h >> $@
	sed -n '/^static BOOLEAN fastMutexFallbackAllowed(/,/^}/p' host/hexport.c >> $@
	sed -n '/^typedef VOID (NTAPI \*WH_WORKITEM_ROUTINE)/,/^static NTSTATUS NTAPI ioReportResourceUsageShim/{ /^static NTSTATUS NTAPI ioReportResourceUsageShim/!p; }' host/hkernel.c >> $@
	sed -n '/^static LONG FASTCALL exfi386InterlockedDecrementLong(/,/^}/p' host/hkernel2.c >> $@
	sed -n '/^#define EX_EXCLUSIVE/p; /^static void spinExclusive(/,/^}/p; /^static void spinShared(/,/^}/p; /^static VOID NTAPI exReleaseSpinLockSharedFromDpcLevel/p; /^static ULONG NTAPI exTryConvertSharedSpinLockExclusive(/,/^}/p' host/hkernel2.c >> $@
	sed -n '/^static void hostEventLost(/,/^}/p' host/hmain.c >> $@
	sed -n '/^static KSPIN_LOCK compareTailHost(/,/^}/p' host/hqlock.h >> $@

build/h386rtl_under_test.h: kernel/wdmrtl.c mk/nt.mk | build
	sed -n '/^static uptr lockEnter(/,/^}/p; /^static void lockLeave(/,/^}/p' kernel/wdmrtl.c > $@

build/h600gmutex_test: qa/h600gmutex_test.c host/h600gmutex.h host/hx86stat.h kernel/wkx86interlock.h qa/wkw120_host/ntddk.h build/h600fast_under_test.h build/h386rtl_under_test.h | build
	$(CC) $(H600GMUTEX_FLAGS) -Ibuild -Ihost -Ikernel $< -o $@

.PHONY: h600gmutex-mutations
check: h600gmutex-mutations
h600gmutex-mutations: build/h600fast_under_test.h build/h386rtl_under_test.h | build
	@set -eu; \
	    mutant_dir=$$(mktemp -d build/h600gmutex.XXXXXX); \
	    trap 'rm -f "$$mutant_dir/h600gmutex.h" "$$mutant_dir/wkx86interlock.h" "$$mutant_dir/h600fast_under_test.h" "$$mutant_dir/hx86stat.h" "$$mutant_dir/h386rtl_under_test.h" "$$mutant_dir/test"; rmdir "$$mutant_dir"' EXIT; \
	    mutate() { \
	        header=$${4:-host/h600gmutex.h}; \
	        sed "$$2" "$$header" > "$$mutant_dir/$${header##*/}"; \
	        $(CC) $(H600GMUTEX_FLAGS) -I"$$mutant_dir" -Ibuild -Ihost -Ikernel qa/h600gmutex_test.c -o "$$mutant_dir/test"; \
	        rm -f "$$mutant_dir/$${header##*/}"; \
	        status=0; output=$$("$$mutant_dir/test") || status=$$?; \
	        if [ "$$status" -ne 1 ] || ! printf '%s\n' "$$output" | grep -Fq "$$3"; then \
	            printf '%s\n' "$$output"; echo "MUTATE_$$1: expected test failure, got exit $$status" >&2; exit 1; \
	        fi; \
	        printf 'MUTATE_%s: %s\n' "$$1" "$$output"; \
	    }; \
	    mutate READY 's/ \&\& ops->Try//' 'FAIL !Wh600GuardedReady'; \
	    mutate INIT 's/mutex->Count = 1/mutex->Count = 0/' 'FAIL mutex.Count == 1'; \
	    mutate EVENT 's/SynchronizationEvent, FALSE/NotificationEvent, TRUE/' 'FAIL mutex.Event.Header.Type'; \
	    mutate ACQUIRE 's/ops->Acquire(mutex);/(void)ops; (void)mutex;/' 'FAIL mutex.Count == 0'; \
	    mutate RELEASE 's/ops->Release(mutex);/(void)ops; (void)mutex;/' 'FAIL mutex.Count == 1'; \
	    mutate TRY_BUSY 's/return ops->Try(mutex);/return !ops->Try(mutex);/' 'FAIL !Wh600GuardedTry'; \
	    mutate TRY_FREE 's/return ops->Try(mutex);/(void)ops->Try(mutex); return FALSE;/' 'FAIL Wh600GuardedTry'; \
	    mutate RELEASE_APC 's/ops->Release(mutex);/mutex->OldIrql = PASSIVE_LEVEL; ops->Release(mutex);/' 'FAIL mutex.Count == 1 && !mutex.Owner && irql == APC_LEVEL'; \
	    mutate TRY_SAVED_IRQL 's/return ops->Try(mutex);/return ops->Try(mutex) || (mutex->OldIrql = PASSIVE_LEVEL);/' 'FAIL mutex.OldIrql == APC_LEVEL'; \
	    mutate CONTENTION 's/ops->Acquire(mutex);/if (!mutex->Owner) ops->Acquire(mutex);/' 'FAIL waits == 1'; \
	    mutate CPU_READY 's/cpuCapable \&\&/(void)cpuCapable,/' 'FAIL !Wh600GuardedReady(&ops'; \
	    mutate 386_FLAGS 's/WkCcRestore(flags);/WkCcRestore(flags ^ 0x200UL);/' 'FAIL interruptFlags == 0x246' kernel/wkx86interlock.h; \
	    mutate HOST_CPU 's/WhProcessorCount(NULL))/(WhProcessorCount(NULL), 1))/' 'FAIL !WhInterlockedInit()' build/h600fast_under_test.h; \
	    mutate HOST_ADD 's/return WkX86Add(interlockMode, value, add);/return WkX86FetchAdd(interlockMode, value, add);/' 'FAIL WhInterlockedAdd' build/h600fast_under_test.h; \
	    mutate QUEUE_REFUSE 's/if (!WhInterlockedSupported()) return FALSE;/if (!WhInterlockedSupported() \&\& w->Queued) return FALSE;/' 'FAIL !WhQueueWorkItemEx' build/h600fast_under_test.h; \
	    mutate QUEUE_CLAIM 's/\&w->Queued, 1, 0/\&w->Queued, 0, 0/' '*watchedCount == expectedCount' build/h600fast_under_test.h; \
	    mutate QUEUE_ROLLBACK '/if (object \&\& !WhHoldIoObjectWork/,/return FALSE;/s/WK_XCHG(\&w->Queued, 0)/WK_XCHG(\&w->Queued, 1)/' 'FAIL item.Queued == 0' build/h600fast_under_test.h; \
	    mutate STAT_CARRY 's/old + increment < old/old + increment > old/' 'FAIL statistic.HighPart' host/hx86stat.h; \
	    mutate DEC_FLAGS 's/result == 0 ? 0x4000/result == 0 ? 0/' 'FAIL exfi386InterlockedDecrementLong' build/h600fast_under_test.h; \
	    mutate SPIN_EXCLUSIVE 's/lock, EX_EXCLUSIVE, 0/lock, 1, 0/' 'FAIL spin == (LONG)EX_EXCLUSIVE' build/h600fast_under_test.h; \
	    mutate SPIN_SHARED 's/lock, v + 1, v/lock, v + 2, v/' 'FAIL spin == 1' build/h600fast_under_test.h; \
	    mutate SPIN_RELEASE 's/WhInterlockedFetchAdd(lock, -1)/WhInterlockedFetchAdd(lock, 1)/' 'FAIL spin == 0' build/h600fast_under_test.h; \
	    mutate SPIN_CONVERT '/^static ULONG NTAPI exTryConvertSharedSpinLockExclusive/,/^}/s/lock, EX_EXCLUSIVE, 1/lock, EX_EXCLUSIVE, 0/' 'FAIL exTryConvertSharedSpinLockExclusive' build/h600fast_under_test.h; \
	    mutate LOST_EVENT 's/(volatile LONG \*)value, 1/(volatile LONG *)value, 2/' 'FAIL lost == 0' build/h600fast_under_test.h; \
	    mutate QUEUE_TAIL 's/(LONG)exchange, (LONG)compare/(LONG)compare, (LONG)exchange/' 'FAIL compareTailHost' build/h600fast_under_test.h; \
	    mutate RTL_ACQUIRE 's/(was | 1)/(was | 3)/' 'FAIL bits == 5' build/h386rtl_under_test.h; \
	    mutate RTL_RELEASE 's/(was \& ~1u)/(was \& ~3u)/' 'FAIL bits == 6' build/h386rtl_under_test.h

build/hrundown_test: qa/hrundown_test.c host/hrundown.c host/hrundown.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

CHECK_TESTS += build/hlegacy_test
build/hlegacy_test: qa/hlegacy_test.c host/hkelegacy.h host/hclock.h host/hsuite.h host/hx86stat.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

CHECK_TESTS += build/hsacl_test
build/hsacl_test: qa/hsacl_test.c host/hsacl.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_SELFTESTS += qa/hsecurity_imports_test.py
CHECK_TESTS += build/hsecurity_test
build/hsecurity_test: qa/hsecurity_test.c host/hsdcapture.h host/hsacl.h host/hzwservice.h host/hsynctimer.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

CHECK_TESTS += build/hntversion_test build/hqlock_test
build/hntversion_test: qa/hntversion_test.c host/hntversion.h kernel/wdxpversion.c kernel/wdxpversion.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/hqlock_test: qa/hqlock_test.c host/hqlock.h kernel/wdxpqlock.c kernel/wdxpqlock.h kernel/wkcc.h kernel/wkddk.h qa/vmm_sched_host/ntddk.h | build
	$(CC) -m32 -DWK_XP_QUEUE_HOST_TEST -Iqa/vmm_sched_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

# The host's pure pieces, which image gets its MmProbeAndLockPages among them
# (design record 0033, section 3.10); the routine itself, host/hstrlock.asm,
# is run by build_msvc.py's selftest group under qa/strlock_w32.c on the
# Windows build host.
# The driver host's log formatter (host/hlog.c), DbgPrint's path: its
# conversions and length modifiers, built 32-bit as the host is.
CHECK_TESTS += build/hlog_test
build/hlog_test: qa/hlog_test.c host/hlog.c host/hcov2d.h kernel/wdmfmt.h kernel/wdmdpnt.h kernel/wdmdpfilter.h kernel/wkcc.h host/hmathc.c | build
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 $< host/hmathc.c -o $@

CHECK_TESTS += build/wdmfmt_xp_test
build/wdmfmt_xp_test: qa/wdmfmt_xp_test.c qa/wdmfmt_xp_rows.inc kernel/wdmfmt.h kernel/wkcc.h host/hmathc.c | build
	$(CC) -m32 -fshort-wchar -std=c11 -Wall -Wextra -Werror -O2 $< host/hmathc.c -o $@

# The kernel sscanf_s subset of the WDM 6.00 supplements (record 0086,
# amendment 6), built 32-bit as the x86 images are.
CHECK_TESTS += build/wdmscanf_test
build/wdmscanf_test: qa/wdmscanf_test.c qa/wdmscanf_rows.inc kernel/wdmscanf.h | build
	$(CC) -m32 -std=c99 -Wdeclaration-after-statement -Wall -Wextra -Werror -O2 $< -o $@

# The secure run-time routines and the performance counter library of
# Windows 7's kernel (record 0086, amendment 8), built 32-bit as the x86
# images are and 64-bit as the x64 stubs are.
CHECK_TESTS += build/wdmcrts_test build/wdmcrts64_test
WDMCRTS_DEPS = qa/wdmcrts_test.c kernel/wdmcrts.h kernel/wdmpcw.h kernel/wdmfmt.h kernel/wkcc.h
build/wdmcrts_test: $(WDMCRTS_DEPS) | build
	$(CC) -m32 -std=c99 -Wdeclaration-after-statement -Wall -Wextra -Werror -O2 $< -o $@
build/wdmcrts64_test: $(WDMCRTS_DEPS) | build
	$(CC) -std=c99 -Wdeclaration-after-statement -Wall -Wextra -Werror -O2 $< -o $@

build/hpure_test: qa/hpure_test.c kernel/wkalias.h qa/hpure_io_tests.h host/hsecurityloan.h host/hiopure.h host/hpure.h host/htree.h kernel/wdmpages.h kernel/wdmmodhook.h include/wkdevcap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

CHECK_TESTS += build/hpower_test
build/hpower_test: qa/hpower_test.c host/hpowerpure.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< -o $@

# The deferred start phases of design record 0035.

CHECK_TESTS += build/hdefer_test
build/hdefer_test: qa/hdefer_test.c host/hdefer.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/hhold_test
CHECK_SELFTESTS += qa/hhold_filters_test.py
build/hhold_test: qa/hhold_test.c host/htree.c host/hhold.h host/htree.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< host/htree.c -o $@

CHECK_TESTS += build/hshutdown_test
build/hshutdown_test: qa/hshutdown_test.c host/hshutdown.h host/htree.c host/htree.h include/wkvercap.h include/wkpcipub.h kernel/wkcc.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The affinity pure pieces of design record 0045.
build/haffinity_test: qa/haffinity_test.c host/haffinity.h host/hactive.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The USBD routines of the host's table WhUsbdExports, as the host builds
# them (design record 0024, section 3.6).
CHECK_SELFTESTS += qa/usbd_alias_test.py
build/usbd_legacy_test: qa/usbd_legacy_test.c kernel/usbd_legacy.c kernel/usbd_w7.h kernel/wkddk.h qa/usbd_host/ntddk.h qa/usbd_host/usb.h qa/usbd_host/usbdlib.h | build
	$(CC) -DWK_HOST -Iqa/usbd_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# Windows 7's four usbd.sys routines (kernel/usbd_w7.c) against the cases of
# Windows 7's own file shared with rdc-usb-windows (design record 0089,
# section 3b), using the NT host variant.
CHECK_TESTS += build/usbd_w7_host_test
USBD_W7_TEST_DEPS = qa/usbd_w7_test.c qa/usbd_w7_vectors.h kernel/usbd_w7.c kernel/usbd_w7.h kernel/wkddk.h qa/usbd_host/ntddk.h
build/usbd_w7_host_test: $(USBD_W7_TEST_DEPS) | build
	$(CC) -DWK_HOST -D_DEFAULT_SOURCE -Iqa/usbd_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The vectors of hmath.asm's test against the host's own arithmetic, and
# hmathc.c against the vectors (design record 0028, section 8); the MSVC
# build runs the same test against hmath.asm on the Windows build host.
build/hmath_test: qa/hmath_test.c qa/hmath_chkstk.h host/hmathc.c kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The names of kernel/wdmext.c over the bitmap and cancel-safe queue routines they export.
build/wdmext_test: qa/wdmext_test.c kernel/wdmext.c kernel/bitmap.c kernel/csq.c kernel/wdmext.h kernel/wdmrtl.h include/wdm_bitmap.h include/wdm_csq.h qa/csq_host/wdm.h | build
	$(CC) -Iqa/csq_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The shared services over hooks that make paged memory unreadable under the lock.
CHECK_SELFTESTS += qa/wdmsvc_wmi_alter.py
# Idle detection of both backends (design record 0185, section 1).
CHECK_TESTS += build/wdmidle_test
CHECK_SELFTESTS += qa/wdmidle_alter.py qa/hidle_test.py qa/hpower_teardown_test.py qa/hobjtype_test.py qa/host_raise_test.py qa/wkgaps_judge_test.py
build/wdmidle_test: qa/wdmidle_test.c kernel/wdmpower.c kernel/wdmsvc.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_HOST -DWK_PO_IDLE -Iqa/vmm_wdm_host -pthread $< -o $@
build/wdmsvc_test: qa/wdmsvc_test.c kernel/wdmsvc.c kernel/wdmpower.c kernel/wdmnotify.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h host/h600pure.h host/htree.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -DWK_HOST -DWK_CPU_SERVICE_TEST -Iqa/vmm_wdm_host -pthread $(filter %.c,$^) -o $@

CHECK_TESTS += build/devqueue_test build/devqueue_vmm_test
build/devqueue_vmm_test: DEVQUEUE_TEST_FLAGS = -DTEST_VMM_QUEUE_POLICY
build/devqueue_test build/devqueue_vmm_test: qa/devqueue_test.c kernel/devqueue.c host/hdevqueue.h kernel/vxd_host.h qa/vmm_wdm_host/ntddk.h | build
	$(CC) -DWK_HOST_TEST $(DEVQUEUE_TEST_FLAGS) -Iqa/vmm_wdm_host -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

# MSI4HLPR query and Unicode lookup, design record 0046.
build/hmsihlpr_test: qa/hmsihlpr_test.c host/hmsihlpr.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The hosted unload policy (design record 0047).
build/hunload_test: qa/hunload_test.c host/hunload.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

CHECK_TESTS += build/hfsdpure_test
build/hfsdpure_test: qa/hfsdpure_test.c host/hfsdpure.h qa/vmm_hio_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The hosted probe for roadmap question 20.
CHECK_TESTS += build/rel1_share_test
build/rel1_share_test: qa/rel1_share_test.c qa/rel1_host_probe.c qa/stream_kern_host/ntddk.h | build
	$(CC) -Iqa/stream_kern_host -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

CHECK_TESTS += build/usb_bridge_test
build/usb_bridge_test: qa/usb_bridge_test.c host/husb.c host/husb_urb.c host/husb_comp.c host/hpnp_pdo.c host/htree.c \
    host/husb_bridge.h host/hiso.h host/htree.h kernel/wkcc.h \
    qa/avstream_kern.c qa/stream_kern.c qa/stream_kern_host/ntddk.h qa/stream_kern_host/kern.h \
    qa/usb_bridge_host/bridge.h qa/usb_bridge_host/usb.h qa/usb_bridge_host/usbioctl.h | build
	$(CC) -DWK_HUSB_TEST -DWK_AVSTREAM_TRACE -Iqa/usb_bridge_host -Iqa/stream_kern_host -std=c11 -fshort-wchar \
	    -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

CHECK_TESTS += build/htimer_test
build/htimer_under_test.h: host/hkernel.c | build
	awk '{ sub(/\r$$/, "") } \
	    /^\/\* Periodic timers:/ { copy = 1 } /^typedef struct WH_SYNC_PERIOD/ { copy = 0 } \
	    /^static BOOLEAN NTAPI keSetTimerEx\(.*\);$$/ { copy = 1; one = 1 } \
	    /^static BOOLEAN NTAPI keSetTimerEx\(.*\)$$/ { copy = 1 } /^PVOID WhLegacyTimerInitializer/ { copy = 0 } \
	    copy { print } one && /^}$$/ { copy = 0; one = 0 }' $< > $@

build/htimer_test: qa/htimer_test.c build/htimer_under_test.h host/htimerpure.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -Ibuild $< -o $@

# Inject the second CPU immediately after the non-atomic head read.
CHECK_TESTS += build/hslist_test
build/hslist_under_test.h: host/hkernel2.c | build
	awk '/^\/\* -+ singly linked lists/ { copy = 1 } /^static VOID __fastcall exInterlockedAddLargeStatistic/ { copy = 0 } copy { sub(/\r$$/, ""); print; if (/first = h->Next.Next;/) print "    readHead();" }' $< > $@

build/hslist_bind_under_test.h: host/hkernel2.c | build
	awk '/^static const WH_EXPORT slistFamily/ { copy = 1 } /^\/\* -+ lookaside lists/ { copy = 0 } copy { sub(/\r$$/, ""); print }' $< > $@

build/hslist_test: qa/hslist_test.c build/hslist_under_test.h build/hslist_bind_under_test.h host/hslistpure.h kernel/wdmcpu.h | build
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 -Ibuild -Ihost $< -o $@

# ExIsResourceAcquiredSharedLite widened on NT 3.50 to 4.0 (record 0098).
CHECK_TESTS += build/hres16_test
build/hres16_test: qa/hres16_test.c host/hres16.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# KePulseEvent on NT 3.1 and 3.50 (record 0090, section 3.4).
CHECK_TESTS += build/hdispatcher_test
build/hdispatcher_test: qa/hdispatcher_test.c host/hdispatcher.h qa/vmm_sched_host/ntddk.h | build
	$(CC) -Iqa/vmm_sched_host -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/huuid_test
build/huuid_test: qa/huuid_test.c host/huuid.h kernel/wdmrtl.h kernel/wdxpnls.h kernel/wkcc.h qa/vmm_sched_host/ntddk.h | build
	$(CC) -Iqa/vmm_sched_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/x86interlock_test
build/x86interlock_test: qa/x86interlock_test.c kernel/wkx86interlock.h | build
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -O2 $< -o $@

# WDM 6.00 legacy NT processor, power and miscellaneous contracts.
CHECK_TESTS += build/hcov2a_test
build/hcov2a_test: qa/hcov2a_test.c host/hcov2a.c host/hcov2a.h qa/hcov2a_host.h qa/wkw120_host/ntddk.h \
    host/h600pure.h kernel/wdm600.h kernel/wdmrtl.h kernel/wkcc.h | build
	$(CC) -m32 -DWKW120_ELF_TEST -DWH_COV2_TEST -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# WDM 6.00 legacy NT string, resource and S-list contracts.
CHECK_TESTS += build/hcov2b_test
build/hcov2b_test: qa/hcov2b_test.c host/hcov2b.c host/hcov2b.h qa/hcov2b_host.h qa/wkw120_host/ntddk.h qa/wdm600_host/resource.h \
    host/h600pure.h kernel/wkcc.h | build
	$(CC) -m32 -DWKW120_ELF_TEST -DWH_COV2B_TEST -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# WDM 6.00 legacy NT executive, share access and memory contracts.
CHECK_TESTS += build/hcov2c_test
build/hcov2c_test: qa/hcov2c_test.c host/hcov2c.c host/hcov2c.h qa/hcov2c_host.h qa/wkw120_host/ntddk.h qa/wdm600_host/resource.h \
    host/h600pure.h | build
	$(CC) -m32 -DWKW120_ELF_TEST -DWH_COV2C_TEST -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The critical region count found by watching a thread (record 0194).
CHECK_TESTS += build/hapcfind_test
build/hapcfind_test: qa/hapcfind_test.c host/hapcfind.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The WDM 6.00 names of record 0192.
CHECK_TESTS += build/h600use_test
build/h600use_test: qa/h600use_test.c host/h600use.c host/h600use.h host/hreslist.h host/h600pure.h qa/h600use_host.h qa/wkw120_host/ntddk.h \
    kernel/wdxpversion.h include/wkwdfroute.h | build
	$(CC) -m32 -DWKW120_ELF_TEST -DWH_600USE_TEST -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The WDM 6.00 names of record 0218.
CHECK_TESTS += build/h600more_test
build/h600more_test: qa/h600more_test.c host/h600more.c host/h600more.h host/h600pure.h qa/h600more_host.h qa/wkw120_host/ntddk.h \
    kernel/wkw120downcase.h kernel/wdxpversion.h include/wkwdfroute.h | build
	$(CC) -m32 -DWKW120_ELF_TEST -DWH_600MORE_TEST -std=c11 -Wall -Wextra -Werror -Wno-multichar -O2 $(filter %.c,$^) -o $@

# WDM 6.00 legacy NT debug-print callback admission and rundown.
CHECK_TESTS += build/hcov2d_test
build/hcov2d_test: qa/hcov2d_test.c host/hcov2d.c host/hcov2d.h qa/hcov2d_host.h qa/wkw120_host/ntddk.h | build
	$(CC) -m32 -pthread -DWKW120_ELF_TEST -DWH_COV2D_TEST -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
