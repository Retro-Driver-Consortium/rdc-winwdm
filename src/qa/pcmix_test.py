"""Run the NT host's software mixer over the port's own stream path.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

qa/pcmix_test.c includes host/pcmix.c and host/haudio.c whole and the parts of
host/pcport.c, pcint.h and pcpacket.h that a transport's packets go
through, taken from the sources by name, over a model kernel, a model
WaveCyclic miniport and a model WavePci miniport (design record 0181,
sections 6 and 12). Each alteration undoes one rule and must fail the test
function named, which is run alone.

    python3 -I -B qa/pcmix_test.py selftest
"""

import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
MIX = "host/pcmix.c"
PORT = "host/pcport.c"
AUDIO = "host/haudio.c"
POLICY = "include/wkaudpol.h"

FUNCTIONS = ("pinBeginCall", "pinEndCall", "PcPinAddRef", "PcPinRelease", "finishStreamIrp", "PcFinishStreamIrps",
             "revokePackets", "cancelPackets", "cancelIrpPackets", "cancelStream", "pciGetMapping", "pciReleaseMapping",
             "mappingAvailable", "giveWayToData", "cyclicUpdate", "pinPosition", "PcPinPosition", "streamSetState", "setState",
             "submitStream", "PcIsPcmFormat", "pcmRange", "PcPinRateRange", "PcPinWriteInternal", "PcPinStateInternal",
             "PcPinStopInternal", "PcPinCursor", "PcPinPacketPlayed")
MODEL = ("KeAcquireSpinLock", "KeReleaseSpinLock", "IoCompleteRequest", "WhWaitForSingleObject")
STRUCTS = ("PC_PACKET", "PC_IRP", "PC_KEPT", "PC_PIN")

# (label, test function that must fail, file, old, new)
ALTERATIONS = (
    ("silence left before data that is in time", "inTime", PORT,
     "if (pin->Padding) giveWayToData(pin, guard);", ""),
    ("data written at the device's position after silence", "lateData", PORT,
     "if (real < guard) keep = guard - real;", "keep = real & 0;"),
    ("a packet left part-written at the ring's end", "ringWrap", PORT,
     "        if (p->Offset == p->Length) p->EndPosition = pin->Written;\n    }",
     "        if (p->Offset == p->Length) p->EndPosition = pin->Written;\n        else break;\n    }"),
    ("a packet's start taken when it is queued", "ringWrap", PORT,
     "        if (!p->Offset) p->StartPosition = pin->Written;\n", ""),
    ("the WavePci share taken from the released mappings", "pciPosition", PORT,
     "return pin->Port->Kind == PC_PORT_WAVEPCI ? PcPinPosition(pin) : 0;",
     "return pin->Port->Kind == PC_PORT_WAVEPCI ? pin->Released : 0;"),
    ("Mapped kept over a STOP", "pciPosition", PORT, "pin->Written = pin->Played = pin->Mapped = 0;",
     "pin->Written = pin->Played = 0;"),
    ("an unmarked create taken by the mixer", "interception", MIX,
     "connect->Priority.PrioritySubClass != WK_MIX_MARK || ", ""),
    ("a pin of several streams mixed under value 1", "interception", MIX,
     "return WhAudioPolicy.SoftwareMixer == 2 || d->MaxFilterInstanceCount == 1;", "return d != NULL;"),
    ("a format that contradicts itself taken", "interception", MIX,
     " ||\n        w->nAvgBytesPerSec != w->nSamplesPerSec * w->nBlockAlign) return FALSE;", ") return FALSE;"),
    ("a request returned when it is mixed", "completion", MIX,
     "        if (r->End > c->Retired) break;", "        if (r->End > c->Mixed) break;"),
    ("the converter's last frames not played", "completion", MIX,
     "        if (!c->Rs.Drain && !WkPcmHeld(&c->Rs)) break;", "        if (!c->Rs.Drain) break;"),
    ("packets counted as they come back", "outOfOrder", MIX,
     "    while (t->Count && t->Packet[t->First].Done) {", "    while (t->Count) {"),
    ("a paused client's position moving on", "pausing", MIX,
     "position.PlayOffset = c->Held ? c->Hold : played(m, c, cursor) - c->Skipped;",
     "position.PlayOffset = played(m, c, cursor) - c->Skipped;"),
    ("what plays after a pause counted twice", "pausing", MIX,
     "        c->Skipped = played(m, c, cursor) - c->Hold;\n", "        (void)cursor;\n"),
    ("the tail cut under another client", "stopping", MIX, "    if (left && !shared) {", "    (void)shared;\n    if (left) {"),
    ("no tail cut", "stopping", MIX, "    if (left && !shared) {", "    (void)shared;\n    if (0) {"),
    ("a stopped client's audio counted after its restart", "stopping", MIX, "    c->Epoch = ++m->Epochs;\n    c->Queued",
     "    c->Queued"),
    ("a rate changed under a client", "rates", MIX, "    if (rest) ok = replaceTransport(m, rate);",
     "    (void)rest;\n    ok = replaceTransport(m, rate);"),
    ("the rate never changed", "rates", MIX, "    if (rest) ok = replaceTransport(m, rate);", "    (void)rest;"),
    ("a rate above 48,000 Hz tried", "formats", MIX, "rates[i] > MIX_RATE || ", ""),
    ("a cancelled request's bytes still waited for", "cancelling", MIX, "        dropUnmixed(r);\n        takeRequest(r, NULL",
     "        takeRequest(r, NULL"),
    ("a write taken after the cleanup", "cleanup", MIX, "c->Cleaned ? STATUS_CANCELLED :", "0 ? STATUS_CANCELLED :"),
    ("more requests than the limit", "limits", MIX, "c->IrpCount >= MIX_IRPS || ", ""),
    ("a request of part frames taken", "limits", MIX,
     "        if (length % c->Format.nBlockAlign) { status = STATUS_INVALID_PARAMETER; goto failed; }\n", ""),
    ("the packets freed with the pin", "lateMapping", MIX, "            WhInterlockedAdd(&t->References, 1);     /* packetDone's */\n",
     "            WhInterlockedAdd(&t->References, 1);\n            transportRelease(t);\n"),
    ("a transport kept that a miniport holds packets of", "lateMapping", MIX,
     "        ok = left ? replaceTransport(m, t->Format.nSamplesPerSec) :", "        ok ="),
    ("requests left with a removed device", "removal", MIX,
     "        if (m->Client[i]) takeAll(m->Client[i], done, STATUS_DEVICE_REMOVED);", "        if (0) takeAll(m->Client[i], done, STATUS_DEVICE_REMOVED);"),
    ("the pin run before its first packets", "priming", MIX,
     "    pump(m);                                         /* the pin runs with its first packets queued */\n", ""),
    ("a mute that takes the volume with it", "levels", AUDIO,
     "        next[0] = set->Mask & WH_MIXER_MASK_VOLUME ? set->Volume : o->Level[level];", "        next[0] = set->Volume;"),
    ("a level's save in the caller's thread", "levels", AUDIO, "    ExQueueWorkItem(&saveWork, DelayedWorkQueue);\n",
     "    saveLevels(NULL);\n"),
    ("saved levels of an unknown mute bit used", "levels", AUDIO,
     " &&\n                   !(saved[2] & ~(WH_MIXER_MUTE_MASTER | WH_MIXER_MUTE_WAVE))) WhCopy", ") WhCopy"),
    ("a level that is not valid taken as full", "levels", AUDIO, "            level[0] = level[1] = level[2] = 0;\n",
     "            level[0] = level[1] = 0xffffffffUL;\n            level[2] = 0;\n"),
    ("a level that cannot be read taken as none saved", "levels", AUDIO,
     "        if (status == STATUS_OBJECT_NAME_NOT_FOUND) {      /* none", "        if (status < 0 && status != STATUS_BUFFER_OVERFLOW) {      /* none"),
    ("levels read again at each attachment", "shared", AUDIO,
     "    for (l = levels; l && !RtlEqualUnicodeString(&l->Name, &name, TRUE); l = l->Next) ;\n", "    l = NULL;\n"),
    ("two spellings of a key apart", "shared", AUDIO, "!RtlEqualUnicodeString(&l->Name, &name, TRUE)",
     "(l->Name.Length != name.Length || RtlCompareMemory(l->Name.Buffer, name.Buffer, name.Length) != name.Length)"),
    ("an attachment that is over still answered", "shared", AUDIO, "        if (o->Interface == number) {", "        if (0 && o->Interface == number) {"),
    ("a pin asked of an interface that has changed since", "endpoints", AUDIO, " || seen == retirals) break;", " || seen + 1) break;"),
    ("any pin number taken", "endpoints", AUDIO, "        status = checkRenderPin(r->Interface, r->Pin);\n", ""),
    ("a pin that records taken", "endpoints", AUDIO, "(flow != KSPIN_DATAFLOW_IN ||", "((flow > 2) ||"),
    ("a pin of no audio taken", "endpoints", AUDIO,
     " ||\n                                       !PcGuidEqual(&first->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO)", ""),
    ("a change that does not end a wait", "waiting", AUDIO, "    takeWaits(NULL, done);\n", "    (void)done;\n"),
    ("a wait that loses a change made before it", "waiting", AUDIO, "    else if (known != generation) ((", "    else if (0 && known) (("),
    ("a cancelled wait returned twice", "waiting", AUDIO, "        if (!IoSetCancelRoutine(irp, NULL)) continue;\n",
     "        IoSetCancelRoutine(irp, NULL);\n"),
    ("a cleanup that ends other programs' waits", "waiting", AUDIO,
     "        if (file && IoGetCurrentIrpStackLocation(irp)->FileObject != file) continue;\n", "        (void)file;\n"),
    ("a line left active by a program that ended", "waiting", AUDIO, "            streams[i].File = NULL;\n", "            if (1) break;\n"),
    ("a setting of another type used", "settings", POLICY, "found && type == 4 && ", "found && (type || 1) && "),
    ("a packet on its way back not counted", "handOff", PORT, "    if (kept->Played) bytes = kept->Header.DataUsed;\n", ""),
    ("a wait left behind by a file cleaned up", "waiting", AUDIO,
     "    if (cleaned(IoGetCurrentIrpStackLocation(irp)->FileObject)) status = STATUS_CANCELLED;\n    else if (known", "    if (known"),
    ("a stream of a file cleaned up", "waiting", AUDIO, "    if (cleaned(file)) return STATUS_CANCELLED;\n", ""),
    ("work beyond the budget forgotten", "budget", MIX, "    if (!budget) wakeDpc(m);\n", ""),
)


def function(source, name):
    start = re.search(r"^\w[^\n]*\b" + name + r"\([^;{}]*\)\s*\{", source, re.M)
    if not start:
        raise AssertionError("no function " + name)
    depth = 1
    for brace in re.finditer(r"[{}]", source[start.end():]):
        depth += 1 if brace[0] == "{" else -1
        if not depth:
            return source[start.start():start.end() + brace.end()] + "\n"
    raise AssertionError(name)


def text(path):
    return (SRC / path).read_text(encoding="ascii").replace("\r\n", "\n")


def build(cc, root, altered, test=None):
    port, pcint = altered.get(PORT) or text(PORT), text("host/pcint.h")
    header = ""
    for name in STRUCTS:
        header += re.search(r"typedef struct " + name + r" \{.*?\n\} " + name + ";\n", pcint, re.S)[0]
        if name == "PC_IRP":
            header += re.search(r"typedef struct \{\n    PVOID Tag;.*?\n\} PC_MAPPING;\n", pcint, re.S)[0]
    (root / "pcmix_types.h").write_text(header, encoding="ascii")
    bodies = [function(port, name) for name in FUNCTIONS]
    prototypes = "".join(re.sub(r"\s*\{$", ";\n", body[:body.index("{") + 1]) for body in bodies)
    (root / "pcmix_port.h").write_text(prototypes + "".join(bodies), encoding="ascii")
    (root / "pcmix.c").write_text(altered.get(MIX) or text(MIX), encoding="ascii")
    (root / "haudio.c").write_text(altered.get(AUDIO) or text(AUDIO), encoding="ascii")
    (root / "wkaudpol.h").write_text(altered.get(POLICY) or text(POLICY), encoding="ascii")
    (root / "wkmixio.h").write_text(text("include/wkmixio.h"), encoding="ascii")
    binary = root / "pcmix_test"
    done = subprocess.run(cc + ["-std=c99", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O1", "-g", "-DPCMIX_SOURCE=\"" + str(root / "pcmix.c") + "\"",
                                "-DHAUDIO_SOURCE=\"" + str(root / "haudio.c") + "\"",
                                "-I" + str(root), "-I" + str(SRC / "include"), "-I" + str(SRC / "host"), "-I" + str(SRC / "qa"),
                                "-Wno-unused-function", str(SRC / "qa/pcmix_test.c"), str(SRC / "mmdrv/wavepcm.c"),
                                str(SRC / "mmdrv/wkmix.c"), "-lm", "-o", str(binary)] + shlex.split(os.environ.get("PCMIX_FLAGS", "")),
                          text=True, capture_output=True)
    if done.returncode:
        raise AssertionError("pcmix_test does not compile: " + done.stderr[-3000:])
    try:
        run = subprocess.run([str(binary)] + ([test] if test else []), text=True, capture_output=True, timeout=120)
    except subprocess.TimeoutExpired:
        return -1, "timed out"
    return run.returncode, run.stdout + run.stderr


def changed(source, old, new):
    if source.count(old) != 1:
        raise AssertionError("not there once: " + old)
    return source.replace(old, new)


def selftest(keep_going=False, only=""):
    cc = shlex.split(os.environ.get("CC", "cc"))
    bad = caught = 0
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        code, output = build(cc, root, {})
        if code:
            raise AssertionError("control: pcmix_test failed on the unaltered sources: " + output[-3000:])
        sys.stdout.write(output)
        for label, name, path, old, new in ALTERATIONS:
            if only not in label:
                continue
            fault = None
            try:
                code, output = build(cc, root, {path: changed(text(path), old, new)}, name)
                # Alone: an assertion of its own or of the model kernel, or a crash on what was freed.
                if not (code < 0 and (any(" %s: Assertion" % n in output for n in (dict(levels="levelsSaved").get(name, name),) + MODEL) or code in (-11, -7))):
                    fault = "%s: exited %d, not failed in %s: %s" % (label, code, name, output[-600:])
            except AssertionError as error:
                fault = "%s: %s" % (label, error)
            if fault:
                if not keep_going:
                    raise AssertionError(fault)
                print("BAD " + fault)
                bad += 1
            else:
                caught += 1
    print("pcmix_test: %d alterations rejected" % caught)


if __name__ == "__main__":
    if sys.argv[1:2] == ["all"]:
        selftest(True, sys.argv[2] if len(sys.argv) > 2 else "")
    elif sys.argv[1:] == ["selftest"]:
        selftest()
    else:
        raise SystemExit(__doc__)
