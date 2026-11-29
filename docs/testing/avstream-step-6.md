# AVStream step 6: Native supplement and kit

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Media and provider selection

The XP SP3 `usbvideo.sys` and the seven native `ks.sys` images were read in
place, using the PE readers and media described in the
[AVStream inventory](avstream-inventory.md). The XP image matched all 90
recorded imports. The named KS exports matched the tracked coverage rows.

| Native system | Camera KS names absent | Binding |
|---|---:|---|
| Windows 98 first edition | 33 | Private group through the staged devnode probe |
| Windows 98 Second Edition | 17 | Private group through the staged devnode probe |
| Windows Millennium Edition | 0 | Native KS with the WDM supplement |
| Windows 2000 RTM, SP1, SP3 and SP4 | 5 each | Private group through an adopted service |

On 2000 the missing names are `KsGetFirstChild`, `KsGetNextSibling`,
`KsGetObjectFromFileObject`, `KsGetParent` and `KsPinGetAvailableByteCount`.
The native address table is generated from the intersection of the four
inventory columns. The installed image loader binds the table's addresses.
The stub tries the native provider first and follows the supplement's
existing WDM opt-in for other imports. A missing KS name triggers a fresh
bind of the original image with the private provider. The new bind needs
an address for each KS import and must include `KsInitializeDriver`. Safe
Mode leaves the private fallback disabled. The adopted driver keeps the
system's driver object and stack. The target's unload runs before its
mapping is freed.

The 98-family probe uses VXDLDR to load each small import detector. The
entry point returns the address that VXDLDR bound, and the detector handle
stays with the adopted service. Only a confirmed absent name permits the
private retry. The VxD's bridge is a single export in its own module, with
absent-only publication and rollback independent of the WDM tables. The
native KS module receives no new table. The missing camera functions need
class-owned event, worker, object or queue state, including access through
IRPs, so an absent-only subset would split that state across providers.

The 98 FE and SE USB media export the three camera USBD imports with
stdcall decorations (`@8`, `@28` and `@16` respectively for
`USBD_CreateConfigurationRequestEx`, `USBD_ParseConfigurationDescriptorEx`
and `USBD_ParseDescriptors`). The probe tries those forms after an absent
undecorated name. The Me media exports the undecorated forms as well.
The alias spellings are in the [2000 USBD table](../../src/w120/wkw120stubsys.c).
The expanded `usbd.sys` files read from the Windows 98 family media had
these SHA-256 values, in FE, SE and Me order.

- `25e843c95221cf5a6a464f2373e7f99f7164a1a451e2e1ee670ff81e1a4a9c59`
- `0118db141d3fd7a51c72ab71d575939794fe5985caf76d7570a352c00af6f56a`
- `9b3bffae3c2109b8629622a3e2080a728921cc311d2d74d443b5ee4140dbbea7`

## Build and host tests

The MSVC 6.0 build used the Windows 2000 and NT 4.0 DDKs. The VxD used NASM
and JWlink, and HOSTCTL and the setup programs used Open Watcom 2.

- `make check` ran the AVStream object and stream tests with injected native
  probe, map and semaphore faults. The fixture checked the status, MDL
  unlock and free, and single outer IRP completion. It also checked that
  a refused semaphore signal leaves the registration valid for a later
  signal and cleanup.
- The 2000 AVStream stub fixture passed 106 checks, including native and
  private group selection, incomplete groups and ordinals, Safe Mode, WDM
  opt-in, and mapping ownership and unload across services. The WDM stub's
  83 checks also passed.
- The 98-family AVStream stub fixture passed 110 checks with a simulated
  VXDLDR bridge. It exercised native group binding, a complete private retry
  after confirmed absence, and refusal without retry on indeterminate
  detection. It checked that failed entry releases acquired detector leases
  and that each service keeps its own mapping and leases through its target's
  unload callback.
- The VxD core passed 69 checks. Its adapter passed 64, including private
  bridge collision, unknown detection, registration rollback, detector leases
  and decorated USBD fallback. HOSTCTL exercised selection, reporting and
  release of the KS/USBD stub and the uninstaller's in-use scan.
- `make imports` passed for 46 images and `make imports-package` for 24,
  including the 2000 stub across all four catalogs and the 98-family probe
  across its three catalogs. `make nsis-check` checked the files packed by
  setup against the build. The optional 2000 component installs
  `WKW120A.SYS` in the existing transaction. The 98-family component stages
  `WKW1209.SYS` and the address detectors in `SYSTEM\WKW120`. Setup and the
  detector generator use project-built payloads. The system images and the
  XP camera media remain tester inputs.
- The kit fallback, text and shared-list checks passed.

## Qualification and limits

On 2000, the private provider captures user buffers with a native exception
frame around `MmProbeAndLockPages` and `MmMapLockedPagesSpecifyCache`. The
mapping uses `BugCheckOnFailure=FALSE`. The native event path catches the
exception raised by an over-limit `KeReleaseSemaphore`. These contracts use
the Windows 2000 DDK `ntddk.h` and `ntstatus.h` and the XP DDK streaming
contracts cited in design record 0050. The private 98-family path
accepts kernel buffers only outside the qualification build. With
`WK_AVS_QEMU_MAP98=1`, the qualification build uses the
`MDL_MAPPING_CAN_FAIL` mapping form in [record 0041, section 4.7](../design/0041-wdm-120-supplement-names.md#47-single-names).
The [Windows 98 Second Edition capture readings](avstream-native-rig.md#running-the-rig)
exercised this path from user mode. A guest reading that forces the
native mapping to fail is still owed. Record the NULL result and
restoration of the caller's `MDL_MAPPING_CAN_FAIL` bit.

The 98-family setup leaves all devnodes on their current loaders. For the
qualification reading, a test INF must direct the chosen test devnode's
`*NTKERN` loader to `WKW1209.SYS` and supply the original tester image's
basename as `Parameters\WkW120Image` (REG_SZ) under the path NTKERN passes
at entry. The Second Edition rig exercised the stub on its test devnode and
bound the private KS group. For routine adoption on 98 FE and SE, record
the image path NTKERN accepts, the registry lookup at entry, VXDLDR
resolution and the native AddDevice stack. Verify that the detector
handles and image mapping are released after removal and unload.
Windows 98 First Edition still owes a camera reading.

## Native guest capture readings

The [native rig record](avstream-native-rig.md) records these QEMU
readings with XP `usbvideo.sys` and a simulated UVC 1.0 camera.

- Windows 2000 RTM (`avs-9x-w2k-12`, single reading) used the adopted
  service and complete private KS group. It passed eight changing
  frames, the capture lifecycle and interface withdrawal after detach
  with the pin closed. Adopted-service unload and mapping rundown
  remain owed.
- Windows 98 Second Edition (`avs-9x-98se-14`, single reading) used the
  private KS group. It captured eight changing frames and passed
  issuing-thread cancellation, STOP with a read pending, restart and
  pending close. Detach and guest-side interface withdrawal remain open.
- Windows Me (`avs-9x-me-14`, single reading) used native KS. It captured
  eight changing frames. Issuing-thread cancellation failed, leaving
  STOP with a pending read, restart and pending close unread in that
  run. Detach and guest-side interface withdrawal remain open.

The [later-release coverage list](untested-later-release.md#winwdm-supplements-on-windows-98-me-and-2000)
records the remaining task 5.5-R readings, including removal with a
pending read and a second capture driver if available. The private
provider inherits the queue, clock and allocator limits in design
record 0050, section 7.
