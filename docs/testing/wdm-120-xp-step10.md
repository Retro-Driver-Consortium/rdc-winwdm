# WDM 1.20 XP step 10 checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This checkpoint covers design record 0063 step 10. Its 16 pairs
account for 146 XP image imports and occur in no earlier step's
capability matrix. The [capability matrix](wdm-120-surface/xp-step10-capabilities.csv)
also records the Windows 95 compatibility spelling
`hal.dll!KeNumberProcessors`. The XP inventory has no imports of that
spelling, so the image comparisons and counts cover the 16 audited
pairs. Native in the table below identifies a system entry whose
presence the inventory verifies. Native XP behavior still needs the guest
readings listed below. [Design record 0063](../design/0063-wdm-120-xp-standard.md).

| Profile, each | Exact project providers | Native | Baseline-retained partial | Held |
|---|---:|---:|---:|---:|
| 95 retail and OSR2 | 2 | 0 | 2 | 12 |
| NT 3.1 | 3 | 8 | 0 | 5 |
| NT 3.50 | 2 | 11 | 0 | 3 |
| NT 3.51 | 2 | 11 | 1 | 2 |
| NT 4.0 | 2 | 12 | 1 | 1 |
| 98 FE, 98 SE and Me | 1 | 2 | 1 | 12 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 0 | 15 | 1 | 0 |

This step adds zero option-only rows. Retained partial bindings
stay default with WdmApproximate off and on.

## Providers and outstanding contracts

- The bounded Se validator uses aligned, system-buffered self-relative
  descriptors with an owner. It checks SID and ACL bounds and rejects
  truncated ACEs. A null DACL and an empty DACL can each be structurally
  valid. The existing Rtl validators use their original checks. The
  VMM, NT 3.1 and 98-family supplement provide the bounded validator.
  NT 3.50 through 4.0 and 2000 keep their native validator.
  [Microsoft SeValidSecurityDescriptor contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-sevalidsecuritydescriptor).
- Native NT retains its security assignment and release pair and its
  token-backed SeAccessCheck. The 98 family retains its native
  assignment and release pair and holds access checks. Windows 95
  holds assignment, release and access checks. A hosted implementation
  needs subject/token semantics, inheritance and matching ownership
  for any descriptors it accepts.
- Windows 95 retains the setter that leaves the IRP and device
  reference count untouched, plus the logger that reports FALSE for
  delivery. A complete provider needs a verified route through the
  owning file system for device referrals, referenced lifetime
  across completion and teardown, and a session-aware hard-error
  route with thread suppression. NT retains native calls where the
  local kernel exports them. The remaining NT gaps and 98-family
  hard-error and verify calls are held. [Microsoft verify setter](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iosetharderrororverifydevice), [Microsoft thread hard-error mode](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iosetthreadharderrormode).
- VMM binds the address of its resident CCHAR processor-count cell
  for both ntoskrnl.exe and hal.dll in both option modes.
  Missing known VMM data imports stop the image before the diagnostic
  RUN path can call DriverEntry. The NT binder checks alignment,
  section bounds and readable, non-executable, non-discardable
  storage before accepting a native DATA export. Its two legacy
  address limits use different cells. The last user address is
  0x7ffeffff and the integer probe boundary is 0x7fff0000. NT uses
  native debugger, processor and OEM cells where the verified
  profiles export them. If the NT debugger byte is unavailable, the
  binder uses its resident FALSE byte as a baseline-retained partial
  binding. The verified profiles export the native debugger byte
  and retain their system classification. The 98-family MmHighestUserAddress DATA
  alias retains its 0x7fffffff value as a partial binding. Other
  95 and 98-family address cells stay held pending an enforced
  address domain and native probe evidence. The 98-family count,
  debugger and OEM cells also need verified native sources.
- The 2000 adoption stub takes typed native DATA imports from
  the name set common to all four catalogues. Its static IAT
  binding uses the live cell, including the HAL table object's
  address. The NT 3.51 and 4.0 sample tables are version 1, and
  a Windows 2000 sample table is version 2. The XP sample is
  version 3. The older tables retain their baseline binding.
  Full slot layouts and contracts remain owed across the older
  kernels. The checked NT sample exports for the other native
  cells are in data sections. Runtime section and address checks
  belong to the linked guest readings.

## Default import comparison

The [pair comparison](wdm-120-surface/xp-step10-comparison.csv)
has 1,898 profile/import rows. The
[XP-only image comparison](wdm-120-surface/xp-step10-images.csv)
and [full inventory comparison](wdm-120-surface/xp-step10-full.csv)
each have 1,040 affected profile/image rows. The full run used the
named inventory whose SHA-256 is
254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c.

The comparison preserves every default binding from the pre-step-1
baseline and the immediate pre-step-10 baseline. It overlays the
earlier capability matrices and checks each audited image's imports
in both the 148 XP-pair surface and the 466-name floor, including
previously unresolved images. Counts below are for the 80 affected
images per profile. Every profile has zero modeled default losses
against both baselines. Other modules, linked-image load and driver
startup require separate readings.

| Profile, each | Original / previous / current default-bound | Current with option |
|---|---:|---:|
| 95 retail and OSR2 | 19 / 19 / 19 | 20 |
| NT 3.1 | 34 / 34 / 34 | 34 |
| NT 3.50 | 38 / 40 / 40 | 40 |
| NT 3.51 | 45 / 47 / 47 | 47 |
| NT 4.0 | 51 / 54 / 54 | 58 |
| 98 FE, 98 SE and Me | 0 / 0 / 0 | 1 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 49 / 55 / 55 | 66 |

Run the comparison with
`python3 -B src/qa/wdxp_step10_manifest.py --imports IMPORTS.csv --nt-exports EXPORT_DIR`.
The optional NT export directory has the four folders described by
`src/qa/host_resolve.py`.

## Host checks

The portable fixture checks a valid owner and null/empty DACLs,
absolute form refusal, short buffers, invalid offsets and truncated
ACEs. The supplement fixture calls its selected validator target.
The verify fixture checks IRP status and information after attempts
to set, replace and clear the referral, and checks for leaked object
references. The informational provider fixture checks delivery failure
and the debug text both with a string and with NULL. The NT linker
fixture checks the IAT slot addresses, distinct typed storage, the
exact probe boundary and named refusal with no data-slot write.
The resolver fixture checks native debugger precedence, the resident
FALSE byte on a native lookup miss, and both VMM processor-count
spellings. It also checks that the other six known data names are
held by the VMM for both modules. The adoption fixture checks the
native cell addresses and visible changes to live byte cells. The four alterations catch an accepted
malformed deny ACE, a leaked verify device reference, an IAT slot
shifted by four bytes and the restored 0x7ffeffff probe boundary.

WSL make check exited zero. Its host readings included 453 portable
runtime checks, 99 VMM object checks, 124 VMM I/O manager checks,
958 supplement checks and 224 adoption stub checks. The x86 IAT
fixture dereferenced the actual cells. All four alterations were
caught. The text and list checks passed.

## Build and guest readings owed

Build MSVC groups `vmm`, `host`, `w120`, `wkw120vxd`,
`w120stub` and `tests`. The tests group needs `nt` and
`class` first. Build `w32` if the loader tools are absent.
Check the linked import allowlists and disassemble the typed probe
operands to confirm the IAT indirections. MSVC and guest execution
remain with the orchestrator.

Each positive probe must print one line with its uppercase image
stem followed by `: failures=0`. Run positive and refused cases
with the option off and on. Use the ordinary refusal path for
held routines and both ordinary and diagnostic RUN for held
95 data. Require the named import failure and no probe marker.
Use `wdxp_step10_judge.py PROBE LOG [--unresolved NAME]` for logs
with the named unresolved diagnostic.

| Guests | Positive probes | Named refusal probes |
|---|---|---|
| 95 retail and OSR2 | WWXPSEC, WWXPCPU, WWXPVFY, and since record 0090 WWXPHRD and WWXPHEV | WWXPADR on an address-limit data cell, WWXPVDV on IoSetDeviceToVerify |
| NT 3.1 hosted | WWXPSEC, WWXPCPU, WWXPADR | WWXPVDV on IoGetDeviceToVerify, WWXPHRD on IoSetThreadHardErrorMode, WWXPSYS on MmSystemRangeStart |
| NT 3.50 and 3.51 hosted | WWXPSEC, WWXPCPU, WWXPADR, WWXPVDV | WWXPHRD on IoSetThreadHardErrorMode, WWXPSYS on MmSystemRangeStart |
| NT 4.0 hosted | WWXPSEC, WWXPCPU, WWXPADR, WWXPVDV, WWXPHRD | WWXPSYS on MmSystemRangeStart |
| 98 FE, 98 SE and Me with supplement | WWXPSEC | WWXPCPU on KeNumberProcessors, WWXPADR on MmUserProbeAddress, WWXPVDV on IoGetDeviceToVerify, WWXPHRD on IoSetThreadHardErrorMode |
| 2000 RTM, SP1, SP3 and SP4, adopted | WWXPSEC, WWXPCPU, WWXPADR, WWXPVDV, WWXPHRD, WWXPSYS | Use single-import negative controls with the corresponding provider removed in an altered test image |

On 95 retail and OSR2, also run a WWXPCPU variant whose typed
KeNumberProcessors import names hal.dll. Require the same single
WWXPCPU success marker in both option modes. On hosted NT, use a
single-import debugger-byte probe and read its IAT when the native
lookup succeeds and when a controlled fixture makes it miss.
Require the native cell address in the first case and a stable
FALSE byte in the second.

Run address probes with the standard x86 split. Read the 98-family
highest address separately and confirm static registration and lookup
use the same DATA address. On NT and 2000 compare bound cells with
native addresses, change debugger state and compare SBCS and DBCS
OEM configurations. Confirm the live HAL table version before
reading individual slots.

The native security and hard-error readings still need a controlled
guest fixture for deny/allow order, generic mapping, privilege and
impersonation, inherited assignment, allocation failure, one
deassignment per allocation, native hard-error IRP completion and
device removal during verify. Replay the affected linked driver
cohort on every profile against both baselines. Requests for the
out-of-scope builds are to replay the affected linked USB,
host-controller and NDIS consumers from the comparison on their
applicable profiles. No changes to those consumers or the supplicant
are required by this checkpoint.
