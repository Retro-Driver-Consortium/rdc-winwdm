# 0051. Stream pins through the Windows 95 gateway

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.

Roadmap question 323 assigns Win32 stream pin access to an extension of
[record 0029](0029-vmm-win32-gateway.md). This proposal covers the pin
operations that [record 0033](0033-stream-class-library.md), section 8,
step 6 calls for. The hosted kernel can already open a relative file
through ZwCreateFile. The Win32 gateway needs its own access and buffer
rules because a VWIN32 caller cannot supply an existing WDM file object.

## Protocol

Retain the level 1 controls and their buffer rules. A new level advertises
relative pin open and stream controls. A bound filter returns a
process-scoped identifier. A new, unbound gateway handle opens a pin using
that identifier and a counted KS connect name. Check the process and
identifier under the slot lock and hold a reference to the filter's file
through the open. Do not reuse an identifier while an old one might still
select the same slot. Grant only file rights held by the filter. Check the
name's format and length before calling the hosted I/O manager. Hold the
parent file through pin CLOSE as the existing relative-open path does.
Give the pin its own slot, CLEANUP and CLOSE. The filter handle can close
first.

Support stream pin properties and capture reads through explicit gateway
controls. Keep ordinary METHOD_NEITHER forbidden. Send only the named KS
requests using kernel-owned buffers. Copy each captured header, validate
its size, extent and frame address, and allocate a bounded, nonpaged frame
buffer. Pass the private header array and frame buffers to the IRP. Keep
them through completion. Copy returned fields and bytes to the caller in
its own VWIN32 thread after checking the ranges there. Preserve the
caller's Data pointers. Bound aggregate header and frame storage under the
request quota. Refuse indirect handles in connect names and unsupported
operations before calling the driver.

A read blocks its VWIN32 caller. Another thread can cancel the read on the
same pin through a gateway control. Identify the pending request under
the slot lock and keep its IRP reference through the cancellation call.
Account for cancellation before dispatch, concurrent completion, timeout,
and CLEANUP. Completing a read and releasing the last reference are
separate operations. A closed slot cannot acquire a new request. Closing
a pin sends CLEANUP, and deferred CLOSE follows when the outstanding
references end. Preserve the existing gateway's timeout and request
quota for ordinary controls.

## Checks

Extend the gateway host tests. Open a pin with a valid filter and refuse
cross-process, stale and closed identifiers. Close the filter before the
pin. Test refused names, oversized buffers, bad frame ranges and caller
memory becoming unavailable before copy-out. Test a successful read with
multiple headers, preserved pointer and sentinel values, cancellation
before dispatch and during a read, completion racing cancellation, and
pin close while a read is held. Check that each request is completed once
and copies no bytes past its validated span.

On Windows 95 OSR2 run a Win32 guest client against the stream test
minidriver. Read back each state transition, check complete patterned
frames, cancel a held read, then close the pin and check the instance
count. Withdraw the test bus's child while reads and handles are still
outstanding, and check their completion and the removal logs.
