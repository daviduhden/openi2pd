@REM See the LICENSE file at the top of the project tree for copyright
@REM and license details.
@REM
@REM OpenI2Pd: build mingw.cmd.
@REM
@REM Configures build and manual CI integration.
@REM

@echo off
setlocal enableextensions disabledelayedexpansion
title Building OpenI2Pd


REM Install the required packages in the matching MSYS2 environments:
REM Base: git cmake ninja zip
REM HTML Help build tools: Perl, mandoc, Microsoft hhc.exe and 7-Zip.
REM Put custom tool locations on PATH before running this helper.
REM UCRT64:
REM   mingw-w64-ucrt-x86_64-boost
REM   mingw-w64-ucrt-x86_64-openssl
REM   mingw-w64-ucrt-x86_64-gcc
REM   mingw-w64-ucrt-x86_64-miniupnpc
REM MINGW32:
REM   mingw-w64-i686-boost mingw-w64-i686-openssl
REM   mingw-w64-i686-gcc mingw-w64-i686-miniupnpc

REM Set MSYS2_ROOT when bash.exe is not available through PATH.
set MSYS2_PATH_TYPE=inherit
set CHERE_INVOKING=enabled_from_arguments
set MSYSTEM=MINGW32

if defined MSYS2_ROOT (
  set "WD=%MSYS2_ROOT%\usr\bin\"
) else (
  set "WD="
  for %%I in (bash.exe) do set "WD=%%~dpI"
)
if not defined WD (
  echo Error: bash.exe not found. Set MSYS2_ROOT to the MSYS2 installation root.
  exit /b 1
)
set "xSH=%WD%bash -lc"

set "BASE_FILES=LICENSE NOTICE README.md contrib/subscriptions.txt contrib/i2pd.conf contrib/tunnels.conf contrib/certificates contrib/tunnels.d tools/LICENSE"

REM detecting number of processors
set /a threads=%NUMBER_OF_PROCESSORS%

REM Work in the repository root regardless of the caller's directory.
pushd "%~dp0.." >nul || exit /b 1
if not exist "build\CMakeLists.txt" (
  echo This script must live inside the OpenI2Pd build directory. >&2
  exit /b 1
)

REM Never delete an existing build tree or reuse stale tools.
if exist build-output (
  echo Error: build-output must be absent in the packaging checkout. >&2
  exit /b 1
)
type nul > build\build.log

REM Build once for both architectures. Keep the verified CHM separate
REM from the native directories that are removed after each ZIP.
echo Building the Windows manual...
set MSYSTEM=UCRT64
%xSH% "cmake -S build/windows-manual -B build-output/manual-build -G Ninja" >> build\build.log 2>&1
if errorlevel 1 (
  echo Error: Windows manual configuration failed. See build\build.log. >&2
  exit /b 1
)
%xSH% "cmake --build build-output/manual-build --target windows-manual" >> build\build.log 2>&1
if errorlevel 1 (
  echo Error: Windows manual generation failed. See build\build.log. >&2
  exit /b 1
)
set "manual=%CD%\build-output\manual-build\windows-manual\openi2pd.chm"
if not exist "%manual%" (
  echo Error: Windows manual missing from the build output. >&2
  exit /b 1
)

REM Use the configured header version even before the first tag.
set "tag="
set /p "tag="<build-output\manual-build\product-version.txt
if not defined tag exit /b 1
for %%F in ("build\setup_open-i2pd_v%tag%.exe" "build\i2pd_%tag%_win32_mingw.zip" "build\i2pd_%tag%_win64_mingw.zip" "build\SHA256SUMS") do (
  if exist "%%~F" (
    echo Error: refusing to replace an existing package or checksum. >&2
    exit /b 1
  )
)
REM Never pass a private key password to a child on its command line.
set "xSIGNOPTS="
if defined SIGN (
  if defined SIGNPASS (
    echo Use a pre-provisioned Windows certificate store instead of SIGNPASS. >&2
    exit /b 1
  )
  if not defined SIGNTOOL for %%X in (signtool.exe) do set "SIGNTOOL=%%~$PATH:X"
  if not defined SIGNTOOL exit /b 1
  if defined SIGNKEY (
    set "xSIGNOPTS=/f "%SIGNKEY%""
  ) else (
    if not defined SIGNCERT exit /b 1
    powershell -NoProfile -NonInteractive -Command "if ($env:SIGNCERT -notmatch '\A[0-9a-fA-F]{40}\z') { exit 1 }"
    if errorlevel 1 exit /b 1
    set "xSIGNOPTS=/sha1 %SIGNCERT%"
  )
)

REM starting building
set MSYSTEM=MINGW32
set bitness=32
call :BUILDING
if errorlevel 1 exit /b 1

set MSYSTEM=UCRT64
set bitness=64
call :BUILDING
if errorlevel 1 exit /b 1

echo.

REM compile installer
echo Building installer...
if not defined ISCC if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not defined ISCC for %%I in (ISCC.exe) do set "ISCC=%%~$PATH:I"
if not defined ISCC (
  echo Error: Inno Setup ISCC.exe not found. Set ISCC to its full path.
  exit /b 1
)
"%ISCC%" /dI2Pd_TextVer="%tag%" /dI2Pd_Ver="%tag%.0" /dI2Pd_Manual="%manual%" build\win_installer.iss >> build\build.log 2>&1
if errorlevel 1 (
  echo Error: Inno Setup compilation failed. See build\build.log. >&2
  exit /b 1
)

REM Sign binary
if defined xSIGNOPTS (
  call :SIGNFILE "build\setup_open-i2pd_v%tag%.exe"
  if errorlevel 1 exit /b 1
)

%xSH% "cd build && sha256sum setup_open-i2pd_v%tag%.exe i2pd_%tag%_win32_mingw.zip i2pd_%tag%_win64_mingw.zip > SHA256SUMS && sha256sum -c SHA256SUMS"
if errorlevel 1 exit /b 1
popd
echo Build complete...
exit /b 0

:BUILDING
%xSH% "cmake -S build -B build-output/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DWITH_UPNP=ON -DWITH_HARDENING=ON -DI2PD_OPENSSL_EXPECT=OpenSSL" > build\build_win%bitness%_%tag%.log 2>&1
if errorlevel 1 exit /b 1
echo Building OpenI2Pd %tag% for win%bitness%...
%xSH% "cmake --build build-output/native --parallel %threads% --target all" >> build\build_win%bitness%_%tag%.log 2>&1
if errorlevel 1 exit /b 1

REM Sign binary
if defined xSIGNOPTS (
  for %%F in (build-output\native\i2pd.exe build-output\native\i2pd-tui.exe build-output\native\tools\*.exe) do (
    call :SIGNFILE "%%F"
    if errorlevel 1 exit /b 1
  )
  if errorlevel 1 exit /b 1
)

REM Copy binary for installer and create distribution archive
set "stage=build-output/stage%bitness%"
%xSH% "mkdir %stage% && mkdir %stage%/tools_x%bitness% && cp build-output/native/i2pd.exe build-output/native/i2pd-tui.exe build-output/manual-build/windows-manual/openi2pd.chm %stage%/ && cp build-output/native/tools/*.exe %stage%/tools_x%bitness%/ && cp -R --parents %BASE_FILES% %stage%/ && sh build/windows-runtime.sh %stage% && cd %stage% && zip -r9 ../windows%bitness%.zip . && mv ../windows%bitness%.zip ../../build/i2pd_%tag%_win%bitness%_mingw.zip" >> build\build_win%bitness%_%tag%.log 2>&1
if errorlevel 1 (
  echo Error: Windows ZIP assembly failed. See build\build_win%bitness%_%tag%.log. >&2
  exit /b 1
)

REM Clean work directory
%xSH% "cmake -E remove_directory build-output/native" >> build\build_win%bitness%_%tag%.log 2>&1
exit /b %errorlevel%

:SIGNFILE
"%SIGNTOOL%" sign /tr https://timestamp.digicert.com /td sha256 /fd sha256 %xSIGNOPTS% "%~1"
if errorlevel 1 exit /b 1
"%SIGNTOOL%" verify /pa "%~1"
exit /b %errorlevel%
