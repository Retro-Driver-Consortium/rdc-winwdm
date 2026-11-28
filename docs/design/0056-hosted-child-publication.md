# 0056. Publish hosted children after driver registration

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.
Roadmap: none in WINWDM. The storage guest reading is task 5.3-R in
rdc-usb-function-drivers.

## 1. Evidence

CONFIGMG can call the configuration handler supplied to
CM_Register_Device_Driver before that service returns. CONFIG_START queues
WDM startup, which queues BusRelations. The relations worker previously used
the presence of a native handle as sufficient permission to register an
enumerator and request reenumeration on that handle.

In the first traced Windows 95 OSR2 emulator reading, CONFIGMG delivered
the hub's ordinary reenumeration and created the storage function node.
The storage function reported its disk PDO and got success from ordinary
reenumeration without a matching callback. The storage driver's
registration return was not logged. In the detailed trace with the gate,
the hub's registration returned before its BusRelations completed.
CONFIGMG called the PCI parent's enumerator. WINWDM then registered the
hub's enumerator and got success from ordinary reenumeration without a
callback for the hub. The storage function node was never created.

The Windows 95 DDK (see provenance, NDIS) file `DOCS/PROGUIDE/PNP.DOC`,
SHA-256 `5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157`,
describes flag zero as asynchronous, with deferred handle validation.
`INC32/CONFIGMG.H`, SHA-256
`842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4`,
also defines CM_REENUMERATE_SYNCHRONOUS as 1. In the kit's
`DEBUG/CONFIGMG.VXD`, SHA-256
`6c40cead9a151ffe0fc9ff43608d5627ffc6f35fcf7b6200c1d3bdd7b0eeef6b`,
service 00330033h accepts bit zero and takes a separate call path that
returns its callee's result. Flag zero takes the queue path and returns
success. The OSR2 emulator still owes a reading of native delivery.

## 2. Publication protocol

Keep the registration gate. WDM startup and BusRelations may run before
CM_Register_Device_Driver returns. Once the parent is started and its
registration has succeeded, schedule native child publication through the
appy slot from record 0004, section 3.9.1. This covers relations learned
before and after registration. Register the enumerator when needed, then
use the synchronous flag when there are children to publish. The slot
runs outside the PnP scheduler pass because CONFIGMG can call back inline.
A removal-only refresh retains flag zero. The in-process tree keeps its
immediate enumeration in the PnP worker's busy section.

The post-registration callback in the trace names the hub's parent,
which gives no assurance that pre-registering the hub's enumerator would
deliver the hub's children. Setup_DevNode handles reconfiguration and
downloads. Run_Detection does device detection. Process_Events_Now
drains global events and can override CONFIGMG locking, according to
PNP.DOC. The per-node service is sufficient for explicit publication.

Recheck the parent's registration, state, handle and device ID before
queued appy work runs. Cancel publication-only work when no publishable child
remains. Preserve native removal and its reenumeration ahead of addition
work. A stop defers publication until restart, and removal discards it.
The enumerator callback still owns native child creation. An accepted
request is not repeated to poll for delivery. Removing an unpublished child
does not request a refresh of native state. An unpublished sibling can
still be delivered by a later callback or requested on a later child-set
change.

A failed registration leaves publication pending for a later successful
registration and start. If the registration call never returns, the gate
cannot publish those children. There is no timeout or recovery for a
registration stuck inside CONFIGMG.

## 3. Readings

Exercise reentrant CONFIG_START and a completed BusRelations before
registration returns, early CONFIG_ENUMERATE, a failed registration
followed by a successful registration of the same handle, one publication
after success, a stopped or removed parent, a vanished child and descendant
removal debt while publication is queued. Model flag zero as queued and flag one as inline during appy time.
Exercise cancellation when an
independent callback publishes the child before the deferred request is
submitted. Read the OSR2 stick leg with the default IDE CD-ROM and the
shipping shim. Require the disk devnode, IOS attachment, drive letter,
read and write compares, and pull and replug.
