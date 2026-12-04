# Units without host suites

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record lists the C files that are compiled into an image the release ships
but that no host suite run by `make check` compiles. It then records the three
simplest pure units of that list and the host suites written for them.

## What was compared

**The shipped units.** The images are those `src/installer/release.py` stages and
those `src/installer/desktop.nsi` carries: `WINWDM.SYS` and the `W1xx.SYS`
targets, `WINWDM.386` and the `W1xx.386` targets, `PORTCLS.SYS`, `KS.SYS`,
`USBD.SYS`, the Windows 95 `PORTCLS.SYS`, `WDMHOST.SYS`, `WKNDIS.SYS`,
`WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS`; the Setup, Info and Uninstall
programs of both editions, `NTSVC.EXE`, `HOSTCTL.EXE`, `WDMWAVE.DLL`,
`WAVETEST.EXE` and `KITCHK.EXE`; and the SDK libraries `winwdm.lib` and
`winwdm-vmm.lib`. Each was traced to its source list:

- `installer/build_msvc.py`, the image groups `nt`, `class` (with the Windows 95
  `PORTCLS.SYS`), `host`, `vmm`, `ndis`, `ndis95` and `ndis_nt`;
- `installer/build_w32.py` and `installer/build_gui.py` for the Open Watcom
  programs, with the run time of `src/rt`.

A file that appears in more than one image is listed once, with every image it
reaches.

**The host suites.** A unit counts as covered when its `.c` file is a
prerequisite of a `build/*_test` rule whose target is in `CHECK_TESTS`, in
`src/Makefile` or one of `src/mk/*.mk`; those are the rows `make check` runs.
A guest-only test driver built by `build_msvc.py`'s `tests` group (for example
`qa/ks_property_test.c` in `WKKS.SYS`) is not a host suite and does not cover a
unit. The `CHECK_SELFTESTS` scripts, including the installer source and
stub-compiler checks, compile no C unit and are not counted.

**The totals.** 109 C files are compiled into the shipped images. 47 of them are
compiled by a host suite the runner runs; 62 are not. The runner has 45 rows.
These are the counts before the three suites below; with them the runner has 48
rows, 50 units are covered and 59 are not. These counts are those of the tree
this record was written against; units and suites added to the tree since (the
stream class's among them) are not counted here.

## The units without a host suite

The tables give the state before the three suites below. The three units they
added are marked with an asterisk.

### The NT and VMM kernel images

| Unit | Ships in |
|---|---|
| `kernel/control.c` | `WINWDM.SYS`, `W1xx.SYS`, `WINWDM.386`, `W1xx.386` |
| `kernel/interrupt.c` | `winwdm.lib` |
| `kernel/irp.c` * | `WINWDM.SYS`, `W1xx.SYS`, `WDMHOST.SYS`, `WINWDM.386`, `W1xx.386` |
| `kernel/memory.c` | `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, the Windows 95 `PORTCLS.SYS`, `WDMHOST.SYS`, `WINWDM.SYS`, `W1xx.SYS`, `WINWDM.386`, `W1xx.386`, `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS` |
| `kernel/nt_worker.c` | `WINWDM.SYS`, `W1xx.SYS` |
| `kernel/pci_bus.c` | `WINWDM.SYS`, `W1xx.SYS`, `WINWDM.386`, `W1xx.386` |
| `kernel/pci_device.c` | `WINWDM.SYS`, `W1xx.SYS`, `WINWDM.386`, `W1xx.386` |
| `kernel/queue.c` | `WINWDM.SYS`, `W1xx.SYS`, `WINWDM.386`, `W1xx.386` |
| `kernel/scsi.c` | `winwdm.lib` |
| `kernel/vxd_io.c` | `WINWDM.386`, `W1xx.386` |
| `kernel/vxd_loader.c` | `WINWDM.386`, `W1xx.386` |
| `kernel/vxd_plat.c` | `WINWDM.386`, `W1xx.386` |
| `kernel/vxd_worker.c` * | `WINWDM.386`, `W1xx.386` |

### The class modules

| Unit | Ships in |
|---|---|
| `kernel/ks_connect.c` | `KS.SYS`, the Windows 95 `PORTCLS.SYS`, `WDMHOST.SYS` |
| `kernel/ks_intersection.c` | `KS.SYS`, the Windows 95 `PORTCLS.SYS`, `WDMHOST.SYS` |
| `kernel/ks_property.c` * | `KS.SYS`, the Windows 95 `PORTCLS.SYS`, `WDMHOST.SYS` |
| `kernel/portcls.c` | `PORTCLS.SYS`, `WDMHOST.SYS` |
| `kernel/portcls_resources.c` | `PORTCLS.SYS`, `WDMHOST.SYS` |
| `kernel/portcls_wdm.c` | the Windows 95 `PORTCLS.SYS` |

### The driver host

| Unit | Ships in |
|---|---|
| `host/hbus.c` | `WDMHOST.SYS` |
| `host/hdma.c` | `WDMHOST.SYS` |
| `host/hdriver.c` | `WDMHOST.SYS` |
| `host/hexport.c` | `WDMHOST.SYS` |
| `host/hkernel.c` | `WDMHOST.SYS` |
| `host/hkernel2.c` | `WDMHOST.SYS` |
| `host/hkernel3.c` | `WDMHOST.SYS` |
| `host/hksusb.c` | `WDMHOST.SYS` |
| `host/hload.c` | `WDMHOST.SYS` |
| `host/hlog.c` | `WDMHOST.SYS` |
| `host/hmain.c` | `WDMHOST.SYS` |
| `host/hpnp.c` | `WDMHOST.SYS` |
| `host/hport.c` | `WDMHOST.SYS` |
| `host/husb.c` | `WDMHOST.SYS` |
| `host/hwdm.c` | `WDMHOST.SYS` |
| `host/pcadapter.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |
| `host/pcevent.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |
| `host/pcmidi.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |
| `host/pcmisc.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |
| `host/pcport.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |
| `host/pcwavert.c` | `WDMHOST.SYS`, the Windows 95 `PORTCLS.SYS` |

### The NDIS translators

| Unit | Ships in |
|---|---|
| `ndis/wkn3mini.c` | `WKNDIS3.SYS` |
| `ndis/wkn31mac.c` | `WKNDIS31.SYS` |
| `ndis/wkntrnt.c` | `WKNDIS3.SYS`, `WKNDIS31.SYS` |

### The Win16 and Win32 programs

| Unit | Ships in |
|---|---|
| `gui/dde.c` | Setup and Uninstall of both editions |
| `gui/gui.c` | Setup, Info and Uninstall of both editions |
| `gui/ini.c` | the Win16 Setup and Uninstall |
| `gui/probe.c` | Setup and Uninstall, and `NTSVC.EXE` |
| `gui/service.c` | the Win32 Setup and Uninstall, and `NTSVC.EXE` |
| `gui/service_tool.c` | `NTSVC.EXE` |
| `gui/target.c` | Setup and Uninstall, and `NTSVC.EXE` |
| `gui/vendor.c` | the Win32 Info |
| `mmdrv/wdmwave.c` | `WDMWAVE.DLL` |
| `qa/guest_check.c` | `KITCHK.EXE` |
| `qa/hostctl.c` | `HOSTCTL.EXE` |
| `qa/wave_client.c` | `WAVETEST.EXE` |
| `rt/rtfind32.c` | every Win32 program |
| `rt/rtmem32.c` | every Win32 program |
| `rt/rtpath32.c` | every Win32 program |
| `rt/rtren32.c` | every Win32 program |
| `rt/rtstart.c` | every Win16 and Win32 program |
| `rt/rtw16.c` | every Win16 program |
| `rt/rtw32.c` | every Win32 program |

## The three suites added

The list holds whole programs (`qa/hostctl.c`, the wizards' sources and the run
time), drivers over hardware or kernel services, and a few small library units.
The three simplest pure units, in this order, were taken first:

1. `kernel/irp.c`: one function, `IoReuseIrp`, no call into the system. It
   reinitializes an IRP through `IoInitializeIrp` and must keep the allocator's
   flags and set the status given.
2. `kernel/vxd_worker.c`: the VMM worker and cancel glue, four entry points and
   the spin-lock and cancel-lock wrappers. Every service it calls is an extern
   the stage-2 host tests already stand in for (`kernel/vxd_host.h`'s platform
   and VMM services, and `WkDrainRequests`).
3. `kernel/ks_property.c`: the pin and topology property handlers, pure packing
   of the caller's buffers. Its only system calls are the IRP stack-location
   read and `RtlCopyMemory`/`RtlZeroMemory`.

The suites are `qa/irp_test.c`, `qa/vxd_worker_test.c` and
`qa/ks_property_host_test.c` (the name keeps it apart from the guest driver
`qa/ks_property_test.c`), with stand-in declarations in `qa/units_host/`. They
are registered in `src/mk/` beside the parts each unit belongs to and are run by
`make check`.

Units passed over as not pure or not simpler: `host/hlog.c` and `rt/rtmem32.c`
write the debug port and call `VirtualAlloc`, which the existing host stand-ins
do not fake; `kernel/vxd_io.c` and `kernel/portcls_resources.c` carry pool and
object lifetime over kernel services, so their suites would be larger than the
units; and the program sources are whole programs, not units.

## How the three suites were checked

Each suite was compiled with gcc under WSL, `-m32 -pedantic -Wall -Wextra
-Werror` (the IRP and worker suites at `-std=c11`, the property suite at
`-std=c89`), and run. All three units ship only in 32-bit images, so no 64-bit
build was made. The unaltered unit passed first. Then each unit was
copied and altered once per defect below; every altered copy compiled with the
same flags and the suite failed on it. The runs are in `mutate.py` in the
lane's scratch folder; the copies are under its `mut` folder.

`kernel/irp.c`, six altered copies: the allocator's flags dropped, the flags
read after `IoInitializeIrp`, the size given as `Size + 1`, a stack count of 0,
the status forced to `STATUS_SUCCESS`, and the reinitialization left out.

`kernel/vxd_worker.c`, thirteen altered copies: a wake that ignores the pending
event, one that ignores the stopping flag, a pass that keeps the event, a stop
that keeps it, a cancel that leaves `Cancel` clear, a cancel that picks the
wrong device, the cancel IRQL set after the routine runs, an acquire that does
not mask interrupts, a release that restores interrupts enabled and one that
restores them masked, a wake and a pass that restore the state inverted, and a
cancel that records an enabled IRQL. The test's interrupt stand-in models the
VMM's own routine (`vxd.asm`): it returns 0 or 2 for the state it found,
restores the state its argument names, and records a restore whose argument is
not the state its mask found. The test takes locks nested, and enters the
worker and cancel paths with interrupts already masked, so a path that gives
back the wrong state fails it.

`kernel/ks_property.c`, seven altered copies: an item table without its header
counted, a count one too large, a short buffer accepted, four-byte range
alignment, the padding left in place, a missing value reported as
`STATUS_INVALID_PARAMETER` instead of `STATUS_NOT_FOUND`, and the GET flag
ignored.

The suites are in `make check`; on that tree all 48 host tests and the self-test scripts
passed (exit 0).
