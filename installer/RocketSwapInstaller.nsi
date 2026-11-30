Unicode true
RequestExecutionLevel admin
ManifestDPIAware true
SetCompressor /SOLID lzma
SetCompressorDictSize 64

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef PAYLOAD
  !error "Build with /DPAYLOAD=<staging directory>"
!endif
!ifndef OUTPUT
  !define OUTPUT "RocketSwap-Setup-2.4.0.exe"
!endif
!ifndef VERSION
  !define VERSION "2.4.0"
!endif
!ifndef FILE_VERSION
  !define FILE_VERSION "2.4.0.0"
!endif
!ifndef BRAND_ICON
  !error "Build with /DBRAND_ICON=<app.ico>"
!endif

Name "RocketSwap"
Caption "RocketSwap Setup"
OutFile "${OUTPUT}"
InstallDir "$PROGRAMFILES64\RocketSwap"
InstallDirRegKey HKLM "Software\RocketSwap" "InstallLocation"
BrandingText "RocketSwap Setup"
Icon "${BRAND_ICON}"
UninstallIcon "${BRAND_ICON}"
ShowInstDetails nevershow
ShowUninstDetails nevershow

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey /LANG=1033 "ProductName" "RocketSwap"
VIAddVersionKey /LANG=1033 "FileDescription" "RocketSwap Installer"
VIAddVersionKey /LANG=1033 "CompanyName" "RocketSwap"
VIAddVersionKey /LANG=1033 "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=1033 "LegalCopyright" "Copyright RocketSwap"

!define MUI_ABORTWARNING
!define MUI_ICON "${BRAND_ICON}"
!define MUI_UNICON "${BRAND_ICON}"
!define MUI_WELCOMEPAGE_TITLE "Welcome to RocketSwap Setup"
!define MUI_WELCOMEPAGE_TEXT "Setup will install RocketSwap ${VERSION} on your computer.$\r$\n$\r$\nClick Next to continue."
!define MUI_DIRECTORYPAGE_TEXT_TOP "Choose the folder where RocketSwap should be installed."
!define MUI_FINISHPAGE_TITLE "RocketSwap is ready"
!define MUI_FINISHPAGE_TEXT "RocketSwap ${VERSION} was installed successfully."
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\RocketSwap.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch RocketSwap"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var IsUpdate

Function .onInit
  StrCpy $IsUpdate "0"
  ${GetParameters} $0
  ${GetOptions} $0 "/UPDATE" $1
  ${IfNot} ${Errors}
    StrCpy $IsUpdate "1"
  ${EndIf}
FunctionEnd

Section "RocketSwap" SEC_MAIN
  SetShellVarContext all
  ; Program files are disposable. Authorization, preferences and recovery
  ; data live in AppData and remain intact across upgrades.
  RMDir /r "$INSTDIR\bin"
  SetOutPath "$INSTDIR"
  File /r "${PAYLOAD}\*.*"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\RocketSwap" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "DisplayName" "RocketSwap"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "Publisher" "RocketSwap"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "DisplayIcon" "$INSTDIR\bin\RocketSwap.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "NoModify" 1
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap" "NoRepair" 1

  CreateDirectory "$SMPROGRAMS\RocketSwap"
  CreateShortcut "$SMPROGRAMS\RocketSwap\RocketSwap.lnk" "$INSTDIR\bin\RocketSwap.exe"
  CreateShortcut "$SMPROGRAMS\RocketSwap\Uninstall.lnk" "$INSTDIR\Uninstall.exe"
  ${If} $IsUpdate == "0"
    CreateShortcut "$DESKTOP\RocketSwap.lnk" "$INSTDIR\bin\RocketSwap.exe"
  ${EndIf}
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  Delete "$DESKTOP\RocketSwap.lnk"
  RMDir /r "$SMPROGRAMS\RocketSwap"
  RMDir /r "$INSTDIR"
  DeleteRegKey HKLM "Software\RocketSwap"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\RocketSwap"
SectionEnd
