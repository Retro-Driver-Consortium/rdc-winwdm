# Building, the PCI test device and QEMU

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md: the sections "PCI test device", "Build on Linux" and "QEMU". The wording is unchanged.

## PCI test device

Attach QEMU's `pci-testdev` to the root PCI bus, then choose **PCI test** in WINWDM Info. The diagnostic finds PCI ID `1b36:0005`, reads its assigned I/O BAR, and supplies a translated port resource to the function driver in `src/kernel/pci_device.c`. The driver validates the device's test header and reads its counter after two writes. The legacy bus adapter sends start, stop, restart, remove and D3/D0 requests. The test checks that I/O is rejected while stopped, powered down, and after removal. Removal also waits for a protected asynchronous request to complete. These transitions belong to this device's private test bus. On a uniprocessor x86 PC whose NT HAL has no PCI bus handler, the explicit diagnostic reads PCI configuration mechanism 1 and restores the selector after each cycle. It translates the assigned I/O range through the PC's ISA port space. The reading of this path on Microsoft NT 3.1 is in [testing/readme-results.md](testing/readme-results.md). [QEMU device specification](https://www.qemu.org/docs/master/specs/pci-testdev.html)

The native QA executable `bin/KITCHK.EXE /pci=1.00` requires the named target and PCI result. Use `/pci` to accept any of the six targets. It records the active selection and writes `KITCHK.TXT` beside itself. On Win9x the VxD validates all return values internally. The Win32 caller receives a success code and zero output bytes. On NT the counter and filter bits are returned to the caller.

## Build on Linux

From the WINWDM directory in the provisioned cloud workspace, run `sh src/installer/cloud-build.sh` to rebuild the kit, verify the installer folders and stage the deliverables in `bin/`. Set `WDM_TOOLS` if the provisioned tool tree was moved.

The kernel images (`WINWDM.SYS` and the `W1xx.SYS` targets, `WDMHOST.SYS`, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, the NDIS 5 miniport host `WKNDIS.SYS` and its translators `WKNDIS95.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS`, the Windows 95 native NDIS loader stub `RDCN95.SYS`, `WINWDM.386` and the `W1xx.386` targets), the Windows 95 class library `PORTCLS.SYS` (`WIN95/PORTCLS.SYS`) and the test drivers are built first, on Windows, with MSVC 6.0 and the DDKs, by one script:

```
python src/installer/build_msvc.py --msvc <MSVC 6.0> --w2kddk <Windows 2000 DDK> --nt4ddk <NT 4.0 DDK>/ddk --nasm <nasm.exe> --jwlink <JWlink.exe> --watcom <Open Watcom 2> nt class host tests rel1probes selftest vmm w120 wkw120vxd ndis ndis95t ndis6 wkn6 ndis51vxd w600s w32
```

Route 0150 is enabled by default. Build `w120 wkw120vxd ndis51vxd`
together for a kit, or use the whole build. For the cloud build, copy the
three images, their adjacent `.ROUTE` receipts and the
`.thread-provider-build` claim with the rest of the build tree.
`make package` checks all three before embedding them in Desktop Setup,
and `release.py` checks the copies embedded in Setup. Use a fresh
output directory to replace images from an unclaimed build. For a
route-off diagnostic, use `--no-thread-route-0150 --out <diagnostic-dir>`.

The route C stub `WKN6.SYS` (design record 0089, sections 3 and 3a) comes from two scripts. Its Windows 2000 image is the group `wkn6` of `build_msvc.py` (part of the whole-build sequence), written to `build/WKN62K/WKN6.SYS`. Its Windows XP and Server 2003 images are built with the WDK 7.1 compilers by `build_x64.py`, which writes `build/WKN6XP/WKN6.SYS` (x86, with the portable WDM 6.00 name table built in) and `build/WKN6X64/WKN6.SYS` (x64):

```
python src/installer/build_x64.py --kit <WDK 7.1> --src src --out src/build wkn6xp wkn6x64 wknwpapx64
```

The five release images include the Native 802.11 face (design
record 0122, section 6.7). The MSVC groups `ndis6` and `wkn6` produce
`WKNDIS6.SYS` and `WKN62K/WKN6.SYS`. The WDK targets are `wkn6xp` and
`wkn6x64`. The `wknwpapx64` target produces the AMD64 supplicant protocol
door `WKNWPAPX64/WKNWPAP.SYS` for the WPA package. The Windows 98 SE/Me
routed stub `N51/WKN6R.SYS` (groups `ndis51vxd` and `wkn6r`) builds with
the face by default. Native Wi-Fi on Windows 98 First Edition and Vista
comes in the next release (maintainers).

Record 0119, section 5, records the Intel 4965 emulator readings on
Windows 98 SE and Me with Windows 7 `netw5v32.sys` using trace builds
with the USB tap. A reading of the v1.3 build is owed. MT7612U readings
on both systems need the next-release 98-family CNG integration
(maintainers). The real T2UB readings there are owed, and its driver
has no `cng.sys` imports.

The Windows 2000 and XP/Server 2003 stubs select `WkCngExports` for
`cng.sys` in the loader's resolver list. The route A loaders bind those
imports through `RDCCNG.SYS`.

With `WKN6_TRACE=1` in the environment, `build_x64.py` writes trace images
to `WKN6XPT` and `WKN6X64T`, and the `wkn6` group of `build_msvc.py` writes
its trace image to `WKN62KT`. The release excludes these trace images.
`WKN6R_TRACE=1` makes `build_msvc.py` write the 98 stub's trace image to
`N51T/WKN6R.SYS`, and `WK_PCI_TRACE=1` makes it write `WKNDIS.SYS` to
`NDIST`. `release.py` refuses a kit carrying either trace image. Set
`WKNWPA_TRACE=1` for the `build_msvc.py wpavxd` group to write a test-only
`build/WKNWPA.VXD` with protocol bind tracing on port `0xE9`, and rebuild
with the option off before packaging a release. `make check-imports`
checks the audit's built images against their lists in `scripts/imports`.
The strict carrier audit (`make imports-native-wifi`, also run by
`make imports` and `make imports-package`) requires the five face images
under `src/build`. The cut script must run
`build_x64.py wkn6xp wkn6x64 wknwpapx64` with WDK 7.1, and the MSVC 6
build must have made `N51/WKN6R.SYS` (`build_msvc.py ndis51vxd` or
`wkn6r`), before `make imports`.

The regular package embeds the XP x86 image in `DESKTOP/WPA/SETUP.EXE`.
Before running the Linux package step, transfer `build/WKN6XP/WKN6.SYS`
from the WDK 7.1 x86 build. Also transfer the project's own `build/WDFLDR.SYS`
(`build_msvc.py` group `wdfldr`) and `build/kmdf/x86/WDF01000.SYS`
(`build_kmdf.py`, WDK 7.1 x86). Setup compiles the size and SHA-256 of
each image into the child. It carries the NDIS loader and checks the
KMDF pair already installed on the target. `make imports-package` audits
the child and WKN6 itself. `make wpa-setup` builds the child with WPA
alone. Use `make wpa-setup WPA_WKN6XP=1` to include the XP payload in a
standalone build.

The package also carries the own KMDF cold payload for Windows 98 SE and
Me (design record 0146). On the Windows build host, after the `wdfldr`
group, build the 98-family pair with
`python src/installer/build_kmdf.py --kit <WDK 7.1> --peldr-loader src/build/WDFLDR.SYS`,
then build `WKW120.VXD` with that pair in its cold table:
`build_msvc.py ... --kmdf-cold-kit src/build/kmdf/peldr-x86 wkw120vxd`
(the option also applies to a whole build). Transfer
`build/kmdf/peldr-x86`, `build/kmdf-providers` and the route 0150 build outputs described above.
`make package` runs `installer/kmdf98.py`, which checks the pair, the
detector and the VxD against each other and writes `build/KMDF98`; it
stops when `WKW120.VXD` was built without the pair.

For a package with the own KMDF route on Windows XP x64 and Server 2003 x64,
build the amd64 inputs on Windows with WDK 7.1:

```
python src/installer/build_wdfldr_wdk.py --wdk <WDK 7.1>
python src/installer/build_kmdf.py --kit <WDK 7.1> --arch amd64
python src/installer/build_wkwdfh_wdk.py --wdk <WDK 7.1> --wdf-serves-min 1 --wdf-serves-max 2
```

Transfer `src/build/wdfldr-wdk/amd64/WDFLDR.SYS`,
`src/build/kmdf/amd64/{WDF01000,WKWDFH,WKWDFB}.SYS` and the two stubs
in `src/build/W600SX64/`. The package writes its manifest with sequence 1
by default. Use `KMDF_PACKAGE_OPTIONS` to override
`--amd64-sequence`, `--amd64-owner-min` and `--amd64-owner-max` with
matching owner build settings. A package without the amd64 inputs is refused unless `KMDF_PACKAGE_OPTIONS` has `--no-amd64` (and `release.py` is given `--no-amd64`); such an x86-only test build offers
the x86 route on its existing targets. `make imports-package` audits the
optional amd64 KMDF payload when present.

The package and the real-input NSIS compile check require both
`WKS600L.SYS` and `WKS600U.SYS` for each architecture. The `w600s` group
above writes the x86 pair to `src/build/W600S`. Build the amd64 pair with
the WDK 7.1 compiler on the Windows build host:

```
python src/installer/build_x64.py --kit <WDK 7.1> --src src --out src/build/W600SX64 wks600l wks600u
```

Stage both folders with the other Windows build outputs. Use production
builds with `WKS600_TRACE` unset. The x86 trace build writes to `W600ST`
and the amd64 trace build needs a separate `--out` folder. Run
`make imports-package` to audit all four production stubs against their
architecture-specific allowlists. For a compile check on a host without
the Windows images, run `python3 installer/check_nsis.py --dummy` from
`src`.

With no group the script runs the whole-build sequence listed in `build_msvc.py`, including `rel1probes` and `w32`. The `w32` group builds every program that Open Watcom 2 builds (`--watcom`, `WATCOM` or `tools/watcom`), by the rules of `src/mk/gui.mk` through `src/installer/build_w32.py` (the run time of `src/rt` in both word sizes; the Win32 programs of `gui.mk`, `WKLVREG.EXE`, `HOSTCTL.EXE` and `WDMWAVE.DLL` among them; the Win16 `W16CHECK.EXE` and `WIN95/WDMWAV16.DRV` with its INF; Setup, Info and Uninstall of `src/build/WIN3` (Win16) and of `src/build/NT3`, which `build_w32.py` writes through `src/installer/build_gui.py` beside the kernel images and, with no kernel images there, are not built), and copies `WKBUS.INF` and `WKFILT.INF` (from `src/qa`) and `RUN-LEVEL.TXT`, `RUN-NOTIFY.TXT` and `RUN-NOTIFY31.TXT` (from `docs/testing/reported-levels/run-level.txt` and `docs/testing/wdm-110-notify/run-notify.txt` and `run-notify31.txt`) into `src/build`, for the guest rounds.

For the 1.4-R Windows 95 notification reading, the `w32` group stages
`build/WKNOTIFY.REG`. On the disposable guest, attach QEMU's PCI test device
at 00:05.0, place `WINWDM.386` in `C:\WINDOWS\WINWDM` and `WKNOTIFY.SYS`
in `C:\WINDOWS\SYSTEM32\DRIVERS`, then import the registry fixture before
starting Windows. It sets the test devnode's software key with `DevLoader`
and `NTMPDriver`.

Run `build_msvc.py info-probe` separately with Open Watcom and NASM to
produce `build/QAINFO.EXE` for the root of the 0.10-R test floppy.
For the 7.4-R NT 3.x wizard cycle, run
`python src/installer/build_gui.py --qa-ndis-cycle` after both the kernel
and runtime builds. Put the resulting `build/NT3` and `build/FAIL` folders
on the floppy beside `PMCHECK.EXE`. The second folder omits `WKNDIS.SYS`
to exercise rollback. For Windows 2000 adoption, the `w32` group stages
`build/WK51SVC.INF` for use beside the `wkwltest51` group's
`build/ndis51/WKWLTEST.SYS`.

Each kit may be given instead by `WK_MSVC6`, `WK_W2KDDK`, `WK_NT4DDK`, `WK_NASM` and `WK_JWLINK`, and when neither is given the script looks in `tools/` (`MSVC600` or `msvc6`, `ntddk`, `nt4ddk`, `nasm/nasm.exe`, `jwlink/jwlink.exe`; `watcom` for Open Watcom 2's `WATCOM`), where a folder may be a link; a missing kit stops the script. The kits: MSVC 6.0 (`cl` 12.00.8804), the Windows 2000 DDK 5.00.2195, the Windows NT 4.0 DDK 4.00.1381, NASM 3.02 for Windows and JWlink 1.9beta 13 built for Windows with Open Watcom 2 from https://github.com/JWasm/JWlink at commit `0613199039ec83adab3a9422523eabb991b7131b`, with line 80 of `c/libr.c` changed from `unsigned long` to `size_t`; `docs/references/README.md` gives their hashes. The script writes the images into `src/build` under the names Make uses, the test image `src/build/kitload/WINWDM.386` among them; when Make runs on another host, copy that folder there before the next step. Make builds none of these images: a target that needs one that is missing stops with a message naming the script.

The step that holds the Open Watcom programs to their import lists follows on the same Windows host, where the Open Watcom 2 kit is, since Make builds a Win16 program only where Open Watcom for Linux is installed: from the WINWDM directory,

```
python scripts/check-imports.py src/build/W16CHECK.EXE src/build/WIN3/SETUP.EXE src/build/WIN3/INFO.EXE src/build/WIN3/UNINST.EXE src/build/HOSTCTL.EXE src/build/KITCHK.EXE src/build/WAVETEST.EXE src/build/WDMWAVE.DLL src/build/NT3/SETUP.EXE src/build/NT3/INFO.EXE src/build/NT3/UNINST.EXE src/build/NT3/NTSVC.EXE
```

The audit defaults to the plain `w32` build. After `build_gui.py --ndis` or
`--qa-ndis-cycle`, repeat the command with `--nt3-variant ndis` before the
image paths. For the cycle, also name the four executables in
`src/build/FAIL`. After `build_gui.py --nt3-only --ndis --wpa`, repeat
with `--nt3-variant wpa`. `make imports-package` selects that variant
for its own build.

Every line must read `ok` and the last `0 failed`; an unexpected import or a missing listed import stops the audit (`scripts/imports/README.md` says how a list is drafted and when a row may be added). `make check` on the Linux host then reads the NE and LE images in the copied `src/build` again (`check-imports`), which needs no Open Watcom there.

Then, on Linux, install GNU Make 4.3 or later, a host C compiler, Python 3, the i686 MinGW-w64 GCC (for one compile-only check of the NDIS layouts), NASM, Open Watcom v2 for Linux, ANSI NSIS 3.11 and mtools. Add the tool binaries to PATH. Set `WATCOM` to the Open Watcom installation root. Pillow is needed only to redraw the included artwork.

```sh
cd src
make check
make package build/KITCHK.EXE
python3 qa/check_media.py
python3 installer/release.py
```

Before packaging, build the WPA protocol's AMD64 image on the Windows build
host with `python -I -B src/installer/build_x64.py wknwpapx64` and bring
`src/build/WKNWPAPX64/WKNWPAP.SYS` over with the MSVC build outputs.
`make wpa-setup` and `make package` check the x86 and AMD64 protocol
payloads before compiling `DESKTOP/WPA/SETUP.EXE`.

`build/kitload/WINWDM.386` is the one image that answers `WK_IOCTL_LOAD`; `make kitload-check` reads the link maps `build_msvc.py` writes beside the images to show that no other VMM image carries it. Override `CC32` on the Make command line when the cross compiler lives outside the default. The version constants come from the Microsoft header. The kernel images are compiled against the Windows 2000 DDK's declarations, with this repository's own for what that DDK lacks. Intermediate build files appear under `src/build/`.

The files the WINWDM guest readings take from a whole build are collected by `python3 src/installer/collect_rc.py` into `src/build/rc`, with a `MANIFEST.TXT` of every file's size and SHA-256: every upper-case-named image, program, INF and run text of the build folder and of its `NT3`, `WIN95`, `DESKTOP`, `kitload` and `fsdiag` folders, and `src/ndis/wkndis95.inf` as `WKNDIS95.INF`. `DESKTOP` is optional: run `make package` (ANSI NSIS, on Linux) before collecting to include it; when absent, the collector prints one line saying it was not collected and `make package` makes it, and continues. Run it after `build_msvc.py` has made every group and `build_gui.py --ndis` has staged NT3's NDIS files (the `w32` group runs `build_gui.py` without `--ndis`, which removes them). It stops, naming them, when one of the files it requires (`HOSTCTL.EXE`, `LOADTEST.EXE`, `GATETEST.EXE`, `WDMHOST.SYS`, the `WINWDM` images with the `kitload` and `fsdiag` ones, the four `WKNDIS` images with NT3's `OEMSETUP.INF`, `RDCN95.SYS`, the `WKBUS`, `WKFILT` and `WKSTRM` INFs and the three `RUN-` texts) is not there. A file a guest rig reads as a medium and this project does not make, such as the MS-DOS 7.1 boot floppy of the Windows 95 set-up start, is added from the user's own copy with `--medium NAME=FILE` and is never tracked. `python3 tests/test-collect-rc.py` is its host test; `python3 tests/test-write-release-entry.py` tests the release entry writer below.

The development build still writes `build/WIN3` for release 3 work. The current collection and packaging rules omit that folder. `make package` builds the NT3 wizard with `build_gui.py --nt3-only`; DESKTOP reads the Windows 95 VxDs directly from `build`.

The bitmap library also has C linkage for C++ callers. When including the MinGW-w64 12 DDK in a C++ translation unit, define `__INTRINSIC_DEFINED_InterlockedBitTestAndSet` and `__INTRINSIC_DEFINED_InterlockedBitTestAndReset` on the compiler command line to avoid duplicate declarations in those headers. From the project directory run `python3 src/installer/release.py rdc-winwdm-1.3.zip` after the build: it stages the kit in `releases/rdc-winwdm-1.3/` (the version is `KIT_VERSION` in `src/installer/kit_version.nsh`) and writes the zip of the same files, which holds the parent SETUP.EXE, the folders of each edition, the host, the audio and USB files, the libraries, `readme.txt`, `LICENSE`, `licenses/` and `SHA256SUMS`, and no source.

Write the release entry with `python3 scripts/write-release-entry.py --version 1.3 --title "rdc-winwdm 1.3" --tree releases/rdc-winwdm-1.3 --archive rdc-winwdm-1.3.zip --out releases/rdc-winwdm-1.3.md`; add `--manifest src/build/rc/MANIFEST.TXT` to include the collected build files and `--index` to add its link to `releases/README.md`. `--date` adds a release date line. The entry records the current source commit (override with `--commit`), the archive and its verified files (the kit at the archive root, or the older `bin/` layout); `--out` chooses another entry file and `--force` permits overwriting it. The checksums live in the release's entry in `releases/` and in `SHA256SUMS` inside the archive and inside the tracked `releases/rdc-winwdm-<version>/` (maintainers: the release files are tracked; roadmap task 0.11).

Before cutting the release, run `make setup-kmdf-files-compile-check` in
`src` with ANSI NSIS on PATH. It compiles the KMDF files harness for
Microsoft-only, x86 own KMDF and amd64 own KMDF, and fails if makensis is
missing. This check can run on Windows or Linux and does not start Setup.
`make check` also runs the compile matrix when makensis is available and
reports a SKIP for unavailable checks. The KMDF files runtime cases require
Windows, Open Watcom and NASM and launch Setup and its uninstaller silently.

On a Windows build host with WSL, the whole sequence from a clean tree, the extra `make build/wpa/libwkwpa.a` step that `w32` needs for the WPA programs, the staging of the archive and the commands that write the release entry are in [testing/build-reproduction.md](testing/build-reproduction.md), section 13.6; section 13.3 records that two clean builds give the same bytes but for the link time stamp, checksum and resource time stamp of the Open Watcom programs, and `python3 scripts/compare-builds.py FOLDER_A FOLDER_B` makes that comparison.

The i386 NSIS stub and plugins matter on a Pentium. Some packaged x86 ANSI builds emit CMOV instructions. On Linux with the NSIS 3.11 source, a MinGW-w64 cross compiler and SCons, apply `src/installer/nsis-i386.patch` in the NSIS source tree and run the following command.

```sh
scons -j4 NSIS_SCONS_GNU_ENVPATHHACK=1 SKIPUTILS=all SKIPMISC=all zlib nsDialogs System
```

Copy the resulting ANSI zlib stub to `Stubs/zlib-x86-ansi` and the ANSI nsDialogs.dll and System.dll to `Plugins/x86-ansi/` in a private copy of the NSIS data tree. Set `NSISDIR` to that tree before running Make. [NSIS 3.11 source](https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11.orig.tar.gz) - [Open Watcom](https://github.com/open-watcom/open-watcom-v2/releases) - [JWlink](https://github.com/Baron-von-Riedesel/JWlink)

For NSIS 3.11 on a host without an i686 C++ cross compiler, put a wrapper named `i686-w64-mingw32-g++` that runs `i686-w64-mingw32-gcc` on PATH (the stubs and the two plugins are C), build the Linux `makensis` with `scons VERSION=3.11 SKIPSTUBS=all SKIPPLUGINS=all SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no PREFIX=<tree> install-compiler`, the default stub with `scons zlib`, the ANSI stub and plugins with `UNICODE=no zlib nsDialogs System`, and the Modern UI resources with the `UIs` utility target. The data tree needs `Include`, `Contrib/Modern UI 2`, `Contrib/Graphics`, `Contrib/Language files`, `Contrib/UIs`, `Stubs/zlib-x86-ansi`, `Stubs/zlib-x86-unicode`, `Stubs/uninst` and `Plugins/x86-ansi`; set `NSISDIR` to it. The distributions in `bin/` were rebuilt this way with GCC 13 and MinGW-w64 11 headers, so their bytes differ from the v1.0 images. The folders and the Explorer installer also carry the WDM driver host (`HOST\WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`); WINWDM Info shows the host's devices and log under **Drivers -> WDM driver host** on NT 3.1 to 4.0.

## QEMU

Use QEMU system emulation with an installed x86 OS image. The launcher creates a persistent qcow2 overlay for setup, restarts and uninstall. Pass the same overlay path on every launch. For a DOS-booted Win3 guest, supply the guest's boot floppy and its original CHS geometry when needed.

```sh
python3 src/qa/qemu_guest.py win95 win95-installed.img win95-test.qcow2 --pci-test
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb --headless
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb-audio playback.wav --headless
python3 src/qa/qemu_guest.py win3 win31-installed.img win31-test.qcow2 --boot-floppy dos.img --chs 128 16 63
```

The launcher attaches a test floppy read-only to carry files into the guest: by default it makes one from the edition folder of the guest's system (`WIN3`, `NT3` or `DESKTOP`, `--edition` names another) in `src/build/`, beside the overlay, and `--media` names an image of your own. These images are test media and are not shipped. Add `--headless` to open the QEMU monitor in the terminal. Use `screendump screen.ppm` there to capture the guest and `quit` to close QEMU. The development archive contains the kit and its test evidence. Supply an OS disk for each guest. The [guest test matrix](../src/qa/RESULTS.md) records which systems actually booted and which flows ran.

For USB audio on Windows 98 FE, copy `FEAUDIO\QEMUAUD.INF` from the kit into the guest's Windows INF directory before attaching QEMU's USB audio device. This optional file matches VID 46F4 and PID 0002 to the audio class driver on the original FE media. Supply that media if Windows asks for files. Boot with `--usb-audio playback.wav` using a new WAV filename for each run. To repeat the measurement, build `build/W9DEVS.EXE` and `build/ICHWAVE.EXE`, run each with `/usb` in the guest, close QEMU and run `python3 src/qa/ich_wave_capture.py playback.wav` on the host. [Guest report, binary checks and recording measurements](../src/qa/evidence/win98fe-usb-audio.txt)
