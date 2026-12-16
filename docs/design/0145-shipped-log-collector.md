# 0145 - Shipped log collector

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed. The v1.3 cut waits for a shipped log collector
for field reports, including section 2's live fields (maintainers); the collector ships as `HOSTCTL log collect` (`docs/using/log-collect.md`, host checks in `docs/testing/log-collect.md`). The Windows 2000 guest reading `logcollect-g5-2000-r4` exits 0, with the rig's shutdown fix (`logcollect-g5-2000-r3` exited 1). Record 0172 replaces the network diagnostics section and network entries in the install snapshot.
Record [0170](0170-info-on-every-system.md) amends this design with
the read-only driver and KMDF report fields in section 3, decided
by the maintainers' coordinator. The guest reading above covers
the shipped collector before that amendment.

## 1. What changes

Add one verb, HOSTCTL log collect FILE. Dispatch
it before the existing log fallback to printLog() in src/qa/hostctl.c.
It writes one plain-text attachment from a single invocation. Put the
same HOSTCTL.EXE in the unpacked kit and at a documented location on every
target covered below, including a base install with optional components
off. Existing copies used by adoption and Setup keep working. Document
the verb, the location and the contents in docs/using/.

The log writers, their retention and trace settings, HOSTCTL log,
HOSTCTL log /saved, HOSTCTL log events, HOSTCTL log events save FILE,
HOSTCTL log level and the KITCHK commands keep their behaviour. Collection
reads state without starting a driver or supplicant, taking an adapter
session, scanning, changing an OID, saving or clearing a ring, or changing
Setup or adoption state. Windows SetupAPI logs, bootlogs, the System Event
Log and debug port captures are outside the report.

### File format and save

The report text in this record is the maintainers' approved wording.
Write these lines
first, then one blank line. Angle brackets below denote
substitutions. The version is the version of the collector that ran.

~~~text
RDC WinWDM diagnostic report
Format=1
CollectorVersion=<kit version>
SystemVersion=<family> <major>.<minor>.<build> <machine>
SystemServicePack=<service pack>
~~~

Use these exact section headers in order, with one blank line between
sections.

~~~text
[Event log rings]
[NDIS and Wi-Fi state]
[Install/config snapshot]
~~~

Each subsequent line is SOURCE.FIELD=VALUE or
SOURCE.FIELD=not available: REASON. SOURCE and FIELD are fixed ASCII
labels, with a decimal report-local ordinal after a label where it repeats
(for example WDMHOST.Event.0 or WKN6.Adapter.0.OidFailed). Use decimal for
counts and milliseconds, lower-case hex for digests, and the 0140 event
renderer for event values. Use the fixed snapshot labels WINWDM.LOG
and WINWDM.OLD and the Setup labels WINWDM-SETUP.LOG and
WINWDM-NDIS620.LOG as SOURCE names. Emit ring generation, retained and lost counts
where supplied. A successful empty ring or list has count 0. For a missing
source use its own SOURCE.Status line. For a missing field use its own
field line. Reasons are fixed text, never raw error messages or paths.
Use only printable ASCII and CRLF, with no BOM. Validate values before
formatting. Numeric values, fixed enums and validated ASCII leaves keep
each record on one line.

Cap the file at 1 MiB, with 256 KiB reserved for the event section,
128 KiB for NDIS and Wi-Fi and the remainder for the header and install
snapshot. Take all entries of each complete ring snapshot, oldest first.
The fixed-width event records and bounded text snapshots fit within
the section budget. Read at most the last 64 KiB of each Setup log
independently, starting at a complete line boundary. Bound individual
input lines and status fields to 1024 source bytes. Bound install and
adapter enumerations to their section budgets. Reserve space in each
budget for its omission line.
When a bound is reached, report the affected source with
not available: size limit and keep the other sources. Never print half
a record. A privacy omission keeps the event position with an omission
value or a fixed safe projection.

Reuse the temporary sibling creation, complete write and checked close
sequence of src/qa/hostctl.c and src/qa/hostctl_events.h. Create the
sibling exclusively in the destination directory. Publish with MoveFileA
on every system. This same-directory rename fails if the destination
exists, including when it appears after the initial check. On save
failure discard the sibling and preserve any earlier report. Reject a
device or input file as the destination. Exit 0 after publishing,
including a report with missing sources, 1 on save failure and 2 for
wrong arguments.

### Privacy

Build output solely from fixed templates with numbers, fixed enums and
validated file leaves. Hex digests are numeric projections. File leaves
come from matched kit destinations or validated adoption markers, or
from text fields matched against independently validated image leaves.
A syntactically valid leaf in arbitrary input grants no permission to
render it. Keep unknown lines out of the report and count omissions.
Use a fixed omission value at the original position of an unrecognised
ring entry. Omit arbitrary text, identifiers, full paths, network
addresses, raw OID replies, packets and supplicant configuration. The
reader never opens a credential store or looks up passphrases, PSKs or
PMKs to screen output.

For a known SSID obtained losslessly from the kit supplicant's NT
STATUS reply, emit the first eight lower-case hex digits of unsalted
SHA-256 over the original bytes. Use the byte length, including any
embedded NUL. Omit the original SSID. The 9x window state provides no
lossless SSID input. Omit BSSIDs and MAC addresses throughout. Refer to
adapters by report-local ordinal.

For 0140 records allowlist (tag, ID) and expected argument provenance
and count together. Admit HOST start and stop with zero arguments,
HOST fail with one NTSTATUS from the host load result, and W120 start
and stop with zero arguments. Validate level and count, then use the
0140 renderer. Future producers and pairs default to the omission line.
Apply the same allowlist to mirrored events in the 0093 sources.
For the other 0093 lines and both Setup logs, parse only recognised
producer templates and reconstruct them with the same typed projections.
Any ring line that cannot be rendered safely keeps its position as an
omission.

### What the reading found

The source read is 00c8da61edaf930b79fcfdcdb55e86b7462bcb5b.
src/qa/hostctl.c opens the WDMHOST control
with GENERIC_READ and reads WH_IOCTL_EVENTS. src/host/hmain.c dispatches
it to the common core. The three old log forms are described in record
[0140](0140-common-event-log.md). The shipped reader only has WDMHOST
structured events on NT. On 98 and Me the WKW120 common ring also writes
numeric lines to the 0093 text ring, with independent retention.
src/qa/guest_check.c reads the latter using WK_LOG_INFO and WK_LOG_READ
from the WDMKIT or WKW120 VxD control, with a final loss and reset check.
src/kernel/wklog.c and record
[0093](0093-windows-9x-log-file-and-trace-switch.md) describe the overwrite
ring and the Windows directory's WINWDM.LOG. Use the saved file as a
separately labelled snapshot, including if the live ring cannot be
read. Read WINWDM.OLD under the same rules as a separately labelled
previous saved snapshot, with its own availability and omission counts
(see docs/using/windows-9x-log.md). Do not invoke WK_LOG_SAVE or include interchange files such as
KITLOG.TXT, WINWDM.NEW and WINWDM.BAK. The older live and saved WhLog
replies are available separately through WH_IOCTL_LOG and
WH_IOCTL_SAVEDLOG (src/host/hmain.c and src/host/hlog.c). Keep those
with the existing log verbs. This report takes the common ring and
the 0093 source.

src/mk/gui.mk and src/installer/build_w32.py build one Open Watcom x86
Win32 console executable with the NT 3.10 subsystem and the kit runtime.
There is no native amd64 or Win16 HOSTCTL build. Use that executable
on 9x and x86 NT and under WOW64 on XP and Server 2003 x64. Audit
scripts/imports/hostctl.exe.allow. Resolve later APIs at run time and
probe controls before use. Resolve GetVersionExA at run time and read OSVERSIONINFOA. Use
its platform, major, minor and build values, masking the 9x build to
its low word. Fall back to GetVersion on NT 3.1 or if the call fails.
Use the fallback high word for the NT build or the token unknown
for a missing 9x build. Populate the service pack line from szCSDVersion
through the Service Pack <number> template or the none enum
for an empty CSD. Use an omission for unsupported text or a fallback
without CSD.
Use a native machine probe available on the running system. On x64 read the
installer's 64-bit registry view where used, and the native drivers
directory with redirection disabled only for the needed opens, restoring
it on all paths. Reuse the run-time WOW64 probes in src/qa/hostctl.c
and the view selection in src/installer/setup_wkn6xp.nsh. Distinguish
unavailable architecture detection from x86.

## 2. NDIS and Wi-Fi

- The WKNWPA LIST door is unusable for an ordinary Administrator
  on NT 3.1 through 4.0, Windows 2000, XP and Server 2003. Its create
  path requires SeTcbPrivilege, which Administrators lack by default.
  LIST also omits stopped adapters, route and counters, and its reply
  carries network addresses. The collector leaves the gate intact and
  uses the scalar query in section 4 on all routes.
  See src/include/wknwpaif.h and src/ndis/wkndwpa.c, wknwpav.c and
  wknwpap.c.
- The door has ordinary media-state, SSID and BSSID list query OIDs,
  and the WKN6 Wi-Fi face answers several from cached state
  (src/ndis/wknwpa.c and src/ndis/wkn6wglue.c). QUERY requires an OPEN
  session which can reserve the adapter, and some OIDs can reach the
  miniport. Do not use OPEN or QUERY for this collector. The face keeps
  association state, cached BSS data and its last successful refresh
  tick (src/ndis/wkn6wglue.h). The suppression reasons in record
  [0143](0143-no-scan-while-connected.md) are trace sites, not maintained
  counters. The OID path in src/ndis/wkn6core.c has request and completion
  state, not an exported cumulative counter. The WKN51 forwarding
  paths in src/ndis/wkn51.c and src/ndis/wkn51sys.c have no equivalent
  user-mode status or totals. A registry record is a configured binding
  and cannot establish whether it started.
- On the NT family reuse the running kit supplicant's STATUS command
  through the existing local WKWPA pipe, using its server check and
  bounded request code (src/wpa/prog/wkwpaui.h, wkwpapipe.c and
  wkwpasvc.c in that directory). Accept only the known wpa_state enum
  and the SSID when its original bytes can be recovered losslessly.
  The UI's parser is in src/wpa/prog/wkwpaui.c. Use the service
  registration and QueryServiceStatus as a fallback for process state
  when available. On 9x the WKWPA window calls the library in its own
  process (src/wpa/prog/wkwpa.c and src/wpa/port/wkwpa.h). It exposes
  no peer STATUS service. The existing WkWpaWindow sets C_STATE
  (WKID_STATE) on both shell layouts via ReadStatus and SetState. Label this
  source WKWPA.WindowState in the report.
  HOSTCTL finds the existing window, verifies the child ID and STATIC
  class, then reads only that child with bounded WM_GETTEXT via
  SendMessageTimeoutA (including when hidden). Resolve the USER32
  calls at run time. Match exactly the disconnected and scanning
  strings, or the fixed connecting and connected prefixes from
  WkUiStateText in src/wpa/prog/wkwpaui.c. Emit only the corresponding
  enum and discard the display text and all suffix bytes. Share the
  state words table with the matcher. Match the non-state labels from
  the Text table in wkwpa.c exactly and emit the following existing
  omissions. Share these label definitions with the matcher
  as well.

  | Window label | Report value |
  | --- | --- |
  | T_START | not available: not yet observed |
  | T_DENIED | not available: access denied |
  | T_SERVICE | not available: not running |
  | T_TRANSPORT | not available: read failed |

  A missing window gets source missing, a timeout gets read failed,
  and an unrecognised label gets invalid reply. An empty label before
  the first observation gets not yet observed. This is the last UI
  observation, with four coarse states, and does
  not expose an original SSID or the intermediate wpa_state enum.

## 3. Install and configuration

Read only known kit-written keys and value types and the specific
service fields admitted by record 0170 below. Use the installed
component and ownership metadata to find candidate driver paths.
Report control settings as configured values and label running values
only when a running provider supplied them.

- Start with HKLM Software\Microsoft\Windows\CurrentVersion\Uninstall\
  WdmKit, WdmKitWpa and WdmKitNdis620, including InstallLocation and
  component and Diagnostics values known to their installers. Read the
  known values under System\CurrentControlSet\Control\WdmKit (including
  Ndis51ReportVersion) and the kit service keys and their Parameters
  (including WDMHOST, its kit-authored Drivers settings and WDM level
  options, and the WKNDIS settings). Use the named writers in
  src/installer/desktop.nsi, src/installer/wpasetup.nsi,
  src/installer/setup_wkn6xp.nsh, src/gui/service.c and src/qa/hostctl.c,
  and docs/using/wdmhost-keys.md and docs/using/ndis.md, to build the
  allowlist. Include WDM and NDIS level and log settings, optional
  component choices and ownership state. Exclude arbitrary vendor
  AddReg and Device Parameters, raw ownership tokens and profile trees.
- For route A use the kit's WDMHOST Drivers list on NT and the
  WINWDM hosted binding on 95, plus the WKNDIS configuration. Use
  the 95 Net class translator keys for configured binding evidence.
  WkNdisAddress is a MAC address and stays private. For
  route B read the Net class instances at
  System\CurrentControlSet\Services\Class\Net and their validated
  WkNdis6Image, WkNdis6Companion and original binding markers
  (src/qa/hostctl_ndis6_win.h and src/qa/hostctl_ndis6_net.h). Also
  read WKN51's own Net class or NT service Parameters markers,
  WkNdis51Image and the saved original binding. For the 2000 NDIS 6
  stub and route C on XP and Server 2003, match the service ImagePath
  to the kit stub and use Parameters\WkNdis6Image and conversion
  metadata (src/ndis/wkn6load.c, src/qa/infconv/infconv_core.c and
  src/installer/setup_wkn6xp.nsh). Include WDM supplement adoptions
  with a matching stub and WkW120Image (src/qa/hostctl.c). For each
  marker with a matching current binding, identify and read the exact
  adopted vendor image named by its validated file leaf. A marker
  without a matching current binding supplies only a stale or pending
  observation (for WDM supplement adoptions, also the validated marker
  leaf; see "Driver and KMDF fields added by record 0170"). Do not run
  recovery.
- Read native KMDF configured and boot-captured decisions under
  System\CurrentControlSet\Control\WkWdf, including Route,
  PendingRoute, Boot\Route and Boot\Decision where valid. Reuse the
  field decoding in src/qa/hostctl_kmdf_win.h and
  src/include/wkwdfroute.h. Read the kit-owned ARP KmdfVersion and
  WKWDFX ownership records where applicable
  (src/installer/setup_kmdf.nsh, src/include/wkwdfx_ledger.h and
  src/qa/wkwdfx/wkwdfx_win.c). Distinguish own from Microsoft, and
  folder from coinstaller only when the source-kind evidence exists.
  Do not infer a coinstaller from the Microsoft choice alone.
  Use the same registry fallback as `HOSTCTL kmdf status` for the
  configured route, including the built-in result from record 0101.
  The report fixture exercises this fallback and the 1.9 Setup record.
- Hash each identified installed RDC driver file, including adopted
  copies of RDC stubs and the own framework, and each vendor image
  named by a validated current adoption marker, through a read handle
  per image. Open only the route's documented image location, relative
  to the known carrier or installer destination, and validate the
  resolved target as a regular file within that location. Stream WkSha256Start, WkSha256Add and WkSha256End from
  src/rt/rtsha256.c and src/rt/rtsha256.h, already in the Win32
  runtime. Print all 64 lower-case hex digits. Read the fixed binary
  file version where present with the bounded PE version reader
  (src/qa/wkwdfx/wkwdfx_core.c), adapting it to read from the same
  handle. Deny write/delete sharing where supported. If the image
  changes during the read, report a changed snapshot. A file without a version resource
  still gets a digest and a version omission. Report scope and file
  leaf, not the full resolved path. Never substitute a kit manifest's
  expected hash for a file read. Resolve known install paths and
  service paths from the ownership records and fixed installer
  destinations. Limit vendor reads to validated current adoptions.
- Read the caller's temporary folder's WINWDM-SETUP.LOG where present
  (src/installer/desktop.nsi, AppendSetupLog). Some Setup paths do not
  log, and another user's temporary directory is outside this pass.
  Also read the child installer's WINWDM-NDIS620.LOG in the same
  directory (src/installer/wpasetup.nsi). Label each source separately.
  Apply the same tail bound, fixed templates and omission count to both.
- On 9x read the Windows directory's SYSTEM.INI [WINWDM] section.
  Include known typed settings such as WdmApproximate and
  NdisMaxLevel. Omit unknown entries and comments. The early Win32
  and 9x install paths are in src/gui/install.c and src/gui/ini.c.
  The INI level readers and writers also appear in
  src/kernel/vxd_plat.c, src/kernel/wkw120vxd_plat.c and
  src/installer/desktop.nsi.

### Driver and KMDF fields added by record 0170

Add these fields to `[Install/config snapshot]` as compatible additions
to Format 1. The header's `CollectorVersion` supplies Info's kit version.

The field inventory for this amendment is:

| Format 1 keys | Values and scope |
| --- | --- |
| `WDM.Adoption.N.File` | Existing current-adoption fields, extended to stale or pending adoptions with validated marker leaves |
| `WDM.Adoption.N.Kmdf` | `1` for a current adoption whose vendor image imports `WDFLDR.SYS`, or `not available: read failed` if the import scan could not read the image |
| `WDM.Adoption.N.Framework` | `own`, `microsoft` or a fixed omission for an adoption with `Kmdf=1` |

- For a WDM supplement adoption with `Binding=stale or pending`, emit
  `File` from the validated `WkW120Image` marker. Apply the existing
  marker type and driver-leaf validation before output. Keep file
  opening, hashing, version reads
  and import scans restricted to validated current adoptions. Readers
  determine whether an adoption is current from `Binding`, never from
  `File`, which can also identify a stale or pending adoption.
- For each current adoption in the inventory, emit `Kmdf=1` only
  after the adopted vendor image's import scan finds `WDFLDR.SYS`.
  Reuse the bounded, machine-checked PE import scan behind
  `HcWdmKmdfInUse` and `wksDriverImports` (`src/qa/hostctl.c`,
  `wdmKmdfInUse`). Adapt the scan to the collector's existing hash
  handle and image bounds, with no additional file open. Use the
  same image-change check as for the hash and version.
- For an adoption with `Kmdf=1`, project the framework using
  record 0101, section 9. On Windows 2000, XP and Server 2003, use
  the boot-captured route, including its selected pair where
  recorded, or the configured route when there is no boot capture.
  WDM supplement adoptions are enumerated on Windows 2000, XP and
  Server 2003 only. The 9x adoption families carry no `Kmdf` or
  `Framework` field. Emit `Framework=own` or
  `Framework=microsoft` for an established route. Use
  `not available: source missing` when the route is missing,
  `not available: snapshot changed` when it is changing, and
  `not available: not yet observed` when a pending route differs from
  the selected route. This field describes framework routing for the
  adoption.
- Later design records may cover registered Microsoft-framework
  clients through `KmdfLibraryVersion` (always
  `Framework=microsoft`) and a live loaded state through a
  specified WKW120 control.

Use the snapshot section's existing quotas and stable omission reasons.
Reuse the existing registry view, WOW64 native driver path handling and
read-only source rules. Never inspect other vendor Parameters values.

### Where each source is read

Source availability depends on the installed components and live
bindings. The rows describe what can be read where those sources are
present. Registry, installed-file and Setup sources use the same
user-mode reader on every row. SYSTEM.INI applies on the 9x rows only.

| System | Event sources | NDIS binding and live sources | Supplicant |
| --- | --- | --- | --- |
| NT 3.1, 3.50, 3.51 and 4.0 x86 | WDMHOST structured control | Route A registry and WDMHOST scalar control | NT service and pipe where installed |
| 95 retail and OSR2 | WINWDM.386 live text and saved snapshots | Route A hosted bindings and WDMKIT scalar control | WKWPA window state |
| 98 First Edition | WKW120 live text and structured ring with the WDM 1.20 option, plus saved snapshots where present | WKN50F where installed, through WKN51 scalar control | WKWPA window state |
| 98 Second Edition and Me | WKW120 live text, saved snapshots and structured ring | Route B Net class and WKN51 bindings through WKN51 scalar control | WKWPA window state |
| 2000 x86 | No WDMHOST or 0093 provider in the normal installation | WKN51 adoption or WKN6 NDIS 5.0 stub, through their scalar controls | NT service and pipe where installed |
| XP and Server 2003 x86 and x64 | No WDMHOST or 0093 provider in the normal installation | Route C adoption and scalar control, x64 native registry and drivers | NT service and pipe where installed |

Keep the collector available on 98 First Edition because the kit ships
its supplement. The matrix makes no change to the native Wi-Fi offering.
Scope on additional DESKTOP targets, where the same HOSTCTL runs, is
the common file and registry readers and probes for installed providers.
No new driver is installed there to obtain a source.

## 4. Read-only queries

Section 2's live fields are a v1.3 deliverable. Probe the endpoints below
on the running system and require no WPA install, session or protocol
binding. Report a source-specific reason for a missing, older, stopped
or unreadable provider. A missing query on a shipped, running route
fails its reading. The open items name the limits of particular fields.

### 4.1 WKW120 event ring

Add WK_LOG_EVENTS (0x83372C18) alongside WK_LOG_INFO and WK_LOG_READ
on the existing `\\.\WKW120` VxD. Accept no input and require room for
8228 bytes. Return a fixed 8228-byte reply with DWORD cbSize (8228) and
version (1) first, then the existing 0140 payload from WkEvLogCopy.
That payload is the 28-byte WK_EVLOG_REPLY followed by up to 256
32-byte WK_EVLOG_RECORDs, with unused slots zero. The inner version and
record size must also match. Open the existing VxD as for WK_LOG_READ.
The VxD is resident and its existing snapshot lock pins ring contents
through the copy. Map output before taking the interrupt-safe lock and
release it after restoring the original interrupt state. A busy ring
gets a bounded retry followed by an omission. There is no write verb
or new 95 emitter in this change.

### 4.2 Adapter snapshot ABI

Each row below uses the same request and reply. The request is two
little-endian DWORDs, cbSize (8), version (1). The fixed-size reply is
3088 bytes, all little-endian DWORDs, with no pointers, bitfields,
compiler-dependent enums or implicit padding. In byte order it is:

| Offset | Type | Field order |
| --- | --- | --- |
| 0 | Four DWORDs | cbSize (3088), version (1), count, omitted |
| 16 | 64 slots of 12 DWORDs each | ordinal, route, provider, lifecycle, valid, oidSubmitted, oidFailed, association, bssCount, bssAgeMs, scanCacheFresh, scanLinkActive |

Return exactly 3088 bytes on success, count 0 for an empty live table,
and zero all unused slots and invalid fields. Reject short buffers,
incorrect request size or version, and invalid buffer mappings. The
caller verifies returned length, both header values, count at most 64,
row enums and valid bits before formatting. Ordinals are zero-based
within the reply and are renumbered across sources in the report. Use
no stable hardware identity. Each publisher keeps 64 rows and counts
additional live registrations in omitted. Return an omission reason
of size limit if that count is nonzero. The query contains no file
leaves or addresses, SSID bytes, BSS records, credentials or raw OIDs.
Use section 3 for image identity.

Route values 1 through 4 mean route A, route B on 9x, Windows 2000 stub
or adoption, and route C. Provider values 1 through 3 mean WKN6, WKN51
and the hosted NDIS 5 path. Lifecycle values 1 through 5 mean starting,
running, stopping, stopped and failed. Keep a stopped or failed row
while the live binding object still exists, and withdraw it at final
removal. Association values 1 through 3 mean disconnected, connecting
and connected. Valid bits 0 through 5 are for OID totals, association,
BSS count, BSS age, fresh-cache suppressions (with the retry-wait
suppressions) and active-link
suppressions, respectively. Lifecycle, route and provider are always
present. Clear an inapplicable field's bit. Treat an applicable BSS
count and age with no successful sample as not yet observed.

Count an OID once when accepted for dispatch at the corresponding
adapter boundary, and count a final non-success once at synchronous
return or the winning asynchronous completion. Pending is not a
failure. Count a cancellation only if it wins final completion. On route
A instrument the WKNDIS upper submission and completion boundary for
hosted NDIS 5, and the WKN6 image dispatch and completion for WKN6.
Avoid counting the same request through both layers. The native WKN6
stubs use the same image boundary. WKN51 counts at its forwarding
boundary in src/ndis/wkn51.c and wkn51sys.c. Counters are per live
adapter, wrapping modulo 2^32.

For WKN6 Native Wi-Fi, sample the state from WK6_WIFI.Ctl.State under
the face's existing lock in wkn6core.c and wkn6nbl.c. Map the states
to the three association values. At a successful enumeration, publish
the count validated by the face's existing DOT11_BYTE_ARRAY and
DOT11_BSS_ENTRY parser, a refresh-present flag, and a fresh clock
sample (src/ndis/wkn6wglue.c and wkn6wglue.h, Windows 7 WDK windot11.h).
For both the refresh tick and the query's current tick use the low
32 bits of NdisGetSystemUpTimeEx in milliseconds, as wifiNow does in
src/ndis/wkn6core.c. Use the same resident implementation and
InterruptTime source at the dispatch owner, sharing the clock code
from wifiNow in src/ndis/wkn6core.c:2634 where the owner and publisher
are separate images. Use this clock for legacy publications and queries as well.
Sample the clock under the table lock and subtract the published tick
as an unsigned DWORD. The face's Now and BssRefreshedAt reflect its
last call and must never supply either diagnostic tick. Querying
never calls Wk6wClock or schedules a refresh. Record 0143's final
suppressions have reason 1 (fresh cache), 2 (active link) and 6
(a connected scan's retry window still open); reason 6 counts in
scanCacheFresh, since the cache answers it as it answers reason 1.
Increment at each final consume site, including a queued request
removed before issue, once for that request. A link without a Wi-Fi
face has no association, BSS or suppression metrics.

For a legacy wireless NDIS 5 adapter, observe media connect and
disconnect indications already delivered and a successful
OID_802_11_BSSID_LIST reply if the existing client issued one. Use
NDIS_STATUS_MEDIA_CONNECT and NDIS_STATUS_MEDIA_DISCONNECT and the
validated item count of NDIS_802_11_BSSID_LIST in the Windows XP DDK
ndis.h and the DDK's OID_802_11_BSSID_LIST contract. Validate the
length, count and entry lengths in the existing completion path before
recording the scalar count and tick. Querying never touches that
response, the SSID or address bytes, nor issues an OID. These
providers have no connecting indication or 0143 suppression policy.
An Ethernet provider has neither association nor BSS fields.

### 4.3 Devices, dispatch and lifetime

| Route and provider | Win32 device and new control | Publication and dispatch owner |
| --- | --- | --- |
| A, NT 3.1 through 4.0, WKNDIS and its WKNDIS6 library | `\\.\WDMHOST`, WH_IOCTL_NDIS_SNAPSHOT, CTL_CODE(FILE_DEVICE_UNKNOWN, 0x912, METHOD_BUFFERED, FILE_READ_ACCESS), 0x00226448 | Existing WDMHOST control in src/host/hmain.c beside WH_IOCTL_EVENTS |
| A, 95 retail and OSR2, WKNDIS and its WKNDIS6 library | `\\.\WDMKIT`, WK_GATE_NDIS_SNAPSHOT, 0x83372844 | Existing WINWDM.386 gateway in src/kernel/vxd_gate.c beside WK_GATE_NODES |
| B, 98 SE and Me, WKN6R and WKN51, plus FE's WKN50F supplement | `\\.\WKN51`, WK51_DIAG_SNAPSHOT, 0x833A2400 | Existing resident WKN51.VXD DDB in src/kernel/wkw120vxd.asm, adding W32_DEVICEIOCONTROL to that device |
| Windows 2000, WKN62K/WKN6.SYS | `\\.\WKN6DIAG0` through `\\.\WKN6DIAG63`, IOCTL_WKN_NDIS_SNAPSHOT, CTL_CODE(FILE_DEVICE_NETWORK, 0x900, METHOD_BUFFERED, FILE_READ_ACCESS), 0x00126400 | Kit-owned control of each loaded stub in src/ndis/wkn6load.c and wkn6sys.c |
| Windows 2000, WKN51, WKN51U and WKN51K | `\\.\WKN51DIAG0` through `\\.\WKN51DIAG63`, IOCTL_WK51_NDIS_SNAPSHOT, CTL_CODE(FILE_DEVICE_NETWORK, 0x901, METHOD_BUFFERED, FILE_READ_ACCESS), 0x00126404 | Kit-owned control of each loaded WKN51 stub in src/ndis/wkn51.c and wkn51sys.c |
| C, XP and Server 2003, x86 and x64 WKN6.SYS | `\\.\WKN6DIAG0` through `\\.\WKN6DIAG63`, IOCTL_WKN_NDIS_SNAPSHOT, 0x00126400 | Kit-owned control of each loaded stub in src/ndis/wkn6load.c and wkn6sys.c |

Reserve WK51_DIAG_BASE (0x833A2400, device type 0x833A and function
0x900) for WKN51.VXD, separate from the WDMKIT
gateway, WKW120 log and WKNWPA ranges. Each device family has its own
snapshot code. The numbered instances of a family use that family's
code and the same request and reply layout.

WDMHOST and WDMKIT own their route A snapshot storage. WKNDIS owns
publication for its host-facing adapters and receives scalar updates
from WKNDIS6 for WKN6-backed ones. Resolve the new private publication
operations through the existing host and VMM loader resolvers. On the
98 family use new private publish/update/withdraw operations in the
existing WkN51NativeProbe channel for WKN6R and WKN51R, independent
of WKNWPA. When WKN51.VXD maps WKN50F on FE or WKN51L/M on SE and Me,
pass the private publish/update/withdraw callback at initialization,
using the existing mapped-image initialization seam. Those legacy
libraries have no native-probe import (src/installer/wkn51list.py).
Only kernel publishers can register or update a row. A VxD query is
local single-user access through a
valid control handle with only this read code and normal handle
open/close handling. The new WDMKIT code bypasses WK_GATE_OPEN
and the WKNWPA gateway entirely. The existing WDMHOST handle needs
GENERIC_READ, checked by FILE_READ_ACCESS. Preserve the device ACL
and use no extra privilege or writable handle.

Vendor-created NdisMRegisterDevice controls have vendor-defined
dispatch. The collector leaves those controls and NT's WKNWPA control
alone. Add one separate kit control per active native stub DriverObject.
Create it during the first adapter's initialize and retire it during
the last adapter's halt. Serialize first initialize and last halt.
Roll back an unsuccessful first initialize, and keep the control
while any other adapter still owns it. A diagnostic setup failure
leaves the control unavailable and lets adapter initialization proceed.
Retry creation on a later first initialize.

Claim the first free name in the relevant range under \Device and
publish the matching \DosDevices link. Claim by successful object
creation, retry a collision within the bounded range, and release the
claim on setup rollback or last halt. The control accepts direct,
read-only opens by SYSTEM and Builtin Administrators and the family's
buffered snapshot IOCTL. Fail closed if security setup or admission
fails. HOSTCTL opens existing names with GENERIC_READ, probes the
bounded range including holes, and closes each handle after the read.
A handle or query never starts the stub. Each family's code and wire
layout are identical on x86 and x64. The WOW64 process uses the native
DOS link.

WKN6 on 2000, XP and Server 2003 creates a named FILE_DEVICE_NETWORK
device with FILE_DEVICE_SECURE_OPEN and a dedicated kit device class
GUID. Use the tree's WdmlibIoCreateDeviceSecure from
src/kmdf/port/rdckmdfsec.c, shared with KMDF, with default SDDL
D:P(A;;GR;;;SY)(A;;GR;;;BA). The helper resolves IoCreateDeviceSecure
at run time and supplies the tree's fallback where it is absent.
Use the WDK 7.1 IoCreateDeviceSecure and Securing Device Objects
documentation for the interface and security contract. Link the
tree's source implementation only. Split the reusable create and
security implementation into a DDK-neutral source shared by both
builds. Declare the needed prototypes and SDDL constants locally
using the Windows 2000 DDK types, without ntifs.h, wdmsec.h or
RTL_CONSTANT_STRING. Keep the WDK-only interfaces in the KMDF build.
Audit MmGetSystemRoutineAddress and ExFreePoolWithTag against the
native import catalogs. Both are exported by Windows 2000 RTM
(scripts/imports/systems/w2k-rtm/ntoskrnl.exp), the oldest native
WKN6 target. Do not link this helper into the NT 4.0 WDMHOST path.
Verify access on Windows 2000. Route IRPs for that exact owned object
through the existing sysDispatch hook in src/ndis/wkn6sys.c, as
recorded in [0089](0089-ndis6-stubs-routes-b-c-d.md). The diagnostic
branch uses no new hook or undocumented layout and leaves dispatch
for other objects on that hook's existing paths.

WKN51, WKN51U and WKN51K on 2000 register the kit control with
NdisMRegisterDevice and retire it with NdisMDeregisterDevice, following
the Windows 2000 DDK NDIS 5.0 control-device pattern. Give NDIS a
separate per-device dispatch table for create, cleanup, close and
device control. Diagnostics make no changes to DriverObject's
MajorFunction entries. The existing PnP hook in wkn51.c remains
independent. NdisMRegisterDevice has no security descriptor argument.
Before exposing the name, prepare a private descriptor for the same
SYSTEM and Builtin Administrators read policy. On IRP_MJ_CREATE,
check the caller's subject from the create access state with
SeAccessCheck and the file generic mapping. Require a successful
read grant, and reject relative opens and write or maximum access
requests. Use the documented Windows 2000 DDK access-check interfaces
and verify them against the native import catalogs. Use the device
pointer returned by NDIS as the key for private state and leave the
NDIS device extension to NDIS.

Pin lifetimes by copying data, without borrowing driver-owned table
or face pointers. For each publisher, keep a nonpaged diagnostic
table and lock in the dispatch owner. At creation, state changes, OID
submission or final completion, and face cache or suppression
changes, publish complete scalar rows while the producer still holds
its existing adapter reference or is in the lifecycle owner. WKN6
uses WK6_ADAPTER's reference and route teardown
(Wk6ReferenceAdapter and its matching dereference in wkn6core.h/c),
plus the face lock. The native SYS_ADAPTER lifecycle is serialized
by wkn6sys.c. WKNDIS uses WKN_ADAPTER's lifetime in wkndis.c and
adapter lock in wkndis.h. WKN51 publishes from its forwarding
context while the adapter or outstanding request is owned, then
withdraws as part of halt in wkn51.c. Use a publication generation
internally to reject a stale completion against a reused row.
Order the diagnostic table lock after existing producer locks.
The query only takes the diagnostic table lock, which pins the
copied rows until the reply is complete, even during removal. It
never calls an adapter or miniport. Revoke a publication before freeing its
producer. The native control keeps a closing flag and counts
in-flight creates and reads in its private state. At last halt mark
it closing, reject new opens and reads, and drain admitted dispatches
at PASSIVE_LEVEL outside the table lock. WKN6 removes its link before
the drain and calls IoDeleteDevice after it. WKN51's deregistration
removes the link and deletes the device after the drain. Use the I/O
manager's delete-pending semantics. Cleanup and close remain callable
for existing opens and need no live adapter or table. Free the table
after its last admitted read. Keep WKN6's closing extension with the
device through final close. WKN51's cleanup and close use no private
state after deregistration. An idle open cannot stall the last halt:
an Administrator's open handle that is never read defers only the
device object's deletion (and, for WKN6, its dispatch hook) to that
handle's close.
A concurrent removal yields a complete before- or after-removal
snapshot for an admitted read.

Route A's binding lasts as long as the resident WKNDIS and WKNDIS6
libraries. A vendor control device and the vendor route context can
be deleted while the backend's scalar table still exists. Withdraw
the row when the core frees the adapter. A later native SYS adapter
initialization can retry a failed control setup while another adapter
is live. Register the existing rows when creating that control. WKN51
does the same under its forwarding lock. The native WKN6 read pins its
table at dispatch admission and takes that control's own table lock.
The dispatch list lock protects admission and device identity.
If a native WKN6 withdrawal follows a halt with an idle open, retain
its dispatch hook through the closing device's last handle. The
existing deferred withdrawal lets the loader retry without waiting
for the handle in halt.

Keep the WKN51 control name strings and deregistration entry through
last halt. An open records the exact device object that granted read.
In the native WKN6 secure-device fallback, a class override must have
a non-NULL DACL or the default applies. The named device stays
initializing until the secured control is ready for dispatch. The
shared fallback rejects short DWORDs and ACLs whose size cannot be
represented in the DDK's ACL header.

NT entries accept user IRP_MJ_DEVICE_CONTROL at PASSIVE_LEVEL.
Reject elevated queries without waiting. The NT dispatch reads only
IRP.RequestorMode, IRP.AssociatedIrp.SystemBuffer, the current
IO_STACK_LOCATION's FileObject and Parameters.DeviceIoControl
(lengths and IoControlCode), the device object and its private
control extension, granted read access at admission, and the
versioned request and scalar table above. At PASSIVE_LEVEL the
native create path checks FILE_OBJECT.FileName.Length and
Parameters.Create.SecurityContext->DesiredAccess for a direct read
open. WKN51 also uses SecurityContext->AccessState for the subject
and admitted access check described above. First initialize and last
halt use PASSIVE_LEVEL under the Windows 2000 DDK MiniportInitialize,
MiniportHalt, NdisMRegisterDevice and NdisMDeregisterDevice contracts.
WDMHOST uses its existing create path. The I/O manager provides
the buffered output. Set IoStatus.Status and IoStatus.Information and complete once after
releasing all locks. Sources: Windows 2000 DDK ntddk.h and wdm.h for
IRP, IO_STACK_LOCATION, IO_SECURITY_CONTEXT, FILE_OBJECT,
DEVICE_OBJECT and the spin-lock contract, and DDK Defining I/O
Control Codes, Buffer Descriptions for I/O Control Codes,
DispatchCreate, DispatchDeviceControl and IoCompleteRequest. For the
native control's DACL and namespace use WDK 7.1's IoCreateDeviceSecure
and Securing Device Objects documentation. Use
the NT 4.0 DDK ntddk.h interfaces and check NT 3.1 through 4.0
imports for WDMHOST. Keep producer counters and copies resident for
updates through DISPATCH_LEVEL, per the Windows 2000 DDK ndis.h
NDIS miniport query/set and completion contracts and WDK 7.1's
ndis.h NDIS 6 OID request and completion contracts. The diagnostic
path reads no NDIS-owned structure or vendor context.

On 95 and the 98 family, use W32_DEVICEIOCONTROL at caller thread
level (PASSIVE_LEVEL equivalent). Validate the VxD's DIOCParams
code, input/output pointers and lengths, and returned byte-count
pointer using the existing caller-buffer validation and page-lock
pattern in src/kernel/vxd_gate.c and wkw120vxd_plat.c. Copy the
request into resident storage and hold caller mappings only for the
call. Read the bounded private request and table, or the copy-only
0140 ring structures of section 4.1. Use Windows 95 and Windows 98
DDK VWIN32.H DIOCParams and W32_DEVICEIOCONTROL, and VMM.H/VMM.INC
DIOC_OPEN, DIOC_CLOSEHANDLE and _LinPageLock/_LinPageUnLock.
Use the existing bounded resident interrupt-safe locking pattern.
Map before locking. Never wait, allocate, map or complete under a
snapshot lock. Restore incoming interrupt state or IRQL before
releasing caller mappings or completing.

WKN51.VXD copies its scalar table into resident snapshot storage with
interrupts masked, then restores the incoming interrupt state before
encoding the reply into the locked caller pages. One read owns the
snapshot storage through encoding. A concurrent read of that device
returns ERROR_BUSY. An input length unequal to the request size
returns ERROR_INVALID_PARAMETER. A short output returns
ERROR_INSUFFICIENT_BUFFER.

On the uniprocessor 98 family, the routed producers hold their
existing NDIS locks through the synchronous native-probe operation.
The diagnostic opcode branches directly to the resident WKN51.VXD
publisher before any loader or power-listener path. The publisher
only masks interrupts, copies scalars and restores the incoming
flags. The query samples the resident clock under the same mask as
the table copy and takes no producer lock. The clock uses
KeQueryInterruptTime, which the Windows 2000 DDK ntddk.h contract
permits at any IRQL. The NTKERN export catalogs for 98 First
Edition, 98 Second Edition and Me list that entry. The mask does
not raise NDIS IRQL. The mapped library that supplies the clock
stays resident after successful export publication. Loader rollback
disables that clock and invalidates the rows before freeing the
library.

## How it is tested

Add host tests in src/qa to make check. Use fake registry, file,
control, pipe and window readers. Fail on any source write, create,
delete or set call, WKNWPA OPEN or QUERY control, driver or service
start, UI action, or any pipe command except STATUS. Distinguish
read-only opens of existing sources from writes by the report's
separate output sink. Make any attempt to open a supplicant profile
store fail the test. Check empty, missing, denied, malformed,
disappearing and changing sources, the exact ASCII CRLF output,
full rings in order, lost records and the 9x chunk retry. Check
WINWDM.LOG and WINWDM.OLD independently when the live source fails.
Build the WKWPA label matcher in the host test from the same words
table used by wkwpaui.c and the same non-state label definitions used
by wkwpa.c. Check every state format, including both connected
formats, and each non-state omission above. Exercise a hidden window,
an empty or unrecognised label, a timeout and a missing window.

Have the host test extract every ring-bound producer format from
source. Follow WkPlatDebugPair, WkLogWrite and ring-writing wrappers
back to literals, formatting calls and typed projections, starting
with src/kernel/vxd_plat.c, vxd_loader.c, vxd_obj.c and
wkw120vxd_plat.c. Fail on any unrecognised producer or format.
Every recognised producer has an explicit safe projection or an
explicit omission. Also check structured producer sites against the
allowlist and the specified argument expressions. Fail if a producer
puts an unapproved scalar in an allowlisted pair. Check the reader
omits unknown pairs and wrong argument counts.

Check stale adoption records, both Setup logs and their independent
limits, WOW64 view and redirection selection, streamed hashes and
versions of adopted vendor images and RDC drivers, and unavailable
versions. Check size limits, destination conflicts including the
publish race, and injected write, close and rename failures. Check
no publish before complete close.

Extend `src/qa/hostctl_collect_formats_test.py` to check each key in
the section 3 amendment's field inventory. In the collector fixtures,
test current and stale WDM adoptions and invalid or unreadable
markers. Test images with and without the loader import, including
malformed or changing images. Verify that the scan uses the hash handle and that only current
adoptions with a confirmed import get `Kmdf=1`. Check own and
Microsoft routes on Windows 2000, XP and Server 2003, that 9x adoption
rows carry no `Kmdf` or `Framework` field, and the fixed
omissions for missing, changing and differing pending routes. Assert
that an invalid marker supplies no leaf, a stale marker causes no
image open, and no service name, raw value or full path reaches the
report. Check x64 native path and view selection and compare the KMDF
block to `HOSTCTL kmdf status` in the guest.

Put synthetic in-memory passphrase, PSK hex, PMK and SSID byte
sentinels in the fakes. Exercise log fields, filenames, malformed
and encoded variants, unknown templates, Setup lines, window state
suffixes and a pipe reply. Assert their absence from every result,
along with BSSID and MAC sentinels. Check the eight-digit digest
against fixed SHA-256 vectors including embedded NUL and non-ASCII
bytes. Test the NT version fallback and 9x build and CSD handling.

Refuse short and wrong-version queries. Check OID submit and exactly
one final failure, races between cancel and completion, stopped and
failed instances, wrap of totals and cache age, and suppression
increments without query side effects. Check simultaneous stop,
final removal and reads, slot reuse and stale updates, reply zero
fill, x86/x64 layout, access as a reader and IRQL/interrupt restoration.
Advance the uptime clock without updating the face's Now and check
that age advances. Check that the per-family control codes are
distinct and that each device refuses another family's code.
Exercise first initialize, failed initialization, two adapters,
last halt concurrent with a read, an idle open through last halt,
and restart. Check that WKN6 uses its existing hook and that WKN51
uses its separate NDIS dispatch table without changing MajorFunction.
Check SYSTEM and Administrator read opens, ordinary-user denial,
and denial of relative and writable opens. In the native guests
exercise stop, adoption release or uninstall after the collector
closes its handle. Run the import checks for HOSTCTL and every
changed driver.

Read the full installed report on 98 SE, Me, 95 OSR2, 95 retail,
NT 4.0, NT 3.51, NT 3.1, 2000, XP x86, XP x64, Server 2003 x86
and Server 2003 x64. All NT 3.x and 4.0 readings are emulator-only
because there is no real NT 3.x or 4.0 system available. The NT 3.51
leg exercises the intermediate NT 3.x family. Keep 98 First Edition
startup and save as extra coverage. Include a hosted or adopted NDIS 6
adapter where shipped and a WKN51 adoption on 98 SE or Me and 2000.
Use emulated MT7612U Wi-Fi where the rig and shipped route support it,
and Ethernet elsewhere. Exercise association, cache age and
suppressions with a connected Wi-Fi fixture where applicable. Read
an install with optional components off and read as an ordinary
Administrator without SeTcbPrivilege on each NT leg. Check both x64
native registry views and native image hashes against known fixtures.
Copy back one report per invocation and verify every section, source,
omission, ASCII CRLF format and absence of raw rig secrets and
network identifiers. Record what the emulator and adapter exercised
in docs/testing/. Compare rig secrets in memory only.

## User strings

The maintainers approved the strings in this section and every report
label, rendered value and template in this record as drafted.
Success, including a collection with omissions, uses the same line.
The console does not echo the destination or a system error.

~~~text
  log collect FILE  save a diagnostic report
Usage: HOSTCTL log collect FILE
Diagnostic report saved.
Diagnostic report could not be saved.
Diagnostic report already exists.
~~~

The display value of `KMDF.Route` for the built-in framework is
`Microsoft KMDF built into Windows`.

The report uses the omission form not available: <reason>.
Its reasons are listed verbatim below.

~~~text
not installed
not applicable
not running
access denied
source missing
read failed
invalid reply
snapshot changed
not yet observed
redacted
size limit
~~~

The display values of the four 9x supplicant states are
disconnected, scanning, connecting and connected. Adapter lifecycle
uses starting, running, stopping, stopped and failed. Route and
provider use their numeric enums in section 4.2. Association uses
disconnected, connecting and connected. No existing producer text or
system error becomes report wording.

## Decided

- The verb, its wording, the no-overwrite save and the installed
  location (the documented kit root, one copy even when optional
  components are off) are approved as drafted (maintainers), except on
  Windows 98 and Me, where Setup installs nothing unless a component is
  ticked and the copy at the top of the unpacked kit is used (draft
  wording for the maintainers).
- Since then DESKTOP Setup places the base kit on Windows 98 and Me
  too, with no component ticked, so that RDC INF Converter is installed
  on every system (design record 0111, section 14; maintainers, through
  their coordinator: "Drop the early return so 98/Me always get the base
  kit plus the converter"). The exception above no longer applies: on
  98 and Me `HOSTCTL.EXE` is in the installed kit's root as on the other
  systems.
- The unsalted eight-hex-digit SSID digest and the omission of all
  link-layer addresses are accepted (maintainers). Common SSIDs can be
  reversed from the digest; it serves matching a name supplied
  separately.

- The maintainers' coordinator approved the Format 1 additions in
  section 3. The WDM fields include validated stale adoption leaves,
  and `Kmdf` and `Framework` on current adoptions using the adopted
  image's loader import and record 0101's route rules.

## Open items

- Windows 95, 98 First Edition, 98 Second Edition and Me have only
  the four UI states for WKWPA. They lack a lossless SSID and the
  finer STATUS enum through that existing source. Recommend shipping
  the coarse state and omitting those extra details.
- Legacy wireless hosted NDIS 5 and WKN51 on NT 3.1 to 4.0, 95,
  the 98 family, Me and 2000 have no WKN6 suppression policy or
  intermediate association state. Their BSS count and age are
  unknown until a client obtains a valid list, and some vendor
  drivers never return one. Recommend using the passive
  observations in section 4.2 and leaving the unsupported fields
  inapplicable. The shipped Native Wi-Fi routes supply the section
  4.2 face fields.
