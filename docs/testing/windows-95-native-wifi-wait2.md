# Windows 95 USB Native Wi-Fi start and WPA2 rejoin

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Single QEMU readings on Windows 95 RTM and OSR2 used the emulated
MT7612U and NETGEAR A6210 Windows 7 x86 miniport 5.01.29.0 via route A.
The read was of the instrumented images based on fc9752838.
The evidence comprises debugcon.log, mt7612u.txt, mt7612u-replug.txt,
floppy/WPA95.TXT and result.json preserved by job ID.

| Job | Exit | Passed checks |
| --- | --- | --- |
| wifi95-rtm-wpa2-wait2 | 1 | 24 of 29 |
| wifi95-osr2-wpa2-wait2 | 1 | 26 of 29 |

Both editions passed the first WPA2 join and transferred traffic. OSR2
also completed WPA2 rejoin. There was no qualifying replug or final
shutdown reading of a live replacement adapter in either job.

## Replug

The first attach took CONFIGMG's deferred START path. During replug
CONFIGMG held Register_Device_Driver in a synchronous START. The hosted
PnP thread reached the vendor's InitializeHandlerEx after the new PDO
started and its USB configuration was selected. It submitted an IFSMgr
R0_OPENCREATFILE request and waited on its completion event.

The RTM request and event are c10123ac and c10123d8, respectively
(debugcon.log lines 68503-68505 and 71718-71727). The OSR2 request and
event are c1013338 and c1013364 (lines 68347-68349 and 71374-71383).
The request was outstanding for 29,750 ms on RTM and 29,749 ms on OSR2.
In each run the native file worker first served that request in the
same tick as the withdrawal, after the registration returned. Its
completion DPC signaled the event. The hosted START later succeeded,
and the timeout rollback stopped the stack. See record 0132.

## RTM WPA2 rejoin

The face converted a 113-byte EAPOL frame and the door queued and
delivered it with zero losses for each failed attempt. The supplicant
recognized message 1, entered 4WAY_HANDSHAKE and logged "Failed to get
random data for SNonce" on all four failed attempts (WPA95.TXT lines
337, 444, 569 and 689). It initiated deauthentication before generating
message 2. The later copy of message 1 was deferred after the local
disconnect. There were no rejoin door SENDs or on-air replies.

RTM's first join and both OSR2 handshakes reached PTK derivation, sent
message 2 through the door, received message 3 and completed message 4.
The reading identifies the failure at the supplicant's random request.
It does not identify a CryptoAPI load, export, provider or generation
failure, or a legacy timing-source failure.

| Job | debugcon.log SHA-256 | WPA95.TXT SHA-256 |
| --- | --- | --- |
| wifi95-rtm-wpa2-wait2 | 6f6cb313505c003984a0281d606d397a2fc8bc5e2956aea4abae78843064c79e | 19132eeca163ea67ffc25797a7b76efcbae3465732452eade59d30e6ff03ba7b |
| wifi95-osr2-wpa2-wait2 | 9aeb3f84941f0a98aa0da8578099fdec8f987bee480fb726f6336bd614e5dc9b | 12f4a43959139a103d9becdaf30b55a02e352ae4a3f5156b694c53e3edd865f8 |

