# The NT backend: its kernel images (WINWDM.SYS and the W1xx.SYS targets), the
# SDK's NT library, WDMHOST.SYS, their test drivers and their host tests;
# included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/htree_test build/hrundown_test build/hpure_test build/wdmsvc_test build/hmath_test

build/libwinwdm.a: build/bitmap.o build/nt_csq.o build/nt_remove_lock.o build/nt_irp.o build/nt_scsi.o build/nt_dma.o build/nt_interrupt.o
	$(CROSS)ar rcs $@ $^

build/nt_scsi.o: kernel/scsi.c include/wdm_scsi.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

build/nt_dma.o: kernel/dma.c include/wdm_dma.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

build/nt_interrupt.o: kernel/interrupt.c include/wdm_interrupt.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

build/ntdriver.o: kernel/control.c include/protocol.h kernel/queue.h kernel/pci_device.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_csq.o build/nt_queue.o: build/nt_%.o: kernel/%.c include/wdm_csq.h kernel/queue.h include/protocol.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_worker.o: kernel/nt_worker.c kernel/queue.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_remove_lock.o: kernel/remove_lock.c include/wdm_remove_lock.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_irp.o: kernel/irp.c include/wdm_irp.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_pci_bus.o build/nt_pci_device.o: build/nt_%.o: kernel/%.c kernel/pci_device.h include/wdm_remove_lock.h kernel/nt_legacy.h include/protocol.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

$(NT_IMAGES): $$(TARGET_OBJ) build/ntdriver.o build/nt_queue.o build/nt_csq.o build/nt_remove_lock.o build/nt_irp.o build/nt_worker.o build/nt_pci_device.o build/nt_pci_bus.o build/check.o build/bitmap.o build/memory.o
	$(CC32) $(NT_DRIVER_LDFLAGS) -o $@ $^ -lntoskrnl -lhal

build/WKS064.SYS: SCSI_DESCRIPTOR_SIZE = 64
build/WKS076.SYS: SCSI_DESCRIPTOR_SIZE = 76
build/WKS064.SYS build/WKS076.SYS: qa/scsi_registration.c include/wdm_scsi.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_SCSI_DESCRIPTOR_SIZE=$(SCSI_DESCRIPTOR_SIZE) $(NT_DRIVER_LDFLAGS) -o $@ $< -lscsiport

build/WKEDUDMA.SYS: qa/edu_dma.c include/wdm_dma.h build/libwinwdm.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -o $@ $< build/libwinwdm.a -lntoskrnl -lhal

build/WKEDUIRQ.SYS: qa/edu_dma.c qa/edu_interrupt.c include/wdm_interrupt.h include/wdm_dma.h build/libwinwdm.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_EDU_INTERRUPT $(NT_DRIVER_LDFLAGS) -o $@ $(filter %.c,$^) build/libwinwdm.a -lntoskrnl -lhal

build/WKSPCI.SYS: SCSI_PROBE_FLAGS = -DWK_SCSI_PCI
build/WKSCTRL.SYS: SCSI_PROBE_FLAGS = -DWK_SCSI_CONTROL
build/WKSADPT.SYS build/WKSPCI.SYS build/WKSCTRL.SYS: qa/scsi_registration.c include/wdm_scsi.h build/libwinwdm.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_SCSI_DESCRIPTOR_SIZE=80 -DWK_SCSI_ADAPT $(SCSI_PROBE_FLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $< build/libwinwdm.a -lscsiport

build/htree_test: qa/htree_test.c host/htree.c host/htree.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/hrundown_test: qa/hrundown_test.c host/hrundown.c host/hrundown.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/hpure_test: qa/hpure_test.c host/hpure.h kernel/wdmmodhook.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The vectors of hmath.asm's test against the host's own arithmetic, and
# hmathc.c against the vectors (design record 0028, section 8); the MSVC
# build runs the same test against hmath.asm on the Windows build host.
build/hmath_test: qa/hmath_test.c host/hmathc.c kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The shared services over hooks that make paged memory unreadable under the lock.
build/wdmsvc_test: qa/wdmsvc_test.c kernel/wdmsvc.c kernel/wdmnotify.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host -pthread $(filter %.c,$^) -o $@

# WDM driver host: maps unmodified WDM drivers on NT 3.1 - 4.0 and provides
# NTOSKRNL/HAL additions, a PCI Plug and Play manager, PortCls and KS.
HOST_CFLAGS = $(DDK_CFLAGS) -march=i486 -DWK_HOST -include kernel/nt_legacy.h -Wno-cast-function-type -Wno-missing-braces
HOST_SOURCES = host/hmain.c host/hlog.c host/hload.c host/hexport.c host/hdriver.c host/hkernel.c host/hkernel2.c \
    host/hkernel3.c host/hbus.c host/htree.c host/hrundown.c host/hpnp.c host/hdma.c host/hwdm.c host/husb.c host/hksusb.c host/hport.c host/pcadapter.c host/pcmisc.c host/pcport.c host/pcevent.c \
    host/pcmidi.c host/pcwavert.c
HOST_REUSED = kernel/portcls.c kernel/portcls_resources.c kernel/ks_property.c kernel/ks_connect.c \
    kernel/ks_intersection.c kernel/usbd_legacy.c kernel/remove_lock.c kernel/wdmsvc.c kernel/wdmnotify.c kernel/wdmrtl.c
HOST_OBJECTS = $(patsubst host/%.c,build/host/%.o,$(HOST_SOURCES)) \
    $(patsubst kernel/%.c,build/host/k_%.o,$(HOST_REUSED)) build/host/hmath.o build/host/hmathc.o build/ks_memory.o
build/host:
	mkdir -p $@
# The zero-initialized data goes into the image's .data section so that no
# section of WDMHOST.SYS is marked as uninitialized data for NT 3.1's loader.
HOST_BSS = $(CROSS)objcopy --rename-section .bss=.data,alloc,load,contents,data $@
build/host/%.o: host/%.c host/host.h host/htree.h host/hrundown.h host/hpure.h host/pcint.h host/pcwavert.h kernel/nt_legacy.h | build/host
	$(CC32) $(HOST_CFLAGS) -c $< -o $@
	$(HOST_BSS)
build/host/hexport.o build/host/hload.o: host/hmodules.h kernel/wdmmodhook.h
$(HOST_OBJECTS): $(WK_CC_HEADERS)
build/host/k_%.o: kernel/%.c | build/host
	$(CC32) $(HOST_CFLAGS) -c $< -o $@
	$(HOST_BSS)
build/host/hmath.o: host/hmath.S | build/host
	$(CC32) -m32 -c $< -o $@
build/host/hmathc.o: host/hmathc.c | build/host
	$(CC32) -m32 -march=i386 -O2 -ffreestanding -fno-builtin -fno-stack-protector -Wall -Wextra -Werror -c $< -o $@
build/WDMHOST.SYS: $(HOST_OBJECTS)
	$(CC32) $(NT_DRIVER_LDFLAGS) -s -o $@ $^ -lntoskrnl -lhal -lgcc
	$(CC32) $(NT_DRIVER_LDFLAGS) -o $@.dbg $^ -lntoskrnl -lhal -lgcc
	python3 installer/pe_checksum.py $@

# USB function driver for the WINUSB bridge test (QEMU usb-bulkperf, HOSTCTL usbtest).
build/WKUSBT.SYS: qa/usb_test_drv.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl -lusbd
# Plug and Play test driver for the host's device tree (design record 0003): a bus FDO
# with child PDOs, their function driver and a filter (HOSTCTL install wkbus / wkfilt).
build/WKBUS.SYS: qa/bus_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl
# The override of the WDM level (design record 0006, sections 10 and 12): a library and two
# drivers that import it, from one source. The library keeps its exports; its one link
# writes the image and the import library, a grouped target (GNU Make 4.3 and later).
comma := ,
build/WKLVLIB.SYS build/libwklvlib.a &: qa/level_drv.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_LEVEL_LIB $(subst $(comma)--exclude-all-symbols,,$(NT_DRIVER_LDFLAGS)) -shared -Wl,--out-implib,build/libwklvlib.a -s -o build/WKLVLIB.SYS $< -lntoskrnl
build/WKLVLA.SYS build/WKLVLB.SYS: build/WKLVL%.SYS: qa/level_drv.c build/libwklvlib.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_LEVEL_NAME='"$*"' $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwklvlib.a -lntoskrnl -lusbd
