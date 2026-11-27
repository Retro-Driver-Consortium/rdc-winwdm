# 0047: Hosted driver unload after final removal

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; maintainers: "Yes, covers rdc-winwdm (Recommended)", roadmap question 11), an independent review agreeing with it and with the recommended options of questions 544 to 549, decided under the maintainers' standing instruction and recorded as delegated in the wwrel2 roadmap fragment.

## Original diagnosis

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

## Unload rule

A successfully initialized driver whose last device has completed final removal, with a non-NULL DriverUnload, receives exactly one unload call on a system thread at PASSIVE_LEVEL. Only after that routine returns may the image be unlinked and freed. No DriverUnload means the image stays loaded. An image that never served a device is not made eligible by a zero count alone. A failed DriverEntry is a different cleanup path.

Open handles, pending IRPs, queued or running work, active AddDevice calls, live device objects, attached consumers, notifications and inbound class or filter dependencies prevent the unload claim. Unknown rundown or dependency ownership also prevents it. STOP and SURPRISE_REMOVAL do not establish final removal. A duplicate final removal cannot decrement a count twice.

AddDevice and the unload claim share serialization. If AddDevice wins, it revokes eligibility before entering the driver. If unload wins, no new entry into that image is allowed; a later addition waits until unload finishes and a fresh mapping and DriverEntry succeed. There is no cancellation of an unload after its routine has started.

Microsoft's interface descriptions establish the relevant contract:

- [Unload Routine Environment](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/unload-routine-environment): no outstanding device references, attached drivers or registered PnP notifications; no unload after a failed DriverEntry.
- [PnP Driver's Unload Routine](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/pnp-driver-s-unload-routine): system-thread context at PASSIVE_LEVEL; driver-wide resource cleanup.
- [Handling an IRP_MN_REMOVE_DEVICE Request](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-an-irp-mn-remove-device-request): device resources released before success is returned.

## State and ownership

`src/host/hunload.h` contains a system-independent policy. Its owner serializes every operation and blocker snapshot. A per-device membership token associates one addition with one final removal and retains a removed state so duplicate notifications do nothing. A removal begins before dispatch and ends only after dispatch and completion have both returned; the token continues to count while removing. An addition reserves membership before entering AddDevice; failure releases that reservation without asserting a successful final removal.

The policy has loaded, unloading, unmapped, reloading and retired-but-resident states. Eligibility requires a completed final removal, zero memberships and active additions, and explicit evidence that every blocker has drained. Claiming unload changes state before the caller releases serialization. The winner calls DriverUnload outside spin locks, retains the claim across that call, frees the mapping afterward, and marks the policy unmapped. A new image uses a fresh policy and fresh device membership tokens; stale tokens are never reused across mappings.

Blockers are facts supplied by the runtime owner, not counters inferred from HostDevices. The policy starts with no assertion that rundown is known. Its caller must establish both work rundown and dependency ownership before claiming unload. A test that supplies those facts proves the policy alone, not the host's ability to establish them.

## Retained instances and dependencies

- Design record 0030, sections 3.3, 3.4c and 3.9, task 6.4-R: keep WKNDIS and the hosted miniport mappings resident. `wkndis.c` stores translator instances separately from adapters. Withdrawal drains the departing adapter, delivers Withdrawn and halts the adapter. The retained instance accepts Returned for a ready adapter with the same permanent address and receives a new claim handle. The NT translator can then replay its settings. The registered miniport record also survives. `NdisMRegisterMiniport` installs dispatch and AddDevice functions without setting DriverUnload. `NdisMRegisterUnloadHandler` keeps a separate NDIS handler that is never called (question 345). `WhNdisLookup` caches the WKNDIS module for the host's lifetime. Keep that module and the miniports pinned by their NDIS registrations, including the miniport whose driver object owns the translator anchor. A halt releases an adapter's resources while preserving these image and instance lifetimes.
- STOP and restart keep device objects and, for buses, children (`WhNodeRestart`, record 0003). Their memberships remain live across STOP. HostDevices reaching zero here is not eligibility.
- A surprise-removed subtree with open handles stays in WH_WAIT_SUBTREE or WH_WAIT_BELOW (records 0005 and 0037). Membership is retained through final REMOVE. Deferred device deletion and references held afterward block reclamation independently of membership.
- Dependency libraries initialized through DllInitialize stay resident as specified by records 0020 and 0033. An imported provider cannot be reclaimed merely because it has no function devices. Class and filter dependencies include imported providers and retained callbacks or registrations, not only the configured stack's driver counts.
- Record 0039's native-system stub has its own lifetime and unload wrapper. This change does not alter that stub or either VMM loader.

## Runtime integration

- Each successful function or filter AddDevice has a token in its node. Partial stack construction preserves the tokens for the drivers that actually joined. The USB bridge builds its hosted stack through the same AddDevice path.
- All five final REMOVE sends in `hbus.c` go through one boundary. An allocation failure or unsuccessful completion leaves membership live. A device that is still attached also keeps its membership. Subtree removal retries final REMOVE before forgetting an already removed node with live membership. STOP and SURPRISE_REMOVAL leave the tokens alone.
- `WhNodeRemove` sends final REMOVE synchronously in its caller's thread. In the HOSTCTL path, `hmain.c` currently delegates eject through `inSystem`. In all cases completion only queues the claim, which belongs to the PnP system worker at PASSIVE_LEVEL.
- The worker claims under PnP serialization and the global spin lock. The claim closes AddDevice and module lookup. DriverUnload runs outside both locks, once. After it returns, a second rundown snapshot guards release. If clean, the host frees the object shell, extensions and image. If the callback left live or unaccounted work, the mapping stays resident and closed to further additions.
- The hosted service record and its matching data survive. When a new stack needs an unmapped service, the worker reloads the configured image and reapplies its level and port settings, with a fresh driver object and DriverEntry. It takes `hostNewLock` only after releasing the PnP lock. Module lookup opens for the new image after successful entry. If DriverEntry fails during reload, the host checks rundown under the global spin lock. If no device objects, pending IRPs, tracked work or unknown references remain, the host clears the image pointer under the same lock, then destroys the fresh object and image and leaves the service unmapped for a later request. A driver object extension, an inbound attachment or a pinned image also blocks cleanup. If any blocker is present, the image and driver object stay resident for the host's lifetime, with module lookup and AddDevice closed. Neither failure path calls DriverUnload. After successful reload, a later PnP pass rematches waiting nodes in the current tree before AddDevice.

## Rundown and dependency limits

- Device-object bookkeeping covers hosted FDOs, filters and child PDOs, including deletes held until detach. The counter covers objects whose deletion has yet to be issued. NT can retain a device and its driver pointer after IoDeleteDevice returns, through open handles or other references. Adopted objects set the unknown-reference blocker at creation, which covers open handles for image reclamation. The fabricated driver object's inflated reference count cannot prove final release. The Windows 2000 DDK `ntddk.h` supplies the object reference and I/O interfaces used here.
- The host counts its synchronous dispatch and the stack's membership owners across final REMOVE. Native IRP dispatch can bypass that bookkeeping. A pending request's completion event also does not prove that the driver has returned from completion on another processor. These paths keep their images mapped.
- The host's IoQueueWorkItem wrapper accounts for a queued callback against the image that contains it and releases the count after return. It keeps a device reference across the callback and allows the callback to free its work item. The linker's unknown-import rule blocks reclamation for imports outside the tracked work-item interface, including registration for PnP notifications. It also covers direct work items, timers, DPCs, system threads and interrupt callbacks. There is no timeout that forces unload.
- A hosted module lookup pins a provider before giving out its descriptor. This covers direct imports, forwarded exports and dynamic routine lookups. The same conservative rule applies to a second service sharing the mapping and to the libraries initialized through DllInitialize. Pins persist because consumers have no release contract for those addresses. A foreign attachment also pins the hosted provider below it because detaching does not establish release of references kept by the consumer. Native mappings, WKNDIS registrations and miniport mappings remain resident.
- These blockers currently hold normal hosted device stacks resident. The callback, reclamation and reload paths require affirmative rundown evidence. A live-device count of zero after IoDeleteDevice is insufficient to fix the reported guest behavior.

## Validation

The native test compiles the shared policy with warnings as errors. It exercises failed dispatch and partial construction, final REMOVE retry for an already removed node with live membership, aggregate rundown, occupied and unknown lifetime blockers, both admission orders, callback and release ordering, retained state after a callback, and fresh admission after mapping failure, clean entry failure and successful reload, and permanent residency when failed entry leaves live or unaccounted references. The executor fixture uses simulated callbacks and mappings.

The guest reading remains owed: final remove, deferred work, open handles, class and filter consumers, concurrent additions, repeated replug and the retained NDIS instance on NT 3.1, 3.5, 3.51 and 4.0. See `docs/testing/hosted-driver-unload.md` for host checks and the integration limits.
