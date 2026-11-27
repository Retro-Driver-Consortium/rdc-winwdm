<!-- note to task 4.8-R -->
- [ ] 4.9 The host answers the MSI4HLPR internal helper query on \Device\Msi4Hlpr, returning its callable Unicode resolver with hosted-import semantics and no extra installed helper. Draft design record 0046; questions 538 to 540 open; host tests and owed readings in docs/testing/msi4nt-helper-device.md. Not merged.
- [ ] 4.9-R Read the helper reply, hosted and system routine addresses, unknown names, MSI delivery, collision and startup rollback on NT 3.1, 3.5, 3.51 and 4.0 with no separate helper installed (design record 0046, section 7). Not read in a guest.
<!-- question 538 -->
538. **Helper device name collision** (design record 0046). (a) Fail host startup and release its new devices if \Device\Msi4Hlpr already exists; (b) keep loading without the helper. **Recommended: (a)**: a different provider might return system addresses that bypass hosted overrides. Open.
<!-- question 539 -->
539. **Helper query and lookup IRQL** (design record 0046). (a) Nonpaged query through DISPATCH_LEVEL, returned Unicode lookup at PASSIVE_LEVEL only, NULL otherwise; (b) restrict both to PASSIVE_LEVEL. **Recommended: (a)**: the query returns a fixed pointer without reading export data, while the existing loader reader may touch pageable data. Open.
<!-- question 540 -->
540. **Retained resolver lifetime** (design record 0046). (a) Preserve the host's lack of unload callback, delete the helper only on startup rollback; (b) add unload with a new client lifetime protocol. **Recommended: (a)**: MSI4HLPR version 1 has no release operation and clients drop the device reference before using the pointer. Open.
