# 0141. Native Wi-Fi scan completion

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed by direct maintainer instruction for this fix. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

In the hardware reading, a real Realtek adapter on Windows Server 2003 x86
returned an empty list to WZC although the face held 14 entries; this
indication did not change that reading (the cause was found to be elsewhere).

There is no documented NDIS 5.1 scan-completion status; the face sends an empty
NDIS_STATUS_MEDIA_SPECIFIC_INDICATION so that a client listening for
media-specific statuses re-reads the list (maintainers). The face queues the
indication with a null buffer and zero bytes after a successful BSS enumeration
has updated the cache. The existing
worker delivers the status followed by StatusComplete. The trigger is a
successful scan confirm for a scan the face sent, whether the face or
the upper client requested it.

Preserve the refresh reason when starting the enumeration so an unrelated
connection or roaming refresh cannot generate a scan status. Keep cache
handling, OID completion, and scan pacing as specified in record 0115.
An unsuccessful enumeration does not publish a scan status.

Trace builds count sends and receives at the face, identify EAPOL using
its Ethernet type, and record whether the pairwise key is installed at
that point. They also record packet filter sets, image packet statuses,
and the key blob length, completion status, and TKIP group MIC order.
The new trace fields contain no packet, address, SSID, or key bytes.

The face tests check that the indication is queued once after a successful
list read and never after a failed enumeration. The core test checks the
null buffer and StatusComplete at the NDIS 5 boundary and confirms that
the connection refresh leaves the status count unchanged.
