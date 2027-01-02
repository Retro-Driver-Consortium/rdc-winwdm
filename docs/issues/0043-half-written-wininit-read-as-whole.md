# 0043 - Windows 95, 98 and Me: a WININIT.INI that another program has half written can be taken for whole

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, found by reading. Not met in a guest or in a host test. 1.10 and earlier read the file once, so they have it too, with any pause.

## How it is met

Setup, Uninstall and `SETUP.EXE /REDIST` take a reading for whole when two readings 50 ms apart agree, and an empty file for empty when five do (design record [0221](../design/0221-wininit-read-beside-other-programs.md)). Another program's installer that cuts the file, writes its first part, pauses for longer than that and then writes the rest can so be read in the pause.

The Windows functions that programs use for the file write it in one go. An installer of its own making would have to pause in the middle, in the moment in which our Setup looks.

## What is lost

If the part that is missing renames or deletes a file of the kit, Setup does not ask for the restart that it needs first. Windows then carries that line out on the files just installed, as in issue [0041](0041-windows-9x-wininit-read-through-profile-cache.md).

## What would help

A longer time of rest before a reading counts makes every run slower. Not decided.
