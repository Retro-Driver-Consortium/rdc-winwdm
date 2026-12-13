"""check-text.py - the text check (docs/roadmap.md, task 0.4).

Every file git tracks, and every file not yet added that .gitignore does not
exclude, must be ASCII with CRLF line endings: no byte of 0x80 or above, every
CR followed by LF and every LF preceded by CR, and no control byte other than
TAB, CR and LF (AGENTS.md, "Commits and tracked text"). Documents count as
source for this rule. The bytes of the working tree are read, since those are
the bytes the tools read: a file git stores with LF and checks out with CRLF
passes; a checkout made with LF fails here, which is the point.

Two kinds of file are not held to the whole rule, and both are named where a
reader sees them:

- A file .gitattributes marks -text (bin/, the images, the captured .bin) is
  not read as text. Their number is printed with every run. bin/ is no
  longer tracked (docs/roadmap.md, task 0.11).
- A file in EXCEPTIONS below is held to the rule with one part relaxed, for
  the reason written beside it: LF endings where the build or a host relies
  on them (question 4), bytes above 0x7F in a third-party notice, or the
  form feed in an imported file of Microsoft's framework that holds one
  (design record 0101, question 792). An entry
  that names no listed file, one deleted from the working tree, one marked
  -text, and an LF entry that .gitattributes does not give eol=lf are faults,
  so no named file can escape the check unseen.

Every Markdown file must also carry the document notice line as its third
line, under its title and a blank line (AGENTS.md, "Third-party material and
provenance"; docs/roadmap.md, question 26), in the one wording of NOTICE
below. Not held to it: the licence files at the root, by their names in
NOTICE_LICENSES, a file in NOTICE_EXEMPT below with its reason, captured
evidence (anything under a folder of docs/testing/ or under src/qa/evidence/),
which stays exactly as captured, and a lane's fragment under fragments/<lane>/
(its lines are the shared list's, and gather-fragments.py refuses any line
before its first directive). A NOTICE_EXEMPT entry naming no listed file
is a fault, and so is a Markdown file .gitattributes marks -text, since
neither its text nor its notice line would be read.

Text files must also be free of merge conflict markers. A line of seven equals
signs can underline a Markdown heading, so it is only a fault after an opening
conflict marker in the same file.

Before any file is read the detector runs on cases in memory, each with the
number of faults it must find; a detector whose catching has not been seen to
work proves nothing by finding a tree clean. A failure of git stops the check,
since an empty list would read as a clean tree.

    python3 -I -B scripts/check-text.py [--self-test] [--root DIR]

--self-test runs the cases only; --root checks another tree (default: this
repository). Exit 0 when every file is clean, 1 otherwise.

Written for this repository, on the approach of the text checks of the other
RDC repositories (rdc-usb-core's and rdc-usb-windows's scripts/check-text.ps1,
rdc-usb-dos's scripts/check-text.py): read, no code copied.

Python 3.5 or later, standard library only.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, ".."))

LF = "lf"
NON_ASCII = "non-ascii"
FORM_FEED = "form-feed"
KMDF_FF = ("Microsoft's framework file at commit d9c6040, kept as it arrived "
           "(design record 0101, question 792); form feeds between functions")

# Each file held to the rule with one part relaxed, and why.
EXCEPTIONS = {
    "src/kmdf/upstream/src/framework/kmdf/src/core/fxdpc.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/core/fxdriver.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/core/fxfileobjectapi.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/core/fxirpqueue.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/core/fxworkitem.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/irphandlers/pnp/fxpkgpnp.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/irphandlers/pnp/pnpstatemachine.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/irphandlers/pnp/powerpolicystatemachine.cpp": (FORM_FEED,
                                                                                         KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/object/fxuserobject.cpp": (FORM_FEED, KMDF_FF),
    "src/kmdf/upstream/src/framework/shared/object/fxuserobjectapi.cpp": (FORM_FEED, KMDF_FF),
    "src/installer/QEMUAUD.INF": (LF, "the Makefile adds a CR to every line when it "
                                      "writes build/FEAUDIO/QEMUAUD.INF"),
    "src/installer/cloud-build.sh": (LF, "run by sh on the Linux build host"),
    "src/installer/nsis-i386.patch": (LF, "applied to NSIS's source, which has LF endings"),
    "src/qa/host_vm.py": (LF, "has a #! line; a Linux host may run it directly"),
    "src/qa/w9x_boot.py": (LF, "has a #! line; a Linux host may run it directly"),
    "licenses/MinGW-w64.txt": (NON_ASCII, "a third-party notice; its contributors' "
                                          "names are written in UTF-8"),
    "src/wpa/upstream/src/crypto/crypto.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                     "arrived (design record 0036, question 396); "
                                                     "three comments write an en dash in UTF-8"),
    "src/wpa/upstream/src/ap/ap_config.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                    "arrived (question 396); a comment writes an "
                                                    "apostrophe in UTF-8"),
    "src/wpa/upstream/src/common/ieee802_11_defs.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as "
                                                              "it arrived (question 396); a comment "
                                                              "writes a dash in UTF-8"),
    "src/wpa/upstream/src/common/qca-vendor.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                         "arrived (question 396); comments write "
                                                         "apostrophes and quotation marks in UTF-8"),
    "src/wpa/upstream/src/common/wpa_common.c": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                         "arrived (question 396); comments write "
                                                         "quotation marks in UTF-8"),
    "src/wpa/upstream/src/crypto/sha384-internal.c": (NON_ASCII, "wpa_supplicant 2.12's file, kept as "
                                                              "it arrived (question 396); a copyright "
                                                              "line's name is written in UTF-8"),
    "src/wpa/upstream/src/crypto/sha384_i.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                       "arrived (question 396); a copyright line's "
                                                       "name is written in UTF-8"),
    "src/wpa/upstream/src/crypto/sha512-internal.c": (NON_ASCII, "wpa_supplicant 2.12's file, kept as "
                                                              "it arrived (question 396); a copyright "
                                                              "line's name is written in UTF-8"),
    "src/wpa/upstream/src/crypto/sha512_i.h": (NON_ASCII, "wpa_supplicant 2.12's file, kept as it "
                                                       "arrived (question 396); a copyright line's "
                                                       "name is written in UTF-8"),
}


# The document notice line every Markdown file carries (question 26).
NOTICE = ("Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and "
          "yeokm1. Licensed under CC BY 4.0 "
          "(SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.")

# Markdown files that carry no notice line, and why; each covered by
# LICENSE-docs.md. The licence files and captured evidence are exempt by
# name and by place.
NOTICE_LICENSES = {"LICENSE", "LICENSE-docs.md"}
NOTICE_EXEMPT = {
    "README.md": "the front page carries no copyright line; its Credits section "
                 "names the developers (maintainers: \"Don't need copyright. Just "
                 "have a credit section similar to usb-windows\")",
    "src/qa/RESULTS.md": "an imported record, kept as it arrived (AGENTS.md, "
                         "\"What not to do\")",
}


def needs_notice(rel, exempt):
    """Whether a listed path must carry the document notice line."""
    if not rel.lower().endswith(".md") or rel in exempt:
        return False
    if rel in NOTICE_LICENSES:
        return False
    if rel.startswith("src/qa/evidence/"):
        return False
    if rel.startswith("docs/testing/") and "/" in rel[len("docs/testing/"):]:
        return False
    # A lane's fragment is not a document of its own: its lines are the
    # shared list's, and gather-fragments.py refuses any line before the
    # first directive, so a notice line would have no place there.
    if rel.startswith("fragments/") and "/" in rel[len("fragments/"):]:
        return False
    return True


def binary_doc_faults(paths, text_attr):
    """(path, why) for each Markdown file marked -text: the check would not
    read it, so its notice line would go unchecked."""
    return [(rel, "a Markdown file marked -text, so neither its text nor its notice "
                  "line would be read")
            for rel in paths
            if rel.lower().endswith(".md") and text_attr.get(rel) == "unset"]


def notice_faults(data):
    """The faults of one Markdown file's notice: its first line a title, its
    second blank, its third the notice line exactly."""
    lines = data.split(b"\n", 3)[:3]
    lines = [x[:-1] if x.endswith(b"\r") else x for x in lines]
    while len(lines) < 3:
        lines.append(None)
    if lines[0] is None or not lines[0].startswith(b"# "):
        return ["first line is not a title (\"# ...\"), so the notice line has no place"]
    if lines[1] != b"" or lines[2] != NOTICE.encode("ascii"):
        return ["the document notice line is not the third line, under the title and a "
                "blank line: \"%s\"" % NOTICE]
    return []


def exception_faults(table, paths, deleted, text_attr, eol_attr):
    """(path, why) for each entry of an exceptions table that would let a
    file escape the check: one naming no listed file, one deleted from the
    working tree, one .gitattributes marks -text (it would not be read at
    all), and an LF entry .gitattributes does not give eol=lf."""
    found = []
    for rel in sorted(table):
        kind = table[rel][0]
        if rel not in paths:
            found.append((rel, "named in EXCEPTIONS but not a listed file"))
        elif rel in deleted:
            found.append((rel, "named in EXCEPTIONS but deleted from the working tree"))
        elif text_attr.get(rel) == "unset":
            found.append((rel, "named in EXCEPTIONS but marked -text, so it would not be read"))
        elif kind == LF and eol_attr.get(rel) != "lf":
            found.append((rel, "kept with LF in EXCEPTIONS, but .gitattributes does not "
                               "give it eol=lf"))
    return found


# The exception check's cases, on a fake listing: what each entry must give.
EXCEPTIONS_FAKE = {
    "ok-lf.sh": (LF, ""), "ok-hi.txt": (NON_ASCII, ""), "gone.sh": (LF, ""),
    "deleted.sh": (LF, ""), "binary.sh": (LF, ""), "no-eol.sh": (LF, ""),
}
EXC_PATHS = ["ok-lf.sh", "ok-hi.txt", "deleted.sh", "binary.sh", "no-eol.sh"]
EXC_DELETED = {"deleted.sh"}
EXC_TEXT = {"ok-lf.sh": "set", "ok-hi.txt": "auto", "deleted.sh": "set",
            "binary.sh": "unset", "no-eol.sh": "auto"}
EXC_EOL = {"ok-lf.sh": "lf", "ok-hi.txt": "crlf", "deleted.sh": "lf",
           "binary.sh": "lf", "no-eol.sh": "crlf"}
EXCEPTION_CASES = [
    ("an LF entry with eol=lf", "ok-lf.sh", 0),
    ("a non-ASCII entry", "ok-hi.txt", 0),
    ("an entry naming no listed file", "gone.sh", 1),
    ("an entry deleted from the working tree", "deleted.sh", 1),
    ("an entry marked -text", "binary.sh", 1),
    ("an LF entry without eol=lf", "no-eol.sh", 1),
]


# The notice check's cases: (what, path, bytes, faults expected), a path
# exempt giving 0 whatever its bytes.
NOTICE_GOOD = b"# T\r\n\r\n" + NOTICE.encode("ascii") + b"\r\n\r\nText.\r\n"
NOTICE_CASES = [
    ("a lane's fragment carries no notice line", "fragments/a/docs/roadmap.md",
     b"<!-- question 5 -->\r\n5. x\r\n", 0),
    ("the fragments' README is a document and carries the notice line", "fragments/README.md",
     b"# f\r\n\r\nText.\r\n", 1),
    ("a document with the notice line", "docs/a.md", NOTICE_GOOD, 0),
    ("a document with the notice line and nothing after it", "a.md",
     b"# T\r\n\r\n" + NOTICE.encode("ascii"), 0),
    ("a document with no notice line", "docs/a.md", b"# T\r\n\r\nText.\r\n", 1),
    ("a document with the notice line a word short", "docs/a.md",
     NOTICE_GOOD.replace(b" 4.0 ", b" "), 1),
    ("a document with the notice line without its year", "docs/a.md",
     NOTICE_GOOD.replace(b"(c) 2026 ", b"(c) "), 1),
    ("a document with the notice line given another year", "docs/a.md",
     NOTICE_GOOD.replace(b"(c) 2026 ", b"(c) 2025 "), 1),
    ("a document with the notice line after a second blank line", "docs/a.md",
     b"# T\r\n\r\n\r\n" + NOTICE.encode("ascii") + b"\r\n", 1),
    ("a document with no title", "docs/a.md", NOTICE.encode("ascii") + b"\r\n", 1),
    ("an empty document", "docs/a.md", b"", 1),
    ("a document in upper case without the line", "DOCS/A.MD", b"# T\r\n", 1),
    ("a LICENSE file without the line", "LICENSE-docs.md", b"# T\r\n", 0),
    ("a document whose name starts with LICENSE, in a folder, without the line",
     "docs/LICENSE-docs.md", b"# T\r\n", 1),
    ("a document whose name starts with license, without the line",
     "docs/license-policy.md", b"# T\r\n", 1),
    ("a root document whose name starts with LICENSE, without the line",
     "LICENSE-other.md", b"# T\r\n", 1),
    ("an exempt record without the line", "src/qa/RESULTS.md", b"# T\r\n", 0),
    ("a capture under a test record's folder", "docs/testing/r/log.md", b"# T\r\n", 0),
    ("a capture under src/qa/evidence", "src/qa/evidence/log.md", b"# T\r\n", 0),
    ("a test record itself without the line", "docs/testing/r.md", b"# T\r\n", 1),
    ("a text file", "docs/a.txt", b"Text.\r\n", 0),
]


# The -text check's cases, on a fake listing: (what, path, faults expected).
BINARY_TEXT = {"docs/a.md": "unset", "DOCS/B.MD": "unset", "docs/c.md": "auto",
               "bin/x.sys": "unset", "src/qa/RESULTS.md": "unset"}
BINARY_CASES = [
    ("a document marked -text", "docs/a.md", 1),
    ("a document in upper case marked -text", "DOCS/B.MD", 1),
    ("an exempt record marked -text", "src/qa/RESULTS.md", 1),
    ("a document read as text", "docs/c.md", 0),
    ("a binary marked -text", "bin/x.sys", 0),
]


def faults(data, endings="crlf", ascii_only=True, form_feed=False):
    """The faults of one file's text, each as "what at offset N (line L,
    column C)". Lines and columns count from 1; a column counts bytes.
    endings is "crlf" (every line end CR LF) or "lf" (LF alone, no CR)."""
    found = []
    line = 1
    start = 0
    saw_conflict_start = False
    n = len(data)
    for i in range(n):
        b = data[i]
        what = None
        if i == start:
            if data.startswith(b"<<<<<<< ", i):
                saw_conflict_start = True
                what = "opening merge conflict marker"
            elif data.startswith(b">>>>>>> ", i):
                what = "closing merge conflict marker"
            elif saw_conflict_start and data.startswith(b"=======", i):
                end = i + 7
                if end == n or data.startswith((b"\r\n", b"\n"), end):
                    what = "merge conflict separator"
        if b >= 0x80:
            if ascii_only:
                what = "byte 0x%02X, not ASCII" % b
        elif b == 0x0D:
            if endings == "lf":
                what = "CR in a file kept with LF endings"
            elif i + 1 >= n or data[i + 1] != 0x0A:
                what = "CR not followed by LF"
        elif b == 0x0A:
            if endings == "crlf" and (i == 0 or data[i - 1] != 0x0D):
                what = "LF not preceded by CR"
        elif b == 0x0C and form_feed:
            pass
        elif b == 0x7F or (b < 0x20 and b != 0x09):
            what = "control byte 0x%02X" % b
        if what is not None:
            found.append("%s at offset %d (line %d, column %d)" % (what, i, line, i - start + 1))
        if b == 0x0A:
            line += 1
            start = i + 1
    return found


# (what, bytes, endings, ascii_only, faults expected)
CASES = [
    ("CRLF text with a TAB", b"A\tB\r\n", "crlf", True, 0),
    ("an empty file", b"", "crlf", True, 0),
    ("all three merge conflict markers", b"<<<<<<< HEAD\r\n=======\r\n>>>>>>> branch\r\n",
     "crlf", True, 3),
    ("a Markdown setext underline", b"Heading\r\n=======\r\n", "crlf", True, 0),
    ("a setext underline before an opening marker", b"Heading\n=======\n<<<<<<< HEAD\n",
     "lf", True, 1),
    ("a closing marker on its own at end of file", b">>>>>>> branch", "crlf", True, 1),
    ("an equals line with a trailing space", b"<<<<<<< HEAD\r\n======= \r\n",
     "crlf", True, 1),
    ("a last line with no line end", b"A\r\nB", "crlf", True, 0),
    ("every printable byte", bytes(range(0x20, 0x7F)) + b"\r\n", "crlf", True, 0),
    ("an LF alone", b"A\nB", "crlf", True, 1),
    ("an LF first in the file", b"\n", "crlf", True, 1),
    ("a CR alone", b"A\rB", "crlf", True, 1),
    ("a CR last in the file", b"A\r", "crlf", True, 1),
    ("a CR doubled before its LF", b"A\r\r\n", "crlf", True, 1),
    ("a byte of 0x80", b"\x80", "crlf", True, 1),
    ("a byte of 0xFF", b"A\xff", "crlf", True, 1),
    ("a UTF-8 middle dot, two bytes", b"\xc2\xb7", "crlf", True, 2),
    ("a UTF-8 right quotation mark, three bytes", b"\xe2\x80\x99", "crlf", True, 3),
    ("a UTF-8 byte order mark", b"\xef\xbb\xbfA", "crlf", True, 3),
    ("a NUL", b"A\x00", "crlf", True, 1),
    ("a form feed", b"\x0c", "crlf", True, 1),
    ("an ESC", b"\x1b", "crlf", True, 1),
    ("a DEL", b"\x7f", "crlf", True, 1),
    ("a Ctrl+Z at the end", b"A\r\n\x1a", "crlf", True, 1),
    ("every control byte but TAB, CR and LF",
     bytes(b for b in range(0x20) if b not in (9, 10, 13)), "crlf", True, 29),
    ("LF text in a file kept with LF", b"A\nB\n", "lf", True, 0),
    ("a CRLF in a file kept with LF", b"A\r\nB\n", "lf", True, 1),
    ("a byte of 0x80 in a file kept with LF", b"A\x80\n", "lf", True, 1),
    ("a control byte in a file kept with LF", b"A\x07\n", "lf", True, 1),
    ("UTF-8 in a third-party notice", b"Sch\xc3\xbcller\r\n", "crlf", False, 0),
    ("an LF alone in a third-party notice", b"Sch\xc3\xbcller\n", "crlf", False, 1),
    ("a control byte in a third-party notice", b"\x00\r\n", "crlf", False, 1),
]

# (what, bytes, faults expected) in a file under the form feed exception.
FF_CASES = [
    ("a form feed in an imported framework file", b"A\r\n\x0c\r\nB\r\n", 0),
    ("another control byte there", b"A\x0b\r\n", 1),
    ("an LF alone there", b"\x0c\n", 1),
    ("a byte of 0x80 there", b"\x0c\x80\r\n", 1),
]


def self_test():
    for what, data, endings, ascii_only, want in CASES:
        got = len(faults(data, endings, ascii_only))
        if got != want:
            print("ERROR: text check self-test: %s: %d faults found, %d expected. "
                  "The detector is broken; nothing was checked." % (what, got, want))
            return None
    place = faults(b"A\r\nBC\x80")
    if len(place) != 1 or "offset 5 (line 2, column 3)" not in place[0]:
        print("ERROR: text check self-test: the place of a fault is not reported as "
              "offset 5, line 2, column 3. The detector is broken; nothing was checked.")
        return None
    for what, data, want in FF_CASES:
        got = len(faults(data, "crlf", True, True))
        if got != want:
            print("ERROR: text check self-test: %s: %d faults found, %d expected. "
                  "The detector is broken; nothing was checked." % (what, got, want))
            return None
    for what, rel, want in EXCEPTION_CASES:
        got = len(exception_faults({rel: EXCEPTIONS_FAKE[rel]}, EXC_PATHS, EXC_DELETED,
                                   EXC_TEXT, EXC_EOL))
        if got != want:
            print("ERROR: text check self-test: %s: %d faults found, %d expected. "
                  "The exception check is broken; nothing was checked." % (what, got, want))
            return None
    for what, rel, data, want in NOTICE_CASES:
        got = len(notice_faults(data)) if needs_notice(rel, NOTICE_EXEMPT) else 0
        if got != want:
            print("ERROR: text check self-test: %s: %d faults found, %d expected. "
                  "The notice check is broken; nothing was checked." % (what, got, want))
            return None
    for what, rel, want in BINARY_CASES:
        got = len(binary_doc_faults([rel], BINARY_TEXT))
        if got != want:
            print("ERROR: text check self-test: %s: %d faults found, %d expected. "
                  "The -text check is broken; nothing was checked." % (what, got, want))
            return None
    return len(CASES) + len(FF_CASES) + 1 + len(EXCEPTION_CASES) + len(NOTICE_CASES) + len(BINARY_CASES)


def git(root, args, stdin=None):
    """git's output for these arguments, as bytes; None when git fails."""
    try:
        r = subprocess.run(["git", "-C", root] + args, input=stdin,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    except OSError as e:
        print("ERROR: text check: git could not be run: %s" % e)
        return None
    if r.returncode != 0:
        err = r.stderr.decode("ascii", "backslashreplace").strip()
        print("ERROR: text check: git %s failed in %s (exit %d): %s"
              % (args[0], root, r.returncode, err))
        return None
    return r.stdout


def listed(root):
    """(paths, deleted) as sorted str lists: what git tracks or would add, and
    what it lists as deleted from the working tree; None when git fails."""
    out = git(root, ["ls-files", "-z", "--cached", "--others", "--exclude-standard"])
    gone = git(root, ["ls-files", "-z", "--deleted"])
    if out is None or gone is None:
        return None
    paths = sorted(set(p.decode("utf-8", "surrogateescape") for p in out.split(b"\0") if p))
    deleted = set(p.decode("utf-8", "surrogateescape") for p in gone.split(b"\0") if p)
    return paths, deleted


def attributes(root, paths, name):
    """{path: value} of one git attribute for these paths; None when git fails."""
    stdin = b"".join(p.encode("utf-8", "surrogateescape") + b"\0" for p in paths)
    out = git(root, ["check-attr", "-z", "--stdin", name], stdin=stdin)
    if out is None:
        return None
    parts = out.split(b"\0")
    values = {}
    for i in range(0, len(parts) - 2, 3):
        values[parts[i].decode("utf-8", "surrogateescape")] = parts[i + 2].decode("ascii")
    return values


def main(argv):
    root = REPO
    only_cases = False
    args = list(argv)
    while args:
        a = args.pop(0)
        if a == "--self-test":
            only_cases = True
        elif a == "--root" and args:
            root = os.path.abspath(args.pop(0))
        else:
            print("usage: check-text.py [--self-test] [--root DIR]")
            return 2
    cases = self_test()
    if cases is None:
        return 1
    if only_cases:
        print("OK: text check self-test: %d cases" % cases)
        return 0
    entries = listed(root)
    if entries is None:
        return 1
    paths, deleted = entries
    text_attr = attributes(root, paths, "text")
    eol_attr = attributes(root, paths, "eol")
    if text_attr is None or eol_attr is None:
        return 1

    report = ["  %s: %s" % (rel, why)
              for rel, why in exception_faults(EXCEPTIONS, paths, deleted, text_attr, eol_attr)]
    report.extend("  %s: named in NOTICE_EXEMPT but not a listed file" % rel
                  for rel in sorted(NOTICE_EXEMPT) if rel not in paths)
    report.extend("  %s: %s" % (rel, why) for rel, why in binary_doc_faults(paths, text_attr))

    noticed = 0

    checked = 0
    binary = 0
    for rel in paths:
        if text_attr.get(rel) == "unset":
            binary += 1
            continue
        full = os.path.join(root, rel)
        try:
            with open(full, "rb") as f:
                data = f.read()
        except FileNotFoundError:
            if rel in deleted:
                continue
            report.append("  %s: not in the working tree, and not listed by git as deleted" % rel)
            continue
        except OSError as e:
            report.append("  %s: not read: %s" % (rel, e.strerror or e))
            continue
        kind = EXCEPTIONS.get(rel, (None,))[0]
        found = faults(data, LF if kind == LF else "crlf", kind != NON_ASCII,
                       kind == FORM_FEED)
        if needs_notice(rel, NOTICE_EXEMPT):
            noticed += 1
            found.extend(notice_faults(data))
        checked += 1
        if len(found) <= 3:
            report.extend("  %s: %s" % (rel, x) for x in found)
        else:
            report.append("  %s: %d faults; the first: %s" % (rel, len(found), found[0]))

    if checked == 0:
        print("ERROR: text check: git listed no file to read in %s" % root)
        return 1
    if report:
        print("ERROR: text check: these files are not ASCII with CRLF line endings and no "
              "control byte but TAB, CR and LF, a document lacks its notice line, or the "
              "exceptions are out of step, or a file contains merge conflict markers:")
        for r in report:
            print(r)
        print("Write a non-ASCII character out in ASCII. LF endings mostly mean a file was "
              "written or checked out without CRLF.")
        return 1
    print("OK: text check: %d files, ASCII with CRLF line endings (%d of them under a named "
          "exception); %d documents with the notice line; %d files marked -text not read "
          "(%d self-test cases)" % (checked, len(EXCEPTIONS), noticed, binary, cases))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
