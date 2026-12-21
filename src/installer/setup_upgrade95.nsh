; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!ifdef L95
!ifndef UPGRADE95_HROOT
  !define UPGRADE95_HROOT HKLM
!endif
!ifndef UPGRADE95_FOLDER
  !define UPGRADE95_FOLDER "$INSTDIR"
!endif
!define UPGRADE95_KEY "${UPGRADE_PREFIX}${VXD}"

; The four VxDs of releases/rdc-winwdm-1.5/95/SETUP.EXE have this size and
; differ in three bytes alone, which hold the WDM level. setup_upgrade_test.py
; checks this against the released files.
!define UPGRADE95_SIZE_15 482977
!define UPGRADE95_LEVEL1_15 36600
!define UPGRADE95_LEVEL2_15 360713
!define UPGRADE95_LEVEL3_15 360724

Var Upgrade95Active

; Preserve the registration's value for the durability read-back.
; Clobbers no registers.
Function CheckUpgrade95Registration
  ClearErrors
  ReadRegStr $Upgrade95Active ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" "StaticVxD"
  IfErrors collision
  StrCmp $Upgrade95Active "${UPGRADE95_FOLDER}\WINWDM.386" done
  StrCmp $Upgrade95Active "${UPGRADE95_FOLDER}\WINWDMB.386" done
  collision:
    StrCpy $BaseOperation "verify the installed StaticVxD"
    Push "Setup: the Windows 95 driver registration is missing or belongs to another installation."
    Call AppendSetupLog
    SetErrors
  done:
FunctionEnd

!macro Upgrade95Compare stem
  StrCpy $R8 $Upgrade95Active
  StrCpy $R9 "$PLUGINSDIR\${stem}.386"
  Call SameFiles
  IfErrors +3
    StrCpy $5 "${stem}"
    Goto selected
!macroend

; The registry names the boot image. Leave it whole while writing the other
; slot and keep it for the last known good registry after changing the value.
; Uses $0-$6 and $R8-$R9. Failure leaves the error flag set.
!macro Upgrade95Function w100 w105 w110 w120
Function Upgrade95Vxd
  Call CheckUpgrade95Registration
  IfErrors done
  StrCpy $BaseOperation "stage the Windows 95 driver"
  ClearErrors
  InitPluginsDir
  File "/oname=$PLUGINSDIR\W100.386" "${w100}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W105.386" "${w105}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W110.386" "${w110}"
  IfErrors failed
  File "/oname=$PLUGINSDIR\W120.386" "${w120}"
  IfErrors failed

  ; A cut after the switch or repeated maintenance already has our image.
  !insertmacro Upgrade95Compare W100
  !insertmacro Upgrade95Compare W105
  !insertmacro Upgrade95Compare W110
  !insertmacro Upgrade95Compare W120
  ; The level bytes of a 1.5 image: 104, 108, 112 or 116 twice, then 0 to 12.
  StrCpy $5 ""
  ClearErrors
  FileOpen $6 "$Upgrade95Active" r
  IfErrors recorded_level
  FileSeek $6 0 END $0
  ${If} $0 == ${UPGRADE95_SIZE_15}
    FileSeek $6 ${UPGRADE95_LEVEL1_15} SET
    FileReadByte $6 $1
    FileSeek $6 ${UPGRADE95_LEVEL2_15} SET
    FileReadByte $6 $2
    FileSeek $6 ${UPGRADE95_LEVEL3_15} SET
    FileReadByte $6 $3
    ${If} "$1 $2 $3" == "104 104 0"
      StrCpy $5 W100
    ${ElseIf} "$1 $2 $3" == "108 108 4"
      StrCpy $5 W105
    ${ElseIf} "$1 $2 $3" == "112 112 8"
      StrCpy $5 W110
    ${ElseIf} "$1 $2 $3" == "116 116 12"
      StrCpy $5 W120
    ${EndIf}
  ${EndIf}
  FileClose $6
  StrCmp $5 "" 0 selected
  recorded_level:
  Push "Setup: Windows 95 driver has unrecognized bytes; using the recorded WDM level."
  Call AppendSetupLog
  ${If} $Target == "1.00"
    StrCpy $5 W100
  ${ElseIf} $Target == "1.05"
    StrCpy $5 W105
  ${ElseIf} $Target == "1.10"
    StrCpy $5 W110
  ${Else}
    StrCpy $5 W120
  ${EndIf}
  selected:
  StrCpy $UpgradeWitness "$PLUGINSDIR\$5.386"
  StrCpy $R8 $Upgrade95Active
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors prepare_other
  Push "Setup: kept $Upgrade95Active (bytes match)."
  Call AppendSetupLog
  Goto switched
  prepare_other:
  StrCpy $5 "${UPGRADE95_FOLDER}\WINWDM"
  StrCmp $Upgrade95Active "$5.386" 0 +2
    StrCpy $5 "${UPGRADE95_FOLDER}\WINWDMB"
  StrCpy $UpgradeLive "$5.386"
  ; Nothing names this file yet, so it is written, flushed and compared under
  ; its final name. A rename afterwards could reach the disk later than the
  ; registry value that names it.
  StrCpy $UpgradeStage $UpgradeLive
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 write_other
  ClearErrors
  Delete "$UpgradeLive"
  IfErrors in_use
  !insertmacro UpgradePoint 10
  write_other:
  Call UpgradeStageFile
  IfErrors failed
  StrCpy $BaseOperation "publish the Windows 95 StaticVxD"
  ClearErrors
  !insertmacro UpgradePoint 13
  !insertmacro UpgradeFault vxd-write failed
  WriteRegStr ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" "StaticVxD" "$UpgradeLive"
  IfErrors failed
  !insertmacro UpgradePoint 14
  !insertmacro FlushSetupKey "${UPGRADE95_KEY}" failed
  !insertmacro UpgradePoint 15
  StrCpy $Upgrade95Active $UpgradeLive
  SetRebootFlag true
  Push "Setup: Windows 95 driver switched to $Upgrade95Active."
  Call AppendSetupLog
  switched:
  ; An upgrade that goes on after a cut may find the switch made and the old
  ; driver still running.
  ${If} $UpgradeFrom != ""
    SetRebootFlag true
  ${EndIf}
  ClearErrors
  !insertmacro UpgradePoint 16
  Return
  in_use:
    Push "Restart Windows and run Setup again to finish replacing the Windows 95 driver."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Restart Windows and run Setup again to finish replacing the Windows 95 driver." /SD IDOK
  failed:
    SetErrors
  done:
FunctionEnd
!macroend
!endif
