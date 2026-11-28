<!-- end of list in section ## Phase 3 - Windows 95 -->
- [ ] 3.6 Extend the Windows 95 gateway with one video operation set for STREAM.SYS and AVStream (proposed [record 0051](design/0051-gateway-stream-pins.md), questions 560 to 563). This supplies the Win32 transport for tasks 5.3-R and 5.5-R.
- [ ] 3.6-R Read the gateway binding and exit conditions on Windows 95 retail and OSR2 and the shared video operations on OSR2, including a frame above 256 KiB, targeted cancellation and client exit with a read blocked (record 0051, section 6).

<!-- note to question 323 -->
    The hosted kernel can open a pin relative to its filter through ZwCreateFile. The proposed Win32 extension is the shared video gateway in record 0051.

<!-- question 560 -->
560. **Shared gateway record** (task 3.6; record 0051, section 7). (a) Keep one separate record for both classes. (b) Fold the gateway into 0050. **Recommended: (a)** for a single shared protocol and its own acceptance checks. Taken under the maintainers' standing instruction, for confirmation.

<!-- question 561 -->
561. **Video protocol and buffers** (task 3.6; record 0051, section 7). (a) Independently probe video level 2 and marshal private KernelMode property and read IRPs with bounded drains. (b) Bump the original version reply and pass nested caller addresses through general controls. **Recommended: (a)** for compatible discovery and kernel-owned buffers. Taken under the maintainers' standing instruction, for confirmation.

<!-- question 562 -->
562. **Capture request lifetime** (task 3.6; record 0051, section 7). (a) Separate binding and request tokens with timed wait, targeted cancel and release. (b) One blocking call and pin-wide cancellation. **Recommended: (a)** to support multiple reads and allow close to wake them. Taken under the maintainers' standing instruction, for confirmation.

<!-- question 563 -->
563. **Enablement of video operations** (task 3.6-R; record 0051, section 7). (a) First read the level 1 identity and exit conditions and the blocked-read cleanup cases. (b) Enable at the first synthetic frame. **Recommended: (a)** to establish address and handle lifetime. Taken under the maintainers' standing instruction, for confirmation.
