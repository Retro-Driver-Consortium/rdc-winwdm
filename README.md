# WINWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

WINWDM brings a source-compatible subset of the Windows Driver Model to legacy x86 Windows. The same software and PCI function-driver sources compile for the Windows Virtual Machine Manager (VMM) and the NT I/O Manager. The reference is `wdm.h` from Microsoft.Windows.WDK.x64 **10.0.28000.2526**, which declares WDM major **6**, minor **0**. [Microsoft WDK package](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526)

WINWDM implements 26 RTL bitmap routines, six cancel-safe queue routines, four remove-lock operations and IRP reuse. Its software driver has a buffered control device, an attached filter and a PCI function-driver example with local PnP and power dispatch. Independent hardware drivers may require interrupts, DMA, memory management, bus and class drivers, system-wide Plug and Play and power coordination, or additional kernel APIs. Full WDM 6.0 compatibility remains open. Windows 98 First Edition and Second Edition already provide native WDM 1.00. [Microsoft WDM version table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable)

The NT backend loads a native x86 PE driver (`WINWDM.SYS`). The enhanced-mode backend links the same function-driver source into a Windows VxD (`WINWDM.386`). Windows 98 FE also has a native WDM loader in `NTKERN.VXD`. The current Win9x installer uses the VxD backend. Loading independent, unmodified manufacturer WDM binaries on the requested legacy systems remains a release requirement.

Installers and SDK archives are in a release archive's `bin/`, or in the `bin/` a build stages; the source tree holds none. The source, build scripts and QEMU evidence are in [src](src/). The guest and host test results are in [docs/testing/readme-results.md](docs/testing/readme-results.md) and [src/qa/RESULTS.md](src/qa/RESULTS.md).

## Install

There is no installation disk. The kit comes from a release archive or from a build, never from the source tree. Copy the folder for the Windows guest, with everything in it, from the release archive's `bin/` (or from the `bin/` that a build stages, "Build on Linux") to the guest by any means, and run its installer there. The first column of the table names the folder. What each release held is recorded in [releases](releases/).

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows 3.0 or 3.1x in 386 enhanced mode (`WIN3`) | `WIN3\SETUP.EXE` | Open the WINWDM group in Program Manager for Info and Uninstall. |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info and Uninstall. |
| Windows 95, 98 FE or NT 4.0 with Explorer (`DESKTOP`) | `DESKTOP\SETUP.EXE` | Open WINWDM Info on the desktop. Remove the kit through Control Panel, Add/Remove Programs. |

Choose **1.00, 1.05, 1.10, 1.20, 1.30 or 6.0** on the WDM version page. Setup installs one target-specific kernel image under the standard driver filename. Version 6.0 is the default. On Explorer guests, `SETUP.EXE /S /WDM=1.05` selects the same image without opening the wizard. To switch targets, remove the installed kit, then run Setup again. WINWDM Info queries the active kernel to display the selection.

On Windows 95 and Windows NT 3.1 to 4.0, `NT3\SETUP.EXE` and `DESKTOP\SETUP.EXE` also offer the NDIS layer, which runs NDIS 5 network drivers beside the system's own NDIS. It is not selected by default; `SETUP.EXE /S /NDIS` selects it on Explorer guests. After installing it, add each network adapter in the system's network settings from the kit's `NDIS` folder, as [docs/using/ndis.md](docs/using/ndis.md) describes.

The 1.x images use two devices with 64-byte extensions for the startup diagnostic and size probe IRPs to the attached stack. The 6.0 image exercises seven devices, a 5,000-byte extension and at least 12 IRP locations. The enhanced-mode 1.x builds reserve four data pages at startup. The 6.0 build reserves sixteen. All can grow the resident pool when the interrupt level permits. Each label identifies the chosen WINWDM target. Availability of individual DDIs and external driver support still depend on the implemented services.

Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 3.x and 9x, restart Windows before opening Info. The **Refresh** button issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

Open **WINWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

The registration is demand-start. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present.

## Source interface

The same PCI function-driver source builds for NT and VMM. It shows device-start and power requests, a removal lock and I/O against an assigned resource. `src/installer/build_msvc.py` compiles this file into the NT images and, with the VMM rules of `src/mk/v95.mk` and `src/mk/w3x.mk`, into the VMM images, with the appropriate declarations. The NT output is a native SYS. Enhanced-mode Windows uses the VxD output. [PCI function-driver example](src/kernel/pci_device.c) - [Build rules](src/installer/build_msvc.py)

`src/include/wdm_bitmap.h` maps the following WDM names to the kit's statically linked symbols. Define `WK_NATIVE_TYPES` before including the header in a WDM driver to use the DDK's type declarations. Link the x86 COFF archive for your backend, or compile `src/kernel/bitmap.c` into the driver. Keep the bitmap buffer DWORD-aligned and supply in-range indices to the update and count operations.

| Operation | Available functions |
| --- | --- |
| Initialize, read and modify | RtlInitializeBitMap, RtlTestBit, RtlSetBit, RtlClearBit, RtlSetBits, RtlClearBits, RtlSetAllBits, RtlClearAllBits |
| Test and count ranges | RtlAreBitsSet, RtlAreBitsClear, RtlNumberOfSetBits, RtlNumberOfClearBits, RtlNumberOfSetBitsInRange, RtlNumberOfClearBitsInRange |
| Locate and claim bits | RtlFindSetBits, RtlFindClearBits, RtlFindClearBitsAndSet, RtlFindSetBitsAndClear |
| Enumerate clear runs | RtlFindNextForwardRunClear, RtlFindLastBackwardRunClear, RtlFindFirstRunClear, RtlFindLongestRunClear, RtlFindClearRuns |
| Scan integers | RtlFindLeastSignificantBit, RtlFindMostSignificantBit, RtlNumberOfSetBitsUlongPtr |

Include `src/include/wdm_csq.h` after the DDK declarations. Link `bin/winwdm.lib` for a native NT driver or `bin/winwdm-vmm.lib` for the enhanced-mode VMM backend. The two archives provide the same 37 source-level routines using their host's synchronization primitives. The six queue routines are `IoCsqInitialize`, `IoCsqInitializeEx`, `IoCsqInsertIrp`, `IoCsqInsertIrpEx`, `IoCsqRemoveIrp` and `IoCsqRemoveNextIrp`. The queue uses the driver's locking callbacks. Cancellation and dequeue compete for ownership of each IRP.

The software driver attaches an unnamed filter to its named base device. Both layers handle live I/O. The base sets one reply bit and the filter's completion routine sets the second bit while unwinding the IRP. The asynchronous path arms a cancel routine and returns `STATUS_PENDING`. NT completes requests on a system thread. The VMM completes them in a scheduled global event. The Win16 protected-mode API and the synchronous Win9x device-control entry point wait on a VMM semaphore for deferred work. NT also accepts overlapped I/O. The VMM backend uses locked system pages for variable-sized devices and extensions, per-request completion data and uncharged IRPs with 1 to 126 stack locations. On NT the I/O manager owns the underlying allocation. Include `wdm_remove_lock.h` for the four removal operations and `wdm_irp.h` for `IoReuseIrp`. Device removal closes admission to new I/O and waits for earlier requests to release their locks.

### Native NT SCSI miniports

Source-built x86 SCSI miniports can call `WkScsiPortInitialize` from DriverEntry. Include the NT DDK, `srb.h` and then `src/include/wdm_scsi.h`. Link `bin/winwdm.lib` and the platform SCSIPORT import library. The helper chooses a 64-byte descriptor for ISA, EISA, Micro Channel or internal adapters when their extended fields are unused. It retains the 76-byte layout for PCI matching, preserves an active adapter-control callback and passes unfamiliar descriptor sizes to the system unchanged. It leaves the caller's original descriptor intact.

Existing vendor binaries continue to use the functions named in their import tables. [Microsoft miniport registration interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/srb/nf-srb-scsiportinitialize)

### Native NT common-buffer DMA

An x86 NT bus-master driver can obtain an adapter from the system HAL and pass it to `WkDmaAllocateCommonBuffer`. Include `ntddk.h` and `src/include/wdm_dma.h`, link `bin/winwdm.lib` and the HAL import library, and initialize a `WK_DMA_COMMON_BUFFER` to zero. Supply the transfer length, the highest bus address the hardware accepts and the cache setting. A successful allocation returns the CPU address and the device-visible logical address. The helper checks the full address range. Call at PASSIVE_LEVEL, stop device DMA before freeing, and release with `WkDmaFreeCommonBuffer`. The driver owns synchronization for its buffer.

This interface supports source-built common-buffer users. Scatter/gather DMA and the general WDM `IoGetDmaAdapter` interface remain open. [DMA driver example](src/qa/edu_dma.c)

### Native NT line interrupts

Source-built x86 NT drivers can call `IoConnectInterruptEx` and `IoDisconnectInterruptEx` for a fully specified hardware interrupt. Include `src/include/wdm_interrupt.h` after the DDK and link `bin/winwdm.lib`. At PASSIVE_LEVEL, supply the device object, translated vector, IRQLs, affinity, sharing mode and resident interrupt service routine with `Version = CONNECT_FULLY_SPECIFIED`. Keep the service routine and its context resident until the device has stopped generating interrupts and disconnection completes. Other connection types return `STATUS_NOT_SUPPORTED` and the supported version.

[Driver and source-level interface](src/kernel/interrupt.c)

### PortCls on native NT

The optional x86 driver `bin/AUDIO/PORTCLS.SYS` provides `PcGetTimeInterval`, `PcNewInterruptSync`, `PcNewResourceList` and `PcNewResourceSublist`. The resource objects copy raw and translated descriptors, preserve their association, and support bounded sublists.

### Kernel Streaming on native NT

The optional x86 module `bin/AUDIO/KS.SYS` implements seven static pin queries through `KsPinPropertyHandler` and three topology queries through `KsTopologyPropertyHandler`. A driver can query pin count, direction, communication type, category, interfaces, media and supported data ranges. The topology handler returns categories, node types and directed connections. Both handlers receive the captured property and system-mapped output from their caller. They report the required buffer size and leave IRP completion to the caller. Extended data ranges retain their format bytes and eight-byte alignment. Attribute lists, localized names and dynamic pin queries remain unsupported.

`KsPinDataIntersection` matches a caller's ordered data ranges to the selected pin descriptor and invokes the minidriver's x86 callback. Attribute lists remain unsupported. [Microsoft KS intersection contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspindataintersection)

The native `KsCreatePin` and `KsValidateConnectRequest` implementations open a pin relative to a filter handle and validate the interface, medium, communication type and format.

General packet capture and queuing, the PortCls Wave and Topology ports, adapter registration, hardware playback on pre-WDM NT and a Win3.x/Win95 PE loader equivalent to NTKERN remain open. Use the optional class modules on a native NT test disk without an existing provider of the same name.

### Native USB descriptor helpers

`bin/USB/USBD.SYS` is an experimental x86 NT module for parsing USB configuration descriptors and constructing select-configuration requests. Setup leaves it in the optional USB directory of the distribution.

## WDM driver host on native NT

`WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0. It maps each image itself, so NT 3.1's rejection of 32-byte section alignment (error 193) and missing kernel exports (error 127) no longer stop a driver before its entry point. Imports are linked against the running NTOSKRNL and HAL first. Names those kernels lack come from the host: WDM 1.10 kernel services (`IoGetDmaAdapter` with `DMA_OPERATIONS` and scatter/gather lists, `IoGetDeviceProperty`, `IoAttachDeviceToDeviceStack`, `IoAllocateDriverObjectExtension`, work items, `Po*`, periodic `KeSetTimerEx`, fast mutexes, `Kf*`/`Kef*` spin locks, `Interlocked*`, the Microsoft C 64-bit helpers and C runtime names). `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` imports resolve to the host's own implementations.

The host gives each driver its own driver object and runs a small Plug and Play manager. It enumerates the PCI bus, creates a physical device object for every function whose ID matches the driver's INF, assigns raw and translated resources through the HAL (or the firmware BARs where NT 3.1 has no PCI bus handler), calls `AddDevice` and sends `IRP_MN_QUERY_CAPABILITIES`, `IRP_MN_START_DEVICE` and a system power IRP. The PDO answers the PCI bus driver's PnP and power requests, including `BUS_INTERFACE_STANDARD` and configuration space access. Device interfaces appear as `\\.\WDMIF<n>` links and are listed under the service's `Interfaces` key.

The host's PortCls implements adapter initialization and registration (`PcInitializeAdapterDriver`, `PcAddAdapterDevice`, `PcRegisterSubdevice`, physical connections, adapter power management, registry keys, service groups, DMA channels, I/O timeouts, `PcDispatchIrp`, `PcCompleteIrp`, `PcForwardIrpSynchronous`, `PcGetDeviceProperty` and accepting DRM stubs) and the WavePci, WaveCyclic and Topology ports. Each subdevice is a KS filter with pin, topology and miniport automation properties, data intersection, pin creation, ordered state changes, `IOCTL_KS_WRITE_STREAM`/`READ_STREAM` packet queuing, WavePci mappings and the WaveCyclic buffer copy.

Install with `HOSTCTL.EXE` from a directory that also holds `WDMHOST.SYS` (and `WDMWAVE.DLL` for WinMM programs):

```
HOSTCTL install ICHAUD C:\DRIVERS\ICHAUD.SYS /inf C:\DRIVERS\WDMA_INT.INF
HOSTCTL start
HOSTCTL wave install
HOSTCTL boot
```

`install` copies the host and the driver to `System32\Drivers`, creates the demand-start `WDMHOST` service, records the driver with the PCI hardware IDs of its INF and imports the INF's `HKR` settings (the install section's `AddReg`, its `.HW` section and the `AddReg` of every `AddInterface` line, preferring `.NTX86` and `.NT` sections). The host copies them to the device's driver and hardware keys and to its interfaces when it starts the device, so `IoOpenDeviceRegistryKey`, `PcNewRegistryKey` and interface names such as `FriendlyName` see the INF values. `/quirks N` sets the per-driver `PortQuirks` value (1 logs port writes, 2 writes bytes and words as read-modify-write DWORDs for QEMU's ES1370, 4 logs reads). `boot` changes the service to system start (`boot auto`: started by the Service Control Manager). `list` shows the registered interfaces, `play` and `record` render a test tone through or capture from the first PCM pin of the `Wave` filter, `kstest` exercises the KS clock, events, allocator and cancellation, and `log` prints the host's diagnostic log.

### WinMM programs: WDMWAVE.DLL

`HOSTCTL wave install` copies `WDMWAVE.DLL` to `System32` and registers it as a WinMM wave driver in the `[Drivers32]` section (NT 4.0: the first free `waveN` entry; NT 3.1, whose WinMM reads only `wave`, keeps the previous value in `wdmwave.prev` and restores it on `HOSTCTL wave remove`). Every render and capture pin of a hosted `Wave` filter becomes a waveOut or waveIn device, named after the INF's interface `FriendlyName`. The driver converts the application's 8- or 16-bit mono or stereo PCM to the pin's format and rate, keeps eight 20 ms KS stream requests in flight, and supports loops, pause, restart, reset, positions and volume. The port reads the hardware position under its lock and continues writing at the hardware position after an underrun; WDMWAVE opens 16-bit stereo pins where offered and converts the client's format. Set `WDMWAVE_TRACE` to a file name to log stream events.

The host's KS objects support `IOCTL_KS_ENABLE_EVENT`/`DISABLE_EVENT` (end of stream, looped-streaming positions, clock position and interval marks, and the events in miniport automation tables through `IPortEvents`), a clock (`KSNAME_Clock`) and a default allocator (`KSNAME_Allocator`) opened relative to a pin, `KSPROPSETID_Stream` allocator and master clock handles, capture through `IOCTL_KS_READ_STREAM` on WavePci and WaveCyclic pins, and cancel routines on queued stream requests (WavePci mappings are revoked from the miniport).

NT 3.1's `DRIVER_OBJECT` has 22 dispatch entries (up to `IRP_MJ_SET_SECURITY`); earlier host builds filled 28 and overwrote the next pool block, which stopped NT 3.1 intermittently right after `HOSTCTL start` and always when the host started at boot. The host now sizes the table from the object and gives its PCI device objects their own driver object with all 28 entries. `WDMWAVE.DLL` still starts a demand-start host the first time a program asks for wave devices.

### USB drivers through WINUSB

With WINUSB's NT driver (`winusbnt.sys`, a separate package) installed, the host registers as a client of its device interface. A USB device whose `USB\VID_xxxx&PID_yyyy` or `USB\Class_xx` a hosted driver's INF lists (`HOSTCTL install` now records USB IDs as well as PCI ones) gets a USB physical device object with usbhub-style hardware and compatible IDs, and the driver's stack is started on it. Its URBs (`IOCTL_INTERNAL_USB_SUBMIT_URB`) become WINUSB calls: device / configuration / string descriptors, `SELECT_CONFIGURATION` and `SELECT_INTERFACE` with pipe handles, standard, class and vendor requests, feature and status requests, `GET_CONFIGURATION` / `GET_INTERFACE` on endpoint 0 (from a worker when a URB comes above `PASSIVE_LEVEL`), bulk and interrupt transfers as asynchronous, cancellable submissions, `ABORT_PIPE`, `RESET_PIPE` and `GET_CURRENT_FRAME_NUMBER`; `IOCTL_INTERNAL_USB_GET_PORT_STATUS`, `RESET_PORT` and `CYCLE_PORT` are answered. Isochronous transfers (`URB_FUNCTION_ISOCH_TRANSFER`, up to 256 packets, started as soon as possible) go through WINUSB's `SubmitIso` (its client interface version 4) with each packet's length and status returned; with an older WINUSB they are refused. Not done: selective suspend, surprise removal of the stack (a removed device's URBs fail), and a fuller KS / AVStream layer that Microsoft's `usbaudio.sys` would need on top of the transfers. `HOSTCTL usb` lists WINUSB's devices and their INF matches.

## WDM driver images on Windows 95 and 98 (first stage)

`WINWDM.386` contains a PE loader for x86 WDM driver images. Its test path described here is built only into the test image `build/kitload/WINWDM.386`, which `build_msvc.py` builds ("Build on Linux"); `build/WINWDM.386`, the `W1xx.386` targets and so every release image answer `WK_IOCTL_LOAD` as an unknown control (design record 0029, section 8). Win32 programs reach the drivers the second stage hosts through the gateway of `docs/using/vmm-gateway.md`. With the test image, a Win32 program sends the bytes of a `.SYS` file with `DeviceIoControl` code `WK_IOCTL_LOAD` (`src/qa/load_client.c`, `LOADTEST.EXE file.sys [run]`); the VxD maps the image into locked system pages, relocates it, links its imports against the services of the VMM backend (I/O manager subset, pool, spin locks, interlocked operations, port I/O, stall, the Microsoft C 64-bit helpers) and lists every name it lacks. With nothing missing it runs `DriverEntry`, sends create, device control and close requests to the driver's first device and calls `DriverUnload`. The host's PortCls and KS helpers are built as the library `WIN95/PORTCLS.SYS` for this backend, not yet read in a guest; hosted PortCls drivers on Windows 95/98 and 3.1 still need DPCs, timers, events, PCI resources, VPICD interrupts, DMA adapters and a WinMM client. Windows 3.1 has no client for the loader yet.

## PCI test device

Attach QEMU's `pci-testdev` to the root PCI bus, then choose **PCI test** in WINWDM Info. The diagnostic finds PCI ID `1b36:0005`, reads its assigned I/O BAR, and supplies a translated port resource to the function driver in `src/kernel/pci_device.c`. The driver validates the device's test header and reads its counter after two writes. The legacy bus adapter sends start, stop, restart, remove and D3/D0 requests. The test checks that I/O is rejected while stopped, powered down, and after removal. Removal also waits for a protected asynchronous request to complete. These transitions belong to this device's private test bus. On a uniprocessor x86 PC whose NT HAL has no PCI bus handler, the explicit diagnostic reads PCI configuration mechanism 1 and restores the selector after each cycle. It translates the assigned I/O range through the PC's ISA port space. This path was exercised on Microsoft NT 3.1. [QEMU device specification](https://www.qemu.org/docs/master/specs/pci-testdev.html)

The native QA executable `bin/KITCHK.EXE /pci=1.00` requires the named target and PCI result. Use `/pci` to accept any of the six targets. It records the active selection and writes `KITCHK.TXT` beside itself. On Win9x the VxD validates all return values internally. The Win32 caller receives a success code and zero output bytes. On NT the counter and filter bits are returned to the caller.

## Build on Linux

From the WINWDM directory in the provisioned cloud workspace, run `sh src/installer/cloud-build.sh` to rebuild the kit, verify the installer folders and stage the deliverables in `bin/`. Set `WDM_TOOLS` if the provisioned tool tree was moved.

The kernel images (`WINWDM.SYS` and the `W1xx.SYS` targets, `WDMHOST.SYS`, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, the NDIS 5 miniport host `WKNDIS.SYS` and its translators `WKNDIS95.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS`, `WINWDM.386` and the `W1xx.386` targets), the Windows 95 class library `PORTCLS.SYS` (`WIN95/PORTCLS.SYS`) and the test drivers are built first, on Windows, with MSVC 6.0 and the DDKs, by one script:

```
python src/installer/build_msvc.py --msvc <MSVC 6.0> --w2kddk <Windows 2000 DDK> --nt4ddk <NT 4.0 DDK>/ddk --nasm <nasm.exe> --jwlink <JWlink.exe> --watcom <Open Watcom 2> nt class host tests selftest vmm ndis w32
```

With no group the script builds them all and, last, `w32`: every program that Open Watcom 2 builds (`--watcom`, `WATCOM` or `tools/watcom`), by the rules of `src/mk/gui.mk` through `src/installer/build_w32.py` (the run time of `src/rt` in both word sizes; the Win32 programs of `gui.mk`, `HOSTCTL.EXE` and `WDMWAVE.DLL` among them; the Win16 `W16CHECK.EXE`; Setup, Info and Uninstall of `src/build/WIN3` (Win16) and of `src/build/NT3`, which `build_w32.py` writes through `src/installer/build_gui.py` beside the kernel images and, with no kernel images there, are not built), and copies `WKBUS.INF` and `WKFILT.INF` (from `src/qa`) and `RUN-LEVEL.TXT`, `RUN-NOTIFY.TXT` and `RUN-NOTIFY31.TXT` (from `docs/testing/reported-levels/run-level.txt` and `docs/testing/wdm-110-notify/run-notify.txt` and `run-notify31.txt`) into `src/build`, for the guest rounds.

Each kit may be given instead by `WK_MSVC6`, `WK_W2KDDK`, `WK_NT4DDK`, `WK_NASM` and `WK_JWLINK`, and when neither is given the script looks in `tools/` (`MSVC600` or `msvc6`, `ntddk`, `nt4ddk`, `nasm/nasm.exe`, `jwlink/jwlink.exe`; `watcom` for Open Watcom 2's `WATCOM`), where a folder may be a link; a missing kit stops the script. The kits: MSVC 6.0 (`cl` 12.00.8804), the Windows 2000 DDK 5.00.2195, the Windows NT 4.0 DDK 4.00.1381, NASM 3.02 for Windows and JWlink 1.9beta 13 built for Windows with Open Watcom 2 from https://github.com/JWasm/JWlink at commit `0613199039ec83adab3a9422523eabb991b7131b`, with line 80 of `c/libr.c` changed from `unsigned long` to `size_t`; `docs/references/README.md` gives their hashes. The script writes the images into `src/build` under the names Make uses, the test image `src/build/kitload/WINWDM.386` among them; when Make runs on another host, copy that folder there before the next step. Make builds none of these images: a target that needs one that is missing stops with a message naming the script.

The step that holds the Open Watcom programs to their import lists follows on the same Windows host, where the Open Watcom 2 kit is, since Make builds a Win16 program only where Open Watcom for Linux is installed: from the WINWDM directory,

```
python scripts/check-imports.py src/build/W16CHECK.EXE src/build/WIN3/SETUP.EXE src/build/WIN3/INFO.EXE src/build/WIN3/UNINST.EXE src/build/HOSTCTL.EXE src/build/KITCHK.EXE src/build/WAVETEST.EXE src/build/WDMWAVE.DLL src/build/NT3/SETUP.EXE src/build/NT3/INFO.EXE src/build/NT3/UNINST.EXE src/build/NT3/NTSVC.EXE
```

Every line must read `ok` and the last `0 failed`; a program over its list in `scripts/imports` stops the build (`scripts/imports/README.md` says how a list is drafted and when a row may be added). `make check` on the Linux host then reads the NE and LE images in the copied `src/build` again (`check-imports`), which needs no Open Watcom there.

Then, on Linux, install GNU Make, a host C compiler, Python 3, the i686 MinGW-w64 GCC (for one compile-only check of the NDIS layouts), NASM, Open Watcom v2 for Linux, ANSI NSIS 3.11 and mtools. Add the tool binaries to PATH. Set `WATCOM` to the Open Watcom installation root. Pillow is needed only to redraw the included artwork.

```sh
cd src
make check
make package build/KITCHK.EXE
python3 qa/check_media.py
python3 installer/release.py
```

`build/kitload/WINWDM.386` is the one image that answers `WK_IOCTL_LOAD`; `make kitload-check` reads the link maps `build_msvc.py` writes beside the images to show that no other VMM image carries it. Override `CC32` on the Make command line when the cross compiler lives outside the default. The version constants come from the Microsoft header. The kernel images are compiled against the Windows 2000 DDK's declarations, with this repository's own for what that DDK lacks. Intermediate build files appear under `src/build/`.

The bitmap library also has C linkage for C++ callers. When including the MinGW-w64 12 DDK in a C++ translation unit, define `__INTRINSIC_DEFINED_InterlockedBitTestAndSet` and `__INTRINSIC_DEFINED_InterlockedBitTestAndReset` on the compiler command line to avoid duplicate declarations in those headers. From the project directory run `python3 src/installer/release.py WINWDM-X86.zip` after the build to bundle the installers, library, source tree and test evidence.

The i386 NSIS stub and plugins matter on a Pentium. Some packaged x86 ANSI builds emit CMOV instructions. On Linux with the NSIS 3.11 source, a MinGW-w64 cross compiler and SCons, apply `src/installer/nsis-i386.patch` in the NSIS source tree and run the following command.

```sh
scons -j4 NSIS_SCONS_GNU_ENVPATHHACK=1 SKIPUTILS=all SKIPMISC=all zlib nsDialogs System
```

Copy the resulting ANSI zlib stub to `Stubs/zlib-x86-ansi` and the ANSI nsDialogs.dll and System.dll to `Plugins/x86-ansi/` in a private copy of the NSIS data tree. Set `NSISDIR` to that tree before running Make. [NSIS 3.11 source](https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11.orig.tar.gz) - [Open Watcom](https://github.com/open-watcom/open-watcom-v2/releases) - [JWlink](https://github.com/Baron-von-Riedesel/JWlink)

For NSIS 3.11 on a host without an i686 C++ cross compiler, put a wrapper named `i686-w64-mingw32-g++` that runs `i686-w64-mingw32-gcc` on PATH (the stubs and the two plugins are C), build the Linux `makensis` with `scons VERSION=3.11 SKIPSTUBS=all SKIPPLUGINS=all SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no PREFIX=<tree> install-compiler`, the default stub with `scons zlib`, the ANSI stub and plugins with `UNICODE=no zlib nsDialogs System`, and the Modern UI resources with the `UIs` utility target. The data tree needs `Include`, `Contrib/Modern UI 2`, `Contrib/Graphics`, `Contrib/Language files`, `Contrib/UIs`, `Stubs/zlib-x86-ansi`, `Stubs/zlib-x86-unicode`, `Stubs/uninst` and `Plugins/x86-ansi`; set `NSISDIR` to it. The distributions in `bin/` were rebuilt this way with GCC 13 and MinGW-w64 11 headers, so their bytes differ from the v1.0 images. The folders and the Explorer installer also carry the WDM driver host (`HOST\WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`); WINWDM Info shows the host's devices and log under **Drivers -> WDM driver host**.

## QEMU

Use QEMU system emulation with an installed x86 OS image. The launcher creates a persistent qcow2 overlay for setup, restarts and uninstall. Pass the same overlay path on every launch. For a DOS-booted Win3 guest, supply the guest's boot floppy and its original CHS geometry when needed.

```sh
python3 src/qa/qemu_guest.py win95 win95-installed.img win95-test.qcow2 --pci-test
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb --headless
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb-audio playback.wav --headless
python3 src/qa/qemu_guest.py win3 win31-installed.img win31-test.qcow2 --boot-floppy dos.img --chs 128 16 63
```

The launcher attaches a test floppy read-only to carry files into the guest: by default it makes one from the edition folder of the guest's system (`WIN3`, `NT3` or `DESKTOP`, `--edition` names another) in `src/build/`, beside the overlay, and `--media` names an image of your own. These images are test media and are not shipped. Add `--headless` to open the QEMU monitor in the terminal. Use `screendump screen.ppm` there to capture the guest and `quit` to close QEMU. The development archive contains the kit and its test evidence. Supply an OS disk for each guest. The [guest test matrix](src/qa/RESULTS.md) records which systems actually booted and which flows ran.

For USB audio on Windows 98 FE, copy `bin/FEAUDIO/QEMUAUD.INF` into the guest's Windows INF directory before attaching QEMU's USB audio device. This optional file matches VID 46F4 and PID 0002 to the audio class driver on the original FE media. Supply that media if Windows asks for files. Boot with `--usb-audio playback.wav` using a new WAV filename for each run. To repeat the measurement, build `build/W9DEVS.EXE` and `build/ICHWAVE.EXE`, run each with `/usb` in the guest, close QEMU and run `python3 src/qa/ich_wave_capture.py playback.wav` on the host. [Guest report, binary checks and recording measurements](src/qa/evidence/win98fe-usb-audio.txt)

## License

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; the licence's text is in [LICENSE](LICENSE). The documentation is under the Creative Commons Attribution 4.0 International License, SPDX `CC-BY-4.0`, as [LICENSE-docs.md](LICENSE-docs.md) says. The Windows applications are built with Open Watcom's compilers and linker and link none of its library. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2). The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations. Their licensing and attribution notices are in [licenses](licenses/). Windows guest screenshots document interoperability. Operating system images and vendor driver packages are supplied separately by the tester.
