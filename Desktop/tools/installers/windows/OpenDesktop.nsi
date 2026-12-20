Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID zlib

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"
!include "Win\COM.nsh"

!define PRODUCT "Open Desktop"
!define PUBLISHER "Open Desktop contributors"
!define INSTALL_ROOT "$LOCALAPPDATA\Open Desktop\Application"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Open Desktop"
!define BROWSER "$INSTDIR\Browser\chrome.exe"
!define LINK "$INSTDIR\Open Desktop.lnk"
!define START_LINK "$SMPROGRAMS\Open Desktop.lnk"
!define DESKTOP_LINK "$DESKTOP\Open Desktop.lnk"

Name "${PRODUCT}"
BrandingText "${PRODUCT} ${VERSION}"
OutFile "${OUTPUT}"
InstallDir "${INSTALL_ROOT}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "FileDescription" "${PRODUCT} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright ${PUBLISHER}"

Var Disposable
Var BrowserProfile
Var Upgrade
Var Stage
Var Relative
Var StartCreated
Var LinkMatches
!define PROFILE_ARGS '--user-data-dir="$BrowserProfile" --no-default-browser-check'

!define MUI_ICON "OpenDesktop.ico"
!define MUI_UNICON "OpenDesktop.ico"
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_RIGHT
!define MUI_HEADERIMAGE_BITMAP "header.bmp"
!define MUI_WELCOMEFINISHPAGE_BITMAP "welcome.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "welcome.bmp"

!define MUI_WELCOMEPAGE_TITLE "Welcome to Open Desktop"
!define MUI_WELCOMEPAGE_TEXT "Install Open Desktop for your Windows account.$\r$\n$\r$\nYour bookmarks, passwords and settings stay in a separate profile. Setup keeps your current default browser.$\r$\n$\r$\nSelect Install to begin."
!define MUI_PAGE_CUSTOMFUNCTION_SHOW WelcomeOptions
!insertmacro MUI_PAGE_WELCOME
!define MUI_PAGE_HEADER_TEXT "Installing Open Desktop"
!define MUI_PAGE_HEADER_SUBTEXT "Copying your browser and its language files."
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Open Desktop is ready"
!define MUI_FINISHPAGE_TEXT "You can launch Open Desktop from the Start menu whenever you like."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Launch Open Desktop"
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchBrowser
!define MUI_FINISHPAGE_SHOWREADME
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Create a desktop shortcut"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION AddDesktopShortcut
!define MUI_PAGE_CUSTOMFUNCTION_SHOW FinishOptions
!insertmacro MUI_PAGE_FINISH

!define MUI_PAGE_HEADER_TEXT "Remove Open Desktop?"
!define MUI_PAGE_HEADER_SUBTEXT "Close Open Desktop before you continue."
!define MUI_UNCONFIRMPAGE_TEXT_TOP "This removes the app and its shortcuts. Your profile, including bookmarks, passwords and settings, stays on this computer."
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "Open Desktop was removed"
!define MUI_FINISHPAGE_TEXT "Your browser profile is still on this computer. You can close Setup now."
!insertmacro MUI_UNPAGE_FINISH
!insertmacro MUI_LANGUAGE "English"

; Serialize changes to the application and its shortcuts in this session.
!macro LockSetup
  System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Local\OpenDesktopSetup") p.r0 ?e'
  Pop $1
  ${If} $0 P= 0
  ${OrIf} $1 == 183
    MessageBox MB_OK|MB_ICONSTOP "Another Open Desktop setup is running. Try again when it finishes." /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}
!macroend

Function .onInit
  !insertmacro LockSetup
  ${IfNot} ${IsNativeAMD64}
    MessageBox MB_OK|MB_ICONSTOP "Open Desktop requires x64 Windows." /SD IDOK
    SetErrorLevel 1
    Abort
  ${EndIf}

  SetShellVarContext current
  SetRegView 64
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} "$0" "/NOINTEGRATION" $1
  ${If} ${Errors}
    StrCmp "$INSTDIR" "${INSTALL_ROOT}" 0 refused
    StrCpy $BrowserProfile "$LOCALAPPDATA\Open Desktop\User Data"
    ; The original uninstaller can leave a dangling Start shortcut behind.
    ; Check the stored target without resolving it or launching the browser.
    ${If} ${FileExists} "${START_LINK}"
      Push "${START_LINK}"
      Call CheckShortcut
      StrCmp $LinkMatches 1 0 shortcut_conflict
    ${EndIf}
    ClearErrors
    EnumRegValue $0 HKCU "${UNINSTALL_KEY}" 0
    ${IfNot} ${Errors}
      ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
      StrCmp $0 $INSTDIR 0 refused
      ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "DisplayName"
      StrCmp $0 "${PRODUCT}" 0 refused
    ${EndIf}
  ${Else}
    StrCmp "$INSTDIR" "${INSTALL_ROOT}" refused
    StrCpy $Disposable 1
    StrCpy $BrowserProfile "$INSTDIR\User Data"
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR"
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i.r0'
    IntOp $0 $0 & 0x400
    StrCmp $0 0 0 refused
    IfFileExists "$INSTDIR\Uninstall.exe" 0 refused
    IfFileExists "$INSTDIR\Browser\chrome.dll" 0 refused
    IfFileExists "$INSTDIR\Browser\open-agent.exe" 0 refused
    IfFileExists "${BROWSER}" 0 refused
    Push "${LINK}"
    Call CheckShortcut
    StrCmp $LinkMatches 1 0 refused
    StrCpy $Upgrade 1
  ${EndIf}
  Return

  shortcut_conflict:
    MessageBox MB_OK|MB_ICONSTOP "A different shortcut already uses the name Open Desktop in Start. Rename that shortcut and run Setup again." /SD IDOK
    SetErrorLevel 1
    Abort
  refused:
    MessageBox MB_OK|MB_ICONSTOP "Setup cannot identify an Open Desktop installation at $INSTDIR. Check the folder and the Installed apps entry before trying again." /SD IDOK
    SetErrorLevel 1
    Abort
FunctionEnd

Function WelcomeOptions
  ${If} $Upgrade == 1
    SendMessage $mui.WelcomePage.Title ${WM_SETTEXT} 0 "STR:Update Open Desktop"
    SendMessage $mui.WelcomePage.Text ${WM_SETTEXT} 0 "STR:Close Open Desktop and its command-line tools before continuing.$\r$\n$\r$\nSetup will replace the app files and keep your bookmarks, passwords, settings and shortcuts."
    GetDlgItem $0 $HWNDPARENT 1
    SendMessage $0 ${WM_SETTEXT} 0 "STR:Update"
  ${EndIf}
FunctionEnd

Function FinishOptions
  ${If} $Disposable == 1
    SendMessage $mui.FinishPage.Text ${WM_SETTEXT} 0 "STR:Use Open Desktop.lnk in the installation folder to launch this copy."
    SendMessage $mui.FinishPage.Run ${BM_SETCHECK} ${BST_UNCHECKED} 0
    ShowWindow $mui.FinishPage.ShowReadme ${SW_HIDE}
  ${ElseIf} ${FileExists} "${DESKTOP_LINK}"
    EnableWindow $mui.FinishPage.ShowReadme 0
  ${EndIf}
FunctionEnd

Function LaunchBrowser
  SetOutPath "$INSTDIR\Browser"
  ExecShell "open" "${LINK}"
  IfErrors 0 +2
  MessageBox MB_OK|MB_ICONEXCLAMATION "Could not launch Open Desktop. Try the shortcut in $INSTDIR."
FunctionEnd

Function AddDesktopShortcut
  ${If} $Disposable != 1
    System::Call 'kernel32::CopyFileW(w "${LINK}", w "${DESKTOP_LINK}", i 1) i.r0'
    ${If} $0 == 0
      MessageBox MB_OK|MB_ICONEXCLAMATION "Could not add the desktop shortcut. You can launch Open Desktop from Start."
    ${Else}
      WriteRegDWORD HKCU "${UNINSTALL_KEY}" "DesktopShortcut" 1
    ${EndIf}
  ${EndIf}
FunctionEnd

!macro ShortcutCheck Prefix
Function ${Prefix}CheckShortcut
  StrCpy $LinkMatches 0
  Pop $3
  IfFileExists "$3" 0 done
  !insertmacro ComHlpr_CreateInProcInstance ${CLSID_ShellLink} ${IID_IShellLink} r0 ""
  ${If} $0 P<> 0
    ${IUnknown::QueryInterface} $0 '("${IID_IPersistFile}",.r1)'
    ${If} $1 P<> 0
      ${IPersistFile::Load} $1 '("$3",0).r2'
      ${IUnknown::Release} $1 ""
      ${If} $2 == 0
        ${IShellLink::GetPath} $0 '(.r4,${NSIS_MAX_STRLEN},0,4).r2'
        ${If} $2 == 0
        ${AndIf} $4 == "${BROWSER}"
          ${IShellLink::GetArguments} $0 '(.r5,${NSIS_MAX_STRLEN}).r2'
          ${If} $2 == 0
          ${AndIf} $5 == '${PROFILE_ARGS}'
            StrCpy $LinkMatches 1
          ${EndIf}
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${IUnknown::Release} $0 ""
  ${EndIf}
  done:
FunctionEnd

!macroend
!insertmacro ShortcutCheck ""
!insertmacro ShortcutCheck "un."

Function un.RemoveShortcut
  Call un.CheckShortcut
  ${If} $LinkMatches == 1
    Delete "$3"
  ${EndIf}
FunctionEnd

; A loaded executable image denies write access. Check before removing any
; files, including language packs that a running browser may still need.
!macro CheckClosed File Failure
  ${If} ${FileExists} "$INSTDIR\Browser\${File}"
    System::Call 'kernel32::CreateFileW(w "$INSTDIR\Browser\${File}", i 0x40000000, i 7, p 0, i 3, i 0, p 0) p.r0'
    StrCmp $0 -1 ${Failure}
    System::Call 'kernel32::CloseHandle(p r0)'
  ${EndIf}
!macroend

; Parents precede children in the generated lists. Refuse junctions before
; touching files below them, including during removal.
!macro CheckDirectory Path Failure
  ${If} ${FileExists} "$INSTDIR\${Path}"
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\${Path}") i.r0'
    IntOp $0 $0 & 0x410
    StrCmp $0 16 0 ${Failure}
  ${EndIf}
!macroend

!macro PrepareDirectory Path
  !insertmacro CheckDirectory "${Path}" rollback
  CreateDirectory "$Stage\old\${Path}"
  CreateDirectory "$INSTDIR\${Path}"
  IfErrors rollback
!macroend

; Keep a stack of the files moved by this run. Only the generated payload
; list and Uninstall.exe participate. Never move a profile or an extra file.
Function ReplaceFile
  Pop $Relative
  ClearErrors
  ${If} ${FileExists} "$INSTDIR\$Relative"
    ; A directory in place of a file must never enter recursive cleanup.
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\$Relative") i.r0'
    IntOp $0 $0 & 0x410
    StrCmp $0 0 0 failed
    Rename "$INSTDIR\$Relative" "$Stage\old\$Relative"
    IfErrors failed
  ${EndIf}
  Push "$Relative"
  Rename "$Stage\new\$Relative" "$INSTDIR\$Relative"
  Return
  failed:
    ; IfErrors consumes the error flag. Propagate it back to the caller.
    SetErrors
FunctionEnd

Section "Open Desktop"
  ${If} $Upgrade == 1
    !insertmacro CheckClosed "chrome.exe" in_use
    !insertmacro CheckClosed "chrome.dll" in_use
    !insertmacro CheckClosed "open-agent.exe" in_use
  ${Else}
    ${GetParent} "$INSTDIR" $0
    CreateDirectory "$0"
    System::Call 'kernel32::CreateDirectoryW(w "$INSTDIR", p 0) i.r0'
    ${If} $0 == 0
      SetErrorLevel 1
      Abort "Setup could not create a new installation directory."
    ${EndIf}
  ${EndIf}
  ; Stay on the same volume for renames. Only clean a directory we created.
  ClearErrors
  GetTempFileName $Stage "$INSTDIR"
  IfErrors stage_failed
  Delete "$Stage"
  System::Call 'kernel32::CreateDirectoryW(w "$Stage", p 0) i.r0'
  StrCmp $0 0 stage_failed
  Push ""
  SetOutPath "$Stage\new"
  WriteUninstaller "$Stage\new\Uninstall.exe"
  IfErrors rollback
  !include "InstallPayload.nsh"

  SetOutPath "$INSTDIR"
  !include "ReplacePayload.nsh"
  Push "Uninstall.exe"
  Call ReplaceFile
  IfErrors rollback

  SetOutPath "$INSTDIR\Browser"
  ${If} $Upgrade != 1
    CreateShortcut "${LINK}" "${BROWSER}" '${PROFILE_ARGS}' "${BROWSER}" 0 SW_SHOWNORMAL "" "Open Desktop"
    IfErrors rollback
    Push "Open Desktop.lnk"
  ${EndIf}

  ${If} $Disposable != 1
    ${IfNot} ${FileExists} "${START_LINK}"
      System::Call 'kernel32::CopyFileW(w "${LINK}", w "${START_LINK}", i 1) i.r0'
      StrCmp $0 0 rollback
      StrCpy $StartCreated 1
    ${EndIf}
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    IfErrors rollback
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${PUBLISHER}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" '"${BROWSER}",0'
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" ${SIZE_KIB}
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
    IfErrors rollback
  ${EndIf}
  discard:
    Pop $Relative
    StrCmp $Relative "" 0 discard
    RMDir /r "$Stage"
    Goto installed

  rollback:
    SetOutPath "$TEMP"
    ${If} $StartCreated == 1
      Delete "${START_LINK}"
    ${EndIf}
    StrCpy $0 0
    restore:
      Pop $Relative
      StrCmp $Relative "" restored
      ClearErrors
      IfFileExists "$Stage\new\$Relative" +2
      Delete "$INSTDIR\$Relative"
      ${If} ${FileExists} "$Stage\old\$Relative"
        Rename "$Stage\old\$Relative" "$INSTDIR\$Relative"
      ${EndIf}
      IfErrors 0 restore
      StrCpy $0 1
      Goto restore
    restored:
    SetErrorLevel 1
    ${If} $0 == 1
      Abort "Setup could not restore all files. The backups are in $Stage\old."
    ${EndIf}
    RMDir /r "$Stage"
    ${If} $Upgrade != 1
      !include "RemoveEmptyDirs.nsh"
      RMDir "$INSTDIR"
    ${EndIf}
    Abort "Setup could not finish. Close Open Desktop, check your free disk space and try again."

  stage_failed:
    ${If} $Upgrade != 1
      RMDir "$INSTDIR"
    ${EndIf}
    SetErrorLevel 1
    Abort "Setup could not create a temporary folder in $INSTDIR."
  in_use:
    SetErrorLevel 1
    Abort "Close Open Desktop and its command-line tools, then run Setup again."
  installed:
SectionEnd

Section "Uninstall"
  !insertmacro LockSetup
  SetShellVarContext current
  SetRegView 64
  ${If} $INSTDIR == "${INSTALL_ROOT}"
    StrCpy $BrowserProfile "$LOCALAPPDATA\Open Desktop\User Data"
  ${Else}
    StrCpy $BrowserProfile "$INSTDIR\User Data"
  ${EndIf}
  SetOutPath "$TEMP"
  !include "CheckDirs.nsh"
  !insertmacro CheckClosed "chrome.exe" uninstall_failed
  !insertmacro CheckClosed "chrome.dll" uninstall_failed
  !insertmacro CheckClosed "open-agent.exe" uninstall_failed
  ClearErrors
  !include "RemovePayload.nsh"

  Push "${LINK}"
  Call un.RemoveShortcut
  IfErrors uninstall_failed

  ${If} $INSTDIR == "${INSTALL_ROOT}"
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $0 == $INSTDIR
      ReadRegDWORD $0 HKCU "${UNINSTALL_KEY}" "DesktopShortcut"
      ClearErrors
      ${If} $0 == 1
        Push "${DESKTOP_LINK}"
        Call un.RemoveShortcut
        IfErrors uninstall_failed
      ${EndIf}
      Push "${START_LINK}"
      Call un.RemoveShortcut
      IfErrors uninstall_failed
      DeleteRegKey HKCU "${UNINSTALL_KEY}"
      IfErrors uninstall_failed
    ${EndIf}
  ${EndIf}
  ClearErrors
  Delete "$INSTDIR\Uninstall.exe"
  IfErrors uninstall_failed
  RMDir "$INSTDIR"
  Goto uninstalled

  uninstall_failed:
    SetErrorLevel 1
    Abort "Open Desktop could not remove an installed file. Close Open Desktop and try again."
  uninstalled:
SectionEnd
