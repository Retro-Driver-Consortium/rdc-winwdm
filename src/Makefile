# The kernel images (WINWDM.SYS and the W1xx.SYS targets, WINWDM.386 and the
# W1xx.386 targets, WDMHOST.SYS, the class modules), the SDK's libraries and
# the test drivers are built by installer/build_msvc.py with MSVC 6.0 and the
# DDKs on a Windows build host, which writes them into build/ (design record
# 0028, step 7). Make builds none of them: it takes them from build/, and a
# missing one stops it with a message naming the script (MSVC_IMAGES below).
# The i686 MinGW-w64 cross compiler is kept for one compile-only check that
# builds no image, mk/ndis.mk's layouts (record 0028, question 215).
CC32 ?= i686-w64-mingw32-gcc
DRIVER_CFLAGS = -m32 -march=i386 -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-ident -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Iinclude
NASM ?= nasm

# The build is this file and one fragment per part of the work under mk/,
# included below in a fixed order; each part keeps its rules, its images and
# its host tests (CHECK_TESTS, CHECK_SELFTESTS) in its own fragment, so that
# work on one part edits that fragment and not another's. This file holds
# what the parts share: the tool and flag settings, the kernel images' names,
# the rule that stops on an image build_msvc.py has not written, the host
# tests of the shared libraries and the check target.
#   mk/ref.mk   the class modules (PORTCLS.SYS, KS.SYS, USBD.SYS), their test drivers and test
#   mk/nt.mk    the NT backend's images, the SDK's NT library, WDMHOST.SYS, their test drivers and tests
#   mk/v95.mk   the VMM backend's images, its stage-2 modules, their test drivers and tests
#   mk/w3x.mk   the VMM backend on Windows 3.x (empty so far)
#   mk/w120.mk  the WDM level surface drivers and the surface script's check
#   mk/ndis.mk  the NDIS 5 host and its translators (empty so far)
#   mk/bld.mk   the SDK, the package and the media
#   mk/gui.mk   the Win16 and Win32 programs built with Open Watcom

.PHONY: all kernel sdk check fsdiag kitload kitload-check pldrprobe pldrprobe-check
all: kernel
TARGET_IDS = 100 105 110 120 130
NT_IMAGES = build/WINWDM.SYS $(foreach v,$(TARGET_IDS),build/W$(v).SYS)
VMM_IMAGES = build/WINWDM.386 $(foreach v,$(TARGET_IDS),build/W$(v).386)
kernel: $(NT_IMAGES) $(VMM_IMAGES)

build:
	mkdir -p $@

# Every image build_msvc.py writes that a rule here or in a fragment names;
# each fragment adds its own.
MSVC_IMAGES = $(NT_IMAGES) $(VMM_IMAGES)

# The host tests of the libraries the parts share, run first by check.
CHECK_TESTS = build/bitmap_test build/csq_test build/remove_test build/vmm_remove_test build/resident_test build/dma_test build/wkseh_test build/wkseh_disp_test
# The scripts whose own cases check runs, each as "python3 <script> selftest".
CHECK_SELFTESTS =

build/dma_test: qa/dma_test.c kernel/dma.c include/wdm_dma.h qa/dma_host/ntddk.h | build
	$(CC) -Iqa/dma_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# Shared IRP reuse and the NT 3.x host's native allocation wrappers.
CHECK_TESTS += build/irp_test
build/irp_resolver.h: qa/hwdm_test.py host/hexport.c host/hwdm.c | build
	python3 -B $< --irp-resolver-source > $@.tmp && mv $@.tmp $@
build/irp_test: qa/irp_test.c kernel/irp.c host/hirp.c host/hirp.h kernel/nt_legacy.h \
    include/wdm_irp.h qa/units_host/ntddk.h build/irp_resolver.h | build
	$(CC) -D_NTDDK_ -DWK_AVS_TEST -include qa/units_host/ntddk.h -Iqa/units_host -Iinclude -Ibuild \
	    -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/vmm_remove_test: REMOVE_TARGET = -DWK_VMM
build/remove_test build/vmm_remove_test: qa/remove_lock_test.c kernel/remove_lock.c kernel/wdremovedbg.c kernel/vmm_event.h kernel/wdremovedbg.h include/wdm_remove_lock.h qa/remove_host/wdm.h | build
	$(CC) $(REMOVE_TARGET) -DWK_REMOVE_LOCK_TEST -Iqa/remove_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/resident_test: qa/resident_test.c kernel/resident.c kernel/target.c include/wdm_target.h kernel/resident.h qa/resident_host/wdm.h | build
	$(CC) -Iqa/resident_host -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/csq_test: qa/csq_test.c kernel/csq.c include/wdm_csq.h qa/csq_host/wdm.h | build
	$(CC) -Iqa/csq_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

# The compiler's handlers for __try, which WDMHOST.SYS and WINWDM.386 share
# (design record 0007, section 5); wkseh.asm's part stubbed by the test.
build/wkseh_test: qa/wkseh_test.c kernel/wkseh.c kernel/wkseh.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
# The dispatcher and the unwinding of the VMM backend (record 0007, step 5).
build/wkseh_disp_test: qa/wkseh_disp_test.c kernel/wkseh_disp.c kernel/wkseh_disp.h kernel/wkseh.h | build
	$(CC) -DWK_HOST_TEST -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/bitmap_test: qa/bitmap_test.c kernel/bitmap.c kernel/check.c include/wdm_bitmap.h | build
	$(CC) -Iinclude -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The compiler forms and the later DDKs' names (design record 0028, sections
# 4.4 and 6), which the host tests below compile.
WK_CC_HEADERS = kernel/wkcc.h kernel/wkddk.h
build/remove_test build/vmm_remove_test: $(WK_CC_HEADERS)

include mk/ref.mk mk/nt.mk mk/v95.mk mk/w3x.mk mk/w120.mk mk/ndis.mk mk/bld.mk mk/gui.mk mk/wpa.mk mk/wpaprog.mk mk/wpaport.mk
include mk/wpavxd.mk
include mk/wkwltest.mk
include mk/kmdf.mk
include mk/wkwdfx.mk
include mk/kmdfldr.mk
include qa/portcls_lifetime.mk
include mk/infconv.mk

# The Route C host test includes the WDF table with host import stand-ins.
build/wkn6load_test: qa/wkn6load_host.h ndis/wkn6wdf.c

# The images build_msvc.py writes: none is made here. A missing one stops the
# build; its file is not touched, so that a stale image is never taken.
$(MSVC_IMAGES):
	@echo "$@ is missing: build it with src/installer/build_msvc.py on the Windows build host and copy its build folder here (README.md, Build on Linux)" >&2; exit 1

# FxDpc::Cancel's own body, cut from Microsoft's fxdpc.cpp, over a fake kernel
# with the port's KeRemoveQueueDpc of rdckmdfdpc.h (record 0101): a waiting
# cancel waits for a DPC the NT 5 kernels answered TRUE for while it ran
# elsewhere. The copy without the port's macro must fail it.
CHECK_TESTS += build/kmdf_dpc_cancel_test
build/kmdf_dpc_cancel.h: kmdf/upstream/src/framework/kmdf/src/core/fxdpc.cpp | build
	test "$$(grep -c 'KeRemoveQueueDpc' $<)" -eq 1
	awk '{ sub(/\r$$/, "") } /^FxDpc::Cancel\(/ { copy = 1; print "static BOOLEAN UpstreamCancel("; next } \
	    copy { print } copy && /^}/ { exit }' $< > $@.part
	grep -q 'KeRemoveQueueDpc(GetDpcPtr())' $@.part
	mv $@.part $@
build/kmdf_dpc_cancel_test: qa/kmdf_dpc_cancel_test.c build/kmdf_dpc_cancel.h kmdf/port/rdckmdfdpc.c kmdf/port/rdckmdfdpc.h | build
	$(CC) -Ibuild -std=c11 -Wall -Wextra -Werror -O2 -DBASELINE $< -o build/kmdf_dpc_cancel_baseline
	./build/kmdf_dpc_cancel_baseline > build/kmdf_dpc_cancel_baseline.log 2>&1 || true
	grep -q 'dpc.Runs == 1 && !dpc.Held && flushes == 1' build/kmdf_dpc_cancel_baseline.log
	$(CC) -Ibuild -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# Compile the framework's USB request default for both KMDF image types.
CHECK_TESTS += build/kmdf_usb_default_test
build/kmdf_usb_default.h: kmdf/upstream/src/framework/shared/targets/usb/fxusbdevice.cpp | build
	awk '{ sub(/\r$$/, "") } /^FxUsbDevice::GetDefaultMaxTransferSize\(/ { found = 1 } \
	    found && /^{$$/ { copy = 1; print "static ULONG TransferSize(void)" } \
	    copy { print } copy && /^}/ { exit }' $< > $@.part
	test -s $@.part
	mv $@.part $@
build/kmdf_usb_default_test: qa/kmdf_usb_default_test.c build/kmdf_usb_default.h kmdf/port/rdckmdfusb.h | build
	$(CC) -Ibuild -Ikmdf/port -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_SELFTESTS += qa/kmdf_98_imports_test.py
# Setup's own KMDF cold payload on 98 SE and Me (design record 0146).
CHECK_SELFTESTS += qa/kmdf98_payload_test.py
# The system-thread join guest probe (design record 0137): source, import list and build group agree.
CHECK_SELFTESTS += qa/wkthwait_check.py
# Check the Win32 programs against their own C run time.
CHECK_SELFTESTS += qa/rt_calls_test.py
CHECK_SELFTESTS += qa/wifi95/test_lifecycle.py qa/wifi95/test_key_gate.py

# Every part's host tests in the order the fragments add them, then the
# scripts' own cases; the first to fail stops the check.
check: $(CHECK_TESTS)
	for t in $(CHECK_TESTS); do ./$$t || exit 1; done
	for s in $(CHECK_SELFTESTS); do python3 $$s selftest || exit 1; done
