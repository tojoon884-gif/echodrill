; EchoDrill installer: EchoDrill + English-Korean dictionary + Piper voice.
;
; Don't compile this file directly: run make-installer.ps1, which fills the stage\ folder first.
;
; Installed layout (EchoDrill looks for all of these next to echodrill.exe):
;   {app}\echodrill.exe, Qt and FFmpeg DLLs
;   {app}\dict\echodrill-dict.tsv          click-a-word dictionary
;   {app}\piper\piper.exe                  Piper neural voice engine
;   {app}\piper-voices\*.onnx(.json)       Piper voices

#define AppName "EchoDrill"
#ifndef AppVersion
  #define AppVersion "0.3"
#endif
#define Stage "stage"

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
Name: "dict"; Description: "English-Korean dictionary for click-a-word (works offline)"; Types: full
Name: "piper"; Description: "Piper human-like voice for Read (otherwise the Windows voices are used)"; Types: full
Name: "piper\ljspeech"; Description: "LJSpeech: US English, female (included)"; Types: full
Name: "piper\lessac"; Description: "Lessac: US English, female (63 MB download; research-only license, personal use)"; ExtraDiskSpaceRequired: 63201294

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Stage}\app\*"; DestDir: "{app}"; Components: main; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Stage}\licenses\*"; DestDir: "{app}\licenses"; Components: main; Flags: ignoreversion
Source: "{#Stage}\dict\*"; DestDir: "{app}\dict"; Components: dict; Flags: ignoreversion
Source: "{#Stage}\piper\*"; DestDir: "{app}\piper"; Components: piper; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Stage}\voices\ljspeech\*"; DestDir: "{app}\piper-voices"; Components: piper\ljspeech; Flags: ignoreversion
; Lessac is downloaded into {tmp} on the Ready page (see [Code]), never bundled
Source: "{tmp}\en_US-lessac-medium.onnx"; DestDir: "{app}\piper-voices"; Components: piper\lessac; Flags: external ignoreversion skipifsourcedoesntexist
Source: "{tmp}\en_US-lessac-medium.onnx.json"; DestDir: "{app}\piper-voices"; Components: piper\lessac; Flags: external ignoreversion skipifsourcedoesntexist
; Visual C++ runtime, needed by Qt
Source: "{#Stage}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[InstallDelete]
; Components unticked when changing an earlier install
Type: filesandordirs; Name: "{app}\dict"; Components: not dict
Type: filesandordirs; Name: "{app}\piper"; Components: not piper

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\echodrill.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\echodrill.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing the Visual C++ runtime..."; Flags: waituntilterminated
Filename: "{app}\echodrill.exe"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; Voices the user added later
Type: filesandordirs; Name: "{app}\piper-voices"

[Code]
var
  DownloadPage: TDownloadWizardPage;

function OnDownloadProgress(const Url, FileName: String; const Progress, ProgressMax: Int64): Boolean;
begin
  Result := True;
end;

procedure InitializeWizard;
begin
  DownloadPage := CreateDownloadPage(SetupMessage(msgWizardPreparing), SetupMessage(msgPreparingDesc), @OnDownloadProgress);
end;

function VoicePresent(const FileName: String; Size: Int64): Boolean;
var
  Existing: Int64;
begin
  Result := FileSize64(ExpandConstant('{app}\piper-voices\') + FileName, Existing) and (Existing = Size);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Url: String;
begin
  Result := True;
  if CurPageID <> wpReady then Exit;
  if not WizardIsComponentSelected('piper\lessac') or VoicePresent('en_US-lessac-medium.onnx', 63201294) then Exit;

  Url := 'https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0/en/en_US/lessac/medium/';
  DownloadPage.Clear;
  DownloadPage.Add(Url + 'en_US-lessac-medium.onnx', 'en_US-lessac-medium.onnx',
    '5efe09e69902187827af646e1a6e9d269dee769f9877d17b16b1b46eeaaf019f');
  DownloadPage.Add(Url + 'en_US-lessac-medium.onnx.json', 'en_US-lessac-medium.onnx.json',
    'efe19c417bed055f2d69908248c6ba650fa135bc868b0e6abb3da181dab690a0');
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;  // checks each file's SHA-256
    except
      if DownloadPage.AbortedByUser then
        Log('Voice download cancelled.')
      else
        SuppressibleMsgBox('The Lessac voice could not be downloaded:' + #13#10 + AddPeriod(GetExceptionMessage) + #13#10#13#10 +
          'Check the internet connection and try again, or untick the Lessac voice.', mbCriticalError, MB_OK, IDOK);
      Result := False;
    end;
  finally
    DownloadPage.Hide;
  end;
end;
