# The shared lists' fragments

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A short note of what was run for the fragment layout and its checks (design record 0032; `scripts/README.md`, "The shared lists' fragments"). Host-only: nothing here is visible in a guest, and no guest was run.

## 1. What was run

- `python tests/test-gather-fragments.py`: 33 cases, 0 failures. The script's host test of the order, the refusals, the commands, and this tree's own lists: `docs/roadmap.md`'s last two questions and a note, and `AGENTS.md`'s status paragraph, are each moved into two lanes' fragments in a scratch tree and gathered again, and the gathered file is compared byte for byte with the file in this tree. The same test keeps the `.tsv` and `.json` cases of the script, this tree having no such list today, holds `check-lists.py` to the gathered text of every summary list it reads (section 3), and injects a failure into a gather's writes and deletions to check that the next gather finishes it (section 4).
- `python -I -B scripts/check-text.py`: OK, 714 files ASCII with CRLF (6 under a named exception), 73 documents with the notice line, 60 self-test cases. A lane's fragment below `fragments/<lane>/` is exempt from the notice line alone, its lines being the shared list's; `fragments/README.md` still carries the line.
- `python -I -B scripts/check-lists.py`: OK, 16 ticked tasks, every summary sentence agrees.
- `python -I -B scripts/check-kits.py`: OK, 3 scripts read the kits, each with its tools folder fallback.

## 2. The check reading a fragment

In a scratch git tree holding this tree's `docs/roadmap.md`, `AGENTS.md` and the two scripts, `check-lists.py --check` passed. A lane's fragment was then added, `fragments/a/docs/roadmap.md` with a `<!-- note to task 0.1 -->` block whose text is "Tasks 9.9 are ticked.". `gather-fragments.py check` passed (1 fragment of 1 shared list), and `check-lists.py --check` then exited 1, reporting the note's stale sentence against `docs/roadmap.md:81` with the sentence the check wanted. Without the gather the note is not in the roadmap and the sentence would not be seen; the check reads the roadmap gathered. The scratch tree was removed.

## 3. The check's other summary list

The same was read for `AGENTS.md`. In a scratch tree holding a roadmap with two ticked tasks, an `AGENTS.md` whose status section is a list, and the two scripts, `check-lists.py --check` passed. A lane's `fragments/a/AGENTS.md` then added, at the end of the status list, the line "Tasks 9.8 and 9.9 are ticked."; `gather-fragments.py check` passed and `check-lists.py --check` exited 1, reporting the sentence stale against `AGENTS.md:7` with the sentence it wanted, and `--fix` wrote the shared `AGENTS.md` and left the fragment as written. The test fails if the check reads `AGENTS.md` from disk instead of gathered, since that tree passes with the stale sentence in place. The scratch tree was removed.

## 4. The journal of an interrupted gather

The `Journal` class of `tests/test-gather-fragments.py` injects the failure with the module's own seams, `remove_fragment` and `write_atomic`, in scratch trees of `docs/roadmap.md` and `AGENTS.md`:

- A status fragment whose deletion is refused after its line was written: the first gather exits 1 with `.gather-journal.json` kept, the shared file holding the line once and the fragment still on disk; the next gather exits 0, deletes the fragment, and the line is in the file once. Without the journal this retry would add the line a second time.
- A question fragment in that state: the next gather exits 0 where, without the journal, it would exit 1 as "question 8 is in docs/roadmap.md already"; the question is in the roadmap once.
- The second of two shared files' writes refused: one list is written and the other not, the journal kept; the next gather writes the second list, deletes both fragments, and each line is in its list once.
- The first shared file's write refused after the journal was written: the next gather drops the journal and keeps the fragment, printing that the interrupted gather wrote no shared list, then applies the fragment once.
- The journal's own write refused: the gather exits 1 with "no shared list was written", nothing changed and no journal.
- A fragment edited after the interruption: the gather exits 1, names the fragment and keeps the journal; the shared file keeps the one line the interrupted gather wrote, and the fragment keeps the edited one.
- A damaged journal: the gather exits 1 with "not a journal this script wrote", nothing changed and the journal kept.
- A clean gather leaves no journal; `check` while a journal is pending exits 1 with "a gather was interrupted", and `gather_all` reports the same fault.
