# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
#
# wpaport.mk - the supplicant port's door client (design record 0036, step 4,
# sections 3.3 and 3.6): the pure transport core over the door of
# include/wknwpaif.h, driven through a table of door operations so the build
# host's test can model the door, and its host test.

CHECK_TESTS += build/wpaport_test
build/wpaport_test: qa/wpaport_test.c wpa/port/wkwpadr.c wpa/port/wkwpadr.h include/wknwpaif.h mk/wpaport.mk | build
	$(CC) -std=gnu99 -O2 -Wall -Wextra -Werror qa/wpaport_test.c wpa/port/wkwpadr.c -o $@

# The door client's altered copies (qa/wpaport_alter.py), each shown to fail
# the test above; run by hand or by the batch, as the other altered copies are.
.PHONY: wpaport-alter
wpaport-alter:
	python3 qa/wpaport_alter.py

# Win32 library sources. Force-include wkwpacfg.h for all sources and
# wkwpaws.h additionally for upstream src/utils/eloop_win.c alone.
WPA_PORT_SRC = wpa/port/wkwpadr.c wpa/port/wkwpa.c wpa/port/wkwpapk.c \
               wpa/port/wkwpaev.c wpa/port/wkwpal2.c wpa/port/wkwpaos.c \
               wpa/port/wkwpaws.c wpa/port/wkwpactl.c wpa/port/wkwpaw32.c

# Extra Win32 runtime sources of build_wpalib.py (build_w32.py stays shared).
RT32_WPA = rt/rtwpa.c rt/rtfd32.c
CHECK_TESTS += build/rt_wpa_test
RT_WPA_HOST = rt/rtstr.c rt/rtconv.c rt/rtfmt.c rt/rtfile.c rt/rtwpa.c qa/rt_host/wkos.c qa/rt_wpa_test.c
build/rt_wpa_test: $(RT_WPA_HOST) rt/wkrt.h rt/rtfmt32.h qa/rt_host/wpa_names.h | build
	$(CC) -m32 -std=gnu99 -O1 -fno-builtin -Wall -Wextra -Werror -D__NO_CTYPE -include qa/rt_host/wpa_names.h -Irt $(RT_WPA_HOST) -o $@
