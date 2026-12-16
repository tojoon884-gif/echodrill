; EchoDrill installer (Chatterbox edition): EchoDrill + optional English-Korean dictionary.
;
; Don't compile this file directly: run make-installer.ps1, which fills the stage\ folder first.
;
; Installed layout (EchoDrill looks for all of these next to echodrill.exe):
;   {app}\echodrill.exe, Qt and FFmpeg DLLs
;   {app}\dict\echodrill-dict.tsv          click-a-word dictionary (if it was staged)
;
; Read uses a local Chatterbox TTS Server and the Mic window uses whisper.cpp;
; neither is bundled. See README.md.

#define AppName "EchoDrill"
#ifndef AppVersion
  #define AppVersion "0.4"
#endif
#define Stage "stage"
#if FileExists(AddBackslash(SourcePath) + Stage + "\dict\echodrill-dict.tsv")
  #define HaveDict
#endif

[Setup]
AppId={{B2E7D4A9-3F61-4C8E-A5D2-7E19C0F4B386}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=tojoon884-gif
AppPublisherURL=https://github.com/tojoon884-gif/echodrill
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=Output
OutputBaseFilename=EchoDrill-Setup-{#AppVersion}
SetupIconFile=..\icons\echodrill.ico
UninstallDisplayIcon={app}\echodrill.exe
Compression=lzma2/max
SolidCompression=yes
LZMANumBlockThreads=4
WizardStyle=modern
LicenseFile={#Stage}\licenses\THIRD-PARTY-NOTICES.txt
CloseApplications=yes

[Types]
Name: "full"; Description: "Recommended"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "main"; Description: "EchoDrill"; Types: full custom; Flags: fixed
#ifdef HaveDict
Name: "dict"; Description: "English-Korean dictionary for click-a-word (works offline)"; Types: full
#endif

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Stage}\app\*"; DestDir: "{app}"; Components: main; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Stage}\licenses\*"; DestDir: "{app}\licenses"; Components: main; Flags: ignoreversion
#ifdef HaveDict
Source: "{#Stage}\dict\*"; DestDir: "{app}\dict"; Components: dict; Flags: ignoreversion
#endif
; Visual C++ runtime, needed by Qt
Source: "{#Stage}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

#ifdef HaveDict
[InstallDelete]
; Dictionary unticked when changing an earlier install
Type: filesandordirs; Name: "{app}\dict"; Components: not dict
#endif

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\echodrill.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\echodrill.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Visual C++ runtime..."; Flags: waituntilterminated
Filename: "{app}\echodrill.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
