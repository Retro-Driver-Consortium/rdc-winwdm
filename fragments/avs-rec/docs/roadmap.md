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
