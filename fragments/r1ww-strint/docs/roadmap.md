<!-- end of list in section ## Phase 5 - The class modules -->

- [ ] 5.6 Serve interrupts and bus-master DMA in `STREAM.SYS` on Windows 95 and NT 3.1 through 4.0 (question 325, design record 0033, sections 3.3 and 7). Connect the minidriver's ISR, synchronize its callbacks, and provide the DMA buffer and DMA SRB mappings. Release 2.
- [ ] 5.6-R Read task 5.6 in QEMU on Windows 95 and NT 3.1 through 4.0 with available guest bases. Open a stream on the edu test minidriver, transfer and verify data with DMA interrupts, and close and remove the device.

<!-- note to question 325 -->
    The maintainers superseded that decision (maintainers: "In release 1"). Roadmap question 574 supersedes the original release assignment. Option (b) and its guest readings belong to release 2 as tasks 5.6 and 5.6-R.
