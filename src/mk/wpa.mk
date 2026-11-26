# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# wpa.mk - the WPA and WPA2 supplicant (design record 0036; roadmap task 6.9).
# wpa_supplicant 2.11's files arrived unchanged but for CRLF line endings in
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
