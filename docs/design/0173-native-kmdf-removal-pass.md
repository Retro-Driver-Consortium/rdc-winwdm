# 0173 - Retire native KMDF services in one removal pass

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), after an independent review.

The previous x86 removal path left the boot publisher enabled
until the first restart. Server 2003 x86 can keep that second boot's
publisher resident after a stop request. Removal also returned on the
publisher's pending deletion before requesting the owner's deletion, so
the two services could require separate restarts.

This record extends record 0101's NT 5.2 amd64 removal paragraph and
record 0153's Uninstall and Last Known Good recovery items to native
Windows 2000, XP and Server 2003 x86. With a verified running capture,
detach the own selection and record retirement before disabling the
publisher. Verify and disable the owner and request both SCM deletions
in that pass. On a pass without a running own capture, also continue
from a pending publisher deletion to the owner. Flush a pending
deletion before returning a restart result. Registry write and ownership failures still stop removal. Older
detaching journals and installations without a publisher remain readable.
An older journal with a resident publisher can finish on the retry after
one further restart.

On the boot between the two passes, WkWdfBoot is disabled (Start=4), so
an x86 stub binding a KMDF import waits about 10 seconds for Boot\Ready
in WkWdfReadBoot and then fails, as an amd64 stub already does while
the WkWdfBoot service key remains.

The private pair, its WkWdf01000 library registration, the fixed service
images and their receipts stay in place until the running boot releases
the pair and the service deletions finish. Existing delayed deletion of
verified amd64 carrier files continues in the retirement pass. The
remaining files are removed against their claims on retry. The helper
returns the existing pending-removal code while any of these conditions
keep removal incomplete. Setup keeps the kit and the WDM 6.00 templates
until removal succeeds. Record 0146's 98-family removal is unchanged.

Extend the Windows journal test with a native x86 boot in which SCM
holds both registrations until restart. Check that the first pass makes
both pending deletions durable, keeps the library and files, and that
retry after one simulated restart removes the remaining registrations,
images and journal. Also exercise an older x86 journal whose publisher
cannot be stopped after the first restart, and check owner deletion is
requested in the same pass. The first-pass flush-failure sweep exercises
both native architectures, with and without simulated power loss and
with and without a retry before restart. Existing interruption and
ownership tests remain in place.
