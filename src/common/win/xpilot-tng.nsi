; NSIS installer for the Windows release, built by build_win.sh:
;   makensis -DVERSION=5.1.1 -DSRCDIR=/abs/path/to/staged/XPilot-TNG -DOUTFILE=/abs/path/setup.exe xpilot-tng.nsi
; SRCDIR is the relocatable bundle (the same tree that goes into the .zip).
; User data lives in %APPDATA% / %LOCALAPPDATA% and is never touched by the uninstaller.

Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma

!ifndef VERSION | SRCDIR | OUTFILE
  !error "Define VERSION, SRCDIR and OUTFILE (-DVERSION=... -DSRCDIR=... -DOUTFILE=...)"
!endif

!define APPNAME   "XPilot TNG"
!define APPKEY    "XPilot-TNG"
!define PUBLISHER "XPilot TNG"
!define URL       "https://github.com/birgander2/xpilot-tng"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPKEY}"
!define FWRULE    "XPilot TNG Server"

!include "MUI2.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"

Name "${APPNAME} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APPKEY}"
InstallDirRegKey HKLM "${UNINSTKEY}" "InstallLocation"
RequestExecutionLevel admin
BrandingText "${APPNAME} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=0 "ProductName"     "${APPNAME}"
VIAddVersionKey /LANG=0 "ProductVersion"  "${VERSION}"
VIAddVersionKey /LANG=0 "FileVersion"     "${VERSION}"
VIAddVersionKey /LANG=0 "FileDescription" "${APPNAME} Setup"
VIAddVersionKey /LANG=0 "LegalCopyright"  "GNU General Public License v2 or later"

!define MUI_ICON   "xpilot-tng.ico"
!define MUI_UNICON "xpilot-tng.ico"
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_FINISHPAGE_RUN "$INSTDIR\xpilot-tng-launcher.exe"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${SRCDIR}/COPYING.txt"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"

LangString SecGame    ${LANG_ENGLISH} "XPilot TNG (required)"
LangString SecGame    ${LANG_GERMAN}  "XPilot TNG (erforderlich)"
LangString SecDesktop ${LANG_ENGLISH} "Desktop shortcut"
LangString SecDesktop ${LANG_GERMAN}  "Desktop-Verknüpfung"
LangString SecFw      ${LANG_ENGLISH} "Allow the game server through Windows Firewall"
LangString SecFw      ${LANG_GERMAN}  "Spielserver in der Windows-Firewall freigeben"
LangString Need64     ${LANG_ENGLISH} "${APPNAME} requires 64-bit Windows."
LangString Need64     ${LANG_GERMAN}  "${APPNAME} benötigt ein 64-Bit-Windows."

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "$(Need64)"
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

Section "$(SecGame)" SEC_GAME
  SectionIn RO
  SetShellVarContext all
  SetOutPath "$INSTDIR"
  ; Replace lib/ completely so maps removed upstream don't linger after an update.
  RMDir /r "$INSTDIR\lib"
  File /r "${SRCDIR}/*"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateDirectory "$SMPROGRAMS\${APPNAME}"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\${APPNAME}.lnk" "$INSTDIR\xpilot-tng-launcher.exe"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Map Editor.lnk"  "$INSTDIR\xpilot-tng-mapeditor.exe"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Ship Editor.lnk" "$INSTDIR\xpilot-tng-shipeditor.exe"
  CreateShortcut "$SMPROGRAMS\${APPNAME}\Uninstall.lnk"   "$INSTDIR\uninstall.exe"

  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayName"     "${APPNAME}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayVersion"  "${VERSION}"
  WriteRegStr   HKLM "${UNINSTKEY}" "Publisher"       "${PUBLISHER}"
  WriteRegStr   HKLM "${UNINSTKEY}" "URLInfoAbout"    "${URL}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayIcon"     "$INSTDIR\xpilot-tng-launcher.exe"
  WriteRegStr   HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr   HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr   HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKLM "${UNINSTKEY}" "EstimatedSize" $0
SectionEnd

Section "$(SecDesktop)" SEC_DESKTOP
  SetShellVarContext all
  CreateShortcut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\xpilot-tng-launcher.exe"
SectionEnd

Section "$(SecFw)" SEC_FW
  nsExec::Exec 'netsh advfirewall firewall delete rule name="${FWRULE}"'
  Pop $0
  nsExec::Exec 'netsh advfirewall firewall add rule name="${FWRULE}" dir=in action=allow program="$INSTDIR\xpilot-tng-server.exe" enable=yes'
  Pop $0
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  nsExec::Exec 'netsh advfirewall firewall delete rule name="${FWRULE}"'
  Pop $0

  Delete "$DESKTOP\${APPNAME}.lnk"
  RMDir /r "$SMPROGRAMS\${APPNAME}"

  ; Only remove what we installed; $INSTDIR itself goes only if empty.
  Delete "$INSTDIR\xpilot-tng-*.exe"
  Delete "$INSTDIR\COPYING.txt"
  Delete "$INSTDIR\README.md"
  RMDir /r "$INSTDIR\lib"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKLM "${UNINSTKEY}"
SectionEnd
