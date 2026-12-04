<!-- note to task 6.7 -->
  Single QEMU emulator readings recorded in [NDIS final-round guest readings](testing/ndis-final-round-readings.md): NT 4.0, 3.51 and 3.1 read passing traffic through the NT translators before and after unplug and replug. Windows 95 OSR2 is partial: traffic passed before unplug, with one fragmented echo lost in each of two runs. After removal and a delayed replug the guest saw the adapter return, then stalled before the traffic check. Task 6.7 stays unticked.

<!-- note to task 6.10 -->
  The NDIS 5.1 host is built. The [NDIS final-round guest readings](testing/ndis-final-round-readings.md) used miniports that register NDIS 5.0. Task 6.11 supplies the 5.1 fixture for the guest readings owed by 6.10-R.

<!-- end of list in section ## Phase 6 - NDIS 5 miniports beside each system's NDIS -->
- [x] 6.11 Provide the NDIS 5.1 build of WKWLTEST.SYS for task 6.10-R that imports and calls `NdisGetVersion`, passes traffic and exposes its orderly shutdown handler to the reading. The build retries at 5.0 on 98 SE and Me for the traffic reading. Guest readings are owed by 6.10-R. See [NDIS 5.1 test miniport](testing/ndis-51-test-miniport.md).
