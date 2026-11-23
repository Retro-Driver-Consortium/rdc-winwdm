# scripts

The checks of this repository. The build itself is the Makefile in `src` and the scripts in `src/installer`, as they arrived (`README.md`, "Build on Linux"); the checks here are not wired into it yet (`docs/roadmap.md`, task 0.4).

## The checks

- `check-text.py` (task 0.4): every file git tracks, and every file not yet added that `.gitignore` does not exclude, is ASCII with CRLF line endings, with no control byte other than TAB, CR and LF (`AGENTS.md`, "Commits and tracked text"). Documents count as source. The working tree's bytes are read. A file `.gitattributes` marks `-text` is not read, and the number of such files is printed with every run (question 1). The files held with one part of the rule relaxed are named in the script's `EXCEPTIONS` table, each with its reason: LF endings where the build or a host relies on them (question 4), bytes above 0x7F in a third-party notice. An entry naming no listed file, one deleted from the working tree, one marked `-text`, and an LF entry that `.gitattributes` does not give `eol=lf` are faults.

  Run it from the repository's root with Python 3.5 or later, on Windows or Linux:

  ```
  python3 -I -B scripts/check-text.py [--self-test] [--root DIR]
  ```

  Before any file is read the detector runs on 28 cases in memory and the exception check on 6; if one gives the wrong count, nothing is checked and the exit is 1. `--self-test` runs the cases only; `--root` checks another tree. Exit 0 when every file is clean, 1 otherwise.
