; MicronSDR -- Windows installer (Inno Setup 6 or 7)
;
; Made after the installer of AetherSDR for OpenHPSDR by N7DDC
; (packaging\windows\installer-anan.iss): licence, user agreement, choice of
; the install folder, installation, registration of the program in Windows
; (Apps / Programs and Features), Start menu and desktop shortcuts, the
; Windows Firewall rules; for all users (Program Files) or only for me.
; Installing again replaces the previous version; the settings
; (%USERPROFILE%\MicronSDR) are never touched.
;
; Build (Inno Setup, https://jrsoftware.org/isinfo.php):
;   installer\build-installer.cmd [DEPLOY_DIR]
; or by hand:
;   ISCC /DAPP_VERSION=404 /DDEPLOY_DIR="C:\...\release" MicronSDR.iss
;
; DEPLOY_DIR is the folder the program runs from: MicronSDR.exe, its DLLs and
; the Qt plugin folders. The release folder of the Qt Creator build can be
; given as it is: the intermediate build files in it (*.o, moc_*, qrc_*, ...),
; the old DLLs not used any more and any Config / device *.cfg there (the
; author's own) are left out. Config_1.cfg of the installer is the one of
; this folder (the release settings without the personal ones).
;
; The drivers folder of DEPLOY_DIR (the FTDI setup CDM*.exe): installed with
; the program; when Windows has no FTDI driver the task "Install the USB
; driver" is offered and runs it.
;
; Optional: /DVC_RUNTIME_DIR="<folder with vcruntime140*.dll, msvcp140*.dll>"
; puts the Microsoft Visual C++ runtime next to the program (onnxruntime.dll
; and deepfilter.dll need it: DeepCW, DeepRTTY, DFNNR), so a computer without
; the VC++ Redistributable has them too.

#ifndef APP_VERSION
  #define APP_VERSION "0"
#endif
#ifndef DEPLOY_DIR
  #define DEPLOY_DIR "..\build\Desktop_Qt_6_12_0_MinGW_64_bit_Release\release"
#endif
#define APP_NAME "MicronSDR"
#define APP_EXE "MicronSDR.exe"
#define APP_ID "{3C8E1B52-7A4D-4F0E-9B61-5D2A9C4E7F13}"
; the USB driver of FTDI (D2XX) in the program's drivers folder (win64\drivers of the
; sources, copied there by the build): its setup executable, run by the installer
#define FTDI_SETUP ""
#define FtdiFind FindFirst(AddBackslash(DEPLOY_DIR) + "drivers\CDM*.exe", 0)
#if FtdiFind
  #define FTDI_SETUP FindGetFileName(FtdiFind)
  #expr FindClose(FtdiFind)
#endif
; the licence: next to the sources (the working folder) or in the root of the
; repository (sources in src\)
#if FileExists(AddBackslash(SourcePath) + "..\LICENSE")
  #define LICENSE_FILE "..\LICENSE"
  #define THIRD_PARTY_FILE "..\THIRD_PARTY.md"
#else
  #define LICENSE_FILE "..\..\LICENSE"
  #define THIRD_PARTY_FILE "..\..\THIRD_PARTY.md"
#endif

[Setup]
AppId={{#APP_ID}
AppName={#APP_NAME}
AppVersion=build {#APP_VERSION}
AppVerName={#APP_NAME} build {#APP_VERSION}
AppPublisher=N7DDC
AppPublisherURL=https://github.com/Dfinitski/MicronSDR
AppSupportURL=https://github.com/Dfinitski/MicronSDR/issues
AppUpdatesURL=https://github.com/Dfinitski/MicronSDR/releases
AppCopyright=Copyright (C) 2012 Expert Electronics; MicronSDR N7DDC
VersionInfoVersion=1.0.0.{#APP_VERSION}
VersionInfoProductName={#APP_NAME}
VersionInfoDescription={#APP_NAME} setup
; The user agreement is the page that must be accepted; the GPL is shown
; before it.
LicenseFile=user-agreement.txt
InfoBeforeFile={#LICENSE_FILE}
DefaultDirName={autopf}\{#APP_NAME}
DefaultGroupName={#APP_NAME}
DisableDirPage=no
UsePreviousAppDir=yes
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#APP_EXE}
UninstallDisplayName={#APP_NAME}
SetupIconFile=..\MainIcon.ico
OutputBaseFilename=MicronSDR-v{#APP_VERSION}-win64-setup
OutputDir=.
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
WizardImageFile=wizard-image.bmp
WizardSmallImageFile=wizard-small-image.bmp
DisableWelcomePage=no
; The choice at the start: for all users (Program Files, the default; the
; administrator is asked) or only for me (%LOCALAPPDATA%\Programs\MicronSDR,
; no administrator). The program writes next to itself (Options -> Save As:
; Config_N.cfg, the device configurations Micron_TRX.cfg / Micron_RX.cfg):
; in Program Files the users get the right to change its folder ([Dirs]).
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel2=This will install [name/ver] on your computer.%n%nMicronSDR is the control program of the Micron-TRX transceiver and the SDR-Micron receiver, on USB or remotely through micron-server.%n%nThe radio on USB needs the USB driver of FTDI (D2XX): when Windows has none, Setup offers to install it. It is recommended that you close all other applications before continuing.
FinishedLabel=It's time to get on the air.%n%nSetup has finished installing [name] on your computer. The application may be launched by selecting the installed shortcuts.%n%nYour settings are kept in the MicronSDR folder of your user profile.
FinishedLabelNoIcons=It's time to get on the air.%n%nSetup has finished installing [name] on your computer.%n%nYour settings are kept in the MicronSDR folder of your user profile.

[Dirs]
; an all-users install: the folder of the program writable for the users
Name: "{app}"; Permissions: users-modify; Check: IsAdminInstallMode

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
#if FTDI_SETUP != ""
; offered (and ticked) only when Windows has no FTDI D2XX driver (ftd2xx.dll)
Name: "ftdidriver"; Description: "Install the USB driver of Micron-TRX / SDR-Micron (FTDI D2XX)"; GroupDescription: "USB driver:"; Check: FtdiDriverMissing
#endif

[InstallDelete]
; Installing again replaces the previous version: its program files go first,
; so no file of an older build stays behind -- the DLLs, the Qt plugin folders
; (Qt loads every plugin it finds there) and the models. Only when this folder
; IS the previous install (IsOurPreviousFolder). The files the operator made
; here stay: Config_*.cfg, Micron_TRX.cfg / Micron_RX.cfg, Resources (own
; backgrounds may be in it).
Type: files; Name: "{app}\*.dll"; Check: IsOurPreviousFolder
Type: files; Name: "{app}\*.onnx"; Check: IsOurPreviousFolder
Type: files; Name: "{app}\*.onnx.json"; Check: IsOurPreviousFolder
Type: files; Name: "{app}\*.tar.gz"; Check: IsOurPreviousFolder
Type: filesandordirs; Name: "{app}\platforms"; Check: IsOurPreviousFolder
Type: filesandordirs; Name: "{app}\imageformats"; Check: IsOurPreviousFolder
Type: filesandordirs; Name: "{app}\iconengines"; Check: IsOurPreviousFolder
Type: filesandordirs; Name: "{app}\styles"; Check: IsOurPreviousFolder
Type: filesandordirs; Name: "{app}\tls"; Check: IsOurPreviousFolder

[Files]
Source: "{#DEPLOY_DIR}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "*.o,*.cpp,*.h,*.map,moc_*,qrc_*,ui_*,object_script.*,Makefile*,*.zip,*.log,*.pdb,*.cfg,*.sig,libfftw3f-3.dll,opengl32sw.dll,Qt6OpenGL*.dll,\debug\*"
#ifdef VC_RUNTIME_DIR
Source: "{#VC_RUNTIME_DIR}\vcruntime140*.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#VC_RUNTIME_DIR}\msvcp140*.dll"; DestDir: "{app}"; Flags: ignoreversion
#endif
; the default settings of a new computer; an existing one (the operator's own,
; made by the program) is kept
Source: "Config_1.cfg"; DestDir: "{app}"; Flags: onlyifdoesntexist uninsneveruninstall
Source: "{#LICENSE_FILE}"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#THIRD_PARTY_FILE}"; DestDir: "{app}"; DestName: "THIRD_PARTY.txt"; Flags: ignoreversion

[Icons]
Name: "{group}\{#APP_NAME}"; Filename: "{app}\{#APP_EXE}"
Name: "{group}\Uninstall {#APP_NAME}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#APP_NAME}"; Filename: "{app}\{#APP_EXE}"; Tasks: desktopicon

[Run]
; Windows Firewall, as AetherSDR's installer does it (one elevated step): the
; discovery of micron-server and the remote streams are UDP on every network,
; the TCP server (TCI) on domain and private networks only.
Filename: "{cmd}"; Parameters: "{code:FirewallParams}"; WorkingDir: "{sys}"; Verb: "runas"; StatusMsg: "Configuring Windows Firewall..."; Flags: shellexec runhidden waituntilterminated
#if FTDI_SETUP != ""
; the setup of FTDI as it is (it asks for the administrator itself)
Filename: "{app}\drivers\{#FTDI_SETUP}"; WorkingDir: "{app}\drivers"; StatusMsg: "Installing the USB driver (FTDI D2XX)..."; Tasks: ftdidriver; Verb: "runas"; Flags: shellexec waituntilterminated
#endif
Filename: "{app}\{#APP_EXE}"; Description: "Launch {#APP_NAME}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{cmd}"; Parameters: "/D /C ""netsh advfirewall firewall delete rule name=""{#APP_NAME} (TCP-In)"" & netsh advfirewall firewall delete rule name=""{#APP_NAME} (UDP-In)"""""; WorkingDir: "{sys}"; Verb: "runas"; Flags: shellexec runhidden waituntilterminated; RunOnceId: "RemoveFirewallRules"

[Code]
// The folder of the install this one replaces, from Inno's own uninstall
// record for this AppId (HKLM for an all-users install, HKCU per user).
function PreviousInstallDir(): String;
var
  Key, Dir: String;
begin
  Result := '';
  Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#APP_ID}_is1';
  if RegQueryStringValue(HKLM, Key, 'Inno Setup: App Path', Dir) or
     RegQueryStringValue(HKCU, Key, 'Inno Setup: App Path', Dir) then
    Result := Dir;
end;

// True only when the folder being installed to is the previous install's
// and it holds the program -- the only case where clearing it is safe.
function IsOurPreviousFolder(): Boolean;
var
  Prev, App: String;
begin
  Prev := RemoveBackslashUnlessRoot(PreviousInstallDir());
  App := RemoveBackslashUnlessRoot(ExpandConstant('{app}'));
  Result := (Prev <> '') and (CompareText(Prev, App) = 0)
            and FileExists(AddBackslash(App) + '{#APP_EXE}');
end;

// No FTDI D2XX driver in Windows: its ftd2xx.dll (System32, 64-bit) is missing
function FtdiDriverMissing(): Boolean;
begin
  Result := not FileExists(ExpandConstant('{sys}\ftd2xx.dll'));
end;

// The elevated firewall step, as one cmd.exe command line: delete the
// INBOUND rules of MicronSDR.exe first (also the block rule Windows leaves
// when its firewall prompt was dismissed), then allow UDP on every network
// and TCP on domain and private networks only (TCI is unauthenticated and can
// key the transmitter).
function FirewallParams(Param: String): String;
var
  App, Netsh, Cmd: String;
begin
  App := ExpandConstant('{app}');
  Netsh := '"' + ExpandConstant('{sys}') + '\netsh.exe" advfirewall firewall ';
  Cmd := Netsh + 'delete rule name=all dir=in program="' + App + '\{#APP_EXE}" >NUL 2>&1'
    + ' & ' + Netsh + 'add rule name="{#APP_NAME} (UDP-In)" dir=in action=allow program="' + App + '\{#APP_EXE}" enable=yes profile=any protocol=UDP'
    + ' && ' + Netsh + 'add rule name="{#APP_NAME} (TCP-In)" dir=in action=allow program="' + App + '\{#APP_EXE}" enable=yes profile=domain,private protocol=TCP';
  Result := '/D /C "' + Cmd + '"';
end;
