# 0105 - NT host stack, callback, power, handle and PCI services

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed after independent design review under the maintainers'
blanket decision; implemented under their instruction to make every name
exact wherever possible.

## Scope and references

This record covers the ten NT host audit rows in WDMHOST.SYS and the
corresponding bindings for NT 3.1 to 4.0. Version reporting, the VMM
and native WDM supplements, and unrelated bindings keep their contracts.
Keep native entries where their contract is verified. An unavailable
binding follows the loader's existing unresolved-name diagnostic and
STATUS_PROCEDURE_NOT_FOUND path.

The XP x86 kernel inspected was version 5.1.2600.5512, SHA-256
`6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf`.
The XP DDK 5.1.2600.1106 x86 ntddk.h gives the relevant declarations:
RtlUnicodeStringToInteger at 2346, PsCreateSystemThread at 14800,
IoAllocateDriverObjectExtension at 16992, IoForwardIrpSynchronously
at 17493, IoGetStackLimits at 17555, IoSetCompletionRoutineEx at
17961, IoUnregisterPlugPlayNotification at 19248, the HAL writers
at 19843 and 19855, and PoRequestPowerIrp at 21282.

The names below were checked in the named PE export directories of the
local NT kernel and PC HAL images. The tracked catalogs in
`scripts/imports/systems` start with the Windows 98 family and Windows
2000. The project surface inventory `docs/testing/wdmhost-surface/beyond.csv`
records which provider is selected, including overrides. The NT kernel
and PC HAL images used here have these SHA-256 values.

| System | Kernel SHA-256 | PC HAL SHA-256 |
|---|---|---|
| NT 3.1 | `fa93543f775ef08be70e8d07b5b4ee6317d66a46074e7984e1c6324796833ef0` | `b8b9bc98421f2773772ecc01a3db52a5a7729b6417c0f59d04456f2d3030e6ad` |
| NT 3.5 | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` | `14204502601c03bbfffa24a7688926b80cf38b21b0bfafaced2614c7a2eb05f5` |
| NT 3.51 | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` | `29b9283b47a1a451e3143ee9d2aab2409215cdf81aa86b8b87b4c59e7a4e351c` |
| NT 4.0 | `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af` | `13a2cae7875d495eeaaa4555119981f4796490f794201272fc83f18d329d7dd3` |

## Findings and decisions

1. **IoGetStackLimits.** XP reads the live x86 stack bound fields at
   FS offsets 8 and 4. NT 4.0 exports the identical implementation.
   The three NT 3.x images contain the identical unexported instruction
   sequence, at RVAs 0x64974, 0x3d27c and 0x3cd9c respectively. Each
   exports KeGetCurrentThread. NT 3.5 and 3.51 export IoGetInitialStack.
   The hosted thread-field heuristic can select an invented stack
   range. NT 3.5's native IoGetInitialStack reads KTHREAD offset 0x168,
   also disproving the common layout claimed in the current comment.
   Read the verified processor fields for limits, leaving the native
   copy first on NT 4.0. Check IoGetInitialStack independently where it
   needs a fallback, because its XP implementation reads a thread field.

2. **IoForwardIrpSynchronously.** XP returns FALSE at CurrentLocation
   1 without touching the stack or calling the lower driver. Otherwise
   it copies the current location, forwards, waits if pending and
   returns TRUE independently of the I/O status. The four older kernels
   export the underlying I/O dispatch and event wait but lack this
   helper. Keep WhCallSync and check the remaining position before the
   copy.

3. **IoSetCompletionRoutineEx.** XP allocates nonpaged context, can
   return STATUS_INSUFFICIENT_RESOURCES, and its trampoline references
   the registering device around execution of the routine and returns
   the routine's status. ReactOS: io/iomgr/iocomp.c independently shows
   the nonpaged context, device reference and invocation flags. All
   four NT kernels have the dispatcher, pool and object operations, but
   lack this helper. The current body ignores the device and performs no
   hosted callback rundown. Use record 0086's WH_COMPLETION_EX and
   completionExThunk at every level. WhHoldDriverObjectWork keeps a
   hosted owner mapped from publication through callback return.
   For a native owner, call the native routine if available. The
   host thunk otherwise keeps the registering device referenced
   without a hosted work hold. Clean up on success, failure or
   cancellation. Preserve each caller flag when deciding whether to
   run the callback. Keep dispatch device, callback result, and pending
   propagation as required by the normal completion contract. Serialize
   admission with the unload
   claim and release the hold after returning from driver code.
   This exact 1.20 service replaces the earlier pass-through below
   6.00: record 0086 lists it among its option-off differences, the
   thunk bound at every level and answered by a lookup.

4. **IoUnregisterPlugPlayNotification.** XP registration retains the
   driver whose callback it may invoke. ReactOS: io/pnpmgr/pnpnotify.c
   marks the entry deleted and drops its registration reference. The
   original unregister call
   can return while a selected callback is still in progress. None of
   the four kernels supplies the PnP registration API. The host's
   wdmnotify.c holds the registration after selection and drops it on
   final settlement. Share record 0086's WkSvcHoldDriver and
   WkSvcReleaseDriver hooks and their hosted registration counter.
   The hooks also reference native driver objects. A hosted owner
   whose image is retiring or detached is refused with
   STATUS_DELETE_PENDING. The record retains the owner until a
   running callback returns, including when it unregisters itself.
   At 6.00 WkSvcCallEnter and WkSvcCallLeave also hold the hosted
   image during a callback, and the Ex entry point drains callbacks.
   The original unregister entry point remains nonwaiting.

5. **IoAllocateDriverObjectExtension.** XP initializes the output to
   NULL, allocates and zeros nonpaged storage, and serializes duplicate
   detection with publication. Its x86 allocation calculation itself
   uses unchecked native-width addition. No target kernel exports the
   extension pair. The host's unfenced duplicate check, publication and
   lookup race. Reject unrepresentable allocation sizes and use
   WhGlobalLock to serialize lookup, duplicate detection, publication
   and detachment of the list. Use the owning driver's existing lifetime
   for pointers returned by lookup. Free a losing allocation or a
   detached list outside the lock.

6. **PoRequestPowerIrp.** XP returns STATUS_INVALID_PARAMETER_2 for
   an unsupported minor, sets SystemPowerState for wait-wake and
   DevicePowerState for set or query, and dispatches asynchronously
   through its power manager with a referenced target. The four
   targets lack both PoRequestPowerIrp and PoCallDriver. The original
   implementation supplied the same layout for all minors and sent to
   an unreferenced top device inline. The host takes a top-device
   reference under the attachment lock and retains the dispatch and
   callback owners through dispatch return and completion. Query and
   set requests serialize by target, and inrush power-up serializes
   across targets. Wait-wake can stay pending across those transitions.
   The worker sends pageable requests and wait-wake at PASSIVE_LEVEL
   and raises to DISPATCH_LEVEL for inrush and other nonpageable
   requests. The hosted queue advances after completion and dispatch
   return. It does not advance early via PoStartNextPowerIrp, and does
   not change PoCallDriver for IRPs forwarded within a stack.
   The hosted binding can deliver wait-wake to a hosted stack, encoding
   the requested system state in Parameters.WaitWake.PowerState. A hosted
   bus can complete or cancel it. The host's root PDO returns
   STATUS_NOT_SUPPORTED when it has no wake provider. The known bus test
   uses device set-power. A driver requesting wake can handle failure and
   continue ordinary device power management.

   Class C for native system wake. NT 3.1 through 4.0 lack the WDM
   system power manager that coordinates sleep state, wake arming and
   wake completion across native and hosted stacks. The host cannot
   arm a transition on behalf of the native bus or arbitrate with its
   drivers. Claiming success would leave a driver believing the system
   can wake. See Microsoft's
   [wait-wake contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mn-wait-wake)
   and [power dispatch IRQL rules](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/dispatch-routines-and-irqls).

7. **RtlUnicodeStringToInteger.** XP parses the counted UTF-16 string,
   skips code units through 0x20, accepts bases 0, 2, 8, 10 and 16,
   recognizes lowercase base prefixes in base 0, and computes the
   modular 32-bit result. It returns STATUS_INVALID_PARAMETER for an
   unsupported base and catches access violations using SEH. The host
   fallback lacks that status and whitespace handling and writes
   through an unchecked result address. NT 3.1 and 3.5 lack the name.
   NT 3.51 and 4.0 have native parsers with the corresponding counted
   input and whitespace prologue. Keep their resolved paths. Implement
   the XP parse in the fallback with unsigned arithmetic and the
   existing MSVC SEH toolchain. Verify empty input, result fault handling
   and status precedence against XP.

8. **PsCreateSystemThread.** Class C, decided by the maintainers
   (maintainers: "Strip flag, class C"). XP can return an
   object-manager-protected handle in an arbitrary calling process.
   NT 3.1 through 4.0 export native thread creation but have no kernel
   handle table. WDMHOST creates the handle in the caller's own handle
   table with OBJ_KERNEL_HANDLE stripped, as in record 0045 section 3.6.
   Every known caller works; a user process can see the handle in its
   own table.

   The missing facility is the kernel handle table: on XP, Ob keeps
   handles marked OBJ_KERNEL_HANDLE in the System process's table and
   decodes the kernel bit in every handle lookup (ObReferenceObjectByHandle,
   ZwClose, the Zw wait and query services). On NT 3.1 to 4.0 these
   lookups are inside the native kernel and know only the current
   process's table. Building a table ourselves is not possible: a handle
   from a private table is not understood by the native Ob routines the
   caller passes it to, and replacing those routines would mean patching
   the kernel's handle decoding on four releases. Creating the handle in
   the System process instead (the other close behaviour) is not safe:
   the handle is unusable from the caller's process context, so every
   caller that waits on or closes it would fail. Refusing the name at
   bind would stop drivers that only use the handle to close it.

9. **HalSetBusData and HalSetBusDataByOffset.** XP SP3's x86 PC HAL
   (hal.dll, SHA-256
   `77263ad2c7b56ca964f6055a21a303bf7f031794a8ab27d251d9d2888fe5cfba`)
   implements offset zero through the offset form. The PCI bus handler
   installs HalpSetPCIData (RVA `0x4988`) at RVA `0x15ce9`. It caps
   the requested length at 256 bytes. Below offset
   `0x40` (PCI_COMMON_HDR_LENGTH), it reads the 64-byte common header
   and rejects the whole write for VendorID `0xffff` or any nonzero
   masked HeaderType, including Type-1 and Type-2 bridges. For Type-0
   it writes the header portion through the interrupt-line translation
   callbacks at bus handler data offsets `+0x10` and `+0x14`, then
   writes any remaining device-specific bytes. From offset `0x40`
   onward it reads only the first four bytes, rejects VendorID
   `0xffff`, and permits device-specific writes for every header type.
   VendorID zero is accepted in both ranges.

   NT 3.1's inspected PC HAL exports neither entry. The three later
   PC HALs export both. The host applies the XP admission rule before
   calling the native writer on HAL-managed buses. It keeps the existing
   bound at the end of the 256-byte configuration space so a raw
   transfer cannot wrap to the first register. On raw buses it checks function-zero presence and the multifunction bit for nonzero
   functions, serializing the checks and transfer under the same UP
   port exclusion. Raw buses have no HAL interrupt-line translation
   callbacks, so accepted writes use raw bytes. The private PCI
   configuration paths stay separate as in record 0065. A raw
   multi-CPU path cannot serialize with the HAL without its
   configuration lock.

10. **ZwWaitForSingleObject.** Class B on NT 3.1. NT 3.5, 3.51 and
    4.0 export ZwWaitForSingleObject and the binder uses that entry.
    NT 3.1 exports NtWaitForSingleObject but has no ZwWaitForSingleObject
    or KeServiceDescriptorTable export. The Nt entry uses the thread's
    previous mode for handle checks and timeout probing. Waiting on
    the raw object body would also bypass the object manager's choice
    of dispatcher object for types such as files.

    At host start, decode ZwClose and ZwWriteFile and require the x86
    `mov eax, imm32 / lea edx, [esp+4] / int 2Eh / ret imm16` form and
    their respective argument sizes. Find the unique service table in
    initialized, resident kernel data by matching both decoded slots
    to the exported NtClose and NtWriteFile addresses. Within the
    verified range through the WriteFile slot, find the unique entry
    equal to the exported NtWaitForSingleObject address. Emit the
    same instruction form with that service index and 12 argument
    bytes into executable NT 3.1 nonpaged pool before hosted images
    can load. The trap establishes KernelMode on the calling thread
    and preserves the native object-manager wait, including the
    caller's process handles, alertability and APC state. Missing
    exports, a different stub form, a missing or ambiguous table or
    wait slot, and allocation failure leave a reason in the log when
    the binder refuses the name.

    In the NT 3.1 kernel identified above, the preferred image base
    is 0x80100000. ZwClose at 0x8010f348 starts with
    `b8 0b 00 00 00 8d 54 24 04 cd 2e c2 04 00` and ZwWriteFile at
    0x8010fd60 starts with `b8 b0 00 00 00 8d 54 24 04 cd 2e c2 24 00`.
    At table base 0x801b1850 those slots contain NtClose
    (0x80121d46) and NtWriteFile (0x80167d70). Slot 0xac at
    0x801b1b00 contains NtWaitForSingleObject (0x80113fc6). The
    unexported wait stub at 0x8010fd24 independently confirms
    `b8 ac 00 00 00 8d 54 24 04 cd 2e c2 0c 00`.
    These addresses and indices are evidence for this build.

    The hosted import tables have no other Zw-to-Nt fallback on
    NT 3.x. Outside this row, the I/O-manager event helper falls
    back from ZwCreateEvent to NtCreateEvent on NT 3.1 (hkernel2.c).
    The wait in the interface worker (hwdm.c) and the one that joins
    a temporary thread (hio120.c) resolve NtWaitForSingleObject
    internally. These three call sites belong to a separate audit.

## Verification

| Service | XP reference and write rule | Host regression |
|---|---|---|
| `HalSetBusData`, `HalSetBusDataByOffset` | HalpSetPCIData, RVA `0x4988`. Cap the requested length at 256 bytes. Header-start writes require a present Type-0 function. At `0x40` and above, VendorID `0xffff` is the only presence rejection and header type does not matter. | `pci-absent` and `pci-bridge` exercise both routes. The earlier code rejected VendorID zero and Type-1 device-specific writes, and let Type-2 header writes through. |

The original host bodies were extracted into test fixtures with mock
I/O, allocator and dispatcher calls. A full IRP stack still reached
the copy and dispatch, a tab-prefixed integer produced zero, and base 3
returned success. On the original x86 extension path a maximum request
reached the allocator with a wrapped size. Reentering the extension
allocator once from its pool call let both calls for the same key
succeed. A mocked file wait received the file body, and the
completion install passed the driver callback straight to the IRP
with no trampoline. These are baseline findings.

The NT host suite runs nt_host_services_test.py. It extracts the
service bodies and compiles them with 32-bit allocation arithmetic.
The fixtures control selection and unregister, extension publication,
and attachment lookup and detach. The completion test covers allocation
failure, unload admission, each invocation flag, pending propagation
and STATUS_MORE_PROCESSING_REQUIRED. Altered copies exercise the
regressions the fixtures are meant to detect. The FS instructions
are modelled by indexed reads in the fixture. The SEH frame is built
by MSVC and needs a guest fault probe. The wait fixture decodes two
synthetic stubs, resolves a nonconstant index in a synthetic service
table and compares every emitted byte. It checks rejection of a wrong
trap or argument size, a missing table or wait slot, and duplicates.
Restoring the old binder's unconditional refusal fails the successful
NT 3.1 binding assertion. Returning the Nt entry when no trap is
available fails the refusal assertion.

The focused suite passed 15 cases. The host wrapper, shared service
and IRP suites passed. The shared worktree check stopped while
compiling the PortCls MIDI fixture. The shared MSVC host build stopped
at a formatter warning. The host built with MSVC 6 from the base tree
and these changes, and the resulting WDMHOST.SYS passed the 122-entry
import check. The VMM build and import checks passed for all 11 images
in the same copy.

For the NT 3.1 wait change the focused suite passed 16 cases and
caught 17 altered copies. The shared worktree's MSVC 6 host build
passed the 122-import check. The full make check passed this fixture
and stopped in wdxp_step1_alter at the debug filter alteration for
an unset explicit mask.

On each NT guest load separate test images for the binding cases, and
read the corresponding accepted calls with a supported XP guest for
comparison.

1. Read bounds from a driver worker and a user-originated request at
   PASSIVE_LEVEL and compare them to debugger stack bounds.
2. Forward a fully occupied IRP and check that no lower request runs.
   Forward a valid one with immediate and pending completion.
3. Arm a completion, hold it at a fixture event, and attempt removal.
   Release it and check the callback status and rundown.
4. Register a notification, stop one selected callback at an event,
   unregister it on a second thread, and check removal before and after
   the callback exits. Repeat with self-unregister.
5. Allocate one key concurrently from two driver threads. Check one
   winner, one collision, zeroed storage and stable lookup.
6. Request query and set power on the test stack. Hold one request
   pending, submit another, and check ordering and completion after
   detach. Read the dispatch IRQL for pageable and inrush targets.
   Inspect the wait-wake state, cancel before and after dispatch, and
   check STATUS_NOT_SUPPORTED at the host's root PDO. Check an invalid
   minor without a dispatch.
7. Compare counted and whitespace-prefixed numbers, all bases, modular
   signs, zero length, and status on an invalid base and a NULL result.
8. Confirm the existing thread handle works in the calling process.
   Observe the caller's handle table from a test process and close the
   handle there. Compare to XP with OBJ_KERNEL_HANDLE.
9. Use an emulated endpoint, an absent function and a disposable
   bridge fixture. Check both write entry points and verify bridge
   filtering and byte counts.
10. Load a standalone image importing ZwWaitForSingleObject. On
    NT 3.1 require the trap binding and check success, zero-timeout and
    invalid-handle status. On a kernel with unrecognized dispatch
    evidence require the reason and STATUS_PROCEDURE_NOT_FOUND.
    On NT 3.5, 3.51 and 4.0, wait on event and file handles with success,
    timeout, invalid-handle and alertable cases, including a
    user-originated request.

The NT 3.1 QEMU readings are recorded in
[NT 3.1 hosted ZwWaitForSingleObject](../testing/nt31-zw-wait.md).
