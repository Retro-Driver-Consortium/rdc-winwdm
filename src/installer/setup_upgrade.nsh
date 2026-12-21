; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!include "FileFunc.nsh"
!include "WordFunc.nsh"

Var UpgradeLive
Var UpgradeStage
Var UpgradeHeld
Var UpgradeWitness

; Test stops exit without running Setup's cleanup.
!ifdef UPGRADE_TEST_STOP
  Var UpgradeTestStop
  Var UpgradeTestFile
  Var UpgradeTestFault
  Var UpgradeTest9x
  !macro UpgradePoint n
    ${If} $UpgradeTestStop == "${n}"
      ${If} $UpgradeTestFile == ""
      ${OrIf} $UpgradeLive == "$INSTDIR\$UpgradeTestFile"
        System::Call 'kernel32::ExitProcess(i 9)'
      ${EndIf}
    ${EndIf}
  !macroend
  !macro UpgradeFault name failure
    ${If} $UpgradeTestFault == "${name}"
    ${AndIf} $UpgradeLive == "$INSTDIR\$UpgradeTestFile"
      Goto ${failure}
    ${EndIf}
  !macroend
  !define UpgradeMoveIsNT '$UpgradeTest9x != 1'
!else
  !macro UpgradePoint n
  !macroend
  !macro UpgradeFault name failure
  !macroend
  !define UpgradeMoveIsNT '${IsNT}'
!endif

!macro UpgradePayload source folder stem extension failure
  ClearErrors
  StrCpy $UpgradeLive "${folder}\${stem}.${extension}"
  StrCpy $UpgradeStage "${folder}\${stem}.N16"
  StrCpy $UpgradeHeld "${folder}\${stem}.O15"
  StrCpy $BaseOperation "replace $UpgradeLive"
  CreateDirectory "${folder}"
  IfErrors ${failure}
  InitPluginsDir
  StrCpy $UpgradeWitness "$PLUGINSDIR\${stem}.${extension}"
  File "/oname=$PLUGINSDIR\${stem}.${extension}" "${source}"
  IfErrors ${failure}
  Call UpgradeKitFile
  IfErrors ${failure}
!macroend

; Inputs are the four Upgrade paths. Leaves the result in the error flag.
; Preserves all registers, including those used by SameFiles and the flushes.
Function UpgradeKitFile
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $R8
  Push $R9
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors stage
  ClearErrors
  Delete "$UpgradeStage"
  IfErrors failed
  Delete "$UpgradeHeld"
  IfErrors failed
  Push "Setup: kept $UpgradeLive (bytes match)."
  Call AppendSetupLog
  ClearErrors
  Goto done
  stage:
  Call UpgradeStageFile
  IfErrors failed
  Call UpgradePublishFile
  IfErrors failed
  Goto done
  failed:
    SetErrors
  done:
    Pop $R9
    Pop $R8
    Pop $4
    Pop $3
    Pop $2
    Pop $1
    Pop $0
FunctionEnd

; The witness lets a retry distinguish a whole stage from stale bytes.
; Uses $0-$4 and $R8-$R9.
Function UpgradeStageFile
  StrCpy $R8 $UpgradeStage
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 staged
  ClearErrors
  Delete "$UpgradeStage"
  IfErrors failed
  System::Call 'kernel32::CopyFileA(t "$UpgradeWitness", t "$UpgradeStage", i 1) i .r0'
  StrCmp $0 1 0 failed
  staged:
  !insertmacro UpgradePoint 1
  !insertmacro UpgradeFault flush failed
  !insertmacro FlushSetupPath "$UpgradeStage" failed
  !insertmacro UpgradePoint 2
!ifdef UPGRADE_TEST_STOP
  ${If} $UpgradeTestFault == "compare"
  ${AndIf} $UpgradeLive == "$INSTDIR\$UpgradeTestFile"
    System::Call 'kernel32::CopyFileA(t "$EXEDIR\corrupt.bin", t "$UpgradeStage", i 0) i .r0'
    StrCmp $0 1 0 failed
  ${EndIf}
!endif
  Call SameFiles
  IfErrors failed
  !insertmacro UpgradePoint 3
  Return
  failed:
    SetErrors
FunctionEnd

; Publish an already flushed stage. Clobbers $0-$4 and $R8-$R9.
Function UpgradePublishFile
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeStage
  Call SameFiles
  IfErrors changed
  ClearErrors
  Delete "$UpgradeStage"
  IfErrors failed
  Goto remove_held
  changed:
  ClearErrors
  ${If} ${UpgradeMoveIsNT}
    !insertmacro UpgradePoint 4
    !insertmacro UpgradeFault move failed
    !insertmacro UpgradeFault nt-fallback retry_move
    StrCpy $0 0
    System::Call 'kernel32::MoveFileExA(t "$UpgradeStage", t "$UpgradeLive", i 9) i .r0 ?e'
    Pop $1
    StrCmp $0 1 replaced
    StrCmp $1 87 retry_move
    StrCmp $1 50 retry_move
    StrCmp $1 120 0 failed
    retry_move:
    System::Call 'kernel32::MoveFileExA(t "$UpgradeStage", t "$UpgradeLive", i 1) i .r0'
    StrCmp $0 1 0 failed
    !insertmacro UpgradePoint 8
    ; The bytes were flushed before the move, so a flush that fails now
    ; does not make the move a failure.
    !insertmacro FlushSetupPath "$UpgradeLive" replaced
    !insertmacro UpgradePoint 9
    !insertmacro FlushSetupVolume "$UpgradeLive" replaced
    Goto replaced
  ${EndIf}
  ; Keep a held copy across a retry of the gap between the renames.
  IfFileExists "$UpgradeLive" 0 publish
  Delete "$UpgradeHeld"
  IfErrors failed
  Rename "$UpgradeLive" "$UpgradeHeld"
  IfErrors failed
  !insertmacro UpgradePoint 5
  publish:
  !insertmacro UpgradeFault rename restore
  Rename "$UpgradeStage" "$UpgradeLive"
  IfErrors restore
  replaced:
  !insertmacro UpgradePoint 6
  Push "Setup: replaced $UpgradeLive."
  Call AppendSetupLog
  remove_held:
  ClearErrors
  Delete "$UpgradeHeld"
  IfErrors failed
  !insertmacro UpgradePoint 7
  Return
  restore:
    IfFileExists "$UpgradeHeld" 0 failed
    Rename "$UpgradeHeld" "$UpgradeLive"
  failed:
    Push "Setup: could not replace $UpgradeLive."
    Call AppendSetupLog
    SetErrors
FunctionEnd

; UpgradeKitFile preserves the component callers' registers.
Function UpgradeUninstaller
  StrCpy $BaseOperation "write UNINST.EXE"
  StrCpy $UpgradeLive "$INSTDIR\UNINST.EXE"
  StrCpy $UpgradeStage "$INSTDIR\UNINST.N16"
  StrCpy $UpgradeHeld "$INSTDIR\UNINST.O15"
  ClearErrors
  InitPluginsDir
  StrCpy $UpgradeWitness "$PLUGINSDIR\UNINST.EXE"
  WriteUninstaller "$UpgradeWitness"
  IfErrors done
  Call UpgradeKitFile
  done:
FunctionEnd

!ifndef UPGRADE_HROOT_HANDLE
  !define UPGRADE_HROOT_HANDLE 0x80000002
!endif
!ifndef UPGRADE_PREFIX
  !define UPGRADE_PREFIX ""
!endif
!ifndef UPGRADE_WINDOWS
  !define UPGRADE_WINDOWS "$WINDIR"
!endif
!ifndef UPGRADE_SYSTEM
  !define UPGRADE_SYSTEM "$SYSDIR"
!endif

; Reject files mapped for execution using OPEN_EXISTING so the probe
; cannot create a missing program. Uses $0 and $1.
!macro UpgradeCheckWritable path
  ${If} ${FileExists} "${path}"
    StrCpy $UpgradeLive "${path}"
    System::Call 'kernel32::CreateFileA(t "$UpgradeLive", i 0x40000000, i 3, p 0, i 3, i 0, p 0) p .r0'
    StrCmp $0 -1 in_use
    System::Call 'kernel32::CloseHandle(p r0)'
  ${EndIf}
!macroend

; 5 MB: on Windows 95 the four images in the plug-in folder, the new driver,
; the programs beside them and one stage take about 3.5 MB on one volume.
; $0 is an existing directory on the volume. Uses $0-$5.
Function UpgradeCheckSpace
  ${GetRoot} "$0" $0
  StrCpy $4 0
  System::Call 'kernel32::GetDiskFreeSpaceA(t "$0\", *i .r1, *i .r2, *i .r3, *i .r5) i .r4'
  StrCmp $4 0 failed
  IntOp $1 $1 * $2
  StrCmp $1 0 failed
  IntOp $2 $1 - 1
  IntOp $2 $2 + 5242880
  IntOp $2 $2 / $1
  IntCmpU $3 $2 0 failed
  ClearErrors
  Return
  failed:
    SetErrors
FunctionEnd

; Uses $0-$7 and $R6-$R9. All checks precede uninstaller publication.
Function PreflightUpgrade
  !insertmacro UpgradeCheckWritable "$INSTDIR\INFCONV.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\INFCONVC.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\HOSTCTL.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\HOST\HOSTCTL.EXE"
  StrCpy $0 "$INSTDIR"
  Call UpgradeCheckSpace
  IfErrors no_space
  StrCpy $0 "$TEMP"
  Call UpgradeCheckSpace
  IfErrors no_space
  Call UpgradeCheckRenameQueue
  IfErrors restart
  Return
  in_use:
    StrCpy $0 "Close the program using $UpgradeLive and run Setup again."
    Goto failed
  no_space:
    StrCpy $0 "There is not enough free space to stage the upgrade files."
    Goto failed
  restart:
    StrCpy $0 "Restart Windows before upgrading RDC WinWDM."
  failed:
    Push "$0"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

; A queue contains both sources and destinations, including empty
; destinations for deletion. Read its byte count instead of stopping
; at the first empty member. Uses $0-$7 and $R6-$R9.
Function UpgradeCheckRenameQueue
  ${If} ${IsNT}
    StrCpy $R6 1
    Call UpgradeReadNtQueue
    IfErrors failed
    StrCpy $R6 2
    Call UpgradeReadNtQueue
    Return
  ${EndIf}
  IfFileExists "${UPGRADE_WINDOWS}\WININIT.INI" 0 empty_ini
  System::Call 'kernel32::CreateFileA(t "${UPGRADE_WINDOWS}\WININIT.INI", i 0x80000000, i 3, p 0, i 3, i 0, p 0) p .r0'
  StrCmp $0 -1 failed
  System::Call 'kernel32::CloseHandle(p r0)'
  IntOp $4 32768 + ${NSIS_MAX_STRLEN}
  System::Alloc $4
  Pop $R9
  StrCmp $R9 0 failed
  System::Call 'kernel32::GetPrivateProfileSectionA(t "Rename", p R9, i 32767, t "${UPGRADE_WINDOWS}\WININIT.INI") i .R6'
  StrCmp $R6 32765 free_failed
  StrCpy $7 $R9
  StrCpy $R8 0
  next_ini:
    IntCmp $R8 $R6 free_ok 0 free_failed
    System::Call '*$7(&m${NSIS_MAX_STRLEN} .r0)'
    StrLen $R7 $0
    IntOp $4 ${NSIS_MAX_STRLEN} - 1
    IntCmp $R7 $4 free_failed 0 free_failed
    IntOp $R7 $R7 + 1
    ${WordFind} "$0" "=" "+1" $1
    ${WordFind} "$0" "=" "+2" $5
    StrCpy $0 $1
    Call UpgradeQueuedPath
    IfErrors free_failed
    StrCpy $0 $5
    Call UpgradeQueuedPath
    IfErrors free_failed
    IntOp $7 $7 + $R7
    IntOp $R8 $R8 + $R7
    Goto next_ini
  free_ok:
    System::Free $R9
  empty_ini:
    ClearErrors
    Return
  free_failed:
    System::Free $R9
  failed:
    SetErrors
FunctionEnd

!define UPGRADE_SESSION "${UPGRADE_PREFIX}System\CurrentControlSet\Control\Session Manager"

; $R6 selects the pending rename value. Members fit in an ANSI Win32 path.
Function UpgradeReadNtQueue
  StrCpy $1 "PendingFileRenameOperations"
  ${If} $R6 == 2
    StrCpy $1 "PendingFileRenameOperations2"
  ${EndIf}
  System::Call 'advapi32::RegOpenKeyExA(p ${UPGRADE_HROOT_HANDLE}, t "${UPGRADE_SESSION}", i 0, i 1, *p .r5) i .r2'
  StrCmp $2 2 done
  StrCmp $2 0 0 failed
  System::Call 'advapi32::RegQueryValueExA(p r5, t r1, p 0, *i .r3, p 0, *i .R6) i .r2'
  StrCmp $2 2 close_ok
  StrCmp $2 0 0 close_failed
  StrCmp $3 7 0 close_failed
  IntCmpU $R6 65536 0 0 close_failed
  IntOp $4 $R6 + ${NSIS_MAX_STRLEN}
  System::Alloc $4
  Pop $R9
  StrCmp $R9 0 close_failed
  System::Call 'advapi32::RegQueryValueExA(p r5, t r1, p 0, *i .r3, p R9, *i R6 R6) i .r2'
  System::Call 'advapi32::RegCloseKey(p r5)'
  StrCmp $2 0 0 free_failed
  StrCmp $3 7 0 free_failed
  StrCpy $7 $R9
  StrCpy $R8 0
  next:
    IntCmp $R8 $R6 free_ok 0 free_failed
    System::Call '*$7(&m${NSIS_MAX_STRLEN} .r0)'
    StrLen $R7 $0
    IntOp $4 ${NSIS_MAX_STRLEN} - 1
    IntCmp $R7 $4 free_failed 0 free_failed
    IntOp $R7 $R7 + 1
    Call UpgradeQueuedPath
    IfErrors free_failed
    IntOp $7 $7 + $R7
    IntOp $R8 $R8 + $R7
    Goto next
  free_failed:
    System::Free $R9
    Goto failed
  free_ok:
    System::Free $R9
    Goto done
  close_failed:
    System::Call 'advapi32::RegCloseKey(p r5)'
  failed:
    SetErrors
    Return
  close_ok:
    System::Call 'advapi32::RegCloseKey(p r5)'
  done:
    ClearErrors
FunctionEnd

; $0 is a queue member. Uses $0-$4. Return an error for a kit path.
Function UpgradeQueuedPath
  StrCpy $1 $0 1
  StrCmp $1 "!" 0 +2
    StrCpy $0 $0 "" 1
  StrCpy $1 $0 4
  ${If} $1 == "\??\"
  ${OrIf} $1 == "\\?\"
    StrCpy $0 $0 "" 4
  ${EndIf}
  StrCpy $1 $0 12
  ${If} $1 == "\SystemRoot\"
    StrCpy $0 $0 "" 12
    StrCpy $0 "${UPGRADE_WINDOWS}\$0"
  ${EndIf}
  StrLen $2 "$INSTDIR\"
  StrCpy $1 $0 $2
  StrCmp $1 "$INSTDIR\" queued
  GetFullPathName /SHORT $3 "$INSTDIR"
  StrLen $2 "$3\"
  StrCpy $1 $0 $2
  StrCmp $1 "$3\" queued
  StrLen $2 "${UPGRADE_SYSTEM}\"
  StrCpy $1 $0 $2
  StrCmp $1 "${UPGRADE_SYSTEM}\" 0 clear
  StrCpy $1 $0 "" $2
  ${If} $1 == "WDMWAVE.DLL"
  ${OrIf} $1 == "USBD.SYS"
  ${OrIf} $1 == "drivers\WDMHOST.SYS"
  ${OrIf} $1 == "drivers\STREAM.SYS"
  ${OrIf} $1 == "drivers\RDCCNG.SYS"
  ${OrIf} $1 == "drivers\WKW120.SYS"
  ${OrIf} $1 == "drivers\WKW120L.SYS"
  ${OrIf} $1 == "drivers\WKW120U.SYS"
  ${OrIf} $1 == "drivers\WKW120A.SYS"
  ${OrIf} $1 == "drivers\WKS600L.SYS"
  ${OrIf} $1 == "drivers\WKS600U.SYS"
  ${OrIf} $1 == "drivers\WKWDFB.SYS"
    Goto queued
  ${EndIf}
  StrCpy $1 $1 7
  StrCmp $1 "WKW120\" queued
  clear:
    ClearErrors
    Return
  queued:
    SetErrors
FunctionEnd

!macro RemoveUpgradePair switches stem
  Delete ${switches} "${stem}.N16"
  Delete ${switches} "${stem}.O15"
!macroend

!macro RemoveUpgradeStages switches
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\UNINST"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\DESKTOP"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\HOSTCTL"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\INFCONV"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\INFCONVC"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\INFO"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\WINWDM"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\WINWDMB"
!macroend
