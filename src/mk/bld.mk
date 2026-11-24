# The SDK archives, the package (the GUI programs, the Explorer installer) and
# the media; included by src/Makefile.
#
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

sdk: build/libwinwdm.a build/libwinwdm-vmm.a

.PHONY: package
package: kernel sdk build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/FEAUDIO/QEMUAUD.INF \
    build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE
	python3 installer/build_gui.py
	mkdir -p build/DESKTOP
	makensis -V2 installer/desktop.nsi

.PHONY: media
media: package
	sh installer/mkmedia.sh
