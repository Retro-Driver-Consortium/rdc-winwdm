# 0176 - Refresh child properties after CONFIGMG publication

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by the independent deciding review of the lane.

## Child publication

The initial PDO queries determine the identity used for publication. A PDO
that needs to open its hardware key during a query cannot do so until
WINWDM has saved the CONFIGMG handle.

On Windows 95 with CallAtAppyTime, after the enumerator saves the CONFIGMG
handle and writes the registry values, it checks the child's binding before
queuing a serialized PnP request for that publication generation. Other
hosts keep their initial queries only. An NTMPDriver, *WDMKIT DevLoader,
DeviceVxDs binding or *IOS DevLoader prevents queueing. An absent software
key or a temporarily unreadable binding allows the initial request to be
queued for the worker to recheck.

Only a new, unclaimed child without a pending start or an assigned driver
is eligible. While its asynchronous property request is queued or running,
a synchronous CONFIGMG caller receives DEVICE_BUSY and CONFIG_TEST returns
WK_CR_REMOVE_VETOED. The pump cannot service everything a pending PDO IRP
may need. A delayed refresh retry rechecks eligibility before queueing
and taking the pump blocker. The worker also rechecks eligibility, generation, handle and full device ID
before each query and before applying the results. LocateDevNode must
resolve the full device ID to the same handle. The parent must be
started and shutdown must not have begun. The original identity stays
in use. An unanswered query preserves the corresponding saved property.

A changed description is written to DeviceDesc before replacing the saved
text. A failed write leaves both saved properties intact while another
attempt remains. The three attempts are at least 250 ms apart. If writes
keep failing or the later queries return no text, the last attempt keeps
the saved description, applies capabilities if available, and can still
arm READY because the text IRP gave the PDO its chance to name itself.

## Native setup

The PnP thread waits at least 250 ms and for the parent to finish
publishing before checking native status. The native application-time slot
gives due media work priority. The worker and callback require an explicit
absent NTMPDriver and a readable software DevLoader on the named-PDO
eligibility table, compared case-insensitively. The table contains *vcomm.
*IOS, *WDMKIT, other loaders and unreadable keys cannot receive READY.
The callback rechecks eligibility, publication generation, identity
(including the LocateDevNode match) and native status. It calls READY only
when DN_HAS_PROBLEM is set and the problem is CM_PROB_FAILED_START (0x0A),
CM_PROB_DEVLOADER_NOT_READY (0x17), CM_PROB_VXDLDR (0x14) or
CM_PROB_TOO_EARLY (0x1A). It records the result and ensuing status.

If submission is refused or the callback is deferred, the worker allows
up to three re-arms, each delayed by at least 250 ms and subject to the
same eligibility checks. Once Setup_DevNode is attempted, its result does
not trigger another call for that publication.

Creation and adoption advance the node's publication generation. A
matching existing handle found during adoption invalidates deferred work
on the previous node even when the full device ID is identical. Removal
callbacks, native removal completion, subtree removal and node retirement
invalidate deferred work on the affected nodes. Re-creation through WINWDM
always advances the generation. An unclaimed child has no CONFIG_REMOVE
handler, so the LocateDevNode check rejects stale handles. A re-creation
that bypassed WINWDM and reused both the handle and full ID would be
indistinguishable.

## Checks

The fake CONFIGMG tree exercises publication, a pending property IRP ahead
of a synchronous request, refused DeviceDesc writes followed by success or
exhaustion, a refused write followed by unanswered text queries, a binding
read that recovers after publication, a child with no software key, a
binding installed before a retry without vetoing CONFIG_TEST, unchanged
query counts on the local tree and
the VMM 4.10 path,
and media and child setup due in one pass. A steady-state hosted child
leaves CONFIG_TEST and the synchronous pump available. The worker defers
an armed refresh retry and READY while the parent is publishing children.
The tests also cover delayed READY for *vcomm, a disabled child, storage
and binding exclusions, status and identity checks, same-handle and
same-ID adoption, removal, shutdown, refused or deferred delivery, and
retry exhaustion.
Run both VMM PnP host tests and the repository quick checks.
