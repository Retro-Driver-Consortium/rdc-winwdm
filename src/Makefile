CROSS ?= i686-w64-mingw32-
CC32 ?= $(CROSS)gcc
DRIVER_CFLAGS = -m32 -march=i386 -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-ident -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Iinclude
NT_DRIVER_LDFLAGS = -nostdlib -Wl,--subsystem,native:3.10,--major-os-version,3,--minor-os-version,10,--entry,_DriverEntry@8,--image-base,0x10000,--section-alignment,4096,--file-alignment,4096,--enable-reloc-section,--disable-auto-import,--disable-dynamicbase,--disable-nxcompat,--exclude-all-symbols,--no-insert-timestamp
DDK_INCLUDE ?= /usr/i686-w64-mingw32/include/ddk
JWLINK ?= jwlink
NASM ?= nasm

# The build is this file and one fragment per part of the work under mk/,
# included below in a fixed order; each part keeps its rules, its images and
# its host tests (CHECK_TESTS, CHECK_SELFTESTS) in its own fragment, so that
# work on one part edits that fragment and not another's. This file holds
# what the parts share: the tool and flag settings, the kernel images' names
# and targets, the objects more than one part links, the resident section
# rule, the host tests of the shared libraries and the check target.
#   mk/ref.mk   the class modules (PORTCLS.SYS, KS.SYS, USBD.SYS), their test drivers and test
#   mk/nt.mk    the NT backend's images, the SDK's NT library, WDMHOST.SYS, their test drivers and tests
#   mk/v95.mk   the VMM backend's images, its stage-2 modules, their test drivers and tests
#   mk/w3x.mk   the VMM backend on Windows 3.x (empty so far)
#   mk/w120.mk  the WDM level surface drivers and the surface script's check
#   mk/ndis.mk  the NDIS 5 host and its translators (empty so far)
#   mk/bld.mk   the SDK, the package and the media
#   mk/gui.mk   the Win16 and Win32 programs built with Open Watcom

.PHONY: all kernel sdk check fsdiag kitload kitload-check
all: kernel
TARGET_IDS = 100 105 110 120 130
NT_IMAGES = build/WINWDM.SYS $(foreach v,$(TARGET_IDS),build/W$(v).SYS)
VMM_IMAGES = build/WINWDM.386 $(foreach v,$(TARGET_IDS),build/W$(v).386)
kernel: $(NT_IMAGES) $(VMM_IMAGES)
build/WINWDM.SYS build/WINWDM.386: TARGET_OBJ = build/target600.o
$(foreach v,$(TARGET_IDS),$(eval build/W$(v).SYS build/W$(v).386: TARGET_OBJ = build/target$(v).o))

build/target%.o: kernel/target.c include/wdm_target.h include/protocol.h | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_TARGET_INDEX=WK_INDEX_$* -c $< -o $@

build:
	mkdir -p $@

build/bitmap.o: kernel/bitmap.c include/wdm_bitmap.h | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/check.o: kernel/check.c include/wdm_bitmap.h | build
	$(CC32) $(VMM_CFLAGS) -DWK_NATIVE_TYPES -c $< -o $@

# MinGW-w64 v12's power stack union uses a second spelling for NTDDI_VISTA.
DDK_CFLAGS = $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -D_WIN32_WINNT=0x0500 -DNTDDI_VERSION=0x05000000 -DNTDDI_WINVISTA=NTDDI_VISTA
NT_CFLAGS = $(DDK_CFLAGS) -include kernel/nt_legacy.h

build/memory.o: kernel/memory.c | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/ks_memory.o: kernel/memory.c | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_LOCAL_MEMSET -c $< -o $@

VMM_CFLAGS = $(DDK_CFLAGS) -D_NTOSKRNL_ -D_NTSYSTEM_ -D_NTHALDLL_ -DWK_VMM

build/nt_queue.o build/vxd_queue.o: include/wdm_remove_lock.h include/wdm_irp.h
build/nt_pci_bus.o build/vxd_pci_bus.o: kernel/queue.h
build/ntdriver.o build/vxd_control.o build/vxd_resident.o build/nt_queue.o build/vxd_queue.o: include/wdm_target.h

# A Windows 3.x VxD keeps the control procedure and its live state together.
# Preserve section-relative COFF fixups while laying out the resident object.
build/%.res.o: build/%.o
	$(CROSS)objcopy --rename-section '.rdata=.text$$const,alloc,load,code,contents' \
	    --rename-section '.bss=.text$$state,alloc,load,code,contents' \
	    --rename-section '.data=.text$$data,alloc,load,code,contents' $< $@

.SECONDEXPANSION:

# The host tests of the libraries the parts share, run first by check.
CHECK_TESTS = build/bitmap_test build/csq_test build/remove_test build/vmm_remove_test build/resident_test build/dma_test
# The scripts whose own cases check runs, each as "python3 <script> selftest".
CHECK_SELFTESTS =

build/dma_test: qa/dma_test.c kernel/dma.c include/wdm_dma.h qa/dma_host/ntddk.h | build
	$(CC) -Iqa/dma_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/vmm_remove_test: REMOVE_TARGET = -DWK_VMM
build/remove_test build/vmm_remove_test: qa/remove_lock_test.c kernel/remove_lock.c kernel/vmm_event.h include/wdm_remove_lock.h qa/remove_host/wdm.h | build
	$(CC) $(REMOVE_TARGET) -Iqa/remove_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/resident_test: qa/resident_test.c kernel/resident.c kernel/target.c include/wdm_target.h kernel/resident.h qa/resident_host/wdm.h | build
	$(CC) -Iqa/resident_host -Ikernel -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/csq_test: qa/csq_test.c kernel/csq.c include/wdm_csq.h qa/csq_host/wdm.h | build
	$(CC) -Iqa/csq_host -Iinclude -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/bitmap_test: qa/bitmap_test.c kernel/bitmap.c kernel/check.c include/wdm_bitmap.h | build
	$(CC) -Iinclude -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The compiler forms and the later DDKs' names (design record 0028, sections
# 4.4 and 6), which nt_legacy.h, queue.h, portcls_x86.h and the files below
# include: every object and host test that reads them.
WK_CC_HEADERS = kernel/wkcc.h kernel/wkddk.h
build/ntdriver.o build/vxd_control.o build/nt_queue.o build/vxd_queue.o build/nt_csq.o build/vxd_csq.o     build/nt_worker.o build/vxd_worker.o build/nt_remove_lock.o build/vxd_remove_lock.o build/nt_irp.o     build/nt_pci_bus.o build/vxd_pci_bus.o build/nt_pci_device.o build/vxd_pci_device.o build/vxd_io.o     build/vxd2_sync.o build/memory.o build/ks_memory.o build/remove_test build/vmm_remove_test: $(WK_CC_HEADERS)

include mk/ref.mk mk/nt.mk mk/v95.mk mk/w3x.mk mk/w120.mk mk/ndis.mk mk/bld.mk mk/gui.mk

# Every part's host tests in the order the fragments add them, then the
# scripts' own cases; the first to fail stops the check.
check: $(CHECK_TESTS)
	for t in $(CHECK_TESTS); do ./$$t || exit 1; done
	for s in $(CHECK_SELFTESTS); do python3 $$s selftest || exit 1; done
