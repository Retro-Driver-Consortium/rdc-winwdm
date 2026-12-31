; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; RDC INF Converter, which lies beside Setup and is not packed in it (design
; record 0219): INFCONV.EXE, INFCONVC.EXE and INFCONV.ID, which names the
; kit's version and each program's size and SHA-256. Setup holds nothing of
; them, so that a change of the converter leaves every SETUP.EXE as it was.

; 1 when the checked programs lie in $PLUGINSDIR.
Var ConverterReady
Var ConverterFolder
Var ConverterWhy

; The test programs name another folder.
!ifndef CONVERTER_HERE
  !define CONVERTER_HERE "$EXEDIR"
!endif

; The next line of INFCONV.ID ($R1) has to be the name, size and SHA-256 of
; the copy of the program that is in $PLUGINSDIR now. Uses $0-$4.
!macro ConverterProgram leaf
  StrCpy $ConverterWhy "${leaf} could not be copied"
  System::Call 'kernel32::CopyFileA(t "$ConverterFolder\${leaf}", t "$PLUGINSDIR\${leaf}", i 0) i .r0'
  StrCmp $0 1 0 failed
  ; A copy from a CD is read-only, and is written again where it is staged.
  ClearErrors
  SetFileAttributes "$PLUGINSDIR\${leaf}" NORMAL
  IfErrors failed
  StrCpy $ConverterWhy "${leaf} is not the one that INFCONV.ID names"
  ClearErrors
  FileRead $R1 $4
  IfErrors failed
  System::Call 'kernel32::CreateFileA(t "$PLUGINSDIR\${leaf}", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r1'
  StrCmp $1 -1 failed
  System::Call 'kernel32::GetFileSize(p r1, p 0) i .r2'
  Push $1
  Call KmdfSha256
  Pop $3
  System::Call 'kernel32::CloseHandle(p r1)'
  StrCmp $3 "" failed
  StrCmpS $4 "${leaf} $2:$3$\r$\n" 0 failed
!macroend

; $ConverterFolder is a folder to look in. Leaves $ConverterReady, and the
; reason in $ConverterWhy when it stays 0. Uses $0-$4 and $R1.
Function ConverterTry
  StrCpy $ConverterReady 0
  StrCpy $ConverterWhy "INFCONV.ID is missing"
  ClearErrors
  FileOpen $R1 "$ConverterFolder\INFCONV.ID" r
  IfErrors 0 +2
    Return
  StrCpy $ConverterWhy "INFCONV.ID is not that of RDC WinWDM ${KIT_VERSION}"
  FileRead $R1 $0
  IfErrors failed
  StrCmpS $0 "RDC INF Converter ${KIT_VERSION}$\r$\n" 0 failed
  !insertmacro ConverterProgram INFCONV.EXE
  !insertmacro ConverterProgram INFCONVC.EXE
  StrCpy $ConverterWhy "INFCONV.ID holds more than it should"
  ClearErrors
  FileRead $R1 $0
  IfErrors 0 failed
  StrCpy $ConverterReady 1
  failed:
  FileClose $R1
  ClearErrors
FunctionEnd

; Without the programs an earlier run's replacement cannot be finished: a
; program it had moved aside goes back, and its staged copy goes.
!macro ConverterKeep stem
  StrCpy $UpgradeLive "$INSTDIR\${stem}.EXE"
  ClearErrors
  ${IfNot} ${FileExists} "$INSTDIR\${stem}.EXE"
  ${AndIf} ${FileExists} "$INSTDIR\${stem}.O15"
    Rename "$INSTDIR\${stem}.O15" "$INSTDIR\${stem}.EXE"
    IfErrors in_use
  ${EndIf}
  Delete "$INSTDIR\${stem}.N16"
  IfErrors in_use
  ${If} ${FileExists} "$INSTDIR\${stem}.EXE"
    Delete "$INSTDIR\${stem}.O15"
    IfErrors in_use
    StrCpy $1 1
  ${EndIf}
!macroend

; One that is running is found now, and not between two changes. Uses $R8-$R9.
!macro ConverterClosed leaf
  ${If} ${FileExists} "$INSTDIR\${leaf}"
    StrCpy $R8 "$INSTDIR\${leaf}"
    StrCpy $R9 "$PLUGINSDIR\${leaf}"
    Call SameFiles
    ${If} ${Errors}
      !insertmacro UpgradeCheckWritable "$INSTDIR\${leaf}"
    ${EndIf}
  ${EndIf}
!macroend

; Before the first change. A kit without its converter is still a whole one:
; Setup says what is missing and goes on.
Function ConverterFind
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $R1
  Push $R8
  Push $R9
  InitPluginsDir
  StrCpy $ConverterFolder "${CONVERTER_HERE}"
  Call ConverterTry
!ifdef LNT4
  ; nt3-4\nt4 has no copy of its own.
  ${If} $ConverterReady != 1
    Push "Setup: RDC INF Converter in $ConverterFolder: $ConverterWhy."
    Call AppendSetupLog
    StrCpy $ConverterFolder "${CONVERTER_HERE}\.."
    Call ConverterTry
  ${EndIf}
!endif
  ${If} $ConverterReady != 1
    Push "Setup: RDC INF Converter in $ConverterFolder: $ConverterWhy."
    Call AppendSetupLog
    StrCpy $1 0
    !insertmacro ConverterKeep INFCONV
    !insertmacro ConverterKeep INFCONVC
    ${If} $1 == 1
      StrCpy $0 "RDC INF Converter was not updated"
    ${Else}
      StrCpy $0 "RDC INF Converter was not installed"
    ${EndIf}
    StrCpy $0 "$0: INFCONV.EXE, INFCONVC.EXE and INFCONV.ID of version ${KIT_VERSION} are not beside SETUP.EXE. The rest of RDC WinWDM is installed. To add the converter, copy the whole folder of the kit and run Setup again."
    Push "Setup: $0"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONINFORMATION "$0" /SD IDOK
  ${Else}
    !insertmacro ConverterClosed INFCONV.EXE
    !insertmacro ConverterClosed INFCONVC.EXE
  ${EndIf}
  Goto found
  in_use:
    StrCpy $0 "Close the program using $UpgradeLive and run Setup again."
    Push "Setup: $0"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
    SetErrorLevel 2
    Call RedistBusy
    Abort
  found:
  ClearErrors
  Pop $R9
  Pop $R8
  Pop $R1
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; Both programs into the kit's folder, each staged and moved into place; none
; where Setup has none. The error flag tells a failure.
Function ConverterPlace
  ClearErrors
  StrCmp $ConverterReady 1 0 done
  !insertmacro UpgradeWitnessed "$INSTDIR" INFCONV EXE failed
  !insertmacro UpgradeWitnessed "$INSTDIR" INFCONVC EXE failed
  ClearErrors
  Goto done
  failed:
    SetErrors
  done:
FunctionEnd

; The Start menu item, where the kit has the converter.
!macro ConverterShortcut
  ${If} ${FileExists} "$INSTDIR\INFCONV.EXE"
    CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk" "$INSTDIR\INFCONV.EXE" "" "$INSTDIR\INFCONV.EXE" 0
  ${EndIf}
!macroend
