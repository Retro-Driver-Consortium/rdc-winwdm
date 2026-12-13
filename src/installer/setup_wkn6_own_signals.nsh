; Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
; SPDX-License-Identifier: GPL-2.0-or-later

!macro Wkn6OwnSignals check kit
  !insertmacro ${check} "${kit}" "KmdfOwnSetup"
  !insertmacro ${check} "Software\WINWDM\KmdfOwnSetup" ""
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Services\WkWdfH" ""
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Services\WkWdfBoot" ""
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Services\WkWdfLdr_wkc" ""
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Services\WkWdf01000_wkc" ""
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Control\WkWdf" "ActiveBuild"
  !insertmacro ${check} "SYSTEM\CurrentControlSet\Control\WkWdf\Boot" ""
!macroend
