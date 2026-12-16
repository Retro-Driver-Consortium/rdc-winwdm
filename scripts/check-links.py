#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check local Markdown and HTML links without fetching external URLs."""

from html import unescape
from html.parser import HTMLParser
from pathlib import Path
import re
import string
import subprocess
import sys
from urllib.parse import unquote


REPO = Path(__file__).resolve().parents[1]
ROOT_DOCS = {"README.md", "AGENTS.md"}

# Documents whose broken links are tolerated for now; empty since record 0172.
PENDING = set()

FENCE = re.compile(r"^ {0,3}(`{3,}|~{3,})(.*)$")
CODE = re.compile(r"(?<!`)(`+)(?!`)(?:(?!\n[ \t]*\n).)*?(?<!`)\1(?!`)", re.S)
COMMENT = re.compile(r"<!--.*?(?:-->|$)", re.S)
ESCAPE = re.compile(r"\\([" + re.escape(string.punctuation) + r"])")
ATX = re.compile(r"^ {0,3}#{1,6}(?:[ \t]+(.*)|$)")
SETEXT = re.compile(r"^ {0,3}(?:=+|-+)[ \t]*$")
TAG = re.compile(r"""</?[a-zA-Z][\w:-]*(?=[\s/>])(?:[^<>"']|"[^"]*"|'[^']*')*>""")
EXTERNAL = re.compile(r"^(?:[a-zA-Z][a-zA-Z0-9+.-]*:|//)")
# A link label may contain balanced brackets, including a linked image.
LABEL = r"\[(?:\\.|[^\[\]\\]|\[(?:\\.|[^\[\]\\])*\])*\]"
LINK = re.compile(r"(?<![\\!])(?=!?(" + LABEL + r")\()")
REFERENCE = re.compile(r"^ {0,3}" + LABEL + r":[ \t]*(?:\n[ \t]*)?", re.M)
TITLE = re.compile(r"""(?:\s+(?:"[^"]*"|'[^']*'|\([^()]*\)))?\s*\)""")


def blank(match):
    """Keep offsets and line breaks so diagnostics point to the source."""
    return re.sub(r"[^\n]", " ", match.group())


def prose(document):
    """Blank comments and fenced or indented code blocks."""
    lines = []
    fence = ""
    in_indent = False
    for line in document.splitlines(keepends=True):
        mark = FENCE.match(line)
        if fence:
            lines.append(re.sub(r"[^\n]", " ", line))
            if (mark and mark[1][0] == fence[0] and len(mark[1]) >= len(fence)
                    and not mark[2].strip()):
                fence = ""
        elif mark:
            fence = mark[1]
            lines.append(re.sub(r"[^\n]", " ", line))
        elif line.startswith(("    ", "\t")) and (
                in_indent or not lines or not lines[-1].strip()):
            in_indent = True
            lines.append(re.sub(r"[^\n]", " ", line))
        else:
            in_indent = False
            lines.append(line)
    return COMMENT.sub(blank, "".join(lines))


def destination(source, start):
    """Read a Markdown destination, including angle form and balanced parens."""
    if source.startswith("<", start):
        end = source.find(">", start + 1)
        if end >= 0 and "\n" not in source[start:end]:
            return source[start + 1:end], end + 1
        return None
    end = start
    depth = 0
    while end < len(source):
        char = source[end]
        if char.isspace() or (char == ")" and not depth):
            break
        if char == "\\" and end + 1 < len(source) and source[end + 1] in string.punctuation:
            end += 2
            continue
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
        end += 1
    if not depth:
        return source[start:end], end
    return None


class HtmlLinks(HTMLParser):
    def __init__(self):
        super().__init__()
        self.anchors = set()
        self.targets = []

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "a":
            self.anchors.update(attrs[key] for key in ("id", "name") if attrs.get(key))
        key = {"a": "href", "img": "src"}.get(tag)
        if key and attrs.get(key) is not None:
            self.targets.append(attrs[key])


def markup(source):
    """Return local link candidates with offsets, and explicit HTML anchors."""
    targets = []
    # Strip code in labels and examples while keeping destinations unchanged.
    visible = CODE.sub(blank, source)
    html = HtmlLinks()
    for match in TAG.finditer(visible):
        html.feed(source[match.start():match.end()])
        targets.extend((match.start(), target) for target in html.targets)
        html.targets.clear()

    # A reference link or image takes its destination from its definition.
    for match in REFERENCE.finditer(visible):
        parsed = destination(source, match.end())
        if parsed and parsed[0]:
            targets.append((match.start(), unescape(ESCAPE.sub(r"\1", parsed[0]))))
    for match in LINK.finditer(visible):
        # Use the source after the opener so inline code masking cannot move
        # the start of the destination.
        start = match.end(1) + 1
        while start < len(source) and source[start].isspace():
            start += 1
        parsed = destination(source, start)
        if parsed and TITLE.match(source, parsed[1]):
            targets.append((match.start(), unescape(ESCAPE.sub(r"\1", parsed[0]))))
    return sorted(targets), html.anchors


def slug(heading):
    """GitHub removes punctuation and turns each space into a hyphen."""
    # Protect code spans while removing the surrounding inline markup.
    code_spans = []

    def keep_code(match):
        code_spans.append(match[0].strip("`").strip())
        return "\0%d\0" % (len(code_spans) - 1)

    heading = CODE.sub(keep_code, heading)
    heading = TAG.sub("", heading)
    heading = re.sub(r"!?(" + LABEL + r")(?:\([^)]*\)|" + LABEL + r")",
                     lambda match: match[1][1:-1], heading)
    heading = re.sub(r"(?<!\w)(_+)(?=\S)(.+?)(?<=\S)\1(?!\w)", r"\2", heading)
    plain = re.sub(r"\0(\d+)\0", lambda match: code_spans[int(match[1])], heading)
    return re.sub(r"[^\w -]", "", unescape(plain).strip().lower()).replace(" ", "-")


def headings(source):
    """GitHub suffixes repeated slugs and skips suffixes already in use."""
    used = set()
    previous = ""
    for line in source.splitlines():
        atx = ATX.match(line)
        if atx:
            heading = re.sub(r"(?:^|[ \t]+)#+[ \t]*$", "", atx[1] or "")
        elif SETEXT.fullmatch(line) and previous:
            heading = previous
        else:
            previous = line.strip() if not re.match(r"^\s*(?:[>|#-]|\d+[.)] )", line) else ""
            continue
        base = slug(heading)
        name = base
        number = 0
        while name in used:
            number += 1
            name = "%s-%d" % (base, number)
        used.add(name)
        previous = ""
    return used


def local_target(root, document, target):
    """Return the local path and decoded fragment, or None for a URL."""
    if EXTERNAL.match(target):
        return None
    path, _, fragment = target.partition("#")
    path = unquote(path.partition("?")[0])
    if not path:
        return root / document, unquote(fragment)
    if "\\" in path or ":" in path or "\0" in path:
        return root.parent, unquote(fragment)
    parent = root if path.startswith("/") else (root / document).parent
    return (parent / path.lstrip("/")).resolve(), unquote(fragment)


def faults(root, sources, pending):
    """Yield diagnostics and whether their source is temporarily pending."""
    anchors = {}
    links = {}
    for document, source in sources.items():
        links[document], explicit = markup(source)
        anchors[root / document] = explicit | headings(source)
    for document, targets in links.items():
        source = sources[document]
        for offset, target in targets:
            local = local_target(root, document, target)
            if local is None:
                continue
            path, fragment = local
            if not path.is_relative_to(root) or not path.exists():
                reason = "target does not exist"
            elif fragment:
                if path not in anchors:
                    suffix = path.suffix.lower()
                    data = (path.read_text(encoding="utf-8")
                            if path.is_file() and suffix in {".md", ".html", ".htm", ".svg"}
                            else "")
                    body = prose(data) if suffix == ".md" else data
                    _, explicit = markup(body)
                    anchors[path] = explicit | (headings(body) if suffix == ".md" else set())
                if fragment in anchors[path]:
                    continue
                reason = "anchor does not exist"
            else:
                continue
            line = source.count("\n", 0, offset) + 1
            yield (document in pending, "  %s:%d: %s: %s" % (document, line, reason, target))


def documents(root):
    """Read tracked and unignored new documents, with shared lists gathered."""
    try:
        subprocess.run(["git", "-C", str(root), "rev-parse", "--git-dir"],
                       check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    except (OSError, subprocess.CalledProcessError):
        print("link check: git rev-parse failed; reading documents from disk", file=sys.stderr)
        names = set(ROOT_DOCS)
        for path in (root / "docs").rglob("*.md"):
            names.add(path.relative_to(root).as_posix())
    else:
        result = subprocess.run(
            ["git", "-C", str(root), "ls-files", "-z", "--cached", "--others",
             "--exclude-standard", "--", "README.md", "AGENTS.md", "docs"],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        names = set(result.stdout.decode("utf-8", "surrogateescape").split("\0"))
    names = sorted(name for name in names if name in ROOT_DOCS
                   or (name.startswith("docs/") and name.endswith(".md")))

    gathered = {}
    if (root / "fragments").is_dir():
        from importlib.util import module_from_spec, spec_from_file_location
        spec = spec_from_file_location("gather_fragments", root / "scripts/gather-fragments.py")
        gather = module_from_spec(spec)
        spec.loader.exec_module(gather)
        gathered, problems, _ = gather.gather_all(str(root))
        if problems:
            raise ValueError("fragments do not gather:\n" + "\n".join(problems))

    sources = {}
    for name in names:
        path = root / name
        if path.is_file():
            source = gathered[name] if name in gathered else path.read_text(encoding="utf-8")
            sources[name] = prose(source.replace("\r\n", "\n"))
    if ROOT_DOCS - sources.keys():
        raise ValueError("README.md or AGENTS.md is missing")
    return sources


def self_test():
    def links(source):
        return [target for _, target in markup(prose(source))[0]]

    cases = [
        ("links, image, title and linked image",
         links('[text](one.md#part "title") ![alt](two.png) [![alt](a.png)](three.md)'),
         ["one.md#part", "two.png", "three.md", "a.png"]),
        ("angle, balanced and escaped destinations",
         links(r"[one](<one two.md>) [two](a(b).md) [three](a\(b\).md)"),
         ["one two.md", "a(b).md", "a(b).md"]),
        ("reference links and images",
         links("[one][id] ![two][img]\n\n[id]: one.md\n[img]:\n  pic.png 'title'"),
         ["one.md", "pic.png"]),
        ("HTML links and images",
         links('<a href="one.md?a=1&amp;b=2">one</a><img\n src=two.png>'),
         ["one.md?a=1&b=2", "two.png"]),
        ("literal examples",
         links("~~~md\n[x](missing.md)\n~~~\n\n    [x](missing.md)\n\n"
               "\x60[x](missing.md)\x60 <!-- <img src=bad.png> -->\n[x](good.md)"),
         ["good.md"]),
        ("GitHub slugs and duplicate suffixes",
         headings("# A, B & C ###\n# A, B & C\n# A B C-2\n# A, B & C\n"
                  "An _Example_ with \x60Rtl_Copy\x60\n---\n## [One](a.md) + **two**"),
         {"a-b--c", "a-b--c-1", "a-b-c-2", "a-b--c-2", "an-example-with-rtl_copy", "one--two"}),
        ("a literal tag in a heading", headings("# `<tag>` and _WDM_"), {"tag-and-wdm"}),
        ("duplicate slugs with a reserved suffix",
         headings("# Part\n# Part-1\n# Part"), {"part", "part-1", "part-2"}),
        ("explicit HTML anchors",
         markup('<a name=Old></a><a id="A&amp;B" href="#Old"></a>')[1],
         {"Old", "A&B"}),
        ("external URLs",
         [local_target(REPO, "README.md", url)
          for url in ("https://example.test/", "//example.test/", "mailto:a@example.test")],
         [None, None, None]),
        ("decoded paths and fragments",
         local_target(REPO, "docs/using/install.md", "../one%20two.md?raw=1#a%2Db"),
         (REPO / "docs/one two.md", "a-b")),
        ("missing paths and anchors, with pending diagnostics",
         [(pending, report.split(": ", 1)[1]) for pending, report in faults(REPO, {
             "README.md": "# Part\n[x](#part) [x](#absent)\n",
             "docs/example.md": "[x](../README.md#part) [x](../no-such-link-fixture.md)\n",
         }, {"README.md"})],
         [(True, "anchor does not exist: #absent"),
          (False, "target does not exist: ../no-such-link-fixture.md")]),
    ]
    for what, got, want in cases:
        if got != want:
            print("ERROR: link check self-test: %s: got %r, expected %r" % (what, got, want))
            return None
    return len(cases)


def main(argv):
    if argv not in ([], ["--self-test"]):
        print("usage: check-links.py [--self-test]")
        return 2
    cases = self_test()
    if cases is None:
        return 1
    if argv:
        print("OK: link check self-test: %d cases" % cases)
        return 0
    try:
        sources = documents(REPO)
        problems = list(faults(REPO, sources, PENDING))
    except subprocess.CalledProcessError as error:
        print("ERROR: link check: git failed: %s" %
              error.stderr.decode("utf-8", "backslashreplace").strip(), file=sys.stderr)
        return 1
    except (OSError, ValueError) as error:
        print("ERROR: link check: %s" % error, file=sys.stderr)
        return 1
    errors = 0
    waiting = 0
    for pending, report in problems:
        print(("PENDING" if pending else "ERROR") + report)
        errors += not pending
        waiting += pending
    print("%s: link check: %d documents, %d broken links, %d pending (%d self-test cases)"
          % ("ERROR" if errors else "OK", len(sources), errors, waiting, cases))
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
