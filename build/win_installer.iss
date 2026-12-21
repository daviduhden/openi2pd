; See the LICENSE file at the top of the project tree for copyright and
; license details.
;
; openi2pd: win installer.iss.
;
; Configures build and manual CI integration.
;

#define I2Pd_AppName "openi2pd"
#define I2Pd_Publisher "openi2pd contributors"

#ifndef I2Pd_Manual
  #error Pass the generated openi2pd.chm path as I2Pd_Manual
#endif
#ifndef I2Pd_TextVer
  #error Pass the product version as I2Pd_TextVer
#endif
#ifndef I2Pd_Ver
  #error Pass the four-part Windows version as I2Pd_Ver
#endif

[Setup]
AppName={#I2Pd_AppName}
AppVersion={#I2Pd_TextVer}
AppPublisher={#I2Pd_Publisher}

; DefaultDirName is retained for upgrade compatibility; the visible
; product name and all new artwork use openi2pd.
DefaultDirName={pf}\Open I2Pd
DefaultGroupName=openi2pd
UninstallDisplayIcon={app}\I2Pd.exe
OutputDir=.
OutputBaseFilename=setup_open-i2pd_v{#I2Pd_TextVer}

LicenseFile=..\LICENSE
SetupIconFile=..\Win32\openi2pd.ico

InternalCompressLevel=ultra64
Compression=lzma/ultra64
SolidCompression=true

ArchitecturesInstallIn64BitMode=x64
ExtraDiskSpaceRequired=15

AppID={{09F80FCB-ED87-4A5E-8539-16C38DFEC7F8}
AppVerName={#I2Pd_AppName}
AppCopyright=Copyright (C) 2013-2026, The PurpleI2P Project; Copyright (C) 2026, David Uhden Collado
AppPublisherURL=https://github.com/daviduhden/openi2pd
AppSupportURL=https://github.com/daviduhden/openi2pd/issues
AppUpdatesURL=https://github.com/daviduhden/openi2pd/releases

VersionInfoProductVersion={#I2Pd_Ver}
VersionInfoVersion={#I2Pd_Ver}

CloseApplications=yes

[Files]
Source: ..\LICENSE; DestDir: {app}; Flags: ignoreversion
Source: ..\NOTICE; DestDir: {app}; Flags: ignoreversion
Source: ..\build-output\stage32\i2pd.exe; DestDir: {app}; DestName: i2pd.exe; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\i2pd.exe; DestDir: {app}; DestName: i2pd.exe; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
Source: ..\build-output\stage32\i2pd-tui.exe; DestDir: {app}; DestName: i2pd-tui.exe; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\i2pd-tui.exe; DestDir: {app}; DestName: i2pd-tui.exe; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
Source: ..\build-output\stage32\tools_x32\*.exe; DestDir: {app}; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\tools_x64\*.exe; DestDir: {app}; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
Source: ..\build-output\stage32\*.dll; DestDir: {app}; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage32\runtime-licenses\*; DestDir: {app}\runtime-licenses; Flags: ignoreversion recursesubdirs createallsubdirs; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\*.dll; DestDir: {app}; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\runtime-licenses\*; DestDir: {app}\runtime-licenses; Flags: ignoreversion recursesubdirs createallsubdirs; Check: IsWin64; MinVersion: 10.0
Source: ..\tools\LICENSE; DestDir: {app}\tools; DestName: LICENSE.i2pd-tools; Flags: ignoreversion
Source: "{#I2Pd_Manual}"; DestDir: "{app}"; DestName: openi2pd.chm; Flags: ignoreversion
Source: ..\README.md; DestDir: {app}; DestName: Readme.txt; Flags: onlyifdoesntexist
Source: ..\contrib\i2pd.conf; DestDir: {userappdata}\i2pd; Flags: onlyifdoesntexist uninsneveruninstall
Source: ..\contrib\subscriptions.txt; DestDir: {userappdata}\i2pd; Flags: onlyifdoesntexist uninsneveruninstall
Source: ..\contrib\tunnels.conf; DestDir: {userappdata}\i2pd; Flags: onlyifdoesntexist uninsneveruninstall
Source: ..\contrib\certificates\*; DestDir: {userappdata}\i2pd\certificates; Flags: onlyifdoesntexist uninsneveruninstall recursesubdirs createallsubdirs
Source: ..\contrib\tunnels.d\*; DestDir: {userappdata}\i2pd\tunnels.d; Flags: onlyifdoesntexist uninsneveruninstall recursesubdirs createallsubdirs

[Icons]
Name: {group}\openi2pd; Filename: {app}\i2pd.exe
Name: "{group}\openi2pd Manual"; Filename: "{win}\hh.exe"; Parameters: """{app}\openi2pd.chm"""; WorkingDir: "{app}"
Name: {group}\Readme; Filename: {app}\Readme.txt

; Inno Setup removes its own installed files. Preserve operator files
; and other preexisting contents of the selected installation directory.
