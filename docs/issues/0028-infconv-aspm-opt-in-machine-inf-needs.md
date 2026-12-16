# 0028 - INF Converter: an Atheros Windows 7 Wi-Fi package stopped on the 98 SE, Me and 95 routes over a machine.inf `Needs`

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fix host-tested and in v1.4 only; v1.3 lacks it and needs the interim workaround below for this package. Guest readings of the converted adapter are owed, including the reporter's on the converted v1.4 package.

## On what

RDC INF Converter on Atheros' Wi-Fi package 9.2.0.458 for Windows Vista and Windows 7 (NDIS 6 folder with `netathr.inf` for x86, `netathrx.inf` for x64, and the images `athr.sys` and `athrx.sys`). The reporter's card is a mini-PCI AR9220, `PCI\VEN_168C&DEV_0029`. The files are the vendor's and are not tracked here.

## What was seen

Converting for Windows 98 Second Edition, Me or Windows 95 stopped with "NDIS 6 cannot resolve one service image and loader destination" and the name of the AR9220's install section, and nothing was written. The reporter read it as one of the `Ndi` entries failing to parse. It is not a parsing failure.

## Cause

The AR9220's install sections carry `Include = machine.inf` and `Needs = PciASPMOptIn`. That section is Windows' own, in `machine.inf` of Windows 7 and later (on Vista it is not verified on a Vista build, so the converter keeps the pair there and says so). The converter already knew the sibling `PciASPMOptOut`: on targets before Vista it drops the pair, because those systems' `machine.inf` lacks the section. It did not know `PciASPMOptIn`, so on 2000 and XP it kept the pair and noted "Needs not known on target" (an INF setup would then fail to find the section), and on the 98 family and 95 the route B and route A binding reader could not tell what a section outside the INF installs, took the install as uncertain and refused. The INF's syntax is valid: Windows' INF reader accepts both names (the `Include` and `Needs` directives of an install section name a section of another INF); nothing was misparsed.

## Fix

Before Windows Vista the converter drops the inbox `PciASPMOptIn` Need and removes `machine.inf` when the remaining Needs do not require it. It keeps the inbox pair on Vista with an availability warning and keeps it on Windows 7 and later. A same-INF section of that name retains its local Need. A package-supplied `machine.inf`, a section that also names `PciASPMOptOut`, and all other inputs follow v1.4 rules. See section 6.1 of [design record 0111](../design/0111-inf-converter.md) and [issue 0029](0029-infconv-legacy-same-inf-opt-out.md) for the local opt-out case. An unresolved external Need can still make the 9x binding refuse conversion. The `pci_aspm_opt_in` host test in `src/qa/infconv_test.c` exercises the inbox case, retained dependencies and refusals.

Converting only the AR9220's models works with `/device:PCI\VEN_168C&DEV_0029&SUBSYS_2091168C` (the whole package's 500 or so model lines exceed the 9x setup engine's package limits and the converter says so and asks for fewer devices).

## Field report on v1.3

A user ran released v1.3 on Windows Me on a laptop with the mini-PCI AR9220 above and Atheros' Windows 7 package (`netathr.inf`, `athr.sys`). Device Manager shows "The NDIS.VXD, NTKERN.VXD device loader(s) for this device could not load the device driver. (Code 2.)", also after Adopt network adapters and after installing the WPA protocol.

Cause, as far as it is known (not confirmed by a reading):

- v1.3 does not have the fix of this issue. Its commits are on v1.4 only, so the v1.3 converter refuses this package for Me over the `PciASPMOptIn` Need, as described above.
- The vendor's `netathr.inf` cannot install on Windows Me at all: its signature is `$Windows NT$` and it has only decorated model sections (for example `[Atheros.NTX86.6.1]`, `[Atheros.NTX86.6.0]` and the `[Gigabyte.NTX86.*]` ones). So the card was not installed from that INF directly.
- The likely cause: the reporter's installation did not have the WDM 6.00 level (the reporter confirmed it; the card is not yet read with 6.00 chosen). the converter reports for `athr.sys` the WinWDM option notes "WDM 6.00 level" for `ntoskrnl.exe!KeInitializeGuardedMutex`, `KeAcquireGuardedMutex` and `KeReleaseGuardedMutex`. On the 98 family those names are served only by the WDM 6.00 list of `WKW120` (`src/w120/wkw600names.txt`). Without Setup's WDM level at 6.00, `athr.sys` cannot load, and Windows Me shows Code 2 from the `NDIS.VXD` and `NTKERN.VXD` loaders. v1.3 Setup on a first install on 98 SE or Me already starts at "Add WDM 6.00 services (approximate)", and the own KMDF, ticked by default, forces 6.00, so this applies only if the level was lowered, Setup ran with `/S`, earlier levels were kept, or another kit was used. The reporter has been asked to run Setup again, choose "Add WDM 6.00 services (approximate)" and restart. On Windows 98 and Me the level is kept as `WdmApproximate` in the kit's registry key `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit` (2 means WDM 6.00), not in `SYSTEM.INI`.
- A second possibility stays open: the class installer rewriting the adapter's `DevLoader` value after a converted install. That was seen on Windows 98 SE in a maintainers' test run, not yet recorded (the value read `*ndis,*ntkern,*ndis` with an `NTMPDriver` value added).

The v1.3 workaround is the interim workaround below: convert a copy of the INF with the two `machine.inf` lines removed and install the converted package, not the vendor's INF. On Windows 98 SE and Me, also choose "Add WDM 6.00 services (approximate)" on Setup's Reported levels page, with the NDIS layer ticked. The reporter has been sent a v1.4 test kit and asked for registry exports of the card's `Net` key and its enumeration key; the reading on the converted v1.4 package is owed, and until it is recorded neither cause is ruled out.

The same reporter says the system's standby never wakes and suspects the USB drivers. That is a separate, unconfirmed report; it is recorded in the rdc-usb-windows issue "Windows Me standby does not wake".

## Interim workaround before the fix

Make a copy of the package's `netathr.inf`, delete the `Include = machine.inf` and `Needs = PciASPMOptIn` lines from the card's `.NTX86` install section (for the AR9220 with subsystem 2091168C that is `ATHR_DEV_3091.ndi.NTX86`), and convert the copy with `/device:` set to the card's exact hardware ID including its subsystem ID (for example `/device:PCI\VEN_168C&DEV_0029&SUBSYS_2091168C`). The fix makes the edit unnecessary.

## The AR9220 image against each target

Both images import only `ntoskrnl.exe`, `hal.dll` and `NDIS.SYS` (no ordinal imports, no `cng.sys`, `ksecdd.sys`, `wdfldr.sys` or KMDF, no delay-load imports). `athr.sys` (x86): 76 kernel and HAL names, 67 `NDIS.SYS` names. `athrx.sys` (x64): 61 kernel and HAL names, the same 67 `NDIS.SYS` names. The names are NDIS 6 miniport names (`NdisMRegisterMiniportDriver`, `NdisMSetMiniportAttributes`, net buffer lists, `NdisMAllocatePort`); the INF declares `*MediaType = 16` (Native 802.11) and the images hold 108 `OID_DOT11_*` names, so it is a Native 802.11 miniport. The exact NDIS version in its characteristics is built at run time and was not read statically. All 29 `OID_DOT11_*` values the Native Wi-Fi face asks of a miniport (`src/ndis/wkn6wifi.c`) are present in both images. Image: x86 PE32 with a security cookie, a safe exception handler table of two entries and relocations, section alignment 0x1000, file alignment 0x200, version fields 6.1, about 2.2 MB; x64 PE32+ with relocations and `.pdata`, no load configuration directory, about 2.7 MB. Neither sets DLL characteristics. None of this is a problem for the routes (route B takes images up to 16 MB).

`NDIS.SYS` names against the v1.3 NDIS 6.20 table in `docs/using/approximate-apis.md`, removed in v1.4 (record 0172): every one of the 67 is served on every route that loads; none is refused (`R`) or missing (`N`) except that the layer does not load on Windows 98 First Edition.

| Target | Verdict |
|---|---|
| Windows 98 SE, Me (route B) | Converts (all names resolve through the route B layer and the WinWDM option, 61 notes of "WinWDM option required", none missing). 10 `NDIS.SYS` names are served less than exactly there (scatter-gather allocation and registration, `NdisMNetPnPEvent`, `NdisMAllocatePort`, the read-write locks, `NdisSetTimerObject`, `NdisRegisterDeviceEx`, `NdisMSetBusData`, `NdisMGetBusData`); the scatter-gather names go through bounce pages (record 0119). Guest reading owed. |
| Windows Me (the reporter's system) | Converter output for the AR9220's model: route B output written with the hook lines (`NdiInstaller WKN6ADPT.DLL,WkN6AdoptNdi`, `WkN6Adopt`, `DevLoader *ndis`, `DeviceVxDs athr.sys`), 0 missing names, the 61 "WinWDM option required" notes. The host test `pci_aspm_opt_in` covers the `me` target with an AR9220-shaped synthetic section and checks the hook lines. No guest reading: there is no QEMU AR9220 model, so the reading is owed on the reporter's real card. |
| Windows 98 First Edition | Unsupported: the NDIS 6 layer does not load there in v1.3. |
| Windows 95 (route A) | Converts with the layer; the converter lists 9 names its catalog does not know for 95 (`_allshl`, `_allmul`, `_aulldiv`, `_aullshr`, `_aullrem`, `_chkstk` and the three guarded mutex names; the 95 loader has stand-ins for some of them, so the list may overstate). 7 `NDIS.SYS` names served less than exactly. Guest reading owed. |
| NT 3.51, NT 4.0 (route A) | Converts with the layer; the three guarded mutex names (`KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex`) are listed missing natively and are in the WDM 6.00 supplement's list (`src/installer/wkw120list-600.txt`). 7 names served less than exactly. NT 3.1 and 3.50 not asked. |
| Windows 2000, XP, Server 2003 x86 (route C, `/WKN6` on that system after installing NDIS 6.20) | Import analysis finds every name served by route C (`/WKN6` itself was not run on this host; guest operation pending): 4 `NDIS.SYS` names served less than exactly (`NdisMNetPnPEvent`, `NdisMAllocatePort`, `NdisSetTimerObject`, `NdisRegisterDeviceEx`). Kernel side: the guarded mutex names come from the WDM 6.00 supplement and `_chkstk` from the layer; on 2000 `DbgPrintEx` and the two `InterlockedPopEntrySList` and `InterlockedPushEntrySList` names are also absent natively and served by the supplement (verify in a guest). Without `/WKN6` the converter writes the INF and lists the 45 or so NDIS 6 names the native NDIS 5 lacks. |
| XP x64, Server 2003 x64 (route C x64) | Import analysis finds every name served by route C x64 (not converted on this host; guest operation pending), through `netathrx.inf` and `athrx.sys`; its kernel and HAL names are all exported natively, and the 67 `NDIS.SYS` names include the same 4 less-exact ones. Needs the amd64 KMDF pair provisioned as for other route C x64 images (issue 0018). |
| Windows Vista and later | The package's own. |

Nothing the AR9220 image needs is outside the surfaces the project plans or provides; the Native Wi-Fi face's OID set is fully present. What stays owed is the guest reading on each route; the less-exact names are not known to matter for this driver.
