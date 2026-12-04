# The release staged with `bin/` untracked

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for roadmap task 0.11: `src/installer/release.py`, as the commit that removes `bin/` holds it, on a stand-in build tree, and the checks that do not need a build. Host-only; not visible in a guest. Each case was run once: single readings. No real build was made; `src/qa/check_media.py`, which reads the loader headers of a real build, was not run and is unchanged.

The results below record the earlier package with WIN3. Release 1 omits WIN3 under the question 304 follow-up. The current staging self-test exercises release 1 with and without WIN3 development outputs.

## 1. On what

A copy of the branch's tracked files, run under Linux with Python 3.14.4, GNU Make 4.4.1 and GCC 15.2.0. The stand-in build tree: every file `release.py` stages, under `src/build` as the Makefile writes them, each holding its own name as its bytes ("NEW " and the path), not a built image.

## 2. The cases

| Case | Observed |
|---|---|
| `src/build/WIN3/W130.386` left out, no `bin/` before | `release.py: not built: ` and that file's path; exit 1; no `bin/` made |
| The same, `bin/WIN3/WINWDM.386` present holding `OLD` | the same message; exit 1; `bin/WIN3/WINWDM.386` still `OLD` |
| Every file present, with an archive name given | exit 0; `bin/WIN3/WINWDM.386` holds the stand-in's bytes; 31 files in `bin/`; the archive holds 31 entries under `WINWDM/bin/`, `WINWDM/bin/README.TXT` among them, and `WINWDM/bin/HOST/WDMHOST.SYS` holds the stand-in of `src/build/WDMHOST.SYS` |

So a partial build stops before any file of `bin/` is written, and a complete one stages and archives as before the change: the 30 build outputs and `README.TXT` from `src/installer/DISK.TXT`.

## 3. The other checks

- `git check-ignore -v bin/WIN3/WINWDM.386`: `.gitignore:6:/bin/`, so a staged `bin/` is not tracked.
- `scripts/check-lists.py`: "OK: lists check: 14 ticked tasks, every summary sentence agrees".
- `make check` in `src`: exit 0; its last lines "coff_res selftest: 48 checks, 0 failures" and "check_rt selftest: 7 cases, 0 failures". No C source is changed by the task.
- `releases/1.1-pre.md`: each size and SHA-256 computed from the file's blob at `82aa76b` and at `1cd3d6e`; the 31 of `82aa76b` the same as the lines of that commit's `SHA256SUMS`, the three of `1cd3d6e` the same as `build-reproduction.md`, section 4.
- `scripts/check-text.py`: run by the maintainers, not here.
