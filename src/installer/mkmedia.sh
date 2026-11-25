#!/bin/sh
# Writes the distribution floppies, one 1.44 MB image per edition (docs/roadmap.md,
# question 133): build/WIN3.IMA, build/NT3.IMA and build/DESKTOP.IMA. Each holds
# README.TXT and its edition's folder; mcopy fails with "Disk full" when an
# edition no longer fits, and the free space of each image is printed.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d build/disk.XXXXXX)
trap 'rm -f "$work"/*.IMA "$work/README.TXT"; rmdir "$work"' EXIT
sed 's/$/\r/' installer/DISK.TXT > "$work/README.TXT"

# newdisk EDITION LABEL: a formatted image holding README.TXT and EDITION's SETUP.EXE.
newdisk() {
    mformat -C -i "$work/$1.IMA" -f 1440 -v "$2" ::
    mcopy -i "$work/$1.IMA" "$work/README.TXT" ::
    mmd -i "$work/$1.IMA" "::$1"
    mcopy -i "$work/$1.IMA" "build/$1/SETUP.EXE" "::$1"
}

newdisk WIN3 WDMWIN3
mcopy -i "$work/WIN3.IMA" build/WIN3/INFO.EXE build/WIN3/UNINST.EXE ::WIN3
mcopy -i "$work/WIN3.IMA" build/WIN3/*.386 ::WIN3

newdisk NT3 WDMNT3
mcopy -i "$work/NT3.IMA" build/NT3/INFO.EXE build/NT3/UNINST.EXE ::NT3
mcopy -i "$work/NT3.IMA" build/NT3/*.SYS ::NT3
mmd -i "$work/NT3.IMA" ::HOST
mcopy -i "$work/NT3.IMA" build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE ::HOST

newdisk DESKTOP WDMDESK

for edition in WIN3 NT3 DESKTOP; do
    mv "$work/$edition.IMA" "build/$edition.IMA"
    echo "$edition.IMA: $(mdir -i "build/$edition.IMA" :: | grep 'bytes free' | sed 's/^ *//')"
done
