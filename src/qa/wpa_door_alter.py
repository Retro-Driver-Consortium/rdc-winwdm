#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the supplicant's door, each shown to fail its host tests
(design record 0036, sections 3.3 and 5; docs/testing/wpa-door.md).

Each copy changes one rule of src/ndis/wknwpa.c, wkndwpa.c, wkndis.c or
wknwpap.c in a copy of src/ndis outside the tree and builds the tests against
it: src/qa/wknwpa_test.c, src/qa/wkndis_test.c, whose door scenarios are run
with a few seeds each, and src/qa/wknwpap_test.c. The unaltered files are
built and run first and must pass. A copy no test fails is a survivor, and
the run fails. Run it where the tests build, a Linux build host with GCC,
from anywhere:

    python3 src/qa/wpa_door_alter.py [--cc gcc] [--seeds N] [name ...]
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NDIS = os.path.join(SRC, "ndis")

SCENARIOS = ["door-basic", "door-fence", "door-late-set", "door-wait", "door-race", "door-privilege",
             "door-return", "door-reset", "door-not-wireless", "door-probe-timeout", "door-probe-retry", "door-setup-oid",
             "door-recover"]

# (name, what it alters, file under ndis/, text, its replacement); each text occurs once.
COPIES = [
    ("fence-off", "a key set never held behind an earlier send", "wknwpa.c",
     "        return WKN_WPA_HELD;              /* the fence: a key set behind message 4 */",
     "        return WKN_WPA_OK;"),
    ("old-epoch-first", "the new epoch's first request not held for the old epoch's", "wknwpa.c",
     "    if (s->GivenOld)\n        return WKN_WPA_HELD;", "    if (0)\n        return WKN_WPA_HELD;"),
    ("no-spoil", "a failed send no longer spoils its epoch", "wknwpa.c",
     "            if (!ok)\n                s->Spoiled = 1;", "            (void)ok;"),
    ("key-read-back", "OID_802_11_ADD_KEY passed as a query too", "wknwpa.c",
     "    { WKN_OID_802_11_ADD_KEY, S },", "    { WKN_OID_802_11_ADD_KEY, Q | S },"),
    ("multicast-passed", "OID_802_3_MULTICAST_LIST passed", "wknwpa.c",
     "    { WKN_OID_802_11_RSSI, Q },", "    { WKN_OID_802_11_RSSI, Q },\n    { WKN_OID_802_3_MULTICAST_LIST, Q | S },"),
    ("no-eviction", "a full queue drops the arriving frame instead of the oldest", "wknwpa.c",
     "    if (i == s->QueueCount)\n        return 0;", "    if (1)\n        return 0;"),
    ("reset-not-latched", "a reset's start not latched", "wknwpa.c",
     "    latch(s, WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_ASSOC_LOST);",
     "    latch(s, WKN_WPA_STATE_ASSOC_LOST);"),
    ("send-any-epoch", "a send of an ended epoch taken", "wknwpa.c",
     "    if (epoch != s->Epoch)\n        return WKN_WPA_EPOCH_ENDED;\n    if (s->OpenCount >= WKN_WPA_SENDS_OPEN)",
     "    if (s->OpenCount >= WKN_WPA_SENDS_OPEN)"),
    ("admit-gone", "a withdrawn adapter's controls admitted", "wknwpa.c",
     "    case WKN_WPA_GONE: return WKN_WPA_WITHDRAWN;", "    case WKN_WPA_GONE: return WKN_WPA_OK;"),
    ("old-answer-current", "an answer of an ended epoch given as current", "wkndwpa.c",
     "        push(&finish, op, current ? WKN_WPA_NDIS : WKN_WPA_EPOCH_ENDED);",
     "        push(&finish, op, WKN_WPA_NDIS);"),
    ("oid-cap", "a query larger than 64 KiB is passed", "wkndwpa.c",
     "    if (q.Length > WKN_WPA_MAX_OID_DATA ||\n", "    if (0 ||\n"),
    ("no-privilege-check", "the open's privilege check left out", "wkndwpa.c",
     "    allowed = irp->RequestorMode != UserMode || SeSinglePrivilegeCheck(tcb, UserMode);",
     "    allowed = TRUE; (void)tcb;"),

    ("probe-cache-failure", "a vendor timeout is cached as a completed probe", "wkndwpa.c",
     "(st == WKN_SUCCESS || st == WKN_NOT_SUPPORTED || st == WKN_INVALID_OID)) {", "1) {"),
    ("setup-oid-immediate-timeout", "a setup OID gets no time to complete", "wkndwpa.c",
     "timeout.QuadPart = -(LONGLONG)WKN_WPA_SETUP_OID_MS * 10000;", "timeout.QuadPart = 0;"),
    ("probe-immediate-timeout", "the probe deadline shrunk to zero", "wkndwpa.c",
     "timeout.QuadPart = -(LONGLONG)WKN_WPA_VXD_TIMEOUT_MS * 10000;", "timeout.QuadPart = 0;"),
    ("probe-duplicate", "retries queue behind a timed-out probe", "wkndwpa.c",
     "else if (doors[door].Probe)", "else if (0)"),
    ("probe-early-free", "the waiter can free the completion's probe storage", "wkndwpa.c",
     "    op->ProbeOwners = 2;\n    op->ProbeDoor", "    op->ProbeOwners = 1;\n    op->ProbeDoor"),
    ("probe-no-release", "the completion keeps the timed-out probe reserved", "wkndwpa.c",
     "if (doors[op->ProbeDoor].Probe == op) doors[op->ProbeDoor].Probe = NULL;",
     "(void)op->ProbeDoor;"),
    ("no-return", "an adapter of the session's address not given back to it", "wkndwpa.c",
     "        if (s->Used && s->Door < 0 && same6(s->Permanent, permanent)) {",
     "        if (s->Used && s->Door < 0 && 0) {"),
    ("no-cancel-routine", "a pending Wait without its cancel routine", "wkndwpa.c",
     "        irp->CancelRoutine = cancelWait;", "        (void)cancelWait;"),
    ("door-send-done-lost", "the host never tells the door a send ended", "wkndis.c",
     "        WkNdisDoorSendDone(s->Cookie, s->Owner.Generation, status);   /* the supplicant's door (wkndwpa.c) */",
     "        ;"),
    ("door-statuses-lost", "the indication gives the door no status", "wkndis.c",
     "    if (kind == WKN_W_STATUS && a->Phase == WKN_PHASE_READY) WkNdisDoorStatus(a, status, buffer, length);",
     ""),
    ("door-reset-start-lost", "the host's reset's start not told to the door", "wkndis.c",
     "    WkNdisDoorStatus(a, WKN_RESET_START, NULL, 0);   /* the reset's start, to the door's session */", ""),
    ("door-not-withdrawn", "the door not told of a withdrawal", "wkndis.c",
     "        WkNdisDoorWithdrawn(a);          /* the door gives it nothing more (wkndwpa.c) */", ""),
    ("no-loopback", "a send not marked NDIS_FLAGS_DONT_LOOPBACK", "wknwpap.c",
     "    NdisSetPacketFlags(p->Packet, NDIS_FLAGS_DONT_LOOPBACK);",
     "    (void)NDIS_FLAGS_DONT_LOOPBACK;"),
    ("unbind-no-wait", "the unbinding not waiting for its operations", "wknwpap.c",
     "    while (!settled(b)) sleepMs(1);",
     "    while (0) sleepMs(1);"),
    ("reset-end-good", "a failed reset's end treated as a good one", "wknwpap.c",
     "    WkNdisDoorStatus((struct _WKN_ADAPTER *)context, code, buffer, size);",
     "    WkNdisDoorStatus((struct _WKN_ADAPTER *)context, code, NULL, 0);"),
    ("receive-type-dropped", "the EAPOL type check dropped in the receive handler", "wknwpap.c",
     "    if (headerSize != 14 || h[12] != 0x88 || h[13] != 0x8E) return NDIS_STATUS_NOT_ACCEPTED;",
     "    if (headerSize != 14) return NDIS_STATUS_NOT_ACCEPTED;"),
    ("two-requests", "the DPC giving two requests at once", "wknwpap.c",
     "            if ((*q)->Kind == P_SEND || !b->RequestOut) { p = *q; break; }",
     "            if ((*q)->Kind == P_SEND || 1) { p = *q; break; }"),
]

FLAGS = ["-std=c11", "-Wall", "-Wextra", "-O2", "-fshort-wchar", "-pthread"]


def build(cc, ndis, work):
    """Builds the tests over the ndis folder given: the error, or None."""
    t1 = [cc, "-std=gnu99", "-O2", "-I" + ndis, os.path.join(HERE, "wknwpa_test.c"),
          os.path.join(ndis, "wknwpa.c"), "-o", os.path.join(work, "wknwpa_test")]
    t2 = [cc] + FLAGS + ["-DWK_NETCFG_NDIS_TEST", "-DWKN_PCI_PROVIDER", "-I" + work,
                         "-I" + os.path.join(HERE, "wkndis_host"), "-I" + ndis, "-I" + HERE,
                         os.path.join(HERE, "wkndis_test.c"), os.path.join(HERE, "wkndis_kern.c"),
                         os.path.join(HERE, "hpnp_netcfg_test.c"), os.path.join(SRC, "host/htree.c")]
    t2 += [os.path.join(ndis, f) for f in ("wkndis.c", "wkndishw.c", "wkndisdma.c", "ndispure.c",
                                      "ndis51.c", "wkndisnode.c", "wkndwpa.c", "wknwpa.c")]
    t2 += ["-o", os.path.join(work, "wkndis_test")]
    t3 = [cc] + FLAGS + ["-DWKN_DOOR_PROTOCOL", "-DWKN_DOOR_TEST", "-DWKN_WPA_HOST_LLP64",
                         "-I" + os.path.join(HERE, "wknwpap_host"),
                         "-I" + os.path.join(HERE, "wkndis_host"), "-I" + ndis, "-I" + HERE,
                         os.path.join(HERE, "wknwpap_test.c"), os.path.join(HERE, "wkndis_kern.c")]
    t3 += [os.path.join(ndis, f) for f in ("wknwpap.c", "wkndwpa.c", "wknwpa.c")]
    t3 += ["-o", os.path.join(work, "wknwpap_test")]
    for cmd in (t1, t2, t3):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            return r.stderr
    return None


def failing(work, seeds):
    """The tests that fail: wknwpa_test, each door scenario, wknwpap_test."""
    bad = []
    r = subprocess.run([os.path.join(work, "wknwpa_test")], capture_output=True, text=True, cwd=work)
    if r.returncode != 0:
        bad.append("wknwpa_test")
    for s in SCENARIOS:
        r = subprocess.run([os.path.join(work, "wkndis_test"), str(seeds), s], capture_output=True, text=True,
                           cwd=work, timeout=900)
        if r.returncode != 0:
            bad.append(s)
    r = subprocess.run([os.path.join(work, "wknwpap_test")], capture_output=True, text=True, cwd=work, timeout=900)
    if r.returncode != 0:
        bad.append("wknwpap_test")
    return bad


def main(argv):
    cc, seeds, names = "gcc", 4, []
    i = 0
    while i < len(argv):
        if argv[i] in ("--cc", "--seeds"):
            if argv[i] == "--cc":
                cc = argv[i + 1]
            else:
                seeds = int(argv[i + 1])
            i += 2
            continue
        names.append(argv[i])
        i += 1
    with tempfile.TemporaryDirectory() as work:
        # The test includes ../include/wknwpaif.h from the ndis copy's parent.
        shutil.copytree(os.path.join(SRC, "include"), os.path.join(work, "include"))
        subprocess.run([sys.executable, os.path.join(HERE, "hpnp_netcfg_test.py"), "--extract",
                        os.path.join(work, "hpnp_netcfg_under_test.h")], check=True)
        err = build(cc, NDIS, work)
        if err:
            print("the unaltered files do not build:\n" + err)
            return 1
        bad = failing(work, seeds)
        if bad:
            print("the unaltered files fail: " + ", ".join(bad))
            return 1
        survivors = run = 0
        for name, what, f, text, repl in COPIES:
            if names and name not in names:
                continue
            copy = os.path.join(work, "ndis")
            if os.path.exists(copy):
                shutil.rmtree(copy)
            shutil.copytree(NDIS, copy)
            path = os.path.join(copy, f)
            s = open(path, "rb").read().decode("ascii").replace("\r\n", "\n")
            if s.count(text) != 1:
                print("%s: the text to alter is not in %s once" % (name, f))
                return 1
            open(path, "wb").write(s.replace(text, repl).encode("ascii"))
            err = build(cc, copy, work)
            run += 1
            if err:
                print("%s: does not build: %s" % (name, err))
                return 1
            bad = failing(work, seeds)
            if not bad:
                survivors += 1
                print("SURVIVED %s (%s)" % (name, what))
            else:
                print("caught %s (%s): %s" % (name, what, ", ".join(bad)))
        print("wpa_door_alter: %d altered copies, %d caught, %d survived" % (run, run - survivors, survivors))
        return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
