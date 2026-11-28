# 0061. Retry NT wizard group creation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' decision on proposed design records (roadmap question 11), by independent review.

**Roadmap:** task 0.10-R, NT 4.0 Setup and Info target cycles.

Both NT 4.0 emulator cycles installed and ran the WDM 1.00 kernel, then
uninstalled it and attempted WDM 1.05. DdeConnect succeeded in the second
Setup in both cycles. The first XTYP_EXECUTE, [CreateGroup(WINWDM)],
returned DMLERR_NOTPROCESSED (0x4009). Microsoft's DdeGetLastError
reference distinguishes this from DMLERR_NO_CONV_ESTABLISHED (0x400a).
Both kernel selections call WkGroup with the same arguments. The
readings isolate a failure of the shell operation on reinstall. They
give no reading of the shell's internal reason for rejecting the command.

On NT 4.0 and later NT, repeat only CreateGroup on DMLERR_NOTPROCESSED,
using the same conversation. The command can also open an existing group.
Pause 250 ms between attempts, with a single five-second budget for
the first execute, the waits and all retries. Other transaction errors,
AddItem, DeleteGroup, connection failures, NT 3.x and Win16 keep their
existing behavior. If allocating the PROGMAN string handle fails, stop and
release the DDE instance. A permanent failure still rolls back Setup, and
record 0054 still requires group registration before Setup publishes
the Add/Remove Programs entry.

The host test supplies the DDE results and clock. Check immediate success,
success after rejection, an exhausted budget, an unrelated failure, a
failed shortcut, and the NT 3.x and uninstall paths. Build with Open
Watcom and check the import lists. Rerun both NT 4.0 emulator cycles with
QA tracing of the retry and the final result, including the kernel
comparisons and Add/Remove Programs checks.
