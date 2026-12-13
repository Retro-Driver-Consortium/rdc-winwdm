# Windows 95 hosted WinMM readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0049 covers the Win16 driver, PM API and registration. The
shared converter is in src/mmdrv/wavepcm.c and wavepcm.h. It is linked by
both WinMM drivers. The NT driver keeps its own KS position calculation.

## Windows 95 DDK source readings

The Windows 95 DDK 4.00 disc archive is identified in
[Legal and provenance](../legal-provenance.md), under NDIS. These are
SHA-256 hashes of files from that archive.

| DDK member | SHA-256 |
|---|---|
| MMEDIA/INC/MMSYSTEM.H | a04b3704c735aad7c454cb85450317ee3b18e4be764c2ed8de693b7ec8371026 |
| MMEDIA/SAMPLES/MSMPU401/DRV/MIDIIN.C | a7e14beb8f8442b3846e73396fc4b3f6bbcaccc070d3a8b709df5e847e9d9efd |
| MMEDIA/SAMPLES/MSMPU401/DRV/MIDIFIX.C | 86869985de62753fbf6ff25a69fa8dc028c51e0ca46bcedb0ad186e5a9bd7275 |
| INC16/SETUPX.H | a30843bd787c5fa657a0e3c00d12f7db84a341807479600feb6af16f27364117 |
| DOCS/PROGUIDE/DEVINST.DOC | 4f98c8274e649e0accc80e67697065e3fd6da2f69fcd8a9d2aee9521003a3ac6 |
| INC16/MMDDK.H | a0b3f93b48ec3da44de6c1a1d639f7a9f3e4e40ad7aa6940e9520f5d6d70ef66 |
| INC32/VMM.H | 64a129ac1d08cd22a4ecd258404016a8891f8edb56827294dcbf347f5e597639 |
| INC32/VMM.INC | ea693fa43c663dc4b3b8d02e162e15e6484402991bc6dbcdec49573fb586c3f1 |
| MMEDIA/SAMPLES/INF/MIDI.INF | 4f1177800ab047ca331d0dcf1ea7cbcc1322de466b5060dcc6ba774b657726b7 |
| MMEDIA/SAMPLES/INF/WAVE.INF | 3cc9fae34d8c02e0df00237653e40ea6beb8d1309e83fb083121b17a88861a8f |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/WAVE.C | 73f2ad20c066a84f7f0fc54b432f0b5805fa445adf2e7ef5fd97209fa95a4a4b |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/MSSNDSYS.DEF | 9efe1ab3d41af90656f56309c115b50cea818ad5f4adc3aab83e01f79e44cf7b |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/INIT.C | de313073c6a841ee1f1afd395e1396a591ab9b5ff633ebc0ece555cf8f4dabcf |

MMDDK.H and MSSNDSYS WAVE.C agree on the notification numbers, the
dwParam2 devnode in initialization and enable/disable/exit, dwParam1 in
GETNUMDEVS, MDEVICECAPSEX and dwParam2 in GETDEVCAPS, and the open
descriptor DevNode. The MSSNDSYS wave and MSMPU401 MIDI dispatchers take
the prepared header from dwParam1 and read its length there for
WODM_WRITE, WIDM_ADDBUFFER, MODM_LONGDATA and MIDM_ADDBUFFER.
MMEDIA/INC/MMSYSTEM.H assigns WAVE_FORMAT_1S08 to 0002h and
WAVE_FORMAT_1M16 to 0004h, with the same ordering for 22.05 and 44.1 kHz.
MSSNDSYS.DEF specifies one preloaded data segment and a WEP.
Ordinary desktop Setup stages WDMWAV16.DRV; the INF was retired from
staging and packaging. The /Winmm95Test
path stages the copy, retires the legacy MEDIA root binding, removes the
owned SYSTEM.INI aliases and writes Owned=1 and Enabled=1 (see Guest
readings below).
No INF software section is staged. SETUPX.H gives
the Win16 device list and DIF_REMOVE declarations. DEVINST.DOC describes
DIF_REMOVE and its default handler, which calls DiRemoveDevice. The OSR2
image's SETUPX.DLL exports DIGETCLASSDEVS, DIDESTROYDEVICEINFOLIST and
DICALLCLASSINSTALLER. The driver looks them up for the removal helper only.

The VMM service table gives 0003h (Get_Sys_VM_Handle), 0067h
(_PageCheckLinRange), 006eh (_SelectorMapFlat) and 007bh
(_GetDescriptor). PageCheckLinRange checks the whole page count, and
the existing caller page lock checks present/user/write mapping bits
on the locked pages. See the [DDK Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
sections 19.3 and 19.8, for the selector and page-call conventions.

## Native Plug and Play binding

The installed MMDEVLDR.VXD and MMSYSTEM.DLL are byte-identical in the
Windows 95 RTM, OSR2 and OSR2.5 bases. CONFIGMG.VXD is from the setup
cabinet sets. The OSR2 and OSR2.5 CONFIGMG copies match.

| Member | SHA-256 |
|---|---|
| MMDEVLDR.VXD | 99faaed3305c70d3d346b04873555b57be6c1d91d52725433e27b4928835050b |
| MMSYSTEM.DLL | a6b130660ebde19d8df555ef67c28ab08c5c49f30fd3e9397adb166a8cb2ac3f |
| CONFIGMG.VXD (RTM) | 05b092cd693b79c1f52e9b29370fdf4471504f23ed7895fcbe5a20bea9122ef4 |
| CONFIGMG.VXD (OSR2 and OSR2.5) | 7a52ddb1f73e2b0b711413543371dc46e848ac5f73870c0c1c23b1c339414851 |
| DOCS/DESGUIDE/MMEDIA.DOC | ded9457f06c36ef701e69cfc5ad2953a23b7da0af34d7803c896f7d6f3aa6e4e |
| INC32/MMDEVLDR.H | f4e1e0469e233a59cec461a71a76ceb8f49cf05b5737344027535c0c9718ed8a |
| INC32/MMDEVLDR.INC | 09349b92b4339d752e812ff72473edae93b59bd9710ce8fc46595c4cecb3764f |
| INC32/CONFIGMG.H | 842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4 |
| MMEDIA/SAMPLES/MSSNDSYS/VXD/STARTUP.ASM | 78398b58bccb697bc863c4bfac89bdcc5c24c8106fb5c5ab0b861bcaa8e9b80b |
| MMEDIA/SAMPLES/MSMPU401/VXD/STARTUP.ASM | 5e4805d49d7fb3e6c1612c2fb4d44905c8cd1888a90883cd268a69c8a05667d3 |
| MMEDIA/SAMPLES/AURAVIS/VXD/STARTUP.ASM | 08aabcda71cec670c6148ef47cd6f2b3317c5cd9235c6fc3b64f6655d84c8b43 |
| MMEDIA/SAMPLES/AURAVIS/AURAVIS.INF | 669170d1a41e869e7701b8918cf3e1da4ab80f93174389349597e1e587e1b28e |

DEVINST.DOC's multifunction example places DevLoader and the ring-0
Driver in the MEDIA software key. WAVE.INF, MIDI.INF and AURAVIS.INF
put a Driver value under Drivers\<subclass>\<driver file>. MMEDIA.DOC
describes the configuration callback, the ring-3 notification order
and independent instance counts. MMDEVLDR.H and the sample VxDs give
service 044a:0000 with the devnode in EAX, callback in EBX and reference
data in ECX.

MMDEVLDR file offset 1a54h queries Driver in the software key. At
1a73h it calls CONFIGMG Load_DLVxDs in the driver role, returning
CR_DLVXD_NOT_FOUND at 1acah for an absent Driver value. RTM CONFIGMG's
asterisk-name case at f33ch and VMM Get_DDB call at 14b8eh resolve a
resident VxD by DDB name. CONFIGMG dispatches PNP_NEW_DEVNODE at
f2a1h and its unload walk at f4d4h requires a dynamic VXDLDR record
before unloading the VxD. OSR2 and OSR2.5 use the same static lookup
at b3d6h and 12dbah, control dispatch at b330h, and dynamic unload
gate at b595h. MMDEVLDR's service table maps registration
to 141ch. At 1c10h and 1c12h it stores the callback and reference.
After a successful CONFIG_START callback, the path at 2518h-253ch
migrates the Drivers subtree and starts the ring-3 notification
without requiring resource descriptors. At 147fh SHELL_CallDll
calls MMSYSTEM's RING3_DEVLOADER. At 24bbh MMDEVLDR sends the stop
notification before forwarding CONFIG_STOP or normal CONFIG_REMOVE.

MMSYSTEM export 2001 at NE 03:1afe (file 341eh) dispatches to
the registry load at 03:32a8 and the per-devnode stop at 03:199c.
The class call at 03:0443-046b passes the devnode in dwParam2 for
DRVM_INIT (64h) and DRVM_ENABLE (67h). The retirement path at
03:080c-082d sends DRVM_DISABLE (66h) and DRVM_EXIT (65h). At
03:0865 it can disable immediately and defer final exit while handles
remain. At 03:0de3 the counting path matches driver records by
devnode and at 03:0e46-0e59 calls GETNUMDEVS with the devnode in
dwParam1 and saves the returned count. The public count routine at
03:095a-0990 adds these saved counts across live records of the
requested class. Therefore a frozen per-devnode list fits the native
counting contract while the instance remains enabled. The first count
for a newly enabled instance must already have its live pins.
MMDDK.H and the samples specify dwParam2 for the GETDEVCAPS devnode,
with MDEVICECAPSEX in dwParam1. MSSNDSYS uses its cbSize as the limit
at pCaps. The DRV_QUERYDEVNODE case at 03:04a5-04ad and 03:0593-05a2
copies the saved devnode to the supplied pointer.

An OSR2 emulator trace of the legacy test setup had DRV_LOAD,
DRVM_INIT, zero wave counts, DRVM_EXIT and DRV_FREE before xHCI
start and before the hosted audio interfaces enabled. Subsequent
Win32 wave enumeration stayed at zero. RTM showed the same symptom.
The legacy alias offers no arrival notification after that unload.

### Native child refresh and callback lifetime

The CONFIGMG service tables give the following LE file offsets.

| Service | Slot | RTM | OSR2 and OSR2.5 |
|---|---|---|---|
| Create_DevNode | 000bh | 12195h | 0f498h |
| Query_Remove_SubTree | 000ch | 12547h | 0f847h |
| Remove_SubTree | 000dh | 125cch | 0f8b3h |
| Setup_DevNode | 0034h | 13113h | 10829h |
| Call_At_Appy_Time | 004eh | 01b85h | 02234h |

INC32/CONFIGMG.INC lists the VxD services. DOCS/PROGUIDE/PNP.DOC,
under Create_DevNode, says the call links the new devnode into the
specified parent's child list and describes filling in the devnode
before the usual enumerator returns. The Setup_DevNode entry describes
CM_SETUP_DEVNODE_READY as reenabling and configuring the node. RTM
Create_DevNode calls the pending-work kick at 1251bh, with an appy
schedule path at 10aa1h-10ab6h. RTM Setup_DevNode checks the System
VM at 13115h-13127h and dispatches the READY operation at
1316ah-13175h and 131ach-131aeh. The OSR2 READY branch is at
10872h-10885h and 108b6h-108b8h. These readings establish the
service paths. They leave the ordering of an actual MEDIA child
creation, binding and start to the guest test.

PNP.DOC's "Processing System Broadcasts from a VxD" restricts runtime
shell broadcasts to appy time. Its Call_At_Appy_Time entry documents
the callback. The RTM Query_Remove_SubTree and Remove_SubTree flag
tests at 12561h and 125e6h accept bit zero. OSR2 tests it at 0f847h
and 0f8b3h. INC32/CONFIGMG.H names the two no-UI flags. In the tree,
WkPnpEnumHandler stores the CONFIGMG child handle returned by
Create_DevNode in WK_NODE.Devnode. The scheduler global event in
src/kernel/vxd_plat.c wakes work. The native submission and
WkPnpAppyRemove in src/kernel/vxd_pnp.c defer tree work through
CONFIGMG instead of doing it in a worker pass. Record 0004 describes
the shared appy slot and record 0029 records the gateway removal
readings.

CONFIGMG calls VMM directed system control and masks EAX with carry
at RTM 14bb7h-14bbfh and OSR2 12d9fh-12da7h. Carry set preserves
the explicit CONFIGRET, including CR_SUCCESS (zero). Carry clear
produces zero. INC32/VMM.INC's C control-dispatch macro sets carry
for PNP_NEW_DEVNODE. AURAVIS STARTUP.ASM's AVVXP500_PnP_New_DevNode
does so after calling MMDEVLDR registration and returning CR_SUCCESS.
MMDEVLDR registration returns zero at 1c1dh, invalid devnode at
1bcfh, and out of memory at 1bedh or 1c00h. Its callback at 1b60h-1b71h
pushes the five arguments and reads CONFIGRET from EAX. CONFIGMG.H
defines the callback messages and TEST stop/remove subfunctions.
AURAVIS ACNFGMGR.C uses FILTER, START, TEST, STOP and REMOVE and
defaults unhandled calls.

MMDEVLDR opens the software key's Drivers subtree at 1f6ch-1f95h.
It reads MIGRATED and DevNode at 1fb3h and 1fe7h, writes DevNode at
2011h-2019h and sets MIGRATED at 23efh-23f7h. The separate
Control\MediaResources path string is at 2aa0h. MMDEVLDR's normal
CONFIG_REMOVE issues action 0 at 24bbh via 1b14h-1b23h, calls the
provider at 24cah, then frees its per-node callback and loader record
at 24d9h-24feh. A new node's successful CONFIG_START follows
25efh-2605h to action 1 at 1aebh-1af1h.

In MMSYSTEM, action 0 at 03:1b23 calls 03:199c, which matches
records by old devnode at 03:19b5. Action 1 at 03:1b2c calls
03:32a8, which loads the new devnode's registration and calls
03:17fc at 03:3525 for a driver entry. At 03:18de it takes the
class init/enable path (existing entries can instead receive enable
at 03:0d0b-0d19). At 03:1912 it calls 03:0dac, which matches
the new devnode at 03:0de3 and issues and caches GETNUMDEVS at
03:0e46-0e59. The public count loop at 03:095a-0990 only
reads those saved counts. The native action 0/action 1 sequence
provides the recount mechanism for a replacement presentation.
A live late-direction or late-MIDI refresh still needs a guest reading.

Additional DDK members read:

| Member | SHA-256 |
|---|---|
| DOCS/PROGUIDE/PNP.DOC | 5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157 |
| INC32/CONFIGMG.INC | 29b832e30e186d4f5c51151c078ba0b84836bc40b06449ea27e3b0b07b2ab07c |
| INC32/VMM.INC | ea693fa43c663dc4b3b8d02e162e15e6484402991bc6dbcdec49573fb586c3f1 |
| MMEDIA/SAMPLES/AURAVIS/VXD/ACNFGMGR.C | 926320e7ed1483212b688fa9deb53759f569d399cbd2ea14410af617884ecc24 |

## Installer selection on Windows 95 RTM and OSR2

These are LE file offsets in the RTM and OSR2 CONFIGMG.VXD images
identified above. CONFIGMG.H defines NORMAL=0, NO_WAIT_INSTALL=1 and
READY=0. The Windows 95 DDK PNP.DOC Create_DevNode entry describes the
usual CONFIG_ENUMERATE sequence with flags zero and loader selection
after the enumerator returns. DEVINST.DOC, "Modem INF File Extensions",
shows an installed MEDIA instance with DeviceDesc, Class, HardwareID,
Driver and four zero ConfigFlags bytes under Enum. Its DiBuildCompatDrvList
entry describes using HardwareID and CompatibleIDs to find candidates.
REGSTR.H defines ConfigFlags as a binary ULONG, REINSTALL=20h and
FAILEDINSTALL=40h. REGSTR.H SHA-256 is
`f24d025af3b8108c019dca7c0fbf023470ad04eafa45a527e1d675a86d52dd1d`.

| Operation | RTM | OSR2 |
|---|---|---|
| Create links a new node and opens or creates its Enum key | 123b9h, 123dch | 0f6d4h, 0f6f7h |
| Read hardware ConfigFlags, requesting registry type 3 and four bytes | 123f7h via 11738h | 0f704h via 0e96eh |
| With NO_WAIT_INSTALL, missing flags or REINSTALL sets internal 01000000h and counts pending installer work | 123fch-1241eh | 0f709h-0f727h |
| Test removal and current-profile do-not-create flags, then kick pending work before storing the returned handle | 124c2h-12531h | 0f7c5h-0f835h |
| READY dispatch and worker gate on a problem and the pending-install bit | 1316ah-131aeh, 0bceeh-0bcfbh | 10872h-108b8h, 07c2dh-07c48h |
| Loader path reads hardware ConfigFlags again. Failure sets problem 1 (CM_PROB_NOT_CONFIGURED) before checking the Driver link | 0f581h-0f591h | 0b619h-0b629h |
| Query hardware Driver, resolve the class software path from Driver, then query DevLoader there | 0f5bbh-0f5f8h via 11141h-11178h | 0b655h-0b690h via 0e258h-0e27ah |
| Dispatch the named DevLoader | 0f647h-0f654h | 0b6e3h-0b6f2h |
| Report a pending install or an unreported problem to the ring-3 notification path | 10002h-100b3h | 0cd26h-0ce1bh |

Create's runtime kick schedules appy work at RTM 10ab6h and OSR2
0d7bch. READY dispatches a recovery callback that does work only for
a node with DN_HAS_PROBLEM and without the pending-install bit. A
clean node uses the configuration pass queued by Create. READY can
return success without starting a node. OSR2 also clears cached
registry handles at 10873h via 0e380h. The installs from the
loader path and the NO_WAIT_INSTALL path converge on problem
notification. The latter synthesizes problem 1 for the notification.
FAILEDINSTALL is a defined installer flag. The Create and loader
tests above contain no separate FAILEDINSTALL gate. Class and
ClassGUID describe the instance, and DeviceDesc and HardwareID
describe it to Setup. Those values are outside these CONFIGMG
installer gates. DeviceDesc and HardwareID have other references
in RTM at 0e774h and 0bee1h and in OSR2 at 0a5f2h and 07e0dh.

The earlier publisher wrote Class, ClassGUID and Driver after Create returned and
never supplied ConfigFlags. The missing flags account for problem 1
even with the Driver link present by the time of READY. The revised
publisher stages the owned MEDIA software key and a complete Enum
instance before calling Create with NORMAL. It commits the handle
binding before requesting READY. The host model reads the Enum
entry at Create and fails on the earlier order.

A single OSR2 QEMU reading (usb-audio behind xHCI, WINWDM.386 build
593668e4, Enabled=1 and Owned=1, no SYSTEM.INI alias) started the
hosted audio function and logged one MEDIA publish for
`WDMKIT\WINMM\00000001` with `MEDIA\0000`. The debug console
recorded no NEW_DEVNODE or START child. The final screen showed the
Update Device Driver Wizard for Unknown Device, and the serial probe
reported zero wave output and input devices. The evidence for that
reading (Windows 95 OSR2 guest, WINWDM.386 `593668e4`; result: no
NEW_DEVNODE, zero waveOut devices) is its `run-debugcon.log`,
`run-final.png` and `run-serial.log`. The same result was reported for
RTM.

The staged sequence was read on Windows 95 OSR2 and RTM in QEMU
with WINWDM.386 a556733d and the same registry settings. Both guests
completed the Run-key batch without the wizard, reported zero wave
devices and logged no MEDIA activity. OSR2 logged the function,
composite and root hub driver registrations at the end. RTM logged
the root hub and composite registrations earlier, then ended with
the function registration. Those log endings do not establish
whether a PnP thread was waiting.

The publisher required the MMDEVLDR service before it created the
child. CONFIGMG reads DevLoader from the staged software key and loads
MMDEVLDR for that child. Get_DDB tests for a resident VxD, so the
preflight returned a failure and left publication due when MMDEVLDR
had yet to load. This path returns to the PnP worker and arms a retry.
The MMDEVLDR DDB starts at file offset 1018h. Its name is mmdevldr at
1024h and its service count is six at 104ch. The service check now uses
that name in the directed callback, after CONFIGMG has loaded DevLoader.

The host lifecycle fixture starts with MMDEVLDR absent and makes the
CONFIGMG model load it from the staged binding before the driver-role
callback. With the old preflight the fixture never creates a MEDIA
child. With the check in the callback it creates the child and
registers the driver. The new debug lines distinguish reconcile,
queueing, appy submission and delivery, recovery, and staging. The
guest reading of the corrected publication path is recorded under Guest
readings below.

## Host checks

The build used build_msvc.py vmm with MSVC 6.0, the Windows 2000 and NT 4.0
DDKs, NASM and JWlink, and build_msvc.py w32 with Open Watcom 2 and NASM.
The NE exports matched the definition file and the runtime map took code
only from this project. The Win16, VMM and package import allowlists
passed. The plain and NDIS desktop installers compiled and their
packed files matched the build. All desktop variants compiled with the
installer's fixture inputs. The optional WPA library was absent from
the build used for the Win16 reading.

src/qa/winmm95_test.c covers the portable PM size, extent and segment
checks, 16.16 PCM step equivalence, conversion across buffers, position
carry and wrap, KS MIDI event extents and running-status timestamps.
The Win16 dispatch fixture runs the real message entry points with a
fake PM transport. It checks both caps layouts and all four sets of IDs,
individual wave mask bits, format query and fallback replies, frozen IDs
and stale slots, prepared headers with zero dwParam2, conversion and
position across wave packets, busy close, reset during a pump PM wait,
and exactly-once header retirement. It also checks timestamps across
polls and MIM_LONGERROR for partial SysEx on STOP and RESET, with
MIM_LONGDATA for unused buffers returned by RESET.

The literal Windows 95 notification test sends enable 67h, disable
66h, and enable 67h again. Before the correction the first count
after 67h was zero because the driver handled it as disable. The
corrected dispatch returns the device count, withdraws it on disable,
and queries a fresh snapshot on re-enable.

src/qa/winmm95_ks_test.c runs the VxD audio client with a fake KS peer.
The fixture reads exact and fallback intersection, unsupported formats,
malformed replies and ranges, PM admission while a worker is active,
and caller page-lock probes with descriptor revalidation. It checks
ordered packet retirement, final-only numbering for split MIDI packets,
cancellation of pending IRPs and exactly-once freeing after completion.

The VMM entry source check verifies that the VM and V86 checks precede
selector access and that PnP retires audio after its child loop and
before REMOVE_DEVICE. The PnP lifecycle fixture checks real alias
deduplication and that a retiring node is already hidden from audio
enumeration when the audio hook runs. The source under test came from
the conflict-free three-way merge of dev 2294644 and the WinMM branch
at 533b9b9. It retains the replug child-loop shutdown guard and
NativeRemoveOwed handling, with both audio-retirement calls after the
child loop. The Windows fiber harness, with isolated cases rerun in
fresh processes, passed 995 checks.

The installer fixture checks that the driver is staged and the INF is
not, and exercises both
removal paths with fake Setup, registry, profile and file operations. It
covers occupied aliases, partial install rollback, a preexisting unowned
MEDIA devnode, removal veto and class cleanup retry, preservation of a
native MEDIA entry and locked-file deletion across restart.
check_release.py exercises staging and missing-file rejection for the
driver, and rejects a stale WDMWAV16.INF in staging or packaging. The import check reads the NE ordinals and the VMM
service calls. The runtime map is checked for Open Watcom library
dependencies. The VMM entry and release/media fixture self-tests passed.
The native Windows host harness had 51 passing tests, including the new
WinMM test. The base tree had 50 passes. Both runs had the same 35 build
failures, three tests requiring the absent 32-bit host C runtime, and one
timeout. This was a native harness run of the host C rules. Rebuilding
after the Win16 fixes reproduced those four counts. The fake installer
fixture, VMM entry check, 29 image import allowlists, runtime maps,
release/media, text and list checks passed. An additional package import
check passed for 21 images after building the WPA-enabled NT3 Setup and
Uninstall with prebuilt supplicant payloads in a separate output folder.
The VMM page services and SETUPX removal still await a guest reading.

## Guest readings

Emulator readings (QEMU): Windows 95 RTM (base disk SHA-256
bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712) and
OSR2 (61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50),
QEMU usb-audio behind rdcuxhci.sys, rdcuuac1.sys hosted through
PORTCLS.SYS, the native registration only (`Enabled` and `Owned` set,
no SYSTEM.INI alias), a Win32 WAVETEST client started from the Run key.
Images: WINWDM.386
1ac5020a0ded3d85311dd3a4a8a0ee9b844f5760b062fa99ffffcc589ab7b74b,
WDMWAV16.DRV
c891bf461c2afb55a24564b4ddcad5e87add8e2c21685262c86a1bfcc4254a7b,
PORTCLS.SYS
064a3ddfd5973fab4c8f079af3f3c0a3f31e0309cd1401007d5541563570c748.

On both systems the audio function started after MMSYSTEM had
initialised. WINWDM.386 then published the MEDIA child: create and
setup returned 0 with status 220h and problem 0, MMDEVLDR loaded
`*WDMKIT` in the driver role (NEW_DEVNODE role 2 result 0) and the
child started. WinMM listed one waveOut device (formats 0FFFh, two
channels). waveOutOpen, four buffers, position and close passed at
48000 Hz 16-bit stereo, 44100 Hz 16-bit stereo, 22050 Hz 8-bit mono and
11025 Hz 16-bit mono with no failure, and QEMU recorded non-silent
48000 Hz stereo audio of about 4.1 seconds. No New Hardware or Update
Device Driver dialog appeared.

Before the native binding, the same guests showed the defect this
binding answers: with WDMWAV16.DRV under a SYSTEM.INI alias, MMSYSTEM
loaded the module at Windows start, received a count of zero for both
directions, sent DRVM_EXIT, DRV_CLOSE, DRV_DISABLE and DRV_FREE, and
never loaded it again after the audio function started, so WinMM listed
no device.

Readings on the current images, same rig and checks (all checks of each
leg passed, no New Hardware dialog). The package is the leg's whole file
set; the driver hashes are those of the images read.

| Guest | Package | Driver images (SHA-256) | Result |
|---|---|---|---|
| Windows 95 OSR2, MEDIA publish and START, waveOut 1, play | WINWDM.386, PORTCLS.SYS, WDMWAV16.DRV, WAVETEST.EXE, rdcuuac1.sys, rdcuxhci.sys | WINWDM.386 e3d571c8304fc8e924caebe481d33a67be93d20a0c441439c921a2dff067c041; PORTCLS.SYS 1607e8ce63349a2c5fbec56570451082c0f17896238508edea8366943e71ab8c | PASS: NEW_DEVNODE role 2 result 0, START, one waveOut device, play 0 failures, recording 48000 Hz 2 ch 4.09 s peak 7499 |
| Windows 95 RTM, same checks | same set | same two images | PASS: same lines, recording 48000 Hz 2 ch 4.11 s peak 7499 |
| NT 3.51, hosted IRP and associated-IRP probe (WWFXMM irp and assoc cases, map, cycle, slist, exhaust) | HOSTCTL.EXE 98df661811b7c5ec1e032f295a82b9f64bbe95da9e7aedb71ed2757aea2fcf0b, WDMHOST.SYS, WWFXMM.SYS | WDMHOST.SYS ed9a5c2401ad7b45365bc9d86ad757a8816f315c5f6d477ecc64a819b0c7704c; WWFXMM.SYS 7fe37c05fdf545fc145b2434c47d21c740448af34efb5dcdd9dd6f66dbd8f192 | PASS: two associated children (one skipped back to the top and completed natively, one stopped and completed again from the top), master completed once, zones serve 8 of 8 packets afterwards, no failed check |

## Guest legs owed

| Guest | State |
|---|---|
| Windows 95 RTM, Win16 and Win32 clients | Late-arrival (audio function started after MMSYSTEM initialised) wave playback read at boot (Win32 client); rest of the native MEDIA lifecycle owed |
| Windows 95 OSR2, Win16 and Win32 clients | Late-arrival (audio function started after MMSYSTEM initialised) wave playback read at boot (Win32 client); rest of the native MEDIA lifecycle owed |
| Windows 95 OSR2.5, Win16 and Win32 clients | Native MEDIA lifecycle reading owed |

Read the MEDIA binding with the legacy registration retired. Check a boot
without hosted audio, boot-attached audio, and an eligible direction or MIDI
class appearing after an initial presentation. Verify that replacement sends
disable and obtains new counts, that an old open handle can close after
unplug, and that only the owned software key is removed after CONFIGMG
completes removal. Record capabilities
and pin numbering across removal/replug, wave playback and capture,
MIDI short messages and long SysEx in both directions, MIDI burst
timestamps, reset with work in flight, callback latency and context
with only Win32 clients, and removal across restart. Check explicit,
ordinary-exit and forced-exit cleanup with another client streaming.
Task 5.1-R and the Windows 95 legs of rdc-usb-function-drivers task
7.12-R supply the live-filter prerequisites. No guest result is claimed
beyond the readings above.
