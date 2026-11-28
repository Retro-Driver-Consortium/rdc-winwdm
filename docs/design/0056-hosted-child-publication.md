# 0056. Retry publication of hosted child devnodes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' blanket decision (roadmap question 11).

## 1. Evidence

In a Windows 95 OSR2 emulator reading, the xHCI root hub received
CONFIG_ENUMERATE and its storage child acquired a native devnode. The storage
stack started, reported its disk PDO and successfully registered an enumerator
on its own devnode. CONFIGMG accepted the reenumeration request, but the
enumerator never received CONFIG_ENUMERATE for that parent in the trace.

The fault leg created the disk before the storage function's device-driver
registration returned. Both legs used the same class-key route. The
registration log follows the call, and the storage stack's initial start
comes from the configuration handler supplied by that call. The missing
return line does not establish which native state CONFIGMG had set. The
failing leg's enumerator registration and reenumeration both used the
storage function's own handle.

The Windows 95 DDK's PNP.DOC, the CONFIGMG_Reenumerate_DevNode entry, says the
normal call is asynchronous and validates the devnode later. CR_SUCCESS is
therefore submission evidence. The observed fault in WINWDM is that it stops
checking for publication on that result and later identical BusRelations
answers do not trigger enumeration. The traces leave CONFIGMG's reason for
omitting delivery unknown.

## 2. Retry through native appy work

Keep the first addition request in the relations pass so boot enumeration
can proceed as before. If a valid child ID still has no native handle after
the request returns, give the normal callback 20 ms before offering a
follow-up through the native appy work in record 0004, section 3.9.1.
This uses CONFIGMG's application-time delivery and the existing handle,
state and descendant-removal checks. A callback delivered in the meantime
satisfies addition-only work once all publishable children have handles.
When an appy-time request returns success with a child still unpublished,
allow the same bounded retries as for a refused native call. A subsequent
bus change may request publication again after the budget expires.

Reenumeration owed after removal still runs even with no unpublished
child. The callback owns native child creation, and the in-process tree
keeps its inline enumeration.

## 3. Readings

The PnP lifecycle host model will accept a normal request without
delivering it, then deliver it at appy time. It will also deliver the
original asynchronously before retry, and exercise the retry bound
when accepted requests never publish the child. The existing tests
cover the removal and replug paths. In the OSR2 guest, read the stock
stick leg with the default IDE CD-ROM and the rebuilt shipping shim.
Require the disk devnode, IOS attachment, drive letter, read and write
compares, and pull and replug. A diagnostic reading can show whether
the first or the follow-up request publishes the disk.
