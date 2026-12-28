Unicode true
SetCompressor /SOLID lzma
!include MUI2.nsh
!include LogicLib.nsh
!include x64.nsh

Name "VocalRoll (rough test)"
OutFile "${OUT}"
RequestExecutionLevel admin
InstallDir "$PROGRAMFILES64\VocalRoll"
ShowInstDetails nevershow
BrandingText "VocalRoll ${VERSION}"

!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\VocalRoll"
!define LOOPMIDI "$PROGRAMFILES32\Tobias Erichsen\loopMIDI\loopMIDI.exe"
Var Settings

!define MUI_FINISHPAGE_TITLE "Installed. Two small things left"
!define MUI_FINISHPAGE_TEXT "1. In loopMIDI, if the list is empty, press the + button once. (No loopMIDI yet? The box below opens its download page.)$\r$\n$\r$\n2. Start FL Studio, add VocalRoll to a channel and press F7.$\r$\n$\r$\nIf VocalRoll isn't in the list: Options > Manage plugins > Find installed plugins."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Open loopMIDI (or its download page)"
!define MUI_FINISHPAGE_RUN_FUNCTION OpenLoopMidi
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; FL locks the plugin file while it is open.
!macro WaitForFl
  ${Do}
    FindWindow $0 "TFruityLoopsMainForm"
    ${If} $0 = 0
      ${ExitDo}
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "FL Studio is open. Save your work, close it, then press Retry." IDRETRY +2
    Abort
  ${Loop}
!macroend

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "VocalRoll needs 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
  !insertmacro WaitForFl
FunctionEnd

Function un.onInit
  SetRegView 64
  !insertmacro WaitForFl
FunctionEnd

Function OpenLoopMidi
  ; Through Explorer, so it doesn't inherit the installer's admin rights.
  ${If} ${FileExists} "${LOOPMIDI}"
    Exec '"$WINDIR\explorer.exe" "${LOOPMIDI}"'
  ${Else}
    Exec '"$WINDIR\explorer.exe" "https://www.tobias-erichsen.de/software/loopmidi.html"'
  ${EndIf}
FunctionEnd

Section
  ; FL records a moved user data folder here; otherwise it is in Documents.
  ReadRegStr $0 HKCU "Software\Image-Line\Shared\Paths" "Shared data"
  StrCpy $Settings "$0\FL Studio\Settings"
  ${If} $0 == ""
  ${OrIfNot} ${FileExists} "$Settings\*.*"
    StrCpy $Settings "$DOCUMENTS\Image-Line\FL Studio\Settings"
  ${EndIf}

  ClearErrors
  SetOutPath "$COMMONFILES64\VST3\VocalRoll.vst3\Contents\x86_64-win"
  Delete "$OUTDIR\VocalRoll-core-*.dll"
  File "../out/VocalRoll.vst3"
  File "/oname=VocalRoll-core-${VERSION}.dll" "../out/update/core.dll"
  File "../out/update/VocalRoll-restart.exe"
  ; Versions downloaded by the updater. Running the installer always gives a clean start.
  RMDir /r "$LOCALAPPDATA\VocalRoll\versions"
  SetOutPath "$Settings\Hardware\VocalRoll"
  File "../fl/device_VocalRoll.py"
  SetOutPath "$Settings\Piano roll scripts"
  File "/oname=VocalRoll Apply.pyscript" "../out/update/VocalRoll Apply.pyscript"
  SetOutPath "$INSTDIR"
  File "../LICENSE"
  File "/oname=LICENSE-DPF.txt" "../third-party/DPF.txt"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "${UNKEY}" "DisplayName" "VocalRoll (rough test)"
  WriteRegStr HKLM "${UNKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNKEY}" "FLSettings" "$Settings"
  WriteRegDWORD HKLM "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNKEY}" "NoRepair" 1
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "Some files couldn't be copied, so VocalRoll may not work. Close FL Studio and run this installer again."
    Abort
  ${EndIf}
SectionEnd

Section "Uninstall"
  ReadRegStr $Settings HKLM "${UNKEY}" "FLSettings"
  Delete "$COMMONFILES64\VST3\VocalRoll.vst3\Contents\x86_64-win\VocalRoll.vst3"
  Delete "$COMMONFILES64\VST3\VocalRoll.vst3\Contents\x86_64-win\VocalRoll-core-*.dll"
  Delete "$COMMONFILES64\VST3\VocalRoll.vst3\Contents\x86_64-win\VocalRoll-restart.exe"
  RMDir /r "$LOCALAPPDATA\VocalRoll\versions"
  RMDir "$COMMONFILES64\VST3\VocalRoll.vst3\Contents\x86_64-win"
  RMDir "$COMMONFILES64\VST3\VocalRoll.vst3\Contents"
  RMDir "$COMMONFILES64\VST3\VocalRoll.vst3"
  ${If} $Settings != ""
    Delete "$Settings\Hardware\VocalRoll\device_VocalRoll.py"
    RMDir "$Settings\Hardware\VocalRoll"
    Delete "$Settings\Piano roll scripts\VocalRoll Apply.pyscript"
    Delete "$Settings\Piano roll scripts\VocalRoll log.txt"
  ${EndIf}
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\LICENSE-DPF.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${UNKEY}"
SectionEnd
