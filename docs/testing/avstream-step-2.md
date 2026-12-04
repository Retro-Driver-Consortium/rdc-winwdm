# AVStream Step 2 object dispatch and automation checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Single build-host reading for [design record 0050](../design/0050-avstream.md),
section 6, step 2. The target build used MSVC 6.0, the Windows 2000 DDK
and NT 4.0 DDK import libraries as described in [the build guide](../build.md).
The Win95 library uses the Windows 2000 DDK import libraries for WDM calls.
The XP reference ABI fixture was also compiled against the XP DDK named in
[AVStream provenance](../legal-provenance.md#avstream).

## Object and control fixture

From the repository root run `python -B src/installer/build_msvc.py class host`.
From `src` run `make check`. The `avstream_objects_test` fixture compiles the
same object, request, automation, bag, event, control and file sources as the
driver images. The fake WDM services let the test control callback results,
completion timing, allocations, interface publication and worker dispatch.

- The driver extension, FDO, attachment, descriptor factory, reference
  name, interface bookkeeping, filter and pin allocations were exercised.
  Allocation, attachment, registration or callback failure unwound the
  shares already acquired. An interface registration failure disabled the
  first interface and a later start published both.
- Pending start, filter create, pin create and close completed exactly once.
  A pending pin reserved an instance. Its file object gained a context after
  successful completion. A filter close waited for its child. When a pending
  pin create raced a filter close, pin rollback finished, including a pending
  rollback callback, before the filter close callback.
- The fixture passed zero-length and short property queries, an invalid
  node index, a malformed automation stride, and a truncated intersection
  list. The intersection callback saw a valid list and returned the required
  size. Property support, method dispatch, primary-table precedence, pin
  factory edits, relative clock opens, clock state and shared bag ownership
  were checked. A failed edit kept the original allocation.
- A failed user-buffer lock returned an error and released the MDL. A
  pending property saw the original captured identifier after the caller
  changed its input. Completion returned the final data and byte count.
  A handler completed before returning pending and another request was
  cancelled through its originating IRP.
- Removal and one-shot delivery released event registrations. An event
  generation callback ran at dispatch level while cleanup attempted to
  remove its entry. Cleanup waited for the generator and the retired entry
  was not signalled. A worker unregister waited for the admitted tasks.
  The fixture ended with no live pool items, IRPs, interfaces, references
  or MDLs.

## Additional object and control checks

- A connected pin returned both IKsControl interfaces. The fixture used them
  to get a pin property, invoke a filter method and register two pin events.
  Disabling one with its original event-data pointer left the other active.
  A known event set reported support with an unused item ID, an unknown set
  returned STATUS_NOT_FOUND, and a NULL GUID returned the supported set.
  Basic support returned the enable flag. Oversized event input and entry
  data returned STATUS_INVALID_BUFFER_SIZE.
- Pin open and data-format change skipped a range with different GUIDs and
  retried after STATUS_NO_MATCH. A terminal error stopped the search and an
  unsuccessful change kept the previous format.
- Dynamic pin factory creation rejected an undersized stride on an empty
  table. An open pin retained the full descriptor after a table edit. A
  dynamic entry stored the supplied base descriptor with a zero-filled tail
  and preserved the existing entries' tails.
- The fixture checked the device mutex during Start, PostStart, QueryStop,
  QueryRemove, QueryPower, SetPower and factory sleep and wake callbacks.
- Removal with open files cancelled an admitted control, waited for one-shot
  event retirement and pin close, then closed the filter before the device
  Remove callback and stack detach. The factory had already been unpublished.
  A racing file close waited for that same close to finish. Separate cases
  waited for a pending pin create to roll back and a pending start to finish.

## Target images and import checks

`WDMHOST.SYS` and the Windows 95 library expose all 44 names assigned to step
2, including the 26 demanded by the XP camera, plus
`KsCompletePendingRequest` for minidriver callbacks. The Windows 95 library
exports `DllInitialize` and checks all 58 imports against WINWDM's loader
tables. Setup places that library in the Windows 95 kit directory beside
`WINWDM.386`. The early NT standalone image exports the five legacy KS
names, the step 2 names and helper, and the 19 diagnostic stubs assigned to
step 3. Early NT provides AVStream's WDM stack through WDMHOST. The
standalone image runs on the native NT driver model and cannot initialize a
WDM miniport there.

The hosted binding fixture checks every catalog name against its availability
step. The loader refuses `KsStreamPointerClone` with an AVStream step 3
diagnostic, leaves its import address slot untouched, and binds the following
legacy `KsCreatePin` import. The fixture also checks that `KsInitializeDriver`
now binds through the host table with no diagnostic. All cases bypass the
mock loaded `ks.sys`.

`make imports` held 40 images to their allow lists. `make imports-package`
held 22 to theirs. A direct comparison with the NT system catalogs in the
[step 1 record](avstream-step-1.md#camera-imports) found every one of the
early NT KS image's 39 imports and WDMHOST's 112 imports on NT 3.1, 3.50,
3.51 and 4.0.

Run the camera gate from `src` using the same images and tester-supplied
XP SP3 camera binary as in step 1.

~~~text
python3 -B qa/avstream_imports.py --exports <NT-image-root> --camera <XP-SP3-usbvideo.sys>
~~~

Each catalog resolved 81 of 90 imports, including every kernel, HAL and
USBD name. Each run returned the expected refusal and named the same nine
processing, stream-pointer or clock imports assigned to step 3. The gate
also checked the file-first case with the built `USBD.SYS`.

`make check` passed, including the object fixture, hosted binding,
inventory and 22 NE and LE image checks. `make nsis-check` passed for the
installer variants. The staged `AUDIO/KS.SYS` matched the built image byte for
byte. The text, shared lists and toolchain fallback checks passed.

The additional object and control checks passed in the host fixture.
The target build, make check, both import checks, the text check and the
shared list check passed with those changes. The import checks covered 40
built images and 22 package images.

## Limits of this reading

The host tests exercised event handles using typed fake kernel objects.
On a target without a discoverable event or semaphore object type the
class refuses that handle registration. The fixture exercised factory cache
writes to interface registry keys with the pin media and medium records. The global medium-cache update is
still owed. DirectShow discovery was not read.
Basic clock state is available through the clock file. Clock timing,
framing and stream I/O require step 3. Attribute-bearing pin formats and
buffered event notifications return an error on this path.
Step 6 of design record 0050 must add native exception handling around
MmProbeAndLockPages, MmMapLockedPages and KeReleaseSemaphore before the
native WDM adapter accepts user-mode METHOD_NEITHER requests. The host
fixture reads buffer-lock failure through the existing hosted path.
No guest or hardware readings were run.
