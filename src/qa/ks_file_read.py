"""Verify the KS file I/O and rebind guest readings.

  ks_file_read.py k4 FILE...   WKKSIO lines (qa/ks_file_probe.c): KSIO.TXT,
                               HOSTCTL's text, the host log or the debug port
  ks_file_read.py k3 [--starts N] (--qualification | --release) --images MANIFEST FILE...
                               WKKSK3 lines (qa/avstream_k3.c) and the WDM 1.20
                               stub's binding line, from the debug port;
                               --starts N: the log must hold N guest starts
                               (2 for a leg that restarts the guest);
                               exactly one of --qualification (qualification
                               images, every start must trace its boot phase,
                               below) and --release (release images, which
                               trace no boot phase, route or DOS call: any
                               such trace fails, as qualification images were
                               run) is required; --images MANIFEST: the
                               build's image list, checked against the
                               staged-image record beside each log
  ks_file_read.py selftest

Each expected check must appear with PASS (a FAIL or a missing line fails the
reading) and the probe's own RESULT line must be RESULT PASS (0 failure(s)).
The verdict is the last line: RESULT PASS (0 failure(s)) or RESULT FAIL (n
failure(s)); the exit code is 0 only on a pass.

For k3 each guest start is judged on its own. Where a start traced its boot
phase (qualification images: "WKW120: VMM init state=0x..."), a start below
SYSSTATE_KERNEL32INITED (0x50000000) must have read the image by the DOS
route ("WKW120: image route DOS"), as record 0050, section 4.1 requires.
With --qualification every start must hold exactly one init-state line, and
an early start must show the whole DOS read as completed: the DOS route and
no IFSMgr or ZwCreateFile route or served-by line, the DOS calls in order (open 3D20h, size
4202h, rewind 4200h, one or more reads 3F00h, close 3E00h), each with carry
0 and AX error 0, then "WKW120: target image read". The stub prints "image
route DOS" before it tries the read, so the route line alone proves nothing.

Qualification images print every trace line after the tag "[QTRACE] " (the
trace routines exist only in those images): --qualification requires it on
the init-state line, and --release fails a start holding any tagged line.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import json
import os
import re
import sys
from pathlib import Path


K4 = (
    ("caller's event is an event object", 1),
    ("open synchronous target", 2),
    ("open asynchronous target", 1),
    ("synchronous open has FO_SYNCHRONOUS_IO, asynchronous has not", 1),
    ("C1 read returns SUCCESS", 1),
    ("C1 status block SUCCESS, 16 bytes", 1),
    ("C1 data copied back", 1),
    ("C1 one IRP_MJ_READ, kernel mode", 1),
    ("C1 stack and original file object", 1),
    ("C1 key, length, current byte offset", 1),
    ("C1 no user event, port context kept", 1),
    ("C1 file FinalStatus SUCCESS and Event set", 1),
    ("C3 pended read returns FinalStatus (BUFFER_OVERFLOW)", 1),
    ("C3 status block and data after the wait", 1),
    ("C3 caller's event set, user event on the IRP", 1),
    ("C4 asynchronous read returns PENDING", 1),
    ("C4 caller's event cleared at the call", 1),
    ("C4 caller's event set at completion", 1),
    ("C4 status block SUCCESS, 16 bytes", 1),
    ("C4 file Event cleared, FinalStatus untouched", 1),
    ("C5 asynchronous read without event returns PENDING", 1),
    ("C5 file Event set at completion", 1),
    ("C5 file FinalStatus SUCCESS", 1),
    ("C2 write returns SUCCESS", 1),
    ("C2 one IRP_MJ_WRITE with the data and key", 1),
    ("C2 caller's event set, file Event and FinalStatus set", 1),
    ("C11 user-mode read of a kernel buffer: ACCESS_VIOLATION", 1),
    ("C11 event cleared, no IRP", 1),
    ("C11 user-mode write of a kernel buffer: ACCESS_VIOLATION", 1),
    ("C12 device control returns SUCCESS, 8 bytes", 1),
    ("C12 FastIoDeviceControl asked first, then one IRP", 1),
    ("C12 kernel mode, file and original file object", 1),
    ("C12 IRP_SYNCHRONOUS_API set", 1),
    ("C12 file FinalStatus SUCCESS", 1),
    ("C13 pended device control waited for", 1),
    ("C14 user-mode device control: RequestorMode UserMode", 1),
    ("C15 Fast I/O device control answers without an IRP", 1),
    ("C16 refused device control returns the driver's status", 1),
    ("C6 cached open has PrivateCacheMap", 1),
    ("C6 Fast I/O read answers SUCCESS without an IRP", 1),
    ("C6 Fast I/O arguments (file offset, wait, key, buffer, length)", 1),
    ("C7 Fast I/O END_OF_FILE kept", 1),
    ("C8 declined Fast I/O read goes by IRP", 1),
    ("C9 Fast I/O UNSUCCESSFUL read retried by IRP", 1),
    ("C10 Fast I/O write SUCCESS without an IRP", 1),
    ("C10 Fast I/O write BUFFER_OVERFLOW retried by IRP", 1),
)

REBIND = (
    "KsCreatePin", "KsValidateConnectRequest", "KsPinDataIntersection", "KsPinPropertyHandler",
    "KsTopologyPropertyHandler", "KsFilterFactorySetDeviceClassesState", "KsFilterFactoryUpdateCacheData",
    "KsFreeObjectCreateItemsByContext", "KsFilterAddTopologyConnections", "KsFilterCreatePinFactory",
    "KsFilterGetChildPinCount", "KsPinGetConnectedPinDeviceObject", "KsPinGetConnectedPinFileObject",
    "KsPinGetConnectedPinInterface", "KsRemoveItemFromObjectBag", "KsGetNodeIdFromIrp", "KsAddEvent",
    "KsGenerateEvents", "KsFilterAcquireProcessingMutex", "KsFilterAttemptProcessing",
    "KsFilterReleaseProcessingMutex", "KsPinAttemptProcessing", "KsPinGetAndGate",
    "KsPinRegisterIrpCompletionCallback", "KsProcessPinUpdate", "KsStreamPointerAdvanceOffsets",
    "KsStreamPointerGetIrp", "KsStreamPointerSetStatusCode", "KsCompletePendingRequest",
    "KsPinGetTrailingEdgeStreamPointer", "KsStreamPointerLock",
)
K3 = (("own image headers", 1),) + tuple(("import bound " + n, 1) for n in REBIND) + (
    ("IRP for KsGetNodeIdFromIrp", 1),
    ("KsGetNodeIdFromIrp node 7", 1),
    ("KsGetNodeIdFromIrp filter node", 1),
)
# The stub's own lines (src/w120/wkw120stub.c): the expected group and entry.
K3_STUB = ("WKW120: private AVStream group bound", "WKW120: AVStream target DriverEntry")

TAGS = {"k4": "WKKSIO", "k3": "WKKSK3"}
LINE = re.compile(r"(WKKSIO|WKKSK3): (.+?) (PASS|FAIL)(?: got 0x[0-9a-f]{8})?\s*$")
IMPORTS = re.compile(r"WKKSK3: imports ks\.sys read (\d+) (PASS|FAIL)")


START = "WKKSK3: own image headers"
STUB_ENTRY = "WKW120: AVStream target DriverEntry"


def passes(kind, text):
    """Split a k3 log into one text per guest start (a log with one probe pass is one text)."""
    lines = text.splitlines()
    starts = [i for i, l in enumerate(lines) if kind == "k3" and START in l]
    if len(starts) < 2:
        return [text]
    cuts = [0]
    for prev, cur in zip(starts, starts[1:]):
        done = [i for i in range(prev, cur) if STUB_ENTRY in lines[i] or "WKKSK3: RESULT" in lines[i]]
        cuts.append(done[-1] + 1 if done else cur)
    cuts.append(len(lines))
    return [chr(10).join(lines[a:b]) for a, b in zip(cuts, cuts[1:])]


INIT_STATE = re.compile(r"WKW120: VMM init state=0x([0-9a-fA-F]{8})")
KERNEL32INITED = 0x50000000
ROUTE_DOS = "WKW120: image route DOS"


ROUTES_LATE = ("WKW120: image route IFSMgr", "WKW120: image route ZwCreateFile",
               "WKW120: image served by IFSMgr", "WKW120: image served by ZwCreateFile")
# Qualification-only output carries a fixed tag: the trace routines, which exist only in
# qualification builds (src/kernel/ks_avstream_trace.h, WK_AVS_QTAG), print it before every line,
# and the qualification build proves that no other output call is compiled only into its images
# (src/installer/qualscan.py, run by build_msvc.py --avstream-qualification). A release start
# holding a tagged line fails; a qualification start's phase line must carry it. The selftest
# checks that the header still defines this text.
QTAG = "[QTRACE] "
DOS_CALL = re.compile(r"WKW120: DOS (function|carry|AX error)=0x([0-9a-fA-F]{8})")
DOS_ORDER = re.compile(r"^3d20 4202 4200 (?:3f00 )+3e00$")
IMAGE_READ = "WKW120: target image read"


def dos_read_lines(text):
    """The early start's DOS read, from the stub's and the VxD's traces: completed, in order, no error."""
    lines = text.splitlines()
    at = [i for i, l in enumerate(lines) if ROUTE_DOS in l]
    out = ["%s DOS route traced once" % ("PASS" if len(at) == 1 else "FAIL")]
    late = [r for r in ROUTES_LATE if r in text]
    out.append("%s no IFSMgr or ZwCreateFile route or served-by line" % ("FAIL" if late else "PASS"))
    if not at:
        return out + ["FAIL DOS read completed (no DOS route)"]
    calls, carry_ok = [], True
    read = None
    for i in range(at[0] + 1, len(lines)):
        if IMAGE_READ in lines[i]:
            read = i
            break
        m = DOS_CALL.search(lines[i])
        if not m:
            continue
        what, value = m.group(1), int(m.group(2), 16)
        if what == "function":
            calls.append([value & 0xffff, None, None])
        elif calls and what == "carry" and calls[-1][1] is None:
            calls[-1][1] = value
        elif calls and what == "AX error" and calls[-1][2] is None:
            calls[-1][2] = value
        else:
            carry_ok = False  # a carry or error line without its function line
    order = " ".join("%04x" % c[0] for c in calls)
    out.append("%s DOS calls in order: %s" % ("PASS" if DOS_ORDER.match(order) else "FAIL", order or "none"))
    bad = [c for c in calls if c[1] != 0 or c[2] != 0]
    out.append("%s every DOS call carry 0, AX error 0" % ("PASS" if calls and not bad and carry_ok else "FAIL"))
    out.append("%s target image read after the DOS read" % ("PASS" if read is not None else "FAIL"))
    return out


def route_lines(text):
    """The early image read's rule for one start of a qualification image: the start must trace its
    phase once; below KERNEL32INITED the whole DOS read must have completed, by no other route."""
    states = INIT_STATE.findall(text)
    if len(states) != 1:
        return ["FAIL one init-state line in the start (%d)" % len(states)]
    value = int(states[0], 16)
    tagged = any(INIT_STATE.search(l) and -1 < l.find(QTAG) < INIT_STATE.search(l).start() for l in text.splitlines())
    out = ["%s init-state line carries the qualification tag" % ("PASS" if tagged else "FAIL")]
    if value >= KERNEL32INITED:
        return out + ["PASS init state 0x%08x: no early image read" % value]
    out.append("%s init state 0x%08x: image read by the DOS route" % ("PASS" if ROUTE_DOS in text else "FAIL", value))
    return out + dos_read_lines(text)


KIND_IMAGES = ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS")  # the images whose build differs between the kinds


def check_images(manifest, mode, logs):
    """None when every log's run staged each image the manifest lists for this mode, with its hash,
    else the reason. The manifest holds "KIND release" or "KIND qualification" and
    SHA256SUMS-style lines ("HASH *NAME"), and must list the images that tell a release run
    from a qualification run (KIND_IMAGES; the probe is the same in both); the
    run's staged files are the "files" of the inputs.json beside each log, and every staged
    file of a listed name must carry the hash."""
    try:
        lines = Path(manifest).read_text(encoding="ascii").splitlines()
    except (OSError, ValueError):
        return "images manifest not readable: %s" % manifest
    kind, want = None, {}
    for line in lines:
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("KIND "):
            kind = line[5:].strip()
            continue
        m = re.fullmatch(r"([0-9a-fA-F]{64}) [ *]?([^ /*]+)", line)
        if not m:
            return "images manifest line not understood: %s" % line
        want[m.group(2).upper()] = m.group(1).lower()
    if kind != mode:
        return "images manifest is for %s images, not %s" % (kind, mode)
    if not want:
        return "images manifest lists no images"
    missing = [n for n in KIND_IMAGES if n not in want]
    if missing:
        return "images manifest does not list %s" % ", ".join(missing)
    for log in logs:
        inputs = Path(log).parent / "inputs.json"
        try:
            record = json.loads(inputs.read_text(encoding="ascii"))
        except (OSError, ValueError):
            return "no staged-image record beside %s" % log
        files = record.get("files") if isinstance(record, dict) else None
        if not isinstance(files, dict):
            return "staged-image record beside %s has no files object" % log
        for f, h in files.items():
            if not isinstance(h, str) or not re.fullmatch(r"[0-9a-fA-F]{64}", h):
                return "staged-image record beside %s: %s has no SHA-256 digest" % (log, f)
        for name, digest in want.items():
            staged = [h.lower() for f, h in files.items() if f.replace(chr(92), "/").rsplit("/", 1)[-1].upper() == name]
            if not staged or any(h != digest for h in staged):
                return "%s: staged %s does not match the %s manifest" % (log, name, mode)
    return None


def verdict(kind, text, starts=None, mode=None):
    """Judge every start's pass on its own; each start must pass, and with
    starts given the log must hold that many starts. k3 needs a mode:
    "qualification": every start traces its phase and an early read must
    complete; "release": no start may hold a line with the qualification tag
    (QTAG; release images have no trace routine to print it)."""
    if (kind == "k3") != (mode in ("qualification", "release")):
        raise ValueError("k3 needs mode qualification or release; k4 takes none")
    parts = passes(kind, text)
    out = []
    failures = 0
    for n, part in enumerate(parts, 1):
        f, lines = verdict_pass(kind, part)
        if mode == "release":
            traced = [l for l in part.splitlines() if QTAG in l]
            extra = ["%s no qualification-tagged line (release images)%s" % (
                "FAIL" if traced else "PASS", ": " + traced[0].strip() if traced else "")]
        elif mode == "qualification":
            extra = route_lines(part)
        else:
            extra = []
        f += sum(l.startswith("FAIL") for l in extra)
        failures += f
        lines = lines[:-1] + extra
        out.extend(lines if len(parts) == 1 else ["start %d: %s" % (n, l) for l in lines])
    if starts is not None:
        ok = len(parts) == starts
        failures += not ok
        out.append("%s guest starts: %d of %d expected" % ("PASS" if ok else "FAIL", len(parts), starts))
    out.append("RESULT %s (%d failure(s))" % ("PASS" if not failures else "FAIL", failures))
    return failures, out


def verdict_pass(kind, text):
    tag = TAGS[kind]
    expected = K4 if kind == "k4" else K3
    seen = {}
    failed = []
    for raw in text.splitlines():
        m = LINE.search(raw)
        if not m or m.group(1) != tag or m.group(2).startswith("RESULT"):
            continue
        name, state = m.group(2), m.group(3)
        if state == "FAIL":
            failed.append(name)
        seen[name] = seen.get(name, 0) + (state == "PASS")
    lines = []
    for name, count in expected:
        ok = seen.get(name, 0) == count and name not in failed
        lines.append("%s %s" % ("PASS" if ok else "FAIL", name))
    owns = re.findall(r"%s: RESULT (PASS|FAIL) \((\d+) failure\(s\)\)" % tag, text)
    own = owns[-1] if owns else None  # the last RESULT line counts
    lines.append("%s probe's own RESULT line" % ("PASS" if own and own[0] == "PASS" and own[1] == "0" else "FAIL"))
    for name in failed:
        if name not in dict(expected):
            lines.append("FAIL unexpected failing check: %s" % name)
    if kind == "k3":
        imports = IMPORTS.search(text)
        lines.append("%s the image's ks.sys import slots read" % ("PASS" if imports and imports.group(2) == "PASS" and int(imports.group(1)) >= len(REBIND) + 1 else "FAIL"))
        for mark in K3_STUB:
            lines.append("%s stub line: %s" % ("PASS" if mark in text else "FAIL", mark))
    failures = sum(line.startswith("FAIL") for line in lines)
    lines.append("RESULT %s (%d failure(s))" % ("PASS" if not failures else "FAIL", failures))
    return failures, lines


def source_names(path, call):
    text = Path(path).read_text(encoding="ascii")
    return re.findall(r'%s\("((?:[^"\\]|\\.)*)"' % call, text)


def selftest():
    here = Path(__file__).resolve().parent
    names = set(source_names(here / "ks_file_probe.c", "check"))
    names |= {"open synchronous target", "open asynchronous target"}
    assert names == {n for n, _ in K4}, names ^ {n for n, _ in K4}
    k3_reports = set(source_names(here / "avstream_k3.c", "report"))
    assert {"own image headers", "IRP for KsGetNodeIdFromIrp", "KsGetNodeIdFromIrp node 7",
            "KsGetNodeIdFromIrp filter node", "import bound "} <= k3_reports, k3_reports
    header = (here / "avstream_rebind_names.h").read_text(encoding="ascii")
    assert tuple(re.findall(r'^\s+"(Ks\w+)",', header, re.M)) == REBIND
    good = "\n".join("WKKSIO: %s PASS" % n for n, c in K4 for _ in range(c)) + "\nWKKSIO: RESULT PASS (0 failure(s))\n"
    assert verdict("k4", good)[0] == 0
    assert verdict("k4", good.replace("C7 Fast I/O END_OF_FILE kept PASS",
                                      "C7 Fast I/O END_OF_FILE kept FAIL got 0xc0000011"))[0] == 1
    assert verdict("k4", good.replace("WKKSIO: C13 pended device control waited for PASS\n", ""))[0] == 1
    assert verdict("k4", good.replace("RESULT PASS (0", "RESULT FAIL (1"))[0] == 1
    assert verdict("k4", good + "WKKSIO: RESULT FAIL (1 failure(s))\n")[0] == 1
    k3 = "\n".join("WKKSK3: %s PASS" % n for n, _ in K3) + \
        "\nWKKSK3: imports ks.sys read 36 PASS\nWKW120: private AVStream group bound\n" \
        "WKW120: AVStream target DriverEntry completed\nWKKSK3: RESULT PASS (0 failure(s))\n"
    def v3(text, starts=None):
        return verdict("k3", text, starts=starts, mode="release")
    assert v3(k3)[0] == 0
    assert v3(k3.replace("private AVStream group bound", "native KS group bound"))[0] == 1
    assert v3(k3.replace("read 36 PASS", "read 0 PASS"))[0] == 1
    assert v3(k3.replace("import bound KsCreatePin PASS", "import bound KsCreatePin FAIL"))[0] == 1
    # one pass per guest start: a restarted guest repeats every line, and each start is judged on its own
    run = k3
    both = run + run
    assert v3(both)[0] == 0, v3(both)[1]
    assert v3(run)[0] == verdict_pass("k3", run)[0]
    broken = run.replace("import bound KsCreatePin PASS", "import bound KsCreatePin FAIL")
    assert v3(run + broken)[0] == 1
    assert v3(broken + run)[0] == 1
    nostub = run + run.replace("WKW120: private AVStream group bound\n", "")
    assert v3(nostub)[0] == 1
    assert verdict_pass("k3", both)[0] != 0  # the old whole-log judge fails a two-start log
    # --starts: a restart that never reached the probe leaves one start
    assert v3(run, starts=2)[0] == 1
    assert v3(run, starts=1)[0] == 0
    assert v3(both, starts=2)[0] == 0
    assert v3(both, starts=1)[0] == 1
    # the boot phase: a start below KERNEL32INITED must read by the DOS route, completely
    def dos(function, carry=0, error=0):
        return "WKW120: DOS function=0x%08x\nWKW120: DOS carry=0x%08x\nWKW120: DOS AX error=0x%08x\n" % (
            function, carry, error)
    # the stub's release lines; every other WKW120 line of these fixtures is a trace line, which the
    # driver prints after the tag, so tagged() puts it there as the driver does
    released = ("WKW120: private AVStream group bound", "WKW120: AVStream target DriverEntry completed")
    def tagged(text):
        return "".join((QTAG + l if l.startswith("WKW120: ") and l not in released else l) + chr(10)
                       for l in text.splitlines())
    late_q = ("WKW120: VMM init state=0x50000000\nWKW120: image route IFSMgr\nWKW120: image served by IFSMgr\n"
              "WKW120: target image read\n" + run)
    dos_ok = dos(0x3d20) + dos(0x4202) + dos(0x4200) + dos(0x3f00) + dos(0x3f00) + dos(0x3e00)
    early_q = ("WKW120: VMM init state=0x10000000\nWKW120: image route DOS\n" + dos_ok +
               "WKW120: target image read\n" + run)
    q = "qualification"
    def vq(text, starts=2):     # the fixtures as the driver prints them: trace lines tagged
        return verdict("k3", tagged(text), starts=starts, mode=q)
    assert vq(late_q + early_q)[0] == 0, vq(late_q + early_q)[1]
    assert vq(late_q + late_q)[0] == 0
    assert vq(early_q, starts=1)[0] == 0
    # the route line alone proves nothing: no DOS calls, no image read
    early = "WKW120: VMM init state=0x10000000\nWKW120: image route DOS\n" + run
    assert vq(late_q + early)[0] != 0
    early_ifs = early_q.replace("image route DOS", "image route IFSMgr")
    assert vq(late_q + early_ifs)[0] != 0
    # altered logs: a DOS call that set carry, a competing ZwCreateFile route, a start without its phase lines
    carry = early_q.replace(dos(0x3f00) + dos(0x3e00), dos(0x3f00, 1, 5) + dos(0x3e00), 1)
    assert carry != early_q and vq(late_q + carry)[0] != 0
    zw = early_q.replace("WKW120: target image read\n", "WKW120: image route ZwCreateFile\n"
                         "WKW120: image served by ZwCreateFile\nWKW120: target image read\n", 1)
    assert vq(late_q + zw)[0] != 0
    nophase = early_q.replace("WKW120: VMM init state=0x10000000\nWKW120: image route DOS\n", "", 1)
    assert nophase != early_q and vq(late_q + nophase)[0] != 0
    # a competing served-by line without its route line, for IFSMgr and for ZwCreateFile
    for who in ("IFSMgr", "ZwCreateFile"):
        served = early_q.replace("WKW120: target image read\n", "WKW120: image served by %s\n"
                                 "WKW120: target image read\n" % who, 1)
        assert served != early_q and vq(late_q + served)[0] != 0, who
        route = early_q.replace("WKW120: target image read\n", "WKW120: image route %s\n"
                                "WKW120: target image read\n" % who, 1)
        assert vq(late_q + route)[0] != 0, who
    # further: a missing close, a read that never ended in the image, two phase lines in one start
    assert vq(late_q + early_q.replace(dos(0x3e00), "", 1))[0] != 0
    assert vq(late_q + early_q.replace("WKW120: target image read\n", "", 1))[0] != 0
    twice = early_q.replace("WKW120: image route DOS", "WKW120: VMM init state=0x50000000\nWKW120: image route DOS", 1)
    assert vq(late_q + twice)[0] != 0
    # a phase line without the tag is not a qualification image's: the qualification leg fails
    both_q = tagged(late_q + early_q)
    assert verdict("k3", both_q, starts=2, mode=q)[0] == 0
    assert verdict("k3", both_q.replace(QTAG, ""), starts=2, mode=q)[0] != 0
    one = both_q.replace(QTAG + "WKW120: VMM init state=0x10000000", "WKW120: VMM init state=0x10000000", 1)
    assert one != both_q and verdict("k3", one, starts=2, mode=q)[0] != 0
    after = both_q.replace(QTAG + "WKW120: VMM init state=0x10000000", "WKW120: VMM init state=0x10000000" + QTAG, 1)
    assert after != both_q and verdict("k3", after, starts=2, mode=q)[0] != 0   # the tag must start the line
    # --release: the stub's and the probe's lines, and no line with the qualification tag in any start
    assert v3(both, starts=2)[0] == 0
    assert v3(run + broken, starts=2)[0] != 0
    assert v3(run + nostub[len(run):], starts=2)[0] != 0
    assert v3(both_q, starts=2)[0] != 0
    # the qualification reading with its whole init-state lines removed still holds tagged lines and fails
    nostate = "".join(l + chr(10) for l in both_q.splitlines() if "init state" not in l)
    assert "init state" not in nostate and nostate.count(QTAG) >= 10 and v3(nostate, starts=2)[0] != 0
    # and each start of it alone, so a reading with one qualification start is refused too
    for part in passes("k3", nostate):
        assert QTAG in part and v3(part + both, starts=3)[0] != 0
    # any tagged line, whatever its text, fails --release, before or after the passes, or after
    # release text that ended no line; untagged text is release output whatever it says
    for text in ("WKW120: IFSMgr open", "WKW120: DOS function=0x00003d20", "K3 OK", "", "AVStream: innerDone request=0x1"):
        line = QTAG + text + chr(10)
        assert v3(both + line, starts=2)[0] != 0, text
        assert v3(line + both, starts=2)[0] != 0, text
        assert v3(both + "WKW120: refusing KsFoo" + line, starts=2)[0] != 0, text
    assert v3(both + "WKW120: IFSMgr open" + chr(10), starts=2)[0] == 0
    # the tag is the header's (qualification-only output through other routines: installer/qualscan.py)
    header = (here.parent / "kernel" / "ks_avstream_trace.h").read_text(encoding="ascii", errors="replace")
    assert '#define WK_AVS_QTAG "%s"' % QTAG in header
    # the CLI: k3 needs exactly one of --qualification and --release, and the images manifest
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        log = Path(d) / "debugcon.log"
        log.write_bytes(both.encode("ascii"))
        h1, h2, h5 = "1" * 64, "2" * 64, "5" * 64
        (Path(d) / "inputs.json").write_text(json.dumps({"files": {
            "/WINDOWS/SYSTEM/WKW120/WKW120.VXD": h1, "/WINDOWS/SYSTEM/WKW120/WKW1209.SYS": h2,
            "/WINDOWS/SYSTEM32/DRIVERS/WKW1209.SYS": h2, "/WINDOWS/SYSTEM/WKW120/WKW120.SYS": h5,
            "/WINDOWS/SYSTEM/WKW120/WKKSK3.SYS": "4" * 64}}), encoding="ascii")
        def manifest(name, kind, vxd=h1):
            path = Path(d) / name
            path.write_text("KIND %s\n%s *WKW120.VXD\n%s *WKW1209.SYS\n%s *WKW120.SYS\n" % (kind, vxd, h2, h5),
                            encoding="ascii")
            return str(path)
        rel, qual = manifest("rel.txt", "release"), manifest("qual.txt", "qualification")
        other = manifest("other.txt", "release", "3" * 64)
        assert check_images(rel, "release", [log]) is None
        assert check_images(qual, "release", [log]) is not None          # a qualification manifest for a release leg
        assert check_images(rel, "qualification", [log]) is not None
        assert check_images(other, "release", [log]) is not None         # a staged hash that differs
        assert check_images(str(Path(d) / "none.txt"), "release", [log]) is not None
        assert check_images(rel, "release", [Path(d) / "sub" / "debugcon.log"]) is not None  # no inputs.json
        # a manifest that names only the probe, or not every image of KIND_IMAGES, cannot tell the kinds apart
        probe = Path(d) / "probe.txt"
        def listed(*lines):
            probe.write_text("".join(l + chr(10) for l in ("KIND release",) + lines), encoding="ascii")
            return check_images(str(probe), "release", [log])
        probe_line = "4" * 64 + " *WKKSK3.SYS"
        assert listed(probe_line) is not None
        assert listed(probe_line, h1 + " *WKW120.VXD") is not None
        assert listed(probe_line, h2 + " *WKW1209.SYS") is not None
        assert listed(probe_line, h1 + " *WKW120.VXD", h2 + " *WKW1209.SYS") is not None
        assert listed(probe_line, h1 + " *WKW120.VXD", h5 + " *WKW120.SYS") is not None
        assert listed(probe_line, h5 + " *WKW120.SYS", h2 + " *WKW1209.SYS") is not None
        assert listed(h1 + " *WKW120.VXD", h5 + " *WKW120.SYS", h2 + " *WKW1209.SYS") is None
        assert listed(probe_line, h1 + " *WKW120.VXD", h5 + " *WKW120.SYS", h2 + " *WKW1209.SYS") is None
        args = ["k3", "--starts", "2"]
        with open(os.devnull, "w") as null, contextlib.redirect_stderr(null), contextlib.redirect_stdout(null):
            assert main(args + [str(log)]) == 2                           # no mode: a usage error
            assert main(args + ["--release", str(log)]) == 2              # no manifest
            assert main(args + ["--release", "--images", rel, str(log)]) == 0
            assert main(args + ["--images", rel, "--release", str(log)]) == 0
            assert main(args + ["--qualification", "--release", "--images", rel, str(log)]) == 2
            assert main(args + ["--qualification", "--images", qual, str(log)]) == 1  # no phase lines in a qualification leg
            assert main(args + ["--release", "--images", qual, str(log)]) == 2   # wrong manifest kind
            assert main(args + ["--release", "--images", other, str(log)]) == 2  # wrong hashes
            assert main(args + ["--release", "--images", str(Path(d) / "none.txt"), str(log)]) == 2
            assert main(["k4", "--release", str(log)]) == 2
            # an option among the log paths: usage error, no verdict
            for tail in (["--qualification"], ["-q"], ["--images"]):
                assert main(args + ["--release", "--images", rel, str(log)] + tail) == 2
            assert main(args + ["--release", "--images", rel, "-q", str(log)]) == 2
            assert main(["k3", "--release", "--images", rel, str(log), "--starts"]) == 2
            # every requested log is read: a missing one beside a valid record is no verdict
            assert main(args + ["--release", "--images", rel, str(log), str(Path(d) / "missing.log")]) == 2
            # a malformed staged-image record is a diagnostic, not a traceback
            sub = Path(d) / "bad"
            sub.mkdir()
            (sub / "debugcon.log").write_bytes(both.encode("ascii"))
            for record in ({"files": None}, {"files": {"/WINDOWS/SYSTEM/WKW120/WKW120.VXD": 1}}, [1, 2],
                           {"files": {"/WINDOWS/SYSTEM/WKW120/WKW120.VXD": h1[:63]}}, {"files": ["x"]},
                           {"files": {"/WINDOWS/SYSTEM/WKW120/WKW120.VXD": h1, "/X/OTHER.SYS": "z" * 64}}):
                (sub / "inputs.json").write_text(json.dumps(record), encoding="ascii")
                assert check_images(rel, "release", [sub / "debugcon.log"]) is not None, record
                assert main(args + ["--release", "--images", rel, str(sub / "debugcon.log")]) == 2, record
                assert "staged-image record" in check_images(rel, "release", [sub / "debugcon.log"]), record
    print("ks_file_read selftest: PASS")
    return 0


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    starts = None
    mode = None
    images = None
    while len(argv) >= 2 and argv[1] in ("--starts", "--qualification", "--release", "--images"):
        if argv[0] != "k3":
            break
        if argv[1] == "--images":
            if len(argv) < 3 or images is not None:
                print("usage: ks_file_read.py k3 --images MANIFEST FILE...", file=sys.stderr)
                return 2
            images = argv[2]
            argv = argv[:1] + argv[3:]
            continue
        if argv[1] == "--starts":
            if len(argv) < 3 or not argv[2].isdigit() or int(argv[2]) < 1 or starts is not None:
                print("usage: ks_file_read.py k3 --starts N FILE...", file=sys.stderr)
                return 2
            starts = int(argv[2])
            argv = argv[:1] + argv[3:]
        else:
            if mode is not None:
                print("ks_file_read.py: one of --qualification and --release", file=sys.stderr)
                return 2
            mode = argv[1][2:]
            argv = argv[:1] + argv[2:]
    if len(argv) < 2 or argv[0] not in TAGS or any(a.startswith("-") for a in argv[1:]) or (argv[0] == "k3") != (mode is not None) or (argv[0] == "k3") != (images is not None):
        print("usage: ks_file_read.py k4 FILE... | k3 [--starts N] (--qualification | --release) --images MANIFEST FILE... | selftest",
              file=sys.stderr)
        return 2
    if images is not None:
        why = check_images(images, mode, argv[1:])
        if why:
            print("ks_file_read.py: %s" % why, file=sys.stderr)
            return 2
    texts = []
    for p in argv[1:]:          # every requested log is read; one that cannot be is no verdict
        try:
            texts.append(Path(p).read_text(encoding="ascii", errors="replace"))
        except OSError:
            print("ks_file_read.py: log not readable: %s" % p, file=sys.stderr)
            return 2
    text = "\n".join(texts)
    failures, lines = verdict(argv[0], text, starts, mode)
    print("\n".join(lines))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
