# The VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11 (docs/roadmap.md,
# Phase 2): its platform, device tree, settings file and loader client, with
# their host tests; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

# The settings in place of the registry (docs/design/0009-vmm-windows-3x.md, section 3.4).
VMM2_MODULES += ini31
CHECK_TESTS += build/vmm_ini31_test
build/vxd2_ini31.o: kernel/vxd_ini31.h
build/vmm_ini31_test: qa/vmm_ini31_test.c kernel/vxd_ini31.c kernel/vxd_ini31.h kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@

# The platform chosen by the VMM's version, the settings read, VPICD 3.x
# (docs/design/0009-vmm-windows-3x.md, sections 3.1, 3.2 and 3.4).
VMM2_MODULES += plat31
VMM2_OBJECTS += build/vxd2_plat31asm.obj
CHECK_TESTS += build/vmm_plat31_test
build/vxd2_plat31.o build/vxd2_plat.o build/vxd2_irq.o: kernel/vxd_plat31.h kernel/vxd_ini31.h
build/fsdiag/vxd2_plat.o: kernel/vxd_plat31.h kernel/vxd_ini31.h
build/vxd2_plat31asm.obj: kernel/vxd_plat31.asm | build
	$(NASM) -f win32 $< -o $@
build/vmm_irq_test: kernel/vxd_plat31.h
build/vmm_plat31_test: qa/vmm_plat31_test.c kernel/vxd_plat31.c kernel/vxd_ini31.c kernel/vxd_plat31.h kernel/vxd_ini31.h kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@

# The device tree and the image reads at Init_Complete (docs/design/0009-vmm-windows-3x.md,
# sections 3.3 and 3.5).
VMM2_MODULES += tree31
CHECK_TESTS += build/vmm_tree31_test
build/vxd2_tree31.o: kernel/vxd_tree31.h kernel/vxd_tree.h
build/vxd2_plat.o build/fsdiag/vxd2_plat.o build/vxd2_file.o: kernel/vxd_tree31.h kernel/vxd_tree.h
build/vxd2_file.o: kernel/vxd_plat31.h
build/vmm_file_test: kernel/vxd_plat31.h kernel/vxd_tree31.h kernel/vxd_tree.h
build/vmm_tree31_test: qa/vmm_tree31_test.c kernel/vxd_tree31.c kernel/vxd_ini31.c kernel/vxd_tree31.h kernel/vxd_tree.h kernel/vxd_ini31.h kernel/vxd_host.h kernel/vxd_vmm.h qa/vmm_irq_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_irq_host $(filter %.c,$^) -o $@
