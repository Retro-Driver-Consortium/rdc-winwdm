; The hosted audio settings (design record 0181, section 10): offered where
; this Setup's hosted front end is, on Windows 95 with the WinMM
; presentation and on Windows NT 4.0. HOSTCTL audio changes them later.
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!ifdef L95 | LNT4
Var AudioKey
Var AudioRead
Var AudioSaved
Var AudioVolume
Var AudioMixer
Var AudioQuality
Var AudioVolumeBefore
Var AudioMixerBefore
Var AudioQualityBefore
Var AudioVolumeBox
Var AudioMixerBox
Var AudioGood
Var AudioBetter
Var AudioBest

; The value in $0 as the drivers take it: it, or its default, $1, when it is
; absent, of another type or above $2.
Function AudioTaken
  StrCmp $0 "0" taken
  StrCmp $0 "1" taken
  StrCmp $0 $2 taken
  StrCpy $0 $1
  taken:
FunctionEnd

!ifdef L95
; $0 is 1 where this run leaves the Windows 95 presentation there or installs
; it (record 0049): it is installed already, or this run turns the sound
; driver on, which it does unless /SOUND95=off or the choice kept says
; otherwise. Uses $0-$5, and keeps $1-$5.
Function AudioPresented95
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Call Winmm95Switch
  StrCmp $4 2 no
  StrCmp $4 1 yes
  ; "Enabled" 0 is the user's choice of off, also where a removal that did
  ; not finish has left "Owned".
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 0 no
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 yes
  StrCmp $4 0 yes no
  no:
  StrCpy $0 0
  Goto done
  yes:
  StrCpy $0 1
  done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!endif

; $AudioKey, empty where there is no hosted audio, and the choices as found.
; Setup reads them once. Uses $0-$2.
Function AudioFind
  StrCmp $AudioRead 1 done
  StrCpy $AudioRead 1
  StrCmp $LevelSystem "WIN95" win95
  StrCmp $LevelSystem "WIN95R2" win95
  ${IfNot} ${IsWinNT4}
    Return
  ${EndIf}
  StrCpy $AudioKey "${HOSTKEY}"
  Goto read
  win95:
!ifdef L95
  Call AudioPresented95
  StrCmp $0 1 0 done
  StrCpy $AudioKey "${WINMM95}"
!else
  Goto done
!endif
  read:
  ReadRegDWORD $AudioVolumeBefore HKLM "$AudioKey" "VolumeControl"
  ReadRegDWORD $AudioMixerBefore HKLM "$AudioKey" "SoftwareMixer"
  ReadRegDWORD $AudioQualityBefore HKLM "$AudioKey" "RateConversionQuality"
  StrCpy $0 $AudioVolumeBefore
  StrCpy $1 1
  StrCpy $2 1
  Call AudioTaken
  StrCpy $AudioVolume $0
  StrCpy $0 $AudioMixerBefore
  StrCpy $2 2
  Call AudioTaken
  StrCpy $AudioMixer $0
  StrCpy $0 $AudioQualityBefore
  StrCpy $1 0
  Call AudioTaken
  StrCpy $AudioQuality $0
  done:
  ClearErrors
FunctionEnd

Function AudioPage
  Call AudioFind
  StrCmp $AudioKey "" 0 +2
    Abort
  !insertmacro MUI_HEADER_TEXT "WDM audio" "Choose how programs play sound through WDM audio drivers."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateCheckbox} 0 0 100% 12u "Let Windows' &Volume Control set the volume of WDM audio"
  Pop $AudioVolumeBox
  ${NSD_SetState} $AudioVolumeBox $AudioVolume
  ${NSD_CreateCheckbox} 0 16u 100% 12u "Software &mixer (several programs can play at once)"
  Pop $AudioMixerBox
  ${If} $AudioMixer != 0
    ${NSD_Check} $AudioMixerBox
  ${EndIf}
  ${NSD_CreateGroupBox} 0 36u 100% 76u "Sample rate conversion quality"
  Pop $0
  ${NSD_CreateLabel} 8u 46u 94% 18u "Used when a program plays at a different sample rate than the sound device."
  Pop $0
  ${NSD_CreateRadioButton} 8u 66u 94% 12u "&Good: lowest processor load"
  Pop $AudioGood
  ${NSD_AddStyle} $AudioGood ${WS_GROUP}
  ${NSD_CreateRadioButton} 8u 79u 94% 12u "B&etter: cleaner sound, more load"
  Pop $AudioBetter
  ${NSD_CreateRadioButton} 8u 92u 94% 12u "Be&st: cleanest sound, highest load (Pentium or later recommended)"
  Pop $AudioBest
  ${If} $AudioQuality == 2
    ${NSD_Check} $AudioBest
  ${ElseIf} $AudioQuality == 1
    ${NSD_Check} $AudioBetter
  ${Else}
    ${NSD_Check} $AudioGood
  ${EndIf}
  ${NSD_CreateLabel} 0 116u 100% 20u "The audio settings are used from the next start of Windows."
  Pop $0
  nsDialogs::Show
FunctionEnd

Function AudioLeave
  ${NSD_GetState} $AudioVolumeBox $0
  StrCpy $AudioVolume 0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $AudioVolume 1
  ${EndIf}
  ; A 2 set by hand stays while the box is ticked.
  ${NSD_GetState} $AudioMixerBox $0
  ${If} $0 != ${BST_CHECKED}
    StrCpy $AudioMixer 0
  ${ElseIf} $AudioMixerBefore == 2
    StrCpy $AudioMixer 2
  ${Else}
    StrCpy $AudioMixer 1
  ${EndIf}
  StrCpy $AudioQuality 0
  ${NSD_GetState} $AudioBetter $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $AudioQuality 1
  ${EndIf}
  ${NSD_GetState} $AudioBest $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $AudioQuality 2
  ${EndIf}
FunctionEnd

; Writes the three values, all or none. A driver that is there read the old
; ones, so a change of any asks for a restart; the service this run made has
; not started. The error flag tells a failure. Uses $0-$3.
Function AudioSave
  Call AudioFind
  StrCmp $AudioKey "" done
  StrCpy $BaseOperation "write the audio settings"
  StrCpy $AudioSaved 1
  ClearErrors
  WriteRegDWORD HKLM "$AudioKey" "VolumeControl" $AudioVolume
  IfErrors failed
  WriteRegDWORD HKLM "$AudioKey" "SoftwareMixer" $AudioMixer
  IfErrors failed
  WriteRegDWORD HKLM "$AudioKey" "RateConversionQuality" $AudioQuality
  IfErrors failed
  ${If} ${IsNT}
    !insertmacro FlushSetupKey "$AudioKey" failed
    Call SettleSystemHive
  ${EndIf}
  StrCmp $HostMade 1 done
  StrCpy $0 $AudioVolumeBefore
  StrCpy $1 1
  StrCpy $2 1
  Call AudioTaken
  StrCmp $0 $AudioVolume 0 changed
  StrCpy $0 $AudioMixerBefore
  StrCpy $2 2
  Call AudioTaken
  StrCmp $0 $AudioMixer 0 changed
  StrCpy $0 $AudioQualityBefore
  StrCpy $1 0
  Call AudioTaken
  StrCmp $0 $AudioQuality done
  changed:
  SetRebootFlag true
  done:
  ClearErrors
  Return
  failed:
  Call AudioRestore
  SetErrors
FunctionEnd

!macro AudioRestoreValue name before
  ${If} ${before} == ""
    DeleteRegValue HKLM "$AudioKey" "${name}"
  ${Else}
    ClearErrors
    WriteRegDWORD HKLM "$AudioKey" "${name}" ${before}
    ${If} ${Errors}
      Push "Setup: the audio setting ${name} could not be put back to ${before}."
      Call AppendSetupLog
    ${EndIf}
  ${EndIf}
!macroend

; Puts back what AudioFind read, if this run wrote. A value of another type
; read as absent and is left out: both mean the default.
Function AudioRestore
  StrCmp $AudioSaved 1 0 done
  StrCpy $AudioSaved ""
  !insertmacro AudioRestoreValue "VolumeControl" $AudioVolumeBefore
  !insertmacro AudioRestoreValue "SoftwareMixer" $AudioMixerBefore
  !insertmacro AudioRestoreValue "RateConversionQuality" $AudioQualityBefore
  Call SettleSystemHive
  done:
  ClearErrors
FunctionEnd
!endif

!ifdef LNT4
; An upgrade or repair connects the sound drivers that HOSTCTL install has
; marked, or does nothing. Entries of others that leave no room fail no Setup.
; Uses $0.
Function AudioConnectSound
  ClearErrors
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" winmm auto' $0
  IfErrors not_run
  StrCmp $0 0 done
  Push "Setup: HOSTCTL winmm auto ended with code $0. Run HOSTCTL wave install and HOSTCTL midi install."
  Call AppendSetupLog
  Goto done
  not_run:
  Push "Setup: HOSTCTL winmm auto could not be started. Run HOSTCTL wave install and HOSTCTL midi install."
  Call AppendSetupLog
  done:
  Call SettleSystemHive
  ClearErrors
FunctionEnd

; An upgrade gives the system this kit's WDMWAVE.DLL and adds the mixer
; entry, where the wave driver is registered. Uses $0-$1.
Function AudioRefreshWave
  !insertmacro UpgradePayload "${WDMWAVE_PAYLOAD}" "$INSTDIR\HOST" WDMWAVE DLL failed
  StrCpy $1 0
  next:
  StrCpy $0 "wave$1"
  StrCmp $1 0 0 +2
    StrCpy $0 "wave"
  ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion\Drivers32" $0
  StrCmp $0 "wdmwave.dll" registered
  IntOp $1 $1 + 1
  StrCmp $1 10 0 next
  ClearErrors
  Return
  registered:
  StrCpy $BaseOperation "start HOSTCTL wave install"
  ClearErrors
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wave install /setup' $0
  IfErrors failed
  StrCpy $BaseOperation "HOSTCTL wave install (exit $0)"
  StrCmp $0 0 0 failed
  Return
  failed:
  SetErrors
FunctionEnd
!endif
