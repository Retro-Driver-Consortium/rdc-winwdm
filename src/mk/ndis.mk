# The NDIS 5 miniport host, its translators to each system's NDIS and the
# supplicant (docs/roadmap.md, Phase 6; design record 0030), with their host
# tests; included by src/Makefile: the host's pure parts with their host
# test; the check of the layouts an i386 miniport reaches, built by the
# cross compiler as the images are and run by check through the test's
# prerequisite; and the host test of WKNDIS.SYS's kernel side, the host's
# own source over a test kernel (qa/wkndis_kern.c), its seeds per scenario
# WKNDIS_SEEDS (WKNDIS.SYS itself is built with the MSVC images, record 0028).
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

NDIS_DIAG_HEADERS = include/wk_diag_table.h include/wk_diag_snapshot.h include/wk_evlog.h

CHECK_TESTS += build/pebind_test build/ndis51_test build/ndis_pure_test build/wkndis_test build/wkn95_test build/wkn95_irq_test build/ndisexp_test

build/ndisexp.vectors: qa/ndisexp_vectors.py qa/vxd_export_tables.py qa/wdm_level_surface.py qa/host_resolve.py | build
	python3 -B $< $@.tmp && mv $@.tmp $@

build/ndisexp_test: qa/ndisexp_test.c ndis/ndisexp.c ndis/ndisexp.h build/ndisexp.vectors | build
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# WKNDIS.SYS, built by build_msvc.py (group ndis); held to its import list by
# make imports (mk/bld.mk).
MSVC_IMAGES += build/WKNDIS.SYS
# WKNDIS95.SYS, the translator for Windows 95, from the same group.
MSVC_IMAGES += build/WKNDIS95.SYS

# RDCN95.SYS and its host checks (design record 0151).
MSVC_IMAGES += build/RDCN95.SYS
imports: build/RDCN95.SYS
CHECK_TESTS += build/wkn95t_test
CHECK_SELFTESTS += qa/wkn95tgen_test.py
build/wkn95t_test: qa/wkn95t_test.c ndis/wkn95t.c ndis/wkn95t.h ndis/wkn95.h ndis/wkndisabi.h ndis/wkndisif.h kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWKN95T_HOST_TEST $(filter %.c,$^) -o $@

build/ndis/layout.o: ndis/ndislayout.c ndis/wkndisabi.h ndis/ndispure.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -c $< -o $@

build/ndis:
	mkdir -p $@

build/ndis_pure_test: qa/ndis_pure_test.c ndis/ndispure.c ndis/ndispure.h include/wkvercap.h build/ndis/layout.o | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
WKNDIS_SEEDS ?= 24

build/hpnp_netcfg_under_test.h: qa/hpnp_netcfg_test.py host/hpnp.c host/hkernel.c host/hpnp_pdo.c ndis/wkndis.c | build
	python3 -B $< --extract $@.tmp && mv $@.tmp $@

build/wkndis_test: build/hpnp_netcfg_under_test.h qa/hpnp_netcfg_test.c host/htree.c host/htree.h host/husb_bridge.h qa/wkndis_test.c qa/wkndis_kern.c qa/wkndis_kern.h qa/wkndis_host/ntddk.h kernel/wkcc.h kernel/wkx86interlock.h ndis/wknpacketsafe.h ndis/wkndis.c ndis/wkndis.h ndis/wkndishw.c ndis/wkndishw.h ndis/wkndisdma.c ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h ndis/ndis51.c ndis/ndis51.h ndis/wkndisnode.c ndis/wkndisnode.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWK_NETCFG_NDIS_TEST -DWKN_PCI_PROVIDER -Ibuild -Iqa/wkndis_host -Indis -Iqa $(filter %.c,$^) -o $@

# The same with the PCI trace build's recorder and hang dump (WKN_PCI_TRACE):
# its own cases and the pci- scenarios.
CHECK_TESTS += build/wkndis_trace_test
build/wkndis_trace_test: build/hpnp_netcfg_under_test.h qa/hpnp_netcfg_test.c host/htree.c host/htree.h host/husb_bridge.h qa/wkndis_test.c qa/wkndis_kern.c qa/wkndis_kern.h qa/wkndis_host/ntddk.h kernel/wkcc.h kernel/wkx86interlock.h ndis/wknpacketsafe.h ndis/wkndis.c ndis/wkndis.h ndis/wkndishw.c ndis/wkndishw.h ndis/wkndisdma.c ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h ndis/ndis51.c ndis/ndis51.h ndis/wkndisnode.c ndis/wkndisnode.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWK_NETCFG_NDIS_TEST -DWKN_PCI_PROVIDER -DWKN_PCI_TRACE -Ibuild -Iqa/wkndis_host -Indis -Iqa $(filter %.c,$^) -o $@

# The same with the deletion handshake made, as every shipped backend makes it
# (records 0030 section 3.4f and 0085 section 3.10a): the host records its
# devices, refuses unrecorded ones and is told of each deletion.
CHECK_TESTS += build/wkndis_rec_test
build/wkndis_rec_test: build/hpnp_netcfg_under_test.h qa/hpnp_netcfg_test.c host/htree.c host/htree.h host/husb_bridge.h qa/wkndis_test.c qa/wkndis_kern.c qa/wkndis_kern.h qa/wkndis_host/ntddk.h kernel/wkcc.h kernel/wkx86interlock.h ndis/wknpacketsafe.h ndis/wkndis.c ndis/wkndis.h ndis/wkndishw.c ndis/wkndishw.h ndis/wkndisdma.c ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h ndis/ndis51.c ndis/ndis51.h ndis/wkndisnode.c ndis/wkndisnode.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWK_NETCFG_NDIS_TEST -DWKN_PCI_PROVIDER -DWKNDIS_TEST_RECORDING -Ibuild -Iqa/wkndis_host -Indis -Iqa $(filter %.c,$^) -o $@

.PHONY: wkndis-check
wkndis-check: build/wkndis_test build/wkndis_trace_test build/wkndis_rec_test
	./build/wkndis_test $(WKNDIS_SEEDS)
	./build/wkndis_trace_test $(WKNDIS_SEEDS)
	./build/wkndis_rec_test $(WKNDIS_SEEDS)

# The Windows 95 translator's host test (design record 0030, sections 3.5 to
# 3.9): ndis/wkn95.c over a fake NDIS.VXD, VMM, CONFIGMG and host.
build/wkn95_irq_test: WKN95_TEST_FLAGS = -DW95_NDIS_INTERRUPT=1
build/wkn95_test build/wkn95_irq_test: qa/wkn95_test.c ndis/wkn95.c ndis/wkn95.h ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -pthread -DWKN95_HOST_TEST $(WKN95_TEST_FLAGS) -Indis $(filter %.c,$^) -o $@

# The NT miniport translator's registration (design record 0030, section 3.7):
# ndis/wkn3mini.c's DriverEntry over fakes of the system's NDIS names; no
# interrupt handler may be given while no interrupt is registered.
CHECK_TESTS += build/wkn3mini_test
build/wkn3mini_test: qa/wkn3mini_test.c ndis/wkn3mini.c ndis/wkntrnt.h ndis/wkntr.h ndis/wkntrabi.h ndis/wkndisabi.h ndis/wkndisif.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkndis_host -Indis -Iqa $(filter %.c,$^) -o $@

# The NT translators (design record 0030, section 3.7): the shared part
# ndis/wkntr.c and the NT 3.1 translator's image copy ndis/wknimage.c, with
# their host test; WKNDIS3.SYS (NT 3.50 to 4.0) and WKNDIS31.SYS (NT 3.1)
# built by build_msvc.py (group ndis).
CHECK_TESTS += build/wkntr_test
MSVC_IMAGES += build/WKNDIS3.SYS build/WKNDIS31.SYS
# Their lists, and the Windows 95 translator's: make imports checks every
# prerequisite it is given.
imports: build/WKNDIS95.SYS build/WKNDIS3.SYS build/WKNDIS31.SYS

# The NDIS component's package files (design record 0031, section 3.5): the
# NT translators' OEMSETUP.INF, the Windows 95 INF and what the installers
# carry, checked against each other and the translators' sources.
CHECK_SELFTESTS += qa/ndis_package.py qa/wkntr_oid_alter.py

build/wkntr_test: include/wkvercap.h
build/wkntr_test: qa/wkntr_test.c ndis/wkntr.c ndis/wkntr.h ndis/wkntr_oid.h ndis/wknimage.c ndis/wknimage.h ndis/wkndisif.h ndis/ndispure.c ndis/ndispure.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

CHECK_SELFTESTS += qa/ndis51_inventory.py
# The companion generator refuses a carried image WKN51R would refuse (over 16 MiB).
CHECK_SELFTESTS += qa/wkn51probe_test.py qa/wkn51gen_test.py
# Three Windows 7 Wi-Fi miniports bind on 98 SE and Me by WKN6R.SYS's order (record 0119, section 4.3).
CHECK_SELFTESTS += qa/wkn6r_wifi_imports_test.py
# Realtek's Windows 7 PCIe Ethernet miniport binds there by the same order.
CHECK_SELFTESTS += qa/wkn6r_pci_imports_test.py
# The 98 family's PELDR places sections by file offset: build_msvc.py lays the
# N51 images with their file layout equal to their virtual layout (record 0119,
# section 4.2); check-imports holds every built N51 image to it.
CHECK_SELFTESTS += installer/pe_layout.py qa/peldr_images_test.py
# WKN6R.SYS build commands (record 0119, section 4.3).
CHECK_SELFTESTS += qa/wkn6r_build_test.py

build/ndis51_test: qa/ndis51_test.c ndis/ndis51.c ndis/ndis51.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The FDDI filter library for Me (record 0044, section 3.3.4), on the host
# and as 32-bit x86, where ffilter.h's macro offsets are checked too.
CHECK_TESTS += build/ndisfddi_test build/ndisfddi32_test
build/ndisfddi_test: qa/ndisfddi_test.c ndis/ndisfddi.c ndis/ndisfddi.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
build/ndisfddi32_test: qa/ndisfddi_test.c ndis/ndisfddi.c ndis/ndisfddi.h | build
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/pebind_test: qa/pebind_test.c kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The Windows 2000 loader stubs and their concurrent fake-system reading.
MSVC_IMAGES += build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS
imports: build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS
CHECK_TESTS += build/wkn51_test build/wkn51route_test build/wkn51wdf_test build/wkn51usb_test build/wkn51usbtrace_test
# The kernel names the stubs answer themselves (ndis/wkn51kern.c).
CHECK_TESTS += build/wkn51kern_test build/wkn51kern9x_test
build/wkn51kern9x_test: CPPFLAGS += -DWK51_KERN_9X
build/wkn51kern_test build/wkn51kern9x_test: qa/wkn51kern_test.c qa/wkn51kern_host.h ndis/wkn51kern.c ndis/wkn51kern.h include/wdm_csq.h kernel/wkcc.h kernel/wkcharint.h | build
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

build/wkn51usb_test: CPPFLAGS += -DWK51_USBD
build/wkn51usb_test build/wkn51usbtrace_test: qa/usbd_host/usb.h qa/usbd_host/usbdlib.h
build/wkn51usbtrace_test: CPPFLAGS += -DWK51_USBD -DWK51_TRACE_USB

build/wkn51route_test: CPPFLAGS += -DWK51_ROUTE_9X
build/wkn51route_test: kernel/pebind.c kernel/wkw120vxd.h ndis/wkn51mdl.c ndis/wkn51mdl.h qa/wkn51mdl_host.h
build/wkn51wdf_test: CPPFLAGS += -DWK51_WDF
build/wkn51wdf_test: ndis/wkn51wdf.c kernel/pebind.c
build/wkn51_test build/wkn51route_test build/wkn51wdf_test build/wkn51usbtrace_test build/wkn6routea_test build/ndis/wkn6routea_host.o: include/wkvercap.h
build/wkndis_test build/wkndis_trace_test build/wkndis_rec_test: ndis/wkn6routea.h
# The door's sources, as wpa.mk gives them to wkndis_test.
build/wkndis_trace_test build/wkndis_rec_test: ndis/wkndwpa.c ndis/wkndwpa.h ndis/wknwpa.c ndis/wknwpa.h include/wknwpaif.h
build/wkn51_test build/wkn51route_test build/wkn51wdf_test build/wkn51usb_test build/wkn51usbtrace_test: ndis/ndisfddi.c ndis/ndisfddi.h qa/wkn51_test.c qa/wkn51_host.h qa/wkn51packet_host.h ndis/wknpacketsafe.h ndis/wkn51.c ndis/wkn51.h ndis/wkn51timer.h ndis/wkndisabi.h ndis/ndis51.c ndis/ndis51.h ndis/wkn51fmt.c ndis/wkn51fmt.h ndis/wkn51kern.h include/wdm_csq.h kernel/wdmfmt.h host/hmathc.c kernel/pebind.h include/wkn51path.h ndis/wkn9xroute.h ndis/wknlowhold.h ndis/wknchunk.h | build
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -O2 -pthread -fshort-wchar -DWK51_TEST $(filter-out ndis/wkn51.c ndis/wkn51mdl.c,$(filter %.c,$^)) -o $@

# The native Windows 98 and Me supplements, built by ndis51vxd.
NDIS51_9X_IMAGES = build/N51/WKN51.VXD build/N51/WKN50F.SYS build/N51/WKN51L.SYS build/N51/WKN51M.SYS build/N51/WKN51R.SYS build/N51/WKN6R.SYS
NDIS6_NETDI_IMAGES = build/N51/WKN6ADPT.DLL build/N51/WKN6A32.DLL
MSVC_IMAGES += $(NDIS51_9X_IMAGES)
imports: $(NDIS51_9X_IMAGES)

CHECK_TESTS += build/wkn50fe_test build/wkn51vxd_test build/wkn51lib_test build/wkn51lib_safe_test
build/wkn50fe_test: qa/wkn50fe_test.c ndis/wkn50fe.c ndis/wkndisabi.h qa/wkn50fe_host.h qa/wkndis_host/ntddk.h | build
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -DWK50_TEST -Iqa $(filter %.c,$^) -o $@

# Both native library builds use the production source over host NDIS fakes.
WKN51_LIB_TEST_SOURCES = qa/wkn51lib_test.c ndis/wkn51.c ndis/ndis51.c ndis/ndisfddi.c
WKN51_LIB_TEST_HEADERS = ndis/ndisfddi.h ndis/wkn51timer.h include/wkvercap.h qa/wkn51_host.h qa/wkn51packet_host.h ndis/wknpacketsafe.h ndis/wkn51.h ndis/wkndisabi.h ndis/ndis51.h kernel/wkw120vxd.h kernel/pebind.h $(NDIS_DIAG_HEADERS)
build/wkn51lib_safe_test: CPPFLAGS += -DWK51_QUERY_SAFE
build/wkn51lib_test build/wkn51lib_safe_test: $(WKN51_LIB_TEST_SOURCES) $(WKN51_LIB_TEST_HEADERS) | build
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -O2 -DWK51_TEST -DWK51_9X $(filter %.c,$^) -o $@

CHECK_SELFTESTS += qa/wkn51vxd_alter.py
# The VPOWERD check of WKW120.VXD and WKN51.VXD, as assembled (issue 0010).
CHECK_SELFTESTS += qa/vpowerd_check_test.py

build/n51-test/wkn51names.c build/n51-test/wkn51detect.h build/n51-test/wkn50f.def &: installer/wkn51list.py installer/mkdetect.py | build
	python3 -B installer/wkn51list.py build/n51-test

build/wkn51vxd_test: qa/wkn51vxd_test.c kernel/wkw120vxd.c kernel/wkw120vxd_plat.c kernel/wkw120vxd_probe.c kernel/wkw120vxd.h kernel/wkavs9x.h ndis/ndisexp.c ndis/ndisexp.h include/wkvercap.h include/wkwdfx_image.h build/n51-test/wkn51names.c build/n51-test/wkn51detect.h build/n51-test/wkn50f.def
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -DWK_N51_VXD -DWK_N51_VXD_TEST -Ikernel -Iinclude -Ibuild/n51-test $(filter %.c,$^) -o $@
build/wkn51vxd_test build/wkn51vxd_diag_test build/wkn51lib_test build/wkn51lib_safe_test: kernel/wkw120thread_platform.h

.PHONY: check-wkn51-bindings
check-wkn51-bindings: build/wkn50fe_test build/wkn51lib_test build/wkn51lib_safe_test \
        build/wkn51vxd_test build/wkn51_test build/wkn51route_test build/drvnames-checked
	for t in $(filter-out build/drvnames-checked,$^); do ./$$t || exit 1; done
	python3 -B qa/wkn51gen_test.py
	python3 -B qa/wkn51probe_test.py

# The NT 3.1 MAC and its shared NT helpers over kernel lock and NDIS fakes.
CHECK_TESTS += build/wkn31mac_test
build/wkn31mac_test: qa/wkn31mac_test.c ndis/wkn31mac.c ndis/wkntrnt.c ndis/wkntrnt.h ndis/wkntrabi.h ndis/wkntr.h ndis/wknimage.h ndis/wkndisabi.h ndis/wkndisif.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkndis_host -Indis -Iqa $< -o $@

# NDIS 6.20 translation and WDK 7.1 interface layouts.
CHECK_TESTS += build/ndis6_pure_test
CHECK_TESTS += build/wkn6vista_test

build/ndis/ndis6_layout.o: qa/ndis6_pure_test.c ndis/ndis6abi.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -DWKN6_LAYOUT_X86 -c $< -o $@

build/ndis6_pure_test: qa/ndis6_pure_test.c ndis/ndis6pure.c ndis/ndis6pure.h ndis/ndis6abi.h include/wkvercap.h build/ndis/ndis6_layout.o | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/wkn6vista_test: qa/wkn6vista_test.c ndis/wkn6vista.c ndis/ndis6pure.c ndis/wkn6vista.h ndis/ndis6pure.h ndis/ndis6abi.h include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

CHECK_TESTS += build/wkn6vsys_test

build/wkn6vsys_test: qa/wkn6vsys_test.c ndis/wkn6vsys.c ndis/wkn6sys.h ndis/wkn6vista.c ndis/wkn6vista.h ndis/ndis6pure.c ndis/ndis6pure.h ndis/ndis6abi.h include/wkvercap.h kernel/pebind.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKN6_VSYS_TEST -Iqa/wkndis_host $(filter-out ndis/wkn6vsys.c,$(filter %.c,$^)) -o $@

# The NDIS 5.1 802.11 face's pure part (design record 0115) and its x86 layout check.
CHECK_TESTS += build/wkn6wifi_test

build/ndis/wkn6wifi_layout.o: qa/wkn6wifi_test.c ndis/wkn6wifi.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -DWKN6WIFI_LAYOUT_X86 -c $< -o $@

build/wkn6wifi_test: qa/wkn6wifi_test.c ndis/wkn6wifi.c ndis/wkn6wifi.h ndis/wkn6trace.h build/ndis/wkn6wifi_layout.o qa/wifi_fixture.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The same tests with the x64 send context (DOT11_EXTSTA_SEND_CONTEXT is 32
# bytes there), its offsets checked on the 64-bit build host.
CHECK_TESTS += build/wkn6wifi_x64_test

build/wkn6wifi_x64_test: qa/wkn6wifi_test.c ndis/wkn6wifi.c ndis/wkn6wifi.h ndis/wkn6trace.h qa/wifi_fixture.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWKNW_ABI_X64 $(filter %.c,$^) -o $@

# The layer's glue to the face (record 0115, sections 3.2 to 3.7), its pure part.
WKN6_WGLUE_TESTS = build/wkn6wglue_test build/wkn6wglue_trace_test
CHECK_TESTS += $(WKN6_WGLUE_TESTS)

build/wkn6wglue_trace_test: WKN6_WGLUE_TRACE_FLAGS = -DWKN6_TRACE -fshort-wchar -Iqa/wkndis_host
build/wkn6wglue_trace_test: ndis/wkn6sys.h qa/wkndis_host/ntddk.h
$(WKN6_WGLUE_TESTS): ndis/wkn6trace.h qa/wkn6wglue_test.c ndis/wkn6wglue.c ndis/wkn6wglue.h ndis/wkn6wifi.c ndis/wkn6wifi.h ndis/wknwpa.c ndis/wknwpa.h ndis/ndispure.h include/wknwpaif.h wpa/port/wkwpadr.c wpa/port/wkwpadr.h qa/wifi_fixture.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(WKN6_WGLUE_TRACE_FLAGS) $(filter %.c,$^) -o $@

# Shared NDIS 6 handler core over a fake kernel, image and NDIS 5 provider.
CHECK_TESTS += build/wkn6core_test

build/ndis/wkn6core_layout.o: qa/wkn6core_test.c ndis/wkn6core.h ndis/ndis6abi.h ndis/wkndis.h qa/wkndis_host/ntddk.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -DWK6_TEST -DWK6_LAYOUT_X86 -Iqa/wkndis_host -c $< -o $@

build/wkn6core_test: qa/wkn6core_test.c ndis/wkn6core.c ndis/wkn6if.h ndis/ndis6pure.c ndis/wkn6core.h ndis/ndis6pure.h ndis/ndis6abi.h ndis/wkndis.h ndis/wkndisabi.h qa/wkndis_host/ntddk.h include/wkvercap.h build/ndis/wkn6core_layout.o qa/wifi_fixture.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -pthread -DWK6_TEST -Iqa/wkndis_host $(filter %.c,$^) -o $@

# The same core built with the Native 802.11 face (record 0115, build option
# WKN6_NATIVE_WIFI), its 802.11 attribute layouts checked for x86.
WKN6_CORE_WIFI_TESTS = build/wkn6core_wifi_test build/wkn6core_wifi_trace_test build/wkn6core_route_0150_test
CHECK_TESTS += $(WKN6_CORE_WIFI_TESTS)
WKN6_WIFI_SOURCES = ndis/wkn6wglue.c ndis/wkn6wifi.c ndis/wkn6wglue.h ndis/wkn6wifi.h ndis/wkn6trace.h

build/ndis/wkn6core_wifi_layout.o: qa/wkn6core_test.c ndis/wkn6core.h ndis/ndis6abi.h ndis/ndis6pure.h ndis/wkndis.h ndis/wkndisabi.h ndis/wkn6wglue.h ndis/wkn6wifi.h qa/wkndis_host/ntddk.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -DWK6_TEST -DWK6_LAYOUT_X86 -DWKN6_NATIVE_WIFI -Iqa/wkndis_host -c $< -o $@

build/wkn6core_wifi_trace_test: WKN6_CORE_WIFI_TRACE_FLAGS = -DWKN6_TRACE
build/wkn6core_wifi_trace_test: ndis/wkn6sys.h kernel/pebind.h
build/wkn6core_route_0150_test: WKN6_CORE_ROUTE_FLAGS = -DWK_W120_THREAD_ROUTE_0150
build/wkn6core_route_0150_test: ndis/wkn6sys.h kernel/pebind.h
$(WKN6_CORE_WIFI_TESTS): qa/wkn6core_test.c ndis/wkn6core.c ndis/wkn6if.h ndis/ndis6pure.c ndis/wkn6core.h ndis/ndis6pure.h ndis/ndis6abi.h ndis/wkndis.h ndis/wkndisabi.h qa/wkndis_host/ntddk.h include/wkvercap.h $(WKN6_WIFI_SOURCES) build/ndis/wkn6core_wifi_layout.o qa/wifi_fixture.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -pthread -DWK6_TEST -DWKN6_NATIVE_WIFI $(WKN6_CORE_WIFI_TRACE_FLAGS) $(WKN6_CORE_ROUTE_FLAGS) -Iqa/wkndis_host $(filter %.c,$^) -o $@

CHECK_TESTS += build/wkn6nbl_test

WKN6_NBL_HEADERS = ndis/wkn6if.h ndis/wkn6core.h ndis/ndis6pure.h ndis/ndis6abi.h ndis/wkndis.h ndis/wkndisabi.h qa/wkndis_host/ntddk.h

build/ndis/wkn6nbl_layout.o: qa/wkn6nbl_test.c $(WKN6_NBL_HEADERS) | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -DWK6_TEST -DWK6_LAYOUT_X86 -Iqa/wkndis_host -c $< -o $@

build/wkn6nbl_test: qa/wkn6nbl_test.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) build/ndis/wkn6nbl_layout.o | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWK6_TEST -Iqa/wkndis_host $(filter %.c,$^) -o $@

# The packet paths with the Native 802.11 face (record 0115, WKN6_NATIVE_WIFI).
CHECK_TESTS += build/wkn6nbl_wifi_test build/wkn6nbl_wifi_x64_test

build/wkn6nbl_wifi_x64_test: WKN6_WIFI_ABI = -DWKNW_ABI_X64
build/wkn6nbl_wifi_test build/wkn6nbl_wifi_x64_test: qa/wkn6nbl_test.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) $(WKN6_WIFI_SOURCES) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWK6_TEST -DWKN6_NATIVE_WIFI $(WKN6_WIFI_ABI) -Iqa/wkndis_host $(filter %.c,$^) -o $@

# WKNDIS6.SYS is built by build_msvc.py (group ndis6).
MSVC_IMAGES += build/WKNDIS6.SYS
# Its size and SHA-256, "SIZE:DIGEST", which DESKTOP Setup holds the copy it
# stages to (design record 0117, section 3).
build/WKNDIS6.ID build/RDCCNG.ID: build/%.ID: build/%.SYS
	python3 -c "import hashlib,sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'w').write('%d:%s' % (len(d),hashlib.sha256(d).hexdigest().upper()))" $< $@
imports: build/WKNDIS6.SYS
CHECK_TESTS += build/wkndis6_test

build/avstream_bind_test build/vmm_usbd_test: ndis/wkn6lookup.h include/wkn6imports.h

build/wkndis6_test: qa/wkndis6_test.c ndis/wkndis6.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/ndis6pure.c ndis/wkn6core.c ndis/wkn6lookup.h include/wkn6imports.h ndis/wkndis6.def ../docs/design/0085-ndis-620-miniports.md include/wkvercap.h $(WKN6_NBL_HEADERS) qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWK6_TEST -Iqa/wkndis_host $(filter-out ndis/wkn6core.c,$(filter %.c,$^)) -o $@
# Route A reads the hosted library and WKNDIS side by side. The images have
# separate PE namespaces, so rename the host's common symbols for this link.
CHECK_TESTS += build/wkn6routea_test
WKN6_ROUTE_A_SHARED = DriverEntry DllInitialize WkNdisSetBootLevels \
	NdisAcquireReadWriteLock NdisAllocateMemoryWithTag NdisCloseConfiguration \
	NdisCloseFile NdisFreeMemory NdisGetVersion NdisInitializeEvent \
	NdisInitializeReadWriteLock NdisInitializeString NdisMAllocateSharedMemory NdisMAllocateSharedMemoryAsync \
	NdisMCancelTimer NdisMFreeSharedMemory NdisMGetDeviceProperty NdisMInitializeTimer \
	NdisMRemoveMiniport NdisMResetComplete NdisMSetPeriodicTimer NdisMSleep \
	NdisMUnmapIoSpace NdisMapFile NdisOpenConfigurationKeyByIndex NdisOpenConfigurationKeyByName NdisOpenFile \
	NdisReadConfiguration NdisReadNetworkAddress NdisReleaseReadWriteLock \
	NdisResetEvent NdisSetEvent NdisSetPeriodicTimer NdisSetTimer NdisSystemProcessorCount NdisUnmapFile \
	NdisWaitEvent NdisWriteConfiguration NdisWriteErrorLogEntry \
	NdisMRegisterIoPortRange NdisMDeregisterIoPortRange NdisMMapIoSpace \
	NdisGetSharedDataAlignment NdisMGetDmaAlignment NdisMQueryAdapterInstanceName
WKN6_ROUTE_A_FLAGS = -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWKN_HOST_NDIS_SPIN_LOCK -Iqa/wkndis_host -Indis -Iqa

# Record 0119, processor-counts and spin-lock/CPU-usage amendments
WKN6_ROUTE_A_SHARED += NdisGetCurrentProcessorCounts NdisGetCurrentProcessorCpuUsage \
	NdisAcquireSpinLock NdisAllocateSpinLock NdisDprAcquireSpinLock \
	NdisDprReleaseSpinLock NdisFreeSpinLock NdisReleaseSpinLock

WKN6_ROUTE_A_SHARED += NdisAllocateMemory NdisCancelTimer NdisEqualString \
    NdisInitAnsiString NdisInitUnicodeString NdisInitializeTimer NdisMSetTimer

WKN6_ROUTE_A_SHARED += NdisDprAcquireReadWriteLock NdisDprReleaseReadWriteLock

build/ndis/wkn6routea_host.o: ndis/wkndis.c ndis/wkndisif.h ndis/wkndwpa.h ndis/wkndisnode.h ndis/wkn6routea.h $(WKN6_NBL_HEADERS) qa/wkndis_host/ntddk.h mk/ndis.mk | build/ndis
	$(CC) $(WKN6_ROUTE_A_FLAGS) $(foreach name,$(WKN6_ROUTE_A_SHARED),-D$(name)=Wk5_$(name)) -c $< -o $@

build/ndis/wkn6routea_hw.o: ndis/wkndishw.c ndis/wkndishw.h ndis/wkndis.h qa/wkndis_host/ntddk.h mk/ndis.mk | build/ndis
	$(CC) $(WKN6_ROUTE_A_FLAGS) $(foreach name,$(WKN6_ROUTE_A_SHARED),-D$(name)=Wk5_$(name)) -c $< -o $@

build/ndis/wkn6routea_dma.o: ndis/wkndisdma.c ndis/wkndishw.h ndis/wkndis.h qa/wkndis_host/ntddk.h mk/ndis.mk | build/ndis
	$(CC) $(WKN6_ROUTE_A_FLAGS) $(foreach name,$(WKN6_ROUTE_A_SHARED),-D$(name)=Wk5_$(name)) -c $< -o $@

build/wkn6routea_test: qa/wkn6routea_test.c qa/wkndis_kern.c qa/wkndis_kern.h ndis/wkndis6.c ndis/wkn6core.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/wkn6hw.c ndis/ndis6pure.c ndis/ndispure.c ndis/ndis51.c ndis/wkndisnode.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wkn6routea.c ndis/wkn6routea.h include/wknwpaif.h $(WKN6_NBL_HEADERS) build/ndis/wkn6routea_host.o build/ndis/wkn6routea_hw.o build/ndis/wkn6routea_dma.o | build
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWK6_TEST -DWK6_ROUTE_A_TEST -DWK6_PCI_HW $(filter-out ndis/wkn6routea.c,$(filter %.c %.o,$^)) -o $@

# Record 0122, section 6.4: route A with the Native 802.11 face, the host's
# door over it end to end (needs the door made for route A, question 976).
CHECK_TESTS += build/wkn6routea_wifi_test
build/wkn6routea_wifi_test: qa/wkn6routea_wifi_test.c qa/wkndis_kern.c qa/wkndis_kern.h ndis/wkndis6.c ndis/wkn6core.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/wkn6hw.c ndis/ndis6pure.c ndis/ndispure.c ndis/ndis51.c ndis/wkndisnode.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wkn6routea.c ndis/wkn6routea.h include/wknwpaif.h $(WKN6_NBL_HEADERS) $(WKN6_WIFI_SOURCES) build/ndis/wkn6routea_host.o build/ndis/wkn6routea_hw.o build/ndis/wkn6routea_dma.o qa/wifi_fixture.h | build
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWK6_TEST -DWK6_ROUTE_A_TEST -DWK6_PCI_HW -DWKN6_NATIVE_WIFI $(filter-out ndis/wkn6routea.c,$(filter %.c %.o,$^)) -o $@

# Record 0112: PCI NDIS 6 miniports on route A, the same link as above.
CHECK_TESTS += build/wkn6pci_test
build/ndis/wkn6pci_hw.o: ndis/wkndishw.c ndis/wkndishw.h ndis/wkndis.h qa/wkndis_host/ntddk.h mk/ndis.mk | build/ndis
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWKN_PCI_PROVIDER $(foreach name,$(WKN6_ROUTE_A_SHARED),-D$(name)=Wk5_$(name)) -c $< -o $@

build/wkn6pci_test: qa/wkn6pci_test.c qa/wkndis_kern.c qa/wkndis_kern.h ndis/wkndis6.c ndis/wkn6core.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/wkn6hw.c ndis/ndis6pure.c ndis/ndispure.c ndis/ndis51.c ndis/wkndisnode.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wkn6routea.c ndis/wkn6routea.h $(WKN6_NBL_HEADERS) build/ndis/wkn6routea_host.o build/ndis/wkn6pci_hw.o build/ndis/wkn6routea_dma.o | build
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWK6_TEST -DWK6_ROUTE_A_TEST -DWK6_PCI_HW $(filter-out ndis/wkn6routea.c,$(filter %.c %.o,$^)) -o $@

# Record 0118: the same suite over route C's variant of the hardware code
# (the lists copied, the layer's own common buffers, the inline processor number).
CHECK_TESTS += build/wkn6pcic_test
build/wkn6pcic_test: qa/wkn6pci_test.c qa/wkndis_kern.c qa/wkndis_kern.h ndis/wkndis6.c ndis/wkn6core.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/wkn6hw.c ndis/ndis6pure.c ndis/ndispure.c ndis/ndis51.c ndis/wkndisnode.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wkn6routea.c ndis/wkn6routea.h $(WKN6_NBL_HEADERS) build/ndis/wkn6routea_host.o build/ndis/wkn6pci_hw.o build/ndis/wkn6routea_dma.o | build
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWK6_TEST -DWK6_ROUTE_A_TEST -DWK6_PCI_HW -DWK6_HW_ROUTE_C $(filter-out ndis/wkn6routea.c,$(filter %.c %.o,$^)) -o $@

# Record 0119, hard-names amendment: raw scatter-gather storage at pointer
# alignment, run with both pointer widths.
CHECK_TESTS += build/wkn6sgalign_test build/wkn6sgalign32_test
build/wkn6sgalign_test: qa/wkn6sgalign_test.c ndis/wkn6sgalign.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $< -o $@
build/wkn6sgalign32_test: qa/wkn6sgalign_test.c ndis/wkn6sgalign.h | build
	$(CC) -m32 -std=c99 -Wall -Wextra -Werror -O2 $< -o $@

# Compile the driver's USB layout assertions with both Windows pointer widths.
.PHONY: check-wkn6-usb-layout
check: check-wkn6-usb-layout
check-wkn6-usb-layout:
	$(CC) -std=c11 -Wall -Wextra -Werror -m32 -fsyntax-only qa/wkn6sys_usb_layout_test.c
	$(CC) -std=c11 -Wall -Wextra -Werror -m64 -D_WIN64 -fsyntax-only qa/wkn6sys_usb_layout_test.c

WKN6_SYS_TESTS = build/wkn6sys_test build/wkn6sys50_test
WKN6_LOAD_TESTS = build/wkn6load_test build/wkn6load50_test build/wkn6load_table_test build/wkn6load50_table_test
WKN6_CARRIER_TESTS = build/wkn6carrier_test build/wkn6carrier_trace_test
WKN6_SYS_TRACE_TESTS = $(WKN6_SYS_TESTS:_test=_trace_test)
WKN6_LOAD_TRACE_TESTS = $(WKN6_LOAD_TESTS:_test=_trace_test)
CHECK_TESTS += build/wkn6sys_test build/wkn6load_test build/wkn6sys50_test build/wkn6load50_test build/wkn6load_table_test build/wkn6load50_table_test $(WKN6_CARRIER_TESTS)
CHECK_TESTS += $(WKN6_SYS_TRACE_TESTS) $(WKN6_LOAD_TRACE_TESTS)

WKN6_TRACE_HEADERS = ndis/wkn6trace.h ndis/wkn6sys.h
build/ndis6_pure_test build/wkn6vista_test build/wkn6vsys_test build/wkn6core_test build/wkn6nbl_test: $(WKN6_TRACE_HEADERS)

$(WKN6_SYS_TRACE_TESTS) $(WKN6_LOAD_TRACE_TESTS) build/wkn6carrier_trace_test: WKN6_TRACE_FLAGS = -DWKN6_TRACE

build/wkn6sys50_test build/wkn6load50_test build/wkn6sys50_trace_test build/wkn6load50_trace_test: WKN6_ROUTE_FLAGS = -DWKN6_NDIS50
CHECK_SELFTESTS += qa/wkn6names_test.py

# The name-table shim itself over a backend that checks the lock and the references (XP, and 2000 with -DWKN6_NDIS50).
CHECK_TESTS += build/wkn6xp2_test build/wkn6xp2_50_test
WKN6_XP2_TEST_SOURCES = qa/wkn6xp2_test.c kernel/wdmext.c kernel/bitmap.c kernel/wdxpversion.c host/hmathc.c
build/wkn6xp2_csq_test.o: kernel/csq.c include/wdm_csq.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 -fshort-wchar -D_NTDDK_ -Iqa/wkndis_host -Iinclude -include ntddk.h -c $< -o $@

build/wkn6xp2_50_test: WKN6_ROUTE_FLAGS = -DWKN6_NDIS50
build/wkn6xp2_test build/wkn6xp2_50_test: $(WKN6_XP2_TEST_SOURCES) build/wkn6xp2_csq_test.o ndis/wkn6xp2.c ndis/wkn6xp2.h kernel/wdxpirp.h kernel/wdxpstandalone.h kernel/wdxpdebug.h kernel/wdmfmt.h kernel/wdmdpfilter.h kernel/wdmdpnt.h kernel/wkcc.h kernel/wdxpversion.h kernel/wdmcpu.h kernel/wdmext.h kernel/wdmrtl.h kernel/wdxpdata.h kernel/wkw120ask.h kernel/wdmsvc.h include/wdm_csq.h include/wdm_bitmap.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=gnu11 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKN6_XP_TABLE $(WKN6_ROUTE_FLAGS) -DWK_HOST_TEST_ANY_ARCH -D_NTDDK_ -Iqa/wkndis_host -Iinclude $(WKN6_XP2_TEST_SOURCES) build/wkn6xp2_csq_test.o -o $@

# The WDM 6.00 name table builds (record 0089, section 3a): the loader asks the table for every kernel and HAL name.
build/wkn6load_table_test build/wkn6load_table_trace_test: WKN6_ROUTE_FLAGS = -DWKN6_XP_TABLE
build/wkn6load50_table_test build/wkn6load50_table_trace_test: WKN6_ROUTE_FLAGS = -DWKN6_NDIS50 -DWKN6_XP_TABLE

$(WKN6_SYS_TESTS) $(WKN6_SYS_TRACE_TESTS): qa/wkn6sys_test.c qa/wkn6sys_host.h ndis/wkn6sys.c ndis/wkn6sys_usb.h $(WKN6_TRACE_HEADERS) ndis/wkn6core.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) include/wkvercap.h kernel/pebind.h qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK6SYS_TEST $(WKN6_ROUTE_FLAGS) $(WKN6_TRACE_FLAGS) -Iqa/wkndis_host qa/wkn6sys_test.c ndis/ndis6pure.c -o $@

WKN6_SYS_WIFI_TESTS = build/wkn6sys_wifi_test build/wkn6sys50_wifi_test
WKN6_SYS_WIFI_TRACE_TESTS = $(WKN6_SYS_WIFI_TESTS:_test=_trace_test)
CHECK_TESTS += $(WKN6_SYS_WIFI_TESTS) $(WKN6_SYS_WIFI_TRACE_TESTS)
build/wkn6sys50_wifi_test build/wkn6sys50_wifi_trace_test: WKN6_ROUTE_FLAGS = -DWKN6_NDIS50
$(WKN6_SYS_WIFI_TRACE_TESTS): WKN6_TRACE_FLAGS = -DWKN6_TRACE
$(WKN6_SYS_WIFI_TESTS) $(WKN6_SYS_WIFI_TRACE_TESTS): qa/wkn6sys_test.c qa/wkn6sys_host.h ndis/wkn6sys.c ndis/wkn6sys_usb.h $(WKN6_TRACE_HEADERS) ndis/wkn6core.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) include/wkvercap.h kernel/pebind.h $(WKN6_WIFI_SOURCES) qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK6SYS_TEST $(WKN6_ROUTE_FLAGS) $(WKN6_TRACE_FLAGS) -DWKN6_NATIVE_WIFI -Iqa/wkndis_host qa/wkn6sys_test.c ndis/ndis6pure.c $(filter %.c,$(WKN6_WIFI_SOURCES)) -o $@

$(WKN6_LOAD_TESTS) $(WKN6_LOAD_TRACE_TESTS): qa/wkn6load_test.c qa/wkn6load_host.h qa/wkndis_host/ntddk.h ndis/wkn6load.c kernel/wkmodquery.h ndis/wkn6xp2.h $(WKN6_TRACE_HEADERS) ndis/wkn6wdf.c ndis/ndis6abi.h kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar $(WKN6_ROUTE_FLAGS) $(WKN6_TRACE_FLAGS) -Iqa/wkndis_host qa/wkn6load_test.c kernel/pebind.c -o $@

# WKN6R.SYS, route B on the 98 family (design record 0119): the loader's own pieces.
CHECK_TESTS += build/wkn6load9x_test build/wkn6load9x_route_0150_test
# Record 0119, amendment "Stall polls at PASSIVE_LEVEL": altered copies of the stall form.
CHECK_SELFTESTS += qa/wkn6stall_alter.py
# Record 0150, section 4.5: the NASM single-wait entry linked as built.
CHECK_TESTS += build/wkn6rwait_x86_test
build/wkn6rwait_x86_test: qa/wkn6rwait_x86_test.c ndis/wkn6rvmm.asm mk/ndis.mk | build
	nasm -f elf32 -DWK_W120_THREAD_ROUTE_0150 ndis/wkn6rvmm.asm -o build/wkn6rwait_x86.o
	$(CC) -m32 -std=gnu99 -Wall -Wextra -Werror -O2 qa/wkn6rwait_x86_test.c build/wkn6rwait_x86.o -o $@
WKN6LOAD9X_CNG = build/wkn6load9x-wkcng.o build/wkn6load9x-wkcngalg.o build/wkn6load9x-wkcngtab.o
WKN6LOAD9X_CNG_X86 = $(WKN6LOAD9X_CNG:build/wkn6load9x-%=build/wkn6load9x-x86-%)
$(WKN6LOAD9X_CNG_X86): WKN6LOAD9X_ARCH = -m32
$(WKN6LOAD9X_CNG): build/wkn6load9x-%.o: kernel/%.c
$(WKN6LOAD9X_CNG_X86): build/wkn6load9x-x86-%.o: kernel/%.c
$(WKN6LOAD9X_CNG) $(WKN6LOAD9X_CNG_X86): kernel/wkcng.h kernel/wkcngalg.h kernel/wkddk.h kernel/pebind.h qa/cng_host/ntddk.h | build
	$(CC) $(WKN6LOAD9X_ARCH) -DWK_HOST_TEST -Iqa/cng_host -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -c $(filter %.c,$^) -o $@

build/wkn6load9x_test: $(WKN6LOAD9X_CNG)
# The routed fixture binds a PE32 IAT and checks it at DriverEntry.
build/wkn6load9x_route_0150_test: WKN6LOAD9X_FLAGS = -m32 -DWK_W120_THREAD_ROUTE_0150
build/wkn6load9x_route_0150_test: $(WKN6LOAD9X_CNG_X86)
build/wkn6load9x_test build/wkn6load9x_route_0150_test: qa/wkn6load9x_test.c ndis/wkn6load9x.c ndis/wkn9xroute.h ndis/wkn6sys.h kernel/wkw120vxd.h kernel/wkw120thread_platform.h kernel/wkcc.h include/wkn51path.h kernel/pebind.c kernel/pebind.h qa/wkndis_host/ntddk.h rt/rtsha256.c rt/rtsha256.h mk/ndis.mk | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar $(WKN6LOAD9X_FLAGS) -Iqa/wkndis_host qa/wkn6load9x_test.c kernel/pebind.c rt/rtsha256.c $(filter %.o,$^) -o $@
# The glue's 98-family build (WKN6_ROUTE_9X) over the route C suite's fakes.
CHECK_TESTS += build/wkn6sys9x_test
build/wkn6sys9x_test: qa/wkn6sys9x_test.c qa/wkn6sys_test.c qa/wkn6sys_host.h ndis/wkn6sys.c ndis/wkn6sys.h ndis/wkn6rpages.h ndis/wkn6rlive.h kernel/wdxp9xversion.h kernel/wkw120vxd.h $(WKN6_TRACE_HEADERS) ndis/wkn6core.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) include/wkvercap.h kernel/pebind.h kernel/wdxpupcase.h kernel/wdxpupcase.inc qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK6SYS_TEST -DWKN6_NDIS50 -DWKN6_ROUTE_9X -Iqa/wkndis_host qa/wkn6sys9x_test.c ndis/ndis6pure.c -o $@
# The same glue with the diagnostic page watch (WKN6R_PAGEWATCH=1 kit builds).
CHECK_TESTS += build/wkn6sys9x_watch_test
build/wkn6sys9x_watch_test: build/wkn6sys9x_test
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK6SYS_TEST -DWKN6_NDIS50 -DWKN6_ROUTE_9X -DWKN6_PAGEWATCH -Iqa/wkndis_host qa/wkn6sys9x_test.c ndis/ndis6pure.c -o $@
# Route C on x64: the carrier image and the loader's carrier path (design record 0121).
# The experimental path uses the real CNG table and implementations (record 0122).
WKN6_CARRIER_CNG = build/wkn6carrier-wkcng.o build/wkn6carrier-wkcngalg.o build/wkn6carrier-wkcngtab.o
$(WKN6_CARRIER_CNG): build/wkn6carrier-%.o: kernel/%.c kernel/wkcng.h kernel/wkcngalg.h kernel/pebind.h qa/cng_host/ntddk.h kernel/wkddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK_HOST_TEST -DWK_PE64 -Iqa/cng_host -c $< -o $@

$(WKN6_CARRIER_TESTS): qa/wkn6carrier_test.c kmdf/wkwdfclient.h kmdf/wkwdfboot.h include/wkwdfroute.h include/wkwdfldr.h kmdf/wkwdfpair.h kmdf/wkwdfverify.h rt/rtsha256.c rt/rtsha256.h qa/wkn6load_host.h qa/wkndis_host/ntddk.h ndis/wkn6load.c kernel/wkmodquery.h ndis/wkn6carrier.c ndis/wkn6carrier.h kernel/wkcarload.c kernel/wkcarload.h $(WKN6_TRACE_HEADERS) ndis/wkn6wdf.c ndis/ndis6abi.h kernel/pebind.c kernel/pebind.h $(WKN6_CARRIER_CNG) | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWKN6_CNG -DWKN6_LOAD_CARRIER -DWK_PE64 -DWKN6_OWN_KMDF $(WKN6_TRACE_FLAGS) -Iqa/wkndis_host qa/wkn6carrier_test.c rt/rtsha256.c ndis/wkn6carrier.c kernel/pebind.c $(WKN6_CARRIER_CNG) -o $@
include qa/wkn6test/wkn6test.mk

# Record 0119, section 4.10: the hardware code built for the 98 family
# (WK6_HW_ROUTE_9X) over WKNDIS.SYS standing in for the native NDIS 5.0.
CHECK_TESTS += build/wkn6pci9x_test
build/wkn6pci9x_test: qa/wkn6pci9x_test.c qa/wkndis_kern.c qa/wkndis_kern.h ndis/wkndis6.c ndis/wkn6core.c ndis/wkn6names.c ndis/wkn6nbl.c ndis/wkn6hw.c ndis/wkn6hw9x.c ndis/wknlowhold.h ndis/wknchunk.h ndis/ndis6pure.c ndis/ndispure.c ndis/ndis51.c ndis/wkndisnode.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wkn6routea.c ndis/wkn6routea.h $(WKN6_NBL_HEADERS) build/ndis/wkn6routea_host.o build/ndis/wkn6pci_hw.o build/ndis/wkn6routea_dma.o | build
	$(CC) $(WKN6_ROUTE_A_FLAGS) -DWK6_TEST -DWK6_ROUTE_A_TEST -DWK6_PCI_HW -DWK6_HW_ROUTE_9X $(filter-out ndis/wkn6routea.c ndis/wkn6hw9x.c,$(filter %.c %.o,$^)) -o $@

build/wkndis_test build/wkndis_trace_test build/wkndis_rec_test build/ndis/wkn6routea_host.o: $(NDIS_DIAG_HEADERS)
$(WKN6_SYS_TESTS) $(WKN6_SYS_TRACE_TESTS) $(WKN6_SYS_WIFI_TESTS) $(WKN6_SYS_WIFI_TRACE_TESTS): $(NDIS_DIAG_HEADERS)
build/wkn6routea_test build/wkn6routea_wifi_test: $(NDIS_DIAG_HEADERS)
CHECK_TESTS += build/wk_diag_table_test
build/wk_diag_table_test: qa/wk_diag_table_test.c include/wk_diag_table.h include/wk_diag_snapshot.h include/wk_evlog.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -DWKN_WPA_HOST_LLP64 -Iqa/wkndis_host -Iinclude $< -o $@

# Record 0145's WKN51 control and routed publication over the host fakes.
CHECK_TESTS += build/wkn51vxd_diag_test build/wkn51route_diag_test build/wkn51nt_diag_test build/wkn6sys9x_diag_test build/wkn6sys_diag_test
build/wkn51nt_diag_test: qa/wkn51nt_diag_test.c qa/wkn51_test.c qa/wkn51_host.h qa/wkn51packet_host.h ndis/wkn51.c ndis/wkn51.h ndis/ndis51.c ndis/ndis51.h ndis/wkn51fmt.c ndis/wkn51fmt.h ndis/wkn51kern.h include/wdm_csq.h host/hmathc.c $(NDIS_DIAG_HEADERS) include/wk_diag_nt.h | build
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 -pthread -fshort-wchar -DWK51_TEST $< ndis/ndis51.c ndis/wkn51fmt.c host/hmathc.c -o $@

build/wkn6sys_diag_test: qa/wkn6sys_diag_test.c qa/wkn6sys_test.c qa/wkn6sys_host.h qa/wkndis_host/ntddk.h ndis/wkn6sys.c ndis/wkn6sys.h ndis/wkn6sys_usb.h ndis/wkn6core.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_TRACE_HEADERS) $(WKN6_NBL_HEADERS) $(NDIS_DIAG_HEADERS) include/wk_diag_nt.h include/wkvercap.h kernel/wkdevicesec.h kernel/pebind.h qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fno-inline -fshort-wchar -DWK6SYS_TEST -Iqa/wkndis_host $< ndis/ndis6pure.c -o $@

build/wkn51vxd_diag_test: qa/wkn51vxd_diag_test.c qa/wkn51vxd_test.c kernel/wkw120vxd.c kernel/wkw120vxd_plat.c kernel/wkw120vxd_probe.c kernel/wkw120vxd.h kernel/wkw120vxd_types.h kernel/wkavs9x.h ndis/ndisexp.c ndis/ndisexp.h include/wkvercap.h $(NDIS_DIAG_HEADERS) build/n51-test/wkn51names.c build/n51-test/wkn51detect.h mk/ndis.mk
	$(CC) -m32 -std=c11 -Wall -Wextra -Werror -O2 -DWK_N51_VXD -DWK_N51_VXD_TEST -DWK_N51_DIAG_TEST -Ikernel -Iinclude -Ibuild/n51-test $(filter-out qa/wkn51vxd_test.c,$(filter %.c,$^)) -o $@

build/wkn6sys9x_diag_test: qa/wkn6sys9x_diag_test.c qa/wkn6sys9x_test.c qa/wkn6sys_test.c qa/wkn6sys_host.h ndis/wkn6sys.c ndis/wkn6sys.h ndis/wkn6rpages.h ndis/wkn6rlive.h kernel/wdxp9xversion.h kernel/wkw120vxd.h $(WKN6_TRACE_HEADERS) ndis/wkn6core.c ndis/wkn6nbl.c ndis/ndis6pure.c $(WKN6_NBL_HEADERS) include/wkvercap.h kernel/pebind.h $(NDIS_DIAG_HEADERS) kernel/wdxpupcase.h kernel/wdxpupcase.inc qa/wkn6_library_test.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -fshort-wchar -DWK6SYS_TEST -DWKN6_NDIS50 -DWKN6_ROUTE_9X -Iqa/wkndis_host $< ndis/ndis6pure.c -o $@

build/wkn51route_diag_test: qa/wkn51route_diag_test.c qa/wkn51_test.c ndis/ndisfddi.c ndis/ndisfddi.h qa/wkn51_host.h qa/wkn51packet_host.h ndis/wknpacketsafe.h ndis/wkn51.c ndis/wkn51.h ndis/wkn51timer.h ndis/wkndisabi.h ndis/ndis51.c ndis/ndis51.h ndis/wkn51fmt.c ndis/wkn51fmt.h ndis/wkn51kern.h include/wdm_csq.h kernel/wdmfmt.h host/hmathc.c kernel/pebind.c kernel/pebind.h kernel/wkw120vxd.h include/wkn51path.h include/wkvercap.h ndis/wkn9xroute.h ndis/wknlowhold.h ndis/wkn51mdl.c ndis/wkn51mdl.h qa/wkn51mdl_host.h $(NDIS_DIAG_HEADERS) | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread -fshort-wchar -DWK51_TEST -DWK51_ROUTE_9X $< ndis/ndis51.c ndis/ndisfddi.c ndis/wkn51fmt.c host/hmathc.c kernel/pebind.c -o $@

CHECK_SELFTESTS += qa/wkn51vxd_diag_dispatch_test.py
.PHONY: check-wkn51-diag-dispatch
check-wkn51-diag-dispatch:
	python3 -B qa/wkn51vxd_diag_dispatch_test.py
