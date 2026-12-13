# The VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11 (docs/roadmap.md,
# Phase 2): the host tests of its platform, device tree and settings file, whose
# objects installer/build_msvc.py builds into the VMM images (design record
# 0028); included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

# The settings in place of the registry (docs/design/0009-vmm-windows-3x.md, section 3.4).
CHECK_TESTS += build/vmm_ini31_test
build/vmm_ini31_test: qa/vmm_ini31_test.c kernel/vxd_ini31.c kernel/vxd_ini31.h kernel/vxd_host.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@

# The platform chosen by the VMM's version, the settings read, VPICD 3.x
# (docs/design/0009-vmm-windows-3x.md, sections 3.1, 3.2 and 3.4).
CHECK_TESTS += build/vmm_plat31_test
build/vmm_irq_test: kernel/vxd_plat31.h
build/vmm_plat31_test: qa/vmm_plat31_test.c kernel/vxd_plat31.c kernel/vxd_ini31.c kernel/vxd_plat31.h kernel/vxd_ini31.h kernel/vxd_host.h include/wkvercap.h qa/vmm_reg_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_reg_host $(filter %.c,$^) -o $@

# The device tree and the image reads at Init_Complete (docs/design/0009-vmm-windows-3x.md,
# sections 3.3 and 3.5).
CHECK_TESTS += build/vmm_tree31_test
build/vmm_file_test: kernel/vxd_plat31.h kernel/vxd_tree31.h kernel/vxd_tree.h
build/vmm_tree31_test: qa/vmm_tree31_test.c kernel/wkalias.h kernel/vxd_tree31.c kernel/vxd_ini31.c kernel/vxd_tree31.h kernel/vxd_tree.h kernel/vxd_ini31.h kernel/vxd_host.h kernel/vxd_vmm.h kernel/vxd_modlib.h qa/vmm_irq_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_irq_host $(filter %.c,$^) -o $@
