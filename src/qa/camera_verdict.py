"""Apply the 5.9-R and 5.10-R count, continuity and payload checks to one camera run.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import sys


FRAME = re.compile(
    r"CAMERA FRAME number=(\d+) bits=(\d+) guest_ms=(\d+) bytes=(\d+) sha256=([0-9a-f]{64})"
)
VERDICT = re.compile(
    r"CAMERA VERDICT (PASS|FAIL) frames=(\d+) expected_milliframes=(\d+) increasing=([01])"
    r" gaps=(\d+) rate_millifps=(\d+) guest_ms=(\d+) fps=(\d+) seconds=(\d+) width=(\d+) height=(\d+)"
)


@dataclass
class Guest:
    frames: list
    ms: int
    fps: int
    size: int
    mask: int
    gaps: int


def read_guest(lines):
    frames, summary = [], None
    for raw in lines:
        line = raw.strip()
        if line.startswith("CAMERA FRAME"):
            row = FRAME.fullmatch(line)
            if not row or summary:
                raise ValueError("invalid or misplaced CAMERA FRAME")
            number, bits, ms, size = map(int, row.groups()[:4])
            frames.append((number, bits, ms, size, row[5]))
        elif line.startswith("CAMERA VERDICT"):
            summary = VERDICT.fullmatch(line) if summary is None else None
            if summary is None:
                raise ValueError("invalid or repeated CAMERA VERDICT")
        elif line.startswith("CAMERA ERROR"):
            raise ValueError(line)
    if not summary or not frames:
        raise ValueError("missing guest frames or verdict")
    count, expected, increasing, gaps, rate, ms, fps, seconds, width, height = map(int, summary.groups()[1:])
    if not (1 <= seconds <= 3600 and seconds * 1000 <= ms and 1 <= fps <= 120
            and 48 <= width <= 4096 and width % 16 == 0 and 8 <= height <= 4096):
        raise ValueError("invalid capture duration, rate or dimensions")
    bits = min(32, width // 16)
    mask = (1 << bits) - 1
    size = width * height * 2
    previous, last_ms, relative, decoded = None, 0, 0, []
    for number, cells, at, length, digest in frames:
        if cells != bits or number > mask or length != size or not last_ms <= at <= seconds * 1000:
            raise ValueError("invalid guest frame metadata")
        if previous is not None:
            step = (number - previous) & mask
            if not 0 < step <= mask // 2:
                raise ValueError("guest frame numbers do not strictly increase")
            relative += step
        decoded.append((relative, number, digest))
        previous, last_ms = number, at
    computed_gaps = relative + 1 - len(decoded)
    computed_rate = (1000000 * len(decoded) + ms // 2) // ms
    if (count, expected, increasing, gaps, rate) != (len(decoded), ms * fps, 1, computed_gaps, computed_rate):
        raise ValueError("guest verdict disagrees with frame lines")
    if summary[1] != "PASS":
        raise ValueError("guest reported FAIL")
    if count * 100000 < 95 * expected:
        raise ValueError("guest captured fewer than 95% of expected frames")
    if gaps * 100 > count + gaps:
        raise ValueError("guest gaps exceed 1%")
    return Guest(decoded, ms, fps, size, mask, gaps)


@dataclass
class Stream:
    interval: int
    frames: dict
    skipped: int


def read_model(lines):
    streams, frames, interval = [], None, None
    totals = (0, 0)
    for raw in lines:
        row = json.loads(raw)
        event = row["event"]
        if event == "connected":
            if frames is not None:
                raise ValueError("new uvcsim connection before stream_stop")
        elif event == "stream_start":
            if frames is not None:
                raise ValueError("overlapping uvcsim streams")
            frames, interval = {}, row["interval"]
            start_frames, start_skipped = totals
        elif event == "frame":
            seq = row["seq"]
            if frames is None or (frames and seq != next(reversed(frames)) + 1):
                raise ValueError("uvcsim frames outside a stream or out of sequence")
            frames[seq] = (row["bytes"], row["sha256"])
        elif event == "stream_stop":
            current = (row["frames"], row["skipped_frames"])
            if frames is None or current[0] - start_frames != len(frames) or current[1] < start_skipped:
                raise ValueError("uvcsim stream_stop counters disagree with trace")
            streams.append(Stream(interval, frames, current[1] - start_skipped))
            frames, totals = None, current
    if frames is not None:
        raise ValueError("missing uvcsim stream_stop")
    return streams


def compare(guest, model):
    if abs(model.interval - 10000000 // guest.fps) > 1:
        raise ValueError("uvcsim interval differs from the requested guest rate")
    if model.skipped * 100 > len(model.frames) + model.skipped:
        raise ValueError("uvcsim skipped more than 1% of sensor frames")
    _, first, digest = guest.frames[0]
    last_offset = guest.frames[-1][0]
    starts = [
        seq for seq, sample in model.frames.items()
        if seq & guest.mask == first and sample == (guest.size, digest) and seq + last_offset in model.frames
    ]
    matches = [
        seq for seq in starts
        if all(model.frames.get(seq + offset) == (guest.size, sha) for offset, _, sha in guest.frames)
    ]
    if not matches:
        raise ValueError("guest sequence or SHA-256 differs from uvcsim")
    if len(matches) != 1:
        raise ValueError("ambiguous guest sequence in selected uvcsim stream")
    return matches[0]


def selftest():
    from contextlib import redirect_stdout
    from io import StringIO
    from tempfile import TemporaryDirectory
    import unittest
    from unittest.mock import patch

    class VerdictTest(unittest.TestCase):
        def setUp(self):
            self.numbers = list(range(1018, 1038))
            self.records = [
                {"event": "stream_start", "interval": 100000},
                *({"event": "frame", "seq": n, "bytes": 38400, "sha256": f"{n & 1023:064x}"}
                  for n in self.numbers),
                {"event": "stream_stop", "frames": 20, "skipped_frames": 0},
            ]

        def guest(self, numbers=None, ms=1000, fps=20):
            numbers = list(range(1018, 1038)) if numbers is None else numbers
            lines = [f"CAMERA FRAME number={n & 1023} bits=10 guest_ms={i * 10} bytes=38400 sha256={n & 1023:064x}"
                     for i, n in enumerate(numbers)]
            return lines + [
                f"CAMERA VERDICT PASS frames={len(numbers)} expected_milliframes={fps * ms} increasing=1"
                f" gaps={max(numbers) - min(numbers) + 1 - len(numbers)} rate_millifps={len(numbers) * 1000000 // ms}"
                f" guest_ms={ms} fps={fps} seconds=1 width=160 height=120"
            ]

        def model(self):
            return read_model(json.dumps(row) for row in self.records)[0]

        def test_wrap_and_hash(self):
            self.records[0]["interval"] = 500000
            self.assertEqual(compare(read_guest(self.guest()), self.model()), 1018)
            self.records[8]["sha256"] = "f" * 64
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                compare(read_guest(self.guest()), self.model())

        def test_skipped(self):
            self.records[0]["interval"] = 500000
            self.records[-1]["skipped_frames"] = 1
            with self.assertRaisesRegex(ValueError, "skipped"):
                compare(read_guest(self.guest()), self.model())

        def test_restart_counters(self):
            more = [
                self.records[0],
                {"event": "frame", "seq": 1038, "bytes": 38400, "sha256": "a" * 64},
                {"event": "stream_stop", "frames": 21, "skipped_frames": 3},
            ]
            self.records[-1]["skipped_frames"] = 2
            streams = read_model(json.dumps(row) for row in self.records + more)
            self.assertEqual([stream.skipped for stream in streams], [2, 1])

        def test_replug_selects_second_stream(self):
            self.records[-1]["skipped_frames"] = 2
            numbers = [n + len(self.numbers) for n in self.numbers]
            records = [
                {"event": "connected"},
                *self.records,
                {"event": "connected"},
                {"event": "stream_start", "interval": 500000},
                *({"event": "frame", "seq": n, "bytes": 38400, "sha256": f"{n & 1023:064x}"}
                  for n in numbers),
                {"event": "stream_stop", "frames": 40, "skipped_frames": 2},
            ]
            with TemporaryDirectory() as directory:
                guest = Path(directory) / "guest.log"
                model = Path(directory) / "model.log"
                guest.write_text("\n".join(self.guest(numbers)), encoding="ascii")
                model.write_text("\n".join(map(json.dumps, records)), encoding="ascii")
                args = ["camera_verdict.py", str(guest), str(model), "--stream", "2"]
                with patch.object(sys, "argv", args), redirect_stdout(StringIO()) as output:
                    result = main()
                self.assertEqual(result, 0, output.getvalue())
                self.assertIn("stream=2 frames=20 first_seq=1038 gaps=0 skipped=0", output.getvalue())

        def test_guest_criteria(self):
            with self.assertRaisesRegex(ValueError, "duration"):
                read_guest(self.guest(ms=999))
            with self.assertRaisesRegex(ValueError, "95%"):
                read_guest(self.guest(self.numbers[:18]))
            with self.assertRaisesRegex(ValueError, "gaps"):
                read_guest(self.guest(self.numbers[:8] + self.numbers[9:]))
            with self.assertRaisesRegex(ValueError, "strictly increase"):
                read_guest(self.guest(self.numbers[:8] + [self.numbers[7]] + self.numbers[9:]))

        def test_trace_requires_final_counters(self):
            self.records.pop()
            with self.assertRaisesRegex(ValueError, "missing uvcsim stream_stop"):
                self.model()

    suite = unittest.defaultTestLoader.loadTestsFromTestCase(VerdictTest)
    return int(not unittest.TextTestRunner().run(suite).wasSuccessful())


def main():
    if sys.argv[1:] == ["selftest"]:
        return selftest()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("guest", type=Path)
    parser.add_argument("uvcsim", type=Path)
    parser.add_argument("--stream", type=int, help="one-based stream index in a trace with multiple starts")
    args = parser.parse_args()
    try:
        with args.guest.open(encoding="ascii") as log:
            guest = read_guest(log)
        with args.uvcsim.open(encoding="ascii") as log:
            streams = read_model(log)
        index = args.stream if args.stream is not None else (1 if len(streams) == 1 else 0)
        if not 1 <= index <= len(streams):
            raise ValueError("select a complete uvcsim stream with --stream")
        stream = streams[index - 1]
        first = compare(guest, stream)
    except (ValueError, OSError, KeyError, TypeError) as error:
        print(f"CAMERA HOST FAIL {error}")
        return 1
    print(f"CAMERA HOST PASS stream={index} frames={len(guest.frames)} first_seq={first}"
          f" gaps={guest.gaps} skipped={stream.skipped} model_frames={len(stream.frames)} guest_ms={guest.ms}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
