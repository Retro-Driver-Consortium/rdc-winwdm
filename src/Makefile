CROSS ?= i686-w64-mingw32-
CC32 ?= $(CROSS)gcc
DRIVER_CFLAGS = -m32 -march=i386 -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-ident -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Iinclude
NT_DRIVER_LDFLAGS = -nostdlib -Wl,--subsystem,native:3.10,--major-os-version,3,--minor-os-version,10,--entry,_DriverEntry@8,--image-base,0x10000,--section-alignment,4096,--file-alignment,4096,--enable-reloc-section,--disable-auto-import,--disable-dynamicbase,--disable-nxcompat,--exclude-all-symbols,--no-insert-timestamp
DDK_INCLUDE ?= /usr/i686-w64-mingw32/include/ddk
JWLINK ?= jwlink
NASM ?= nasm

.PHONY: all kernel sdk check fsdiag
all: kernel
TARGET_IDS = 100 105 110 120 130
NT_IMAGES = build/WINWDM.SYS $(foreach v,$(TARGET_IDS),build/W$(v).SYS)
VMM_IMAGES = build/WINWDM.386 $(foreach v,$(TARGET_IDS),build/W$(v).386)
kernel: $(NT_IMAGES) $(VMM_IMAGES)
build/WINWDM.SYS build/WINWDM.386: TARGET_OBJ = build/target600.o
$(foreach v,$(TARGET_IDS),$(eval build/W$(v).SYS build/W$(v).386: TARGET_OBJ = build/target$(v).o))

build/target%.o: kernel/target.c include/wdm_target.h include/protocol.h | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_TARGET_INDEX=WK_INDEX_$* -c $< -o $@
sdk: build/libwinwdm.a build/libwinwdm-vmm.a

build/libwinwdm.a: build/bitmap.o build/nt_csq.o build/nt_remove_lock.o build/nt_irp.o build/nt_scsi.o build/nt_dma.o build/nt_interrupt.o
	$(CROSS)ar rcs $@ $^

build/nt_scsi.o: kernel/scsi.c include/wdm_scsi.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

build/nt_dma.o: kernel/dma.c include/wdm_dma.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

build/nt_interrupt.o: kernel/interrupt.c include/wdm_interrupt.h | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -c $< -o $@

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

build/libwinwdm-vmm.a: build/bitmap.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o
	$(CROSS)ar rcs $@ $^

build:
	mkdir -p $@

build/bitmap.o: kernel/bitmap.c include/wdm_bitmap.h | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/check.o: kernel/check.c include/wdm_bitmap.h | build
	$(CC32) $(VMM_CFLAGS) -DWK_NATIVE_TYPES -c $< -o $@

# MinGW-w64 v12's power stack union uses a second spelling for NTDDI_VISTA.
DDK_CFLAGS = $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -D_WIN32_WINNT=0x0500 -DNTDDI_VERSION=0x05000000 -DNTDDI_WINVISTA=NTDDI_VISTA
NT_CFLAGS = $(DDK_CFLAGS) -include kernel/nt_legacy.h
build/ntdriver.o: kernel/control.c include/protocol.h kernel/queue.h kernel/pci_device.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/memory.o: kernel/memory.c | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/ks_memory.o: kernel/memory.c | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_LOCAL_MEMSET -c $< -o $@

VMM_CFLAGS = $(DDK_CFLAGS) -D_NTOSKRNL_ -D_NTSYSTEM_ -D_NTHALDLL_ -DWK_VMM

build/vxd_io.o: kernel/vxd_io.c include/protocol.h include/wdm_remove_lock.h kernel/queue.h kernel/resident.h kernel/vmm_event.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_control.o: kernel/control.c include/protocol.h kernel/queue.h kernel/pci_device.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/nt_csq.o build/nt_queue.o: build/nt_%.o: kernel/%.c include/wdm_csq.h kernel/queue.h include/protocol.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_worker.o: kernel/nt_worker.c kernel/queue.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/nt_queue.o build/vxd_queue.o: include/wdm_remove_lock.h include/wdm_irp.h
build/nt_pci_bus.o build/vxd_pci_bus.o: kernel/queue.h

build/nt_remove_lock.o: kernel/remove_lock.c include/wdm_remove_lock.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/vxd_remove_lock.o: kernel/remove_lock.c include/wdm_remove_lock.h kernel/vmm_event.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/nt_irp.o: kernel/irp.c include/wdm_irp.h kernel/nt_legacy.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/vxd_irp.o: kernel/irp.c include/wdm_irp.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_resident.o: kernel/resident.c kernel/resident.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_queue.o build/vxd_csq.o: build/vxd_%.o: kernel/%.c include/wdm_csq.h kernel/queue.h include/protocol.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_worker.o: kernel/vxd_worker.c kernel/queue.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_loader.o: kernel/vxd_loader.c include/protocol.h kernel/resident.h kernel/vxd_host.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd_hmathc.o: host/hmathc.c | build
	$(CC32) $(DRIVER_CFLAGS) -c $< -o $@

build/nt_pci_bus.o build/nt_pci_device.o: build/nt_%.o: kernel/%.c kernel/pci_device.h include/wdm_remove_lock.h kernel/nt_legacy.h include/protocol.h | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/vxd_pci_bus.o build/vxd_pci_device.o: build/vxd_%.o: kernel/%.c kernel/pci_device.h include/wdm_remove_lock.h include/protocol.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@

build/vxd.obj: kernel/vxd.asm | build
	$(NASM) -f win32 $< -o $@

# A Windows 3.x VxD keeps the control procedure and its live state together.
# Preserve section-relative COFF fixups while laying out the resident object.
build/%.res.o: build/%.o
	$(CROSS)objcopy --rename-section '.rdata=.text$$const,alloc,load,code,contents' \
	    --rename-section '.bss=.text$$state,alloc,load,code,contents' \
	    --rename-section '.data=.text$$data,alloc,load,code,contents' $< $@

.SECONDEXPANSION:
$(VMM_IMAGES): $$(TARGET_OBJ) build/vxd.obj build/vxd_io.res.o build/vxd_control.res.o build/vxd_queue.res.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o build/vxd_resident.res.o build/vxd_worker.res.o build/vxd_loader.res.o build/host/hmath.res.o build/vxd_hmathc.res.o build/vxd_pci_device.res.o build/vxd_pci_bus.res.o build/check.o build/bitmap.o build/memory.o $$(VMM2_OBJECTS) kernel/vxd.lnk
	$(JWLINK) @kernel/vxd.lnk name $@ option map=$(basename $@).map file $(TARGET_OBJ)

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

build/WKPCINT.SYS: qa/edu_dma.c qa/edu_interrupt.c qa/portcls_interrupt.c kernel/portcls_x86.h include/wdm_interrupt.h include/wdm_dma.h build/libwinwdm.a build/libportcls-legacy.a | build
	$(CC32) $(DDK_CFLAGS) -DWK_EDU_INTERRUPT -DWK_EDU_PORTCLS $(NT_DRIVER_LDFLAGS) -o $@ $(filter %.c,$^) build/libwinwdm.a build/libportcls-legacy.a -lntoskrnl -lhal

build/ks_intersection_test.o: qa/ks_intersection_test.c | build
	$(CC32) $(NT_CFLAGS) -c $< -o $@

build/ks_pin_test.o: qa/ks_pin_io.c qa/ks_pin_test.h kernel/nt_legacy.h | build
	$(CC32) $(DDK_CFLAGS) -c $< -o $@

build/WKKS.SYS: qa/ks_property_test.c build/ks_intersection_test.o build/ks_pin_test.o build/libks-legacy.a build/ks_memory.o | build
	$(CC32) $(NT_CFLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $^ -lntoskrnl -lhal

build/WKSPCI.SYS: SCSI_PROBE_FLAGS = -DWK_SCSI_PCI
build/WKSCTRL.SYS: SCSI_PROBE_FLAGS = -DWK_SCSI_CONTROL
build/WKSADPT.SYS build/WKSPCI.SYS build/WKSCTRL.SYS: qa/scsi_registration.c include/wdm_scsi.h build/libwinwdm.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_SCSI_DESCRIPTOR_SIZE=80 -DWK_SCSI_ADAPT $(SCSI_PROBE_FLAGS) $(NT_DRIVER_LDFLAGS) -o $@ $< build/libwinwdm.a -lscsiport

.PHONY: package
package: kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/FEAUDIO/QEMUAUD.INF \
    build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE
	python3 installer/build_gui.py
	mkdir -p build/DESKTOP
	makensis -V2 installer/desktop.nsi

# The stage-2 host tests (docs/design/0004-vmm-stage-2.md, section 5).
VMM2_TESTS = build/vmm_sched_test build/vmm_reg_test build/vmm_mem_test build/vmm_pci_test build/vmm_dma_test build/vmm_obj_test build/vmm_hio_test build/vmm_irq_test build/vmm_pnp_test build/vmm_pnplife_test build/vmm_wdm_test build/wdmrtl_test build/vmm_seh_test
check: build/bitmap_test build/csq_test build/remove_test build/vmm_remove_test build/resident_test build/dma_test build/portcls_dispatch_test \
    build/htree_test build/hrundown_test build/hpure_test build/wdmsvc_test $(VMM2_TESTS)
	./build/bitmap_test
	./build/csq_test
	./build/remove_test
	./build/vmm_remove_test
	./build/resident_test
	./build/dma_test
	./build/portcls_dispatch_test
	./build/htree_test
	./build/hrundown_test
	./build/hpure_test
	./build/wdmsvc_test
	for t in $(VMM2_TESTS); do ./$$t || exit 1; done
	python3 qa/wdm_level_surface.py selftest

# Stage 2 of the VMM backend (docs/design/0004-vmm-stage-2.md): the services
# hosted WDM drivers import, each module built for the VxD and tested on the
# build host against a stand-in platform of its own test's.
VMM2_MODULES = sched obj hio mem pci dma reg irq pnp pnpid seh plat wdm
VMM2_OBJECTS = $(patsubst %,build/vxd2_%.res.o,$(VMM2_MODULES)) build/vxd_wdmsvc.res.o build/vxd_wdmnotify.res.o build/vxd_wdmrtl.res.o build/vxd2_platasm.obj
build/vxd_wdmrtl.o: kernel/wdmrtl.c kernel/wdmrtl.h | build
	$(CC32) $(DRIVER_CFLAGS) -DWK_VMM -c $< -o $@
build/vxd_wdmsvc.o build/vxd_wdmnotify.o: build/vxd_%.o: kernel/%.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@
build/vxd2_seh.o build/vxd2_pnp.o build/vxd_loader.o: kernel/vxd_seh.h
build/vxd2_wdm.o build/vxd2_pnp.o build/vxd_loader.o: kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h
build/vxd2_%.o: kernel/vxd_%.c kernel/vxd_host.h kernel/vxd_vmm.h kernel/vxd_pnp.h | build
	$(CC32) $(VMM_CFLAGS) -c $< -o $@
build/vxd2_platasm.obj: kernel/vxd_plat.asm | build
	$(NASM) -f win32 $< -o $@

# The FS readings (docs/design/0007): WINWDM.386 with the VMM entry counters of
# vxd_plat.asm and the lines that report them, built only with WK_FS_COUNT. The
# option is off in every other target; the objects and the image go in
# build/fsdiag, so that a release build never takes them.
fsdiag: build/fsdiag/WINWDM.386
build/fsdiag:
	mkdir -p $@
build/fsdiag/vxd2_plat.o: kernel/vxd_plat.c kernel/vxd_host.h kernel/vxd_vmm.h kernel/vxd_pnp.h | build/fsdiag
	$(CC32) $(VMM_CFLAGS) -DWK_FS_COUNT -c $< -o $@
build/fsdiag/vxd2_platasm.obj: kernel/vxd_plat.asm | build/fsdiag
	$(NASM) -f win32 -dWK_FS_COUNT $< -o $@
build/fsdiag/vxd.lnk: kernel/vxd.lnk | build/fsdiag
	sed -e 's#build/vxd2_plat\.res\.o#build/fsdiag/vxd2_plat.res.o#' -e 's#build/vxd2_platasm\.obj#build/fsdiag/vxd2_platasm.obj#' $< > $@
build/fsdiag/WINWDM.386: build/target600.o build/vxd.obj build/vxd_io.res.o build/vxd_control.res.o build/vxd_queue.res.o build/vxd_csq.res.o build/vxd_remove_lock.res.o build/vxd_irp.res.o build/vxd_resident.res.o build/vxd_worker.res.o build/vxd_loader.res.o build/host/hmath.res.o build/vxd_hmathc.res.o build/vxd_pci_device.res.o build/vxd_pci_bus.res.o build/check.o build/bitmap.o build/memory.o $(filter-out build/vxd2_plat.res.o build/vxd2_platasm.obj,$(VMM2_OBJECTS)) build/fsdiag/vxd2_plat.res.o build/fsdiag/vxd2_platasm.obj build/fsdiag/vxd.lnk
	$(JWLINK) @build/fsdiag/vxd.lnk name $@ option map=$(basename $@).map file build/target600.o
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
build/vmm_pnplife_test: qa/vmm_pnplife_test.c kernel/vxd_pnp.c kernel/vxd_seh.c kernel/wdmnotify.c kernel/vxd_pnpid.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_pnp.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnplife_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnplife_host $(filter %.c,$^) -o $@
build/vmm_wdm_test: qa/vmm_wdm_test.c kernel/vxd_wdm.c kernel/wdmsvc.c kernel/vxd_hio.c kernel/vxd_sched.c kernel/vxd_obj.c host/hmathc.c kernel/vxd_host.h kernel/wdmsvc.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host $(filter %.c,$^) -o $@
build/wdmrtl_test: qa/wdmrtl_test.c kernel/wdmrtl.c host/hmathc.c kernel/wdmrtl.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@
build/vmm_pnp_test: qa/vmm_pnp_test.c kernel/vxd_pnpid.c kernel/vxd_pnp.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_pnp_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_pnp_host $(filter %.c,$^) -o $@

build/vmm_seh_test: qa/vmm_seh_test.c kernel/vxd_seh.c kernel/vxd_seh.h | build
	$(VMM2_HOST_CC) $(filter %.c,$^) -o $@

build/htree_test: qa/htree_test.c host/htree.c host/htree.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/hrundown_test: qa/hrundown_test.c host/hrundown.c host/hrundown.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

build/hpure_test: qa/hpure_test.c host/hpure.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The shared services over hooks that make paged memory unreadable under the lock.
build/wdmsvc_test: qa/wdmsvc_test.c kernel/wdmsvc.c kernel/wdmnotify.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host -pthread $(filter %.c,$^) -o $@

build/portcls_dispatch_test: qa/portcls_dispatch_test.c kernel/portcls_dispatch.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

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

.PHONY: media
media: package
	sh installer/mkmedia.sh

build/KITCHK.EXE: qa/guest_check.c include/protocol.h include/wdm_target.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -i=include -fo=build/guest_check.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/guest_check.obj

build/UNTEST.EXE: qa/desktop_remove.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/desktop_remove.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/desktop_remove.obj

build/ntdriver.o build/vxd_control.o build/vxd_resident.o build/nt_queue.o build/vxd_queue.o: include/wdm_target.h

build/PMCHECK.EXE: qa/program_manager_check.c include/wdm_target.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -i=include -fo=build/program_manager_check.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/program_manager_check.obj

build/HDALOAD.EXE: qa/wdmhda_load.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/wdmhda_load.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/wdmhda_load.obj

build/W9DEVS.EXE: qa/win9x_devices.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/win9x_devices.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/win9x_devices.obj

build/ICHWAVE.EXE: qa/ich_wave.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/ich_wave.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/ich_wave.obj library winmm

build/PCTEST.EXE: qa/portcls_service.c qa/ks_pin_test.h | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/portcls_service.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/portcls_service.obj

build/VENDTEST.EXE: qa/vendor_lifecycle.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/vendor_lifecycle.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/vendor_lifecycle.obj

build/NTCHECK.EXE: qa/native_controls.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/native_controls.obj $<
	wlink system nt_win option quiet runtime windows=3.10 name $@ file build/native_controls.obj

build/W16CHECK.EXE: qa/win16_target_check.c gui/probe.c gui/target.c gui/kit.h include/protocol.h include/wdm_target.h | build
	mkdir -p build/w16check
	cd build/w16check && for source in $(addprefix ../../,$(filter %.c,$^)); do \
	    stem=$${source##*/}; \
	    INCLUDE="$(WATCOM)/h/win:$(WATCOM)/h" wcc -zq -bt=windows -ml -zw -2 -i=../../include -i=../../gui -fo="$${stem%.c}.obj" "$$source" || exit 1; \
	done
	cd build/w16check && wlink system windows option quiet,stack=16000,version=3.0 name ../W16CHECK.EXE file win16_target_check.obj,probe.obj,target.obj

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

build/HOSTCTL.EXE: qa/hostctl.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/hostctl.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/hostctl.obj library advapi32

# WinMM wave driver (user mode) that plays and records through the host.
build/WDMWAVE.DLL: mmdrv/wdmwave.c mmdrv/wdmwave.lnk | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -bd -3r -ox -wx -we -fo=build/wdmwave.obj $<
	wlink @mmdrv/wdmwave.lnk name $@ file build/wdmwave.obj
	python3 installer/pe_checksum.py $@

# PE loader of the VMM backend: a test driver image and its Win32 client.
build/WKLOADT.SYS: qa/vmm_load_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl
# USB function driver for the WINUSB bridge test (QEMU usb-bulkperf, HOSTCTL usbtest).
build/WKUSBT.SYS: qa/usb_test_drv.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl -lusbd
# Plug and Play test driver for the host's device tree (design record 0003): a bus FDO
# with child PDOs, their function driver and a filter (HOSTCTL install wkbus / wkfilt).
build/WKBUS.SYS: qa/bus_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl
# Every name of WDM 1.10's wdm.lib imported, a selection called (design record 0005).
build/libwdm110-%.a: qa/wdm110_%.def | build
	$(CROSS)dlltool -d $< -l $@
build/libwdm110v-%.a: qa/wdm110v_%.def | build
	$(CROSS)dlltool -d $< -l $@
build/WKW110V.SYS: qa/wdm110_test.c qa/wdm110v_names.h build/libwdm110v-ntoskrnl.a build/libwdm110v-hal.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 -DWK_VMM_NAMES $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwdm110v-ntoskrnl.a build/libwdm110v-hal.a
build/WKW110.SYS: qa/wdm110_test.c qa/wdm110_names.h build/libwdm110-ntoskrnl.a build/libwdm110-hal.a | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< build/libwdm110-ntoskrnl.a build/libwdm110-hal.a
# A driver with a frame of its own at FS:[0] (design record 0007).
build/WKSEHT.SYS: qa/seh_test.c | build
	$(CC32) $(DRIVER_CFLAGS) -I$(DDK_INCLUDE) -D_X86_=1 $(NT_DRIVER_LDFLAGS) -s -o $@ $< -lntoskrnl -lhal
build/LOADTEST.EXE: qa/load_client.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/load_client.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/load_client.obj

build/WAVETEST.EXE: qa/wave_client.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/wave_client.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/wave_client.obj library winmm

build/QAAGENT.EXE: qa/qaagent.c | build
	INCLUDE="$(WATCOM)/h/nt:$(WATCOM)/h" wcc386 -zq -bt=nt -3r -fo=build/qaagent.obj $<
	wlink system nt option quiet runtime console=3.10 name $@ file build/qaagent.obj library advapi32
