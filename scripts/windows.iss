#ifndef AppVersion
  #error AppVersion must be provided
#endif
#ifndef SourceDir
  #error SourceDir must be provided
#endif
#ifndef OutputDir
  #error OutputDir must be provided
#endif
#ifndef OutputName
  #define OutputName "velocitty-setup"
#endif
#ifndef Architectures
  #define Architectures "x64compatible"
#endif

[Setup]
AppId={{E937A98D-726D-423A-9251-EFBBC34577C1}
AppName=Velocitty
AppVersion={#AppVersion}
AppPublisher=Vasco Alves
AppPublisherURL=https://github.com/valvesky/velocitty
DefaultDirName={localappdata}\Programs\Velocitty
DefaultGroupName=Velocitty
UninstallDisplayIcon={app}\velocitty.exe
OutputDir={#OutputDir}
OutputBaseFilename={#OutputName}
SetupIconFile=..\assets\velocitty.ico
PrivilegesRequired=lowest
ArchitecturesAllowed={#Architectures}
ArchitecturesInstallIn64BitMode={#Architectures}
MinVersion=10.0.18362
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
DisableProgramGroupPage=yes
CloseApplications=yes
; Have Explorer drop the icons of an older version.
ChangesAssociations=yes

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; Flags: unchecked

; Up to 2.0.0 these were beside velocitty.exe.
[InstallDelete]
Type: files; Name: "{app}\conpty.dll"
Type: files; Name: "{app}\OpenConsole.exe"
Type: files; Name: "{app}\ConPTY-LICENSE"

[Files]
Source: "{#SourceDir}\velocitty.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\lib\*"; DestDir: "{app}\lib"; Flags: ignoreversion recursesubdirs
Source: "{#SourceDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Velocitty"; Filename: "{app}\velocitty.exe"; WorkingDir: "{%USERPROFILE}"
Name: "{autodesktop}\Velocitty"; Filename: "{app}\velocitty.exe"; WorkingDir: "{%USERPROFILE}"; Tasks: desktopicon

[Run]
Filename: "{app}\velocitty.exe"; Description: "Launch Velocitty"; Flags: nowait postinstall skipifsilent

#if Architectures == "x64compatible"
[Code]
function IsProcessorFeaturePresent(Feature: Cardinal): Boolean;
  external 'IsProcessorFeaturePresent@kernel32.dll stdcall';

function InitializeSetup(): Boolean;
begin
  Result := IsProcessorFeaturePresent(40);
  if not Result then
    MsgBox('Velocitty requires a CPU with AVX2 (Intel Haswell / AMD Excavator or newer).', mbCriticalError, MB_OK);
end;
#endif
