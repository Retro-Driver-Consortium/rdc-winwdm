# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# wpa.mk - the WPA and WPA2 supplicant (design record 0036; roadmap task 6.9).
# wpa_supplicant 2.12's files arrived unchanged but for CRLF line endings in
# wpa/upstream (docs/legal-provenance.md, "The supplicant"); they are built
# with the defines of their own internal crypto and with the host compiler's
# warnings off (-w), since they are third-party code kept as it came.

WPA_UP = wpa/upstream/src
WPA_DEFS = -DCONFIG_CRYPTO_INTERNAL -DINTERNAL_SHA1 -DINTERNAL_MD5 -DINTERNAL_AES
WPA_INC = -I$(WPA_UP) -I$(WPA_UP)/utils
# The test includes the upstream headers as a system's, so that their own
# unused parameters are not this repository's warnings.
WPA_SYSINC = -isystem $(WPA_UP) -isystem $(WPA_UP)/utils

# The crypto the supplicant needs for WPA-PSK and WPA2-PSK (record 0036,
# section 3.9), and the utilities it rests on.
WPA_CRYPTO = $(WPA_UP)/crypto/sha1.c $(WPA_UP)/crypto/sha1-internal.c \
	$(WPA_UP)/crypto/sha1-pbkdf2.c $(WPA_UP)/crypto/sha1-prf.c \
	$(WPA_UP)/crypto/md5.c $(WPA_UP)/crypto/md5-internal.c $(WPA_UP)/crypto/rc4.c \
	$(WPA_UP)/crypto/aes-internal.c $(WPA_UP)/crypto/aes-internal-dec.c \
	$(WPA_UP)/crypto/aes-unwrap.c
WPA_UTILS_HOST = $(WPA_UP)/utils/common.c $(WPA_UP)/utils/wpa_debug.c $(WPA_UP)/utils/os_unix.c

CHECK_TESTS += build/wpa_crypto_test
WPA_HEADERS = $(wildcard $(WPA_UP)/crypto/*.h $(WPA_UP)/utils/*.h $(WPA_UP)/common/*.h)
build/wpa_crypto_test: qa/wpa_crypto_test.c $(WPA_CRYPTO) $(WPA_UTILS_HOST) $(WPA_HEADERS) mk/wpa.mk | build
	$(CC) $(WPA_DEFS) $(WPA_SYSINC) -std=gnu99 -O2 -Wall -Wextra -Werror -c qa/wpa_crypto_test.c -o build/wpa_crypto_test.o
	$(CC) $(WPA_DEFS) $(WPA_INC) -std=gnu99 -O2 -w $(WPA_CRYPTO) $(WPA_UTILS_HOST) build/wpa_crypto_test.o -o $@

# The altered copies of the crypto (qa/wpa_crypto_alter.py), each shown to fail
# the test above; run by hand or by the batch, as the other altered copies are.
.PHONY: wpa-alter
wpa-alter:
	python3 qa/wpa_crypto_alter.py

# The WPA handshake host tests (design record 0036, step 7): the supplicant's
# state machine against an authenticator built from hostapd's src/ap, with the
# stubs of qa/wpa_auth_glue.c, over recorded and live exchanges.
WPA_AUTH = $(WPA_UP)/ap/wpa_auth.c $(WPA_UP)/ap/wpa_auth_ie.c
WPA_HS_SUPP = $(WPA_UP)/rsn_supp/wpa.c $(WPA_UP)/rsn_supp/wpa_ie.c \
	$(WPA_UP)/rsn_supp/pmksa_cache.c
WPA_HS_COMMON = $(WPA_UP)/common/wpa_common.c $(WPA_UP)/common/ieee802_11_common.c
WPA_HS_CRYPTO = $(WPA_UP)/crypto/aes-omac1.c $(WPA_UP)/crypto/aes-wrap.c \
	$(WPA_UP)/crypto/aes-internal-enc.c $(WPA_UP)/crypto/sha256.c \
	$(WPA_UP)/crypto/sha256-internal.c $(WPA_UP)/crypto/sha256-prf.c
WPA_HS_UTILS = $(WPA_UP)/utils/wpabuf.c
WPA_HS_HEADERS = $(wildcard $(WPA_UP)/ap/*.h $(WPA_UP)/eapol_auth/*.h $(WPA_UP)/radius/*.h)

CHECK_TESTS += build/wpa_handshake_test
build/wpa_handshake_test: qa/wpa_handshake_test.c qa/wpa_auth_glue.c qa/wpa_auth_glue.h \
		$(WPA_AUTH) $(WPA_HS_SUPP) $(WPA_HS_COMMON) $(WPA_CRYPTO) $(WPA_HS_CRYPTO) \
		$(WPA_UTILS_HOST) $(WPA_HS_UTILS) $(WPA_HEADERS) $(WPA_HS_HEADERS) mk/wpa.mk | build
	$(CC) $(WPA_DEFS) -DCONFIG_TESTING_OPTIONS $(WPA_SYSINC) -Iqa -std=gnu99 -O2 -Wall -Wextra -Werror -c qa/wpa_handshake_test.c -o build/wpa_handshake_test.o
	$(CC) $(WPA_DEFS) -DCONFIG_TESTING_OPTIONS $(WPA_SYSINC) -Iqa -std=gnu99 -O2 -Wall -Wextra -Werror -c qa/wpa_auth_glue.c -o build/wpa_auth_glue.o
	$(CC) $(WPA_DEFS) -DCONFIG_TESTING_OPTIONS $(WPA_INC) -std=gnu99 -O2 -w $(WPA_AUTH) $(WPA_HS_SUPP) $(WPA_HS_COMMON) \
		$(WPA_CRYPTO) $(WPA_HS_CRYPTO) $(WPA_UTILS_HOST) $(WPA_HS_UTILS) \
		build/wpa_handshake_test.o build/wpa_auth_glue.o -o $@

# The supplicant's altered copies (qa/wpa_handshake_alter.py), each shown to
# fail the handshake test; run by hand or by the batch.
.PHONY: wpa-handshake-alter
wpa-handshake-alter:
	python3 qa/wpa_handshake_alter.py

# The pure part of the supplicant's door (record 0036, section 3.3), shared by
# WKNDIS.SYS, WKNWPAP.SYS and WKNWPA.VXD.
CHECK_TESTS += build/wknwpa_test
build/wknwpa_test: qa/wknwpa_test.c ndis/wknwpa.c ndis/wknwpa.h ndis/ndispure.h include/wknwpaif.h mk/wpa.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror qa/wknwpa_test.c ndis/wknwpa.c -o $@

# The door in WKNDIS.SYS (wkndwpa.c), read by the host's own test over its
# test kernel: these join that test's prerequisites, and so its sources.
build/wkndis_test: ndis/wkndwpa.c ndis/wkndwpa.h ndis/wknwpa.c ndis/wknwpa.h include/wknwpaif.h

# The door's altered copies (qa/wpa_door_alter.py), each shown to fail the
# door's tests above; run by hand or by the batch.
.PHONY: wpa-door-alter
wpa-door-alter:
	python3 qa/wpa_door_alter.py

# WKNWPAP.SYS, the door on Windows 2000 (build_msvc.py's ndis group), held to
# its import list as the NDIS translators are.
MSVC_IMAGES += build/WKNWPAP.SYS
imports: build/WKNWPAP.SYS

# WKNWPAP.SYS, the protocol door on Windows 2000 (record 0036, section 3.3):
# its host test over a model of the system's NDIS.
CHECK_TESTS += build/wknwpap_test
build/wknwpap_test: qa/wknwpap_test.c qa/wkndis_kern.c qa/wkndis_kern.h qa/wknwpap_host/ndis.h \
		ndis/wknwpap.c ndis/wkndwpa.c ndis/wknwpa.c ndis/wknwpa.h ndis/ndispure.h ndis/wkndwpa.h \
		include/wknwpaif.h mk/wpa.mk | build
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -fshort-wchar -pthread -DWKN_DOOR_PROTOCOL \
		-Iqa/wknwpap_host -Iqa/wkndis_host -Indis -Iqa \
		qa/wknwpap_test.c qa/wkndis_kern.c ndis/wknwpap.c ndis/wkndwpa.c ndis/wknwpa.c -o $@

CHECK_TESTS += build/wpadet_test
build/wpadet_test: qa/wpadet_test.c wpa/wpadet.c wpa/wpadet.h mk/wpa.mk | build
	$(CC) -Iwpa -std=c99 -O2 -Wall -Wextra -Werror qa/wpadet_test.c wpa/wpadet.c -o $@

.PHONY: wpadet-alter
wpadet-alter:
	python3 qa/wpadet_alter.py

RT_PROGRAMS += build/WPADET.EXE
build/WPADET.EXE: wpa/wpadet_main.c wpa/wpadet.c wpa/wpadet.h $(RT32) $(RT_CON32) | build
	$(W32CC) -wx -we -fo=build/wpadet_main.obj wpa/wpadet_main.c
	$(W32CC) -wx -we -fo=build/wpadet.obj wpa/wpadet.c
	$(W32_CON) name $@ option map=build/WPADET.map file build/wpadet_main.obj,build/wpadet.obj library $(RT32)

rt-check: build/WPADET.EXE

# The supplicant programs WKWPASVC.EXE (the LocalSystem service of the NT
# family) and WKWPA.EXE (the Wireless networks window), record 0036, sections
# 3.6 and 3.7, are built by build_w32.py (build_msvc.py's w32 group) with
# Open Watcom as gui.mk's programs are, linked with the port's library
# build/wpa/libwkwpa.a (mk/wpaport.mk), and read from the build folder here as
# the package's other images are.

.PHONY: wpa-setup
wpa-setup: build/DESKTOP/WPA/SETUP.EXE
build/DESKTOP/WPA/SETUP.EXE: installer/wpasetup.nsi installer/setup_system.nsh build/WKWPA.EXE build/WKWPASVC.EXE \
    build/WKNWPAP.SYS build/WKNWPA.VXD ndis/wknwpap.inf ndis/wknwpa.inf
	mkdir -p build/DESKTOP/WPA
	makensis installer/wpasetup.nsi
