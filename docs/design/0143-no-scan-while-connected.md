# 0143. Native Wi-Fi scans while connected

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed by direct maintainer instruction for this fix following independent merge review. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

The real-adapter readings of the roam override (a Realtek T2UB on Windows Server 2003 x86, Server 2003 x64 and XP x64) are recorded in [Real TP-Link T2UB Nano roam override readings](../testing/native-wifi-readings.md#real-tp-link-t2ub-nano-roam-override-readings). Readings on Windows 2000, XP x86 and the 98 family are owed. PENDING: reading record in docs/testing, including whether Windows 7 calls CheckForHangEx while the adapter is paused (the layer's checkForHang does not check Paused).

While the controller is connected, complete an upper BSSID list scan set
immediately and answer list queries from the cache. Suppress an image scan
for ten minutes after a scan refresh, even when the cache is
empty or holds only the associated BSS. After ten minutes, permit a scan
if the cache has no complete BSS entry with a different BSSID or the link
has had no recorded traffic for at least thirty seconds. At thirty minutes,
or before any scan refresh, permit a scan regardless of traffic. Issue at
most one connected upper-requested image scan per ten minutes, whether or
not it refreshes the cache. Coalesce requests while that scan or its
enumeration is in progress. A refresh starts a new ten-minute freshness
window.

Sample the face's millisecond clock for sends and for receives that reach
the existing receive-context critical section. An enumeration after the
face's successful scan confirm marks the cache refreshed when it succeeds
or when it overflows and supplies at least one whole entry. A connection or
roam completion can reread the image's cache without changing its age.
Bring-up clears the refresh, attempt and recent traffic markers. A confirmed
bring-up or recovery reset clears the refresh and attempt markers, even if
a new connect takes over that reset. A reset queued for a connect from OP
keeps both markers while it still leads a connect, including when a newer
SSID set takes over the issued reset, because the face's cache survives it
(record 0115, section 3.4). The reset that leads a held connect from INIT
to end a scan the upper asked for is the same connect-led reset and keeps
them the same way. If disassociation or radio-off gives up the
connect while the reset is issued, its confirmation clears both markers.
Every confirmed reset discards a pending enumeration reason from a
pre-reset scan.

**Why the connect's reset keeps the markers.** Wireless Zero Configuration
rescans about once a minute while configured. Clearing the markers sent
its first rescan after each connect from OP to the image as a real scan.
The RTL8821CU image held data transmission for the length of that scan.
The Server 2003 x64 release reading
`homewifi2-2003-x64-100` (real Realtek T2UB under TCG) lost a block of
gateway rounds immediately after that rescan. Readings of the roam override
on the real adapter are recorded for Server 2003 x64, XP x64 and Server 2003 x86
(see the test record above).

The clock is the low 32 bits of system uptime in milliseconds. The layer
must call Wk6wClock at least once every thirty seconds while the miniport
is started. The NDIS 5 hang check calls it, and the layer caps the requested
hang-check interval at thirty seconds for this face. Once the face is
ready, registrations through thirty seconds (including the lower default)
use each lower tick. Longer registrations keep their registered average
rate on lower ticks, which can bring successive calls closer together.
After a gap of at least two registered periods, one check runs and the
schedule starts again from that tick. Bring-up, reset completion and
restart completion that returns the adapter to WKN6_RUNNING start a new
full registered period for paced images (a choice of the layer, not read
from Windows 7; it shifts a call by at most one registered period).
A failed restart returns the adapter to WKN6_PAUSED.
With that cadence, the clock expires the refresh marker at thirty minutes,
the attempt marker at ten minutes and the traffic marker at thirty seconds
before a full tick cycle can make their timestamps look recent again.
Keep scan pacing and coalescing. Recheck the connected exception when a
deferred upper request is queued and when it goes to the image.

The first scan after bring-up or reset, the existing roam path and scans
requested outside CONNECTED retain their existing admission. In particular,
the controller still defers a scan until an open connection or roam operation
ends. The existing wildcard DOT11_SCAN_REQUEST_V2 carries no per-PHY channel
list. A channel-specific request would need a DOT11_PHY_TYPE_INFO record and
an associated PHY and channel description, which the face does not build
(WDK 8.1 windot11.h). The permitted scans use the existing request.

Normal and trace host tests cover cache answers and suppression while
connected, the ten-minute age and thirty-second quiet thresholds, fresh
and stale associated-only caches, the empty-cache safeguard, and the scan
after a roam. They also cover an unrefreshed cache near tick zero, continuous
traffic through the thirty-minute ceiling with suppression after refresh,
and cached answers through the retry window after either a failed scan
confirm or a failed enumeration. They check that a partial overflow marks
a refresh only when whole entries are kept, that a fresh cache still
suppresses a scan across tick wrap, and that periodic sampling expires
old refresh and traffic markers over a full tick cycle. They check that the
reset leading a connect from OP keeps both markers and their timestamps,
that upper scans after the connect get cache answers during freshness and
retry windows, and that the clock expires the markers at ten and thirty
minutes so a scan can go to the image again. They check that rebuilding
the same connect policy while its reset is out keeps both markers. A second
SSID set takes over the issued connect-led reset and keeps both markers at
confirmation. A recovery reset clears both markers even when a new connect
takes it over and is CONNECTING at confirmation.
They also check that a connect-led reset clears both markers at confirmation
after disassociation or a radio-off indication gives up the attempt.
A reset followed by bring-up still clears both markers and discards a
pending scan enumeration. Trace builds record
scalar reason codes for suppression and for allowed connected scans,
including distinct codes for the ceiling and retry window.

The T2UB image (RTL8821CU, rtwlanu 1030.44) uses the INF keyword
`RegROAMSensitiveLevel` to trigger its own RSSI-based partial roam scan.
The INF value of 70 gives an OFDM threshold of about -65 dBm. Under
emulation the scan holds TX for 25-40 s. On routes A, B and C the face
answers 127 for this keyword, whatever the registry holds: 127 is the INF's
maximum and the image's own default when the keyword is absent, and puts the
threshold near -122 dBm, so the image's RSSI check never starts a roam scan.
The override applies to every Realtek image the layer hosts that reads the
keyword, and the adapter's Advanced "Roaming Sensitivity" setting has no
effect under the face. The image keeps its TX-failure-rate roam; a lost link
is reported as before and Wireless Zero Configuration (WZC) reconnects.
Single-AP use is unaffected. On a weak-signal multi-AP network the link stays
on the current AP until it fails. The host tests cover case-blind integer and
hex-integer reads over registry values, registry fallback for binary reads,
and a longer keyword sharing the prefix and an absent keyword, which are not
overridden; on route A the layer's handle reads 127 over a stored 70 while an
NDIS 5 miniport's handle reads the stored value.
