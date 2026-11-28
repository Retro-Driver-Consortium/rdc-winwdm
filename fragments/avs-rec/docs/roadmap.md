<!-- end of list in section ## Phase 5 - The class modules -->
- [ ] 5.5 AVStream for XP capture minidrivers in release 1. [Design record 0050](design/0050-avstream.md) is agreed. Merged into `dev` and host-tested: the XP ABI and import binding, object dispatch and automation, streaming and allocator and clock support, USB and device lifetime integration, NT `AVSTEST.EXE`, and the native WDM supplement and loader code for Windows 98, 98 Second Edition, Me and 2000. The [NT client record](testing/avstream-step-5.md) and [native supplement record](testing/avstream-step-6.md) describe the implemented paths and limits. The task stays open for the Windows 95 Win32 transport under [record 0053](design/0053-gateway-stream-pins.md), task 3.6, whose code is still to merge into `dev`.
- [ ] 5.5-R No AVStream guest reading yet. Read [record 0050, section 7](design/0050-avstream.md#7-guest-readings-owed-and-limits-question-559): on NT 4.0 and 3.51 capture valid frames with XP `usbvideo.sys` and a simulated UVC camera, and record the Logitech Brio 100 passthrough separately after WINUSB client interface version 5 and its matching bridge are available ([record 0026](design/0026-winusb-beside-the-host.md)). Exercise the hosted synthetic stream on NT, including 3.1 and 3.50. On Windows 95 OSR2 read the synthetic stream and XP camera through the [record 0053 gateway](design/0053-gateway-stream-pins.md). On Windows 98 Second Edition, Me and 2000 read the camera with the native WDM supplement and record the chosen provider. Qualify the staged devnode loader and read Windows 98 first edition before claiming compatibility there. Include cancellation, STOP and restart, pending close and removal, and read a second video capture input if available. Windows 95 retail and XP camera capture on NT 3.1 and 3.50 are outside the planned release 1 readings. See [the untested list](testing/untested-release-1.md).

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
