# The import, the host tests and the text check

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read when the tree was imported and the standards added (roadmap tasks 0.2, 0.4 and 0.5). Each reading here was taken once: single readings. No guest was run and the full build was not run.

## 1. The import against its `SHA256SUMS`

**Read:** the 311 files as placed, before any change, with `sha256sum -c SHA256SUMS` from the repository's root, and the file list compared with the listing's.

**Observed:** each of the 295 entries of `SHA256SUMS` matched its file. 16 files are not listed in it: `SHA256SUMS` itself, and 15 others, `src/host/husb.c`, `src/kernel/vxd_loader.c`, `src/qa/bugcheck_gdb.py`, `src/qa/load_client.c`, `src/qa/usb_test_drv.c`, `src/qa/vmm_load_test.c`, `src/qa/w9x_boot.py`, `src/qa/wkusbt.inf`, and in `src/qa/evidence` `host-nt31-start.txt`, `host-usb-bridge.txt`, `host-usb-iso.txt`, `host-usb-urb.txt`, `host-winmm-wavecyclic.txt`, `rebuild-matrix.txt` and `vmm-pe-loader.txt` (roadmap question 13). No listed file was missing.

**Then:** the files were committed as the first commit of `main` with git's line-ending conversion off, and each staged blob compared with `git hash-object --no-filters` of its working file: all 311 the same bytes.

## 2. The host tests

**Run:** `make check` in `src`, the tree's own host tests, with the build host's C compiler: gcc 15.2.0 (Ubuntu 15.2.0-16ubuntu1) and GNU Make 4.4.1, on Ubuntu 26.04 under WSL 2. Twice: on a copy of `src` as placed (commit `82aa76b`, LF line endings), and on a copy of `src` after the normalisation (commit `6044746`, CRLF line endings in the working tree but for the files `.gitattributes` keeps with LF).

**Observed:** both runs built the seven programs with `-Wall -Wextra -Werror` and no warning, and each printed the same result:

| Program | Its line |
|---|---|
| `bitmap_test` | PASS: 84988 reference searches, range counts, run enumeration, bit scans, updates and kernel self-test. |
| `csq_test` | PASS: 7680 concurrent IRPs each completed once; rejection, retry, filtering and cancellation passed. |
| `remove_test` | NT remove locks: wait, pre-signal and concurrent rundown passed. 36 removal races, 7128 concurrent worker acquisitions. |
| `vmm_remove_test` | VMM remove locks: wait, pre-signal and semaphore allocation failure passed. 36 removal races, 7128 concurrent worker acquisitions. |
| `resident_test` | VMM resident pages: 1600 concurrent allocations, interrupt exhaustion, fragmentation, low memory and full reclamation passed. |
| `dma_test` | NT DMA common buffers: inclusive device limits, 32-bit overflow, allocation failure and release passed. |
| `portcls_dispatch_test` | PortCls ISR dispatch: first claim, all members, repeat until idle and unclaimed lines passed. |

`make` exited 0 both times. So GNU Make 4.4.1 read the Makefile with CRLF endings, and gcc the CRLF sources, with the same result as with LF.

**Not run:** the rest of the build (`make media`, `build/KITCHK.EXE`, `src/qa/check_media.py`, `src/installer/release.py`): the build host has no i686 MinGW-w64 cross compiler, JWlink, NSIS or Open Watcom for Linux, and the Windows kits at hand (MSVC 6.0, the NT 4.0 and Windows 98 DDKs, WDK 7.1, Open Watcom 2 for Windows, NASM) are not what this build uses. Whether the CRLF endings change any built output is therefore not read (roadmap task 0.7).

## 3. The text check

**Run:** `python3 -I -B scripts/check-text.py` (Python 3.14.4), on the worktree after the normalisation and on a fresh clone of it.

**Observed:** on both, at the commit that added it, "OK: text check: 231 files, ASCII with CRLF line endings (9 of them under a named exception); 82 files marked -text not read (28 self-test cases)", exit 0. With the documents added and the exception check of the next paragraph, "243 files ... 82 files marked -text not read (34 self-test cases)", exit 0.

**Planted faults,** in a scratch clone, each caught with exit 1: a C file with LF endings; a C file with a UTF-8 section sign (caught as two bytes); a CR LF added to `src/installer/DISK.TXT`, which is kept with LF; the `eol=lf` line of `src/qa/w9x_boot.py` removed from `.gitattributes` (and `.gitattributes`, rewritten with LF by the edit, caught too); `src/qa/host_vm.py` removed from git while still named in the exceptions. Two more, which the first version of the check let through with exit 0: `src/installer/mkmedia.sh` deleted from the working tree but not from git, and `src/qa/w9x_boot.py` marked `-text` in `.gitattributes`; the check was given an exception check with six cases of its own, and both were then caught with exit 1.

**Before the normalisation,** the tree as placed had LF endings in 219 of its 230 text files (CRLF in the other 11), and bytes above 0x7F in `README.md` (25 characters), `src/qa/RESULTS.md` (73), `src/qa/evidence/win98fe-usb-native.txt` (1) and `licenses/MinGW-w64.txt` (8 characters in contributors' names).

## 4. Release entry writer

**Run:** `python tests/test-write-release-entry.py`, the host tests of `scripts/write-release-entry.py`, on fabricated release archives and a collected-file manifest, using Python 3.14 on Windows. Like `tests/test-collect-rc.py`, these tests use temporary fixtures; no guest or release build is run.

**Observed:** 28 tests passed: ASCII and CRLF output, sorted file rows, archive and member hashes, unchanged input bytes, corrupted and missing checksums refused before writing, overwrite refusal and `--force`, version and commit validation, the default repository commit, custom output, collected manifest rows, and an index link added only with `--index` and not duplicated. The writer also refused checksums for absent `bin/` files, GNU binary-marker lines, duplicate archive members, invalid archives, checksum duplicates, unsafe names and input overwrite attempts. It ignored an unmatched checksum outside `bin/`.
