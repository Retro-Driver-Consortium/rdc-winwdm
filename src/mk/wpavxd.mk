# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# wpavxd.mk - WKNWPA.VXD, the supplicant's door on Windows 98 first edition,
# SE and ME (design record 0036, section 3.3, "The VxD transport"; question
# 492): its host test, its altered copies and its import list. The VxD itself
# is built by src/installer/build_msvc.py (group wpavxd) on the Windows build
# host, as the VMM images are.

MSVC_IMAGES += build/WKNWPA.VXD
# Held to scripts/imports/wknwpa.vxd.allow: by make imports, and by
# check-imports (run by check) once it is built.
imports: build/WKNWPA.VXD
NE_LE_IMAGES += build/WKNWPA.VXD

# The door's C (ndis/wknwpav.c) and the session's (ndis/wknwpa.c) over a
# model of NDIS.VXD and the VMM (qa/wknwpav_test.c).
CHECK_TESTS += build/wknwpav_test build/wknwpav_trace_test
build/wknwpav_trace_test: WKNWPA_TRACE_FLAGS = -DWKNWPA_TRACE
build/wknwpav_test build/wknwpav_trace_test: qa/wknwpav_test.c ndis/wknwpav.c ndis/wknwpav.h ndis/wknwpa.c ndis/wknwpa.h ndis/ndispure.h include/wknwpaif.h mk/wpavxd.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror -pthread $(WKNWPA_TRACE_FLAGS) -Indis qa/wknwpav_test.c ndis/wknwpav.c ndis/wknwpa.c -o $@

# The altered copies of the door (qa/wknwpav_alter.py), each shown to fail
# the test above; run by hand or by the batch, as the other altered copies are.
.PHONY: wpavxd-alter
wpavxd-alter:
	python3 qa/wknwpav_alter.py
