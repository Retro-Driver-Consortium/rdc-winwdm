#!/bin/sh
# Use the locally provisioned cloud toolchain. No system installation is needed.
# The kernel images and the test drivers are built first on a Windows build
# host by src/installer/build_msvc.py (MSVC 6.0 and the DDKs, design record
# 0028); copy its src/build folder here before running this script.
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
