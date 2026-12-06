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
