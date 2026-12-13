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

### Readings of the early image read

Qualification images, identical in every reading below:

- `WKW120.VXD` SHA-256 `1cbea6a53b357ff91f089bc459c746629c35d1d3087cec638537209c440de6f8`
- `WKW1209.SYS` SHA-256 `f66da8d7b706f2de37da0f1a606e20eb61ce29262d55bab08b4b5ea89a09536e`
- `WKW120.SYS` SHA-256 `d0a338ec9898c2ef886219cd976fb9464228b91f9db7c685b102aa1c3dab6a52`
- `WKW120A.SYS` SHA-256 `1996823f0fd1b8fd7f33c397fe760ddb7e1afe8423da692b928cd57998a45320`
- `WKKSK3.SYS` SHA-256 `35ee0ddd75ef5fb56fe49a2e29d144dd77cd41e52f9127fc3f31c0923bb7279e`

- Windows 98 first edition, `wwx-ndisks-ksk3-98fe-r7` (probe leg, second
  start): the first start ran at init state 0x50000000 and served the image
  by IFSMgr (open, size, read and close each with carry 0). The private
  group bound, `DriverEntry` returned 0 and the probe's own RESULT was
  PASS. After the guest restart the second start ran at init state
  0x10000000 and the stub logged `image route DOS`, then DOS functions
  3D20h, 4202h, 4200h, 3F00h and 3E00h, each with carry 0 and AX error 0.
  The detector returned 0xFFFFFFF4, the private group bound,
  `DriverEntry` returned NTSTATUS 0 and the probe's own RESULT was PASS in
  both starts. The second start passes the open that hung before the
  early reader.
- Windows 98 first edition, `wwx-ndisks-b98-98fe-r5` (capture client with
  the KS probe, second start, first edition's own `KS.Registration`
  staged: `KS.SYS` in `SYSTEM32\DRIVERS`, `KSUSER.DLL` in `SYSTEM`, its
  registry entries): the same probe lines in both starts, the detector
  status 0xFFFFFFF4 as with no `KS.SYS`. The
  client ran on the first start only (init state 0x50000000, IFSMgr route):
  it captured 8 of 8 frames, the read pending at process exit passed, and
  8 of 8 frames followed after the exit. The exit order was the outer
  cancel, finish stream 0xC0000120, cleanup of the filter and then the
  pin, close of the pin ("pin close released filter file") and close of
  the filter. The second start loaded the probe by the DOS route; no
  client ran there.
- Windows 98 Second Edition, `wwx-ndisks-b98-98se-r6`, and Millennium
  Edition, `wwx-ndisks-b98-me-r6` (one start each): the judge passed, 8 of
  8 frames, the read pending at exit passed, 8 of 8 frames after the exit
  and the same exit order.

The host judge `src/qa/ks_file_read.py` judges each guest start's probe
pass on its own and requires every start to pass. For the rebind probe
(`k3`) it requires exactly one of `--qualification` and `--release`; with
neither, or both, it prints a usage error and judges nothing. With
`--starts N` it also requires the log to hold N starts (2 for a leg that
restarts the guest), so a restart that never reaches the probe fails.
A start below 0x50000000 must have read the image by the DOS route
("image route DOS"). The stub prints that route line before it tries the
read, so with `--qualification` (qualification images) every start must hold exactly
one init-state line, and a start below 0x50000000 must show the DOS route
and no IFSMgr or `ZwCreateFile` route or served-by line, the DOS calls 3D20h, 4202h, 4200h,
one or more 3F00h and 3E00h in that order, each with carry 0 and AX error
0, and then "target image read". The QEMU trace routines
(`WkAvsTrace`, `WkAvsTraceParts`, `WkAvsTraceValue`), which exist only in
qualification images and compile away in release images, write each line
as one complete record with interrupts masked, the tag `[QTRACE] `
(`WK_AVS_QTAG`) before it, so no other writer on the debug port splits a
record or its tag; the sources print qualification-only text through them
alone: the stub's native Plug and Play and KS fixture lines, earlier
printed by its release log routine, now go through them too. Every
qualification build checks for qualification-only uses of the listed
output routines (`src/installer/qualscan.py`, run by
`build_msvc.py --avstream-qualification`): each compile that takes the
qualification defines, from the build's own record of its compiles, is
preprocessed by MSVC 6.0 with its exact command line once without those
defines and once with each of the sixteen sets of fixtures, the uses of
the release output routines (one table in the scan: the kernel's and the
VMM's debug output, the tree's wrappers that reach port 0xE9 or a release
log, the port primitives, grown by every function whose body uses one of
them, callers of callers) are found across line breaks (parenthesized
callees and member calls included) and compared as complete expressions
(file, line, receiver, routine, argument tokens); a use only a
qualification expansion holds, a failed preprocessing, an empty inventory,
a missing source or a `#line` directive written in a scanned file stops
the build. Only the port writes to 0xE9 inside the tagged trace
implementation and the primitives' own definitions are not compared, found
by their physical file and line range. The scan is a tripwire for
honest mistakes, not a proof against deliberate disguise: a release routine
called through a function-pointer variable of another name is seen only
where its name is taken, and a routine missing from the table is not seen.
The guarantees that hold regardless are the release images' hashes (the
release build is the same with this work) and the judge refusing any
tagged line in a release reading.
`--qualification` requires the tag on each start's init-state
line, so a reading of an image without it fails. With `--release`
(release images) a start that holds any tagged line fails, whatever the
line says, so a qualification image cannot pass as the release one even
with its init-state lines removed. Any argument beginning with a dash
among the log paths is a usage error. The
selftest alters a passing log several ways (a DOS call with carry set, a
competing `ZwCreateFile` or IFSMgr route or served-by line on the early
start, the early start's phase and route lines removed) and each fails
with `--qualification`; a qualification log with only its init-state
lines removed fails `--release`; and a command line with neither mode
or both gets the usage error. Both modes also require
`--images MANIFEST`: a file of `KIND release` or `KIND qualification`
and a `SHA-256 *NAME` line for each image it lists, `WKW120.VXD`,
`WKW120.SYS` and `WKW1209.SYS` always among them (they differ between the
two kinds; the probe is the same in both). The manifest is the build's
own list of the images it made, so its `KIND` line is taken as given.
The judge compares each listed name with the staged files recorded in the `inputs.json`
beside every log, so the images the run staged, not the text of the log,
decide which kind of image was run; a manifest of the other kind, a
differing hash, a manifest without one of those three, a missing or
malformed record (no files object, a digest that is not 64 hexadecimal
digits) or a requested log that cannot be read is exit 2 with no verdict.
The two first-edition logs pass it with `--starts 2`; the Second
Edition and Me logs above hold one start each. xHCI98 reads no file at
this boot stage (its ring-0 file input and output is retired), so it has
no early DOS read to compare.

### Readings on the final images

Every 98-family leg below restarts the guest once (`-SecondStart`), and
the capture legs run the client on both starts: on the second start the
Run key starts the batch again and the client writes `CAP2.TXT`,
`EXIT2.TXT` and `AFTER2.TXT`. Each log is judged with `--starts 2`,
`--images` and `--qualification` (the release leg with `--release`); every judge below
gave RESULT PASS (0 failure(s)). Qualification images: `WKW120.VXD`
SHA-256 `54cdb264b9cc6af84e2c61c1d74118d7f8aa604e3ce7a4f6d21a895e13030de2`,
`WKW1209.SYS` `f66da8d7b706f2de37da0f1a606e20eb61ce29262d55bab08b4b5ea89a09536e`,
`WKW120.SYS` `09c1987081ec2631be7d2b2bf6f8ed81cb30fb05ade22a8372d8e00ce3af1afe`,
`WKKSK3.SYS` `35ee0ddd75ef5fb56fe49a2e29d144dd77cd41e52f9127fc3f31c0923bb7279e`.

- Windows 98 first edition, `wwx-ndisks-ksk3-98fe-r8` (probe leg): the
  first start at init state 0x50000000 by IFSMgr, the second at
  0x10000000 by the DOS route (3D20h, 4202h, 4200h, 3F00h, 3E00h, each
  carry 0 and AX error 0, then the image read); detector 0xFFFFFFF4, the
  private group bound and the probe PASS in both starts.
- Windows 98 first edition with its own `KS.Registration` staged,
  `wwx-ndisks-b98-98fe-r6` (`KS.SYS` SHA-256
  `ee3656eed9045f0aa7b6de402e0c180922265f12be2342e7379e042e976fdb3b`,
  `KSUSER.DLL` `994649a57f3ba84be0173158f6c1609ff5961ce481d1095924536558cc098abb`):
  the same two starts and DOS calls, detector 0xFFFFFFF4 in both. The
  client captured on both starts, so also after the DOS-route restart:
  8 of 8 frames, the read pending at process exit passed and 8 of 8
  frames after the exit, each time; the pin connected by the pointer
  tail through the mapper (`pointer form=1`, `user mapper=1`).
- Windows 98 Second Edition, `wwx-ndisks-b98-98se-r7`, and Millennium
  Edition, `wwx-ndisks-b98-me-r7`: the first start at 0x50000000 by
  IFSMgr, the second at 0x10000000 by the DOS route with the same five
  calls, each carry 0 and AX error 0; detector 0xFFFFFFF7 in both
  starts. The client passed on both starts (8 of 8 frames, the read
  pending at exit, 8 of 8 after). Second Edition connected by the
  pointer tail, Me by the inline one (`pointer form=0`). Each exit
  logged "pin close released filter file".
- Release images on Second Edition, `wwx-ndisks-b98rel-98se`
  (`WKW120.VXD` SHA-256
  `2150af8b0f697b70bd04fdc86e2ac1b721881cd74c86b49bfb198d7ea4279ca6`,
  `WKW1209.SYS` `43a894f2b1fdccf47bc7814cea65cefe124d4ae5522994c86985c3f70d9b148d`,
  `WKW120.SYS` `771282ee609d5c9900cb47f6e137e107edcb7948b318fa6df27f10710fc11f0d`,
  the same `WKKSK3.SYS`): the private group bound and the probe passed
  in both starts and the client passed on both starts. The release
  images trace no boot phase, so which route served the second start is
  not read there.
- The pin's hold on its filter in the shared library, on the other
  hosts (images from the same commit: `WINWDM.386` SHA-256
  `f0ba5ca46aa4c7d057c226053d938ff0a52bf18e21ed01a92d35f3077fd6c75f`,
  Windows 95 `KS.SYS`
  `4f56bedbbd6efe837be8f9ef11a5c500519a3fb6f875bcb4138c7e0af0d2044e`,
  `WDMHOST.SYS` `1985c7d8b9f218be186024661d6a2d4e643e5c16a40e210746cbd047c33dd8db`,
  `AVSTEST.EXE` `365379ae9f5150fc6df6802b1a6132ebc4ad08544628dd1b3108d4bfed1589de`):
  Windows 95 OSR2 through the gateway, `wwx-ndisks-gks95-osr2-r2`, passed
  its 16 checks (pin created by the relative open, run, 8 of 8 frames,
  pin and filter closed with error 0); NT 4.0 under `WDMHOST.SYS`,
  `wwx-ndisks-ks-nt40-r5` (`WKKSK1.SYS` SHA-256
  `cd2599eeeabf33dde42d3bf562d47d267bc11fd95c6a0641bc516e758facdfda`),
  passed RESULT PASS (0 failure(s)) with 4 of 4 frames. Windows 95 and
  hosted NT 4.0 exercised ordinary pin-before-filter close. The 98-family
  process-exit traces showed filter cleanup before pin cleanup and filter
  close after pin close.
