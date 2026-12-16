#ifndef StageDir
#error StageDir is required
#endif
#ifndef BuildId
#error BuildId is required
#endif
#ifndef OutputDir
#error OutputDir is required
#endif
#ifndef ProductVersion
#error ProductVersion is required; build through build-installer.ps1
#endif
#define ProductGuid "{0B389081-A6A2-4FD5-9D72-F86168521578}"
[Setup]
#ifdef Sandbox
AppId={{9B4D49DD-AF97-493F-900B-B0E418D499C9}
AppName=Tamago Installer Sandbox
PrivilegesRequired=lowest
DefaultDirName={%USERPROFILE}\tmp\codex\tamago-installer-sandbox-{#BuildId}
OutputBaseFilename=TamagoForWindows-Sandbox
#else
AppId={{0B389081-A6A2-4FD5-9D72-F86168521578}
AppName=Tamago for Windows
PrivilegesRequired=admin
DefaultDirName={autopf}\TamagoForWindows
OutputBaseFilename=TamagoForWindows-Setup-{#ProductVersion}
#endif
AppVersion={#ProductVersion}
VersionInfoVersion={#ProductVersion}.0
AppPublisher=Tamago for Windows project
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19041
DisableDirPage=yes
DisableProgramGroupPage=yes
DefaultGroupName=Tamago for Windows
OutputDir={#OutputDir}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no
AlwaysRestart=no
AllowNoIcons=yes
SetupLogging=yes
SetupIconFile={#SourcePath}\..\assets\icon\tamago.ico
UninstallDisplayName=Tamago for Windows
UninstallDisplayIcon={app}\versions\{#BuildId}\wnn_settings.exe
InfoBeforeFile={#StageDir}\FIRST-STEPS.txt
[Languages]
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"
[Files]
Source: "{#StageDir}\deploy.ps1"; DestDir: "{tmp}"; Flags: dontcopy
Source: "{#StageDir}\*"; DestDir: "{app}\versions\{#BuildId}"; Flags: ignoreversion onlyifdoesntexist recursesubdirs createallsubdirs
#ifndef Sandbox
[Icons]
Name: "{group}\Tamago for Windows の設定"; Filename: "{app}\versions\{#BuildId}\wnn_settings.exe"
Name: "{group}\Tamago for Windows の単語登録"; Filename: "{app}\versions\{#BuildId}\x64\wnn_word_register.exe"
Name: "{group}\はじめに"; Filename: "{app}\versions\{#BuildId}\FIRST-STEPS.txt"
[Run]
Filename: "{app}\versions\{#BuildId}\wnn_settings.exe"; Description: "このユーザーの接続・辞書設定を開く"; Flags: postinstall nowait skipifsilent runasoriginaluser
#endif
[Code]
const
  TipClass = 'Software\Classes\CLSID\{AEBDC380-DA2D-4D0D-A970-81824437D2A1}\InprocServer32';
function DevelopmentMigration: Boolean;
begin
  Result := ExpandConstant('{param:DeveloperMigration|0}') = '1';
end;
function PowerShellCommand(VersionDirectory, Action: String): String;
begin
  Result := '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + VersionDirectory + '\deploy.ps1" -Action ' + Action + ' -VersionDirectory "' + VersionDirectory + '"';
  if DevelopmentMigration then Result := Result + ' -MigrateDevelopment';
end;
function RunDeployment(VersionDirectory, Action: String): Boolean;
var Code: Integer;
begin
  Result := Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    PowerShellCommand(VersionDirectory, Action), '', SW_HIDE, ewWaitUntilTerminated, Code);
  if Result then Result := Code = 0;
  Log('Tamago deployment ' + Action + ': exit ' + IntToStr(Code));
end;
function PrepareToInstall(var NeedsRestart: Boolean): String;
#ifndef Sandbox
var Path, Previous, Expected, Command: String; Code: Integer;
#endif
begin
  Result := '';
#ifndef Sandbox
  RegQueryStringValue(HKLM64, 'Software\TamagoForWindows', 'VersionDirectory', Previous);
  if (Previous <> '') and (Pos(Lowercase(ExpandConstant('{app}\versions\')), Lowercase(Previous)) <> 1) then
  begin
    Result := '既存の導入記録を確認できません。現在のIMEは変更しません。'; Exit;
  end;
  if DevelopmentMigration and (Previous = '') then
  begin
    ExtractTemporaryFile('deploy.ps1');
    Command := '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "& { . ''' + ExpandConstant('{tmp}\deploy.ps1') + '''; $paths=@{x64=Get-TamagoCom ''x64''; x86=Get-TamagoCom ''x86''}; $null=Get-TamagoDevelopment $paths }"';
    if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'), Command, '', SW_HIDE, ewWaitUntilTerminated, Code) then
      Result := '開発版の移行前検査を開始できません。'
    else if Code <> 0 then Result := '開発版の登録・ファイル・利用者を検証できません。現在のIMEは変更しません。';
    Exit;
  end;
  if RegQueryStringValue(HKLM64, TipClass, '', Path) then
  begin
    Expected := Previous + '\x64\wnn_experimental_ime.dll';
    if (Previous = '') or (CompareText(Path, Expected) <> 0) then
    begin
      Result := '開発用または別のWnn IMEが導入済みです。このSetupは新しい端末用です。現在のIMEは変更しません。'; Exit;
    end;
  end;
  if RegQueryStringValue(HKLM32, TipClass, '', Path) then
  begin
    Expected := Previous + '\x86\wnn_experimental_ime.dll';
    if (Previous = '') or (CompareText(Path, Expected) <> 0) then
      Result := '開発用または別の32bit Wnn IMEが導入済みです。現在のIMEは変更しません。';
  end;
  if (Result = '') and (Previous <> '') and not RunDeployment(Previous, 'CheckOnly') then
    Result := '既存の導入ファイルを検証できません。更新を中止しました。';
#endif
end;
procedure CurStepChanged(CurStep: TSetupStep);
var Directory: String; RuntimeExit: Integer;
begin
  if CurStep = ssPostInstall then
  begin
    Directory := ExpandConstant('{app}\versions\{#BuildId}');
#ifdef Sandbox
    if not RunDeployment(Directory, 'CheckOnly') then
#else
    if not RunDeployment(Directory, 'Install') then
#endif
      RaiseException('IMEの導入確認に失敗しました。Setupのログを確認してください。');
#ifndef Sandbox
    if not ExecAsOriginalUser(Directory + '\x64\wnn_broker.exe', '--configure', '', SW_HIDE, ewWaitUntilTerminated, RuntimeExit) then
      RaiseException('通常権限の通信窓口を起動できません。設定画面で「このユーザーでIMEを有効化」を再実行してください。');
    if RuntimeExit <> 0 then
      RaiseException('通信窓口の設定に失敗しました。普段のユーザーの通常権限で設定画面を開き、有効化を再実行してください。');
#endif
  end;
end;
#ifndef Sandbox
var CurrentVersionDirectory: String;
function InitializeUninstall: Boolean;
var Path: String;
begin
  RegQueryStringValue(HKLM64, 'Software\TamagoForWindows', 'VersionDirectory', CurrentVersionDirectory);
  if CurrentVersionDirectory = '' then
  begin
    { 登録前に失敗した導入のファイルは、無関係のCOMを触らずに除去できる。 }
    Result := True;
    if RegQueryStringValue(HKLM64, TipClass, '', Path) then
      if Pos(Lowercase(ExpandConstant('{app}\versions\')), Lowercase(Path)) = 1 then Result := False;
    if RegQueryStringValue(HKLM32, TipClass, '', Path) then
      if Pos(Lowercase(ExpandConstant('{app}\versions\')), Lowercase(Path)) = 1 then Result := False;
  end else
  begin
    Result := Pos(Lowercase(ExpandConstant('{app}\versions\')), Lowercase(CurrentVersionDirectory)) = 1;
    if Result then Result := RunDeployment(CurrentVersionDirectory, 'CheckOnly');
  end;
  if not Result then MsgBox('現在の導入を検証できないため、削除しません。', mbError, MB_OK);
end;
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and (CurrentVersionDirectory <> '') then
    if not RunDeployment(CurrentVersionDirectory, 'Uninstall') then
      RaiseException('IME登録の解除に失敗しました。ファイルは保持します。');
end;
#endif
