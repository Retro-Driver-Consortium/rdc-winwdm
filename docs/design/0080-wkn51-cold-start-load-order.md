# 0080 - Retry failed network devloaders after WKN51 publication

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (roadmap
question 11), following independent review of the READY action and
its CONFIGMG references.

The cold-start readings in [the NDIS host test record](../testing/ndis-host.md#26-cold-start-with-an-installed-usb-miniport)
show the installed USB network adapter with Problem 02 and no miniport
initialization. In the follow-up QEMU readings of build 359ae49c, First
Edition and Second Edition each had one Net devnode with Problem 02
before publication and again at appy time. CM_SETUP_DOWNLOAD returned
CR_SUCCESS for the installed USB adapter without any miniport loader
output. The later Second Edition CONFIGMG dump still shows Problem 02.
This establishes the load order and shows that the download request
did not recover the devnode. Problem 02 identifies a failed devloader
and does not identify the loader error.

## Earlier publication

Section 12 of the test record shows that at order 16210000h, before
CONFIGMG's 16400000h, Windows 98 Second Edition and Me both accept an
independent test export table, but the native NDIS detector fails with
PELDR_ERR_IMAGE_UNDEFINEDDLL (-12). Both detectors bind at 54002001h,
after native NDIS Device_Init. Section 25 observed native NDIS table
registration during Device_Init on Second Edition and Me. First
Edition uses the same late loader (record 0044, section 3.3.2) and
requires positive results for its native miniport and intermediate
driver gates. The early timing experiment did not cover First Edition.

An earlier descriptor or Sys_Critical_Init publication could advertise
entries before their native dependencies exist. The real table uses
detectors to exclude native names, select the library and validate the
First Edition control pair. Its entries point into a library that also
imports native NDIS. A two-step scheme would need an early set of
names known to be absent on all three hosts and callable entry points
that work even if a miniport calls them before the native library can
bind. The temporary-table probe only demonstrates publication of an
independent export, and the PCnet readings do not establish that every
first devloader attempt follows WKN51. The record has no demonstrated
CONFIGMG dependency that would defer these attempts until the late
table is ready. Keep the existing descriptor order and use one retry
after publication.

## Retry and diagnostics

Immediately before adding the table in Device_Init, query CONFIGMG for
counts of live Problem-02 nodes and the Net-class subset. Repeat before
the retry pass changes any node. Report an unavailable root separately
from a zero count. The VxD cannot see the miniport's first PE loader
error. Use the miniport's loader output to confirm a new load attempt.

Only successful registration with a table handle arms the pass.
Init_Complete asks CONFIGMG to run it at appy time. Walk the live tree
from the root. Retry a node with DN_HAS_PROBLEM and
CM_PROB_DEVLOADER_FAILED only if its hardware key has a REG_SZ Class of
Net (ignoring ASCII case) and its software key has a nonempty,
terminated REG_SZ NTMPDriver. This bounds the retry to failed Net
devnodes with an installed NT-form driver. It does not match individual
PE imports. Obtain the hardware registry key with Get_DevNode_Key so
each retry and status reading can be tied to the installed instance.
Consume the arm before queueing in case CONFIGMG calls back inline.
Log the queue CONFIGRET once. Log each retry action and status
CONFIGRET with the hardware key, including the parent lookup. Report
whether Problem 02 is still present, or unknown if a status read fails.

## Retry stages

1. Call _CONFIGMG_Setup_DevNode with CM_SETUP_DEVNODE_READY (0).
   The [Windows 95 DDK service reference](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2556.HTM)
   describes READY as reenabling a devnode that had a problem and
   DOWNLOAD as requesting information from its enumerator. The Windows
   98 SE DDK retains both actions. Read the same devnode's live status
   even if setup returns an error. READY alone has not been shown to
   rerun the loader for a devnode already in Problem 02.
2. Only if the status read succeeds and still shows DN_HAS_PROBLEM with
   CM_PROB_DEVLOADER_FAILED, obtain the parent with _CONFIGMG_Get_Parent
   and ask _CONFIGMG_Reenumerate_DevNode (33h) to reenumerate it once.
   CONFIGMG.H and CONFIGMG.INC define CM_REENUMERATE_NORMAL (0) and
   CM_REENUMERATE_SYNCHRONOUS (1). Use NORMAL for the DDK's asynchronous
   call. Read the original devnode's status again before leaving the
   stage, including when the parent lookup or request fails. This is
   an immediate observation and enumeration may still be pending.
   Reenumerating the parent can also revisit sibling devices.

Both stages run in the single appy-time pass for the boot. Each eligible
devnode gets at most one READY call and one parent reenumeration request.

- A separate _CONFIGMG_Set_DevNode_Problem override would change the
  recorded failure before CONFIGMG decides how to reenable the problem
  node. READY accepts that node directly and needs no extra service.
  Clearing the code before another DOWNLOAD would still request
  enumerator information.
- Querying and removing the subtree before reenumerating the parent
  could force rediscovery, as unplugging and reconnecting does. It can
  be vetoed, affects any descendants, and would require locating the
  instance again because its live handle may change.
- CM_SETUP_UPDATE_AND_REPORT and CM_SETUP_WORK are absent from the
  Windows 98 SE DDK's ring-0 setup flag list.

The DDK headers in the reference list give the interfaces and flags.
VMM.H gives Init_Complete. CONFIGMG.H and CONFIGMG.INC give the service
signatures or slots and the registry scopes and setup flags. CFG.H
gives the devnode status flag and problem code, and VMMREG.H gives the
registry type.

The host harness exercises the two observations, the pending callback,
retry eligibility, a node that recovers after READY, a node that
recovers only after parent reenumeration, a failed status read,
unavailable CONFIGMG, failure to publish and repeated Init_Complete
notifications. Altered copies check these assertions. The next cold
start reading on Windows 98 First Edition, Second Edition and Me will
compare the counts, both stages' results and miniport loader output.
Record whether the miniport initialized and the devnode started.
