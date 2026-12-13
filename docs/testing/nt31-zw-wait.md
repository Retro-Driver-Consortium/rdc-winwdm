# NT 3.1 hosted ZwWaitForSingleObject

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0105](../design/0105-nt-host-dangerous-services.md)
records the service-table and instruction evidence. The guest used an
overlay of the installed NT 3.1 x86 base in QEMU. WDMHOST.SYS was built
with MSVC 6 from the isolated host sources and had SHA-256
`74ad641332323c47be5d5814308f88a44f0ea05f4b39f80d0d90957f868d165f`.
The host reported its running kernel as 3.10 at 0x80100000.

## Standalone importer

One QEMU reading. HOSTCTL installed the standalone WKZWAIT.SYS and
started WDMHOST. The fixture imported ZwWaitForSingleObject by name
from ntoskrnl.exe. In DriverEntry it created a notification event with
IoCreateNotificationEvent, set it, then called the import with a
pointer to a zero timeout on the stack. It cleared the event and called
again with the same timeout, then waited on a NULL handle.

The host logged `ZwWaitForSingleObject: NT 3.1 trap service ac`.
DriverEntry logged `signaled=00000000 timeout=00000102 invalid=c0000008`
and returned STATUS_SUCCESS. The floppy contained DONE.TXT after HOSTCTL
captured the log.

## User-originated request

One QEMU reading on a fresh overlay with the same host image. ZWMODE.EXE
created a signaled event and passed the handle in a buffered IOCTL to
the hosted WKZMODE.SYS. Its dispatch routine called both imports with
the same user-process handle and the same zero timeout on the kernel
stack, calling ZwWaitForSingleObject first.

The host again logged service 0xac. The dispatch routine logged
`RequestorMode=1 Zw=00000000 Nt=c0000005`. The trap returned
STATUS_SUCCESS. The direct Nt call returned STATUS_ACCESS_VIOLATION,
showing that the original user previous mode applied again after the
trap returned. The user program reported success.
