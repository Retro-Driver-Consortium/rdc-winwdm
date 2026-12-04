#!/usr/bin/env python3
"""gather-fragments.py - the shared lists' fragments: a lane's additions to a
shared list (a roadmap question, an arrival manifest's row, a permitted
difference) written as a file of its own, so that two branches adding to one
list never touch the same file, and folded into the shared list at batch time.

The layout. Every fragment is a file under fragments/<lane>/, at the same path
below that folder as the shared file it adds to has below the root of the
tree: fragments/<lane>/docs/roadmap.md adds to docs/roadmap.md, and
fragments/<lane>/src/wdm/ARRIVAL.tsv to src/wdm/ARRIVAL.tsv. <lane> is the
branch's name without its "wt/" (lower-case letters, digits, ".", "_" and
"-"), so each lane writes only in a folder of its own. The shared file must be
there. fragments/README.md says what the folder is; nothing else may sit
directly in fragments/.

The forms, by the shared file's extension:

  .tsv   An arrival manifest's rows. The fragment is a manifest itself: its
         header line the shared file's, byte for byte, then rows. Both are
         held to the arrival manifests' rule: one file_here and one
         sha256_here column, no column named twice, each row the header's
         width, its file a path from the root of the tree, listed once. A row
         whose file the shared file lists takes that row's place; any other
         row is added after the shared rows. A file two fragments give, one
         differing from a shared row's file in case alone, and a row the
         shared file already holds as it is are refused.
  .json  Items added to the shared object's lists. The fragment is an object
         whose every key is a list of the shared object; its items are added
         after the shared list's, in order. An item the list already holds,
         in the shared file or an earlier fragment, is refused, and so is a
         key whose shared value is not a list. The shared file must be in the
         form written here (json.dumps with indent 2, CRLF, a final CRLF).
  .md    Blocks, each opened by one directive line:
           <!-- question N -->           a new Open question N: its lines
                                         (the first begins "N. ") go into the
                                         section "## Open questions" before the
                                         first question numbered above N, else
                                         at its end. A number the shared file
                                         or another fragment has is refused.
           <!-- note to question N -->   lines added at the end of question
                                         N's entry (the shared file's or a
                                         fragment's).
           <!-- note to task N.M -->     lines added after task N.M's line
                                         ("- [ ] N.M", "- [x] N.M" or
                                         "- [~] N.M"; N.M-R names a reading
                                         task) and the indented lines that
                                         follow it. In a fragment of
                                         docs/roadmap.md or of
                                         docs/roadmap-release-2.md a task the
                                         file does not have but the other
                                         roadmap has once goes to that other
                                         file, so a fragment written before
                                         a task moved still lands.
           <!-- end of section TITLE --> lines added at the end of the section
                                         whose heading line is TITLE exactly
                                         (as "## Status"), before the next
                                         heading of its level or above.
           <!-- end of list in section TITLE -->
                                         lines added after the last item of
                                         that section's first list (its lines
                                         "- " and the indented lines under
                                         them), as a new status line.
         A block's blank lines at its end are dropped, and at its start too
         but in an end of section's block, where a blank line first sets a
         new paragraph apart. A block with no line of text, or text before
         the first directive, is refused.

The roadmap is two files, docs/roadmap.md (release 1, with the Open questions)
and docs/roadmap-release-2.md (release 2 and later). A fragment at
fragments/<lane>/docs/roadmap-release-2.md adds to the second as one at
fragments/<lane>/docs/roadmap.md adds to the first: a note to one of its
tasks, text at the end of one of its sections. Its questions are refused (the
Open questions are in docs/roadmap.md alone).

Every fragment is ASCII with CRLF line endings, as every tracked file.

The order is fixed: lanes in the ordinal order of their folder names, and in
a lane the blocks or rows in the order written; questions by number. The same
fragments always give the same bytes.

Commands (one per run; the root is the tree this script is in unless --root):

  python scripts/gather-fragments.py check [--emit REL --out FILE]
      Every fragment read and gathered in memory; nothing written. Exit 1 with
      each fault named when a fragment is refused. A gather journal still
      pending is a fault too, since the fragments it holds are partly folded
      in already. --emit writes the gathered text of the shared file REL to
      FILE (a scratch file), for a check that reads that list.
  python scripts/gather-fragments.py gather
      The batch step: every shared file written with its fragments gathered,
      then every fragment deleted (fragments/README.md kept). Nothing is
      written when any fragment is refused. Commit what it changed.

      A gather is a transaction, so one interrupted part way can be finished
      by the next gather, and no content is gathered twice. Before the first
      shared file is written the whole plan goes to .gather-journal.json at
      the root of the tree: each shared file's text before and after, and
      each fragment's SHA-256. Every shared file is replaced whole by a
      rename of a written temporary file, so it is never half written. The
      journal goes only once every fragment is deleted.

      A gather that finds the journal finishes that plan before reading
      anything: a shared file still as it was is replaced with the planned
      text, a fragment still present is deleted if its SHA-256 is the one
      recorded, and a shared file or fragment something else changed stops
      the gather with the journal kept for a hand to settle. A journal none
      of whose shared files was written is dropped and its fragments kept,
      the gather then starting afresh, so nothing is applied twice.
  python scripts/gather-fragments.py split --lane LANE [--base REF] REL...
      For a .tsv or .json shared file a tool wrote in place (arrival.py make,
      regions --merge, refresh-arrival-sha.ps1 -Shared): the rows or items
      it added or changed against REF (default: the merge base of HEAD and
      dev) moved into fragments/LANE/REL, and the shared file put back as REF
      has it. A .tsv row goes into the lane's fragment by its key, replacing
      the fragment's row of that key. A .json list's items after REF's, less
      other lanes' fragments' items, become the whole of the lane's
      fragment: the tool read the list gathered, so an item of the fragment
      it replaced or dropped is dropped. A removed row or REF item, or any
      other change, is refused.

The checks that read these lists read them gathered: check-lists.py the
roadmap (scripts/README.md, "The shared lists' fragments"). A .tsv or .json
list added later is read through read_json and read_manifest below, as the
arrival scripts of the other RDC repositories read theirs. The same file
serves every rdc repository that has the layout.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

FRAGMENTS = "fragments"
JOURNAL = ".gather-journal.json"
TEMP_SUFFIX = ".gather-tmp"
LANE_RE = re.compile(r"^[a-z0-9][a-z0-9._-]*$")
QUESTIONS = "## Open questions"
DIRECTIVE_RE = re.compile(r"^<!-- (question (\d+)|note to question (\d+)|note to task (\d+(?:\.\d+)+(?:-R)?)|end of section (.+?)|end of list in section (.+?)) -->$")
ENTRY_RE = re.compile(r"^(\d+)\. ")
ROADMAP = "docs/roadmap.md"
ROADMAP2 = "docs/roadmap-release-2.md"
OTHER = {ROADMAP: ROADMAP2, ROADMAP2: ROADMAP}


class Refused(Exception):
    pass


# ------------------------------------------------------------ reading

def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def read_text(path, what):
    """The file's text, ASCII with CRLF endings and a final CRLF, as lines."""
    data = read_bytes(path)
    for i, b in enumerate(data):
        if b >= 0x80 or (b < 0x20 and b not in (9, 10, 13)):
            raise Refused("%s: byte 0x%02X at offset %d; a list is ASCII" % (what, b, i))
    text = data.decode("ascii")
    if re.search(r"(?<!\r)\n|\r(?!\n)", text):
        raise Refused("%s: a line ending other than CRLF" % what)
    if not text.endswith("\r\n"):
        raise Refused("%s: does not end with CRLF" % what)
    return text[:-2].split("\r\n")


def find_root(path):
    """The root of the tree a path is in: the nearest folder holding .git."""
    d = os.path.dirname(os.path.abspath(path))
    while True:
        if os.path.exists(os.path.join(d, ".git")):
            return d
        up = os.path.dirname(d)
        if up == d:
            return None
        d = up


def rel_of(root, path):
    """The path from the root of the tree, or None for a path outside it."""
    try:
        rel = os.path.relpath(os.path.abspath(path), root).replace("\\", "/")
    except ValueError:
        return None
    return None if rel == ".." or rel.startswith("../") else rel


def lanes_of(root):
    """The lanes' folders, in ordinal order, and the faults of the folder."""
    top = os.path.join(root, FRAGMENTS)
    faults = []
    if not os.path.isdir(top):
        return [], faults
    lanes = []
    for name in sorted(os.listdir(top)):
        full = os.path.join(top, name)
        if name == "README.md" and os.path.isfile(full):
            continue
        if not os.path.isdir(full) or not LANE_RE.match(name):
            faults.append("%s/%s: not a lane's folder (a folder named as the branch without wt/, "
                          "lower-case letters, digits, '.', '_' and '-')" % (FRAGMENTS, name))
            continue
        lanes.append(name)
    return lanes, faults


def fragments_by_target(root):
    """{shared rel: [(lane, fragment path)]} in lane order, and the faults."""
    lanes, faults = lanes_of(root)
    if os.path.isfile(journal_path(root)):
        faults.append("%s: a gather was interrupted; run python scripts/gather-fragments.py "
                      "gather to finish it" % JOURNAL)
    out = {}
    for lane in lanes:
        base = os.path.join(root, FRAGMENTS, lane)
        for d, dirs, files in os.walk(base):
            dirs.sort()
            for name in sorted(files):
                full = os.path.join(d, name)
                rel = os.path.relpath(full, base).replace("\\", "/")
                where = "%s/%s/%s" % (FRAGMENTS, lane, rel)
                ext = os.path.splitext(rel)[1].lower()
                if ext not in (".tsv", ".json", ".md"):
                    faults.append("%s: not a list a fragment adds to (.tsv, .json or .md)" % where)
                    continue
                if rel.split("/")[0] == FRAGMENTS:
                    faults.append("%s: a fragment of the fragments" % where)
                    continue
                if not os.path.isfile(os.path.join(root, rel)):
                    faults.append("%s: its shared file, %s, is not in the tree" % (where, rel))
                    continue
                out.setdefault(rel, []).append((lane, full))
    return out, faults


# ------------------------------------------------------------ .tsv

def path_fault(p):
    """Why a manifest's file is not a path from the root of the tree with
    forward slashes, or "" (the rule of the arrival manifest checks)."""
    if p == "" or p.startswith("/") or "\\" in p or ":" in p:
        return "'%s' is not a path from the root of the tree with forward slashes" % p
    for part in p.split("/"):
        if part in ("", ".", "..") or part.endswith(".") or part.endswith(" "):
            return "'%s' has an empty part, or one that is '.' or '..' or ends in a dot or a space" % p
    return ""


def tsv_rows(where, lines, cols, key):
    """The rows of a manifest's lines after its header, each held to the
    header's width, a path in its key column, and its key once."""
    rows = []
    seen = set()
    for n, line in enumerate(lines[1:], 2):
        f = line.split("\t")
        if len(f) != len(cols):
            raise Refused("%s: line %d has %d columns, the header %d" % (where, n, len(f), len(cols)))
        why = path_fault(f[key])
        if why:
            raise Refused("%s: line %d: %s" % (where, n, why))
        if f[key].lower() in seen:
            raise Refused("%s: line %d: %s is listed twice" % (where, n, f[key]))
        seen.add(f[key].lower())
        rows.append((n, f))
    return rows


def gather_tsv(rel, shared_lines, frags):
    """frags: [(lane, lines)]. The gathered lines."""
    head = shared_lines[0]
    cols = head.split("\t")
    # Names and files compared without case where a clash is asked about,
    # as the arrival manifest checks and Windows' own file names compare
    # them; a fragment's file differing from another in case alone is refused.
    if len(set(c.lower() for c in cols)) != len(cols):
        raise Refused("%s: its header names a column more than once" % rel)
    if "file_here" not in cols or "sha256_here" not in cols:
        raise Refused("%s: its header names no file_here or no sha256_here column" % rel)
    key = cols.index("file_here")
    rows = [f for _, f in tsv_rows(rel, shared_lines, cols, key)]
    at = dict((r[key], i) for i, r in enumerate(rows))
    folded = dict((r[key].lower(), r[key]) for r in rows)
    owner = {}
    added = []
    for lane, lines in frags:
        where = "%s/%s/%s" % (FRAGMENTS, lane, rel)
        if not lines or lines[0] != head:
            raise Refused("%s: its header is not %s's" % (where, rel))
        if len(lines) < 2:
            raise Refused("%s: holds no row" % where)
        for n, f in tsv_rows(where, lines, cols, key):
            k = f[key]
            if k.lower() in owner:
                raise Refused("%s: line %d: %s is given by %s too" % (where, n, k, owner[k.lower()]))
            owner[k.lower()] = where
            if k not in at and k.lower() in folded:
                raise Refused("%s: line %d: %s differs from %s's %s in case alone" % (where, n, k, rel, folded[k.lower()]))
            if k in at:
                if rows[at[k]] == f:
                    raise Refused("%s: line %d: the row of %s is %s's as it is" % (where, n, k, rel))
                rows[at[k]] = f
            else:
                added.append(f)
    return [head] + ["\t".join(r) for r in rows + added]


# ------------------------------------------------------------ .json

def json_text(obj):
    return json.dumps(obj, indent=2).replace("\n", "\r\n") + "\r\n"


def canon(item):
    return json.dumps(item, sort_keys=True)


def gather_json(rel, shared_lines, frags):
    text = "\r\n".join(shared_lines) + "\r\n"
    try:
        obj = json.loads(text)
    except ValueError as e:
        raise Refused("%s: not JSON: %s" % (rel, e))
    if not isinstance(obj, dict) or json_text(obj) != text:
        raise Refused("%s: not an object in the form written here (indent 2, CRLF)" % rel)
    seen = {}
    for k, v in obj.items():
        if isinstance(v, list):
            seen[k] = set(canon(i) for i in v)
    for lane, lines in frags:
        where = "%s/%s/%s" % (FRAGMENTS, lane, rel)
        try:
            frag = json.loads("\r\n".join(lines))
        except ValueError as e:
            raise Refused("%s: not JSON: %s" % (where, e))
        if not isinstance(frag, dict) or not frag:
            raise Refused("%s: not an object with at least one key" % where)
        for k in sorted(frag):
            if k not in seen:
                raise Refused("%s: %s has no list named %r" % (where, rel, k))
            if not isinstance(frag[k], list) or not frag[k]:
                raise Refused("%s: %r is not a list of one item or more" % (where, k))
            for i, item in enumerate(frag[k]):
                c = canon(item)
                if c in seen[k]:
                    raise Refused("%s: %r item %d is already in the list" % (where, k, i + 1))
                seen[k].add(c)
                obj[k].append(item)
    return json_text(obj)[:-2].split("\r\n")


# ------------------------------------------------------------ .md

def parse_md_fragment(where, lines):
    """[(kind, arg, lines)]; kind question, qnote, tnote, section."""
    blocks = []
    cur = None
    for n, line in enumerate(lines, 1):
        m = DIRECTIVE_RE.match(line)
        if m:
            if m.group(2):
                cur = ["question", int(m.group(2)), []]
            elif m.group(3):
                cur = ["qnote", int(m.group(3)), []]
            elif m.group(4):
                cur = ["tnote", m.group(4), []]
            elif m.group(5):
                cur = ["section", m.group(5), []]
            else:
                cur = ["list", m.group(6), []]
            blocks.append(cur)
        elif line.startswith("<!--"):
            raise Refused("%s: line %d: not a directive this script reads" % (where, n))
        elif cur is None:
            if line.strip():
                raise Refused("%s: line %d: text before the first directive" % (where, n))
        else:
            cur[2].append(line)
    if not blocks:
        raise Refused("%s: no directive" % where)
    out = []
    for kind, arg, body in blocks:
        # A section's lines may open with blank lines (a paragraph of its
        # own); every other block's start at its first line of text.
        while body and not body[-1].strip():
            body.pop()
        while body and kind != "section" and not body[0].strip():
            body.pop(0)
        if not any(l.strip() for l in body):
            raise Refused("%s: the block of <!-- %s %s --> holds no line" % (where, kind, arg))
        if kind == "question":
            m = ENTRY_RE.match(body[0])
            if not m or int(m.group(1)) != arg:
                raise Refused("%s: the block of question %d does not begin \"%d. \"" % (where, arg, arg))
            for line in body[1:]:
                m = ENTRY_RE.match(line)
                if m:
                    raise Refused("%s: the block of question %d holds another entry, %s" % (where, arg, m.group(1)))
        else:
            for line in body:
                if ENTRY_RE.match(line):
                    raise Refused("%s: a note or a section's lines begin an entry, %s; a question is "
                                  "written in a block of its own" % (where, line[:12]))
        out.append((kind, arg, body))
    return out


def heading_level(line):
    m = re.match(r"^(#+) ", line)
    return len(m.group(1)) if m else 0


def section_range(lines, title):
    """(first line after the heading, end) of the section whose heading line is title."""
    found = [i for i, l in enumerate(lines) if l == title]
    if len(found) != 1:
        return None
    i = found[0]
    lvl = heading_level(title)
    j = i + 1
    while j < len(lines) and not (heading_level(lines[j]) and heading_level(lines[j]) <= lvl):
        j += 1
    return i + 1, j


def last_text(lines, start, end):
    """The index after the last non-blank line in [start, end), else start."""
    k = end
    while k > start and not lines[k - 1].strip():
        k -= 1
    return k


def entries(lines, start, end):
    """[(number, first, end)] of the numbered entries in [start, end)."""
    starts = [(int(ENTRY_RE.match(lines[i]).group(1)), i) for i in range(start, end) if ENTRY_RE.match(lines[i])]
    out = []
    for n, (num, i) in enumerate(starts):
        e = starts[n + 1][1] if n + 1 < len(starts) else end
        out.append((num, i, e))
    return out


def task_rx(task):
    """The line of task N.M or N.M-R: not N.M0, N.M.x or N.M-R for N.M."""
    return re.compile(r"^- \[[ xX~]\] %s(?![\d.\-])" % re.escape(task))


def parse_md_fragments(rel, frags):
    """[(where, kind, arg, body)] of frags [(lane, lines)], lane by lane."""
    parsed = []
    for lane, flines in frags:
        where = "%s/%s/%s" % (FRAGMENTS, lane, rel)
        for b in parse_md_fragment(where, flines):
            parsed.append((where,) + b)
    return parsed


def gather_md(rel, shared_lines, frags, parsed=None):
    """The gathered lines. parsed: the blocks to gather, as
    parse_md_fragments gives them, where the caller has routed them (the two
    roadmaps); else those of frags."""
    lines = list(shared_lines)
    if parsed is None:
        parsed = parse_md_fragments(rel, frags)
    questions = sorted([p for p in parsed if p[1] == "question"], key=lambda p: p[2])
    if questions:
        rng = section_range(lines, QUESTIONS)
        if rng is None:
            raise Refused("%s: no one section %r for the questions of %s" % (rel, QUESTIONS, questions[0][0]))
        have = dict((num, rel) for num, _, _ in entries(lines, rng[0], rng[1]))
        for where, _, num, body in questions:
            if num in have:
                raise Refused("%s: question %d is in %s already" % (where, num, have[num]))
            have[num] = where
            rng = section_range(lines, QUESTIONS)
            ents = entries(lines, rng[0], rng[1])
            after = [i for n, i, _ in ents if n > num]
            at = after[0] if after else last_text(lines, rng[0], rng[1])
            lines[at:at] = body
    # Every block of one target, in lane order and then as written, joined
    # and put in at once, so that a later block never lands inside an
    # earlier one's lines (a note's blank line, a list item's unindented
    # line).
    grouped = []
    index = {}
    for where, kind, arg, body in parsed:
        if kind == "question":
            continue
        if (kind, arg) not in index:
            index[(kind, arg)] = len(grouped)
            grouped.append([where, kind, arg, []])
        grouped[index[(kind, arg)]][3].extend(body)
    for where, kind, arg, body in grouped:
        if kind == "qnote":
            rng = section_range(lines, QUESTIONS)
            ent = [e for e in (entries(lines, rng[0], rng[1]) if rng else []) if e[0] == arg]
            if len(ent) != 1:
                raise Refused("%s: a note to question %d, which %s does not have once" % (where, arg, rel))
            at = last_text(lines, ent[0][1], ent[0][2])
            lines[at:at] = body
        elif kind == "tnote":
            rx = task_rx(arg)
            hits = [i for i, l in enumerate(lines) if rx.match(l)]
            if len(hits) != 1:
                raise Refused("%s: a note to task %s, which %s does not have once" % (where, arg, rel))
            at = hits[0] + 1
            while at < len(lines) and lines[at][:1] in (" ", "\t") and lines[at].strip():
                at += 1
            lines[at:at] = body
        elif kind == "section":
            rng = section_range(lines, arg)
            if rng is None:
                raise Refused("%s: no one heading line %r in %s" % (where, arg, rel))
            at = last_text(lines, rng[0], rng[1])
            lines[at:at] = body
        elif kind == "list":
            rng = section_range(lines, arg)
            first = [i for i in range(rng[0], rng[1]) if lines[i].startswith("- ")] if rng else []
            if not first:
                raise Refused("%s: no one heading line %r with a list in %s" % (where, arg, rel))
            at = first[0] + 1
            while at < rng[1] and (lines[at].startswith("- ") or (lines[at][:1] in (" ", "	") and lines[at].strip())):
                at += 1
            lines[at:at] = body
    return lines


# ------------------------------------------------------------ the journal

def journal_path(root):
    return os.path.join(root, JOURNAL)


def remove_fragment(path):
    os.remove(path)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def journal_text(plan):
    return json.dumps(plan, indent=2).replace("\n", "\r\n") + "\r\n"


def write_atomic(path, data):
    """Write data to path so that a reader finds the old bytes or the new
    ones, never a part: a temporary file in the same folder, flushed to the
    disk, renamed over the file."""
    tmp = path + TEMP_SUFFIX
    try:
        with open(tmp, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except OSError:
        if os.path.isfile(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
        raise


def journal_plan(root, texts, by):
    """The plan: each shared file's bytes before and its gathered text after,
    and each fragment's path and SHA-256, in the gather's order."""
    shared = {}
    for rel in sorted(texts):
        shared[rel] = {"before": digest(read_bytes(os.path.join(root, *rel.split("/")))),
                       "text": texts[rel]}
    fragments = []
    for rel in sorted(by):
        for lane, p in by[rel]:
            fragments.append({"path": os.path.relpath(p, root).replace("\\", "/"),
                              "sha256": digest(read_bytes(p))})
    return {"version": 1, "shared": shared, "fragments": fragments}


def journal_read(root):
    """The journal's plan, held to the form this script writes, so that a
    damaged or hand-edited journal writes and removes nothing."""
    try:
        plan = json.loads(read_bytes(journal_path(root)).decode("ascii"))
        if (not isinstance(plan, dict) or plan.get("version") != 1
                or not isinstance(plan.get("shared"), dict)
                or not isinstance(plan.get("fragments"), list)):
            raise ValueError("not version 1 with a shared object and a list of fragments")
        for rel, ent in plan["shared"].items():
            why = path_fault(rel) if isinstance(rel, str) else "not a path"
            if why or rel.split("/")[0] == FRAGMENTS:
                raise ValueError("shared file %r: %s"
                                 % (rel, why or "a path under fragments/"))
            if (not isinstance(ent, dict) or not isinstance(ent.get("before"), str)
                    or not isinstance(ent.get("text"), str)):
                raise ValueError("shared file %r: no before and text" % rel)
            ent["text"].encode("ascii")
        for ent in plan["fragments"]:
            if (not isinstance(ent, dict) or not isinstance(ent.get("path"), str)
                    or not isinstance(ent.get("sha256"), str)):
                raise ValueError("a fragment is not an object with a path and a sha256")
            why = path_fault(ent["path"])
            parts = ent["path"].split("/")
            if why or parts[0] != FRAGMENTS or len(parts) < 3:
                raise ValueError("%r is not a fragment's path: %s"
                                 % (ent["path"], why or "not below fragments/<lane>/"))
    except (OSError, ValueError, KeyError, TypeError, UnicodeDecodeError) as e:
        raise Refused("%s: not a journal this script wrote (%s); a gather was interrupted; "
                      "settle it and remove the file by hand" % (JOURNAL, e))
    return plan


def recover(root):
    """Finish a gather an interruption cut short: the line for the report,
    or None when no journal is pending.

    The writes happen before any fragment is deleted, so a shared file is
    either the plan's before or its after, and a fragment present is one the
    plan still had. A plan whose shared files were all untouched never
    reached a fragment's deletion: it is dropped whole and the fragments
    kept, so the gather that follows applies them once. One whose shared
    files were written is finished: the untouched ones are written, then the
    fragments recorded and unchanged are deleted. Anything else is a hand's
    to settle, and the journal stays."""
    if not os.path.isfile(journal_path(root)):
        return None
    plan = journal_read(root)
    state = {}
    for rel in sorted(plan["shared"]):
        try:
            data = read_bytes(os.path.join(root, *rel.split("/")))
        except OSError as e:
            raise Refused("%s: %s cannot be read (%s), so the interrupted gather cannot be "
                          "finished; the journal is kept" % (JOURNAL, rel, e))
        if data == plan["shared"][rel]["text"].encode("ascii"):
            state[rel] = "written"
        elif digest(data) == plan["shared"][rel]["before"]:
            state[rel] = "untouched"
        else:
            state[rel] = "changed"
    changed = [rel for rel in sorted(state) if state[rel] == "changed"]
    if changed:
        raise Refused("%s: %s changed after the interrupted gather, so it cannot be finished; "
                      "the journal is kept for a hand to settle" % (JOURNAL, ", ".join(changed)))
    if "written" not in state.values():
        os.remove(journal_path(root))
        return ("dropped the journal of an interrupted gather that had written no shared "
                "list; its fragments are kept")
    changed = [ent["path"] for ent in plan["fragments"]
               if os.path.isfile(os.path.join(root, *ent["path"].split("/")))
               and digest(read_bytes(os.path.join(root, *ent["path"].split("/")))) != ent["sha256"]]
    if changed:
        raise Refused("%s: %s changed after the interrupted gather, so it cannot be finished; "
                      "the journal is kept for a hand to settle" % (JOURNAL, ", ".join(changed)))
    for rel in sorted(state):
        if state[rel] == "untouched":
            write_atomic(os.path.join(root, *rel.split("/")),
                         plan["shared"][rel]["text"].encode("ascii"))
    removed = 0
    for ent in plan["fragments"]:
        p = os.path.join(root, *ent["path"].split("/"))
        if os.path.isfile(p):
            remove_fragment(p)
            removed += 1
    os.remove(journal_path(root))
    prune_lanes(root)
    return ("finished an interrupted gather: %d shared list(s), %d fragment(s) removed"
            % (len(state), removed))


def prune_lanes(root):
    """Remove the lanes' folders a gather emptied, keeping fragments/."""
    top = os.path.join(root, FRAGMENTS)
    if not os.path.isdir(top):
        return
    for d, dirs, files in sorted(os.walk(top, topdown=False), key=lambda t: -len(t[0])):
        if d != top and not os.listdir(d):
            os.rmdir(d)


# ------------------------------------------------------------ gathering

GATHER = {".tsv": gather_tsv, ".json": gather_json, ".md": gather_md}


def gathered_lines(root, rel, frags):
    """The shared file's lines with frags [(lane, path)] gathered."""
    shared = read_text(os.path.join(root, rel), rel)
    if not frags:
        return shared
    read = [(lane, read_text(p, "%s/%s/%s" % (FRAGMENTS, lane, rel))) for lane, p in frags]
    return GATHER[os.path.splitext(rel)[1].lower()](rel, shared, read)


def routed_roadmaps(root, by):
    """({roadmap: [blocks]}, [faults]) for the two roadmaps' fragments: the
    blocks of the fragments of each, but a note to a task the file has not
    once and the other roadmap has once, which goes to the other. Only the
    roadmaps with a block of their own or one routed to them are returned."""
    out = {}
    faults = []
    texts = {}
    for rel in (ROADMAP, ROADMAP2):
        if os.path.isfile(os.path.join(root, rel)):
            try:
                texts[rel] = read_text(os.path.join(root, rel), rel)
            except Refused as e:
                faults.append(str(e))
    keyed = {}
    for n, rel in enumerate((ROADMAP, ROADMAP2)):
        if not by.get(rel) or rel not in texts:
            continue
        for lane, p in by[rel]:
            try:
                blocks = parse_md_fragments(
                    rel, [(lane, read_text(p, "%s/%s/%s" % (FRAGMENTS, lane, rel)))])
            except Refused as e:
                faults.append(str(e))
                continue
            for seq, b in enumerate(blocks):
                to = rel
                if b[1] == "tnote":
                    rx = task_rx(b[2])
                    here = [l for l in texts[rel] if rx.match(l)]
                    there = [l for l in texts.get(OTHER[rel], []) if rx.match(l)]
                    if not here and len(there) == 1:
                        to = OTHER[rel]
                # Lane order first, as every gather has it, whichever roadmap
                # the lane wrote its fragment for; then the file, then as written.
                keyed.setdefault(to, []).append(((lane, n, seq), b))
    for to in keyed:
        out[to] = [b for _, b in sorted(keyed[to], key=lambda kb: kb[0])]
    return out, faults


def gather_all(root):
    """({rel: gathered text}, [faults], {rel: [(lane, path)]}). The two
    roadmaps are gathered together: a note to a task of the one that the
    fragment's own roadmap lacks goes to the one that has it."""
    by, faults = fragments_by_target(root)
    out = {}
    routed, more = routed_roadmaps(root, by)
    faults.extend(more)
    for rel in sorted(by):
        if rel in OTHER:
            continue
        try:
            out[rel] = "\r\n".join(gathered_lines(root, rel, by[rel])) + "\r\n"
        except Refused as e:
            faults.append(str(e))
    for rel in sorted(routed):
        try:
            shared = read_text(os.path.join(root, rel), rel)
            out[rel] = "\r\n".join(gather_md(rel, shared, None, routed[rel])) + "\r\n"
        except Refused as e:
            faults.append(str(e))
    return out, faults, by


def gathered_text(path, root=None):
    """The text of the shared file at path with its fragments gathered; the
    file's own text when it has none. A refused fragment stops the run."""
    root = root or find_root(path)
    if root is None or not os.path.isdir(os.path.join(root, FRAGMENTS)):
        with open(path, "rb") as f:
            return f.read().decode("ascii")
    if os.path.isfile(journal_path(root)):
        sys.exit("gather-fragments: %s: a gather was interrupted; run gather to finish it"
                 % JOURNAL)
    rel = rel_of(root, path)
    if rel in OTHER:
        texts, faults, _ = gather_all(root)
        if faults:
            sys.exit("gather-fragments: %s" % faults[0])
        if rel in texts:
            return texts[rel]
    by = fragments_by_target(root)[0] if rel else {}
    if not by.get(rel):
        with open(path, "rb") as f:
            return f.read().decode("ascii")
    try:
        return "\r\n".join(gathered_lines(root, rel, by[rel])) + "\r\n"
    except Refused as e:
        sys.exit("gather-fragments: %s" % e)


def read_json(path, root=None):
    """A JSON list file as the arrival scripts read it, fragments gathered."""
    return json.loads(gathered_text(path, root))


def read_manifest(path, root=None):
    """An arrival manifest's rows as dicts by column, fragments gathered (the
    form of rdc-usb-core's strip_compare.read_manifest)."""
    lines = gathered_text(path, root).split("\r\n")
    head = lines[0].split("\t")
    return [dict(zip(head, l.split("\t"))) for l in lines[1:] if l]


# ------------------------------------------------------------ split

def git_show(root, ref, rel):
    p = subprocess.run(["git", "-C", root, "show", "%s:%s" % (ref, rel)],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise Refused("%s: not in %s" % (rel, ref))
    # git keeps the text with LF where .gitattributes says so; the tree's
    # files, and so this script, are CRLF.
    return p.stdout.decode("ascii").replace("\r\n", "\n").replace("\n", "\r\n")


def default_base(root):
    p = subprocess.run(["git", "-C", root, "merge-base", "HEAD", "dev"],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise Refused("no merge base of HEAD and dev; name --base")
    return p.stdout.decode("ascii").strip()


def split_one(root, lane, base, rel, by):
    ext = os.path.splitext(rel)[1].lower()
    if ext not in (".tsv", ".json"):
        raise Refused("%s: split takes a .tsv or .json list; write a .md fragment by hand" % rel)
    old = git_show(root, base, rel)
    now = "\r\n".join(read_text(os.path.join(root, rel), rel)) + "\r\n"
    # A .json list written back to the base's still says what the lane's
    # items are now (none), so only a .tsv stops here.
    if now == old and ext == ".tsv":
        return 0
    others = [(l, read_text(p, "%s/%s/%s" % (FRAGMENTS, l, rel))) for l, p in by.get(rel, []) if l != lane]
    mine_path = os.path.join(root, FRAGMENTS, lane, *rel.split("/"))
    mine = read_text(mine_path, mine_path) if os.path.isfile(mine_path) else None
    moved = 0
    if ext == ".tsv":
        olines = old[:-2].split("\r\n")
        nlines = now[:-2].split("\r\n")
        if olines[0] != nlines[0]:
            raise Refused("%s: its header changed; that is not a row to move" % rel)
        cols = olines[0].split("\t")
        if "file_here" not in cols:
            raise Refused("%s: its header names no file_here column" % rel)
        key = cols.index("file_here")
        orows = dict((l.split("\t")[key], l) for l in olines[1:])
        nkeys = set(l.split("\t")[key] for l in nlines[1:])
        gone = [k for k in orows if k not in nkeys]
        if gone:
            raise Refused("%s: rows removed (%s); a fragment cannot remove a row" % (rel, ", ".join(sorted(gone))))
        taken = set()
        for _, ls in others:
            taken.update(l for l in ls[1:])
        rows = mine[1:] if mine else []
        mkeys = dict((l.split("\t")[key], i) for i, l in enumerate(rows))
        for l in nlines[1:]:
            k = l.split("\t")[key]
            if orows.get(k) == l or l in taken:
                continue
            if k in mkeys:
                rows[mkeys[k]] = l
            else:
                mkeys[k] = len(rows)
                rows.append(l)
            moved += 1
        out = [olines[0]] + rows
    else:
        o = json.loads(old)
        n = json.loads(now)
        if set(o) != set(n) or any(not isinstance(o[k], list) and o[k] != n[k] for k in o):
            raise Refused("%s: a change other than items added to its lists" % rel)
        # The list as the tool wrote it is the whole of this lane's items: the
        # arrival tools read it gathered, the lane's fragment with it, so an
        # item of the fragment that the tool replaced or dropped is gone from
        # it, and is dropped from the fragment too.
        taken = set()
        for _, ls in others:
            for k, v in json.loads("\r\n".join(ls)).items():
                taken.update((k, canon(i)) for i in v)
        frag = {}
        for k in sorted(o):
            if not isinstance(o[k], list):
                continue
            if n[k][:len(o[k])] != o[k]:
                raise Refused("%s: %r changed other than by items added at its end" % (rel, k))
            have = set()
            for item in n[k][len(o[k]):]:
                c = canon(item)
                if (k, c) in taken or c in have:
                    continue
                frag.setdefault(k, []).append(item)
                have.add(c)
                moved += 1
        before = json.loads("\r\n".join(mine)) if mine else {}
        out = json_text(frag)[:-2].split("\r\n") if frag else []
        if frag == before:
            moved = 0
        elif not frag:
            os.remove(mine_path)
    if moved:
        os.makedirs(os.path.dirname(mine_path), exist_ok=True)
        with open(mine_path, "wb") as f:
            f.write(("\r\n".join(out) + "\r\n").encode("ascii"))
    with open(os.path.join(root, rel), "wb") as f:
        f.write(old.encode("ascii"))
    return moved


# ------------------------------------------------------------ commands

def main(argv=None):
    ap = argparse.ArgumentParser(description="The shared lists' fragments (scripts/README.md).")
    ap.add_argument("command", choices=["check", "gather", "split"])
    ap.add_argument("files", nargs="*")
    ap.add_argument("--root", default=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")))
    ap.add_argument("--emit")
    ap.add_argument("--out")
    ap.add_argument("--lane")
    ap.add_argument("--base")
    args = ap.parse_args(argv)
    root = os.path.abspath(args.root)
    if args.command == "split":
        if not args.lane or not LANE_RE.match(args.lane) or not args.files:
            print("ERROR: split needs --lane LANE (the branch without wt/) and one shared list or more")
            return 1
        try:
            base = args.base or default_base(root)
            if os.path.isfile(journal_path(root)):
                print("ERROR: split: %s: a gather was interrupted; run gather to finish it"
                      % JOURNAL)
                return 1
            by, faults = fragments_by_target(root)
            total = 0
            for f in args.files:
                rel = f.replace("\\", "/")
                n = split_one(root, args.lane, base, rel, by)
                print("%s: %d row(s) or item(s) moved to %s/%s/%s" % (rel, n, FRAGMENTS, args.lane, rel))
                total += n
        except Refused as e:
            print("ERROR: split: %s" % e)
            return 1
        print("OK: split: %d moved" % total)
        return 0
    if (args.emit is None) != (args.out is None) or (args.emit and args.command != "check"):
        print("ERROR: --emit and --out go together, with check")
        return 1
    if args.command == "gather":
        # A journal from an interrupted gather is finished first, so the
        # fragments it settled are never read a second time.
        try:
            note = recover(root)
        except (Refused, OSError) as e:
            print("ERROR: gather: %s" % e)
            return 1
        if note:
            print("OK: %s" % note)
    texts, faults, by = gather_all(root)
    nfrag = sum(len(v) for v in by.values())
    if faults:
        for f in faults:
            print("ERROR: %s" % f)
        print("ERROR: fragments: %d refused; nothing %s" % (len(faults), "written" if args.command == "gather" else "gathered"))
        return 1
    if args.command == "check":
        if args.emit:
            rel = args.emit.replace("\\", "/")
            try:
                text = texts.get(rel) or "\r\n".join(read_text(os.path.join(root, rel), rel)) + "\r\n"
            except (Refused, IOError, OSError) as e:
                print("ERROR: --emit %s: %s" % (rel, e))
                return 1
            with open(args.out, "wb") as f:
                f.write(text.encode("ascii"))
        print("OK: fragments: %d fragment(s) of %d shared list(s), each gathers" % (nfrag, len(by)))
        return 0
    # The transaction: the plan on the disk before the first shared file is
    # replaced, and removed only once every fragment is deleted, so that the
    # next gather can finish this one (recover above).
    planned = False
    try:
        if by:
            write_atomic(journal_path(root), journal_text(journal_plan(root, texts, by)).encode("ascii"))
            planned = True
        for rel in sorted(texts):
            write_atomic(os.path.join(root, rel), texts[rel].encode("ascii"))
        for rel in sorted(by):
            for lane, p in by[rel]:
                if os.path.isfile(p):
                    remove_fragment(p)
                print("gathered %s/%s/%s into %s" % (FRAGMENTS, lane, rel, rel))
        if by:
            os.remove(journal_path(root))
            prune_lanes(root)
    except OSError as e:
        if planned:
            print("ERROR: gather: %s; %s is kept, and the next gather finishes it"
                  % (e, JOURNAL))
        else:
            print("ERROR: gather: %s; no shared list was written" % e)
        return 1
    print("OK: gathered %d fragment(s) into %d shared list(s); commit them" % (nfrag, len(by)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
