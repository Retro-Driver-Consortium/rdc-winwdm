# The NT backend: its kernel images (WINWDM.SYS and the W1xx.SYS targets), the
# SDK's NT library, WDMHOST.SYS and their test drivers, all built by
# installer/build_msvc.py (groups nt, host and tests; design record 0028), and
# their host tests; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_SELFTESTS += qa/hwdm_test.py qa/avstream_camera_read.py qa/hpnp_netcfg_test.py
CHECK_SELFTESTS += qa/hbus_remove_test.py
CHECK_TESTS += build/hiso_test build/avstream_format_test
CHECK_TESTS += build/hdma_test

build/hdma_test: qa/hdma_test.c host/hdma.c qa/dma_host/ntddk.h kernel/bitmap.c include/wdm_bitmap.h | build
	$(CC) -Iinclude -std=c11 -Wall -Wextra -Werror -O2 qa/hdma_test.c kernel/bitmap.c -o $@

build/avstream_format_test: qa/avstream_format_test.c qa/avstream_format.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hiso_test: qa/hiso_test.c host/hiso.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

CHECK_TESTS += build/hostinv_test
build/hostinv_test: qa/hostinv_test.c qa/hostctl_inventory.h host/hinventory.h include/wkhostinv.h host/hcontrol.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 qa/hostinv_test.c -o $@

CHECK_TESTS += build/htree_test build/hrundown_test build/hpure_test build/wdmsvc_test build/wdmext_test build/hmath_test build/usbd_legacy_test build/vercap_test build/haffinity_test build/hmsihlpr_test build/hunload_test

# The SDK's NT library (winwdm.lib, record 0028, question 177), the driver
# host, and the test drivers: the SCSI registration drivers (WKS064, WKS076,
# WKSADPT, WKSPCI, WKSCTRL), the edu device's DMA and interrupt drivers, the
# USB function driver of the WINUSB bridge test (QEMU usb-bulkperf, HOSTCTL
# usbtest), the USBSTOR disk probe (4.3-R), the Plug and Play test driver of the host's device tree (design
# record 0003: a bus FDO with child PDOs, their function driver and a filter,
# HOSTCTL install wkbus / wkfilt), and the override of the WDM level (design
# record 0006, sections 10 and 12: a library and two drivers that import it).
MSVC_IMAGES += build/winwdm.lib build/WDMHOST.SYS     build/WKS064.SYS build/WKS076.SYS build/WKSADPT.SYS build/WKSPCI.SYS build/WKSCTRL.SYS     build/WKEDUDMA.SYS build/WKEDUIRQ.SYS build/WKUSBT.SYS build/WKSCSIT.SYS build/WKBUS.SYS     build/WKLVLIB.SYS build/WKLVLA.SYS build/WKLVLB.SYS build/WKQRV.SYS build/WKQRS.SYS build/WKQCP.SYS

# The maximum reported level (record 0006, section 13): the header the driver host,
# the VMM backend and WKNDIS.SYS share.
build/vercap_test: qa/vercap_test.c include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/htree_test: qa/htree_test.c host/htree.c host/htree.h include/wkvercap.h include/wkpcipub.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

CHECK_TESTS += build/hpcitun_test
build/hpcitun_test: qa/hpcitun_test.c host/htree.c host/hpcitun.h host/htree.h include/wkpcipub.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/hrundown_test: qa/hrundown_test.c host/hrundown.c host/hrundown.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

# The host's pure pieces, which image gets its MmProbeAndLockPages among them
# (design record 0033, section 3.10); the routine itself, host/hstrlock.asm,
# is run by build_msvc.py's selftest group under qa/strlock_w32.c on the
# Windows build host.
# The driver host's log formatter (host/hlog.c), DbgPrint's path: its
# conversions and length modifiers, built 32-bit as the host is.
CHECK_TESTS += build/hlog_test
build/hlog_test: qa/hlog_test.c host/hlog.c | build
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/hpure_test: qa/hpure_test.c qa/hpure_io_tests.h host/hiopure.h host/hpure.h host/htree.h kernel/wdmpages.h kernel/wdmmodhook.h include/wkdevcap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

CHECK_TESTS += build/hshutdown_test
build/hshutdown_test: qa/hshutdown_test.c host/hshutdown.h host/htree.c host/htree.h include/wkvercap.h include/wkpcipub.h kernel/wkcc.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The affinity pure pieces of design record 0045.
build/haffinity_test: qa/haffinity_test.c host/haffinity.h kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

# The USBD routines of the host's table WhUsbdExports, as the host builds
# them (design record 0024, section 3.6).
build/usbd_legacy_test: qa/usbd_legacy_test.c kernel/usbd_legacy.c kernel/wkddk.h qa/usbd_host/ntddk.h qa/usbd_host/usb.h qa/usbd_host/usbdlib.h | build
	$(CC) -DWK_HOST -Iqa/usbd_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The vectors of hmath.asm's test against the host's own arithmetic, and
# hmathc.c against the vectors (design record 0028, section 8); the MSVC
# build runs the same test against hmath.asm on the Windows build host.
build/hmath_test: qa/hmath_test.c host/hmathc.c kernel/wkcc.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The names of kernel/wdmext.c over the bitmap and cancel-safe queue routines they export.
build/wdmext_test: qa/wdmext_test.c kernel/wdmext.c kernel/bitmap.c kernel/csq.c kernel/wdmext.h kernel/wdmrtl.h include/wdm_bitmap.h include/wdm_csq.h qa/csq_host/wdm.h | build
	$(CC) -Iqa/csq_host -Iinclude -Ikernel -std=c11 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The shared services over hooks that make paged memory unreadable under the lock.
build/wdmsvc_test: qa/wdmsvc_test.c kernel/wdmsvc.c kernel/wdmnotify.c kernel/wdmsvc.h kernel/wdmnotify.h kernel/wdmrtl.h qa/vmm_wdm_host/ntddk.h | build
	$(VMM2_HOST_CC) -Iqa/vmm_wdm_host -pthread $(filter %.c,$^) -o $@

CHECK_TESTS += build/devqueue_test
build/devqueue_test: qa/devqueue_test.c kernel/devqueue.c host/hdevqueue.h kernel/vxd_host.h qa/vmm_wdm_host/ntddk.h | build
	$(CC) -DWK_HOST_TEST -Iqa/vmm_wdm_host -Ikernel -std=c11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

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
