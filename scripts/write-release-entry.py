#!/usr/bin/env python3
"""Write a release entry from a release.py archive, without changing the archive.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from urllib.parse import quote
import zipfile

ROOT = Path(__file__).resolve().parent.parent
NOTICE = ("Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. "
          "Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.")


def safe_name(name):
    # Names are archive-relative facts, never paths on the build host.
    if (not re.fullmatch(r"[A-Za-z0-9_./ +()-]+", name)
            or any(part in ("", ".", "..") for part in name.split("/"))):
        raise ValueError("invalid relative file name")
    return name


def digest(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        h.update(block)
    return h.hexdigest()


def archive_rows(stream):
    with zipfile.ZipFile(stream) as archive:
        names = archive.namelist()
        if len(set(names)) != len(names):
            raise ValueError("duplicate archive member")
        # The kit zip (release.py) has its files at the root with SHA256SUMS
        # beside them; the older archive held them under WINWDM/bin/.
        kit = "SHA256SUMS" in names
        base = "" if kit else "WINWDM/"
        if base + "SHA256SUMS" not in names:
            raise ValueError("archive lacks %sSHA256SUMS" % base)
        sums = {}
        for line in archive.read(base + "SHA256SUMS").decode("ascii").splitlines():
            match = re.fullmatch(r"([0-9a-fA-F]{64})  (.+)", line)
            if not match:
                raise ValueError("invalid SHA256SUMS line")
            h, name = match.groups()
            safe_name(name)
            if name in sums:
                raise ValueError("duplicate SHA256SUMS name")
            sums[name] = h.lower()
        rows = []
        for member in archive.infolist():
            if member.is_dir() or member.filename == base + "SHA256SUMS":
                continue
            if not kit and not member.filename.startswith("WINWDM/bin/"):
                continue
            name = safe_name(member.filename[len(base):])
            expected = sums.pop(name, None)
            if expected is None:
                raise ValueError("missing SHA256SUMS line: " + name)
            with archive.open(member) as data:
                h = digest(data)
            if h != expected:
                raise ValueError("SHA256SUMS mismatch: " + name)
            rows.append((name, member.file_size, h))
        for name in sums:
            if kit or name.startswith("bin/"):
                raise ValueError("missing archive member: " + name)
        if not rows:
            raise ValueError("archive has no release files")
        return sorted(rows)


def manifest_rows(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if not lines or not lines[0].startswith("rc manifest: "):
        raise ValueError("invalid rc manifest header")
    lines = lines[1:]
    count = None
    if lines and lines[0].startswith("files: "):
        if not re.fullmatch(r"files: [0-9]+", lines[0]):
            raise ValueError("invalid rc manifest count")
        count = int(lines.pop(0)[7:])
    rows = []
    names = set()
    for line in lines:
        fields = line.split("\t")
        if (len(fields) != 3 or not re.fullmatch(r"[0-9]+", fields[1])
                or not re.fullmatch(r"[0-9a-fA-F]{64}", fields[2])):
            raise ValueError("invalid rc manifest row")
        name, size, h = fields
        safe_name(name)
        if name in names:
            raise ValueError("duplicate rc manifest name")
        names.add(name)
        rows.append((name, int(size), h.lower()))
    if count is not None and count != len(rows):
        raise ValueError("rc manifest count mismatch")
    return sorted(rows)


def table(rows):
    return ["| File | Size | SHA-256 |", "|---|---|---|"] + [
        "| `%s` | %d | `%s` |" % row for row in rows]


def same_file(a, b):
    return a.resolve() == b.resolve() or (a.exists() and b.exists() and a.samefile(b))



def stage_document(target, data, temporary):
    with tempfile.NamedTemporaryFile(dir=target.parent, prefix=target.name + ".",
                                     suffix=".tmp", delete=False) as stream:
        path = Path(stream.name)
        temporary.append(path)
        stream.write(data)
    return path


def write_documents(documents):
    temporary = []
    prepared = []
    changed = []
    try:
        # Stage rollback copies too, so recovery needs no further file writes.
        for target, data in documents:
            previous = target.read_bytes() if target.exists() else None
            backup = (stage_document(target, previous, temporary)
                      if previous is not None else None)
            staged = stage_document(target, data, temporary)
            prepared.append((target, staged, backup))
        for target, staged, backup in prepared:
            os.replace(staged, target)
            changed.append((target, backup))
    except Exception as exc:
        errors = []
        for target, backup in reversed(changed):
            try:
                if backup is None:
                    target.unlink(missing_ok=True)
                else:
                    os.replace(backup, target)
            except OSError as rollback_exc:
                errors.append(str(rollback_exc))
        if errors:
            raise OSError("%s; rollback failed: %s" % (exc, "; ".join(errors))) from exc
        raise
    finally:
        for path in temporary:
            path.unlink(missing_ok=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--commit")
    parser.add_argument("--title", help="entry heading (default 'WINWDM <version>')")
    parser.add_argument("--date", help="release date shown under the heading (omitted by default)")
    parser.add_argument("--tree", help="repository folder that tracks the same files, named in the entry")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--index", action="store_true",
                        help="also add a link to releases/README.md")
    args = parser.parse_args(argv)
    try:
        if not re.fullmatch(r"[A-Za-z0-9.-]+", args.version):
            raise ValueError("version must contain only letters, digits, dot or dash")
        commit = args.commit
        if commit is None:
            commit = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=ROOT, stderr=subprocess.PIPE
            ).decode("ascii").strip()
        if not re.fullmatch(r"[0-9a-fA-F]{40}", commit):
            raise ValueError("commit must be 40 hex digits")
        out = args.out if args.out is not None else ROOT / "releases" / (args.version + ".md")
        index = ROOT / "releases" / "README.md"
        inputs = [args.archive] + ([args.manifest] if args.manifest else [])
        if any(same_file(out, path) for path in inputs) or same_file(out, index):
            raise ValueError("output would overwrite an input or the release index")
        if out.exists() and not args.force:
            raise ValueError("entry already exists; use --force to overwrite")
        archive_name = safe_name(args.archive.name)
        with args.archive.open("rb") as stream:
            archive_hash = digest(stream)
            archive_size = stream.tell()
            stream.seek(0)
            rows = archive_rows(stream)
        collected = manifest_rows(args.manifest) if args.manifest else None
        if args.version == "1.1":
            for path, _, _ in rows + (collected or []):
                if path.lower().startswith(("bin/win3/", "win3/")):
                    raise ValueError("WINWDM 1.1 excludes WIN3: " + path)
        title = args.title or "WINWDM " + args.version
        kit = all(not name.startswith("bin/") for name, _, _ in rows)
        lines = ["# " + title, "", NOTICE, ""]
        if args.date:
            lines += ["Release date: %s." % args.date, ""]
        lines += ["What the %s release archive holds: %s." % (
                      title, "every file of the kit, at the root of the archive" if kit else "the built files under `bin/`"),
                  ""]
        if args.tree:
            lines += ["The same files, byte for byte, are tracked in `%s/`." % args.tree, ""]
        lines += ["Source commit: `%s`." % commit.lower(), "",
                 "Archive: `%s`, %d bytes, SHA-256 `%s`." % (archive_name, archive_size, archive_hash),
                 "", "Each file's SHA-256 was recomputed from the archive and matches its `SHA256SUMS` line.",
                 "", "## 1. " + ("Files in the archive" if kit else "`bin/` in the archive"), ""] + table(rows)
        if collected is not None:
            lines += ["", "## 2. Build's collected files", "",
                      "Sizes and SHA-256 values from the build's `MANIFEST.TXT`.", ""] + table(collected)
        entry_bytes = ("\r\n".join(lines) + "\r\n").encode("ascii")
        index_bytes = None
        if args.index:
            # Keep index links relative and free of paths outside the repository.
            out.resolve().relative_to(ROOT.resolve())
            if any(same_file(index, path) for path in inputs):
                raise ValueError("release index is an input")
            link = quote(Path(os.path.relpath(out.resolve(), index.parent)).as_posix())
            text = index.read_text(encoding="ascii")
            if "](" + link + ")" not in text:
                label = safe_name(out.name)
                text = text.rstrip("\n") + ("\n\n- [%s](%s): the %s release's %s.\n"
                                            % (label, link, title if kit else "WINWDM " + args.version, "files" if kit else "`bin/`"))
                index_bytes = text.replace("\n", "\r\n").encode("ascii")
        # All inputs and both documents are validated before the first write.
        out.parent.mkdir(parents=True, exist_ok=True)
        documents = [(out, entry_bytes)]
        if index_bytes is not None:
            documents.append((index, index_bytes))
        write_documents(documents)
        return 0
    except (OSError, ValueError, UnicodeError, zipfile.BadZipFile,
            RuntimeError, subprocess.CalledProcessError) as exc:
        print("write-release-entry: " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
