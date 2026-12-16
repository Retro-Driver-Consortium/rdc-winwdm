# 0135 - Automatic Route B adoption on Windows 98 SE and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by the maintainers. NetDi guest timing readings are pending. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## Scope and callback

Extend the manual adoption in record 0119 with a scoped installer for
converted Net packages on Windows 98 SE and Me. The package uses
`Ndi\NdiInstaller` to name `WKN6ADPT.DLL,WkN6AdoptNdi` and
`Ndi\WkN6Adopt` to carry the selected x86 image's SHA-256 as 64 hex
characters. These values belong to the package-installed class key.

The Win16 callback forwards normal handling to `DefNdiProc`. After a
successful native install, use `NdiGetDeviceInfo` and the concrete Enum
instance's `Driver` link to identify the callback's `Net\NNNN` key.
Check the selected INF, model and metadata on that key. Pass the four
digits, the bounded vendor SYS leaf and the digest to a shared Win32
transaction using a synchronous documented thunk. Return native errors
and transaction failures to NetDi. When `HKLM\Software\WINWDM` value
`Ndis6AdoptTrace` is the string `1`, the callback writes a rolling
`WKN6ADPT.LOG` in the Windows directory. Each entry has the NetDi message,
device node, tick count and stage. Tracing is off by default. The
Win16 `WKN6ADPT.DLL` resolves the Net number and invokes `WKN6A32.DLL`
from `SYSTEM\WKN51` through the Generic Thunk functions. The Windows 98 DDK's
`INC16/NETDI.H`, `INC16/SETUPX.H`, VPACKET INF and MYNDI sample give
the registration, callback and device-query interfaces. PCI and USB
guest readings on both systems must establish callback dispatch, thunk
availability, file and class-key timing, and the first native load.

Acceptance requires at most the one normal install restart of Found New Hardware and no ADDITIONAL restart, user command or interactive repair for adoption.

The optional WKN51 component on these two systems places both DLLs
beside the template and HOSTCTL in `SYSTEM\WKN51`. It also places a copy
of the Win16 callback in `SYSTEM` for NetDi's basename lookup. Setup
records each placed DLL's file identity. It refuses to replace an
existing file and removes a recorded DLL only when its identity still
matches and the Route B removal scan permits it.

## Caller stack

The callback runs on its caller's 16-bit stack. In the first Windows
98 SE emulator reading with the old design and an 8 KB caller stack,
the probe scanned the painted stack upward from the floor and saw at
most 118 bytes left above it. The later split probe also compared bytes
below the floor. It found that the removal's helper call changed 118
bytes below the floor, reaching as far as 450 bytes below it. The stack
overflowed below the range the first probe could see.
In the r10 readings with the 8 KB Win16 caller, Me displayed
"E0cm16 has caused an error in KRNL386.EXE". On 98 SE the removal call
returned failure (exit 2) after the callback had returned success.
The native removal on 98 SE reached about 4.2 KB below the callback.
The removal passed with a 16 KB caller, and stock NetDi passed with the
8 KB caller.

Messages other than install and removal go straight to `DefNdiProc`.
Only the exported function calls `DefNdiProc`, on the caller's stack.
The export samples SP first after the prologue. For install and
removal, it then reads `pStackTop` at `SS:0x0A`. A top below `0x10`
or at or above SP is unreadable.
For install and removal, a readable top with less than 1 KB of room
returns `ERR_NDI_LOW_MEM` before allocation, registry access, or tracing.
An unreadable top skips this check; on Me the caller-stack guard below
then refuses it.
The version registry read itself uses well under 1 KB. After this
check, the callback saves the entry sample in Work and reads the
REG_SZ value `VersionNumber` under
`HKLM\Software\Microsoft\Windows\CurrentVersion` through SETUPX.
The query runs on the caller's stack before the first possible switch,
with its value buffer in the Work block. The key handle, type and size
are on the caller's stack, inside the measured 98 SE caller chain.
A successful read selects the caller stack only for a REG_SZ starting
with `4.90`.
If opening the key or querying the value fails, the high word of Win16
`GetVersion()` is used as a second opinion. Only `0x0800` selects the
caller stack in that case. This is DOS 8.00 on Me. The Win16 high word
holds the DOS major version in its high byte and the minor version in
its low byte. 98 SE's DOS 7.10 gives `0x070A`. The `gv=` field on the
Me and 98 SE probe legs confirms the values. The probe also records the
low word of `GetWinFlags()` in `wf=`.

When the version check selects the caller stack, the callback uses
the saved entry SP and top to check for `WK_N6_CALLER_ROOM_MIN`
(20,480 bytes). Below that minimum it releases the Work block and
returns `ERR_NDI_LOW_MEM` before any step or `DefNdiProc` call.
When tracing is enabled, this rejection writes one line saying the
caller stack room was too small. The caller probe uses the same entry
SP and top. The 20,480-byte minimum is about 1.5 times the deepest
measured step (13,584 bytes on 98 SE at install, and 11,876 bytes on Me
at removal). Those depths include system calls.

NetDi reports the refusal to SETUPX as a failed install or removal
with an out-of-memory error, and no step has changed the registry or
files.

The 20 KB reserve in the static private-stack check accounts for system
code absent from the disassembly used by that check.

On the caller-stack path, `runStep` calls each step directly. On 98 SE
and for all other failed-read values, the callback allocates a fixed
32 KB Win16 stack. If an allocation fails, the callback returns
`ERR_NDI_LOW_MEM` before calling `DefNdiProc`. The private-stack
trampoline uses KERNEL's `SwitchStackTo` and `SwitchStackBack` with an
assembly frame.
KERNEL sets the instance header's saved stack and bounds and updates
the current task's saved SS:SP. The disassembled KERNEL ordinals 108 and
109 start at offsets 3E9Dh and 3F13h in NE segment 1 in both Windows 98
SE 4.10.2222 and Me 4.90.3000. The extracted KRNL386.EXE SHA-256 values
are `fd48ebe1cc8c6558ab26c1c0e7b5492aa8f3a0dc54a2da801ec82ef093a662e7`
for 98 SE and
`e9d2cc86f19d998887dcc9b0a57314aa7d9bc48de4e30b3f1ad7bafeb4f2cf6e`
for Me. The 32 KB is usable stack space above the instance header and
probe guard. Each step returns to the caller's stack before the export
calls `DefNdiProc` or releases the segment. The 98 SE removal trace shows
nested messages 65 and 2, which pass through without allocating. If NetDi
dispatches a removal callback during install undo, each level holds its
own Work block and, on 98 SE, its own private stack. On Me, both levels
check their own remaining room before running any steps on the caller's stack.

The build measures the compiled object with the `frames` command in
`qa/wkn6adopt16_stack_test.py`. It limits the export to 32 bytes across
`DefNdiProc` and the trampoline to 24 additional caller-stack bytes.
On 98 SE it limits the callback's own caller-stack chain, including the
version query, to 128 bytes and measures the private chains with 20 KB
reserved for system calls. On Me it limits the compiled caller-stack
chain, including the directly called steps and the probe, to 512 bytes.
That is one sixty-fourth of the planned 32 KB test caller's stack.
These static limits include the arguments and return addresses of
system calls and exclude their internal stack use. The check allows
direct step calls only inside `runStep` and calls to `DefNdiProc` only
from the export. The `WK_N6_STACKPROBE` test build reports depth and
remaining room on both stacks on 98 SE. On Me it reports caller-stack
readings with `pstack=0` and marks layouts it cannot measure as unknown.
If the header bottom word at `SS:0x0E` is zero, the probe uses the
selector limit from `LSL` as the bound and still validates the frame and
top. The r13p2 Me PCI emulator install (`msg=4`) had SP `0x73E0`, top
`0x0010` and bottom `0x0000`, so the previous probe reported `unknown`.
The selector-limit case covers this gap in the host test. The next Me
probe leg must confirm numeric install room. The r13p2 removal (`msg=7`)
reported 18,646 bytes of remaining room, zero bytes changed below the
floor and a deepest step of 11,876 bytes.

On Windows 98 SE, the helper call used 13,584 bytes with the 16 KB
private stack at install, leaving 2,800 bytes. At removal it used
11,868 bytes, leaving 4,516 bytes, and the caller kept 1,876 bytes.
The 98 SE PCI product leg with the 8 KB caller and the 16 KB private
stack build passed removal, cleanup and reinstall, with PASS overall.

The r11 and r12 Windows Me PCI installs failed with the same dialog
(the r12 b3 screenshots show it),
"Cmdninst has caused an error in KERNEL32.DLL", with 16 KB and 32 KB
private stacks, respectively. The cause is unidentified. The 98 SE
r12 PCI product and probe legs passed with the 32 KB private stack,
which 98 SE keeps. The Me caller-stack path was chosen based on the r10
Me install pass. With the earlier unguarded build, the rig's 8 KB Win16
caller E0CM16 crashed in KRNL386.EXE at removal. Win32 callers run on
the thread's thunk stack (about 32 KB on 98 SE). Guest confirmation of
the caller-room guard is pending.

## Transaction and ownership

Manual HOSTCTL and NetDi use the same import checks, companion writer,
registry encoders and `WINWDM-NDIS51-Transaction` mutex. Hash the held
installed vendor image, or, when the queue has not yet placed it, the
package source image with the same pinned digest (maintainers' approval;
draft wording), before changing any state and compare the digest
when the package supplies one.
Under `DI_NOVCP` (98 DDK `SETUPX.H`, `DEVINST.DOC`) the caller's copy queue
places `SYSTEM\<leaf>` only after `NDI_INSTALL` returns, so the vendor SYS
can be absent when the callback commits (real T2UB on 98 SE). The callback
then reads the copy beside the selected INF, held, and refuses it unless its
SHA-256 equals `Ndi\WkN6Adopt`; an installed image that is present is always
the one read. A manual command, which has no pinned digest, never falls back. Preserve the manual command's byte
comparison when it receives a source path.

Keep `WK6RNNNN.SYS` private to its Net instance. Reuse a companion only
when a managed owner, regenerated full bytes, cleanup-record digest and
actual DOS alias all agree. A successful transaction keeps the existing
cleanup layout and mask 03h for every instance. The last compatible
owner removes the companion. A pending removal counts as a reference.
An unreadable or conflicting reference prevents companion deletion.

<!-- Draft wording for the maintainers. -->
SETUPX can still fail the install after the callback has committed: a
wizard cancelled during the binding install that follows `NDI_INSTALL`
makes it install the NULL driver with `DI_FLAGSEX_SETFAILEDINSTALL`
(98 DDK `DEVINST.DOC`), which deletes the Net key and leaves
`WK6RNNNN.SYS` and the companion behind (98 SE emulator runs
hook98-4965se-3 and -4). The next adoption reclaims them, so that
running Update Driver or Found New Hardware again succeeds:
- A companion is reused as borrowed when its bytes equal the
  regenerated companion, its DOS alias is valid, and nothing references
  it: no live owner, delete-phase record or pending removal of any
  other instance, no journal, and no Net key naming it.
- A stub file under the instance's own `WK6RNNNN.SYS` name is reused
  when the instance holds no Route B record or pending removal, the
  file's bytes equal the current template, it is not read-only and no
  Net key names it. It
  is read and compared under a handle that denies other opens, renamed
  to a fresh `STR*.TMP` staging name, compared again there, and then
  serves as the staged copy that the journalled adoption places. A file
  that changed in between goes back under its name and the adoption
  refuses; one that cannot go back is kept, never deleted. A failure
  before the intent puts the stub back under its name, or deletes the
  staging copy only while it still holds the template's bytes. The
  journal records staging names only, so a stop between the rename and
  the intent leaves a staging copy of the template and a free stub name.
- After placing, the adoption reads each placed file again and rolls
  back, keeping the file, unless its bytes are still the recorded ones.

"No Net key naming it" means that no value of any Net class key, this
one and unmanaged ones included, through which NDIS or a Route B loader
opens a file (`NTMPDriver`, `DeviceVxDs`, each scheme's saved originals,
image and explicit companion alias, a comma-separated entry or a path
included) names the file by its long leaf or its DOS alias; an image
value names its companion. A well-formed empty string names nothing. A
key or value that cannot be read, or a DOS alias that cannot be read,
counts as naming it. Release applies the same test: a file some Net key names stays, and
release reports the retry.

Any other file under those names still refuses the adoption.

<!-- Draft wording for the maintainers. -->
A Network control panel commit (adding a protocol, changing a binding
or a property) sends `NDI_INSTALL` for the installed adapter with no
selected driver and `NDIF_*` flags in `lParam` (98 DDK `NETDI.H`, MYNDI
sample); the real T2UB on 98 SE did this after the WPA door was added.
The missing driver never fails this call; a selected driver node that
cannot be read still does. The callback opens the HNDI's class key
(`NdiRegOpenKey`) and reads `NTMPDriver`, `DeviceVxDs` and `DevLoader`
as terminated `REG_SZ` values. The adoption counts as this key's when
`NTMPDriver` and `DeviceVxDs` name the same private stub, the stub's
scheme holds its cleanup record, and a device with an Enum identity
links to the stub's Net number. Any other key, a key that cannot be
opened, and any `NDI_INSTALL` flagged `NDIF_REMOVED` go to `DefNdiProc`
unchanged. For an adopted key an unreadable `DevLoader` or cleanup
record fails the call before the default runs, and so does an unreadable
`NTMPDriver` or `DeviceVxDs` on a key that holds either scheme's cleanup
record. Otherwise the callback sets `DI_DONOTCALLCONFIGMG` for the
default install when a device record is available. Afterwards, while
the record still has the bytes first read and the link still holds, it
writes back each kept value the default changed (for example the INF's
`AddReg` naming the vendor SYS again) and deletes a `DevLoader` the
default added, trying all three even after a failed write. It then
restores the flag on the record it guarded, sets `DI_NEEDREBOOT` there
and calls `NdiNeedReboot`. A failed
write-back fails the call with `ERR_NDI_REG_API` unless the default had
already failed. It loads no helper and touches no file: the stub,
companion, saved originals and cleanup record stay as committed, so
release and removal see the same adoption. Two limits of the write-back
are accepted for this release (maintainers), both listed in the known
limitations: it does not take the Win32 transaction mutex, so a
`HOSTCTL ndis6 release` can overlap the Network panel's registry
write-back, between its two checks, and is not excluded; and a failed
write-back keeps no saved copy of the settings for a later retry: the
failure is returned and traced, and the mixed binding then needs a
manual repair.
A file the default's copy queue places again in
`SYSTEM` (the vendor SYS) is outside the adoption, whose companion
already carries the image.

Flush a separate pre-commit intent before changing the first cleanup
value. Record the instance identity, exact before-state, planned file
hashes, and whether the companion is new or shared. Keep enough phase and
value information to recognize a partial write and safely restore the
before-state after interruption. Flush rollback or verified commit
before clearing intent. Preserve foreign state on recovery. An
identical repeat verifies the committed binding and files and preserves
the recorded original bindings. The automatic path keeps the committed
Enum path in `Ndi\WkN6BoundEnum`. Release clears it. This prevents a
new device from inheriting a stale adoption for the same Net number.

For native removal, capture the identity and cleanup bytes before the
class key can vanish. When native removal cannot establish unload
synchronously, flush a pending record outside the class key first.
After confirmed removal and unload, or after restart, check hashes and
all references before deletion. The pending value lives under
`HKLM\Software\WINWDM\Ndis6Pending` and is named for the Net number.
`RunServicesOnce` asks the installed HOSTCTL to settle it after restart.
The check uses the original Enum link and the current class key to
distinguish a reused number. Extend Setup preflight to refuse pending or unreadable
records that survive the class key.

## Tests

The host stack-choice test covers the 1,023/1,024-byte and
20,479/20,480-byte boundaries,
unreadable header words, registry precedence over `GetVersion()`, and
probe bounds with and without a zero bottom word.

Compare the callable and manual paths from identical before-states.
Compare every value's presence, type and bytes, the file bytes and DOS
alias, and the cleanup masks and binding write order. Test private
stubs, shared companions, both release orders, second-adoption rollback,
repeated callbacks, changed vendor bytes, unreadable owners and reuse of
a Net number. Inject failures and interruptions at writes, placements,
deletes and flushes. On isolated Windows 98 SE and Me guests, exercise
native PCI and USB install and removal. Trace the native handler,
class-key publication, transaction and first miniport load. On every
positive guest leg, check the restart and interaction acceptance
criterion, first-start traffic, repeated attach and removal.
