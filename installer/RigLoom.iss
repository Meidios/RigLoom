[Setup]
AppId={{D3BED193-7E11-401A-9704-4E25BD31446C}
AppName=RigLoom
AppVersion={#AppVer}
VersionInfoVersion={#AppVer}.0
AppPublisher=Meidios
AppPublisherURL=https://github.com/Meidios/RigLoom
AppUpdatesURL=https://github.com/Meidios/RigLoom/releases
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
UsePreviousPrivileges=no
DefaultDirName={autocf64}\VST3
AppendDefaultDirName=no
DisableDirPage=no
DisableProgramGroupPage=yes
DirExistsWarning=no
UninstallFilesDir={autopf}\RigLoom\Uninstall
UninstallDisplayIcon={app}\RigLoom.vst3\Contents\Resources\Editor\RigLoom Editor.exe
SetupIconFile=..\desktop\Studio.ico
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
OutputBaseFilename=RigLoom-{#AppVer}-win-x64-Setup
OutputDir=..\releases
CloseApplications=yes
RestartApplications=no
MinVersion=10.0

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Messages]
en.SelectDirLabel3=Choose the VST3 directory used by your DAW. Setup places RigLoom.vst3 inside it.

[Files]
Source: "..\dist\RigLoom.vst3\*"; DestDir: "{app}\RigLoom.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\licenses\*"; DestDir: "{app}\RigLoom.vst3\Contents\Resources\licenses"; Flags: ignoreversion
Source: "..\dist\Factory\*.vspst"; DestDir: "{app}\RigLoom.vst3\Contents\Resources\Factory"; Flags: ignoreversion recursesubdirs

[Code]
var
  FactoryPresetCopyFailed: Boolean;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Command, Source: String;
  ResultCode: Integer;
begin
  if CurStep <> ssPostInstall then
    Exit;

  { Resolve Documents and write the presets as the user who started Setup. }
  Source := ExpandConstant('{app}\RigLoom.vst3\Contents\Resources\Factory');
  Command :=
    '$ErrorActionPreference = ''Stop''; ' +
    '$source = [IO.Directory]::GetCurrentDirectory(); ' +
    '$documents = [Environment]::GetFolderPath(''MyDocuments'', ''DoNotVerify''); ' +
    'if (-not [IO.Path]::IsPathRooted($documents)) { throw ''Documents is unavailable.'' }; ' +
    '$factory = [IO.Path]::Combine($documents, ''RigLoom'', ''Presets'', ''Factory''); ' +
    'foreach ($file in [IO.Directory]::EnumerateFiles($source, ''*.vspst'', ''AllDirectories'')) { ' +
      '$target = [IO.Path]::Combine($factory, $file.Substring($source.Length + 1)); ' +
      'if ([IO.File]::Exists($target)) { continue }; ' +
      '[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)); ' +
      '$temp = $target + ''.'' + [Guid]::NewGuid().ToString(''N'') + ''.tmp''; ' +
      'try { ' +
        '[IO.File]::Copy($file, $temp); ' +
        'try { [IO.File]::Move($temp, $target) } ' +
        'catch [IO.IOException] { if (-not [IO.File]::Exists($target)) { throw } } ' +
      '} finally { [IO.File]::Delete($temp) } ' +
    '}';
  FactoryPresetCopyFailed := True;
  if ExecAsOriginalUser(
       ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
       '-NoLogo -NoProfile -NonInteractive -Command "' + Command + '"',
       Source, SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    FactoryPresetCopyFailed := ResultCode <> 0;
    Log('Factory preset copy exited with code ' + IntToStr(ResultCode) + '.');
  end
  else
    Log('Could not start the factory preset copy (Windows error ' + IntToStr(ResultCode) + ').');

  if FactoryPresetCopyFailed and not WizardSilent then
    SuppressibleMsgBox(
      'Setup could not copy the factory presets to your Documents folder.' + #13#10#13#10 +
      'The packaged copies are in:' + #13#10 + Source,
      mbError, MB_OK, IDOK);
end;

function GetCustomSetupExitCode: Integer;
begin
  if FactoryPresetCopyFailed then
    Result := 10
  else
    Result := 0;
end;
