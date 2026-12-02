<!-- note to question 594 -->
Later decision (maintainers): make the Windows 95 implementations of `IoReportResourceUsage` and `IoReportResourceForDetection` exact, keeping `eqn.sys`, `parport.sys` and `rocket.sys` loading, so the hold of this answer ends for these two names; design record 0064 (questions 595 to 599) is the design.
<!-- question 595 -->
595. **The status of a refused resource report on Windows 95.** (a) `STATUS_CONFLICTING_ADDRESSES` with `*ConflictDetected` `TRUE` and nothing claimed. (b) `STATUS_SUCCESS` with `*ConflictDetected` `TRUE` and nothing claimed. **Recommended: (a).** It is the NT DDK's reading. Taken as recommended pending the independent review of design record 0064 section 7; not a maintainers' answer.
<!-- question 596 -->
596. **A failed replace of a resource claim.** (a) The owner's earlier claims stay. (b) They are released first. **Recommended: (a).** Taken as recommended pending the independent review of design record 0064 section 7; not a maintainers' answer.
<!-- question 597 -->
597. **Resource claims at unload on Windows 95.** (a) The loader releases a driver's claims when it unloads the image. (b) Only the driver's own release. **Recommended: (a).** Taken as recommended pending the independent review of design record 0064 section 7; not a maintainers' answer.
<!-- question 598 -->
598. **Resource reports on Windows 3.x.** (a) The same code with an empty system set, so that only claims between hosted drivers conflict. (b) The two names unsupplied there. **Recommended: (a).** Taken as recommended pending the independent review of design record 0064 section 7; not a maintainers' answer.
<!-- question 599 -->
599. **When the Windows XP reading of the resource reports is taken.** (a) Before design record 0064 is called agreed. (b) After. **Recommended: (b).** Taken as recommended pending the independent review of design record 0064 section 7; not a maintainers' answer.
