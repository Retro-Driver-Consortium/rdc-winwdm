# WDM 1.20 XP step 8

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Design record 0063](../design/0063-wdm-120-xp-standard.md) assigns
12 kernel pairs with 66 named imports across 33 distinct XP images.
The [capability matrix](wdm-120-surface/xp-step8-capabilities.csv)
checks that steps 1, 2 and 4 through 7 claimed none of these pairs.
Step 3 is a projection across the two surfaces and has no implementation
pairs.

## Providers

| Profiles, each | Portable exact | Native | Baseline-retained partial | Option-only partial | Held |
|---|---:|---:|---:|---:|---:|
| 95 retail, 95 OSR2 | 4 | 0 | 2 | 5 | 1 |
| NT 3.1, 3.50, 3.51, 4.0 | 1 | 11 | 0 | 0 | 0 |
| 98 FE, 98 SE, Me | 4 | 0 | 0 | 7 | 1 |
| 2000 RTM, SP1, SP3, SP4, adopted | 0 | 12 | 0 | 0 | 0 |

The portable exact services are `RtlCharToInteger`, `RtlCopyString`,
`RtlFindNextForwardRunClear` and `RtlLargeIntegerNegate`. The NT host
uses the portable bitmap routine and looks up the other eleven in
the native kernel first. The 2000 stubs leave all twelve on the
system route.

The 95 editions retain the original default `RtlUpcaseUnicodeChar`
and `RtlUpcaseUnicodeString` from the registry service table. Their
case mapping covers ASCII and Latin-1. The original audit called
these exact. Section 3.10's full case-table requirement makes them
baseline-retained partial. The same providers win with the option
enabled.

`RtlCompareString`, `RtlEqualString`, `RtlUpperChar` and
`RtlUpperString` fold ASCII on 95 and the 98 family.
`RtlPrefixUnicodeString` folds ASCII and Latin-1 there.
The 98-family option supplies both Unicode uppercase services with
that same case repertoire. These seven 98-family registrations are
marked XP-extra and option-only. The four exact registrations are
also XP-extra. The new detectors follow the previous detector
numbers. The interim 466-name level gate keeps its prior criteria.
An XP-compatible non-ASCII case source is owed on these systems
before the reduced rows can be promoted.

### Divide export

The XP DDK `ntddk.h` inline at line 3103 uses signed division and
remainder. The x86 XP kernel`s callable export performs unsigned
division and raises `STATUS_INTEGER_DIVIDE_BY_ZERO` for a zero
divisor. This was read with `objdump -p ntoskrnl.exe` to map the export
and `objdump -d --start-address=0x45bd79 --stop-address=0x45bdf2
ntoskrnl.exe` on the image with SHA-256
`e4efb6a6eb681d07c0ffff1ea60cfd9da92506ab2472fa1f5a91932c0a6c9ef2`.
The export returns the quotient in EDX:EAX and writes both remainder
halves only when the pointer is present. The exported ABI and the
signed inline give different results when an operand has its sign
bit set. The design calls for signed division. A maintainer decision
on which contract the missing callable import should follow is
requested. The callable import is held in both modes on retail and
OSR2 95 and the 98 family. NT 3.x, NT 4.0 and 2000 keep their
existing native binding.

The same XP image's exports at 0x53bd50, 0x4303f4, 0x43fcda,
0x48d545, 0x4a4f5b, 0x4b972e and 0x53b48d were read for conversion,
copy, negate, prefix, allocated uppercase, upper string and compare
respectively. The DDK declarations are listed in design section
7.10. The documented bitmap contract leaves the output position
unspecified when no run exists, and permits any IRQL with resident
buffers. [Microsoft bitmap contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlfindnextforwardrunclear)

## Import comparison

[Pair comparison](wdm-120-surface/xp-step8-comparison.csv) lists all
858 profile/import combinations. [XP-extra image comparison](wdm-120-surface/xp-step8-images.csv)
and [full modeled image comparison](wdm-120-surface/xp-step8-full.csv)
list 429 profile/image combinations each. The full comparison reads
the named import inventory used by the step 3 preflight, SHA-256
`254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c`.
It checks the 148 XP pairs and the 466-name floor. It verifies that
each original or immediately previous default-bound pair remains
default-bound, including pairs on images with other unresolved
imports. The original provider model is from step 3. The immediately
previous provider model overlays steps 1, 2 and 4 through 7 without
step 3`s parked projection.

Every profile has zero modeled default-load losses against both
baselines. `DRIVER/digiisdn.sys` and `DRIVER/rasirda.sys` gain full
default coverage within the modeled names on both 95 editions and
the three 98-family profiles. The other profiles show no full-image
default gain. Module dependencies, other imports and driver startup
require linked replay.

Run `src/qa/wdxp_step8_manifest.py` with `--imports IMPORTS.csv` to
verify the full comparison. Add `--nt-exports EXPORT_DIR` to check
the four NT catalogues against the host`s native-first source order.
The 2000 states use the checked-in export catalogues and stub
generator.

## Host checks

The x86 contract test reads the portable entry points with their
calling conventions. It covers counted copy and comparison across
embedded NULs, prefix versus equality, empty, odd and maximum byte
counts, truncation, buffer guards and allocator ownership. It reads
all bases, overflow wrap, invalid base without output change, both
halves of negate and a clear run across a word and the final valid
bit. Case tests include ASCII, Latin-1, and a Greek character outside
the reduced table. Both option states and divide refusal are checked,
including allocation and buffer sentinels. The WKW120 host test checks
the selected thunk targets. The VxD host test checks the published
registration set with the option off and on. Case mapping, length
updates, the negate carry, the option gate and the bitmap start were
altered independently and rejected by the tests.

## Build and guest readings owed

Build MSVC groups `vmm`, `host`, `w120`, `wkw120vxd` and `tests`. The
tests group needs the `nt` and `class` prerequisites if their
artifacts are absent. Check the resulting probe imports against their
allowlists. Rebuild the matching 2000 adoption stubs with `w120`.
No MSVC build or guest replay was run for this checkpoint.

| Guest profiles | Required positive markers | Refusals to judge |
|---|---|---|
| 95 retail, 95 OSR2 | `WWXPRTL: failures=0` and `WWXPUP: failures=0` with option off and on. `WWXPNLS: failures=0` with option on. Since record 0090, `WWXPDIV: failures=0` and `WWXPDVF: failures=0` with option off and on (the divide is WINWDM's, record 0094). | `WWXPNLS.SYS` with option off must report an unresolved new case-insensitive import. Refused loads must emit no probe marker. |
| NT 3.1, 3.50, 3.51, 4.0 hosted | `WWXPRTL: failures=0`, `WWXPNLS: failures=0` and `WWXPDIV: failures=0` with option off. | Check native divide and the optional remainder. |
| 98 FE, 98 SE, Me with supplement | `WWXPRTL: failures=0` with option off and on. `WWXPNLS: failures=0` and `WWXPUP: failures=0` with option on. Since record 0090, `WWXPDIV: failures=0` and `WWXPDVF: failures=0` with option off and on (the supplement's divide, its zero divisor raised through the system's `ExRaiseStatus`). | `WWXPNLS.SYS` and `WWXPUP.SYS` with option off must report an unresolved case import. Refused loads must emit no probe marker. |
| 2000 RTM, SP1, SP3, SP4, adopted | `WWXPRTL: failures=0`, `WWXPNLS: failures=0` and `WWXPDIV: failures=0` with option off and on. | Check the driver was adopted and that its relevant IAT addresses use native providers. |
| XP SP3 reference | `WWXPDIV: failures=0` and `WWXPDVF: failures=0` from the static kernel export. | The fault probe checks the zero-divisor status under an exception handler and an untouched remainder. |

On the 98 family also compare registered lookup addresses with the
IAT targets with both option settings. Replay the linked-image
default-load cohorts against both baselines to close the static
comparison. No USB, host-controller, NDIS or supplicant file change
is needed for the step 8 providers.
