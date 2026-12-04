# 0080 - Retry failed network devloaders after WKN51 publication

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Early publication is the shipped default (maintainers).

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
after Device_Init publication.

## Retry and diagnostics

Immediately before adding the table in Device_Init, query CONFIGMG for
counts of live Problem-02 nodes and the Net-class subset. Repeat before
the retry pass changes any node. Report an unavailable root separately
from a zero count. The CONFIGMG observations identify a devloader failure.
Use the PE loader trace below to check for a load attempt and its result.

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
the full DN status word and whether Problem 02 is still present. A failed
status read reports the problem as unknown.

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

## Optional PE loader trace

Set the REG_DWORD LoaderTrace to 1 under
HKLM\System\CurrentControlSet\Services\VxD\WKN51 before boot.
Setup writes 0 and the installer-less rig writes 1 with --loader-trace.
A missing value, an invalid value or a failed registry read leaves tracing
off. Read it with FullLookupProbe in Sys_Critical_Init, and use the
Device_Init read if the early read did not enable it. An enabled observer
stays resident through appy-time retry and later device plugs.

Hook the Windows 98 SE DDK VXDLDR.H service entries _PELDR_LoadModule
(07h, three arguments), _PELDR_LoadModuleEx (11h, four arguments),
_PELDR_LoadModule2 (12h, eight arguments) and _PELDR_GetProcAddress
(0Bh, three arguments). The LoadModule2 entry is the one observed in
NTKERN (record 0044, section 2). Use the service table ordinal and the
eight-argument prototype: the DDK's inline body's call names LoadModuleEx.
Use VMM.INC Hook_Device_Service and its HOOK_PROC header, as the
AddExportTable observer does. Keep the chain slots and thunks in the
single resident code object. The post-call hook calls the previous handler
once with a copy of the original argument frame on the same stack and
with the entry registers and flags restored. Save the returned registers
and flags around observation, and return with the caller's arguments
untouched. Each service has its own chain slot.

Emit the image path and the returned status through WkW120Debug after each
load. On undefined import (-9) and undefined DLL (-12), read the
corresponding LoadModule2 output buffer within its supplied size. The
older load services have no name output. Log zero returns from the
public GetProcAddress entry with its handle and name argument. This sees
service calls; the DDK exposes no separate hookable entry for the PE
loader's internal import resolver. Keep reads bounded and check page
presence while copying into resident-stack buffers.

The host harness checks the gate, the load results and returned names,
and the lookup failure. The altered-copy check assembles the thunks and
checks the chained argument frames, register and flags saves, and stack
restoration. A guest reading compares the pre-publication load, the
appy-time retry and insertion after boot. It also checks whether the
loader supplies the failed import or DLL name.

## Publication before NDIS devloader registration

A single reading of the First Edition NDIS.VXD init code found the
NDIS.SYS and TCPIP.SYS table adds followed by
_CONFIGMG_Register_DevLoader with the NDIS DDB. The Windows 95 DDK
PNP.DOC describes registration making nodes waiting for that devloader
eligible for PNP_NEW_DEVNODE. The Second Edition and Me readings in
section 25 of the test record show the table adds during NDIS Device_Init.
The timing of the registration on those systems still needs a reading.
The Second Edition NTKERN loader adds its module record and driver
object only after the image loads. The cold status word 088006A4h in
the test record includes NT_ENUMERATOR and ENUM_LOADED. After replug
the word 08000620h lacks both. This is consistent with a first failure
in NTKERN and a later failure in an earlier devloader stage. Trace the
loads before drawing a conclusion about state retained by native NDIS.

Hook CONFIGMG service 32h at Sys_Critical_Init when early publication
is enabled or LoaderTrace is 1. CONFIGMG.H declares the two cdecl arguments
(PVMMDDB, ULONG). The pre-call observer reads the DDB passed by the
caller. With LoaderTrace it logs the eight-byte DDB name, with trailing
padding removed. With early publication enabled it matches device ID
0028h and name NDIS before running the existing detector and
publication pass.
The thunk tail-chains to the previous handler with the original
stack, registers and flags. At Device_Init disable the early path and
unhook the observer unless tracing is active. A failed unhook leaves
the chain intact. The registration observer's install window is
Sys_Critical_Init. The PE loader trace has its separate Device_Init
fallback.

Early publication is on by default (maintainers). Setup leaves EarlyPublish
unset. A successful Sys_Critical_Init read of EarlyPublish as REG_DWORD 0
under the LoaderTrace service key disables early publication for guest
comparisons. A missing value, an unreadable value, another type or a
nonzero DWORD leaves early publication enabled. The pass is guarded
during execution and after a successful registration. If it
never publishes, Device_Init attempts the normal pass. The publication
log names the path. A successfully published early table suppresses
the appy-time retry. The retry remains for Device_Init publication.

The early pass assumes the native NDIS export tables and the existing
VMM and PE loader services are usable when NDIS registers its DDB.
Detectors bind and release images. The normal library initialization
sets up its own state, including the native lookup callback and spin
lock, without new calls into NDIS. Keep power callback initialization
at Device_Init. The first devloader dispatch may call native NDIS
through the miniport as it would for any native miniport at that point.
The experimental path relies on the system maintaining that contract.

Host cases cover disabled gates, DDB identity, repeated registration,
publication before chaining, fallback after a missed or failed early
pass, and retry suppression after early success. For a guest reading,
compare otherwise identical cold boots with EarlyPublish set to 0 in
one and absent in the other.
With tracing enabled, compare the native table adds, NDIS devloader
registration, the first fixture load and any retry or replug load.
Record the fixture initialization and devnode status on each host.
