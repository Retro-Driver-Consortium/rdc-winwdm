<!-- end of list in section ## Phase 5 - The class modules -->
- [ ] 5.5 AVStream for XP capture minidrivers in release 1. Extend the host KS on Windows 95 and NT 3.1 to 4.0, and supply the required compatibility on Windows 98, 98 Second Edition, Me and 2000 through the WDM supplement and loader. Start with `usbvideo.sys` and the Win32 `AVSTEST.EXE` client. See [design record 0050](design/0050-avstream.md) and the [host import inventory](testing/avstream-inventory.md).
- [ ] 5.5-R Read record 0050, section 7. Capture valid frames with the XP driver and a UVC camera on Windows 95 OSR2, NT 4.0 and NT 3.51, and with the supplement on Windows 98, 98 Second Edition, Me and 2000. Include the Logitech Brio 100 passthrough leg, the hosted synthetic stream, and cancellation, restart, close and removal. Read a second video capture input if one is available. The recorded QEMU readings cover [NT 4.0 simulated UVC and real Brio 100 passthrough](testing/avstream-nt-camera.md), Windows 95 OSR2 synthetic AVStream through the QA gateway ([record 0053](design/0053-gateway-stream-pins.md), `avs-c-osr2-avs-1`), and the Windows 2000 supplement with simulated UVC (`avs-9x-w2k-12`). NT 3.51 captured with both cameras and still has an open pin close fault. Detach on Windows 98 Second Edition and Me and the Windows 95 release-image gate (question 323) are owed. Windows 95 retail and the XP camera on NT 3.1 and 3.50 are outside the planned release 1 readings (see [the untested list](testing/untested-release-1.md)).

<!-- question 554 -->
554. **AVStream class location** (task 5.5; record 0050, section 3.1). (a) Shared KS sources with host and native-WDM adapters. (b) Independent classes. **Recommended: (a)** to share object and queue rules. Taken under the maintainers' standing overnight instruction, for confirmation.

<!-- question 555 -->
555. **Initial processing and inputs** (task 5.5; record 0050, section 3.3). (a) Pin-centric camera first, then a bounded filter-centric path with a synthetic fixture and a second vendor video driver if available. (b) Require a second vendor driver and full graph support for the first capture. **Recommended: (a)** based on the inventory. Taken under the maintainers' standing overnight instruction, for confirmation.

<!-- question 556 -->
556. **Frames and clocks** (task 5.5; record 0050, section 3.4). (a) System-memory framing and required clock interfaces with reported resolution. (b) General DMA allocators and XP clock precision for the first capture. **Recommended: (a)** for the initial transport. Taken under the maintainers' standing overnight instruction, for confirmation.

<!-- question 557 -->
557. **Native KS ownership** (task 5.5; record 0050, section 4). (a) Fill compatible gaps and use coherent private groups for adopted drivers where required. (b) Register overrides for native KS exports. **Recommended: (a)** to keep one owner for each coupled group. Taken under the maintainers' standing overnight instruction, for confirmation.

<!-- question 558 -->
558. **Win32 capture transport** (task 5.5; record 0050, section 5). (a) Raw KS on NT and native WDM, bounded WDMKIT marshalling on Windows 95. (b) A DirectShow proxy. **Recommended: (a)** for the common capture client. Taken under the maintainers' standing overnight instruction, for confirmation.

<!-- question 559 -->
559. **Capture acceptance** (task 5.5; record 0050, section 7). (a) Frames and lifecycle readings per target, with Brio passthrough and an emulated fixture where helpful. (b) Import binding and start only. **Recommended: (a)** to exercise the queue, USB transport and teardown. Taken under the maintainers' standing overnight instruction, for confirmation.
