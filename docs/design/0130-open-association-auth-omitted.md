# 0130 - Open association with an omitted authentication algorithm

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is done"): the independent final review of the Intel 4965 product stack agreed it. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

The Intel 4965 miniport on Windows Me reports success for both the
Native 802.11 association and connection of an open profile, but sets
the association's AuthAlgo to zero. The WDK 7.1 windot11.h revision 1
layout and the image's status builder put AuthAlgo at byte 52 and the
ciphers at bytes 56 and 60. Both ciphers are NONE in the reading.
The peer is the one explicitly requested. The face rejects the
undefined authentication algorithm and queues a disconnect.

For an initial connection operation still open with CONNECT_REQUEST
issued, accept zero AuthAlgo as OPEN only if the attempt explicitly
selected the reported BSSID, the latched authentication is OPEN and
encryption is disabled, and both reported ciphers are NONE. Apply
this interpretation only to a successful, complete revision 1
association indication with the default object type and fixed header
size (88 bytes). Use the attempt's latches, which describe the
required auth and unicast policy requests already accepted before
the connect. Keep the raw indication in the association cache.
Continue to compare the resulting algorithms and peer through the
existing controller policy, and publish the link through the normal
association path.

A different BSSID, invalid or truncated completion, wildcard peer,
nonzero conflicting authentication value, or conflicting cipher
does not qualify for this interpretation. Protected profiles and
roams still require a reported algorithm. A subsequent failed
connection completion withdraws the link through the existing path.

Host checks exercise the Intel result through the face's media
connect indication, BSSID and SSID queries, packet send and receive,
and the supplicant door's link event. Refusal cases cover short and
wrong-peer indications, non-open policy, conflicting algorithms,
and a roam with zero AuthAlgo. The Me emulator reading should
confirm that the successful join persists and then measure DHCP and
ping through the modeled Intel adapter.
