; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!include "FileFunc.nsh"
!include "WordFunc.nsh"

Var UpgradeLive
Var UpgradeStage
Var UpgradeHeld
Var UpgradeWitness
; 1 when UpgradePublishFile put a new file in place; the caller clears it.
Var UpgradeReplaced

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
      ${OrIf} $UpgradeLive == "$EXEDIR\$UpgradeTestFile"
        System::Call 'kernel32::ExitProcess(i 9)'
      ${EndIf}
    ${EndIf}
  !macroend
  !macro UpgradeFault name failure
    ${If} $UpgradeTestFault == "${name}"
      StrCmp $UpgradeLive "$INSTDIR\$UpgradeTestFile" ${failure}
      StrCmp $UpgradeLive "$EXEDIR\$UpgradeTestFile" ${failure}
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
  InitPluginsDir
  StrCpy $BaseOperation "unpack ${stem}.${extension}"
  File "/oname=$PLUGINSDIR\${stem}.${extension}" "${source}"
  IfErrors ${failure}
  !insertmacro UpgradeWitnessed "${folder}" ${stem} ${extension} ${failure}
!macroend

; The same for a file that is in $PLUGINSDIR already.
!macro UpgradeWitnessed folder stem extension failure
  ClearErrors
  StrCpy $UpgradeLive "${folder}\${stem}.${extension}"
  StrCpy $UpgradeStage "${folder}\${stem}.N16"
  StrCpy $UpgradeHeld "${folder}\${stem}.O15"
  StrCpy $BaseOperation "replace $UpgradeLive"
  CreateDirectory "${folder}"
  IfErrors ${failure}
  StrCpy $UpgradeWitness "$PLUGINSDIR\${stem}.${extension}"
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
  Call UpgradeCheckStage
  Return
  failed:
    SetErrors
FunctionEnd

; The stage onto the disk, and compared after it. Nothing is written to it.
; Uses $0-$4 and $R8-$R9.
Function UpgradeCheckStage
  StrCpy $R8 $UpgradeStage
  StrCpy $R9 $UpgradeWitness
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
  StrCpy $UpgradeReplaced 1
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
  ; (RDC INF Converter, which may stay as it is: ConverterFind.)
  !insertmacro UpgradeCheckWritable "$INSTDIR\HOSTCTL.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\HOST\HOSTCTL.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\HOST\WAVETEST.EXE"
  !insertmacro UpgradeCheckWritable "$INSTDIR\NTSVC.EXE"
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
    Goto busy
  no_space:
    StrCpy $0 "There is not enough free space to stage the upgrade files."
    Goto failed
  restart:
    StrCpy $0 "Restart Windows before upgrading RDC WinWDM."
  busy:
    SetErrorLevel 2
    Call RedistBusy
    Goto stop
  failed:
    SetErrorLevel 2
  stop:
    Push "$0"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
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
  ; Other lines are added to the file with file calls. Windows' profile calls
  ; answer from a cache that has none of them until it is flushed (issue 0041).
  FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
  Push "${UPGRADE_WINDOWS}\WININIT.INI"
  Call WininitCopy
  Pop $R7
  StrCmp $R7 "none" empty_ini
  StrCmp $R7 "" failed
  IntOp $4 32768 + ${NSIS_MAX_STRLEN}
  System::Alloc $4
  Pop $R9
  StrCmp $R9 0 failed
  System::Call 'kernel32::GetPrivateProfileSectionA(t "Rename", p R9, i 32767, t R7) i .R6'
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
    ; A staged class driver on its way to a name of the kit is this upgrade's
    ; own line, from a run that was cut (UpgradeQueueFile goes on from it).
    StrCpy $2 $5 "" -4
    StrCmp $2 ".N16" 0 ini_other
      StrCpy $0 $5
      Push $1
      Call UpgradeQueuedPath
      Pop $1
      IfErrors 0 ini_other
      StrCpy $0 $1
      Push $1
      Call UpgradeQueuedPath
      Pop $1
      IfErrors ini_counted
    ini_other:
    StrCpy $0 $1
    Call UpgradeQueuedPath
    IfErrors free_failed
    StrCpy $0 $5
    Call UpgradeQueuedPath
    IfErrors free_failed
    ini_counted:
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
  Delete ${switches} "$INSTDIR\WINWDM.N16"
  Delete ${switches} "$INSTDIR\WINWDMB.N16"
  ; On Windows 95 DropVxd deletes the VxDs given up, once their names are on
  ; the disk.
  ${If} ${IsNT}
    Delete ${switches} "$INSTDIR\WINWDM.O15"
  ${EndIf}
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\NTSVC"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\PORTCLS"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\STREAM"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\KS"
!macroend

!ifdef LNT4
; NT 4.0: Setup takes three names in the system's DRIVERS folder, which is not
; the kit's: RDCWDMH.N16, RDCSTRM.N16 and RDCWDMH.SYS (record 0177, section
; 6.3). A file there is the kit's when it is this kit's or the installed one's,
; or has the size and SHA-256 of a released one; any other stays. Each comes
; there whole (SystemPlace), so that a cut leaves no part of one that nothing
; knows. check_upgrade.py holds these to the released kits and to install.c.
!define RELEASED_WDMHOST "573440:E3E0B49A9B5369B1F339ED768CF8268CA8CFD040B88466DE2303E045F329DFBB"
!define RELEASED_WDMHOST_17 "630784:99009C95711DA31175762FB32A6B9BCECD48786E3C66D5EEEC5CB68066C883FC"
!define RELEASED_WDMHOST_18 "630784:31691AB585005D7B13FF4D9DD00A8162FBA325D6CC3403D0C5AF2029B21086ED"
!define RELEASED_WDMHOST_19 "634880:ECC787E6D52176FF3557B3A48443BE97655D77757D49902528765AE7032AEF10"
!define RELEASED_WDMHOST_110 "647168:8B646A487D6785FDF78FA38CA578119906E981BABCFFDE726E6B546AE898C8D8"
!define RELEASED_STREAM "53248:9C0C264994E25638A1A91299FF883FB4E4FFA0434E4BB975B435C878108B74CB"
Var SystemFound
Var SystemKitCopy
Var SystemName

; Goes to label when the size $2 is that of the released identity: reading a
; file through for its SHA-256 takes long on an old computer.
!macro SystemSize identity label
  StrLen $3 "$2:"
  StrCpy $3 "${identity}" $3
  StrCmp $3 "$2:" ${label}
!macroend

!macro SystemCopyFunctions prefix
; "SIZE:DIGEST" of the file named on the stack, in its place; "" for one that
; cannot be read or has the size of none of the kit's.
Function ${prefix}SystemIdentity
  Exch $1
  Push $2
  Push $3
  StrCpy $3 ""
  System::Call 'kernel32::CreateFileA(t r1, i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r1'
  StrCmp $1 -1 done
  System::Call 'kernel32::GetFileSize(p r1, p 0) i .r2'
!if "${prefix}" == ""
  !insertmacro SystemSize "${RELEASED_WDMHOST}" sized
  !insertmacro SystemSize "${RELEASED_WDMHOST_17}" sized
  !insertmacro SystemSize "${RELEASED_WDMHOST_18}" sized
  !insertmacro SystemSize "${RELEASED_WDMHOST_19}" sized
  !insertmacro SystemSize "${RELEASED_WDMHOST_110}" sized
  !insertmacro SystemSize "${RELEASED_STREAM}" sized
  StrCpy $3 ""
  Goto close
  sized:
  StrCpy $3 ""
!else
  ; The installed kit's size is not known here.
  IntCmpU $2 2097152 0 0 close
!endif
  Push $1
  Call ${prefix}KmdfSha256
  Pop $3
  StrCmp $3 "" close
  StrCpy $3 "$2:$3"
  close:
  System::Call 'kernel32::CloseHandle(p r1)'
  done:
  StrCpy $1 $3
  Pop $3
  Pop $2
  Exch $1
FunctionEnd

; $SystemFound: "" when nothing is under the name $R8, 1 for a file of the
; kit's, 0 for any other and for one that cannot be read. $SystemKitCopy is the
; kit's own copy in HOST, and in Setup $UpgradeWitness this Setup's file. Keeps
; the registers and clears the error flag.
Function ${prefix}SystemCopy
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $R9
  StrCpy $SystemFound ""
  IfFileExists "$R8" 0 done
!if "${prefix}" == ""
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 kit
  StrCpy $R9 $SystemKitCopy
  Call SameFiles
  IfErrors 0 kit
!endif
  Push $R8
  Call ${prefix}SystemIdentity
  Pop $0
  StrCmp $0 "" other
  StrCmp $0 "${RELEASED_WDMHOST}" kit
  StrCmp $0 "${RELEASED_WDMHOST_17}" kit
  StrCmp $0 "${RELEASED_WDMHOST_18}" kit
  StrCmp $0 "${RELEASED_WDMHOST_19}" kit
  StrCmp $0 "${RELEASED_WDMHOST_110}" kit
  StrCmp $0 "${RELEASED_STREAM}" kit
!if "${prefix}" != ""
  Push $SystemKitCopy
  Call ${prefix}SystemIdentity
  Pop $1
  StrCmp $0 $1 kit
!endif
  other:
  StrCpy $SystemFound 0
  Goto done
  kit:
  StrCpy $SystemFound 1
  done:
  ClearErrors
  Pop $R9
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd
!macroend
!insertmacro SystemCopyFunctions ""
!insertmacro SystemCopyFunctions "un."

; This Setup's file whole under the free name $R8. It is made under a name of
; the kit's own folder, and the move replaces nothing. Uses $0-$4 and $R8-$R9.
Function SystemPlace
  StrCpy $SystemName $R8
  CreateDirectory "$INSTDIR\HOST"
  ClearErrors
  Delete "$INSTDIR\HOST\WDMHOST.N16"
  IfErrors failed
  System::Call 'kernel32::CopyFileA(t "$UpgradeWitness", t "$INSTDIR\HOST\WDMHOST.N16", i 1) i .r0'
  StrCmp $0 1 0 failed
  !insertmacro UpgradePoint 35
  !insertmacro FlushSetupPath "$INSTDIR\HOST\WDMHOST.N16" failed
  StrCpy $R8 "$INSTDIR\HOST\WDMHOST.N16"
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors failed
  !insertmacro UpgradeFault place failed
  System::Call 'kernel32::MoveFileExA(t "$INSTDIR\HOST\WDMHOST.N16", t "$SystemName", i 8) i .r0'
  StrCmp $0 1 placed
  System::Call 'kernel32::MoveFileExA(t "$INSTDIR\HOST\WDMHOST.N16", t "$SystemName", i 0) i .r0'
  StrCmp $0 1 0 failed
  !insertmacro FlushSetupVolume "$SystemName" placed
  placed:
  !insertmacro UpgradePoint 36
  ClearErrors
  Return
  failed:
    Delete "$INSTDIR\HOST\WDMHOST.N16"
    Push "Setup: could not make $SystemName."
    Call AppendSetupLog
    SetErrors
FunctionEnd

; UpgradeKitFile for a file in the system's folder, with $SystemKitCopy beside
; the four Upgrade paths. Keeps the registers. $SystemMade says what it did: 1
; when the file under the driver's name can only be one that this run made, 0
; when it put a stage back that was there, "" when it did neither.
Var SystemMade
Function UpgradeSystemFile
  StrCpy $SystemMade ""
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $R8
  Push $R9
  StrCpy $R8 $UpgradeStage
  Call SystemCopy
  ${If} $SystemFound == 1
  ${AndIfNot} ${FileExists} "$UpgradeLive"
    ; A file that a cut move lost goes back from the stage first, also one of
    ; another release, so that the disk is never without it.
    !insertmacro FlushSetupPath "$UpgradeStage" failed
    System::Call 'kernel32::MoveFileExA(t "$UpgradeStage", t "$UpgradeLive", i 8) i .r0'
    ${If} $0 != 1
      System::Call 'kernel32::MoveFileExA(t "$UpgradeStage", t "$UpgradeLive", i 0) i .r0'
    ${EndIf}
    StrCmp $0 1 0 failed
    StrCpy $SystemMade 0
    StrCpy $UpgradeReplaced 1
    StrCpy $SystemFound ""
  ${EndIf}
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  ${IfNot} ${Errors}
    ${If} $SystemFound == 1
      Delete "$UpgradeStage"
      IfErrors failed
    ${EndIf}
    Push "Setup: kept $UpgradeLive (bytes match)."
    Call AppendSetupLog
    ClearErrors
    Goto done
  ${EndIf}
  ClearErrors
  StrCmp $SystemFound 0 failed
  StrCpy $R8 $UpgradeStage
  ${If} $SystemFound == 1
    Call SameFiles
    IfErrors 0 staged
    ClearErrors
    Delete "$UpgradeStage"
    IfErrors failed
  ${EndIf}
  Call SystemPlace
  IfErrors failed
  ${If} $SystemMade == ""
    StrCpy $SystemMade 1
  ${EndIf}
  staged:
  ; Never UpgradeStageFile, which writes under the stage's own name. After a
  ; failure the whole stage stays for the next run.
  Call UpgradeCheckStage
  IfErrors failed
  Call UpgradePublishFile
  IfErrors 0 done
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

; The Upgrade paths of a file in the system's folder. NT moves over the file,
; so nothing is ever held there.
!macro SystemPaths stem stage
  StrCpy $UpgradeWitness "$PLUGINSDIR\${stem}.SYS"
  StrCpy $UpgradeLive "${UPGRADE_SYSTEM}\drivers\${stem}.SYS"
  StrCpy $UpgradeStage "${UPGRADE_SYSTEM}\drivers\${stage}.N16"
  StrCpy $UpgradeHeld "$INSTDIR\HOST\${stem}.O15"
  StrCpy $SystemKitCopy "$INSTDIR\HOST\${stem}.SYS"
!macroend

; With the paths of SystemPaths, whether the driver in the system's folder is
; Setup's to put in place: $SystemFound 1 or 0. $SystemOwned is 1 when Setup's
; mark on the service says so. The error flag: the driver cannot be read, which
; proves nothing. Both the check before the first change and the refresh ask
; here. Uses $0-$4 and $R8-$R9.
Var SystemOwned
; 1 when this run refreshes the drivers (CheckSystemNames).
Var SystemRefresh
Function SystemWanted
  StrCpy $SystemFound 1
  ${IfNot} ${FileExists} "$UpgradeLive"
    StrCmp $SystemOwned 1 done
    ; A whole stage of the kit's: a cut move lost the driver.
    StrCpy $R8 $UpgradeStage
    Call SystemCopy
    StrCmp $SystemFound 1 done
    StrCpy $SystemFound 0
    Goto done
  ${EndIf}
  ; A copy read to its end is compared, so that a failed read is not taken
  ; for a difference.
  System::Call 'kernel32::CopyFileA(t "$UpgradeLive", t "$PLUGINSDIR\SYSTEM.CUR", i 0) i .r0'
  ${If} $0 != 1
    SetErrors
    Return
  ${EndIf}
  StrCmp $SystemOwned 1 done
  StrCpy $R8 "$PLUGINSDIR\SYSTEM.CUR"
  Call SystemCopy
  done:
  ClearErrors
FunctionEnd

; Before Setup changes anything: a name it needs in the system's folder is free
; or has a file of the kit's. Uses $0-$4 and $R8-$R9.
!macro CheckSystemNames source stem stage taken failure
  StrCpy $BaseOperation "check ${UPGRADE_SYSTEM}\drivers\${stage}.N16"
  ClearErrors
  InitPluginsDir
  File "/oname=$PLUGINSDIR\${stem}.SYS" "${source}"
  IfErrors ${failure}
  !insertmacro SystemPaths ${stem} ${stage}
  Call SystemWanted
  IfErrors ${failure}
  StrCmp $SystemFound 1 0 names_${stem}
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 names_${stem}
  StrCpy $R8 $UpgradeStage
  Call SystemCopy
  StrCmp $SystemFound 0 ${taken}
  ${If} ${stem} == WDMHOST
  ${AndIf} $SystemRefresh == 1
    Call HostServiceRead
    IfErrors ${failure}
    ${If} $0 == "0"
    ${AndIf} $1 == "${HOST_BOOT_IMAGE}"
      StrCpy $R8 "${HOST_SIDE_FILE}"
      Call SystemCopy
      StrCmp $SystemFound 0 ${taken}
    ${EndIf}
  ${EndIf}
  names_${stem}:
  ClearErrors
!macroend
!endif

; Before the HOST folder itself, whose copies tell what of the names Setup takes
; in the system's folder is the kit's (SystemCopy). Those three go now or not at
; all: at the next start another program's file could have the name.
!macro RemoveHostStages switches
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\HOST\WDMHOST"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\HOST\STREAM"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\HOST\WAVETEST"
  !insertmacro RemoveUpgradePair "${switches}" "$INSTDIR\HOST\WDMWAVE"
!ifdef LNT4
  ${If} ${IsWinNT4}
    StrCpy $SystemKitCopy "$INSTDIR\HOST\STREAM.SYS"
    StrCpy $R8 "${UPGRADE_SYSTEM}\drivers\RDCSTRM.N16"
    Call un.SystemCopy
    ${If} $SystemFound == 1
      Delete "$R8"
    ${EndIf}
    StrCpy $SystemKitCopy "$INSTDIR\HOST\WDMHOST.SYS"
    StrCpy $R8 "${UPGRADE_SYSTEM}\drivers\RDCWDMH.N16"
    Call un.SystemCopy
    ${If} $SystemFound == 1
      Delete "$R8"
    ${EndIf}
    StrCpy $R8 "${HOST_SIDE_FILE}"
    Call un.SystemCopy
    StrCmp $SystemFound 1 0 host_side_kept
    ; Never the file the service names, or may name when it cannot be read.
    ReadRegStr $0 ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath"
    ${If} $0 == ""
      ClearErrors
      ReadRegDWORD $0 ${UPGRADE_HROOT} "${HOSTKEY}" "Start"
    ${EndIf}
    StrCmp $0 "${HOST_BOOT_IMAGE}" +2
    StrCmp $0 "${HOST_IMAGE}" 0 host_side_named
      ; The disk may still name it when the flush of the name failed.
      ClearErrors
      WriteRegExpandStr ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath" $0
      IfErrors host_side_kept
      !insertmacro FlushSetupKey "${HOSTKEY}" host_side_kept
      StrCpy $0 ""
    host_side_named:
    ${If} $0 == ""
      Delete "${HOST_SIDE_FILE}"
    ${EndIf}
    host_side_kept:
    ClearErrors
  ${EndIf}
!endif
!macroend

; WDMHOST with Start 0 is loaded before Windows can repair anything: on FAT a
; power cut in the move of its file could leave a system that does not start
; (record 0177, section 6.3). While the file is replaced the service names a
; second whole copy, RDCWDMH.SYS, which goes when the name is back on the disk.
!ifndef UPGRADE_HROOT
  !define UPGRADE_HROOT HKLM
!endif
; HOSTCTL writes the first name. NT does not find a boot driver by it: a
; service with Start 0 that Windows starts through has the second (record 0190,
; section 9), and the copy is named in that form.
!define HOST_IMAGE "\SystemRoot\System32\drivers\WDMHOST.SYS"
!define HOST_BOOT_IMAGE "System32\drivers\WDMHOST.SYS"
!define HOST_SIDE_IMAGE "System32\drivers\RDCWDMH.SYS"
!define HOST_SIDE_FILE "${UPGRADE_SYSTEM}\drivers\RDCWDMH.SYS"

; $0: the file the service names, HOST_IMAGE for each name of the kit's own.
Function HostServiceImage
  ReadRegStr $0 ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath"
  StrCmp $0 "${HOST_SIDE_IMAGE}" +2
  StrCmp $0 "${HOST_BOOT_IMAGE}" 0 +2
    StrCpy $0 "${HOST_IMAGE}"
  ClearErrors
FunctionEnd

!ifdef LNT4
Var HostSideMutex
Var HostSideSame
Var HostSideName
Var HostSideKeep

; $0: the service's Start, $1: the file it names; each "" when it is not there
; or of another type. The error flag: a read failed otherwise, which proves
; nothing. Uses $2-$4.
Function HostServiceRead
  StrCpy $0 ""
  StrCpy $1 ""
  ClearErrors
  Push $5
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i ${UPGRADE_HROOT_HANDLE}, t "${HOSTKEY}", i 0, i 1, *i .r3) i .r2'
  StrCmp $2 2 done
  StrCmp $2 0 0 failed
  StrCpy $2 5
  System::Call 'advapi32::RegQueryValueExA(i r3, t "Start", i 0, *i .r4, *i .r0, *i 4r5) i .r2'
  ${If} $2 != 0
  ${OrIf} $4 != 4
    StrCpy $0 ""
  ${EndIf}
  StrCmp $2 0 image
  StrCmp $2 2 image
  StrCmp $2 234 image close
  image:
  StrCpy $2 5
  System::Call 'advapi32::RegQueryValueExA(i r3, t "ImagePath", i 0, *i .r4, t .r1, *i ${NSIS_MAX_STRLEN}r5) i .r2'
  ${If} $2 != 0
    StrCpy $1 ""
  ${ElseIf} $4 != 1
  ${AndIf} $4 != 2
    StrCpy $1 ""
  ${EndIf}
  StrCmp $2 2 0 +2
    StrCpy $2 0
  StrCmp $2 234 0 +2
    StrCpy $2 0
  close:
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 0 done
  failed:
  Pop $5
  SetErrors
  Return
  done:
  Pop $5
  ClearErrors
FunctionEnd

; The mutex of whoever changes how the service starts (record 0190, section 5),
; from the look at Start to the end of the move. A Setup that stops in between
; gives it up with its thread.
Function HostSideUnlock
  System::Call 'kernel32::ReleaseMutex(i $HostSideMutex)'
  System::Call 'kernel32::CloseHandle(i $HostSideMutex)'
FunctionEnd

; Before the move. Inputs are the paths of WDMHOST.SYS (SystemPaths); the
; result is the error flag. Uses $0-$4 and $R8-$R9.
; $HostSideSame is 1 when the file is this kit's already: this one comparison
; decides, so that a later read that fails moves nothing without the copy.
Function HostSideOn
  StrCpy $HostSideSame 0
  StrCpy $HostSideKeep 0
  StrCpy $1 -1
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "RDC-WDMHOST-Start") i .s'
  Pop $HostSideMutex
  ${If} $HostSideMutex != 0
    System::Call 'kernel32::WaitForSingleObject(i $HostSideMutex, i 60000) i .r1'
  ${EndIf}
  ${If} $1 != 0
  ${AndIf} $1 != 128
    Goto failed
  ${EndIf}
  Call HostServiceRead
  IfErrors failed
  ; Windows may have started from the copy, and Last Known Good names it until
  ; the next start is taken over: this run leaves the file, a later one deletes it.
  StrCmp $1 "${HOST_SIDE_IMAGE}" 0 +2
    StrCpy $HostSideKeep 1
  StrCmp $0 "0" 0 unneeded
  Push $1
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  Pop $0
  ${IfNot} ${Errors}
    StrCpy $HostSideSame 1
    Goto unneeded
  ${EndIf}
  ClearErrors
  ; Named by a run that was cut: it may be the file Windows started from, and
  ; is whole. The name is written again, since its flush may have failed.
  StrCmp $0 "${HOST_SIDE_IMAGE}" copied
  ; By HOSTCTL's name Windows did not start through it.
  StrCmp $0 "${HOST_BOOT_IMAGE}" 0 unneeded
  ; An older copy: the disk may still name it when the flush of the name
  ; failed in an earlier run.
  ${If} ${FileExists} "${HOST_SIDE_FILE}"
    ClearErrors
    WriteRegExpandStr ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath" "${HOST_BOOT_IMAGE}"
    IfErrors failed
    !insertmacro FlushSetupKey "${HOSTKEY}" failed
  ${EndIf}
  StrCpy $R8 "${HOST_SIDE_FILE}"
  Call SystemCopy
  StrCmp $SystemFound 0 failed
  Delete "${HOST_SIDE_FILE}"
  IfErrors failed
  Call SystemPlace
  IfErrors failed
  !insertmacro FlushSetupVolume "${UPGRADE_SYSTEM}" failed
  copied:
  !insertmacro UpgradePoint 31
  ClearErrors
  WriteRegExpandStr ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath" "${HOST_SIDE_IMAGE}"
  IfErrors failed
  !insertmacro FlushSetupKey "${HOSTKEY}" failed
  Call SettleSystemHive
  !insertmacro UpgradePoint 32
  unneeded:
  ClearErrors
  Return
  failed:
  Call HostSideUnlock
  Push "Setup: could not keep a second copy of $UpgradeLive."
  Call AppendSetupLog
  SetErrors
FunctionEnd

; The service's file can be of no kit known here: another program's, a test
; build, or a damaged one. Setup puts its own in place all the same, for the
; service names it, and keeps the other as WDMHOST.B01 to .B99 beside it
; (issue 0035). One that has the bytes already is enough. The result is the
; error flag. Uses $0-$4 and $R8-$R9.
Function HostKeepOther
  StrCpy $R8 $UpgradeLive
  Call SystemCopy
  StrCmp $SystemFound 0 0 done
  Push $5
  StrCpy $5 0
  next:
    IntOp $5 $5 + 1
    IntCmp $5 99 0 0 failed
    IntFmt $0 "%02u" $5
    StrCpy $R9 "${UPGRADE_SYSTEM}\drivers\WDMHOST.B$0"
    IfFileExists "$R9" 0 copy
    Call SameFiles
    IfErrors next kept
  copy:
  ; In the kit's folder first (as SystemPlace), so that a cut leaves no part
  ; of it beside the driver.
  CreateDirectory "$INSTDIR\HOST"
  ClearErrors
  Delete "$INSTDIR\HOST\WDMHOST.N16"
  IfErrors failed
  System::Call 'kernel32::CopyFileA(t R8, t "$INSTDIR\HOST\WDMHOST.N16", i 1) i .r0'
  StrCmp $0 1 0 failed
  SetFileAttributes "$INSTDIR\HOST\WDMHOST.N16" NORMAL
  !insertmacro FlushSetupPath "$INSTDIR\HOST\WDMHOST.N16" failed
  ClearErrors
  Rename "$INSTDIR\HOST\WDMHOST.N16" "$R9"
  IfErrors failed
  kept:
  Pop $5
  Push "Setup: $UpgradeLive was not a file of this kit. It is kept as $R9."
  Call AppendSetupLog
  done:
  ClearErrors
  Return
  failed:
  Pop $5
  Push "Setup: could not keep a copy of $UpgradeLive, which is not a file of this kit."
  Call AppendSetupLog
  SetErrors
FunctionEnd

; After the move, and in a run that goes on after a cut.
Function HostSideOff
  Call HostServiceRead
  IfErrors failed
  StrCpy $HostSideName "${HOST_BOOT_IMAGE}"
  StrCmp $1 "${HOST_SIDE_IMAGE}" back
  ; No copy of the kit's, nothing to do. With one the name is written again
  ; before the copy goes, since its flush may have failed in an earlier run.
  StrCpy $HostSideName $1
  StrCmp $1 "${HOST_BOOT_IMAGE}" +2
  StrCmp $1 "${HOST_IMAGE}" 0 done
  StrCpy $R8 "${HOST_SIDE_FILE}"
  Call SystemCopy
  StrCmp $SystemFound 1 0 done
  back:
  ; Its bytes were flushed under the staged name before the move. The file
  ; itself may be running, which some versions do not open for writing.
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors failed
  !insertmacro FlushSetupVolume "${UPGRADE_SYSTEM}" failed
  !insertmacro UpgradePoint 33
  ClearErrors
  WriteRegExpandStr ${UPGRADE_HROOT} "${HOSTKEY}" "ImagePath" $HostSideName
  IfErrors failed
  !insertmacro FlushSetupKey "${HOSTKEY}" failed
  Call SettleSystemHive
  !insertmacro UpgradePoint 34
  StrCmp $HostSideKeep 1 done
  StrCpy $R8 "${HOST_SIDE_FILE}"
  Call SystemCopy
  StrCmp $SystemFound 1 0 done
  Delete "${HOST_SIDE_FILE}"
  done:
  Call HostSideUnlock
  ClearErrors
  Return
  failed:
  Call HostSideUnlock
  Push "Setup: could not give the WDMHOST service its file back."
  Call AppendSetupLog
  SetErrors
FunctionEnd
!endif

; The kit's driver files (design record 0177, sections 6.1 and 6.3). Each is
; compared first, so a kit that changed none writes none. A new one is staged
; and moved over the old, also while the system has that loaded; it runs from
; the next start, which Setup asks for.
!macro RefreshDriver source folder stem extension failure
  StrCpy $UpgradeReplaced ""
  !insertmacro UpgradePayload "${source}" "${folder}" ${stem} ${extension} ${failure}
  ${If} $UpgradeReplaced == 1
    SetRebootFlag true
  ${EndIf}
!macroend

; The copy in the system's folder is the kit's when it is the file the kit
; has in HOST, where HOSTCTL took it from, so it goes before that one; one
; already this kit's is a run that was cut between the two, and a released
; one can be back from the stage of an earlier Setup (SystemCopy). With owned,
; Setup's own mark tells it too. Anything else is another's and stays, but a
; file that cannot be read is a failure: the kit's copy, which would tell,
; must not go. The staged name is stage, not the driver's: the folder is not
; the kit's. A file that is gone is put back when it is Setup's own or when a
; staged copy of the kit's is still there: a move that was cut can lose the
; name on FAT. Uses $0-$4 and $R8-$R9.
!macro RefreshSystemDriver source stem stage owned failure
  StrCpy $SystemOwned "${owned}"
  ${If} ${FileExists} "${UPGRADE_SYSTEM}\drivers\${stem}.SYS"
  ${OrIf} $SystemOwned == "1"
  ${OrIf} ${FileExists} "${UPGRADE_SYSTEM}\drivers\${stage}.N16"
    StrCpy $BaseOperation "replace ${UPGRADE_SYSTEM}\drivers\${stem}.SYS"
    ClearErrors
    InitPluginsDir
    File "/oname=$PLUGINSDIR\${stem}.SYS" "${source}"
    IfErrors ${failure}
    !insertmacro SystemPaths ${stem} ${stage}
    Call SystemWanted
    IfErrors ${failure}
    StrCmp $SystemFound 1 refresh_${stem}
    IfFileExists "$UpgradeLive" 0 left_${stem}
    Push "Setup: left ${UPGRADE_SYSTEM}\drivers\${stem}.SYS, which is not the kit's."
    Call AppendSetupLog
    Goto left_${stem}
    refresh_${stem}:
    StrCpy $UpgradeReplaced ""
    ClearErrors
    StrCpy $HostSideSame 0
    ${If} ${stem} == WDMHOST
      Call HostKeepOther
      IfErrors ${failure}
      Call HostSideOn
      IfErrors ${failure}
    ${EndIf}
    ${If} $HostSideSame == 1
      StrCpy $R8 $UpgradeStage
      Call SystemCopy
      ${If} $SystemFound == 1
        Delete "$UpgradeStage"
      ${EndIf}
    ${Else}
      Call UpgradeSystemFile
    ${EndIf}
    ${If} ${Errors}
      ${If} ${stem} == WDMHOST
        Call HostSideUnlock
      ${EndIf}
      Goto ${failure}
    ${EndIf}
    ${If} $UpgradeReplaced == 1
      SetRebootFlag true
    ${EndIf}
    ${If} ${stem} == WDMHOST
      Call HostSideOff
      IfErrors ${failure}
    ${EndIf}
    left_${stem}:
    ClearErrors
  ${EndIf}
!macroend

; Windows 95: $0 is 1 when WININIT.INI has Windows put $UpgradeStage in the
; place of $UpgradeLive at its next start. Uses $1-$3.
Function UpgradeStageQueued
  StrCpy $0 0
  GetFullPathName /SHORT $1 "$UpgradeLive"
  GetFullPathName /SHORT $2 "$UpgradeStage"
  StrCmp $1 "" done
  StrCmp $2 "" done
  FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
  ReadINIStr $3 "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$1"
  StrCmp $3 $2 0 done
    StrCpy $0 1
  done:
  ClearErrors
FunctionEnd

; Windows 95: a class driver that is there is swapped by Windows at its next
; start, before the VxD that loads it. There is no move over a file on 9x, so
; a cut between two renames would leave the driver missing; and until the
; restart the VxD that is running keeps the drivers it came with. Inputs are
; the four Upgrade paths; leaves the result in the error flag and preserves
; the registers.
Function UpgradeQueueFile
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $R8
  Push $R9
  IfFileExists "$UpgradeLive" 0 publish
  Call UpgradeStageQueued
  StrCmp $0 1 stage
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 publish
  stage:
  Call UpgradeStageFile
  IfErrors failed
  Call UpgradeStageQueued
  StrCmp $0 1 queued
!ifdef UPGRADE_TEST_STOP
  !insertmacro UpgradeFault queue confirm
  GetFullPathName /SHORT $1 "$UpgradeLive"
  GetFullPathName /SHORT $2 "$UpgradeStage"
  WriteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$1" "$2"
!else
  Rename /REBOOTOK "$UpgradeStage" "$UpgradeLive"
!endif
  !insertmacro UpgradePoint 19
  Goto confirm
  confirm:
  ; NSIS does not report a line it could not write.
  Call UpgradeStageQueued
  StrCmp $0 1 0 failed
  queued:
  Push "Setup: $UpgradeLive is replaced when Windows next starts."
  Call AppendSetupLog
  SetRebootFlag true
  ClearErrors
  Goto done
  publish:
  ; Missing, or already this kit's: nothing for Windows to do.
  Call UpgradeKitFile
  IfErrors 0 done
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

; Windows 95's uninstaller: the lines that would put a class driver back.
!macro RemoveQueuedDrivers
  ${IfNot} ${IsNT}
    GetFullPathName /SHORT $0 "$INSTDIR"
    ; Flushed on both sides: the deletions around these lines are written to
    ; the file with file calls, and the cache is written over it (issue 0041).
    FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
    DeleteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$0\KS.SYS"
    DeleteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$0\STREAM.SYS"
    DeleteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$0\PORTCLS.SYS"
    FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
    ClearErrors
  ${EndIf}
!macroend

!macro QueueDriver source folder stem failure
  ClearErrors
  StrCpy $UpgradeLive "${folder}\${stem}.SYS"
  StrCpy $UpgradeStage "${folder}\${stem}.N16"
  StrCpy $UpgradeHeld "${folder}\${stem}.O15"
  StrCpy $BaseOperation "replace $UpgradeLive"
  InitPluginsDir
  StrCpy $UpgradeWitness "$PLUGINSDIR\${stem}.SYS"
  File "/oname=$PLUGINSDIR\${stem}.SYS" "${source}"
  IfErrors ${failure}
  Call UpgradeQueueFile
  IfErrors ${failure}
!macroend

!macro BaseDriverCompare stem
  StrCpy $R8 "$INSTDIR\WINWDM.SYS"
  StrCpy $R9 "$PLUGINSDIR\${stem}.SYS"
  Call SameFiles
  IfErrors +3
    StrCpy $5 "${stem}"
    Goto selected
!macroend

; The WINWDM.SYS of 1.5 to 1.9 have this size, and these two bytes hold the
; WDM level. setup_upgrade_test.py checks this against the released files.
!define UPGRADENT_SIZE 28672
!define UPGRADENT_LEVEL1 4097
!define UPGRADENT_LEVEL2 4108

; NT 4.0's WINWDM.SYS, at the level of the installed one. Uses $0-$6 and
; $R8-$R9. Failure leaves the error flag set.
!macro RefreshBaseDriverFunction w100 w105 w110 w120
Function RefreshBaseDriver
  StrCpy $BaseOperation "replace $INSTDIR\WINWDM.SYS"
  ClearErrors
  InitPluginsDir
  File "/oname=$PLUGINSDIR\W100.SYS" "${w100}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W105.SYS" "${w105}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W110.SYS" "${w110}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W120.SYS" "${w120}"
  IfErrors failed
  !insertmacro BaseDriverCompare W100
  !insertmacro BaseDriverCompare W105
  !insertmacro BaseDriverCompare W110
  !insertmacro BaseDriverCompare W120
  StrCpy $5 ""
  ClearErrors
  FileOpen $6 "$INSTDIR\WINWDM.SYS" r
  IfErrors recorded_level
  FileSeek $6 0 END $0
  ${If} $0 == ${UPGRADENT_SIZE}
    FileSeek $6 ${UPGRADENT_LEVEL1} SET
    FileReadByte $6 $1
    FileSeek $6 ${UPGRADENT_LEVEL2} SET
    FileReadByte $6 $2
    ${If} "$1 $2" == "144 0"
      StrCpy $5 W100
    ${ElseIf} "$1 $2" == "148 4"
      StrCpy $5 W105
    ${ElseIf} "$1 $2" == "152 8"
      StrCpy $5 W110
    ${ElseIf} "$1 $2" == "156 12"
      StrCpy $5 W120
    ${EndIf}
  ${EndIf}
  FileClose $6
  StrCmp $5 "" 0 selected
  recorded_level:
  Push "Setup: WINWDM.SYS has unrecognized bytes; using the recorded WDM level."
  Call AppendSetupLog
  StrCpy $5 $CurrentWdm
  StrCmp $5 "" 0 +2
    StrCpy $5 $Target
  ${If} $5 == "1.00"
    StrCpy $5 W100
  ${ElseIf} $5 == "1.05"
    StrCpy $5 W105
  ${ElseIf} $5 == "1.10"
    StrCpy $5 W110
  ${Else}
    StrCpy $5 W120
  ${EndIf}
  selected:
  StrCpy $UpgradeReplaced ""
  StrCpy $UpgradeWitness "$PLUGINSDIR\$5.SYS"
  StrCpy $UpgradeLive "$INSTDIR\WINWDM.SYS"
  StrCpy $UpgradeStage "$INSTDIR\WINWDM.N16"
  StrCpy $UpgradeHeld "$INSTDIR\WINWDM.O15"
  ClearErrors
  Call UpgradeKitFile
  IfErrors failed
  ${If} $UpgradeReplaced == 1
    SetRebootFlag true
  ${EndIf}
  ClearErrors
  Return
  failed:
    SetErrors
FunctionEnd
!macroend

; On NT 4.0, after each step that adds to the SYSTEM hive. A hive that grew has
; its new length on the disk only once the file system writes the file's
; record, seconds later when left to itself, and the OS loader reads the
; volume without its log: until then a power cut leaves SYSTEM and SYSTEM.ALT
; cut short and Windows does not start. The hive first, so that nothing is left
; for Windows to write later, then Windows' volume. A volume that cannot be
; flushed is logged and fails nothing.
!macro SettleHiveFunction prefix
Function ${prefix}SettleSystemHive
  ${If} ${IsWinNT4}
    Push $0
    Push $1
    Push $2
    Push $3
    !insertmacro FlushSetupKey "System" unsettled
    !insertmacro FlushSetupVolume "$WINDIR" unsettled
    Goto settled
    unsettled:
    Push "Setup: HKEY_LOCAL_MACHINE\System did not flush (error $SetupFlushStatus)."
    Call ${prefix}AppendSetupLog
    settled:
    ClearErrors
    Pop $3
    Pop $2
    Pop $1
    Pop $0
  ${EndIf}
FunctionEnd
!macroend
!insertmacro SettleHiveFunction ""
!insertmacro SettleHiveFunction "un."
