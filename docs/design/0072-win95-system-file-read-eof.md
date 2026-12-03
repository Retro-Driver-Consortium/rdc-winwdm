# 0072 - Windows 95 system file reads at end of file

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreement is pending.

The code and this record came together because the guest reading and
the fix were part of the same diagnosis.

This record amends design record 0008, section 3.4. The WWXPFIL emulator
probe on Windows 95 RTM and OSR2 read from a two-byte file. IFSMgr's
R0_READFILE left ECX at the requested count when it copied fewer bytes,
and returned success at and beyond the end of the file.

Before a nonzero-length read of a system file, ask the file worker for
its size through R0_GETFILESIZE (D800h), with the handle in EBX and the
size returned in EAX, as documented in record 0008, section 2. If the
offset is at or past the returned size, report STATUS_END_OF_FILE with
zero bytes moved and issue no read. Otherwise limit the count to the bytes
from the offset to the returned end of the file. Lock and unlock only
that buffer range and report that count on a successful read. A zero-length
read keeps the original path and skips the size query.

If the size call returns carry, use the original length and report the
read's ECX as before. Read errors still take their status from the read
call's error. Writes, reads of hosted device files and the image loader's
reads keep their existing paths.

Model the observed ECX behaviour in vmm_file_test. Read the two-byte file
with lengths 8, 1 and 2 at offset 0, then with length 8 at offsets 1, 2
and 5. Check the statuses, byte counts, buffer contents, read call lengths
and buffer lock lengths, as well as the ECX fallback after a refused size
call. Run the same test against an altered copy that skips the size
query and require the regression check to fail. Check zero-length reads
at offsets 0 and 5 on the two-byte file and at offset 0 on an empty file.
Each succeeds with zero bytes moved and sends only the read request.

## Decisions on the open items (delegated)

Delegated (recommended option), for the maintainers to confirm; they come from the lane and main, not from words of the maintainers. In place, with no code change. Each item is a named limit or a
known issue.

- Concurrent truncation or growth between the size query and the read:
  named limit. The race is inherent in two worker requests, as it is for
  a native caller that queries the size before its own read.
- A failed size query falling back to the read's ECX: known issue. The
  size call fails only for an invalid handle, so the fallback is reached
  only when the read itself is about to fail.
- The handle position after a read with an explicit offset at or past
  the end of the file: known issue, unverified on a guest.
- Files of 4 GiB or more: named limit. Windows 95 OSR2 FAT32 files cap at
  4 GiB less one byte, and the size and the ring-0 offset are both 32-bit.
