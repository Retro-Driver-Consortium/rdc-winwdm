# 0140 - Common event log

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed (maintainers).

## What changes

Add one common event-log facility for NT 3.1 through Windows 10 and
Windows 9x. It sits above the existing sinks. The first step builds the
portable core in `src/kernel/wkevlog.c` and its shared declarations in
`src/include/wk_evlog.h`, gives WDMHOST a ring and control, adds the
HOSTCTL commands, and gives `WKW120.VXD` a ring and a fixed renderer
that appends to the 0093 text ring. The OS span describes the common
facility. The first NT reader serves WDMHOST where it is installed.

The 0093 text ring and KITLOG, the `hlog.c` WhLog ring, legacy E9
output, `WKN6_TRACE` and NDIS error-log packets keep their existing
behaviour byte for byte. Preserve the E9 payloads, limits, terminators,
write order and gates of 0093. The XP print formatter, component masks,
512-byte limit, return values and IRQL rules still apply. Every exact API
result under 0090 stays exact. An event call is `void` and never waits,
returns a failure to its caller or raises an error.

### Records and ring

Each record is 32 bytes, in the following order. The scalar fields have
the same sizes and offsets in kernel and user mode, including x64.

| Byte offset | Field |
| --- | --- |
| 0 | `seq`, unsigned 32-bit sequence, wraps |
| 4 | `tick`, unsigned 32-bit milliseconds since boot, wraps, from the injected clock |
| 8 | `tag`, four ASCII bytes from the defined component tags |
| 12 | Event ID, unsigned 16-bit |
| 14 | Level, unsigned byte (1 error, 2 warn, 3 info, 4 debug) |
| 15 | Argument count, unsigned byte, 0 through 4 |
| 16 | Four DWORD scalar slots, unused slots zero |

Put the per-tag IDs and their fixed names in `wk_evlog.h`. Only
HOSTCTL builds the user-mode name table. Tags include `HOST`, `W120`,
`WKN6`, `WKN5`, `KMDF` and `SETP`. Each tag reserves
`0x0000-0x00FF` for common IDs and `0x0100-0x0FFF` for its own
events. The first common IDs have these arguments.

| ID | Fixed name | Arguments |
| --- | --- | --- |
| `0x0000` | start | none |
| `0x0001` | stop | none |
| `0x0002` | fail | status code |
| `0x0003` | status | status code |
| `0x0004` | overflow | lost-record count |

Each driver holds a fixed nonpaged ring, by default 256 records (8 KiB
of record storage). Assign a sequence on append. When full, overwrite
the oldest record and increment the lost-record counter. Generation
identifies a ring incarnation within a load and advances when the ring
is reinitialised. Sequence wrap and overwrite leave generation alone.
A read leaves the ring intact. Report overflow in the lost count
without recursively emitting another record.

The shared C file receives the clock and the synchronization operations
from its caller. The NT seam uses a spin lock with local interrupt
masking and restores the incoming interrupt state and IRQL. Use a
bounded acquisition on the event path. Count a record skipped on lock
contention as lost, using an atomic update. On 9x the CLI/STI-style
seam saves and restores the incoming interrupt state. Both seams must
be safe at any IRQL and must permit host substitutes. An append
touches only resident code and data, allocates nothing, and copies at
most one record. Rendering has a fixed bound and uses no kernel
format-string parser. Registry and file operations stay off this path.

### Level, retrieval and mirror

Errors and warnings are always enabled by the level gate. Release
builds start at warn (2), with info and debug off. Builds in the
`WK_CM_TRACE` style default to debug (4). A valid DWORD `LogLevel`
of 1 through 4 overrides the build default. A setting of 1 still
admits warnings. Each driver reads it once at start under its existing
service key's `Parameters` subkey, or the service key where the driver
already keeps parameters there. On 9x use
`HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Diagnostics`,
beside `Trace`. Read DWORD `LogMirror` at the same location and time.
Only 1 enables the optional port 0E9h mirror, which defaults off.
The installer or HOSTCTL supplies the startup values and the user
documentation describes them. Existing 0093 trace bits keep their own
settings and commands.

Use one versioned `METHOD_BUFFERED` request on two codes beside `WH_IOCTL_LOG`:
`WH_IOCTL_EVENTS` (`FILE_READ_ACCESS`) for a read and `WH_IOCTL_EVENTS_LEVEL`
(`FILE_WRITE_ACCESS`) for a level change, so the I/O manager checks the handle's
granted access as it does for REMOVE, RESTART and RESCAN. The request
specifies the version and either a read or a level change. Validate the
version, operation, lengths and level
before interpreting the request or changing state. A read returns a
consistent snapshot with a header containing version, record size,
capacity, retained count, lost count, generation and current level,
then the retained records oldest first. A short buffer cannot yield
a partial snapshot. A level change uses the write-access code.
It applies to subsequent records in the running driver.
The old LOG and SAVEDLOG controls keep their raw byte replies.

- `HOSTCTL log events` renders one line per record, in order, as
  `tick tag level name args`. It uses the fixed name for the tag and
  ID and writes only the declared arguments, as eight hex digits each.
- `HOSTCTL log events save FILE` writes the same text to a temporary
  file beside `FILE` and renames it only after a complete write and
  successful close. A failed save leaves an earlier file intact.
- `HOSTCTL log level N` accepts 1 through 4 and changes the running
  WDMHOST level.

For WKW120, render each appended event as one fixed ASCII line with
eight hex digits for tick, the four-character tag, the level, four hex
digits for the ID and eight hex digits per present argument. Append
the line through the ring-only writer in 0093, using one append within
its input limit. The ring adds its usual line stamp. `KITCHK /LOGTEXT`
collects the line through its existing controls. There is no new 9x
IOCTL in this step. Where `LogMirror=1`, send the same fixed rendered
line to E9, before the text-ring stamp is added. The NT mirror uses
that same numeric renderer. Keep these new lines independent of the
legacy port gates and writes.

### Privacy

The event API takes a defined tag and ID, level, count and up to four
`ULONG` values by value. It has no string, pointer-to-text or
variadic parameter. Records carry scalars and status codes only.
The event table carries fixed names only. Never put SSIDs, keys,
passwords, MAC addresses, serial numbers, instance IDs, user names,
file paths or addresses of user data in an argument. An argument must
also be free of values derived from secrets or identifiers, including
packed bytes and hashes. Document this at the API and check the
source of each argument at its call site. The type cannot determine
the source of a numeric value.

## What the reading found

In record [0093](0093-windows-9x-log-file-and-trace-switch.md),
`src/kernel/wklog.c` has a stamped 16384-byte overwrite ring and
counts lost bytes. Its input cap is 256 bytes per append. KITCHK reads
the text through `WK_LOG_INFO` and `WK_LOG_READ` and checks for
overwrites or a clear across a chunked read
(`src/qa/guest_check.c:76-113`). WKW120 already has a ring-only route
and reads `Diagnostics\Trace` at startup
(`src/kernel/wkw120vxd_plat.c:2585-2591,2717-2752`).

WhLog in `src/host/hlog.c:6-15,123-130` mirrors text at E9 and returns
the newest bytes that fit. The WDMHOST buffered dispatch in
`src/host/hmain.c:711-769` serves both live and saved text. WKNDIS
and WKN6 use native `IO_ERROR_LOG_PACKET` entries
(`src/ndis/wkndis.c:1666-1696`, `src/ndis/wkn6sys.c:4838-4861`).
Those packets have their own retention. The shared record does not
depend on a native System Event Log.

The source reading is at `f44048dc913b121c7fcda2ccd3db289627f7271c`.
Record 0090, `0090-approximate-names-triage.md` at
`e12c275cc831d60eb2eb78b72c5ee87101591dc3`, uses XP SP3 behaviour
as the reference for exact results. Record
[0108](0108-xp-debug-print.md) gives the XP print rules.

The `nativetrace` lane's `WKN6_TRACE` markers encode call, vendor,
stage, ret and fail with fixed labels and, on value sites, eight hex
digits (`src/ndis/wkn6trace.h:8-45`). Later give each kind and label
a fixed WKN6 ID in the component range, with the numeric value from
ret and fail sites carried as a scalar where allowed. Call, vendor
and stage labels become fixed names. This record makes no edit to
`WKN6_TRACE`, including its gates and per-site limits.

## How it is tested

Add host checks in `src/qa` to `make check`. Check record size, all
offsets and zeroed unused slots. Use an injected clock across tick
and sequence wrap. Overfill the ring and check oldest-first order,
lost count and generation across overwrite and reinitialisation.
Exercise the NT and 9x seams with the caller's interrupts already
masked, nested entry and NT contention. Check that the event call
returns promptly, restores the original state and never attempts a
pageable operation, allocation or wait. Cover startup defaults and
overrides, each run-time level, always-on error and warning events,
and mirror default-off and enabled output.

For the privacy check, attempt to pass sentinel strings and text
pointers and require a compile-time diagnostic under warnings as
errors. Feed MAC-like and key-like scalar sentinels through the
producer fixtures as candidate arguments and check that those
sources never reach an event. Scan every shipped fixed name and the
rendered output of a full-ring dump, including the numeric renderer
and mirror, for those sentinels and case-insensitive forbidden
patterns. Check MAC-like `xx:xx:xx` octets, `ssid`, `key`,
`pass`, drive paths such as `X:\`, and GUIDs in braces. Seed
the scan with forbidden text so a missed match fails the test.

Run each passing control against one deliberate altered copy per
rule. Require a failure at the corresponding check for reversed ring
overwrite order, an ineffective info/debug gate, disabled always-on
errors, an altered record size, a string-accepting API, a renderer
that passes forbidden text through the scan, acceptance of a wrong
IOCTL version, and a mirror that defaults on. The API alteration
fails when the compile-negative string test unexpectedly builds.
For runtime rules, the altered copy must build and reach its check.

Exercise malformed and short IOCTL requests, snapshot order and
levels, and complete and interrupted HOSTCTL saves. In an NT emulator
read the new control and the legacy LOG and SAVEDLOG replies. On a
WKW120 emulator collect KITLOG with `KITCHK /LOGTEXT` and capture E9
with the mirror off and on. Compare legacy bytes, limits and order
with the same inputs, and run the existing 0090 exactness and XP
print checks and NDIS packet checks.

## Open items

- Confirm the resident clock and synchronization primitives on the
  oldest NT target and the 9x VxD before coding. Record their allowed
  IRQL and verify the image's imports.
- Later steps add producers in WKNDIS, WKN6 and the KMDF loader, and
  define the Setup log schema.
