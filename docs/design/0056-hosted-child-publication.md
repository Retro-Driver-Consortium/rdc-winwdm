# 0056. Enumerate hosted children through CONFIGMG

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.
Roadmap: none in WINWDM. The storage guest reading is task 5.3-R in
rdc-usb-function-drivers.

## 1. Evidence

On Windows 95 OSR2 the same WINWDM and storage images created a GenDisk
devnode in the xHCI fault control (debug log lines 446 and 465) and did
not create one in the stick run (line 144 recorded success without an
enumerator callback). In the fault control, storage driver registration
returned at line 826, after the disk devnode and IOS boot-complete event.
Waiting for registration to return before publishing a child can
therefore leave CONFIGMG waiting on the very child that is withheld.

The Windows 95 DDK (see provenance, NDIS), DOCS/PROGUIDE/PNP.DOC,
SHA-256 5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157,
describes bus devloader registration and asynchronous reenumeration
with deferred handle validation. INC32/CONFIGMG.H, SHA-256
842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4,
defines CM_REENUMERATE_NORMAL as zero. A successful submission does
not establish that CONFIG_ENUMERATE was delivered.

## 2. Publication protocol

On the CONFIGMG backend, register the enumerator before registering the
driver. With image files available and outside a scheduler pass or native
appy call, CONFIG_START waits up to 30 seconds for hosted startup and
reports the result. Before files are available or where waiting would
reenter the scheduler, defer startup as before. The in-process tree keeps
its deferred start and immediate reenumeration from the PnP worker.

CONFIG_ENUMERATE asks the PnP worker for BusRelations and publishes the
resulting child devnodes inside the callback. Check the owner's native
handle and started state again after the wait. A callback that cannot
wait can publish the children already discovered. The callback does
not send a second reenumeration to publish its own results. Driver
registration may still be active while the callback creates the children.
A deferred start or later child-set change may request ordinary
reenumeration through the existing appy slot. Retry within the existing
three-attempt budget when children remain unpublished after a request,
including when the service accepts the request. A separate callback can
retire publication debt by creating the children before the retry.
Preserve the ordering of native removals and their refresh, and
discard stale work on removal.

## 3. Readings

Model CONFIGMG delivering enumeration after a successful start while
driver registration waits for the child. Model ordinary reenumeration
delivered after appy time, accepted requests without delivery, early and
late children, and a stopped or removed owner or disappearing child.
Read Windows 95 OSR2 with the default IDE CD-ROM and the shipping shim.
Require the disk devnode, IOS attachment, drive letter, read and write
compares, and pull and replug. Use the diagnostic image to check callback
order and driver registration return.
