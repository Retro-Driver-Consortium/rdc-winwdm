<!-- note to task 6.7 -->
  Single QEMU emulator readings recorded in [NDIS final-round guest readings](testing/ndis-final-round-readings.md): NT 4.0, 3.51 and 3.1 read passing traffic through the NT translators before and after unplug and replug. Windows 95 OSR2 is partial: traffic passed before unplug, with one fragmented echo lost in each of two runs. After removal and a delayed replug the guest saw the adapter return, then stalled before the traffic check. Task 6.7 stays unticked.

<!-- note to task 6.10 -->
  The NDIS 5.1 host is built. Task 6.10-R was not read with the available miniports, which register NDIS 5.0 and import no `NdisGetVersion`. A 5.1 test miniport is needed (task 6.11). See [NDIS final-round guest readings](testing/ndis-final-round-readings.md).

<!-- end of list in section ## Phase 6 - NDIS 5 miniports beside each system's NDIS -->
- [ ] 6.11 Provide an NDIS 5.1 test miniport for task 6.10-R that imports and calls `NdisGetVersion`, passes traffic and exposes its orderly shutdown handler to the reading.
