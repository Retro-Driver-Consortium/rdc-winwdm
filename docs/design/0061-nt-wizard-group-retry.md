# 0061. Retry NT wizard group creation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' decision on proposed design records (roadmap question 11), by independent review.

**Roadmap:** task 0.10-R, NT 4.0 Setup and Info target cycles.

Both NT 4.0 emulator cycles installed and ran the WDM 1.00 kernel, then
uninstalled it and attempted WDM 1.05. DdeConnect succeeded in the second
Setup in both cycles. The first XTYP_EXECUTE, [CreateGroup(WINWDM)],
returned DMLERR_NOTPROCESSED (0x4009). Microsoft's [DdeGetLastError reference](https://learn.microsoft.com/en-us/windows/win32/api/ddeml/nf-ddeml-ddegetlasterror)
distinguishes this from DMLERR_NO_CONV_ESTABLISHED (0x400a).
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
success after rejection, time spent in the first execute, an exhausted
budget, an unrelated failure, a failed shortcut, and the Windows 95,
NT 3.x and uninstall paths.

From the repository root, with Open Watcom and the built runtime objects
under `qa-output/rt`, run:

```sh
python src/installer/build_gui.py --nt3-only --qa-install-trace --out qa-output
```

Use a separate output directory. This builds only `NT3/SETUP.EXE` and skips
kernel and component staging. Check the import lists and use this Setup
in both NT 4.0 emulator cycles, including the kernel comparisons and
Add/Remove Programs checks. Each installation attempt clears
`%WINDIR%\WKINST.TXT`. If Setup traces a retry or a failure, the file
retains those events and the final result of that attempt. A successful
attempt with no trace events leaves no file. Capture each selection's
trace before the next installation. The host tests of the trace file
replace the service calls and do not exercise the service diagnostics.
