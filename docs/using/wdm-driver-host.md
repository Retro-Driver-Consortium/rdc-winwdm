# The WDM driver host and the driver images

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md: the sections "WDM driver host on native NT" (with "WinMM programs: WDMWAVE.DLL" and "USB drivers through WINUSB") and "WDM driver images on Windows 95 and 98 (first stage)". The wording is unchanged. Wording approval is recorded in roadmap question 566.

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

Use system start (`Start=1`, set by `HOSTCTL boot`) for drivers stored on disk. If the hosted image path is unavailable and the boot image provider is absent, WDMHOST logs `host: WDMHOST boot start needs a boot image provider when the hosted image path is unavailable. Use Start=1 or supply a provider. Later load requests are honoured.` once. The affected driver is left unloaded and its controllers remain available to native drivers. A kernel driver can retry the load as described in [the boot provider documentation](wdmhost-keys.md#the-systems-start).

`host register` installs the host alone, without a hosted driver: it makes the demand-start `WDMHOST` service or finds one of the name already there, and copies `WDMHOST.SYS` into `System32\Drivers` only when it made it, exiting 0 when it made the service, 1 when a service of the name is already there and is left, image and all, as found, and 2 when the copy or the manager failed. `host unregister` stops the host if it can, deletes the service and deletes `System32\Drivers\WDMHOST.SYS` (at the next reboot when it is in use), and refuses with a nonzero exit when the service or the image cannot be removed. The Explorer installer runs the two, marking in its Add/Remove Programs entry a service it made, so that only that service is removed with the kit.

### WinMM programs: WDMWAVE.DLL

`HOSTCTL wave install` copies `WDMWAVE.DLL` to `System32` and registers it as a WinMM wave driver in the `[Drivers32]` section (NT 4.0: the first free `waveN` entry; NT 3.1, whose WinMM reads only `wave`, keeps the previous value in `wdmwave.prev` and restores it on `HOSTCTL wave remove`). Every render and capture pin of a hosted `Wave` filter becomes a waveOut or waveIn device, named after the INF's interface `FriendlyName`. The driver converts the application's 8- or 16-bit mono or stereo PCM to the pin's format and rate, keeps eight 20 ms KS stream requests in flight, and supports loops, pause, restart, reset, positions and volume. The port reads the hardware position under its lock and continues writing at the hardware position after an underrun; WDMWAVE opens 16-bit stereo pins where offered and converts the client's format. Set `WDMWAVE_TRACE` to a file name to log stream events. For MIDI setup and removal, see [Hosted WinMM MIDI](hosted-winmm.md).

The host's KS objects support `IOCTL_KS_ENABLE_EVENT`/`DISABLE_EVENT` (end of stream, looped-streaming positions, clock position and interval marks, and the events in miniport automation tables through `IPortEvents`), a clock (`KSNAME_Clock`) and a default allocator (`KSNAME_Allocator`) opened relative to a pin, `KSPROPSETID_Stream` allocator and master clock handles, capture through `IOCTL_KS_READ_STREAM` on WavePci and WaveCyclic pins, and cancel routines on queued stream requests (WavePci mappings are revoked from the miniport).

NT 3.1's `DRIVER_OBJECT` has 22 dispatch entries (up to `IRP_MJ_SET_SECURITY`); earlier host builds filled 28 and overwrote the next pool block, which stopped NT 3.1 intermittently right after `HOSTCTL start` and always when the host started at boot. The host now sizes the table from the object and gives its PCI device objects their own driver object with all 28 entries. `WDMWAVE.DLL` still starts a demand-start host the first time a program asks for wave devices.

### The device tree: HOSTCTL tree

`HOSTCTL tree` prints the host's device tree, one line for each device the host knows, as the host's control device answers it to a program (`\\.\WDMHOST`, `DeviceIoControl` code `0x00222410`, no input, the text in the output): two blanks for each level below a root, the node's number (what `HOSTCTL eject`, `restart` and `rescan` take), its state (`added`, `started`, `stopped`, `surprise`, `removed`, `failed`, `no-driver`), its function driver's service or `-`, `lower:` and `upper:` with each filter's, `(removal held)` while a removal waits for open handles, the device id, its instance id in brackets, and the device object's name (a character outside `21h` to `7Eh` written as `?`). Then, where the host has them, `class:` with the device's class name and `guid:` with its class GUID, as a driver gets them from `IoGetDeviceProperty` (the values the INF that installed its driver gave, or `MEDIA` and its GUID for a multimedia PCI function whose INF settings name no class), and `caps:` with its capability word in eight hexadecimal digits, the bits of `cfgmgr32.h`'s `CM_DEVCAP_` values (`4` removable, `80` safe to remove without warning; `src/include/wkdevcap.h`). A program reading the lines takes the words of the form `<name>:<value>` after the device object's name, and passes over a name it does not know.

Draft wording for the maintainers.

The eject, restart and rescan commands need write access to WDMHOST.
Use a HOSTCTL and WDMHOST from the same build for these commands.

### Hosted PCI USB controllers

Draft wording for the maintainers.

Run `HOSTCTL controllers` to list PCI USB controllers known to WDMHOST and
its recorded `\Device\ScsiPortN` objects. With inventory version 2,
the command also shows each disk whose NT class name and SCSI address
can be joined to a live controller and storage node. Each disk line
gives `\Device\HarddiskN`, port, path, target and LUN, and both node
numbers. On a shared port, the storage provider registers each slot
with its function device so disks on the same port can appear under
different controllers. Dedicated UAS ports use the port's creation
origin. Disks without a confirmed live association are omitted.

`HOSTCTL controllers /machine` emits tab-separated ASCII records.
Version 2 adds the disk count to the H record and uses D records for
disks. With version 1 WDMHOST, HOSTCTL prints the original controller
and port records. See [design record 0056](../design/0056-host-controller-inventory.md)
for the public device control, field layout and association limits.

### USB drivers through WINUSB

With WINUSB's NT driver (`winusbnt.sys`, a separate package) installed,
the host registers as a WINUSB client. An INF match on
`USB\VID_xxxx&PID_yyyy` or `USB\Class_xx` starts the hosted driver on a
USB PDO with usbhub-style IDs. `HOSTCTL usb` lists devices and matches.

The PDO translates descriptor, configuration, alternate-setting and
endpoint-zero requests into WINUSB calls. Bulk and interrupt transfers are
asynchronous and cancellable. Version 4 of WINUSB's client interface also
supports ASAP isochronous transfers of up to 256 packets and returns each
packet's length and status. The first transfer on each selected pipe must
run at `PASSIVE_LEVEL`. Until that submission succeeds the bridge rejects
elevated-IRQL transfers with `STATUS_INVALID_DEVICE_STATE`.

Pipe abort and reset issue WINUSB's endpoint abort. Clear stall and
reset-and-clear also send endpoint `CLEAR_FEATURE`. The compatibility
answer to `GET_CURRENT_FRAME_NUMBER` is success with frame zero. The port
status reports whether the bridge sees the device. Port reset and cycle
acknowledge requests for a present device. These answers supply no hardware
frame clock, port reset or port cycle.

Unplug marks the bridge device disconnected and sends surprise removal to
the hosted stack. Final removal can wait for open handles. The bridge
enumerates whole USB devices, and controller selective suspend and
function PDOs for composite devices are outside its current support.

## WDM driver images on Windows 95 and 98 (first stage)

`WINWDM.386` contains a PE loader for x86 WDM driver images. Its test path described here is built only into the test image `build/kitload/WINWDM.386`, which `build_msvc.py` builds ("Build on Linux"); `build/WINWDM.386`, the `W1xx.386` targets and so every release image answer `WK_IOCTL_LOAD` as an unknown control (design record 0029, section 8). Win32 programs reach the drivers the second stage hosts through the gateway of `docs/using/vmm-gateway.md`. With the test image, a Win32 program sends the bytes of a `.SYS` file with `DeviceIoControl` code `WK_IOCTL_LOAD` (`src/qa/load_client.c`, `LOADTEST.EXE file.sys [run]`); the VxD maps the image into locked system pages, relocates it, links its imports against the services of the VMM backend (I/O manager subset, pool, spin locks, interlocked operations, port I/O, stall, the Microsoft C 64-bit helpers) and lists every name it lacks. With nothing missing it runs `DriverEntry`, sends create, device control and close requests to the driver's first device and calls `DriverUnload`. The host's PortCls and KS helpers are built as the library `WIN95/PORTCLS.SYS` for this backend. The loader's second stage that hosted PortCls drivers on Windows 95 and 98 need, and a WinMM client, are listed in `docs/roadmap.md`, task 3.2. The [Windows 3.x startup loader](win3x-driver-host.md) is planned for release 2.
