#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the supplicant port's door client and event queue, held by
src/qa/wpaport_test.c and src/qa/wpaev_test.c (design record 0036, step 4,
sections 3.3 and 3.6).

Each copy names its source and the test that holds it, changes one rule in
a scratch copy of that folder and builds that test against it. The unaltered
files are built first and must pass. A copy the test does not fail is a survivor, and the run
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
    ("list-handle-label", "a List handle tagged as a control handle",
     'ops->Open(ctx, "LIST")', 'ops->Open(ctx, "OPEN")'),
    ("attach-handle-label", "the event handle tagged as a control handle",
     'ops->Open(ctx, "ATTACH")', 'ops->Open(ctx, "OPEN")'),
    ("arrival-while-withdrawn", "a return latched before a withdrawal that holds now still asks for the arrival",
     "    if ((event->State & WKN_WPA_STATE_RETURNED) && !(event->State & WKN_WPA_STATE_WITHDRAWN)) {",
     "    if (event->State & WKN_WPA_STATE_RETURNED) {"),
    ("no-removal-on-was-withdrawn", "a withdrawal latched with a return no longer asks for the removal",
     "    if (event->State & (WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN))",
     "    if (event->State & WKN_WPA_STATE_WITHDRAWN)"),
    ("refresh-by-number", "a returned adapter is found by its old number",
     "        if (!memcmp(list[i].Permanent, link->Permanent, 6)) {",
     "        if (list[i].Number == link->Adapter) {"),
    ("refresh-number-kept", "a returned adapter's new number is not taken",
     "            link->Adapter = list[i].Number;",
     "            (void)0;"),
    ("refresh-current-kept", "a returned adapter's current address is not taken from the list",
     "            memcpy(link->Current, list[i].Current, 6);",
     "            (void)0;"),
    ("open-short-reply-dropped", "a refused open answered with the common header alone is taken as a failed control",
     "    if (outLength < sizeof reply.Reply) {\n        ops->Close(ctx, control);\n        return WKN_WPA_RESOURCES;\n    }\n    if (reply.Reply.Result != WKN_WPA_OK) {",
     "    if (outLength < sizeof reply) {\n        ops->Close(ctx, control);\n        return WKN_WPA_RESOURCES;\n    }\n    if (reply.Reply.Result != WKN_WPA_OK) {"),
    ("oid-short-reply-dropped", "a Query's or Set's reply of the common header alone is taken as a failed control",
     "    if (outLength < sizeof reply.Reply)\n        return WKN_WPA_RESOURCES;\n    memset(&reply, 0, sizeof reply);",
     "    if (outLength < sizeof reply)\n        return WKN_WPA_RESOURCES;\n    memset(&reply, 0, sizeof reply);"),
    ("send-short-reply-dropped", "a Send's reply of the common header alone is taken as a failed control",
     "        if (outLength < sizeof reply.Reply)\n            return WKN_WPA_RESOURCES;\n        if (reply.Reply.Epoch)",
     "        if (outLength < sizeof reply)\n            return WKN_WPA_RESOURCES;\n        if (reply.Reply.Epoch)"),
    ("ndis-status-ignored", "a miniport's completion is a success whatever its status",
     "    return result == WKN_WPA_OK || (result == WKN_WPA_NDIS && ndisStatus == 0);",
     "    return result == WKN_WPA_OK || (result == WKN_WPA_NDIS && ndisStatus != 1UL);"),
    ("ndis-not-success", "a miniport's completion is never a success",
     "    return result == WKN_WPA_OK || (result == WKN_WPA_NDIS && ndisStatus == 0);",
     "    return result == WKN_WPA_OK || (ndisStatus == 0 && 0);"),
    ("set-status-dropped", "a Set's NDIS status is not given back",
     "    return oidControl(link, oid, 1, (unsigned char *)buffer, length, 0, 0, ndisStatus);",
     "    (void)ndisStatus;\n    return oidControl(link, oid, 1, (unsigned char *)buffer, length, 0, 0, 0);"),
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


# Each altered copy names the test that must catch it and the source to alter.
COPIES = [(name, what, "wpaport_test", "wkwpadr.c", text, repl)
          for name, what, text, repl in COPIES]
COPIES += [
    ("evq-loss-forgets-dropped-state", "a loss forgets the state events it could not queue", "wpaev_test", "wkwpaevq.c",
     "        latched |= q->lostLatched;", "        (void)q->lostLatched;"),
    ("evq-loss-forgets-backlog-state", "a loss forgets the state events of its backlog", "wpaev_test", "wkwpaevq.c",
     "                latched |= e->State & WKN_WPA_STATE_LATCHED;", "                (void)0;"),
    ("evq-full-not-lost", "a full queue does not set lost", "wpaev_test", "wkwpaevq.c",
     "        q->lost = 1;", "        q->lost = event->Length > WKN_WPA_MAX_FRAME;"),
    ("evq-backlog-kept", "loss keeps the old backlog", "wpaev_test", "wkwpaevq.c",
     "        q->head = q->count = 0;", "        /* Keep the backlog. */"),
    ("evq-state-stale", "the epoch fence drops state events", "wpaev_test", "wkwpaevq.c",
     "    return event->Kind != WKN_WPA_EVENT_STATE && event->Reply.Epoch &&",
     "    return event->Reply.Epoch &&"),
    ("evq-ending-handed", "an ending reader is handed the records", "wpaev_test", "wkwpaevq.c",
     "        return WKWPA_EVQ_JOIN;", "        return WKWPA_EVQ_HANDED;"),
    ("evq-orphan-not-owned", "the orphaned reader does not free", "wpaev_test", "wkwpaevq.c",
     "    return q->orphaned;", "    return 0;"),
]

SOURCES = {"wpaport_test": "wkwpadr.c", "wpaev_test": "wkwpaevq.c"}


def build_and_run(cc, port, work, test):
    exe = os.path.join(work, test)
    cmd = [cc, "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror",
           os.path.join(work, "qa", test + ".c"),
           os.path.join(port, SOURCES[test]), "-o", exe]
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
    scratch = os.path.join(PORT, ".scratch")
    os.makedirs(scratch, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as work:
        # wkwpadr.h includes ../../include/wknwpaif.h, resolved from the copy.
        shutil.copytree(os.path.join(SRC, "include"), os.path.join(work, "include"))
        port = os.path.join(work, "wpa", "port")
        os.makedirs(port)
        files = ("wkwpadr.h", "wkwpadr.c", "wkwpaevq.h", "wkwpaevq.c")
        for file in files:
            shutil.copy(os.path.join(PORT, file), os.path.join(port, file))
        os.makedirs(os.path.join(work, "qa"))
        for test in SOURCES:
            shutil.copy(os.path.join(HERE, test + ".c"),
                        os.path.join(work, "qa", test + ".c"))
            rc, out = build_and_run(cc, port, work, test)
            if rc != 0:
                print("the unaltered %s does not pass:\n%s" % (test, out))
                return 1
        survivors = 0
        run = 0
        for name, what, test, source, text, repl in COPIES:
            if names and name not in names:
                continue
            for file in files:
                shutil.copy(os.path.join(PORT, file), os.path.join(port, file))
            path = os.path.join(port, source)
            s = open(path, "rb").read().decode("ascii").replace("\r\n", "\n")
            if s.count(text) != 1:
                print("%s: the text to alter is not in %s once" % (name, source))
                return 1
            open(path, "wb").write(s.replace(text, repl).encode("ascii"))
            rc, out = build_and_run(cc, port, work, test)
            run += 1
            if rc is None:
                print("%s: does not build: %s" % (name, out))
                return 1
            if rc == 0:
                survivors += 1
                print("SURVIVED %s held by build/%s (%s)" % (name, test, what))
            else:
                print("caught %s held by build/%s (%s)" % (name, test, what))
        print("wpaport_alter: %d altered copies, %d caught, %d survived" % (run, run - survivors, survivors))
        return 1 if survivors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
