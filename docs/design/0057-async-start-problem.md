# 0057. Report deferred CONFIG_START failures to CONFIGMG

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed, awaiting independent review.
Roadmap: none. This corrects failure reporting in record 0004.

CONFIG_START acknowledges a queued start before WDM creates or starts
the stack. If that start fails, CONFIGMG has already accepted the
callback result and can show a started devnode with no WDM stack.

Route each terminal startup failure through one helper and set NODE_FAILED.
For a deferred failure, report CM_PROB_FAILED_START (10) through
_CONFIGMG_Set_DevNode_Problem. Use normal flags to preserve any problem
CONFIGMG has already assigned. In a Windows 98 SE QEMU reading, native
CONFIGMG reported code 10 after a failed WDM start and code 2 after a
failed devloader. See `docs/testing/avstream-native-rig.md` at commit
`3cdfcc0f` for the reading.
Check the loaded CONFIGMG descriptor's service count before invoking
the service, as the VWIN32 worker check does for its service. Log
startup failure if the service is missing or refuses the report. Windows
95 retail and OSR2 lack the setter. The synchronous hosted-child publication
path closes the gap when CONFIG_START returns the failure itself. A deferred
failure remains logged and CONFIGMG can still show the devnode as started.
Skip nodes whose native handle has been retired. The Windows 98 SE DDK
headers and service availability readings are in
[references](../references/README.md).

If CONFIG_START cannot queue the first request, return CR_OUT_OF_MEMORY
to CONFIGMG. A failed requeue at Init_Complete follows the deferred
failure path because CONFIGMG already received success. Keep the
existing asynchronous scheduling and stack rollback. A synchronous
CONFIG_START implementation reports failure in its callback result.
The worker passes an explicit deferred flag from the presence or absence
of a synchronous completion. Inline synchronous requests pass false.
After a successful restart, the helper clears a problem it published if
that devnode still reports code 10. It uses problem zero and the override
flag to replace the existing problem.

Host tests drive CONFIG_START through failures in stack assembly and
IRP_MN_START_DEVICE. Check the devnode, problem number and flags, that
restart clears the reported problem and leaves an unrelated problem in
place, that missing services make no native setter call, and that a native
refusal is logged. Exercise the request allocation failures.
