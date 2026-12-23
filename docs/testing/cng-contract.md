# RDCCNG.SYS: the contract read from Windows' BCrypt, and the host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0116 (task 6.24). Each reading here was taken once: single readings. Section 4 has the guest readings (task 6.24-R).

## 1. Windows' BCrypt where the documentation is silent

**Read:** `src/qa/cng_contract_probe.py`, run once with `python -I -B src/qa/cng_contract_probe.py` on the build host, Windows 11 build 26300, through ctypes over its user-mode `bcrypt.dll` (SHA-256 `fb658b74aea2fc655d86e6f567c69e251a527c413a750d3952a7830fc715b446`), whose primitives are in `bcryptprimitives.dll` (SHA-256 `6876433316c874bc44e2bac7e344a598e3ea374c2aa060def153ed5a2f09364e`). This is user mode on a later Windows, not kernel-mode CNG on Windows 7: where the two differ, the kernel-mode reading on Windows 7 in section 4 decides.

**Observed**, the probe's output in substance:

- **The chaining value of a CBC key.** A first call with no IV gives the ECB result of its block (a zero IV); a second call with no IV gives the block chained from the first call's last ciphertext. A call with an IV leaves the IV buffer holding its last ciphertext block, and the next call with no IV chains from that block: the IV call set the key's value too. A call refused with `STATUS_INVALID_BUFFER_SIZE` (0xC0000206) leaves the value as it was.
- **The size query** (`pbOutput` NULL): `STATUS_SUCCESS` with the size. Encrypting 16 bytes: 16, padded 32; 15 bytes: `STATUS_INVALID_BUFFER_SIZE` with 15, padded 16; 0 bytes: 0, padded 16. Decrypting 16 bytes padded: 16; 15 bytes padded: `STATUS_INVALID_BUFFER_SIZE` with 15.
- **Other sizes.** Encrypting 32 bytes into 16: `STATUS_BUFFER_TOO_SMALL` (0xC0000023). An IV of 15 bytes: `STATUS_INVALID_BUFFER_SIZE`; of 17 bytes: success. An IV with an ECB key: `STATUS_INVALID_PARAMETER` (0xC000000D). `dwFlags` 2 (not `BCRYPT_BLOCK_PADDING`): success, the bit not read. A padded 20-byte message encrypts to 32 bytes; decrypted into 20 bytes, success with 20; into 19, `STATUS_BUFFER_TOO_SMALL` with 20. Bad padding: `STATUS_DATA_ERROR` (0xC000003E).
- **Properties of an AES algorithm.** Size queries: `BlockLength` 4, `ChainingMode` 32 (`ChainingModeCBC` and its NUL), `KeyLengths` 12, `AlgorithmName` 8, `BlockSizeList` 4; `KeyLength` and an unknown name: `STATUS_NOT_SUPPORTED` (0xC00000BB). A 3-byte buffer for a 4-byte value: `STATUS_BUFFER_TOO_SMALL` with 4. Setting `ChainingModeECB`: success; `ChainingModeN/A`: `STATUS_NOT_SUPPORTED`; another value: `STATUS_INVALID_PARAMETER`.
- **Opening and closing.** Algorithm `XYZ`: `STATUS_NOT_FOUND` (0xC0000225); implementation `Bogus`: `STATUS_NOT_FOUND`. Closing with flags 1: success; closing NULL: `STATUS_INVALID_HANDLE` (0xC0000008).
- **SHA-1.** A secret on a hash opened without the HMAC flag: `STATUS_INVALID_PARAMETER`. Finishing into 19 or 21 bytes: `STATUS_INVALID_PARAMETER`. `abc` gives `a9993e364706816aba3e25717850c26c9cd0d89d`. After the finish, more data and a second finish: `STATUS_INVALID_HANDLE`; the destroy: success.

**Read again**, after a review of the branch, with the probe's second part (`more()`), the same host and DLLs:

- A padded call with no IV starts from the key's value, and leaves the key's value zero; a padded call with an IV leaves the key's value zero and the IV buffer holding the last ciphertext block; a padded decrypt leaves the key's value zero.
- The size query answers before the IV is looked at: a 15-byte IV and an IV with an ECB key both give success with 16.
- Keys of 17 and 31 bytes: `STATUS_INVALID_PARAMETER`; of 33, 40 and 64 bytes: success, a 256-bit key.
- `IV` set on a key: 15 and 17 bytes `STATUS_INVALID_PARAMETER`, 16 bytes success, and the next call with no IV starts from it; on an algorithm `STATUS_NOT_SUPPORTED`; on an ECB key, success.
- A call of no block with an IV keeps the key's value and the IV buffer, and an IV it would not use (15 bytes, or any with an ECB key) is not refused.
- `ChainingMode` given as `ChainingModeECB` and its NUL in a longer buffer: success with `cbInput` 0, 10 and 80; with characters after the name and before the NUL, `cbInput` 30, `STATUS_INVALID_PARAMETER`, so the value is read to its NUL whatever `cbInput` says.
- A hash handle: `HashBlockLength` `STATUS_NOT_SUPPORTED`; after the finish, `HashDigestLength` and `AlgorithmName` still succeed.

**Read a third time**, after a second review, the same probe and host:

- Padded decryption of a 20-byte message (32 bytes): into 15 bytes, `STATUS_BUFFER_TOO_SMALL` with 32, the IV buffer and the key's value kept; into 16 and 19 bytes, `STATUS_BUFFER_TOO_SMALL` with 20, the IV buffer holding the last block and the key's value zero; into 20 bytes, success with 20, the same state.
- A bad padding: `STATUS_DATA_ERROR`, the IV buffer holding the block and the key's value zero.
- A NULL input of no bytes: encryption `STATUS_INVALID_PARAMETER` with 0 (padded, with 16); decryption success with 0; an empty input that is not NULL, success for both.

- A short output against a bad IV (a 15-byte IV, 32 bytes of input): with an 8-byte output, `STATUS_BUFFER_TOO_SMALL` in every mode (32; padded encryption 48); with a 64-byte output, `STATUS_INVALID_BUFFER_SIZE` with the size the call would write (32; padded encryption 48; padded decryption 16, all but the last block). The short output is judged first.
- An ECB key given a 15-byte IV (32 bytes of input): with an 8-byte output, `STATUS_BUFFER_TOO_SMALL` (32; padded encryption 48); with a 64-byte output, `STATUS_INVALID_BUFFER_SIZE` (32; padded encryption 48), not the `STATUS_INVALID_PARAMETER` a 16-byte IV gets: the IV's size is judged after the output's and before ECB's refusal of an IV.

**The MSVC code of ShiftRows.** `RDCCNG.SYS` built by `build_msvc.py class` was disassembled (`capstone` 5.0.7): the routine rotates the state's rows in place through one register, with no stack copy of the state; the earlier form copied the state to a 16-byte stack array, which outlived the block. **And of SHA-1's block**: `sha1Block`'s frame is 0x160 bytes, the message schedule (320 bytes) and the working variables (32 bytes), and both are passed to `WkCngWipe` before it returns.

**AES opened with `BCRYPT_ALG_HANDLE_HMAC_FLAG`**, read apart from the probe on the same host: the open succeeds, a key made from it encrypts as any other, `HashDigestLength` and `BCryptCreateHash`, with and without a secret, answer `STATUS_NOT_SUPPORTED`. **`*pcbResult` after a bad padding**, for inputs of 16, 32 and 48 bytes: the input's length less the value of the last plaintext byte, wrapping below zero.

Two answers of this later Windows were not followed, since Microsoft's documentation states the Windows 7 rule: it accepted a key or hash object one byte short of `ObjectLength` (RDCCNG.SYS answers the short object `STATUS_BUFFER_TOO_SMALL`, as the documentation of `BCryptGenerateSymmetricKey` and `BCryptCreateHash` says); and it accepted `BCRYPT_HASH_REUSABLE_FLAG`, which is Windows 8's (RDCCNG.SYS: `STATUS_INVALID_PARAMETER`). A pointer that is not a BCrypt handle makes Windows' BCrypt fault, as it checks none; the probe passes none.

## 2. The host tests

**Read:** `make check` under WSL's GCC, which builds and runs `build/wkcng_test` (`src/mk/ref.mk`) and `qa/standin_names.py selftest`.

**Observed:** `wkcng_test: 1006 checks, 0 failures` (1013 since the checks of AES opened with the HMAC flag); `standin_names: ... cng.sys 14 exports (8 of netr28u.sys's 8), 2 imports; 0 failures`. The same test built with `-fsanitize=address,undefined -fno-sanitize-recover`, and built with `-m32`, ran with 0 failures. What the checks cover is in design record 0116, section 6. The first sanitizer run found two faults in the test itself (a 16-byte secret given as a 32-byte key, and a close of a handle already freed), both fixed in the test; none in RDCCNG.SYS.

## 3. The static measure

The import directory and the call sites of `netr28u.sys` 5.01.29.0 (SHA-256 `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`) and the import directories of the other images design record 0116, section 2 names, read with Python's `pefile` 2024.8.26 and `capstone` 5.0.7 on the build host; the findings are in that section. The driver packages are vendor files, not tracked (`docs/legal-provenance.md`, "Kernel-mode CNG").

## 4. Guest readings (task 6.24-R)

QEMU 11.1.0 (TCG), a fresh overlay each, single emulator readings. `WKCNGT.SYS` (`src/qa/cng_drv.c`, SHA-256 `0a569f47ead13ff309aa69aa8b236ed71c60e4f3a4818a09a46dbc43dc396b85`) ran the 132 checks `src/qa/cng_contract.c` had then from `DriverEntry` (146 since: the statuses of calls whose effect was only reported, and the sizes at `DISPATCH_LEVEL`; not read again in a guest); the guests' lines were compared, in order, with the same contract run on the build host. `RDCCNG.SYS` is `da872c0905ddba8dd78e22c84f5daa4e69209d24ab1e133125e2c210095891eb`, laid in the folder Setup uses.

| Reading | System and provider | Result |
|---|---|---|
| `wdmcng-cng-95osr2-r2` | Windows 95 OSR2, `RDCCNG.SYS` under `WINWDM.386`, `WdmApproximate=2` | 132 checks, 0 failed |
| `wdmcng-cng-nt40-r2` | NT 4.0, `RDCCNG.SYS` under `WDMHOST.SYS`, WDM 6.00 implemented for the start | 132 checks, 0 failed |
| `wdmcng-cng-win7-r2` | Windows 7 x86, version 6.1.7601, Windows' own `cng.sys`, `a55c41b2b343b1cf53d737ed1752d0510052094ffc60fdb833279a8a52398132` | 132 checks, 0 failed |

**What the checks hold:** the calls of record 0116, section 2; the chaining value across calls, after a refused call, after a call of no block and through the `IV` property; padding both ways, short outputs, and bad padding of three kinds, each `STATUS_DATA_ERROR`, the IV buffer read after the first of them (it holds the last block); AES opened with `BCRYPT_ALG_HANDLE_HMAC_FLAG` (opened; its key gives the CBC vector; no hash, with or without a secret; no `HashDigestLength`); AES-128, 192 and 256, SHA-1 and HMAC-SHA-1 vectors; and a key, a CBC call and a hash at `DISPATCH_LEVEL`.

**Where Windows 7 answers otherwise**, reported by the driver and not judged:

| Reading | `RDCCNG.SYS` | Windows 7 |
|---|---|---|
| A key object one byte short of `ObjectLength` | `STATUS_BUFFER_TOO_SMALL` | success |
| `*pcbResult` after a bad padding, 32 and 16 bytes of input | untouched | 16 and 0 |
| The key's value after a bad padding, an IV given | zero | the value before the call |
| The same, no IV given | zero | the last ciphertext block |
| The key's value after an output too short for the plaintext, an IV given | zero | the value before the call |

**The first readings failed.** `wdmcng-cng-95osr2-r1` and `wdmcng-cng-nt40-r1`, with an earlier contract of 120 checks and the `RDCCNG.SYS` of the 1.6 kit (`3cb86eef49e7276505425ba889332f8a8e7e8dedf10e65be1ab039c28553dd5b`, the same file in the kits of 1.3, 1.4 and 1.5), each failed the same four: SHA-1 of `abc`, HMAC-SHA-1, SHA-1 at `DISPATCH_LEVEL`, and the CBC stream of record 0116, section 2. The cause is in record 0116, section 6. The CBC stream is no second fault: its key is the SHA-1 of `MEDI`, and on the same image every AES and CBC vector with a fixed key passes, read with `src/qa/cng_image_test.c` on the build host.

**Without `RDCCNG.SYS`** (`wdmcng-cngno-95osr2-r1`, `wdmcng-cngno-nt40-r1`) the driver did not run on either system: both loaders named the twelve `cng.sys` imports as missing and refused the image. The rig's own verdict on these two was a failure, each for one check of the rig that asked for a log line the loader does not write; the refusal was read from the log.

**Setup** (record 0172, section 8.3, leg 5), the released 1.6 kit with WDM 6.00 chosen on the levels page, then the installed uninstaller, single emulator readings:

| Reading | System | Placed | After the uninstall and a restart |
|---|---|---|---|
| `wdmcng-setup16-95-2` | Windows 95 OSR2 | `RDCCNG.SYS` and its ownership record (`Wdm600Cng`) | no file of the kit, no `WINWDM` folder, no uninstall entry |
| `wdmcng-setup16-nt40-1` | NT 4.0 | the same | the same |

A first Windows 95 run, `wdmcng-setup16-95-1`, placed the file but did not remove it: the rig never saw the uninstaller's window, so nothing was pressed and the kit stayed installed; why the window was not seen was not found. The kit's `RDCCNG.SYS` is the one with the SHA-1 fault; Setup's script for the file is the same for the corrected one, whose placement by a 1.7 kit is not read.
