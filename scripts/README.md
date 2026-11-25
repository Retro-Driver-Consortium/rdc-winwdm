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

  Before any file is read the detector runs on 28 cases in memory, the exception check on 6 the notice check on 19 and the `-text` check on 5; if one gives the wrong count, nothing is checked and the exit is 1. `--self-test` runs the cases only; `--root` checks another tree. Exit 0 when every file is clean, 1 otherwise.

- `check-lists.py`: every sentence "Tasks a, b and c are ticked" in `docs/roadmap.md` and `AGENTS.md` names exactly the tasks the roadmap ticks (`- [x] N.M`), in numeric order; `--check`, the default, reports a stale one with the sentence it should be and exits 1, `--fix` rewrites it in place with its CRLF kept, and a "begun" list that names a ticked task is reported too (it is not rewritten). `--lint` warns, exit 0 unless `--strict`, of a phrase that calls a question open ("Adopted for the work, open to the maintainers", "Stays the maintainers'", "proposed, not decided", "(proposed; roadmap question N)") in the entry of an Open question the roadmap marks decided (a line of its entry holds "Decided" or "Answered"), text inside double quotes skipped. Its 36 self-test cases run on every run, before anything is read; `--self-test` runs them alone.

- `check-kits.py`: every script under `src` and `scripts` that reads a kit from the environment (`WK_MSVC6`, `WK_W2KDDK`, `WK_NT4DDK`, `WK_NASM`, `WK_JWLINK`, `WATCOM`) also looks in `tools/` when the variable is not set, as `src/installer/kits.py` does: `tools/MSVC600` or `tools/msvc6`, `tools/ntddk`, `tools/nt4ddk` (the NT 4.0 DDK's `ddk` folder), `tools/nasm/nasm.exe`, `tools/jwlink/jwlink.exe` and `tools/watcom`; an option and a set variable win. It parses each script and fails each read that is not written `os.environ.get('VAR') or tools_kit(...)` (or `tools_file(...)`) (a fallback named in a string, a docstring or a comment does not count). Its self-test cases, fixture trees and a helper copy among them, run on every invocation, before anything is read; `--self-test` runs them alone.

  ```
  python3 -I -B scripts/check-kits.py [--self-test] [--root DIR]
  ```

- `check-imports.py` (task 0.4): each image of the release imports exactly what its list in `imports/` names: an import the list lacks and a row of the list the image does not import are faults (`AGENTS.md`, "The rules that define this repository"). Of an x86 PE image, the import table and the delay import table (both its forms) are read from the image's bytes, every descriptor within its directory's declared size; of a Win16 program (NE, the programs of `WIN3` and `W16CHECK.EXE`), the imported ordinals and names of its segments' relocation records; of a VMM image (LE, `WINWDM.386` and `W1xx.386`, their copies and the `fsdiag` and `kitload` test builds), the VxD services it calls by `int 20h` (question 123). It fails closed: an image with no list, one it cannot parse, an LX or amd64 image and an LE image that names an imported module fail. Which list an image is held to, the format, what the lists cover and what the check does not read (what each system exports) are in `imports/README.md`. `make check` runs its cases and holds each NE program and LE VMM image the build has made to its list, naming the images the build has not made. Its 53 self-test cases run on every run, before any image is read; `--self-test` runs them alone; `--report` prints an image's imports as the rows of a list and checks nothing.

  ```
  python3 -I -B scripts/check-imports.py [--self-test] [--report] [--lists DIR] IMAGE...
  ```
