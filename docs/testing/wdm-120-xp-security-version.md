# XP object security, system version and kernel data

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Object security

The XP DDK 5.1.2600.1106 x86 ntddk.h gives the three- and two-argument
stdcall signatures. Microsoft Learn's ObGetObjectSecurity page describes
the read-only result and the paired release. The XP SP3 x86
ntoskrnl.exe 5.1.2600.5512, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf,
was inspected with objdump. ObGetObjectSecurity (RVA 0x8ec2e) reaches
the common query at RVA 0x15286f. For a descriptor managed by the
object manager it returns a referenced pointer and clears MemoryAllocated.
This path returns success and the same clear flag when the descriptor
is absent. The other path allocates a paged buffer and sets
MemoryAllocated. ObReleaseObjectSecurity (RVA 0x8ed1a) does nothing
for NULL, frees an allocated buffer and dereferences a borrowed
descriptor.

98 SE and Me get the absent-descriptor answer by default when the
VxD detects that the native names are absent. No 9x
object has a descriptor. For NT 3.51 the handle query takes a paged
copy and returns MemoryAllocated TRUE. Callers must treat the copy
as read-only. A native no-descriptor result gives success, NULL and
FALSE. The release frees the copy. Class C remains for the borrowed
case on NT 3.51. The available handle query cannot obtain or hold
the object manager's descriptor reference. On NT 3.1 and 3.50 the
whole pair is class C. Those kernels lack the handle security query
and an object-manager descriptor export.

## Version, identity and data

XP's PsGetVersion at RVA 0x67982 checks each output independently,
copies a UNICODE_STRING header and returns the checked-build flag.
The 9x forms follow this interface and return FALSE, an empty CSD
and the installed system's version. The OS identity values come
from the system's CurrentVersion key, which Setup also reads to
select the supplement. See Microsoft KB 158238 for the version
numbers and the Novell AppNotes item "I'd like some mechanism to
tell what version of Windows 95 my clients are using" for the
VersionNumber and SubVersionNumber value forms. The tested baseline
answers are 4.0.950, 4.0.1111, 4.3.1212, 4.3.1214, 4.10.2222 and 4.90.3000.

The NT 3.1 host reads the operating system's ProductOptions
ProductType once during startup. WinNT selects FALSE. LanmanNT and
ServerNT select TRUE. Missing or malformed identity data leaves the
shim unavailable. Later NT systems resolve their native export.

Windows 95 and Windows 98 DDK VMM.H define MAXSHAREDLADDR as
BFFFFFFFh and MINSYSTEMLADDR as C0000000h. The shared arena is
accessible to applications. MmHighestUserAddress on 98 SE and Me
ends at BFFFFFFFh. MmSystemRangeStart and the exclusive
MmUserProbeAddress boundary are C0000000h on 95, 98 SE and Me.
The exports bind to data cells. ProbeForRead and ProbeForWrite in
the 95 host share the same upper boundary. Windows 95 and Windows
98 DDK VMM.H and DEBUG.INC document Test_Debug_Installed and its
zero flag. The Windows 95 DDK KERNEL.DOC describes Debug_Query
(DEBUG_QUERY in VMM.H) as a directed debugger command. It also
distinguishes Test_Debug_Installed from use of a debug VMM build.
KdDebuggerEnabled publishes a BOOLEAN snapshot of debugger
installation. The 95 loader samples on its first resolution and
WKW120.VXD samples before registering the supplement. An already
bound import reads that cell directly. VMM exposes no independent
XP-style kernel-debug enable state or notification of later changes.
A second lookup or periodic polling cannot supply the missing state.
XP distinguishes enablement from debugger attachment, so the
installation snapshot is class C for the missing semantics.
[Microsoft debugger state variables](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/determining-if-a-debugger-is-attached)

## Host checks

The WSL check target exercises nullable version outputs, descriptor
and allocation flags, the null release, NT query and worker failures
and cleanup, 95 and 98-family version registry success and refusals,
NT product strings, the 9x data cells and the loader's availability
checks. The linked WKW120.SYS check reads the export addresses,
widths, sections and initial values.

The full make -C src check run under WSL exited with status 0.
The version registry test passed. The host kernel's pure checks passed
1269 checks and WKW120.SYS passed 2271 checks. MSVC 6 compiled the
changed WDMHOST sources and linked the supplement and VMM images.
The import audit passed all 11 selected images with the proposed
allowlist changes applied to scratch copies. Guest reads on these
systems are owed.
