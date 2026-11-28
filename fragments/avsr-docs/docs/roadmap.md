<!-- note to task 5.1-R -->
  A single QEMU emulator reading on Windows 95 OSR2 mapped the library, linked the eight PortCls imports and started the driver ([PortCls library reading](testing/portcls-library-reading.md)).
<!-- note to task 5.3-R -->
  Single QEMU emulator readings covered both NT minidrivers on Windows NT 4.0 and 3.51, bad-buffer refusal from two client threads (including NT 4.0's host locking path), eject, Windows 95 OSR2 stage 2 and its kernel client, and NT placement by HOSTCTL. Simultaneous entry to the host locking routine was not traced, so the "at once" clause of `streamb-nt40-badbuf` remains unread. Explorer installer placement remains unread on NT and Windows 95 ([stream class final-round readings](testing/stream-class-final-round-readings.md)).
