# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

CHECK_TESTS += build/wpaprog_test build/wpaprog_service_test build/wpaprog_client_test
CHECK_SELFTESTS += qa/check_i386_test.py
WPAPROG = wpa/prog/wkwpaui.c wpa/prog/wkwpasd.c
WPAPROG_HEADERS = wpa/prog/wkwpaui.h wpa/prog/wkwpasd.h wpa/port/wkwpa.h
# wpa/port by quoted includes only: its stdio.h and ctype.h are the library's,
# not the host's.
WPAPROG_FLAGS = $(WPA_DEFS) $(WPA_SYSINC) -iquote wpa/port -Iwpa/prog -std=gnu99 -O2 -Wall -Wextra -Werror
build/wpaprog_test: qa/wpaprog_test.c $(WPAPROG) $(WPAPROG_HEADERS) $(WPA_CRYPTO) $(WPA_UTILS_HOST) $(WPA_HEADERS) mk/wpaprog.mk | build
	$(CC) $(WPAPROG_FLAGS) -c qa/wpaprog_test.c -o build/wpaprog_test.o
	$(CC) $(WPAPROG_FLAGS) -c wpa/prog/wkwpaui.c -o build/wkwpaui.o
	$(CC) $(WPAPROG_FLAGS) -c wpa/prog/wkwpasd.c -o build/wkwpasd.o
	$(CC) $(WPA_DEFS) $(WPA_INC) -std=gnu99 -O2 -w $(WPA_CRYPTO) $(WPA_UTILS_HOST) build/wpaprog_test.o build/wkwpaui.o build/wkwpasd.o -o $@

build/wpaprog_service_under_test.h: wpa/prog/wkwpasvc.c wpa/prog/wkwpaui.h qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --service-header $@

build/wpaprog_service_test: qa/wpaprog_service_test.c build/wpaprog_service_under_test.h
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Ibuild qa/wpaprog_service_test.c -o $@

build/wpaprog_client_under_test.h: wpa/prog/wkwpa.c wpa/prog/wkwpaui.h qa/wpaprog_alter.py | build
	python3 qa/wpaprog_alter.py --client-header $@

build/wpaprog_client_test: qa/wpaprog_client_test.c build/wpaprog_client_under_test.h
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Ibuild qa/wpaprog_client_test.c -o $@

.PHONY: wpaprog-alter
wpaprog-alter:
	python3 qa/wpaprog_alter.py
