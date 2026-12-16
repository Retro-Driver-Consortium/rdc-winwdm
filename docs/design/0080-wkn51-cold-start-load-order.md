# 0080 - Publish the NDIS.SYS table before NDIS registers its devloader

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Early publication is the shipped default (maintainers). The appy-time retry this record first proposed was built, read and removed; see "The retry that was removed". Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## The failure

The cold-start readings in [the NDIS host test record](../testing/ndis-host.md#27-cold-start-with-an-installed-usb-miniport)
show the installed USB network adapter with Problem 02
(`CM_PROB_DEVLOADER_FAILED`) and no miniport initialization on Windows 98
Second Edition and Me (and, with a different rig problem on top, First
Edition). A hot plug after a clean boot works. CM_SETUP_DOWNLOAD
returned CR_SUCCESS for the adapter without any miniport loader output,
so a request to CONFIGMG did not recover the devnode. Problem 02 names a
failed devloader and not the loader error.

A single reading of the First Edition NDIS.VXD init code found the
NDIS.SYS and TCPIP.SYS table adds followed by
_CONFIGMG_Register_DevLoader with the NDIS DDB. The Windows 95 DDK
PNP.DOC describes registration making nodes waiting for that devloader
eligible for PNP_NEW_DEVNODE. The Second Edition and Me readings in
section 25 of the test record show the table adds during NDIS Device_Init.
WKN51 published its own table at its Device_Init, after that registration,
so the first devloader attempt for the cold-start adapter ran before the
NDIS 5.1 layer existed and failed on the missing import. The failure
then stays in the system's per-devnode state, since NTKERN and the PE
loader leave no failed image or driver object behind.

## Early publication

Hook CONFIGMG service 32h (_CONFIGMG_Register_DevLoader) at
Sys_Critical_Init when early publication is enabled or LoaderTrace is 1.
CONFIGMG.H declares the two cdecl arguments (PVMMDDB, ULONG). The pre-call
observer reads the DDB passed by the caller. With LoaderTrace it logs the
eight-byte DDB name, with trailing padding removed. With early
publication enabled it matches device ID 0028h and name NDIS before
running the existing detector and publication pass, then chains. The
thunk tail-chains to the previous handler with the original stack,
registers and flags. At Device_Init the early path is disabled and the
observer is unhooked unless tracing is active. A failed unhook leaves the
chain intact. The registration observer's install window is
Sys_Critical_Init.

Early publication is on by default (maintainers). Setup leaves
EarlyPublish unset. A successful Sys_Critical_Init read of EarlyPublish
as REG_DWORD 0 under the WKN51 service key disables early publication for
guest comparisons. A missing value, an unreadable value, another type or
a nonzero DWORD leaves it enabled. The pass is guarded during execution
and after a successful registration. If it never publishes, Device_Init
attempts the normal pass, and the publication log names the path
(`registered ndis.sys via Register_DevLoader` or `via Device_Init`).

The early pass assumes the native NDIS export tables and the existing
VMM and PE loader services are usable when NDIS registers its DDB.
Detectors bind and release images. The normal library initialization
sets up its own state, including the native lookup callback and spin
lock, without new calls into NDIS. Power callback initialization stays
at Device_Init. The first devloader dispatch may call native NDIS through
the miniport as it would for any native miniport at that point.

Section 12 of the test record shows that at order 16210000h, before
CONFIGMG's 16400000h, an independent test export table is accepted but
the native NDIS detector fails with PELDR_ERR_IMAGE_UNDEFINEDDLL (-12).
Publishing at the registration call, after NDIS has added its own tables,
avoids that: the detectors run inside NDIS's window, not before it.

## Optional PE loader trace

Set the REG_DWORD LoaderTrace to 1 under
HKLM\System\CurrentControlSet\Services\VxD\WKN51 before boot. Setup writes
0 and the installer-less rig writes 1 with --loader-trace. A missing
value, an invalid value or a failed registry read leaves tracing off
(the shipped default). It is read with FullLookupProbe in
Sys_Critical_Init, and the Device_Init read is used if the early read did
not enable it. An enabled observer stays resident through later device
plugs.

Hook the Windows 98 SE DDK VXDLDR.H service entries _PELDR_LoadModule
(07h, three arguments), _PELDR_LoadModuleEx (11h, four arguments),
_PELDR_LoadModule2 (12h, eight arguments) and _PELDR_GetProcAddress
(0Bh, three arguments). The LoadModule2 entry is the one observed in
NTKERN (record 0044, section 2). Use the service table ordinal and the
eight-argument prototype: the DDK's inline body's call names LoadModuleEx.
Use VMM.INC Hook_Device_Service and its HOOK_PROC header, as the
AddExportTable observer does. Keep the chain slots and thunks in the
single resident code object. The post-call hook calls the previous handler
once with a copy of the original argument frame on the same stack and
with the entry registers and flags restored. Save the returned registers
and flags around observation, and return with the caller's arguments
untouched. Each service has its own chain slot.

Emit the image path and the returned status through WkW120Debug after each
load. On undefined import (-9) and undefined DLL (-12), read the
corresponding LoadModule2 output buffer within its supplied size. The
older load services have no name output. Log zero returns from the public
GetProcAddress entry with its handle and name argument. This sees service
calls; the DDK exposes no separate hookable entry for the PE loader's
internal import resolver. Keep reads bounded and check page presence
while copying into resident-stack buffers.

## The retry that was removed

The first two builds (`359ae49c` and `1d00c314`) kept the publication
order and, after a `Device_Init` publication, queued one appy-time pass
through _CONFIGMG_Call_At_Appy_Time. For each live Net-class devnode with
DN_HAS_PROBLEM and CM_PROB_DEVLOADER_FAILED and a nonempty `NTMPDriver`
string, version 1 called _CONFIGMG_Setup_DevNode with
CM_SETUP_DEVNODE_READY, and version 2 added a parent
_CONFIGMG_Reenumerate_DevNode (CM_REENUMERATE_NORMAL) if the status still
showed Problem 02. The Windows 98 SE cold-start readings of both (jobs
`wkn51l-n51nat-98se-r8` and `-r9`) logged both stages and "Problem 02
still present: yes" after each, and a replug in the failed cold start did
not load the miniport either; Me (`wkn51l-n51nat-me-r9`) failed the same
way. The retry therefore never recovered a devnode once the first
devloader attempt had failed, and it is removed from the product: the
appy-time pass, the Init_Complete queueing, and the CONFIGMG slots only it
used (Setup_DevNode, Reenumerate_DevNode, Get_DevNode_Key and
Call_At_Appy_Time) are gone, while Read_Registry_Value stays (the Net
devnode check still reads with it), and the import
allowlist `scripts/imports/wkn51.vxd.allow` lists only the services still
called. Init_Complete now only dispatches the probe diagnostics. The
Device_Init fallback publication stays.

With `FullLookupProbe` 1 and `FullLookupApply` 1 (a valid opt-in) early publication is off: the apply step needs the Device_Init reading of the captured NDIS.SYS table (`wkw120vxd_probe.c`, `earlyEnabled = early && !captureApply`), so the cold-start fix does not apply in that mode and the cold start there behaves as the `EarlyPublish` 0 legs did.

## Guest readings

All single QEMU readings, with the same rig (`E:/rdc-usb-scratch/wkn51l/rig`,
wrappers `run-leg.ps1` and `run-fe.ps1`).

The A/B on one build (`ee9b118d`, `WKN51.VXD` SHA-256
`e455516e3353796c11b5064fb0f7bf2873458c28682e53455fc77c354e77202c`), with
`--loader-trace`, early publication on against `EarlyPublish` 0:

| Job | System | Early publish | Result |
|---|---|---|---|
| `wkn51l-e2-se-on` | 98 SE | on | PASS, cold start: USB started, DHCP 10.0.2.15, 4 pings |
| `wkn51l-e2-se-off` | 98 SE | 0 | FAIL `cold_dhcp`, `cold_ping` |
| `wkn51l-e2-me-on` | Me | on | PASS, cold start passed |
| `wkn51l-e2-me-off` | Me | 0 | FAIL `cold_usb_started`, `cold_dhcp`, `cold_ping` |
| `wkn51l-e2-fe-on`, `-fe-off` | 98 FE | on, 0 | both FAIL, exit 1 after about 5.4 h (19,555 s and 19,670 s), and do not discriminate: in the first start the fixture never started in either leg (`fe_version`, `registered`, `usb_started` fail); the debug console shows `registered ndis.sys via Register_DevLoader` with early publication and `via Device_Init` with `EarlyPublish` 0, and no miniport initialization in either. These two legs differ from the final-build leg below by `--loader-trace` (which also sets `FullLookupProbe`) on First Edition; the cause was not found and the legs are not read further |

So early publication is the cause and the cure on Second Edition and Me.

The final build (this record's removal of the retry, with the dev merge;
`WKN51.VXD` SHA-256
`0db7aec2814c71eb872bd8714d2a4c4d7ac97f2d8eb0e1ad5f358c738a8da68f`, no
loader trace): `wkn51l-fin-se` (98 SE, box 2, 1440 s) and `wkn51l-fin-me-b2` (Me, box 2, 1298 s) both PASS overall: layer_registered, library_selected, version_import, usb_started, dhcp (10.0.2.15), ping (4 replies), shutdown_handler, cold_usb_started, cold_dhcp, cold_ping and clean_power_off pass. The check `info_replug` carries no verdict (the rig, `wkn51n_rig.py`, records None for it and its printer prints None as FAIL, so the log shows FAIL and the run is still PASS overall); its figures show the replug worked on both: 4 ping replies and the fixture's USB start counted 2 times in the cold start, against 0 replies and 0 starts before the fix (`wkn51l-n51nat-98se-r9`, `wkn51l-n51nat-me-r9`, `wkn51l-e2-me-off`). First Edition final-build leg `wkn51l-fin-fe` (box 3, 4001 s): FAIL overall, but the cold start loads the miniport: `provider_selected`, `ndis_published`, `fe_version`, `registered`, `control_registered`, `usb_started`, `cold_usb_started` and `cold_probe` PASS. Every traffic gate fails (`dhcp` 0 frames, `traffic_both_ways`, `cold_traffic` 0 replies) and the guest holds 169.254.18.118; this is the First Edition rig problem below, not the cold-start load. The fixture read `AutoJoin 00000000` in the first start (the rig sets the class-key AutoJoin to 5 after the install) and `AutoJoin 00000005` in the cold start, and the cold start still passed no frames, so AutoJoin is not the whole cause and the First Edition traffic problem stays open as a rig or fixture issue

## Known diagnostic limitation

With `FullLookupProbe` 1 and Apply off, early publication runs while the
AddExportTable probe hook is still live, so the probe records WKN51's own
`ndis.sys` table among the native ones (`wkw120vxd_probe.c`,
`WkN51ProbeObserve`; seen in the `wkn51l-e2-se-on` debug console,
`debugcon-b3.log`). It affects the probe's diagnostic output only, not
publication. Suggested fix, not made here: skip observation while
`wkN51Publishing` is set. Open follow-up.

## Not known

Whether early publication behaves the same on real hardware (emulator
only); whether First Edition's traffic gates pass with the first devloader
attempt now succeeding (see issue 0006 and the test record for the rig
problem there).
