#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the supplicant port's door client, each shown to fail
src/qa/wpaport_test.c (design record 0036, step 4, sections 3.3 and 3.6).

Each copy changes one rule of src/wpa/port/wkwpadr.c in a copy of that folder
outside the tree and builds the test against it; the unaltered files are built
first and must pass. A copy the test does not fail is a survivor, and the run
fails. Run it on the build host (Linux), from src:

    python3 qa/wpaport_alter.py [--cc gcc] [name ...]

With names, only those copies are run.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
PORT = os.path.join(SRC, "wpa", "port")

# (name, what it alters, text, its replacement); each text occurs once.
COPIES = [
    ("send-after-failed-epoch", "a send is resent though its new epoch was refused",
     "        if (begun != WKN_WPA_OK)\n            return begun;",
     "        (void)begun;"),
    ("wait-partial-given", "an event whose bytes did not all arrive is given",
     "    if (n > capacity || n > outLength - sizeof(WKN_WPA_EVENT)) {",
     "    if (n > outLength - sizeof(WKN_WPA_EVENT) + capacity * 0 + 0x10000UL) {"),
    ("reset-sleep-short", "the reset retry sleeps 100 ms",
     "#define RESET_SLEEP_MS 200", "#define RESET_SLEEP_MS 100"),
    ("connect-with-new-epoch", "a connect is taken with a new epoch",
     "    if (actions & WKWPA_ACT_NEW_EPOCH)\n        actions &= ~WKWPA_ACT_CONNECT;",
     "    if (0)\n        actions &= ~WKWPA_ACT_CONNECT;"),
    ("list-count-unbounded", "the list's count is not bounded by the bytes returned",
     "    if (n > (outLength - sizeof reply) / sizeof(WKN_WPA_ADAPTER))\n",
     "    if (0)\n"),
    ("oid-epoch-zero", "a Query or Set carries epoch 0",
     "    req.Epoch = link->Epoch;\n    req.Oid = oid;",
     "    req.Epoch = 0;\n    req.Oid = oid;"),
    ("send-epoch-zero", "a Send carries epoch 0",
     "        req.Epoch = link->Epoch;\n        req.Length = length;",
     "        req.Epoch = 0;\n        req.Length = length;"),
    ("epoch-not-kept", "a reply's epoch is no longer kept",
     "    if (reply.Reply.Epoch)\n        link->Epoch = reply.Reply.Epoch;      /* the epoch as the door answered it */",
     "    if (0)\n        link->Epoch = reply.Reply.Epoch;      /* the epoch as the door answered it */"),
    ("no-epoch-on-earlier-failed", "an earlier-failed set no longer begins an epoch",
     "        if (result == WKN_WPA_EPOCH_ENDED || result == WKN_WPA_EARLIER_FAILED) {",
     "        if (result == WKN_WPA_EPOCH_ENDED) {"),
    ("epoch-twice", "an earlier-failed set begins the epoch twice",
     "            WkWpaLinkEpoch(link);             /* the attempt is over: a fresh epoch for the next */",
     "            WkWpaLinkEpoch(link);\n            WkWpaLinkEpoch(link);             /* the attempt is over: a fresh epoch for the next */"),
    ("reset-tries-short", "the reset retries are one fewer than 25",
     "#define RESET_TRIES 25", "#define RESET_TRIES 24"),
    ("close-order-swapped", "the event handle is closed before the control handle",
     "    if (link->Control) {\n        link->Ops->Close(link->Ctx, link->Control);\n        link->Control = 0;\n    }\n    if (link->Event) {\n        link->Ops->Close(link->Ctx, link->Event);\n        link->Event = 0;\n    }",
     "    if (link->Event) {\n        link->Ops->Close(link->Ctx, link->Event);\n        link->Event = 0;\n    }\n    if (link->Control) {\n        link->Ops->Close(link->Ctx, link->Control);\n        link->Control = 0;\n    }"),
    ("attach-on-control", "the Attach is sent on the control handle",
     "    if (!ops->Control(ctx, event, WKN_WPA_ATTACH, &attach, sizeof attach, &head, sizeof head, &outLength)) {",
     "    if (!ops->Control(ctx, control, WKN_WPA_ATTACH, &attach, sizeof attach, &head, sizeof head, &outLength)) {"),
    ("no-removal-action", "a withdrawal no longer asks for the adapter's removal",
     "        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL;",
     "        actions |= WKWPA_ACT_NEW_EPOCH;"),
    ("no-arrival-action", "a return no longer asks for the adapter's arrival",
     "        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_ARRIVAL;",
     "        actions |= WKWPA_ACT_NEW_EPOCH;"),
    ("no-disconnect-on-loss", "a loss no longer asks for a disconnect",
     "        event->LostFrames || event->LostStatuses)\n        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT;",
     "        event->LostFrames || event->LostStatuses)\n        actions |= WKWPA_ACT_NEW_EPOCH;"),
    ("no-epoch-on-media-disconnect", "a media disconnect no longer asks for a new epoch",
     "        else\n            actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT;",
     "        else\n            actions |= WKWPA_ACT_DISCONNECT;"),
    ("send-not-resent", "a send of an ended epoch is not sent once more",
     "        result = sendOnce(link, frame, length);",
     "        result = WKN_WPA_EPOCH_ENDED;"),
]


def build_and_run(cc, port, work):
    exe = os.path.join(work, "wpaport_test")
    cmd = [cc, "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror",
           "-I" + port,
           os.path.join(HERE, "wpaport_test.c"),
           os.path.join(port, "wkwpadr.c"),
           "-o", exe]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.returncode, r.stdout


def main(argv):
    cc = "gcc"
    names = []
    i = 0
    while i < len(argv):
        if argv[i] == "--cc":
            cc = argv[i + 1]
            i += 2
            continue
        names.append(argv[i])
        i += 1
    with tempfile.TemporaryDirectory() as work:
        # wkwpadr.h includes ../../include/wknwpaif.h, resolved from the copy.
        shutil.copytree(os.path.join(SRC, "include"), os.path.join(work, "include"))
        port = os.path.join(work, "wpa", "port")
        os.makedirs(port)
        shutil.copy(os.path.join(PORT, "wkwpadr.h"), os.path.join(port, "wkwpadr.h"))
        shutil.copy(os.path.join(PORT, "wkwpadr.c"), os.path.join(port, "wkwpadr.c"))
        rc, out = build_and_run(cc, port, work)
        if rc != 0:
            print("the unaltered files do not pass:\n" + str(out))
            return 1
        survivors = 0
        run = 0
        for name, what, text, repl in COPIES:
            if names and name not in names:
                continue
            shutil.copy(os.path.join(PORT, "wkwpadr.c"), os.path.join(port, "wkwpadr.c"))
            path = os.path.join(port, "wkwpadr.c")
            s = open(path, "rb").read().decode("ascii").replace("\r\n", "\n")
            if s.count(text) != 1:
                print("%s: the text to alter is not in wkwpadr.c once" % name)
                return 1
            open(path, "wb").write(s.replace(text, repl).encode("ascii"))
            rc, out = build_and_run(cc, port, work)
            run += 1
            if rc is None:
                print("%s: does not build: %s" % (name, out))
                return 1
            if rc == 0:
                survivors += 1
                print("SURVIVED %s (%s)" % (name, what))
            else:
                print("caught %s (%s)" % (name, what))
        print("wpaport_alter: %d altered copies, %d caught, %d survived" % (run, run - survivors, survivors))
        return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
