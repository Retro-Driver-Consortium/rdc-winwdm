# 0057. Report deferred CONFIG_START failures to CONFIGMG

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed by independent review under the blanket decision.
Roadmap: none. This corrects failure reporting in record 0004.

CONFIG_START acknowledges a queued start before WDM creates or starts
the stack. If that start fails, CONFIGMG has already accepted the
callback result and can show a started devnode with no WDM stack.

Route each terminal startup failure through one helper. Set NODE_FAILED
and report CM_PROB_DEVLOADER_FAILED for the native devnode through
_CONFIGMG_Set_DevNode_Problem. Use normal flags to preserve any problem
CONFIGMG has already assigned. The ring-0 header lists FAILED_START,
but the Windows 98 SE CFG.H labels that code Windows 95 only. Use the
code for a failed devloader on the systems that expose the setter.
Check the loaded CONFIGMG descriptor's service count before invoking
the service, as the VWIN32 worker check does for its service. Log
startup failure if the service is missing or refuses the report. Skip
nodes whose native handle has been retired. The Windows 98 SE DDK
headers and service availability readings are in
[references](../references/README.md).

If CONFIG_START cannot queue the first request, return CR_OUT_OF_MEMORY
to CONFIGMG. A failed requeue at Init_Complete follows the deferred
failure path because CONFIGMG already received success. Keep the
existing asynchronous scheduling and stack rollback. A synchronous
CONFIG_START implementation reports failure in its callback result.
Only deferred requests use the problem setter.

Host tests drive CONFIG_START through failures in stack assembly and
IRP_MN_START_DEVICE. Check the devnode, problem number and flags, that
success and missing services make no native setter call, and that a
native refusal is logged. Exercise the request allocation failures.
