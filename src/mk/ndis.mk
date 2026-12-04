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

CHECK_TESTS += build/pebind_test build/ndis51_test build/ndis_pure_test build/wkndis_test build/wkn95_test build/ndisexp_test

build/ndisexp.vectors: qa/ndisexp_vectors.py qa/vxd_export_tables.py qa/wdm_level_surface.py qa/host_resolve.py | build
	python3 -B $< $@.tmp && mv $@.tmp $@

build/ndisexp_test: qa/ndisexp_test.c ndis/ndisexp.c ndis/ndisexp.h build/ndisexp.vectors | build
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# WKNDIS.SYS, built by build_msvc.py (group ndis); held to its import list by
# make imports (mk/bld.mk).
MSVC_IMAGES += build/WKNDIS.SYS
# WKNDIS95.SYS, the translator for Windows 95, from the same group.
MSVC_IMAGES += build/WKNDIS95.SYS

build/ndis/layout.o: ndis/ndislayout.c ndis/wkndisabi.h ndis/ndispure.h | build/ndis
	$(CC32) $(DRIVER_CFLAGS) -std=gnu11 -c $< -o $@

build/ndis:
	mkdir -p $@

build/ndis_pure_test: qa/ndis_pure_test.c ndis/ndispure.c ndis/ndispure.h include/wkvercap.h build/ndis/layout.o | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@
WKNDIS_SEEDS ?= 24

build/hpnp_netcfg_under_test.h: qa/hpnp_netcfg_test.py host/hpnp.c host/hkernel.c host/hpnp_pdo.c ndis/wkndis.c | build
	python3 -B $< --extract $@.tmp && mv $@.tmp $@

build/wkndis_test: build/hpnp_netcfg_under_test.h qa/hpnp_netcfg_test.c host/htree.c host/htree.h host/husb_bridge.h qa/wkndis_test.c qa/wkndis_kern.c qa/wkndis_kern.h qa/wkndis_host/ntddk.h ndis/wkndis.c ndis/wkndis.h ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h ndis/ndis51.c ndis/ndis51.h ndis/wkndisnode.c ndis/wkndisnode.h include/wkvercap.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWK_NETCFG_NDIS_TEST -Ibuild -Iqa/wkndis_host -Indis -Iqa $(filter %.c,$^) -o $@

.PHONY: wkndis-check
wkndis-check: build/wkndis_test
	./build/wkndis_test $(WKNDIS_SEEDS)

# The Windows 95 translator's host test (design record 0030, sections 3.5 to
# 3.9): ndis/wkn95.c over a fake NDIS.VXD, VMM, CONFIGMG and host.
build/wkn95_test: qa/wkn95_test.c ndis/wkn95.c ndis/wkn95.h ndis/wkndisif.h ndis/wkndisabi.h ndis/ndispure.c ndis/ndispure.h include/wkvercap.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -DWKN95_HOST_TEST -Indis $(filter %.c,$^) -o $@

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
CHECK_SELFTESTS += qa/ndis_package.py

build/wkntr_test: include/wkvercap.h
build/wkntr_test: qa/wkntr_test.c ndis/wkntr.c ndis/wkntr.h ndis/wknimage.c ndis/wknimage.h ndis/wkndisif.h ndis/ndispure.c ndis/ndispure.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -pthread $(filter %.c,$^) -o $@

CHECK_SELFTESTS += qa/ndis51_inventory.py

build/ndis51_test: qa/ndis51_test.c ndis/ndis51.c ndis/ndis51.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

build/pebind_test: qa/pebind_test.c kernel/pebind.c kernel/pebind.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 $(filter %.c,$^) -o $@

# The Windows 2000 loader stubs and their concurrent fake-system reading.
MSVC_IMAGES += build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS
imports: build/WKN51.SYS build/WKN51U.SYS build/WKN51K.SYS
CHECK_TESTS += build/wkn51_test build/wkn51route_test build/wkn51wdf_test

build/wkn51route_test: CPPFLAGS += -DWK51_ROUTE_9X
build/wkn51wdf_test: CPPFLAGS += -DWK51_WDF
build/wkn51wdf_test: ndis/wkn51wdf.c kernel/pebind.c
build/wkn51_test build/wkn51route_test build/wkn51wdf_test: qa/wkn51_test.c qa/wkn51_host.h qa/wkn51packet_host.h ndis/wkn51.c ndis/wkn51.h ndis/wkndisabi.h ndis/ndis51.c ndis/ndis51.h kernel/pebind.h include/wkn51path.h | build
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -O2 -pthread -DWK51_TEST $(filter-out ndis/wkn51.c,$(filter %.c,$^)) -o $@

# The native Windows 98 and Me supplements, built by ndis51vxd.
NDIS51_9X_IMAGES = build/N51/WKN51.VXD build/N51/WKN50F.SYS build/N51/WKN51L.SYS build/N51/WKN51M.SYS build/N51/WKN51R.SYS
MSVC_IMAGES += $(NDIS51_9X_IMAGES)
imports: $(NDIS51_9X_IMAGES)

CHECK_TESTS += build/wkn50fe_test build/wkn51vxd_test build/wkn51lib_test build/wkn51lib_safe_test
build/wkn50fe_test: qa/wkn50fe_test.c ndis/wkn50fe.c qa/wkn50fe_host.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c99 -Wall -Wextra -Werror -DWK50_TEST -Iqa $(filter %.c,$^) -o $@

# Both native library builds use the production source over host NDIS fakes.
WKN51_LIB_TEST_SOURCES = qa/wkn51lib_test.c ndis/wkn51.c ndis/ndis51.c
WKN51_LIB_TEST_HEADERS = qa/wkn51_host.h qa/wkn51packet_host.h ndis/wkn51.h ndis/wkndisabi.h ndis/ndis51.h kernel/wkw120vxd.h kernel/pebind.h
build/wkn51lib_safe_test: CPPFLAGS += -DWK51_QUERY_SAFE
build/wkn51lib_test build/wkn51lib_safe_test: $(WKN51_LIB_TEST_SOURCES) $(WKN51_LIB_TEST_HEADERS) | build
	$(CC) $(CPPFLAGS) -std=c11 -Wall -Wextra -Werror -O2 -DWK51_TEST -DWK51_9X $(filter %.c,$^) -o $@

CHECK_SELFTESTS += qa/wkn51vxd_alter.py

build/n51-test/wkn51names.c build/n51-test/wkn51detect.h build/n51-test/wkn50f.def &: installer/wkn51list.py installer/mkdetect.py | build
	python3 -B installer/wkn51list.py build/n51-test

build/wkn51vxd_test: qa/wkn51vxd_test.c kernel/wkw120vxd.c kernel/wkw120vxd_plat.c kernel/wkw120vxd_probe.c kernel/wkw120vxd.h ndis/ndisexp.c ndis/ndisexp.h include/wkvercap.h build/n51-test/wkn51names.c build/n51-test/wkn51detect.h build/n51-test/wkn50f.def
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -DWK_N51_VXD -DWK_N51_VXD_TEST -Ikernel -Iinclude -Ibuild/n51-test $(filter %.c,$^) -o $@

# The NT 3.1 MAC and its shared NT helpers over kernel lock and NDIS fakes.
CHECK_TESTS += build/wkn31mac_test
build/wkn31mac_test: qa/wkn31mac_test.c ndis/wkn31mac.c ndis/wkntrnt.c ndis/wkntrnt.h ndis/wkntrabi.h ndis/wkntr.h ndis/wknimage.h ndis/wkndisabi.h ndis/wkndisif.h qa/wkndis_host/ntddk.h | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -Iqa/wkndis_host -Indis -Iqa $< -o $@
