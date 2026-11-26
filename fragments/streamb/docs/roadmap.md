<!-- note to question 348 -->
Built: `src/host/hstrlock.asm` and `src/host/hstrlockc.c`, linked by `src/host/hload.c` for the image `src/host/hpure.h`'s `WhStreamLockImage` names; host-tested (`docs/testing/stream-host-lock.md`), not read in a guest.
<!-- note to task 5.3 -->
  The driver host's locking routine for the library (record 0033, section 8, step 5; question 348): built and host-tested (`docs/testing/stream-host-lock.md`), its NT 4.0 reading with step 6's minidriver and client not taken.
