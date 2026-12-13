# Hosted driver reinitialization

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Area 3.13 of record 0090 covers the two callback registrations. The 95
VMM loader and NT 3.1 through 4.0 host can observe the result of the
hosted driver's DriverEntry. They supply both names in either resolver
mode. Each hosted batch waits for its images' successful DriverEntry
returns. Normal callbacks from images without a boot registration run
before device start. An image with a boot registration defers its normal
callbacks. The batch first attempts device start, then drains boot
callbacks before the remaining normal callbacks. On 95, a failed
AddDevice still completes the pass for the assembled images.
Both phases use the same DriverExtension
Count, pass the original driver object and context, and run on the
hosted startup thread at PASSIVE_LEVEL outside the queue lock.
A re-registration adds a callback. Failed entry discards both queues
for that driver.

WDMHOST uses its hosted enumeration and start pass, including when
configured for early boot. An image reloaded by the PnP worker after
startup can register normal reinitialization. Boot registration
requires a current startup pass. NT 3.1 through 4.0 give the host no native
I/O-manager notification that native boot device enumeration and
start have completed. The host observes its own tree and cannot
infer completion from it. Windows 95 CONFIGMG delivers starts per
stack, with child or unrelated starts possibly arriving in later
requests. WINWDM uses completion of each assembled stack's start
attempt. Waiting for the queue to empty cannot distinguish the end
of boot from a pause between native requests. The XP-wide boot phase
is class C on these hosts.

The XP DDK contracts are
[boot registration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioregisterbootdriverreinitialization),
[normal registration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioregisterdriverreinitialization)
and
[DRIVER_REINITIALIZE](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nc-ntddk-driver_reinitialize).
On the XP SP3 reference kernel with SHA-256
`6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf`,
`objdump -p ntoskrnl.exe` identifies the two register exports.
`objdump -d` shows the separate registration queues at virtual
addresses 0x4f2e53 and 0x4f2736. The boot drain at 0x43898d and the
normal drain at 0x4cccac (callback path at 0x4f286f) both increment
the driver extension's Count before delivering the callback.

On 98 SE and Me the supplement registers exports for drivers that
NTKERN loads. It needs a supported notification for each native
DriverEntry's successful return, paired with the owning driver object's
lifetime. Resolving an import does not provide that notification and
a worker queued from registration could run before DriverEntry returns
or after it fails. Both names stay held on these systems (class C for
the native supplement). Windows 2000 provides both names natively.

The step 9 host fixture covers two drivers in one startup phase,
including a normal registration from the first image and a boot
registration from the second. It also covers argument and count
delivery, registration from callbacks, failed entry, allocation
failure, elevated IRQL, missing arguments, cancellation and overlapping
test loads. The Windows 95 PnP lifecycle fixture drives an actual
hosted stack through AddDevice and START_DEVICE with registrations
from two filter drivers, including a failed AddDevice after successful
entry. It retains coverage for stacks with normal callbacks only and for
retries after failed assembly. Guest readings of
the linked providers and an XP SP3 runtime comparison remain owed.
