#!/bin/sh
# Use the locally provisioned cloud toolchain. No system installation is needed.
# The kernel images and the test drivers are built first on a Windows build
# host by src/installer/build_msvc.py (MSVC 6.0 and the DDKs, design record
# 0028), including group wkn6 for WKN62K. Build the XP-family stubs and
# AMD64 protocol door with WDK 7.1 (build_x64.py wkn6xp wkn6x64
# wknwpapx64), and the own KMDF loader (build_msvc.py wdfldr) and x86
# framework (build_kmdf.py) whose identities the XP child checks. Build
# WKS600 with build_msvc.py w600s and build_x64.py wks600l wks600u
# (--out src/build/W600SX64). Copy
# the builders' outputs into src/build before running this script. Include
# w120, wkw120vxd and ndis51vxd, their three .ROUTE receipts and the
# .thread-provider-build claim. The package checks these before embedding
# the images in Desktop Setup.
set -eu
cd "$(dirname "$0")/.."
WDM_TOOLS=${WDM_TOOLS:-/workspace/.wdm-tools}
tools_root=$WDM_TOOLS/root
export WATCOM="$WDM_TOOLS/watcom"
export NSISDIR="$WDM_TOOLS/nsis-i386"
export PATH="$tools_root/usr/bin:$WATCOM/binl64:$PATH"
export LD_LIBRARY_PATH="$tools_root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# Every image is finished before check-imports reads one: make check runs in a
# second invocation, after this one has built the package, the Win16 program
# and the test images. In one parallel invocation the check, which has no
# dependencies of its own, could read an image still being written or one not
# yet made (src/mk/bld.mk).
export CC32=i686-w64-mingw32-gcc-win32
make -j2 package build/KITCHK.EXE imports imports-package
make check tree-check
python3 qa/check_media.py
python3 installer/release.py
