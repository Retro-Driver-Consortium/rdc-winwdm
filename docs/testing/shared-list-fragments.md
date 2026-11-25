# The shared lists' fragments

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A short note of what was run for the fragment layout and its checks (design record 0032; `scripts/README.md`, "The shared lists' fragments"). Host-only: nothing here is visible in a guest, and no guest was run.

## 1. What was run

- `python tests/test-gather-fragments.py`: 25 cases, 0 failures. The script's host test of the order, the refusals, the commands, and this tree's own lists: `docs/roadmap.md`'s last two questions and a note, and `AGENTS.md`'s status paragraph, are each moved into two lanes' fragments in a scratch tree and gathered again, and the gathered file is compared byte for byte with the file in this tree. The same test keeps the `.tsv` and `.json` cases of the script, this tree having no such list today, and holds `check-lists.py` to the gathered text of every summary list it reads (section 3).
- `python -I -B scripts/check-text.py`: OK, 714 files ASCII with CRLF (6 under a named exception), 73 documents with the notice line, 60 self-test cases. A lane's fragment below `fragments/<lane>/` is exempt from the notice line alone, its lines being the shared list's; `fragments/README.md` still carries the line.
- `python -I -B scripts/check-lists.py`: OK, 16 ticked tasks, every summary sentence agrees.
- `python -I -B scripts/check-kits.py`: OK, 3 scripts read the kits, each with its tools folder fallback.

## 2. The check reading a fragment

In a scratch git tree holding this tree's `docs/roadmap.md`, `AGENTS.md` and the two scripts, `check-lists.py --check` passed. A lane's fragment was then added, `fragments/a/docs/roadmap.md` with a `<!-- note to task 0.1 -->` block whose text is "Tasks 9.9 are ticked.". `gather-fragments.py check` passed (1 fragment of 1 shared list), and `check-lists.py --check` then exited 1, reporting the note's stale sentence against `docs/roadmap.md:81` with the sentence the check wanted. Without the gather the note is not in the roadmap and the sentence would not be seen; the check reads the roadmap gathered. The scratch tree was removed.

## 3. The check's other summary list

The same was read for `AGENTS.md`. In a scratch tree holding a roadmap with two ticked tasks, an `AGENTS.md` whose status section is a list, and the two scripts, `check-lists.py --check` passed. A lane's `fragments/a/AGENTS.md` then added, at the end of the status list, the line "Tasks 9.8 and 9.9 are ticked."; `gather-fragments.py check` passed and `check-lists.py --check` exited 1, reporting the sentence stale against `AGENTS.md:7` with the sentence it wanted, and `--fix` wrote the shared `AGENTS.md` and left the fragment as written. The test fails if the check reads `AGENTS.md` from disk instead of gathered, since that tree passes with the stale sentence in place. The scratch tree was removed.
