# 0080 - Retry failed network devloaders after WKN51 publication

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed.

The cold-start readings in [the NDIS host test record](../testing/ndis-host.md#26-cold-start-with-an-installed-usb-miniport)
show the installed USB network adapter with Problem 02 and no miniport
initialization. Publication during Device_Init may come after the first
load request. Problem 02 identifies a failed devloader and does not
identify the loader error.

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
error. A positive pre-publication count followed by a successful
retry and miniport initialization supports the timing hypothesis.

Only successful registration with a table handle arms the pass.
Init_Complete asks CONFIGMG to run it at appy time. Walk the live tree
from the root. Retry a node with DN_HAS_PROBLEM and
CM_PROB_DEVLOADER_FAILED only if its hardware key has a REG_SZ Class of
Net (ignoring ASCII case) and its software key has a nonempty,
terminated REG_SZ NTMPDriver. This bounds the retry to failed Net
devnodes with an installed NT-form driver. It does not match individual
PE imports. Obtain the hardware registry key with Get_DevNode_Key so
each CM_SETUP_DOWNLOAD request can be logged with its key and CONFIGRET.
Consume the arm before queueing in case CONFIGMG calls back inline.

The Windows 98 SE DDK headers in the reference list give the interfaces
and flags: VMM.H for Init_Complete, CONFIGMG.H and CONFIGMG.INC for the
services, registry scopes and CM_SETUP_DOWNLOAD, CFG.H for the status
and problem code, and VMMREG.H for the registry type.

The host harness exercises the two observations, the pending callback,
retry eligibility and logging, unavailable CONFIGMG, failure to publish
and repeated Init_Complete notifications. Altered copies check those
assertions. The guest reading will compare the pre-publication and
retry counts, setup results and USB miniport initialization on cold
start on Windows 98 First Edition, Second Edition and Me.
