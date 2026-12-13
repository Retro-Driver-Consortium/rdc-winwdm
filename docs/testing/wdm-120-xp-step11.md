# WDM 1.20 XP step 11 checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The capability matrix accounts for the 23 kernel pairs and 72 image
imports in sections 3.8 and 3.9. The script checks that no pair occurs
in the earlier step matrices. This is a host-checked checkpoint.
Linked images, native behavior and driver startup still need guest
readings. [Design record 0063](../design/0063-wdm-120-xp-standard.md).
[Capability matrix](wdm-120-surface/xp-step11-capabilities.csv).

| Profile, each | Exact project path | Native | Retained partial | Opt-in partial | Held |
|---|---:|---:|---:|---:|---:|
| 95 retail and OSR2 | 0 | 0 | 1 | 4 | 18 |
| NT 3.1 and 3.50 | 0 | 4 | 5 | 2 | 12 |
| NT 3.51 | 0 | 6 | 5 | 0 | 12 |
| NT 4.0 | 0 | 7 | 4 | 0 | 12 |
| 98 FE, 98 SE and Me | 1 | 2 | 0 | 0 | 20 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 1 | 12 | 0 | 0 | 10 |

On Windows 95, ZwOpenFile takes the existing file worker's FILE_OPEN
path with the caller's access, read/write sharing, and synchronous
nonalert, non-directory or write-through options, as applicable. It
refuses unsupported flags and security descriptors. IFSMgr supplies DOS
path lookup and file sharing. The hosted I/O manager supplies its own
device and relative file handle paths. A wait requires a WINWDM thread
at PASSIVE_LEVEL. The 98-family supplement uses NTKERN's ZwCreateFile
with FILE_OPEN, using the native object attributes, status block and
handle directly. NT continues to use its own ZwOpenFile.
[Microsoft ZwOpenFile contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwopenfile).

The 95 raises require an installed WINWDM SEH segment and the option.
The dispatcher raises the corresponding noncontinuable status over the
owned x86 chain. NT 3.1 and 3.50 take the opt-in fallback only after
native ExRaiseStatus resolves. Native raises have precedence on NT 3.51
and 4.0. The fallback's captured address and VMM dispatch through foreign
frames still need qualification. The other system raises remain native.
[Microsoft ExRaiseAccessViolation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-exraiseaccessviolation).
[Microsoft IRQL requirements](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/wdm-irqlexpassive).

At the Step 11 checkpoint, the 95 vDbgPrintEx used a fixed error-bit
mask, a 255-character formatter and a zero return. DbgPrintEx on 95
emitted unfiltered output, and the NT fallback had no component masks.
Record 0108 subsequently gave Windows 95, the NT host and the 98-family
supplement the shared component filter and 512-byte formatting. NT
4.0 and adopted 2000 have native break status.
[Microsoft debug filter rules](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/reading-and-filtering-debugging-messages).

On adopted 2000, IoVolumeDeviceToDosName resolves through the supplement
to the native RtlVolumeDeviceToDosName when the Io spelling is absent.
Microsoft documents identical status and pool-buffer ownership, and
the same function address serves both spellings in that case. Runtime
lookup and static binding use the same alias. The four checked 2000 HAL
catalogues also export IoReadPartitionTable and
IoSetPartitionInformation. The adopted kernel lookup searches HAL as
well, so the after matrix identifies those routes as native. The audit
baseline column remains as recorded in section 7.8.
[Microsoft RtlVolumeDeviceToDosName contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-rtlvolumedevicetodosname).
[Microsoft IoVolumeDeviceToDosName ownership](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iovolumedevicetodosname).
[Microsoft kernel and HAL lookup contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/content/wdm/nf-wdm-mmgetsystemroutineaddress).

## Default comparison

The comparison includes 936 pair/import rows and 546 profile/image rows
in each image CSV. The full image comparison uses the original inventory
with SHA-256
254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c
and both the 148 XP pairs and the 466-name floor. The checker tests all
614 pairs before evaluating image imports. In each profile, every pair
that default-bound in either baseline still default-binds. For each
image either baseline could bind, every required import in the modeled
surfaces is therefore still available by default.

| Profile, each | Original / pre-step / current default-bound out of 42 | Current with option |
|---|---:|---:|
| 95 retail and OSR2 | 0 / 0 / 0 | 3 |
| NT 3.1 | 8 / 8 / 8 | 11 |
| NT 3.50 | 9 / 10 / 10 | 13 |
| NT 3.51 | 13 / 14 / 14 | 15 |
| NT 4.0 | 18 / 19 / 19 | 21 |
| 98 FE | 0 / 0 / 3 | 3 |
| 98 SE and Me | 0 / 0 / 2 | 2 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 15 / 21 / 22 | 29 |

Use `python3 -B src/qa/wdxp_step11_manifest.py --imports IMPORTS.csv
--nt-exports EXPORT_DIR`. The export directory has the four NT folders
described by `src/qa/host_resolve.py`.
[Pair comparison](wdm-120-surface/xp-step11-comparison.csv).
[XP image comparison](wdm-120-surface/xp-step11-images.csv).
[Full image comparison](wdm-120-surface/xp-step11-full.csv).

## Checks and readings

Host cases read FILE_OPEN and no-create behavior, the status block,
access and sharing, a close, rejected object options and IRQL, the two
noncontinuable raises, and debugger mask, varargs and truncation. The
2000 fixtures check alias identity, status and buffer ownership, and
refusal of held disk names without allocation in both modes. The
alterations change the open disposition, volume alias, exception
status and debugger filter in copied sources.

WSL make check passed. The Step 11 readings included 592 VMM file
checks, 104 VMM object checks, 39 SEH dispatcher checks, 970 supplement
checks and 248 adoption stub checks. The four alterations were caught.
The text and list checks passed.

Build MSVC groups `vmm`, `host`, `w120`, `wkw120vxd`,
`w120stub` and `tests`. The tests group needs `nt` and
`class` first. Build `w32` if the loading tools are absent. Run
the generated supplement export and image import checks on the linked
outputs.

Each positive probe emits one `IMAGE: failures=0` marker. Judge each
reading with `wdxp_step11_judge.py IMAGE LOG`. For a refusal pass
`--unresolved NAME` and require a named diagnostic with no marker.
Use a resident PnP load on 95 for the file and compiled SEH probes, so
DriverEntry runs on the scheduler and its own SEH chain. Use the normal
refusal path with the option off.

With default debug masks, WWXPDBG expects returns of 1, 0 and 1
for component 77 at levels 0, 1 and 33. The judge requires one
`WWXPDBG legacy 7` line, one `WWXPDBG error 2a` line and zero
`WWXPDBG filtered 9` lines for either debug log option. This checks
the native XP SP3 x86 WWXPDBR reference behavior with no attached
kernel debugger. On 98 FE, 98 SE and Me, run the updated WWXPDBG
through the supplement when both extended print bindings are active
and capture its debugger sink. Those readings are owed, as are new
WWXPDBG readings on 95 and the NT hosts. Read the 2000 adoption
DbgPrintEx fallback separately with its fixed error-bit filter. The
native XP ID 95, 0xffffffff and plain DbgPrint comparisons are owed
under record 0108, along with named-mask and debugger-attached returns.

| Profiles | Positive probes | Refusals |
|---|---|---|
| 95 retail and OSR2 | WWXPDBG in both modes (record 0090 binds `vDbgPrintEx` without the option); WWXPFIL and WWXPSEH with option on. Judge the debugger log with `--debug vmm`. | With option off, WWXPFIL on ZwOpenFile and WWXPSEH on either raise. In both modes, WWXPDSX on IoReadPartitionTableEx. |
| NT 3.1 and 3.50 | WWXPFIL, WWXPDSK and WWXPDBG in both modes. Judge the debugger log with `--debug nt-host`. WWXPSEH with option on. | WWXPSEH on either raise with option off, and WWXPDSX in both modes. |
| NT 3.51 and 4.0 | WWXPFIL, WWXPDSK, WWXPDBG and WWXPSEH in both modes. Judge the debugger log with `--debug nt-host`. | WWXPDSX in both modes. |
| 98 FE, 98 SE and Me | WWXPFIL and WWXPSEH in both modes. Use WWXPDBG with both record 0108 bindings active. | WWXPDSX in both modes. WWXPDBG was a refusal at the Step 11 checkpoint. |
| 2000 RTM, SP1, SP3 and SP4, adopted | WWXPFIL, WWXPSEH, WWXPDSK and WWXPVOL in both modes. | WWXPDSX and WWXPDBG in both modes. |

Stage the two bytes OK in C:\XP11FILE.TXT and leave C:\XP11MISS.TXT
absent. The file probe requests eight bytes so that the status block
has to report the short read. For WWXPDSK attach a disposable second
disk with 512-byte logical sectors and one recognized primary MBR
partition starting at LBA 63 and spanning 8192 sectors. The probe
reads the layout and frees the returned pool. WWXPVOL uses the storage
volume behind C: and frees both returned buffers.

## Remaining work

The held disk reads still need a bounded sector transport and native
layout ownership, including extended MBR traversal, GPT header and
entry CRCs, short media and overflow. A CRC alteration remains owed.
The disk mutators and boot/system partition setters need the real
disk or mount owner's locking, invalidation and boot-state semantics.
Other volume aliases need actual mount resolution. Stack walks need
live bounds and x86 frame qualification. The baseline break and control
shims need live debugger qualification. Native disk mutation, boot
information, stack and debugger-control contracts also need dedicated
guest assertions beyond the probes above.

Any storage transport or mock needed in an out-of-scope USB or
host-controller file is a request for that file's lane. This checkpoint
uses the existing file worker and native disk and volume routes.
