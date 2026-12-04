; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!ifndef SETUP_SYSTEM_NSH
!define SETUP_SYSTEM_NSH

Var LevelSystem

!macro LevelSystemProbe prefix
Function ${prefix}ReadLevelSystem
  StrCpy $LevelSystem ""
  ${IfNot} ${IsNT}
    ; Me can be reported as Windows 98 by WinVer.
    ReadRegStr $0 HKLM "Software\Microsoft\Windows\CurrentVersion" "VersionNumber"
    ClearErrors
    StrCpy $1 $0 5
    StrCpy $0 $0 "" 5
    ; A canonical decimal build number must survive the integer conversion.
    IntFmt $2 "%u" $0
    ${If} $0 == $2
      ${If} $1 == "4.90."
        StrCpy $LevelSystem "WINME"
        Return
      ${ElseIf} $1 == "4.10."
        StrCpy $LevelSystem "WIN98"
        ${If} $0 U>= 2222
          StrCpy $LevelSystem "WIN98SE"
        ${EndIf}
        Return
      ${ElseIf} $1 == "4.00."
        StrCpy $LevelSystem "WIN95"
        ${If} $0 U>= 1111
        ${OrIf} ${AtLeastBuild} 1111
          StrCpy $LevelSystem "WIN95R2"
        ${EndIf}
        Return
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} ${IsWinME}
    StrCpy $LevelSystem "WINME"
  ${ElseIf} ${IsWin95}
    StrCpy $LevelSystem "WIN95"
    ${If} ${AtLeastBuild} 1111
      StrCpy $LevelSystem "WIN95R2"
    ${EndIf}
  ${ElseIf} ${IsWin98}
    StrCpy $LevelSystem "WIN98"
    ${If} ${AtLeastBuild} 2222
      StrCpy $LevelSystem "WIN98SE"
    ${EndIf}
  ${ElseIf} ${IsWinNT4}
    StrCpy $LevelSystem "NT4"
    ${If} ${AtLeastServicePack} 3
      StrCpy $LevelSystem "NT4SP3"
    ${EndIf}
  ${ElseIf} ${IsWin2000}
    StrCpy $LevelSystem "WIN2000"
  ${EndIf}
FunctionEnd
!macroend

!endif
