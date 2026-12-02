<!-- question 623 -->
623. **Lifetime of an NT 4.0 split** (task 1.8, design record 0067 section 5). (a) Merge after the last restore when equivalence is proved and retain a bounded WB split otherwise, with verified lifetime. (b) Retain all splits until shutdown. **Recommended (a).**
<!-- question 624 -->
624. **Admission of NT 4.0 profiles** (task 1.8, design record 0067 section 5). (a) Admit verified kernel and HAL profiles after proving root propagation, NT bookkeeping and alias lifetime. (b) Keep the split diagnostic pending a native memory-manager facility. **Recommended (a).**
<!-- question 625 -->
625. **PAT slot policy** (task 1.8, design record 0068 section 6). (a) Use an authorized existing WC entry or reserve and program a proven slot once per profile. (b) Require an authorized existing WC entry. **Recommended (a).**
<!-- question 626 -->
626. **USWC acceptance** (task 1.8, design record 0068 section 6). (a) Require an XP reading of this pair before enabling USWC. (b) Accept USWC as WC by name. **Recommended (a).**
<!-- question 627 -->
627. **MP admission** (task 1.8, design record 0068 section 6). (a) Enable each verified kernel and HAL with an acknowledged synchronous broadcast. (b) Wait for one broadcast path covering all four releases. **Recommended (a).**
<!-- question 628 -->
628. **PAE admission** (task 1.8, design record 0068 section 6). (a) Keep PAE refused pending a verified legacy NT PAE guest reading and model the walk in the meantime. (b) Enable using a synthetic model and architectural checks alone. **Recommended (a).**
