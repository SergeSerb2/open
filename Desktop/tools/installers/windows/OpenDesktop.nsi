Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID zlib

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"

!define PRODUCT "Open Desktop"
!define INSTALL_ROOT "$LOCALAPPDATA\Open Desktop\Application"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Open Desktop"

Name "${PRODUCT}"
BrandingText "${PRODUCT}"
OutFile "${OUTPUT}"
InstallDir "${INSTALL_ROOT}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${PRODUCT}"
VIAddVersionKey "FileDescription" "${PRODUCT} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Copyright Open Desktop contributors"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var Disposable
Var BrowserProfile

Function .onInit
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
    ${If} $INSTDIR != "${INSTALL_ROOT}"
      Goto refused
    ${EndIf}
    ClearErrors
    EnumRegValue $0 HKCU "${UNINSTALL_KEY}" 0
    ${IfNot} ${Errors}
      Goto refused
    ${EndIf}
    IfFileExists "$SMPROGRAMS\${PRODUCT}.lnk" refused
    StrCpy $BrowserProfile "$LOCALAPPDATA\Open Desktop\User Data"
  ${Else}
    StrCmp "$INSTDIR" "${INSTALL_ROOT}" refused
    StrCpy $Disposable 1
    StrCpy $BrowserProfile "$INSTDIR\User Data"
  ${EndIf}
  IfFileExists "$INSTDIR" refused
  IfFileExists "$INSTDIR\." refused
  Return

  refused:
    MessageBox MB_OK|MB_ICONSTOP "Choose a new disposable destination, or uninstall the existing Open Desktop before installing again." /SD IDOK
    SetErrorLevel 1
    Abort
FunctionEnd

Section "Open Desktop"
  ${GetParent} "$INSTDIR" $0
  CreateDirectory "$0"
  System::Call 'kernel32::CreateDirectoryW(w "$INSTDIR", p 0) i.r0'
  ${If} $0 == 0
    SetErrorLevel 1
    Abort "Setup could not create a new installation directory."
  ${EndIf}
  SetOutPath "$INSTDIR"
  ClearErrors
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  IfErrors install_failed

  !include "InstallPayload.nsh"
  IfErrors install_failed

  SetOutPath "$INSTDIR\Browser"
  ClearErrors
  CreateShortcut "$INSTDIR\${PRODUCT}.lnk" "$INSTDIR\Browser\chrome.exe" '--user-data-dir="$BrowserProfile" --no-default-browser-check'
  IfErrors install_failed

  ${If} $Disposable != 1
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    IfErrors install_failed
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\Browser\chrome.exe"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
    CopyFiles /SILENT "$INSTDIR\${PRODUCT}.lnk" "$SMPROGRAMS"
    IfErrors install_failed
  ${EndIf}
  Goto installed

  install_failed:
    SetErrorLevel 1
    Abort "Setup could not finish. Run Uninstall.exe in the installation directory if Setup created it."
  installed:
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  SetRegView 64
  SetOutPath "$TEMP"
  ClearErrors
  !include "RemovePayload.nsh"

  Delete "$INSTDIR\${PRODUCT}.lnk"
  IfErrors uninstall_failed

  ${If} $INSTDIR == "${INSTALL_ROOT}"
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $0 == $INSTDIR
      ClearErrors
      Delete "$SMPROGRAMS\${PRODUCT}.lnk"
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
