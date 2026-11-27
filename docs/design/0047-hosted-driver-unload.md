# 0047: Hosted driver unload after final removal

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed; questions 544 to 549 remain open in the wwrel2 roadmap fragment. The isolated policy is implemented for testing. Runtime image reclamation awaits independent agreement and implementation.

## Diagnosis

1. The reported NT 3.1 to 4.0 guest reading finds no hosted unload after final removal.
2. `WH_DRIVER.Devices` in `host.h` counts started stacks, not live device objects.
3. `hbus.c:countStack` updates the function driver and every configured filter.
4. Stop and surprise removal decrement that count before final removal occurs.
5. `removeOne`, `removeAll` and `finishBelow` send REMOVE without an unload decision.
6. `hdriver.c:newObject` clears DriverUnload; DriverEntry may subsequently supply it.
7. The host has no successful-driver teardown that calls the supplied DriverUnload.
8. `hload.c:WhLoadImage` caches successful mappings in WhModules by base name.
9. Only failed linking unlinks and frees a mapped module; successful removal does neither.
10. Driver records, object shells and extensions remain reachable, so replug reuses loaded state.

This diagnosis is from source inspection and the supplied field report, not a new guest reading. The search is `rg -n -i unload docs/design src/host`.

## Proposed rule

A successfully initialized driver whose last device has completed final removal, with a non-NULL DriverUnload, receives exactly one unload call on a system thread at PASSIVE_LEVEL. Only after that routine returns may the image be unlinked and freed. No DriverUnload means the image stays loaded. An image that never served a device is not made eligible by a zero count alone. A failed DriverEntry is a different cleanup path.

Open handles, pending IRPs, queued or running work, active AddDevice calls, live device objects, attached consumers, notifications and inbound class or filter dependencies prevent the unload claim. Unknown rundown or dependency ownership also prevents it. STOP and SURPRISE_REMOVAL do not establish final removal. A duplicate final removal cannot decrement a count twice.

AddDevice and the unload claim share serialization. If AddDevice wins, it revokes eligibility before entering the driver. If unload wins, no new entry into that image is allowed; a later addition waits until unload finishes and a fresh mapping and DriverEntry succeed. There is no cancellation of an unload after its routine has started.

Microsoft's interface descriptions establish the relevant contract:

- [Unload Routine Environment](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/unload-routine-environment): no outstanding device references, attached drivers or registered PnP notifications; no unload after a failed DriverEntry.
- [PnP Driver's Unload Routine](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/pnp-driver-s-unload-routine): system-thread context at PASSIVE_LEVEL; driver-wide resource cleanup.
- [Handling an IRP_MN_REMOVE_DEVICE Request](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-an-irp-mn-remove-device-request): device resources released before success is returned.

## State and ownership

`src/host/hunload.h` contains a system-independent policy. Its owner serializes every operation and blocker snapshot. A per-device membership token associates one addition with one final removal and retains a removed state so duplicate notifications do nothing. A removal begins before dispatch and ends only after dispatch and completion have both returned; the token continues to count while removing. An addition reserves membership before entering AddDevice; failure releases that reservation without asserting a successful final removal.

The policy has loaded, unloading and unmapped states. Eligibility requires a completed final removal, zero memberships and active additions, and explicit evidence that every blocker has drained. Claiming unload changes state before the caller releases serialization. The winner calls DriverUnload outside spin locks, retains the claim across that call, frees the mapping afterward, and marks the policy unmapped. A new image uses a fresh policy and fresh device membership tokens; stale tokens are never reused across mappings.

Blockers are facts supplied by the runtime owner, not counters inferred from HostDevices. The policy starts with no assertion that rundown is known. Its caller must establish both work rundown and dependency ownership before claiming unload. A test that supplies those facts proves the policy alone, not the host's ability to establish them.

## Retained instances and dependencies

- Design record 0030, sections 3.3, 3.4c and 3.9, task 6.4: keep WKNDIS and the hosted miniport mappings resident. `wkndis.c` stores translator instances separately from adapters. Withdrawal drains the departing adapter, delivers Withdrawn and halts the adapter. The retained instance accepts Returned for a ready adapter with the same permanent address and receives a new claim handle. The NT translator can then replay its settings. The registered miniport record also survives. `NdisMRegisterMiniport` installs dispatch and AddDevice functions without setting DriverUnload. `NdisMRegisterUnloadHandler` keeps a separate NDIS handler that is never called (question 345). `WhNdisLookup` caches the WKNDIS module for the host's lifetime. Keep that module and the miniports pinned by their NDIS registrations, including the miniport whose driver object owns the translator anchor. A halt releases an adapter's resources while preserving these image and instance lifetimes.
- STOP and restart keep device objects and, for buses, children (`WhNodeRestart`, record 0003). Their memberships remain live across STOP. HostDevices reaching zero here is not eligibility.
- A surprise-removed subtree with open handles stays in WH_WAIT_SUBTREE or WH_WAIT_BELOW (records 0005 and 0037). Membership is not released until final REMOVE completes, including deferred device deletion and references still held afterward.
- Dependency libraries initialized through DllInitialize stay resident as specified by records 0020 and 0033. An imported provider cannot be reclaimed merely because it has no function devices. Class and filter dependencies include imported providers and retained callbacks or registrations, not only the configured stack's driver counts.
- Record 0039's native-system stub has its own lifetime and unload wrapper. This change does not alter that stub or either VMM loader.

## Runtime integration still required

The source does not yet provide enough ownership information to enable safe reclamation. In particular:

- `hbus.c` tracks started stacks, names, attached-device deletion and open handles, but has no per-driver aggregate of outstanding IRPs, object references, work and notifications. Its IoDeleteDevice wrapper can defer deletion after REMOVE has reached a PDO.
- `hkernel.c:ioQueueWorkItem` queues a callback without taking a device reference or holding a per-driver rundown claim. The worker reads its wrapper across the call, although a callback may free its work item. Merely waiting for REMOVE completion does not account for this queue.
- `hload.c` retains modules without inbound reference accounting. Dependencies can be loaded recursively; forwarders and routine lookups also hand out code addresses. Provider ownership must cover those uses before any mapping can be freed.
- Hosted driver objects have copied headers with deliberately inflated pointer counts (`hdriver.c:newObject`). Their apparent object-manager counts are not a valid zero-reference test.
- `WhDriverByService`, driver selection and hostNew currently regard a retained service record as loaded. Reload needs a persistent configuration identity separate from a mapping generation, with fresh DriverEntry, dispatch table and extensions. Loading and PnP have distinct locks; the design must avoid waiting for hostNew's lock while holding the PnP lock that hostNew itself needs.

Consequently, this patch implements the pure state machine and tests but does not connect it to final removal or free any production image. Enabling a callback from countStack, IoDeleteDevice or removeOne without the above ownership work would introduce execution from freed memory. This is an incomplete runtime fix, explicitly held rather than treating missing counts as zero.

## Proposed integration points

- Reserve membership in `hbus.c:addOne` for each function or filter AddDevice call, with independent tokens for the same service on different nodes. Track the bus driver's ownership of its child PDOs through device-object bookkeeping. Account separately for the special USB bridge attachment path in `husb.c`.
- Route the five final REMOVE sends in `hbus.c` through a common membership boundary. Wait for `WhSendPnp` and its synchronous completion path. An IRP allocation failure has no completion and must leave the lifetime claim intact. A completion event by itself cannot establish rundown on another processor because code that issued completion may still be running.
- Account for detached and deferred-delete objects until the last reference is released. Inventory dispatch, completions, work, timers, callbacks and native registrations before asserting known rundown. A path with no release contract keeps its image resident. A pending blocker has no timeout that forces unload.
- Track which mappings own imports, including forwarded exports. Keep providers with retained routine addresses or an untracked consumer resident. More than one service can share a base-name mapping today. Reclaim a shared mapping only when the final owner releases it and lookup can no longer publish an address from it.
- Recheck claims on the existing PASSIVE_LEVEL system work path after releases. Close AddDevice admission with the claim, invoke DriverUnload outside spin locks, then retire the mapping and object. Keep the service configuration for reload and reapply the original image, level and port settings. Serialize load and unload without taking `hostNewLock` beneath the PnP lock. Recheck node and service identity after any lock drop for load or unload.
- Exercise allocation failure before dispatch, partial stack construction, asynchronous completion followed by executing driver code, a deferred object deletion, a forwarded import, two services sharing a mapping, and both AddDevice race orders through host tests. Keep existing import lists unless the implementation needs a new import.

## Validation

The native test compiles the same pure header with warnings as errors. It exercises final-removal completion, two devices, no unload routine, each blocker, unknown ownership, deferred work, duplicate removal, failed addition, a new addition before the unload claim, a claim before a new addition, and fresh state after unmapping. Callback and mapping-release ordering is checked through a fake runtime. It does not substitute for runtime integration tests.

The guest reading remains owed: final remove, deferred work, open handles, class and filter consumers, concurrent additions, repeated replug and the retained NDIS instance on NT 3.1, 3.5, 3.51 and 4.0. See `docs/testing/hosted-driver-unload.md` for host checks and the integration limits.
