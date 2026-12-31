; See the LICENSE file at the top of the project tree for copyright and
; license details.
;
; Package the native router, terminal client and offline manual.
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

; Distinct per-application ICO binaries are pending generation from the
; canonical application SVGs under assets/branding/icons/app/ (see the
; pending icon generation note in build/CMakeLists.txt). When a generated
; Win32/openi2pd-<app>.ico exists, install it and use it for that
; application's shortcut; otherwise retain the existing i2pd.exe icon
; fallback. The installer identity and artifact names stay unchanged.
#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-tui.ico"
  #define I2Pd_TuiIcon "{app}\openi2pd-tui.ico"
  #define I2Pd_HasTuiIcon
#else
  #define I2Pd_TuiIcon "{app}\i2pd.exe"
#endif
#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-mail.ico"
  #define I2Pd_MailIcon "{app}\openi2pd-mail.ico"
  #define I2Pd_HasMailIcon
#else
  #define I2Pd_MailIcon "{app}\i2pd.exe"
#endif
#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-irc.ico"
  #define I2Pd_IrcIcon "{app}\openi2pd-irc.ico"
  #define I2Pd_HasIrcIcon
#else
  #define I2Pd_IrcIcon "{app}\i2pd.exe"
#endif

[Setup]
AppName={#I2Pd_AppName}
AppVersion={#I2Pd_TextVer}
AppPublisher={#I2Pd_Publisher}

; DefaultDirName is retained for upgrade compatibility; the visible
; product name and all new artwork use openi2pd.
DefaultDirName={pf}\Open I2Pd
DefaultGroupName=openi2pd
UninstallDisplayIcon={app}\i2pd.exe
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

; Keep English first for unsupported locales. Inno Setup 6.3 added
; BOM-less UTF-8 support. Older compilers retain the English setup.
; Use only translations already installed with this compiler.
[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
#if PREPROCVER >= 0x06030000
  #ifexist AddBackslash(CompilerPath) + "Languages\Spanish.isl"
    #define I2Pd_Spanish
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
  #endif
  #ifexist AddBackslash(CompilerPath) + "Languages\Russian.isl"
    #define I2Pd_Russian
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
  #endif
  #ifexist AddBackslash(CompilerPath) + "Languages\ChineseSimplified.isl"
    #define I2Pd_ChineseSimplified
Name: "zhHans"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
  #endif
#endif

[CustomMessages]
en.RouterHint=Start the openi2pd router
en.ConsoleHint=Monitor and control your running openi2pd router in a terminal
en.MailHint=Open the standalone openi2pd mail client
en.IrcHint=Open the openi2pd IRC client
en.ManualHint=Open the offline openi2pd manual in English
en.ReadmeHint=Read the openi2pd project overview in English
#ifdef I2Pd_Spanish
es.RouterHint=Inicia el router openi2pd
es.ConsoleHint=Supervisa y controla desde el terminal tu router openi2pd en ejecución
es.MailHint=Abre el cliente de correo independiente de openi2pd
es.IrcHint=Abre el cliente IRC de openi2pd
es.ManualHint=Abre el manual local de openi2pd en inglés
es.ReadmeHint=Lee la presentación del proyecto openi2pd en inglés
#endif
#ifdef I2Pd_Russian
ru.RouterHint=Запустить маршрутизатор openi2pd
ru.ConsoleHint=Следите за работой маршрутизатора openi2pd и управляйте им в терминале
ru.MailHint=Открыть отдельный почтовый клиент openi2pd
ru.IrcHint=Открыть IRC-клиент openi2pd
ru.ManualHint=Открыть локальное руководство по openi2pd на английском языке
ru.ReadmeHint=Прочитать описание проекта openi2pd на английском языке
#endif
#ifdef I2Pd_ChineseSimplified
zhHans.RouterHint=启动 openi2pd 路由器
zhHans.ConsoleHint=在终端中监控和管理正在运行的 openi2pd 路由器
zhHans.MailHint=打开 openi2pd 独立邮件客户端
zhHans.IrcHint=打开 openi2pd IRC 客户端
zhHans.ManualHint=打开 openi2pd 英文离线手册
zhHans.ReadmeHint=阅读 openi2pd 英文项目简介
#endif

[Files]
Source: ..\LICENSE; DestDir: {app}; Flags: ignoreversion
Source: ..\NOTICE; DestDir: {app}; Flags: ignoreversion
Source: ..\build-output\stage32\i2pd.exe; DestDir: {app}; DestName: i2pd.exe; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\i2pd.exe; DestDir: {app}; DestName: i2pd.exe; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
Source: ..\build-output\stage32\i2pd-tui.exe; DestDir: {app}; DestName: i2pd-tui.exe; Flags: ignoreversion; Check: not IsWin64; MinVersion: 10.0
Source: ..\build-output\stage64\i2pd-tui.exe; DestDir: {app}; DestName: i2pd-tui.exe; Flags: ignoreversion; Check: IsWin64; MinVersion: 10.0
#ifdef I2Pd_HasTuiIcon
Source: ..\Win32\openi2pd-tui.ico; DestDir: {app}; DestName: openi2pd-tui.ico; Flags: ignoreversion
#endif
#ifdef I2Pd_HasMailIcon
Source: ..\Win32\openi2pd-mail.ico; DestDir: {app}; DestName: openi2pd-mail.ico; Flags: ignoreversion
#endif
#ifdef I2Pd_HasIrcIcon
Source: ..\Win32\openi2pd-irc.ico; DestDir: {app}; DestName: openi2pd-irc.ico; Flags: ignoreversion
#endif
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
; Shortcut names are filenames. Localize their descriptions so an
; upgrade in a different language updates the same shortcuts.
Name: "{group}\openi2pd"; Filename: "{app}\i2pd.exe"; Comment: "{cm:RouterHint}"
Name: "{group}\openi2pd TUI"; Filename: "{app}\i2pd-tui.exe"; IconFilename: {#I2Pd_TuiIcon}; Comment: "{cm:ConsoleHint}"; Flags: createonlyiffileexists
Name: "{group}\openi2pd Mail"; Filename: "{app}\i2pd-mail.exe"; IconFilename: {#I2Pd_MailIcon}; Comment: "{cm:MailHint}"; Flags: createonlyiffileexists
Name: "{group}\openi2pd IRC"; Filename: "{app}\i2pd-irc.exe"; IconFilename: {#I2Pd_IrcIcon}; Comment: "{cm:IrcHint}"; Flags: createonlyiffileexists
Name: "{group}\openi2pd Manual"; Filename: "{win}\hh.exe"; Parameters: """{app}\openi2pd.chm"""; WorkingDir: "{app}"; Comment: "{cm:ManualHint}"
Name: "{group}\Readme"; Filename: "{app}\Readme.txt"; Comment: "{cm:ReadmeHint}"

; Inno Setup removes its own installed files. Preserve operator files
; and other preexisting contents of the selected installation directory.
