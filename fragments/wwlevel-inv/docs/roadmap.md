<!-- end of list in section ## Phase 4 - Windows NT 3.1 to 4.0 -->
- [ ] 4.10 Publish the read-only WDMHOST PCI USB inventory and observed SCSI port associations on NT 3.1 to 4.0, with HOSTCTL output (design record 0056).
- [ ] 4.10-R Read the controller inventory and SCSI port join on QEMU on NT 3.1, 3.50, 3.51 and 4.0 with multiple hosted PCI USB controllers, UAS, a shared port and removal/restart (design record 0056).

<!-- question 567 -->
567. **How is the hosted controller inventory published?** (task 4.10). (a) A buffered read-access IOCTL with a versioned size header; (b) a registry snapshot. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommendation: (a).

<!-- question 568 -->
568. **What association can an inventory row assert?** (task 4.10). (a) The live, observed port creation origin, with unknown fields preserved; (b) infer origin from provider identity or controller count. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommendation: (a).

<!-- question 569 -->
569. **How does HOSTCTL show the inventory?** (task 4.10). (a) Human output and tab-separated output via /machine; (b) human output alone. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommendation: (a). Command wording is draft.
