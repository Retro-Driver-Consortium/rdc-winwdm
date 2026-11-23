# Test records

Records of test runs: what was run, on what, and what was read. A record carries no date; it names the commit it read and the versions of what it ran on (`AGENTS.md`, "Commits and tracked text"). A reading on an emulator is called that, and a single reading is called single.

The imported tree's own records are `src/qa/RESULTS.md` and `src/qa/evidence/`, read as they stand; every guest reading in them is on QEMU. They are brought into this folder as the phases of `docs/roadmap.md` take each system up.

- [readme-results.md](readme-results.md): the guest and host results the imported `README.md` stated, moved here word for word (roadmap question 14); every reading on QEMU.
- [import-and-host-tests.md](import-and-host-tests.md): the import checked against its `SHA256SUMS`; the tree's host tests (`make check`) before and after the text normalisation; the text check on the tree and on planted faults.
