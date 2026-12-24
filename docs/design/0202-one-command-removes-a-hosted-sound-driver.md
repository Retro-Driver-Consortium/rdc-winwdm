# 0202 - One HOSTCTL command that removes a hosted sound driver

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Not coded: it builds on the engine of record 0197, which is not merged. Its name and messages are drafts.

NT 3.1 to 4.0. Adds to records 0049 (the WinMM entries), 0181, section 15 (the automatic sound connection) and 0197 (install and uninstall).

## 1. What is missing

`HOSTCTL remove NAME` deletes a driver's key and settings and takes back the sound entries that an install made by itself. Entries made by a typed `HOSTCTL wave install` or `midi install` stay, and so do the driver's files. A person has to know three commands to be rid of a sound driver.

## 2. The command

`HOSTCTL remove NAME /all` (draft name). `remove NAME` without a switch is unchanged.

1. `NAME` must be a hosted driver whose imported settings have the class `Media`. Any other is refused and nothing changes.
2. The driver goes as record 0197's `remove NAME /files` takes it out; one without a record goes as its `/foreign` does. The command line is the person's confirmation. Record 0197's ownership rules decide every file; this record adds none. A file without proof that HOSTCTL placed it stays and is named.
3. If another hosted driver has the class `Media`, or carries the mark of an automatic connection, the sound entries stay, and the command says which driver keeps them.
4. Otherwise the wave, MIDI and mixer entries of Windows programs are taken back as `HOSTCTL winmm remove` takes them, typed ones too. Those functions change only an entry that names RDC WinWDM's own `WDMWAVE.DLL`, by the file itself as record 0197 compares it, and put back the value that was there before. An entry of another driver or sound card is never read as ours and never written.

The locks are those of the engine, held from the first look to the last commit, so that two commands cannot each see "another sound driver" in the other.

## 3. Failures

A driver that is gone while its entries could not be changed is reported, with exit code 1. The command run again finds no driver: `remove NAME /all` then does step 4 alone when the record or a volatile key shows that `NAME` was removed since the start of Windows, and otherwise refuses.

## 4. Tests

The engine's host fixtures, with a made registry: a sound driver alone, with typed and automatic entries; two sound drivers; a serial driver refused; another card's entries in `wave` to `wave9`, `midi` to `midi9` and `mixer` to `mixer9` unchanged; NT 3.1's single entry put back; each failed write. In a guest on NT 3.1 and 4.0: the command after an install, a restart, and the entries read.
