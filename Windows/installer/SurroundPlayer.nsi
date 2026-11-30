; Surround Player - Windows installer (NSIS 3, Unicode). Built by .github/workflows/windows.yml:
;   makensis /DVERSION=1.5.5 /DEXE=<packaged exe> /DOUT=<setup exe> Windows\installer\SurroundPlayer.nsi
; Per-user, like Surround Bridge: %LOCALAPPDATA%\Programs\Surround Player, no admin prompt. Start
; menu (+ optional desktop) shortcut, Settings > Apps entry, and "Open with" for the media types the
; player opens (it never takes over a file type). Uninstalling leaves the user's settings, playlist
; and recents (%LOCALAPPDATA%\SurroundPlayer) alone.

Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

!ifndef VERSION
  !error "pass /DVERSION=x.y.z"
!endif
!ifndef EXE
  !error "pass /DEXE=<path to SurroundPlayer-x.y.z-windows-x64.exe>"
!endif
!ifndef OUT
  !define OUT "SurroundPlayer-Setup-${VERSION}-windows-x64.exe"
!endif
!define APPNAME "Surround Player"
!define APPEXE "SurroundPlayer.exe"
!define PROGID "SurroundPlayer.Media"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SurroundPlayer"

Name "${APPNAME}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\Surround Player"
InstallDirRegKey HKCU "${UNINST_KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "${APPNAME} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APPNAME}"
VIAddVersionKey "FileDescription" "${APPNAME} setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" ""

!define MUI_ICON "../SurroundPlayer/Assets/AppIcon.ico"
!define MUI_UNICON "../SurroundPlayer/Assets/AppIcon.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "This installs Surround Player ${VERSION} for you (no administrator rights needed), with a Start menu shortcut and an uninstaller in Settings > Apps.$\r$\n$\r$\nAn earlier version is replaced; your settings, playlist and recent files are kept."
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APPEXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Open Surround Player now"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; the media types PlayerModel.MediaExtensions opens, plus cue sheets and playlists
!macro ForEachType M
  !insertmacro ${M} mp3
  !insertmacro ${M} m4a
  !insertmacro ${M} aac
  !insertmacro ${M} flac
  !insertmacro ${M} wav
  !insertmacro ${M} aif
  !insertmacro ${M} aiff
  !insertmacro ${M} alac
  !insertmacro ${M} ogg
  !insertmacro ${M} opus
  !insertmacro ${M} wma
  !insertmacro ${M} ac3
  !insertmacro ${M} eac3
  !insertmacro ${M} dts
  !insertmacro ${M} mka
  !insertmacro ${M} ape
  !insertmacro ${M} wv
  !insertmacro ${M} dsf
  !insertmacro ${M} mp4
  !insertmacro ${M} m4v
  !insertmacro ${M} mkv
  !insertmacro ${M} mov
  !insertmacro ${M} avi
  !insertmacro ${M} webm
  !insertmacro ${M} ts
  !insertmacro ${M} m2ts
  !insertmacro ${M} mts
  !insertmacro ${M} wmv
  !insertmacro ${M} mpg
  !insertmacro ${M} mpeg
  !insertmacro ${M} vob
  !insertmacro ${M} flv
  !insertmacro ${M} cue
  !insertmacro ${M} m3u
  !insertmacro ${M} m3u8
!macroend
!macro AddOpenWith EXT
  WriteRegStr HKCU "Software\Classes\.${EXT}\OpenWithProgids" "${PROGID}" ""
  WriteRegStr HKCU "Software\Classes\Applications\${APPEXE}\SupportedTypes" ".${EXT}" ""
!macroend
!macro RemoveOpenWith EXT
  DeleteRegValue HKCU "Software\Classes\.${EXT}\OpenWithProgids" "${PROGID}"
  DeleteRegKey /ifempty HKCU "Software\Classes\.${EXT}\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "Software\Classes\.${EXT}"
!macroend

; The exe can't be replaced or removed while it runs: ask the user to close it.
!macro WaitClosed UN
Function ${UN}WaitClosed
  ${IfNot} ${FileExists} "$INSTDIR\${APPEXE}"
    Return
  ${EndIf}
  retry:
  ClearErrors
  FileOpen $0 "$INSTDIR\${APPEXE}" a
  ${If} ${Errors}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Surround Player is running. Close it, then press Retry." /SD IDCANCEL IDRETRY retry
    Abort
  ${EndIf}
  FileClose $0
FunctionEnd
!macroend
!insertmacro WaitClosed ""
!insertmacro WaitClosed "un."

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "Surround Player needs 64-bit Windows 10 or 11." /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

Section "Surround Player (required)" SecMain
  SectionIn RO
  Call WaitClosed
  SetOutPath "$INSTDIR"
  File "/oname=${APPEXE}" "${EXE}"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Surround Player.lnk" "$INSTDIR\${APPEXE}"

  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APPEXE}"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" 75000
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\Surround Player.lnk" "$INSTDIR\${APPEXE}"
SectionEnd

Section "Add to $\"Open with$\" for music and video files" SecOpenWith
  WriteRegStr HKCU "Software\Classes\${PROGID}" "" "Media file (Surround Player)"
  WriteRegStr HKCU "Software\Classes\${PROGID}\DefaultIcon" "" '"$INSTDIR\${APPEXE}",0'
  WriteRegStr HKCU "Software\Classes\${PROGID}\shell\open\command" "" '"$INSTDIR\${APPEXE}" "%1"'
  WriteRegStr HKCU "Software\Classes\Applications\${APPEXE}" "FriendlyAppName" "${APPNAME}"
  WriteRegStr HKCU "Software\Classes\Applications\${APPEXE}\shell\open\command" "" '"$INSTDIR\${APPEXE}" "%1"'
  !insertmacro ForEachType AddOpenWith
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "The player and a Start menu shortcut."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A shortcut on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecOpenWith} "Lists Surround Player under Open with for music, video, cue sheets and playlists. It doesn't change which program opens them by default."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  Call un.WaitClosed
  Delete "$INSTDIR\${APPEXE}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Surround Player.lnk"
  Delete "$DESKTOP\Surround Player.lnk"
  !insertmacro ForEachType RemoveOpenWith
  DeleteRegKey HKCU "Software\Classes\${PROGID}"
  DeleteRegKey HKCU "Software\Classes\Applications\${APPEXE}"
  DeleteRegKey HKCU "${UNINST_KEY}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ; %LOCALAPPDATA%\SurroundPlayer (settings, playlist, recents) is the user's: never removed here
SectionEnd
