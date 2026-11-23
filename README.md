# WINWDM

WINWDM brings a source-compatible subset of the Windows Driver Model to legacy x86 Windows. The same software and PCI function-driver sources compile for the Windows Virtual Machine Manager (VMM) and the NT I/O Manager. The reference is `wdm.h` from Microsoft.Windows.WDK.x64 **10.0.28000.2526**, which declares WDM major **6**, minor **0**. [Microsoft WDK package](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526)

WINWDM implements 26 RTL bitmap routines, six cancel-safe queue routines, four remove-lock operations and IRP reuse. Its software driver has a buffered control device, an attached filter and a PCI function-driver example with local PnP and power dispatch. Independent hardware drivers may require interrupts, DMA, memory management, bus and class drivers, system-wide Plug and Play and power coordination, or additional kernel APIs. Full WDM 6.0 compatibility remains open. Windows 98 First Edition and Second Edition already provide native WDM 1.00. [Microsoft WDM version table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable)

The NT backend loads a native x86 PE driver (`WINWDM.SYS`). The enhanced-mode backend links the same function-driver source into a Windows VxD (`WINWDM.386`). Windows 98 FE also has a native WDM loader in `NTKERN.VXD`. The current Win9x installer uses the VxD backend. Loading independent, unmodified manufacturer WDM binaries on the requested legacy systems remains a release requirement. The original WDMHDA 0.26 audio driver failed to load on Microsoft NT 3.1, 3.50, 3.51 and 4.0 with WINWDM installed. It requires PortCls, the general WDM DMA adapter interface and other kernel services. [Guest loader results](src/qa/evidence/wdmhda-native-load.txt) - [Binary import audit](src/qa/evidence/wdmhda-imports.txt)

Microsoft's unchanged `ICHAUD.SYS` 4.90.2509.1 also failed its native load test on NT 3.1, 3.50, 3.51 and 4.0 with WINWDM 6.0 installed. QEMU exposed the Intel AC'97 controller listed in its INF. NT 4.0 supplied all 19 imported kernel and HAL names. The driver also imports eleven PortCls services. [AC'97 driver identity, loader results and imported services](src/qa/evidence/ich-audio-nt.txt)

On Windows 98 First Edition, Microsoft's original USB host and hub drivers used the built-in NTKERN to enumerate two external hubs while WINWDM was active. The original FE USB audio driver played 48,000 stereo frames through the stock FE streaming stack. A separate Windows 98 Second Edition reference played through the original Intel AC'97 driver and the SE class stack. Both QEMU recordings contained the requested tones on the correct channels. On NT 4.0 with WINWDM's optional PortCls provider, the loader stopped at the missing `PcRegisterSubdevice` import. [First Edition USB transfers](src/qa/evidence/win98fe-usb-native.txt) - [First Edition USB audio](src/qa/evidence/win98fe-usb-audio.txt) - [Second Edition AC'97 audio](src/qa/evidence/win98se-ichaud-native.txt) - [NT loader result](src/qa/evidence/nt4-portcls-ichaud.png)

Installers and SDK archives are in [bin](bin/). The source, build scripts and QEMU evidence are in [src](src/).

All six selectable targets passed live PCI I/O in eleven Microsoft guest configurations. Each of the 66 installed kernel images matched its selected distribution image. The matrix covers Windows 3.0, 3.1, standard 3.11, Windows for Workgroups 3.11, Windows 95 retail and OSR2, Windows 98 First Edition, and NT 3.1, 3.50, 3.51 and 4.0. The First Edition kernel and USER32 both identified build 4.10.1998. [Guest results](src/qa/RESULTS.md) - [Windows 98 FE disk identity and six targets](src/qa/evidence/win98fe-targets.txt) - [NT 3.50 installation](src/qa/evidence/nt350-media.txt)

## Install

Mount `bin/WINWDM.IMA` as a 1.44 MB floppy in a running Windows guest. Choose the installer for its shell.

| Windows guest | Setup path on A: | Access after installation |
| --- | --- | --- |
| Windows 3.0 or 3.1x in 386 enhanced mode | `A:\WIN3\SETUP.EXE` | Open the WINWDM group in Program Manager for Info and Uninstall. |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager | `A:\NT3\SETUP.EXE` | Open the WINWDM group for Info and Uninstall. All six target selections passed on each system. |
| Windows 95, 98 FE or NT 4.0 with Explorer | `A:\DESKTOP\SETUP.EXE` | Open WINWDM Info on the desktop. Remove the kit through Control Panel, Add/Remove Programs. |

Choose **1.00, 1.05, 1.10, 1.20, 1.30 or 6.0** on the WDM version page. Setup installs one target-specific kernel image under the standard driver filename. Version 6.0 is the default. On Explorer guests, `SETUP.EXE /S /WDM=1.05` selects the same image without opening the wizard. To switch targets, remove the installed kit, then run Setup again. WINWDM Info queries the active kernel to display the selection.

The 1.x images use two devices with 64-byte extensions for the startup diagnostic and size probe IRPs to the attached stack. The 6.0 image exercises seven devices, a 5,000-byte extension and at least 12 IRP locations. The enhanced-mode 1.x builds reserve four data pages at startup. The 6.0 build reserves sixteen. All can grow the resident pool when the interrupt level permits. Each label identifies the chosen WINWDM target. Availability of individual DDIs and external driver support still depend on the implemented services.

Use drive B: if A: holds a DOS boot disk. Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 3.x and 9x, restart Windows before opening Info. The **Refresh** button issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

Open **WINWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

The registration is demand-start. Retry, conflicting filenames, third-party service ownership, failed starts and cleanup after restart were tested on NT 3.1, 3.50, 3.51 and 4.0. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present. [Native driver management](src/qa/evidence/native-driver-manager.txt)

On NT 3.50, 3.51 and 4.0, the original Microsoft `HIDPARSE.SYS` from Windows 98 FE decoded three QEMU USB keyboard reports. NT 3.1 rejected the same image with error 193. Windows 98 FE also delivered live USB keyboard input to Notepad through its own HID stack. [Original driver identity, captured keys and per-guest results](src/qa/evidence/vendor-hid-input.txt)

## Source interface

The same PCI function-driver source builds for NT and VMM. It shows device-start and power requests, a removal lock and I/O against an assigned resource. In the Makefile, `build/nt_pci_device.o` and `build/vxd_pci_device.o` compile this file with the appropriate declarations. The NT output is a native SYS. Enhanced-mode Windows uses the VxD output. [PCI function-driver example](src/kernel/pci_device.c) - [Build rules](src/Makefile)

`src/include/wdm_bitmap.h` maps the following WDM names to the kit's statically linked symbols. Define `WK_NATIVE_TYPES` before including the header in a WDM driver to use the DDK's type declarations. Link the x86 COFF archive for your backend, or compile `src/kernel/bitmap.c` into the driver. Keep the bitmap buffer DWORD-aligned and supply in-range indices to the update and count operations.

| Operation | Available functions |
| --- | --- |
| Initialize, read and modify | RtlInitializeBitMap, RtlTestBit, RtlSetBit, RtlClearBit, RtlSetBits, RtlClearBits, RtlSetAllBits, RtlClearAllBits |
| Test and count ranges | RtlAreBitsSet, RtlAreBitsClear, RtlNumberOfSetBits, RtlNumberOfClearBits, RtlNumberOfSetBitsInRange, RtlNumberOfClearBitsInRange |
| Locate and claim bits | RtlFindSetBits, RtlFindClearBits, RtlFindClearBitsAndSet, RtlFindSetBitsAndClear |
| Enumerate clear runs | RtlFindNextForwardRunClear, RtlFindLastBackwardRunClear, RtlFindFirstRunClear, RtlFindLongestRunClear, RtlFindClearRuns |
| Scan integers | RtlFindLeastSignificantBit, RtlFindMostSignificantBit, RtlNumberOfSetBitsUlongPtr |

Include `src/include/wdm_csq.h` after the DDK declarations. Link `bin/libwinwdm.a` for a native NT driver or `bin/libwinwdm-vmm.a` for the enhanced-mode VMM backend. The two archives provide the same 37 source-level routines using their host's synchronization primitives. The six queue routines are `IoCsqInitialize`, `IoCsqInitializeEx`, `IoCsqInsertIrp`, `IoCsqInsertIrpEx`, `IoCsqRemoveIrp` and `IoCsqRemoveNextIrp`. The queue uses the driver's locking callbacks. Cancellation and dequeue compete for ownership of each IRP.

The software driver attaches an unnamed filter to its named base device. Both layers handle live I/O. The base sets one reply bit and the filter's completion routine sets the second bit while unwinding the IRP. The asynchronous path arms a cancel routine and returns `STATUS_PENDING`. NT completes requests on a system thread. The VMM completes them in a scheduled global event. The Win16 protected-mode API and the synchronous Win9x device-control entry point wait on a VMM semaphore for deferred work. NT also accepts overlapped I/O. The VMM backend uses locked system pages for variable-sized devices and extensions, per-request completion data and uncharged IRPs with 1 to 126 stack locations. On NT the I/O manager owns the underlying allocation. Include `wdm_remove_lock.h` for the four removal operations and `wdm_irp.h` for `IoReuseIrp`. Device removal closes admission to new I/O and waits for earlier requests to release their locks.

### Native NT SCSI miniports

Source-built x86 SCSI miniports can call `WkScsiPortInitialize` from DriverEntry. Include the NT DDK, `srb.h` and then `src/include/wdm_scsi.h`. Link `bin/libwinwdm.a` and the platform SCSIPORT import library. The helper chooses a 64-byte descriptor for ISA, EISA, Micro Channel or internal adapters when their extended fields are unused. It retains the 76-byte layout for PCI matching, preserves an active adapter-control callback and passes unfamiliar descriptor sizes to the system unchanged. It leaves the caller's original descriptor intact.

The same compiled test miniport reached its adapter search callback on NT 3.1, 3.50, 3.51 and 4.0. A PCI registration for the emulated NCR 53C810 retained its hardware IDs and reached the callback on 3.50, 3.51 and 4.0. NT 3.1 rejected that registration before searching for an adapter. Existing vendor binaries continue to use the functions named in their import tables. [Native SCSI registration results](src/qa/evidence/scsi-registration.txt) - [Microsoft miniport registration interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/srb/nf-srb-scsiportinitialize)

### Native NT common-buffer DMA

An x86 NT bus-master driver can obtain an adapter from the system HAL and pass it to `WkDmaAllocateCommonBuffer`. Include `ntddk.h` and `src/include/wdm_dma.h`, link `bin/libwinwdm.a` and the HAL import library, and initialize a `WK_DMA_COMMON_BUFFER` to zero. Supply the transfer length, the highest bus address the hardware accepts and the cache setting. A successful allocation returns the CPU address and the device-visible logical address. The helper checks the full address range. Call at PASSIVE_LEVEL, stop device DMA before freeing, and release with `WkDmaFreeCommonBuffer`. The driver owns synchronization for its buffer.

The same SYS used QEMU's EDU PCI bus master to write 4,096 bytes to device memory and read them back into a separate destination on NT 3.1, 3.50, 3.51 and 4.0. Every byte matched. This interface supports source-built common-buffer users. Scatter/gather DMA and the general WDM `IoGetDmaAdapter` interface remain open. [DMA driver example](src/qa/edu_dma.c) - [Guest measurements](src/qa/evidence/nt-edu-dma.txt)

### Native NT line interrupts

Source-built x86 NT drivers can call `IoConnectInterruptEx` and `IoDisconnectInterruptEx` for a fully specified hardware interrupt. Include `src/include/wdm_interrupt.h` after the DDK and link `bin/libwinwdm.a`. At PASSIVE_LEVEL, supply the device object, translated vector, IRQLs, affinity, sharing mode and resident interrupt service routine with `Version = CONNECT_FULLY_SPECIFIED`. Keep the service routine and its context resident until the device has stopped generating interrupts and disconnection completes. Other connection types return `STATUS_NOT_SUPPORTED` and the supported version.

In QEMU, the same SYS connected and disconnected twice on NT 3.1, 3.50, 3.51 and 4.0. Each interrupt raised by the EDU device reached the handler and was acknowledged. The NT 3.51 HAL reported its own PCI interrupt number, 0x14, for the firmware line numbered 10. This test used the vector supplied by each guest HAL. [Driver and source-level interface](src/kernel/interrupt.c) - [Interrupt measurements](src/qa/evidence/nt-edu-interrupt.txt)

### PortCls on native NT

The optional x86 driver `bin/AUDIO/PORTCLS.SYS` provides `PcGetTimeInterval`, `PcNewInterruptSync`, `PcNewResourceList` and `PcNewResourceSublist`. The resource objects copy raw and translated descriptors, preserve their association, and support bounded sublists. An independent SYS selected a real QEMU PCI interrupt from a sublist, synchronized callbacks at the hardware interrupt level, and verified Normal, All and Repeat dispatch on the four native NT releases. [Native audio class results](src/qa/evidence/nt-portcls-interrupt.txt)

### Kernel Streaming on native NT

The optional x86 module `bin/AUDIO/KS.SYS` implements seven static pin queries through `KsPinPropertyHandler` and three topology queries through `KsTopologyPropertyHandler`. A driver can query pin count, direction, communication type, category, interfaces, media and supported data ranges. The topology handler returns categories, node types and directed connections. Both handlers receive the captured property and system-mapped output from their caller. They report the required buffer size and leave IRP completion to the caller. Extended data ranges retain their format bytes and eight-byte alignment. Attribute lists, localized names and dynamic pin queries remain unsupported. [Native NT 3.1, 3.50, 3.51 and 4.0 results](src/qa/evidence/nt-ks-properties.txt)

`KsPinDataIntersection` matches a caller's ordered data ranges to the selected pin descriptor and invokes the minidriver's x86 callback. On all four NT releases an independent client rejected an unsupported sample rate, negotiated stereo 16-bit PCM at 48,000 Hz, and verified wildcard, size-query and short-buffer behavior. Attribute lists remain unsupported. [Format negotiation results](src/qa/evidence/nt-ks-properties.txt) - [Microsoft KS intersection contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspindataintersection)

The native `KsCreatePin` and `KsValidateConnectRequest` implementations open a pin relative to a filter handle and validate the interface, medium, communication type and format. On NT 3.1, 3.50, 3.51 and 4.0, two independent pin handles exchanged 512 PCM bytes through a software loopback filter using the standard KS write and read controls. The test filter supplies the kernel-mode packet transport. [Native pin creation and packet verification](src/qa/evidence/nt-ks-properties.txt)

The original First Edition KS module exports 101 names. Its PortCls module imports 29, of which the current KS provider supplies four. General packet capture and queuing, the PortCls Wave and Topology ports, adapter registration, hardware playback on pre-WDM NT and a Win3.x/Win95 PE loader equivalent to NTKERN remain open. Use the optional class modules on a native NT test disk without an existing provider of the same name. [First Edition class comparison](src/qa/evidence/win98fe-class-coverage.txt)

### Native USB descriptor helpers

`bin/USB/USBD.SYS` is an experimental x86 NT module for parsing USB configuration descriptors and constructing select-configuration requests. Its build and export names have been checked. Live hardware transfers through this module are unverified. Setup leaves it in the optional USB directory of the distribution.

## WDM driver host on native NT

`WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0 (QEMU-tested on NT 3.1 and 4.0; NT 3.50 and 3.51 were not run). It maps each image itself, so NT 3.1's rejection of 32-byte section alignment (error 193) and missing kernel exports (error 127) no longer stop a driver before its entry point. Imports are linked against the running NTOSKRNL and HAL first. Names those kernels lack come from the host: WDM 1.10 kernel services (`IoGetDmaAdapter` with `DMA_OPERATIONS` and scatter/gather lists, `IoGetDeviceProperty`, `IoAttachDeviceToDeviceStack`, `IoAllocateDriverObjectExtension`, work items, `Po*`, periodic `KeSetTimerEx`, fast mutexes, `Kf*`/`Kef*` spin locks, `Interlocked*`, the Microsoft C 64-bit helpers and C runtime names). `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` imports resolve to the host's own implementations.

The host gives each driver its own driver object and runs a small Plug and Play manager. It enumerates the PCI bus, creates a physical device object for every function whose ID matches the driver's INF, assigns raw and translated resources through the HAL (or the firmware BARs where NT 3.1 has no PCI bus handler), calls `AddDevice` and sends `IRP_MN_QUERY_CAPABILITIES`, `IRP_MN_START_DEVICE` and a system power IRP. The PDO answers the PCI bus driver's PnP and power requests, including `BUS_INTERFACE_STANDARD` and configuration space access. Device interfaces appear as `\\.\WDMIF<n>` links and are listed under the service's `Interfaces` key.

The host's PortCls implements adapter initialization and registration (`PcInitializeAdapterDriver`, `PcAddAdapterDevice`, `PcRegisterSubdevice`, physical connections, adapter power management, registry keys, service groups, DMA channels, I/O timeouts, `PcDispatchIrp`, `PcCompleteIrp`, `PcForwardIrpSynchronous`, `PcGetDeviceProperty` and accepting DRM stubs) and the WavePci, WaveCyclic and Topology ports. Each subdevice is a KS filter with pin, topology and miniport automation properties, data intersection, pin creation, ordered state changes, `IOCTL_KS_WRITE_STREAM`/`READ_STREAM` packet queuing, WavePci mappings and the WaveCyclic buffer copy.

In QEMU the unchanged Microsoft `ICHAUD.SYS` 4.90.2509.1 started on the emulated Intel AC'97 controller on NT 4.0 and NT 3.1 and played three seconds of 997/1511 Hz stereo through its WavePci port without a gap. [Logs, file hashes and recordings](src/qa/evidence/host-ichaud-nt.txt)

The unchanged Microsoft `ES1370MP.SYS` also started on NT 4.0 and played through its WaveCyclic port with `IoGetDmaAdapter` buffers. It selects the DAC1 rate with byte writes to the control register, which QEMU's ES1370 model drops (every rate played at 5512 Hz). With the per-driver `PortQuirks` value 2 (`HOSTCTL install ... /quirks 2`) the host writes such bytes as read-modify-write DWORDs, and 11,025, 22,050 and 44,100 Hz streams played at the right pitch and speed; QEMU's ES1370 output still has occasional 10 ms dropouts. Real hardware needs no quirk. `PortQuirks` value 1 logs a driver's port writes. [ES1370 evidence](src/qa/evidence/host-es1370-nt4.txt) - [WDM page classification](src/qa/evidence/wdm-classification.csv)

Install with `HOSTCTL.EXE` from a directory that also holds `WDMHOST.SYS` (and `WDMWAVE.DLL` for WinMM programs):

```
HOSTCTL install ICHAUD C:\DRIVERS\ICHAUD.SYS /inf C:\DRIVERS\WDMA_INT.INF
HOSTCTL start
HOSTCTL wave install
HOSTCTL boot
```

`install` copies the host and the driver to `System32\Drivers`, creates the demand-start `WDMHOST` service, records the driver with the PCI hardware IDs of its INF and imports the INF's `HKR` settings (the install section's `AddReg`, its `.HW` section and the `AddReg` of every `AddInterface` line, preferring `.NTX86` and `.NT` sections). The host copies them to the device's driver and hardware keys and to its interfaces when it starts the device, so `IoOpenDeviceRegistryKey`, `PcNewRegistryKey` and interface names such as `FriendlyName` see the INF values. `/quirks N` sets the per-driver `PortQuirks` value (1 logs port writes, 2 writes bytes and words as read-modify-write DWORDs for QEMU's ES1370, 4 logs reads). `boot` changes the service to system start (`boot auto`: started by the Service Control Manager). `list` shows the registered interfaces, `play` and `record` render a test tone through or capture from the first PCM pin of the `Wave` filter, `kstest` exercises the KS clock, events, allocator and cancellation, and `log` prints the host's diagnostic log.

### WinMM programs: WDMWAVE.DLL

`HOSTCTL wave install` copies `WDMWAVE.DLL` to `System32` and registers it as a WinMM wave driver in the `[Drivers32]` section (NT 4.0: the first free `waveN` entry; NT 3.1, whose WinMM reads only `wave`, keeps the previous value in `wdmwave.prev` and restores it on `HOSTCTL wave remove`). Every render and capture pin of a hosted `Wave` filter becomes a waveOut or waveIn device, named after the INF's interface `FriendlyName`. The driver converts the application's 8- or 16-bit mono or stereo PCM to the pin's format and rate, keeps eight 20 ms KS stream requests in flight, and supports loops, pause, restart, reset, positions and volume. Sound Recorder, `sndPlaySound` and the NT 4.0 logon and logoff sounds played through the unchanged `ICHAUD.SYS`; waveIn recorded at 11,025 to 48,000 Hz. Over ES1370MP.SYS's WaveCyclic port the driver played 48,000, 44,100, 22,050 (8-bit mono) and 11,025 Hz (mono) streams at the right pitch with headers returned in time, and recorded at 11,025 to 44,100 Hz, in QEMU runs with `-icount` (without it, the loaded test machine stalled the guest for seconds while QEMU's ES1370 kept consuming in real time, which garbled WinMM and HOSTCTL alike). The port reads the hardware position under its lock and continues writing at the hardware position after an underrun; WDMWAVE opens 16-bit stereo pins where offered and converts the client's format. Set `WDMWAVE_TRACE` to a file name to log stream events. [WaveCyclic evidence](src/qa/evidence/host-winmm-wavecyclic.txt) [WinMM, capture, KS event and AddReg evidence](src/qa/evidence/host-winmm-nt.txt)

The host's KS objects support `IOCTL_KS_ENABLE_EVENT`/`DISABLE_EVENT` (end of stream, looped-streaming positions, clock position and interval marks, and the events in miniport automation tables through `IPortEvents`), a clock (`KSNAME_Clock`) and a default allocator (`KSNAME_Allocator`) opened relative to a pin, `KSPROPSETID_Stream` allocator and master clock handles, capture through `IOCTL_KS_READ_STREAM` on WavePci and WaveCyclic pins, and cancel routines on queued stream requests (WavePci mappings are revoked from the miniport).

NT 3.1's `DRIVER_OBJECT` has 22 dispatch entries (up to `IRP_MJ_SET_SECURITY`); earlier host builds filled 28 and overwrote the next pool block, which stopped NT 3.1 intermittently right after `HOSTCTL start` and always when the host started at boot. The host now sizes the table from the object and gives its PCI device objects their own driver object with all 28 entries. On NT 3.1 four demand-start runs passed without a stop, and with `HOSTCTL boot` (system start) the host started with the kernel and NT 3.1's logon sound played through `ICHAUD.SYS`. `WDMWAVE.DLL` still starts a demand-start host the first time a program asks for wave devices. [NT 3.1 start-up evidence](src/qa/evidence/host-nt31-start.txt)

### USB drivers through WINUSB

With WINUSB's NT driver (`winusbnt.sys`, a separate package) installed, the host registers as a client of its device interface. A USB device whose `USB\VID_xxxx&PID_yyyy` or `USB\Class_xx` a hosted driver's INF lists (`HOSTCTL install` now records USB IDs as well as PCI ones) gets a USB physical device object with usbhub-style hardware and compatible IDs, and the driver's stack is started on it. Its URBs (`IOCTL_INTERNAL_USB_SUBMIT_URB`) become WINUSB calls: device / configuration / string descriptors, `SELECT_CONFIGURATION` and `SELECT_INTERFACE` with pipe handles, standard, class and vendor requests, feature and status requests, `GET_CONFIGURATION` / `GET_INTERFACE` on endpoint 0 (from a worker when a URB comes above `PASSIVE_LEVEL`), bulk and interrupt transfers as asynchronous, cancellable submissions, `ABORT_PIPE`, `RESET_PIPE` and `GET_CURRENT_FRAME_NUMBER`; `IOCTL_INTERNAL_USB_GET_PORT_STATUS`, `RESET_PORT` and `CYCLE_PORT` are answered. Isochronous transfers (`URB_FUNCTION_ISOCH_TRANSFER`, up to 256 packets, started as soon as possible) go through WINUSB's `SubmitIso` (its client interface version 4) with each packet's length and status returned; with an older WINUSB they are refused. Not done: selective suspend, surprise removal of the stack (a removed device's URBs fail), and a fuller KS / AVStream layer that Microsoft's `usbaudio.sys` would need on top of the transfers. `HOSTCTL usb` lists WINUSB's devices and their INF matches. In QEMU on NT 4.0 the test driver `WKUSBT.SYS` (`src/qa/usb_test_drv.c`, an ordinary WDM USB function driver that imports `USBD.SYS`) passed all 14 checks on a `usb-bulkperf` device behind xHCI: descriptors, configuration, vendor request, bulk OUT and IN (buffer and MDL), interrupt IN, four transfers in flight, the device's own byte counters, `GET_STATUS`, `IoCancelIrp`, `RESET_PIPE`. On a `usb-audio` device it selected the streaming alternate setting and sent 125 isochronous URBs of 16 packets: no packet error, and QEMU's audio output had the 1 kHz tone for 1.98 s at 82 dB SNR without a gap. [USB bridge evidence](src/qa/evidence/host-usb-urb.txt) - [isochronous](src/qa/evidence/host-usb-iso.txt) - [first stage](src/qa/evidence/host-usb-bridge.txt)

## WDM driver images on Windows 95 and 98 (first stage)

`WINWDM.386` contains a PE loader for x86 WDM driver images. A Win32 program sends the bytes of a `.SYS` file with `DeviceIoControl` code `WK_IOCTL_LOAD` (`src/qa/load_client.c`, `LOADTEST.EXE file.sys [run]`); the VxD maps the image into locked system pages, relocates it, links its imports against the services of the VMM backend (I/O manager subset, pool, spin locks, interlocked operations, port I/O, stall, the Microsoft C 64-bit helpers) and lists every name it lacks. With nothing missing it runs `DriverEntry`, sends create, device control and close requests to the driver's first device and calls `DriverUnload`. In QEMU, the test driver `WKLOADT.SYS` (built as an ordinary NT driver) loaded, answered its control request and unloaded on Windows 95 and Windows 98; `ICHAUD.SYS` linked except for its eleven PortCls imports, so it is not started. Hosted PortCls drivers on Windows 95/98 and 3.1 still need PortCls/KS, DPCs, timers, events, PCI resources, VPICD interrupts, DMA adapters and a WinMM client on this backend; Windows 3.1 has no client for the loader yet. [Loader evidence](src/qa/evidence/vmm-pe-loader.txt)

## PCI test device

Attach QEMU's `pci-testdev` to the root PCI bus, then choose **PCI test** in WINWDM Info. The diagnostic finds PCI ID `1b36:0005`, reads its assigned I/O BAR, and supplies a translated port resource to the function driver in `src/kernel/pci_device.c`. The driver validates the device's test header and reads its counter after two writes. The legacy bus adapter sends start, stop, restart, remove and D3/D0 requests. The test checks that I/O is rejected while stopped, powered down, and after removal. Removal also waits for a protected asynchronous request to complete. These transitions belong to this device's private test bus. On a uniprocessor x86 PC whose NT HAL has no PCI bus handler, the explicit diagnostic reads PCI configuration mechanism 1 and restores the selector after each cycle. It translates the assigned I/O range through the PC's ISA port space. This path was exercised on Microsoft NT 3.1. [QEMU device specification](https://www.qemu.org/docs/master/specs/pci-testdev.html)

The native QA executable `bin/KITCHK.EXE /pci=1.00` requires the named target and PCI result. Use `/pci` to accept any of the six targets. It records the active selection and writes `KITCHK.TXT` beside itself. On Win9x the VxD validates all return values internally. The Win32 caller receives a success code and zero output bytes. On NT the counter and filter bits are returned to the caller.

## Build on Linux

From the WINWDM directory in the provisioned cloud workspace, run `sh src/installer/cloud-build.sh` to rebuild the kit, verify the floppy and stage the deliverables in `bin/`. Set `WDM_TOOLS` if the provisioned tool tree was moved.

Install GNU Make, a host C compiler, Python 3, i686 MinGW-w64 GCC/binutils and DDK headers, NASM, JWlink, Open Watcom v2 for Linux, ANSI NSIS 3.11 and mtools. Add the tool binaries to PATH. Set `WATCOM` to the Open Watcom installation root. Pillow is needed only to redraw the included artwork.

```sh
cd src
make check
make media build/KITCHK.EXE
python3 qa/check_media.py
python3 installer/release.py
```

Override `CC32`, `DDK_INCLUDE` and `JWLINK` on the Make command line when the tools live outside the defaults. The tested toolchain used MinGW-w64 headers 12, GCC 14, NASM 2.16.03, and JWlink revision `c1d62bc567324c144da7be7bab9d2bda96aa1bb3`. The version constants come from the Microsoft header. The actual x86 compilation uses the MinGW DDK declarations. Intermediate build files appear under `src/build/`.

The bitmap library also has C linkage for C++ callers. When including the MinGW-w64 12 DDK in a C++ translation unit, define `__INTRINSIC_DEFINED_InterlockedBitTestAndSet` and `__INTRINSIC_DEFINED_InterlockedBitTestAndReset` on the compiler command line to avoid duplicate declarations in those headers. From the project directory run `python3 src/installer/release.py WINWDM-X86.zip` after the build to bundle the installers, floppy, library, source tree and test evidence.

The i386 NSIS stub and plugins matter on a Pentium. Some packaged x86 ANSI builds emit CMOV instructions. On Linux with the NSIS 3.11 source, a MinGW-w64 cross compiler and SCons, apply `src/installer/nsis-i386.patch` in the NSIS source tree and run the following command.

```sh
scons -j4 NSIS_SCONS_GNU_ENVPATHHACK=1 SKIPUTILS=all SKIPMISC=all zlib nsDialogs System
```

Copy the resulting ANSI zlib stub to `Stubs/zlib-x86-ansi` and the ANSI nsDialogs.dll and System.dll to `Plugins/x86-ansi/` in a private copy of the NSIS data tree. Set `NSISDIR` to that tree before running Make. [NSIS 3.11 source](https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11.orig.tar.gz) - [Open Watcom](https://github.com/open-watcom/open-watcom-v2/releases) - [JWlink](https://github.com/Baron-von-Riedesel/JWlink)

Without the provisioned tool tree, JWlink builds from its source with `make -f GccUnix.mak` (revision `c1d62bc567324c144da7be7bab9d2bda96aa1bb3`); pass its `build/jwlinkLR/jwlink` as `JWLINK`. For NSIS 3.11 on a host without an i686 C++ cross compiler, put a wrapper named `i686-w64-mingw32-g++` that runs `i686-w64-mingw32-gcc` on PATH (the stubs and the two plugins are C), build the Linux `makensis` with `scons VERSION=3.11 SKIPSTUBS=all SKIPPLUGINS=all SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no PREFIX=<tree> install-compiler`, the default stub with `scons zlib`, the ANSI stub and plugins with `UNICODE=no zlib nsDialogs System`, and the Modern UI resources with the `UIs` utility target. The data tree needs `Include`, `Contrib/Modern UI 2`, `Contrib/Graphics`, `Contrib/Language files`, `Contrib/UIs`, `Stubs/zlib-x86-ansi`, `Stubs/zlib-x86-unicode`, `Stubs/uninst` and `Plugins/x86-ansi`; set `NSISDIR` to it. The distributions in `bin/` were rebuilt this way with GCC 13 and MinGW-w64 11 headers, so their bytes differ from the v1.0 images. The floppy and the Explorer installer also carry the WDM driver host (`HOST\WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`); WINWDM Info shows the host's devices and log under **Drivers -> WDM driver host**.

## QEMU

Use QEMU system emulation with an installed x86 OS image. The launcher creates a persistent qcow2 overlay for setup, restarts and uninstall. Pass the same overlay path on every launch. For a DOS-booted Win3 guest, supply the guest's boot floppy and its original CHS geometry when needed.

```sh
python3 src/qa/qemu_guest.py win95 win95-installed.img win95-test.qcow2 --pci-test
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb --headless
python3 src/qa/qemu_guest.py win98fe win98FE_AHCI_test_1.vhd win98fe-test.qcow2 --pci-test --usb-audio playback.wav --headless
python3 src/qa/qemu_guest.py win3 win31-installed.img win31-test.qcow2 --boot-floppy dos.img --chs 128 16 63
```

The launcher attaches the kit floppy read-only. Add `--headless` to open the QEMU monitor in the terminal. Use `screendump screen.ppm` there to capture the guest and `quit` to close QEMU. The development archive contains the kit and its test evidence. Supply an OS disk for each guest. The [guest test matrix](src/qa/RESULTS.md) records which systems actually booted and which flows ran.

For USB audio on Windows 98 FE, copy `bin/FEAUDIO/QEMUAUD.INF` into the guest's Windows INF directory before attaching QEMU's USB audio device. This optional file matches VID 46F4 and PID 0002 to the audio class driver on the original FE media. Supply that media if Windows asks for files. Boot with `--usb-audio playback.wav` using a new WAV filename for each run. To repeat the measurement, build `build/W9DEVS.EXE` and `build/ICHWAVE.EXE`, run each with `/usb` in the guest, close QEMU and run `python3 src/qa/ich_wave_capture.py playback.wav` on the host. [Guest report, binary checks and recording measurements](src/qa/evidence/win98fe-usb-audio.txt)

## License

Copyright (c) 2026 WINWDM contributors. Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; the licence's text is in [LICENSE](LICENSE). The Windows applications link the Open Watcom runtime. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2). The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations. Their licensing and attribution notices are in [licenses](licenses/). Windows guest screenshots document interoperability. Operating system images and vendor driver packages are supplied separately by the tester.
