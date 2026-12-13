#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the socket radio without a guest or a supplicant implementation."""
import argparse
import os
from pathlib import Path
import secrets
import socket
import struct
import subprocess
import sys
import threading
import time

STA = bytes.fromhex("02574b535441")
BSSID = bytes.fromhex("02574b574c01")
WPA3 = bytes.fromhex("02574b574c04")
RSN = bytes.fromhex("30140100000fac040100000fac040100000fac020000")


def wire(kind, body, bssid=BSSID):
    return bssid + STA + b"\x88\xb5WKWL\x01" + bytes([kind]) + struct.pack("!H", len(body)) + body


def assoc(ssid, bssid=BSSID):
    return wire(2, bssid + bytes([7, 6, len(ssid)]) + ssid + bytes([len(RSN)]) + RSN, bssid)


def send_frame(sock, frame):
    sock.sendall(struct.pack("!I", len(frame)) + frame)


def exact(sock, n):
    result = b""
    while len(result) < n:
        block = sock.recv(n - len(result))
        if not block:
            raise EOFError("authenticator closed the stream")
        result += block
    return result


def recv_frame(sock):
    n = struct.unpack("!I", exact(sock, 4))[0]
    if not 14 <= n <= 65536:
        raise ValueError("bad socket frame length")
    return exact(sock, n)


class Run:
    def __init__(self, exe, expectations, env):
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        self.lines = []
        self.proc = subprocess.Popen([str(exe), "--port", str(port), "--seconds", "20"] +
                                     sum((["--expect", e] for e in expectations), []),
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        deadline = time.monotonic() + 10
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=0.3)
                self.sock.settimeout(8)
                break
            except OSError:
                if self.proc.poll() is not None or time.monotonic() > deadline:
                    self.proc.kill()
                    self.proc.wait()
                    raise RuntimeError("authenticator failed to listen: " + "".join(self.lines))
                time.sleep(0.05)

    def read(self):
        for line in self.proc.stdout:
            self.lines.append(line)

    def finish(self, reset=False):
        if reset:
            # A zero linger makes the close a reset, as QEMU's end may be.
            time.sleep(0.3)
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        self.sock.close()
        try:
            rc = self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            raise RuntimeError("authenticator did not exit on peer close")
        self.reader.join(timeout=2)
        return rc, "".join(self.lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--archive", type=Path)
    parser.add_argument("--work", type=Path, default=Path("tools/wkwlauth-selftest"))
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    exe = args.exe
    if exe is None:
        if args.archive is None:
            parser.error("--archive is required when building; alternatively use --exe")
        exe = args.work / ("wkwlauth.exe" if os.name == "nt" else "wkwlauth")
        subprocess.run([sys.executable, str(Path(__file__).with_name("build_auth.py")),
                        "--archive", str(args.archive), "--work", str(args.work),
                        "--cc", args.cc, "--out", str(exe)], check=True)
    exe = exe.resolve()
    checks = failures = 0

    def check(ok, label):
        nonlocal checks, failures
        checks += 1
        if not ok:
            failures += 1
            print("FAIL " + label)

    ssids = [secrets.token_hex(8) for _ in range(6)]
    env = os.environ.copy()
    env.update({f"WKWL_SSID_{i}": ssid for i, ssid in enumerate(ssids)})
    env.update({f"WKWL_PSK_{i}": secrets.token_hex(16) for i in range(3)})
    run = None
    try:
        run = Run(exe, ["ptk", "gtk"], env)
        send_frame(run.sock, wire(1, STA + b"\0\0\0\1", b"\xff" * 6))
        # Split the stream prefix as well as sending ordinary complete frames.
        packet = assoc(ssids[0].encode("ascii"))
        framed = struct.pack("!I", len(packet)) + packet
        run.sock.sendall(framed[:2])
        time.sleep(0.02)
        run.sock.sendall(framed[2:])
        frame = recv_frame(run.sock)
        check(frame[:6] == STA and frame[6:12] == BSSID and frame[12:14] == b"\x88\x8e", "message 1 Ethernet addresses/type")
        eapol = frame[14:]
        check(len(eapol) >= 99 and eapol[1] == 3 and eapol[4] == 2 and
              struct.unpack("!H", eapol[2:4])[0] == len(eapol) - 4 and
              struct.unpack("!H", eapol[5:7])[0] & 0x88 == 0x88, "message 1 descriptor, ACK and pairwise")
        send_frame(run.sock, assoc(ssids[3].encode("ascii"), WPA3))
        send_frame(run.sock, wire(3, BSSID + b"\x01"))
        run.sock.settimeout(1.5)
        received = []
        try:
            while True:
                received.append(recv_frame(run.sock))
        except socket.timeout:
            pass
        check(not any(f[6:12] == WPA3 for f in received), "WPA3 never answers")
        check(not received, "DISASSOC cancels handshake retries")
        rc, log = run.finish()
        run = None
        check("HELLO " in log and f"REFUSED {ssids[3]}" in log and "DISASSOC reason 1" in log, "control events logged")
        check(rc == 1 and "result=FAIL" in log and "KEYCHECK PTK match" not in log,
              "unmet ptk/gtk expectations fail")

        run = Run(exe, ["deauth"], env)
        send_frame(run.sock, assoc(ssids[0].encode("ascii")))
        deadline = time.monotonic() + 12
        deauth = False
        retries = 0
        while time.monotonic() < deadline:
            frame = recv_frame(run.sock)
            if frame[12:14] == b"\x88\xb5" and len(frame) >= 23 and frame[19] == 0x81:
                deauth = frame[:6] == STA and frame[6:12] == BSSID
                break
            if frame[12:14] != b"\x88\x8e":
                continue
            retries += 1
            m1 = frame[14:]
            if len(m1) < 99:
                raise ValueError("short message 1")
            # Preserve the authenticator's replay counter, supply a fresh SNonce
            # and RSN element, but deliberately give a random, invalid MIC.
            m2 = bytearray(m1[:99])
            m2[5:7] = struct.pack("!H", 0x010a)
            m2[17:49] = os.urandom(32)
            m2[49:81] = bytes(32)
            m2[81:97] = os.urandom(16)
            m2[97:99] = struct.pack("!H", len(RSN))
            m2 += RSN
            m2[2:4] = struct.pack("!H", len(m2) - 4)
            send_frame(run.sock, BSSID + STA + b"\x88\x8e" + m2)
        check(deauth, "wrong-MIC station deauthenticated")
        check(retries >= 2, "hostapd retried message 1")
        rc, log = run.finish()
        run = None
        check(rc == 0 and "DEAUTH sent" in log and "result=PASS" in log, "deauth expectation passes")
        check("PTK installed" not in log and "KEYCHECK PTK match" not in log, "wrong MIC never installs PTK")

        # The connection reset rather than closed: the end of the reading,
        # judged by the expectations and the stream as a close is.
        hello = wire(1, STA + b"\0\0\0\1", b"\xff" * 6)
        run = Run(exe, ["hello"], env)
        send_frame(run.sock, hello)
        rc, log = run.finish(reset=True)
        run = None
        check(rc == 0 and "END reset" in log and "result=PASS" in log, "reset after met expectations passes")
        run = Run(exe, ["hello", "open"], env)
        send_frame(run.sock, hello)
        rc, log = run.finish(reset=True)
        run = None
        check(rc == 1 and "END reset" in log and "result=FAIL" in log, "reset with an unmet expectation fails")
        run = Run(exe, ["hello"], env)
        send_frame(run.sock, hello)
        run.sock.sendall(struct.pack("!I", len(hello)) + hello[:8])
        rc, log = run.finish(reset=True)
        run = None
        check(rc == 1 and "END reset" in log and "result=FAIL" in log, "reset inside a frame fails")
    except (OSError, EOFError, ValueError, RuntimeError) as error:
        check(False, str(error))
    finally:
        if run is not None:
            try:
                run.finish()
            except RuntimeError:
                pass
    print("wkwlauth selftest: %d checks, %d failures" % (checks, failures))
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
