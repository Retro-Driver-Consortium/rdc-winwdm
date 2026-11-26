# The supplicant's crypto: known-answer tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0036, sections 3.9 and 5 (roadmap task 6.9; questions 393 and 396), on the build host only. Host-only; not visible in a guest: the crypto runs in no guest until the supplicant's programs exist. Nothing here was read in a guest.

## 1. What is tested

The internal crypto of wpa_supplicant 2.11 as it arrived in `src/wpa/upstream` (`docs/legal-provenance.md`, "The supplicant"): SHA-1, HMAC-SHA1, PBKDF2-HMAC-SHA1, the SHA-1 PRF of IEEE 802.11, MD5, HMAC-MD5, RC4 with its skip, AES and AES key unwrap.

`src/qa/wpa_crypto_test.c` (built by `src/mk/wpa.mk`, run by `make check`) holds:

- **Published vectors:** HMAC-MD5 and HMAC-SHA1, RFC 2202, cases 1 to 3 of each; PBKDF2-HMAC-SHA1, RFC 6070 (1, 2 and 4096 iterations, and the 25-byte one); the three IEEE 802.11 passphrase-to-PSK vectors and the three IEEE 802.11 SHA-1 PRF vectors as wpa_supplicant's own `src/crypto/crypto_module_tests.c` carries them; AES key unwrap, RFC 3394, vector 4.1; RC4, RFC 6229, the 40-bit key `0102030405` at offset 0.
- **Derived vectors**, made by `src/qa/wpa_vectors.py` with Python's own `hashlib` and `hmac` and an RC4 written there, independent of the C code under test: the 64-byte (TKIP) and 48-byte (CCMP) PTK of a 4-way handshake, from the PMK of the passphrase "password" and SSID "IEEE", the addresses `020000000001` and `020000000002`, the nonces 10h to 2Fh and 80h to 9Fh; the PTK again with the addresses given the other way round; the EAPOL-Key MIC of descriptor versions 1 (HMAC-MD5) and 2 (HMAC-SHA1 cut to 16 bytes) over a synthetic 99-byte buffer with the EAPOL-Key MIC position zeroed (not a valid frame); RC4 of the same key past its first 256 bytes, as WPA's key data skips them.
- **Altered inputs:** each group also runs one case with one byte of its input changed (a key, a salt, a label, a nonce, a frame byte, the RC4 skip), whose answer must differ, and an AES key unwrap of a changed ciphertext, whose integrity check must fail.

`python3 src/qa/wpa_vectors.py --check` computes the published vectors again with Python's library: 17 published vectors, 0 mismatched (the PBKDF2, PRF, HMAC and RC4 ones; the AES vector is not in Python's library and is checked by the C test against RFC 3394's own value).

## 2. Results

Under WSL 2 (`gcc` 15.2.0), in the branch's `src`:

| Run | Result |
|---|---|
| `make build/wpa_crypto_test`, then `./build/wpa_crypto_test` | `wpa_crypto_test: 45 checks, 0 failures` |
| `python3 qa/wpa_vectors.py --check` | `17 published vectors, 0 mismatched` |
| `python3 qa/wpa_crypto_alter.py` (`make wpa-alter`) | `11 altered copies, 11 caught, 0 survived` |

The test's own file is built with `-Wall -Wextra -Werror`, the upstream headers included as a system's (`-isystem`) so that their own unused parameters are not counted; the upstream files themselves are built with their warnings off (`-w`), as third-party code kept as it came.

## 3. The altered copies

`src/qa/wpa_crypto_alter.py` changes one rule of one upstream crypto file in a copy outside the tree and builds the test against it, the unaltered files first: SHA-1's first state word; HMAC-SHA1's inner and outer pad bytes; MD5's first round constant; HMAC-MD5's inner pad byte; PBKDF2 one iteration short; the 802.11 PRF's counter starting at 1; RC4 skipping one byte fewer; AES key unwrap without its integrity check; AES key expansion's first round constant (in the small tables that `aes_i.h` selects; the same change made first to the large `rcon` table survived, since that table is not compiled in, and the copy was moved to the table in use); an AES decryption table word. All 11 are caught.

## 4. Not run

`make check` as a whole was not run: no local build slot was free, and only the new test and its fragment changed (`make -n check` lists the new test among the others and the Makefile reads its new fragment). The handshake through wpa_supplicant's own state machine (`src/rsn_supp/wpa.c`), the door, the port and every guest reading of design record 0036, section 6, are not built yet.
