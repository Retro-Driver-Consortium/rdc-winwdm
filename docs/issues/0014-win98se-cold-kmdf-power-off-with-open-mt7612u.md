# 0014 - Windows 98 SE and Me: shutdown stalls with a routed USB Wi-Fi adapter live

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, known issue in v1.3 with a workaround (maintainers); the fix is a release 2 task (roadmap task 7.14). QEMU emulator readings; the cause is located but not determined. On kit 11 the stall was also seen on Windows Me with the real TP-Link Archer T2UB Nano adopted (a manual reading by the maintainers).

## On what

Windows 98 Second Edition, a USB Wi-Fi adapter whose Windows 7 NDIS 6 driver is adopted through route B (`WKN6R.SYS`, design record 0119), with the adapter live (started, the vendor image running) when the system shuts down. Read on QEMU with the MediaTek MT7612U model and the own KMDF framework started cold (design record 0146).

Windows Me, on kit 11: with the real TP-Link Archer T2UB Nano (its Windows 7 driver `rtwlanu.sys`, route B) adopted, shutdown or restart can stall at the logo as well (a manual reading by the maintainers). In that reading, after a reset the passed-through adapter stayed stuck until the computer was fully powered off. In the earlier emulator readings Me with the MT7612U powered off and bound again at the next start.

Not affected, as read: PCI adapters on 98 Second Edition, the Intel 4965 on route B (`se98hang-iwl98se-r2`, clean power-off) and NDIS 5 PCI adoption. Not read: the real TP-Link T2UB Nano on 98 Second Edition shutdown (it started under route B only after the fix of issue 0021, and no shutdown reading of it is recorded); Windows 98 First Edition.

## What was observed

With the adapter live, a request to power the system off stalls at the shutdown logo; the system does not finish shutting down by itself. With the adapter disabled before the request, it shuts down normally and the adapter binds again at the next cold start.

## Evidence

- Test kit 15: the control `cold98-se-setup-k15` fails `b2-poweroff` (the guest-powered phase boundary); `cold98-se-setup-dis-k15`, the same run with the adapter disabled first, passes `b2-poweroff`, `b3-cold-bind` and `b3-adapter`. Every earlier 98 Second Edition reading with the vendor image live stalled the same way (10 of 10); waiting 120 s before the request does not help.
- Probe readings (test-only trace images, `cold98-se-stallprobe-2`, both attempts alike): the last system message is `Sys_VM_Terminate`; the configuration manager sends `CONFIG_PRESHUTDOWN` to every devnode, the adapter's included, then begins the shutdown removal walk (`CONFIG_PREREMOVE`, `CONFIG_PREREMOVE2`, `CONFIG_REMOVE` with `CONFIG_REMOVE_SHUTDOWN`), completes it for the first devnodes and for two children of the USB parents, and then stops before the adapter devnode's own removal: its handler is never called, `System_Exit` never comes, and the system VM stays in V86 mode at `FCB2:2FF7`. Ring 0 keeps running (time-outs and global events are served, the interrupt controllers and the floppy controller are idle) and the vendor image's timers keep running; the image never sees a power IRP, its shutdown handler or a halt.

## Candidates tried (none adopted)

- Quiesce the image at `CONFIG_PRESHUTDOWN` (branch `wt/stallfix`): pause it, call its `ShutdownHandlerEx` once and stop its timers. It ran as designed (`cold98-se-stallfix-1`: the image's timers stopped) and the shutdown stalled at the same point: the image's activity is not the cause.
- Ask the configuration manager for a polite `Disable_DevNode` of the adapter at `Sys_VM_Terminate`, before its walk (branch `wt/stallfix2`, design record 0147 there). `CONFIG_TEST` and the query-stop IRP reached the adapter and the call answered `CR_SUCCESS`, but the devnode stayed started and no stop followed (`cold98-se-stallfix-2`); the shutdown stalled as before. Me powered off normally with it.
- Disable the adapter from ring 3 while the session ends (a helper at `WM_QUERYENDSESSION`, re-enabling it at the next start): proposed, not built.

The probe reading `cold98-se-stallprobe-4` (both attempts alike) narrows it. At the stall the system VM is in its outermost context, not inside a nested call from a VxD: nothing that looks like a VxD return address lies above its client frame, and its V86 stack at `0900:0200` is all zero. The bytes at `FCB2:2FF7` (V86 linear `0FFB17h`), where the stalled system VM keeps executing, are font glyph data (`DB DB 7B 1B 1B 1B 00 3E 63 38 6C 6C ...`), not code: the page that held Windows' own code at that address (the segment the rdc-usb-dos repository's issue 0006 recorded there) is no longer mapped there when the system VM resumes after `Sys_VM_Terminate`. So the lead for release 2 is a change of the system VM's V86 mapping at page `0FFh` while the routed USB adapter is live (the route's page reservations of record 0119 and the own KMDF cold map of record 0146 are the first places to look); the two candidates above did not touch it. How this relates to the walk stopping before the adapter's own removal is not yet read.

## Workaround

On Windows Me, where USB adapters with Windows 7 drivers work in v1.3: if the computer stays at the logo, power it off; do not use reset, as after a reset the adapter did not recover until a full power-off. After the next start, check that the last change, such as an added protocol, is still listed in the Network control panel.

On Windows 98 Second Edition, where USB adapters with Windows 7 drivers do not work yet in v1.3: disable the adapter in Device Manager, restart, run **Release network adapters** and remove it in Device Manager.
