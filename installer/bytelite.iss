; Bytelite installer. Lives in <repo>\installer\. Build with build-installer.ps1 (or .cmd).
; Version / publisher come from installer\config\app.psd1 via build-installer.ps1 (config\release.generated.iss).
; The fallback below only applies if you compile this file directly in the Inno IDE.
#if FileExists(AddBackslash(SourcePath) + "config\release.generated.iss")
  #include "config\release.generated.iss"
#else
  #define AppName    "Bytelite"
  #define AppVersion "1.1.0"
  #define Publisher  "Amash Shafi Jami"
#endif
#define InstallSrc "..\out\windows\install\x64-release"
#define SysrootSrc "sysroot"

[Setup]
AppId={{B7E1C0DE-4A52-4D1B-9C1E-0B17E11E0001}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher={#Publisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ChangesEnvironment=yes
ChangesAssociations=yes
LicenseFile=LICENSE
Compression=lzma2/ultra64
SolidCompression=yes
OutputDir=output
OutputBaseFilename=Bytelite-Setup-{#AppVersion}
SetupIconFile=..\Icons\bytelite_logo.ico
UninstallDisplayIcon={app}\bytelite_logo.ico
WizardStyle=modern

[Tasks]
Name: "addpath"; Description: "Add Bytelite to PATH (PowerShell, cmd, Developer prompts)"
Name: "assoc";   Description: "Associate .byt files with Bytelite (icon + ""Build with Bytelite"" right-click)"
Name: "assoc\vscode"; Description: "Open .byt files in VS Code on double-click (otherwise Notepad)"; Check: HaveVSCode

[Files]
; Keep bin\ lib\ share\ layout: the compiler resolves everything relative to bin\..
Source: "{#InstallSrc}\bin\*";   DestDir: "{app}\bin";   Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#InstallSrc}\lib\*";   DestDir: "{app}\lib";   Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#InstallSrc}\share\*"; DestDir: "{app}\share"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SysrootSrc}\*"; DestDir: "{app}\share\bytelite\sysroot"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\Icons\byteliteFile.ico";  DestDir: "{app}"; Flags: ignoreversion
Source: "..\Icons\bytelite_logo.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Registry]
; .byt -> ProgID
Root: HKA; Subkey: "Software\Classes\.byt"; ValueType: string; ValueData: "Bytelite.Source"; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.byt"; ValueName: "Content Type"; ValueType: string; ValueData: "text/plain"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source"; ValueType: string; ValueData: "Bytelite Source File"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\DefaultIcon"; ValueType: string; ValueData: "{app}\byteliteFile.ico,0"; Tasks: assoc
; Default action (double-click)
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell"; ValueType: string; ValueData: "open"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\open\command"; ValueType: string; ValueData: """{code:VSCodePath}"" ""%1"""; Tasks: assoc\vscode
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\open\command"; ValueType: string; ValueData: "notepad.exe ""%1"""; Tasks: assoc; Check: not IsTaskSelected('assoc\vscode')
; Right-click verbs
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\build"; ValueType: string; ValueData: "Build with Bytelite"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\build"; ValueName: "Icon"; ValueType: string; ValueData: "{app}\bytelite_logo.ico"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\build\command"; ValueType: string; ValueData: "cmd.exe /k """"{app}\bin\bytelite.exe"" build ""%1"""""; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\vscode"; ValueType: string; ValueData: "Open with VS Code"; Tasks: assoc; Check: HaveVSCode
Root: HKA; Subkey: "Software\Classes\Bytelite.Source\shell\vscode\command"; ValueType: string; ValueData: """{code:VSCodePath}"" ""%1"""; Tasks: assoc; Check: HaveVSCode

[Icons]
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"

[Code]
var
  CodeExe: string;

function FindVSCode: string;
var Candidates: array of string; I: Integer;
begin
  SetArrayLength(Candidates, 3);
  Candidates[0] := ExpandConstant('{localappdata}\Programs\Microsoft VS Code\Code.exe');
  Candidates[1] := ExpandConstant('{autopf}\Microsoft VS Code\Code.exe');
  Candidates[2] := ExpandConstant('{commonpf64}\Microsoft VS Code\Code.exe');
  Result := '';
  for I := 0 to 2 do
    if FileExists(Candidates[I]) then begin Result := Candidates[I]; Exit; end;
end;

function HaveVSCode: Boolean;
begin
  if CodeExe = '' then CodeExe := FindVSCode;
  Result := CodeExe <> '';
end;

function VSCodePath(Param: string): string;
begin
  HaveVSCode;
  Result := CodeExe;
end;

function PathKey: string;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

function PathRoot: Integer;
begin
  if IsAdminInstallMode then Result := HKLM else Result := HKCU;
end;

function NeedsPath(Dir: string): Boolean;
var P: string;
begin
  if not RegQueryStringValue(PathRoot, PathKey, 'Path', P) then P := '';
  Result := Pos(';' + Lowercase(Dir) + ';', ';' + Lowercase(P) + ';') = 0;
end;

procedure AddPath(Dir: string);
var P: string;
begin
  if not RegQueryStringValue(PathRoot, PathKey, 'Path', P) then P := '';
  if (P <> '') and (Copy(P, Length(P), 1) <> ';') then P := P + ';';
  RegWriteExpandStringValue(PathRoot, PathKey, 'Path', P + Dir);
end;

procedure RemovePath(Dir: string);
var P: string; I: Integer;
begin
  if not RegQueryStringValue(PathRoot, PathKey, 'Path', P) then Exit;
  P := ';' + P + ';';
  I := Pos(';' + Lowercase(Dir) + ';', Lowercase(P));
  if I = 0 then Exit;
  Delete(P, I, Length(Dir) + 1);
  P := Copy(P, 2, Length(P) - 2);
  RegWriteExpandStringValue(PathRoot, PathKey, 'Path', P);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addpath') then
    if NeedsPath(ExpandConstant('{app}\bin')) then
      AddPath(ExpandConstant('{app}\bin'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    RemovePath(ExpandConstant('{app}\bin'));
end;
