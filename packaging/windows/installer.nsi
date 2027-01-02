; OpenPDF Studio — Windows installer (NSIS 3.x)
;
; Build via packaging/windows/package-win.sh. It stages the runtime files and
; passes the required defines:
;   makensis -DAPP_VERSION=0.1.0 -DSTAGE_DIR=..\..\dist\stage -DOUT_FILE=..\..\dist\OpenPDF-Studio-Setup.exe installer.nsi
;
; Optional: -DGPL_ONLY=1, set when the build is linked against Poppler-Qt6.
; Such a binary may only be distributed under the GPL (LICENSES/README.md);
; without the define the dual licence of the source applies.
;
; Runtime parameters of the finished setup:
;   Setup.exe /S /NOFFMPEG        silent installation without ffmpeg.exe; the
;                                 program then converts with Windows' own
;                                 encoder only (Settings > Add-on Packages
;                                 fetches it when needed)
;   Uninstall.exe /S /KEEPADDONS  silent uninstallation, the downloaded add-on
;                                 packages stay
;   Setup.exe /S /KEY=XXXX-XXXX   silent installation, stores a business key
;                                 machine-wide under
;                                 HKLM\Software\OpenPDFStudio\BusinessLicense
; This is purely a rollout aid for administrators, not a check: the installer
; does not validate the key and nothing depends on it. Without /KEY a key that
; is already stored stays untouched. Personal use never needs one
; (LICENSES/OPENPDF-BUSINESS.txt, section 2).
;
; While OpenPDF Studio is running, setup and uninstaller stop before changing
; anything; a silent setup then ends with exit code 3.

Unicode true
SetCompressor /SOLID lzma

!ifndef APP_VERSION
  !define APP_VERSION "0.0.0"
!endif
!ifndef STAGE_DIR
  !error "STAGE_DIR not defined, run via package-win.sh"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "OpenPDF-Studio-Setup.exe"
!endif

!define APP_NAME      "OpenPDF Studio"
!define APP_EXE       "OpenPDFStudio.exe"
!define APP_PUBLISHER "nullskill"
!define APP_URL       "https://openpdf-studio.com"
!define APP_SOURCE    "https://github.com/NuIIskill/OpenPDF-Studio"
!define APP_COPYRIGHT "Copyright (C) 2026 nullskill"
!define UNINST_KEY    "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenPDFStudio"

!ifdef GPL_ONLY
  !define APP_SPDX "GPL-3.0-only"
!else
  !define APP_SPDX "GPL-3.0-only OR LicenseRef-OpenPDF-Commercial"
!endif

Var BusinessKey
Var UsageMode
Var UsageDlg
Var RbPersonal
Var RbBusiness
Var KeyLabel
Var KeyField

Name "${APP_NAME}"
OutFile "${OUT_FILE}"
InstallDir "$PROGRAMFILES64\${APP_NAME}"
InstallDirRegKey HKLM "Software\OpenPDFStudio" "InstallDir"
RequestExecutionLevel admin
ShowInstDetails show
ShowUninstDetails show

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName"     "${APP_NAME}"
VIAddVersionKey "ProductVersion"  "${APP_VERSION}"
VIAddVersionKey "FileVersion"     "${APP_VERSION}"
VIAddVersionKey "FileDescription" "${APP_NAME} Installer"
VIAddVersionKey "CompanyName"     "${APP_PUBLISHER}"
VIAddVersionKey "LegalCopyright"  "${APP_COPYRIGHT}"
VIAddVersionKey "Comments"        "${APP_SPDX} - ${APP_SOURCE}"

; ── Modern UI ─────────────────────────────────────────────────────────────────
!include "MUI2.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!include "nsDialogs.nsh"

!define MUI_ICON   "${__FILEDIR__}\..\..\resources\windows\openpdf-studio.ico"
!define MUI_UNICON "${__FILEDIR__}\..\..\resources\windows\openpdf-studio.ico"
!define MUI_ABORTWARNING

!insertmacro MUI_PAGE_WELCOME

; The GPL requires no consent for using the program (section 9), hence a
; "Next" and not an "I agree". The overview LICENSE is shown; the full texts
; arrive with the staging under LICENSES\.
!define MUI_LICENSEPAGE_TEXT_TOP    "$(LIC_TOP)"
!define MUI_LICENSEPAGE_TEXT_BOTTOM "$(LIC_BOTTOM)"
!define MUI_LICENSEPAGE_BUTTON      "$(^NextBtn)"
!insertmacro MUI_PAGE_LICENSE "${__FILEDIR__}\..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
Page custom UsagePageCreate UsagePageLeave
!insertmacro MUI_PAGE_INSTFILES
; Started through Explorer, without the installer's elevation: an elevated
; window refuses every file dragged in from Explorer.
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION RunAsUser
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_COMPONENTS
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "German"
!insertmacro MUI_LANGUAGE "English"

; ── Page: kind of use ─────────────────────────────────────────────────────────
; A short self-declaration, nothing more. It unlocks nothing and locks nothing
; (LICENSES/OPENPDF-BUSINESS.txt, section 6); whoever chooses "Personal" never
; sees anything about licensing again. With /S the page is not shown. Then
; "business" applies if /KEY= came along, otherwise the earlier declaration;
; without one nothing is recorded and the application asks on first start.
Function RunAsUser
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\${APP_EXE}"'
FunctionEnd

Function UsageSyncFields
  ${NSD_GetState} $RbBusiness $1
  ${If} $1 == ${BST_CHECKED}
    EnableWindow $KeyLabel 1
    EnableWindow $KeyField 1
  ${Else}
    EnableWindow $KeyLabel 0
    EnableWindow $KeyField 0
  ${EndIf}
FunctionEnd

Function UsageOnPick
  Pop $0          ; HWND of the radio button that was clicked
  Call UsageSyncFields
FunctionEnd

Function UsagePageCreate
  !insertmacro MUI_HEADER_TEXT "$(PAGE_USAGE_TITLE)" "$(PAGE_USAGE_SUB)"
  nsDialogs::Create 1018
  Pop $UsageDlg
  ${If} $UsageDlg == error
    Abort
  ${EndIf}

  ${NSD_CreateLabel} 0 0 100% 26u "$(USAGE_INTRO)"
  Pop $0
  ${NSD_CreateRadioButton} 0 32u 100% 12u "$(USAGE_PERSONAL)"
  Pop $RbPersonal
  ${NSD_CreateRadioButton} 0 46u 100% 12u "$(USAGE_BUSINESS)"
  Pop $RbBusiness
  ${NSD_OnClick} $RbPersonal UsageOnPick
  ${NSD_OnClick} $RbBusiness UsageOnPick

  ${NSD_CreateLabel} 10u 62u 90% 10u "$(USAGE_KEY_LABEL)"
  Pop $KeyLabel
  ${NSD_CreateText} 10u 73u 70% 12u "$BusinessKey"
  Pop $KeyField

  ${NSD_CreateLabel} 0 92u 100% 26u "$(USAGE_FOOT)"
  Pop $0

  ${If} $UsageMode == "business"
    ${NSD_SetState} $RbBusiness ${BST_CHECKED}
  ${Else}
    ${NSD_SetState} $RbPersonal ${BST_CHECKED}
  ${EndIf}
  Call UsageSyncFields

  nsDialogs::Show
FunctionEnd

Function UsagePageLeave
  ${NSD_GetState} $RbBusiness $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $UsageMode "business"
    ${NSD_GetText} $KeyField $BusinessKey
  ${Else}
    ; Personal means: leave nothing behind, not even a value passed with /KEY.
    StrCpy $UsageMode "personal"
    StrCpy $BusinessKey ""
  ${EndIf}
FunctionEnd

; A running OpenPDF Studio keeps its exe locked, and File or RMDir would skip it
; without an error, leaving a mixed or orphaned installation behind.
!macro DEFINE_REQUIRE_APP_CLOSED UN
Function ${UN}RequireAppClosed
  ${IfNot} ${FileExists} "$INSTDIR\${APP_EXE}"
    Return
  ${EndIf}
  ${Do}
    ClearErrors
    FileOpen $0 "$INSTDIR\${APP_EXE}" a
    ${IfNot} ${Errors}
      FileClose $0
      Return
    ${EndIf}
    ${If} ${Silent}
      SetErrorLevel 3
      Quit
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(MSG_APP_RUNNING)" IDRETRY retry
    SetErrorLevel 3
    Abort
    retry:
  ${Loop}
FunctionEnd
!macroend
!insertmacro DEFINE_REQUIRE_APP_CLOSED ""
!insertmacro DEFINE_REQUIRE_APP_CLOSED "un."

!macro REMOVE_SHORTCUTS
  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\$(LNK_UNINSTALL).lnk"
  RMDir  "$SMPROGRAMS\${APP_NAME}"
  Delete "$DESKTOP\${APP_NAME}.lnk"
!macroend

; ── Install sections ──────────────────────────────────────────────────────────
Section "-Programm" SecApp
  SectionIn RO
  Call RequireAppClosed
  ; Shortcuts go to all users; those an earlier setup put into the installing
  ; user's profile would otherwise show up twice.
  SetShellVarContext current
  !insertmacro REMOVE_SHORTCUTS
  SetShellVarContext all
  SetOutPath "$INSTDIR"
  ; ffmpeg is its own component; one left from an earlier install goes unless
  ; that component is chosen again.
  Delete "$INSTDIR\ffmpeg.exe"
  File /r /x ffmpeg.exe "${STAGE_DIR}\*"

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; Registry: install dir + Add/Remove-Programs entry
  WriteRegStr HKLM "Software\OpenPDFStudio" "InstallDir" "$INSTDIR"

  ; The self-declaration from the usage page. A plain statement: the application
  ; only decides by it whether it shows the business notice at all, never what it can do.
  ${If} $UsageMode != ""
    WriteRegStr HKLM "Software\OpenPDFStudio" "Usage" "$UsageMode"
  ${EndIf}

  ; The business key from /KEY= (mass deployment). Machine-wide, so that every
  ; user of the computer sees it; the application reads HKLM before HKCU.
  ; Without /KEY nothing is written and nothing deleted here, so a key rolled
  ; out earlier survives the update.
  ${If} $BusinessKey != ""
    ${GetTime} "" "L" $R2 $R3 $R4 $R5 $R6 $R7 $R8
    WriteRegStr HKLM "Software\OpenPDFStudio\BusinessLicense" "Key"    "$BusinessKey"
    WriteRegStr HKLM "Software\OpenPDFStudio\BusinessLicense" "Source" "installer ${APP_VERSION}"
    WriteRegStr HKLM "Software\OpenPDFStudio\BusinessLicense" "SetAt"  "$R4-$R3-$R2"
    DetailPrint "$(MSG_KEY_STORED)"
  ${EndIf}
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName"     "${APP_NAME}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion"  "${APP_VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher"       "${APP_PUBLISHER}"
  WriteRegStr HKLM "${UNINST_KEY}" "URLInfoAbout"    "${APP_URL}"
  WriteRegStr HKLM "${UNINST_KEY}" "HelpLink"        "${APP_SOURCE}"
  WriteRegStr HKLM "${UNINST_KEY}" "URLUpdateInfo"   "${APP_SOURCE}/releases"
  WriteRegStr HKLM "${UNINST_KEY}" "Comments"        "${APP_SPDX} - ${APP_SOURCE}"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon"     "$INSTDIR\${APP_EXE}"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1

  ; EstimatedSize (KB) for Add/Remove Programs
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

!if /FileExists "${STAGE_DIR}\ffmpeg.exe"
Section "$(SEC_FFMPEG)" SecFfmpeg
  SetOutPath "$INSTDIR"
  File "${STAGE_DIR}\ffmpeg.exe"
SectionEnd
!endif

Section "$(SEC_STARTMENU)" SecStartMenu
  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\$(LNK_UNINSTALL).lnk" "$INSTDIR\Uninstall.exe"
SectionEnd

Section "$(SEC_DESKTOP)" SecDesktop
  CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
SectionEnd

; ── Uninstaller ───────────────────────────────────────────────────────────────
Section "-un.Programm"
  Call un.RequireAppClosed
  SetShellVarContext all
  !insertmacro REMOVE_SHORTCUTS
  ; Those of an earlier setup, in the installing user's profile.
  SetShellVarContext current
  !insertmacro REMOVE_SHORTCUTS

  Delete "$INSTDIR\Uninstall.exe"
  RMDir /r "$INSTDIR"

  DeleteRegKey HKLM "${UNINST_KEY}"
  ; Takes the subkey BusinessLicense along. An uninstallation leaves no key on
  ; the computer, so /KEY= has to be passed again when rolling out anew.
  DeleteRegKey HKLM "Software\OpenPDFStudio"

  ; Written by the program when the user makes it the default PDF application.
  DeleteRegKey   HKCU "Software\Classes\OpenPDFStudio.Document"
  DeleteRegValue HKCU "Software\Classes\.pdf\OpenWithProgids" "OpenPDFStudio.Document"
  DeleteRegValue HKCU "Software\RegisteredApplications" "${APP_NAME}"
  DeleteRegKey   HKCU "Software\OpenPDFStudio\Capabilities"
  DeleteRegKey /ifempty HKCU "Software\OpenPDFStudio"
SectionEnd

; What Settings > Add-on Packages downloaded for this user: OCR languages and
; ffmpeg. Chosen by default, so nothing the program brought stays behind.
Section "un.$(UNSEC_ADDONS)" UnSecAddOns
  SetShellVarContext current
  RMDir /r "$LOCALAPPDATA\OpenPDF\OpenPDF Studio\tessdata"
  RMDir /r "$LOCALAPPDATA\OpenPDF\OpenPDF Studio\ffmpeg"
  RMDir "$LOCALAPPDATA\OpenPDF\OpenPDF Studio"
  RMDir "$LOCALAPPDATA\OpenPDF"
SectionEnd

; ── Localised strings ─────────────────────────────────────────────────────────
LangString SEC_STARTMENU ${LANG_GERMAN}  "Startmenü-Einträge"
LangString SEC_STARTMENU ${LANG_ENGLISH} "Start menu entries"
LangString SEC_DESKTOP   ${LANG_GERMAN}  "Desktop-Verknüpfung"
LangString SEC_DESKTOP   ${LANG_ENGLISH} "Desktop shortcut"
LangString UNSEC_ADDONS  ${LANG_GERMAN}  "Heruntergeladene Zusatzpakete"
LangString UNSEC_ADDONS  ${LANG_ENGLISH} "Downloaded add-on packages"
LangString DESC_ADDONS   ${LANG_GERMAN}  "OCR-Sprachen und FFmpeg, die unter Einstellungen > Zusatzpakete heruntergeladen wurden."
LangString DESC_ADDONS   ${LANG_ENGLISH} "OCR languages and FFmpeg downloaded in Settings > Add-on Packages."
LangString SEC_FFMPEG    ${LANG_GERMAN}  "FFmpeg (Videokonvertierung)"
LangString SEC_FFMPEG    ${LANG_ENGLISH} "FFmpeg (video conversion)"
LangString DESC_FFMPEG   ${LANG_GERMAN}  "Konvertiert Videos, die Windows nicht selbst lesen kann, bevor sie in ein PDF eingebettet werden. Lässt sich später unter Einstellungen > Zusatzpakete entfernen oder nachholen."
LangString DESC_FFMPEG   ${LANG_ENGLISH} "Converts videos Windows cannot read itself before they are embedded in a PDF. Can be removed or added later in Settings > Add-on Packages."
LangString LNK_UNINSTALL ${LANG_GERMAN}  "${APP_NAME} deinstallieren"
LangString LNK_UNINSTALL ${LANG_ENGLISH} "Uninstall ${APP_NAME}"

!ifdef GPL_ONLY
LangString LIC_TOP ${LANG_GERMAN}  "Diese Fassung ist gegen Poppler-Qt6 gelinkt und wird unter der GNU General Public License v3 verteilt. Zum Benutzen ist keine Zustimmung nötig."
LangString LIC_TOP ${LANG_ENGLISH} "This build is linked against Poppler-Qt6 and is distributed under the GNU General Public License v3. No agreement is required to use it."
!else
LangString LIC_TOP ${LANG_GERMAN}  "OpenPDF Studio steht wahlweise unter der GNU General Public License v3 oder der OpenPDF Studio Commercial License."
LangString LIC_TOP ${LANG_ENGLISH} "OpenPDF Studio is available under either the GNU General Public License v3 or the OpenPDF Studio Commercial License."
!endif

LangString PAGE_USAGE_TITLE ${LANG_GERMAN}  "Art der Nutzung"
LangString PAGE_USAGE_TITLE ${LANG_ENGLISH} "Type of use"
LangString PAGE_USAGE_SUB   ${LANG_GERMAN}  "Eine Selbstauskunft. Sie ändert keine Rechte und schaltet nichts frei."
LangString PAGE_USAGE_SUB   ${LANG_ENGLISH} "Self-declaration only. It changes no rights and unlocks nothing."

LangString USAGE_INTRO    ${LANG_GERMAN}  "OpenPDF Studio ist privat vollständig und dauerhaft kostenlos. Nur die Medienwiedergabe braucht bei geschäftlicher Nutzung nach 30 Tagen eine Business-Lizenz."
LangString USAGE_INTRO    ${LANG_ENGLISH} "OpenPDF Studio is completely and permanently free for personal use. Only media playback needs a Business License after 30 days of business use."
LangString USAGE_PERSONAL ${LANG_GERMAN}  "Privat, nichts weiter erforderlich"
LangString USAGE_PERSONAL ${LANG_ENGLISH} "Personal, nothing further required"
LangString USAGE_BUSINESS ${LANG_GERMAN}  "Geschäftlich (Firma, Freiberuf, Behörde, Verein)"
LangString USAGE_BUSINESS ${LANG_ENGLISH} "Business (company, freelance, public body, non-profit)"
LangString USAGE_KEY_LABEL ${LANG_GERMAN}  "Business-Schlüssel, falls vorhanden, sonst leer lassen:"
LangString USAGE_KEY_LABEL ${LANG_ENGLISH} "Business key, if you have one, otherwise leave empty:"
LangString USAGE_FOOT     ${LANG_GERMAN}  "Die Angabe entscheidet nur, ob das Programm den Lizenzhinweis zeigt. Es funktioniert in beiden Fällen vollständig gleich, mit und ohne Schlüssel."
LangString USAGE_FOOT     ${LANG_ENGLISH} "The answer only decides whether the program shows the licensing notice. It works exactly the same either way, with or without a key."

LangString MSG_APP_RUNNING ${LANG_GERMAN}  "OpenPDF Studio läuft noch. Bitte das Programm schließen und dann auf Wiederholen klicken."
LangString MSG_APP_RUNNING ${LANG_ENGLISH} "OpenPDF Studio is still running. Please close it, then click Retry."

LangString MSG_KEY_STORED ${LANG_GERMAN}  "Business-Schlüssel hinterlegt (HKLM\Software\OpenPDFStudio\BusinessLicense)"
LangString MSG_KEY_STORED ${LANG_ENGLISH} "Business key stored (HKLM\Software\OpenPDFStudio\BusinessLicense)"

LangString LIC_BOTTOM ${LANG_GERMAN}  "Volltexte: Ordner LICENSES. Quelltext: ${APP_SOURCE}"
LangString LIC_BOTTOM ${LANG_ENGLISH} "Full texts: LICENSES folder. Source code: ${APP_SOURCE}"

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStartMenu} "$(SEC_STARTMENU)"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop}   "$(SEC_DESKTOP)"
!if /FileExists "${STAGE_DIR}\ffmpeg.exe"
  !insertmacro MUI_DESCRIPTION_TEXT ${SecFfmpeg}    "$(DESC_FFMPEG)"
!endif
!insertmacro MUI_FUNCTION_DESCRIPTION_END

!insertmacro MUI_UNFUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${UnSecAddOns} "$(DESC_ADDONS)"
!insertmacro MUI_UNFUNCTION_DESCRIPTION_END

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "OpenPDF Studio benötigt 64-Bit-Windows. / OpenPDF Studio requires 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64

  ; An update starts from the earlier declaration; a first installation has none.
  ReadRegStr $UsageMode HKLM "Software\OpenPDFStudio" "Usage"

  ; Collects /KEY=...; when the parameter is missing, $BusinessKey stays empty.
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/KEY=" $R1
  ${IfNot} ${Errors}
    StrCpy $BusinessKey $R1
    ${If} $BusinessKey != ""
      StrCpy $UsageMode "business"
    ${EndIf}
  ${EndIf}

!if /FileExists "${STAGE_DIR}\ffmpeg.exe"
  ClearErrors
  ${GetOptions} $R0 "/NOFFMPEG" $R1
  ${IfNot} ${Errors}
    SectionSetFlags ${SecFfmpeg} 0
  ${EndIf}
!endif
FunctionEnd

Function un.onInit
  SetRegView 64
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/KEEPADDONS" $R1
  ${IfNot} ${Errors}
    SectionSetFlags ${UnSecAddOns} 0
  ${EndIf}
FunctionEnd
