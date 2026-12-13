"""The Win16 NetDi callback (qa/wkn6adopt16.c) checks which stack to use.

It runs on its caller's 16-bit stack: SETUPX and NETDI under Device Manager,
the Network control panel, a 32-bit caller's thunk or a small Win16 program
(the removal reading's E0CM16 has 8 KB). DefNdiProc's default install and
removal, and the NetDi messages they send back to the callback, run above
whatever the callback keeps live across DefNdiProc. So:

- the export samples SP and pStackTop at entry, then passes messages
  other than install and removal straight to DefNdiProc;
- install and removal check room before allocation and the version query,
  then use the saved entry sample for the Me guard and caller probe;
- only the exported WkN6AdoptNdi calls DefNdiProc, and it calls it on the
  caller's stack;
- runStep calls the preparing and finishing steps on the caller's stack
  on Me and on a private stack on 98 SE, returning before DefNdiProc;
- no function declares a buffer, an OFSTRUCT or a request on the stack; they
  live in one global block per call (the Work structure), passed down
  explicitly (a Win16 DLL's data is shared by every task);
- stage tracing is opt-in (trace() returns at once unless enabled) and the
  removal still traces each external step before it is taken.

"selftest" checks the source and runs the listing checks on built-in
examples. "frames <wkn6adopt16.obj or wdis listing>" measures the compiled
callback and its call chains on both paths. The build runs it on the object it links.

python3 qa/wkn6adopt16_stack_test.py selftest
python3 qa/wkn6adopt16_stack_test.py frames build/wkn6adopt16.obj [path of wdis]
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parent / "wkn6adopt16.c"
EXPORT = "WKN6ADOPTNDI"
DEFAULT = "DEFNDIPROC"
# Bytes live on the caller's stack across DefNdiProc: the export's 10 bytes of
# arguments and 4-byte far return address, then its saved registers and locals.
EXPORT_LIMIT = 32
TRAMPOLINE = "runStep_"
ALLOC_STACK = "allocStack_"
SWITCH_TO = "SWITCHSTACKTO"
SWITCH_BACK = "SWITCHSTACKBACK"
STEPS = ("prepare_", "beginRemove_", "endRemove_", "beginInstall_", "commitInstall_", "endUndo_")
REPORT = "probeReport_"
# Trampoline entry through the far call to SwitchStackTo, in addition to the
# export frame. Include the near return, saved words, and all API arguments.
TRAMPOLINE_LIMIT = 24
CALLER_LIMIT = 128
# Bound our compiled chain, including the probe, to 1/64 of the 32 KB
# test caller's stack. The listings cannot bound Windows or thunk code.
ME_CALLER_LIMIT = 512
PRIVATE_SIZE = 0x8000
STACK_FLOOR = 0x210
STACK_BOTTOM = STACK_FLOOR + PRIVATE_SIZE
# On 98 SE the helper call used 13584 bytes at install and 11868 at removal.
# Reserve 20 KB for system code beyond the compiled chain, over 50 percent
# above the deeper measured call.
PRIVATE_MARGIN = 0x5000
# SwitchStackTo puts a zero word and the copied step address on the stack.
PRIVATE_FRAME = 4

LOCAL = re.compile(r"^\s*(?:static\s+)?(?:const\s+)?(?:OFSTRUCT|WkN6Request|Work)\s+\w+\s*[;,=\[]"
                   r"|^\s*(?:static\s+)?(?:const\s+)?(?:unsigned\s+)?(?:char|BYTE|WORD|UINT|DWORD|int|LONG)"
                   r"\s+[^;=()]*?\w+\s*\[\s*\d+\s*\]")
EXPORT_HEAD = "RETERR FAR PASCAL __loadds WkN6AdoptNdi("
PASS = "if (message != NDI_INSTALL && message != NDI_REMOVE) return DefNdiProc(ndi, message, wp, lp);"
ENTRY_SAMPLE = "WORD entry = stackSP();"
TOP_SAMPLE = "WORD top = stackTop();"
VERSION_GUARD = ("if (top >= WK_N6_STACK_TOP_MIN && top < entry &&\n"
                 "            !wkN6CallerHasRoom(entry, top, WK_N6_VERSION_ROOM_MIN)) return ERR_NDI_LOW_MEM;")
ME_GUARD = "if (work->callerStack && !wkN6CallerHasRoom(work->entrySP, work->entryTop, WK_N6_CALLER_ROOM_MIN))"
CALLER_PROBE = "PROBE_START(work, &ndi, work->entrySP, work->entryTop);"


def problems(text):
    found = []
    depth = 0
    in_type = False
    for number, line in enumerate(text.splitlines(), 1):
        if re.match(r"\s*typedef struct\b", line):
            in_type = True
        if depth > 0 and not in_type and LOCAL.search(line):
            found.append("line %d: stack buffer: %s" % (number, line.strip()))
        depth += line.count("{") - line.count("}")
        if in_type and depth == 0 and "}" in line:
            in_type = False
    if EXPORT_HEAD not in text:
        return found + ["the exported callback is missing"]
    head, export = text.split(EXPORT_HEAD, 1)
    if "DefNdiProc(" in re.sub(r"(?m)^#define .*$", "", head):
        found.append("DefNdiProc is called outside WkN6AdoptNdi: that frame stays live under the default handler")
    at = export.find(PASS)
    first = min((i for i in (export.find("GlobalAlloc"), export.find("PROBE_"), export.find("runStep(")) if i >= 0),
                default=-1)
    if at < 0 or (first >= 0 and at > first):
        found.append("other NetDi messages do not go straight to DefNdiProc")
    ordered = (ENTRY_SAMPLE, PASS, TOP_SAMPLE, VERSION_GUARD, "GlobalAlloc(",
               "work->entrySP = entry;", "work->entryTop = top;", "isWindowsMe(work)", ME_GUARD, CALLER_PROBE)
    positions = [export.find(marker) for marker in ordered]
    if -1 in positions or positions != sorted(positions):
        found.append("entry sample, version guard, Me guard or probe is missing or out of order")
    removal = text[text.find("static int __near beginRemove("):text.find("static int __near endRemove(")]
    for call, stage in (("invoke(work, WK_N6_CAPTURE)", '"capture call"'),
                        ("return STEP_CAPTURED;", '"default call"')):
        at = removal.find(call)
        if at < 0 or stage not in removal[max(0, at - 160):at]:
            found.append("removal step not traced before it is taken: " + call)
    # The Network panel commit (no selected driver) keeps an adoption on
    # every caller, RUNDLL32 included: its keep-path comes before the caller
    # gate and the "still adopted" refusal, and before the deferred commit.
    # A released key's removal needs no helper call.
    for start, end, first, then, what in (
            ("static int __near beginInstall(", "static int __near commitInstall(",
             "return beginReinstall(work);", "route(work);", "keep-path before the caller gate"),
            ("static int __near commitInstall(", "static int __near endUndo(",
             "return endReinstall(work);", "if (work->deferred)", "keep-path before the deferred commit"),
            ("static int __near beginRemove(", "static int __near endRemove(",
             "if (keyState(work, request->instance) == KEY_CLEAN)", "openHelper(work)", "released removal before the helper")):
        body = text[text.find(start):text.find(end)]
        a, b = body.find(first), body.find(then)
        if a < 0 or b < 0 or a > b:
            found.append("order lost: " + what)
    # After a deferral nothing enters the helper again, FREELIBRARY32W
    # included (retry98-g13: KERNEL32's stack fault on a thunk down from the
    # private stack's flat alias): each deferred block drops the helper and
    # neither invokes nor closes it.
    for start, end in (("static int __near beginInstall(", "static int __near commitInstall("),
                       ("static int __near beginRemove(", "static int __near endRemove(")):
        body = text[text.find(start):text.find(end)]
        at = body.find("if (work->deferred) {")
        block = body[at:body.find("\n    }", at)] if at >= 0 else ""
        if "dropHelper(work);" not in block or "invoke(" in block or "closeHelper(" in block:
            found.append("a deferred block can enter the helper: " + start)
    # The deferred install refuses only on positive evidence of an adoption
    # (a fresh Me key already links to its Net number when the call comes).
    install = text[text.find("static int __near beginInstall("):text.find("static int __near commitInstall(")]
    guard = install.find("if (state == KEY_ADOPTED) {")
    block = install[guard:install.find("\n            }", guard)] if guard >= 0 else ""
    if not all(s in block for s in ('"still adopted: release first"', "work->result = ERR_NDI_ERROR;",
                                    "return STEP_DONE;")):
        found.append("the deferred install refuses without positive evidence of an adoption")
    trace = text[text.find("static void trace("):]
    trace = trace[:trace.find("\n}")]
    if "if (!work->tracing) return;" not in trace:
        found.append("tracing is not opt-in")
    if re.search(r"^static\s+Work\s+FAR\s*\*", text, re.M):
        found.append("a module-static Work pointer: DLL data is shared by every task")
    for step in STEPS + (REPORT,):
        name = step[:-1]
        if not re.search(r"\brunStep\(work, " + name + r"\)", text):
            found.append(name + " is missing from the trampoline calls")
    return found


INSTRUCTION = re.compile(r"^([0-9A-F]{4})\s+((?:[0-9A-F]{2}[ \t])+)\s*(\S+)\s*(.*?)\s*$")
LABEL = re.compile(r"^([0-9A-F]{4})\s+([A-Za-z_$][\w$@?]*):\s*$")


def functions(listing):
    """{name: [(bytes, mnemonic, operands)]} for each routine of a wdis listing."""
    result, current = {}, None
    for line in listing.splitlines():
        label = LABEL.match(line)
        if label:
            name = label.group(2)
            if not name.startswith("L$"):
                current = result.setdefault(name, [])
            continue
        if line.startswith("Segment:") and "_TEXT" not in line:
            current = None
        match = INSTRUCTION.match(line)
        if match and current is not None:
            current.append((match.group(2).split(), match.group(3).lower(), match.group(4).replace("\t", " ")))
    return result


def pushed(code, mnemonic, operands):
    return 4 if mnemonic == "pushd" or "dword" in operands or code[0] == "66" else 2


PROLOGUE_MOVES = re.compile(r"(bp,sp|ax,DGROUP\S*|ds,ax|bp)$")


def prologue(body):
    """(bytes, index): what a routine's prologue pushes and reserves, up to its
    sub sp (later pushes are arguments) or its first other instruction."""
    size = 0
    for index, (code, mnemonic, operands) in enumerate(body):
        if mnemonic in ("push", "pushd"):
            size += pushed(code, mnemonic, operands)
        elif mnemonic == "pop":
            size = max(0, size - 2)
        elif mnemonic == "sub" and operands.startswith("sp,"):
            return size + int(operands.split(",")[1], 0), index + 1
        elif mnemonic == "enter":
            return size + 2 + int(operands.split(",")[0], 0), index + 1
        elif mnemonic != "nop" and not (mnemonic in ("mov", "inc", "dec") and PROLOGUE_MOVES.match(operands)):
            return size, index
    return size, len(body)


def frame(body):
    return prologue(body)[0]


def linkage(name, body):
    """Return address and arguments the caller pushed: far (retf N) or near."""
    for code, mnemonic, operands in body:
        if mnemonic == "retf":
            return 4 + (int(operands, 0) if operands else 0)
    return 2


def calls(body):
    """(target, bytes pushed since the last call, far) for every call of a routine.
    The scan is linear and does not reset at jumps, so a push on one branch also
    counts on the next. Watcom pushes a call's arguments straight before it."""
    out, outstanding = [], 0
    for code, mnemonic, operands in body[prologue(body)[1]:]:
        if mnemonic in ("push", "pushd"):
            outstanding += pushed(code, mnemonic, operands)
        elif mnemonic == "pop":
            outstanding = max(0, outstanding - 2)
        elif mnemonic == "sub" and operands.startswith("sp,"):
            outstanding += int(operands.split(",")[1], 0)
        elif mnemonic == "call":
            out.append((operands.split()[-1], outstanding, code[0] == "9A" or "dword ptr" in operands))
            outstanding = 0
        elif mnemonic in ("ret", "retf"):
            outstanding = 0
    return out


def trampoline_frames(body):
    # Me calls the near step in BX. The private path calls it through
    # the copied BP slot between the two far switch calls.
    instructions = [(mnemonic, operands) for _, mnemonic, operands in body]
    if ("call", SWITCH_TO) not in instructions:
        raise ValueError("expected the switchAndCall pragma body inlined in runStep_")
    frame_start = instructions.index(("push", "bp"))
    switch = (
        ("push", "bp"), ("mov", "bp,sp"), ("push", "bx"), ("push", "bx"),
        ("push", "dx"), ("push", "cx"), ("push", "ax"), ("call", SWITCH_TO),
        ("mov", "ax,si"), ("mov", "dx,di"), ("call", "word ptr -0x4[bp]"),
        ("mov", "si,ax"), ("call", SWITCH_BACK), ("mov", "ax,si"),
        ("mov", "sp,bp"), ("pop", "bp"),
    )
    if tuple(instructions[frame_start:frame_start + len(switch)]) != switch:
        raise ValueError("runStep does not switch around the near step call with the expected BP frame")
    sites = calls(body)
    if [(target, far) for target, _, far in sites] != [
            ("bx", False), (SWITCH_TO, True), ("-0x4[bp]", False), (SWITCH_BACK, True)]:
        raise ValueError("runStep must have one near direct-path call and the near call between far switches")
    direct_call = instructions.index(("call", "bx"))
    # The zero flag branches past the direct call and its jump. The jump
    # after the direct call skips the entire private path to the epilogue.
    epilogue = frame_start + len(switch)
    private_bytes = sum(len(code) for code, _, _ in body[direct_call + 2:epilogue])
    if (direct_call + 2 >= frame_start or
            body[direct_call - 1][:2] != (["74", "04"], "je") or
            body[direct_call + 1][:2] != (["EB", "%02X" % private_bytes], "jmp")):
        raise ValueError("runStep must branch around the direct call or skip the private stack switch")
    bounds = dict(operands.split(",", 1) for mnemonic, operands in instructions[:frame_start]
                  if mnemonic == "mov" and operands.startswith(("ax,", "cx,")))
    for register, expected, name in (("cx", STACK_BOTTOM, "SP (STACK_BOTTOM)"),
                                     ("ax", STACK_FLOOR, "top (STACK_FLOOR)")):
        value = bounds.get(register, "")
        if not re.fullmatch(r"0x[0-9a-f]+", value) or int(value, 16) != expected:
            raise ValueError("runStep must pass %s = %#x to SwitchStackTo" % (name, expected))
    entry = linkage(TRAMPOLINE, body) + frame(body)
    return entry + sites[1][1] + 4, entry + sites[0][1] + 2


def check_stack_allocation(body):
    # Watcom pushes Pascal GlobalAlloc(flags, size) as flags, size high, size low.
    sites = [index for index, (code, mnemonic, operands) in enumerate(body)
             if code[0] == "9A" and mnemonic == "call" and operands == "GLOBALALLOC"]
    if len(sites) != 1 or sites[0] < 3:
        raise ValueError("allocStack must contain one far GlobalAlloc call with three argument words")
    index = sites[0]
    args = body[index - 3:index]
    if any(mnemonic != "push" or not re.fullmatch(r"0x[0-9a-f]{1,4}", operands)
           for _, mnemonic, operands in args):
        raise ValueError("allocStack must push three immediate words before GlobalAlloc")
    size = (int(args[1][2], 16) << 16) | int(args[2][2], 16)
    if size < STACK_BOTTOM + 2:
        raise ValueError("allocStack passes %#x bytes to GlobalAlloc (minimum %#x)" % (size, STACK_BOTTOM + 2))
    if size > 0x10000:
        raise ValueError("allocStack passes %#x bytes to GlobalAlloc (maximum 0x10000)" % size)


def measure(listing):
    routines = functions(listing)
    if EXPORT not in routines or linkage(EXPORT, routines[EXPORT]) != 14:
        raise ValueError("no %s routine with the expected far return in the listing" % EXPORT)
    steps = STEPS + ((REPORT,) if REPORT in routines else ())
    missing = set(steps + (TRAMPOLINE, ALLOC_STACK)) - routines.keys()
    if missing:
        raise ValueError("missing routine(s): " + ", ".join(sorted(missing)))
    trampoline, direct = trampoline_frames(routines[TRAMPOLINE])
    check_stack_allocation(routines[ALLOC_STACK])
    found = []
    dispatches = {operands.removeprefix("bx,offset ")
                  for _, mnemonic, operands in routines[EXPORT]
                  if mnemonic == "mov" and operands.startswith("bx,offset ")}
    for step in steps:
        if step not in dispatches:
            found.append(step + " is absent from the export's trampoline dispatch")
        if linkage(step, routines[step]) != 2:
            found.append(step + " must return near to the trampoline")
    for name, body in routines.items():
        for target, args, _ in calls(body):
            if target == DEFAULT and name != EXPORT:
                found.append("%s calls DefNdiProc outside the export" % name)
            elif target == DEFAULT and args != 10:
                found.append("the export pushes %d bytes for a DefNdiProc call (10 expected)" % args)
            if target in (SWITCH_TO, SWITCH_BACK) and name != TRAMPOLINE:
                found.append(name + " switches stacks outside runStep")
            if target in steps:
                found.append("%s calls %s directly instead of through runStep" % (name, target))
            if target == TRAMPOLINE and name != EXPORT:
                found.append(name + " calls runStep outside the export")
        # Stack reserved after the prologue would not be counted in the frame.
        if any(mnemonic == "enter" or (mnemonic == "sub" and operands.startswith("sp,"))
               for _, mnemonic, operands in body[prologue(body)[1]:]):
            found.append("%s reserves stack after its prologue" % name)

    memo = {}

    def depth(name, me=False, stack=()):
        if (name, me) in memo:
            return memo[name, me]
        if name in stack:
            raise ValueError("recursive call chain through " + name)
        body = routines[name]
        deepest = 0
        for target, args, far in calls(body):
            if target == TRAMPOLINE:
                below = direct + max(depth(step) for step in steps) if me else trampoline
            elif target in routines:
                below = (4 if far else 2) + depth(target, me, stack + (name,))
            else:
                below = 4 if far else 2
            deepest = max(deepest, args + below)
        memo[name, me] = frame(body) + deepest
        return memo[name, me]

    export = linkage(EXPORT, routines[EXPORT]) + frame(routines[EXPORT])
    caller = linkage(EXPORT, routines[EXPORT]) + depth(EXPORT)
    me_caller = linkage(EXPORT, routines[EXPORT]) + depth(EXPORT, me=True)
    private = PRIVATE_FRAME + 2 + max(depth(step) for step in steps)
    if export > EXPORT_LIMIT:
        found.append("the export keeps %d bytes across DefNdiProc (limit %d)" % (export, EXPORT_LIMIT))
    if trampoline > TRAMPOLINE_LIMIT:
        found.append("runStep uses %d caller-stack bytes (limit %d)" % (trampoline, TRAMPOLINE_LIMIT))
    if caller > CALLER_LIMIT:
        found.append("the caller-stack chain uses %d bytes (limit %d)" % (caller, CALLER_LIMIT))
    if me_caller > ME_CALLER_LIMIT:
        found.append("the Me caller-stack chain uses %d bytes (limit %d)" % (me_caller, ME_CALLER_LIMIT))
    if private > PRIVATE_SIZE - PRIVATE_MARGIN:
        found.append("the private-stack chain uses %d bytes (limit %d)" % (private, PRIVATE_SIZE - PRIVATE_MARGIN))
    return export, caller, me_caller, trampoline, private, found


EXAMPLE = """\
Segment: x_TEXT BYTE USE16 00000080 bytes
0000\t\t\t\tprepare_:
0000  55\t\t\t\tpush\t\tbp
0001  89 E5\t\t\t\tmov\t\tbp,sp
0003  56\t\t\t\tpush\t\tsi
0004  81 EC 10 00\t\t\tsub\t\tsp,0x0010
0008  1E\t\t\t\tpush\t\tds
0009  6A 00\t\t\t\tpush\t\t0x0000
000B  9A 00 00 00 00\t\tcall\t\tGETWINDOWSDIRECTORY
0010  5E\t\t\t\tpop\t\tsi
0011  5D\t\t\t\tpop\t\tbp
0012  C3\t\t\t\tret
0013\t\t\t\tWKN6ADOPTNDI:
0013  55\t\t\t\tpush\t\tbp
0014  89 E5\t\t\t\tmov\t\tbp,sp
0016  1E\t\t\t\tpush\t\tds
0017  B8 00 00\t\t\tmov\t\tax,DGROUP:CONST
001A  8E D8\t\t\t\tmov\t\tds,ax
001C  56\t\t\t\tpush\t\tsi
001D  83 EC 08\t\t\tsub\t\tsp,0x0008
001F  BB 00 00\t\t\tmov\t\tbx,offset prepare_
0020  E8 00 00\t\t\tcall\t\trunStep_
0023  FF 76 0E\t\t\tpush\t\tword ptr 0xe[bp]
0026  66 FF 76 08\t\tpush\t\tdword ptr 0x8[bp]
0027  6A 07\t\t\t\tpush\t\t0x0007
0029  FF 76 06\t\t\tpush\t\tword ptr 0x6[bp]
002A  9A 00 00 00 00\t\tcall\t\tDEFNDIPROC
002F  CA 0A 00\t\t\tretf\t\t0x000a
0032				runStep_:
0032  51				push		cx
0033  56				push		si
0034  57				push		di
0035  83 FF 00				cmp		di,0x0000
0038  74 04				je		L$1
003A  FF D3				call		bx
003C  EB 26				jmp		L$2
003E				L$1:
003E  B8 10 02				mov		ax,0x0210
0041  B9 10 82				mov		cx,0x8210
0044  55				push		bp
0045  8B EC				mov		bp,sp
0047  53				push		bx
0048  53				push		bx
0049  52				push		dx
004A  51				push		cx
004B  50				push		ax
004C  9A 00 00 00 00			call		SWITCHSTACKTO
0051  8B C6				mov		ax,si
0053  8B D7				mov		dx,di
0055  FF 56 FC				call		word ptr -0x4[bp]
0058  8B F0				mov		si,ax
005A  9A 00 00 00 00			call		SWITCHSTACKBACK
005F  8B C6				mov		ax,si
0061  8B E5				mov		sp,bp
0063  5D				pop		bp
0064				L$2:
0064  5F				pop		di
0065  5E				pop		si
0066  59				pop		cx
0067  C3				ret
0068				allocStack_:
0068  89 C6				mov		si,ax
006A  6A 40				push		0x0040
006C  6A 00				push		0x0000
006E  68 12 82				push		0x8212
0071  9A 00 00 00 00			call		GLOBALALLOC
0076  C3				ret
"""

# The remaining steps share the same dispatcher and need no body here.
for offset, example_step in enumerate(STEPS[1:], 0x77):
    EXAMPLE = EXAMPLE.replace("0020  E8", f"0020  BB 00 00\tmov\tbx,offset {example_step}\n0020  E8")
    EXAMPLE += f"{offset:04X}\t{example_step}:\n{offset:04X}  C3\tret\n"


def selftest():
    text = SOURCE.read_text(encoding="latin-1")
    failures = problems(text)
    altered = {
        "a stack path buffer": text.replace("    UINT length;\n", "    char path[260];\n    UINT length;\n", 1)
        .replace("    UINT length;\r\n", "    char path[260];\r\n    UINT length;\r\n", 1),
        "a nested stack path buffer": text.replace("    UINT length;", "    {\n        char path[260];\n    }\n"
                                                           "    UINT length;", 1),
        "an OFSTRUCT on the stack": text.replace("    HFILE file;", "    OFSTRUCT open;\n    HFILE file;", 1),
        "the default removal untraced": text.replace('    trace(work, "default call", 0);', "", 1),
        "a shared block pointer": text.replace("static void trace(", "static Work FAR *current;\nstatic void trace(", 1),
        "DefNdiProc under a step": text.replace("    trace(work, \"undo\", work->undo);",
                                                "    trace(work, \"undo\", DefNdiProc(work->ndi, NDI_REMOVE, 0, 0));", 1),
        "other messages prepared first": text.replace(PASS, "", 1)
        .replace(CALLER_PROBE, CALLER_PROBE + "\n    " + PASS, 1),
        "entry sampled after allocation": text.replace(ENTRY_SAMPLE, "", 1)
        .replace("work->entrySP = entry;", ENTRY_SAMPLE + "\n        work->entrySP = entry;", 1),
        "top sampled before pass-through": text.replace(TOP_SAMPLE, "", 1)
        .replace(PASS, TOP_SAMPLE + "\n    " + PASS, 1),
        "preflight rejects an unreadable top": text.replace(VERSION_GUARD,
            "if (!wkN6CallerHasRoom(entry, top, WK_N6_VERSION_ROOM_MIN)) return ERR_NDI_LOW_MEM;", 1),
        "registry read before preflight": text.replace(VERSION_GUARD, "", 1)
        .replace("work->callerStack = isWindowsMe(work);",
                 "work->callerStack = isWindowsMe(work);\n    " + VERSION_GUARD, 1),
        "Me guard resamples the caller stack": text.replace(ME_GUARD,
            ME_GUARD.replace("work->entrySP, work->entryTop", "stackSP(), stackTop()"), 1),
        "caller probe resamples entry": text.replace(CALLER_PROBE,
            CALLER_PROBE.replace("work->entrySP", "stackSP()"), 1),
        "tracing always on": text.replace("    if (!work->tracing) return;", "", 1),
        "caller gate before the keep-path": text.replace("    if (!info || !info->lpSelectedDriver) {",
            "    route(work);\n    if (!info || !info->lpSelectedDriver) {", 1),
        "deferred commit before the keep-path": text.replace("    if (work->reinstall) return endReinstall(work);",
            "    if (work->deferred) return STEP_DONE;\n    if (work->reinstall) return endReinstall(work);", 1),
        "helper closed after a deferral": text.replace("        dropHelper(work);", "        closeHelper(work);", 1),
        "helper invoked after a deferred removal": text.replace(
            "        traceText(work, \"still adopted: release first\", work->request.instance);",
            "        invoke(work, WK_N6_CAPTURE);", 1),
        "refusal without positive evidence": text.replace("            if (state == KEY_ADOPTED) {",
            "            if (state != KEY_CLEAN) {", 1),
        "refusal outside the evidence guard": text.replace(
            "                work->result = ERR_NDI_ERROR;\n                return STEP_DONE;\n            }\n",
            "            }\n            work->result = ERR_NDI_ERROR;\n            return STEP_DONE;\n", 1)
        .replace(
            "                work->result = ERR_NDI_ERROR;\r\n                return STEP_DONE;\r\n            }\r\n",
            "            }\r\n            work->result = ERR_NDI_ERROR;\r\n            return STEP_DONE;\r\n", 1),
        "helper before the released check": text.replace("    if (keyState(work, request->instance) == KEY_CLEAN) {",
            "    openHelper(work);\n    if (keyState(work, request->instance) == KEY_CLEAN) {", 1),
    }
    for name, changed in altered.items():
        if changed == text:
            failures.append("alteration did not apply: " + name)
        elif not problems(changed):
            failures.append("altered copy not caught: " + name)
    measured = measure(EXAMPLE)
    # Export 28, plus trampoline 24. The private chain starts with four
    # switch bytes, near return 2, step frame 20, arguments 4, far return 4.
    # The Me chain adds the direct trampoline (10) and step depth (28).
    if measured != (28, 52, 66, 24, 34, []):
        failures.append("example listing measured %r" % (measured,))
    # Give runStep a complete call and return path, and move the switch body
    # to a callable routine after the other routines.
    switch_start = EXAMPLE.index("0044  55")
    switch_end = EXAMPLE.index("0064\t")
    switch_body = re.sub(r"(?m)^[0-9A-F]{4}",
                         lambda match: "%04X" % (int(match[0], 16) + 0x80 - 0x44),
                         EXAMPLE[switch_start:switch_end])
    out_of_line = (
        EXAMPLE[:switch_start].replace("EB 26", "EB 09") + "0044  E8 39 00\tcall\tswitchAndCall_\n"
        "0047\tL$2:\n0047  5F\tpop\tdi\n0048  5E\tpop\tsi\n0049  59\tpop\tcx\n004A  C3\tret\n"
        + EXAMPLE[EXAMPLE.index("0068\t"):]
        + "0080\tswitchAndCall_:\n" + switch_body + "00A0  C3\tret\n"
    )
    examples = {
        "DefNdiProc on the private stack": (
            EXAMPLE.replace("GETWINDOWSDIRECTORY", DEFAULT),
            "prepare_ calls DefNdiProc outside the export"),
        "a step called directly": (
            EXAMPLE.replace("call\t\trunStep_", "call\t\tprepare_", 1),
            "WKN6ADOPTNDI calls prepare_ directly instead of through runStep"),
        "wrong SP": (
            EXAMPLE.replace("B9 10 82", "B9 12 82").replace("cx,0x8210", "cx,0x8212"),
            "runStep must pass SP (STACK_BOTTOM) = 0x8210 to SwitchStackTo"),
        "wrong top": (
            EXAMPLE.replace("B8 10 02", "B8 12 02").replace("ax,0x0210", "ax,0x0212"),
            "runStep must pass top (STACK_FLOOR) = 0x210 to SwitchStackTo"),
        "shifted stack bounds": (
            EXAMPLE.replace("B8 10 02", "B8 12 02").replace("ax,0x0210", "ax,0x0212")
            .replace("B9 10 82", "B9 12 82").replace("cx,0x8210", "cx,0x8212"),
            "runStep must pass SP (STACK_BOTTOM) = 0x8210 to SwitchStackTo"),
        "an undersized stack allocation": (
            EXAMPLE.replace("68 12 82\t\t\t\tpush\t\t0x8212", "68 10 82\t\t\t\tpush\t\t0x8210"),
            "allocStack passes 0x8210 bytes to GlobalAlloc (minimum 0x8212)"),
        "an allocation spanning selectors": (
            EXAMPLE.replace("6A 00\t\t\t\tpush\t\t0x0000", "6A 01\t\t\t\tpush\t\t0x0001"),
            "allocStack passes 0x18212 bytes to GlobalAlloc (maximum 0x10000)"),
        "an out-of-line switchAndCall": (
            out_of_line, "expected the switchAndCall pragma body inlined in runStep_"),
        "a large trampoline frame": (
            EXAMPLE.replace("0032  51", "0031  53\tpush\tbx\n0032  51"),
            "runStep uses 26 caller-stack bytes (limit 24)"),
        "a large export frame": (
            EXAMPLE.replace("001D  83 EC 08\t\t\tsub\t\tsp,0x0008",
                            "001D  83 EC 08\t\t\tsub\t\tsp,0x0040"),
            "the export keeps 84 bytes across DefNdiProc (limit 32)"),
        "extra bytes pushed before DefNdiProc": (
            EXAMPLE.replace("0023  FF 76 0E", "0022  56\t\t\t\tpush\t\tsi\n0023  FF 76 0E"),
            "the export pushes 12 bytes for a DefNdiProc call (10 expected)"),
        "stack reserved after the prologue": (
            EXAMPLE.replace("0020  E8 00 00", "001F  83 EC 10\t\t\tsub\t\tsp,0x0010\n0020  E8 00 00"),
            "WKN6ADOPTNDI reserves stack after its prologue"),
        "a deep private chain": (
            EXAMPLE.replace("0004  81 EC 10 00\t\t\tsub\t\tsp,0x0010",
                            "0004  81 EC 00 30\t\t\tsub\t\tsp,0x3000"),
            "the private-stack chain uses 12306 bytes (limit 12288)"),
        "a deep Me caller chain": (
            EXAMPLE.replace("sub\t\tsp,0x0010", "sub\t\tsp,0x0200", 1),
            "the Me caller-stack chain uses 562 bytes (limit 512)"),
        "a missing Me direct call": (
            EXAMPLE.replace("call\t\tbx", "mov\t\tax,bx", 1),
            "runStep must have one near direct-path call and the near call between far switches"),
        "fallthrough after the Me direct call": (
            EXAMPLE.replace("EB 26\t\t\t\tjmp", "EB 00\t\t\t\tjmp", 1),
            "runStep must branch around the direct call or skip the private stack switch"),
        "an unparsed listing": (
            "\n".join(line for line in EXAMPLE.splitlines() if LABEL.match(line)),
            "no WKN6ADOPTNDI routine with the expected far return in the listing"),
    }
    for name, (changed, expected) in examples.items():
        if changed == EXAMPLE:
            failures.append("example alteration did not apply: " + name)
            continue
        try:
            found = measure(changed)[-1]
        except ValueError as error:
            found = [str(error)]
        if expected not in found:
            failures.append("example %s: expected %r, got %r" % (name, expected, found))
    for failure in failures:
        print("FAIL: " + failure)
    if failures:
        return 1
    print("wkn6adopt16 stack: no stack buffers, only the export calls DefNdiProc, tracing opt-in, "
          "%d altered copies and %d altered listings caught" % (len(altered), len(examples)))
    return 0


def frames(path, tool=None):
    path = Path(path)
    if path.suffix.lower() == ".obj":
        tool = tool or shutil.which("wdis") or shutil.which("wdis.exe")
        if not tool:
            print("FAIL: wdis not found for " + str(path))
            return 1
        listing = subprocess.run([tool, str(path)], check=True, capture_output=True).stdout.decode("latin-1")
    else:
        listing = path.read_text(encoding="latin-1")
    try:
        export, caller, me_caller, trampoline, private, found = measure(listing)
    except ValueError as error:
        print("FAIL: " + str(error))
        return 1
    for failure in found:
        print("FAIL: " + failure)
    print("wkn6adopt16 frames: export %d/%d across DefNdiProc, 98 SE caller chain %d/%d, "
          "Me caller chain %d/%d, "
          "trampoline on caller %d/%d, private chain %d/%d with %d bytes reserved for system code"
          % (export, EXPORT_LIMIT, caller, CALLER_LIMIT, me_caller, ME_CALLER_LIMIT, trampoline, TRAMPOLINE_LIMIT,
             private, PRIVATE_SIZE - PRIVATE_MARGIN, PRIVATE_MARGIN))
    return 1 if found else 0


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.exit(selftest())
    if len(sys.argv) in (3, 4) and sys.argv[1] == "frames":
        sys.exit(frames(*sys.argv[2:]))
    sys.exit(2)
