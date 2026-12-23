# 0178 - An unchanged HD Audio PortCls driver below Windows 98: WDMHDA on Windows 95 and NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed for 1.7, independent reviews of the record and its code having found nothing left that an ordinary installation meets; section 7 lists what stays open. Its code was written with it, at the maintainers' request (maintainers, through their coordinator: "Write record 0178 and the code together, code first"). Amends record [0094](0094-win95-dispatch-stall-and-mappings.md) ("Assertion") and adds to record [0111](0111-inf-converter.md) (the Windows 95 rules W7 and W9a, the NT class-module cells). Adds no PortCls, KS or WinMM component: those of records [0003](0003-wdmhost-bus-drivers.md), [0025](0025-vmm-stage-2-names.md) and [0049](0049-hosted-winmm-wave-and-midi.md) are used as they stand.

## 1. What it is

The maintainers asked whether WDMHDA, a third-party WDM HD Audio driver written for Windows 98 SE to XP, works with RDC WinWDM below Windows 98. They then asked for what it needs to be added, for 1.7 (maintainers, through their coordinator: "ADD to rdc-winwdm what WDMHDA needs, on a branch for the NEXT release"). The scope covers every host below 98 that WinWDM has: Windows 95 retail and OSR2 under `WINWDM.386`, and NT 3.1, 3.50, 3.51 and 4.0 under `WDMHOST.SYS`.

This record compares the driver's needs with what the hosts already supply. It names the three gaps it finds and proposes their fixes. It also lists the readings that will show whether the driver plays.

## 2. What it rests on

- WDMHDA 0.27, the upstream release `WDMHDA-027.zip` (SHA-256 `624ee2c5b8e2244d4472d2f4e21c44b09b3ad7b28bca57e62f90cd99804bdc18`), of https://github.com/andrew-hoffman/WDMHDA at commit `9f9819e533c11d3483eb140bb00c61e2dd255e76`. Its `HDA.sys` has SHA-256 `95744252b214b5ca75f20ab360553cd893a55d441ce575bf7471ceefb0f556b1` and its `HDA.inf` has `a4eb93304d7df2c3ebb80639fd92653c8e649397ef6125df4196d318f8e4a2b6`. The archive carries the MIT License and the driver's source. The source was read only to learn which interfaces the driver calls; none of it comes into this repository. The binary is not tracked here. The tester supplies it.
- WDMHDA 0.26 (commit `ad479308a642daa9a1d5dc2c1bc9faec6900ee74`; `WDMHDA-026.zip`, `92abaaf7c0ebdbd329725a05840221a291e8214fb289fa6a2b457dae27c1f87a`; `HDA.sys` `2090d7d2cb986f96699e63493afe026fd267710045b7982cd61d410bd8f26b88`). This is the release that `src/qa/RESULTS.md`, "Independent WDM driver binaries", and `src/qa/evidence/wdmhda-*.txt` read. Its 55 imports match 0.27's name for name. The two releases call the same set of PortCls and KS interfaces.
- The NT 3.1, 3.5, 3.51 and 4.0 `NTOSKRNL.EXE` and `HAL.DLL`, read by `src/qa/host_resolve.py`. The records 0003, 0004, 0025, 0049, 0094 and 0111. The sources `src/host/pcadapter.c`, `pcport.c`, `pcmisc.c`, `hexport.c`, `hpnp.c`, `src/kernel/vxd_loader.c`, `vxd_obj.c`, `vxd_pnp.c`, `portcls95.def` and `src/qa/infconv/infconv_core.c`.

## 3. What WDMHDA needs, and what the hosts supply

### 3.1 Imports

`HDA.sys` imports 39 names from `ntoskrnl.exe`, five from `HAL.dll` and eleven from `portcls.sys`: `PcAddAdapterDevice`, `PcInitializeAdapterDriver`, `PcNewInterruptSync`, `PcNewMiniport`, `PcNewPort`, `PcNewRegistryKey`, `PcNewResourceSublist`, `PcNewServiceGroup`, `PcRegisterAdapterPowerManagement`, `PcRegisterPhysicalConnection` and `PcRegisterSubdevice`. The full list is in `src/qa/evidence/wdmhda-imports.txt`.

| Host | Kernel and HAL | PortCls |
|---|---|---|
| NT 3.1 to 4.0, `WDMHOST.SYS` | All 44 names, from the system or the host (`host_resolve.py` over each system's `NTOSKRNL.EXE` and `HAL.DLL`) | All eleven, from `WhPortClsExports` (`pcadapter.c`), which `hexport.c` answers for `portcls.sys` |
| Windows 95, `WINWDM.386` | 43 of 44. `RtlAssert` is refused on purpose (`win95RefusedImport`, record 0094) | All eleven, from the library `PORTCLS.SYS` (`portcls95.def`), which Setup installs |

The old NT readings ran the binary through the native Service Control Manager. That is not the route WinWDM hosts a PortCls driver by. On that route NT 3.1 refused the image's 32-byte alignment, and the later releases stopped at `_aulldiv` and `IoGetDmaAdapter`. Under `WDMHOST.SYS` the host's own loader maps the image (ICHAUD and ES1370MP were hosted that way, `src/qa/evidence/host-ichaud-nt.txt` and `host-es1370-nt4.txt`) and supplies those names.

### 3.2 Interfaces the driver calls

- **Adapter.** `PcInitializeAdapterDriver` and `PcAddAdapterDevice`, with no extension size of its own and five subdevices at most. It also calls `IoGetAttachedDeviceReference` on the PDO to find the FDO. It stores the PDO in the fifth pointer of the FDO's extension, which PortCls leaves to the adapter. The host's PortCls writes the first two pointers only (`pcadapter.c`, `x_PcAddAdapterDevice`).
- **Ports and miniports.** It calls `PcNewPort` for `CLSID_PortTopology` and `CLSID_PortWaveCyclic` with its own miniports, then `PcRegisterSubdevice` for `Topology` and `Wave`, then two `PcRegisterPhysicalConnection` calls. The code also has `CLSID_PortMidi` with the FM synth and `CLSID_PortDMus` with the UART, but the driver's detection flags for both stay false, so neither is installed.
- **DMA.** It calls `IPortWaveCyclic::NewMasterDmaChannel` (32-bit addresses), wraps the channel in its own object and calls `AllocateBuffer`, falling back to smaller sizes; the buffer must be 128-byte aligned. It also uses `AllocatedBufferSize`, `SetBufferSize`, `BufferSize`, `MaximumBufferSize`, `SystemAddress`, `PhysicalAddress`, `GetAdapterObject`, `CopyTo`, `CopyFrom` and `TransferCount`. For CORB, RIRB and the buffer descriptor list it calls `IoGetDmaAdapter` on the PDO itself, then `AllocateCommonBuffer`.
- **Interrupts and services.** `PcNewInterruptSync` with `RegisterServiceRoutine`, `Connect` and `Disconnect`. `PcNewServiceGroup` and `IPortWaveCyclic::Notify`.
- **Resources and registry.** `IResourceList` counts and `FindTranslatedEntry`. `PcNewResourceSublist`. `PcNewRegistryKey` with `QueryValueKey`, `SetValueKey` and `NewSubKey` under the driver's key, `Settings`.
- **Configuration space.** `IRP_MJ_PNP` with `IRP_MN_READ_CONFIG` and `IRP_MN_WRITE_CONFIG`, built with `IoBuildSynchronousFsdRequest` and sent to the PDO.
- **Property sets.** The miniports' automation tables answer `KSPROPSETID_Audio`: volume, mute, bass, treble, AGC, mix level caps and table, and CPU resources. The port dispatches these.
- **Version.** `IoIsWdmVersionAvailable(1, 0x10)` chooses Windows 2000 behaviour. It matters only when the driver's `AllowHighDepth` setting is set, which its INF leaves off.

The host vtables cover each of these (`pcport.c`, `cyclicVtbl` and `topologyVtbl`; `pcmisc.c`, the DMA channel, service group and registry key). Both hosts' PDOs answer the configuration requests (`hpnp.c`, `vxd_pnp.c`). Wave pins are within `PC_MAX_PINS` (16). This is a reading of names and code paths, not of behaviour. It rests on prerequisites that only a guest shows:

- the function has a translated line interrupt, since `PcNewInterruptSync` refuses a message interrupt;
- on NT, `WDMHOST.SYS` binds the driver's interlocked imports by processor and topology, as for any hosted image;
- the FDO's fifth extension pointer survives from `AddDevice` to `StartDevice`;
- `PcRegisterAdapterPowerManagement` succeeds: the driver checks it before it installs its miniports, and both hosts query `IAdapterPowerManagement` and return the status;
- the memory BAR maps;
- the buffer view the driver uses is 128-byte aligned: its wrapper may step the virtual and physical addresses of what `AllocateBuffer` returns by one offset, at the cost of a page.

`TransferCount` returns the buffer size set on the channel. The driver's wrapper only forwards it, and nothing in its start or playback depends on it.

Two limits came out of the readings:

- **Settings on Windows 95.** The 9x setup engine has no DWORD type, so the converter writes the driver's `Settings` values as four-byte binary (W10). `WINWDM.386` returns a value with the type it was stored with, and WDMHDA's reader accepts only `REG_DWORD`. The converted INF's settings are therefore not read, and the driver keeps its built-in defaults. Those defaults are the upstream INF's values, so the stock driver is unaffected, but a setting changed in the converted INF has no effect on Windows 95 (section 7).
- **Rates the driver refuses.** On NT 4.0 and NT 3.51, WDMHDA's `NewStream` refused 11,025 Hz although its data range says 8,000 to 48,000 Hz. Windows 98's KMixer resamples to a rate the driver accepts. `WDMWAVE.DLL` did not, so the open failed (section 4.4).

### 3.3 How applications reach it

- **Windows 95.** The 98 package registers `WDMAUD.DRV`, `KS.Registration` and `WDMAUDIO.Registration`. Windows 95 has none of these. Under record 0049, `WINWDM.386` publishes each hosted function that has an eligible wave pin as a MEDIA child, `WDMKIT\WINMM`, which names `WDMWAV16.DRV`. WinMM programs, Win16 and Win32, open the hosted pin through it.
- **NT 3.1 to 4.0.** `HOSTCTL install HDA HDA.sys /inf HDA.inf` (the converter's W16 step), then `HOSTCTL wave install`. WinMM programs reach the pin through `WDMWAVE.DLL`.
- **On both.** There is no KMixer: each stream opens the hosted pin itself. WDMHDA has one render stream, so one program plays at a time. The WinMM drivers convert sample rates and formats (`src/mmdrv/wavepcm.c`). Neither front end has a mixer device, so the level is the one the driver keeps or restores itself.

## 4. The gaps and the design

### 4.1 `RtlAssert` on Windows 95 (amends record 0094, "Assertion")

**What exists.** Record 0094 refuses `RtlAssert` on Windows 95. The reason is that the XP routine's break, ignore and terminate dialogue has no safe counterpart when a WDM callback runs on a foreign VMM context. `vxd_obj.c` has a form that reports the assertion through the debug output and returns, and the 98 family's own kernel answers the name. `WDMHOST.SYS` on NT logs and returns (`hkernel.c`, `rtlAssert`). An image that imports the name, as every DDK build with an assertion macro does, does not load on Windows 95.

**Proposed.** Bind `RtlAssert` on Windows 95 retail and OSR2 to the object table's form: it reports the assertion (expression, file, line and message) and returns. That is the ignore answer, the only one the free kernels give with no debugger attached.

Its first line, "assertion failed at line N", goes to the kit's in-memory log ring (`WkLogWrite`), and the full text to port E9h. The ring stamps each record with VMM `Get_System_Time`, which the VMM references do not allow at interrupt time. So above `DISPATCH_LEVEL` (a hosted interrupt routine, or a routine synchronized with one; `vxd_irq.c` raises the software IRQL for both) the first line goes to port E9h too, and the ring is left alone. The routine is shared by every host of `WINWDM.386`, so this holds on Windows 3.x too, where the name was already bound: the same VMM rule applies there. There is no file write, dialog or wait. The routine reads the caller's strings to their terminators. They are the driver's own constants in its image, which the loader keeps resident. `win95RefusedImport` loses the name. The converter's catalogue, generated from that list, then reports the name as supplied by WinWDM on both 95 profiles. The interactive break and terminate choices stay out of scope, for the reason record 0094 gives.

### 4.2 The converter's Windows 95 route for a 98 WDM audio INF (adds to record 0111)

**What exists.** The converter gives a Windows 95 driver its loader (`HKR,,DevLoader,,*WDMKIT` and `NTMPDriver`, rule W9a) only when the INF has a `.Services` section. A 98 WDM audio INF has no `.Services` section. It writes `NTMPDriver` itself and gets `DevLoader` from `wdmaudio.inf` (MMDEVLDR). The converted `HDA.inf` for 95 therefore has no loader, and the device never reaches `WINWDM.386`. It also keeps:

- `AlsoInstall=KS.Registration(ks.inf),WDMAUDIO.Registration(wdmaudio.inf)`, which Windows 95 has no INF for;
- `NTMPDriver` = `HDA.sys,sbemul.sys`, which `WINWDM.386` reads as one file name;
- the `Drivers\wave|midi|mixer\wdmaud.drv` keys, `Drivers,SubClasses` and `AssociatedFilters`, which name a WinMM driver Windows 95 does not have.

**Proposed, for the Windows 95 target only.** An install section is on the hosted audio route when the values its whole `AddReg` set leaves, across every `AddReg` line in order, include `HKR,,NTMPDriver` and no `HKR,,DevLoader` of `*WDMKIT`. A value left is the last write. A no-clobber write counts only where no value stands, an overwrite-only write only where one does, a deletion clears the value, and key-only rows write none. A 98 loader, or no loader at all, counts as on the route. A section that already names `*WDMKIT` and an `NTMPDriver` was written for WinWDM and is left as it stands; one that names `*WDMKIT` and no image is not complete, and a `.Services` image then completes it as W9a does. So is a section with another vendor's loader, and a `.Services` image then gets no registration over it, whether or not the section names an `NTMPDriver`. A loader counts as 98's only when every name in it is `*ntkern` or `mmdevldr.vxd`. Only the section's own set counts, for the image as for the loader: the setup engine of Windows 95 does not read `AlsoInstall`, and a section named there also carries the `CopyFiles` that copy the image. A section whose image is named only through `AlsoInstall`, however deep, is left as written, and the converter reports it; a `.Services` image then keeps W9a's registration only when the section's own `CopyFiles` copy it. A shortened `NTMPDriver` written as `REG_EXPAND_SZ` becomes a plain string, as W10 makes every other. A flags field that is not one number of at most 32 bits, decimal or `0x` hexadecimal, makes its row name nothing. The install section's own `CopyFiles` must copy the image, by its name or its 8.3 form, from a source file the package holds (or keeps in a cabinet, which the converter does not open) into a folder `WINWDM.386` looks in (`SYSTEM32\DRIVERS` or `SYSTEM`: `DestinationDirs` 10 with `system32\drivers` or `system`, 11, or 12 and 13 with no subdirectory); otherwise, as when only a section named in `AlsoInstall` copies it, the section is left as written and reported. Only string data (`REG_SZ`, or `REG_EXPAND_SZ`) names an image or a loader. On the route:

1. **W9b, loader.** The section gets W9a's loader section: `DevLoader` `*WDMKIT` and `NTMPDriver`, naming the first image of `NTMPDriver` in the 8.3 form its copy list gives. For 9x, that image takes precedence over a `.Services` image, and a difference between the two is reported.
2. **W9b, AddReg sections.** An `AddReg` section is rewritten only when every `AddReg`, `DelReg` and `BitReg` entry that names it belongs to an install section on the route. Entries in sections with an NT decoration (`.NT`, `.NTx86` and the like) do not count, since the setup engine of Windows 95 does not install them, unless the converter has chosen such a section as an install section for 95. A section shared with one off the route is written as it stands, and the converter reports it. In a rewritten section:
   - an `HKR,,NTMPDriver` list keeps its first image, in the same 8.3 form (a row of other than string data stays as written);
   - a 98 `HKR,,DevLoader` is dropped;
   - `HKR,Drivers\<class>\wdmaud.drv` keys and `HKR,,AssociatedFilters` are dropped;
   - `HKR,Drivers,SubClasses` is dropped, unless the `AddReg` set registers another WinMM driver; then it is kept, and the converter reports it.

   Windows 95 has MMDEVLDR, but neither `WDMAUD.DRV` nor `wdmaudio.inf`. The hosted audio's WinMM registration is the MEDIA child of record 0049. That child names `WDMWAV16.DRV`, which MMDEVLDR loads. From 1.7 ordinary Setup turns that driver on (record 0049, "Windows 95 installation and removal"). Naming `WDMWAV16.DRV` on the device's own key as well would give MMSYSTEM a second presentation with no devnode of its own, so the parent key keeps none.
3. **W7.** In a section on the route, `AlsoInstall` entries naming `ks.inf` or `wdmaudio.inf` are dropped, and the line goes when none is left. Other entries stay. WinWDM's own `KS.SYS` and `PORTCLS.SYS`, installed by Setup, stand in.

On every target an `AlsoInstall` entry qualified with the INF's own file name now brings that section into the output. Before, the entry stayed and the section it names could be left out, a reference the setup engine of 98 and Me cannot follow; on Windows 95 it also hid what the section shares. A section name W19 shortens for 98 and Me is changed in `AlsoInstall` entries too, bare or qualified.

Otherwise 98, 98 SE and Me keep their present conversion.

**On NT 3.1 to 4.0**, an install section with no service gets the W16 step (`HOSTCTL install NAME IMAGE /inf INF`) from the first image its `AddReg` set names in `NTMPDriver`, under the image's own name; IMAGE is the file its copy list, or one of a section it reaches through `AlsoInstall`, takes it from (a copy into the drivers' folder before one elsewhere), with its folder in the package; where none copies it, the report says so and gives no step; when the package holds it compressed or under another name, an `EXPAND` or `COPY` step comes first, for a `.Services` image too, into a new folder `HOSTED` where the package has another file of that name (a folder named like a driver file is not looked for), since `HOSTCTL` keeps the name of the file it is given, and when a cabinet holds it, the report says to extract it first. `HOSTCTL` gives a driver every hardware ID of its INF, so for an INF with more than one driver, or one driver under two service names, the report says to convert each device alone, and names a file whose driver name another has. The command processor has no way to quote a percent sign, so the report says to rename a file with one. The upstream `HDA.inf` has a service for Windows 2000, so its step is as before; an INF written for 98 alone had none.

### 4.3 The converter's PortCls and KS cells on NT 3.1 to 4.0 (adds to record 0111)

**What exists.** For NT 3.1 to 4.0 the converter's catalogue takes `portcls.sys` and `ks.sys` from the definition files of the loose stand-ins that the native loader uses (`portcls.def`, four names; `ks.def`). The route it prints for these systems, W16, is `HOSTCTL install`, and under that route `WDMHOST.SYS` answers from its own tables. The converted HDA INF for NT therefore lists nine PortCls names as missing that the host supplies.

**Proposed.** `mkdrvnames.py` also reads `WhPortClsExports` (`src/host/pcadapter.c`) and `WhKsExports` (`src/host/hksusb.c`, with the AVStream rows it includes from `src/kernel/ks_avstream_exports.inc`). It marks their names K (class module) on the four NT profiles. `usbd.sys` is left as it is, because the host resolves it from a file before its table (record 0024). The generated `drvnames.h` changes accordingly, and the Makefile's generator inputs gain the three files.

### 4.4 A rate the driver refuses, in both WinMM front ends

**What exists.** `WDMWAVE.DLL` (NT) chooses the pin format from the pin's data range (`deviceFormat`): the client's rate where the range covers it, and 16-bit stereo where the pin offers it. It then creates the pin, and retries once in 16-bit stereo. The Windows 95 client in `WINWDM.386` (`vxd_audio.c`) agrees the format through `KSPROPERTY_PIN_DATAINTERSECTION`, with a fallback through the pin's ranges (record 0049), and then creates the pin. In both, a creation the driver refuses fails the open: error 4 on NT, and an I/O error that `WDMWAV16.DRV` reports on 95. WDMHDA's `NewStream` refuses 11,025 Hz with `STATUS_UNSUCCESSFUL`. Windows 98's KMixer instead opens the driver at a rate it takes and resamples.

**Proposed** (maintainers, through their coordinator: "Approved for the design: the WDMWAVE fallback when a driver refuses a rate (resample to a rate it accepts, as KMixer does), with a fixture"). When the driver refuses the creation, each front end tries further formats and opens the first one the driver creates. The rates are 48,000, 44,100 and 22,050 Hz in that order, leaving out the rate already tried, each first in 16-bit stereo, as KMixer opens a driver. On NT, `deviceFormat` has already chosen 16-bit stereo where the pin offers it, and a refusal is retried once in 16-bit stereo before the rates. Where the pin's range does not offer it, each rate is then tried in the channels and sample size first chosen, for a pin that takes mono only. On 95 the intersection may agree to the client's own channels and sample size: WDMHDA's agrees to 8-bit mono at 22,050 Hz, and the open then fails although every 16-bit stereo open plays. So the 95 client asks first for 16-bit stereo at the agreed rate, before any creation, as `deviceFormat` does on NT: one pin format per rate, the one a kernel mixer gives a driver. It then creates the agreed format, and after a refusal tries 16 bits in the agreed channels at the agreed rate, then each rate in 16-bit stereo, 16 bits in the agreed channels and the agreed channels and sample size. `WDMWAV16.DRV` converts the client's samples to the pin's format.

- On NT a rate that no audio range of the pin holds is not tried (`createDevicePin`, `ratesInRanges`). On 95 each rate must pass the intersection (`createPinFallback`), and the agreed format goes back to `WDMWAV16.DRV` in the open's reply.
- Both converters already resample from the client's rate to the pin's (`src/mmdrv/wavepcm.c`), and positions stay in the client's format.
- A removed device is not asked again, on 95 from the format negotiation on: `STATUS_DEVICE_NOT_CONNECTED`, `STATUS_DEVICE_REMOVED`, `STATUS_NO_SUCH_DEVICE` and `STATUS_DELETE_PENDING` end the tries, on 95 so does a pin its MEDIA child no longer lists, and on NT a filter that does not open. A MIDI pin gets no fallback. When every creation fails, the request keeps its first format and the open fails as it does now.
- A format-only query creates no pin and is unchanged.

**Host fixtures.** On Windows 95, `winmm95_ks_test.c` (`rateFallback`) drives a pin creation that refuses chosen rates. It covers the refused rate replaced by the first rate the intersection agrees, a rate the driver takes opened at once, every creation refused, a removal reported by the negotiation, by the intersection and by the creation, a pin no longer listed, and a MIDI pin. On NT, `wavemidi_test.c` (`rateFallbackTests`) covers the first and the second fallback, a rate the pin's range leaves out, a mono-only pin, every creation refused, a removed filter and a removed pin, a rate taken at once, and the converter's step from 11,025 to 48,000 Hz. Its Win32 part runs with the Windows host GCC, as the file's earlier readings did (`docs/testing/hosted-nt-midi.md`). Each part has an altered copy: the 95 ones in `qa/wdmhda_alter.py`, and the NT ones in the record's testing note.

## 5. What stays

The two hosts' loaders stay as they are, except for `RtlAssert`'s binding on 95 (section 4.1). The WinMM front ends stay as they are, except for the fallback of section 4.4. PortCls and KS, the MEDIA child and Setup's file set do not change; Setup turns the Windows 95 WinMM driver on (record 0049). No Microsoft or third-party file is added to the kit. WDMHDA is not shipped: whether a later kit may carry it is a question for the maintainers (section 7).

## 6. How it is tested

**Host tests and altered copies.**

- `vmm_95ke_test.py`: `RtlAssert` is bound on both 95 editions. `wklog_privacy_test.c`: above `DISPATCH_LEVEL` the assertion reaches the port and not the ring.
- `infconv_test.c`: `RtlAssert` is served on both 95 profiles, while the floating-point pair has the condition of record 0184. A 98-style WDM audio INF converted for 95 gets the loader section, a single-image `NTMPDriver`, no `wdmaud.drv` keys and no `ks.inf` or `wdmaudio.inf` `AlsoInstall`. Further cases cover:
  - a `.Services` image beside `NTMPDriver` and a 98 `DevLoader`;
  - an `AddReg` set split over two lines and two sections;
  - a section shared with an install section off the route;
  - another WinMM driver beside `WDMAUD.DRV`;
  - a string-token `NTMPDriver` list;
  - a long image name whose 8.3 form must agree with the copy list;
  - an INF that names `*WDMKIT` itself.
  - another vendor's loader, a bare or partial MMDEVLDR name, key-only, overwrite-only, no-clobber and deleting rows, and non-string data;
  - an image named only through `AlsoInstall`, at the end of a long chain with a cycle;
  - `AddReg` sections named by `DelReg`, by an NT section and by an NT section the converter chooses for 95.

  The same INF converted for 98 SE keeps the lines checked, which checks preservation. For NT 4.0 and NT 3.51, the PortCls and AVStream names the host serves are not reported missing.
- `drvnames-checked`: the generated table is the committed one.

Each new check has an altered copy of the code it guards, and the check fails on it: the refusal put back, each W9b and W7 part removed in turn, and the host tables left unread. `qa/wdmhda_alter.py` requires each alteration to fail in the check that guards what it undid.

**Emulator readings (QEMU), in one batch, each with the unchanged WDMHDA 0.27 `HDA.sys`, QEMU's `intel-hda` with `hda-output`, a WinMM tone written through the system's front end and the QEMU recording measured:**

1. Windows 98 SE with its own WDM stack and the upstream INF. This is the control: it shows whether WDMHDA drives QEMU's codec at all.
2. Windows 95 OSR2 with WinWDM 1.7 and the converted INF: the device started at boot (the MEDIA child for a function already started, not read before), and the device added after the desktop (late arrival, as in record 0049's readings). Windows 95 retail is read the same way, except that its New Hardware Found box comes before the StartUp group (`docs/testing/vmm-stage-2.md`, section 4.5). For that release the binding is therefore set before the first boot, as that record's section 4 does.
3. NT 3.51 and NT 4.0: `HOSTCTL install` with the converted INF, then `HOSTCTL wave install`, then the tone.
4. NT 3.1 and NT 3.50, where their QEMU disks boot.

Each wave reading also asks for 11,025 Hz, the rate the earlier NT readings saw refused, so the fallback of section 4.4 is read. On Windows 95 the late arrival uses the QA fixture `WKCMSS.VXD` and `CMSS.EXE` (`docs/testing/win95-configmg-stop-start.md`), which gain the HD Audio function as a target (`CMSS hdastop`, `hdastart` and `hdastatus`, the function at QEMU address 00:05.0) beside their keyboard target: a stop and a start after the desktop give a function started after MMSYSTEM. Each reading records where the driver stops if it does not play: the loader's missing names, the start status, the subdevice registration or the wave open. Checks that a host test cannot read are those listed in section 3.2 for the guests: the configuration requests, the extension pointer, the memory BAR and the 128-byte-aligned common buffer.

## 7. Open points

- **QEMU's codec.** WDMHDA lists VMware, VirtualBox and real chipsets, not QEMU's `hda-output`. If the 98 SE control plays nothing, the hosts' legs cannot decide playback, and a different emulated codec or a real machine is needed.
- **Boot-time MEDIA child.** Record 0049 was read with audio that arrived after MMSYSTEM had initialised. A PCI function starts before it. Should that path fail, that is a defect of record 0049's binding and is fixed under it.
- **One stream.** Without KMixer, a second program cannot play while one does. That is a limit of the hosts' WinMM route, the same for every hosted audio driver.
- **Settings on Windows 95** (section 3.2). Either `WINWDM.386` presents a four-byte binary value as `REG_DWORD` when a hosted driver asks for one, which changes behaviour for every hosted driver on 95, or the limit stays documented.
- **Cases taken as limits.** `WDMWAVE.DLL` leaves out a pin whose first data range is no audio range, as before. A package folder named like a driver file is not looked for in the `HOSTCTL` step. Setup and the uninstaller answer the faults record 0049 names, one at a time.
- **For the maintainers.** Should a later kit carry WDMHDA, which is MIT-licensed, or only say where to get it? This record ships nothing.
