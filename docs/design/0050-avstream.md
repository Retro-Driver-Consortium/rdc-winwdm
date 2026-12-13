# 0050 - AVStream for XP capture minidrivers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record and its step 6 implementation as of commit `17e23da`, with the findings addressed. An independent review agreed with the version-zero descriptor handling in section 3.1 as of commit `dc073ec` and identified the version-2 compatibility rule applied in that section. The guest readings (section 7) remain open. Questions 554 to 559 take the recommended options under the maintainers' standing overnight instruction, for the maintainers to confirm (section 8).

**Roadmap:** tasks 5.5 and 5.5-R, release 1.

## NT 3.x IRP reinitialization

On NT 3.1 through 3.51, hosted imports for `IoAllocateIrp` and
`IoMakeAssociatedIrp` record the native allocator byte and shape in a
bounded resident table. The initializer keeps the recorded byte only for
a live allocation with an in-bounds request in the original zone class.
The host logs an incompatible request once and leaves native initialization
results. The free wrapper retires the entry and supplies the native free
routine with the original zone information.

A normal driver allocation is released by its owner. The I/O manager
releases an associated packet after stack completion, and an ordinary
packet whose completion reaches its thread. The host wraps the last
completion slot of every recorded packet it submits, preserving the
caller's callback and invocation conditions. It retires the entry if
completion proceeds to the I/O manager. A callback that stops completion
keeps the entry until explicit free, resubmission, or final completion.
Completion with no slots left retires before entering the kernel.

Every native free of a recorded packet therefore passes through the
wrapper or the hosted free. An entry still armed when its owner frees
or reinitializes the packet, or whose size, stack count and allocator
byte differ from what the table last left, describes an earlier lifetime
of the block. The host drops it and leaves the packet's native fields
alone. At a hosted submission or completion an armed entry is in flight
while the wrapper, with that entry as its context, still sits in the
last slot, wherever the current location stands (a lower driver can skip
back to the top before passing the packet on): nothing changes. Native
reinitialization of a reused block clears that slot, so an armed entry
without its wrapper is dropped the same way.

The table uses a spin lock at or below DISPATCH_LEVEL. A new allocation
replaces any record at its address, including records left by native
completion. At capacity the host logs once and passes native pool
packets through. For an ordinary zone packet it returns the packet to
the kernel, allocates nonpaged pool of `IoSizeOfIrp(count)` bytes
(charging quota on request), and initializes it with `IoInitializeIrp`.
A zero allocator byte lets native free release the pool block. The quota
allocator can raise on failure, which the host reports as a null IRP.
An associated zone allocation still fails at capacity because it needs
the native master association.

Each recorded allocation takes a new lifetime number. The completion
wrapper checks the record's IRP before restoring the callback, and the
IRP and the lifetime number before retiring the record. A driver callback
that frees the packet, even one whose address and record slot a new
allocation then takes, cannot make the wrapper retire an empty record or
a record for another lifetime. NT 4.0 keeps its original import bindings.
Host checks cover native address reuse at full capacity and with an
unchanged header after native completion, ordinary pool fallback with and
without quota, retirement after callback free and after replacement during
completion, and the version gate.
[IoAllocateIrp](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioallocateirp)
[ExAllocatePoolWithQuota](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exallocatepoolwithquota)
The NT 3.51 simulated-camera reading `wwi-avs351-nt351-v13-1` passed with allocation tracking ([NT 3.51 pin close](../testing/avstream-nt-camera.md#nt-351-pin-close)); the real Brio on NT 3.51 is not read for this revision.

## 1. Scope

The maintainers put AVStream in release 1. The first target is the unmodified x86 Windows XP SP3 `usbvideo.sys`, running a UVC capture pin and delivering frames to a Win32 client. A second video capture minidriver is in scope if the tester can supply a suitable image and device. The [inventory](../testing/avstream-inventory.md) found a TV tuner component and several audio and transform drivers. It identified one AVStream video-frame capture driver. Use this project's own synthetic minidriver to exercise the class before depending on hardware and cover the second processing model even if a second video input is unavailable.

On Windows 95 and NT 3.1 to 4.0, AVStream extends WINWDM's own KS. On Windows 98 first edition, 98 Second Edition, Millennium Edition and 2000, the scope is the AVStream and WDM compatibility needed by the selected XP minidrivers on the native device stack, by the supplement and loader arrangements of records 0039 to 0042. Windows XP uses its native AVStream and serves as a reference. Windows 3.x is outside this task.

The legacy KS helpers, PortCls, `WDMWAVE.DLL` and the Stream Class library of record 0033 keep their contracts and dispatch paths. The compatibility builds never replace a system file. The XP driver and its media are tester inputs. Keep the README's current KS / AVStream limit until implementation can justify new wording for maintainer approval.

## 2. What it rests on

- [The host inventory](../testing/avstream-inventory.md) records `usbvideo.sys`'s 35 KS imports and its other 55 imports under `ntoskrnl.exe`, `hal.dll` and `usbd.sys`. WINWDM's KS export tables supply none of the 35. Windows 98 first edition lacks 33, Second Edition 17, Me zero and Windows 2000 five on each medium read. Of the five on 2000, four are object lookup or enumeration helpers and one counts pending pin bytes. Presence alone gives no evidence that the exports share the XP ABI or work with the camera.
- XP DDK 5.1.2600.1106, the kit identified in `docs/references/README.md`, "The stream class". Its `inc/crt/ks.h` supplies the x86 object and dispatch layouts, flags, callback prototypes, calling conventions and IOCTL contracts. Its `inc/wxp/ksmedia.h` supplies the media types, video formats and property and event identifiers used by the client. Its `lib/wxp/i386/ks.lib` gives the x86 import spellings and calling forms. Their hashes and the media provenance are recorded in `docs/legal-provenance.md`, "AVStream". Keep the headers and libraries outside the tree. Add only needed declarations and layout facts, with the provenance of each use, and check extensions against the target before using them.
- The publisher describes `usbvideo.sys` as pin-centric, with device-dependent topology, pin descriptors, properties and data intersection. The callback contracts, locks, allocator framing and stream header and pointer rules are documented in the AVStream and KS references. Use the XP DDK to settle version-specific differences before fixing any ABI. [USB Video Class implementation](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/usb-video-class-implementation), [KS interfaces](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/), [pin-centric processing](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/pin-centric-processing), [filter control mutex](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/filter-control-mutex-in-avstream).
- `src/host/hexport.c` and `src/host/hksusb.c` resolve the hosted NT imports of `ks.sys` inside `WDMHOST.SYS`. `src/kernel/ks.def` drives the standalone KS image. On Windows 95 the module loader can map a library from `WINWDM.386`'s folder, as it does for the class libraries in records 0020 and 0033. Record 0029 supplies the Win32 gateway. Its current bound-device controls reject `METHOD_NEITHER` and it has no relative KS pin open for a Win32 client.

## 3. The hosted class

### 3.1 Library, objects and lifetimes (question 554)

Put the new AVStream sources with the KS sources in `src/kernel`. Use one implementation of object, queue and dispatch semantics, built into the hosted NT KS table and the Windows 95 KS library with the suitable WDM primitives. Extend the standalone export build from the same sources on eligible hosts that have no KS provider. Give the Windows 95 image the library initialization and import list that its loader takes. Preserve the five legacy exports and reuse their connect, property and intersection logic where the contracts agree. Build the native-WDM supplement from the same portable parts behind a different WDM adapter (section 4). The native adapter receives real system WDM objects.

`KsInitializeDriver` attaches the device descriptor to the incoming driver object and installs the default AddDevice, IRP and unload entries from the XP contract. AddDevice makes the FDO, attaches to the supplied PDO's stack, and records the next lower device and the original PDO in a `KSDEVICE`. The XP DDK `inc/crt/ks.h` also defines version zero for descriptors predating the `QueryInterface` callback. Accept that version and dispatch only the callbacks present in its table. Publish categories and reference strings only once start and factory creation succeed. Support descriptor-supplied factories and dynamic `KsCreateFilterFactory` calls, including rollback if a callback or interface publication fails.

The later WDK `ks.h` adds `KSDEVICE_DESCRIPTOR_VERSION_2` (`0x110`).
Accept it using the XP descriptor prefix and treat the later flags as zero,
as earlier AVStream does. Keep accepting versions zero and `0x100` and
reject unknown versions. The host fixture starts a version-2 device with
nonzero flags and verifies its normal factory publication and removal.
[KSDEVICE_DESCRIPTOR](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-_ksdevice_descriptor)

- A `KSDEVICE` owns its filter factories and the WDM stack attachment. A `KSFILTERFACTORY` owns the published identity and descriptor, and creates filter instances. A `KSFILTER` owns the instance's topology, application-facing automation and pin factories derived from its descriptor. A `KSPIN` is a pin instance with an agreed connection format, state, request queue and processing gate. Publish the x86 descriptor, object, `Context` and bag fields with the XP layout. Keep internal references and type tags in private allocations reached from objects the class owns.
- Associate a filter, pin or clock with the file object that opened it. Use type-checked file/IRP lookup and explicit parent, child and sibling links. `KsGetDevice`, `KsGetFilterFromIrp`, `KsGetPinFromIrp` and the `KsPin*`, `KsFilter*` and `KsDevice*` helpers share this representation. Pass through callback context and status. Pin instances hold references to their filters, so closing a filter handle before its pins cannot free the filter. Count instances while holding the control mutex.
- Associate each object bag with its owner, retaining shared items until the last bag reference. `_KsEdit` uses the DDK's argument and copy rules, installs the edited allocation only after success and keeps the original valid on failure. Merge automation with ownership in the appropriate bag. Publish dynamic descriptor edits under the owning mutex. Give counted work items an admission and rundown count. Unregister waits for outstanding work at the documented level and leaves no callback queued against released state.
- Serialize tree changes and state changes with device and filter control mutexes. Use the processing mutex for scheduling and a short nonpaged lock for queue membership and cancel ownership. Take references before releasing the lock. Never invoke a minidriver callback or complete an IRP while holding a queue spin lock. Match the documented execution level of each helper and callback, including passive callbacks and completions at dispatch level.

### 3.2 Opens, properties, methods and events

`IRP_MJ_CREATE` on a published filter reference resolves its factory, calls the filter create dispatch and installs the file context only on success. A relative pin create uses the parent filter and the standard KS pin connect and format bytes. Validate sizes, interface and medium, direction, pin instance count and format before calling the minidriver's pin create and format dispatch in the DDK order. Pin data ranges enumerate from the descriptor, and data intersection goes through the descriptor's handler when present. The class checks the returned format and keeps it for the lifetime of the connection. On pin open and on a data-format change, a SetDataFormat callback returning STATUS_NO_MATCH moves the search to the next compatible range. A live pin keeps its full descriptor stride. Dynamic pin factory creation validates the stride and copies the supplied base descriptor into a zero-filled slot. [PFNKSPINSETDATAFORMAT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nc-ks-pfnkspinsetdataformat), [KSFILTER_DESCRIPTOR](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-_ksfilter_descriptor). `IRP_MJ_CLEANUP` closes admission and cancels work for the file. `IRP_MJ_CLOSE` releases the file's reference once cleanup and callbacks drain. Preserve separate filter and pin lifetime if they close out of order. A pin holds a reference on its filter's file object from its create to the end of its close, as XP ks.sys does, so the system sends the filter's `IRP_MJ_CLOSE` only after its pins have closed. A program that ends with a pin open and a read pending gets the pin's cleanup and close before the filter's close. That order is read on the 98 family, and the pin and filter lifetime with the hold passed unchanged on Windows 95 through the gateway and on hosted NT 4.0 ([readings on the final images](../testing/avstream-step-6.md#readings-on-the-final-images)).
[Record 0058](0058-avstream-pin-stop-on-close.md) specifies the live pin's
descent to STOP and its rundown before disconnect and close.

Dispatch `IOCTL_KS_PROPERTY`, `IOCTL_KS_METHOD` and the enable/disable-event IOCTLs on the resolved object. Capture user buffers in the originating context before allowing a handler to pend a request. Validate the set GUID, ID, flags, item sizes and node index before dispatching. Walk each automation table at its declared stride. Merge inherited and instance tables with the XP precedence and support separate GET, SET, basic support and size-only answers. Serve the standard pin, connection, topology and clock sets and route camera and node controls through the minidriver's tables. Preserve pending IRPs and the handler's `IoStatus.Information`. Event entries hold references to the registration and target. Support the imported default add handler, generation and removal, including cleanup of registrations during close and removal and a race with generation. Answer event set support for a known set independently of its event IDs. Route the original event registration pointer through the disable IOCTL's input buffer when an IKsControl client disables one registration. Return a referenced interface from `KsPinGetConnectedFilterInterface` where a connection provides it, or the documented failure when no peer provides the requested interface. [IKsControl::KsEvent](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-ikscontrol-ksevent), [IOCTL_KS_DISABLE_EVENT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ni-ks-ioctl_ks_disable_event).

### 3.3 Processing, stream pointers and frames (question 555)

`IOCTL_KS_READ_STREAM` on a capture pin queues writable frame requests. On NT, capture the user `KSSTREAM_HEADER` array in the requestor's context, validate sizes and overflow, then probe and lock the return headers and frame ranges before deferring any work. Reuse the safe mapping and unaligned range rules of record 0033 where applicable. Keep private header copies, MDL mappings and request references until completion and use the mapped header destination for copyback. Treat the Windows 95 request as marshalled kernel storage (section 5). An accepted IRP can contain multiple frame descriptors. Each has independent extent, mapped data and completion state. Preserve the caller's data addresses when returning headers. Bound `DataUsed` by `FrameExtent` and return header bytes in `IoStatus.Information` for a read. Use the same validation and ownership for writes where a supported pin accepts them. [KSSTREAM_HEADER](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-ksstream_header).

Each pin keeps queue state and stable frame references. The leading edge describes the next work available. A trailing edge, where the descriptor asks for one, retains frames until that edge passes. A locked `KSSTREAM_POINTER` protects its frame. A clone has its own context, offsets and cancel callback, and retains the frame across asynchronous completion. Advancing checks the legal input and output counts and updates both offsets and header fields according to the DDK. An unlock, advance or delete releases only the ownership indicated by that call. Frame completion waits for all relevant references and the transport's return condition. Implement `KsPinGetAvailableByteCount` for both input data and output buffer capacity ahead of the leading edge. Count each frame's unconsumed bytes once. Never substitute the size of the leading frame for a queue total. Cancellation dequeues or marks the request under the same lock as advancement, calls the clone's cancel handler as prescribed, and completes once, after active clones and mappings are no longer in use. [Leading and trailing edge stream pointers](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/leading-and-trailing-edge-stream-pointers).

For `KsStreamPointerAdvanceOffsets` and `KsStreamPointerAdvanceOffsetsAndUnlock`,
exhausting the current frame moves to the next frame even with `Eject=FALSE`.
With `Eject=TRUE` the caller can also move before exhaustion. The former
call relocks the next frame and reports if none is available. The latter
leaves the pointer unlocked. These are the two offset-advance topics in
the XP DDK 5.1.2600.1106 streaming help (`stream.chm`).

Pin-centric processing calls the pin's `Process` handler when its state, descriptor flags and gate allow. The class schedules eligible arrival, transition and explicit attempt triggers, coalescing a new attempt during an active callback. Support the camera's explicit processing and asynchronous completion where exercised. Respect the default minimum of PAUSE, flags that require RUN or an explicit attempt, and configured FIFO completion. An empty or stalled queue must wait for a new trigger. For filter-centric processing the same queue supplies `KSPROCESSPIN` entries grouped per pin factory. Build the process index from a referenced snapshot of the eligible pin instances. Run the filter only when the required pin states and availability permit it. Validate bytes used and termination for each entry and commit their advances on return. Cover this with the synthetic filter before enabling another binary that depends on it. [Pin descriptor flags](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-_kspin_descriptor_ex), [filter-centric processing](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/filter-centric-processing).

The compatibility scheduler queues explicit attempts, including requests
for synchronous processing, so attempts issued under filter control or
processing can return before the scheduled pass acquires those mutexes.
State and reset changes drain an active pass under filter control, then
call the minidriver with only filter control held. See the XP DDK streaming
help topics "Filter Control Mutex in AVStream", "Processing Mutex in
AVStream", `KsPinAttemptProcessing` and `KsFilterAttemptProcessing`.

### 3.4 Clocks and allocator framing (question 556)

Supply the pin clock and reference-clock contract used by `KsPinGetReferenceClockInterface`. Bind a selected clock with references through pin close, clock disconnection and device teardown. Honor a minidriver-provided clock where its descriptor and callbacks offer one. Otherwise an optional host reference on a supported connection uses a monotonic tick or counter scaled to 100-nanosecond units, with documented state changes, correlation, resolution and notification behavior. Preserve valid sample presentation time, duration, discontinuity and end-of-stream flags; when the class provides time, mark it valid only when the documented clock contract says so. Report the actual timer resolution. State and scheduling on these hosts can be coarser than on XP.

Honor `KSALLOCATOR_FRAMING_EX` from the descriptor or its runtime edit. Publish framing through the connection property, validate frame count, size range and alignment without overflow, and enforce resource limits before allocating or pinning system memory. Support the default system-memory allocator and the normal capture transport using caller-supplied buffers. Honor a supported custom allocator's callbacks and lifetime. Reject a required memory class, DMA mapping or transport the host cannot supply, with the applicable KS error and a diagnosis at pin open. [AVStream allocators](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/avstream-allocators).

### 3.5 USB, Plug and Play and power

Use the camera's real hosted USB PDO. On Windows 95 stage 2 starts the camera over the controller and hub stack assigned to WINWDM. The camera's `IOCTL_INTERNAL_USB_SUBMIT_URB` and other internal USB controls go down that stack. On NT these requests reach the hosted USB stack. The camera-through-WINUSB leg is not applicable (maintainers: "anyone using WDMHOST or RDC USB Windows will not have WINUSB or USBNT installed"). The historical bridge design is recorded in [record 0026, section 7](0026-winusb-beside-the-host.md#7-version-5-client-interface-for-hosted-video-capture). Record 0024 determines `USBD.SYS` helper lookup on those hosts. On 98, Me and 2000, route URBs through the native hub and selected controller stack. Keep one controller owner. The AVStream layer neither parses UVC payloads nor submits on a second USB stack.

The native UHCI shim, `WkAvsUhciCall`, fails
`IOCTL_INTERNAL_USB_SUBMIT_URB` (`0x220003`) for the affected lower
device once AVStream dispatches `IRP_MN_SURPRISE_REMOVAL` or
`IRP_MN_REMOVE_DEVICE`. It returns `STATUS_DEVICE_NOT_CONNECTED` with
zero bytes and sets `USBD_STATUS_DEVICE_GONE` when the URB header is
long enough. A successful START clears only its own device's state.
A failed START leaves that state as it was. START after surprise
removal is rejected. The device stays registered until after detach.
The guard follows a Windows 98 Second Edition report of a removal hang associated
with forwarding the minidriver's final select-configuration URB with no
descriptor.

This change has host tests only. The Windows 98 Second Edition guest
reading is blocked because the native AVStream device does not start
with v1.3 alone in the rig. An earlier 98 Second Edition run recorded a removal hang in `usbhub`
with the first form of this guard present. A cure for that hang remains
unverified. The guard checks the state and then forwards: a URB another
thread sends while removal is being dispatched can still reach the lower
stack, as it could before. The guard also fails the minidriver's abort
and select-interface URBs of an orderly removal; no reading covers that
case. See the [98 Second Edition removal shim readings](../testing/avstream-native-rig.md#windows-98-second-edition-removal-shim).

Read the actual Brio descriptors and the lower stack's IDs before selecting the binding. The XP package matches USB video class 0E. Verify which stack exposes the video function of the composite device and how the video control and streaming interfaces are grouped. A tester INF may bind a verified video-function ID using existing host installation. A whole-device VID/PID match alone cannot establish safe ownership of other functions. If the hosted NT or Windows 95 USB stack lacks the required function PDO or transport, add or coordinate the missing USB support as an explicit prerequisite with tests. Verify supported alternate settings, speed, bandwidth, class probe/commit, pipelining and cancel before treating any negotiated camera mode as usable.

Run WDM start after the lower stack succeeds, then invoke the AVStream start callback and enable successful factories. Hold the device control mutex during Start, PostStart, QueryStop, QueryRemove, QueryPower, SetPower and factory sleep and wake callbacks. Route the XP DDK's query/cancel stop and remove, surprise removal, stop, removal and power callbacks in their documented order with lower-stack forwarding and completion. Serialize transitions and keep the device alive across pending power and PnP IRPs. Quiesce scheduling before dropping state or power, cancel outstanding frame requests, let the minidriver stop and drain URBs, and disable interfaces on stop or removal. Reject new I/O during removal, finish admitted I/O once and release attachments only after callbacks and references drain. Close each open file instance from its deepest child up, including instances of unpublished factories. Wait for pending creates to roll back and for any close already in progress. Drain event registrations and pending close callbacks before calling the device Remove callback. Read restart, powered-down I/O and surprise removal separately. A host unable to notify removal of its USB PDO needs that support before this leg passes. [Device Mutex in AVStream](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/device-mutex-in-avstream).

### 3.6 Composite USB functions on hosted NT (proposed)

When an RDC UHCI, OHCI or EHCI device PDO reports `USB\COMPOSITE` and no
whole-device driver or filter claims it, WDMHOST reads configuration zero and
creates a child PDO for each IAD and each unassociated interface. The child
keeps its original interface numbers and sees a configuration descriptor with
only its interfaces and their alternates. Use the function ID builder from
record 0026, section 7, and the device revision from the USB device descriptor.
The RDC device PDO remains the transport for each child. The WINUSB bridge
and the Windows 95 and native WDM paths keep their own enumeration.

Select the physical configuration once before binding the function drivers.
A child's configuration selection uses the parent's configuration handle and
selects only interfaces and alternates in the child's descriptor. An
unconfigure request leaves the physical configuration selected for siblings.
Forward transfer IRPs, their cancellation, and USB bus interface queries to
the physical PDO. WDMHOST removes the function stacks before removing that
PDO, and each child keeps the referenced transport alive through retirement.
Reject a configuration before publishing the split if two different
interfaces describe the same endpoint address in any alternate. Alternates
of one interface may reuse their endpoint addresses. The split shares one
physical USB device, so each endpoint address needs an unambiguous owner.
See the configuration descriptor description in the
[OpenUSBDI specification](https://www.usb.org/sites/default/files/usbdi10.pdf).

For the interface-recipient descriptor URBs, match the target against USB
setup wIndex, which the RDC controller takes from LanguageId. Index instead
selects the descriptor in wValue. See XP DDK 5.1.2600.1106, `inc/wxp/usbdi.h`
and `inc/ddk/wdm/wxp/usbdlib.h`, and rdc-usb-windows commit `218924bc`,
`src/wdm/ehci/usbdi.c`, the GET_DESCRIPTOR and SET_DESCRIPTOR cases.

The layout follows the Windows 2000 DDK's `usbdi.h` and `usb100.h`. See
[USB interface collections](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/support-for-interface-collections),
[USB interfaces without collections](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/enumeration-of-interfaces-not-grouped-in-collections)
and [configuration selection](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-select-a-configuration-for-a-usb-device).
Host tests cover IADs, unassociated interfaces, function IDs, descriptor
views, shared configuration, interface descriptor routing, endpoint address
collisions, selection limits and removal. The
physical Brio on NT 4.0 and NT 3.51 is the guest reading for this path.

## 4. Beside native WDM (question 557)

Detect the installed `ks.sys` and each demanded name through the running loader, including systems with DirectX updates. Use module-qualified tables, exact spellings, transaction and rollback rules from records 0039 to 0042. Keep KS activation separate from the existing WDM version report. Before admitting any minidriver check the entire import set, including kernel, HAL and USBD. For example, the camera imports the cancel-safe queue functions, work items and WMI tracing. The WDM 1.20 matrix gives the cancel-safe queues on the native systems and classifies the two WMI trace names on 2000 as opt-in approximations. Use the existing WDM setting and refusal rules. Verify the tracing failure path with the camera before treating it as sufficient for capture.

| System | Baseline camera gaps | Binding plan |
|---|---:|---|
| Windows 98 first edition | 33 | Use `WKW120.VXD`'s detected-absent registration under `ks.sys` only for complete groups that pass the ownership rule below. The camera's native `KsGenerateEvent` and `KsUnregisterWorker` have to pair with the event and worker paths in use. Use an adopted-camera binding if the groups cannot share documented state. Without a `KS.SYS` the KS names read absent and the private group binds (section 4.1). |
| Windows 98 Second Edition | 17 | Use the same detection and registration. Its native initializer and factory APIs are present, but the camera's stream-pointer calls are missing. Require proof that a supported adapter can operate on the native queue. Otherwise use an adopted-camera binding for the whole AVStream group. |
| Windows Me | 0 | Let native KS answer the camera's entire KS set when detection confirms it. Still apply the WDM supplement for kernel gaps and verify XP callback and format behavior. |
| Windows 2000 | 5 | Extend the adopted-driver stub of record 0039 with a KS-and-USBD build and a generated native KS address table. Its own static imports must exist in every supported 2000 catalog for that build. Try native KS plus five compatible helpers first. If a helper needs unexposed native state, bind the coherent AVStream group privately to the supplement's AVStream provider for that adopted image. |

**Ownership rule.** A native object stays native while any native AVStream routine can reach it. For a missing helper, use documented native object and query interfaces, or facts the adapter owns from the real dispatch path under the same lifetime and lock rules. E.g., filter and pin parent helpers can cover documented cases of traversal where the object type and order are known. Test native file-to-object lookup and complete queued-byte counts explicitly. Do not derive them from private `FsContext` layout, a guessed offset, a synthetic IRP or an incomplete enumeration. Do not publish an approximation that makes a mixed object graph appear live. Close over dependencies of each object, event, worker and queue group before binding it. Refuse the camera if the group cannot be provided coherently.

**Adopted-camera binding.** On 2000 use the record 0039 stub to resolve that image's dependent group to one provider. The stub owns the untouched vendor image's mapping and keeps the system driver object and native WDM stack. On 98 FE/SE, if absent-only registration fails the ownership rule, qualify the per-driver loader-stub alternative of record 0039, section 3.1(b). It must be invoked by NTKERN for the adopted camera's own devnode. Resolve its native WDM and USB dependencies with VXDLDR and detected module/name addresses. Use the binder for the target image and privately select the complete KS group before calling its entry point. A first probe must demonstrate documented resolver availability, native device attachment and release of the mapping after final rundown. Keep registration absent-only for all other drivers. If this probe fails, the affected release leg remains open until an agreed route can preserve object ownership. Never register a duplicate system KS name or patch the native KS image.

### 4.1 Step 6 implementation limits

The adopted binding treats the KS imports as one group. It tries the
catalogued native names first. If the image requires a missing KS name,
it can bind privately only if the project supplies every KS import and
the image imports the AVStream initializer. The binder starts from the
original file for the private bind. Unsupported names and ordinals are
refused before entry. All camera event, worker and file and queue lookups
therefore follow the initializer's provider.

The Windows 98 family keeps its normal loader for non-adopted drivers.
The WDM tables retain their absent-only rules. A partial native KS group
cannot be supplemented by global registration. The 98-family devnode
probe must establish the VXDLDR lookup, real WDM attachment and final
mapping rundown before the kit enables private camera adoption. The
kit stages the probe without changing a device's loader. The probe uses
single-import detector images and the documented VXDLDR entry-point
service to obtain addresses. It keeps each loaded detector with that
driver's mapping until the target unloads. Unknown detection refuses
binding. The three camera USBD names on 98 FE and SE can resolve through
their decorated stdcall spellings when the undecorated name is absent.
The aliases are the three matching pairs already recorded in the 2000
USBD table. Me's native names win when detected.

On 2000 the private class probes pages and uses the native
`MmMapLockedPagesSpecifyCache` with BugCheckOnFailure false. The 98-family
probe can exercise native attachment and kernel buffers. Where the
system gives no `MmMapLockedPagesSpecifyCache` (the whole 98 family:
the stub passes no system lookup there), the private class maps a
user-mode buffer through `WKW120.VXD`'s user mapper, served to it by the
AVStream bridge (`WK_AVS_9X_API`, ABI 3): in the requesting thread the
range must lie in the Win32 arenas (400000h to C0000000h), it is locked
with `_LinPageLock` and `PAGEMAPGLOBAL`, every original page must then
read present and user (and writable for a range the class writes) in
`_CopyPageTable`, and the class uses the global alias; the unlock is
`_LinPageUnLock` of the alias page with `PAGEMAPGLOBAL`, valid in any
context (the Windows 98 DDK's `asyncw32` and `ndis3\packet` samples).
A failed check or lock is the probe failure `STATUS_ACCESS_VIOLATION`
and nothing stays locked. `MmMapLockedPages` and the 98 family's
`MDL_MAPPING_CAN_FAIL` behavior (record 0041, section 4.7) are not used
for user buffers. The bridge ABI rises from 2 to 3 with this entry; the
bridge and the stub still ship together.
The exception frame also contains over-limit semaphore notification.

Windows 98 first edition's medium carries the system's `KS.SYS`
(`DRIVER20.CAB`), but Windows installs it only with a class that needs
it, so a first-edition system may have none. rdc places no `KS.SYS`
there (maintainers: "No rdc KS.SYS"). A single-import detector that the
PE loader refuses because the one module it imports cannot be found or
loaded (`PELDR_ERR_IMAGE_UNDEFINEDDLL`, -12, Windows 98 DDK `VXDLDR.H`)
reads as detected-absent, as an undefined import does, and its alias
detector is not tried: a `ks.sys` the loader cannot load has no native
object either. With no `KS.SYS` every KS name is absent, so the camera
takes the private-group bind above, which rebuilds every KS slot from the
private provider. Every
other loader error still reads as unknown and refuses. Where Microsoft's
first-edition `KS.SYS` is installed by Windows' own `KS.Registration`
(as the camera's INF runs it) but not loaded, the detector reads -12
all the same and the private group binds: `wwx-ndisks-b98-98fe-r5`,
with first edition's `KS.SYS` (SHA-256
ee3656eed9045f0aa7b6de402e0c180922265f12be2342e7379e042e976fdb3b) in
`SYSTEM32\DRIVERS` and `KS.Registration`'s registry entries, gave
detector status 0xFFFFFFF4 in both starts. Whether the loader refuses
it for its folder or for an import of its own is not read, and neither
is a first-edition `KS.SYS` already loaded by another stream device.
The qualification image traces a refused detector's loader status.

On first edition the adopted camera's devnode starts at two points of
the boot. On the guest's first start NTKERN called the stub's
`DriverEntry` at `SYSSTATE_KERNEL32INITED` (50000000h, Windows 98 DDK
`VMM.H`) and the IFSMgr ring-0 read of the target image succeeded. On
every later start CONFIGMG starts the installed devnode at
`SYSSTATE_PREDEVICEINIT` (10000000h), before IFSMgr's own
`Device_Init` (their init orders are 16400000h and A0011000h), and
there the IFSMgr open did not return. First-edition
`IFSMGR.VXD` walks the DOS character-device chain for the target's
uppercase, space-padded basename (object 4, offsets 14166h to 1418Ch),
from a chain head (object 1, offset 5658h) that only its `Device_Init`
fills, from `int 21h` function 52h (object 3, offsets 0524h and 0673h to
0682h). The release image's `ZwCreateFile` at that point faulted
(exception 0Eh).

The image read therefore follows the boot phase, as Windows' own loader
does. Before `SYSSTATE_KERNEL32INITED`, `WKW120.VXD` reads the target
image through the route by which first-edition NTKERN has just loaded
the stub. NTKERN's devnode start (object 8, offset 03FEh) calls VXDLDR
service 0027:0012. That loader body (object 4, from offset 0304h)
prepares the V86 transfer space with V86MMGR services 0006:000Ah and
0006:000Bh. It opens the file with `int 21h` function 3Dh, mode 20h
(read, deny write; object 4, offset 0333h), seeks with 42h, reads with
3Fh in pieces of at most 8000h bytes and closes with 3Eh, each through
`Exec_VxD_Int` (VMM service 0001:008Fh). The DDK warns that
`Exec_VxD_Int`'s `int 21h` translation is not ready until DOSMGR and
IFSMgr finish their initialization (record 0009, section 2). The loader
uses it before then all the same, with its own transfer setup. The
reader repeats that setup and runs only where NTKERN has just used the
route, in the synchronous `DriverEntry` of the devnode start. It names
the file by its short (8.3) path, refuses an image over 16 MB as the
IFSMgr route does, and returns the untouched bytes to the
same binder, so the private KS group and the USBD aliases are
unchanged. If any call of the route fails, the stub returns
`STATUS_DRIVER_UNABLE_TO_LOAD` before binding. NTKERN then disposes of
the load and returns `CR_FAILURE` (13h) to CONFIGMG with no retry
(`NTKERN.VXD` object 8, offset 7D78h; object 6, offsets 06A4h to 075Dh).
From `SYSSTATE_KERNEL32INITED` on, the existing route stays: in the
qualification image IFSMgr's ring-0 file services, then `ZwCreateFile`
if IFSMgr refuses, and in the release image `ZwCreateFile`. Both images
carry the early reader. The rule follows the init state, not the
edition, and holds on Second Edition and Me as well, whose loaders take
the same transfer setup and DOS route: Second Edition's `VXDLDR.VXD`
(SHA-256 afced75d4cd710ae6e09840b53c26d81349caa2e52613d3062317ec5d1caf2fe;
object 4, offsets 0304h and 0542h; object 3, offsets 0230h and 02B0h;
object 8, offsets 1012h to 1045h) and Me's (SHA-256
e111b99b4908c2b24a27af7bc2cec34e155749499dc8eb081a30cc31fd94268c;
object 6, offsets 02A9h and 04E5h; object 8, offsets 0250h and 02D0h;
object 5, offsets 101Bh to 104Eh). The binary readings give the route
and its register contract; guest readings on a restart of first
edition, Second Edition and Me show that the call from `DriverEntry`
works (below). The qualification
image traces the init state, the route that served the image and each
DOS call's carry and error.

Readings: on the qualification images listed with the
[readings of the early image read](../testing/avstream-step-6.md#readings-of-the-early-image-read),
the first-edition restart reads the image by the DOS route
(`wwx-ndisks-ksk3-98fe-r7` and `wwx-ndisks-b98-98fe-r5`: init state
0x10000000, DOS functions 3D20h, 4202h, 4200h, 3F00h and 3E00h each with
carry 0 and AX error 0, `DriverEntry` NTSTATUS 0, probe PASS in both
starts; the capture client of `wwx-ndisks-b98-98fe-r5` ran on the first
start only and captured 8 of 8 frames there, so no capture after the DOS
route is read). The first start of each ran at init state 0x50000000
through IFSMgr. Second Edition
(`wwx-ndisks-b98-98se-r6`) and Me (`wwx-ndisks-b98-me-r6`) passed with
8 of 8 frames. On the final images
([readings on the final images](../testing/avstream-step-6.md#readings-on-the-final-images)),
every edition's restart read the image by the DOS route and the client
captured after it: first edition (`wwx-ndisks-ksk3-98fe-r8`, and
`wwx-ndisks-b98-98fe-r6` with its own `KS.Registration` staged), Second
Edition (`wwx-ndisks-b98-98se-r7`) and Me (`wwx-ndisks-b98-me-r7`) each
ran the second start at init state 0x10000000 with DOS functions 3D20h,
4202h, 4200h, 3F00h and 3E00h each with carry 0 and AX error 0, and the
capture legs captured 8 of 8 frames, passed the read pending at process
exit and captured 8 of 8 frames after it on both starts. The release
images passed the same capture leg on Second Edition on both starts
(`wwx-ndisks-b98rel-98se`). xHCI98 reads no file at this boot stage, so
it has no early DOS read to compare.

## 5. The Win32 capture client (question 558)

Build `AVSTEST.EXE` in `src/qa` in the style of `STRMTEST.EXE`. On NT 3.1 to 4.0, enumerate the host's enabled capture interfaces, select a driver and filter, open its `WDMIF` link, negotiate a capture format, and open the pin relative to the filter with the existing NT KS client pattern. On native WDM use native capture interfaces and KS requests; use platform-specific enumeration where necessary and accept a supplied interface path for guest diagnosis.

On Windows 95 use the shared WDMKIT video operation set in
[record 0053](0053-gateway-stream-pins.md). It defines the wire contract,
bounds, lifetime and enablement checks for the AVStream and STREAM.SYS
clients.

The client lists capture pins and formats, intersects the requested format, requests allocator framing, and sets ACQUIRE, PAUSE and RUN. Query the size of each pin's data range list before allocating its buffer. An undersized request returns the full list size with STATUS_BUFFER_OVERFLOW, which NT exposes as ERROR_MORE_DATA. For the NT Brio reading, AVSTEST's `/camera` selects the supported YUY2 format with the fewest pixels, or the smallest MJPEG format if there is no usable YUY2 format. It prints the negotiated compression and dimensions. `/yuy2 WIDTH HEIGHT` selects an exact offered YUY2 mode. Queue bounded reads, save the negotiated format and frame bytes to a requested file, and report sizes, timestamps, frame count and status. For the synthetic driver check the expected pattern. For the camera validate format, extents, frame boundaries and changes in the payload checksum. YUY2 is checked for the exact byte count and MJPEG for a nonempty payload within the negotiated buffer. The reading covers cancel while waiting, STOP with requests pending, restarting, filter close before pin close and device removal. Acceptance uses the KS client directly. DirectShow, KSProxy and a viewer are outside this task.

## 6. Implementation steps and host checks

Kernel images use MSVC 6.0 and the existing DDK and import-library choices in record 0028, freestanding with `-W3 -WX`, and NASM and JWlink where the VMM build requires them. The Win32 client uses Open Watcom 2 with the in-tree runtime. Put C host tests under `src/qa` and run them from `make check` with `-Wall -Wextra -Werror`. Use fake kernel, USB and loader adapters for deterministic fault and race cases. Keep each shipped image's import allow list and run the release and package import checks.

1. **ABI and binding.** Declare the required XP x86 layouts and calling forms. Add an export map grouped by object ownership and availability. Test sizes, offsets and callback calling form in the target compile, plus rejection and diagnosis of unavailable exports. Gate the first camera build on resolution of all 90 imports, including the non-KS ones.
2. **Object dispatch and automation.** Add the driver, FDO, factories, filter, pin and file dispatch; standard controls, automation, bags, events and workers. Test allocation failure at each parent/child step, callback failure and pending completion, instance limits, size queries, invalid node and table ranges, create/close order, event removal and registration rundown. Exercise the connected IKsControl interfaces, event set support and registration bounds, data-range retry, dynamic descriptor sizing and extended pin descriptors, required callback mutex ownership and device removal with open or pending instances.
3. **Streaming.** Add pin-centric processing, stream-pointer helpers, framing, clocks and the bounded filter-centric path. Test queue/clone refcounts, advance across variable frames, zero-length headers and invalid mappings, selection of process pins, re-entry, pending cancellation and single completion. Test clock resolution, discontinuities, pause/resume, allocator limits and valid and unsupported requests. Drive an original synthetic minidriver with a counted video frame in the same dispatch as a guest will use.
4. **USB and lifetime integration.** Exercise the existing VMM and NT paths against recorded requirements for the camera's video function. Test class-control and isochronous URB completion with short and failed packets, transfer cancellation, stop and restart, removal with an active callback and suspend/resume ordering. Record any missing USB operation before adopting the camera.
5. **Capture transports.** Build `AVSTEST.EXE` and the Windows 95 gateway extensions. Test pin-open ownership, read assembly and size and offset checks, multi-chunk frame delivery, cancellation and cleanup from another thread and clients exiting with active operations. Exercise native-style NT requests against the same synthetic class.
6. **Native supplement and packaging.** Qualify adapters and use the module tables and stub forms in section 4. Test varying native export sets, absent-only registration, full-group selection and refusal, safe fallback, failed registration rollback, per-service mapping/unload, WDM opt-in and package contents. Record any target-specific approximation before enabling it. Before accepting native user-mode METHOD_NEITHER requests, add exception handling around MmProbeAndLockPages and MmMapLockedPages with MDL cleanup on failure. Guard KeReleaseSemaphore against an over-limit event notification. Test exception status, cleanup and single completion on the native adapter. The kit carries only its own additions. Extend to a second identified video capture input after the first camera path is working.

## 7. Guest readings owed and limits (question 559)

On QEMU, record a synthetic patterned stream and the unmodified XP camera driver with a UVC device on Windows 95 OSR2, NT 4.0 and NT 3.51. The named physical input is the Logitech Brio 100 (`USB\VID_046D&PID_094C`) on passthrough. Call a QEMU passthrough run an emulator reading with a real USB device and identify its controller, interface, mode and rates.

On NT, use WDMHOST with the RDC USB Windows controller driver `rdcuehci.sys`
owning QEMU's ICH9 EHCI controller and pass the Brio through using
`usb-host`. Bind the video function by its function ID. The NT
camera-through-WINUSB leg is not applicable (section 3.5). Record a
deterministic emulated UVC input separately if used. On 98 SE, Me and 2000 run the same camera and client with the supplement, recording which provider satisfied each group. Read 98 first edition as well before claiming compatibility there. Exercise the synthetic path on NT 3.1 and NT 3.50 for the claimed hosted range. Use XP as a native control if a camera mode or callback sequence needs a reference.

For each camera run record the bind result, import resolution, published interface, negotiated format and alternate setting, multiple valid frames, timestamp behavior, cancel, STOP and restart, pending close and unplug. Test idle and active power transitions where supported. Verify a system KS client, such as an existing audio filter, still works with the native supplement present. On 98 SE and 2000 read both successful binding and clean refusal with a required group missing, and on Me verify that no KS export is added for the camera when all its names are present. Record a separate result for any available second capture driver with matching hardware or emulator model. Record single runs as single. The planned release 1 matrix leaves Windows 95 retail and camera capture on NT 3.1 and 3.50 unread (task 5.5-R and [the release 1 untested list](../testing/untested-later-release.md)).

Approximations are the reported resolution of the host reference clock, the bounded system-memory allocator and queue, and the copy-based Windows 95 transport with bounded in-flight reads. The WDM supplement's existing opt-in approximations still apply where used. No guarantee is made for custom DMA or clocks beyond the supported contract, full XP scheduling, advanced in-kernel filter graphs, all capture formats or all XP minidrivers. A missing queue, clock, power or USB behavior on the selected path is a gap to fix or record as a failed leg. Export coverage alone cannot close the reading.

## 8. Questions

The recommended options below are taken for this proposal under the maintainers' standing overnight instruction. They are the drafting agent's recommendations, for the maintainers to confirm.

- **554. Where the class lives.** (a) Extend the shared KS sources with host and native-WDM adapters. (b) Implement independent classes for the host and the supplement. **Recommended and taken (a).** This keeps the object and queue rules common and preserves the current legacy entry points.
- **555. Processing and first inputs.** (a) Start with pin-centric UVC, then a bounded filter-centric path with the synthetic minidriver and a second video driver if one becomes available. (b) Require a second vendor video driver and the full filter graph before the first capture. **Recommended and taken (a).** The inventory gives a pin-centric camera and the synthetic fixture can pin down queue and dispatch behavior without a second vendor dependency.
- **556. Frames and clocks.** (a) Use system-memory framing and the required clock interfaces, with measured host clock resolution and explicit refusal of unsupported requirements. (b) Require general DMA allocators and XP precision for the first capture. **Recommended and taken (a).** It fits the testable capture path and exposes the actual limits to the client.
- **557. Native KS ownership.** (a) Keep native coherent groups, add proved missing helpers and use the adopted-driver binding when a split group cannot share documented state. (b) Register overrides for native KS names. **Recommended and taken (a).** It keeps the system and other clients on their native provider and gives the adopted camera a single owner of each coupled group.
- **558. Win32 capture transport.** (a) Use raw KS on NT and native WDM and bounded marshalling over `WDMKIT` on Windows 95. (b) Require a DirectShow proxy on the hosted systems. **Recommended and taken (a).** One small program can read the resulting KS contract and the gateway can control buffer and object lifetime.
- **559. Acceptance.** (a) Require completed frames and end-to-end lifecycle readings for each target, with the named Brio passthrough leg and an emulated fixture where helpful. (b) Close the work at import binding and device start. **Recommended and taken (a).** Binding alone cannot demonstrate the queue, USB transport or capture result.
