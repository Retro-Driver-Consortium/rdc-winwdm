# 0032 - The shared lists' fragments

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' decision on proposed design records (roadmap question 11), an independent review having checked the fragment directives, lane order and gather transaction against the implementation and host tests. It decides no roadmap question: the maintainers' instruction to split the shared lists is its whole remit, and the choices below are the form that instruction takes. It is rdc-usb-windows's design record 0059, rdc-usb-core's design record 0062, the same layout and the same script, here; the script's head comment names this tree's check and its Markdown lists. Its one departure from theirs is the gather's journal (section 5), added here so that a gather interrupted part way can be finished rather than applied twice.

**Roadmap:** none; a change of how work is done, for every lane. The maintainers asked for it in these words: "Split shared lists".

## 1. The problem

Nearly every branch adds to the same few files: the roadmap's questions and their notes, the status of `README.md` or `AGENTS.md`, and, in a tree that keeps them, the arrival manifests, the permitted differences and the drafts. Two branches that each add a line at the end of one list conflict in git, so a batch of branches is merged by hand, and no branch merges on its own.

## 2. What changes, and what stays

- **Changes.** A lane writes what it adds to a shared list in a fragment of its own: `fragments/<lane>/<the shared file's path>`, `<lane>` its branch's name without `wt/`. A lane adds to and changes only its own fragments, and the batch gathers and deletes them, so two lanes never write the same file and a merge of their branches never conflicts on a list. `scripts/gather-fragments.py` folds the fragments into their shared files in a fixed order (section 4): the batch runs it as a step after its merges and before its review and its build, commits the result and the fragments' deletion. Every check that reads a shared list reads it with its fragments gathered (section 6), so a lane's branch passes its checks without touching the shared file.
- **Stays.** The shared files keep their form, their place and their readers; after a gather each is the file it would have been had the lanes edited it in turn. An edit of a line already in a shared list (a task line ticked, a question answered, a status line reworded) is still an edit of the shared file: fragments add, they do not rewrite, except a manifest's row, which a fragment may replace whole (section 3).

## 3. The forms

The form is set by the shared file's extension; each is append-only and keyed so that a fragment never needs another lane's file to read.

- **`.md`, the roadmap, `README.md` and `AGENTS.md`.** Blocks, each opened by a directive line: `<!-- question N -->` (a new Open question, placed by number in "## Open questions"), `<!-- note to question N -->` (lines at the end of question N's entry), `<!-- note to task N.M -->` (lines after task N.M's line and its indented lines), `<!-- end of section TITLE -->` (lines at the end of a section, a blank line first where they are a paragraph of their own) and `<!-- end of list in section TITLE -->` (a new item after the last of that section's first list, as a status line). A question number already in the roadmap or in another fragment is refused; so is a note to a question or task the file does not have once, a block with no line of text, and text before the first directive.
- **`.tsv`, an arrival manifest.** A manifest with the shared header. A row for a file the shared manifest lists replaces that row (how a lane's changed file gets its new SHA-256); any other row is added after the shared rows. A file two fragments list is refused, and so is a row the shared manifest holds unchanged. This tree keeps no arrival manifest today; the form is the script's, for one that arrives.
- **`.json`, a permitted difference or a draft.** An object whose keys are lists of the shared object; their items are added after the shared items. An item already in the list is refused. The shared file must be in the form the script writes (indent 2, CRLF). This tree keeps no such list today; the form is the script's, for one that arrives.

Every fragment is ASCII with CRLF line endings, as every tracked file, and `check-text.py` holds it to that like any other. A fragment carries no notice line: its lines are the shared list's, and the gather refuses any line before its first directive, so `check-text.py` exempts a fragment below a lane's folder from the notice rule alone.

## 4. The order

Lanes in the ordinal order of their folders' names; in a lane, blocks or rows as written; questions by number wherever they come from. The same fragments always give the same bytes, whatever order the branches were merged in.

## 5. The gather's transaction

A gather writes its shared files before it deletes their fragments, so an interruption between the two would leave fragments already folded into a list. Gathering again would add their lines a second time (a status paragraph or a note), and a question, a JSON item or a TSV row would fail as already present. The operation the batch depends on must be safe to retry, so the gather is a transaction and the next gather finishes it:

- Before the first shared file is written, the plan goes to `.gather-journal.json` at the root of the tree, ASCII with CRLF and git-ignored: each shared file's SHA-256 before and its gathered text after, and each fragment's path and SHA-256.
- Each shared file is replaced whole by a rename of a temporary file written beside it, so a reader finds its old bytes or its new ones, never a part.
- The journal is removed only after every fragment of the plan is deleted. A gather that finds a journal first finishes the plan: a shared file still as the plan's before is written with its after text, and a fragment still present is deleted if its SHA-256 is the recorded one. A shared file or fragment that anything else changed stops the gather with the journal kept for a hand to settle, and so does a journal that is damaged or hand-edited.
- A plan none of whose shared files was written never deleted a fragment: the journal is dropped, the fragments kept, and the gather runs from the start. The same fragments are never applied twice.
- `check` and `split` refuse while a journal is pending, and so does every reader of a gathered list, so a half-done gather is never read as a whole one.

## 6. The checks

- `scripts/check-lists.py` gathers every fragment with `gather-fragments.py` when `fragments/` holds a lane's folder: every fragment of every list is gathered in memory, and a refused one fails the check, and so the build. It then reads every summary list it checks, `docs/roadmap.md` and `AGENTS.md`, with its fragments gathered, so that a lane's status line is held as the gathered list's will be; `--fix` writes the shared files alone, a sentence of ticked tasks never being in a fragment.
- A tool that writes a `.tsv` or `.json` list in place, where one exists, is followed by `gather-fragments.py split --lane <lane> <file>`, which moves what it added into the lane's fragment and puts the shared file back. This tree has no such tool today.

## 7. How it is tested

`tests/test-gather-fragments.py`: the order (questions by number across lanes, notes and rows by lane, the same bytes twice); the refusals (a question number twice, in two fragments or against the roadmap; a bad fragment of each form; a row two lanes give; a layout fault); the commands (`gather` writes and deletes, `check` after it finds nothing, nothing written when one fragment is refused, `split`); this tree's own lists, `docs/roadmap.md` and `AGENTS.md`'s status, each split into two lanes' fragments and gathered again to the file's bytes; and the journal, with the failure injected between the writes and the deletions (a status fragment's deletion refused, a question fragment's the same, a shared file's write refused between two, the journal's own write refused, a damaged journal, and a fragment edited after the interruption), each retry finishing or rolling back the plan with the line or the question in its list once. `check-lists.py`'s own cases run as they did, and a scratch tree with a lane's note in a fragment is read by the check as the gathered roadmap: the note's stale sentence is reported against the roadmap's line, where the gather put it. The same test holds the check's other summary list: a scratch tree with an `AGENTS.md` status fragment carrying a stale sentence fails `--check` with the sentence reported against the gathered file, and `--fix` writes the shared file alone, leaving the fragment as written.
