#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of WKNWPA.VXD, each shown to fail its host test.

Each copy changes one rule of wknwpav.c in a temporary copy of src/ndis.
The unaltered build must pass first. A copy that the test does not fail is
an error. Run on a Linux build host with GCC:

    python3 src/qa/wknwpav_alter.py [--cc gcc] [name ...]
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NDIS = os.path.join(SRC, "ndis")

# Each replacement occurs exactly once and changes only the door's rule.
COPIES = [
    ("no-timeout", "the blocking call never arms its time-out",
     "    unsigned long handle = WkvSetTimeOut(milliseconds, w), flags = WkvLock();",
     "    unsigned long handle = ((void)milliseconds, 0), flags = WkvLock();"),
    ("free-at-timeout", "a timed-out record freed before NDIS settles it",
     "        op->Waiter = 0;                     /* detached: kept until NDIS completes it */",
     "        op->Waiter = 0;\n        WkvHeapFree(op, 0);"),
    ("close-too-soon", "the binding closes with operations still out",
     "    if (b->State == B_CLOSING && !b->CloseIssued && !b->Out && !b->Calls) {",
     "    if (b->State == B_CLOSING && !b->CloseIssued) {"),
    ("not-withdrawn", "unbinding no longer withdraws the pure session",
     "        WkWpaWithdrawn(s->Pure);", "        ;"),
    ("reset-not-dead", "a failed reset leaves the binding openable",
     "        if (result != WKN_SUCCESS) b->ResetDead = 1;",
     "        if (result != WKN_SUCCESS) b->ResetDead = 0;"),
    ("partial-frame", "an EAPOL frame beyond the look-ahead is queued",
     "        if (lookaheadSize < packetSize || 14 + (unsigned long)packetSize > WKN_WPA_MAX_FRAME) {",
     "        if (((void)lookaheadSize, 0) || 14 + (unsigned long)packetSize > WKN_WPA_MAX_FRAME) {"),
    ("loopback", "a send lacks DONT_LOOPBACK",
     "    *(unsigned long *)((unsigned char *)op->Packet + WKV_PACKET_FLAGS_OFFSET) |= WKV_FLAGS_DONT_LOOPBACK;",
     "    *(unsigned long *)((unsigned char *)op->Packet + WKV_PACKET_FLAGS_OFFSET) |= 0;"),
    ("no-epoch-purge", "Epoch keeps requests queued for delivery",
     "    if (s) purgeLocked(s, WKN_WPA_EPOCH_ENDED);", "    if (s) (void)s;"),
    ("no-close-wake", "close leaves callers with NDIS work blocked",
     "                    op->Waiter->Ended = 1;\n                    wakeLocked(op->Waiter);\n                    op->Waiter = 0;",
     "                    op->Waiter->Ended = 1;\n                    op->Waiter = 0;"),
    ("double-signal", "a waiter can enter the wake list twice",
     "    if (w->Signalled) return;", "    if (0) return;"),
    ("request-under-lock", "NDIS is called with interrupts held off",
     "    NdisRequest(&st, b->Handle, &op->Request);\n    flags = WkvLock();",
     "    flags = WkvLock();\n    NdisRequest(&st, b->Handle, &op->Request);"),
    ("borrow-input", "a pending set retains the program's buffer",
     "    fillRequest(op, set, q->Oid);",
     "    fillRequest(op, set, q->Oid);\n    if (set) op->Request.InformationBuffer = (unsigned char *)p->InBuffer + sizeof(*q);"),
    ("open-during-reset", "Open admits a resetting binding",
     "        else if (bindings[index].InReset || bindings[index].ResetDead) result = WKN_WPA_RESETTING;",
     "        else if (0) result = WKN_WPA_RESETTING;"),
    ("send-never-spoils", "a failed send no longer spoils its epoch",
     "        WkWpaSendSettled(s->Pure, op->Epoch, op->Sequence, status == WKN_SUCCESS);",
     "        WkWpaSendSettled(s->Pure, op->Epoch, op->Sequence, 1);"),
    ("accept-not-wireless", "a non-wireless binding is accepted",
     "        } else if (b->Step == S_SSID && w == WKN_WPA_NO && b->Wireless == WKN_WPA_NO) {", "        } else if (0) {"),
    ("skip-filter", "binding finishes without setting its packet filter",
     "        if (ok) b->Step = b->Step == S_LOOKAHEAD ? S_FILTER : S_DONE;",
     "        if (ok) b->Step = S_DONE;"),
    ("lookahead-ignored", "a binding whose look-ahead is refused is kept",
     "    case S_LOOKAHEAD:\n    case S_FILTER:\n", "    case S_LOOKAHEAD:\n        ok = 1;\n        /* fall through */\n    case S_FILTER:\n"),
    ("timed-out-given", "a held request whose caller timed out but has not resumed is given",
     "    } else if (op->Abandoned || (op->Waiter && op->Waiter->TimedOut)) {", "    } else if (op->Abandoned) {"),
    ("give-in-reset", "a held request is given after a reset began",
     "    } else if ((admit = WkWpaAdmit(s->Pure)) != WKN_WPA_OK ||", "    } else if ((admit = WKN_WPA_OK) != WKN_WPA_OK ||"),
    ("bssid-decides", "a BSSID answered not supported refuses the binding without the SSID",
     "        if (b->Step == S_BSSID && w != WKN_WPA_YES) {", "        if (b->Step == S_BSSID && w == WKN_WPA_UNKNOWN) {"),
    ("pools-leak", "a refused registration keeps its pools",
     "    if (st != WKN_SUCCESS) {\n        NdisFreeBufferPool(bufferPool);", "    if (st != WKN_SUCCESS) {\n        return 0;\n        NdisFreeBufferPool(bufferPool);"),
    ("return-ignores-reset", "a session given back to a binding in reset is admitted",
     "                if (b->InReset || b->ResetDead) WkWpaResetBegun(s->Pure);", "                ;"),
    ("no-reprobe", "a binding's unknown answers are never asked again",
     "        if (!b->CurrentKnown) b->Probe = P_CURRENT;", "        if (0) b->Probe = P_CURRENT;"),
    ("unbind-context-late", "the early unbind's context read after its slot is freed",
     "        WKV_HANDLE unbind = b->UnbindContext;  /* read before the slot may be taken again */",
     "        WKV_HANDLE unbind = 0;"),
    ("abandoned-given", "a held request whose caller timed out is still given to NDIS",
     "    } else if (op->Abandoned || (op->Waiter && op->Waiter->TimedOut)) {",
     "    } else if (op->Waiter && op->Waiter->TimedOut) {"),
    ("stale-chain", "a packet from the pool is chained without being reinitialised",
     "    else NdisReinitializePacket(op->Packet);     /* no chain of an earlier use */",
     "    else (void)0;"),
    ("freed-chained", "a packet goes back to its pool with its buffer chained",
     "        NdisReinitializePacket(op->Packet);\n        NdisFreePacket(op->Packet);",
     "        NdisFreePacket(op->Packet);"),
    ("early-unbind-hangs", "an unbind before the bind completed is never completed",
     "            if (unbind) NdisCompleteUnbindAdapter(unbind, WKN_SUCCESS);", "            (void)unbind;"),
]
FLAGS = ["-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread"]


def build(cc, ndis, work):
    """Build against the selected copy, keeping diagnostics on failure."""
    command = [cc] + FLAGS + ["-I" + ndis, os.path.join(HERE, "wknwpav_test.c"),
                             os.path.join(ndis, "wknwpav.c"), os.path.join(ndis, "wknwpa.c"),
                             "-o", os.path.join(work, "wknwpav_test")]
    run = subprocess.run(command, capture_output=True, text=True)
    return (run.stderr or run.stdout or "compiler failed") if run.returncode else None


def failing(work):
    """A bounded run, so a broken wake cannot stall the altered copies."""
    try:
        run = subprocess.run([os.path.join(work, "wknwpav_test")], capture_output=True,
                             text=True, cwd=work, timeout=180)
    except subprocess.TimeoutExpired:
        return True, "test exceeded its time limit"
    return run.returncode != 0, run.stdout + run.stderr


def main(argv):
    cc, names = "gcc", []
    i = 0
    while i < len(argv):
        if argv[i] == "--cc":
            if i + 1 == len(argv):
                print("--cc needs a compiler")
                return 1
            cc = argv[i + 1]
            i += 2
        else:
            names.append(argv[i])
            i += 1
    unknown = set(names) - {item[0] for item in COPIES}
    if unknown:
        print("unknown copies: " + ", ".join(sorted(unknown)))
        return 1
    with tempfile.TemporaryDirectory() as work:
        shutil.copytree(os.path.join(SRC, "include"), os.path.join(work, "include"))
        error = build(cc, NDIS, work)
        if error:
            print("the unaltered files do not build:\n" + error)
            return 1
        bad, output = failing(work)
        if bad:
            print("the unaltered files fail:\n" + output)
            return 1
        print(output, end="")
        run = caught = 0
        for name, what, text, replacement in COPIES:
            if names and name not in names:
                continue
            copy = os.path.join(work, "ndis")
            if os.path.exists(copy):
                shutil.rmtree(copy)
            shutil.copytree(NDIS, copy)
            path = os.path.join(copy, "wknwpav.c")
            with open(path, "rb") as source:
                contents = source.read().decode("ascii").replace("\r\n", "\n")
            assert contents.count(text) == 1, name + ": replacement must occur exactly once"
            with open(path, "wb") as target:
                target.write(contents.replace(text, replacement).encode("ascii"))
            error = build(cc, copy, work)
            if error:
                print(name + ": does not build:\n" + error)
                return 1
            run += 1
            bad, output = failing(work)
            if bad:
                caught += 1
                print("caught %s (%s)" % (name, what))
            else:
                print("SURVIVED %s (%s)" % (name, what))
        print("wknwpav_alter: %d altered copies, %d caught" % (run, caught))
        return 0 if run == caught else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
