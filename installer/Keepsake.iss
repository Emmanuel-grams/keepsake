; Keepsake's installer (Inno Setup 7). Built by build.ps1 -Installer, after the program:
;   ISCC.exe /DAppVersion=1.0.0 installer\Keepsake.iss
; Installs for the current Windows account by default (no administrator prompt), into
; %LOCALAPPDATA%\Programs\Keepsake; the first page lets an administrator install it for everyone.
;
;   Keepsake-Setup-1.0.0.exe /VERYSILENT             installs quietly; Keepsake starts again if it was running
;   unins000.exe /VERYSILENT                            uninstalls quietly and keeps the (encrypted) history
;   unins000.exe /VERYSILENT /EraseHistory=yes          and erases it: overwritten, then deleted

#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#define AppName "Keepsake"
#define AppExe "Keepsake.exe"
#define AppGuid "{8B9270C3-15C3-4D15-976A-7BAB7797E3FA}"
#ifndef SrcDir
  #define SrcDir "..\dist\Keepsake"
#endif
; the icon is drawn by tools\draw_icon.py and kept in assets; the build copies it here, with the pictures that
; tools\makepictures.cpp makes from it
#define Gen "..\build\generated"

[Setup]
AppId={{#AppGuid}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=EG
AppComments=Keeps everything you copy, encrypted, on this PC
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
DisableDirPage=auto
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
OutputDir=..\releases
OutputBaseFilename=Keepsake-Setup-{#AppVersion}
SetupIconFile={#Gen}\keepsake.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
; Windows' own look, light or dark as Windows is, with Keepsake's pictures
WizardStyle=modern dynamic windows11 hidebevels
WizardImageFile={#Gen}\wizard-light-202.png,{#Gen}\wizard-light-269.png,{#Gen}\wizard-light-336.png,{#Gen}\wizard-light-403.png,{#Gen}\wizard-light-430.png,{#Gen}\wizard-light-534.png
WizardImageFileDynamicDark={#Gen}\wizard-dark-202.png,{#Gen}\wizard-dark-269.png,{#Gen}\wizard-dark-336.png,{#Gen}\wizard-dark-403.png,{#Gen}\wizard-dark-430.png,{#Gen}\wizard-dark-534.png
#define SmallImages Gen + "\wizard-small-58.png," + Gen + "\wizard-small-77.png," + Gen + "\wizard-small-97.png," + Gen + "\wizard-small-124.png," + Gen + "\wizard-small-159.png"
WizardSmallImageFile={#SmallImages}
; (without this, dark mode shows Inno Setup's own picture)
WizardSmallImageFileDynamicDark={#SmallImages}
Compression=lzma2/max
SolidCompression=yes
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
; Keepsake is asked to quit before its files are replaced (see [Code]); Windows' Restart Manager only if that fails
CloseApplications=yes
RestartApplications=no
; {app}\bin goes on the PATH, for "keepsake --paste 3" in a terminal: terminals opened after Setup know it
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
; only the first time: after that, Settings decides (General > Icon on the desktop), and an update never brings back an
; icon that was taken away
Name: "startup"; Description: "Start Keepsake when I sign in to Windows, so nothing I copy is missed"; GroupDescription: "When to run:"; Check: not IsUpgrade
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked; Check: not IsUpgrade

[Files]
Source: "{#SrcDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
; the same AppUserModelID as the program's, so Windows groups its window, pins and notifications with these
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; Comment: "Everything you copy, encrypted, on this PC"; AppUserModelID: "EG.Keepsake"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; AppUserModelID: "EG.Keepsake"; Tasks: desktopicon

[Registry]
; "keepsake" in Run (Win+R) and Start-Process opens it
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\{#AppExe}"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe}"; Flags: uninsdeletekey

[Run]
; as the person who started Setup, not as an administrator: it's their account that Keepsake starts with
Filename: "{app}\{#AppExe}"; Parameters: "--start-with-windows on"; Flags: runasoriginaluser; Tasks: startup
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent runasoriginaluser
; a quiet update: Keepsake goes on recording where it was
Filename: "{app}\{#AppExe}"; Parameters: "--hidden"; Flags: nowait skipifnotsilent runasoriginaluser; Check: WasRunning

; .keepsake files are Keepsake's to open from its first start (Settings > Files); the program sets that up for each
; Windows account, and the uninstaller's --uninstall takes it away again, with the start at sign-in.

[Code]
const
  HWND_MESSAGE = -3;

var
  StoppedForUpdate: Boolean;

// the program's message-only window, which listens for "Keepsake.Quit"
function FindWindowEx(Parent: INT_PTR; ChildAfter: HWND; ClassName, WindowName: String): HWND;
  external 'FindWindowExW@user32.dll stdcall';

function IsUpgrade: Boolean;
begin
  Result := RegKeyExists(HKA, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#AppGuid}_is1');
end;

function Running: Boolean;
begin
  Result := CheckForMutexes('Local\Keepsake.Running');
end;

function WasRunning: Boolean;
begin
  Result := StoppedForUpdate;
end;

// a running Keepsake saves what it has, locks the history and quits, so its files can be replaced
procedure QuitRunning;
var
  Wnd: HWND;
  Waited: Integer;
begin
  if not Running then
    Exit;
  Wnd := FindWindowEx(HWND_MESSAGE, 0, 'Keepsake.Host', 'Keepsake');
  if Wnd <> 0 then
    PostMessage(Wnd, RegisterWindowMessage('Keepsake.Quit'), 0, 0);
  Waited := 0;
  while Running and (Waited < 10000) do begin
    Sleep(100);
    Waited := Waited + 100;
  end;
  StoppedForUpdate := not Running;
end;

// the PATH of this Windows account, or of everyone's when it's installed for everyone
function EnvironmentKey: String;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

// where Dir starts in Paths, or 0; one entry, whatever its case
function PathEntry(Paths, Dir: String): Integer;
begin
  Result := Pos(';' + Uppercase(Dir) + ';', ';' + Uppercase(Paths) + ';');
end;

procedure AddToPath(Dir: String);
var
  Paths: String;
begin
  if not RegQueryStringValue(HKA, EnvironmentKey, 'Path', Paths) then
    Paths := '';
  if PathEntry(Paths, Dir) > 0 then
    Exit;
  if (Paths <> '') and (Paths[Length(Paths)] <> ';') then
    Paths := Paths + ';';
  RegWriteExpandStringValue(HKA, EnvironmentKey, 'Path', Paths + Dir);
end;

procedure RemoveFromPath(Dir: String);
var
  Paths: String;
  At: Integer;
begin
  if not RegQueryStringValue(HKA, EnvironmentKey, 'Path', Paths) then
    Exit;
  At := PathEntry(Paths, Dir);
  if At = 0 then
    Exit;
  // the entry, and the ";" before it (or after it, when it's the first)
  if At > 1 then
    Delete(Paths, At - 1, Length(Dir) + 1)
  else
    Delete(Paths, At, Length(Dir) + 1);
  RegWriteExpandStringValue(HKA, EnvironmentKey, 'Path', Paths);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    AddToPath(ExpandConstant('{app}\bin'));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  QuitRunning;
  if Running then
    Result := 'Keepsake is still running. Quit it from its icon in the notification area, then run Setup again.'
  else
    Result := '';
end;

// whether to keep the history: it stays encrypted, and a new install picks it up again
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Erase: Boolean;
  Params: String;
  Code: Integer;
begin
  if CurUninstallStep <> usUninstall then
    Exit;
  Erase := CompareText(ExpandConstant('{param:EraseHistory|no}'), 'yes') = 0;
  if not UninstallSilent then
    // (a line of [Code] can't start with "[": Inno Setup would take it for a new section)
    Erase := TaskDialogMsgBox('Keep your clipboard history?', 'It''s kept only on this PC.', mbConfirmation, MB_YESNO, [
      'Keep my history'#10'It stays here, encrypted, and Keepsake opens it again if you install it later.',
      'Erase my history'#10'It''s overwritten and deleted, with older locked histories and the settings. This can''t be undone.'], 0) = IDNO;
  // the program quits if it's running, stops starting with Windows, lets go of .keepsake files and, if asked, erases
  Params := '--uninstall';
  if Erase then
    Params := Params + ' --erase-data';
  Exec(ExpandConstant('{app}\{#AppExe}'), Params, '', SW_HIDE, ewWaitUntilTerminated, Code);
  RemoveFromPath(ExpandConstant('{app}\bin'));
end;
