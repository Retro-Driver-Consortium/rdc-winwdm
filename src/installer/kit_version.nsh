; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
; Both installers use this release version to admit maintenance.
!define KIT_VERSION "1.11.0.0"
; The released kits this Setup upgrades in place (design record 0177,
; section 3): go to label when value is one of them, with suffix after it.
; install.c's previousStamps names the same ones, and check_upgrade.py holds
; both to its tables of released files.
!macro KitEarlier value suffix label
  StrCmpS "${value}" "1.5${suffix}" ${label}
  StrCmpS "${value}" "1.6${suffix}" ${label}
  StrCmpS "${value}" "1.7${suffix}" ${label}
  StrCmpS "${value}" "1.8${suffix}" ${label}
  StrCmpS "${value}" "1.9${suffix}" ${label}
  StrCmpS "${value}" "1.10${suffix}" ${label}
!macroend
