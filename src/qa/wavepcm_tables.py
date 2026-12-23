"""The tables of the rate converter's Better and Best filters, mmdrv/wavepcmt.h.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Design record 0181, section 4.5: a sinc low-pass filter in a Kaiser window,
of the project's own design. A filter of 2 * W taps is stored once for both
sides, as it is symmetric: entry i is the coefficient at a distance of
i / ROWS source frames, for i from 0 to W * ROWS, in Q14. Phase row r, the
output position r / ROWS past a source frame, reads the entries r + j * ROWS
and (j + 1) * ROWS - r, for j below W. Each row is scaled to sum to 1, and
after rounding the entry nearest to the position takes what is left, so the
sum of each row is exactly 16384 and a constant input passes unchanged.

    python3 -I -B qa/wavepcm_tables.py write      writes mmdrv/wavepcmt.h
    python3 -I -B qa/wavepcm_tables.py selftest   requires it byte-identical
"""

import math
from pathlib import Path
import sys

HEADER = Path(__file__).resolve().parents[1] / "mmdrv/wavepcmt.h"

# (name, taps on each side, rows, stop band in dB, cutoff over the source rate)
FILTERS = (("Better", 4, 128, 56.0, 0.44), ("Best", 8, 256, 80.0, 0.45))

NOTICE = """/* The Better and Best filters of the rate converter: written by
 * qa/wavepcm_tables.py, which describes them; do not edit (design record
 * 0181, section 4.5).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

"""


def bessel(x):
    """The modified Bessel function of the first kind, order 0."""
    term = total = 1.0
    k = 1
    while term > total * 1e-17:
        term *= (x / (2 * k)) ** 2
        total += term
        k += 1
    return total


def row(r, side, rows):
    return [r + j * rows for j in range(side)] + [(j + 1) * rows - r for j in range(side)]


def table(side, rows, stop, cutoff):
    beta = 0.1102 * (stop - 8.7)
    exact = []
    for i in range(side * rows):
        d = i / rows
        x = 2 * math.pi * cutoff * d
        sinc = math.sin(x) / x if i else 1.0
        exact.append(sinc * bessel(beta * math.sqrt(1 - (d / side) ** 2)))
    exact.append(0.0)
    out = [0] * len(exact)
    # Rows r and rows - r read the same entries, so half of them reach all.
    for r in range(rows // 2 + 1):
        entries = row(r, side, rows)
        scale = 16384 / math.fsum(exact[i] for i in entries)
        for i in entries:
            out[i] = math.floor(exact[i] * scale + 0.5)
        left = 16384 - sum(out[i] for i in entries)
        out[r] += left // 2 if 2 * r == rows else left
    for r in range(rows + 1):
        entries = [out[i] for i in row(r, side, rows)]
        if sum(entries) != 16384 or sum(abs(v) for v in entries) >= 32768:
            raise AssertionError("row %d sums to %d, magnitudes %d" % (r, sum(entries), sum(abs(v) for v in entries)))
    return out


def text():
    parts = [NOTICE]
    for name, side, rows, stop, cutoff in FILTERS:
        values = table(side, rows, stop, cutoff)
        parts.append("#define %s_SIDE %d\n#define %s_SHIFT %d\nstatic const short %s[%d] = {\n"
                     % (name.upper(), side, name.upper(), 16 - int(math.log2(rows)), name.lower(), len(values)))
        for i in range(0, len(values), 12):
            parts.append("    " + " ".join("%d," % v for v in values[i:i + 12]) + "\n")
        parts.append("};\n")
        if name != FILTERS[-1][0]:
            parts.append("\n")
    return "".join(parts)


def selftest():
    held = HEADER.read_bytes().replace(b"\r\n", b"\n").decode("ascii")
    if held != text():
        raise AssertionError("mmdrv/wavepcmt.h is not what this script writes")
    print("wavepcm_tables: %d tables as generated" % len(FILTERS))


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    elif sys.argv[1:] == ["write"]:
        HEADER.write_bytes(text().replace("\n", "\r\n").encode("ascii"))
    else:
        raise SystemExit(__doc__)
