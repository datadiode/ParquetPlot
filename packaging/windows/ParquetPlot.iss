; Compile with ISCC /DAppVersion=<version> /DAppSourceDir=<bundle> /O<output> ParquetPlot.iss
#ifndef AppVersion
  #error AppVersion must be supplied to the compiler
#endif
#ifndef AppSourceDir
  #error AppSourceDir must point to the bundled application directory
#endif

[Setup]
; Keep this ID stable so future installers upgrade the existing installation.
AppId={{FEFE138C-03CA-4777-94C7-06CD60A57628}
AppName=ParquetPlot
AppVersion={#AppVersion}
ArchiveExtraction=full
DefaultDirName={autopf}\ParquetPlot
PrivilegesRequired=admin
ArchitecturesInstallIn64BitMode=x64
PrivilegesRequiredOverridesAllowed=dialog
MinVersion=10.0
DisableProgramGroupPage=yes
UninstallDisplayName=ParquetPlot
UninstallDisplayIcon={app}\ParquetPlot.exe
LicenseFile={#AppSourceDir}\LICENSE
OutputBaseFilename=ParquetPlot-Windows-x64-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=yes

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; GroupDescription: "Shortcuts:"; Flags: unchecked

[Types]
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "tools"; Description: "Tool scripts (SPDX-License-Identifier: CC0-1.0)"; Types: custom
Name: "demo"; Description: "Demo files (SPDX-License-Identifier: AGPL-3.0-only)"; Types: custom
Name: "browser"; Description: "Iridium browser - a Chromium-based browser by NETitwork"; ExtraDiskSpaceRequired: 298004480; Types: custom

[Files]
Source: "{#AppSourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "*.pdb,\tools\*,\demo\*"
Source: "{#AppSourceDir}\tools\*"; DestDir: "{app}\tools\"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: tools
Source: "{#AppSourceDir}\demo\*"; DestDir: "{app}\demo\"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: demo

[Icons]
Name: "{autoprograms}\ParquetPlot"; Filename: "{app}\ParquetPlot.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\ParquetPlot"; Filename: "{app}\ParquetPlot.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
; Register as an Open With option without taking over the user's default app.
Root: HKA; Subkey: "Software\Classes\.parquet\OpenWithProgids"; ValueType: string; ValueName: "ParquetPlot.Parquet"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\ParquetPlot.Parquet"; ValueType: string; ValueData: "Parquet data file"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\ParquetPlot.Parquet\DefaultIcon"; ValueType: string; ValueData: """{app}\ParquetPlot.exe"",0"
Root: HKA; Subkey: "Software\Classes\ParquetPlot.Parquet\shell\open\command"; ValueType: string; ValueData: """{app}\ParquetPlot.exe"" ""%1"""
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\App Paths\ParquetPlot.exe"; ValueType: string; ValueData: "{app}\ParquetPlot.exe"; Flags: uninsdeletekey

[Run]
Filename: "{app}\ParquetPlot.exe"; Description: "Launch ParquetPlot"; Flags: nowait postinstall skipifsilent runasoriginaluser

[Code]
{ ---- VCRedist processing code ----- }
// Marginally modified from https://www.stefanobordoni.cloud/howto-include-visual-c-rtl-in-a-inno-setup-kit/
// minimal RTL version required (default: 14.23.27820.0)
// minimal VC2019 RTL version: 14.29.30133.0
// minimal VC2022 RTL version: 14.32.31326.0
const
  VCRTL_MIN_V1 = 14;
  VCRTL_MIN_V2 = 32;
  VCRTL_MIN_V3 = 31326;
  VCRTL_MIN_V4 = 0;

// check if the needed RTL 32/64 bits is installed (by looking the registry)
function RTL_IsNeeded(bUse64BitsRTL: Boolean): Boolean;
var
  sRegKey: string;
  v1: Cardinal;
  v2: Cardinal;
  v3: Cardinal;
  v4: Cardinal;
begin
  // is it running on 64 bits OS?
  if IsWin64 then begin
    sRegKey := 'SOFTWARE\WOW6432Node\Microsoft\VisualStudio\14.0\VC\Runtimes\';
    // need 64 bits RTL?
    if bUse64BitsRTL then
      sRegKey := sRegKey + 'x64'
    else
      sRegKey := sRegKey + 'x86'
  end
  // else we have only 32 bits RTL on 32 bits OS...
  else if not bUse64BitsRTL then
    sRegKey := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\X86';
  // if we have a key, let's check it
  if ((sRegKey <> '')
      and RegQueryDWordValue(HKEY_LOCAL_MACHINE, sRegKey, 'Major', v1)
      and RegQueryDWordValue(HKEY_LOCAL_MACHINE, sRegKey, 'Minor', v2)
      and RegQueryDWordValue(HKEY_LOCAL_MACHINE, sRegKey, 'Bld', v3)
      and RegQueryDWordValue(HKEY_LOCAL_MACHINE, sRegKey, 'RBld', v4)) then
  begin
    Log('VC 2015-2022 Redist version: ' + IntToStr(v1) + '.' + IntToStr(v2) + '.' + IntToStr(v3) + '.' + IntToStr(v4));
    { Version info was found. Return true if later or equal to our
       minimal required version RTL_MIN_Vx }
    Result :=
        not ((v1 > VCRTL_MIN_V1)
            or ((v1 = VCRTL_MIN_V1)
                and ((v2 > VCRTL_MIN_V2)
                    or ((v2 = VCRTL_MIN_V2)
                        and ((v3 > VCRTL_MIN_V3) or ((v3 = VCRTL_MIN_V3) and (v4 >= VCRTL_MIN_V4)))))));
  end
  else
    Result := TRUE;
end;

// onDownload event handler
function OnDownloadProgress(const Url, FileName: string; const Progress, ProgressMax: Int64): Boolean;
begin
  if Progress = ProgressMax then
    Log(Format('Successfully downloaded file to {tmp}: %s', [FileName]));
  Result := TRUE;
end;

// download and install the requested RTL 32/64 bits
function RTL_DownloadAndInstall(bUse64BitsRTL: Boolean; var NeedsRestart: Boolean): string;
var
  ret_code: Integer;
  sFile: string;
  sSetupFile: string;
  DownloadPage: TDownloadWizardPage;
begin
  DownloadPage :=
      CreateDownloadPage(
          SetupMessage(msgWizardPreparing),
          'Needed Visual Studio C++ Runtime files...',
          @OnDownloadProgress
      );
  DownloadPage.Clear;
  if bUse64BitsRTL then
    sSetupFile := 'VC_redist.x64.exe'
  else
    sSetupfile := 'VC_redist.x86.exe';
  DownloadPage.Add('https://aka.ms/vs/17/release/' + sSetupFile, sSetupFile, '');
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;
      { run the downloaded setup files }
      sFile := ExpandConstant('{tmp}\' + sSetupFile);
      Log(Format('- starting: %s', [sFile]));
      DownloadPage.SetText('installing package...', sSetupFile);
      if not Exec(sFile, '/install /passive /norestart', '', SW_SHOW, ewWaitUntilTerminated, ret_code)
          or ((ret_code <> 0) and (ret_code <> 1638) and (ret_code <> 3010)) then
        Result := Format('VC++ runtime installation failed (code %d).', [ret_code])
      else if ret_code = 3010 then
        NeedsRestart := True;
      Log(Format('- done : %u', [ret_code]));
    except
      Result := AddPeriod(GetExceptionMessage);
    end;
  finally
    DownloadPage.Hide;
  end;
end;

// download and install the Iridium browser
function Iridium_DownloadAndInstall(var NeedsRestart: Boolean): string;
var
  ret_code: Integer;
  sFile: string;
  sSetupFile: string;
  DownloadPage: TDownloadWizardPage;
begin
  DownloadPage :=
      CreateDownloadPage(
          SetupMessage(msgWizardPreparing),
          'Iridium browser...',
          @OnDownloadProgress
      );
  DownloadPage.Clear;
  sSetupFile := 'tis-iridium-browser_116.0.0-4_x64_windows_10_PROD.wapt';
  DownloadPage.Add('https://wapt.tranquil.it/store/en/wapt/' + sSetupFile, sSetupFile, '1b9bd9c9cc5eda7beb5f1da1e05e14a4900f1c6bceb846e243fe1d6ae82bef91');
  DownloadPage.Show;
  try
    try
      DownloadPage.Download;
      { run the downloaded setup files }
      sFile := ExpandConstant('{tmp}\' + sSetupFile);
      Log(Format('- starting: %s', [sFile]));
      DownloadPage.SetText('unzipping package...', sSetupFile);
      ExtractArchive(sFile, ExpandConstant('{tmp}'), '', true, nil);
      // https://learn.microsoft.com/en-us/windows/win32/msi/error-codes
      if not Exec('msiexec.exe', ExpandConstant('/I "{tmp}\iridiumbrowser-latest-x64.msi" /passive'), '', SW_SHOWNORMAL, ewWaitUntilTerminated, ret_code)
          or ((ret_code <> 0) and (ret_code <> 1638) and (ret_code <> 3010)) then
        Result := Format('Iridium browser installation failed (code %d).', [ret_code])
      else if ret_code = 3010 then
        NeedsRestart := True;
      Log(Format('- done : %u', [ret_code]));
    except
      Result := AddPeriod(GetExceptionMessage);
    end;
  finally
    DownloadPage.Hide;
  end;
end;

(*
Source - https://stackoverflow.com/a/37796528
Posted by Martin Prikryl, modified by community. See post 'Timeline' for change history
Retrieved 2026-12-26, License - CC BY-SA 4.0
*)

[Code]

var
  LastMouse: TPoint;
  CompLabel: TLabel;

function GetCursorPos(var lpPoint: TPoint): BOOL;
  external 'GetCursorPos@user32.dll stdcall';
function SetTimer(
  hWnd: longword; nIDEvent, uElapse: LongWord; lpTimerFunc: LongWord): LongWord;
  external 'SetTimer@user32.dll stdcall';
function ScreenToClient(hWnd: HWND; var lpPoint: TPoint): BOOL;
  external 'ScreenToClient@user32.dll stdcall';
function ClientToScreen(hWnd: HWND; var lpPoint: TPoint): BOOL;
  external 'ClientToScreen@user32.dll stdcall';
function ListBox_GetItemRect(
  const hWnd: HWND; const Msg: Integer; Index: LongInt;
  var Rect: TRect): LongInt;
  external 'SendMessageW@user32.dll stdcall';  

const
  LB_GETITEMRECT = $0198;
  LB_GETTOPINDEX = $018E;

function FindControl(Parent: TWinControl; P: TPoint): TControl;
var
  Control: TControl;
  WinControl: TWinControl;
  I: Integer;
  P2: TPoint;
begin
  for I := 0 to Parent.ControlCount - 1 do
  begin
    Control := Parent.Controls[I];
    if Control.Visible and
       (Control.Left <= P.X) and (P.X < Control.Left + Control.Width) and
       (Control.Top <= P.Y) and (P.Y < Control.Top + Control.Height) then
    begin
      if Control is TWinControl then
      begin
        P2 := P;
        ClientToScreen(Parent.Handle, P2);
        WinControl := TWinControl(Control);
        ScreenToClient(WinControl.Handle, P2);
        Result := FindControl(WinControl, P2);
        if Result <> nil then Exit;
      end;

      Result := Control;
      Exit;
    end;
  end;

  Result := nil;
end;

function PointInRect(const Rect: TRect; const Point: TPoint): Boolean;
begin
  Result :=
    (Point.X >= Rect.Left) and (Point.X <= Rect.Right) and
    (Point.Y >= Rect.Top) and (Point.Y <= Rect.Bottom);
end;

function ListBoxItemAtPos(ListBox: TCustomListBox; Pos: TPoint): Integer;
var
  Count: Integer;
  ItemRect: TRect;
begin
  Result := SendMessage(ListBox.Handle, LB_GETTOPINDEX, 0, 0);
  Count := ListBox.Items.Count;
  while Result < Count do
  begin
    ListBox_GetItemRect(ListBox.Handle, LB_GETITEMRECT, Result, ItemRect);
    if PointInRect(ItemRect, Pos) then Exit;
    Inc(Result);
  end;
  Result := -1;
end;

procedure HoverComponentChanged(Item: Integer);
var 
  Description: string;
begin
  case Item of
    0: Description := 'Scripts to combine signals and plot the results alongside their inputs, '
                    + 'or present comprehensive and interactive vizualizations in a web browser.';
    1: Description := 'Example .parquet files created from the data samples found at '
                    + 'https://github.com/ernestcr/ECR-LSTM-Neural-Network-for-Time-Series-Prediction.';
    2: Description := 'Discontinued web browser from year 2023, being the preferred choice for its inability '
                    + 'to lose any command line options relied upon for blocking HTTP requests from elsewhere.';
  else
    Description := 'Move your mouse over a component to see its description.';
  end;
  CompLabel.Caption := Description;
end;

procedure HoverTimerProc(
  H: LongWord; Msg: LongWord; IdEvent: LongWord; Time: LongWord);
var
  P: TPoint;
  Control: TControl; 
  Item: Integer;
begin
  GetCursorPos(P);
  if P <> LastMouse then // just optimization
  begin
    LastMouse := P;
    ScreenToClient(WizardForm.Handle, P);

    if (P.X < 0) or (P.Y < 0) or
       (P.X > WizardForm.ClientWidth) or (P.Y > WizardForm.ClientHeight) then
    begin
      Control := nil;
    end
      else
    begin
      Control := FindControl(WizardForm, P);
    end;

    Item := -1;
    if (Control = WizardForm.ComponentsList) and
       (not WizardForm.TypesCombo.DroppedDown) then
    begin
      P := LastMouse;
      ScreenToClient(WizardForm.ComponentsList.Handle, P);
      Item := ListBoxItemAtPos(WizardForm.ComponentsList, P);
    end;

    HoverComponentChanged(Item);
  end;
end;

procedure InitializeWizard();
begin
  SetTimer(0, 0, 50, CreateCallback(@HoverTimerProc));

  CompLabel := TLabel.Create(WizardForm);
  CompLabel.Parent := WizardForm.SelectComponentsPage;
  CompLabel.Left := WizardForm.ComponentsList.Left;
  CompLabel.Width := WizardForm.ComponentsList.Width;
  CompLabel.Height := ScaleY(32);
  CompLabel.Top :=
    WizardForm.ComponentsList.Top + WizardForm.ComponentsList.Height -
    CompLabel.Height;
  CompLabel.AutoSize := False;
  CompLabel.WordWrap := True;
  CompLabel.Anchors := [akLeft, akRight, akBottom];

  WizardForm.ComponentsList.Height :=
    WizardForm.ComponentsList.Height - CompLabel.Height - ScaleY(8);
end;

function PrepareToInstall(var NeedsRestart: Boolean): string;
begin
  if RTL_IsNeeded(Is64BitInstallMode) then
    Result := RTL_DownloadAndInstall(Is64BitInstallMode, NeedsRestart);
  if (Result = '') and WizardIsComponentSelected('browser') and not RegKeyExists(HKEY_CLASSES_ROOT, 'IridiumHTML\Application') then
    Result := Iridium_DownloadAndInstall(NeedsRestart);
end;
