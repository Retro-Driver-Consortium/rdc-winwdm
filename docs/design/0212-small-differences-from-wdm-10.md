# 0212 - Small differences from WDM 1.0 that third-party drivers meet

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Rows of the [full WDM surface](../testing/wdm-full-surface.md) that third-party drivers import ([the lists](../testing/wdm-driver-imports)), closed one commit each, each with a host test that fails on the code before; section 4 was taken back. No guest has read them.

## 1. A redundant enable or disable of a device interface (Windows 95)

`IoSetDeviceInterfaceState` answered `STATUS_SUCCESS`. It answers `STATUS_OBJECT_NAME_EXISTS` for an enabled interface enabled again, a success code, and `STATUS_OBJECT_NAME_NOT_FOUND` for a disabled one disabled again, as the WDK says and the driver host on NT already does.

**What could change for a driver.** One that disables an interface twice and passes the status on fails that request now, as it does on Windows; one that compares an enable's status with `STATUS_SUCCESS` rather than with `NT_SUCCESS` takes a redundant enable for a failure.

## 2. RtlUnicodeStringToInteger (Windows 95)

Only spaces and tabs were skipped, and `0X`, `0O` and `0B` counted as prefixes. Every leading character up to a space is skipped and a prefix is lower case, as the driver host's copy for NT 3.1 and 3.5 and Windows' own routine do.

**What could change for a driver.** A value written `0X..`, `0O..` or `0B..` and read with base 0 gives 0 now, and one led by a line end or another control character gives its number where it gave 0, both as on Windows.

## 3. IoAllocateErrorLogEntry over the largest entry (Windows 95)

A size over `ERROR_LOG_MAXIMUM_SIZE` was allocated. It returns `NULL`, as on Windows.

**What could change for a driver.** One that asks for too much had an entry, and its error code went to the debug port when written; it gets `NULL` now, as on Windows, and that line is gone.

## 4. KeReleaseSemaphore's priority increment (Windows 95)

The increment is ignored, as in 1.8: the waiter is not boosted. On Windows it is.

Boosting it as `KeSetEvent`'s waiter is boosted was tried and taken back. Two hosted threads that hand work to and fro with an increment then always stand above a third of the same base priority: in a host test the third did not run once in 1000 passes, and with the increment ignored it runs within two rounds. Windows lets a boost run down as the thread uses its time; here a hosted thread keeps it until it waits again, and each hand-over renews it.

**Open for a later version.** A bound on how often a boosted thread is chosen before the others that are ready. It is needed for `KeSetEvent` too, whose increment does boost: two threads that hand over by events with an increment can keep a third from running in the same way. With it, the semaphore's increment can be given.

## 5. NlsMbCodePageTag (Windows 95)

It was `FALSE` on every Windows 95. It is `TRUE` where the system's ANSI code page is 932, 936, 949 or 950.

**What could change for a driver.** On a double-byte Windows 95 one that reads it takes its double-byte path. The string conversions of this backend stay unbound there, as before, so a driver that imports them does not load there; one whose double-byte path calls a routine it looks up itself has to find it or fail.

## 6. PoSetPowerState's old state (NT 3.1 to 4.0)

The driver host kept one state for a whole device stack, so a function driver and a filter that each set their state were given each other's as the old one; the system state was not kept. Each device object a hosted driver creates has its own record of both, in the start record `WhIoCreateDevice` gives it. The first call answers D0 or working, as before. A PDO the host itself makes (a PCI function, a USB device) has no such record and answers as before: the stack's device state, and working.

**What could change for a driver.** One of two drivers in a stack that both call it gets its own last state. The state the host itself uses for the device is set as before.

## 7. DbgPrint and a kernel debugger (NT 3.1 to 4.0)

A hosted driver's text went to the host's log only. Where the kernel exports `KdDebuggerEnabled` and it is set, the text goes to `DbgPrint` as well. The host's own lines do not.

**What could change for a driver.** Nothing where the system runs without a debugger. No reading with one was made.

## 8. Looked at and left

- `DbgPrint` on Windows 95: the text goes to port E9h only, as before. VMM's `Out_Debug_String`, through which a debugger would get it, is not called.
- `IoGetDeviceProperty`: the three images that import it (two `ftdibus.sys`, `FTCUSB.SYS`) ask for `DevicePropertyDriverKeyName` alone, read from their code, and both backends answer it. The properties still missing have no caller among [the lists](../testing/wdm-driver-imports).
- `MmLockPagableSectionByHandle` on Windows 98 Second Edition, which does not export it: `FTCSER2K.SYS` and `ftser2k.sys` import it, and their INFs give both to NT-based Windows only (98 gets `FTCSER98.SYS`). Windows 95 and NT have the name.
