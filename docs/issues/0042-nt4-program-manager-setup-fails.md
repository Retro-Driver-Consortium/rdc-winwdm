# 0042 - Windows NT 4.0: the Program Manager Setup never finishes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.10. The published 1.9 was read in a guest with the fault. 1.7 and 1.8 have the cause in their files too; 1.5 and 1.6 have not.

## What happens

On Windows NT 4.0, `nt3-4\SETUP.EXE`, the Setup for a system with Program Manager, ends with "Setup could not finish. Check the source files, Program Manager and write access." and exit code 1, and takes back what it had installed. With `/S` it ends the same way without a word. It does so in a new installation, with Program Manager as the shell and with Explorer. An upgrade of a kit that is there does not come to the place. The Explorer Setup, `nt3-4\nt4\SETUP.EXE`, is not affected, and NT 3.1 to 3.51 do not come to the place, for they have no Add/Remove Programs.

## The cause

Before Setup writes its Add/Remove Programs entry it reads the three values that a key already there may hold, with `RegQueryValueExW`. A build that writes down each failure showed error 998 (no access) for the first name, `UninstallString`. NT 4.0 answers so when the name stands at an odd address. The names were wide constants in the program, and Open Watcom's compiler puts an array of 16-bit constants wherever the constant before it ends: at an even address in the Setups of 1.5 and 1.6, at an odd one in those of 1.7, 1.8 and 1.9.

## The fix

The wide names are made on the stack from the narrow ones, at a DWORD's address. `src/installer/check_wide.py`, which `make package` runs, looks through the Win32 programs of the build for UTF-16 text at an odd address outside their code and fails on any. It is a search for a pattern of four or more printable ASCII characters, not for what a program hands to Windows, and it does not look into the packed Explorer Setups. In the kit before the fix only the Program Manager Setup and its Uninstall had such text; `HOSTCTL.EXE`, both programs of RDC INF Converter and `WDMWAVE.DLL` have none.
