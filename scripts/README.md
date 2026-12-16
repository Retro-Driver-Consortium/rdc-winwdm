# scripts

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The checks of this repository. The build itself is the Makefile in `src` and the scripts in `src/installer`, as they arrived (`README.md`, "Build on Linux"); the Makefile runs the checks here by three targets of its own, which `src/installer/cloud-build.sh` names (`docs/roadmap.md`, task 0.4): `make tree-check` runs `check-text.py`, `check-lists.py` and `check-kits.py`, and needs a clone of the repository, since both read git's list of files; `make imports` runs `check-imports.py` on the images the build makes of its own, the PE images and the NE and LE ones; `make imports-package` on the programs and the installer that the `package` target builds. `make check` runs the host tests, and `check-imports.py`'s cases and each NE program and LE VMM image the build has made under `build/`, held to its list. Because it reads images the build has made and makes none of them, `src/installer/cloud-build.sh` runs it in a second make invocation, after the first has finished every image producer.

## The checks

- `check-text.py` (task 0.4): every file git tracks, and every file not yet added that `.gitignore` does not exclude, is ASCII with CRLF line endings, with no control byte other than TAB, CR and LF (`AGENTS.md`, "Commits and tracked text"). Documents count as source. The working tree's bytes are read. A file `.gitattributes` marks `-text` is not read, and the number of such files is printed with every run (question 1). The files held with one part of the rule relaxed are named in the script's `EXCEPTIONS` table, each with its reason: LF endings where the build or a host relies on them (question 4), bytes above 0x7F in a third-party notice. An entry naming no listed file, one deleted from the working tree, one marked `-text`, and an LF entry that `.gitattributes` does not give `eol=lf` are faults.

  It also checks that every Markdown file carries the document notice line as its third line, under its title and a blank line, in the one wording of the script's `NOTICE` (`AGENTS.md`, "Third-party material and provenance"; question 26). Not held to it: the licence files at the root, `LICENSE` and `LICENSE-docs.md`, by name (the script's `NOTICE_LICENSES`), captured evidence (anything under a folder of `docs/testing/` or under `src/qa/evidence/`), and the files of the script's `NOTICE_EXEMPT` table, each with its reason (`src/qa/RESULTS.md`, an imported record); an entry there naming no listed file is a fault, and so is a Markdown file `.gitattributes` marks `-text`, since neither its text nor its notice line would be read.

  Run it from the repository's root with Python 3.5 or later, on Windows or Linux:

  ```
  python3 -I -B scripts/check-text.py [--self-test] [--root DIR]
  ```

  Before any file is read the detector runs on 28 cases in memory, the exception check on 6 the notice check on 21 and the `-text` check on 5; if one gives the wrong count, nothing is checked and the exit is 1. `--self-test` runs the cases only; `--root` checks another tree. Exit 0 when every file is clean, 1 otherwise.

- `check-links.py`: `make check` verifies relative Markdown and HTML links and images in `README.md`, `AGENTS.md` and `docs/`, including heading and explicit HTML anchors. If Git cannot locate its directory, the check reports the fallback on stderr and lists the documents on disk. It reports broken links in the six pending record 0172 documents separately and checks no external URL. Use `python3 -I -B scripts/check-links.py --self-test` to run only the fixtures.

- `check-lists.py`: every sentence "Tasks a, b and c are ticked" in `docs/roadmap.md` and `AGENTS.md` names exactly the tasks the two roadmaps tick (`- [x] N.M`, or `N.M-R` for a reading task), in numeric order; the task numbers of `docs/roadmap.md` and `docs/roadmap-release-2.md` together are held to "The two roadmaps" below, a number twice, a gap in a phase's numbers or a reading task with no task failing `--check` and warning in `--lint`; `--check`, the default, reports a stale one with the sentence it should be and exits 1, `--fix` rewrites it in place with its CRLF kept, and a "begun" list that names a ticked task is reported too (it is not rewritten). `--lint` warns, exit 0 unless `--strict`, of a phrase that calls a question open ("Adopted for the work, open to the maintainers", "Stays the maintainers'", "proposed, not decided", "(proposed; roadmap question N)") in the entry of an Open question the roadmap marks decided (a line of its entry holds "Decided" or "Answered"), text inside double quotes skipped. Where the tree has a `fragments/` folder, it gathers every fragment with `gather-fragments.py` first, a refused fragment failing it, and reads every summary list it checks, `docs/roadmap.md` and `AGENTS.md`, with its fragments gathered, so that a lane's questions, notes and status lines are held as the shared lists will be (`--fix` writes the shared files alone; "The shared lists' fragments"). Its 43 self-test cases run on every run, before anything is read; `--self-test` runs them alone.

- `check-kits.py`: every script under `src` and `scripts` that reads a kit from the environment (`WK_MSVC6`, `WK_W2KDDK`, `WK_NT4DDK`, `WK_NASM`, `WK_JWLINK`, `WATCOM`) also looks in `tools/` when the variable is not set, as `src/installer/kits.py` does: `tools/MSVC600` or `tools/msvc6`, `tools/ntddk`, `tools/nt4ddk` (the NT 4.0 DDK's `ddk` folder), `tools/nasm/nasm.exe`, `tools/jwlink/jwlink.exe` and `tools/watcom`; an option and a set variable win. It parses each script and fails each read that is not written `os.environ.get('VAR') or tools_kit(...)` (or `tools_file(...)`) (a fallback named in a string, a docstring or a comment does not count). Its self-test cases, fixture trees and a helper copy among them, run on every invocation, before anything is read; `--self-test` runs them alone.

  ```
  python3 -I -B scripts/check-kits.py [--self-test] [--root DIR]
  ```

- `compare-builds.py` (task 0.7) compares two build folders file by file and uses the PE normaliser to identify differences in PE time fields (`docs/testing/build-reproduction.md`, section 13). The default comparison exits 1 when intermediates differ, even if the release reproduces. Use `python3 -I -B scripts/compare-builds.py --shipped-only STAGE_A STAGE_B` with two folders staged by `release.py` to compare `SHA256SUMS` and the files it lists byte for byte. Use `--self-test` to run the script's tests.

- `check-imports.py` (task 0.4): each image checked imports exactly what its list in `imports/` names: an import the list lacks and a row of the list the image does not import are faults (`AGENTS.md`, "The rules that define this repository"). Of an x86 PE image, the import table and the delay import table (both its forms) are read from the image's bytes, every descriptor within its directory's declared size; of a Win16 program (NE, the development builds of the `WIN3` programs and `W16CHECK.EXE`), the imported ordinals and names of its segments' relocation records; of a VMM image (LE, `WINWDM.386` and `W1xx.386`, their copies and the `fsdiag`, `kitload` and `pldrprobe` test builds), the VxD services it calls by `int 20h` (question 123). It fails closed: an image with no list, one it cannot parse, an LX or amd64 image and an LE image that names an imported module fail. Which list an image is held to, the format, what the lists cover and what the check does not read (what each system exports) are in `imports/README.md`. `make check` runs its cases and holds each NE program and LE VMM image the build has made to its list, naming the images the build has not made. Its self-test cases run on every run, before any image is read; `--self-test` runs them alone; `--report` prints an image's imports as the rows of a list and checks nothing.

  ```
  python3 -I -B scripts/check-imports.py [--self-test] [--report] [--lists DIR] IMAGE...
  ```

## The two roadmaps

The roadmap is two files. `docs/roadmap.md` is release 1: the phases and their tasks, the decisions, the open questions and a last section "Superseded". `docs/roadmap-release-2.md` holds the tasks of release 2 and later under their phases, each with the number it had, so that a record that cites "task N.M" stays right. A task line is `- [ ] N.M`, `- [x] N.M` or `- [~] N.M` (superseded), and a guest reading owed by a merged task is its own line `- [ ] N.M-R` placed after it. The two files hold each task number once: `check-lists.py` fails a number in both or twice, a phase whose numbers have a gap (N.1 to the highest) and a reading task whose task is in neither. The ticked sentences of `docs/roadmap.md` and `AGENTS.md` list the tasks ticked in both files together.

## The shared lists' fragments

Design record 0032. A lane does not edit a shared list to add to it; it writes its additions in a fragment of its own, and the batch gathers them. Python 3 runs `gather-fragments.py`, whose head comment gives every rule.

**Where.** `fragments/<lane>/` and nowhere else, `<lane>` the branch's name without `wt/` (lower-case letters, digits, `.`, `_` and `-`): `wt/next30` writes under `fragments/next30/`. Under it, each fragment sits at the path of the shared file it adds to, which must be in the tree:

| To add | The lane writes |
|---|---|
| a roadmap question, or a note to a question or a task | `fragments/<lane>/docs/roadmap.md` |
| a note to a task, or lines at the end of a section, of the release 2 roadmap | `fragments/<lane>/docs/roadmap-release-2.md` |
| a status line or paragraph of `README.md` or `AGENTS.md` | `fragments/<lane>/README.md` or `fragments/<lane>/AGENTS.md` |

**The forms.** The script's form is set by the shared file's extension. This tree's shared lists are Markdown today, so a fragment is the `.md` form: blocks, each after one directive line, `<!-- question N -->` and the question's lines (the first `N. ...`), `<!-- note to question N -->` and lines to add at the end of question N's entry, `<!-- note to task N.M -->` and lines to add under task N.M's line, `<!-- end of list in section TITLE -->` and a new item for that section's first list, `<!-- end of section TITLE -->` and lines to add at the end of that section (a blank line first sets a paragraph apart). A `.tsv` list's rows and a `.json` list's items have their forms too, in the script's head, for a tree that gains such a list. ASCII and CRLF, as every tracked file; a fragment is held to the text rule like any other file, and to no notice line, its lines being the shared list's.

**The release 2 file.** A fragment at `fragments/<lane>/docs/roadmap-release-2.md` adds to `docs/roadmap-release-2.md` in the same forms but for the questions, which are in `docs/roadmap.md` alone. So that a fragment written before a task moved still lands, a note to a task that the fragment's own roadmap lacks and the other roadmap has once is gathered into the other roadmap, after that task; a task in neither, or twice in the file, is refused. A note may name a reading task (`<!-- note to task N.M-R -->`).

**What is refused.** A question number already in the roadmap or in another fragment; a note to a question or task the roadmaps do not have once; a block with no line of text, or text before the first directive; a directive the script does not read; a row or item a list already holds unchanged; a fragment whose shared file is not in the tree, or of another kind than `.md`, `.tsv` or `.json`; a folder under `fragments/` that is not a lane's.

**The order.** Lanes in the ordinal order of their folder names, in a lane as written; questions by number. The same fragments give the same bytes.

**Commands.**

- `python scripts/gather-fragments.py check`: every fragment gathered in memory, each refused one named, exit 1; nothing written. A journal a gather left pending is a fault too, since the fragments it holds are partly folded in already. `check-lists.py` gathers them too whenever `fragments/` holds a lane's folder, so the build runs the same rule.
- `python scripts/gather-fragments.py gather`: the batch step. Every shared list written with its fragments gathered, every fragment deleted (`fragments/README.md` stays), nothing written if one is refused. The batch runs it after its merges, before its review and its build, and commits the result as one commit. The gather is a transaction: its plan is written to `.gather-journal.json` at the root of the tree (git-ignored) before the first shared file is replaced, each shared file is replaced whole, and the journal is removed only once every fragment of the plan is deleted. A gather that finds the journal finishes the interrupted plan before reading anything, so a retry adds no line twice; a plan none of whose shared files was written is dropped whole and its fragments kept. A damaged journal, or a shared file or fragment that something else changed meanwhile, stops the gather with the journal kept for a hand to settle. `check` and `split` refuse while a journal is pending.
- `python scripts/gather-fragments.py split --lane <lane> <shared list> ...`: after a tool wrote a `.tsv` or `.json` list in place, the rows and items it added or changed against the merge base with dev (`--base` names another) move into the lane's fragment, and the shared list is put back. This tree has no such tool today; the command is the one the other RDC repositories use.

**Who reads them gathered.** `check-lists.py` reads `docs/roadmap.md`, `docs/roadmap-release-2.md` and `AGENTS.md` with their fragments gathered, so a lane's questions, notes and status lines are checked before the batch gathers them.

**Not split.** An edit of a line already in a shared list (a task ticked, a question answered, a status line reworded) is an edit of the shared file. A fragment adds; it does not rewrite, except an arrival manifest's row, which it may replace whole.

`tests/test-gather-fragments.py` is the script's host test (the order, the refusals, the commands, this tree's roadmap and status lists split into fragments and gathered back to their bytes, `check-lists.py` reading a status fragment gathered, and the journal of an interrupted gather, with the failure injected between the shared lists' writes and the fragments' deletions):

```
python tests/test-gather-fragments.py
```
