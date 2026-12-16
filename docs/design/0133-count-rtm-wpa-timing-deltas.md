# 0133 - Count WPA timing deltas across both delays on Windows 95 RTM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed, an independent review agreeing (`AGENTS.md`, "How work is done": the blanket decision). It amends record 0076. The guest reading of section "Verification" is pending. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## RTM measurement

The timing1 diagnostic on the Windows 95 RTM QEMU model measured seven
SNonce batches across cold join and rejoin. Each batch used the sampler
from [record 0076](0076-wpa-legacy-random.md), with 504 Sleep(0) intervals
and eight Sleep(1) intervals. Every measured delta was positive.
QueryPerformanceFrequency reported 1,193,180 Hz (about 0.84 us per tick).
The sampler took 88-102 ms before histogram output.

| Phase | Batches | Sleep(0) values beyond 1 and 2 ticks | Original filter |
| --- | --- | --- | --- |
| Cold join | 2, 3 | 133 in each | Rejected |
| Cold join | 4 | 30 and 134 | Passed |
| Rejoin | 5, 6, 7 | 128, 233 and 130, respectively | Rejected |
| Rejoin | 8 | 29 and 151 | Passed |

In each batch, 502 or 503 of the 504 Sleep(0) deltas were 1 or 2 ticks.
Each larger delta occurred once. The original four-value threshold
therefore depended on whether a batch contained a second rare short-delay
value. All eight Sleep(1) deltas in each batch were distinct and disjoint
from the Sleep(0) values. The combined count was 11 in each of the five
rejected batches and 12 in each of the two passing batches.

Both passing requests sent EAPOL message 2 and completed key negotiation.
On the passing rejoin, the model saw the first message 2 about 1.05 s after
its initial message 1 and accepted the reply to the retransmission. The
earlier Wait4 RTM reading rejected all four rejoin requests for short-delay
variation. Its same-build OSR2 control completed both handshakes with the
random source unrecorded. These observations establish recurring rejection
on RTM and supply neither an independent attempt rate nor an entropy
estimate.

## Proposed decision

On Windows 95 RTM, when the CryptoAPI export check in record 0076 has
selected the legacy QueryPerformanceCounter fallback, require at least
four distinct positive deltas across all 512 intervals. Count the union
of Sleep(0) and Sleep(1) deltas, so a value shared by both delays counts
once and a zero delta does not count. Use one batch per request, with
the existing eight Sleep(1) and 504 Sleep(0) calls and no retry. The
sampling cost stays the same.

Resolve GetVersionExA at run time from the KERNEL32 handle already
opened for QueryPerformanceCounter. Select this rule only when
OSVERSIONINFOA reports the Windows platform, version 4.0, build 950
in the low word, and an empty or space-only CSD string. This uses the
same Windows build field as the version query in
src/qa/infconv/infconv_win.c. A missing or failed query, a different
build or platform, or an edition suffix leaves the original Sleep(0)
rule in force. Windows 95 RTM with Service Pack 1 and OSR1 report the
CSD string "A" and keep the Sleep(0) rule; they are not systems of record
0122's table. CryptoAPI selection, the monotonicity check, the inputs
to SHA-256, the DRBG sequence and failure cleanup follow record 0076.

The union would have admitted all five measured rejects. The eight
Sleep(1) values dominate the union and clear the threshold by themselves
in every measured batch. Counting both delays weakens the gross-failure
filter. It mainly rejects a frozen counter or a counter stuck repeating
fewer than four positive deltas, and even a predictable sequence can
pass. The fallback credits zero bits of min-entropy.

## Verification

- Run the host random test with union-only successes and the four-value
  boundary, including a shared value and repeated and zero deltas in a
  three-value batch. Check one full batch with eight Sleep(1) calls,
  rejection of frozen or backward counters and hash failure, and
  cleanup. Exercise the original filter outside RTM and CryptoAPI
  selection. Check that altered copies fail the corresponding tests.
- Check linked imports and i386 instructions. On the same QEMU model,
  read RTM cold join and rejoin with the final helper and use OSR2 as a
  same-build control. Record source selection, message 2, completed key
  negotiation, batch duration, and message 1 to message 2 time against
  the authenticator deadline. Keep the guest reading open until those
  results are recorded and the deadline is met.
