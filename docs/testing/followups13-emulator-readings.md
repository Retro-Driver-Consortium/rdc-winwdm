# Followups 13 emulator readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The Windows 95, Windows 98 and Me readings in groups A through E
used WINWDM v1.3 source commit
`abad8287bdcf49b54ff4a931682a7991991c87a5`. The MSVC 6.0 build groups
`vmm`, `wkw120vxd`, `w120`, `w600t`, `ndis`, `ndis6` and
`ndis51vxd` exited 0. The WKW69 judge self-test passed. All jobs
used private overlays. Each job below records a single emulator run. Two boots in the same
run are called out explicitly. The job IDs identify
the queue logs and terminal records. In the scratch capture,
`followups13/evidence/<job-id>/` holds run results and package identities
for the original readings and the shutdown repeat.

## Windows 98 and Me version helpers

All six legs exported the requested `WdmApproximate` DWORD and reached
the desktop. Each post-probe guest disk readback matched all 463
corresponding staged file SHA-256s, including both probe copies, the
supplement and detectors. The other three staged entries were the
setup INF, helper EXE and Run batch.

For the five legs that completed a probe, the native WDM checks
returned true for 1.00 and false for 1.10, 1.20, 6.00 and 6.01.
The Me probe did not sample WDM 1.05. WKW69L calls the version helpers
by run-time lookup. WKW69T imports them statically. WKW69T deliberately
returns `STATUS_UNSUCCESSFUL` after printing DONE, so its subsequent
problem-2 node at option 2 follows a completed probe.

| Job | Guest and probe | Observation |
| --- | --- | --- |
| `fu13-a-98se-o1-l` | 98 SE, option 1, WKW69L | The probe completed on both boots. Native WDM and `win7=0` passed. Both version helpers returned 4.10.2222 and Rtl reported platform 1. The expected tier was 5.1.2600, platform 2. One probe assertion failed (RtlGetVersion). The PsGetVersion assertion checks agreement with RtlGetVersion and the service-pack text. The host judge checked the numeric answer of each helper and failed the leg. |
| `fu13-a-98se-o1-t` | 98 SE, option 1, WKW69T | Negative load control passed. The probe imports option 2 services. CONFIGMG reported problem 2, and the probe never completed on either boot. The desktop was visible. No unresolved import was identified by name. |
| `fu13-a-98se-o2-t` | 98 SE, option 2, WKW69T | Both helpers returned 6.1.7601 with SP1 text. Win7 and SP1 were true, SP2 and Win8 false. All 116 checks passed. |
| `fu13-a-98se-o2-l` | 98 SE, option 2, WKW69L | Both helpers returned 6.1.7601 SP1. Win7 and SP1 were true, SP2 and Win8 false. All eight checks passed. |
| `fu13-a-me-o2-t` | Me, option 2, WKW69T | Both helpers returned 6.1.7601 with SP1 text. Win7 and SP1 were true, SP2 and Win8 false. All 116 checks passed. |
| `fu13-a-me-o2-l` | Me, option 2, WKW69L | Both helpers returned 6.1.7601 SP1. Win7 and SP1 were true, SP2 and Win8 false. All eight checks passed. |

These earlier builds reproduced the option 1 discrepancy in
[issue 0012](../issues/0012-win98se-option-1-version-helpers.md).

## Issue 0012 fix

The QEMU readings used source commit
`6711fa28b43de48824c7b1c502ee77d50fec5ba4`. Each job is a single
emulator reading on a private overlay. WKW69V checks static imports
and run-time lookup, including verification of the reported identity
and rejection of a newer required major version. The native WDM
availability queries are separate from the reported tier.

| Job | Guest and probe | Observation |
| --- | --- | --- |
| `fu13b-0012-98se-o1-v` | Windows 98 SE, option 1, WKW69V | Both boots printed zero probe failures. The second boot reached the desktop and passed all 13 checks. Both call paths returned 5.1.2600. Rtl reported platform 2 and SP 0. Native WDM 1.00 was true and 1.05, 1.10, 1.20, 6.00 and 6.01 were false. Win7 and SP1 were false. |
| `fu13b-0012-me-o1-v` | Windows Me, option 1, WKW69V | Both boots printed zero probe failures. The second boot reached the desktop and passed all 13 checks. Both call paths returned 5.1.2600, platform 2, SP 0. Native WDM 1.00 and 1.05 were true, and 1.10, 1.20, 6.00 and 6.01 were false. |
| `fu13b-0012-98se-o2-v` | Windows 98 SE, option 2, WKW69V | All 13 checks passed. Both call paths returned 6.1.7601 with SP1. Win7 and SP1 were true. SP2 and Win8 were false. Native WDM replies matched the 98 SE option 1 reading. |
| `fu13b-0012-98se-o2-t` | Windows 98 SE, option 2, WKW69T | All 116 checks passed, including the full SP1 and NTDDI control. Both helpers returned 6.1.7601 with SP1 text. Win7 and SP1 were true. SP2 and Win8 were false. |

All four guests reached the desktop and exported the requested
`WdmApproximate` value. Each guest disk reading matched all 463
staged image SHA-256s, including 458 detectors and both probe copies.
The emulator host read the base hashes. The principal hashes follow.

| Image | SHA-256 |
| --- | --- |
| Windows 98 SE base `w98se-nonusb.qcow2` | `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9` |
| Windows Me base `winme-stock-base.qcow2` | `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2` |
| WKW120.VXD | `704a3fa26d8cf3766181517c4fe61cc97745f218f08226799e67c85964d6fde2` |
| WKW120.SYS | `0ddf566eb6c292a1b2444e812dbac57c23913dd8906c120897e38d6b2a71b5e9` |
| WKW1209.SYS | `751acd5a343869efdde463a2f7c69ba9783e810231227823278acb762d759ea7` |
| WKW69V.SYS | `f05e2a5f8c26bfb80e8f7b91ca7b125b764a0e70298997437f51104024234b14` |
| WKW69T.SYS | `d854e30d4f129186385c2e852cf02d69438d679372f1e9fab9f10ba158eb6220` |

## Windows 98 SE KMDF 1.9 bind

The single reading `fu13-b-98se-kmdf19` passed the framework and client
bind checks. The guest exported `WdmApproximate=1`. WKW120 Device_Init
ran and WKWDFX installed the pair. Extraction and the loader and
framework image checks returned 0. WdfRegisterLibrary and the AX88179
client's WdfVersionBind each returned 0. The trace had no KMDF failure
line. The synthetic root node reported problem 2 and did not start,
as expected with no adapter. The reading ends at the client bind.

## Windows 95 OSR2 startup and shutdown

The rig required WINWDM stage 2, completion of the desktop Run batch,
a shutdown request and hosted shutdown pass, and an APM witness of
return to real mode or power-off, without a fatal exception.

- `fu13-c-95osr2-shutdown` passed all five guest checks, with guest
  harness exit 0. Both started stacks were told to shut down and
  zero were passed over. The APM ROM witnessed return to real mode
  and the screen said it was safe to turn off. The queue exited 1
  after its text formatter raised `KeyError: 'kind'` after writing
  the result JSON. The text checks were recovered from that JSON.
- `fu13-c-95osr2-shutdown-r2` independently passed the same five
  checks, including the two stack shutdown notifications, APM witness and final
  screen. It used a local same-hash OSR2 base with a private
  overlay. The corrected formatter printed all five PASS lines and
  the queue exited 0.

## Windows 95 OSR2 route A PCI

The rig uses E1G60I32 on one emulated e1000, with QEMU user networking
restricted to the emulated network. The checks cover miniport startup,
TCP/IP binding, gateway replies before disable, silence while disabled
and normal replies after re-enable. The 8000-byte pings are measured.
The wrapper also requires zero untracked `NdisFreeMdl` diagnostics.

The single reading `fu13-d-95osr2-pci` was incomplete (rig and queue
exit 2). The miniport opened and the adapter bound to TCP/IP. The
gateway returned 50/50 each at 32, 982 and 1472 bytes and 20/20 at
8000 bytes. No e1000 devnode started or adapter came ready on the
disabled boot. Enter at the blank password prompt triggered a Windows
Networking username dialog, and the rig timed out after 600 seconds
waiting for `GONEDONE.TXT`. The disabled ping and re-enable readings
were missing. The rig counted 15 of 21 checks as passed. That count
includes a hard-coded shutdown row with no guest witness in this run.
The wrapper and final trace both counted zero untracked
`NdisFreeMdl` diagnostics.

The single retry `fu13-d-95osr2-pci-r2` used the same package and a
same-hash local base with a fresh private overlay. Its launcher
dismissed the login prompt before the desktop settle period after
the disable and enable restarts. The rig and queue exited 0, with
21 of 21 checks passed. The gateway gave no replies while the adapter
was disabled and answered every 32-, 982- and 1472-byte ping after
re-enable. The wrapper counted zero untracked `NdisFreeMdl` diagnostics.
Row F records that orderly shutdown was requested and the guest was
still running 120 seconds later (`shutdown-*.png` screens were kept).
The queue log is `fu13-d-95osr2-pci-r2.log`.

## Windows 98 SE bridge v4

The single reading `fu13-e-98se-bridge` passed under option 1 with
mixed direct and stub loads. All six root probes (`r9`, `lk`, `rm`,
`mc`, `si`, `sd`) started with CONFIGMG result and problem 0 and
logged zero failures. The judged boot recorded one AVStream target
DriverEntry completion and zero VxD image reads. The active desktop
was visible and the queue exited 0. The captured result JSON SHA-256
is `2eb8a857e959fa912b141be6bca2dd11056384e514779f0e6822173359098b3c`.

## Windows 2000 and routed Windows 98 SE and Me rig attempts

These earlier QEMU jobs stopped in the rig before yielding product
readings. The four passing replacements are recorded below.

| Job | Rig failure |
| --- | --- |
| `fu13-3af-2000-f-trace` | Setup could not open System Properties through Run. |
| `fu13-3af-2000-g-default` | Setup could not open System Properties through Run. |
| `fu13-3af-h-98se-r2` | Stopped at `gui_preinstall_native_driver`. |
| `fu13-3af-h-me-r2` | Stopped at `hostctl_adopt` because the companion did not match the installed driver image. |

## Windows 2000 SP4 and routed Windows 98 SE and Me

Single QEMU emulator readings on private overlays for
[design record 0044](../design/0044-ndis-51-beside-ndis-50.md),
sections 3.2.1, 3.4.1 and 5. The stubs were built with MSVC 6.0
from commit `3af938e84bda5f7236fc01db9773761fcc99f008`. The
Windows 2000 trace build used `--ndis51-usb-trace ndis51u`, the
default came from `ndis`, and the routed stub from `ndis51vxd`.
The routed jobs used an existing Setup kit with the merged
`WKN51R.SYS` staged separately as `MR51.SYS`.

| Queue job | Guest and image | Result file SHA-256 |
| --- | --- | --- |
| `fu13b-2000-f-trace-r3` | Windows 2000 SP4, traced WKN51U | `c11977578f1b0ff1b3594eb0982df80c669522402d2b4e6a979f456eec435da9` |
| `fu13b-2000-g-default-r3` | Windows 2000 SP4, default WKN51U | `24d03ed2d49fe6bda2ce6f8abc39d5fbade9721fbe79ef5e7712d6959be50a11` |
| `fu13b-h-98se-r4` | Windows 98 Second Edition, WKN51R, USB instance 0002 | `e392d67937e43c7da77b0b26515d2b78c142133452edb63607c07b14a3ec0673` |
| `fu13b-h-me-r3` | Windows Me, WKN51R, USB instance 0001 | `e953f29dfda3f41b28fd6692ce1172b74047b9dd7dc5c07ef5fe0b157b25b418` |

All four queue terminal records show exit 0. The first two hashes
identify `result.json`, the last two `SUMMARY.json`. The queue logs
are named by job ID. The scratch capture `rig-round-results/<job-id>/`
holds the local 2000 and Me result files. The 98 SE result, debug log
and screenshot were read on the queue host.

### Windows 2000 SP4 WKN51U

Both legs passed 24 of 24 evidence checks with Realtek's XP miniport
`rtux86xp.sys` 5.23.0123.2018 and QEMU's simulated RTL8153. The
native-bind control reported a device problem and HOSTCTL adoption
succeeded. On disable the routed service stopped. On re-enable DHCP
and all eight pings passed. QEMU removed the adapter and reattached
it to the same UHCI port (port 1). The adapter was absent between
attaches. The same started devnode and running WKN51U service-image
path were recorded before unplug and after replug. DHCP renew and
all post-replug pings passed. Each leg had 17/17 replies at 65,500
bytes both before and after replug, and both fresh 1 MiB TFTP
downloads compared byte for byte with the source, one on each side
of the replug.

The trace showed both bulk pipe caps at 65,536 bytes and the interrupt
cap at 4,096. It logged a 49,152-byte bulk IN request and 84 bulk IN
dispatches returning `STATUS_PENDING` (0x00000103). The default image
emitted zero WKN51U trace markers.

This closes merged-image traffic, disable/enable and same-port
replug with traffic on UHCI for both builds. OHCI remains a separate
unread leg. Cross-port re-adoption, requests beyond the 64 KiB floor,
interrupt transfer at the reported cap and guest power-off were
unread here. Both guests requested shutdown and the host ended QEMU.

### Windows 98 SE and Me WKN51R

On each guest, the native PCnet control passed with 4/4 matched
gateway echo pairs and no requests on USB. Setup installed the
shared layer and enabled machine-wide NDIS 5.1 reporting. The
installed instrumented `WKWLTEST.SYS` matched the staged image's
SHA-256. HOSTCTL returned `ADOPT=0`, preserving the original
binding. After reboot the registry named the per-instance stub,
vendor image and companion. The absent per-adapter report value
left the machine-wide choice in effect. WKN51R called the mapped
image entry, which reported 5.1 and registered successfully. The
USB fixture started and passed 4/4 matched echo pairs on the
emulated USB network, with zero requests on PCnet.

Both runs recorded one measured replacement callback at 504 ms
after the serialized fixture armed `NdisSetTimerEx` for 60 seconds
and replaced it with a 500 ms arm. This reads pending-arm replacement
on Me as well as 98 SE. The probe logs only the first measured
replacement callback. A sustained timer or vendor PHYSTATUS polling
count on Me, native timer implementation comparison on Me, and the
combined owned-timer route remain unread.

The fixture called `USBD_CreateConfigurationRequestEx` through
WKN51R and got 65,536 bytes for bulk IN and OUT and 4,096 for
interrupt. It freed the synthetic request before submission. This
closes the routed constructor-wrapper check for that layout. The
echo traffic used the fixture's usual USB path. Submission of the
synthetic request, other constructor forms and layouts, and
Realtek's routed data path remain outside this reading.

Both debug logs showed the initial AC profile (1) and the fixture's
`AdapterShutdownHandler` on the requested restart, which the rig
recorded with exit 0. Live AC-to-battery and return notifications,
the routed VPOWERD-absent control, and suspend/resume remain
unread. The [VPOWERD readings](wkn51-vpowerd-readings.md) describe
the earlier shared-layer controls.

### Screens examined

- Windows 2000 trace, `screens__b2-w001-sig2k.png`: the desktop
  shows the Unsafe Removal of Device dialog naming the USB Ethernet
  test miniport. The serial, device, service and transfer logs
  establish the subsequent recovery.
- 98 SE, `gui-install-restart-1/levels-51-wpa-ticked.png`: Setup's
  Reported levels page shows NDIS 5.1 selected and the optional
  supplicant checked. This is the Setup selection screen. Adoption
  and routed traffic are evidenced by the later registry, debug and
  packet results.

### Image SHA-256

| Image or input | SHA-256 |
| --- | --- |
| Windows 2000 SP4 base `w2k-sp4.qcow2` | `40ef2c187851f1d9009c506867fb40553bf468224d0032982a45c32c39105851` |
| Windows 98 SE base `w98se-nonusb.qcow2` | `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9` |
| Windows Me base `winme-stock-base.qcow2` | `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2` |
| Windows 2000 QEMU 11.1.2 with RTL8153 model | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` |
| Stock QEMU for 98 SE and Me with PCnet and USB network devices | `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` |
| `WKN51.SYS`, both Windows 2000 packages | `e511e76add9be7557682d8a29169c7308c5654be727287b81aaa91278bf295f3` |
| `WKN51U.SYS`, trace | `8ee793131232cf40f8e93789e3f246d20be3085fbfc3c39c9bfd5434c450766f` |
| `WKN51U.SYS`, default | `e390077db0172f6834e67c002d58c112b73f19255b02dfc5d3fe1c6c11eb4695` |
| `rtux86xp.sys`, both Windows 2000 packages | `7b275fcdab26749fecb10cd3cfb483585c455ca659df1627a0e93e26098e8adc` |
| `WKN51R.SYS`, routed as `MR51.SYS` | `b8a19eb0aa9d989168fea52a6505b54a6fa7b76ed442aab8497e2f29d0141968` |
| Instrumented `WKWLTEST.SYS`, installed and carried | `71d5253551318a6c55d8d3e6170f4a6c8a2c6b69c6e48c57869987c5849d197d` |
| `WKWLTEST.SYS.W51.SYS` companion | `6901b5a414e376e4927753751089348ac6aa845d201e0cc5ba4a76a95f8f2929` |
| Routed jobs' original Setup kit ZIP | `c0f4d2da4532c3861d1c2b454a79e934d0fbbb1a5ed5feafaab3bd2421a70faa` |

The routed `accept/e9.log` SHA-256 is
`576194d2b66517ea919d55a4dfc42cacca33299121c0e7b830b21e0ac4487214`
on 98 SE and
`000801c73c5b1cf88e9afea12f32bcd58f5a6ea037e7b8052a801f7b5a112a24`
on Me.

## Image SHA-256 for groups A through E

Group A results record hashes read back from the guest overlays.
The KMDF and bridge input lists identify staged images. The shutdown
result identifies the base and package, and the PCI wrapper identifies
its package. The primary hashes follow. Per-path manifests retain the
full sets, including detectors, bridge fixtures and NDIS 5.1 images.

| Image | SHA-256 |
| --- | --- |
| Windows 98 SE base `w98se-nonusb.qcow2` | `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9` |
| Windows Me base `winme-stock-base.qcow2` | `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2` |
| Windows 95 OSR2 base `dos-win95-osr2.img` | `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50` |
| WKW120.VXD | `704a3fa26d8cf3766181517c4fe61cc97745f218f08226799e67c85964d6fde2` |
| WKW120.SYS | `65acee6d20658060611f1752d1ba0998c22b3bc226ffee483754b105e1866f53` |
| WKW1209.SYS | `751acd5a343869efdde463a2f7c69ba9783e810231227823278acb762d759ea7` |
| WKW69T.SYS | `d854e30d4f129186385c2e852cf02d69438d679372f1e9fab9f10ba158eb6220` |
| WKW69L.SYS | `aa92470b379b8f0b8864d95c7414447490eadee6cf05d89971d9fbac0b6e70a5` |
| WdfCoInstaller01009.dll | `7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77` |
| AX88179_178A.SYS | `7f8bdadd509b60e2146ba7f1f7c39ad5c7488e041e616a1e2af195e4551ca120` |
| WINWDM.386 | `f7df431b45ea8711dd3a4827cf05ce158e9cf01a3a34f41c45dcad8acc8f9111` |
| WKNDIS.SYS | `3804bb732b51d430587d5facb5fca76f649dc2167416c227e37b232d2a2eb09d` |
| WKNDIS6.SYS | `647efa247b1843b2dcaade053c02ff39aa8c7dc26f8991a366ad5e4e75c333da` |
| WKNDIS95.SYS | `38186067f490ff748d4a1648b382fc16aabeb66e323e15a80258cab0e25ae662` |
| E1G60I32.SYS | `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a` |
| BOOT98SE.IMG (98 SE and OSR2 legs) | `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` |
| KITCHK.EXE (shutdown legs) | `cd2dc3bb00e87509ebe77f729c0f7b78e60e8ce5cafc3a0a04d768e9c2998262` |
| Me boot image | `1320abddf0c76a664301afb6030becaa1ba8ada0f9354623d40654f5f65f88a4` |
| `WKWDFX.EXE` | `2c6696a1d88431cec1802abb359ac234c74f4443fb77f9ec3bdf18649b3317dd` |
| Staged `WDF01000.SYS` | `407284d3055dc11944d4ee7e4357e7cf9caf8ca40ca50633ab6fd4a82cb7eea6` |
| Staged `WDFLDR.SYS` | `d2d9b91438d5cc4915d1e24ae2727c9210153f48cc09339351744e465fd491fd` |
| `WWXPRR9.SYS` | `1b1bed88946eb93165b2236910eca690c522613b10b37c239c7fd9d388bd314f` |
| `WWXPRLK.SYS` | `ce9c746901b8006e6dde7781e0627eb23831b7ff21ee499e032af554bffdafde` |
| `WWXPRRM.SYS` | `5cdd928ebbdfcd5f39cb6710222ae183aa6b1d595def93a6b5f00fadd46fc5dc` |
| `WWXPRMC.SYS` | `6eb2fc075b4977945035f0e0f5747307db94bde054a43f4ccd95fb4a93ed7f57` |
| `WWXPRSI.SYS` | `60ea6d43d53454f49a7c8cf93e10a96b0123ceb83f421946735e2773952bd127` |
| `WWXPRSD.SYS` | `348622cb31b5c652934810331947585b9bd1f9603325760d0e5a9319028d2f57` |
