; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!ifndef SETUP_SYSTEM_NSH
!define SETUP_SYSTEM_NSH

Var LevelSystem

!macro LevelSystemProbe prefix
Function ${prefix}ReadLevelSystem
  Push $0
  Push $1
  Push $2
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
        Goto done
      ${ElseIf} $1 == "4.10."
        StrCpy $LevelSystem "WIN98"
        ${If} $0 U>= 2222
          StrCpy $LevelSystem "WIN98SE"
        ${EndIf}
        Goto done
      ${ElseIf} $1 == "4.00."
        StrCpy $LevelSystem "WIN95"
        ${If} $0 U>= 1111
        ${OrIf} ${AtLeastBuild} 1111
          StrCpy $LevelSystem "WIN95R2"
        ${EndIf}
        Goto done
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
  ${ElseIf} ${IsNT}
    ; GetVersion's low word is the raw NT minor and major version.
    ; WinVer can report XP x64 (NT 5.2) as XP (5.1).
    StrCpy $0 0
    System::Call 'kernel32::GetVersion() i .r0'
    IntOp $0 $0 & 0xffff
    ${If} $0 == 0
      ; A WOW64 process may see no CurrentVersion in its default view.
      SetRegView 64
      ClearErrors
      ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"
      SetRegView lastused
      IfErrors done
    ${Else}
      IntOp $1 $0 >> 8
      IntOp $0 $0 & 0xff
      StrCpy $0 "$0.$1"
    ${EndIf}
    ${If} $0 == "5.1"
      StrCpy $LevelSystem "WINXP"
    ${ElseIf} $0 == "5.2"
      StrCpy $LevelSystem "WIN2003"
    ${ElseIf} $0 == "6.0"
      ; Server 2008 also reports NT 6.0.
      ReadRegStr $0 HKLM "System\CurrentControlSet\Control\ProductOptions" "ProductType"
      IfErrors done
      StrCmp $0 "WinNT" 0 done
      StrCpy $LevelSystem "WINVISTA"
    ${EndIf}
  ${EndIf}
  done:
    Pop $2
    Pop $1
    Pop $0
    ClearErrors
FunctionEnd
!macroend

!endif
