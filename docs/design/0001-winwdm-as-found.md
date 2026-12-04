# 0001 - WINWDM as found

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it was merged into `dev`, the independent review held before the standards were merged into `dev` agreeing and its findings written in. A later change is agreed once an independent review agrees it.

## 1. What this record is

The architecture of the WINWDM 1.1-pre tree as the maintainers placed it, the first commit of `main`, described from its files so that later records can name what they change. It decides nothing and proposes nothing; it answers roadmap task 0.2's need for a description of what was imported, and is the base Phase 1 measures against WDM 1.0.

## 2. What it rests on

- The tree itself: `README.md`, `src/Makefile`, the opening comments of the files under `src`, `src/qa/RESULTS.md` and `src/qa/evidence`, read at the import.
- The scope (maintainers): WDM 1.0 on Windows 3.0 in 386 enhanced mode through Windows 95 and NT 3.1 to 4.0, and NDIS 3.0 to 5.0, as first set; since then WDM 1.0 is the floor, 1.20 the target, 1.10 first, and NDIS 5.1 the target, 5.0 first (`docs/roadmap.md`, "Decided").
- Nothing was built or run for this record but the host tests (`docs/testing/import-and-host-tests.md`). Where this record says what a part does on a guest, it repeats what `README.md` or the evidence says, and names it.

## 3. The parts

### 3.1 The kernel library and its two backends (`src/kernel`, `src/include`)

One body of C written against the WDM declarations, built twice by `src/Makefile`:

- **The NT backend:** `WINWDM.SYS` and the targets `W100.SYS` to `W130.SYS`, native x86 PE drivers linked with MinGW-w64's GCC against `ntoskrnl` and `hal`, subsystem native 3.10, so that NT 3.1's loader takes them (`NT_DRIVER_LDFLAGS`). `kernel/nt_legacy.h` holds the kernel to the stdcall names every NT release exports.
- **The VMM backend:** `WINWDM.386` and the targets `W100.386` to `W130.386`, a VxD linked by JWlink from the same objects compiled with `VMM_CFLAGS`, the VxD's control procedure in `kernel/vxd.asm` (NASM), the objects' data sections renamed into resident code sections (`build/%.res.o`). `kernel/vxd_io.c` adapts the VMM to the kit's control device, `kernel/resident.c` keeps kernel objects in locked VMM pages, `kernel/vxd_worker.c` runs deferred work, and `kernel/vxd_loader.c` is the first stage of a PE loader for WDM `.SYS` images (`README.md`, "WDM driver images on Windows 95 and 98 (first stage)").
- **The targets:** `kernel/target.c`, built once per target with `WK_TARGET_INDEX` (`build/target%.o`), gives the WDM version an image reports: 1.00, 1.05, 1.10, 1.20, 1.30, or 6.0 for `WINWDM.*`. Setup installs one image under the standard file name (`README.md`, "Install").
- **The services both backends give** (`README.md`, first paragraphs and "Source interface"): the RTL bitmap routines (`bitmap.c`), cancel-safe queues (`csq.c`), remove locks (`remove_lock.c`), IRP reuse (`irp.c`); the software control device with its filter and deferred completion (`control.c`, `queue.c`); a PCI function-driver example for QEMU's `pci-testdev` with a private test bus (`pci_device.c`, `pci_bus.c`).
- **NT-only helpers** in `libwinwdm.a` (`README.md`): SCSI miniport registration (`scsi.c`), common-buffer DMA (`dma.c`), fully specified line interrupts (`interrupt.c`).
- **The SDK:** `libwinwdm.a` (NT) and `libwinwdm-vmm.a` (VMM), with the headers of `src/include` (`wdm_bitmap.h`, `wdm_csq.h`, `wdm_remove_lock.h`, `wdm_irp.h`, `wdm_scsi.h`, `wdm_dma.h`, `wdm_interrupt.h`, `wdm_target.h`) and the private protocol `protocol.h`.

### 3.2 The optional class modules (`src/kernel`)

Native NT modules with the framework's names and this project's code: `PORTCLS.SYS` (`portcls.c`, `portcls_resources.c`: interrupt sync and resource lists), `KS.SYS` (`ks_property.c`, `ks_connect.c`, `ks_intersection.c`: static pin and topology properties, data intersection, pin creation), `USBD.SYS` (`usbd_legacy.c`: descriptor parsing and select-configuration requests). Each has a `.def` from which the Makefile also makes an import library for the QA drivers.

### 3.3 The WDM driver host (`src/host`)

`WDMHOST.SYS`, for x86 NT 3.1 to 4.0 (`host/host.h`; `README.md`, "WDM driver host on native NT"): a PE loader that maps WDM images NT's own loader rejects (`hload.c`), import resolution (`hexport.c`, `WhResolveImport`): for `ntoskrnl.exe`, the host's override table first (`WhKernelOverride`), then the running kernel's and HAL's exports, then the host's fallback tables; for `hal.dll`, the running HAL and kernel first, then the host's tables; `portcls.sys`, `ks.sys` and `usbd.sys` from the host's own export tables (`hksusb.c`) alone, the kernel services those kernels lack (`hkernel.c`, `hkernel2.c`, `hdma.c`), driver objects (`hdriver.c`), a Plug and Play manager over PCI (`hpnp.c`), PortCls with the WavePci, WaveCyclic, Topology and WaveRT ports and the UART MIDI miniport and KS events, clocks and allocators (`pcadapter.c`, `pcport.c`, `pcmisc.c`, `pcevent.c`, `pcmidi.c`, `pcwavert.c`), port quirks (`hport.c`), a log (`hlog.c`), and a bridge to WINUSB's NT client interface (`husb.c`). It reuses the class modules' sources (`HOST_REUSED`).

### 3.4 User mode

- `src/gui`: Setup, Info and Uninstall from one source, built by `src/installer/build_gui.py` with Open Watcom twice: for Win16 into `WIN3` (`wcc`, `-bt=windows`, Windows 3.x), and for Win32 into `NT3` (`wcc386`, `-bt=nt`, `system nt_win`), the NT build also giving `NTSVC.EXE`; the `NT3` programs serve NT 3.x's Program Manager and, packaged by `desktop.nsi`, Explorer. `vendor.c` loads a user's `.SYS` through NT's service manager.
- `src/installer/desktop.nsi`: the Explorer installer, NSIS 3.11 with an i386 stub (`nsis-i386.patch`).
- `src/mmdrv/wdmwave.c`: `WDMWAVE.DLL`, a WinMM wave driver over the host's KS filters.
- `src/qa/hostctl.c`: `HOSTCTL.EXE`, which installs and drives the host.
- `src/resources`: icons, the wizard bitmap, `gui.rc`, and `art.py`, which draws them (Pillow).

### 3.5 Media and release (`src/installer`)

`mkmedia.sh` writes the floppy `WINWDM.IMA` with mtools; `pe_checksum.py` sets PE checksums NT 3.1 requires; `release.py` stages the outputs into `bin/` and, given a name, writes a ZIP archive with a `SHA256SUMS` of its entries; `cloud-build.sh` runs the whole build with a provisioned tool tree. `src/qa/check_media.py` compares the shipped files with their build.

### 3.6 Tests and evidence (`src/qa`)

- **Host tests** (`make check`): bitmap, cancel-safe queue, remove locks for NT and VMM, resident pages, DMA common buffers and PortCls interrupt dispatch, each against a stand-in header (`csq_host`, `remove_host`, `resident_host`, `dma_host`).
- **Guest programs:** test drivers (`WK*.SYS`) and programs (`KITCHK.EXE`, `LOADTEST.EXE` and others), and QEMU scripts (`qemu_guest.py`, `host_vm.py`, `w9x_boot.py`) with analysis scripts.
- **Records:** `RESULTS.md` and `evidence/`, every guest reading on QEMU (`RESULTS.md`, first paragraph).

## 4. As found against the scope

Facts for Phase 1 and question 6, not conclusions:

- The tree's reference is WDM 6.0 (`README.md`, first paragraph); its default target is 6.0. WDM 1.0 is the floor, 1.20 the target.
- Windows 3.0 to 3.11 and Windows 95: the VMM backend's kernel image is read on each (`RESULTS.md`, the first table); unchanged WDM binaries are loaded only by the PE loader's first stage, read on Windows 95 and 98 (`evidence/vmm-pe-loader.txt`), with no client on Windows 3.x (`README.md`).
- NT 3.1 to 4.0: the NT backend's image is read on each; the driver host is read on NT 3.1 and 4.0, not on 3.50 and 3.51 (`README.md`).
- NDIS: nothing in the tree. The MinGW-w64 DDK headers the build uses carry `ndis*.h` (`licenses/MinGW-w64.txt`), unused.

## 5. What changes, what stays

Nothing changes by this record. It is corrected when a later record changes a part it describes.

## 6. Open points

None of its own; the tree's questions are in `docs/roadmap.md`, "Open questions".
