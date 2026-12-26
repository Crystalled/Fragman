#ifndef AppVersion
  #error AppVersion is not defined. Run packaging\build-installer.ps1.
#endif
#ifndef StageDir
  #define StageDir "..\dist\stage"
#endif

#define AppName "Fragman"
#define AppExe "Fragman.exe"
#define AppGuid "{6F1C2B8E-4E7A-4C55-9D1E-3A2B7C9E5F41}"

[Setup]
AppId={{#AppGuid}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Crystalled
AppPublisherURL=https://github.com/Crystalled/Fragman
AppCopyright=Copyright (C) 2026 Crystalled
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UsePreviousGroup=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\dist
OutputBaseFilename={#AppName}-Setup-{#AppVersion}
SetupIconFile=..\assets\fragman.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
Compression=lzma2/max
SolidCompression=yes
LZMAUseSeparateProcess=yes
CloseApplications=force
RestartApplications=no
WizardStyle=modern dark windows11 hidebevels
WizardBackColor=#0b0b0c
WizardImageBackColor=#0b0b0c
WizardImageFile=wizard\large_1x.bmp,wizard\large_2x.bmp
WizardSmallImageFile=wizard\small_1x.bmp,wizard\small_2x.bmp
WizardImageStretch=no
ShowLanguageDialog=auto
VersionInfoVersion={#AppVersion}
VersionInfoDescription={#AppName} Setup

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"

[CustomMessages]
english.CloseFailed=Fragman is still running. Right-click its icon next to the clock, choose Quit, then try again.
turkish.CloseFailed=Fragman hâlâ çalışıyor. Saatin yanındaki simgesine sağ tıklayıp Çıkış'ı seçin, sonra yeniden deneyin.
english.RemoveOldFailed=An older version is installed for all users and has to be removed first. Allow the Windows permission prompt, or uninstall ClipStudio from the Windows settings, then try again. Your clips and settings are kept.
turkish.RemoveOldFailed=Tüm kullanıcılar için kurulmuş eski bir sürüm var ve önce kaldırılması gerekiyor. Windows izin penceresini onaylayın veya ClipStudio'yu Windows ayarlarından kaldırıp yeniden deneyin. Klipleriniz ve ayarlarınız korunur.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
Type: filesandordirs; Name: "{app}\.update"
Type: filesandordirs; Name: "{app}\qml"
Type: filesandordirs; Name: "{app}\obs-plugins"
Type: filesandordirs; Name: "{app}\data"
; Up to 0.1.4 the application was called ClipStudio.
Type: files; Name: "{autoprograms}\ClipStudio\*.lnk"
Type: dirifempty; Name: "{autoprograms}\ClipStudio"
Type: files; Name: "{autodesktop}\ClipStudio.lnk"

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\.update"

[Code]
const
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#AppGuid}_is1';

// The app lives in the tray, where it is easily overlooked, and keeps its files locked.
function CloseApp(const ExeName: String): Boolean;
var
  Command: String;
  ResultCode, I: Integer;
begin
  Result := True;
  Command := '/F /IM ' + ExeName;
  for I := 1 to 20 do
  begin
    if not Exec(ExpandConstant('{sys}\taskkill.exe'), Command, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      Exit;
    // Not running, or gone since the last round.
    if ResultCode = 128 then
      Exit;
    // Running as administrator.
    if (ResultCode <> 0) and (I = 1) then
      ShellExec('runas', ExpandConstant('{sys}\taskkill.exe'), Command, '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Sleep(250);
  end;
  Result := False;
end;

// Versions up to 0.1.2 could be installed for all users. Those copies cannot
// update themselves, so they are replaced instead of leaving two behind.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Uninstaller: String;
  ResultCode, I: Integer;
begin
  Result := '';
  if not (CloseApp('{#AppExe}') and CloseApp('ClipStudio.exe')) then
  begin
    Result := CustomMessage('CloseFailed');
    Exit;
  end;
  if not RegQueryStringValue(HKLM64, UninstallKey, 'UninstallString', Uninstaller) then
    Exit;
  Uninstaller := RemoveQuotes(Uninstaller);
  if FileExists(Uninstaller) then
  begin
    if ShellExec('runas', Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
      for I := 1 to 120 do
      begin
        if not RegKeyExists(HKLM64, UninstallKey) then
          Exit;
        Sleep(500);
      end;
  end;
  Result := CustomMessage('RemoveOldFailed');
end;

// The app keeps this setting in step with its logon task, which only an administrator can see.
// The settings stay for the next installation, which starts without the task.
procedure RemoveLogonTask(const SettingsFile: String);
var
  Text, Setting, Off: AnsiString;
  I, Same, ResultCode: Integer;
begin
  if not LoadStringFromFile(SettingsFile, Text) then
    Exit;
  // Byte by byte, because the paths in the file are UTF-8.
  Setting := '"runAsAdmin": true';
  Off := '"runAsAdmin":false';
  Same := 0;
  I := 0;
  while (Same < Length(Setting)) and (I < Length(Text)) do
  begin
    I := I + 1;
    if Text[I] = Setting[Same + 1] then
      Same := Same + 1
    else if Text[I] = Setting[1] then
      Same := 1
    else
      Same := 0;
  end;
  if Same < Length(Setting) then
    Exit;
  if not ShellExec('runas', ExpandConstant('{sys}\schtasks.exe'), '/Delete /F /TN "ClipStudioElevatedAutostart"', '',
      SW_HIDE, ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0) then
    Exit;
  for Same := 1 to Length(Off) do
    Text[I - Length(Off) + Same] := Off[Same];
  SaveStringToFile(SettingsFile, Text, False);
end;

// Automatic updates can add files the uninstaller does not know about.
// files.txt always lists the installed version.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Lines: TArrayOfString;
  I: Integer;
  Path: String;
begin
  if CurUninstallStep <> usUninstall then
    Exit;
  CloseApp('{#AppExe}');
  RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', '{#AppName}');
  RemoveLogonTask(ExpandConstant('{localappdata}\{#AppName}\{#AppName}\config.json'));
  RemoveLogonTask(ExpandConstant('{localappdata}\ClipStudio\ClipStudio\config.json'));
  if not LoadStringsFromFile(ExpandConstant('{app}\files.txt'), Lines) then
    Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do
  begin
    Path := Trim(Lines[I]);
    if (Path = '') or (Pos('..', Path) > 0) or (Pos(':', Path) > 0) then
      Continue;
    StringChangeEx(Path, '/', '\', True);
    Path := ExpandConstant('{app}\') + Path;
    DeleteFile(Path);
    RemoveDir(ExtractFileDir(Path));
  end;
end;
