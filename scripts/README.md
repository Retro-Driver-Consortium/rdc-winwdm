# scripts

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The checks of this repository. The build itself is the Makefile in `src` and the scripts in `src/installer`, as they arrived (`README.md`, "Build on Linux"); the checks here are not wired into it yet (`docs/roadmap.md`, task 0.4).

## The checks

- `check-text.py` (task 0.4): every file git tracks, and every file not yet added that `.gitignore` does not exclude, is ASCII with CRLF line endings, with no control byte other than TAB, CR and LF (`AGENTS.md`, "Commits and tracked text"). Documents count as source. The working tree's bytes are read. A file `.gitattributes` marks `-text` is not read, and the number of such files is printed with every run (question 1). The files held with one part of the rule relaxed are named in the script's `EXCEPTIONS` table, each with its reason: LF endings where the build or a host relies on them (question 4), bytes above 0x7F in a third-party notice. An entry naming no listed file, one deleted from the working tree, one marked `-text`, and an LF entry that `.gitattributes` does not give `eol=lf` are faults.

  It also checks that every Markdown file carries the document notice line as its third line, under its title and a blank line, in the one wording of the script's `NOTICE` (`AGENTS.md`, "Third-party material and provenance"; question 26). Not held to it: the licence files at the root, `LICENSE` and `LICENSE-docs.md`, by name (the script's `NOTICE_LICENSES`), captured evidence (anything under a folder of `docs/testing/` or under `src/qa/evidence/`), and the files of the script's `NOTICE_EXEMPT` table, each with its reason (`src/qa/RESULTS.md`, an imported record); an entry there naming no listed file is a fault, and so is a Markdown file `.gitattributes` marks `-text`, since neither its text nor its notice line would be read.

  Run it from the repository's root with Python 3.5 or later, on Windows or Linux:

  ```
  python3 -I -B scripts/check-text.py [--self-test] [--root DIR]
  ```

  Before any file is read the detector runs on 28 cases in memory, the exception check on 6 the notice check on 19 and the `-text` check on 5; if one gives the wrong count, nothing is checked and the exit is 1. `--self-test` runs the cases only; `--root` checks another tree. Exit 0 when every file is clean, 1 otherwise.

- `check-lists.py`: every sentence "Tasks a, b and c are ticked" in `docs/roadmap.md` and `AGENTS.md` names exactly the tasks the roadmap ticks (`- [x] N.M`), in numeric order; `--check`, the default, reports a stale one with the sentence it should be and exits 1, `--fix` rewrites it in place with its CRLF kept, and a "begun" list that names a ticked task is reported too (it is not rewritten). `--lint` warns, exit 0 unless `--strict`, of a phrase that calls a question open ("Adopted for the work, open to the maintainers", "Stays the maintainers'", "proposed, not decided", "(proposed; roadmap question N)") in the entry of an Open question the roadmap marks decided (a line of its entry holds "Decided" or "Answered"), text inside double quotes skipped. Its 30 self-test cases run on every run, before anything is read; `--self-test` runs them alone. Not wired into a build, as `check-text.py` is not.
