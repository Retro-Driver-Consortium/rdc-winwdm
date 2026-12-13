# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# wpaport.mk - the supplicant port (design record 0036, step 4, sections 3.3
# and 3.6): the door client over include/wknwpaif.h, its host test, and the
# supplicant's library built with the i686 MinGW-w64 GCC freestanding (roadmap
# question 496), which Open Watcom 2's linker links into the programs.

CHECK_TESTS += build/wpaport_test build/wpaev_test build/wpawzc_test
build/wpaport_test: qa/wpaport_test.c wpa/port/wkwpadr.c wpa/port/wkwpadr.h include/wknwpaif.h mk/wpaport.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror qa/wpaport_test.c wpa/port/wkwpadr.c -o $@

# The Wireless Zero Configuration decision and the choice of adapter (record
# 0036, section 3.11) over model calls.
build/wpawzc_test: qa/wpawzc_test.c wpa/port/wkwpawzc.c wpa/port/wkwpawzc.h include/wknwpaif.h mk/wpaport.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror qa/wpawzc_test.c wpa/port/wkwpawzc.c -o $@

# The network being joined, added to STATUS (wpa/port/wkwpajoin.h), over the
# upstream utilities it calls, built as wpa_crypto_test builds them.
CHECK_TESTS += build/wpajoin_test
build/wpajoin_test: qa/wpajoin_test.c wpa/port/wkwpajoin.c wpa/port/wkwpajoin.h $(WPA_UTILS_HOST) $(WPA_HEADERS) mk/wpaport.mk | build
	$(CC) $(WPA_DEFS) $(WPA_SYSINC) -std=gnu99 -O2 -Wall -Wextra -Werror -c qa/wpajoin_test.c -o build/wpajoin_test.o
	$(CC) $(WPA_DEFS) $(WPA_SYSINC) -std=gnu99 -O2 -Wall -Wextra -Werror -c wpa/port/wkwpajoin.c -o build/wkwpajoin_host.o
	$(CC) $(WPA_DEFS) $(WPA_INC) -std=gnu99 -O2 -w $(WPA_UTILS_HOST) build/wpajoin_test.o build/wkwpajoin_host.o -o $@

build/wpaev_test: qa/wpaev_test.c wpa/port/wkwpaevq.c wpa/port/wkwpaevq.h wpa/port/wkwpadr.h include/wknwpaif.h mk/wpaport.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror qa/wpaev_test.c wpa/port/wkwpaevq.c -o $@

# The door client and event queue's altered copies (qa/wpaport_alter.py),
# each required to fail its named test; run by hand or by the batch.
.PHONY: wpaport-alter
wpaport-alter:
	python3 qa/wpaport_alter.py

# The library's sources: the port, the upstream files (unchanged, as they
# arrived) and the run time's own C files, which supply the C library names
# the port and the upstream files call. wkwpacfg.h is force-included in all,
# wkwpaws.h additionally in upstream src/utils/eloop_win.c alone.
# wkwpalog.c includes the upstream logger with the binary dump entry points
# replaced.
WPA_PORT_SRC = wpa/port/wkwpadr.c wpa/port/wkwpa.c wpa/port/wkwpapk.c \
               wpa/port/wkwpaev.c wpa/port/wkwpaevq.c wpa/port/wkwpal2.c wpa/port/wkwpaos.c \
               wpa/port/wkwpaws.c wpa/port/wkwpactl.c wpa/port/wkwpaw32.c \
               wpa/port/wkwpahelp.c wpa/port/wkwpalog.c \
               wpa/port/wkwpawzc.c wpa/port/wkwpawzc32.c wpa/port/wkwpajoin.c
WPA_UPSTREAM = \
	wpa/upstream/wpa_supplicant/bss.c \
	wpa/upstream/wpa_supplicant/bssid_ignore.c \
	wpa/upstream/wpa_supplicant/config.c \
	wpa/upstream/wpa_supplicant/config_winreg.c \
	wpa/upstream/wpa_supplicant/ctrl_iface.c \
	wpa/upstream/wpa_supplicant/eap_register.c \
	wpa/upstream/wpa_supplicant/events.c \
	wpa/upstream/wpa_supplicant/notify.c \
	wpa/upstream/wpa_supplicant/scan.c \
	wpa/upstream/wpa_supplicant/twt.c \
	wpa/upstream/wpa_supplicant/wpa_supplicant.c \
	wpa/upstream/wpa_supplicant/wpas_glue.c \
	wpa/upstream/src/common/hw_features_common.c \
	wpa/upstream/src/common/ieee802_11_common.c \
	wpa/upstream/src/common/ptksa_cache.c \
	wpa/upstream/src/common/wpa_common.c \
	wpa/upstream/src/crypto/aes-internal-dec.c \
	wpa/upstream/src/crypto/aes-internal-enc.c \
	wpa/upstream/src/crypto/aes-internal.c \
	wpa/upstream/src/crypto/aes-omac1.c \
	wpa/upstream/src/crypto/aes-unwrap.c \
	wpa/upstream/src/crypto/crypto_internal.c \
	wpa/upstream/src/crypto/md5-internal.c \
	wpa/upstream/src/crypto/md5.c \
	wpa/upstream/src/crypto/rc4.c \
	wpa/upstream/src/crypto/sha1-internal.c \
	wpa/upstream/src/crypto/sha1-pbkdf2.c \
	wpa/upstream/src/crypto/sha1-prf.c \
	wpa/upstream/src/crypto/sha1.c \
	wpa/upstream/src/crypto/sha256-internal.c \
	wpa/upstream/src/crypto/sha256-prf.c \
	wpa/upstream/src/crypto/sha256.c \
	wpa/upstream/src/crypto/sha384-internal.c \
	wpa/upstream/src/crypto/sha512-internal.c \
	wpa/upstream/src/crypto/tls_none.c \
	wpa/upstream/src/drivers/driver_common.c \
	wpa/upstream/src/drivers/driver_ndis.c \
	wpa/upstream/src/drivers/drivers.c \
	wpa/upstream/src/rsn_supp/pmksa_cache.c \
	wpa/upstream/src/rsn_supp/preauth.c \
	wpa/upstream/src/rsn_supp/wpa.c \
	wpa/upstream/src/rsn_supp/wpa_ie.c \
	wpa/upstream/src/utils/bitfield.c \
	wpa/upstream/src/utils/common.c \
	wpa/upstream/src/utils/config.c \
	wpa/upstream/src/utils/crc32.c \
	wpa/upstream/src/utils/eloop_win.c \
	wpa/upstream/src/utils/ip_addr.c \
	wpa/upstream/src/utils/wpabuf.c
WPA_RT = rt/rtstr.c rt/rtconv.c rt/rtfmt.c rt/rtfile.c rt/rtw32.c rt/rtwpa.c rt/rtfd32.c

# The library's compiler and archiver. Freestanding, with no C library or
# compiler library of GCC's or MinGW's; the run time's own stdio.h and ctype.h
# in wpa/port come before MinGW's, so the C library calls stay on the
# project's functions of rt/.
WPA_CC = i686-w64-mingw32-gcc
WPA_AR = i686-w64-mingw32-ar
WPA_NM = i686-w64-mingw32-nm
WPA_OBJDUMP = i686-w64-mingw32-objdump
# The Open Watcom programs, Win32's thread start and its callbacks give a
# 4-byte-aligned stack; GCC then realigns where it needs more. NT runs on
# pre-Pentium Pro CPUs, so the cross compiler must not assume i686 instructions.
WPA_CFLAGS = -std=gnu99 -O2 -ffreestanding -fno-builtin -fno-stack-protector \
	-march=i386 -mincoming-stack-boundary=2 \
	-fno-asynchronous-unwind-tables -fno-ident -include wpa/port/wkwpacfg.h \
	-Iwpa/port -Iwpa/upstream/src -Iwpa/upstream/src/utils \
	-Iwpa/upstream/wpa_supplicant -Irt

# The oldest targets need the port's own interlocked exchange.
WPA_CHECK_INTERLOCKED = awk '$$NF ~ /^__imp__Interlocked/ { print "unexpected WPA import: " $$NF; failed = 1 } END { exit failed }'

.PHONY: wpa-interlocked-test
check: wpa-interlocked-test
wpa-interlocked-test: | build/wpa
	printf '%s\n' '#include <windows.h>' 'static volatile LONG a; int f(void) { return InterlockedExchange(&a, 1); }' | \
	    $(WPA_CC) $(WPA_CFLAGS) -x c -c -o build/wpa/interlocked-test.o -
	$(WPA_NM) -u build/wpa/interlocked-test.o > build/wpa/interlocked-test.undef
	@$(WPA_CHECK_INTERLOCKED) build/wpa/interlocked-test.undef >&2
	@echo "WPA interlocked exchange import check passed"

WPA_LIB = build/wpa/libwkwpa.a
build/wpa:
	mkdir -p $@

$(WPA_LIB): $(WPA_UPSTREAM) wpa/upstream/src/utils/wpa_debug.c $(WPA_PORT_SRC) $(WPA_RT) rt/wkrt.h rt/rtfmt32.h \
    wpa/port/wkwpacfg.h wpa/port/wkwpaws.h wpa/port/stdio.h wpa/port/ctype.h mk/wpaport.mk installer/check_i386.py \
    $(wildcard wpa/port/*.h wpa/port/ddk/*.h) include/wknwpaif.h include/wk_gate.h \
    $(shell find wpa/upstream -name '*.h') | build/wpa
	rm -rf build/wpa/obj && mkdir -p build/wpa/obj
	for s in $(WPA_UPSTREAM); do \
	    o=build/wpa/obj/$$(echo $$s | tr / _).o; \
	    extra=""; case $$s in */eloop_win.c) extra="-include wpa/port/wkwpaws.h";; esac; \
	    $(WPA_CC) -c $(WPA_CFLAGS) $$extra -w -o $$o $$s || exit 1; \
	done
	for s in $(WPA_PORT_SRC) $(WPA_RT); do \
	    o=build/wpa/obj/$$(echo $$s | tr / _).o; \
	    $(WPA_CC) -c $(WPA_CFLAGS) -Wall -Wextra -Werror -o $$o $$s || exit 1; \
	done
	@set -e; \
	trap 'rm -f $@.tmp $@.tmp.*' 0; \
	trap 'exit 1' 1 2 3 15; \
	rm -f $@.tmp; \
	$(WPA_AR) rcs $@.tmp build/wpa/obj/*.o; \
	python3 installer/check_i386.py --objdump $(WPA_OBJDUMP) $@.tmp; \
	$(WPA_NM) -A -u $@.tmp > $@.tmp.undef.raw || exit 1; \
	$(WPA_NM) -A -g --defined-only $@.tmp > $@.tmp.def.raw || exit 1; \
	awk '{print $$NF}' $@.tmp.undef.raw > $@.tmp.undef; \
	sort -u -o $@.tmp.undef $@.tmp.undef; \
	awk '{print $$NF}' $@.tmp.def.raw > $@.tmp.def; \
	sort -u -o $@.tmp.def $@.tmp.def; \
	comm -23 $@.tmp.undef $@.tmp.def > $@.tmp.remaining; \
	awk '!/^__imp__[^@[:space:]]+@[0-9]+$$/' $@.tmp.remaining > $@.tmp.bad; \
	if [ -s $@.tmp.bad ]; then \
	    echo "libwkwpa.a: names undefined in the library and not Win32 imports:"; \
	    cat $@.tmp.bad; \
	    exit 1; \
	fi; \
	$(WPA_CHECK_INTERLOCKED) $@.tmp.undef.raw >&2; \
	mv -f $@.tmp $@
	@echo "libwkwpa.a: undefined names check passed"

# The run time's host test of the supplicant's additions, qa/rt_wpa_test.c:
# built with the host's compiler, 32-bit, the run time's portable files under
# renamed names (qa/rt_host/wpa_names.h), and the division helpers of
# wpa/port/wkwpahelp.c against the host's arithmetic.
RT_WPA_HOST = rt/rtstr.c rt/rtconv.c rt/rtfmt.c rt/rtfile.c rt/rtwpa.c \
    wpa/port/wkwpahelp.c qa/rt_host/wkos.c qa/rt_wpa_test.c
CHECK_TESTS += build/rt_wpa_test
build/rt_wpa_test: $(RT_WPA_HOST) rt/wkrt.h rt/rtfmt32.h qa/rt_host/wpa_names.h | build
	$(CC) -m32 -std=gnu99 -O1 -fno-builtin -Wall -Wextra -Werror -D__NO_CTYPE -include qa/rt_host/wpa_names.h -Irt \
	    $(RT_WPA_HOST) -o $@
