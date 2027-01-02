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

; The four VxDs of 95/SETUP.EXE in releases/rdc-winwdm-1.5 to -1.10 have these
; sizes and differ only where they hold the WDM level; three of those bytes tell it.
; setup_upgrade_test.py checks this against the released files.
!define UPGRADE95_SIZE_15 482977
!define UPGRADE95_LEVEL1_15 36600
!define UPGRADE95_LEVEL2_15 360713
!define UPGRADE95_LEVEL3_15 360724
!define UPGRADE95_SIZE_16 487585
!define UPGRADE95_LEVEL1_16 37706
!define UPGRADE95_LEVEL2_16 364381
!define UPGRADE95_LEVEL3_16 364392
!define UPGRADE95_SIZE_17 509073
!define UPGRADE95_LEVEL1_17 40327
!define UPGRADE95_LEVEL2_17 382721
!define UPGRADE95_LEVEL3_17 382732
!define UPGRADE95_SIZE_18 528122
!define UPGRADE95_LEVEL1_18 43932
!define UPGRADE95_LEVEL2_18 394755
!define UPGRADE95_LEVEL3_18 394766
!define UPGRADE95_SIZE_19 533566
!define UPGRADE95_LEVEL1_19 44421
!define UPGRADE95_LEVEL2_19 398979
!define UPGRADE95_LEVEL3_19 398990
!define UPGRADE95_SIZE_110 535346
!define UPGRADE95_LEVEL1_110 44421
!define UPGRADE95_LEVEL2_110 399331
!define UPGRADE95_LEVEL3_110 399342

Var Upgrade95Active
Var Upgrade95Absent

; Preserve the registration's value for the durability read-back. A cut in
; Uninstall leaves the kit's record without the value: $Upgrade95Absent is 1
; and the registration is written again. A value that is there and cannot be
; read as text is not the kit's.
; Clobbers no registers.
Function CheckUpgrade95Registration
  StrCpy $Upgrade95Absent ""
  ClearErrors
  ReadRegStr $Upgrade95Active ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" "StaticVxD"
  ${If} ${Errors}
    StrCpy $Upgrade95Active ""
    Push $0
    Push $1
    StrCpy $0 0
    next_value:
    ClearErrors
    EnumRegValue $1 ${UPGRADE95_HROOT} "${UPGRADE95_KEY}" $0
    ${If} ${Errors}
    ${OrIf} $1 == ""
      StrCpy $Upgrade95Absent 1
    ${ElseIf} $1 != "StaticVxD"
      IntOp $0 $0 + 1
      Goto next_value
    ${EndIf}
    Pop $1
    Pop $0
    ClearErrors
    StrCmp $Upgrade95Absent 1 done collision
  ${EndIf}
  StrCmp $Upgrade95Active "${UPGRADE95_FOLDER}\WINWDM.386" done
  StrCmp $Upgrade95Active "${UPGRADE95_FOLDER}\WINWDMB.386" done
  collision:
    StrCpy $BaseOperation "verify the installed StaticVxD"
    Push "Setup: the Windows 95 driver registration belongs to another installation."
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

; $6 is the installed image and $0 its size: $5 names its level when it is
; an image of that release. Uses $1-$3.
!macro Upgrade95Level release b100 b105 b110 b120
  ${If} $0 == ${UPGRADE95_SIZE_${release}}
    FileSeek $6 ${UPGRADE95_LEVEL1_${release}} SET
    FileReadByte $6 $1
    FileSeek $6 ${UPGRADE95_LEVEL2_${release}} SET
    FileReadByte $6 $2
    FileSeek $6 ${UPGRADE95_LEVEL3_${release}} SET
    FileReadByte $6 $3
    ${If} "$1 $2 $3" == "${b100}"
      StrCpy $5 W100
    ${ElseIf} "$1 $2 $3" == "${b105}"
      StrCpy $5 W105
    ${ElseIf} "$1 $2 $3" == "${b110}"
      StrCpy $5 W110
    ${ElseIf} "$1 $2 $3" == "${b120}"
      StrCpy $5 W120
    ${EndIf}
  ${EndIf}
!macroend

; The registry names the boot image. Leave it whole while writing the other
; slot and keep it for the last known good registry after changing the value.
; Uses $0-$6 and $R8-$R9. Failure leaves the error flag set.
!macro Upgrade95Function w100 w105 w110 w120
Function Upgrade95Vxd
  Call CheckUpgrade95Registration
  IfErrors done
  StrCmp $Upgrade95Absent 1 0 +2
    StrCpy $Upgrade95Active "${UPGRADE95_FOLDER}\WINWDM.386"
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
  ; The level bytes of a released image.
  StrCpy $5 ""
  ClearErrors
  FileOpen $6 "$Upgrade95Active" r
  IfErrors recorded_level
  FileSeek $6 0 END $0
  !insertmacro Upgrade95Level 15 "104 104 0" "108 108 4" "112 112 8" "116 116 12"
  !insertmacro Upgrade95Level 16 "128 128 0" "132 132 4" "136 136 8" "140 140 12"
  !insertmacro Upgrade95Level 17 "32 32 0" "36 36 4" "40 40 8" "44 44 12"
  !insertmacro Upgrade95Level 18 "196 196 0" "200 200 4" "204 204 8" "208 208 12"
  !insertmacro Upgrade95Level 19 "204 204 0" "208 208 4" "212 212 8" "216 216 12"
  !insertmacro Upgrade95Level 110 "244 244 0" "248 248 4" "252 252 8" "0 0 12"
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
  StrCpy $UpgradeLive $Upgrade95Active
  StrCmp $Upgrade95Absent 1 named_other
  Push "Setup: kept $Upgrade95Active (bytes match)."
  Call AppendSetupLog
  Goto switched
  prepare_other:
  StrCpy $5 "${UPGRADE95_FOLDER}\WINWDM"
  StrCmp $Upgrade95Active "$5.386" 0 +2
    StrCpy $5 "${UPGRADE95_FOLDER}\WINWDMB"
  StrCpy $UpgradeLive "$5.386"
  ; The registry does not name this file, but a copy of it from an earlier
  ; start can: it is written, flushed and compared as .N16 and takes its name
  ; then, on the disk before the value below.
  StrCpy $UpgradeStage $UpgradeLive
  StrCpy $R8 $UpgradeLive
  StrCpy $R9 $UpgradeWitness
  Call SameFiles
  IfErrors 0 write_other
  StrCpy $UpgradeStage "$5.N16"
  Call UpgradeStageFile
  IfErrors failed
  !insertmacro UpgradePoint 10
  Push "$5"
  Push "386"
  Call PlaceVxd
  IfErrors in_use named_other
  write_other:
  Call UpgradeStageFile
  IfErrors failed
  named_other:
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
    Call RedistBusy
    Push "Restart Windows and run Setup again to finish replacing the Windows 95 driver."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Restart Windows and run Setup again to finish replacing the Windows 95 driver." /SD IDOK
  failed:
    StrCmp $Upgrade95Absent 1 0 +2
      StrCpy $Upgrade95Active ""
    SetErrors
  done:
FunctionEnd
!macroend
!endif
