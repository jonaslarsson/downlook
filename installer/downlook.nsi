; Built by tools\make-release.ps1, which passes VERSION, EXE and OUT.
;
; Installs for the current user, or for all users in Program Files.
; Command line: /S (silent), /ALLUSERS (needs administrator rights), /D=folder (last)
Unicode true
ManifestDPIAware true
!include MUI2.nsh
!include LogicLib.nsh
!include FileFunc.nsh
!include nsDialogs.nsh
!include x64.nsh

!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\Downlook"

Name "Downlook"
OutFile "${OUT}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "Downlook"
VIAddVersionKey FileDescription "Downlook installer"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey ProductVersion "${VERSION}"
VIAddVersionKey LegalCopyright "Copyright (c) 2026 Jonas Larsson"

Var AllUsers      ; "1" or "0"
Var ChosenOnCommandLine
Var RadioMe
Var RadioAll

!define MUI_ICON "..\src\app.ico"
!define MUI_UNICON "..\src\app.ico"
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION OpenDownlook
!define MUI_FINISHPAGE_RUN_TEXT "Open Downlook to make it the default for .md files"
Page custom ModePage ModePageLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Sets where files, shortcuts and registry values go (SHCTX follows the shell context)
!macro ApplyMode
  SetRegView 64
  ${If} $AllUsers == "1"
    SetShellVarContext all
  ${Else}
    SetShellVarContext current
  ${EndIf}
!macroend

; Sets $0 to "1" when running with administrator rights
!macro IsAdmin
  UserInfo::GetAccountType
  Pop $0
  ${If} $0 == "Admin"
    StrCpy $0 "1"
  ${Else}
    StrCpy $0 "0"
  ${EndIf}
!macroend

; A running program cannot be replaced or deleted
!macro WaitUntilClosed
  retry:
  StrCpy $1 0
  again:
  IfFileExists "$INSTDIR\Downlook.exe" 0 closed
  ClearErrors
  FileOpen $0 "$INSTDIR\Downlook.exe" a
  IfErrors 0 free
  ; It may just be closing, so wait up to 5 seconds before asking
  Sleep 500
  IntOp $1 $1 + 1
  IntCmp $1 10 0 again 0
  MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Please close all Downlook windows, then click Retry." /SD IDCANCEL IDRETRY retry
  SetErrorLevel 2
  Quit
  free:
  FileClose $0
  closed:
!macroend

; Uses the folder of an earlier installation, or the usual one
Function SetDefaultFolder
  ReadRegStr $INSTDIR SHCTX "${UNINST}" "InstallLocation"
  ${If} $INSTDIR == ""
    ${If} $AllUsers == "1"
      StrCpy $INSTDIR "$PROGRAMFILES64\Downlook"
    ${Else}
      StrCpy $INSTDIR "$LOCALAPPDATA\Programs\Downlook"
    ${EndIf}
  ${EndIf}
FunctionEnd

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Downlook needs 64-bit Windows." /SD IDOK
    SetErrorLevel 4
    Quit
  ${EndIf}
  StrCpy $AllUsers "0"
  StrCpy $ChosenOnCommandLine "0"
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/ALLUSERS" $R1
  ${IfNot} ${Errors}
    StrCpy $AllUsers "1"
    StrCpy $ChosenOnCommandLine "1"
    !insertmacro IsAdmin
    ${If} $0 != "1"
      MessageBox MB_ICONSTOP "Installing for all users needs administrator rights." /SD IDOK
      SetErrorLevel 3
      Quit
    ${EndIf}
  ${Else}
    ; Suggest the same choice as last time
    ${IfNot} ${Silent}
      SetRegView 64
      ReadRegStr $R2 HKLM "${UNINST}" "InstallLocation"
      ReadRegStr $R3 HKCU "${UNINST}" "InstallLocation"
      ${If} $R2 != ""
      ${AndIf} $R3 == ""
        StrCpy $AllUsers "1"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  !insertmacro ApplyMode
  ${If} $INSTDIR == ""   ; not set with /D
    Call SetDefaultFolder
  ${EndIf}
FunctionEnd

Function ModePage
  ${If} $ChosenOnCommandLine == "1"
    Abort   ; already chosen
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "Choose Users" "Who should be able to use Downlook on this computer?"
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateRadioButton} 0 10u 100% 12u "Install just for &me"
  Pop $RadioMe
  ${NSD_CreateLabel} 12u 24u 95% 12u "No administrator rights needed."
  Pop $0
  ${NSD_CreateRadioButton} 0 46u 100% 12u "Install for &all users"
  Pop $RadioAll
  ${NSD_CreateLabel} 12u 60u 95% 12u "Installs in Program Files. Windows will ask for permission."
  Pop $0
  ${If} $AllUsers == "1"
    ${NSD_Check} $RadioAll
    ${NSD_SetFocus} $RadioAll
  ${Else}
    ${NSD_Check} $RadioMe
    ${NSD_SetFocus} $RadioMe
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function ModePageLeave
  ${NSD_GetState} $RadioAll $0
  StrCpy $AllUsers "0"
  ${If} $0 == ${BST_CHECKED}
    StrCpy $AllUsers "1"
    !insertmacro IsAdmin
    ${If} $0 != "1"
      ; Start again with administrator rights
      ClearErrors
      ExecShell "runas" "$EXEPATH" "/ALLUSERS"
      ${If} ${Errors}
        Abort   ; permission was not given: stay on this page
      ${EndIf}
      Quit
    ${EndIf}
  ${EndIf}
  !insertmacro ApplyMode
  Call SetDefaultFolder
FunctionEnd

; Through Explorer, so that Downlook does not get administrator rights
Function OpenDownlook
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\Downlook.exe"'
FunctionEnd

Section
  !insertmacro ApplyMode
  !insertmacro WaitUntilClosed
  SetOutPath "$INSTDIR"
  ClearErrors
  File "/oname=Downlook.exe" "${EXE}"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "Downlook could not be copied to $INSTDIR." /SD IDOK
    SetErrorLevel 2
    Quit
  ${EndIf}
  CreateShortcut "$SMPROGRAMS\Downlook.lnk" "$INSTDIR\Downlook.exe"
  WriteRegStr SHCTX "${UNINST}" "DisplayName" "Downlook"
  WriteRegStr SHCTX "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr SHCTX "${UNINST}" "DisplayIcon" "$INSTDIR\Downlook.exe"
  WriteRegStr SHCTX "${UNINST}" "Publisher" "Jonas Larsson"
  WriteRegStr SHCTX "${UNINST}" "URLInfoAbout" "https://github.com/jonaslarsson/downlook"
  WriteRegStr SHCTX "${UNINST}" "InstallLocation" "$INSTDIR"
  WriteRegStr SHCTX "${UNINST}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr SHCTX "${UNINST}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD SHCTX "${UNINST}" "EstimatedSize" 6700
  WriteRegDWORD SHCTX "${UNINST}" "NoModify" 1
  WriteRegDWORD SHCTX "${UNINST}" "NoRepair" 1
  ${If} $AllUsers == "1"
    ExecWait '"$INSTDIR\Downlook.exe" --register-all'
  ${Else}
    ExecWait '"$INSTDIR\Downlook.exe" --register'
  ${EndIf}
SectionEnd

Function un.onInit
  SetRegView 64
  StrCpy $AllUsers "0"
  ReadRegStr $R2 HKLM "${UNINST}" "InstallLocation"
  ${If} $R2 == $INSTDIR
    StrCpy $AllUsers "1"
    !insertmacro IsAdmin
    ${If} $0 != "1"
      ${If} ${Silent}
        ExecShell "runas" "$INSTDIR\Uninstall.exe" "/S"
      ${Else}
        ExecShell "runas" "$INSTDIR\Uninstall.exe"
      ${EndIf}
      Quit
    ${EndIf}
  ${EndIf}
FunctionEnd

Section Uninstall
  !insertmacro ApplyMode
  !insertmacro WaitUntilClosed
  ${If} $AllUsers == "1"
    ExecWait '"$INSTDIR\Downlook.exe" --unregister-all'
  ${Else}
    ExecWait '"$INSTDIR\Downlook.exe" --unregister'
  ${EndIf}
  Delete "$INSTDIR\Downlook.exe"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Downlook.lnk"
  DeleteRegKey SHCTX "${UNINST}"
  DeleteRegKey /ifempty SHCTX "Software\Downlook"
  ; This user's window position and browser cache
  SetShellVarContext current
  DeleteRegValue HKCU "Software\Downlook" "Window"
  DeleteRegValue HKCU "Software\Downlook" "ShowIndex"
  DeleteRegKey /ifempty HKCU "Software\Downlook"
  RMDir /r "$LOCALAPPDATA\Downlook"
SectionEnd
