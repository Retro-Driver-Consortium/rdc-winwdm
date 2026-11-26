# fragments

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A lane's additions to the shared lists, each in a file of its own, so that two branches adding to one list never change the same file. `scripts/README.md`, "The shared lists' fragments", gives the layout, the forms and the commands; `scripts/gather-fragments.py` gathers them.

A lane writes only under `fragments/<lane>/`, `<lane>` its branch's name without `wt/`, at the path of the shared file it adds to: `fragments/<lane>/docs/roadmap.md` for roadmap questions and notes, `fragments/<lane>/docs/roadmap-release-2.md` for notes and section lines of the release 2 roadmap, `fragments/<lane>/README.md` for a status line of that file and `fragments/<lane>/AGENTS.md` for one of that document's. The batch gathers every fragment into its shared file and deletes it; this file stays.
