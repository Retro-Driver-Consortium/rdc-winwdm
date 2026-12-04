<!-- note to task 4.10-R -->
  Also read version 2 whole-disk names and SCSI addresses against the native class on each guest. Include multiple disks and LUNs on a port, a shared port with slots below two controllers, reused ports, controller removal or restart, timeout, and both HOSTCTL/WDMHOST version pairings. Check that the Partition0 read-attributes open mounts nothing and reads no media, that NT 3.1, 3.50 and 3.51 answer GET_ADDRESS in the class driver, and that disk ordinal gaps are handled (design record 0056).

<!-- question 570 -->
570. **How is the disk array added to the controller inventory?** (task 4.10-R). (a) A separate v2 request with a third array and v1 fallback; (b) variable disk data embedded in the port stride. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommended options: (a).

<!-- question 571 -->
571. **What establishes the disk identity?** (task 4.10-R). (a) The canonical NT class disk name and its own SCSI address joined to a unique live port; (b) private class extensions or inferred ordinals. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommended options: (a).

<!-- question 572 -->
572. **How does HOSTCTL show disks?** (task 4.10-R). (a) Human disk lines and machine D records; (b) human output alone. **Recommended: (a).** **Decided** under the maintainers' instruction to take the recommended options: (a). Command wording is draft.
