"""Show that the tests of RDCCNG.SYS reject altered copies of its functions
(design record 0116, section 6).

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later

Each altered copy of kernel/wkcng.c or kernel/wkcngalg.c must build and then
fail the named check of qa/cng_contract.c, the reading the guest driver makes,
or, where that reading cannot show it, a check of qa/wkcng_test.c.
"""
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-DWK_HOST_TEST", "-Iqa/cng_host", "-Ikernel", "-Iqa", "-std=c11", "-fshort-wchar", "-O1"]
TESTS = {"contract": ["qa/cng_contract_test.c", "qa/cng_contract.c"],
         "host": ["qa/wkcng_test.c", "kernel/wkcngtab.c"]}
CNG, ALG = "kernel/wkcng.c", "kernel/wkcngalg.c"
# (the fault, the file, the text, its replacement, the test, what the test must say)
ALTERED = (
    ("a call with no IV starts from zero", CNG,
     "copyBytes(chain, pbIV ? pbIV : key->Chain, WK_AES_BLOCK);",
     "if (pbIV) copyBytes(chain, pbIV, WK_AES_BLOCK); else WkCngWipe(chain, WK_AES_BLOCK);",
     "contract", "the blocks are one CBC stream under a zero IV FAILED"),
    ("the last block is not kept in the key", CNG,
     "else copyBytes(key->Chain, chain, WK_AES_BLOCK);", "else (void)0;",
     "contract", "SP 800-38A F.2.1 across the two calls FAILED"),
    ("the last block is not given to the IV buffer", CNG,
     "        if (pbIV) copyBytes(pbIV, chain, WK_AES_BLOCK);\n    }\n    *pcbResult = need;",
     "    }\n    *pcbResult = need;",
     "contract", "the IV buffer holds the last block FAILED"),
    ("padded encryption keeps its last block as the key's value", CNG,
     "if (padding) WkCngWipe(key->Chain, WK_AES_BLOCK);\n        else copyBytes",
     "copyBytes",
     "contract", "padded encryption leaves the key's value zero FAILED"),
    ("a bad padding leaves the state as it was", CNG,
     "        if (key->Mode == MODE_CBC) {\n            WkCngWipe(key->Chain, WK_AES_BLOCK);\n            if (pbIV) copyBytes(pbIV, cipher, WK_AES_BLOCK);\n        }\n        pad = last[WK_AES_BLOCK - 1];",
     "        pad = last[WK_AES_BLOCK - 1];",
     "contract", "bad padding leaves the last block in the IV buffer FAILED"),
    ("a padding length out of range is taken", CNG,
     "if (pad == 0 || pad > WK_AES_BLOCK) bad = 1;", "if (pad == 0) bad = 1;",
     "contract", "bad padding FAILED"),
    ("a padding length of zero is taken", CNG,
     "if (pad == 0 || pad > WK_AES_BLOCK) bad = 1;", "if (pad > WK_AES_BLOCK) bad = 1;",
     "contract", "padding of 00 FAILED"),
    ("the padding's other bytes are not read", CNG,
     "bad |= (i >= WK_AES_BLOCK - pad) & (last[i] != pad);", "(void)0;",
     "contract", "padding of 05 04 04 04 FAILED"),
    ("the flag for HMAC refused with AES", CNG,
     "    else return STATUS_NOT_FOUND;\n    alg = ",
     "    else return STATUS_NOT_FOUND;\n    if (algorithm == ALG_AES && (dwFlags & WKCNG_HMAC_FLAG)) return STATUS_INVALID_PARAMETER;\n    alg = ",
     "contract", "open AES with the HMAC flag FAILED"),
    ("the flag for HMAC makes AES a hash", CNG,
     "if (alg->Algorithm != ALG_SHA1) return STATUS_NOT_SUPPORTED;",
     "if (alg->Algorithm != ALG_SHA1 && !(alg->Flags & WKCNG_HMAC_FLAG)) return STATUS_NOT_SUPPORTED;",
     "contract", "a hash of it FAILED"),
    ("a secret taken by a plain hash", CNG,
     "if (hmac ? (!pbSecret && cbSecret) : (pbSecret || cbSecret))", "if (!pbSecret && cbSecret)",
     "contract", "a secret on a plain hash FAILED"),
    ("HMAC without its outer hash", CNG,
     "    if (hash->Hmac) {", "    if (0) {",
     "contract", "RFC 2202 case 2 FAILED"),
    ("secret bytes past 32 refused", CNG,
     "if (cbSecret > 32) cbSecret = 32;", "if (cbSecret > 32) return STATUS_INVALID_PARAMETER;",
     "contract", "a key for the next checks FAILED"),
    ("an IV taken by ECB", CNG,
     "if (pbIV && (key->Mode == MODE_ECB || cbIV < WK_AES_BLOCK)) {", "if (pbIV && cbIV < WK_AES_BLOCK) {",
     "contract", "an IV with ECB FAILED"),
    ("a finished hash takes more data", CNG,
     "    hash->Magic = MAGIC_HASH_DONE;", "    (void)0;",
     "contract", "data after the finish FAILED"),
    ("a short object taken", CNG,
     "} else if (bytes < need) {", "} else if (bytes < size) {",
     "host", "FAIL qa/wkcng_test.c"),
    ("an object CNG allocated not freed", CNG,
     "if (allocation) cngFree(allocation);", "(void)allocation;",
     "contract", "blocks still held"),
    ("a stale handle taken", CNG,
     "    WkCngWipe(object, size);\n    if (allocation)", "    (void)size;\n    if (allocation)",
     "host", "FAIL qa/wkcng_test.c"),
    ("an AES round key schedule without its constant", ALG,
     "sbox(t[1]) ^ rcon", "sbox(t[1])",
     "contract", "SP 800-38A F.1.1 FAILED"),
    ("the last encryption round mixes columns", ALG,
     "if (round != aes->Rounds) mixColumns(s);", "mixColumns(s);",
     "contract", "SP 800-38A F.1.1 FAILED"),
    ("the AES-256 schedule's extra substitution left out", ALG,
     "nk > 6 && i % nk == 4", "0",
     "contract", "FIPS-197 C.3 FAILED"),
    ("the length padded as MSVC 6.0 made it", ALG,
     "if (low < sha->LengthLow) sha->LengthHigh = (sha->LengthHigh + 1) & 0xffffffffUL;",
     "sha->LengthHigh = (sha->LengthHigh + bytes) & 0xffffffffUL;",
     "contract", "SHA-1 of abc FAILED"),
    ("the carry of the SHA-1 length left out", ALG,
     "if (low < sha->LengthLow) sha->LengthHigh = (sha->LengthHigh + 1) & 0xffffffffUL;", "",
     "contract", "FAIL SHA-1 length after ffffffc0 bytes"),
    ("the SHA-1 length in bits cut to 32 bits", ALG,
     "((sha->LengthHigh << 3) | (sha->LengthLow >> 29))", "(sha->LengthHigh << 3)",
     "contract", "FAIL SHA-1 length after 1fffffc0 bytes"),
    ("the chaining value kept after a bad padding", CNG,
     "            WkCngWipe(key->Chain, WK_AES_BLOCK);\n            if (pbIV) copyBytes(pbIV, cipher",
     "            if (pbIV) copyBytes(pbIV, cipher",
     "contract", "FAIL reported: value bad padding, IV given"),
    ("a size written with a bad padding", CNG,
     "            return STATUS_DATA_ERROR;", "            *pcbResult = cbInput; return STATUS_DATA_ERROR;",
     "contract", "FAIL reported: value size after bad padding"),
    ("the SHA-1 schedule not rotated", ALG,
     "w[i - 16], 1);", "w[i - 16], 0);",
     "contract", "SHA-1 of abc FAILED"),
)


def run(directory, files, test):
    """The altered or plain sources with one test: (built, exit code, output)."""
    program = directory / "test"
    built = subprocess.run([*CC, *FLAGS, *TESTS[test], *map(str, files), "-o", str(program)], cwd=SRC,
                           capture_output=True, text=True)
    if built.returncode:
        return False, built.returncode, built.stderr
    try:
        ran = subprocess.run([str(program)], cwd=SRC, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return False, None, "no end in 120 seconds"
    return True, ran.returncode, ran.stdout


def main():
    failures = caught = 0
    texts = {name: (SRC / name).read_text(encoding="ascii") for name in (CNG, ALG)}
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        for test in TESTS:
            built, code, said = run(directory, [SRC / CNG, SRC / ALG], test)
            if not built or code:
                print("wkcng_alter: the sources as they are fail the %s test: %s" % (test, said.strip()[-300:]))
                return 1
        for name, file, old, new, test, expected in ALTERED:
            if texts[file].count(old) != 1:
                print("wkcng_alter: %s: the text to alter is not there once" % name)
                failures += 1
                continue
            altered = directory / Path(file).name
            altered.write_text(texts[file].replace(old, new), encoding="ascii")
            built, code, said = run(directory, [altered if f == file else SRC / f for f in (CNG, ALG)], test)
            if not built:
                print("wkcng_alter: %s: did not build or end: %s" % (name, said.strip()[-300:]))
            elif not code:
                print("wkcng_alter: %s: passed the %s test" % (name, test))
            elif expected not in said:
                print("wkcng_alter: %s: failed elsewhere: %s" % (name, said.strip()[-300:]))
            else:
                caught += 1
                continue
            failures += 1
    print("wkcng_alter: %d of %d altered copies stopped by the named check" % (caught, len(ALTERED)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
