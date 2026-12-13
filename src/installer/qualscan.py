"""The qualification output scan (record 0050, AVStream step 6).

Qualification images print qualification-only text through the trace routines
of kernel/ks_avstream_trace.h alone, which tag every line ("[QTRACE] "), so a
release reading can refuse a qualification image's log by the tag. This scan
checks for qualification-only uses of the listed output routines:
for every compile of a qualification build that takes the qualification
defines (the build's own record of the compiles, build_msvc.py), MSVC 6.0
preprocesses the source with the exact command line once without the
qualification defines and once with each of the sixteen sets of fixtures; the
uses of the release output routines (OUTPUT_ROUTINES) in each expansion are
found across line breaks (a callee and its "(" may stand on different lines,
a callee may be parenthesized, a member call ->Log counts) and compared as
complete expressions: file, line, receiver, routine and argument tokens. A use
that only a qualification expansion holds, a preprocessing failure, an empty
inventory, a missing source or a #line directive written in a scanned file
(which would make the line markers untrustworthy) stops the build. The only
uses not compared are the port writes inside the tagged trace implementation
itself
(WkAvsTraceRecord in kernel/ks_avstream_trace.h) and the primitives' own
definitions in kernel/wkcc.h, both found by the physical source file and its
line range, not by the name a #line directive gives, and the record's write
only when its port argument is 0xe9.

The scan is a tripwire for honest mistakes, not a proof against deliberate
disguise: a release routine reached through a function-pointer variable of
another name (out = DbgPrint; out("...")) is seen only where the routine's
name is taken, and a routine missing from OUTPUT_ROUTINES is not seen at all.
The guarantees that hold regardless are the release images' hashes (the
release build is the same with or without this work) and the judge refusing
any tagged line in a release reading (src/qa/ks_file_read.py).

  qualscan.py selftest

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import sys
import zlib

QUAL_DEFINES = ("WK_AVS_QUALIFICATION", "WK_AVS_QEMU_TRACE")
FIXTURES = ("WK_AVS_QEMU_UHCI", "WK_AVS_QEMU_WPP", "WK_AVS_QEMU_MAP98", "WK_AVS_QEMU_KS_START")
# Every routine that prints release text or writes a port, one table: the kernel's and the VMM's
# debug output, the tree's wrappers that reach port 0xe9 or a release log (found by searching the
# sources for 0xe9 writes and for the log routines' callers), and the port primitives. The scan
# grows it further from the expansions themselves: every function whose body uses a routine of
# the table, callers of callers, until it stops growing (derive_routines).
OUTPUT_ROUTINES = (
    "DbgPrint", "DbgPrintEx", "vDbgPrintEx", "KdPrint", "KdPrintEx", "Out_Debug_String",     # kernel and VMM
    "Log",                       # the 98-family bridge's log (WK_AVS_9X_API, ->Log), WkW120Debug behind it
    "WkW120Debug", "WkW120RefusalOnce", "wkLog", "wkLogWrite", "wkDebugHex", "wkN51Log",     # WKW120.VXD
    "wkPortClsFailure", "wkFeCriticalMismatch", "wkN51ReportDevNodes",
    "WkPlatDebug", "WkPlatPortWrite", "WkCmTraceLog", "debugText", "routeText", "routeStatus", "routeName",
    "WkCcOutByte", "WkCcOutWord", "WkCcOutDword",                                             # wkcc.h
    "WRITE_PORT_UCHAR", "WRITE_PORT_USHORT", "WRITE_PORT_ULONG", "_outp", "_outpw", "_outpd",
)
TRACE_HEADER = os.path.join("kernel", "ks_avstream_trace.h")
TRACE_RECORD = "static __inline void WkAvsTraceRecord("
WKCC = os.path.join("kernel", "wkcc.h")
WKCC_PRIMITIVE = re.compile(r"^static __inline(?:__)? void (WkCcOut(?:Byte|Word|Dword))\(unsigned short port")


def variants():
    """The release define set (none) and the sixteen qualification sets."""
    out = [()]
    for bits in range(1 << len(FIXTURES)):
        out.append(QUAL_DEFINES + tuple(f for k, f in enumerate(FIXTURES) if bits >> k & 1))
    return out


DEFINE = re.compile(r"^[-/]D([A-Za-z_]\w*)(?:=.*)?$")


def define_at(argv, i):
    """(name, arguments taken) of a define option at argv[i] (-DNAME, /DNAME, with =value or as
    -D NAME), else (None, 1)."""
    m = DEFINE.match(argv[i])
    if m:
        return m.group(1), 1
    if argv[i] in ("-D", "/D") and i + 1 < len(argv):
        return argv[i + 1].split("=", 1)[0], 2
    return None, 1


def is_qualification(argv):
    return any(define_at(argv, i)[0] in QUAL_DEFINES for i in range(len(argv)))


def with_defines(argv, defines):
    """The compile's command line with its qualification and fixture defines replaced by these."""
    rest, i = [], 0
    while i < len(argv):
        name, n = define_at(argv, i)
        if name not in QUAL_DEFINES + FIXTURES:
            rest += argv[i:i + n]
        i += n
    return rest[:1] + ["-D" + d for d in defines] + rest[1:]


PUNCTUATORS = r"\.\.\.|<<=|>>=|->|\+\+|--|<<|>>|<=|>=|==|!=|&&|\|\||\+=|-=|\*=|/=|%=|&=|\^=|\|=|##"
TOKEN = re.compile(r'"(?:[^"\\\n]|\\.)*"|' + r"'(?:[^'\\\n]|\\.)*'|[A-Za-z_]\w*|0[xX][0-9a-fA-F]+\w*|\d\w*|" +
                   PUNCTUATORS + r"|\S")
LINE = re.compile(r'\s*#\s*(?:line\s+)?(\d+)(?:\s+"((?:[^"\\]|\\.)*)")?')


def tokens(text):
    """(file, line, token) of a preprocessed stream, positions from its #line directives."""
    where, line = "", 0
    for raw in text.split("\n"):
        if raw.lstrip().startswith("#"):          # #line directives place the stream; #pragma lines are not code
            m = LINE.match(raw)
            if m:
                line = int(m.group(1))
                if m.group(2) is not None:
                    where = m.group(2).replace("\\\\", "\\")
            else:
                line += 1
            continue
        for t in TOKEN.findall(raw):
            yield where, line, t
        line += 1


def exempt_lines(src):
    """{(physical path, line): routine} of the uses not compared: the port writes inside the tagged
    trace implementation (WkAvsTraceRecord's body) and the primitives' own definitions."""
    out = {}
    header = os.path.join(src, TRACE_HEADER)
    lines = open(header, encoding="ascii", errors="replace").read().split("\n")
    start = next((k for k, l in enumerate(lines) if l.startswith(TRACE_RECORD)), None)
    if start is None:
        raise SystemExit("qualscan: %s holds no %s" % (header, TRACE_RECORD))
    end, depth, opened = None, 0, False
    for k in range(start, len(lines)):
        for ch in lines[k]:
            depth += {"{": 1, "}": -1}.get(ch, 0)
            opened = opened or ch == "{"
        if opened and depth == 0:
            end = k
            break
    if end is None:
        raise SystemExit("qualscan: %s: the end of WkAvsTraceRecord was not found" % header)
    for k in range(start, end + 1):
        if re.search(r"\bWkCcOutByte\s*\(\s*0x[eE]9\s*,", lines[k]):
            out[(norm(header), k + 1)] = ("WkCcOutByte", "record")
    wkcc = os.path.join(src, WKCC)
    for k, l in enumerate(open(wkcc, encoding="ascii", errors="replace").read().split("\n")):
        m = WKCC_PRIMITIVE.match(l)
        if m:
            out[(norm(wkcc), k + 1)] = (m.group(1), "definition")
    return out


def norm(path, base=""):
    """A #line path (MSVC writes backslashes) as a physical file of this host, relative to base."""
    path = path.replace(chr(92), os.sep).replace("/", os.sep)
    return os.path.normcase(os.path.realpath(os.path.join(base, path)))


def call_sites(text, src="", exempt=None, routines=OUTPUT_ROUTINES):
    """The release output uses of a preprocessed stream, one per use, each the complete expression:
    (file, line, receiver, routine, argument tokens); a use that is not a call has no arguments.
    A call with its "(" on a later line, a callee in parentheses ("(api->Log)(", "((DbgPrint))(")
    and a member call "->Log(" all count."""
    toks = list(tokens(text))
    out = []
    for i, (where, line, t) in enumerate(toks):
        if t not in routines:
            continue
        # the receiver: the postfix chain before "->" or ".": names, a[...], f(...), (*p)
        k = i
        while k >= 2 and toks[k - 1][2] in ("->", "."):
            j = k - 2
            while j >= 0 and toks[j][2] in (")", "]"):
                close, depth = toks[j][2], 0
                while j >= 0:
                    depth += {close: 1, "(" if close == ")" else "[": -1}.get(toks[j][2], 0)
                    if depth == 0:
                        break
                    j -= 1
                if j >= 1 and re.match(r"[A-Za-z_]\w*$", toks[j - 1][2]):
                    j -= 1
                elif toks[j - 1][2] not in (")", "]") if j >= 1 else True:
                    break
                else:
                    j -= 1
            if j < 0 or not (re.match(r"[A-Za-z_]\w*$", toks[j][2]) or toks[j][2] == "("):
                break
            k = j
        # the callee, unwrapped from balanced parentheses, then its arguments
        left, right = k, i
        while (left >= 1 and right + 1 < len(toks) and toks[left - 1][2] == "(" and toks[right + 1][2] == ")" and
               not (left >= 2 and toks[left - 2][2] not in KEYWORDS and
                    re.match(r"[A-Za-z_\])]", toks[left - 2][2]))):   # grouping, not a call's list
            left, right = left - 1, right + 1
        args = ()
        if right + 1 < len(toks) and toks[right + 1][2] == "(":
            depth, m = 0, right + 1
            while m < len(toks):
                depth += {"(": 1, ")": -1}.get(toks[m][2], 0)
                if depth == 0:
                    break
                m += 1
            args = tuple(x[2] for x in toks[right + 1:m + 1])
        kind = exempt.get((norm(where, src), line)) if exempt else None
        if kind == (t, "record") and args[1:3] and args[1].lower() == "0xe9" and args[2] == ",":
            continue     # the trace record's own write to the debug port
        if kind == (t, "definition") and args[1:4] == ("unsigned", "short", "port"):
            continue     # the primitive's own definition
        out.append((where, line, "".join(x[2] for x in toks[k:i]), t, args))
    return out


KEYWORDS = ("if", "for", "while", "switch", "return", "sizeof", "do", "else", "case", "goto")


def function_bodies(text):
    """{function name: the names its body uses} of the functions a preprocessed stream defines."""
    toks = [t for _, _, t in tokens(text)]
    out, depth, i = {}, 0, 0
    while i < len(toks):
        t = toks[i]
        if t == "{":
            depth += 1
        elif t == "}":
            depth -= 1
        elif (depth == 0 and re.match(r"[A-Za-z_]\w*$", t) and t not in KEYWORDS and not t.startswith("__") and
              i + 1 < len(toks) and toks[i + 1] == "("):
            k, d = i + 1, 0
            while k < len(toks):
                d += {"(": 1, ")": -1}.get(toks[k], 0)
                if d == 0:
                    break
                k += 1
            if k + 1 < len(toks) and toks[k + 1] == "{":
                m, d = k + 1, 0
                while m < len(toks):
                    d += {"{": 1, "}": -1}.get(toks[m], 0)
                    if d == 0:
                        break
                    m += 1
                out.setdefault(t, set()).update(x for x in toks[k + 2:m] if re.match(r"[A-Za-z_]\w*$", x))
                i = m + 1
                continue
        i += 1
    return out


TAGGED_ROUTINES = ("WkAvsTraceRecord", "WkAvsTrace", "WkAvsTraceParts", "WkAvsTraceValue")


def trace_functions(src):
    """The four tagged trace routines, which the trace header must define: their port writes are
    the tagged output, so the table never grows through them. Any other routine of the header
    grows the table as any function does."""
    text = read_file(os.path.join(src, TRACE_HEADER))
    names = re.findall(r"(?m)^static __inline void (\w+)\(", text)
    missing = [n for n in TAGGED_ROUTINES if n not in names]
    if missing:
        raise SystemExit("qualscan: %s does not define %s" % (TRACE_HEADER, " ".join(missing)))
    return TAGGED_ROUTINES


def derive_routines(bodies, routines=OUTPUT_ROUTINES, excluded=()):
    """The table grown by every function whose body uses a routine of it, callers of callers too,
    until it stops growing; the tagged trace routines (excluded) never join it."""
    table = set(routines)
    while True:
        more = {f for f, used in bodies.items() if f not in table and f not in excluded and used & table}
        if not more:
            return table
        table |= more


SOURCE_LINE = re.compile(r"^\s*#\s*(line\b|\d)")
MARKER = re.compile(r'(?m)^\s*#\s*(?:line\s+)?\d+\s+"((?:[^"\\]|\\.)*)"')


def authored_line_directives(paths, read):
    """The files among paths (the physical files a preprocessed stream came from) that hold a
    #line directive of their own, which would make the stream's file and line untrustworthy."""
    bad = []
    for p in sorted(paths):
        try:
            text = read(p)
        except OSError as e:
            raise SystemExit("qualscan: %s not readable to check for #line: %s" % (p, e))
        text = re.sub(r"/[*].*?[*]/", "", text, flags=re.S)     # a "# 12" inside a comment is no directive
        if any(SOURCE_LINE.match(l) for l in text.split("\n")):
            bad.append(p)
    return bad


def read_file(path):
    with open(path, encoding="ascii", errors="replace") as f:
        return f.read()


def scan(inventory, preprocess, exists=os.path.isfile, src="", exempt=None, read=read_file, traced=()):
    """inventory: [(name, source, argv)] of every compile of the build; preprocess(argv) gives
    (exit status, output). Returns the qualification-only uses; raises SystemExit when the
    inventory has no qualification compile, names a missing source, a preprocessing fails or a
    file of a translation unit holds a #line directive of its own."""
    compiles = [c for c in inventory if is_qualification(c[2])]
    if not compiles:
        raise SystemExit("qualscan: no qualification compile in the inventory")
    expansions, bodies, files = [], {}, set()
    for name, source, argv in compiles:
        if not exists(source):
            raise SystemExit("qualscan: %s: source %s not found" % (name, source))
        sets = []
        for defines in variants():
            status, text = preprocess(with_defines(argv, defines))
            if status != 0 or not text.strip():
                raise SystemExit("qualscan: %s: preprocessing with %s failed (exit %d)" % (
                    name, " ".join(defines) or "no qualification defines", status))
            for f, used in function_bodies(text).items():
                bodies.setdefault(f, set()).update(used)
            for m in MARKER.finditer(text):
                files.add(norm(m.group(1).replace("\\\\", "\\"), src))
            sets.append((defines, zlib.compress(text.encode("ascii", "replace"))))
        expansions.append((name, sets))
    bad = authored_line_directives(files, read)
    if bad:
        raise SystemExit("qualscan: #line directives in the sources make the line markers untrustworthy: %s" % " ".join(bad))
    routines = derive_routines(bodies, OUTPUT_ROUTINES, traced)
    found = []
    for name, sets in expansions:
        release = call_sites(zlib.decompress(sets[0][1]).decode("ascii"), src, exempt, routines)
        for defines, packed in sets[1:]:
            sites = call_sites(zlib.decompress(packed).decode("ascii"), src, exempt, routines)
            for site in difference(sites, release):
                entry = "%s:%d: %s%s%s (%s; %s)" % (site[0], site[1], site[2], site[3], " ".join(site[4])[:80],
                                                 name, " ".join(defines[2:]) or "trace")
                if entry not in found:
                    found.append(entry)
    return found


def difference(qualification, release):
    """The call sites of the qualification expansion beyond those of the release one."""
    left = list(release)
    extra = []
    for site in qualification:
        if site in left:
            left.remove(site)
        else:
            extra.append(site)
    return extra


def selftest():
    lf = "\n"
    def pp(body):
        return '#line 1 "w120\\\\x.c"' + lf + body
    def names(sites):
        return [(s[1], s[2] + s[3]) for s in sites]
    # across lines, parenthesized, member (with its receiver), a function pointer taken, #pragma skipped
    assert names(call_sites(pp("DbgPrint" + lf + '("x");'))) == [(1, "DbgPrint")]
    assert call_sites(pp('(DbgPrint)("x");'))[0][4] == ("(", '"x"', ")")
    assert names(call_sites(pp('s->api->Log("x");'))) == [(1, "s->api->Log")]
    for expr in ("a[i]->Log", "(*p)->Log", "f()->Log", "p->next[0]->Log", "a[i]->b.c->Log", "s.api->Log"):
        assert names(call_sites(pp("x = " + expr + '("x");'))) == [(1, expr)], (expr, call_sites(pp("x = " + expr + '("x");')))
    assert difference(call_sites(pp('a[i]->Log("x");')), call_sites(pp('b[j]->Log("x");')))
    assert call_sites(pp('"DbgPrint(" "Log";')) == []
    assert names(call_sites(pp("static void (*out)(const char *) = DbgPrint;" + lf + 'out("q");'))) == [(1, "DbgPrint")]
    assert names(call_sites(pp("#pragma message(DbgPrint)" + lf + "Log(1);"))) == [(2, "Log")]
    # the wrappers and primitives of the table count, each with its arguments
    for r in ("wkDebugHex", "wkN51Log", "WkCcOutWord", "WkCcOutDword", "WkPlatDebug", "WkCmTraceLog"):
        assert names(call_sites(pp(r + "(1, 2);"))) == [(1, r)], r
    # complete expressions: same routine and line but other arguments or another receiver differ
    rel = call_sites(pp('Log("a"); Log("b");'))
    assert difference(call_sites(pp('Log("a"); DbgPrint("b");')), rel)[0][3] == "DbgPrint"
    assert difference(call_sites(pp('Log("a"); Log("c");')), rel)[0][4] == ("(", '"c"', ")")
    assert difference(call_sites(pp('Log("a"); a->Log("b");')), rel)[0][2] == "a->"
    assert len(difference(call_sites(pp('Log("a"); Log("b"); Log("c");')), rel)) == 1
    assert difference(rel, rel) == []
    # #line positions follow the directives and the lines after them
    assert [(s[0], s[1]) for s in call_sites('#line 10 "a.c"' + lf + lf + "Log(1);" + lf + '# 20 "b.h"' + lf + "DbgPrint(2);")] == [
        ("a.c", 11), ("b.h", 20)]
    # exempt: only the trace implementation's port writes and the primitives' definitions, by physical
    # file and line; the header's name in a #line directive alone exempts nothing
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "kernel"))
        with open(os.path.join(d, TRACE_HEADER), "w") as f:
            f.write("/* x */" + lf + TRACE_RECORD + "void)" + lf + "{" + lf + "    WkCcOutByte(0xe9, c);" + lf + "}" + lf +
                    "static void other(void) { WkCcOutByte(0xe9, c); DbgPrint(\"q\"); }" + lf)
        with open(os.path.join(d, WKCC), "w") as f:
            f.write("static __inline void WkCcOutByte(unsigned short port, unsigned char v)" + lf + "{ }" + lf)
        ex = exempt_lines(d)
        assert set(k[1] for k in ex) == {4, 1}, ex
        def at(path, line, body):
            return '#line %d "%s"' % (line, path.replace(chr(92), chr(92) * 2)) + lf + body
        hdr = os.path.join(d, TRACE_HEADER)
        assert call_sites(at(hdr, 4, "WkCcOutByte(0xe9, c);"), d, ex) == []
        assert call_sites(at(os.path.join(d, WKCC), 1, "static __inline void WkCcOutByte(unsigned short port, unsigned char v)"), d, ex) == []
        assert call_sites(at("kernel" + chr(92) + "ks_avstream_trace.h", 4, "WkCcOutByte(0xe9, c);"), d, ex) == []   # relative to src
        assert call_sites(at(hdr, 6, "static void other(void) { WkCcOutByte(0xe9, c); DbgPrint(\"q\"); }"), d, ex)  # outside the record
        assert len(call_sites(at(hdr, 6, "WkCcOutByte(0xe9, c); DbgPrint(\"q\");"), d, ex)) == 2
        assert call_sites(at(hdr, 4, "DbgPrint(\"q\");"), d, ex)            # another routine at an exempt line
        assert call_sites(at(hdr, 4, "WkCcOutByte(0x80, 1);"), d, ex)       # another port at the exempt line
        assert call_sites(at(hdr, 4, "WkCcOutByte(0xe9 + 1, 2);"), d, ex)   # a first argument that is more than 0xe9
        assert call_sites(at(os.path.join(d, "w120", "ks_avstream_trace.h"), 4, "WkCcOutByte(0xe9, c);"), d, ex)  # the name elsewhere
    # the define sets: release first, then the two qualification defines with each set of fixtures
    v = variants()
    assert v[0] == () and len(v) == 17 and len(set(v)) == 17 and all(x[:2] == QUAL_DEFINES for x in v[1:])
    argv = ["cl", "-c", "-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_TRACE", "-DWK_AVS_QEMU_WPP", "-DWKW120_9X", "x.c"]
    assert with_defines(argv, ()) == ["cl", "-c", "-DWKW120_9X", "x.c"]
    assert with_defines(argv, QUAL_DEFINES) == ["cl", "-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_TRACE", "-c", "-DWKW120_9X", "x.c"]
    # the other spellings of a define: /D, a value, and the name as the next argument
    for form in (["/DWK_AVS_QEMU_TRACE"], ["-DWK_AVS_QEMU_TRACE=1"], ["-D", "WK_AVS_QEMU_TRACE"], ["/D", "WK_AVS_QEMU_TRACE=1"]):
        a = ["cl", "-c"] + form + ["-DWKW120_9X", "x.c"]
        assert is_qualification(a) and with_defines(a, ()) == ["cl", "-c", "-DWKW120_9X", "x.c"], form
    assert not is_qualification(["cl", "-DWK_AVS_QEMU_TRACEX", "-D", "OTHER", "x.c"])
    # scan: a qualification-only call fails, a release call in both passes, failures are fatal
    def fake(outputs):
        def run(a):
            q = "-DWK_AVS_QEMU_TRACE" in a
            ks = "-DWK_AVS_QEMU_KS_START" in a
            return outputs(q, ks)
        return run
    inv = [("W120/x", "w120/x.c", argv)]
    ok = lambda p: True
    clean = lambda p: "int x;" + lf
    assert scan(inv, fake(lambda q, ks: (0, pp('Log("r");'))), ok, read=clean) == []
    hits = scan(inv, fake(lambda q, ks: (0, pp('Log("r");' + (lf + "DbgPrint" + lf + '("q");' if ks else "")))), ok, read=clean)
    assert len(hits) == 8 and all("DbgPrint" in h and "KS_START" in h for h in hits), hits
    assert scan(inv, fake(lambda q, ks: (0, pp('Log("r");' + ('(Log)("q");' if q else "")))), ok, read=clean)
    for bad in (lambda q, ks: (2, pp("x;")), lambda q, ks: (0, "") if q else (0, pp("x;"))):
        try:
            scan(inv, fake(bad), ok, read=clean)
            raise AssertionError("a failed preprocessing was not fatal")
        except SystemExit:
            pass
    for inventory, exists in (([("W120/r", "w120/r.c", ["cl", "-c", "r.c"])], ok), (inv, lambda p: False), ([], ok)):
        try:
            scan(inventory, fake(lambda q, ks: (0, pp("x;"))), exists, read=clean)
            raise AssertionError("an inventory without the compile or its source was not fatal")
        except SystemExit:
            pass
    # a file of the translation unit with a #line of its own: the markers cannot be trusted, fatal;
    # e.g. a stream from another file claiming the trace header's exempt line
    claim = '#line 1 "w120\\\\x.c"' + lf + "#line 43 " + chr(34) + "kernel\\\\ks_avstream_trace.h" + chr(34) + lf + "WkCcOutByte(0x80, 1);"
    authored = lambda p: ("#line 43 \"kernel/ks_avstream_trace.h\"" + lf) if p.endswith("x.c") else ""
    for reader in (authored, lambda p: "  #  12 \"other.h\"" + lf if p.endswith("x.c") else ""):
        try:
            scan(inv, fake(lambda q, ks: (0, claim)), ok, read=reader)
            raise AssertionError("a source-authored #line was not fatal")
        except SystemExit:
            pass
    assert authored_line_directives({"a.c"}, lambda p: "#lineup x;" + lf + "int line;" + lf) == []
    # the table's added wrappers, and the table grown from the expansions: callers of callers
    for r in ("wkPortClsFailure", "wkFeCriticalMismatch", "wkN51ReportDevNodes"):
        assert names(call_sites(pp(r + "(1);"))) == [(1, r)], r
    bodies = function_bodies(pp("static void a(int n) { if (n) { DbgPrint(\"x\"); } }" + lf +
                                "static void b(void) { a(1); }" + lf + "static void c(void) { b(); }" + lf +
                                "static void d(void) { int q; q = 1; }" + lf + "int e = sizeof(x);"))
    grown = derive_routines(bodies)
    assert {"a", "b", "c"} <= grown and "d" not in grown and "e" not in grown, grown - set(OUTPUT_ROUTINES)
    # the tagged trace routines' own port writes never grow the table, nor do their callers
    traced = {"WkAvsTraceRecord": {"WkCcOutByte"}, "WkAvsTrace": {"WkAvsTraceRecord"}, "f": {"WkAvsTrace"}}
    assert derive_routines(traced, OUTPUT_ROUTINES, ("WkAvsTraceRecord", "WkAvsTrace")) == set(OUTPUT_ROUTINES)
    assert "f" in derive_routines(traced)
    # another routine of the trace header grows the table: a WkAvsReport helper calling DbgPrint
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "kernel"))
        with open(os.path.join(d, TRACE_HEADER), "w") as f:
            f.write("".join("static __inline void %s(void) { }\n" % n for n in TAGGED_ROUTINES) +
                    "static __inline void WkAvsReport(const char *m) { DbgPrint(m); }\n")
        excluded = trace_functions(d)
        assert "WkAvsReport" not in excluded
        body = pp("static __inline void WkAvsReport(const char *m) { DbgPrint(m); }" + lf +
                  "void f(void) { int r; QUALIFICATION_CALL }")
        hits = scan(inv, fake(lambda q, ks: (0, body.replace("QUALIFICATION_CALL", 'WkAvsReport("q");' if q else ""))),
                    ok, read=clean, traced=excluded)
        assert hits and all("WkAvsReport" in h for h in hits), hits
    # a keyword before a parenthesized callee is no call: return (DbgPrint)("a") keeps its arguments
    assert difference(call_sites(pp('return (DbgPrint)("b");')), call_sites(pp('return (DbgPrint)("a");')))
    hits = scan(inv, fake(lambda q, ks: (0, pp("static void b(void) { DbgPrint(\"x\"); }" + lf +
                                                "void f(void) { int r; " + ("b();" if q else "") + " }"))), ok, read=clean)
    assert hits and all(": b(" in h for h in hits), hits
    # the callee in parentheses keeps its arguments; operators by longest match keep their meaning
    for a, b in (('(api->Log)("a");', '(api->Log)("b");'), ('((DbgPrint))("a");', '((DbgPrint))("b");'),
                 ("Log(x++ + y);", "Log(x + ++y);"), ("Log(a >>= 1);", "Log(a >> = 1);")):
        assert difference(call_sites(pp(b)), call_sites(pp(a))), (a, b)
    assert call_sites(pp('(api->Log)("a");'))[0][2:] == ("api->", "Log", ("(", '"a"', ")"))
    assert call_sites(pp('((DbgPrint))("a");'))[0][3:] == ("DbgPrint", ("(", '"a"', ")"))
    # a routine passed as an argument is a use without arguments, not a call of it
    assert call_sites(pp('foo(DbgPrint)("x");'))[0][3:] == ("DbgPrint", ())
    # an attribute before the body is not a function; a "# 12" inside a comment is no directive
    assert "__declspec" not in function_bodies(pp("void f(void) __declspec(noinline) { DbgPrint(1); }"))
    assert authored_line_directives({"a.c"}, lambda p: "/*" + lf + "# 12 in a comment" + lf + "*/" + lf) == []
    print("qualscan selftest: PASS")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.exit(selftest())
    print("usage: qualscan.py selftest (the scan itself runs inside build_msvc.py --avstream-qualification)",
          file=sys.stderr)
    sys.exit(2)
