# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/wpaprog_test build/wpaprog_service_test build/wpaprog_client_test
CHECK_TESTS += build/wpaprog_random_test
CHECK_SELFTESTS += qa/check_i386_test.py
# The icons of WKWPA.EXE against the grids that draw them.
CHECK_SELFTESTS += resources/wpaicons.py
WPAPROG = wpa/prog/wkwpaui.c wpa/prog/wkwpasd.c
WPAPROG_HEADERS = wpa/prog/wkwpaui.h wpa/prog/wkwpasd.h wpa/prog/wkwpastatewords.h wpa/port/wkwpa.h
# wpa/port by quoted includes only: its stdio.h and ctype.h are the library's,
# not the host's.
WPAPROG_FLAGS = $(WPA_DEFS) $(WPA_SYSINC) -iquote wpa/port -Iwpa/prog -std=gnu99 -O2 -Wall -Wextra -Werror
build/wpaprog_host_under_test.h: wpa/prog/wkwpahost.c qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --host-header $@

build/wpaprog_test: qa/wpaprog_test.c build/wpaprog_host_under_test.h $(WPAPROG) $(WPAPROG_HEADERS) $(WPA_CRYPTO) $(WPA_UTILS_HOST) $(WPA_HEADERS) mk/wpaprog.mk qa/wifi_fixture.h | build
	$(CC) $(WPAPROG_FLAGS) -Ibuild -c qa/wpaprog_test.c -o build/wpaprog_test.o
	$(CC) $(WPAPROG_FLAGS) -Dmalloc=wpaprog_malloc -c wpa/prog/wkwpaui.c -o build/wkwpaui.o
	$(CC) $(WPAPROG_FLAGS) -c wpa/prog/wkwpasd.c -o build/wkwpasd.o
	$(CC) $(WPA_DEFS) $(WPA_INC) -std=gnu99 -O2 -w $(WPA_CRYPTO) $(WPA_UTILS_HOST) build/wpaprog_test.o build/wkwpaui.o build/wkwpasd.o -o $@

build/wpaprog_service_under_test.h: wpa/prog/wkwpasvc.c wpa/prog/wkwpaui.h qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --service-header $@

build/wpaprog_service_test: qa/wpaprog_service_test.c build/wpaprog_service_under_test.h
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Ibuild qa/wpaprog_service_test.c -o $@

build/wpaprog_client_under_test.h: wpa/prog/wkwpa.c wpa/prog/wkwpapipe.c wpa/prog/wkwpadlg.c wpa/prog/wkwpadlg.h qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --client-header $@

build/wpaprog_client_test: qa/wpaprog_client_test.c build/wpaprog_client_under_test.h qa/wifi_fixture.h wpa/prog/wkwpaui.c $(WPAPROG_HEADERS) mk/wpaprog.mk
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Ibuild -iquote wpa/port -Iwpa/prog $< wpa/prog/wkwpaui.c -o $@

build/wpaprog_random_under_test.h: wpa/port/wkwpaos.c qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --random-header $@

build/wpaprog_random_log.c: wpa/port/wkwpalog.c qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --random-log $@

build/wpaprog_random_log.o: build/wpaprog_random_log.c $(WPA_UP)/utils/wpa_debug.c $(WPA_HEADERS) mk/wpaprog.mk
	$(CC) $(WPA_SYSINC) -std=gnu99 -O2 -DCONFIG_DEBUG_FILE -w -c $< -o $@

build/wpaprog_random_test: qa/wpaprog_random_test.c build/wpaprog_random_under_test.h build/wpaprog_random_log.o $(WPA_HEADERS) wpa/port/wkwpa.h mk/wpaprog.mk
	$(CC) $(WPA_SYSINC) -iquote wpa/port -std=gnu99 -O2 -Wall -Wextra -Werror -Ibuild $< build/wpaprog_random_log.o -o $@

# The window-free model of the Wi-Fi client windows below XP (design record
# 0126, section 4), over wkwpaui.c with a stand-in PMK.
CHECK_TESTS += build/wpanet_test
build/wpanet_test: qa/wpanet_test.c wpa/prog/wkwpanet.c wpa/prog/wkwpanet.h wpa/prog/wkwpaui.c $(WPAPROG_HEADERS) mk/wpaprog.mk qa/wifi_fixture.h | build
	$(CC) -iquote wpa/port -Iwpa/prog -std=gnu99 -O2 -Wall -Wextra -Werror qa/wpanet_test.c wpa/prog/wkwpanet.c wpa/prog/wkwpaui.c -o $@

.PHONY: wpaprog-alter
wpaprog-alter:
	python3 qa/wpaprog_alter.py
