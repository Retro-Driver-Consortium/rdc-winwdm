; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; The Kernel-Mode Driver Framework add-on of DESKTOP Setup (design record
; 0100). Included from desktop.nsi after the other components' sections.
;
; Setup carries Microsoft's KMDF 1.9 coinstaller (WdfCoInstaller01009.dll)
; unmodified, shows Microsoft's licence terms and goes on only when they are
; accepted (the page, or /ACCEPTMSLICENSE for a silent Setup). The two
; framework files are taken out of it at install time by WKWDFX, never
; shipped extracted. KMDF 1.11 is not carried: /KMDF=1.11 /KMDFDIR=folder
; installs the finished pair the user supplies.
;   /KMDF=none|own|1.9|1.11   /KMDFDIR=folder   /ACCEPTMSLICENSE   /REMOVE-KMDF
; Setup and the uninstaller each carry WKWDFX and run only that copy, from a
; private folder in the Windows folder (KmdfStage); the files Setup publishes are claimed by SHA-256
; and file identity in a journal only administrators may change, and removed
; only while they are still those files.
; KMDF_OWN_PAIR adds the x86 own package to Setup. The component is unticked
; on a new installation; ticking it, or /KMDF=own, takes that pair. On Windows
; 2000 through Vista WKWDFX also installs the owner and boot publisher (record
; 0101, question 788 and its amendment "Unticked on a new installation").
; /KMDF=1.9 and /KMDF=1.11 select Microsoft's framework on NT 4.0.
; On Windows 95 (record 0123, section 5) Setup lays the own pair itself
; (setup_kmdf98.nsh) and lays no Microsoft file; there, as on 98 FE, SE and Me,
; the own route is the only one, and a stored Route = microsoft moves to it
; or goes (record 0180; record 0123, section 9.3).

!insertmacro GetFileVersion

; The paths KMDF_COINSTALLER, KMDF_LICENSE, KMDF_HELPER and KMDF_NOTICE are
; defined in desktop.nsi: only the main script has its quoted ../ paths
; converted for a Windows makensis, an include file does not.
; Declared here so that this file owns its variables: 1 when a /KMDF or
; /KMDFDIR switch chose the route, 0 when the default or the page does.
Var KmdfExplicit
Var KmdfRouteOwn
Var KmdfRouteMs
Var KmdfSourceKind
Var KmdfOwnArch
Var KmdfOwnHosted
Var KmdfOwnOperation
Var KmdfOwnManifest
Var KmdfMsAvail
Var KmdfOwnRecord
; The 98-family record Kmdf98Setup, the reason a 98 precondition failed, and
; the ownership bits (setup_kmdf98.nsh, record 0146).
Var Kmdf98Record
Var Kmdf98Error
Var Kmdf98Made
Var Kmdf98Why
; VersionNumber as KmdfAvailable reads it on Windows 98 FE, SE and Me in a
; kit with their own route; "" everywhere else. Every Setup asks for it.
Var Kmdf98Version
!ifdef KMDF_OWN_98 | KMDF_OWN_95
; 1 when the preflight refused a build whose images wait for the deletion
; Windows carries out at its next start (setup_kmdf98.nsh).
Var Kmdf98Pending
!endif
; 1 when Microsoft's pair from an earlier kit was in use on Windows 95, 98 FE,
; SE or Me and no own route replaced it, and Kmdf98PriorRoute as last read:
; "", microsoft, none or unreadable (record 0180; setup_kmdf_legacy.nsh).
Var KmdfLegacyActive
Var KmdfLegacyPrior
; 1 when a legacy pair is present: a record, Route = microsoft, or a
; migration whose retirement has not run (Kmdf98PriorRoute).
Var KmdfLegacyFound
; 1 when KmdfLegacyDone is 2 and the own route's record is still there: a
; removal that did not finish.
Var KmdfLegacyUnwanted
; The private folder of the staged helper, "" when there is none, and the
; handles that hold the Windows folder, the private folder and the helper
; while it is there.
Var KmdfStage
Var KmdfStageRoot
; The Windows folder's full path: the current folder of every helper run.
Var KmdfStageRootPath
Var KmdfStageParents
Var KmdfStageDir
Var KmdfStageExe
; What the helper printed for the last publication, shown when it fails.
Var KmdfPlaceOutput
; The name of the helper's next report file in the private folder (a new
; one for every run) and its number.
Var KmdfReport
Var KmdfReportSeq
; The Windows error codes of the last deletion and look-up in the private
; folder (0 for none), for the log of a file left there.
Var KmdfDeleteError
Var KmdfLookError
; The folder the private folder is made in: the Windows folder. The host
; test defines another, being run by a user who is not an administrator.
!ifndef KMDF_STAGE_ROOT
  !define KMDF_STAGE_ROOT "$WINDIR"
!endif
; 1 while a refused install removes only Setup's own files.
Var KmdfRemoveForeign
Var KmdfMsRollback
!define KMDF_OWNER "WdmKit"
; The helper's exit codes: WKWDFX_OWNERSHIP, WKWDFX_LOCKED,
; WKWDFX_TRUST_NOACL, WKWDFX_TRUST_OPEN and WKWDFX_TRUST_UNCHECKED.
!define KMDF_OWNERSHIP_REFUSED 5
!define KMDF_LOCKED_CODE 6
!define KMDF_RESTART "Restart Windows and retry KMDF removal."
!define KMDF_MAINTAIN_RESTART "Restart Windows and run Setup again. The framework was detached, so the component change is not complete until then."
!define KMDF_UNINSTALL_RESTART "Setup detached the KMDF framework. Restart Windows and run Uninstall again. The kit will be kept until then."
!define KMDF_RUNNING_BOOT "The running boot still references "
!define KMDF_RESTART_PENDING "Restart Windows to finish "
!define KMDF_LEGACY_UNMARKED "Setup could not record that KMDF is not wanted."
!define KMDF_RECOVER_CODE 11
; WKWDFX_GUARD (record 0101, amendment for NT 3.1 to 3.51, "Publication
; guard"): on NT 3.1 to 4.0 WDMHOST runs without a complete KMDF snapshot;
; the helper changed nothing, so Setup keeps every record as it was.
!define KMDF_GUARD_CODE 23
!define KMDF_GUARD "WDMHOST is running without a KMDF snapshot. Restart Windows, then retry."
; WKWDFX_DEFERRED: maintain selected the new build and kept the earlier one
; until a restart, which Setup reports as its maintenance restart.
!define KMDF_DEFERRED_CODE 24
; WKWDFX_STATUS_ABSENT: status found no own installation.
!define KMDF_ABSENT_CODE 16
; WKWDFX_REPORT: the helper could not make its report file new; it did nothing.
!define KMDF_REPORT_CODE 12
; WKWDFX_REPAIR: the NT service has no protected ownership record.
!define KMDF_REPAIR_CODE 13
; The most of a report Setup reads (the setup log takes it line by line).
!define KMDF_REPORT_LIMIT 16384
!define KMDF_RECOVER "A KMDF file that Setup placed was found under another file identity, as a publication interrupted on a FAT drive leaves it, so it was kept with its record. Check the file named below and delete it by hand, then run Setup /REMOVE-KMDF or Uninstall again."
!define KMDF_TRUST_NOACL 7
!define KMDF_TRUST_OPEN 8
; trust could not read the volume, an owner, an identity or the rights.
!define KMDF_TRUST_UNCHECKED 19
!define KMDF_LOCKED "A KMDF file that Setup placed is in use or could not be deleted, so it was kept with its record. Close the program that uses it, then run Setup /REMOVE-KMDF or Uninstall again. Nothing is left to a restart."

Section "KMDF framework (optional)" SecKmdf
  Call KmdfInstall
  Call SettleSystemHive
  StrCmp $KmdfResult "" kmdf_done
    Push "KMDF section failed (Setup exit 2): $KmdfResult"
    Call AppendSetupLog
    DetailPrint "$KmdfResult"
    ${If} $Kmdf98Why == ""
      MessageBox MB_OK|MB_ICONEXCLAMATION "KMDF was not installed. $KmdfResult WDM and the other chosen components were kept." /SD IDOK
    ${Else}
      MessageBox MB_OK|MB_ICONEXCLAMATION "KMDF was not installed. $KmdfResult" /SD IDOK
    ${EndIf}
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
  kmdf_done:
SectionEnd

; Every run on Windows 95, 98 FE, SE and Me: what an earlier uninstall kept for
; this folder when KMDF is left out, and an earlier kit's Microsoft pair, retired
; once the run's own route stands or the run goes on without one (record 0180).
Section "-KMDF left out"
  Call KmdfLeftOut
!ifdef KMDF_OWN_9X
  Call Kmdf98Is9x
  StrCmp $0 1 0 legacy_done
  Call KmdfLegacyEnd
  ${If} $KmdfResult != ""
  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
    ; (The KMDF section has reported its own.)
    Push "KMDF: Setup exit 2: $KmdfResult"
    Call AppendSetupLog
    DetailPrint "$KmdfResult"
    MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
  ${EndIf}
  legacy_done:
!endif
SectionEnd

; Record 0123, sections 9.2 and 9.3. A maintenance run has taken a removal's
; record further already (RemoveDeselectedComponents); a first installation
; does it here. A leftover that cannot be finished is logged and kept for the
; next run.
; On NT 4.0 the receipt is on the disk before the helper runs, and after. A
; flush that fails fails nothing.
!macro KmdfRecordFlush
!ifdef LNT4
  !define RecordLabel kmdf_record_flushed_${__COUNTER__}
  Push $2
  Push $3
  !insertmacro FlushSetupKey "${ARP}" ${RecordLabel}
  ${RecordLabel}:
  Pop $3
  Pop $2
  !undef RecordLabel
!endif
!macroend

Function KmdfLeftOut
  ${If} ${SectionIsSelected} ${SecKmdf}
    Return
  ${EndIf}
  ; A 98 or Me build that is not offered KMDF finishes an earlier uninstall's
  ; record too ($Kmdf98Version, KmdfAvailable).
  ${If} $KmdfOwnArch != "x86-95"
  ${AndIf} $KmdfOwnArch != "x86-98"
  ${AndIf} $Kmdf98Version == ""
    Return
  ${EndIf}
  ${If} $Maintenance != 1
    Call Kmdf98Adopt
    ${If} $KmdfResult == ""
      ReadRegStr $0 HKLM "${ARP}" "Kmdf98Setup"
      ${If} $0 == "retired"
      ${OrIf} $0 == "removing"
        Call KmdfRemove
      ${EndIf}
    ${EndIf}
    ${If} $KmdfResult != ""
      Push "KMDF: $KmdfResult"
      Call AppendSetupLog
      StrCpy $KmdfResult ""
    ${EndIf}
  ${EndIf}
FunctionEnd

Function KmdfAvailable
  StrCpy $KmdfAvail 0
  StrCpy $KmdfMsAvail 0
  StrCpy $KmdfOwnArch ""
  StrCpy $KmdfOwnHosted 0
  ${If} $LevelSystem == "NT4"
  ${OrIf} $LevelSystem == "NT4SP3"
    StrCpy $KmdfMsAvail 1
    StrCpy $KmdfAvail 1
  ${EndIf}
!ifdef KMDF_OWN_PAIR
  ${If} $KmdfMsAvail == 1
    StrCpy $KmdfOwnArch "x86"
    StrCpy $KmdfOwnHosted 1
  ${ElseIf} $NativeWdm != ""
    ${If} ${IsWin2000}
    ${OrIf} $LevelSystem == "WINXP"
    ${OrIf} $LevelSystem == "WIN2003"
    ${OrIf} $LevelSystem == "WINVISTA"
      ${If} ${RunningX64}
!ifdef KMDF_OWN_AMD64
        ; The amd64 own owner serves NT 5.2. Vista uses its native framework.
        ${If} ${IsWinXP}
        ${OrIf} ${IsWin2003}
          StrCpy $KmdfOwnArch "amd64"
        ${EndIf}
!endif
      ${Else}
        StrCpy $KmdfOwnArch "x86"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $KmdfOwnArch != ""
    StrCpy $KmdfAvail 1
  ${EndIf}
!endif
!ifdef KMDF_OWN_98
  ; The own pair's cold payload on 98 FE, SE and Me (records 0146 and
  ; 0179); no Microsoft route there. Only the three builds WKW120's boot
  ; gate accepts (WkColdEdition): 4.10.1998, 4.10.2222 and 4.90.3000.
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ReadRegStr $Kmdf98Version HKLM "Software\Microsoft\Windows\CurrentVersion" "VersionNumber"
    ${If} $Kmdf98Version == ""
      StrCpy $Kmdf98Version "unknown"
    ${EndIf}
    ${If} $LevelSystem == "WIN98"
    ${AndIf} $Kmdf98Version == "4.10.1998"
      StrCpy $KmdfOwnArch "x86-98"
    ${ElseIf} $LevelSystem == "WIN98SE"
    ${AndIf} $Kmdf98Version == "4.10.2222"
      StrCpy $KmdfOwnArch "x86-98"
    ${ElseIf} $LevelSystem == "WINME"
    ${AndIf} $Kmdf98Version == "4.90.3000"
      StrCpy $KmdfOwnArch "x86-98"
    ${EndIf}
    ${If} $KmdfOwnArch == "x86-98"
      StrCpy $KmdfAvail 1
    ${EndIf}
  ${EndIf}
!endif
!ifdef KMDF_OWN_95
  ; Windows 95 retail and OSR2 (record 0123, section 5): the own pair, laid
  ; by Setup; there is no Microsoft route there (record 0180).
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    StrCpy $KmdfOwnArch "x86-95"
    StrCpy $KmdfAvail 1
  ${EndIf}
!endif
FunctionEnd

Function InvalidKmdf
  Push "KMDF: invalid or unavailable KMDF switch (Setup exit 2, system=$LevelSystem, machine=$Wdm600Machine)."
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable KMDF switch. On Windows NT 4.0, use /KMDF=none to skip KMDF, /KMDF=1.9 for Microsoft's coinstaller, or /KMDF=1.11 /KMDFDIR=folder for a finished pair. Use /ACCEPTMSLICENSE to accept the KMDF 1.9 licence terms in silent Setup. Use /REMOVE-KMDF during maintenance to remove the framework. /KMDF=own requires a kit that includes its own framework. Setup stopped before making changes." /SD IDOK
  SetErrorLevel 2
  Abort
FunctionEnd

; Whole switches only, like the level switches: /KMDFDIR= alone never means
; /KMDF=, and a repeated switch is refused.
Function ReadKmdfSwitches
  ; A full command-line buffer may end in the middle of a switch.
  StrLen $0 $CMDLINE
  IntOp $1 ${NSIS_MAX_STRLEN} - 1
  IntCmp $0 $1 too_long 0 too_long
  ${GetParameters} $0
  StrCpy $KmdfRequested ""
  StrCpy $KmdfDir ""
  StrCpy $KmdfAccepted 0
  StrCpy $KmdfRemoveRequested 0
  StrCpy $KmdfExplicit 0
  StrCpy $1 ""
  StrCpy $3 0
  scan:
    StrCpy $2 $0 1
    StrCpy $0 $0 "" 1
    StrCmp $2 "" token
    StrCmp $2 '"' quote
    StrCmp $3 1 append
    StrCmp $2 " " token
    StrCmp $2 "$\t" token
  append:
    StrCpy $1 "$1$2"
    Goto scan
  quote:
    IntOp $3 $3 ^ 1
    Goto scan
  token:
    ${If} $3 != 0
      StrCmp $KmdfAvail 1 0 parse_skip
      Call InvalidKmdf
    ${EndIf}
    StrCpy $4 $1 6
    StrCpy $5 $1 9
    ${If} $4 == "/KMDF="
      StrCpy $4 $1 "" 6
      ${If} $KmdfRequested != ""
      ${OrIf} $4 == ""
        Call InvalidKmdf
      ${EndIf}
      StrCpy $KmdfRequested $4
      StrCpy $KmdfExplicit 1
    ${ElseIf} $5 == "/KMDFDIR="
      StrCpy $4 $1 "" 9
      StrCpy $5 $4 1 -1
      StrLen $6 $4
      ${If} $5 == "\"
      ${AndIf} $6 > 3
        StrCpy $4 $4 -1
      ${EndIf}
      ${If} $KmdfDir != ""
      ${OrIf} $4 == ""
        Call InvalidKmdf
      ${EndIf}
      ; Setup and WKWDFX run in different current folders, so the folder must be absolute (a drive letter and a backslash, or a network path).
      StrCpy $5 $4 2 1
      StrCpy $6 $4 2
      ${If} $5 != ":\"
      ${AndIf} $6 != "\\"
        Call InvalidKmdf
      ${EndIf}
      StrCpy $KmdfDir $4
      StrCpy $KmdfExplicit 1
    ${ElseIf} $1 == "/ACCEPTMSLICENSE"
      StrCpy $KmdfAccepted 1
    ${ElseIf} $1 == "/REMOVE-KMDF"
      StrCpy $KmdfRemoveRequested 1
    ${Else}
      StrCpy $4 $1 5
      StrCpy $5 $1 16
      StrCpy $6 $1 12
      ${If} $4 == "/KMDF"
      ${OrIf} $5 == "/ACCEPTMSLICENSE"
      ${OrIf} $6 == "/REMOVE-KMDF"
        Call InvalidKmdf
      ${EndIf}
    ${EndIf}
    StrCpy $1 ""
    StrCmp $2 "" 0 scan
  ${If} $KmdfRequested != ""
  ${AndIf} $KmdfRequested != "none"
  ${AndIf} $KmdfRequested != "1.9"
  ${AndIf} $KmdfRequested != "1.11"
  ${AndIf} $KmdfRequested != "own"
    Call InvalidKmdf
  ${EndIf}
  Return
  too_long:
  parse_skip:
    ; A command line this Setup cannot read matters only where the add-on is.
    StrCmp $KmdfAvail 1 0 +2
      Call InvalidKmdf
    StrCpy $KmdfRequested ""
    StrCpy $KmdfDir ""
    StrCpy $KmdfAccepted 0
    StrCpy $KmdfRemoveRequested 0
    StrCpy $KmdfExplicit 0
FunctionEnd

; Adopted clients of the own framework use WKS600 on XP through Vista
; (record 0101, section 9). Recheck after the wizard changes the selection.
Function KmdfUpdateLevel600
  ; Microsoft's framework on NT 4.0 needs the host's WDM 6.00 (record 0086,
  ; section 5). The level and opt-in it replaced come back if the route goes.
  ; An installed Microsoft framework keeps the 6.00 requirement even
  ; when its component is deselected for removal.
  StrCmp $KmdfNeedsLevel600 3 0 +2
    Return
  ${If} ${SectionIsSelected} ${SecKmdf}
  ${AndIf} $KmdfMsAvail == 1
  ${AndIf} $NativeWdm == ""
  ${AndIf} $Wdm9x != 1
  ${AndIf} $WdmNtAddon != 1
    ${If} $KmdfRequested == "1.9"
    ${OrIf} $KmdfRequested == "1.11"
      ${If} $KmdfNeedsLevel600 != 2
        StrCpy $KmdfPreviousWdmTarget $Target
        StrCpy $KmdfPreviousApproximate $Approximate
        StrCpy $KmdfNeedsLevel600 2
      ${EndIf}
      Return
    ${EndIf}
  ${EndIf}
  ; The route is gone: an explicit /WDM level stands, else the earlier one.
  ${If} $KmdfNeedsLevel600 == 2
    StrCpy $KmdfNeedsLevel600 0
    ${If} $WdmRequested == ""
      StrCpy $Target $KmdfPreviousWdmTarget
      StrCpy $Approximate $KmdfPreviousApproximate
    ${EndIf}
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecKmdf}
  ${AndIf} $KmdfRequested == "own"
  ${AndIf} $KmdfOwnArch != ""
    ${If} $LevelSystem == "WINXP"
    ${OrIf} $LevelSystem == "WIN2003"
    ${OrIf} $LevelSystem == "WINVISTA"
    ${OrIf} $KmdfOwnArch == "x86-98"
      ${If} $KmdfNeedsLevel600 != 1
        StrCpy $KmdfPreviousWdmTarget $Target
        StrCpy $KmdfNeedsLevel600 1
      ${EndIf}
      Return
    ${EndIf}
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
    StrCpy $Target $KmdfPreviousWdmTarget
  ${EndIf}
  StrCpy $KmdfNeedsLevel600 0
FunctionEnd

!macro KmdfReadMicrosoftRoute route
  ReadRegStr ${route} HKLM "${ARP}" "KmdfVersion"
  ${If} ${route} == ""
    ReadRegStr $0 HKLM "${ARP}" "KmdfSetupPending"
    ReadRegStr $1 HKLM "${ARP}" "KmdfHelperWritten"
    StrCmp "$0$1" "" +2
      StrCpy ${route} "pending"
  ${EndIf}
!macroend

Function KmdfReadInstalled
  StrCpy $KmdfInstalled ""
  StrCpy $KmdfOwnRecord ""
  StrCpy $Kmdf98Record ""
  ${If} $Maintenance == 1
    ReadRegStr $KmdfInstalled HKLM "${ARP}" "KmdfVersion"
    ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
    ${If} $KmdfInstalled == ""
      ReadRegStr $0 HKLM "${ARP}" "KmdfSetupPending"
      ReadRegStr $1 HKLM "${ARP}" "KmdfHelperWritten"
      StrCmp "$0$1" "" +2
        StrCpy $KmdfInstalled "pending"
    ${EndIf}
    ${If} $KmdfInstalled == ""
    ${AndIf} $KmdfOwnRecord != ""
      StrCpy $KmdfInstalled "own"
    ${EndIf}
    ; The 98-family record (record 0146) is an installed own route too.
    Call Kmdf98ReadRecord
    ${If} $KmdfResult != ""
      Push "KMDF: $KmdfResult (Setup exit 2)"
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "$KmdfResult" /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
    ; A removal's record of builds whose files wait for the next start: not installed.
    ; Nor is one whose removal was cut part way.
    ${If} $Kmdf98Record == "retired"
    ${OrIf} $Kmdf98Record == "removing"
      StrCpy $Kmdf98Record ""
    ${EndIf}
    ${If} $KmdfInstalled == ""
    ${AndIf} $Kmdf98Record != ""
      StrCpy $KmdfInstalled "own"
      StrCpy $KmdfAvail 1
    ${EndIf}
  ${ElseIf} $RepairInstall != ""
    ; A kit that a cut run left keeps the framework it recorded.
    ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
    ${If} $KmdfOwnRecord != ""
      StrCpy $KmdfInstalled "own"
    ${EndIf}
  ${EndIf}
  ${If} $LevelSystem == "NT3"
  ${OrIf} $LevelSystem == "NT4"
  ${OrIf} $LevelSystem == "NT4SP3"
    StrCpy $KmdfLevelVersion $KmdfInstalled
    ${If} $Maintenance != 1
    ${AndIf} $RepairInstall != ""
      ; Repair uses the recorded version only to enforce the WDM floor.
      ReadRegStr $KmdfLevelVersion HKLM "${ARP}" "KmdfVersion"
    ${EndIf}
    ${If} $KmdfLevelVersion == "1.9"
    ${OrIf} $KmdfLevelVersion == "1.11"
      StrCpy $KmdfNeedsLevel600 3
    ${EndIf}
  ${EndIf}
FunctionEnd

; .onInit reads the installed route before resolving the initial WDM level.
Function KmdfConfigure
  Call KmdfAvailable
  Call ReadKmdfSwitches
  ; The repair of a cut run removes no framework: refused before any change.
  ${If} $KmdfRemoveRequested == 1
  ${AndIf} $RepairInstall != ""
  ${AndIf} $KmdfOwnRecord != ""
    Call InvalidKmdf
  ${EndIf}
!ifdef KMDF_OWN_9X
  ; Over an earlier kit's Microsoft pair that was in use, a run that names no
  ; route selects the own one, also in a silent and in a maintenance run
  ; (record 0180, section 3.3), before the levels are worked out.
  Call Kmdf98Is9x
  ${If} $0 == 1
    Call KmdfLegacyConfigure
    ; /REMOVE-KMDF beside such a pair is the choice to go without KMDF, also
    ; on a 98 or Me build that is not offered the own route.
    ${If} $KmdfRemoveRequested == 1
      ${If} $KmdfLegacyFound == 1
      ${OrIf} $KmdfLegacyActive == 1
        StrCpy $KmdfAvail 1
      ${EndIf}
    ${EndIf}
  ${EndIf}
!endif
!ifdef KMDF_OWN_98
  ; An own route an earlier kit recorded on a 98-family build that is not
  ; offered it now (record 0179, section 3.2): maintenance leaves its files
  ; as they are, and unticking it or /REMOVE-KMDF takes it back under its
  ; record. /REMOVE-KMDF also finishes a removal's record (retired, or
  ; removing when it was cut off).
  ReadRegStr $0 HKLM "${ARP}" "Kmdf98Setup"
  ${If} $Kmdf98Record != ""
    StrCpy $KmdfAvail 1
  ${ElseIf} $KmdfRemoveRequested == 1
    ${If} $0 == "retired"
    ${OrIf} $0 == "removing"
      StrCpy $KmdfAvail 1
    ${EndIf}
  ${EndIf}
!endif
  ${If} $KmdfOwnRecord != ""
    StrCpy $KmdfAvail 1
    ; The helper validates and resumes this journal under the writer mutex.
    ${If} $KmdfRequested == ""
    ${OrIf} $KmdfRequested == "none"
      ${If} $KmdfDir == ""
      ${AndIf} $KmdfAccepted == 0
        ${If} ${RunningX64}
          ; WKWDFX is a 32-bit helper and opens this journal in the
          ; same registry view that DESKTOP uses.
          ReadRegDWORD $0 HKLM "Software\WINWDM\KmdfOwnSetup64" "BootRemoval"
        ${Else}
          ReadRegDWORD $0 HKLM "Software\WINWDM\KmdfOwnSetup" "BootRemoval"
        ${EndIf}
        ${If} $0 != ""
        ${AndIf} $0 != 0
          StrCpy $KmdfRequested ""
          StrCpy $KmdfRemoveRequested 1
        ${EndIf}
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $KmdfRequested == "none"
  ${AndIf} $KmdfRemoveRequested == 0
  ${AndIf} $KmdfDir == ""
  ${AndIf} $KmdfAccepted == 0
    !insertmacro UnselectSection ${SecKmdf}
    !insertmacro SetSectionFlag ${SecKmdf} ${SF_RO}
    ${If} $KmdfAvail != 1
      SectionSetText ${SecKmdf} ""
    ${EndIf}
    Return
  ${EndIf}
!ifdef KMDF_OWN_98
  ${If} $Kmdf98Version != ""
  ${AndIf} $KmdfOwnArch == ""
  ${AndIf} $KmdfRequested == "own"
!ifdef KMDF_OWN_9X
    ${If} $KmdfLegacyActive == 1
      StrCpy $Kmdf98Error "it is offered on Windows 98 version 4.10.1998, Windows 98 Second Edition version 4.10.2222 and Windows Me version 4.90.3000, and this system is version $Kmdf98Version."
      Call KmdfLegacyRefuse
    ${EndIf}
!endif
    Push "KMDF: the own KMDF route is not offered on this Windows 98 or Me build, version $Kmdf98Version (Setup exit 2)."
    Call AppendSetupLog
    ; Record 0179, section 3.2: a build other than 4.10.1998, 4.10.2222 or 4.90.3000.
    MessageBox MB_OK|MB_ICONSTOP "The own KMDF is offered on Windows 98 version 4.10.1998, Windows 98 Second Edition version 4.10.2222 and Windows Me version 4.90.3000. This system is version $Kmdf98Version. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
!endif
  ${If} $KmdfAvail != 1
    ${If} $KmdfRequested != ""
    ${OrIf} $KmdfDir != ""
    ${OrIf} $KmdfRemoveRequested == 1
      Call InvalidKmdf
    ${EndIf}
    !insertmacro UnselectSection ${SecKmdf}
    SectionSetText ${SecKmdf} ""
    Return
  ${EndIf}
  ; The folder names the finished 1.11 pair and goes with that choice alone.
  ${If} $KmdfDir != ""
  ${AndIf} $KmdfRequested != "1.11"
    Call InvalidKmdf
  ${EndIf}
  ${If} $KmdfRequested == "1.11"
  ${AndIf} $KmdfDir == ""
    Call InvalidKmdf
  ${EndIf}
  ; Without the own pair in the kit the own route cannot be chosen.
  ${If} $KmdfRequested == "own"
  ${AndIf} $KmdfOwnArch == ""
    Push "KMDF: the own KMDF route is unavailable (Setup exit 2, system=$LevelSystem, machine=$Wdm600Machine)."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "The kit's own KMDF is not in this Setup yet. Use /KMDF=1.9 /ACCEPTMSLICENSE (Microsoft's coinstaller) or /KMDF=1.11 /KMDFDIR=folder. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  ${If} $KmdfRequested == "1.9"
  ${OrIf} $KmdfRequested == "1.11"
    ${If} $KmdfMsAvail != 1
      Call InvalidKmdf
    ${EndIf}
  ${EndIf}
  ; A folder or the licence acceptance belong to the bundled Microsoft route only.
  ${If} $KmdfRequested == "own"
  ${OrIf} $KmdfRequested == "none"
    ${If} $KmdfDir != ""
    ${OrIf} $KmdfAccepted == 1
      Call InvalidKmdf
    ${EndIf}
  ${EndIf}
  ${If} $KmdfRemoveRequested == 1
    ; A removal's record (Kmdf98Setup = retired) is not an installed
    ; framework, but /REMOVE-KMDF is accepted beside it: the run finishes it
    ; (RemoveDeselectedComponents). Beside an earlier kit's Microsoft pair
    ; it is the choice to go without KMDF (KmdfLegacyEnd).
    StrCpy $0 ""
    ; $Kmdf98Version is set on 98 and Me alone: a build there that is no
    ; longer offered the route finishes its record as well.
    ${If} $KmdfOwnArch == "x86-95"
    ${OrIf} $KmdfOwnArch == "x86-98"
    ${OrIf} $Kmdf98Version != ""
      ReadRegStr $0 HKLM "${ARP}" "Kmdf98Setup"
    ${EndIf}
    ${If} $KmdfRequested != ""
      Call InvalidKmdf
    ${ElseIf} $KmdfInstalled == ""
    ${AndIf} $0 != "retired"
    ${AndIf} $0 != "removing"
!ifdef KMDF_OWN_9X
    ${AndIf} $KmdfLegacyFound != 1
    ${AndIf} $KmdfLegacyActive != 1
!endif
      Call InvalidKmdf
    ${EndIf}
    !insertmacro UnselectSection ${SecKmdf}
    !insertmacro SetSectionFlag ${SecKmdf} ${SF_RO}
    Return
  ${EndIf}
  ${If} $KmdfRequested == "1.9"
  ${AndIf} $KmdfInstalled != "1.9"
  ${AndIf} $KmdfAccepted != 1
  ${AndIf} ${Silent}
    Push "KMDF: silent KMDF 1.9 requires /ACCEPTMSLICENSE (Setup exit 2, system=$LevelSystem, machine=$Wdm600Machine)."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "KMDF 1.9 is Microsoft's software. A silent Setup installs it only with /ACCEPTMSLICENSE, which accepts the terms of Microsoft's licence shown by an ordinary Setup. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  ${If} $KmdfInstalled != ""
    ; Removal and installation are separate maintenance runs.
    ${If} $KmdfRequested != ""
    ${AndIf} $KmdfRequested != $KmdfInstalled
      Call InvalidKmdf
    ${EndIf}
!ifdef KMDF_OWN_9X
    ${If} $KmdfLegacyUnwanted == 1
    ${AndIf} $KmdfRequested == ""
      ; A removal that did not finish: this run finishes it unless KMDF is
      ; ticked again.
      !insertmacro UnselectSection ${SecKmdf}
      Goto configured
    ${EndIf}
!endif
    ${If} $KmdfRequested == ""
    ${AndIf} $KmdfOwnRecord != ""
    ${AndIf} $KmdfOwnArch != ""
      StrCpy $KmdfRequested "own"
    ${EndIf}
    ${If} $KmdfRequested == ""
    ${AndIf} $Kmdf98Record != ""
      ${If} $KmdfOwnArch == "x86-98"
      ${OrIf} $KmdfOwnArch == "x86-95"
        StrCpy $KmdfRequested "own"
      ${EndIf}
    ${EndIf}
    ; Selected, so that unticking it on the levels page removes it, except
    ; while a repair, which removes nothing, shows it as it is.
    !insertmacro SelectSection ${SecKmdf}
    ${If} $Maintenance != 1
      !insertmacro SetSectionFlag ${SecKmdf} ${SF_RO}
    ${EndIf}
    Goto configured
  ${EndIf}
  ; No route given and no framework installed: the component is offered
  ; unticked on every system, a first installation as a maintenance run, and
  ; a silent Setup adds none (maintainers; record 0101, amendment "Unticked
  ; on a new installation"). /KMDF=own selects the own route, and so does
  ; ticking the box (TargetLeave, or the route page on NT 4.0).
  ${If} $KmdfRequested == ""
    !insertmacro UnselectSection ${SecKmdf}
    Return
  ${EndIf}
  ${If} $KmdfRequested == "own"
    !insertmacro SelectSection ${SecKmdf}
  ${ElseIf} $KmdfRequested == "1.9"
  ${OrIf} $KmdfRequested == "1.11"
    !insertmacro SelectSection ${SecKmdf}
  ${ElseIf} $KmdfRequested == "none"
    !insertmacro UnselectSection ${SecKmdf}
  ${EndIf}
  configured:
  Call KmdfUpdateLevel600
FunctionEnd

; The route page: the kit's own framework (the default) or Microsoft's
; bundled 1.9. Not for a switch that chose, a silent Setup, a framework that
; is installed or a component that is not ticked.
; Before any write (record 0123, sections 9.2 and 9.3): the checks of the
; route Setup lays itself on Windows 95 and on 98 FE, SE and Me that read only
; what Setup's sections have not yet written (Kmdf95Preflight,
; Kmdf98Preflight). Called from .onInit for a silent Setup and from the
; route page, which every ordinary Setup passes before it installs. An
; explicit request or an installed record stops Setup with exit 2;
; otherwise the component is left out, as the section left it out before.
Function KmdfPreflight
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
    Return
  ${EndIf}
  StrCpy $Kmdf98Error ""
  StrCpy $0 0
!ifdef KMDF_OWN_98
  ${If} $KmdfOwnArch == "x86-98"
    Call Kmdf98Preflight
    StrCpy $0 1
  ${EndIf}
!endif
!ifdef KMDF_OWN_95
  ${If} $KmdfOwnArch == "x86-95"
    Call Kmdf95Preflight
    StrCpy $0 1
  ${EndIf}
!endif
  StrCmp $0 1 0 preflight_done
  StrCmp $Kmdf98Error "" preflight_done
  ; A record of retired builds only (a removal's) is not an installed one.
  ; Over an earlier kit's Microsoft pair that was in use Setup stops too: this
  ; kit would end the KMDF that computer has without its own taking over.
  ${If} $KmdfExplicit == 1
  ${OrIf} $Kmdf98Record == "installed"
  ${OrIf} $Kmdf98Record == "pending"
!ifdef KMDF_OWN_98 | KMDF_OWN_95
  ${OrIf} $Kmdf98Pending == 1
!endif
  ${OrIf} $KmdfLegacyActive == 1
!ifdef KMDF_OWN_9X
    StrCmp $KmdfLegacyActive 1 0 +2
      Call KmdfLegacyRefuse
!endif
    Push "KMDF: the own KMDF was not installed (Setup exit 2): $Kmdf98Error"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "The own KMDF was not installed: $Kmdf98Error Nothing was changed." /SD IDOK
    SetErrorLevel 2
    Quit
  ${EndIf}
  Push "KMDF: the own KMDF was left out: $Kmdf98Error"
  Call AppendSetupLog
  !insertmacro UnselectSection ${SecKmdf}
  ${IfNot} ${Silent}
    MessageBox MB_OK|MB_ICONINFORMATION "The own KMDF was left out: $Kmdf98Error Setup goes on with the other chosen components."
  ${EndIf}
  preflight_done:
FunctionEnd

Function KmdfRoutePage
  Call KmdfPreflight
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
  ${OrIf} $KmdfInstalled != ""
  ${OrIf} $KmdfExplicit == 1
  ${OrIf} ${Silent}
    Abort
  ${EndIf}
  ${If} $KmdfOwnArch == ""
    StrCpy $KmdfRequested "1.9"
    Call KmdfApplyRouteLevel
    Abort
  ${EndIf}
  ${If} $KmdfMsAvail != 1
    StrCpy $KmdfRequested "own"
    Call KmdfApplyRouteLevel
    Abort
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "KMDF framework" "Choose the framework that KMDF drivers run on."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateLabel} 0 0 100% 24u "Drivers built on the Kernel-Mode Driver Framework (KMDF) need a framework library."
  Pop $0
  ${NSD_CreateRadioButton} 6u 30u 94% 12u "RDC framework (KMDF 1.9 and 1.11), recommended"
  Pop $KmdfRouteOwn
  ${NSD_AddStyle} $KmdfRouteOwn ${WS_GROUP}
  ${NSD_CreateLabel} 16u 44u 90% 20u "The kit's own framework, built from Microsoft's open-source framework code."
  Pop $0
  ${NSD_CreateRadioButton} 6u 70u 94% 12u "Microsoft's framework files (KMDF 1.9)"
  Pop $KmdfRouteMs
  ${NSD_CreateLabel} 16u 84u 90% 20u "Microsoft's own KMDF 1.9 files, laid from the coinstaller Setup carries. Microsoft's licence terms follow."
  Pop $0
  ${If} $KmdfRequested == "1.9"
    ${NSD_Check} $KmdfRouteMs
  ${Else}
    ${NSD_Check} $KmdfRouteOwn
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function KmdfRouteLeave
  ${NSD_GetState} $KmdfRouteMs $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $KmdfRequested "1.9"
  ${Else}
    StrCpy $KmdfRequested "own"
  ${EndIf}
  Call KmdfApplyRouteLevel
FunctionEnd

Function KmdfApplyRouteLevel
  Call KmdfUpdateLevel600
  ; The Microsoft route makes WDM 6.00 the only UI choice on NT 4.0.
  ; A conflicting explicit WDM switch still goes through level validation.
  ${If} $KmdfNeedsLevel600 == 2
  ${AndIf} $WdmRequested == ""
    StrCpy $Target "6.00"
    StrCpy $Approximate 1
  ${ElseIf} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmPageChanged != 1
    ; Taking the default route still raises the default WDM level.
    StrCpy $Target "6.00"
    Call ResolveLevels
    Call ApplyLevelComponents
  ${EndIf}
FunctionEnd

; The licence page of the bundled 1.9 only: not for the own route, not for
; 1.11, whose pair is the user's own, not for a framework that is installed,
; not for a silent Setup.
Function KmdfLicensePre
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
  ${OrIf} $KmdfRequested != "1.9"
  ${OrIf} ${Silent}
    Abort
  ${EndIf}
  ${If} $KmdfInstalled != ""
  ${AndIf} $KmdfInstalled != "own"
    Abort
  ${EndIf}
  StrCpy $KmdfAccepted 0
FunctionEnd

Function KmdfLicenseLeave
  StrCpy $KmdfAccepted 1
FunctionEnd

; The helper this Setup or uninstaller carries runs only from a new folder
; that Setup makes in the Windows folder (design record 0100): never in the
; kit folder, which users who are not administrators may be able to change.
; Only SYSTEM and the Administrators group may change the new folder (on a
; drive that keeps access rights), and it is the helper's current folder.
; The Windows folder is held as itself (never through a reparse point on
; Windows 2000 and later) and checked to be a plain folder, without sharing
; its deletion, so that the path Setup launches stays the path it checked.
; $KmdfStage names the folder; $KmdfResult says why it could not be made.
; No helper is ever run from HOST or from the kit folder.
!macro KmdfStageFunction prefix
Function ${prefix}KmdfDropStageParents
  Push $0
  Push $1
  ${While} $KmdfStageParents != 0
    System::Call '*$KmdfStageParents(p .r0, p .r1)'
    System::Call 'kernel32::CloseHandle(p r0)'
    System::Free $KmdfStageParents
    StrCpy $KmdfStageParents $1
  ${EndWhile}
  Pop $1
  Pop $0
FunctionEnd

; On NT 5 and later, hold every parent of the Windows folder as itself.
; Holding the final folder alone would still let a parent be redirected.
Function ${prefix}KmdfPinStageParents
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $KmdfStageParents 0
  StrCpy $0 $KmdfStageRootPath 2 1
  StrCmp $0 ":\" 0 parents_failed
  StrCpy $0 3
  parents_next:
    StrCpy $1 $KmdfStageRootPath 1 $0
    StrCmp $1 "" parents_done
    StrCmp $1 "\" 0 parents_advance
    StrCpy $1 $KmdfStageRootPath $0
    System::Call 'kernel32::CreateFile(t r1, i 0x81, i 3, p 0, i 3, i 0x02200000, p 0) p .r2'
    StrCmp $2 -1 parents_failed
    System::Alloc 52
    Pop $3
    ${If} $3 == 0
      System::Call 'kernel32::CloseHandle(p r2)'
      Goto parents_failed
    ${EndIf}
    System::Call 'kernel32::GetFileInformationByHandle(p r2, p r3) i .r4'
    ${If} $4 != 0
      System::Call '*$3(i .r5)'
      IntOp $5 $5 & 0x410
    ${EndIf}
    System::Free $3
    ${If} $4 == 0
    ${OrIf} $5 <> 0x10
      System::Call 'kernel32::CloseHandle(p r2)'
      Goto parents_failed
    ${EndIf}
    System::Call '*(p r2, p $KmdfStageParents) p .r3'
    ${If} $3 == 0
      System::Call 'kernel32::CloseHandle(p r2)'
      Goto parents_failed
    ${EndIf}
    StrCpy $KmdfStageParents $3
  parents_advance:
    IntOp $0 $0 + 1
    Goto parents_next
  parents_failed:
    Call ${prefix}KmdfDropStageParents
    StrCpy $KmdfResult "Setup could not hold the folders above its KMDF helper."
  parents_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Function ${prefix}KmdfStage
!ifdef KMDF_HELPER
  ; The callers keep their $R registers (KmdfRemove holds its state there).
  Push $R1
  Push $R2
  Push $R3
  Push $R4
  Push $R5
  Push $R6
  Push $R7
  Push $R8
  StrCpy $KmdfResult ""
  StrCmp $KmdfStage "" 0 done
  ; The kit folder in its one full form, for every helper run.
  System::Call 'kernel32::GetFullPathName(t "$INSTDIR", i ${NSIS_MAX_STRLEN}, t .R1, p 0) i .R2'
  ${If} $R2 == 0
  ${OrIf} $R2 >= ${NSIS_MAX_STRLEN}
    StrCpy $KmdfResult "Setup could not read the full form of the kit folder."
    Goto done
  ${EndIf}
  StrCpy $R2 $R1 1 -1
  StrLen $R3 $R1
  ${If} $R2 == "\"
  ${AndIf} $R3 > 3
    StrCpy $R1 $R1 -1
  ${EndIf}
  StrCpy $INSTDIR $R1
  ; The folder the private folder is made in, in its full form, held.
  System::Call 'kernel32::GetFullPathName(t "${KMDF_STAGE_ROOT}", i ${NSIS_MAX_STRLEN}, t .R6, p 0) i .R2'
  ${If} $R2 == 0
  ${OrIf} $R2 >= ${NSIS_MAX_STRLEN}
    StrCpy $KmdfResult "Setup could not read the full form of the Windows folder."
    Goto done
  ${EndIf}
  StrCpy $R2 $R6 1 -1
  StrLen $R3 $R6
  ${If} $R2 == "\"
  ${AndIf} $R3 > 3
    StrCpy $R6 $R6 -1
  ${EndIf}
  ; Listing access, so that the hold counts in the sharing of deletion;
  ; FILE_FLAG_OPEN_REPARSE_POINT on Windows 2000 and later.
  System::Call 'kernel32::GetVersion() i .r9'
  IntOp $3 $9 & 0x80000000
  IntOp $9 $9 & 0xFF
  StrCpy $R3 0x02000000
  ${If} $3 == 0
  ${AndIf} $9 >= 5
    StrCpy $KmdfStageRootPath $R6
    Call ${prefix}KmdfPinStageParents
    StrCmp $KmdfResult "" 0 done
    StrCpy $R3 0x02200000
  ${EndIf}
  System::Call 'kernel32::CreateFile(t R6, i 0x81, i 3, p 0, i 3, i R3, p 0) p .R1'
  ${If} $R1 == -1
    StrCpy $KmdfResult "Setup could not hold the Windows folder for its KMDF helper."
    Goto done
  ${EndIf}
  StrCpy $KmdfStageRoot $R1
  StrCpy $KmdfStageRootPath $R6
  System::Alloc 52
  Pop $R2
  System::Call 'kernel32::GetFileInformationByHandle(p R1, p R2) i .R3'
  System::Call '*$R2(i .R4)'
  System::Free $R2
  IntOp $R4 $R4 & 0x410
  ${If} $R3 == 0
  ${OrIf} $R4 <> 0x10
    System::Call 'kernel32::CloseHandle(p $KmdfStageRoot)'
    StrCpy $KmdfStageRoot ""
    StrCpy $KmdfResult "The Windows folder is not a plain folder (a reparse point, for example); Setup did not run its KMDF helper there."
    Goto done
  ${EndIf}
  ; SYSTEM (S-1-5-18) and the Administrators group (S-1-5-32-544).
  System::Call '*(&i1 1, &i1 1, &i1 0, &i1 0, &i1 0, &i1 0, &i1 0, &i1 5, i 18) p .r1'
  System::Call '*(&i1 1, &i1 2, &i1 0, &i1 0, &i1 0, &i1 0, &i1 0, &i1 5, i 32, i 544) p .r2'
  ; The user running Setup.
  System::Alloc 256
  Pop $4
  StrCpy $5 0
  System::Call 'kernel32::GetCurrentProcess() p .r9'
  System::Call 'advapi32::OpenProcessToken(p r9, i 8, *p .r3) i .r0'
  ${If} $0 != 0
    System::Call 'advapi32::GetTokenInformation(p r3, i 1, p r4, i 256, *i .r6) i .r0'
    System::Call 'kernel32::CloseHandle(p r3)'
    ${If} $0 != 0
      System::Call '*$4(p .r5)'
    ${EndIf}
  ${EndIf}
  System::Alloc 256
  Pop $6
  System::Alloc 20
  Pop $7
  StrCpy $8 0
  StrCpy $0 0
  ${If} $5 != 0
    System::Call 'advapi32::InitializeAcl(p r6, i 256, i 2) i .r0'
  ${EndIf}
  ${If} $0 != 0
    System::Call 'advapi32::AddAccessAllowedAce(p r6, i 2, i 0x1F01FF, p r1) i .r0'
  ${EndIf}
  ${If} $0 != 0
    System::Call 'advapi32::AddAccessAllowedAce(p r6, i 2, i 0x1F01FF, p r2) i .r0'
  ${EndIf}
!ifdef KMDF_STAGE_TEST_USER
  ; The host test, run by a user who is not an administrator, needs its own
  ; entry; Setup itself gives SYSTEM and the Administrators group alone.
  ${If} $0 != 0
    System::Call 'advapi32::AddAccessAllowedAce(p r6, i 2, i 0x1F01FF, p r5) i .r0'
  ${EndIf}
  !define /redef KMDF_STAGE_LAST_ACE 2
!else
  !define /redef KMDF_STAGE_LAST_ACE 1
!endif
  ; Each entry is inherited by the files and folders made in the folder.
  ${For} $3 0 ${KMDF_STAGE_LAST_ACE}
    ${If} $0 != 0
      System::Call 'advapi32::GetAce(p r6, i r3, *p .r9) i .r0'
      ${If} $0 != 0
        System::Call '*$9(&i1 0, &i1 3)'
      ${EndIf}
    ${EndIf}
  ${Next}
  ${If} $0 != 0
    System::Call 'advapi32::InitializeSecurityDescriptor(p r7, i 1) i .r0'
  ${EndIf}
  ${If} $0 != 0
    System::Call 'advapi32::SetSecurityDescriptorDacl(p r7, i 1, p r6, i 0) i .r0'
  ${EndIf}
  ${If} $0 != 0
    ; Windows 2000 and later would add the parent's inheritable entries:
    ; the descriptor is marked protected there (NT 4.0 adds none).
    System::Call 'kernel32::GetVersion() i .r9'
    IntOp $3 $9 & 0x80000000
    IntOp $9 $9 & 0xFF
    ${If} $3 == 0
    ${AndIf} $9 >= 5
      System::Call '*$7(&i1, &i1, &i2 .r9)'
      IntOp $9 $9 | 0x1000
      System::Call '*$7(&i1 1, &i1 0, &i2 r9)'
    ${EndIf}
    System::Call '*(i 12, p r7, i 0) p .r8'
    ; A new folder made and opened in one call (NtCreateFile, create only,
    ; with the descriptor above): never one that is already there, and held
    ; from its first moment, for reading and deletion, without sharing its
    ; deletion, so that it cannot be renamed, removed or swapped, and it is
    ; removed through this handle. Being held for deletion, it cannot be a
    ; current folder: the helper runs in the held Windows folder. The name
    ; is eight hexadecimal digits from the process number and the clock; only
    ; a name already taken (STATUS_OBJECT_NAME_COLLISION) is tried again,
    ; with the next number, and any other status stops Setup, naming it.
    System::Call 'kernel32::GetCurrentProcessId() i .r9'
    System::Call 'kernel32::GetTickCount() i .R4'
    IntOp $9 $9 << 16
    IntOp $9 $9 ^ $R4
    System::Alloc 1100
    Pop $R5
    StrCpy $0 0
    ${For} $3 1 16
      ${If} $0 == 0
      ${AndIf} $KmdfResult == ""
        IntFmt $R4 "%08X" $9
        StrCpy $KmdfStage "$R6\KMDFSTG.$R4"
        StrCpy $R1 "\??\$KmdfStage"
        System::Call 'kernel32::MultiByteToWideChar(i 0, i 0, t R1, i -1, p R5, i 540) i .R1'
        ${If} $R1 > 1
          IntOp $R2 $R1 - 1
          IntOp $R2 $R2 * 2
          IntOp $R3 $R2 + 2
          System::Call '*(&i2 R2, &i2 R3, p R5) p .R2'
          System::Call '*(i 24, p 0, p R2, i 0x40, p r7, p 0) p .R7'
          System::Call '*(i 0, i 0) p .R8'
          System::Call 'ntdll::NtCreateFile(*p .R1, i 0x80110000, p R7, p R8, p 0, i 0x80, i 3, i 2, i 0x21, p 0, i 0) i .R3'
          System::Free $R2
          System::Free $R7
          System::Free $R8
          ${If} $R3 == 0
            StrCpy $0 1
            StrCpy $KmdfStageDir $R1
          ${Else}
            IntFmt $R4 "%08X" $R3
            ${If} $R4 != "C0000035"
              StrCpy $KmdfResult "Setup could not make the private folder $KmdfStage for its KMDF helper (status 0x$R4)."
            ${EndIf}
          ${EndIf}
        ${EndIf}
        IntOp $9 $9 + 1
      ${EndIf}
    ${Next}
    System::Free $R5
    ; On a drive that keeps access rights its owner, read through that
    ; handle, must be the Administrators group or the user running Setup.
    ; A system drive without access rights (FAT) has none to read: there any
    ; user may change the system's own files already (record 0100).
    StrCpy $R4 1
    ${If} $0 != 0
      ; The drive's capability, asked of the held folder itself
      ; (FileFsAttributeInformation: FILE_PERSISTENT_ACLS).
      System::Call '*(i 0, i 0) p .R7'
      System::Alloc 64
      Pop $R8
      System::Call 'ntdll::NtQueryVolumeInformationFile(p $KmdfStageDir, p R7, p R8, i 64, i 5) i .R3'
      System::Call '*$R8(i .R2)'
      System::Free $R7
      System::Free $R8
      IntOp $R2 $R2 & 8
      ${If} $R3 != 0
      ${OrIf} $R2 != 0
        System::Alloc 1024
        Pop $R2
        StrCpy $R4 0
        System::Call 'advapi32::GetKernelObjectSecurity(p $KmdfStageDir, i 1, p R2, i 1024, *i .R3) i .R1'
        ${If} $R1 != 0
          System::Call 'advapi32::GetSecurityDescriptorOwner(p R2, *p .R3, *i .R1) i .R1'
          ${If} $R1 != 0
          ${AndIf} $R3 != 0
            System::Call 'advapi32::EqualSid(p R3, p r2) i .R4'
            ${If} $R4 == 0
            ${AndIf} $5 != 0
              System::Call 'advapi32::EqualSid(p R3, p r5) i .R4'
            ${EndIf}
          ${EndIf}
        ${EndIf}
        System::Free $R2
      ${EndIf}
      ${If} $R4 == 0
        StrCpy $0 0
        StrCpy $KmdfResult "The private folder of the KMDF helper is not Setup's own."
      ${EndIf}
    ${EndIf}
  ${EndIf}
  System::Free $1
  System::Free $2
  System::Free $4
  System::Free $6
  System::Free $7
  StrCmp $8 0 +2
    System::Free $8
  ${If} $0 == 0
    ${If} $KmdfResult == ""
      StrCpy $KmdfResult "Setup could not make or hold the private folder for its KMDF helper."
    ${EndIf}
    Goto fresh_failed
  ${EndIf}
  ; Checked through the held handle to be a plain folder.
  System::Alloc 52
  Pop $5
  System::Call 'kernel32::GetFileInformationByHandle(p $KmdfStageDir, p r5) i .r0'
  System::Call '*$5(i .r6)'
  System::Free $5
  IntOp $7 $6 & 0x410
!ifdef KMDF_STAGE_TEST_USER
  ; The host test's fault: the fresh folder read as not plain.
  ReadEnvStr $5 KMDF_TEST_NOTPLAIN
  StrCmp $5 "1" 0 +2
    StrCpy $7 0
!endif
  ${If} $0 == 0
  ${OrIf} $7 <> 0x10
    StrCpy $KmdfResult "The private folder of the KMDF helper is not a plain folder."
    Goto fresh_failed
  ${EndIf}
  ; Nobody but SYSTEM and the administrators can write in the folder, so the
  ; helper is unpacked and later deleted by its full path there.
  ClearErrors
  File "/oname=$KmdfStage\WKWDFX.EXE" "${KMDF_HELPER}"
  IfErrors 0 +3
    StrCpy $KmdfResult "Setup could not unpack its KMDF helper."
    Goto failed
  ; Held for reading without sharing writes or deletion until it is
  ; removed, and checked through that handle against the SHA-256 the build
  ; took of the helper this Setup carries.
  System::Call 'kernel32::CreateFile(t "$KmdfStage\WKWDFX.EXE", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r0'
  ${If} $0 == -1
    StrCpy $KmdfResult "Setup could not hold its KMDF helper."
    Goto failed
  ${EndIf}
  StrCpy $KmdfStageExe $0
  Push $KmdfStageExe
  Call ${prefix}KmdfSha256
  Pop $R4
  ${If} $R4 != "${KMDF_HELPER_SHA256}"
    StrCpy $KmdfResult "The KMDF helper's bytes are not the ones this Setup carries."
    Goto failed
  ${EndIf}
  ; The first run of the helper, in Setup and in the uninstaller alike.
  Call ${prefix}KmdfTrust
  Goto done
  fresh_failed:
    ; Before unpacking: the folder this call made (create only), which
    ; failed its checks, is removed through its handle, only while it is
    ; empty; nothing is deleted by its path.
    ${If} $KmdfStageDir != ""
      Call ${prefix}KmdfDropStageDir
    ${EndIf}
    ${If} $KmdfStageRoot != ""
      System::Call 'kernel32::CloseHandle(p $KmdfStageRoot)'
      StrCpy $KmdfStageRoot ""
    ${EndIf}
    StrCpy $KmdfStage ""
    Goto done
  failed:
    ; Unpacking has begun: everything goes, so that a retry makes a new folder.
    Call ${prefix}KmdfUnstage
  done:
  ${If} $KmdfStage == ""
  ${AndIf} $KmdfStageParents != ""
    Call ${prefix}KmdfDropStageParents
  ${EndIf}
  Pop $R8
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R4
  Pop $R3
  Pop $R2
  Pop $R1
!else
  StrCpy $KmdfResult "The KMDF helper is unavailable."
!endif
FunctionEnd

; Delete what a held handle names, through that handle (the private folder
; Setup made, never whatever is at its path now), then close it. A folder
; that still holds anything stays.
Function ${prefix}KmdfDeleteHeld
  Exch $0
  Push $1
  Push $7
  Push $8
  Push $9
  System::Call '*(i 0, i 0) p .r8'
  System::Call '*(&i1 1) p .r7'
  ; A folder whose last file is still being let go (a scanner closing the
  ; helper it read, say) is not empty yet: a few tries, a tenth of a second apart.
  StrCpy $9 1
  ${For} $1 1 30
    ${If} $9 != 0
      System::Call 'ntdll::NtSetInformationFile(p r0, p r8, p r7, i 1, i 13) i .r9'
      ${If} $9 != 0
        Sleep 100
      ${EndIf}
    ${EndIf}
  ${Next}
  System::Free $7
  System::Free $8
  System::Call 'kernel32::CloseHandle(p r0)'
  ${If} $9 != 0
    IntFmt $9 "%08X" $9
    DetailPrint "KMDF: Setup's private folder $KmdfStage could not be removed (status 0x$9). It is never used again; an administrator can delete it once no Setup is running."
    Push "KMDF: Setup's private folder $KmdfStage could not be removed (status 0x$9). It is never used again; an administrator can delete it once no Setup is running."
    Call ${prefix}AppendSetupLog
    MessageBox MB_OK|MB_ICONEXCLAMATION "Setup's private folder $KmdfStage could not be removed (status 0x$9). It is never used again; an administrator can delete it once no Setup is running." /SD IDOK
  ${EndIf}
  Pop $9
  Pop $8
  Pop $7
  Pop $1
  Pop $0
FunctionEnd

; Remove the private folder through the handle that has held it since it
; was made (only when empty), and let it go.
Function ${prefix}KmdfDropStageDir
  Push $KmdfStageDir
  Call ${prefix}KmdfDeleteHeld
  StrCpy $KmdfStageDir ""
FunctionEnd

; The held Windows folder as the current folder of a helper run (the
; private folder, held for deletion, cannot be one): the error flag is set
; when it cannot be made the current folder.
Function ${prefix}KmdfEnterRoot
  ClearErrors
  SetOutPath "$KmdfStageRootPath"
FunctionEnd

; The name of a new report file for the helper's next run, in $KmdfReport.
Function ${prefix}KmdfNextReport
  IntOp $KmdfReportSeq $KmdfReportSeq + 1
  StrCpy $KmdfReport "R$KmdfReportSeq.LOG"
FunctionEnd

; The helper's report, written by itself to the new file $KmdfReport in the
; private folder (/LOG=): opened once, checked through that handle to be a
; plain file of no more than KMDF_REPORT_LIMIT bytes, and read whole in one
; bounded read; a failed or short read is logged. Every line goes to the
; setup log, and as much as a message holds into $KmdfPlaceOutput. A report
; read is deleted by its path; one that was not goes with the private
; folder. $0 is kept.
Function ${prefix}KmdfReadLog
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  Push $9
  StrCpy $KmdfPlaceOutput ""
  StrCpy $6 0
  ; As itself (never through a reparse point) on Windows 2000 and later.
  System::Call 'kernel32::GetVersion() i .r2'
  IntOp $3 $2 & 0x80000000
  IntOp $2 $2 & 0xFF
  StrCpy $4 0
  ${If} $3 == 0
  ${AndIf} $2 >= 5
    StrCpy $4 0x00200000
  ${EndIf}
  System::Call 'kernel32::CreateFile(t "$KmdfStage\$KmdfReport", i 0x80000000, i 1, p 0, i 3, i r4, p 0) p .r1'
  ${If} $1 == -1
    StrCpy $KmdfPlaceOutput "The KMDF helper's report $KmdfStage\$KmdfReport could not be opened."
    Goto log_fail
  ${EndIf}
  System::Alloc 52
  Pop $5
  System::Call 'kernel32::GetFileInformationByHandle(p r1, p r5) i .r7'
  System::Call '*$5(i .r2, l, l, l, i, i .r3, i .r4)'
  System::Free $5
  IntOp $2 $2 & 0x410
  ${If} $7 == 0
  ${OrIf} $2 != 0
    StrCpy $KmdfPlaceOutput "The KMDF helper's report $KmdfStage\$KmdfReport is not a plain file; it was not read."
    Goto log_close
  ${EndIf}
  ${If} $3 != 0
  ${OrIf} $4 < 0
  ${OrIf} $4 > ${KMDF_REPORT_LIMIT}
    StrCpy $KmdfPlaceOutput "The KMDF helper's report $KmdfStage\$KmdfReport is larger than Setup reads (${KMDF_REPORT_LIMIT} bytes); it was not read, and it goes with the private folder."
    Goto log_close
  ${EndIf}
  IntOp $5 $4 + 1
  System::Alloc $5
  Pop $6
  System::Call 'kernel32::ReadFile(p r1, p r6, i r4, *i .r7, p 0) i .r2'
  ${If} $2 == 0
  ${OrIf} $7 != $4
    StrCpy $KmdfPlaceOutput "The KMDF helper's report $KmdfStage\$KmdfReport could not be read whole ($7 of $4 bytes)."
    Goto log_close
  ${EndIf}
  System::Call 'kernel32::CloseHandle(p r1)'
  StrCpy $1 -1
  ; Line by line: $8 the start of a line, $9 the position looked at.
  StrCpy $8 0
  log_line:
    IntCmp $8 $4 log_read 0 log_read
    StrCpy $9 $8
  log_scan:
    IntCmp $9 $4 log_cut 0 log_cut
    IntOp $5 $6 + $9
    System::Call '*$5(&i1 .r7)'
    IntOp $7 $7 & 0xFF
    IntCmp $7 10 log_cut
    IntCmp $7 13 log_cut
    IntOp $9 $9 + 1
    IntOp $5 $9 - $8
    ; A line longer than a script string goes in parts.
    IntCmp $5 900 log_cut log_scan log_cut
  log_cut:
    IntOp $5 $9 - $8
    ${If} $5 > 0
      IntOp $7 $6 + $8
      ; A string field's size counts its ending zero: the line's bytes and one.
      IntOp $5 $5 + 1
      System::Call '*$7(&t$5 .r3)'
      Push "KMDF: $3"
      Call ${prefix}AppendSetupLog
      StrCpy $KmdfPlaceOutput "$KmdfPlaceOutput$3 "
    ${EndIf}
    StrCpy $8 $9
    ; Past the line's end, if that is where the cut is.
    IntCmp $8 $4 log_line 0 log_line
    IntOp $5 $6 + $8
    System::Call '*$5(&i1 .r7)'
    IntOp $7 $7 & 0xFF
    ${If} $7 == 10
    ${OrIf} $7 == 13
      IntOp $8 $8 + 1
    ${EndIf}
    Goto log_line
  log_read:
    System::Free $6
    StrCpy $6 0
    Push $KmdfReport
    Call ${prefix}KmdfStageDelete
    Goto log_end
  log_close:
    System::Call 'kernel32::CloseHandle(p r1)'
  log_fail:
    Push "KMDF: $KmdfPlaceOutput"
    Call ${prefix}AppendSetupLog
  log_end:
  StrCmp $6 0 +2
    System::Free $6
  ClearErrors
  Pop $9
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Delete a file in the private folder by its full path (DeleteFile itself:
; NSIS Delete and IfFileExists search the folder, and Windows NT 4.0 opens a
; folder to search it without sharing deletion, which the folder's own hold
; refuses). The name on the stack.
Function ${prefix}KmdfStageDelete
  Exch $0
  System::Call 'kernel32::DeleteFileA(t "$KmdfStage\$0") i .r0 ?e'
  Pop $KmdfDeleteError
  ${If} $0 != 0
    StrCpy $KmdfDeleteError 0
  ${EndIf}
  Pop $0
FunctionEnd

; Whether a file is in the private folder, by its full path (GetFileAttributes,
; for the same reason): 1 or 0 on the stack for the name on the stack. Only
; "file not found" and "path not found" count as gone; any other failure to
; look counts as the file still there (and is kept for the log).
Function ${prefix}KmdfStageHas
  Exch $0
  System::Call 'kernel32::GetFileAttributesA(t "$KmdfStage\$0") i .r0 ?e'
  Pop $KmdfLookError
  ${If} $0 != -1
    StrCpy $KmdfLookError 0
    StrCpy $0 1
  ${ElseIf} $KmdfLookError == 2
  ${OrIf} $KmdfLookError == 3
    StrCpy $0 0
  ${Else}
    StrCpy $0 1
  ${EndIf}
  Exch $0
FunctionEnd

; Delete every file Setup can have put or had put in the private folder: the
; helper, the notice, the licence, the own payload and the reports R1.LOG to the last
; one named; then count those still there, each logged when the flag on the
; stack is 1. The count on the stack.
Function ${prefix}KmdfStageSweep
  Exch $0
  Push $1
  Push $2
  Push $3
  Push $4
  StrCpy $3 0
  StrCpy $1 0
  sweep_next:
    ${If} $1 == 0
      StrCpy $4 "WKWDFX.EXE"
    ${ElseIf} $1 == 1
      StrCpy $4 "KMDF-NOTICE.TXT"
    ${ElseIf} $1 == 2
      StrCpy $4 "WDF-LICENSE.RTF"
    ${ElseIf} $1 == 3
      StrCpy $4 "OWN.MET"
    ${ElseIf} $1 == 4
      StrCpy $4 "WDFLDR.SYS"
    ${ElseIf} $1 == 5
      StrCpy $4 "WDF01000.SYS"
    ${ElseIf} $1 == 6
      StrCpy $4 "WKWDFH.SYS"
    ${ElseIf} $1 == 7
      StrCpy $4 "WKWDFB.SYS"
    ${Else}
      ${If} ${RunningX64}
        ${If} $1 == 8
          StrCpy $4 "WKS600L.SYS"
          Goto sweep_file
        ${ElseIf} $1 == 9
          StrCpy $4 "WKS600U.SYS"
          Goto sweep_file
        ${EndIf}
        IntOp $2 $1 - 9
      ${Else}
        IntOp $2 $1 - 7
      ${EndIf}
      IntCmp $2 $KmdfReportSeq 0 0 sweep_done
      StrCpy $4 "R$2.LOG"
    ${EndIf}
    sweep_file:
    Push $4
    Call ${prefix}KmdfStageDelete
    Push $4
    Call ${prefix}KmdfStageHas
    Pop $2
    ${If} $2 == 1
      IntOp $3 $3 + 1
      ${If} $0 == 1
        DetailPrint "KMDF: $KmdfStage\$4 could not be deleted (delete error $KmdfDeleteError, look-up error $KmdfLookError)."
        Push "KMDF: $KmdfStage\$4 could not be deleted (delete error $KmdfDeleteError, look-up error $KmdfLookError)."
        Call ${prefix}AppendSetupLog
      ${EndIf}
    ${EndIf}
    IntOp $1 $1 + 1
    Goto sweep_next
  sweep_done:
  StrCpy $0 $3
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

; Also the way out of a failed staging and of a Setup or uninstaller that
; stops (an aborted unpacking included): the helper and any notice or
; licence still in the private folder are deleted by their path in it (a
; file still being let go gets a few tries), then the folder through its
; handle, and the Windows folder is let go.
Function ${prefix}KmdfUnstage
  StrCmp $KmdfStage "" done
  Push $0
  Push $1
  SetOutPath "$INSTDIR"
  ${If} $KmdfStageExe != ""
    System::Call 'kernel32::CloseHandle(p $KmdfStageExe)'
    StrCpy $KmdfStageExe ""
  ${EndIf}
  ${For} $0 1 30
    Push 0
    Call ${prefix}KmdfStageSweep
    Pop $1
    ${If} $1 == 0
      ${ExitFor}
    ${EndIf}
    Sleep 100
  ${Next}
  ${If} $1 != 0
    Push 1
    Call ${prefix}KmdfStageSweep
    Pop $1
  ${EndIf}
  ${If} $KmdfStageDir != ""
    Call ${prefix}KmdfDropStageDir
  ${EndIf}
  ${If} $KmdfStageRoot != ""
    System::Call 'kernel32::CloseHandle(p $KmdfStageRoot)'
    StrCpy $KmdfStageRoot ""
  ${EndIf}
  ${If} $KmdfStageParents != ""
    Call ${prefix}KmdfDropStageParents
  ${EndIf}
  StrCpy $KmdfStage ""
  Pop $1
  Pop $0
  done:
FunctionEnd
!macroend

; Run the staged helper with the held Windows folder as the current folder;
; the exit code in $0, the error flag set when it could not be started.
!macro KmdfHelper args
  SetOutPath "$KmdfStageRootPath"
  ClearErrors
  ExecWait '"$KmdfStage\WKWDFX.EXE" ${args}' $0
!macroend

; Only LOCKED reports that ask for a restart take the restart branch.
!macro KmdfRestartReport restart failed
  StrLen $1 "${KMDF_RUNNING_BOOT}"
  StrCpy $1 $KmdfPlaceOutput $1
  StrCmp $1 "${KMDF_RUNNING_BOOT}" ${restart}
  StrLen $1 "${KMDF_RESTART_PENDING}"
  StrCpy $1 $KmdfPlaceOutput $1
  StrCmp $1 "${KMDF_RESTART_PENDING}" ${restart} ${failed}
!macroend

Function KmdfMaintainOwn
  Call KmdfStage
  StrCmp $KmdfResult "" 0 done
  Call KmdfNextReport
  !insertmacro KmdfHelper '/SETUP maintain /SOURCE=own /DEST="$INSTDIR" "/LOG=$KmdfReport"'
  IfErrors failed
  Call KmdfReadLog
  StrCmp $0 0 done
  ${If} $0 == ${KMDF_DEFERRED_CODE}
    StrCpy $KmdfResult "${KMDF_MAINTAIN_RESTART}"
    Goto done
  ${EndIf}
  ${If} $0 == ${KMDF_GUARD_CODE}
    StrCpy $KmdfResult "${KMDF_GUARD}"
    Goto done
  ${EndIf}
  ${If} $0 == ${KMDF_LOCKED_CODE}
    !insertmacro KmdfRestartReport restart failed
    restart:
    StrCpy $KmdfResult "${KMDF_MAINTAIN_RESTART}"
    Goto done
  ${EndIf}
  failed:
    StrCpy $KmdfResult "Setup could not retire the kit's old KMDF files. $KmdfPlaceOutput"
  done:
    Call KmdfUnstage
FunctionEnd

Function KmdfInstallOwn
!ifdef KMDF_OWN_PAIR
!ifdef KMDF_OWN_AMD64
  Push $Wdm600Stage
!endif
  StrCpy $KmdfOwnManifest -1
  StrCpy $KmdfOwnOperation "stage and verify WKWDFX.EXE"
  StrCpy $KmdfPlaceOutput ""
  Call KmdfStage
  StrCmp $KmdfResult "" 0 own_log
  ClearErrors
  ${If} $KmdfOwnArch == "x86"
!ifdef KMDF_OWN_X86_LOADER
    StrCpy $KmdfOwnOperation "extract OWN.MET"
    File "/oname=$KmdfStage\OWN.MET" "${KMDF_OWN_X86_METADATA}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WDFLDR.SYS"
    File "/oname=$KmdfStage\WDFLDR.SYS" "${KMDF_OWN_X86_LOADER}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WDF01000.SYS"
    File "/oname=$KmdfStage\WDF01000.SYS" "${KMDF_OWN_X86_LIBRARY}"
    IfErrors own_failed
    ; WDMHOST loads the pair on NT 4.0. The shared manifest still describes
    ; all x86 images, but only native Setup needs the service payload.
!ifdef KMDF_OWN_X86_OWNER
    ${If} $KmdfOwnHosted != 1
      StrCpy $KmdfOwnOperation "extract WKWDFH.SYS"
      File "/oname=$KmdfStage\WKWDFH.SYS" "${KMDF_OWN_X86_OWNER}"
      IfErrors own_failed
      StrCpy $KmdfOwnOperation "extract WKWDFB.SYS"
      File "/oname=$KmdfStage\WKWDFB.SYS" "${KMDF_OWN_X86_BOOT}"
      IfErrors own_failed
    ${EndIf}
!endif
    StrCpy $R0 "${KMDF_OWN_X86_SHA}"
!else
    Goto own_failed
!endif
!ifdef KMDF_OWN_AMD64
  ${ElseIf} $KmdfOwnArch == "amd64"
    StrCpy $KmdfOwnOperation "extract OWN.MET"
    File "/oname=$KmdfStage\OWN.MET" "${KMDF_OWN_AMD64_METADATA}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WDFLDR.SYS"
    File "/oname=$KmdfStage\WDFLDR.SYS" "${KMDF_OWN_AMD64_LOADER}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WDF01000.SYS"
    File "/oname=$KmdfStage\WDF01000.SYS" "${KMDF_OWN_AMD64_LIBRARY}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WKWDFH.SYS"
    File "/oname=$KmdfStage\WKWDFH.SYS" "${KMDF_OWN_AMD64_OWNER}"
    IfErrors own_failed
    StrCpy $KmdfOwnOperation "extract WKWDFB.SYS"
    File "/oname=$KmdfStage\WKWDFB.SYS" "${KMDF_OWN_AMD64_BOOT}"
    IfErrors own_failed
    ; Reuse the packed WDM stubs by full path. The held private folder
    ; cannot become the current folder.
    StrCpy $KmdfOwnOperation "extract amd64 WKS600 stubs"
    StrCpy $Wdm600Stage $KmdfStage
    Call Wdm600PayloadAmd64
    IfErrors own_failed
    StrCpy $R0 "${KMDF_OWN_AMD64_SHA}"
!endif
  ${Else}
    StrCpy $KmdfOwnOperation "select own KMDF architecture ($KmdfOwnArch)"
    Goto own_failed
  ${EndIf}
  ; Bind the manifest to this Setup and hold those bytes through the helper.
  StrCpy $KmdfOwnOperation "open OWN.MET"
  System::Call 'kernel32::CreateFile(t "$KmdfStage\OWN.MET", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r0 ?e'
  Pop $1
  ${If} $0 == -1
    StrCpy $KmdfOwnOperation "open OWN.MET (Win32 error $1)"
  ${EndIf}
  StrCpy $KmdfOwnManifest $0
  StrCmp $KmdfOwnManifest -1 own_failed
  StrCpy $KmdfOwnOperation "verify OWN.MET SHA-256"
  Push $KmdfOwnManifest
  Call KmdfSha256
  Pop $0
  StrCmp $0 $R0 0 own_failed
  ${If} $Maintenance == 1
    ClearErrors
    StrCpy $KmdfOwnOperation "write UNINST.EXE"
    Call UpgradeUninstaller
    IfErrors own_failed
  ${EndIf}
  ${If} $KmdfOwnRecord == ""
    ClearErrors
    StrCpy $KmdfOwnOperation "write KmdfOwnSetup=pending"
    WriteRegStr HKLM "${ARP}" "KmdfOwnSetup" "pending"
    IfErrors own_failed
    !insertmacro KmdfRecordFlush
    StrCpy $KmdfOwnRecord "pending"
    StrCmp $KmdfInstalled "" 0 +2
      StrCpy $KmdfInstalled "own"
  ${EndIf}
  Call KmdfNextReport
  StrCpy $KmdfOwnOperation "start WKWDFX /SETUP install /SOURCE=own"
  !insertmacro KmdfHelper '/SETUP install "$KmdfStage" "$INSTDIR" /SOURCE=own "/LOG=$KmdfReport"'
  IfErrors own_failed
  Call KmdfReadLog
  StrCpy $KmdfOwnOperation "WKWDFX /SETUP install /SOURCE=own (exit $0)"
  ${If} $0 == ${KMDF_GUARD_CODE}
    StrCpy $KmdfResult "${KMDF_GUARD}"
    ; This run installed nothing. A pending record, this run's or one an
    ; earlier run left, goes again when the helper's status (which reads
    ; only) finds nothing installed: the next run would take it for an
    ; installed framework.
    ${If} $KmdfOwnRecord == "pending"
      Call KmdfNextReport
      !insertmacro KmdfHelper '/SETUP status /SOURCE=own /DEST="$INSTDIR" "/LOG=$KmdfReport"'
      IfErrors own_log
      Call KmdfReadLog
      ${If} $0 == ${KMDF_ABSENT_CODE}
        ClearErrors
        DeleteRegValue HKLM "${ARP}" "KmdfOwnSetup"
        IfErrors own_log
        StrCpy $KmdfOwnRecord ""
        StrCmp $KmdfInstalled "own" 0 +2
          StrCpy $KmdfInstalled ""
      ${EndIf}
    ${EndIf}
    Goto own_log
  ${EndIf}
  StrCmp $0 0 0 own_failed
  ClearErrors
  StrCpy $KmdfOwnOperation "write KmdfOwnSetup=installed"
  WriteRegStr HKLM "${ARP}" "KmdfOwnSetup" "installed"
  IfErrors own_failed
  !insertmacro KmdfRecordFlush
  StrCpy $KmdfOwnRecord "installed"
  Push "KMDF: own receipt installed."
  Call AppendSetupLog
  Goto own_done
  own_failed:
    StrCpy $KmdfResult "Setup could not install the kit's own KMDF files. $KmdfPlaceOutput"
  own_log:
    Push "KMDF: $KmdfOwnOperation failed. $KmdfResult"
    Call AppendSetupLog
  own_done:
!ifdef KMDF_OWN_AMD64
    Pop $Wdm600Stage
!endif
    ${If} $KmdfOwnManifest != -1
      System::Call 'kernel32::CloseHandle(p $KmdfOwnManifest)'
    ${EndIf}
    StrCpy $KmdfOwnOperation "clean own KMDF staging"
    Push "KMDF: entering own staging cleanup."
    Call AppendSetupLog
    Call KmdfUnstage
    Push "KMDF: own staging cleanup returned."
    Call AppendSetupLog
    StrCpy $KmdfOwnOperation ""
!else
  StrCpy $KmdfResult "The kit's own KMDF files are not available in this Setup."
!endif
FunctionEnd

; Whether a user who is not an administrator can change the kit's programs
; and folders: the first run of the helper each time it is staged. Setup and
; the uninstaller warn and record the answer in KmdfTrustWarning ("fat",
; "acl" or "unchecked"), and carry on (maintainers: "Stricter, warn on FAT").
!macro KmdfTrustFunction prefix
Function ${prefix}KmdfTrust
  ; The kit folder itself holds the uninstaller: read as a folder of programs.
  !insertmacro KmdfHelper 'trust "$INSTDIR\UNINST.EXE" "$INSTDIR" "$INSTDIR\HOST"'
  IfErrors unchecked
  StrCmp $0 0 0 +3
    DeleteRegValue HKLM "${ARP}" "KmdfTrustWarning"
    Return
  StrCmp $0 ${KMDF_TRUST_NOACL} 0 +4
    StrCpy $1 "fat"
    StrCpy $2 "The kit's drive keeps no file permissions (FAT, for example), so any user of this computer can change the kit's programs, which maintenance and uninstall run with administrator rights. Setup carries on. To close this, install the kit on an NTFS drive and let only administrators change its folder."
    Goto warn
  StrCmp $0 ${KMDF_TRUST_UNCHECKED} unchecked
  StrCmp $0 ${KMDF_TRUST_OPEN} 0 unchecked
    StrCpy $1 "acl"
    StrCpy $2 "Users who are not administrators can change the kit's folder, its programs or a folder above them, and maintenance and uninstall run those programs with administrator rights. Setup carries on. To close this, let only administrators change the kit's folder and the folders above it."
    Goto warn
  unchecked:
    StrCpy $1 "unchecked"
    StrCpy $2 "Setup could not read who may change the kit's folder. Maintenance and uninstall run the kit's programs with administrator rights. Setup carries on."
  warn:
  WriteRegStr HKLM "${ARP}" "KmdfTrustWarning" "$1"
  DetailPrint "KMDF: $2"
  MessageBox MB_OK|MB_ICONEXCLAMATION "$2" /SD IDOK
FunctionEnd
!macroend
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."
!insertmacro KmdfTrustFunction ""
!insertmacro KmdfTrustFunction "un."
!insertmacro KmdfStageFunction ""
!insertmacro KmdfStageFunction "un."

; Before the first write of a Setup that will install KMDF: the claims take
; no drive root as the kit folder. (A /KMDFDIR source at a drive root stays
; allowed.)
Function KmdfCheckDestination
  ; The 98 family has no folder handles with backup semantics (CreateFile
  ; gives error 87); Kmdf98Check holds the kit folder to its own rules
  ; (record 0146, section 3, precondition 3; first SE guest reading).
  ; Windows 95 is the same and stages no helper: Kmdf95Check has its rules.
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
  ${OrIf} $KmdfInstalled != ""
  ${OrIf} $KmdfOwnArch == "x86-98"
  ${OrIf} $KmdfOwnArch == "x86-95"
    Return
  ${EndIf}
  ; The full form of the path, so that "C:\.", "C:\x\.." and the like count
  ; as the folder they name.
  System::Call 'kernel32::GetFullPathName(t "$INSTDIR", i ${NSIS_MAX_STRLEN}, t .r0, p 0) i .r1'
  ${If} $1 == 0
  ${OrIf} $1 >= ${NSIS_MAX_STRLEN}
    StrCpy $2 "Setup could not read the full form of the kit folder."
    Goto kit_refused
  ${EndIf}
  StrCpy $1 $0 1 -1
  StrCmp $1 "\" 0 +2
    StrCpy $0 $0 -1
  StrLen $1 $0
  ${If} $1 <= 2
    Push "KMDF: kit is at the drive root (Setup exit 2)."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "KMDF cannot be installed with the kit at the root of a drive. Choose a folder, or install without KMDF (/KMDF=none). Setup stopped before making changes." /SD IDOK
    SetErrorLevel 2
    Quit
  ${EndIf}
  ; The helper's private folder is made in the Windows folder: a kit folder
  ; that is the Windows folder or a folder containing it would hold it.
  ; Compared by file identity, so that every spelling of a folder counts. A
  ; kit folder that is not there (the file or the path not found) contains
  ; nothing; anything else that cannot be opened or identified stops Setup.
  System::Call 'kernel32::CreateFile(t r0, i 0x80, i 7, p 0, i 3, i 0x02000000, p 0) p .r2 ?e'
  Pop $5
  ${If} $2 == -1
    ${If} $5 == 2
    ${OrIf} $5 == 3
      Return
    ${EndIf}
    StrCpy $2 "Setup could not open the kit folder $0 (error $5)."
    Goto kit_refused
  ${EndIf}
  Push $2
  Call KmdfFolderId
  Pop $3
  System::Call 'kernel32::CloseHandle(p r2)'
  ${If} $3 == ""
    StrCpy $2 "Setup could not read the identity of the kit folder $0."
    Goto kit_refused
  ${EndIf}
  System::Call 'kernel32::GetFullPathName(t "${KMDF_STAGE_ROOT}", i ${NSIS_MAX_STRLEN}, t .r4, p 0) i .r1'
  ${If} $1 == 0
  ${OrIf} $1 >= ${NSIS_MAX_STRLEN}
    StrCpy $2 "Setup could not read the full form of the Windows folder."
    Goto kit_refused
  ${EndIf}
  StrCpy $1 $4 1 -1
  StrCmp $1 "\" 0 kit_walk
    StrCpy $4 $4 -1
  kit_walk:
    System::Call 'kernel32::CreateFile(t r4, i 0x80, i 7, p 0, i 3, i 0x02000000, p 0) p .r2 ?e'
    Pop $5
    ${If} $2 == -1
      StrCpy $2 "Setup could not open $4 (error $5)."
      Goto kit_refused
    ${EndIf}
    Push $2
    Call KmdfFolderId
    Pop $5
    System::Call 'kernel32::CloseHandle(p r2)'
    ${If} $5 == ""
      StrCpy $2 "Setup could not read the identity of $4."
      Goto kit_refused
    ${EndIf}
    StrCmp $5 $3 0 kit_parent
      Push "KMDF: kit contains the Windows folder (Setup exit 2)."
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "KMDF cannot be installed with the kit in the Windows folder itself or in a folder that contains it: Setup makes the private folder of its KMDF helper in the Windows folder. Choose another folder (a WINWDM folder in the Windows folder will do), or install without KMDF (/KMDF=none). Setup stopped before making changes." /SD IDOK
      SetErrorLevel 2
      Quit
  kit_parent:
    ; Up one folder; the drive's root was refused above.
    StrLen $1 $4
  kit_back:
    IntOp $1 $1 - 1
    IntCmp $1 2 kit_ok kit_ok
    StrCpy $5 $4 1 $1
    StrCmp $5 "\" 0 kit_back
    StrCpy $4 $4 $1
    Goto kit_walk
  kit_refused:
    Push "KMDF: $2"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$2 Setup compares the kit folder with the Windows folder, where it makes the private folder of its KMDF helper, before it changes anything. Choose another folder, or install without KMDF (/KMDF=none). Setup stopped before making changes." /SD IDOK
    SetErrorLevel 2
    Quit
  kit_ok:
FunctionEnd

!ifdef KMDF_STAGE_TEST_USER
; The host test's fault: KMDF_TEST_NOID=kit or ancestor makes the identity
; of the kit folder, or of the folders compared with it, unreadable.
Var KmdfTestIdCalls
!endif

; The identity of the file or folder a handle names ("volume:index-high:
; index-low", "" when it cannot be read).
Function KmdfFolderId
  Exch $0
  Push $1
  Push $2
  Push $3
  Push $4
  System::Alloc 52
  Pop $1
  System::Call 'kernel32::GetFileInformationByHandle(p r0, p r1) i .r2'
  System::Call '*$1(i, l, l, l, i .r3, i, i, i, i .r4, i .r0)'
  System::Free $1
  ${If} $2 == 0
    StrCpy $0 ""
  ${Else}
    StrCpy $0 "$3:$4:$0"
  ${EndIf}
!ifdef KMDF_STAGE_TEST_USER
  IntOp $KmdfTestIdCalls $KmdfTestIdCalls + 1
  ReadEnvStr $1 KMDF_TEST_NOID
  ${If} $1 == "kit"
  ${AndIf} $KmdfTestIdCalls == 1
    StrCpy $0 ""
  ${ElseIf} $1 == "ancestor"
  ${AndIf} $KmdfTestIdCalls > 1
    StrCpy $0 ""
  ${EndIf}
!endif
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

; Unpack a file into the private folder and have the helper publish it: it
; fills a new file beside the target in the kit folder from it and records
; that file's SHA-256 and identity in the claims journal before the file
; appears under its name, so that a removal deletes that file only. The
; private folder's copy is deleted by its path there.
!macro KmdfPublish name source failed
  ClearErrors
  File "/oname=$KmdfStage\${name}" "${source}"
  IfErrors ${failed}
  Call KmdfEnterRoot
  IfErrors ${failed}
  ; Started directly (no launcher, whose buffer could cut a long command
  ; line), in the held Windows folder; the source and the report are named
  ; by their names in the private folder, which the helper takes in its own
  ; folder (the command line keeps to the script's string limit); its
  ; report comes back through its own new file there.
  Call KmdfNextReport
  StrCpy $0 "error"
  ClearErrors
  ExecWait '"$KmdfStage\WKWDFX.EXE" /SETUP place ${name} ${name} "$INSTDIR\${name}" "/ROOT=$INSTDIR" "/LOG=$KmdfReport"' $0
  ${If} ${Errors}
    StrCpy $0 "error"
    StrCpy $KmdfPlaceOutput "The KMDF helper could not be started."
    Push "KMDF: $KmdfPlaceOutput"
    Call AppendSetupLog
  ${ElseIf} $0 == ${KMDF_REPORT_CODE}
    StrCpy $KmdfPlaceOutput "The KMDF helper could not make its report file and did nothing."
    Push "KMDF: $KmdfPlaceOutput"
    Call AppendSetupLog
  ${Else}
    Call KmdfReadLog
  ${EndIf}
  Push "${name}"
  Call KmdfStageDelete
  ClearErrors
  StrCmp $0 0 0 ${failed}
!macroend

; Result in $KmdfResult: "" for done, anything else for a failure with the
; framework left as it was (an interrupted install is WKWDFX's own recovery).
Function KmdfInstall
  StrCpy $KmdfResult ""
  ; The 98 family has its own branch and never stages WKWDFX (record 0146).
  ${If} $KmdfOwnArch == "x86-98"
!ifdef KMDF_OWN_98
    ; The section runs only when ticked; the route page normally names own.
    ${If} $KmdfRequested == "own"
    ${OrIf} $KmdfRequested == ""
      Call Kmdf98Install
    ${EndIf}
!endif
    Return
  ${EndIf}
  ; Windows 95 (record 0123, section 5): the same branch's code, its own values.
  ${If} $KmdfOwnArch == "x86-95"
!ifdef KMDF_OWN_95
    ${If} $KmdfRequested == "own"
    ${OrIf} $KmdfRequested == ""
      Call Kmdf95Install
    ${EndIf}
!endif
    Return
  ${EndIf}
  ${If} $KmdfRequested == "own"
    ${If} $KmdfInstalled != ""
    ${AndIf} $KmdfInstalled != "own"
      Goto route_conflict
    ${EndIf}
    Call KmdfInstallOwn
    ${If} $KmdfOwnArch == "amd64"
    ${AndIf} $KmdfResult == ""
      SetRebootFlag true
    ${EndIf}
    Return
  ${EndIf}
  ${If} $KmdfRequested == ""
    ${If} $KmdfOwnRecord != ""
      Call KmdfMaintainOwn
      StrCmp $KmdfResult "${KMDF_MAINTAIN_RESTART}" 0 +2
        Call KmdfMaintenanceResult
    ${EndIf}
    Return
  ${EndIf}
  ${If} $KmdfOwnRecord != ""
    Goto route_conflict
  ${EndIf}
  ${If} $KmdfInstalled != ""
    Return
  ${EndIf}
!ifdef KMDF_COINSTALLER
  StrCmp $KmdfRequested "1.11" 0 bundled
  StrCpy $KmdfVersion "1.11"
  StrCpy $KmdfSourceKind "folder"
  StrCpy $KmdfSource $KmdfDir
  ; A folder of the finished pair; a coinstaller is not accepted here.
  StrCpy $0 $KmdfDir
  StrCpy $1 $0 1 -1
  StrCmp $1 "\" +2
    StrCpy $0 "$0\"
  IfFileExists "$0*.*" source_ready
    StrCpy $KmdfResult "/KMDFDIR is not a folder."
    Goto cleanup
  bundled:
  StrCpy $KmdfVersion "1.9"
  StrCpy $KmdfSourceKind "coinstaller"
  ${If} $KmdfAccepted != 1
    StrCpy $KmdfResult "Microsoft's licence terms were not accepted."
    Return
  ${EndIf}
  InitPluginsDir
  SetOutPath "$PLUGINSDIR"
  ClearErrors
  File "${KMDF_COINSTALLER}"
  IfErrors 0 +3
    StrCpy $KmdfResult "The KMDF 1.9 coinstaller could not be unpacked."
    Goto cleanup
  StrCpy $KmdfSource "$PLUGINSDIR\WdfCoInstaller01009.dll"
  source_ready:
  IfFileExists "$INSTDIR\KMDF-NOTICE.TXT" occupied
  IfFileExists "$INSTDIR\WDF-LICENSE.RTF" occupied
  IfFileExists "$INSTDIR\KMDF\WDFLDR.SYS" occupied
  IfFileExists "$INSTDIR\KMDF\WDF01000.SYS" occupied
  IfFileExists "$INSTDIR\KMDF" occupied
  Call KmdfStage
  StrCmp $KmdfResult "" 0 cleanup
  ${If} $Maintenance == 1
    ; Publish an uninstaller that can retry a pending transaction before
    ; anything of the framework exists.
    ClearErrors
    Call UpgradeUninstaller
    IfErrors 0 +3
      StrCpy $KmdfResult "The uninstaller could not be written."
      Goto cleanup
  ${EndIf}
  ; Before WKWDFX runs, so that a retry runs WKWDFX remove.
  ClearErrors
  WriteRegStr HKLM "${ARP}" "KmdfSetupPending" "1"
  IfErrors 0 +3
    StrCpy $KmdfResult "The KMDF record could not be written."
    Goto cleanup
  ; A source that ends in a backslash (a drive root) would escape the closing
  ; quote: double it.
  StrCpy $4 $KmdfSource 1 -1
  StrCmp $4 "\" 0 +2
    StrCpy $KmdfSource "$KmdfSource\"
  !insertmacro KmdfHelper 'install "$KmdfSource" "$INSTDIR\KMDF" /VERSION=$KmdfVersion /SOURCE=$KmdfSourceKind /OWNER=${KMDF_OWNER}'
  IfErrors install_failed
  StrCmp $0 0 installed
  StrCmp $0 ${KMDF_OWNERSHIP_REFUSED} foreign_install
  install_failed:
    StrCpy $KmdfResult "WKWDFX could not install the framework files."
    Goto rollback
  foreign_install:
    StrCpy $R0 "The recorded KMDF installation belongs to a different owner or destination."
    StrCpy $KmdfRemoveForeign 1
    StrCpy $KmdfMsRollback 1
    Call KmdfRemove
    StrCpy $KmdfMsRollback 0
    StrCpy $KmdfRemoveForeign 0
    Goto rollback_result
  installed:
  ; The pair must be the version chosen: a 1.9 pair never takes the path that
  ; shows no licence page as 1.11.
  ${GetFileVersion} "$INSTDIR\KMDF\wdf01000.sys" $2
  StrLen $3 $KmdfVersion
  IntOp $3 $3 + 1
  StrCpy $2 $2 $3
  StrCmp $2 "$KmdfVersion." version_ok
    StrCpy $KmdfResult "The framework files are not KMDF $KmdfVersion."
    Goto rollback
  version_ok:
  StrCpy $KmdfPlaceOutput ""
  !insertmacro KmdfPublish "KMDF-NOTICE.TXT" "${KMDF_NOTICE}" files_failed
  ${If} $KmdfVersion == "1.9"
    !insertmacro KmdfPublish "WDF-LICENSE.RTF" "${KMDF_LICENSE}" files_failed
  ${EndIf}
  ; Last: no record names a framework whose notice or licence is missing.
  ClearErrors
  WriteRegStr HKLM "${ARP}" "KmdfVersion" "$KmdfVersion"
  IfErrors 0 +3
    StrCpy $KmdfResult "The KMDF record could not be written."
    Goto rollback
  DeleteRegValue HKLM "${ARP}" "KmdfSetupPending"
  Goto cleanup
!else
  Return
!endif
  route_conflict:
    StrCpy $KmdfResult "Remove the installed KMDF route before selecting a different one."
    Return
  occupied:
    StrCpy $KmdfResult "A KMDF notice, licence or the KMDF folder already exists."
    Goto cleanup
  files_failed:
    StrCpy $KmdfResult "The KMDF notice or licence could not be published. $KmdfPlaceOutput"
  rollback:
    StrCpy $R0 $KmdfResult
    StrCpy $KmdfMsRollback 1
    Call KmdfRemove
    StrCpy $KmdfMsRollback 0
  rollback_result:
    ; The rollback's outcome, as its own entry in the setup log.
    StrCmp $KmdfResult "" 0 rollback_failed
      ; Only that it ended: what it removed or left is in the entries above.
      Push "KMDF: rollback completed."
      Call AppendSetupLog
      StrCpy $KmdfResult $R0
      Goto cleanup
  rollback_failed:
    StrCmp $KmdfResult "1" 0 rollback_kept
      Push "KMDF: the rollback failed; the records are kept for Setup /REMOVE-KMDF."
      Call AppendSetupLog
      StrCpy $KmdfResult "$R0 Retry removal with Setup /REMOVE-KMDF; if an interrupted HOSTCTL kmdf extract is pending, run HOSTCTL kmdf extract to finish it first."
      Goto cleanup
  rollback_kept:
    Push "KMDF: the rollback kept files, with their records: $KmdfResult"
    Call AppendSetupLog
    StrCpy $KmdfResult "$R0 $KmdfResult"
  cleanup:
  Delete "$PLUGINSDIR\WdfCoInstaller01009.dll"
  Call KmdfUnstage
  ; The result, the rollback's included, as its own entry in the setup log.
  StrCmp $KmdfResult "" +3
    Push "KMDF: $KmdfResult"
    Call AppendSetupLog
  SetOutPath "$INSTDIR"
  done:
FunctionEnd

; An earlier build of this Setup recorded only the size of a file it placed.
; A size proves nothing about the file now at the path: it is left in place
; and the claim dropped.
!macro KmdfLegacy path flag
  ReadRegStr $1 HKLM "${ARP}" "${flag}"
  StrCmp $1 "" +3
    DetailPrint "KMDF: $INSTDIR\${path} was recorded by its size only; it was left in place."
    DeleteRegValue HKLM "${ARP}" "${flag}"
!macroend

; A removal by Setup records the decision first (record 0180): 2 over a route that is
; installed, so that no later run takes the own route for an earlier kit's
; pair again. The uninstaller's settles the pair itself (un.KmdfLegacyFirst).
!macro KmdfRemoveMarkun.
!macroend
!macro KmdfRemoveMark
!ifdef KMDF_OWN_9X
  ${If} $Kmdf98Record == "installed"
  ${OrIf} $Kmdf98Record == "pending"
    Push 2
    Call KmdfLegacyMark
    ${If} $0 != ""
      StrCpy $KmdfResult $0
      Return
    ${EndIf}
  ${EndIf}
!endif
!macroend

; One removal for Setup's rollback, the maintenance run and the uninstaller;
; $KmdfResult is "" when nothing is left of what Setup placed, "1" for a
; failure, or a specific refusal message, with every record kept for a retry.
!macro KmdfRemoveFunction prefix
Function ${prefix}KmdfRemove
  StrCpy $KmdfResult ""
  ; The 98-family record has its own removal and never stages WKWDFX.
  Call ${prefix}Kmdf98ReadRecord
  StrCmp $KmdfResult "" +2
    Return
  ${If} $Kmdf98Record != ""
    !insertmacro KmdfRemoveMark${prefix}
    Call ${prefix}Kmdf98Remove
    Return
  ${EndIf}
  StrCpy $R8 0
  ReadRegStr $R5 HKLM "${ARP}" "KmdfVersion"
  ReadRegStr $R6 HKLM "${ARP}" "KmdfSetupPending"
  ReadRegStr $R7 HKLM "${ARP}" "KmdfHelperWritten"
  ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
  ${If} $KmdfOwnRecord != ""
  ${AndIf} $KmdfMsRollback != 1
    ${If} $KmdfStage == ""
      StrCpy $R8 1
      Call ${prefix}KmdfStage
      StrCmp $KmdfResult "" 0 fail
    ${EndIf}
    Call ${prefix}KmdfNextReport
    !insertmacro KmdfHelper '/SETUP remove /SOURCE=own /DEST="$INSTDIR" "/LOG=$KmdfReport"'
    IfErrors fail
    Call ${prefix}KmdfReadLog
    StrCpy $R9 $KmdfPlaceOutput
    ${If} $0 == ${KMDF_GUARD_CODE}
      ; Nothing changed: KmdfOwnSetup stays as it was.
      StrCpy $KmdfResult "${KMDF_GUARD}"
      Goto done
    ${EndIf}
    ${If} $0 == ${KMDF_LOCKED_CODE}
      !insertmacro KmdfRestartReport restart fail
      restart:
      StrCpy $KmdfResult "${KMDF_RESTART}"
      Goto done
    ${EndIf}
    StrCmp $0 ${KMDF_RECOVER_CODE} recover
    ${If} $0 == ${KMDF_OWNERSHIP_REFUSED}
      ; The record is written before the helper installs, so another kit's
      ; framework can stand behind it. The removal refuses a ledger newer than
      ; the helper the same way; the helper's status (which reads only) names
      ; another owner only for another kit folder's ledger or a registration no
      ; ledger records. Then only the record goes: nothing here is on record as
      ; this kit's.
      Call ${prefix}KmdfNextReport
      !insertmacro KmdfHelper '/SETUP status /SOURCE=own /DEST="$INSTDIR" "/LOG=$KmdfReport"'
      IfErrors fail
      Call ${prefix}KmdfReadLog
      StrCmp $0 ${KMDF_OWNERSHIP_REFUSED} 0 fail
      StrCpy $0 0
    ${EndIf}
    StrCmp $0 0 0 fail
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "KmdfOwnSetup"
    IfErrors fail
    StrCpy $KmdfOwnRecord ""
  ${EndIf}
  StrCmp "$R5$R6$R7" "" 0 have_record
    !insertmacro KmdfLegacy "KMDF-NOTICE.TXT" "KmdfNoticeWritten"
    !insertmacro KmdfLegacy "WDF-LICENSE.RTF" "KmdfLicenseWritten"
    Goto done
  have_record:
  StrCmp $R5 "own" drop_record
  StrCmp $KmdfStage "" 0 staged
    StrCpy $R8 1
    Call ${prefix}KmdfStage
    StrCmp $KmdfResult "" staged
      DetailPrint "KMDF: $KmdfResult"
      Goto fail
  staged:
  StrCmp $R5 "cleanup" clean_files
  StrCmp $KmdfRemoveForeign 1 clean_files
  ; WKWDFX removes its protected NT loader metadata in the pair transaction.
  !insertmacro KmdfHelper 'remove /OWNER=${KMDF_OWNER} /DEST="$INSTDIR\KMDF"'
  IfErrors fail
  ; Another owner's record or pending transaction proves that Setup's own
  ; framework is not live: only Setup's own files and record go.
  StrCmp $0 ${KMDF_OWNERSHIP_REFUSED} clean_files
  StrCmp $0 ${KMDF_REPAIR_CODE} 0 +2
  StrCmp $R5 "" clean_files repair_required
  StrCmp $0 0 0 fail
  Goto clean_files
  repair_required:
    StrCpy $KmdfResult "The NT KMDF registration has no protected ownership record. Remove the foreign registration through its owning product, or have an administrator resolve an orphaned registration. Use WKWDFX install to repair a matching registration."
    Goto done
  clean_files:
  ClearErrors
  WriteRegStr HKLM "${ARP}" "KmdfVersion" "cleanup"
  IfErrors fail
  !insertmacro KmdfLegacy "KMDF-NOTICE.TXT" "KmdfNoticeWritten"
  !insertmacro KmdfLegacy "WDF-LICENSE.RTF" "KmdfLicenseWritten"
  !insertmacro KmdfLegacy "HOST\WKWDFX.EXE" "KmdfHelperWritten"
  ; Its report names each file kept and why: Setup shows it and logs it.
  Call ${prefix}KmdfEnterRoot
  IfErrors fail
  Call ${prefix}KmdfNextReport
  StrCpy $0 "error"
  ClearErrors
  ExecWait '"$KmdfStage\WKWDFX.EXE" /SETUP cleanup "/ROOT=$INSTDIR" "/LOG=$KmdfReport"' $0
  ${If} ${Errors}
    Push "KMDF: the KMDF helper could not be started."
    Call ${prefix}AppendSetupLog
    Goto fail
  ${EndIf}
  ${If} $0 == ${KMDF_REPORT_CODE}
    Push "KMDF: the KMDF helper could not make its report file and did nothing."
    Call ${prefix}AppendSetupLog
    Goto fail
  ${EndIf}
  Call ${prefix}KmdfReadLog
  StrCpy $R9 $KmdfPlaceOutput
  StrCmp $0 ${KMDF_LOCKED_CODE} locked
  StrCmp $0 ${KMDF_RECOVER_CODE} recover
  StrCmp $0 0 0 fail
  Goto drop_record
  recover:
    StrCpy $KmdfResult "${KMDF_RECOVER} $R9"
    DetailPrint "$KmdfResult"
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
    MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
    Goto done
  locked:
    StrCpy $KmdfResult "${KMDF_LOCKED} $R9"
    DetailPrint "$KmdfResult"
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
    MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
    Goto done
  drop_record:
    DeleteRegValue HKLM "${ARP}" "KmdfSetupPending"
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "KmdfVersion"
    IfErrors fail
    Goto done
  fail:
    StrCpy $KmdfResult "1"
  done:
  ; Own installs use KmdfOwnSetup alone. Remove the transient trust record
  ; on that path too, including when a previous attempt dropped the claim.
  ${If} $KmdfResult == ""
  ${AndIf} $KmdfOwnRecord == ""
    ReadRegStr $1 HKLM "${ARP}" "KmdfTrustWarning"
    ${If} $1 != ""
      ClearErrors
      DeleteRegValue HKLM "${ARP}" "KmdfTrustWarning"
      ${If} ${Errors}
        StrCpy $KmdfResult "1"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  StrCmp $R8 1 0 +2
    Call ${prefix}KmdfUnstage
FunctionEnd
!macroend
!insertmacro KmdfRemoveFunction ""
!insertmacro KmdfRemoveFunction "un."
